// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// hub.js - the Hub tab (1b): the hub's inputs, outputs, pin map and custom sensors, edited in the app's own copy of the
// hub's settings (the pulled backup.txt), with or without the hub. Push sends the copy to the hub, which restarts with it.
// The copy keeps each list as the hub's NVS blob (hex); hub-tables.json (made from the hub's headers by
// tests/host/check_app_copies.sh) gives the byte layout, the presets, the pin roles and what every GPIO can do.
// The checks here are the hub's own (/inputs/set, /outputs/set, /custom/set, /pins/set), so a pushed copy loads as is.
"use strict";
let HT = null;
fetch("hub-tables.json").then(r => r.json()).then(j => { HT = j; hubRender(); }).catch(() => toast("hub-tables.json is missing from this build", true));
const HUB = { sub: "inputs", lines: null, key: "", hw: null, live: null, sensors: null, custom: null, loadedFor: "" };
const IN = { NONE: 0, BUTTON: 1, SWITCH: 2, ANALOG: 3 }, OUT = { NONE: 0, SIGNAL: 1, INPUT: 2, MANUAL: 3 };
const CAP = { IN: 1, OUT: 2, ADC: 4, PULLUP: 8 };
const SRC = { NONE: 0, CAN: 1, INPUT: 2 };

// ---- the copy: "n <ns> <key> <type> <value>" lines ----
const hubBoard = () => ST.boards.find(b => b.kind === "hub");
function bkFind(ns, key) { const p = "n " + ns + " " + key + " "; return HUB.lines.findIndex(l => l.startsWith(p)); }
function bkGet(ns, key) { const i = bkFind(ns, key); if (i < 0) return null; const w = HUB.lines[i].split(" "); return { type: w[3], value: w[4] || "" }; }
function bkSet(ns, key, type, value) {
  const line = "n " + ns + " " + key + " " + type + " " + value, i = bkFind(ns, key);
  if (i >= 0) { HUB.lines[i] = line; return; }
  let last = -1; HUB.lines.forEach((l, k) => { if (l.startsWith("n " + ns + " ")) last = k; });
  if (last >= 0) HUB.lines.splice(last + 1, 0, line);
  else { let end = HUB.lines.length; while (end > 0 && HUB.lines[end - 1] === "") end--; HUB.lines.splice(end, 0, line); }
}
const unhex = h => { const a = new Uint8Array(h.length >> 1); for (let i = 0; i < a.length; i++) a[i] = parseInt(h.substr(2 * i, 2), 16); return a; };
const tohex = a => Array.from(a, x => x.toString(16).padStart(2, "0")).join("");

// ---- the hub's structs, from the byte layout in hub-tables.json (little endian, packed, like the ESP32) ----
function recGet(spec, bytes, i) {
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), base = i * spec.size, o = {};
  for (const [k, [off, t, n]] of Object.entries(spec.fields)) {
    const p = base + off;
    if (t === "u8") o[k] = bytes[p];
    else if (t === "u32") o[k] = dv.getUint32(p, true);
    else if (t === "f32") o[k] = +dv.getFloat32(p, true).toPrecision(7);
    else { let s = ""; for (let j = 0; j < n - 1 && bytes[p + j]; j++) s += String.fromCharCode(bytes[p + j]); o[k] = s; }
  }
  return o;
}
function recSet(spec, bytes, i, o) {
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), base = i * spec.size;
  for (const [k, [off, t, n]] of Object.entries(spec.fields)) {
    if (!(k in o)) continue;
    const p = base + off, v = o[k];
    if (t === "u8") bytes[p] = (Number(v) || 0) & 255;
    else if (t === "u32") dv.setUint32(p, (Number(v) || 0) >>> 0, true);
    else if (t === "f32") dv.setFloat32(p, Number(v) || 0, true);
    else { const s = String(v ?? ""); for (let j = 0; j < n; j++) bytes[p + j] = j < n - 1 && j < s.length ? s.charCodeAt(j) & 255 : 0; }
  }
}
// hub_inputs.h input_defaults(), output_defaults(); a cleared slot is all zero
const inputDefaults = () => ({ type: 0, pin: 0, contact: 0, slot: 0, act_press: 0, prm_press: 0, act_hold: 0, prm_hold: 0, preset: 0, mult: 1, v1: 0, val1: 0, v2: 3.3, val2: 100, pullup: 2490, name: "" });
// One list from the copy (inputsLoad / outputsLoad / buttonsLoad / slotsLoad): all defaults if missing, wrong size or old.
function listLoad(ns, spec, defaults, withVer) {
  const g = bkGet(ns, "cfg"), ver = bkGet(ns, "ver");
  const ok = g && g.type === "blob" && g.value.length === spec.size * spec.count * 2 && (!withVer || (ver && Number(ver.value) === spec.version));
  const bytes = ok ? unhex(g.value) : new Uint8Array(spec.size * spec.count);
  if (!ok && defaults) for (let i = 0; i < spec.count; i++) recSet(spec, bytes, i, defaults());
  return { bytes, recs: Array.from({ length: spec.count }, (_, i) => recGet(spec, bytes, i)), fresh: !ok };
}
function listSave(ns, spec, L, withVer) {
  L.recs.forEach((r, i) => recSet(spec, L.bytes, i, r));
  if (withVer) bkSet(ns, "ver", "u8", String(spec.version));
  bkSet(ns, "cfg", "blob", tohex(L.bytes));
}
// The pin map (hub_pins.h): 20 roles; maps saved by hub 53-80 (19) and before hub 53 (21, buttons first) are upgraded.
function pinsLoad() {
  const P = HT.pins, def = P.roles.map(r => r.def), g = bkGet("pins", "map");
  let m = def.slice(), note = "";
  if (g && g.type === "blob") {
    const b = unhex(g.value);
    if (b.length === P.count) m = Array.from(b);
    else if (b.length === P.pre81) { for (let r = 0; r < P.pre81; r++) m[r] = b[r]; }
    else if (b.length === P.old) { for (let r = 0; r < P.pre81; r++) m[r] = b[r + 2]; note = "This map is from before hub 53: the two page buttons moved to the Buttons page."; }
  }
  if (!pinMapValid(m)) { note = "The saved map does not check out, so the hub uses the defaults (shown)."; m = def.slice(); }
  return { map: m, note, saved: !!g };
}
function pinsSave(m) { bkSet("pins", "map", "blob", tohex(Uint8Array.from(m))); }

