// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// cluster.js - the Live tab's Cluster view: a car's gauge bezel (clusters/<id>/cluster.png, holes see-through) over
// the screens' pages, live. Drag a screen page onto a round hole, a readout onto a square hole, a lamp onto a small
// hole; right-click a hole to empty it. "Edit holes": drag a hole to move it, mouse wheel to resize, right-click to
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

// ---- state ----
let CL = null;            // { id, name, width, height, holes, base: [original holes] }
let MOCK = {};            // holeId -> { type: "page", key, page } | { type: "readout", sig } | { type: "lamp", icon }
let CLLIST = { remote: [], local: [] }, clEdit = false;
const clView = () => $("tab-live").classList.contains("on") && !$("view-cluster").classList.contains("hidden");
const holeBox = h => h.shape === "square" ? { x: h.x - h.w / 2, y: h.y - h.h / 2, w: h.w, h: h.h } : { x: h.x - h.r, y: h.y - h.r, w: 2 * h.r, h: 2 * h.r };
const pct = (v, of) => (v / of * 100) + "%";
const fits = (a, h) => a.type === "page" ? h.kind === "gauge" : a.type === "readout" ? h.kind === "readout" : h.kind === "lamp";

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
  $("clDel").disabled = !l; $("clEditWrap").style.display = l ? "" : "none"; $("clExport").disabled = !l;
  if (!l) { CL = null; MOCK = {}; $("clStage").innerHTML = `<p class="empty">${id ? "Click Download to get this cluster." : ""}</p>`; clPalette(); return; }
  try {
    const j = await (await fetch("clusters/" + encodeURIComponent(id) + "/cluster.json")).json();
    CL = { id, name: j.name, width: j.width, height: j.height, base: j.holes, holes: JSON.parse(JSON.stringify(j.holes)) };
    if (l.holes) try { CL.holes = JSON.parse(l.holes); } catch (x) { }
    MOCK = {}; if (l.mock) try { MOCK = JSON.parse(l.mock) || {}; } catch (x) { }
  } catch (x) { toast(x.message, true); return; }
  clBuild(); clPalette();
}

