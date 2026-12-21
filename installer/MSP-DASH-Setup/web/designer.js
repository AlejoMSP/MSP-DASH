// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// designer.js - the cluster designer (Live > Cluster): each round hole gets a number (renamable), a physical screen and
// that screen's pages, built here TunerStudio style and pushed to the screen. Right-click a round hole: its properties
// window (screen, slot, pages, layout, and per cell: output channel, style, title, units, digits, limits, angles,
// smoothing, icon, colours, tick marks, copy to another part/page/hole). Gauge angles are a sweep centred on a direction,
// so the arc stays level as it widens. Click a hole: its next page (and the screen's too, when it is online). Also: test-value sliders, colour
// themes for every hole, Edit / Preview, and an A to E speed grade from the screen's own fps.
// Saved per cluster on this PC with the mock-up (mock.json: { __v: 2, fills, design }).
"use strict";

let DESIGN = { pageCap: 4, theme: -1, holes: {} };
const SLIDE = {};                 // signal id -> a test value from the sliders (wins over live data in the previews)
let clPreview = false;            // Preview: the cluster as in the car (no labels, outlines or palette)
const SCRFPS = {};                // screen name -> { fps, busy, at } from its /status.json
const STYLES = [[-1, "Off (empty)"], [0, "Dial"], [2, "Half moon"], [1, "Big number"], [4, "Bar"], [3, "Trend graph"]];
const LAYOUT_NAMES = ["1 gauge", "2 stacked", "1 on top + 2 below", "2 x 2"];
const SLOTS = ["Left", "Center", "Right", "Single"];
const VSIZES = [14, 28, 36, 48, 64, 80, 96, 120];
const ISIZES = [[0, "Auto (follows the title)"], [14, "14 px"], [20, "20 px"], [28, "28 px"], [36, "36 px"], [48, "48 px"]];
const IPOS = [[0, "Left of the title"], [1, "Above the title"], [2, "Instead of the title"]];
const TSIZES = [[14, "14 small"], [28, "28 medium"], [36, "36 large"]];
// The icon a channel gets when you pick it (Material Design Icons names, as in gauge_icons.h). RPM, throttle and G: none.
const CH_ICON = { 2: "coolant-temperature", 3: "car-turbocharger", 4: "smoke", 5: "oil", 6: "oil-temperature", 7: "fuel", 8: "gas-station-outline",
  10: "car-battery", 20: "thermometer-high", 21: "thermometer", 22: "thermometer", 23: "water-percent", 24: "gas-station", 25: "speedometer",
  26: "crosshairs-gps", 27: "crosshairs-gps", 48: "steering", 50: "car-shift-pattern" };
function icons() { try { return BUILTIN.eval("ICONS"); } catch (x) { return [["None", "", ""]]; } }
function iconOf(sig) { const n = CH_ICON[sig]; return n ? Math.max(0, icons().findIndex(ic => ic[2] === n)) : 0; }
const iconSvgApp = (i, px) => { const ic = icons()[i]; return ic && ic[1] ? `<svg viewBox="0 0 24 24" width="${px}" height="${px}"><path d="${ic[1]}" fill="currentColor"/></svg>` : `<span style="font-size:${Math.round(px / 2)}px">none</span>`; };
// Gauge angles: the screens keep start and end; here the arc is a sweep centred on a direction (0 = straight up),
// so a wider sweep grows both ends evenly and the arc stays level.
const sweepOf = c => { let s = ((Number(c.end_deg) - Number(c.start_deg)) % 360 + 360) % 360; return s === 0 ? 360 : s; };
const rotOf = c => { const m = ((Math.round(Number(c.start_deg) + sweepOf(c) / 2) % 360) + 360) % 360; return m > 180 ? m - 360 : m; };
function setArc(c, rot, sw) {   // compass degrees, as the screens use them: 0 = straight up, clockwise. rot: - left, + right
  sw = Math.max(30, Math.min(360, Math.round(sw))); rot = Math.max(-180, Math.min(180, Math.round(rot)));
  c.start_deg = ((Math.round(rot - sw / 2)) % 360 + 360) % 360; c.end_deg = (c.start_deg + sw) % 360;
}

const dHole = id => DESIGN.holes[id] || (DESIGN.holes[id] = {});
const dHas = id => { const d = DESIGN.holes[id]; return !!(d && d.screen && Array.isArray(d.pages)); };
const clone = o => JSON.parse(JSON.stringify(o));
const scrBoards = () => ST.boards.filter(b => b.kind === "screen");
const boardOf = d => scrBoards().find(b => b.name === d.screen);

// ---- loading and saving with the mock-up (cluster.js clOpen / clSaveMock) ----
function designLoad(raw) {   // raw: the parsed mock.json; returns the mock-up fills
  DESIGN = { pageCap: 4, theme: -1, holes: {} };
  if (raw && raw.__v === 2) {
    if (raw.design) Object.assign(DESIGN, raw.design);
    if (!(DESIGN.fix >= 1)) {   // once: half moons from the first designer (tilted or narrow arcs) go back to the standard 270 to 90
      for (const d of Object.values(DESIGN.holes)) if (d && d.pages) for (const pg of d.pages) for (const c of (pg.cells || []))
        if (c && c.enabled && Number(c.gauge_type) === 2 && (Number(c.start_deg) !== 270 || Number(c.end_deg) !== 90)) { c.start_deg = 270; c.end_deg = 90; d.dirty = true; }
      DESIGN.fix = 1;
    }
    return raw.fills || {};
  }
  return raw || {};
}
function designBlob() { return JSON.stringify({ __v: 2, fills: MOCK, design: DESIGN }); }

