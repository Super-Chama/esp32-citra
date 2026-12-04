#!/usr/bin/env node
// Generates components/citra/citra_data.h and tests/oracle.h by running the Citra rig
// page's own script in a stub DOM, so the data matches what the browser computes.
//
//   node tools/gen_citra_data.mjs path/to/index.html
import fs from "node:fs";
import vm from "node:vm";
import path from "node:path";

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "..");
const src = process.argv[2];
if (!src) { console.error("usage: node tools/gen_citra_data.mjs path/to/index.html"); process.exit(1); }
const html = fs.readFileSync(src, "utf8");
const script = html.match(/<script>([\s\S]*)<\/script>/)[1];

// Stub DOM: just enough for the page script to run once (?still=1).
class El {
  constructor(n = 0) {
    this.attrs = {}; this.children = []; this.qsa = {}; this.parentNode = null; this.dataset = {};
    this.style = { setProperty() {} };
    this.classList = { contains: () => false, add() {}, toggle() {} };
    for (let i = 0; i < n; i++) this.appendChild(new El());
  }
  setAttribute(k, v) { this.attrs[k] = String(v); }
  getAttribute(k) { return k in this.attrs ? this.attrs[k] : null; }
  removeAttribute(k) { delete this.attrs[k]; }
  appendChild(c) {
    if (c.parentNode) c.parentNode.children.splice(c.parentNode.children.indexOf(c), 1);
    c.parentNode = this; this.children.push(c); return c;
  }
  querySelectorAll(sel) {
    const n = sel === "path" ? 2 : sel.startsWith("path:not") ? 4 : 0;
    return (this.qsa[sel] ??= Array.from({ length: n }, () => new El()));
  }
  addEventListener() {}
}
const KIDS = { zzz: 3, twinkles: 5, thumb: 6 };
const reg = {};
const document = {
  getElementById: (id) => (reg[id] ??= new El(KIDS[id] || 0)),
  querySelectorAll: () => [], createElement: () => new El(), createElementNS: () => new El(),
  documentElement: new El(),
};
const sandbox = {
  document, console, URLSearchParams, location: { search: "?still=1" },
  matchMedia: () => ({ matches: false }), requestAnimationFrame: () => 0, addEventListener() {},
};
sandbox.window = sandbox;
const R = vm.runInNewContext(script + `
;({ CLIPS, REST, ANGLES: [...ANGLES], PANEL, EYE, SPH, LEAF_Z, EAR_Z, MAX_YAW, MAX_PITCH, LOOK, LENS_M,
   NAIL_X, CLOVER, THUMB, HAT_Z, TWINKLES, FLAKES, VISEME, GAZES, FIDGETS, POKE_LEN, SPINE, BOOK_TOP,
   BOOK_SIL, PAGE_W, BOOK_LINES, evalClip, cloverEl, thumbEl })`, sandbox);

// The run above leaves springs in their still-frame state; take the initial ones
// from a run cut off right after they are defined.
const cut = script.indexOf("function stepSpring");
if (cut < 0) throw new Error("springs marker not found");
const SPRINGS0 = vm.runInNewContext(script.slice(0, cut) + "\n;JSON.parse(JSON.stringify(springs))", { ...sandbox });