// ---- what a pin can do (hub_pins.h) ----
const isMcp = p => p >= HT.pins.mcpBase && p < HT.pins.mcpBase + 32;
const isAds = p => p >= HT.pins.adsBase && p < HT.pins.adsBase + 16;
const gpioCaps = g => (HT.pins.gpios.find(x => x.g === g) || { caps: 0 }).caps;
const gpioNote = g => (HT.pins.gpios.find(x => x.g === g) || { note: "" }).note;
function pinName(p) {
  if (isMcp(p)) { const n = p - HT.pins.mcpBase; return "Expander " + (n >> 4 ? 2 : 1) + " " + (n & 8 ? "PB" : "PA") + (n & 7); }
  if (isAds(p)) { const n = p - HT.pins.adsBase; return "ADS1115 0x" + (0x48 + (n >> 2)).toString(16) + " A" + (n & 3); }
  return "GPIO " + p;
}
function roleFits(r, g) {
  const need = HT.pins.roles[r].need;
  if (isMcp(g)) return false;
  if (isAds(g)) return need === CAP.ADC;
  const c = gpioCaps(g); return !!c && (c & need) === need;
}
function pinMapValid(m) {
  for (let r = 0; r < HT.pins.count; r++) { if (!roleFits(r, m[r])) return false; for (let q = 0; q < r; q++) if (m[q] === m[r]) return false; }
  return true;
}
function inputPinFits(type, pin) {
  if (isMcp(pin)) return type === IN.SWITCH || type === IN.BUTTON;
  if (isAds(pin)) return type === IN.ANALOG;
  const c = gpioCaps(pin);
  if (type === IN.ANALOG) return !!(c & CAP.ADC);
  return (type === IN.SWITCH || type === IN.BUTTON) && !!(c & CAP.IN);
}
const outputPinFits = pin => isMcp(pin) || !!(gpioCaps(pin) & CAP.OUT);
// Did the hub find that expander / ADS1115 board at its last start? (hw.json, saved by Pull) null = not known.
function boardFound(pin) {
  const h = HUB.hw; if (!h) return null;
  if (isMcp(pin)) return !!(h.mcp && h.mcp[(pin - HT.pins.mcpBase) >> 4]);
  if (isAds(pin)) return !!(h.ads && h.ads[(pin - HT.pins.adsBase) >> 2]);
  return true;
}
// Who uses a pin (the hub's pinUser()): a fixed function, an output, an input or a button. "" = free.
function pinUser(C, pin, skipIn, skipOut, skipRole) {
  const r = C.pins.map.findIndex((g, k) => g === pin && k !== skipRole); if (r >= 0) return HT.pins.roles[r].name;
  for (let i = 0; i < C.outs.recs.length; i++) { const o = C.outs.recs[i]; if (i !== skipOut && o.type !== OUT.NONE && o.pin === pin) return "Output " + (i + 1) + (o.name ? " (" + o.name + ")" : ""); }
  for (let i = 0; i < C.ins.recs.length; i++) { const n = C.ins.recs[i]; if (i !== skipIn && n.type !== IN.NONE && n.pin === pin) return "Input " + (i + 1) + (n.name ? " (" + n.name + ")" : ""); }
  for (let i = 0; i < C.btns.recs.length; i++) { const b = C.btns.recs[i]; if (b.kind && b.pin === pin) return "Button " + (i + 1) + (b.name ? " (" + b.name + ")" : "") + ", on the hub's Buttons page"; }
  return "";
}
function allPins() {
  const out = HT.pins.gpios.map(x => x.g);
  for (let n = 0; n < 32; n++) out.push(HT.pins.mcpBase + n);
  for (let n = 0; n < 16; n++) out.push(HT.pins.adsBase + n);
  return out;
}
// <option>s for the pins that fit; a used one is listed (greyed) so you see where things are.
function pinOptions(C, fits, cur, skip) {
  return allPins().filter(p => fits(p) && (p === cur || boardFound(p) !== false)).map(p => {
    const u = p === cur ? "" : pinUser(C, p, skip.input ?? -1, skip.output ?? -1, skip.role ?? -1), note = isMcp(p) || isAds(p) ? (boardFound(p) === null ? "board not checked: Pull with the hub on" : "") : gpioNote(p);
    return `<option value="${p}" ${p === cur ? "selected" : ""} ${u ? "disabled" : ""}>${esc(pinName(p))}${u ? " - used by " + esc(u) : note ? " - " + esc(note) : ""}</option>`;
  }).join("");
}

// ---- the whole copy, decoded ----
function hubLoad() {
  return {
    ins: listLoad("inputs", HT.input, inputDefaults, true),
    outs: listLoad("outputs", HT.output, () => ({}), true),
    btns: listLoad("buttons", HT.button, null, true),
    slots: listLoad("slots", HT.slot, null, false),
    pins: pinsLoad(),
  };
}
const isSlot = s => s >= HT.c1 && s < HT.c1 + 16;
const sigName = s => isSlot(s) ? "Sensor slot " + (s - HT.c1 + 1) : HT.signals[s] || "Signal " + s;
function slotLabel(C, k) { const s = C.slots.recs[k]; return "Slot " + (k + 1) + (s && s.name ? " (" + s.name + ")" : ""); }
const cleanName = (s, n) => String(s || "").trim().split("").filter(ch => ch >= " " && ch <= "~" && ch !== '"' && ch !== "\\").join("").slice(0, n);
const fmt = v => typeof v === "number" ? String(+v.toPrecision(6)) : esc(v);

