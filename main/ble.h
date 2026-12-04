// BLE peripheral with one service:
//   1e90ae01-6745-481a-bfbc-5f6f22178d4c
//   CMD     1e90ae02-...  write, one command per line ("play think")
//   STATUS  1e90ae03-...  read and notify, "clip <name>" or "err ..."
// One connection at a time and no pairing. Clients connect, write and leave:
// Citra hangs up 2 s after the last command or status read (5 s after
// connecting if none comes), which frees it for the next client.
#pragma once

namespace ble {

void start(const char* name);

// Next command line, false when none is waiting. Call every frame: it also
// hangs up on idle clients.
bool take(char* line, int size);

// Sends msg to the connected client and serves it on later reads.
void notify(const char* msg);

} // namespace ble