// SVG path -> polylines. seg: target segment length in the path's own units.
function flatten(d, seg) {
  const tok = d.match(/[a-zA-Z]|[-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?/g);
  const out = []; let cur = null;
  let i = 0, cmd = "", x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0;
  const num = () => Number(tok[i++]);
  const push = (px, py) => cur.pts.push([px, py]);
  const curve = (P) => { // P: control points incl. start; Bezier of any order
    let len = 0;
    for (let k = 1; k < P.length; k++) len += Math.hypot(P[k][0] - P[k - 1][0], P[k][1] - P[k - 1][1]);
    const n = Math.max(1, Math.min(24, Math.ceil(len / seg)));
    for (let s = 1; s <= n; s++) {
      let Q = P.map((p) => p.slice()); const t = s / n;
      while (Q.length > 1) Q = Q.slice(1).map((q, k) => [Q[k][0] + (q[0] - Q[k][0]) * t, Q[k][1] + (q[1] - Q[k][1]) * t]);
      push(...Q[0]);
    }
  };
  while (i < tok.length) {
    if (/[a-zA-Z]/.test(tok[i])) cmd = tok[i++];
    const rel = cmd === cmd.toLowerCase(), C = cmd.toUpperCase();
    const ox = rel ? x : 0, oy = rel ? y : 0;
    if (C === "Z") { if (cur) cur.closed = true; x = sx; y = sy; cur = null; continue; }
    if (C === "M") {
      x = ox + num(); y = oy + num(); sx = x; sy = y;
      cur = { pts: [[x, y]], closed: false }; out.push(cur); cmd = rel ? "l" : "L"; continue;
    }
    if (!cur) { cur = { pts: [[x, y]], closed: false }; out.push(cur); }
    if (C === "L") { x = ox + num(); y = oy + num(); push(x, y); }
    else if (C === "H") { x = ox + num(); push(x, y); }
    else if (C === "V") { y = oy + num(); push(x, y); }
    else if (C === "C" || C === "S") {
      let x1, y1;
      if (C === "S") { x1 = 2 * x - cx; y1 = 2 * y - cy; } else { x1 = ox + num(); y1 = oy + num(); }
      const x2 = ox + num(), y2 = oy + num(), ex = ox + num(), ey = oy + num();
      curve([[x, y], [x1, y1], [x2, y2], [ex, ey]]); cx = x2; cy = y2; x = ex; y = ey;
    } else if (C === "Q") {
      const x1 = ox + num(), y1 = oy + num(), ex = ox + num(), ey = oy + num();
      curve([[x, y], [x1, y1], [ex, ey]]); x = ex; y = ey;
    } else if (C === "A") { // endpoint -> centre parametrisation (SVG spec F.6.5)
      let rx = Math.abs(num()), ry = Math.abs(num()); const phi = num() * Math.PI / 180, fa = num(), fs = num();
      const ex = ox + num(), ey = oy + num();
      const cp = Math.cos(phi), sp = Math.sin(phi);
      const dx = (x - ex) / 2, dy = (y - ey) / 2, x1 = cp * dx + sp * dy, y1 = -sp * dx + cp * dy;
      const lam = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
      if (lam > 1) { rx *= Math.sqrt(lam); ry *= Math.sqrt(lam); }
      let k = Math.sqrt(Math.max(0, (rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1) / (rx * rx * y1 * y1 + ry * ry * x1 * x1)));
      if (fa === fs) k = -k;
      const ccx = k * rx * y1 / ry, ccy = -k * ry * x1 / rx;
      const mx = cp * ccx - sp * ccy + (x + ex) / 2, my = sp * ccx + cp * ccy + (y + ey) / 2;
      const ang = (ux, uy) => Math.atan2(uy, ux);
      const t0 = ang((x1 - ccx) / rx, (y1 - ccy) / ry);
      let dt = ang((-x1 - ccx) / rx, (-y1 - ccy) / ry) - t0;
      if (!fs && dt > 0) dt -= 2 * Math.PI; else if (fs && dt < 0) dt += 2 * Math.PI;
      const n = Math.max(2, Math.min(32, Math.ceil(Math.abs(dt) * Math.max(rx, ry) / seg)));
      for (let s = 1; s <= n; s++) {
        const t = t0 + dt * s / n;
        push(mx + cp * rx * Math.cos(t) - sp * ry * Math.sin(t), my + sp * rx * Math.cos(t) + cp * ry * Math.sin(t));
      }
      x = ex; y = ey;
    } else throw new Error("unsupported path command " + cmd);
    if (C !== "C" && C !== "S") { cx = x; cy = y; }
  }
  for (const c of out) { // drop repeats, and a closing point equal to the start
    c.pts = c.pts.filter((p, k, a) => k === 0 || Math.hypot(p[0] - a[k - 1][0], p[1] - a[k - 1][1]) > 1e-3);
    const a = c.pts[0], b = c.pts[c.pts.length - 1];
    if (c.pts.length > 2 && Math.hypot(a[0] - b[0], a[1] - b[1]) < 1e-3) { c.pts.pop(); c.closed = true; }
  }
  return out.filter((c) => c.pts.length > 1);
}

const byId = (id) => {
  const m = html.match(new RegExp(`id="${id}"[^>]*?\\sd="([^"]+)"`));
  if (!m) throw new Error("no d for #" + id);
  return m[1];
};
const after = (marker, re) => {
  const at = html.indexOf(marker);
  if (at < 0) throw new Error("marker not found: " + marker);
  const m = html.slice(at).match(re);
  if (!m) throw new Error("no match after " + marker);
  return m[1];
};
const dom = (id) => reg[id].attrs.d;
const ART = 17; // art space: ~8.7 units per screen px, so ~2 px segments

// name -> [d, seg]
const SHAPES = {
  EAR_L: [after('id="earL"', /\sd="([^"]+)"/), ART],
  EAR_R: [after('id="earR"', /\sd="([^"]+)"/), ART],
  LEAF_SKIN: [byId("leafSkin"), ART],
  LEAF_VEIN: [after('id="leafSkin"', /<path fill="var\(--gap\)" d="([^"]+)"/), ART],
  RIBBON: [byId("ribbon"), ART],
  LENS_HANDLE: [after('id="lens"', /\sd="([^"]+)"/), ART],
  LENS_GLINT: [after('id="lensMag"', /<path d="([^"]+)"/), ART],
  ZZZ: [after('id="zzz"', /\sd="([^"]+)"/), ART],
  TWINKLE: [after('id="twinkles"', /\sd="([^"]+)"/), 0.12],
  STEM: [byId("stem"), ART],
  THUMB_CREASE: [after('id="thumb"', /<path fill="none" stroke-width="20" d="([^"]+)"/), ART],
  LID: [dom("lid"), ART], LAP_BASE: [dom("lapBase"), ART],
  BOARD: [dom("board"), ART], BOARD_INK: [dom("boardInk"), ART],
  HAM_HANDLE: [dom("hamHandle"), ART], HAM_HEAD: [dom("hamHead"), ART], HAM_INK: [dom("hamInk"), ART],
  CLOVER_INK: [dom("cloverInk"), ART],
  PALM: [dom("palm"), ART],
  HAT_BRIM: [dom("hatBrim"), ART], HAT_CONE: [dom("hatCone"), ART], HAT_POM: [dom("hatPom"), ART],
};
R.cloverEl.querySelectorAll("path:not([id])").forEach((el, k) => { SHAPES["CLOVER_LEAF" + k] = [el.attrs.d, ART]; });
[...R.thumbEl.children].slice(1, 5).forEach((el, k) => { SHAPES["FINGER" + k] = [el.attrs.d, ART]; });

// Logo side of the coin: every path in the scaled group, with its fill.
const logoSrc = after('id="coinB"', /<g transform="translate\(83\.69 143\.44\) scale\(1\.25\)"[^>]*>([\s\S]*?)<\/g>/);
const LOGO = [...logoSrc.matchAll(/<path([^>]*?)\sd="([^"]+)"/g)].map(([, attrs, d]) => {
  const fill = (attrs.match(/fill="(#[0-9a-f]{6})"/i) || [, "#73706d"])[1];
  return { fill: parseInt(fill.slice(1), 16), d };
});