// ---- page ----
async function hubOpen(force) {
  const b = hubBoard();
  if (!b || !b.copy) { HUB.lines = null; hubRender(); return; }
  const stamp = b.key + "@" + b.copy.pulled + "@" + b.copy.edited;
  if (!force && HUB.loadedFor === stamp && HUB.lines) { hubRender(); return; }
  try {
    const t = await (await fetch("copy/" + encodeURIComponent(b.key) + "/backup.txt?t=" + Date.now())).text();
    HUB.lines = t.replace(/\r\n/g, "\n").split("\n"); HUB.key = b.key; HUB.loadedFor = stamp;
    HUB.hw = b.copy.hw ? await (await fetch("copy/" + encodeURIComponent(b.key) + "/hw.json?t=" + Date.now())).json().catch(() => null) : null;
  } catch (x) { HUB.lines = null; toast("Could not read the hub's copy: " + x.message, true); }
  hubRender();
}
async function hubWrite(C, what) {
  if (C.insDirty) listSave("inputs", HT.input, C.ins, true);
  if (C.outsDirty) listSave("outputs", HT.output, C.outs, true);
  if (C.slotsDirty) listSave("slots", HT.slot, C.slots, false);
  if (C.pinsDirty) pinsSave(C.pins.map);
  try { setState(await call("copyput", { key: HUB.key, text: HUB.lines.join("\n") })); toast(what + " Saved in the copy: Push to send it to the hub."); }
  catch (x) { toast(x.message, true); }
  await hubOpen(true);
}

function hubRender() {
  const el = $("hubBody"); if (!el || !HT) return;
  const b = hubBoard();
  document.querySelectorAll("#hubSub button").forEach(x => x.classList.toggle("on", x.dataset.sub === HUB.sub));
  if (!b) { $("hubHead").innerHTML = ""; el.innerHTML = `<p class="empty">No hub yet: Scan on the Boards page.</p>`; return; }
  const on = !!ONLINE[b.key], c = b.copy;
  $("hubHead").innerHTML = `<span class="dot${on ? " on" : ""}"></span> <b>${esc(b.name)}</b> <span class="sub">${esc(b.ip)}${b.build ? ", build " + b.build : ""}</span>` +
    `<span class="sub">${c ? "Copy pulled " + when(c.pulled) + (c.edited ? `, <span class="edited">edited ${when(c.edited)}, not pushed</span>` : "") : "no copy yet"}</span>` +
    `<span class="grow"></span><button id="hubPull" class="small" ${on ? "" : "disabled"}>Pull</button><button id="hubPush" class="small primary" ${on && c ? "" : "disabled"}>Push to hub</button>`;
  $("hubPull").onclick = hubPull; $("hubPush").onclick = hubPush;
  if (!c || !HUB.lines) { el.innerHTML = `<p class="empty">No copy of the hub yet. Turn the hub on and click Pull. After that you can edit here with the hub off.</p>`; return; }
  const C = hubLoad();
  ({ inputs: renderInputs, outputs: renderOutputs, pins: renderPins, sensors: renderSensors })[HUB.sub](el, C, on);
}
document.querySelectorAll("#hubSub button").forEach(x => x.addEventListener("click", () => { HUB.sub = x.dataset.sub; hubRender(); hubPoll(); }));
async function hubPull() {
  const b = hubBoard(); if (!b) return;
  if (b.copy && b.copy.edited && !await modal("Pull over your edits?", "<p>The copy has edits you have not pushed. Pull replaces them with what the hub has now.</p>", "Pull", "Cancel")) return;
  try { setState(await call("pull", { key: b.key })); toast(b.name + " pulled."); } catch (x) { toast(x.message, true); }
  hubOpen(true);
}
// Push: what changes, in words (the copy against the hub now), then the copy goes over and the hub restarts.
async function hubPush() {
  const b = hubBoard(); if (!b) return;
  let now;
  try { const r = await call("http", { ip: b.ip, path: "/backup.txt?pw=1", timeout: 15 }); if (r.status !== 200) throw new Error("the hub said " + r.status); now = r.text; }
  catch (x) { toast("The hub did not answer: " + x.message, true); return; }
  const changes = hubChanges(now.replace(/\r\n/g, "\n").split("\n"), HUB.lines);
  if (!changes.length) { toast("The hub already has the copy: nothing to push."); return; }
  if (!await modal("Push to " + b.name + "?", `<p class="note">What changes on the hub:</p><div class="diff">${changes.map(l => `<div class="add">${esc(l)}</div>`).join("")}</div><p>The hub restarts after it (a few seconds). Move any wire for a moved pin first.</p>`, "Push", "Cancel")) return;
  try { toast(await call("push", { key: b.key })); setState(await call("state")); } catch (x) { toast(x.message, true); }
  hubOpen(true);
}
// The differences between two copies, one line each, in words for the lists this tab edits.
function hubChanges(boardLines, copyLines) {
  const keep = HUB.lines, out = [];
  HUB.lines = boardLines; const A = hubLoad();
  HUB.lines = copyLines; const B = hubLoad();
  HUB.lines = keep;
  const recDiff = (label, a, b, skip) => {
    for (let i = 0; i < a.length; i++) {
      const fa = a[i], fb = b[i], ch = Object.keys(fb).filter(k => !skip.includes(k) && fa[k] !== fb[k]);
      if (ch.length) out.push(label(i, fb, fa) + ": " + ch.map(k => (WORD[k] || k) + " " + show(k, fa[k], fa) + " to " + show(k, fb[k], fb)).join(", "));
    }
  };
  recDiff((i, b, a) => "Input " + (i + 1) + " " + (b.name || a.name), A.ins.recs, B.ins.recs, []);
  recDiff((i, b, a) => "Output " + (i + 1) + " " + (b.name || a.name), A.outs.recs, B.outs.recs, []);
  recDiff((i, b, a) => "Sensor slot " + (i + 1) + " " + (b.name || a.name), A.slots.recs, B.slots.recs, []);
  A.pins.map.forEach((g, r) => { if (B.pins.map[r] !== g) out.push(HT.pins.roles[r].name + ": " + pinName(g) + " to " + pinName(B.pins.map[r])); });
  // everything else (Wi-Fi, OLED, buttons, ...): counted per part
  const mine = new Set(["inputs", "outputs", "slots", "pins"]), other = {};
  const rest = L => new Set(L.filter(l => l.startsWith("n ") && !mine.has(l.split(" ")[1])));
  const ra = rest(boardLines), rb = rest(copyLines);
  for (const l of [...ra].filter(l => !rb.has(l)).concat([...rb].filter(l => !ra.has(l)))) { const ns = l.split(" ")[1]; other[ns] = (other[ns] || 0) + 1; }
  for (const [ns, n] of Object.entries(other)) out.push("Other settings (" + ns + "): " + n + " line" + (n === 1 ? "" : "s") + " differ");
  return out;
}
const fmtPlain = v => typeof v === "number" ? String(+v.toPrecision(6)) : '"' + v + '"';
// field names and values in words, for the Push summary
const WORD = { type: "kind", contact: "active when", slot: "fills slot", preset: "sensor", mult: "multiplier", v1: "volts 1", val1: "reads 1", v2: "volts 2", val2: "reads 2",
  pullup: "pull-up", active_low: "pin when on", sig: "signal", cond: "when", input: "input", level: "level", hyst: "back by", dec: "decimals", src: "from",
  id: "CAN ID", start: "start byte", be: "byte order", sgn: "signed", act_press: "old button action", prm_press: "old button value", act_hold: "old hold action", prm_hold: "old hold value" };
