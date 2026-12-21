// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// cluster.js - the Live tab's Cluster view: a car's gauge bezel (clusters/<id>/cluster.png, holes see-through) over
// the screens' pages, live. Right-click a round hole for its properties (designer.js: screen, pages, gauges, Push);
// click it for its next page. Drag a screen page onto a round hole (that screen then sits there), a readout onto a square
// hole, a lamp onto a small hole; right-click a square or small hole to empty it. "Edit holes": drag a hole to move it, mouse wheel to resize, right-click to
// remove, Add round / Add square. The mock-up and hole edits are kept per cluster on this PC (Bridge clsave).
"use strict";

// Signal ids: gauge_config.h SignalId
const SIGS = [
  [1, "RPM", 0], [25, "Speed (mph)", 0], [26, "GPS speed", 0], [50, "Gear", 0], [44, "Clock", 0], [2, "Coolant", 0], [4, "AFR", 1],
  [3, "Boost / MAP", 1], [5, "Oil pressure", 0], [6, "Oil temp", 0], [7, "Fuel pressure", 0], [24, "Fuel level", 0], [10, "Battery", 1],
  [9, "Throttle", 0], [21, "Intake temp", 0], [20, "EGT", 0], [22, "Cabin temp", 0], [8, "Ethanol %", 0], [45, "Lateral G", 2], [46, "Accel G", 2],
];
// Lamps: icon, colour when lit, and when it is lit. Turn signals have no input yet: they blink while the hub simulates.
const LAMPS = {
  turnL: { name: "Turn left", color: "#22c55e", on: v => LIVE_SIM && Math.floor(Date.now() / 4000) % 2 === 0 && Date.now() % 700 < 350 },
  turnR: { name: "Turn right", color: "#22c55e", on: v => LIVE_SIM && Math.floor(Date.now() / 4000) % 2 === 1 && Date.now() % 700 < 350 },
  high: { name: "High beam", color: "#3b82f6", on: v => false },
  cel: { name: "Check engine", color: "#f59e0b", on: v => v[14] > 0.5, text: "CHECK" },
  oil: { name: "Oil pressure", color: "#ef4444", on: v => typeof v[5] === "number" && v[5] < 10 && v[1] > 400, text: "OIL" },
  batt: { name: "Battery", color: "#ef4444", on: v => typeof v[10] === "number" && v[10] < 12, text: "BATT" },
  brake: { name: "Brake", color: "#ef4444", on: v => v[19] > 0.5, text: "BRAKE" },
  temp: { name: "Coolant hot", color: "#ef4444", on: v => v[2] > 220, text: "TEMP" },
  fan: { name: "Fan", color: "#38bdf8", on: v => v[17] > 0.5, text: "FAN" },
  rev: { name: "Rev limiter", color: "#ef4444", on: v => v[11] > 0.5, text: "REV" },
};
function lampIcon(k, lit) {
  const L = LAMPS[k], c = lit ? L.color : "#3a4150", bg = lit ? "#0b0f18" : "#07090f";
  let g;
  if (k === "turnL") g = `<polygon points="12,50 46,18 46,36 88,36 88,64 46,64 46,82" fill="${c}"/>`;
  else if (k === "turnR") g = `<polygon points="88,50 54,18 54,36 12,36 12,64 54,64 54,82" fill="${c}"/>`;
  else if (k === "high") g = `<path d="M52 24 Q88 24 88 50 Q88 76 52 76 Z" fill="${c}"/>` + [30, 42, 54, 66].map(y => `<rect x="12" y="${y}" width="32" height="6" rx="3" fill="${c}"/>`).join("");
  else g = `<text x="50" y="52" fill="${c}" font-size="${L.text.length > 4 ? 20 : 26}" font-weight="700" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${L.text}</text>`;
  return `<svg viewBox="0 0 100 100"><circle cx="50" cy="50" r="50" fill="${bg}"/>${g}</svg>`;
}
function readoutText(sig, v) {
  if (typeof v !== "number") return "--";
  if (sig === 44) { const h = Math.floor(v / 60) % 24, m = Math.floor(v % 60); return ((h + 11) % 12 + 1) + ":" + String(m).padStart(2, "0"); }
  if (sig === 50) return v < 0 ? "R" : v < 0.5 ? "N" : String(Math.round(v));
  const d = (SIGS.find(x => x[0] === sig) || [0, "", 0])[2];
  return v.toFixed(d);
}
function readoutSvg(a, w, h) {
  const v = (LIVE || {})[a.sig], label = (SIGS.find(x => x[0] === a.sig) || [0, ""])[1];
  const big = Math.min(h * 0.62, w / 3.2);
  return `<svg viewBox="0 0 ${w} ${h}" preserveAspectRatio="none"><rect width="${w}" height="${h}" fill="#04070d"/>` +
    `<text x="${w / 2}" y="${h * (h > w * 0.5 ? 0.45 : 0.55)}" fill="#e6f1ff" font-size="${big}" font-weight="700" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${esc(readoutText(a.sig, v))}</text>` +
    (h > w * 0.5 ? `<text x="${w / 2}" y="${h * 0.82}" fill="#5fd4ff" font-size="${Math.min(h * 0.14, w / 7)}" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${esc(label)}</text>` : "") + `</svg>`;
}