// ---- the stage: content under the bezel, the bezel, then a layer of hole targets on top ----
function clBuild() {
  const st = $("clStage"); st.innerHTML = "";
  if (!CL) return;
  st.innerHTML = `<div class="cl-content"></div><img class="cl-bezel" src="clusters/${encodeURIComponent(CL.id)}/cluster.png" draggable="false"><div class="cl-targets"></div>`;
  st.classList.toggle("editing", clEdit);
  const tg = st.querySelector(".cl-targets");
  for (const h of CL.holes) {
    const b = holeBox(h), d = document.createElement("div");
    d.className = "cl-hole " + h.kind + (h.shape === "round" ? " round" : "");
    d.dataset.id = h.id;
    Object.assign(d.style, { left: pct(b.x, CL.width), top: pct(b.y, CL.height), width: pct(b.w, CL.width), height: pct(b.h, CL.height) });
    d.title = h.kind === "gauge" ? "Round hole: drop a screen page here" : h.kind === "readout" ? "Square hole: drop a readout here" : "Lamp hole: drop a lamp here";
    d.addEventListener("dragover", e => { if (!clEdit) { e.preventDefault(); d.classList.add("over"); } });
    d.addEventListener("dragleave", () => d.classList.remove("over"));
    d.addEventListener("drop", e => {
      e.preventDefault(); d.classList.remove("over");
      let a; try { a = JSON.parse(e.dataTransfer.getData("text/plain")); } catch (x) { return; }
      if (!fits(a, h)) { toast(h.kind === "gauge" ? "Round holes take screen pages." : h.kind === "readout" ? "Square holes take readouts." : "Small holes take lamps.", true); return; }
      MOCK[h.id] = a; clSaveMock(); clFrame(true);
    });
    d.addEventListener("contextmenu", e => {
      e.preventDefault();
      if (clEdit) { CL.holes = CL.holes.filter(x => x !== h); delete MOCK[h.id]; clSaveHoles(); clSaveMock(); clBuild(); return; }
      if (MOCK[h.id]) { delete MOCK[h.id]; clSaveMock(); clFrame(true); }
    });
    d.addEventListener("mousedown", e => clDragHole(e, h, d));
    d.addEventListener("wheel", e => {
      if (!clEdit) return; e.preventDefault();
      const k = e.deltaY < 0 ? 1.03 : 1 / 1.03;
      if (h.shape === "round") { h.r = Math.max(6, Math.round(h.r * k)); }
      else { h.w = Math.max(10, Math.round(h.w * k)); h.h = Math.max(8, Math.round(h.h * k)); }
      clPlace(d, h); clSaveHolesSoon(); clFrame(true);
    }, { passive: false });
    tg.appendChild(d);
  }
  clFrame(true);
}
function clPlace(d, h) {
  const b = holeBox(h);
  Object.assign(d.style, { left: pct(b.x, CL.width), top: pct(b.y, CL.height), width: pct(b.w, CL.width), height: pct(b.h, CL.height) });
}
function clDragHole(e, h, d) {
  if (!clEdit || e.button !== 0) return;
  e.preventDefault();
  const st = $("clStage"), k = CL.width / st.clientWidth, x0 = e.clientX, y0 = e.clientY, hx = h.x, hy = h.y;
  const move = ev => { h.x = Math.round(hx + (ev.clientX - x0) * k); h.y = Math.round(hy + (ev.clientY - y0) * k); clPlace(d, h); clFrame(true); };
  const up = () => { removeEventListener("mousemove", move); removeEventListener("mouseup", up); clSaveHoles(); };
  addEventListener("mousemove", move); addEventListener("mouseup", up);
}
function holeSvg(h) {
  const a = MOCK[h.id], b = holeBox(h);
  if (!a) return "";
  if (a.type === "readout") return readoutSvg(a, b.w, b.h);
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
  c.innerHTML = CL.holes.filter(h => MOCK[h.id]).map(h => {
    const b = holeBox(h);
    return `<div class="cl-fill${h.shape === "round" ? " round" : ""}" style="left:${pct(b.x, CL.width)};top:${pct(b.y, CL.height)};width:${pct(b.w, CL.width)};height:${pct(b.h, CL.height)}">${holeSvg(h)}</div>`;
  }).join("");
}
var clusterFrame = () => clFrame(false);   // app.js calls it with each live frame
setInterval(() => { if (CL && clView() && Object.values(MOCK).some(a => a.type === "lamp")) clFrame(false); }, 120);   // blinking

// ---- palette: what can go in the holes ----
function clPalette() {
  const pages = [];
  for (const s of Object.values(SCR)) s.pages.forEach((p, i) => pages.push({ label: s.b.name + " · " + (p.name || "Page " + (i + 1)), a: { type: "page", key: s.b.key, page: i } }));
  const item = (label, a) => `<div class="cl-item" draggable="true" data-a='${esc(JSON.stringify(a))}'>${esc(label)}</div>`;
  $("clPalette").innerHTML =
    `<h3>Round holes</h3>` + (pages.length ? pages.map(p => item(p.label, p.a)).join("") : `<p class="note">Pull your screens (Backup) to get their pages here.</p>`) +
    `<h3>Square holes</h3>` + SIGS.map(([id, n]) => item(n, { type: "readout", sig: id })).join("") +
    `<h3>Lamps</h3>` + Object.entries(LAMPS).map(([k, L]) => `<div class="cl-item lamp" draggable="true" data-a='${esc(JSON.stringify({ type: "lamp", icon: k }))}'><span class="ic">${lampIcon(k, true)}</span>${esc(L.name)}</div>`).join("");
  $("clPalette").querySelectorAll(".cl-item").forEach(el => el.addEventListener("dragstart", e => { e.dataTransfer.setData("text/plain", el.dataset.a); e.dataTransfer.effectAllowed = "copy"; }));
}

// ---- saving ----
function clSaveMock() { if (CL) call("clsave", { id: CL.id, file: "mock", data: JSON.stringify(MOCK) }).catch(x => toast(x.message, true)); }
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
    if (!MOCK[h.id]) continue;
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