function show(k, v, r) {
  if (k === "pin") return pinName(v);
  if (k === "slot" || k === "input") return String(v + 1);
  if (k === "type") return "kind" in r ? String(v) : "pullup" in r ? (["none", "button", "switch", "analog sensor"][v] || v) : (["none", "signal", "input", "button or page"][v] || v);
  if (k === "contact") return v ? "HIGH" : "LOW";
  if (k === "active_low") return v ? "LOW" : "HIGH";
  if (k === "preset") return (HT.presets[v] || {}).name || String(v);
  if (k === "sig") return sigName(v);
  if (k === "cond") return COND[v] || String(v);
  if (k === "src") return ["none", "CAN", "hub input"][v] || String(v);
  if (k === "id") return "0x" + (v >>> 0).toString(16).toUpperCase();
  if (k === "be") return v ? "big endian" : "little endian";
  if (k === "blink" || k === "sgn") return v ? "yes" : "no";
  return fmtPlain(v);
}

// ---- Inputs ----
function renderInputs(el, C, on) {
  const L = HUB.live && HUB.live.inputs;
  const rows = C.ins.recs.map((n, i) => {
    if (n.type === IN.NONE) return "";
    const what = n.type === IN.SWITCH ? "Switch, active when " + (n.contact ? "HIGH" : "LOW") : n.type === IN.ANALOG ? (HT.presets[n.preset] || HT.presets[0]).name : "Button (moved to the Buttons page)";
    const lv = L && L[i] && L[i].type === n.type && L[i].pin === n.pin ? (n.type === IN.SWITCH ? (L[i].active ? "<span class='pill ok'>active</span>" : "<span class='pill'>off</span>") : fmt(L[i].value)) : "";
    return `<tr><td>${i + 1}</td><td>${esc(n.name)}</td><td>${esc(what)}</td><td>${esc(pinName(n.pin))}</td><td>${n.type === IN.BUTTON ? "" : esc(slotLabel(C, n.slot))}</td><td>${lv}</td>` +
      `<td class="r"><button class="small" data-ein="${i}">Edit</button><button class="small" data-xin="${i}">Remove</button></td></tr>`;
  }).join("");
  const free = C.ins.recs.findIndex(n => n.type === IN.NONE);
  el.innerHTML = `<p class="note">Switches and analog sensors wired to the hub (up to 16). Each one fills a sensor slot, so gauges, OLED lamps and logging can use it. Analog needs GPIO 32-36, 39 or an ADS1115 channel; the expander (MCP23017) takes switches only.</p>` +
    `<table class="hubt"><thead><tr><th>#</th><th>Name</th><th>What</th><th>Pin</th><th>Fills</th><th>${on ? "On the hub now" : ""}</th><th></th></tr></thead><tbody>${rows || `<tr><td colspan="7" class="empty">No inputs yet.</td></tr>`}</tbody></table>` +
    `<div class="row"><button id="addIn" class="primary" ${free < 0 ? "disabled" : ""}>Add input</button></div>`;
  $("addIn").onclick = () => editInput(C, free);
  el.querySelectorAll("[data-ein]").forEach(x => x.onclick = () => editInput(C, +x.dataset.ein));
  el.querySelectorAll("[data-xin]").forEach(x => x.onclick = async () => {
    const i = +x.dataset.xin, n = C.ins.recs[i];
    if (!await modal("Remove input " + (i + 1) + "?", `<p>${esc(n.name)} on ${esc(pinName(n.pin))}. Its sensor slot is freed.</p>`, "Remove", "Cancel")) return;
    if (n.type === IN.SWITCH || n.type === IN.ANALOG) { C.slots.recs[n.slot] = zeroSlot(); C.slotsDirty = true; }
    C.ins.recs[i] = inputDefaults(); C.insDirty = true;
    hubWrite(C, "Input " + (i + 1) + " removed.");
  });
}
const zeroSlot = () => ({ name: "", unit: "", dec: 0, min: 0, max: 0, src: 0, id: 0, start: 0, bits: 0, bit: 0, be: 0, sgn: 0, scale: 0, offset: 0 });
const val = id => $(id) ? $(id).value : "";
const num = id => parseFloat(val(id));
async function editInput(C, i) {
  let n = Object.assign({}, C.ins.recs[i]);
  if (n.type === IN.NONE || n.type === IN.BUTTON) Object.assign(n, inputDefaults(), { type: IN.SWITCH, pin: -1, slot: C.slots.recs.findIndex(s => !s.name) });
  let unit = n.type === IN.ANALOG && n.preset === 0 ? C.slots.recs[n.slot].unit : "";
  for (;;) {
    const form = () => {
      const an = n.type === IN.ANALOG, pre = HT.presets[n.preset] || HT.presets[0];
      return `<div class="form">` +
        `<label>Name <input id="fName" maxlength="15" value="${esc(n.name)}"></label>` +
        `<label>Kind <select id="fType"><option value="2" ${!an ? "selected" : ""}>Switch (on / off)</option><option value="3" ${an ? "selected" : ""}>Analog sensor</option></select></label>` +
        `<label>Pin <select id="fPin"><option value="-1">pick a pin</option>${pinOptions(C, p => inputPinFits(n.type, p), n.pin, { input: i })}</select></label>` +
        `<label>Fills <select id="fSlot">${C.slots.recs.map((s, k) => { const mine = C.ins.recs[i].type >= IN.SWITCH && C.ins.recs[i].slot === k, busy = s.name && !mine;
          return `<option value="${k}" ${k === n.slot ? "selected" : ""} ${busy ? "disabled" : ""}>Sensor slot ${k + 1}${busy ? " - " + esc(s.name) : ""}</option>`; }).join("")}</select></label>` +
        (!an ? `<label>Active when <select id="fContact"><option value="0" ${!n.contact ? "selected" : ""}>LOW: a switch to ground, or 12 V through an optocoupler</option><option value="1" ${n.contact ? "selected" : ""}>HIGH: a switch that opens, or 12 V through a 47k / 10k divider</option></select></label>`
          : `<label>Sensor <select id="fPreset">${HT.presets.map((p, k) => `<option value="${k}" ${k === n.preset ? "selected" : ""}>${esc(p.name)}</option>`).join("")}</select></label>` +
            (pre.ntc ? `<label>Pull-up resistor (ohms) <input id="fPull" value="${fmt(n.pullup)}"></label>` : "") +
            (n.preset === 0 ? `<label>Divider multiplier (sensor volts = pin volts x this) <input id="fMult" value="${fmt(n.mult)}"></label>` +
              `<div class="two"><label>Sensor volts <input id="fV1" value="${fmt(n.v1)}"></label><label>it reads <input id="fA1" value="${fmt(n.val1)}"></label></div>` +
              `<div class="two"><label>Sensor volts <input id="fV2" value="${fmt(n.v2)}"></label><label>it reads <input id="fA2" value="${fmt(n.val2)}"></label></div>` +
              `<label>Unit <input id="fUnit" maxlength="7" value="${esc(unit)}"></label>` : "")) + `</div>`;
    };
    const p = modal((C.ins.recs[i].type >= IN.SWITCH ? "Input " : "New input ") + (i + 1), form(), "Save in the copy", "Cancel");
    // kind and sensor change the form: redraw it in place, keeping what was typed
    const grab = () => {
      n.name = val("fName"); n.type = +val("fType"); n.pin = +val("fPin"); n.slot = +val("fSlot");
      if ($("fContact")) n.contact = +val("fContact");
      if ($("fPreset")) n.preset = +val("fPreset");
      if ($("fPull")) n.pullup = num("fPull");
      if ($("fMult")) { n.mult = num("fMult"); n.v1 = num("fV1"); n.val1 = num("fA1"); n.v2 = num("fV2"); n.val2 = num("fA2"); unit = val("fUnit"); }
    };
    const hook = () => ["fType", "fPreset"].forEach(id => $(id) && ($(id).onchange = () => { grab(); if (!inputPinFits(n.type, n.pin)) n.pin = -1; $("mBody").innerHTML = form(); hook(); }));
    hook();
    if (!await p) return;
    grab();
    const err = checkInput(C, i, n);
    if (err) { toast(err, true); continue; }
    // the hub's /inputs/set: the old slot (if it moved) is freed, the new one is named after the input
    const old = C.ins.recs[i];
    if ((old.type === IN.SWITCH || old.type === IN.ANALOG) && old.slot !== n.slot) C.slots.recs[old.slot] = zeroSlot();
    const pre = HT.presets[n.preset], s = zeroSlot();
    s.name = n.name; s.src = SRC.INPUT;
    if (n.type === IN.SWITCH) { s.dec = 0; s.min = 0; s.max = 1; }
    else { s.unit = cleanName(n.preset === 0 ? unit : pre.unit, 7); s.dec = pre.dec; s.min = n.preset === 0 ? Math.min(n.val1, n.val2) : pre.min; s.max = n.preset === 0 ? Math.max(n.val1, n.val2) : pre.max; }
    C.slots.recs[n.slot] = s;
    C.ins.recs[i] = Object.assign(inputDefaults(), { type: n.type, pin: n.pin, contact: n.type === IN.SWITCH ? n.contact : 0, slot: n.slot, preset: n.type === IN.ANALOG ? n.preset : 0, name: n.name,
      mult: n.type === IN.ANALOG && n.preset === 0 ? n.mult : 1, v1: n.preset === 0 ? n.v1 : 0, val1: n.preset === 0 ? n.val1 : 0, v2: n.preset === 0 ? n.v2 : 3.3, val2: n.preset === 0 ? n.val2 : 100,
      pullup: HT.presets[n.preset] && HT.presets[n.preset].ntc ? n.pullup : 2490 });
    C.insDirty = C.slotsDirty = true;
    return hubWrite(C, "Input " + (i + 1) + " saved.");
  }
}
function checkInput(C, i, n) {
  n.name = cleanName(n.name, 15);
  if (!n.name) return "Give the input a name";
  if (!(n.pin >= 0)) return "Pick a pin";
  if (!inputPinFits(n.type, n.pin)) return n.type === IN.ANALOG ? "An analog sensor needs an analog pin: GPIO 32-36, 39 or an ADS1115 channel" : "That pin cannot be an input";
  if (boardFound(n.pin) === false) return "The hub did not find that " + (isAds(n.pin) ? "ADS1115" : "expander") + " at its last start";
  const u = pinUser(C, n.pin, i, -1, -1); if (u) return "That pin is already used by " + u;
  if (!(n.slot >= 0 && n.slot < 16)) return "Pick a sensor slot";
  const mine = (C.ins.recs[i].type === IN.SWITCH || C.ins.recs[i].type === IN.ANALOG) && C.ins.recs[i].slot === n.slot;
  if (!mine && C.slots.recs[n.slot].name) return "Sensor slot " + (n.slot + 1) + " is in use (" + C.slots.recs[n.slot].name + ")";
  if (n.type === IN.ANALOG && n.preset === 0 && (n.v1 === n.v2 || !(n.mult > 0) || [n.v1, n.v2, n.val1, n.val2].some(x => !isFinite(x)))) return "Custom sensor: fill in both points, the two voltages must differ and the multiplier must be above 0";
  if (HT.presets[n.preset] && HT.presets[n.preset].ntc && !(n.pullup > 0)) return "The pull-up resistor must be above 0 ohms";
  return "";
}