// ---- hole gauges: built here, drawn by the app's own copy of the screens' gauge editor (gauges-builtin.html, kept
// current by tests/host/check_app_copies.sh) from the factory cell and each signal's template scale (gauges-default.json)
const NAMES = { 1: "RPM", 2: "Coolant", 3: "Boost / MAP", 4: "AFR", 5: "Oil pressure", 6: "Oil temp", 7: "Fuel pressure", 8: "Ethanol %",
  9: "Throttle", 10: "Battery", 20: "EGT", 21: "Intake temp", 22: "Cabin temp", 23: "Humidity", 24: "Fuel level", 25: "Speed", 26: "GPS speed",
  27: "GPS satellites", 45: "Lateral G", 46: "Accel G", 47: "Vertical G", 48: "Yaw", 50: "Gear" };
const CAPS = { 1: "RPM", 2: "CLT", 3: "BOOST", 4: "AFR", 5: "OIL", 6: "OIL T", 7: "FUEL P", 8: "E%", 9: "TPS", 10: "BATT", 20: "EGT", 21: "IAT",
  22: "CABIN", 23: "HUM", 24: "FUEL", 25: "MPH", 26: "GPS", 27: "SATS", 45: "LAT G", 46: "G", 47: "VERT G", 48: "YAW", 50: "GEAR" };
let DEF = null, BUILTIN = null;
fetch("gauges-default.json").then(r => r.json()).then(j => { DEF = j; }).catch(() => {});
(() => { const f = document.createElement("iframe"); f.style.display = "none"; f.src = "gauges-builtin.html"; f.onload = () => { BUILTIN = f.contentWindow; clFrame(true); }; document.body.appendChild(f); })();
function newCell(sig) {
  const c = JSON.parse(JSON.stringify(DEF.pages[0].cells[0])), t = DEF.templates[sig] || { min: 0, max: 100 };
  Object.assign(c, { enabled: true, signal: sig, gauge_type: 0, min: t.min, max: t.max, rest: t.min, caption: CAPS[sig] || "", show_value: true,
    has_warning: t.warn !== undefined, warning_threshold: t.warn || 0, warning_above: !!t.above, high_crit_on: false, high_warn_on: false, low_warn_on: false, low_crit_on: false });
  [c.start_deg, c.end_deg] = DEF.dial.full;
  c.decimals = { 3: 1, 4: 1, 10: 1, 45: 2, 46: 2, 47: 2 }[sig] || 0;
  if (sig === 1) { c.tick_count = 41; c.major_nth = 5; c.high_crit_on = true; c.high_crit = t.warn || Math.round(t.max * 0.85); }
  return c;
}
function gaugeSvg(h, cell) {
  const w = BUILTIN;
  if (!(w && typeof w.previewSvg === "function")) return `<svg viewBox="0 0 466 466"><circle cx="233" cy="233" r="233" fill="#000"/><text x="233" y="233" fill="#777" font-size="26" text-anchor="middle" font-family="sans-serif">loading...</text></svg>`;
  let inner = "";
  try { w.PREVIEW_LIVE = previewVals(); inner = w.previewSvg(cell, 0, 0, true, null); } catch (x) { inner = ""; }
  return `<svg viewBox="0 0 466 466"><defs><clipPath id="c-${h.id}"><circle cx="233" cy="233" r="233"/></clipPath></defs><g clip-path="url(#c-${h.id})"><rect width="466" height="466" fill="#000"/>${inner}</g></svg>`;
}

