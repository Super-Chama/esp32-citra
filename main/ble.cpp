#include "ble.h"

#include <cstdio>
#include <cstring>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <nvs_flash.h>

#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

namespace ble {

static const char* TAG = "ble";
enum { LINE = 64 };
static const TickType_t FIRST_COMMAND = pdMS_TO_TICKS(5000);
static const TickType_t HANG_UP = pdMS_TO_TICKS(2000);

static QueueHandle_t s_cmds;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_status[32];
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile TickType_t s_deadline;
static uint16_t s_status_handle;
static uint8_t s_addr_type;
static const char* s_name;

// UUIDs in little-endian byte order; n is 1, 2 or 3.
#define CITRA_UUID(n) BLE_UUID128_INIT(0x4c, 0x8d, 0x17, 0x22, 0x6f, 0x5f, 0xbc, 0xbf, \
                                       0x1a, 0x48, 0x45, 0x67, n, 0xae, 0x90, 0x1e)
static const ble_uuid128_t kSvc = CITRA_UUID(1), kCmd = CITRA_UUID(2), kStatus = CITRA_UUID(3);

static void extend(TickType_t by)
{
    s_deadline = xTaskGetTickCount() + by;
}

static int access(uint16_t, uint16_t, ble_gatt_access_ctxt* ctxt, void*)
{
    extend(HANG_UP);
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        char copy[sizeof s_status];
        portENTER_CRITICAL(&s_lock);
        memcpy(copy, s_status, sizeof copy);
        portEXIT_CRITICAL(&s_lock);
        return os_mbuf_append(ctxt->om, copy, strlen(copy)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    char buf[LINE];
    uint16_t len = 0;
    ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof buf - 1, &len);
    buf[len] = 0;
    for (char *p = buf, *nl; *p; p = nl) {
        nl = p + strcspn(p, "\r\n");
        const bool more = *nl != 0;
        *nl = 0;
        if (*p) {
            char line[LINE] = {};
            memcpy(line, p, strlen(p));
            // The main loop empties the queue every frame, so a short wait is enough.
            if (xQueueSend(s_cmds, line, pdMS_TO_TICKS(100)) != pdTRUE) ESP_LOGW(TAG, "dropped: %s", line);
        }
        if (more) nl++;
    }
    return 0;
}

static const ble_gatt_chr_def kChrs[] = {
    { .uuid = &kCmd.u, .access_cb = access, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP },
    { .uuid = &kStatus.u, .access_cb = access, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
      .val_handle = &s_status_handle },
    {},
};
static const ble_gatt_svc_def kSvcs[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &kSvc.u, .characteristics = kChrs },
    {},
};

static void advertise();

static int gap_event(ble_gap_event* e, void*)
{
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status != 0) {
            advertise();
            break;
        }
        extend(FIRST_COMMAND);   // before s_conn, or take() could see a stale deadline
        s_conn = e->connect.conn_handle;
        ESP_LOGI(TAG, "connected");
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        ESP_LOGI(TAG, "disconnected");
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    }
    return 0;
}

static void advertise()
{
    ble_hs_adv_fields f = {};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (const uint8_t*)s_name;
    f.name_len = (uint8_t)strlen(s_name);
    f.name_is_complete = 1;
    ble_gap_adv_params p = {};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = BLE_GAP_ADV_ITVL_MS(300);
    p.itvl_max = BLE_GAP_ADV_ITVL_MS(500);
    int rc = ble_gap_adv_set_fields(&f);
    if (rc == 0) rc = ble_gap_adv_start(s_addr_type, nullptr, BLE_HS_FOREVER, &p, gap_event, nullptr);
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "advertise rc=%d", rc);
}

static void on_sync()
{
    ble_hs_id_infer_auto(0, &s_addr_type);
    advertise();
}

static void host_task(void*)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void start(const char* name)
{
    s_name = name;
    s_cmds = xQueueCreate(8, LINE);
    esp_err_t err = nvs_flash_init();   // the radio keeps its calibration in NVS
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err == ESP_OK) err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(err));
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(name);
    int rc = ble_gatts_count_cfg(kSvcs);
    if (rc == 0) rc = ble_gatts_add_svcs(kSvcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatt rc=%d", rc);
        return;
    }
    nimble_port_freertos_init(host_task);
}

bool take(char* line, int size)
{
    const uint16_t conn = s_conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE && (int32_t)(xTaskGetTickCount() - s_deadline) > 0) {
        extend(HANG_UP);   // retry later if the disconnect does not land
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    char buf[LINE];
    if (!s_cmds || xQueueReceive(s_cmds, buf, 0) != pdTRUE) return false;
    snprintf(line, size, "%s", buf);
    return true;
}

void notify(const char* msg)
{
    portENTER_CRITICAL(&s_lock);
    snprintf(s_status, sizeof s_status, "%s", msg);
    portEXIT_CRITICAL(&s_lock);
    const uint16_t conn = s_conn;
    if (conn == BLE_HS_CONN_HANDLE_NONE || !s_status_handle) return;
    os_mbuf* om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    if (om) ble_gatts_notify_custom(conn, s_status_handle, om);
}

} // namespace ble