// ---- hole numbers: round gauge holes 1, 2, 3 ... from left to right; a label you type wins ----
function holeNumbers() {
  const m = {};
  if (CL) CL.holes.filter(h => h.kind === "gauge").sort((a, b) => a.x - b.x || a.y - b.y).forEach((h, i) => m[h.id] = String(i + 1));
  return m;
}
function holeLabel(h) { const d = DESIGN.holes[h.id]; return (d && d.label) || holeNumbers()[h.id] || ""; }

// ---- values for the previews: live data, with the sliders' test values on top ----
function previewVals() {
  const has = Object.keys(SLIDE).length;
  if (!has) return liveOn ? (LIVE || {}) : null;
  return Object.assign({}, liveOn ? (LIVE || {}) : {}, SLIDE);
}

// ---- drawing a designed hole: the app's own copy of the screens' drawing code (gauges-builtin.html) ----
function designPageBody(p) {
  const w = BUILTIN;
  if (!p) return "";
  if (Number(p.kind) === 1) return lampsSvg(p);
  if (!(w && typeof w.previewSvg === "function" && typeof w.cellRect === "function"))
    return `<text x="233" y="233" fill="#777" font-size="22" text-anchor="middle" font-family="sans-serif">loading...</text>`;
  try { w.PREVIEW_LIVE = previewVals(); } catch (x) { }
  const L = Number(p.layout) || 0, n = [1, 2, 3, 4][L] || 1, cells = p.cells || [];
  let body = "";
  for (let ci = 0; ci < n; ci++) {
    const [x, y, cw, ch] = w.cellRect(L, ci), c = cells[ci];
    let inner = `<rect width="${cw}" height="${ch}" fill="#000"/>`;
    if (c && c.enabled) try { inner = w.previewSvg(c, L, ci, true, L === 1 ? cells[1 - ci] : null); } catch (x) { }
    body += `<g transform="translate(${x},${y})">${inner}</g>`;
  }
  return body;
}
function designSvg(h, p, idSuffix) {
  const cid = "d-" + h.id + (idSuffix || "");
  return `<svg viewBox="0 0 466 466"><defs><clipPath id="${cid}"><circle cx="233" cy="233" r="233"/></clipPath></defs><g clip-path="url(#${cid})"><rect width="466" height="466" fill="#000"/>${designPageBody(p)}</g></svg>`;
}
function designHoleSvg(h) { const d = DESIGN.holes[h.id]; return designSvg(h, d.pages[d.page || 0]); }

// ---- the speed grade: the screen's own fps when it reports one, else an estimate from what the page draws ----
function gradeOfFps(f) { return f >= 50 ? "A" : f >= 40 ? "B" : f >= 30 ? "C" : f >= 20 ? "D" : "E"; }
function pageCost(p) {
  if (!p || Number(p.kind) === 1) return 1;
  const n = [1, 2, 3, 4][Number(p.layout) || 0] || 1;
  let s = 0;
  for (let i = 0; i < n; i++) {
    const c = (p.cells || [])[i]; if (!c || !c.enabled) continue;
    const t = Number(c.gauge_type) || 0, hz = Math.max(1, Number(c.refresh_hz) || 10) / 10;
    if (t === 0 || t === 2) s += (2 + (Number(c.tick_count) || 26) / 40 + (c.needle_glow ? 1 : 0) + (c.peak_hold ? 0.5 : 0)) * hz;
    else if (t === 3) s += 3;
    else s += 1 * hz;
  }
  return s;
}
function gradeOfCost(s) { return s <= 3 ? "A" : s <= 5 ? "B" : s <= 7 ? "C" : s <= 9 ? "D" : "E"; }
function holeGrade(id) {
  const d = DESIGN.holes[id]; if (!dHas(id)) return null;
  const f = SCRFPS[d.screen];
  if (f && Date.now() - f.at < 8000 && typeof f.fps === "number") return { g: gradeOfFps(f.fps), t: f.fps + " fps on " + d.screen + (typeof f.busy === "number" ? ", " + f.busy + "% busy" : "") };
  const g = gradeOfCost(pageCost(d.pages[d.page || 0]));
  return { g, t: "estimate from what this page draws (the screen is not reporting its fps)" };
}
setInterval(async () => {   // the fps of each screen in a hole, while the cluster is on show
  if (!CL || !clView()) return;
  for (const d of Object.values(DESIGN.holes)) {
    const b = d && d.screen && boardOf(d); if (!b || !ONLINE[b.key]) continue;
    try { const j = JSON.parse((await call("http", { ip: b.ip, path: "/status.json", timeout: 2 })).text); SCRFPS[d.screen] = { fps: j.fps, busy: j.lvgl_busy, at: Date.now() }; } catch (x) { }
  }
  designBadges();
}, 2000);

// ---- the badges over the holes: number or name, screen, page, not pushed, grade ----
function designBadges() {
  const st = $("clStage"); if (!st || !CL) return;
  let lay = st.querySelector(".cl-badges");
  if (!lay) { lay = document.createElement("div"); lay.className = "cl-badges"; st.appendChild(lay); }
  if (clPreview) { lay.innerHTML = ""; return; }
  lay.innerHTML = CL.holes.filter(h => h.kind === "gauge").map(h => {
    const d = DESIGN.holes[h.id] || {}, gr = holeGrade(h.id), on = d.screen && boardOf(d) && ONLINE[boardOf(d).key];
    const sub = d.screen ? `${esc(d.screen)}${on ? "" : " (offline)"} · page ${(d.page || 0) + 1}/${d.pages.length}${d.dirty ? ` · <b class="edited">not pushed</b>` : ""}` : `<span class="sub">right-click to set up</span>`;
    return `<div class="cl-badge" style="left:${pct(h.x, CL.width)};top:${pct(h.y - h.r, CL.height)}"><span class="num">${esc(holeLabel(h))}</span>` +
      (gr ? `<span class="grade g${gr.g}" title="${esc(gr.t)}">${gr.g}</span>` : "") + `<div class="bsub">${sub}</div></div>`;
  }).join("");
}