// ---- state ----
let CL = null;            // { id, name, width, height, holes, base: [original holes] }
let MOCK = {};            // holeId -> { type: "page", key, page } | { type: "readout", sig } | { type: "lamp", icon }
let CLLIST = { remote: [], local: [] }, clEdit = false;
const clView = () => $("tab-live").classList.contains("on") && !$("view-cluster").classList.contains("hidden");
const holeBox = h => h.shape === "square" ? { x: h.x - h.w / 2, y: h.y - h.h / 2, w: h.w, h: h.h } : { x: h.x - h.r, y: h.y - h.r, w: 2 * h.r, h: 2 * h.r };
const pct = (v, of) => (v / of * 100) + "%";
const fits = (a, h) => a.type === "page" || a.type === "gauge" ? h.kind === "gauge" : a.type === "readout" ? h.kind === "readout" : h.kind === "lamp";

async function clLoadList(fetch) {
  try { CLLIST = await call("clusters", {}); } catch (x) { toast(x.message, true); }
  const sel = $("clPick"), cur = sel.value || (CL && CL.id) || "";
  const ids = new Map();
  for (const r of CLLIST.remote) ids.set(r.id, { id: r.id, name: r.name, local: false });
  for (const l of CLLIST.local) ids.set(l.id, Object.assign(ids.get(l.id) || {}, { id: l.id, name: l.name, local: true }));
  sel.innerHTML = [...ids.values()].map(c => `<option value="${esc(c.id)}">${esc(c.name)}${c.local ? "" : "  (not downloaded)"}</option>`).join("");
  if (!ids.size) sel.innerHTML = `<option value="">${CLLIST.online ? "No clusters yet" : "GitHub not reachable"}</option>`;
  if (ids.has(cur)) sel.value = cur;
  await clOpen(sel.value);
}
async function clOpen(id) {
  const l = CLLIST.local.find(x => x.id === id);
  $("clGet").textContent = l ? "Download again" : "Download";
  $("clDel").disabled = !l; $("clShare").disabled = !l; $("clGet").disabled = !CLLIST.remote.some(r => r.id === id); $("clEditWrap").style.display = l ? "" : "none"; $("clExport").disabled = !l;
  if (!l) { CL = null; MOCK = designLoad(null); $("clStage").innerHTML = `<p class="empty">${id ? "Click Download to get this cluster." : ""}</p>`; clPalette(); return; }
  try {
    const j = await (await fetch("clusters/" + encodeURIComponent(id) + "/cluster.json")).json();
    CL = { id, name: j.name, width: j.width, height: j.height, base: j.holes, holes: JSON.parse(JSON.stringify(j.holes)) };
    if (l.holes) try { CL.holes = JSON.parse(l.holes); } catch (x) { }
    MOCK = designLoad(null); if (l.mock) try { MOCK = designLoad(JSON.parse(l.mock)); } catch (x) { }
  } catch (x) { toast(x.message, true); return; }
  clBuild(); clPalette(); designOpened();
}