// ---- Outputs ----
const COND = ["is on", "is above", "is below"];
function renderOutputs(el, C, on) {
  const L = HUB.live && HUB.live.outputs;
  const rows = C.outs.recs.map((o, i) => {
    if (o.type === OUT.NONE) return "";
    const when = o.type === OUT.SIGNAL ? sigName(o.sig) + " " + COND[o.cond] + (o.cond ? " " + fmt(o.level) + (o.hyst ? " (back by " + fmt(o.hyst) + ")" : "") : "")
      : o.type === OUT.INPUT ? "Input " + (o.input + 1) + " " + (C.ins.recs[o.input] ? C.ins.recs[o.input].name : "") + " is active" : "A button or the page turns it on";
    const lv = L && L[i] && L[i].type === o.type && L[i].pin === o.pin ? (L[i].on ? "<span class='pill ok'>on</span>" : "<span class='pill'>off</span>") : "";
    return `<tr><td>${i + 1}</td><td>${esc(o.name)}</td><td>${esc(when)}</td><td>${esc(pinName(o.pin))}${o.active_low ? " <span class='sub'>LOW when on</span>" : ""}${o.blink ? " <span class='sub'>blinks</span>" : ""}</td><td>${lv}</td>` +
      `<td class="r"><button class="small" data-eout="${i}">Edit</button><button class="small" data-xout="${i}">Remove</button></td></tr>`;
  }).join("");
  const free = C.outs.recs.findIndex(o => o.type === OUT.NONE);
  el.innerHTML = `<p class="note">Pins the hub switches on by itself: a fan or pump relay, a light, a buzzer. A pin gives 3.3 V and a few mA: drive a relay module or a transistor, not the load.</p>` +
    `<table class="hubt"><thead><tr><th>#</th><th>Name</th><th>On when</th><th>Pin</th><th>${on ? "On the hub now" : ""}</th><th></th></tr></thead><tbody>${rows || `<tr><td colspan="6" class="empty">No outputs yet.</td></tr>`}</tbody></table>` +
    `<div class="row"><button id="addOut" class="primary" ${free < 0 ? "disabled" : ""}>Add output</button></div>`;
  $("addOut").onclick = () => editOutput(C, free);
  el.querySelectorAll("[data-eout]").forEach(x => x.onclick = () => editOutput(C, +x.dataset.eout));
  el.querySelectorAll("[data-xout]").forEach(x => x.onclick = async () => {
    const i = +x.dataset.xout;
    if (!await modal("Remove output " + (i + 1) + "?", `<p>${esc(C.outs.recs[i].name)} on ${esc(pinName(C.outs.recs[i].pin))}.</p>`, "Remove", "Cancel")) return;
    C.outs.recs[i] = { type: 0, pin: 0, active_low: 0, blink: 0, sig: 0, cond: 0, input: 0, level: 0, hyst: 0, name: "" }; C.outsDirty = true;
    hubWrite(C, "Output " + (i + 1) + " removed.");
  });
}
async function editOutput(C, i) {
  let o = Object.assign({}, C.outs.recs[i]);
  if (o.type === OUT.NONE) Object.assign(o, { type: OUT.SIGNAL, pin: -1, active_low: 1, blink: 0, sig: 2, cond: 1, input: 0, level: 0, hyst: 0, name: "" });
  const sigs = Object.keys(HT.signals).map(Number).concat(Array.from({ length: 16 }, (_, k) => HT.c1 + k).filter(s => C.slots.recs[s - HT.c1].name));
  for (;;) {
    const form = () => `<div class="form">` +
      `<label>Name <input id="fName" maxlength="15" value="${esc(o.name)}"></label>` +
      `<label>Pin <select id="fPin"><option value="-1">pick a pin</option>${pinOptions(C, outputPinFits, o.pin, { output: i })}</select></label>` +
      `<label>Pin when on <select id="fLow"><option value="1" ${o.active_low ? "selected" : ""}>LOW (most relay modules)</option><option value="0" ${!o.active_low ? "selected" : ""}>HIGH</option></select></label>` +
      `<label class="chk"><input type="checkbox" id="fBlink" ${o.blink ? "checked" : ""}> Blink while on</label>` +
      `<label>On when <select id="fType"><option value="1" ${o.type === 1 ? "selected" : ""}>a signal says so</option><option value="2" ${o.type === 2 ? "selected" : ""}>an input is active</option><option value="3" ${o.type === 3 ? "selected" : ""}>a button or the page turns it on</option></select></label>` +
      (o.type === OUT.SIGNAL ? `<label>Signal <select id="fSig">${sigs.map(s => `<option value="${s}" ${s === o.sig ? "selected" : ""}>${esc(isSlot(s) ? C.slots.recs[s - HT.c1].name : HT.signals[s])}</option>`).join("")}</select></label>` +
        `<label>Switches on when it <select id="fCond">${COND.map((c, k) => `<option value="${k}" ${k === o.cond ? "selected" : ""}>${c}</option>`).join("")}</select></label>` +
        (o.cond ? `<div class="two"><label>Level <input id="fLevel" value="${fmt(o.level)}"></label><label>Off again after it comes back by <input id="fHyst" value="${fmt(o.hyst)}"></label></div>` : "") : "") +
      (o.type === OUT.INPUT ? `<label>Input <select id="fIn">${C.ins.recs.map((n, k) => n.type === IN.NONE ? "" : `<option value="${k}" ${k === o.input ? "selected" : ""}>Input ${k + 1} ${esc(n.name)}</option>`).join("")}</select></label>` : "") + `</div>`;
    const p = modal((C.outs.recs[i].type ? "Output " : "New output ") + (i + 1), form(), "Save in the copy", "Cancel");
    const grab = () => {
      o.name = val("fName"); o.pin = +val("fPin"); o.active_low = +val("fLow"); o.blink = $("fBlink").checked ? 1 : 0; o.type = +val("fType");
      if ($("fSig")) { o.sig = +val("fSig"); o.cond = +val("fCond"); }
      if ($("fLevel")) { o.level = num("fLevel"); o.hyst = Math.abs(num("fHyst")) || 0; }
      if ($("fIn")) o.input = +val("fIn");
    };
    const hook = () => ["fType", "fCond"].forEach(id => $(id) && ($(id).onchange = () => { grab(); $("mBody").innerHTML = form(); hook(); }));
    hook();
    if (!await p) return;
    grab();
    o.name = cleanName(o.name, 15);
    const err = !o.name ? "Give the output a name" : !(o.pin >= 0) ? "Pick a pin" : !outputPinFits(o.pin) ? "That pin cannot drive an output (GPIO 34-39 are input only)"
      : boardFound(o.pin) === false ? "The hub did not find that expander at its last start" : pinUser(C, o.pin, -1, i, -1) ? "That pin is already used by " + pinUser(C, o.pin, -1, i, -1)
      : o.type === OUT.SIGNAL && o.cond && !isFinite(o.level) ? "Give the level"
      : o.type === OUT.INPUT && !(C.ins.recs[o.input] && C.ins.recs[o.input].type !== IN.NONE) ? "Pick an input that is set up" : "";
    if (err) { toast(err, true); continue; }
    if (o.type !== OUT.SIGNAL) { o.sig = 0; o.cond = 0; o.level = 0; o.hyst = 0; }
    if (o.type !== OUT.INPUT) o.input = 0;
    if (o.type === OUT.SIGNAL && !o.cond) { o.level = 0; o.hyst = 0; }
    C.outs.recs[i] = o; C.outsDirty = true;
    return hubWrite(C, "Output " + (i + 1) + " saved.");
  }
}

