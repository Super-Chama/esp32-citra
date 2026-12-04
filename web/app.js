const CLIPS = ["idle", "listen", "think", "talk", "work", "search", "build", "read", "sleep", "asleep",
  "happy", "wave", "nod", "shake", "wink", "smirk", "uneasy", "sad", "luck", "thumbs", "logo", "xmas", "surprise"];
const LABELS = { thumbs: "Thumbs up", xmas: "Festive" };
const SERVICE = "1e90ae01-6745-481a-bfbc-5f6f22178d4c";
const COMMAND = "1e90ae02-6745-481a-bfbc-5f6f22178d4c";
const STATUS = "1e90ae03-6745-481a-bfbc-5f6f22178d4c";
const VISION = "https://cdn.jsdelivr.net/npm/@mediapipe/tasks-vision@1.3.0";
const FACE_MODEL = "https://storage.googleapis.com/mediapipe-models/face_detector/blaze_face_short_range/float16/1/blaze_face_short_range.tflite";
// How far Citra's eyes move per unit of head movement in the camera frame.
// Raise it if the eyes barely move, flip the sign of x in detect() if they look the wrong way.
const GAIN = 1.6;

const $ = (id) => document.getElementById(id);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const since = (t) => `${Math.round(performance.now() - t)} ms`;
const clamp = (v) => Math.max(-1, Math.min(1, v));
const encoder = new TextEncoder(), decoder = new TextDecoder();
const MARKS = { info: ".", tx: ">", rx: "<", warn: "!", err: "!" };

let device = null, link = null, queue = Promise.resolve(), waiting = 0, current = "idle";
const gaze = { x: 0, y: 0 };
const follow = { on: false, run: 0, detector: null, stream: null, timer: 0, x: 0, y: 0, seen: 0, lost: true,
  sent: null, sentAt: 0, busy: false };

function setStatus(state, text) {
  if ($("status").dataset.state === state && $("status-text").textContent === text) return;
  $("status").dataset.state = state;
  $("status-text").textContent = text;
}

function log(text, kind = "info") {
  const out = $("log");
  const atEnd = out.scrollTop + out.clientHeight >= out.scrollHeight - 4;
  const li = document.createElement("li");
  li.className = kind;
  const time = document.createElement("time");
  const d = new Date();
  time.textContent = `${d.toTimeString().slice(0, 8)}.${String(d.getMilliseconds()).padStart(3, "0")}`;
  const mark = document.createElement("span");
  mark.textContent = MARKS[kind];
  li.append(time, "  ", mark, " ", text);
  out.append(li);
  while (out.children.length > 500) out.firstChild.remove();
  if (atEnd) out.scrollTop = out.scrollHeight;
}

function toggleConsole(open = $("console").hidden) {
  const hadFocus = $("console").contains(document.activeElement);
  $("console").hidden = !open;
  $("console-toggle").hidden = open;
  if (open) $("log").scrollTop = $("log").scrollHeight;
  else if (hadFocus) $("console-toggle").focus();
}

function show(clip) {
  if (!CLIPS.includes(clip)) return;
  current = clip;
  for (const b of $("clips").children) b.setAttribute("aria-pressed", b.dataset.clip === clip);
  const face = $("face");
  if (face.getAttribute("src") === `clips/${clip}.webp`) return;
  face.classList.add("swap");
  setTimeout(() => { face.src = `clips/${clip}.webp`; face.classList.remove("swap"); }, 120);
}

async function attach() {
  if (link && device.gatt.connected) return link;
  const t = performance.now();
  log("connecting");
  const server = await device.gatt.connect();
  log(`gatt connected in ${since(t)}`);
  const service = await server.getPrimaryService(SERVICE);
  link = { command: await service.getCharacteristic(COMMAND), status: await service.getCharacteristic(STATUS) };
  log(`link ready in ${since(t)}`);
  return link;
}

// Citra takes one connection at a time and hangs up 2 s after the last command,
// so every push reconnects if needed. Commands queue up so they arrive in order.
// announce = false keeps the status line still while Follow me streams looks.
function send(command, announce = true) {
  if (!device) return Promise.resolve(false);
  if (waiting) log(`${command || "status"} waits behind ${waiting}`);
  waiting++;
  return (queue = queue.then(async () => {
    if (announce) setStatus("busy", "Sending");
    try {
      for (let attempt = 0; attempt < 3; attempt++) {
        try {
          const c = await attach();
          if (command) {
            const t = performance.now();
            await c.command.writeValueWithResponse(encoder.encode(command));
            log(`${command}  (${since(t)})`, "tx");
          }
          await sleep(100);
          try {
            const t = performance.now();
            const reply = decoder.decode(await c.status.readValue());
            log(`${reply}  (${since(t)})`, "rx");
            const m = /^clip (\w+)$/.exec(reply);
            if (m) show(m[1]);
          } catch (e) {
            log(`status read failed: ${e.message}`, "warn");
          }
          setStatus("ready", "Connected to Citra");
          return true;
        } catch (e) {
          link = null;
          log(`attempt ${attempt + 1} failed: ${e.message}`, "warn");
          if (attempt) await sleep(1000);   // the first retry is immediate: Citra may have just hung up
        }
      }
      setStatus("error", "No answer. Check Citra is switched on and close by, then try again.");
      log(`gave up on ${command || "status"}`, "err");
      return false;
    } finally {
      waiting--;
    }
  }));
}