// ---- the stage: content under the bezel, the bezel, then a layer of hole targets on top ----
function clBuild() {
  const st = $("clStage"); st.innerHTML = "";
  if (!CL) return;
  st.innerHTML = `<div class="cl-content"></div><img class="cl-bezel" src="clusters/${encodeURIComponent(CL.id)}/cluster.png" draggable="false"><div class="cl-targets"></div>`;
  st.classList.toggle("editing", clEdit);
  fitLive();
  const tg = st.querySelector(".cl-targets");
  for (const h of CL.holes) {
    const b = holeBox(h), d = document.createElement("div");
    d.className = "cl-hole " + h.kind + (h.shape === "round" ? " round" : "");
    d.dataset.id = h.id;
    Object.assign(d.style, { left: pct(b.x, CL.width), top: pct(b.y, CL.height), width: pct(b.w, CL.width), height: pct(b.h, CL.height) });
    d.title = h.kind === "gauge" ? "Round hole: right-click for its screen and gauges, click for the next page" : h.kind === "readout" ? "Square hole: drop a readout here" : "Lamp hole: drop a lamp here";
    d.addEventListener("dragover", e => { if (!clEdit) { e.preventDefault(); d.classList.add("over"); } });
    d.addEventListener("dragleave", () => d.classList.remove("over"));
    d.addEventListener("drop", e => {
      e.preventDefault(); d.classList.remove("over");
      let a; try { a = JSON.parse(e.dataTransfer.getData("text/plain")); } catch (x) { return; }
      if (!fits(a, h)) { toast(h.kind === "gauge" ? "Round holes take screen pages." : h.kind === "readout" ? "Square holes take readouts." : "Small holes take lamps.", true); return; }
      if (a.type === "page" && h.kind === "gauge") {   // a screen's page: that screen now sits in this hole, showing that page
        const s = SCR[a.key];
        if (s) { assignScreen(h.id, s.b.name, a.page).then(() => { delete MOCK[h.id]; clSaveMock(); clFrame(true); designBadges(); designSliders(); }).catch(x => toast(x.message, true)); return; }
      }
      if (a.type === "gauge" && !a.cell) { if (!DEF) { toast("Still loading, try again.", true); return; } a = { type: "gauge", cell: mkCell(a.sig) }; }
      if (a.type === "gauge" && dHas(h.id)) {   // a new gauge onto a hole with a screen: the page on show becomes that gauge
        const dd = DESIGN.holes[h.id]; dd.pages[dd.page || 0] = { enabled: true, name: (dd.pages[dd.page || 0] || {}).name || "", layout: 0, cells: [a.cell] }; dd.dirty = true;
        clSaveMock(); clFrame(true); designBadges(); designSliders(); return;
      }
      MOCK[h.id] = a; clSaveMock(); clFrame(true); designSliders();
    });
    d.addEventListener("contextmenu", e => {
      e.preventDefault();
      if (clEdit) { CL.holes = CL.holes.filter(x => x !== h); delete MOCK[h.id]; delete DESIGN.holes[h.id]; clSaveHoles(); clSaveMock(); clBuild(); return; }
      if (h.kind === "gauge") { holeProps(h); return; }
      if (MOCK[h.id]) { delete MOCK[h.id]; clSaveMock(); clFrame(true); }
    });
    d.addEventListener("mousedown", e => clDragHole(e, h, d));
    d.addEventListener("click", () => { if (!clEdit && dHas(h.id)) flipHole(h.id); });
    d.addEventListener("dblclick", () => { if (clEdit || dHas(h.id)) return; const a = MOCK[h.id]; if (a && a.type === "gauge") gaugeEditor(h); else if (a && a.type === "page") toast("Right-click the hole to change this screen's pages here."); });
    d.addEventListener("wheel", e => {
      if (!clEdit) return; e.preventDefault();
      const k = e.deltaY < 0 ? 1.03 : 1 / 1.03;
      if (h.shape === "round") { h.r = Math.max(6, Math.round(h.r * k)); }
      else { h.w = Math.max(10, Math.round(h.w * k)); h.h = Math.max(8, Math.round(h.h * k)); }
      clPlace(d, h); clSaveHolesSoon(); clFrame(true);
    }, { passive: false });
    tg.appendChild(d);
  }
  clFrame(true); designBadges();
}
function clPlace(d, h) {
  const b = holeBox(h);
  Object.assign(d.style, { left: pct(b.x, CL.width), top: pct(b.y, CL.height), width: pct(b.w, CL.width), height: pct(b.h, CL.height) });
}
function clDragHole(e, h, d) {
  if (!clEdit || e.button !== 0) return;
  e.preventDefault();
  const st = $("clStage"), k = CL.width / st.clientWidth, x0 = e.clientX, y0 = e.clientY, hx = h.x, hy = h.y;
  const move = ev => { h.x = Math.round(hx + (ev.clientX - x0) * k); h.y = Math.round(hy + (ev.clientY - y0) * k); clPlace(d, h); clFrame(true); designBadges(); };
  const up = () => { removeEventListener("mousemove", move); removeEventListener("mouseup", up); clSaveHoles(); };
  addEventListener("mousemove", move); addEventListener("mouseup", up);
}
function holeSvg(h) {
  if (dHas(h.id)) return designHoleSvg(h);
  const a = MOCK[h.id], b = holeBox(h);
  if (!a) return "";
  if (a.type === "readout") return readoutSvg(a, b.w, b.h);
  if (a.type === "gauge") return gaugeSvg(h, a.cell);
  if (a.type === "lamp") return lampIcon(a.icon, !!LAMPS[a.icon] && LAMPS[a.icon].on(LIVE || {}));
  const s = SCR[a.key], p = s && s.pages[a.page];
  if (!p) return `<svg viewBox="0 0 466 466"><circle cx="233" cy="233" r="233" fill="#000"/><text x="233" y="233" fill="#777" font-size="26" text-anchor="middle" font-family="sans-serif">${s ? "no such page" : "pull this screen"}</text></svg>`;
  return `<svg viewBox="0 0 466 466"><defs><clipPath id="c-${h.id}"><circle cx="233" cy="233" r="233"/></clipPath></defs><g clip-path="url(#c-${h.id})"><rect width="466" height="466" fill="#000"/>${pageBody(s, p)}</g></svg>`;
}
let clLast = 0;
function clFrame(force) {
  if (!CL || !clView()) return;
  if (!force && Date.now() - clLast < 45) return; clLast = Date.now();
  const c = $("clStage").querySelector(".cl-content"); if (!c) return;
  c.innerHTML = CL.holes.filter(h => MOCK[h.id] || dHas(h.id)).map(h => {
    const b = holeBox(h);
    return `<div class="cl-fill${h.shape === "round" ? " round" : ""}" style="left:${pct(b.x, CL.width)};top:${pct(b.y, CL.height)};width:${pct(b.w, CL.width)};height:${pct(b.h, CL.height)}">${holeSvg(h)}</div>`;
  }).join("");
}
var clusterFrame = () => clFrame(false);   // app.js calls it with each live frame
setInterval(() => { if (CL && clView() && Object.values(MOCK).some(a => a && a.type === "lamp")) clFrame(false); }, 120);   // blinking

