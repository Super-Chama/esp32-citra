const CLIPS = ["idle", "listen", "think", "talk", "work", "search", "build", "read", "sleep", "asleep",
  "happy", "wave", "nod", "shake", "wink", "smirk", "uneasy", "sad", "luck", "thumbs", "logo", "xmas", "surprise"];
const LABELS = { thumbs: "Thumbs up", xmas: "Festive" };
const SERVICE = "1e90ae01-6745-481a-bfbc-5f6f22178d4c";
const COMMAND = "1e90ae02-6745-481a-bfbc-5f6f22178d4c";
const STATUS = "1e90ae03-6745-481a-bfbc-5f6f22178d4c";

const $ = (id) => document.getElementById(id);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const encoder = new TextEncoder(), decoder = new TextDecoder();

let device = null, link = null, queue = Promise.resolve(), current = "idle";
const gaze = { x: 0, y: 0, held: false };

function setStatus(state, text) {
  $("status").dataset.state = state;
  $("status-text").textContent = text;
}

function log(text) {
  const li = document.createElement("li");
  const time = document.createElement("time");
  time.textContent = new Date().toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" });
  li.append(time, text);
  $("log").append(li);
  while ($("log").children.length > 80) $("log").firstChild.remove();
  $("log").scrollTop = $("log").scrollHeight;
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
  const service = await (await device.gatt.connect()).getPrimaryService(SERVICE);
  link = { command: await service.getCharacteristic(COMMAND), status: await service.getCharacteristic(STATUS) };
  return link;
}

// Citra takes one connection at a time and hangs up 2 s after the last command,
// so every push reconnects if needed. Commands queue up so they arrive in order.
function send(command) {
  if (!device) return Promise.resolve(false);
  return (queue = queue.then(async () => {
    setStatus("busy", "Sending");
    for (let attempt = 0; attempt < 3; attempt++) {
      try {
        const c = await attach();
        if (command) {
          await c.command.writeValueWithResponse(encoder.encode(command));
          log(command);
        }
        await sleep(100);
        try {
          const reply = decoder.decode(await c.status.readValue());
          const m = /^clip (\w+)$/.exec(reply);
          if (m) show(m[1]);
          else log(reply);
        } catch {}
        setStatus("ready", "Connected to Citra");
        return true;
      } catch (e) {
        link = null;
        if (attempt) await sleep(1000);   // the first retry is immediate: Citra may have just hung up
      }
    }
    setStatus("error", "No answer. Check Citra is switched on and close by, then try again.");
    log("No answer from Citra");
    return false;
  }));
}

async function use(d) {
  device = d;
  device.addEventListener("gattserverdisconnected", () => { link = null; });
  $("veil").hidden = true;
  log("Connected to Citra");
  await send(null);
}

async function connect() {
  try {
    await use(await navigator.bluetooth.requestDevice({ filters: [{ name: "Citra" }], optionalServices: [SERVICE] }));
  } catch (e) {
    if (e.name !== "NotFoundError") log(e.message);   // NotFoundError: the picker was closed
  }
}

function look(x, y) {
  gaze.x = Math.max(-1, Math.min(1, x));
  gaze.y = Math.max(-1, Math.min(1, y));
  gaze.held = true;
  const g = $("gaze");
  g.hidden = false;
  g.style.left = `${(gaze.x + 1) * 50}%`;
  g.style.top = `${(gaze.y + 1) * 50}%`;
  send(`look ${gaze.x.toFixed(2)} ${gaze.y.toFixed(2)}`);
}

function lookAround() {
  gaze.held = false;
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

if (!navigator.bluetooth) {
  $("veil-text").innerHTML = "This browser can't use Bluetooth. Open the page in Chrome or Edge. " +
    "On Linux, first turn on <code>chrome://flags/#enable-experimental-web-platform-features</code>.";
  $("connect").hidden = true;
  setStatus("error", "Bluetooth isn't available in this browser");
}