async function use(d) {
  device = d;
  log(`picked ${d.name} (${d.id})`);
  device.addEventListener("gattserverdisconnected", () => { link = null; log("link closed"); });
  $("veil").hidden = true;
  await send(null);
}

async function connect() {
  log("opening the device picker");
  try {
    await use(await navigator.bluetooth.requestDevice({ filters: [{ name: "Citra" }], optionalServices: [SERVICE] }));
  } catch (e) {
    log(e.name === "NotFoundError" ? "picker closed" : `${e.name}: ${e.message}`, e.name === "NotFoundError" ? "info" : "err");
  }
}

function mark(x, y) {
  gaze.x = clamp(x);
  gaze.y = clamp(y);
  const g = $("gaze");
  g.hidden = false;
  g.style.left = `${(gaze.x + 1) * 50}%`;
  g.style.top = `${(gaze.y + 1) * 50}%`;
}

function look(x, y) {
  stopFollow();
  mark(x, y);
  send(`look ${gaze.x.toFixed(2)} ${gaze.y.toFixed(2)}`);
}

function lookAround() {
  stopFollow();
  $("gaze").hidden = true;
  send("look off");
}

function poke(kind) {
  const cube = $("cube");
  cube.classList.remove("spin", "bounce", "nod");
  void cube.offsetWidth;
  cube.classList.add(kind);
  send(`poke ${kind}`);
}

function followNote(text) {
  $("follow-note").textContent = text;
  $("follow-note").hidden = !text;
}

async function startFollow() {
  const run = ++follow.run;
  follow.on = true;
  $("follow").setAttribute("aria-pressed", "true");
  followNote("Starting the camera...");
  try {
    const stream = await navigator.mediaDevices.getUserMedia({ video: { width: 640, height: 480, facingMode: "user" } });
    if (run !== follow.run) return stream.getTracks().forEach((t) => t.stop());
    follow.stream = stream;
    const track = stream.getVideoTracks()[0], s = track.getSettings();
    log(`camera ${track.label} ${s.width}x${s.height}`);
    $("video").srcObject = stream;
    await $("video").play();
    $("camera").hidden = false;
    if (!follow.detector) {
      followNote("Loading the face detector (about 4 MB the first time)...");
      const t = performance.now();
      const { FilesetResolver, FaceDetector } = await import(`${VISION}/vision_bundle.mjs`);
      const files = await FilesetResolver.forVisionTasks(`${VISION}/wasm`);
      follow.detector = await FaceDetector.createFromOptions(files, {
        baseOptions: { modelAssetPath: FACE_MODEL, delegate: "CPU" },
        runningMode: "VIDEO",
        minDetectionConfidence: 0.6,
      });
      log(`face detector ready in ${since(t)}`);
    }
    if (run !== follow.run) return;
    followNote("Processed in this browser. Nothing is uploaded.");
    follow.lost = true;
    follow.sent = null;
    follow.timer = setInterval(detect, 100);   // a timer, not rAF, so face-lost still fires in a background tab
  } catch (e) {
    log(`follow failed: ${e.name}: ${e.message}`, "err");
    if (run === follow.run) stopFollow(e.name === "NotAllowedError"
      ? "Camera access is blocked. Allow it from the address bar to use Follow me."
      : `Couldn't start following: ${e.message}`);
  }
}

function stopFollow(note = "") {
  followNote(note);
  if (!follow.on) return;
  follow.on = false;
  follow.run++;
  clearInterval(follow.timer);
  follow.stream?.getTracks().forEach((t) => t.stop());
  follow.stream = null;
  $("video").srcObject = null;
  $("camera").hidden = true;
  $("facebox").hidden = true;
  $("follow").setAttribute("aria-pressed", "false");
  log("follow off");
}

