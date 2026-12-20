// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// app.js - the MSP-DASH app's pages (1a): Boards, Live, Backup, Settings. The PC side (Bridge.cs) does the network and
// disk work; call(op, args) asks it and waits for the answer.
"use strict";
const $ = id => document.getElementById(id);
const esc = s => String(s ?? "").replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
let nextId = 1; const waiting = new Map();
function call(op, args) {
  return new Promise((resolve, reject) => {
    const id = nextId++; waiting.set(id, { resolve, reject });
    window.chrome.webview.postMessage({ id, op, args: args || {} });
  });
}
window.chrome.webview.addEventListener("message", e => {
  const m = e.data;
  if (m && m.event === "live") { onLive(m); return; }
  if (m && m.event === "sim") { simKeeping = false; toast("Simulator stopped: " + (m.reason || "by the hub"), true); simPoll(); return; }
  const w = m && waiting.get(m.id); if (!w) return;
  waiting.delete(m.id);
  m.ok ? w.resolve(m.data) : w.reject(new Error(m.error || "failed"));
});
let toastTimer;
function toast(t, err) { const el = $("toast"); el.textContent = t; el.className = "toast" + (err ? " err" : ""); clearTimeout(toastTimer); toastTimer = setTimeout(() => el.className = "toast hidden", err ? 7000 : 3500); }
function modal(title, html, okText, cancelText) {
  return new Promise(res => {
    $("mTitle").textContent = title; $("mBody").innerHTML = html;
    $("mOk").textContent = okText || "OK"; $("mCancel").style.display = cancelText ? "" : "none"; $("mCancel").textContent = cancelText || "";
    $("modal").className = "modal";
    const done = v => { $("modal").className = "modal hidden"; $("mOk").onclick = $("mCancel").onclick = null; res(v); };
    $("mOk").onclick = () => done(true); $("mCancel").onclick = () => done(false);
  });
}
const when = iso => { if (!iso) return "never"; const d = new Date(iso); return isNaN(d) ? iso : d.toLocaleString([], { month: "short", day: "numeric", hour: "numeric", minute: "2-digit" }); };

// ---- tabs ----
document.querySelectorAll("#rail button[data-tab]").forEach(b => b.addEventListener("click", () => {
  document.querySelectorAll("#rail button[data-tab]").forEach(x => x.classList.toggle("on", x === b));
  document.querySelectorAll(".tab").forEach(t => t.classList.toggle("on", t.id === "tab-" + b.dataset.tab));
  setLive(b.dataset.tab === "live");
  if (b.dataset.tab === "live") renderLiveFrame(true);
}));
$("goFlash").addEventListener("click", () => call("flash"));

// ---- state ----
let ST = { boards: [] }, ONLINE = {};
const KIND = { hub: "Hub", screen: "Screen", gauge: "Gauge driver" };
const BOARD = { s143: 'AMOLED 1.43"', s175: 'AMOLED 1.75"' };
const byKind = b => ({ hub: 0, screen: 1, gauge: 2 }[b.kind] ?? 3);
function setState(s) { ST = s; renderBoards(); renderCopies(); buildScreens(); if (typeof hubOpen === "function" && $("tab-hub").classList.contains("on")) hubOpen(false); $("aboutLine").textContent = "MSP-DASH " + s.pretty + ". Your boards and copies are kept in %APPDATA%\\MSP-DASH."; }