// ---- Pins: the fixed functions ----
function renderPins(el, C) {
  const P = HT.pins, m = C.pins.map;
  const rows = P.roles.map((r, k) => {
    const opts = pinOptions(C, g => roleFits(k, g), m[k], { role: k });
    return `<tr><td>${esc(r.name)}</td><td><select data-role="${k}">${opts}</select></td><td class="sub">${m[k] === r.def ? "default, terminal " + esc(r.term) : "moved: default is GPIO " + r.def + ", terminal " + esc(r.term)}</td></tr>`;
  }).join("");
  el.innerHTML = `<p class="note">Where each built-in function is wired. Move one only if you moved its wire: the hub uses the new pin after Push (it restarts). Pins in use by inputs, outputs or buttons are greyed out.</p>` +
    (C.pins.note ? `<p class="note warn">${esc(C.pins.note)}</p>` : "") +
    `<table class="hubt"><thead><tr><th>Function</th><th>Pin</th><th></th></tr></thead><tbody>${rows}</tbody></table>` +
    `<div class="row"><button id="pinsDef">All back to defaults</button></div>`;
  el.querySelectorAll("select[data-role]").forEach(s => s.onchange = () => {
    const k = +s.dataset.role, g = +s.value, nm = m.slice(); nm[k] = g;
    if (!pinMapValid(nm)) { toast("That map does not check out", true); hubRender(); return; }
    C.pins.map = nm; C.pinsDirty = true; hubWrite(C, P.roles[k].name + " moves to " + pinName(g) + ".");
  });
  $("pinsDef").onclick = async () => {
    const def = P.roles.map(r => r.def), clash = def.map((g, k) => { const u = pinUser(Object.assign({}, C, { pins: { map: [] } }), g, -1, -1, -1); return u ? P.roles[k].name + " (GPIO " + g + ") is used by " + u : ""; }).filter(Boolean);
    if (clash.length) { await modal("Defaults do not fit", `<p>Move these first:</p><div class="diff">${clash.map(c => `<div class="del">${esc(c)}</div>`).join("")}</div>`, "OK"); return; }
    if (!await modal("Every function back on its default pin?", "<p>Saved in the copy. The hub uses them after Push.</p>", "Reset", "Cancel")) return;
    C.pins.map = def; C.pinsDirty = true; hubWrite(C, "Pins back to defaults.");
  };
}