// ---- assigning a screen: its pages come into the hole (from the screen when online, else from the app's copy) ----
async function readScreenPages(b) {
  if (ONLINE[b.key]) {
    const r = await call("http", { ip: b.ip, path: "/gauges.json", timeout: 5 });
    if (r.status !== 200) throw new Error(b.name + " said " + r.status);
    return JSON.parse(r.text);
  }
  const r = await fetch("copy/" + encodeURIComponent(b.key) + "/gauges.json");
  if (!r.ok) throw new Error(b.name + " is offline and has no copy yet: Pull it on the Backup tab first.");
  return r.json();
}
async function assignScreen(id, name, page) {
  const d = dHole(id);
  if (!name) { delete d.screen; delete d.pages; delete d.page; delete d.dirty; return; }
  const b = scrBoards().find(x => x.name === name); if (!b) throw new Error("No screen called " + name);
  for (const [oid, od] of Object.entries(DESIGN.holes)) if (oid !== id && od.screen === name) { delete od.screen; delete od.pages; delete od.page; delete od.dirty; }   // one hole per screen
  const pages = await readScreenPages(b);
  d.screen = name; d.pages = Array.isArray(pages) ? pages : []; d.page = Math.min(page || 0, Math.max(0, d.pages.length - 1)); d.dirty = false;
  if (!d.pages.length) { d.pages = [blankPage()]; d.dirty = true; }
}
function blankPage() { return { enabled: true, layout: 0, cells: [mkCell(1)] }; }

// ---- a new cell for a channel: the channel's own scale (the templates), caption, digits. RPM reads in thousands ----
function mkCell(sig) {
  const c = newCell(sig);
  c.icon = iconOf(sig);   // the channel's own icon (none for RPM, throttle and G); change it in the Icon section
  if (sig === 1) {   // RPM: 0 to 8 (x1000), numbers 1, 2, 3 ... on the dial, red from 7
    Object.assign(c, { value_divisor: 1000, min: 0, max: 8, rest: 0, caption: "RPM x1000", decimals: 1, tick_count: 41, major_nth: 5, high_crit_on: true, high_crit: 7, warning_threshold: 7 });
  }
  return c;
}
function applyChannel(c, sig) {
  const keep = { gauge_type: c.gauge_type, bar_dir: c.bar_dir, needle_color: c.needle_color, tick_color: c.tick_color, bg_color: c.bg_color, show_value: c.show_value, smooth_ms: c.smooth_ms, value_font_size: c.value_font_size,
    icon_pos: c.icon_pos, icon_size: c.icon_size, caption_on_face: c.caption_on_face, tick_font_size: c.tick_font_size };
  const n = mkCell(sig);
  Object.assign(c, n, keep);
  const half = Number(c.gauge_type) === 2;
  if (DEF) [c.start_deg, c.end_deg] = DEF.dial[half ? "half" : "full"];
  c.units = (BUILTIN && BUILTIN.eval && (() => { try { return BUILTIN.eval("SIGNAL_UNITS")[sig] || ""; } catch (x) { return ""; } })()) || "";
  if (sig === 1) c.units = "";
}

// ---- push: the hole's pages go onto the screen as its first pages; pages it has beyond them stay ----
async function pushHole(id, quiet) {
  const d = DESIGN.holes[id]; if (!dHas(id)) return false;
  const b = boardOf(d);
  if (!b || !ONLINE[b.key]) { if (!quiet) toast(d.screen + " is offline: push it when it is back.", true); return false; }
  const r0 = await call("http", { ip: b.ip, path: "/gauges.json", timeout: 5 });
  if (r0.status !== 200) throw new Error(b.name + " said " + r0.status);
  const now = JSON.parse(r0.text), out = d.pages.map(p => clone(p)).concat(now.slice(d.pages.length));
  if ((b.build || 0) < 280 && d.pages.some(p => (p.cells || []).some(c => c.enabled && Number(c.gauge_type) === 4)))
    toast(b.name + " runs build " + b.build + ": bars need screens 280 and show as dials until you flash it.", true);
  const r = await call("http", { ip: b.ip, path: "/gauges", method: "POST", body: JSON.stringify(out), headers: { "Content-Type": "application/json" }, timeout: 15 });
  if (r.status !== 200) throw new Error(r.text || (b.name + " said " + r.status));
  d.dirty = false; clSaveMock();
  try { setState(await call("pull", { key: b.key })); } catch (x) { }   // the app's copy follows
  // A screen builds its pages only at start-up, so restart it (as its own Save & Reboot does) and wait for it
  if (!quiet) toast("Pushed " + d.pages.length + " page" + (d.pages.length === 1 ? "" : "s") + " to " + b.name + ". Restarting it...");
  const back = await restartScreen(b);
  if (!quiet) toast(back ? b.name + " restarted and shows the new pages." : b.name + " has the new pages but did not come back in 45 s. Check its power.", !back);
  designBadges();
  return back ? true : "slow";
}
async function restartScreen(b) {   // true once the screen answers again after going down
  try { await call("http", { ip: b.ip, path: "/reboot", method: "POST", body: "", headers: { "X-MSP": "1" }, timeout: 4 }); } catch (x) { }
  const end = Date.now() + 45000; let down = false;
  while (Date.now() < end) {
    await new Promise(r => setTimeout(r, 1500));
    try { const r = await call("http", { ip: b.ip, path: "/status.json", timeout: 2 }); if (r.status === 200 && down) return true; } catch (x) { down = true; }
  }
  return false;
}
async function pushAll() {
  const ids = Object.keys(DESIGN.holes).filter(dHas);
  if (!ids.length) { toast("No hole has a screen yet: right-click a round hole.", true); return; }
  let ok = 0, slow = [], off = [];
  toast("Pushing to " + ids.length + " screen" + (ids.length === 1 ? "" : "s") + " and restarting them...");
  await Promise.all(ids.map(async id => {   // each screen restarts to show its pages, all at the same time
    const name = DESIGN.holes[id].screen;
    try { const r = await pushHole(id, true); if (r === true) ok++; else if (r === "slow") slow.push(name); else off.push(name); }
    catch (x) { off.push(name + " (" + x.message + ")"); }
  }));
  toast("Pushed and restarted " + ok + " of " + ids.length + " screens." + (slow.length ? " Not back yet: " + slow.join(", ") + "." : "") + (off.length ? " Not pushed: " + off.join(", ") + "." : ""), ok < ids.length);
}