const f = (v, dp = 2) => {
  const s = (Math.round(v * 10 ** dp) / 10 ** dp).toString();
  return (s.includes(".") || s.includes("e") ? s : s + ".0") + "f";
};
const pts = (P, dp = 1) => P.map(([x, y]) => `{${f(x, dp)},${f(y, dp)}}`).join(",");
const L = [];
L.push("// GENERATED by tools/gen_citra_data.mjs from the Citra rig page - do not edit.");
L.push("#pragma once", "#include \"citra_types.h\"", "");

const chans = Object.keys(R.REST);
L.push(`enum { ${chans.map((c) => "CH_" + c).join(", ")}, CH_COUNT };`);
L.push(`static const float REST_POSE[CH_COUNT] = { ${chans.map((c) => f(R.REST[c], 4)).join(", ")} };`);
L.push(`static const unsigned char CH_IS_ANGLE[CH_COUNT] = { ${chans.map((c) => (R.ANGLES.includes(c) ? 1 : 0)).join(", ")} };`);

const clipNames = Object.keys(R.CLIPS);
const EASE = { lin: 0, in: 1, out: 2, inout: 3, outback: 4 };
const GAZE = { free: 0, micro: 1, locked: 2 };
const keys = [], tracks = [], clips = [];
for (const name of clipNames) {
  const c = R.CLIPS[name];
  const first = tracks.length;
  for (const [ch, tr] of Object.entries(c.tracks)) {
    if (!chans.includes(ch)) throw new Error(`clip ${name}: unknown channel ${ch}`);
    tracks.push(`{CH_${ch},${keys.length},${tr.length}}`);
    for (const k of tr) keys.push(`{${f(k.t, 4)},${f(k.v, 4)},${EASE[k.ease]}}`);
  }
  clips.push(`{"${name}",${c.loop ? 1 : 0},${GAZE[c.gaze || "free"]},${c.blinks ? 1 : 0},${c.blinkOnStart ? 1 : 0},${c.speak ? 1 : 0},`
    + `${f(c.length, 3)},${f(c.blendIn || 0.26, 3)},${c.then ? clipNames.indexOf(c.then) : -1},${first},${tracks.length - first}}`);
}
L.push(`enum { ${clipNames.map((n) => "CLIP_" + n).join(", ")}, CLIP_COUNT };`);
L.push(`static const ck_key CK_KEYS[] = {\n  ${keys.join(",")}\n};`);
L.push(`static const ck_track CK_TRACKS[] = {\n  ${tracks.join(",")}\n};`);
L.push(`static const ck_clip CK_CLIPS[CLIP_COUNT] = {\n  ${clips.join(",\n  ")}\n};`, "");