function renderBoards() {
  const rows = ST.boards.slice().sort((a, b) => byKind(a) - byKind(b) || a.name.localeCompare(b.name)).map(b =>
    `<tr><td><span class="dot${ONLINE[b.key] ? " on" : ""}" title="${ONLINE[b.key] ? "online" : "not answering"}"></span></td>` +
    `<td>${esc(b.name)}${b.mac ? `<div class="sub">${esc(b.mac)}</div>` : ""}</td><td>${KIND[b.kind] || esc(b.kind)}${b.board ? `<div class="sub">${BOARD[b.board] || ""}</div>` : ""}</td>` +
    `<td>${b.kind === "gauge" ? "through the hub" : esc(b.ip)}</td><td>${b.build || ""}</td><td>${latestCell(b)}</td><td>${when(b.lastSeen)}</td>` +
    `<td><button class="small" data-forget="${esc(b.key)}">Forget</button></td></tr>`).join("");
  $("boards").tBodies[0].innerHTML = rows;
  $("boardsEmpty").style.display = ST.boards.length ? "none" : "";
}
// ---- firmware (1c): each board's build against the newest on the app's channel; Update opens Flash firmware ----
let FW = null;
function latestCell(b) {
  const L = FW && FW[b.kind]; if (!L) return "";
  if (!b.build) return String(L);
  return b.build < L ? `<span class="edited">${L}</span> <button class="small" data-update="1">Update</button>` : `<span class="sub">${L}, up to date</span>`;
}
async function fwCheck(fresh) {
  $("fwState").textContent = "checking GitHub...";
  try { FW = await call("fwlatest", { fresh: !!fresh }); $("fwState").textContent = (FW.src === "stable" ? "Stable" : "Nightly") + " " + FW.tag; renderBoards(); }
  catch (x) { $("fwState").textContent = "Updates not checked: " + x.message; }
}
$("fwCheck").addEventListener("click", () => fwCheck(true));
$("boards").addEventListener("click", async e => {
  if (e.target.dataset && e.target.dataset.update) { call("flash"); return; }
  const k = e.target.dataset && e.target.dataset.forget; if (!k) return;
  if (await modal("Forget this board?", "<p class='note'>It comes back the next time a scan finds it. Its copy stays on this PC.</p>", "Forget", "Cancel")) setState(await call("forget", { key: k }));
});
$("scan").addEventListener("click", async () => {
  const b = $("scan"); b.disabled = true; b.textContent = "Scanning...";
  try { setState(await call("scan")); await ping(); toast("Found " + ST.boards.length + " board" + (ST.boards.length === 1 ? "" : "s") + "."); }
  catch (x) { toast(x.message, true); }
  b.disabled = false; b.textContent = "Scan the network";
});
async function ping() {
  try { const r = await call("ping"); ONLINE = r.online || {}; ST = r.state; renderBoards(); renderCopies(); }
  catch (x) { }
}

// ---- backup ----
function renderCopies() {
  const list = ST.boards.filter(b => b.kind !== "gauge").sort((a, b) => byKind(a) - byKind(b) || a.name.localeCompare(b.name));
  $("copies").tBodies[0].innerHTML = list.map(b => {
    const on = !!ONLINE[b.key], c = b.copy;
    return `<tr><td><span class="dot${on ? " on" : ""}"></span> ${esc(b.name)} <span class="sub">${KIND[b.kind]}</span></td>` +
      `<td>${c ? "Pulled " + when(c.pulled) + (c.edited ? `<div class="sub edited">edited ${when(c.edited)}, not pushed</div>` : "") : "<span class='sub'>no copy yet</span>"}</td>` +
      `<td><div class="row"><button class="small" data-act="pull" data-key="${esc(b.key)}" ${on ? "" : "disabled"}>Pull</button>` +
      `<button class="small" data-act="diff" data-key="${esc(b.key)}" ${on && c ? "" : "disabled"}>Compare</button>` +
      `<button class="small" data-act="push" data-key="${esc(b.key)}" ${on && c ? "" : "disabled"}>Push</button></div></td></tr>`;
  }).join("") || `<tr><td colspan="3" class="empty">No boards yet: scan on the Boards page.</td></tr>`;
}
function diffHtml(d) {
  if (!d.toSet.length && !d.onBoard.length) return "<p>The board and the copy are the same.</p>";
  return `<p class="note">Green: what Push would set on the board. Red: what the board has now instead.</p><div class="diff">` +
    d.toSet.map(l => `<div class="add">+ ${esc(l)}</div>`).join("") + d.onBoard.map(l => `<div class="del">- ${esc(l)}</div>`).join("") + "</div>";
}
$("copies").addEventListener("click", async e => {
  const t = e.target, act = t.dataset && t.dataset.act, key = t.dataset && t.dataset.key; if (!act) return;
  const b = ST.boards.find(x => x.key === key); t.disabled = true;
  try {
    if (act === "pull" && (!b.copy || !b.copy.edited || await modal("Pull over your edits?", "<p>The copy has edits you have not pushed. Pull replaces them with what the board has now.</p>", "Pull", "Cancel"))) { setState(await call("pull", { key })); toast(b.name + " pulled."); }
    if (act === "diff") await modal(b.name + ": board vs copy", diffHtml(await call("diff", { key })), "Close");
    if (act === "push") {
      const d = await call("diff", { key });
      if (!d.toSet.length && !d.onBoard.length) { toast(b.name + " already matches the copy: nothing to push."); }
      else if (await modal("Push to " + b.name + "?", diffHtml(d) + "<p>The board restarts after it.</p>", "Push", "Cancel")) toast(await call("push", { key }));
    }
  } catch (x) { toast(x.message, true); }
  t.disabled = false;
});
$("pullAll").addEventListener("click", async () => {
  const list = ST.boards.filter(b => b.kind !== "gauge" && ONLINE[b.key]);
  if (!list.length) { toast("No board is online. Scan on the Boards page first.", true); return; }
  let ok = 0;
  for (const b of list) { try { setState(await call("pull", { key: b.key })); ok++; } catch (x) { toast(b.name + ": " + x.message, true); } }
  toast("Pulled " + ok + " of " + list.length + ".");
});