// ---- click a hole: its next page, on the screen too when it is online ----
async function flipHole(id) {
  const d = DESIGN.holes[id]; if (!dHas(id) || d.pages.length < 2) return;
  d.page = ((d.page || 0) + 1) % d.pages.length; clSaveMock(); clFrame(true); designBadges();
  const b = boardOf(d);
  if (b && ONLINE[b.key] && !d.dirty) try { await call("http", { ip: b.ip, path: "/page-nav", method: "POST", body: "page=" + (d.page + 1), headers: { "Content-Type": "application/x-www-form-urlencoded" } }); } catch (x) { }
}

// ---- the screen's slot (Left / Center / Right / Single) is its name: the hub's buttons find screens by it ----
async function setSlot(b, slot) {
  if (!ONLINE[b.key]) throw new Error(b.name + " is offline.");
  const other = scrBoards().find(x => x.name === slot && x.key !== b.key);
  const setName = async (bd, n) => { const r = await call("http", { ip: bd.ip, path: "/name?set=" + encodeURIComponent(n), timeout: 5 }); if (r.status !== 200) throw new Error(bd.name + " said " + r.status); };
  await setName(b, slot);
  if (other && ONLINE[other.key]) await setName(other, b.name);   // a swap: the other screen takes this one's old slot
  const rename = (from, to) => { for (const d of Object.values(DESIGN.holes)) if (d.screen === from) d.screen = to; if (SCRFPS[from]) { SCRFPS[to] = SCRFPS[from]; delete SCRFPS[from]; } };
  const old = b.name;
  rename(slot, "\u0000"); rename(old, slot); if (other) rename("\u0000", old);
  await call("forget", { key: b.key }); if (other) await call("forget", { key: other.key });
  setState(await call("scan"));
  for (const n of [slot, other ? old : null]) { const nb = n && scrBoards().find(x => x.name === n); if (nb) try { setState(await call("pull", { key: nb.key })); } catch (x) { } }
  clSaveMock();
  return other ? `${slot} and ${old} swapped.` : `${old} is now ${slot}.`;
}