// ---- palette: what can go in the holes ----
function clPalette() {
  const pages = [];
  for (const s of Object.values(SCR)) s.pages.forEach((p, i) => pages.push({ label: s.b.name + " · " + (p.name || "Page " + (i + 1)), a: { type: "page", key: s.b.key, page: i } }));
  const item = (label, a) => `<div class="cl-item" draggable="true" data-a='${esc(JSON.stringify(a))}'>${esc(label)}</div>`;
  $("clPalette").innerHTML =
    `<h3>New gauge (round holes)</h3>` + Object.keys(NAMES).map(Number).filter(k => k !== 50).map(k => item(NAMES[k], { type: "gauge", sig: k })).join("") +
    `<h3>Screen pages (round holes: that screen sits there)</h3>` + (pages.length ? pages.map(p => item(p.label, p.a)).join("") : `<p class="note">Pull your screens (Backup) to get their pages here.</p>`) +
    `<h3>Square holes</h3>` + SIGS.map(([id, n]) => item(n, { type: "readout", sig: id })).join("") +
    `<h3>Lamps</h3>` + Object.entries(LAMPS).map(([k, L]) => `<div class="cl-item lamp" draggable="true" data-a='${esc(JSON.stringify({ type: "lamp", icon: k }))}'><span class="ic">${lampIcon(k, true)}</span>${esc(L.name)}</div>`).join("");
  $("clPalette").querySelectorAll(".cl-item").forEach(el => el.addEventListener("dragstart", e => { e.dataTransfer.setData("text/plain", el.dataset.a); e.dataTransfer.effectAllowed = "copy"; }));
}