function detect() {
  const v = $("video");
  if (!follow.on || v.readyState < 2 || !v.videoWidth) return;
  const now = performance.now();
  const faces = follow.detector.detectForVideo(v, now).detections;
  const face = faces.sort((a, b) => b.boundingBox.width - a.boundingBox.width)[0];   // the closest one
  if (!face) {
    if (!follow.lost && now - follow.seen > 1500) {
      follow.lost = true;
      follow.sent = null;
      $("facebox").hidden = true;
      $("gaze").hidden = true;
      log("face lost");
      send("look off", false);
    }
    return;
  }
  const b = face.boundingBox, w = v.videoWidth, h = v.videoHeight;
  if (follow.lost) {
    follow.lost = false;
    log(`face found, ${Math.round(face.categories[0].score * 100)}% sure, box ${b.originX},${b.originY} ${b.width}x${b.height} of ${w}x${h}`);
  }
  follow.seen = now;
  Object.assign($("facebox").style, {
    left: `${(b.originX / w) * 100}%`, top: `${(b.originY / h) * 100}%`,
    width: `${(b.width / w) * 100}%`, height: `${(b.height / h) * 100}%`,
  });
  $("facebox").hidden = false;
  // The camera faces the viewer, so the image is mirrored: a face on its left is on the viewer's right.
  const x = clamp((1 - (2 * (b.originX + b.width / 2)) / w) * GAIN);
  const y = clamp(((2 * (b.originY + b.height * 0.4)) / h - 1) * GAIN);
  follow.x += (x - follow.x) * 0.5;
  follow.y += (y - follow.y) * 0.5;
  mark(follow.x, follow.y);
  stream(follow.x, follow.y);
}

// At most one look in flight and four a second; whatever is newest goes next.
function stream(x, y) {
  const now = performance.now(), s = follow.sent;
  if (follow.busy || now - follow.sentAt < 250 || (s && Math.hypot(x - s[0], y - s[1]) < 0.05)) return;
  follow.sent = [x, y];
  follow.sentAt = now;
  follow.busy = true;
  send(`look ${x.toFixed(2)} ${y.toFixed(2)}`, false).then((ok) => {
    follow.busy = false;
    if (!ok) stopFollow("Lost Citra, so Follow me switched off.");
  });
}

for (const clip of CLIPS) {
  const b = document.createElement("button");
  b.className = "clip";
  b.dataset.clip = clip;
  b.setAttribute("aria-pressed", clip === current);
  const img = new Image(60, 60);
  img.src = `clips/${clip}.webp`;
  img.alt = "";
  img.loading = "lazy";
  b.append(img, LABELS[clip] || clip[0].toUpperCase() + clip.slice(1));
  b.onclick = () => {
    if (!device) return $("connect").focus();
    show(clip);
    send(`play ${clip}`);
  };
  $("clips").append(b);
}
for (const b of document.querySelectorAll("[data-poke]")) b.onclick = () => (device ? poke(b.dataset.poke) : $("connect").focus());
$("cube").addEventListener("animationend", (e) => e.currentTarget.classList.remove("spin", "bounce", "nod"));
$("free").onclick = () => (device ? lookAround() : $("connect").focus());
$("follow").onclick = () => {
  if (!device) return $("connect").focus();
  if (!follow.on) return startFollow();
  lookAround();
};
$("connect").onclick = connect;

$("screen").addEventListener("click", (e) => {
  if (!device || e.target.closest(".veil")) return;
  const r = $("screen").getBoundingClientRect();
  look(((e.clientX - r.left) / r.width) * 2 - 1, ((e.clientY - r.top) / r.height) * 2 - 1);
});
$("screen").addEventListener("keydown", (e) => {
  const step = { ArrowLeft: [-0.25, 0], ArrowRight: [0.25, 0], ArrowUp: [0, -0.25], ArrowDown: [0, 0.25] }[e.key];
  if (!device || e.target !== $("screen")) return;
  if (step) { e.preventDefault(); look(gaze.x + step[0], gaze.y + step[1]); }
  else if (e.key === "Escape") lookAround();
});

$("console-toggle").onclick = () => toggleConsole(true);
$("console-close").onclick = () => toggleConsole(false);
$("console-clear").onclick = () => $("log").replaceChildren();
document.addEventListener("keydown", (e) => {
  if (e.key === "`" && !e.ctrlKey && !e.metaKey && !e.altKey) toggleConsole();
});

log(`web bluetooth ${navigator.bluetooth ? "available" : "missing"}, camera ${navigator.mediaDevices ? "available" : "missing"}`);
if (!navigator.bluetooth) {
  $("veil-text").innerHTML = "This browser can't use Bluetooth. Open the page in Chrome or Edge. " +
    "On Linux, first turn on <code>chrome://flags/#enable-experimental-web-platform-features</code>.";
  $("connect").hidden = true;
  setStatus("error", "Bluetooth isn't available in this browser");
}
if (!navigator.mediaDevices) $("follow").hidden = true;