// ---- the properties window (right-click a round hole) ----
async function holeProps(h) {
  const d0 = DESIGN.holes[h.id] || {};
  const W = { label: d0.label || "", screen: d0.screen || "", pages: d0.pages ? clone(d0.pages) : null, page: d0.page || 0, cell: 0, dirty: !!d0.dirty };
  const box = document.createElement("div"); box.className = "modal"; box.style.zIndex = 105;
  box.innerHTML = `<div class="box hp"><h2>Hole ${esc(holeNumbers()[h.id] || "")}</h2><div class="hpbody"></div>
    <div class="row end"><button data-k="clear">Clear this hole</button><span class="grow"></span><button data-k="push" class="primary">Push to screen</button><button data-k="cancel">Cancel</button><button data-k="ok" class="primary">OK</button></div></div>`;
  document.body.appendChild(box);
  const body = box.querySelector(".hpbody");
  const P = () => W.pages && W.pages[W.page];
  const C = () => { const p = P(); return p && p.cells && p.cells[W.cell]; };
  const mark = () => { W.dirty = true; };
  const sel = (k, opts, v, extra) => `<select data-f="${k}" ${extra || ""}>${opts.map(([val, n]) => `<option value="${esc(val)}"${String(val) === String(v) ? " selected" : ""}>${esc(n)}</option>`).join("")}</select>`;
  const num = (k, v, extra) => `<input data-f="${k}" type="number" step="any" value="${esc(v)}" ${extra || ""}>`;
  const hexOf = v => "#" + ((Number(v) >>> 0) & 0xFFFFFF).toString(16).padStart(6, "0");
  const iconGrid = (cur, q) => {
    q = String(q || "").trim().toLowerCase();
    return icons().map((ic, i) => [ic, i]).filter(([ic, i]) => !q || i === 0 || (ic[0] + " " + ic[2]).toLowerCase().includes(q))
      .map(([ic, i]) => `<button data-icon="${i}" class="${i === cur ? "on" : ""}" title="${esc(ic[0])}">${iconSvgApp(i, 22)}</button>`).join("");
  };
  // Copy targets: this hole or another hole with a screen; its pages; the parts of that page's layout
  W.cp = { hole: h.id, page: 0, cell: 0 };
  const cpPages = () => W.cp.hole === h.id ? W.pages : ((DESIGN.holes[W.cp.hole] || {}).pages || []);
  const copyHoles = () => [[h.id, "This hole"]].concat(Object.keys(DESIGN.holes).filter(id => id !== h.id && dHas(id)).map(id => [id, "Hole " + (DESIGN.holes[id].label || holeNumbers()[id] || id) + " (" + DESIGN.holes[id].screen + ")"]));
  const copyPages = () => (cpPages() || []).map((pg, i) => pg.name || "Page " + (i + 1));
  const copyCells = () => { const pg = (cpPages() || [])[W.cp.page]; if (!pg || Number(pg.kind) === 1) return []; return Array.from({ length: [1, 2, 3, 4][Number(pg.layout) || 0] }, (_, i) => "Part " + (i + 1)); };
  const zone = (k, name, c) => `<label>${name}${num(k, c[k + "_on"] ? c[k] : "", 'placeholder="off"')}</label>`;

  function render() {
    const scr = scrBoards(), p = P(), c = C(), b = scr.find(x => x.name === W.screen);
    let html = `<div class="hptop">
      <label>Name ${`<input data-f="label" value="${esc(W.label)}" placeholder="${esc(holeNumbers()[h.id] || "")}" maxlength="16">`}</label>
      <label>Screen ${sel("screen", [["", "None (mock-up only)"]].concat(scr.map(x => [x.name, x.name + (ONLINE[x.key] ? "" : " (offline)")])), W.screen)}</label>
      ${b ? `<label title="The screen's slot is its name. The hub's buttons (Next page on Left, Center or Right) find screens by it.">Slot ${sel("slot", SLOTS.map(s => [s, s]).concat(SLOTS.includes(b.name) ? [] : [[b.name, b.name + " (custom)"]]), b.name)}</label>` : ""}
      </div>`;
    if (!W.screen) {
      html += `<p class="note">Pick the screen that sits in this hole. Its pages come in, you change them here, and Push sends them back.</p>`;
      body.innerHTML = html; return;
    }
    if (!W.pages) { body.innerHTML = html + `<p class="note">Reading ${esc(W.screen)}...</p>`; return; }
    html += `<div class="hptabs">${W.pages.map((pg, i) => `<button data-page="${i}" class="${i === W.page ? "on" : ""}">${esc(pg.name || "Page " + (i + 1))}</button>`).join("")}
      <button data-k="addpage" ${W.pages.length >= DESIGN.pageCap ? `disabled title="Up to ${DESIGN.pageCap} pages (Pages per screen, on the toolbar)"` : ""}>+ Page</button>
      <button data-k="delpage" ${W.pages.length < 2 ? "disabled" : ""}>Delete page</button></div>`;
    if (Number(p.kind) === 1) {
      html += `<div class="hpgrid"><div class="hpprev">${designSvg(h, p, "-w")}</div><div><p class="note">A page of warning lamps. Change its lamps on the screen's own page; here you can rename it, move it or delete it.</p>
        <label>Page name <input data-f="pname" value="${esc(p.name || "")}" maxlength="15"></label></div></div>`;
      body.innerHTML = html; return;
    }
    const L = Number(p.layout) || 0, n = [1, 2, 3, 4][L];
    const cellBoxes = BUILTIN && BUILTIN.cellRect ? Array.from({ length: n }, (_, i) => { const [x, y, w, hh] = BUILTIN.cellRect(L, i); return `<rect data-cell="${i}" x="${x + 3}" y="${y + 3}" width="${w - 6}" height="${hh - 6}" fill="transparent" stroke="${i === W.cell ? "#00dcff" : "#ffffff30"}" stroke-width="${i === W.cell ? 6 : 2}" style="cursor:pointer"/>`; }).join("") : "";
    const t = c && c.enabled ? Number(c.gauge_type) || 0 : -1, dial = t === 0 || t === 2;
    html += `<div class="hpgrid"><div class="hpprev"><svg viewBox="0 0 466 466"><defs><clipPath id="hpc"><circle cx="233" cy="233" r="233"/></clipPath></defs><g clip-path="url(#hpc)"><rect width="466" height="466" fill="#000"/>${designPageBody(p)}${cellBoxes}</g></svg>
        <p class="sub">Click a part of the screen to change it.</p></div>
      <div class="hpform">
        <div class="two"><label>Page name <input data-f="pname" value="${esc(p.name || "")}" maxlength="15" placeholder="Page ${W.page + 1}"></label>
        <label>Layout ${sel("layout", LAYOUT_NAMES.map((x, i) => [i, x]), L)}</label></div>
        <fieldset><legend>Part ${W.cell + 1}: output channel</legend>
          <div class="two"><label>Output channel ${sel("signal", Object.keys(NAMES).map(k => [k, NAMES[k]]), c ? c.signal : 1, t < 0 ? "disabled" : "")}</label>
          <label>Style ${sel("type", STYLES, t)}</label></div>
          ${t === 4 ? `<label>Bar ${sel("bar_dir", [[0, "Horizontal"], [1, "Vertical"]], c.bar_dir || 0)}</label>` : ""}
          ${b && (b.build || 0) < 280 && t === 4 ? `<p class="note warn">${esc(b.name)} runs build ${b.build}: bars need screens 280.</p>` : ""}
        </fieldset>
        ${t < 0 ? "" : `<fieldset><legend>Gauge text</legend>
          <div class="two"><label>Title ${`<input data-f="caption" value="${esc(c.caption)}" maxlength="15">`}</label><label>Units ${`<input data-f="units" value="${esc(c.units || "")}" maxlength="7">`}</label></div>
          <div class="two"><label>Digits ${sel("decimals", [[0, "0"], [1, "1"], [2, "2"]], c.decimals || 0)}</label><label>Number size ${sel("value_font_size", VSIZES.map(v => [v, v + " px"]), c.value_font_size || 28)}</label></div>
          ${t === 1 ? "" : `<label class="chk"><input type="checkbox" data-f="show_value"${c.show_value ? " checked" : ""}> Show the number</label>`}
        </fieldset>
        <fieldset><legend>Limits and thresholds</legend>
          <div class="two"><label>Minimum ${num("min", c.min)}</label><label>Maximum ${num("max", c.max)}</label></div>
          <div class="two">${zone("low_crit", "Low critical", c)}${zone("low_warn", "Low warning", c)}</div>
          <div class="two">${zone("high_warn", "High warning", c)}${zone("high_crit", "High critical", c)}</div>
          <p class="sub">Empty = off. Yellow from a warning, red from a critical value.</p>
        </fieldset>
        <fieldset><legend>Icon</legend>
          <div class="two"><label>Find <input data-f="isearch" placeholder="fuel, oil, temp..." value="${esc(W.isearch || "")}"></label>
          <div class="two"><label>Position ${sel("icon_pos", IPOS, c.icon_pos || 0, c.icon ? "" : "disabled")}</label><label>Size ${sel("icon_size", ISIZES, Number(c.icon_size) || 0, c.icon ? "" : "disabled")}</label></div></div>
          <div class="icgrid">${iconGrid(c.icon || 0, W.isearch)}</div>
        </fieldset>
        <fieldset><legend>Colours</legend>
          <div class="three"><label>Needle / bar <input type="color" data-f="needle_color" value="${hexOf(c.needle_color)}"></label>
          <label>Ticks and text <input type="color" data-f="tick_color" value="${hexOf(c.tick_color)}"></label>
          <label>Background <input type="color" data-f="bg_color" value="${hexOf(c.bg_color)}"></label></div>
        </fieldset>
        ${dial ? `<fieldset><legend>Gauge angles</legend>
          <label>Sweep (how wide the arc is) <input type="range" data-f="sweep" min="30" max="360" value="${sweepOf(c)}"> <b>${sweepOf(c)}</b></label>
          <label>Rotate (0 = level, centred on top) <input type="range" data-f="rot" min="-180" max="180" value="${rotOf(c)}"> <b>${rotOf(c)}</b></label>
          <div class="row"><button data-k="arcreset" class="small">Reset to standard (${t === 2 ? "270 to 90" : "225 to 135"})</button>
          ${t === 2 ? `<label class="chk"><input type="checkbox" data-f="caption_on_face"${c.caption_on_face ? " checked" : ""}> Title on the face (more room, bigger arc)</label>` : ""}</div>
          ${t === 2 && sweepOf(c) > 180 ? `<p class="sub">Over 180 the ends drop below the centre, so the arc gets smaller to fit. 180 is the widest.</p>` : ""}
          <div class="two"><label>Move X (px) ${num("dial_x", c.dial_x || 0)}</label><label>Move Y (px) ${num("dial_y", c.dial_y || 0)}</label></div>
        </fieldset>
        <fieldset><legend>Tick marks</legend>
          <div class="two"><label>Ticks ${num("tick_count", c.tick_count || 26, 'min="2" max="60" step="1"')}</label><label>Long tick every ${num("major_nth", c.major_nth || 5, 'min="1" max="60" step="1"')}</label></div>
          <div class="two"><label class="chk"><input type="checkbox" data-f="tick_nums"${Number(c.tick_font_size) === -1 ? "" : " checked"}> Show numbers</label>
          <label>Number size ${sel("tick_font_size", TSIZES, [14, 28, 36].includes(Number(c.tick_font_size)) ? Number(c.tick_font_size) : 28, Number(c.tick_font_size) === -1 ? "disabled" : "")}</label></div>
        </fieldset>` : ""}
        <fieldset><legend>Copy this part to</legend>
          <div class="three"><label>Hole ${sel("cp_hole", copyHoles(), W.cp.hole)}</label><label>Page ${sel("cp_page", copyPages().map((x, i) => [i, x]), W.cp.page)}</label><label>Part ${sel("cp_cell", copyCells().map((x, i) => [i, x]), W.cp.cell)}</label></div>
          <div class="row"><button data-k="copy" class="small">Copy</button><span class="sub">Overwrites that part. Another hole: push that hole to send it.</span></div>
        </fieldset>
        ${t === 3 ? "" : `<label>Smoothing <input type="range" data-f="smooth_ms" min="0" max="2000" step="50" value="${c.smooth_ms || 0}"> <b>${c.smooth_ms ? c.smooth_ms + " ms" : "off"}</b></label>`}`}
      </div></div>`;
    body.innerHTML = html;
  }
  const close = () => box.remove();
  const loadScreen = async name => {
    W.screen = name; W.pages = null; W.page = 0; W.cell = 0; render();
    if (!name) return;
    try { const b = scrBoards().find(x => x.name === name); const pg = await readScreenPages(b); W.pages = pg.length ? pg : [blankPage()]; W.dirty = !pg.length; }
    catch (x) { toast(x.message, true); W.screen = ""; }
    render();
  };
  box.addEventListener("click", async e => {
    const t = e.target, k = t.dataset && t.dataset.k;
    const cellEl = t.closest && t.closest("[data-cell]"); if (cellEl) { W.cell = Number(cellEl.dataset.cell); render(); return; }
    if (t.dataset && t.dataset.page !== undefined) { W.page = Number(t.dataset.page); W.cell = 0; render(); return; }
    if (k === "cancel") return close();
    const ib = t.closest && t.closest("[data-icon]");
    if (ib && C()) { const c = C(); c.icon = Number(ib.dataset.icon); mark(); render(); return; }
    if (k === "arcreset" && C()) { const c = C(); if (DEF) [c.start_deg, c.end_deg] = DEF.dial[Number(c.gauge_type) === 2 ? "half" : "full"]; mark(); render(); return; }
    if (k === "copy" && C()) {
      const pg = (cpPages() || [])[W.cp.page];
      if (!pg || Number(pg.kind) === 1) { toast("Pick a page of gauges to copy to.", true); return; }
      if (W.cp.hole === h.id && W.cp.page === W.page && W.cp.cell === W.cell) { toast("That is this part.", true); return; }
      pg.cells = pg.cells || []; pg.cells[W.cp.cell] = clone(C());
      if (W.cp.hole === h.id) mark();
      else { DESIGN.holes[W.cp.hole].dirty = true; clSaveMock(); clFrame(true); designBadges(); }
      toast("Copied to " + copyHoles().find(x => x[0] === W.cp.hole)[1] + ", " + copyPages()[W.cp.page] + ", part " + (W.cp.cell + 1) + ".");
      render(); return;
    }
    if (k === "addpage") { W.pages.push(blankPage()); W.page = W.pages.length - 1; W.cell = 0; mark(); render(); return; }
    if (k === "delpage") { W.pages.splice(W.page, 1); W.page = Math.max(0, W.page - 1); W.cell = 0; mark(); render(); return; }
    if (k === "clear") {
      delete DESIGN.holes[h.id]; delete MOCK[h.id]; clSaveMock(); clFrame(true); designBadges(); close(); return;
    }
    if (k === "ok" || k === "push") {
      const d = dHole(h.id);
      d.label = W.label.trim(); if (!d.label) delete d.label;
      if (W.screen && W.pages) {
        for (const [oid, od] of Object.entries(DESIGN.holes)) if (oid !== h.id && od.screen === W.screen) { delete od.screen; delete od.pages; delete od.page; delete od.dirty; }
        d.screen = W.screen; d.pages = W.pages; d.page = Math.min(W.page, W.pages.length - 1); d.dirty = W.dirty;
      } else { delete d.screen; delete d.pages; delete d.page; delete d.dirty; }
      clSaveMock(); clFrame(true); designBadges(); designSliders();
      if (k === "push") { t.disabled = true; t.textContent = "Pushing..."; try { await pushHole(h.id); } catch (x) { toast(x.message, true); t.disabled = false; t.textContent = "Push to screen"; return; } }
      close();
    }
  });
  box.addEventListener("change", async e => {
    const f = e.target.dataset && e.target.dataset.f; if (!f) return;
    const v = e.target.type === "checkbox" ? e.target.checked : e.target.value, p = P(), c = C();
    if (f === "label") { W.label = v; return; }
    if (f === "isearch") return;
    if (f === "cp_hole") { W.cp = { hole: v, page: 0, cell: 0 }; render(); return; }
    if (f === "cp_page") { W.cp.page = Number(v); W.cp.cell = 0; render(); return; }
    if (f === "cp_cell") { W.cp.cell = Number(v); return; }
    if (f === "screen") { await loadScreen(v); return; }
    if (f === "slot") {
      const b = scrBoards().find(x => x.name === W.screen); if (!b || v === b.name) return;
      if (!confirm(`Make ${b.name} the ${v} screen?` + (scrBoards().some(x => x.name === v) ? ` The screen that is ${v} now becomes ${b.name}.` : "") + " The hub's buttons follow the new names.")) { render(); return; }
      try { const msg = await setSlot(b, v); W.screen = v; toast(msg); } catch (x) { toast(x.message, true); }
      render(); return;
    }
    if (f === "pname") { p.name = String(v).trim(); mark(); render(); return; }
    if (f === "layout") {
      const L = Number(v), need = [1, 2, 3, 4][L];
      p.layout = L; p.cells = p.cells || [];
      for (let i = 0; i < need; i++) if (!p.cells[i]) p.cells[i] = Object.assign(mkCell(1), { enabled: false });
      if (L === 1) p.cells.slice(0, 2).forEach(cc => { if (cc.enabled && Number(cc.gauge_type) === 0) { cc.gauge_type = 2; [cc.start_deg, cc.end_deg] = DEF.dial.half; } });
      W.cell = Math.min(W.cell, need - 1); mark(); render(); return;
    }
    if (!c) return;
    mark();
    if (f === "type") {
      const t = Number(v);
      if (t < 0) c.enabled = false;
      else {
        if (!c.enabled) { Object.assign(c, mkCell(Number(c.signal) || 1)); c.enabled = true; }
        const wasHalf = Number(c.gauge_type) === 2; c.gauge_type = t;
        if ((t === 2) !== wasHalf && DEF) [c.start_deg, c.end_deg] = DEF.dial[t === 2 ? "half" : "full"];
        if (t === 1) c.show_value = true;
      }
    } else if (f === "signal") applyChannel(c, Number(v));
    else if (f === "bar_dir") c.bar_dir = Number(v);
    else if (f === "caption") c.caption = String(v).trim();
    else if (f === "units") c.units = String(v).trim();
    else if (f === "decimals" || f === "value_font_size" || f === "dial_x" || f === "dial_y") c[f] = Number(v) || 0;
    else if (f === "show_value") c.show_value = !!v;
    else if (f === "min" || f === "max") { const n = Number(v); if (isFinite(n)) c[f] = n; if (f === "min") c.rest = c.min; }
    else if (/^(low|high)_(warn|crit)$/.test(f)) { const s = String(v).trim(); c[f + "_on"] = s !== ""; c[f] = s === "" ? 0 : Number(s); if (f === "high_crit") { c.has_warning = s !== ""; c.warning_threshold = c[f]; c.warning_above = true; } }
    else if (f === "rot" || f === "sweep") setArc(c, f === "rot" ? Number(v) : rotOf(c), f === "sweep" ? Number(v) : sweepOf(c));
    else if (f === "smooth_ms") c.smooth_ms = Number(v) || 0;
    else if (f === "icon_pos" || f === "icon_size") c[f] = Number(v) || 0;
    else if (/_color$/.test(f)) c[f] = parseInt(String(v).slice(1), 16) || 0;
    else if (f === "caption_on_face") c.caption_on_face = !!v;
    else if (f === "tick_count") c.tick_count = Math.max(2, Math.min(60, Math.round(Number(v)) || 26));
    else if (f === "major_nth") c.major_nth = Math.max(1, Math.min(60, Math.round(Number(v)) || 5));
    else if (f === "tick_nums") c.tick_font_size = v ? 28 : -1;
    else if (f === "tick_font_size") c.tick_font_size = Number(v) || 28;
    if (c.max <= c.min) toast("Maximum must be above Minimum.", true);
    render();
  });
  box.addEventListener("input", e => {   // the sliders show their number while dragging; the icon search filters as you type
    const f = e.target.dataset && e.target.dataset.f;
    if (f === "isearch") { W.isearch = e.target.value; const g = box.querySelector(".icgrid"), c = C(); if (g && c) g.innerHTML = iconGrid(c.icon || 0, W.isearch); return; }
    if (!(f === "rot" || f === "sweep" || f === "smooth_ms")) return;
    const lab = e.target.nextElementSibling; if (lab) lab.textContent = f === "smooth_ms" ? (Number(e.target.value) ? e.target.value + " ms" : "off") : e.target.value;
  });
  render();
  if (W.screen && !W.pages) loadScreen(W.screen);
}