// ---- Sensors: the 16 custom sensor slots (CAN fields; input-fed ones are set on Inputs) and what the hub sees now ----
function renderSensors(el, C, on) {
  const CU = HUB.custom;
  const rows = C.slots.recs.map((s, k) => {
    const lv = CU && CU[k] && CU[k].name === s.name && CU[k].has ? fmt(CU[k].value) + " " + esc(s.unit) : "";
    const from = s.src === SRC.INPUT ? "Hub input (" + (C.ins.recs.findIndex(n => (n.type === IN.SWITCH || n.type === IN.ANALOG) && n.slot === k) + 1 || "?") + ")"
      : s.src === SRC.CAN ? "CAN 0x" + (s.id >>> 0).toString(16).toUpperCase() + ", byte " + s.start + (s.bits === 1 ? " bit " + s.bit : ", " + s.bits + " bit" + (s.bits > 8 ? (s.be ? " big endian" : " little endian") : "") + (s.sgn ? " signed" : "") + (s.scale !== 1 ? " x" + fmt(s.scale) : "") + (s.offset ? (s.offset > 0 ? " +" : " ") + fmt(s.offset) : "")) : "";
    return `<tr><td>${k + 1}</td><td>${s.name ? esc(s.name) : "<span class='sub'>free</span>"}</td><td>${esc(s.unit)}</td><td>${s.name ? fmt(s.min) + " to " + fmt(s.max) : ""}</td><td>${esc(from)}</td><td>${lv}</td>` +
      `<td class="r">${s.src === SRC.INPUT ? "<span class='sub'>on Inputs</span>" : `<button class="small" data-eslot="${k}">${s.name ? "Edit" : "Set up"}</button>${s.name ? `<button class="small" data-xslot="${k}">Clear</button>` : ""}`}</td></tr>`;
  }).join("");
  const S = HUB.sensors;
  const live = !on ? `<p class="note">Turn the hub on to see every signal it gets right now.</p>`
    : !S ? `<p class="note">Reading the hub...</p>`
    : `<table class="hubt"><thead><tr><th>Signal</th><th>Value</th><th>Last seen</th><th>From</th></tr></thead><tbody>${S.map(x => `<tr><td>${esc(isSlot(x.sig) ? (C.slots.recs[x.sig - HT.c1].name || sigName(x.sig)) : sigName(x.sig))}</td><td>${fmt(x.v)}</td><td>${x.age < 1500 ? "now" : Math.round(x.age / 1000) + " s ago"}</td><td class="sub">${x.src ? "0x" + x.src.toString(16).toUpperCase() : ""}</td></tr>`).join("") || `<tr><td colspan="4" class="empty">No signal yet.</td></tr>`}</tbody></table>`;
  el.innerHTML = `<p class="note">16 sensor slots, shared by the screens: name a CAN field here, or set up a hub input on Inputs. Gauges pick them by name.</p>` +
    `<table class="hubt"><thead><tr><th>#</th><th>Name</th><th>Unit</th><th>Gauge scale</th><th>From</th><th>${on ? "Now" : ""}</th><th></th></tr></thead><tbody>${rows}</tbody></table>` +
    `<h2 class="gap">What the hub sees</h2>${live}`;
  el.querySelectorAll("[data-eslot]").forEach(x => x.onclick = () => editSlot(C, +x.dataset.eslot));
  el.querySelectorAll("[data-xslot]").forEach(x => x.onclick = async () => {
    const k = +x.dataset.xslot;
    if (!await modal("Clear sensor slot " + (k + 1) + "?", `<p>${esc(C.slots.recs[k].name)}. Gauges using it show no data.</p>`, "Clear", "Cancel")) return;
    C.slots.recs[k] = zeroSlot(); C.slotsDirty = true; hubWrite(C, "Slot " + (k + 1) + " cleared.");
  });
}
async function editSlot(C, k) {
  let s = Object.assign({}, C.slots.recs[k]);
  if (s.src !== SRC.CAN) Object.assign(s, { name: "", unit: "", dec: 0, min: 0, max: 100, src: SRC.CAN, id: 0x100, start: 0, bits: 8, bit: 0, be: 1, sgn: 0, scale: 1, offset: 0 });
  for (;;) {
    const form = () => `<div class="form">` +
      `<div class="two"><label>Name <input id="fName" maxlength="15" value="${esc(s.name)}"></label><label>Unit <input id="fUnit" maxlength="7" value="${esc(s.unit)}"></label></div>` +
      `<div class="two"><label>Gauge min <input id="fMin" value="${fmt(s.min)}"></label><label>Gauge max <input id="fMax" value="${fmt(s.max)}"></label></div>` +
      `<label>Decimals <select id="fDec">${[0, 1, 2, 3].map(d => `<option ${d === s.dec ? "selected" : ""}>${d}</option>`).join("")}</select></label>` +
      `<div class="two"><label>CAN ID (hex) <input id="fId" value="0x${(s.id >>> 0).toString(16).toUpperCase()}"></label><label>Start byte (0-7) <input id="fStart" value="${s.start}"></label></div>` +
      `<label>Size <select id="fBits">${[1, 8, 16, 32].map(b => `<option value="${b}" ${b === s.bits ? "selected" : ""}>${b === 1 ? "1 bit (on / off)" : b + " bit"}</option>`).join("")}</select></label>` +
      (s.bits === 1 ? `<label>Bit (0-7) <input id="fBit" value="${s.bit}"></label>`
        : (s.bits > 8 ? `<label>Byte order <select id="fBe"><option value="1" ${s.be ? "selected" : ""}>big endian (Motorola, most significant first)</option><option value="0" ${!s.be ? "selected" : ""}>little endian (Intel)</option></select></label>` : "") +
          `<label class="chk"><input type="checkbox" id="fSgn" ${s.sgn ? "checked" : ""}> Signed</label>` +
          `<div class="two"><label>Scale (value = raw x scale + offset) <input id="fScale" value="${fmt(s.scale)}"></label><label>Offset <input id="fOff" value="${fmt(s.offset)}"></label></div>`) + `</div>`;
    const p = modal("Sensor slot " + (k + 1), form(), "Save in the copy", "Cancel");
    const grab = () => {
      s.name = val("fName"); s.unit = val("fUnit"); s.min = num("fMin"); s.max = num("fMax"); s.dec = +val("fDec");
      s.id = /^0x/i.test(val("fId").trim()) ? parseInt(val("fId").trim(), 16) : parseInt(val("fId"), 10); s.start = parseInt(val("fStart"), 10); s.bits = +val("fBits");
      if ($("fBit")) s.bit = parseInt(val("fBit"), 10);
      if ($("fBe")) s.be = +val("fBe");
      if ($("fSgn")) s.sgn = $("fSgn").checked ? 1 : 0;
      if ($("fScale")) { s.scale = num("fScale"); s.offset = num("fOff") || 0; }
    };
    const hook = () => $("fBits").onchange = () => { grab(); $("mBody").innerHTML = form(); hook(); };
    hook();
    if (!await p) return;
    grab();
    s.name = cleanName(s.name, 15); s.unit = cleanName(s.unit, 7);
    // custom_slots.h custom_can_valid() and the hub's /custom/set
    const canOk = s.id >= 0 && s.id <= 0x7FF && (s.bits === 1 ? s.start >= 0 && s.start <= 7 && s.bit >= 0 && s.bit <= 7
      : [8, 16, 32].includes(s.bits) && s.start >= 0 && s.start + s.bits / 8 <= 8 && isFinite(s.scale) && isFinite(s.offset) && s.scale !== 0);
    const dup = C.slots.recs.findIndex((x, j) => j !== k && x.name && x.name.toLowerCase() === s.name.toLowerCase());
    const err = !s.name ? "Give the sensor a name" : !(s.max > s.min) ? "Gauge max must be above gauge min"
      : !canOk ? "That CAN field does not fit: check the ID (up to 0x7FF), start byte, size and scale (not 0)" : dup >= 0 ? "Another slot already has that name" : "";
    if (err) { toast(err, true); continue; }
    if (s.bits === 1) { s.scale = 1; s.offset = 0; s.be = 0; s.sgn = 0; } else s.bit = 0;
    C.slots.recs[k] = s; C.slotsDirty = true;
    return hubWrite(C, "Slot " + (k + 1) + " saved.");
  }
}

// ---- live values from the hub while the tab is open ----
async function hubPoll() {
  if (!$("tab-hub").classList.contains("on")) return;
  const b = hubBoard(); if (!b || !ONLINE[b.key] || !HT) { HUB.live = HUB.sensors = HUB.custom = null; return; }
  if ($("modal").className === "modal") return;   // not while a form is open (it would redraw under it)
  const get = async p => { const r = await call("http", { ip: b.ip, path: p, timeout: 3 }); if (r.status !== 200) throw new Error(r.status); return JSON.parse(r.text); };
  try {
    if (HUB.sub === "inputs" || HUB.sub === "outputs") HUB.live = await get("/inputs.json");
    if (HUB.sub === "sensors") { HUB.custom = await get("/custom.json"); HUB.sensors = await get("/sensors.json"); }
  } catch (x) { }
  if (HUB.sub !== "pins") hubRender();
}
setInterval(hubPoll, 2000);
document.querySelector('#rail button[data-tab="hub"]').addEventListener("click", () => { hubOpen(false); hubPoll(); });