// ---- settings ----
$("useSsid").addEventListener("click", async () => { const s = await call("ssid"); $("homeSsid").value = s; $("ssidNote").textContent = s ? "This PC is on " + s + "." : "This PC is not on WiFi right now."; });
$("saveSsid").addEventListener("click", async () => { setState(await call("settings", { homeSsid: $("homeSsid").value })); toast("Saved."); });
document.querySelectorAll("input[name=chan]").forEach(r => r.addEventListener("change", async () => {
  setState(await call("settings", { channel: r.value })); toast(r.value === "nightly" ? "Nightly: the app and Flash firmware use nightly builds." : r.value === "test" ? "Test builds: the app updates from test builds; Flash firmware uses nightly builds." : "Stable: the app and Flash firmware use tested releases.");
}));
$("openFlash").addEventListener("click", () => call("flash"));
$("openSetup").addEventListener("click", () => call("setup"));
$("openFolder").addEventListener("click", () => call("folder"));

// ---- live ----
// Each screen is drawn with ITS OWN gauge editor page's code (pulled with its copy): an iframe per screen runs that page,
// and its previewSvg() draws every cell. With screens 278 the page takes live values (PREVIEW_LIVE).
let LIVE_SIM = false;
let LIVE = null, liveOn = false, lastLive = 0, dirty = false;
const SCR = {};   // key -> { b, frame, win, pages, page, pageCount, el }
function buildScreens() {
  const list = ST.boards.filter(b => b.kind === "screen" && b.copy && b.copy.gauges && b.copy.page).sort((a, b) => a.name.localeCompare(b.name));
  $("liveEmpty").style.display = list.length ? "none" : "";
  const keys = list.map(b => b.key + "@" + b.copy.pulled).join("|");
  if ($("screens").dataset.keys === keys) { list.forEach(b => SCR[b.key] && (SCR[b.key].b = b)); return; }
  $("screens").dataset.keys = keys; $("screens").innerHTML = "";
  for (const k of Object.keys(SCR)) { SCR[k].frame.remove(); delete SCR[k]; }
  for (const b of list) {
    const el = document.createElement("div"); el.className = "scr";
    el.innerHTML = `<div class="name">${esc(b.name)}</div><div class="glass"></div><div class="pages"></div><div class="info"></div>`;
    $("screens").appendChild(el);
    const frame = document.createElement("iframe"); frame.style.display = "none";
    frame.src = "copy/" + encodeURIComponent(b.key) + "/gauges.html";
    const s = SCR[b.key] = { b, frame, win: null, pages: [], page: 0, pageCount: 0, el, known: false };
    frame.onload = () => { s.win = frame.contentWindow; renderScreen(s); };
    document.body.appendChild(frame);
    fetch("copy/" + encodeURIComponent(b.key) + "/gauges.json").then(r => r.json()).then(p => { s.pages = Array.isArray(p) ? p : []; renderPages(s); renderScreen(s); }).catch(() => {});
    el.querySelector(".pages").addEventListener("click", async e => {
      const n = e.target.dataset && e.target.dataset.page; if (!n) return;
      try { await call("http", { ip: s.b.ip, path: "/page-nav", method: "POST", body: "page=" + n, headers: { "Content-Type": "application/x-www-form-urlencoded" } }); s.page = n - 1; renderPages(s); renderScreen(s); }
      catch (x) { toast(s.b.name + ": " + x.message, true); }
    });
  }
}
function renderPages(s) {
  s.el.querySelector(".pages").innerHTML = s.pages.map((p, i) => `<button data-page="${i + 1}" class="${i === s.page ? "cur" : ""}">${esc(p.name || "Page " + (i + 1))}</button>`).join("");
}
const hex = v => "#" + ((Number(v) >>> 0) & 0xFFFFFF).toString(16).padStart(6, "0");
// gauge_indicators.h gauge_indicator_layout(): lamps 1.6:1, 8 px apart, as big as fits inside the round glass
function lampRects(count, cols) {
  if (count < 1) return [];
  cols = Math.max(1, Math.min(4, cols || 2, count));
  const rows = Math.ceil(count / cols), C = 233, gap = 8, R = 233 - 4;
  for (let w = 220; w >= 36; w -= 2) {
    const h = w * 0.62, top = C - (rows * h + (rows - 1) * gap) / 2, out = [];
    let fits = true;
    for (let i = 0; i < count; i++) {
      const row = Math.floor(i / cols), col = i % cols, inRow = row === rows - 1 ? count - row * cols : cols;
      const left = C - (inRow * w + (inRow - 1) * gap) / 2 + col * (w + gap), y = top + row * (h + gap);
      for (const [dx, dy] of [[0, 0], [w, 0], [0, h], [w, h]]) if ((left + dx - C) ** 2 + (y + dy - C) ** 2 > R * R) fits = false;
      out.push({ x: left, y, w, h });
    }
    if (fits || w === 36) return out;
  }
  return [];
}
function lampsSvg(p) {
  const L = p.indicators || [], rects = lampRects(L.length, p.cols), v = LIVE || {};
  return rects.map((r, i) => {
    const l = L[i], x = v[l.signal], on = typeof x === "number" && (Number(l.op) === 1 ? x < l.threshold : x > l.threshold);
    const bg = hex(on ? l.on_color : l.off_color), fg = hex(on ? l.on_text_color : l.off_text_color), t = on ? l.on_text : l.off_text;
    return `<rect x="${r.x}" y="${r.y}" width="${r.w}" height="${r.h}" rx="${Math.max(6, r.h / 5)}" fill="${bg}" stroke="#ffffff44" stroke-width="2"/>` +
      `<text x="${r.x + r.w / 2}" y="${r.y + r.h / 2}" fill="${fg}" font-size="${Math.min(36, r.h * 0.4)}" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${esc(t)}</text>`;
  }).join("");
}
// One page of a screen as SVG on the 466 px round glass (the Live tab's screens and the cluster mock-up's holes)
function pageBody(s, p) {
  const w = s.win;
  if (!p) return "";
  if (Number(p.kind) === 1) return lampsSvg(p);
  if (!(w && typeof w.previewSvg === "function" && typeof w.cellRect === "function"))
    return `<text x="233" y="233" fill="#777" font-size="22" text-anchor="middle" font-family="sans-serif">loading...</text>`;
  try { w.PREVIEW_LIVE = liveOn ? (LIVE || {}) : null; } catch (x) { }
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
function renderScreen(s) {
  const glass = s.el.querySelector(".glass"), w = s.win, p = s.pages[s.page];
  if (!p) { glass.innerHTML = ""; return; }
  glass.innerHTML = `<svg viewBox="0 0 466 466"><rect width="466" height="466" fill="#000"/>${pageBody(s, p)}</svg>`;
  const old = w && typeof w.previewFrac !== "function";
  s.el.querySelector(".info").textContent = (old ? "Needles show sample values: flash screens 278, then Pull. " : "") + (s.known ? "" : "Page not reported: flash screens 278.");
}
function renderLiveFrame(force) {
  if (!force && !dirty) return; dirty = false;
  if (!$("tab-live").classList.contains("on")) return;
  for (const s of Object.values(SCR)) renderScreen(s);
  if (typeof clusterFrame === "function") clusterFrame();
}
function onLive(m) {
  LIVE = m.v; LIVE_SIM = !!m.sim; lastLive = Date.now(); dirty = true;
  const st = $("liveState"); st.textContent = (m.sim ? "SIMULATED" : "live") + " · " + m.rate + "/s"; st.className = "pill " + (m.sim ? "sim" : "ok");
}
setInterval(() => renderLiveFrame(false), 50);
setInterval(() => { if (liveOn && Date.now() - lastLive > 3000) { const st = $("liveState"); st.textContent = "no data from the hub (needs hub 95)"; st.className = "pill bad"; } }, 1000);
// The live stream runs while the Live tab is open (no Start button: one less thing to click); the Simulator's Start
// opens it too. Leaving the tab stops it (the hub stops sending 5 s after the last ask).
async function setLive(on) {
  if (on === liveOn) return;
  try {
    await call("live", { on }); liveOn = on; lastLive = Date.now();
    if (!on) { $("liveState").textContent = "off"; $("liveState").className = "pill"; LIVE = null; }
    else { $("liveState").textContent = "waiting for the hub..."; $("liveState").className = "pill"; }
    renderLiveFrame(true);
  } catch (x) { liveOn = false; $("liveState").textContent = x.message; $("liveState").className = "pill bad"; }
}
// which page each screen shows (screens 278: /status.json "page")
setInterval(async () => {
  if (!$("tab-live").classList.contains("on")) return;
  for (const s of Object.values(SCR)) {
    if (!ONLINE[s.b.key]) continue;
    try {
      const r = await call("http", { ip: s.b.ip, path: "/status.json", timeout: 2 });
      const j = JSON.parse(r.text);
      if (typeof j.page === "number") { s.known = true; if (j.page - 1 !== s.page) { s.page = j.page - 1; renderPages(s); renderScreen(s); } }
    } catch (x) { }
  }
}, 1000);

// ---- Simulator (run until stopped: the app keeps it on, hub 97) and Car Dash (the hub's game data) ----
let simKeeping = false;
function pill(id, text, cls) { const el = $(id); el.textContent = text; el.className = "pill" + (cls ? " " + cls : ""); }
async function simPoll() {
  if (!ST.boards.some(b => b.kind === "hub")) { pill("simState", "no hub yet: Scan", "bad"); return; }
  try {
    const r = await call("sim", { cmd: "state" }); simKeeping = r.keeping;
    const j = JSON.parse(r.text);
    if (!j.active) pill("simState", "off" + (j.stop_reason ? " (" + j.stop_reason + ")" : ""));
    else pill("simState", (j.manual ? "manual" : "demo") + " running" + (simKeeping ? ", until you stop it" : ", " + Math.ceil(j.seconds_left / 60) + " min left"), "sim");
  } catch (x) { pill("simState", "hub not answering", "bad"); }
}
$("simStart").addEventListener("click", async () => {
  try { await setLive(true); const r = await call("sim", { cmd: "start", mode: "demo" }); simKeeping = r.keeping; if (r.note) toast(r.note, true); } catch (x) { toast(x.message, true); }
  simPoll();
});
$("simStop").addEventListener("click", async () => { try { await call("sim", { cmd: "stop" }); simKeeping = false; } catch (x) { toast(x.message, true); } simPoll(); });
let gamePortSet = false;
async function gamePoll() {
  if (!ST.boards.some(b => b.kind === "hub")) { pill("gameState", "no hub yet: Scan", "bad"); return; }
  try { showGame(JSON.parse(await call("game", {}))); } catch (x) { pill("gameState", /404|Not found/i.test(x.message) ? "this hub has no game data: flash it" : "hub not answering", "bad"); }
}
function showGame(j) {
  if (!gamePortSet) { $("gamePort").value = j.port; gamePortSet = true; }
  if (!j.on) pill("gameState", "off");
  else if (j.name) pill("gameState", j.name + " · " + j.pps + "/s", "ok");
  else pill("gameState", "on, waiting for the game (port " + j.port + (j.fixed && j.fixed !== j.port ? " or " + j.fixed : "") + ")", "sim");
}
async function gameSet(on) {
  try { showGame(JSON.parse(await call("game", $("gamePort").value.trim() ? { on, port: $("gamePort").value.trim() } : { on }))); toast(on ? "Car Dash on" : "Car Dash off"); } catch (x) { toast(x.message, true); }
}
$("gameOn").addEventListener("click", () => gameSet(true));
$("gameOff").addEventListener("click", () => gameSet(false));
setInterval(() => { if ($("tab-live").classList.contains("on")) { simPoll(); gamePoll(); } }, 3000);
document.querySelector('#rail button[data-tab="live"]').addEventListener("click", () => { simPoll(); gamePoll(); });

// ---- start ----
(async () => {
  try { setState(await call("state")); $("homeSsid").value = ST.homeSsid || ""; document.querySelectorAll("input[name=chan]").forEach(r => r.checked = r.value === ST.channel); } catch (x) { toast(x.message, true); }
  await ping();
  if (!ST.boards.length) $("scan").click();
  fwCheck(false);
  setInterval(ping, 5000);
})();