// ---- test values: a slider per channel shown in the cluster (Gauge.S style) ----
function usedSignals() {
  const s = new Set();
  for (const d of Object.values(DESIGN.holes)) if (d && d.pages) for (const p of d.pages) for (const c of (p.cells || [])) if (c && c.enabled) s.add(Number(c.signal));
  for (const a of Object.values(MOCK)) { if (a && a.type === "gauge" && a.cell) s.add(Number(a.cell.signal)); if (a && a.type === "readout") s.add(Number(a.sig)); }
  return [...s].filter(k => NAMES[k]).sort((a, b) => a - b);
}
function designSliders() {
  const el = $("clSliders"); if (!el) return;
  const sig = usedSignals();
  if (!sig.length || clPreview) { el.innerHTML = ""; return; }
  el.innerHTML = `<h3>Test values <button class="small" id="slClear" title="Back to live data">Clear</button></h3>` + sig.map(k => {
    const t = (DEF && DEF.templates[k]) || { min: 0, max: 100 }, v = SLIDE[k] !== undefined ? SLIDE[k] : (liveOn && LIVE && typeof LIVE[k] === "number" ? LIVE[k] : t.min);
    const step = (t.max - t.min) <= 30 ? 0.1 : 1;
    return `<label class="sl">${esc(NAMES[k])} <b>${SLIDE[k] !== undefined ? +(+v).toFixed(1) : "live"}</b><input type="range" data-sig="${k}" min="${t.min}" max="${t.max}" step="${step}" value="${v}"></label>`;
  }).join("");
}
document.addEventListener("input", e => {
  const k = e.target.dataset && e.target.dataset.sig; if (!k || !e.target.closest("#clSliders")) return;
  SLIDE[k] = Number(e.target.value); e.target.previousElementSibling.textContent = +(+e.target.value).toFixed(1); clFrame(true);
});
document.addEventListener("click", e => { if (e.target.id === "slClear") { for (const k of Object.keys(SLIDE)) delete SLIDE[k]; designSliders(); clFrame(true); } });