// ---- the hole gauge editor (double-click): source, range, redline, style, caption; Send to a screen ----
async function gaugeEditor(h) {
  const a = MOCK[h.id], c = a.cell;
  const sel = (id, opts, v) => `<select id="${id}">${opts.map(([k, n]) => `<option value="${k}"${String(k) === String(v) ? " selected" : ""}>${esc(n)}</option>`).join("")}</select>`;
  const num = (id, v) => `<input id="${id}" type="number" step="any" value="${esc(v)}" style="min-width:0;width:110px">`;
  const html = `<div class="ge">
    <label>Source ${sel("geSig", Object.keys(NAMES).map(k => [k, NAMES[k]]), c.signal)}</label>
    <label>Style ${sel("geType", [[0, "Dial"], [2, "Half moon"], [1, "Number"]], c.gauge_type)}</label>
    <label>Caption <input id="geCap" value="${esc(c.caption)}" maxlength="15" style="min-width:0;width:130px"></label><br>
    <label>Min ${num("geMin", c.min)}</label><label>Max ${num("geMax", c.max)}</label>
    <label>Redline from ${num("geRed", c.high_crit_on ? c.high_crit : "")}</label><span class="note">(empty = none)</span><br>
    <label class="chk"><input type="checkbox" id="geVal"${c.show_value ? " checked" : ""}> Show the number</label>
    <p class="note">Ranges come from each signal's template until the limits page exists. Changing Source resets Min, Max and Caption.</p>
    <div class="row"><button id="geSend">Send to a screen...</button></div></div>`;
  const go = modal("Gauge in this hole", html, "Save", "Cancel");
  $("geSig").addEventListener("change", () => {
    const t = (DEF && DEF.templates[$("geSig").value]) || { min: 0, max: 100 };
    $("geMin").value = t.min; $("geMax").value = t.max; $("geCap").value = CAPS[$("geSig").value] || "";
  });
  const read = () => {
    const n = JSON.parse(JSON.stringify(c)), sig = Number($("geSig").value);
    if (sig !== c.signal) { const t = (DEF && DEF.templates[sig]) || {}; n.has_warning = t.warn !== undefined; n.warning_threshold = t.warn || 0; n.warning_above = !!t.above; }
    n.signal = sig; n.gauge_type = Number($("geType").value); n.caption = $("geCap").value.trim();
    n.min = Number($("geMin").value); n.max = Number($("geMax").value); n.rest = n.min;
    const red = $("geRed").value.trim(); n.high_crit_on = red !== ""; n.high_crit = red !== "" ? Number(red) : 0;
    n.show_value = $("geVal").checked;
    [n.start_deg, n.end_deg] = DEF.dial[n.gauge_type === 2 ? "half" : "full"];
    return n;
  };
  $("geSend").addEventListener("click", () => sendToScreen(read()));
  if (!await go) return;
  const n = read();
  if (!(n.max > n.min)) { toast("Max must be above Min.", true); return; }
  a.cell = n; clSaveMock(); clFrame(true);
}
// Put the gauge on a screen page: read the screen's pages, replace one (the first unused by default), save (live at once)
async function sendToScreen(cell) {
  const scr = ST.boards.filter(b => b.kind === "screen" && b.ip);
  if (!scr.length) { toast("No screens yet: Scan on the Boards tab.", true); return; }
  const box = document.createElement("div"); box.className = "modal"; box.style.zIndex = 110;
  box.innerHTML = `<div class="box" style="width:min(520px,92vw)"><h2>Send to a screen</h2>
    <div class="row"><label>Screen <select id="stScr">${scr.map(b => `<option value="${esc(b.key)}">${esc(b.name)}${ONLINE[b.key] ? "" : " (offline)"}</option>`).join("")}</select></label>
    <label>Page <select id="stPage"><option>reading...</option></select></label></div>
    <p class="note" id="stNote">The gauge replaces everything on that page.</p>
    <div class="row end"><button id="stNo">Cancel</button><button id="stGo" class="primary" disabled>Send</button></div></div>`;
  document.body.appendChild(box);
  let pages = null;
  const close = () => box.remove();
  const load = async () => {
    pages = null; $("stGo").disabled = true; $("stPage").innerHTML = "<option>reading...</option>";
    const b = scr.find(x => x.key === $("stScr").value);
    try {
      const r = await call("http", { ip: b.ip, path: "/gauges.json", timeout: 5 });
      if (r.status !== 200) throw new Error(b.name + " said " + r.status);
      pages = JSON.parse(r.text);
      const firstOff = pages.findIndex(p => !p.enabled);
      $("stPage").innerHTML = pages.map((p, i) => `<option value="${i}"${i === (firstOff >= 0 ? firstOff : 0) ? " selected" : ""}>Page ${i + 1}${p.enabled ? (p.name ? ": " + esc(p.name) : "") : " (not used)"}</option>`).join("");
      $("stGo").disabled = false;
    } catch (x) { $("stPage").innerHTML = "<option>could not read it</option>"; $("stNote").textContent = x.message; }
  };
  box.querySelector("#stScr").addEventListener("change", load);
  box.querySelector("#stNo").addEventListener("click", close);
  box.querySelector("#stGo").addEventListener("click", async () => {
    const b = scr.find(x => x.key === $("stScr").value), i = Number($("stPage").value);
    const keep = pages[i] || {};
    pages[i] = Object.assign({}, keep, { enabled: true, kind: 0, layout: 0, cells: [cell] });
    $("stGo").disabled = true; $("stNote").textContent = "Sending...";
    try {
      const r = await call("http", { ip: b.ip, path: "/gauges", method: "POST", body: JSON.stringify(pages), headers: { "Content-Type": "application/json" }, timeout: 15 });
      if (r.status !== 200) throw new Error(r.text || (b.name + " said " + r.status));
      close(); toast("Sent: page " + (i + 1) + " on " + b.name + " has this gauge now.");   // the screen shows it at once, no restart
      try { setState(await call("pull", { key: b.key })); } catch (x) { }   // the app's copy follows
    } catch (x) { $("stNote").textContent = x.message; $("stGo").disabled = false; }
  });
  load();
}