L.push(`#define SPH_CX ${f(R.SPH.cx)}`, `#define SPH_CY ${f(R.SPH.cy)}`, `#define SPH_RX ${f(R.SPH.rx)}`, `#define SPH_RY ${f(R.SPH.ry)}`);
for (const k of ["LEAF_Z", "EAR_Z", "MAX_YAW", "MAX_PITCH", "LOOK", "LENS_M", "NAIL_X", "HAT_Z", "SPINE", "PAGE_W"]) L.push(`#define ${k} ${f(R[k], 4)}`);
L.push(`static const cpt CLOVER_AT = {${f(R.CLOVER[0])},${f(R.CLOVER[1])}};`);
L.push(`static const cpt THUMB_AT = {${f(R.THUMB[0])},${f(R.THUMB[1])}};`);
L.push(`static const float TWINKLES[][3] = { ${R.TWINKLES.map((t) => `{${t.map((v) => f(v)).join(",")}}`).join(", ")} };`);
L.push(`static const float FLAKES[][6] = { ${R.FLAKES.map((k) => `{${[k.x, k.r, k.laps, k.off, k.amp, k.sways].map((v) => f(v, 4)).join(",")}}`).join(",\n  ")} }; /* x r laps off amp sways */`);
L.push(`static const float VISEME[][2] = { ${R.VISEME.map((v) => `{${f(v[0])},${f(v[1])}}`).join(",")} };`);
L.push(`static const float GAZES[][2] = { ${R.GAZES.map((v) => `{${f(v[0])},${f(v[1])}}`).join(",")} };`);
L.push(`static const float FIDGETS[][6] = { ${R.FIDGETS.map((F) => `{${["smile", "open", "width", "skew", "wave", "x"].map((k) => f(F[k] || 0)).join(",")}}`).join(",")} }; /* smile open width skew wave x */`);
L.push(`static const float POKE_LEN[3] = { ${f(R.POKE_LEN.spin)}, ${f(R.POKE_LEN.bounce)}, ${f(R.POKE_LEN.nod)} }; /* spin bounce nod */`);
const sp = Object.keys(SPRINGS0);
L.push(`enum { ${sp.map((k) => "SP_" + k).join(", ")}, SP_COUNT };`);
L.push(`static const float SPRING_DEF[SP_COUNT][3] = { ${sp.map((k) => `{${f(SPRINGS0[k].x, 4)},${f(SPRINGS0[k].freq, 4)},${f(SPRINGS0[k].damp, 4)}}`).join(", ")} }; /* x0 freq damp */`);
L.push(`static const signed char SPRING_CH[SP_COUNT] = { ${sp.map((k) => (chans.includes(k) ? "CH_" + k : "-1")).join(", ")} }; /* pose channel snapSprings copies, -1 none */`);
L.push(`static const cpt BOOK_TOP[] = { ${pts(R.BOOK_TOP)} };`);
L.push(`static const cpt BOOK_SIL[] = { ${pts(R.BOOK_SIL)} };`);
L.push(`static const cpt BOOK_LINES[][2] = { ${R.BOOK_LINES.map((l) => `{${pts(l, 2)}}`).join(",")} };`, "");