// ---- themes: one colour set for every gauge in every hole, ‹ › to flip through them ----
function themes() { try { return BUILTIN.eval("COLOR_PRESETS"); } catch (x) { return []; } }
function applyTheme(step) {
  const T = themes(); if (!T.length || !CL) return;
  DESIGN.theme = ((DESIGN.theme < 0 ? (step > 0 ? -1 : 0) : DESIGN.theme) + step + T.length) % T.length;
  const [name, needle, tick, bg] = T[DESIGN.theme];
  const paint = c => { if (c) { c.needle_color = needle; c.tick_color = tick; c.bg_color = bg; } };
  for (const d of Object.values(DESIGN.holes)) if (d && d.pages) { d.dirty = true; for (const p of d.pages) (p.cells || []).forEach(paint); }
  for (const a of Object.values(MOCK)) if (a && a.type === "gauge") paint(a.cell);
  $("clTheme").textContent = name.split(":")[0];
  clSaveMock(); clFrame(true); designBadges();
}

// ---- controls on the cluster toolbar ----
$("clThemePrev").addEventListener("click", () => applyTheme(-1));
$("clThemeNext").addEventListener("click", () => applyTheme(1));
$("clPushAll").addEventListener("click", pushAll);
$("clCap").addEventListener("change", () => { DESIGN.pageCap = Math.max(1, Math.min(8, Number($("clCap").value) || 4)); $("clCap").value = DESIGN.pageCap; clSaveMock(); });
document.querySelectorAll("#clMode button").forEach(b => b.addEventListener("click", () => {
  clPreview = b.dataset.mode === "preview";
  document.querySelectorAll("#clMode button").forEach(x => x.classList.toggle("on", x === b));
  $("view-cluster").classList.toggle("preview", clPreview);
  if (clPreview && clEdit) { $("clEdit").checked = false; $("clEdit").dispatchEvent(new Event("change")); }
  designBadges(); designSliders(); setTimeout(fitLive, 0);
}));
function designOpened() {   // cluster.js, after a cluster is opened
  $("clCap").value = DESIGN.pageCap || 4;
  const T = themes(); $("clTheme").textContent = DESIGN.theme >= 0 && T[DESIGN.theme] ? T[DESIGN.theme][0].split(":")[0] : "Theme";
  designBadges(); designSliders();
}