// ---- saving ----
function clSaveMock() { if (CL) call("clsave", { id: CL.id, file: "mock", data: designBlob() }).catch(x => toast(x.message, true)); }   // the mock-up and the design together
function clSaveHoles() { if (CL) call("clsave", { id: CL.id, file: "holes", data: JSON.stringify(CL.holes) }).catch(x => toast(x.message, true)); }
let clHolesTimer; function clSaveHolesSoon() { clearTimeout(clHolesTimer); clHolesTimer = setTimeout(clSaveHoles, 400); }

// ---- picture export: content, then the bezel, drawn into one canvas ----
function svgImg(svg) {
  return new Promise((res, rej) => { const i = new Image(); i.onload = () => res(i); i.onerror = rej; i.src = "data:image/svg+xml;charset=utf-8," + encodeURIComponent(svg.replace("<svg ", '<svg xmlns="http://www.w3.org/2000/svg" ')); });
}
async function clExport() {
  if (!CL) return;
  const cv = document.createElement("canvas"); cv.width = CL.width; cv.height = CL.height;
  const g = cv.getContext("2d");
  for (const h of CL.holes) {
    if (!MOCK[h.id] && !dHas(h.id)) continue;
    const b = holeBox(h);
    try {
      const im = await svgImg(holeSvg(h));
      g.save();
      if (h.shape === "round") { g.beginPath(); g.arc(h.x, h.y, h.r, 0, Math.PI * 2); g.clip(); }
      g.drawImage(im, b.x, b.y, b.w, b.h); g.restore();
    } catch (x) { }
  }
  g.drawImage($("clStage").querySelector(".cl-bezel"), 0, 0, CL.width, CL.height);
  try { const p = await call("savepng", { name: CL.id, data: cv.toDataURL("image/png") }); if (p) toast("Saved " + p); } catch (x) { toast(x.message, true); }
}