L.push(`static const cpt G_PANEL[] = { ${pts(R.PANEL)} };`);
R.EYE.forEach((e, k) => {
  L.push(`static const cpt G_EYE${k}_DISC[] = { ${pts(e.disc)} };`);
  L.push(`static const cpt G_EYE${k}_SOCK[] = { ${pts(e.sock)} };`);
  L.push(`static const cpt G_EYE${k}_PUP[] = { ${pts(e.pup)} };`);
});
L.push(`static const ceye G_EYES[2] = { ${R.EYE.map((e, k) => `{{${f(e.c[0])},${f(e.c[1])}}, G_EYE${k}_DISC, ${e.disc.length}, G_EYE${k}_SOCK, ${e.sock.length}, G_EYE${k}_PUP, ${e.pup.length}}`).join(", ")} };`, "");

const shape = (name, d, seg, dp) => {
  const cs = flatten(d, seg);
  cs.forEach((c, k) => L.push(`static const cpt S_${name}_${k}[] = { ${pts(c.pts, dp)} };`));
  L.push(`static const ccontour S_${name}[] = { ${cs.map((c, k) => `{S_${name}_${k},${c.pts.length},${c.closed ? 1 : 0}}`).join(", ")} };`);
  L.push(`#define S_${name}_N ${cs.length}`);
};
for (const [name, [d, seg]] of Object.entries(SHAPES)) shape(name, d, seg, seg < 1 ? 3 : 1);
LOGO.forEach((p, k) => shape("LOGO" + k, p.d, 1.5, 2));
L.push(`static const clogo S_LOGO[] = { ${LOGO.map((p, k) => `{S_LOGO${k},S_LOGO${k}_N,0x${p.fill.toString(16).padStart(6, "0")}}`).join(", ")} };`);
L.push(`#define S_LOGO_N ${LOGO.length}`);

fs.mkdirSync(path.join(root, "components/citra"), { recursive: true });
fs.writeFileSync(path.join(root, "components/citra/citra_data.h"), L.join("\n") + "\n");

// Oracle for tests/host.c: evalClip samples straight from the page's JS.
const O = [];
for (const name of clipNames) {
  const len = R.CLIPS[name].length;
  for (const t of [0, len * 0.37, len * 0.81, len * 1.3]) {
    const pose = R.evalClip(name, t);
    for (const ch of chans) O.push(`{CLIP_${name},CH_${ch},${f(t, 5)},${f(pose[ch], 5)}}`);
  }
}
fs.mkdirSync(path.join(root, "tests"), { recursive: true });
fs.writeFileSync(path.join(root, "tests/oracle.h"),
  "// GENERATED by tools/gen_citra_data.mjs - evalClip() samples from the rig page.\n"
  + `static const struct { int clip, ch; float t, v; } ORACLE[] = {\n  ${O.join(",\n  ")}\n};\n`);
console.log(`wrote citra_data.h: ${clipNames.length} clips, ${tracks.length} tracks, ${keys.length} keys, ${Object.keys(SHAPES).length + LOGO.length} shapes`);