// ---- controls ----
document.querySelectorAll(".viewsw button").forEach(b => b.addEventListener("click", () => {
  document.querySelectorAll(".viewsw button").forEach(x => x.classList.toggle("on", x === b));
  $("view-screens").classList.toggle("hidden", b.dataset.view !== "screens");
  $("view-cluster").classList.toggle("hidden", b.dataset.view !== "cluster");
  setTimeout(fitLive, 0);
  if (b.dataset.view === "cluster") { if (!$("clPick").options.length) clLoadList(); else { clPalette(); clFrame(true); } }
}));
$("clPick").addEventListener("change", () => clOpen($("clPick").value));
$("clGet").addEventListener("click", async () => {
  const id = $("clPick").value; if (!id) return;
  $("clGet").disabled = true;
  try { CLLIST = await call("clget", { id }); await clLoadList(); toast("Downloaded"); } catch (x) { toast(x.message, true); }
  $("clGet").disabled = false;
});
$("clDel").addEventListener("click", async () => {
  const id = $("clPick").value; if (!id || !await modal("Delete from this PC?", "<p>The cluster picture and your mock-up of it are removed from this PC. You can download it again later.</p>", "Delete", "Cancel")) return;
  try { CLLIST = await call("cldel", { id }); CL = null; await clLoadList(); } catch (x) { toast(x.message, true); }
});
$("clEdit").addEventListener("change", () => {
  clEdit = $("clEdit").checked;
  $("clStage").classList.toggle("editing", clEdit);
  $("clNote").textContent = clEdit ? "Editing holes: drag a hole to move it, mouse wheel to resize, right-click to remove it. Changes stay on this PC." : "";
});
function clAdd(shape) {
  if (!CL) return;
  const n = Math.max(0, ...CL.holes.map(h => parseInt(String(h.id).replace(/\D/g, "")) || 0)) + 1;
  const h = shape === "round" ? { id: "h" + n, shape, kind: "gauge", x: CL.width / 2, y: CL.height / 2, r: 80 } : { id: "h" + n, shape, kind: "readout", x: CL.width / 2, y: CL.height / 2, w: 140, h: 100 };
  CL.holes.push(h); clSaveHoles(); clBuild();
  if (!clEdit) { $("clEdit").checked = true; $("clEdit").dispatchEvent(new Event("change")); }
}
$("clAddRound").addEventListener("click", () => clAdd("round"));
$("clAddLamp").addEventListener("click", () => { clAdd("round"); const h = CL.holes[CL.holes.length - 1]; h.r = 26; h.kind = "lamp"; clSaveHoles(); clBuild(); });
$("clAddSquare").addEventListener("click", () => clAdd("square"));
$("clReset").addEventListener("click", async () => {
  if (!CL || !await modal("Reset the holes?", "<p>Your hole edits are dropped and the cluster's own holes come back.</p>", "Reset", "Cancel")) return;
  CL.holes = JSON.parse(JSON.stringify(CL.base)); call("clsave", { id: CL.id, file: "holes", data: "" }); clBuild();
});
$("clExport").addEventListener("click", clExport);

// ---- fit the window: the cluster (keeping its shape) and the round screens use the space below them, live ----
function fitLive() {
  if (!$("tab-live").classList.contains("on")) return;
  const pad = 26;
  if (!$("view-cluster").classList.contains("hidden")) {
    const st = $("clStage"), wrap = st.parentElement, top = wrap.getBoundingClientRect().top;
    const availH = Math.max(160, innerHeight - top - pad);
    $("clSide").style.maxHeight = availH + "px";
    st.style.maxWidth = CL ? Math.floor(availH * CL.width / CL.height) + "px" : "";
  } else {
    const sc = $("screens"), top = sc.getBoundingClientRect().top, n = Math.max(1, sc.children.length);
    const byH = innerHeight - top - pad - 70;                        // the name above, the page buttons and note below
    const byW = (sc.clientWidth - 26 * (n - 1)) / n - 24;            // side by side, with the glass rim
    sc.style.setProperty("--glass", Math.max(140, Math.floor(Math.min(byH, byW, 520))) + "px");
  }
}
addEventListener("resize", fitLive);
setInterval(fitLive, 1000);   // after a tab, view or cluster change (cheap)
