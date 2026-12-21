// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
/*
  web_monitor.cpp
  Stage 1 of the wireless-configuration plan: WiFi AP + a live gauge
  monitoring webpage. No configuration/control yet - just a read-only
  view of the same values driving the physical gauges, broadcast over
  WebSocket every 500ms.

  Uses the same "ESP Async WebServer" + "Async TCP" libraries already
  proven working on the WROOM board (esp32-main) elsewhere in this
  project - same general pattern (AsyncWebServer + AsyncWebSocket +
  broadcast JSON), adapted for this board's 7 sensor values instead of
  the WROOM board's 74 gauges.

  WiFi mode: AP (access point) rather than joining an existing network -
  more practical for an automotive/garage context where a reliable home
  WiFi isn't always in range. Connect your phone directly to this
  network, then browse to the board's AP IP (192.168.4.1 by default).
*/

#include "serial_log.h"   // RT_LOG: runtime messages off unless SERIAL_STREAM
#include "web_monitor.h"
#include "gauge_app.h"
#include "gauge_config.h"
#include "sd_storage.h"
#include "sd_file_name.h"   // /sd/download and /sd/upload: a plain file name only
#include <WiFi.h>
#include <ESPmDNS.h>
#include <AsyncUDP.h>
#include "link_packets.h"
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include "json_psram_alloc.h"
#include <string.h>
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <Update.h>
#include <Preferences.h>
#if __has_include("wifi_config.h")
#include "wifi_config.h" // local, git-ignored - see wifi_config.h.example; only a fallback since the first-boot setup
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
#endif
#include "settings_backup.h"   // export / restore / factory reset (factory setup)
#include "espnow_link.h"
#include "esp_heap_caps.h"
#include "driver/twai.h"
#include <FFat.h>
#include "build_info.h"
#include "gauge_config_json.h"
#include "simulator.h"
#include "ota_guard.h"   // no OTA while the engine runs or the car moves
#include "board.h"       // which Waveshare board this build is for
#include "touch_settings.h"   // touch as a button and the picture's turn (screens 254)
#include "fw_update.h"   // updates from the latest GitHub Release, installed only on a click (build 252 on)
#include "sd_logging.h"
#include "custom_slots.h"
#include "espnow_link.h"
#include "lcd_perf.h"
#include "web_theme.h"
#include "gauge_icons_js.h"   // ICONS for the gauge editor
#include <math.h> // NAN

static const char FW_COMPILED[] = __DATE__ " " __TIME__; // when THIS file was compiled - changes on every rebuild

// POST body buffers live in PSRAM, allocated once on first use. They used
// to be static arrays - 51KB of internal RAM held permanently, on top of
// the ~86KB the LVGL draw buffers need - which left the WiFi/TCP stack
// and web server too little heap and caused intermittent stalls (config
// pages loading blank). PSRAM is plentiful (8MB) and these are just
// scratch space for parsing JSON.
static char *allocPostBuf(size_t n) {
  char *p = (char *)heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = (char *)malloc(n); // no PSRAM available - fall back to the normal heap
  return p;
}

// ---- Saving settings posted by the /gauges editor ----
// The answer to the browser is the REAL outcome: 200 only if the settings
// were written to flash, otherwise 500 with the reason, which the page shows.
// (The page used to say "Saved" no matter what happened.)
#define CONFIG_POST_MAX 32768  // 8 pages x 4 cells is ~16KB of JSON; 8 indicator pages x 12 lamps is ~25KB

static unsigned long s_factoryAtMs = 0;  // a factory reset was asked for over the web (after the answer goes out)
static unsigned long s_rebootAtMs = 0;   // when the /reboot request asked the board to restart (0 = no request)

struct SaveResult { bool ok; char msg[128]; };
static SaveResult s_displaySave = { true, "" };

// The actual parse/apply/save pipeline, shared by the web editor's POST handler (res = &s_displaySave, read back
// by the page's own GET right after) and web_monitor_apply_config_json() (a config pushed from the hub over
// ESP-NOW, config_chunk.h: res is the caller's own, local SaveResult - no other caller touches s_displaySave).
static void applyConfigBodyTo(SaveResult *resPtr, const char *body, size_t total) {
  SaveResult &res = *resPtr;
  res.ok = false;
  RT_LOG("Display config POST: %u bytes\n", (unsigned)total);
  if (total >= CONFIG_POST_MAX) {
    snprintf(res.msg, sizeof(res.msg), "Settings too large (%u bytes, limit %u)", (unsigned)total, (unsigned)CONFIG_POST_MAX);
    return;
  }
  JsonDocument doc(json_psram_allocator());
  DeserializationError err = deserializeJson(doc, body, total);
  if (err) {
    snprintf(res.msg, sizeof(res.msg), "The board could not read the settings (%s)", err.c_str());
    RT_LOG("%s\n", res.msg);
    return;
  }
  if (!doc.is<JsonArray>()) {
    strlcpy(res.msg, "The settings were not a list of pages", sizeof(res.msg));
    return;
  }
  gauge_config_pages_from_json(doc.as<JsonArray>(), gauge_config_get_pages());
  bool saved = gauge_config_save();
  if (saved) {
    res.ok = true;
    res.msg[0] = '\0';
  } else {
    snprintf(res.msg, sizeof(res.msg), "NOT saved to flash: %s. The change is active until the next reboot.", gauge_config_last_error());
    RT_LOG("%s\n", res.msg);
  }
}

static void applyConfigBody(const char *body, size_t total) { applyConfigBodyTo(&s_displaySave, body, total); }

// Public entry point for a config that arrived some way other than the web editor's own POST - right now that's
// just a hub push over ESP-NOW (config_chunk.h / espnow_link.cpp), reassembled and CRC-checked before this is
// ever called. Same pipeline, same validation, same gauge_config_save(); errMsg gets a short reason on failure.
bool web_monitor_apply_config_json(const char *body, size_t total, char *errMsg, size_t errMsgLen) {
  SaveResult res;
  applyConfigBodyTo(&res, body, total);
  if (!res.ok && errMsg && errMsgLen) strlcpy(errMsg, res.msg, errMsgLen);
  return res.ok;
}

#define SD_MOUNT_POINT "/sd_card"

static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");

static const char INDEX_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH</title>" PH_STYLE
R"rawliteral(<style>
    .dash-nav { display:flex; justify-content:space-between; padding:0 16px; margin-bottom:10px; }
    .dash-nav button { background:#4dd0e1; color:#000; border:none; border-radius:6px; padding:8px 14px; }
    .cellgrid { display:grid; gap:3px; padding:0 3px 3px; min-height:600px; }
    .layout-1 { grid-template-columns: 1fr; grid-template-rows: 1fr; }
    .layout-2up { grid-template-columns: 1fr; grid-template-rows: 1fr 1fr; }
    .layout-3up { grid-template-columns: 1fr 1fr; grid-template-rows: 1fr 1fr; }
    .layout-3up .c0 { grid-column: 1 / 3; }
    .layout-2x2 { grid-template-columns: 1fr 1fr; grid-template-rows: 1fr 1fr; }
    .dcell { background:#0d1b2a; border:1px solid #223; display:flex; flex-direction:column; align-items:center; justify-content:center; container-type:inline-size; padding:8px 0; }
    .dcell .cap { font-size:0.85em; color:#4dd0e1; }
    .dcell .units { font-size:0.85em; color:#a0a0a0; }
    .dcell .val { font-size:2.2em; font-weight:bold; margin-top:4px; white-space:nowrap; }
    /* The cell's "Value Text Size" setting (--fs), but never wider than the cell: 26% of the cell's width per character-ish.
       Browsers too old for cqw ignore this line and keep the fixed size above. */
    .dcell .val { font-size:min(var(--fs, 2.2em), 26cqw); }
    .dcell .warn { color:#ff4444; }
    .empty-msg { padding:20px; text-align:center; color:#888; }
    .statusline { display:flex; align-items:center; gap:8px; padding:0 16px 8px; font-size:0.78em; color:#aaa; }
    #dot { width:10px; height:10px; border-radius:50%; background:#666; flex:none; }
    #dot.st-ok { background:#2ecc71; }
    #dot.st-warn { background:#f5a623; }
    #dot.st-bad { background:#e74c3c; }
    .cellgrid.indhost { display:block; min-height:0; padding:0; }
    .indgrid { display:grid; grid-template-columns:repeat(var(--cols,2),1fr); gap:8px; padding:8px 8px 16px; }
    .lamp { container-type:inline-size; display:flex; align-items:center; justify-content:center; aspect-ratio:1.6 / 1; border-radius:14px;
            border:2px solid rgba(255,255,255,.25); font-weight:bold; text-align:center; overflow:hidden; }
    .lamp span { font-size:min(1.5em, 17cqw); padding:0 4px; }
    .slist { padding:0 12px 16px; }
    .spage { color:#4dd0e1; font-weight:bold; margin:14px 0 4px; }
    .srow { display:flex; justify-content:space-between; gap:10px; padding:7px 4px; border-bottom:1px solid #223; }
    .srow .nm { color:#ccc; }
    .srow .nm small { color:#777; }
    .srow .vv { font-family:monospace; font-weight:bold; white-space:nowrap; }
    .srow .vv.warn { color:#ff4444; }
    .srow .vv.on { color:#2ecc71; }
    .srow .vv.off { color:#777; }
    .simbar { display:none; background:#f5a623; color:#000; font-weight:bold; text-align:center; padding:6px; margin:0 3px 6px; border-radius:6px; font-size:0.85em; }
    .simbar.on { display:block; }
    #cellgrid { max-width:560px; }
    .statusline { padding:0 0 8px; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(
    <h1>Monitor</h1>
    <div class="statusline"><span id="dot"></span><span id="stext">Connecting...</span></div>
    <div class="simbar" id="simbar">SIMULATED DATA from the hub - not from the ECU</div>
    <div id="cellgrid"></div>
)rawliteral" PH_CLOSE
R"rawliteral(
<script>
    document.getElementById("build").textContent = "build ...";
    const CELLS_PER_LAYOUT = [1, 2, 3, 4];
    const SIGNAL_NAMES = {1:"RPM",2:"Coolant Temp",3:"MAP/Boost",4:"AFR",5:"Oil Pressure",6:"Oil Temp",7:"Fuel Pressure",8:"Ethanol %",9:"Throttle Position",10:"Battery Voltage",
      11:"Rev Limiter",12:"Main Relay",13:"Fuel Pump",14:"Check Engine",15:"O2 Heater",16:"Lambda Protection",17:"Fan 1",18:"Fan 2",19:"Brake Pedal",
      20:"EGT",21:"Intake Air Temp",22:"Ambient Temp",23:"Humidity",24:"Fuel Level",25:"Speed",26:"GPS Speed",27:"GPS Satellites"};
    let webPages = [];          // the round screen's own pages (/gauges.json)
    let signalValues = {};      // signals that currently have live data, keyed by signal id

// ---- indicator lamps (an "indicators page" is a grid of on/off lamps) ----
let lampOn = {};            // "page:lamp" -> is it on? Remembered between updates, for the hysteresis band
const escHtml = s => String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
const hex6 = n => "#" + ((Number(n) >>> 0) & 0xFFFFFF).toString(16).padStart(6, "0");

// Is a lamp on? The same rule as the round display (gauge_indicator_next in gauge_indicators.h; tests/host/test_front_page.js
// runs both through the same cases): above = on when value > threshold, below = on when value < threshold; once on it
// stays on until the value is `hysteresis` back past the threshold. No data, or no usable number: OFF.
function indicatorNext(wasOn, hasData, value, op, threshold, hysteresis) {
  if (!hasData || !Number.isFinite(value) || !Number.isFinite(threshold)) return false;
  const h = hysteresis > 0 ? hysteresis : 0;
  if (op === 1) return wasOn ? !(value >= threshold + h) : (value < threshold);
  return wasOn ? !(value <= threshold - h) : (value > threshold);
}

// Re-evaluates every lamp on every indicators page (hidden pages too, so a lamp's memory is right when you flip to its page).
function updateLamps() {
  webPages.forEach((pg, pi) => {
    if (pg.kind !== 1) return;
    (pg.indicators || []).forEach((l, li) => {
      const raw = signalValues[l.signal];
      lampOn[pi + ":" + li] = indicatorNext(!!lampOn[pi + ":" + li], raw !== undefined, raw, l.op, l.threshold, l.hysteresis);
    });
  });
}

    let live = { fps: 0, ids: 0 };
    let ws = null;
    let lastMsg = 0;            // when the last message arrived (0 = none since this connection opened)
    let retryMs = 1000;

    // Every sensor the round screen uses, one line each, grouped by page, live.
    // Reads the screen's own pages (/gauges.json), so there is nothing extra to set up.
    function cellValueText(c, raw) {
      if (raw === undefined) return { text: "--", warn: false };
      if (c.signal === 44) {   // the clock (minutes since midnight)
        const t = Math.floor(raw * 60) % 86400, h = Math.floor(t / 3600), m = Math.floor(t / 60) % 60, s = t % 60, p2 = n => String(n).padStart(2, "0");
        const st = Number(c.decimals) || 0;
        return { text: st === 2 ? p2(h) + ":" + p2(m) + ":" + p2(s) : st === 1 ? p2(h) + ":" + p2(m) : ((h % 12) || 12) + ":" + p2(m) + (h < 12 ? " AM" : " PM"), warn: false };
      }
      const div = c.value_divisor || 1;
      const scaled = raw / div;
      const dec = [0, 1, 2].includes(Number(c.decimals)) ? Number(c.decimals) : 1;
      const warn = !!c.has_warning && (c.warning_above ? scaled > c.warning_threshold : scaled < c.warning_threshold);
      return { text: scaled.toFixed(dec), warn };
    }
    function render() {
      const list = document.getElementById("cellgrid");
      updateLamps();
      const used = webPages.map((pg, pi) => ({ pg, pi })).filter(x => x.pg.enabled !== false);
      if (used.length === 0) { list.className = "slist"; list.innerHTML = "<p class='empty-msg'>No pages on this screen yet.<br>Set them up in the Gauge Editor.</p>"; return; }
      list.className = "slist";
      list.innerHTML = used.map(({ pg, pi }) => {
        let rows = "";
        if (pg.kind === 1) {
          rows = (pg.indicators || []).map((l, li) => {
            const on = !!lampOn[pi + ":" + li];
            const name = l.on_text || l.off_text || ("Lamp " + (li + 1));
            return `<div class="srow"><span class="nm">${escHtml(name)} <small>lamp</small></span><span class="vv ${on ? "on" : "off"}">${on ? "ON" : "off"}</span></div>`;
          }).join("");
        } else {
          const n = CELLS_PER_LAYOUT[pg.layout] || (pg.cells || []).length;
          rows = (pg.cells || []).slice(0, n).filter(c => c.enabled && c.signal).map(c => {
            const v = cellValueText(c, signalValues[c.signal]);
            const name = c.caption || SIGNAL_NAMES[c.signal] || ("Signal " + c.signal);
            const units = c.units || "";
            return `<div class="srow"><span class="nm">${escHtml(name)}</span><span class="vv ${v.warn ? "warn" : ""}">${v.text}${units && v.text !== "--" ? " " + escHtml(units) : ""}</span></div>`;
          }).join("");
        }
        if (!rows) rows = "<div class='srow'><span class='nm'><small>nothing set on this page</small></span></div>";
        return `<div class="spage">Page ${pi + 1}${pg.name ? ": " + escHtml(pg.name) : ""}</div>` + rows;
      }).join("");
    }

    // The status line says WHY the numbers are or aren't updating, instead of
    // leaving "--" to mean five different things.
    function setStatus(cls, text) {
      document.getElementById("dot").className = cls;
      document.getElementById("stext").textContent = text;
    }

    function updateStatus() {
      if (!ws || ws.readyState === 3 || ws.readyState === 2) { setStatus("st-bad", "Disconnected - retrying..."); return; }
      if (ws.readyState === 0) { setStatus("st-warn", "Connecting..."); return; }
      if (lastMsg === 0) { setStatus("st-warn", "Connected - waiting for the first update..."); return; }
      const age = Date.now() - lastMsg;
      if (age > 3000) { setStatus("st-warn", "No updates from the board for " + Math.round(age / 1000) + "s"); return; }
      const n = Object.keys(signalValues).length;
      if (n > 0) setStatus("st-ok", "Live - " + n + " signal" + (n === 1 ? "" : "s") + " - CAN " + live.fps + " frames/s");
      else if (live.fps === 0) setStatus("st-warn", "Connected, but no CAN frames are arriving (check CAN wiring and ECU power)");
      else setStatus("st-warn", "CAN frames arriving (" + live.fps + "/s) but none decoded - this ECU's frames are not known (see the hub's Sensors page)");
    }

    // Opens the live connection, and reopens it whenever it drops. It used
    // to open once and never retry, so one dropped connection left the page
    // on "--" forever with no sign anything was wrong.
    function connect() {
      if (ws && ws.readyState <= 1) return;           // already connecting or open
      const sock = new WebSocket("ws://" + location.host + "/ws");
      ws = sock;
      lastMsg = 0;
      sock.onopen = () => { retryMs = 1000; updateStatus(); };
      sock.onmessage = (event) => {
        let m;
        try { m = JSON.parse(event.data); } catch (e) { return; }
        lastMsg = Date.now();
        signalValues = m.v || {};
        live.fps = m.fps || 0;
        live.ids = m.ids || 0;
        document.getElementById("simbar").className = m.sim ? "simbar on" : "simbar";
        render();
        updateStatus();
      };
      sock.onclose = () => {
        if (ws === sock) ws = null;
        signalValues = {};          // no connection means we don't know the values: show "--", not frozen numbers
        lampOn = {};                // ... and every lamp goes dark
        document.getElementById("simbar").className = "simbar";
        render();
        updateStatus();
        setTimeout(connect, retryMs);
        retryMs = Math.min(retryMs * 2, 5000);
      };
      sock.onerror = () => { try { sock.close(); } catch (e) {} };
      updateStatus();
    }

    // Once a second: refresh the status text, and drop a connection that is
    // "open" but has gone silent (the board broadcasts every 500ms).
    setInterval(() => {
      if (ws && ws.readyState === 1 && lastMsg !== 0 && Date.now() - lastMsg > 8000) { try { ws.close(); } catch (e) {} }
      updateStatus();
    }, 1000);

    // A phone that was asleep or in another app comes back with a dead connection.
    document.addEventListener("visibilitychange", () => { if (!document.hidden) connect(); });

    // The two requests run one after the other, not together - this board
    // handles one at a time much more reliably.
    async function loadPages() {
      try {
        const res = await fetch("/gauges.json");
        webPages = await res.json();
        try { for (const s of await (await fetch("/signals.json")).json()) if (s.custom && !s.unused) SIGNAL_NAMES[s.id] = s.name; } catch (e) {}   // custom slot names
        render();
      } catch (e) {
        document.getElementById("cellgrid").innerHTML = "<p class='empty-msg'>Could not load the page layout - retrying...</p>";
        setTimeout(loadPages, 3000);
        return;
      }
      loadBuild();
    }

    async function loadBuild() {
      try {
        const res = await fetch("/status.json");
        const st = await res.json();
        let t = (st.link && st.link.name ? st.link.name + " | " : "") + "build " + st.build + " - " + st.compiled;
        if (st.fps !== undefined) t += " | " + st.fps + " fps, drawing " + st.lvgl_busy + "%";
        const L = st.link;
        if (L) {
          if (L.auto) t += " | automatic";
          t += L.role === "remote"
            ? " | Remote board, " + (L.last_ms < 0 ? "no packets yet" : L.pps + " packets/s from " + L.from) + ", ch " + L.channel
            : " | Main board, sending " + L.pps + " packets/s, ch " + L.channel;
        }
        const el = document.getElementById("build");
        el.textContent = t;
        // Main board: the remotes it hears, sorted by IP, each a link to that board's own gauge editor
        const bs = (L && L.boards ? L.boards : []).filter(b => b.age_ms < 10000)
          .sort((a, b) => a.ip.split(".").map(Number)[3] - b.ip.split(".").map(Number)[3]);
        bs.forEach((b, i) => {
          el.appendChild(document.createElement("br"));
          const a = document.createElement("a");
          a.href = "http://" + b.ip + "/gauges"; a.target = "_blank";
          a.textContent = (b.name || ("Remote " + (i + 1))) + ": " + b.ip + " (build " + b.build + ")";
          el.appendChild(a);
          if (b.build !== st.build) el.appendChild(document.createTextNode(" - different build, flash it"));
        });
      } catch (e) {
        setTimeout(loadBuild, 5000);
      }
    }

    connect();
    loadPages();
  </script>
</body>
</html>
)rawliteral";
static const char GAUGES_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH Gauge Config</title>" PH_STYLE
R"rawliteral(<style>
    h2 { font-size: 1em; color:#4dd0e1; margin:4px 0; }
    .page-card { background:#0a0a0a; border:1px solid #333; border-radius:8px; padding:12px; margin-bottom:14px; }
    .page-header { display:flex; justify-content:space-between; align-items:center; gap:8px; flex-wrap:wrap; }
    .cell { background:#111; border-radius:8px; padding:10px; margin-top:10px; }
    .cell label { display:block; font-size:0.78em; color:#4dd0e1; margin-top:5px; }
    .cell input, .cell select { width:100%; box-sizing:border-box; padding:4px; margin-top:2px; }
    .cell input[type=checkbox] { width:auto; margin:0 6px 0 0; }
    .row2 { display:flex; gap:8px; }
    .row2 > div { flex:1; }
    button { padding:8px 12px; background:#4dd0e1; color:#000; border:none; border-radius:6px; margin:2px; }
    button.danger { background:#F44336; color:#fff; }
    .bulk { background:#111; border-radius:8px; padding:14px; margin-bottom:14px; }
    .bulk-title { font-weight:bold; }
    .bulk-sub { font-size:0.78em; color:#888; margin:2px 0 12px; }
    .bulk-colors { display:grid; grid-template-columns:repeat(3,1fr); gap:10px; margin-bottom:12px; }
    .bulk-colors label { display:flex; flex-direction:column; gap:5px; font-size:0.78em; color:#4dd0e1; }
    .bulk-colors input[type=color] { width:100%; height:38px; padding:2px; border:1px solid #333; border-radius:6px; background:#000; }
    .bulk-apply { width:100%; margin:0; }
    .hint { font-size:0.75em; color:#888; margin:2px 0; }
    .dialbox { display:flex; gap:12px; align-items:center; margin-top:6px; }
    .dialform { flex:1; }
    .dialprev { flex:none; width:96px; text-align:center; }
    .dialcap { font-size:0.7em; color:#888; }
    .zonebox { background:#0d0d0d; border:1px solid #222; border-radius:8px; padding:8px; margin:8px 0; }
    .zonerow { display:flex; align-items:center; gap:8px; margin:4px 0; }
    .zonerow label { flex:1; }
    .zonerow input[type=number] { width:92px; margin:0; }
    .pname { width:9em; margin:0 6px; }
    .copyrow { display:flex; flex-wrap:wrap; gap:6px; align-items:center; font-size:0.85em; color:#aaa; margin:4px 0 6px; }
    .copyrow select { width:auto; margin:0; }
    .pagebody { display:flex; gap:14px; align-items:flex-start; flex-wrap:wrap; }
    .lmap { flex:0 0 210px; text-align:center; } .pagecell { flex:1 1 420px; min-width:0; }
    .cell { display:flex; flex-direction:row-reverse; gap:12px; align-items:flex-start; }
    .cellmain { flex:1 1 auto; min-width:0; } .cellside { flex:0 0 auto; position:sticky; top:8px; }
    @media (max-width:760px) { .cell { flex-direction:column; } .cellside { position:static; align-self:center; } }
    details.grp { border:1px solid #263238; border-radius:6px; margin:8px 0; padding:0 10px; background:#0d0d0d; }
    details.grp > summary { cursor:pointer; color:#4dd0e1; font-weight:bold; padding:8px 0; }
    details.grp[open] { padding-bottom:8px; }
    .screenwrap { text-align:center; margin:6px 0 10px; }
    .screenprev { border:1px solid #333; border-radius:6px; max-width:100%; height:auto; }
    .addpage { width:100%; margin:0 0 14px; background:none; border:1px dashed #4dd0e1; color:#4dd0e1; }
    #status, #boot { text-align:center; margin:8px 0; color:#4dd0e1; min-height:1.2em; }
    #status:empty, #boot:empty { display:none; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>Gauge Configuration</h1>
  <label style="display:flex;gap:8px;align-items:center;color:#999;font-size:13px"><input type="checkbox" style="width:auto" onchange="SHOW_ALL=this.checked;renderPages()"> Show signals with no source yet (lists show only what this system has had data for)</label>
  <div id="status"></div>
  <div id="boot">Page script has not started yet...</div>

  <div class="bulk">
    <div class="bulk-title">Apply to ALL cells</div>
    <div class="bulk-sub">Sets every cell on every page. Click Save afterward to keep it.</div>
    <label>Color preset <select id="bulkPreset" onchange="if(this.value!=='')pickBulkPreset(+this.value)"></select></label>
    <div class="bulk-colors">
      <label>Needle<input type="color" id="bulkNeedle" value="#ffffff"></label>
      <label>Tick / Dial<input type="color" id="bulkTick" value="#ffffff"></label>
      <label>Background<input type="color" id="bulkBg" value="#000000"></label>
    </div>
    <button type="button" class="bulk-apply" onclick="applyColorsToAll()">Apply colors to All</button>
    <div class="bulk-colors" style="margin-top:12px">
      <label>Needle gap at center %<input type="number" id="bulkHub" min="0" max="60" value="0"></label>
      <label>Needle short of tip %<input type="number" id="bulkTip" min="0" max="60" value="0"></label>
      <label>Needle thickness px<input type="number" id="bulkNw" min="1" max="20" value="6"></label>
    </div>
    <button type="button" class="bulk-apply" onclick="applyNeedleToAll()">Apply needle to All</button>
    <div class="bulk-colors" style="margin-top:12px">
      <label>Caption text size<select id="bulkCap"><option value="0">Normal</option><option value="14">14 Small</option><option value="20">20</option><option value="28" selected>28 Medium</option><option value="36">36 Large</option><option value="48">48 XL</option></select></label>
    </div>
    <button type="button" class="bulk-apply" onclick="applyCaptionToAll()">Apply caption size to All</button>
  </div>

  <button type="button" class="addpage" onclick="addPage()">+ Add Page</button>
  <button type="button" class="addpage" onclick="addIndicatorPage()">+ Add Indicators Page</button>
  <div id="pages"></div>
  <button onclick="save()">Save</button>
  <button onclick="saveAndReboot()">Save &amp; Reboot Board</button>
  <p class="hint">The round display only picks up changes after the board restarts. Save &amp; Reboot does both.</p>

  
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
)rawliteral" GAUGE_ICONS_JS R"rawliteral(
    window.onerror = function(msg, src, line) { document.getElementById("boot").textContent = "Script error: " + msg + " (line " + line + ")"; };
    document.getElementById("boot").textContent = "";
    const SIGNALS = ["None","RPM","Coolant Temp","MAP/Boost","AFR","Oil Pressure","Oil Temp","Fuel Pressure","Ethanol %","Throttle Position","Battery Voltage"];
    const LAYOUTS = ["1 Cell (full screen)","2-Up (stacked)","3-Up (1 top, 2 bottom)","2x2 Grid"];
    const CELLS_PER_LAYOUT = [1, 2, 3, 4];
    const GAUGE_TYPES = ["Needle Meter", "Number", "Half-Moon", "Trend Graph", "Bar"];
    // Readout text sizes (px). Must match GAUGE_VALUE_SIZES in gauge_style.h. A size too big for its cell shrinks to the biggest that fits.
    const VALUE_SIZES = [[14,"14 Small"],[28,"28 Medium"],[36,"36 Large"],[48,"48 XL"],[64,"64 2XL"],[80,"80 3XL"],[96,"96 4XL"],[120,"120 Max"]];
    let loaded = false;
    let pages = [];
    let signalActivity = []; // [{id, name, age_ms}], sorted most-active first

    function emptyCell() {
      return { enabled:false, signal:0, gauge_type:0, min:0, max:100, rest:0, caption:"",
        needle_color:0xFFFFFF, tick_color:0xFFFFFF, bg_color:0x000000, value_divisor:1.0,
        tick_count:26, major_nth:5, refresh_hz:10, show_value:false, value_font_size:28, decimals:1, h_align:0, tick_font_size:28, caption_font_size:0, caption_on_face:false, units:"", v_align:0, start_deg:225, end_deg:135,
        low_crit_on:false, low_crit:0, low_warn_on:false, low_warn:0, high_warn_on:false, high_warn:0, high_crit_on:false, high_crit:0, zone_style:1, needle_hub_pct:0, needle_tip_pct:0, needle_w:6, needle_glow:false, icon:0, icon_pos:0, icon_size:0, dial_x:0, dial_y:0, peak_hold:false, peak_hold_s:3, text_xy:false, cap_x:0, cap_y:0, val_x:0, val_y:0,
        has_warning:false, warning_threshold:0, warning_above:false, alert_fullscreen:false, history_sec:30, ref_enabled:false, ref_value:0, bar_dir:0, smooth_ms:0 };
    }

    var SHOW_ALL = false;   // "Show signals with no source": every signal, not just those this system has had data for
    function signalOptionsHtml(selected) {
      // Alphabetical, so a signal is always in the same place; "(live)" says which ones have data now.
      const sorted = signalActivity.slice().sort((a, b) => a.name.localeCompare(b.name));
      let html = `<option value="0" ${selected===0?"selected":""}>None</option>`;
      for (const s of sorted) {
        if (s.id === 0 || s.flag) continue;   // ECU on/off flags belong on an indicators page, not on a gauge
        if (s.unused && s.id !== selected) continue;   // a custom slot not set up on the hub yet
        if (s.nosrc && !SHOW_ALL && s.id !== selected) continue;   // no source on this system (no hub, no sensor)
        const liveTag = s.age_ms < 5000 ? " (live)" : (s.age_ms > 1e8 ? " (no data)" : ` (${Math.round(s.age_ms/1000)}s ago)`);
        html += `<option value="${s.id}" ${selected===s.id?"selected":""}>${s.name}${liveTag}</option>`;
      }
      return html;
    }

    // Folding setting groups in a cell: which are open is remembered while the page is open (Signal open at first).
    const GROUP_OPEN = { signal: true };
    function openGroup(g) { return !!GROUP_OPEN[g]; }
    function noteGroup(g, open) { GROUP_OPEN[g] = open; }
    function renderCell(pIdx, cIdx, c) {
      return `
        <div class="cell">
         <div class="cellside"><div class="screenwrap" id="prev_${pIdx}_${cIdx}">${previewSvg(c, (pages[pIdx] && Number(pages[pIdx].layout)) || 0, cIdx, false, pages[pIdx] && Number(pages[pIdx].layout) === 1 ? pages[pIdx].cells[1 - cIdx] : null)}</div></div>
         <div class="cellmain">
          <label><input type="checkbox" ${c.enabled?"checked":""} onchange="pages[${pIdx}].cells[${cIdx}].enabled=this.checked; renderPages();"> Cell ${cIdx+1} enabled</label>
          ${copyCellHtml(pIdx, cIdx)}
          ${!c.enabled ? "" : `
          <details class="grp" data-g="signal" ${openGroup("signal") ? "open" : ""} ontoggle="noteGroup('signal', this.open)"><summary>Signal and scale</summary>
          <label>Signal <select onchange="setCellSignal(${pIdx},${cIdx},parseInt(this.value))">${signalOptionsHtml(c.signal)}</select></label>
          <label>Gauge Type <select onchange="changeGaugeType(${pIdx},${cIdx},parseInt(this.value))">
            ${GAUGE_TYPES.map((t,v)=>`<option value="${v}" ${c.gauge_type===v?"selected":""}>${t}</option>`).join("")}
          </select></label>
          <div class="row2">
            <div><label>Min <input type="number" value="${c.min}" onchange="pages[${pIdx}].cells[${cIdx}].min=parseInt(this.value)"></label></div>
            <div><label>Max <input type="number" value="${c.max}" onchange="pages[${pIdx}].cells[${cIdx}].max=parseInt(this.value)"></label></div>
            <div><label>Rest <input type="number" value="${c.rest}" onchange="pages[${pIdx}].cells[${cIdx}].rest=parseInt(this.value)"></label></div>
          </div>
          <div class="row2">
            <div><label>Value Divisor <input type="number" step="any" value="${c.value_divisor}" onchange="pages[${pIdx}].cells[${cIdx}].value_divisor=parseFloat(this.value)"></label></div>
            <div><label>Tick Count <input type="number" value="${c.tick_count}" onchange="pages[${pIdx}].cells[${cIdx}].tick_count=parseInt(this.value)"></label></div>
            <div><label>Major Every Nth <input type="number" value="${c.major_nth}" onchange="pages[${pIdx}].cells[${cIdx}].major_nth=parseInt(this.value)"></label></div>
          </div>
          <div class="row2">
            <div><label>Refresh Rate (Hz) <input type="number" value="${c.refresh_hz}" onchange="pages[${pIdx}].cells[${cIdx}].refresh_hz=parseInt(this.value)"></label></div>
            <div><label><input type="checkbox" ${c.show_value?"checked":""} onchange="pages[${pIdx}].cells[${cIdx}].show_value=this.checked"> Show value</label></div>
          </div>
          ${c.gauge_type===3 ? `
          <div class="row2">
            <div><label>History (seconds, 2-600) <input type="number" min="2" max="600" value="${c.history_sec}" onchange="pages[${pIdx}].cells[${cIdx}].history_sec=parseInt(this.value)"></label></div>
            <div><label><input type="checkbox" ${c.ref_enabled?"checked":""} onchange="pages[${pIdx}].cells[${cIdx}].ref_enabled=this.checked"> Reference line</label></div>
            <div><label>Reference value <input type="number" step="any" value="${c.ref_value}" onchange="pages[${pIdx}].cells[${cIdx}].ref_value=parseFloat(this.value)"></label></div>
          </div>
          <p style="font-size:0.75em;color:#888;margin:2px 0">Trend graphs take 100 samples across the history window and ignore Refresh Rate. Min and Max set the vertical range.</p>
          ` : ""}
          ${c.gauge_type===4 ? `
          <label>Bar direction <select onchange="setCellField(${pIdx},${cIdx},'bar_dir',parseInt(this.value))">${["Horizontal (fills to the right)","Vertical (fills upward)"].map((t,i)=>`<option value="${i}" ${(c.bar_dir||0)===i?"selected":""}>${t}</option>`).join("")}</select></label>
          <div class="zonebox">
            <strong>Warning zones</strong>
            <p class="hint">The bar turns yellow inside a warning zone and red inside a critical one. Values in the bar's own units.</p>
            ${[["low_crit", "Low critical (red) up to"], ["low_warn", "Low warning (yellow) up to"], ["high_warn", "High warning (yellow) from"], ["high_crit", "High critical (red) from"]].map(([k, name]) => `
            <div class="zonerow">
              <label><input type="checkbox" ${c[k + "_on"] ? "checked" : ""} onchange="toggleZone(${pIdx},${cIdx},'${k}',this.checked)"> ${name}</label>
              <input type="number" step="1" value="${c[k]}" ${c[k + "_on"] ? "" : "disabled"} onchange="setZone(${pIdx},${cIdx},'${k}',this.value); renderPages();">
            </div>`).join("")}
          </div>` : ""}
          ${c.gauge_type!==3 ? `<label>Smoothing (ms, 0 = off, up to 2000) <input type="number" min="0" max="2000" step="50" value="${c.smooth_ms||0}" onchange="setCellField(${pIdx},${cIdx},'smooth_ms',Math.min(2000,Math.max(0,parseInt(this.value)||0)))"></label>
          <p class="hint">Calms a jumpy reading: the needle, bar or number eases toward each new value. 150 to 300 ms suits most gauges.</p>` : ""}
          </details>
          <details class="grp" data-g="text" ${openGroup("text") ? "open" : ""} ontoggle="noteGroup('text', this.open)"><summary>Text: caption, icon, value</summary>
          <label>Caption <input type="text" value="${escHtml(c.caption)}" onchange="pages[${pIdx}].cells[${cIdx}].caption=this.value"></label>
          <div class="row2">
            <div><label>Icon ${iconSvg(c.icon || 0)} <select onchange="setCellField(${pIdx},${cIdx},'icon',parseInt(this.value))">${ICONS.map((ic,i)=>`<option value="${i}" ${(c.icon||0)===i?"selected":""}>${ic[0]}</option>`).join("")}</select></label></div>
            <div><label>Icon position <select onchange="setCellField(${pIdx},${cIdx},'icon_pos',parseInt(this.value))" ${c.icon ? "" : "disabled"}>${["Left of the caption","Above the caption","Instead of the caption"].map((t,i)=>`<option value="${i}" ${(c.icon_pos||0)===i?"selected":""}>${t}</option>`).join("")}</select></label></div>
          </div>
          <div class="row2">
            <div><label>Icon size <select onchange="setCellField(${pIdx},${cIdx},'icon_size',parseInt(this.value))" ${c.icon ? "" : "disabled"}>${[[0,"Auto (follows the caption)"],[14,"14 px"],[20,"20 px"],[28,"28 px"],[36,"36 px"],[48,"48 px"]].map(([v,t])=>`<option value="${v}" ${(Number(c.icon_size)||0)===v?"selected":""}>${t}</option>`).join("")}</select></label></div>
            <div></div>
          </div>
          <div class="row2">
            <div><label>Caption size <select onchange="setCellField(${pIdx},${cIdx},'caption_font_size',parseInt(this.value))">${captionSizeOptions(c.caption_font_size)}</select></label></div>
            <div><label>Units <input type="text" maxlength="7" value="${escHtml(c.units || "")}" placeholder="e.g. psi" oninput="setCellField(${pIdx},${cIdx},'units',this.value)"></label></div>
          </div>
          <label>Value Text Size
            <select onchange="pages[${pIdx}].cells[${cIdx}].value_font_size=parseInt(this.value)">
              ${VALUE_SIZES.map(([v,n])=>`<option value="${v}" ${c.value_font_size===v?"selected":""}>${n}</option>`).join("")}
            </select>
          </label>
          ${c.signal === 44 ? `<label>Clock style
            <select onchange="setCellField(${pIdx},${cIdx},'decimals',parseInt(this.value))">${[[0,"12-hour (2:32 PM)"],[1,"24-hour (14:32)"],[2,"24-hour with seconds (14:32:05)"]].map(([v,n]) => `<option value="${v}" ${(Number(c.decimals)||0)===v?"selected":""}>${n}</option>`).join("")}</select></label>
          <p class="hint">The time comes from the hub's GPS (time zone on the hub's Clock card). Shows -- until the GPS has given it.</p>` : `<label>Decimals
            <select onchange="setCellField(${pIdx},${cIdx},'decimals',parseInt(this.value))">${decimalsOptions(c.decimals)}</select></label>`}
          <label>Caption alignment
            <select onchange="setCellField(${pIdx},${cIdx},'h_align',parseInt(this.value))">${[[0,"Center"],[1,"Left"],[2,"Right"]].map(([v,n]) => `<option value="${v}" ${(c.h_align||0)===v?"selected":""}>${n}</option>`).join("")}</select></label>
          <label><input type="checkbox" ${c.text_xy?"checked":""} onchange="setTextXY(${pIdx},${cIdx},this.checked)"> Place text by coordinates</label>
          ${c.text_xy ? `<div class="row2">
            <div><label>Caption X <input type="number" min="-300" max="300" value="${c.cap_x||0}" onchange="setCellField(${pIdx},${cIdx},'cap_x',parseInt(this.value)||0)"></label></div>
            <div><label>Caption Y <input type="number" min="-300" max="300" value="${c.cap_y||0}" onchange="setCellField(${pIdx},${cIdx},'cap_y',parseInt(this.value)||0)"></label></div>
          </div><div class="row2">
            <div><label>Value X <input type="number" min="-300" max="300" value="${c.val_x||0}" onchange="setCellField(${pIdx},${cIdx},'val_x',parseInt(this.value)||0)"></label></div>
            <div><label>Value Y <input type="number" min="-300" max="300" value="${c.val_y||0}" onchange="setCellField(${pIdx},${cIdx},'val_y',parseInt(this.value)||0)"></label></div>
          </div>
          <p class="hint">Pixels from the cell's centre: X to the right, Y down. Units sit under the value. Caption alignment is ignored while this is on.</p>` : ""}
          <p class="hint">Value text size is the big number. A size too big for the cell shrinks to the largest that fits.</p>
          ${(c.gauge_type === 0 || c.gauge_type === 2) ? `<label><input type="checkbox" ${c.caption_on_face ? "checked" : ""} onchange="setCellField(${pIdx},${cIdx},'caption_on_face',this.checked)"> Show the caption on the dial face (above the hub)</label>` : ""}
          </details>
          <details class="grp" data-g="look" ${openGroup("look") ? "open" : ""} ontoggle="noteGroup('look', this.open)"><summary>Look: dial, needle, colours</summary>
          <label>Color preset <select onchange="if(this.value!=='')applyCellPreset(${pIdx},${cIdx},+this.value)">${presetOptions()}</select></label>
          <label>Needle Color <input type="color" value="#${c.needle_color.toString(16).padStart(6,'0')}" onchange="pages[${pIdx}].cells[${cIdx}].needle_color=parseInt(this.value.substring(1),16)"></label>
          <label>Tick/Dial Color <input type="color" value="#${c.tick_color.toString(16).padStart(6,'0')}" onchange="pages[${pIdx}].cells[${cIdx}].tick_color=parseInt(this.value.substring(1),16)"></label>
          <label>Background Color <input type="color" value="#${c.bg_color.toString(16).padStart(6,'0')}" onchange="pages[${pIdx}].cells[${cIdx}].bg_color=parseInt(this.value.substring(1),16)"></label>
          ${c.gauge_type !== 3 && c.gauge_type !== 4 ? `<label>Gauge position in the cell
            <select onchange="setCellField(${pIdx},${cIdx},'v_align',parseInt(this.value))">${valignOptions(c.v_align)}</select></label>` : ""}
          ${(c.gauge_type === 0 || c.gauge_type === 2) ? `<div class="row2">
            <div><label>Move dial X (px) <input type="number" min="-300" max="300" value="${c.dial_x||0}" onchange="setCellField(${pIdx},${cIdx},'dial_x',parseInt(this.value)||0)"></label></div>
            <div><label>Move dial Y (px) <input type="number" min="-300" max="300" value="${c.dial_y||0}" onchange="setCellField(${pIdx},${cIdx},'dial_y',parseInt(this.value)||0)"></label></div>
          </div><p class="hint">Nudges the dial from its automatic spot: X to the right, Y down. Negative moves left / up.</p>` : ""}
          ${(c.gauge_type===0 || c.gauge_type===2) ? `
          <div class="row2">
            <div><label>Dial numbers
              <select onchange="pages[${pIdx}].cells[${cIdx}].tick_font_size=parseInt(this.value)">
                ${TICK_SIZES.map(([v,n])=>`<option value="${v}" ${(c.tick_font_size||28)===v?"selected":""}>${n}</option>`).join("")}
              </select>
            </label></div>
          </div>
          <div class="dialbox">
            <div class="dialform">
              <label>Dial start (degrees) <input type="number" step="1" value="${c.start_deg}" oninput="setAngle(${pIdx},${cIdx},'start_deg',this.value)"></label>
              <label>Dial end (degrees) <input type="number" step="1" value="${c.end_deg}" oninput="setAngle(${pIdx},${cIdx},'end_deg',this.value)"></label>
            </div>
            <div class="dialprev" id="dial_${pIdx}_${cIdx}">${dialSvg(c)}</div>
          </div>
          <p class="hint">0 is straight up and angles run clockwise (90 = 3 o'clock, 180 = straight down). The dial sweeps clockwise from start to end. Standard gauge: 225 to 135.</p>
          <div class="zonebox">
            <strong>Warning zones</strong>
            <p class="hint">Like TunerStudio: up to four thresholds, each switched on by itself. Values are in the dial's own units (between Min and Max). Red covers yellow where they overlap.</p>
            ${[["low_crit", "Low critical (red) up to"], ["low_warn", "Low warning (yellow) up to"], ["high_warn", "High warning (yellow) from"], ["high_crit", "High critical (red) from"]].map(([k, name]) => `
            <div class="zonerow">
              <label><input type="checkbox" ${c[k + "_on"] ? "checked" : ""} onchange="toggleZone(${pIdx},${cIdx},'${k}',this.checked)"> ${name}</label>
              <input type="number" step="1" value="${c[k]}" ${c[k + "_on"] ? "" : "disabled"} oninput="setZone(${pIdx},${cIdx},'${k}',this.value)">
            </div>`).join("")}
            <label>Show as
              <select onchange="setZoneStyle(${pIdx},${cIdx},parseInt(this.value))">
                <option value="1" ${(c.zone_style || 1) === 1 ? "selected" : ""}>Colored bands behind the ticks</option>
                <option value="2" ${c.zone_style === 2 ? "selected" : ""}>Colored tick marks</option>
                <option value="3" ${c.zone_style === 3 ? "selected" : ""}>Both</option>
              </select>
            </label>
          </div>
          <div class="row2">
            <div><label>Needle gap at center (%) <input type="number" min="0" max="60" step="1" value="${c.needle_hub_pct||0}" oninput="setTrim(${pIdx},${cIdx},'needle_hub_pct',this.value)"></label></div>
            <div><label>Needle short of tip (%) <input type="number" min="0" max="60" step="1" value="${c.needle_tip_pct||0}" oninput="setTrim(${pIdx},${cIdx},'needle_tip_pct',this.value)"></label></div>
          </div>
          <label><input type="checkbox" ${c.peak_hold?"checked":""} onchange="setCellField(${pIdx},${cIdx},'peak_hold',this.checked)"> Peak hold: a shadow needle stays at the highest reading</label>
          ${c.peak_hold ? `<label>Hold for (seconds, 1 to 10) <input type="number" min="1" max="10" value="${c.peak_hold_s||3}" onchange="setCellField(${pIdx},${cIdx},'peak_hold_s',Math.min(10,Math.max(1,parseInt(this.value)||3)))"></label>` : ""}
          <label>Needle thickness (px) <input type="number" min="1" max="20" step="1" value="${c.needle_w||6}" onchange="setCellField(${pIdx},${cIdx},'needle_w',Math.min(20,Math.max(1,parseInt(this.value)||6)))"></label>
          <label><input type="checkbox" ${c.needle_glow?"checked":""} onchange="setCellField(${pIdx},${cIdx},'needle_glow',this.checked)"> Needle glow: a soft halo of the needle colour behind it</label>
          <p class="hint">Needle length trim, as a percent of the dial's radius. 0 and 0 is the normal needle. Both ends together can trim at most 85.</p>
          ` : ""}
          </details>
          <details class="grp" data-g="warn" ${openGroup("warn") ? "open" : ""} ontoggle="noteGroup('warn', this.open)"><summary>Warning</summary>
          <label><input type="checkbox" ${c.has_warning?"checked":""} onchange="pages[${pIdx}].cells[${cIdx}].has_warning=this.checked"> Warning enabled</label>
          <div class="row2">
            <div><label>Threshold <input type="number" value="${c.warning_threshold}" onchange="pages[${pIdx}].cells[${cIdx}].warning_threshold=parseFloat(this.value)"></label></div>
            <div><label>Direction
              <select onchange="pages[${pIdx}].cells[${cIdx}].warning_above=(this.value==='1')">
                <option value="1" ${c.warning_above?"selected":""}>Above</option>
                <option value="0" ${!c.warning_above?"selected":""}>Below</option>
              </select>
            </label></div>
          </div>
          <label><input type="checkbox" ${c.alert_fullscreen?"checked":""} onchange="pages[${pIdx}].cells[${cIdx}].alert_fullscreen=this.checked"> Full-screen alert on ANY page (needs Warning enabled; engine running only; BOOT or tap dismisses for 30s)</label>
          </details>
          `}
         </div>
        </div>
      `;
    }

    // ---- dial start/end angles ----
    // Dial numbers (the numbers around a needle dial): -1 hides them.
    const TICK_SIZES = [[-1,"Hidden"],[14,"14 Small"],[28,"28 Medium"],[36,"36 Large"]];

    // Mirrors gauge_dial_resolve() in gauge_style.h, so the preview shows what the round display will draw:
    // angles are compass degrees (0 = straight up, clockwise); equal angles or a sliver under 10 degrees fall back to the standard dial.
    function dialGeometry(c) {
      const half = c.gauge_type === 2;
      const norm = d => ((Math.round(d) % 360) + 360) % 360;
      let s = norm(c.start_deg), e = norm(c.end_deg), sw = norm(e - s), standard = false;
      if (!(sw >= 10)) { s = half ? 270 : 225; e = half ? 90 : 135; sw = norm(e - s); standard = true; }
      return { start: s, end: e, sweep: sw, standard: standard };
    }

    // Warning zones (gauge_style.h). Colours: GAUGE_ZONE_YELLOW / GAUGE_ZONE_RED.
    const ZONE_COLORS = { yellow: "#ffd600", red: "#ff2a2a" };
    // The four thresholds, in the order the display uses: 0 low critical, 1 low warning, 2 high warning, 3 high critical.
    const ZONE_KEYS = ["low_crit", "low_warn", "high_warn", "high_crit"];

    // The ranges of the scale to colour, IN DRAW ORDER (yellow first, red last, so red covers yellow). Mirrors
    // gauge_zone_ranges() in gauge_style.h: a "low" threshold covers the scale from its minimum up to the value, a "high" one
    // from the value up to its maximum; values are clamped to the scale; an empty range is left out.
    function zoneRanges(c) {
      const mn = parseInt(c.min) || 0, mx = parseInt(c.max) || 0, out = [];
      const clamp = v => Math.min(mx, Math.max(mn, v));
      for (const i of [1, 2, 0, 3]) {
        if (!c[ZONE_KEYS[i] + "_on"]) continue;
        const low = i < 2, at = parseInt(c[ZONE_KEYS[i]]) || 0;
        const a = clamp(low ? mn : at), b = clamp(low ? at : mx);
        if (a > b) continue;
        out.push({ start: a, end: b, color: (i === 0 || i === 3) ? "red" : "yellow" });
      }
      return out;
    }

    // The colour of a tick of this value ("red", "yellow" or null) when zones are drawn as tick marks: the last range that
    // holds it wins (both ends included), exactly as LVGL recolours ticks.
    function zoneOf(c, value) {
      let hit = null;
      for (const z of zoneRanges(c)) if (value >= z.start && value <= z.end) hit = z.color;
      return hit;
    }

    // The value of tick i of n, the way LVGL computes it (integer maths).
    function tickValue(c, i, n) {
      const mn = parseInt(c.min) || 0, mx = parseInt(c.max) || 0;
      return mn + Math.trunc(i * (mx - mn) / (n - 1));
    }

    // Mirrors gauge_resolve_needle_trim() in gauge_style.h: each end 0..60%, together at most 85 (the hub gap wins).
    function resolveTrim(c) {
      const cl = v => Math.max(0, Math.min(60, Math.round(Number(v) || 0)));
      const hub = cl(c.needle_hub_pct); let tip = cl(c.needle_tip_pct);
      if (hub + tip > 85) tip = 85 - hub;
      return { hub: hub, tip: tip };
    }

    // A small picture of the dial: the arc, its tick marks (coloured by zone), the needle with its gap and stop-short
    // (drawn part-way along the sweep), a green dot where the dial starts and a red one where it ends.
    function dialSvg(c) {
      const g = dialGeometry(c), R = 40, cx = 48, cy = 48;
      const pt = (deg, r) => [cx + r * Math.sin(deg * Math.PI / 180), cy - r * Math.cos(deg * Math.PI / 180)];
      const f = v => v.toFixed(1);
      const a0 = pt(g.start, R), a1 = pt(g.start + g.sweep, R);
      const n = Math.max(2, Math.min(60, parseInt(c.tick_count) || 26)), major = Math.max(1, parseInt(c.major_nth) || 5);
      // zone_style: 1 = bands behind the ticks, 2 = coloured tick marks, 3 = both (anything else is bands, like the display)
      const style = [1, 2, 3].includes(Number(c.zone_style)) ? Number(c.zone_style) : 1;
      const mnV = parseInt(c.min) || 0, spanV = (parseInt(c.max) || 0) - mnV;
      let bands = "";
      if ((style & 1) && spanV > 0) {
        for (const z of zoneRanges(c)) {
          if (z.start >= z.end) continue;                         // a band with no width draws nothing
          const s0 = g.start + g.sweep * (z.start - mnV) / spanV, s1 = g.start + g.sweep * (z.end - mnV) / spanV;
          const q0 = pt(s0, R - 4), q1 = pt(s1, R - 4);
          bands += `<path class="band ${z.color}" d="M${f(q0[0])} ${f(q0[1])} A${R - 4} ${R - 4} 0 ${(s1 - s0) > 180 ? 1 : 0} 1 ${f(q1[0])} ${f(q1[1])}" fill="none" stroke="${ZONE_COLORS[z.color]}" stroke-width="5"/>`;
        }
      }
      let ticks = "";
      for (let i = 0; i < n; i++) {
        const a = g.start + g.sweep * i / (n - 1), len = (i % major === 0) ? 9 : 5;
        const p0 = pt(a, R - 3), p1 = pt(a, R - 3 - len);
        const zone = (style & 2) ? zoneOf(c, tickValue(c, i, n)) : null;
        ticks += `<line class="tick${zone ? " " + zone : ""}" x1="${f(p0[0])}" y1="${f(p0[1])}" x2="${f(p1[0])}" y2="${f(p1[1])}" stroke="${zone ? ZONE_COLORS[zone] : "#888"}" stroke-width="${zone ? 2 : (i % major === 0 ? 1.6 : 1)}"/>`;
      }
      const trim = resolveTrim(c), needleAt = g.start + g.sweep * 0.65;
      const n0 = pt(needleAt, R * trim.hub / 100), n1 = pt(needleAt, R * (0.94 - trim.tip / 100));
      const needleColor = "#" + ((Number(c.needle_color) >>> 0) & 0xFFFFFF).toString(16).padStart(6, "0");
      return `<svg viewBox="0 0 96 96" width="96" height="96" role="img" aria-label="dial preview">` +
        `<circle cx="48" cy="48" r="${R}" fill="none" stroke="#222"/>` +
        `<path d="M${f(a0[0])} ${f(a0[1])} A${R} ${R} 0 ${g.sweep > 180 ? 1 : 0} 1 ${f(a1[0])} ${f(a1[1])}" fill="none" stroke="#4dd0e1" stroke-width="3"/>` +
        bands +
        ticks +
        `<line class="needle" x1="${f(n0[0])}" y1="${f(n0[1])}" x2="${f(n1[0])}" y2="${f(n1[1])}" stroke="${needleColor}" stroke-width="${((c.needle_w || 6) * 0.37).toFixed(2)}" stroke-linecap="round"/>` +
        (trim.hub === 0 ? `<circle class="hub" cx="48" cy="48" r="2.6" fill="#666"/>` : "") +
        `<circle cx="${f(a0[0])}" cy="${f(a0[1])}" r="3.5" fill="#2ecc71"/><circle cx="${f(a1[0])}" cy="${f(a1[1])}" r="3.5" fill="#e74c3c"/>` +
        `<text x="48" y="7" font-size="8" fill="#666" text-anchor="middle">0</text></svg>` +
        `<div class="dialcap">${g.sweep}&deg; sweep${g.standard ? " (standard dial)" : ""}</div>`;
    }

    // ---- screen preview: the whole cell as the round display draws it, with its text, at a sample value ----
    // An approximation (the screen's own fonts and fitting differ a little), so layouts can be tried here before saving and
    // flashing. Positions follow the screen: automatic text, or "Place text by coordinates" (px from the cell's centre).
    const SCREEN_PX = 466;
    function cellSize(layout, cIdx) {
      const S = SCREEN_PX, H = S / 2;
      if (layout === 0) return [S, S];
      if (layout === 1) return [S, H];
      if (layout === 2) return cIdx === 0 ? [S, H] : [H, H];
      return [H, H];
    }
    const hexc = v => "#" + ((Number(v) >>> 0) & 0xFFFFFF).toString(16).padStart(6, "0");
    function clockText(minutes, style) {   // the screen's clock styles: 0 = 2:32 PM, 1 = 14:32, 2 = 14:32:05
      const t = Math.floor(minutes * 60) % 86400, h = Math.floor(t / 3600), m = Math.floor(t / 60) % 60, s = t % 60, p2 = n => String(n).padStart(2, "0");
      if (style === 2) return p2(h) + ":" + p2(m) + ":" + p2(s);
      if (style === 1) return p2(h) + ":" + p2(m);
      return ((h % 12) || 12) + ":" + p2(m) + (h < 12 ? " AM" : " PM");
    }
    // The Setup app's Live view (screens 278) sets PREVIEW_LIVE to {signal id: value}: the previews then show the live
    // value (divided like the screen does) instead of the sample at 65 % of the scale.
    var PREVIEW_LIVE = null;
    function liveValue(c) { const v = PREVIEW_LIVE ? PREVIEW_LIVE[c.signal] : undefined; return typeof v === "number" && isFinite(v) ? v / (Number(c.value_divisor) || 1) : null; }
    function previewFrac(c) {
      const v = liveValue(c), mn = Number(c.min) || 0, mx = Number(c.max) || 0;
      if (v === null || !(mx > mn)) return 0.65;
      return Math.max(0, Math.min(1, (v - mn) / (mx - mn)));
    }
    function sampleValue(c) {
      if (c.signal === 44) return clockText(14 * 60 + 32 + 5 / 60, Number(c.decimals) || 0);
      const dec = Math.max(0, Math.min(3, Number(c.decimals) || 0)), live = liveValue(c);
      if (live !== null) return live.toFixed(dec);
      if (PREVIEW_LIVE) return "--";
      const mn = Number(c.min) || 0, mx = Number(c.max) || 0, raw = mn + (mx - mn) * 0.65;
      const div = Number(c.value_divisor) || 1;
      return (raw / div).toFixed(dec);
    }
    // ---- half moons: sized and placed as gauge_app.c does it (screens 276) ----
    // The preview used one fixed size for every half moon (half the cell's short side), so in a 2-Up cell it came out
    // much smaller than on the screen, which grows a half moon to fill its cell. This mirrors build_cell() step for step;
    // the text sizes are the fonts' real line heights, the text widths an estimate (test_halfmoon_preview checks it
    // against the real firmware on LVGL).
    const HM = { pad: 16, meterPad: 16,
      capLH: { 0: 16, 14: 16, 20: 22, 28: 30, 36: 40, 48: 50 }, capSizes: [14, 20, 28, 36, 48],
      valLH: { 14: 16, 28: 30, 36: 40, 48: 34, 64: 47, 80: 58, 96: 69, 120: 86 }, valSizes: [14, 28, 36, 48, 64, 80, 96, 120] };
    function hmTextW(text, size, digits) { return String(text).length * size * (digits ? 0.53 : 0.69); }
    function hmBoxOnGlass(cx, cy, w, h) {
      const R = SCREEN_PX / 2 - 5;
      for (const sx of [-1, 1]) for (const sy of [-1, 1]) { const x = cx + sx * w / 2 - SCREEN_PX / 2, y = cy + sy * h / 2 - SCREEN_PX / 2; if (x * x + y * y > R * R) return false; }
      return true;
    }
    // pick_font_fit(): the largest size <= requested that fits maxW x maxH and stays on the glass (bottom-anchored at y)
    function hmFit(sizes, lh, requested, text, digits, cx, y, maxW, maxH) {
      let top = sizes.length - 1; while (top > 0 && sizes[top] > requested) top--;
      for (let i = top; i > 0; i--) { const w = hmTextW(text, sizes[i], digits), h = lh[sizes[i]];
        if (w <= maxW && h <= maxH && hmBoxOnGlass(cx, y - h / 2, w, h)) return sizes[i]; }
      return sizes[0];
    }
    function hmExtent(start, sweep) { let hi = 0, lo = 0; for (let a = 0; a <= sweep; a++) { const c = Math.cos((start + a) * 0.01745329); if (c > hi) hi = c; if (c < lo) lo = c; } return [hi, lo]; }
    function halfMoonGeom(c, layout, cIdx, partner) {
      const [rx, ry, rw, rh] = cellRect(layout, cIdx), cellCx = rx + rw / 2, glassR = SCREEN_PX / 2;
      let meterSize = Math.trunc(Math.min(rw, rh) * 0.88);
      const onFace = !!c.caption_on_face, showValue = !!c.show_value, hasUnits = showValue && !!c.units;
      const capReq = Number(c.caption_font_size) || 0, capBottom = ry + rh - HM.pad - 8;
      const capSize = onFace || capReq <= 0 ? 0 : hmFit(HM.capSizes, HM.capLH, capReq, c.caption || "", false, cellCx, capBottom, rw * 0.94, rh * 0.3);
      const unitsSize = !hasUnits || capReq <= 0 ? 0 : hmFit(HM.capSizes, HM.capLH, capReq, c.units, false, cellCx, capBottom, rw * 0.6, rh * 0.25);
      const capH = onFace ? 0 : HM.capLH[capSize], unitsH = hasUnits ? HM.capLH[unitsSize] : 0;
      const dec = [0, 1, 2].includes(Number(c.decimals)) ? Number(c.decimals) : 1;
      const lo = (Number(c.min) || 0).toFixed(dec), hiTxt = (Number(c.max) || 0).toFixed(dec), sample = lo.length > hiTxt.length ? lo : hiTxt;
      const planBottom = ry + rh - 8 - (onFace ? 0 : capH + 4) - (hasUnits ? unitsH + 2 : 0);
      const valSize = showValue ? hmFit(HM.valSizes, HM.valLH, Number(c.value_font_size) || 28, sample, true, cellCx, planBottom, meterSize * 0.55, meterSize * 0.24) : 0;
      let stackTop = capBottom;
      if (!onFace) stackTop -= capH;
      if (hasUnits) stackTop -= (onFace ? 0 : 2) + unitsH;
      if (showValue) stackTop -= (hasUnits ? 2 : (onFace ? 0 : 4)) + HM.valLH[valSize];
      const valign = [1, 2].includes(Number(c.v_align)) ? Number(c.v_align) : 0, g = dialGeometry(c);
      const [hi, low] = hmExtent(g.start, g.sweep), mp = HM.meterPad;
      const areaTop = ry + 4, areaBot = (c.text_xy ? ry + rh : stackTop) - 4, cellMid = ry + rh / 2;
      const span = hi - low > 0.05 ? hi - low : 0.05;
      const place = (r, t, b, h1, l1, va) => va === 1 ? t + h1 * r : (va === 2 ? b + l1 * r : (t + b) / 2 + (h1 + l1) / 2 * r);
      let best = meterSize, cand = Math.trunc(Math.min(rw - 8, 2 * ((areaBot - areaTop) / span + mp)));
      const twoUp = partner && partner.enabled && Number(partner.gauge_type) === 2;
      const other = (ry + rh / 2) < glassR ? rh : -rh;
      let pg = g, pHi = hi, pLo = low, pAlign = valign;
      if (twoUp) { pg = dialGeometry(partner); [pHi, pLo] = hmExtent(pg.start, pg.sweep); pAlign = [1, 2].includes(Number(partner.v_align)) ? Number(partner.v_align) : 0; }
      for (; cand > meterSize; cand -= 2) {
        const r = cand / 2 - mp, R = cand / 2; let ok = true;
        for (let k = 0; k < (twoUp ? 2 : 1) && ok; k++) {
          const cy = k ? place(r, areaTop + other, areaBot + other, pHi, pLo, pAlign) : place(r, areaTop, areaBot, hi, low, valign);
          const st = k ? pg.start : g.start, sw = k ? pg.sweep : g.sweep, Rk = (k ? pAlign : valign) === 1 ? r : R;   // Top: check the ticks (screens 277)
          for (let a = 0; a <= sw && ok; a += 3) {
            const rad = (st + a) * 0.01745329, x = cellCx + Math.sin(rad) * Rk, y = cy - Math.cos(rad) * Rk, dx = x - glassR, dy = y - glassR;
            if (dx * dx + dy * dy > (glassR - 2) * (glassR - 2) || x < rx + 2 || x > rx + rw - 2) ok = false;
          }
        }
        if (ok) { best = cand; break; }
      }
      let shift;
      if (best !== meterSize) { meterSize = best; shift = Math.round(place(meterSize / 2 - mp, areaTop, areaBot, hi, low, valign) - cellMid); }
      else {   // dial_aligned_shift()
        const r = meterSize / 2 - mp;
        const vshift = low >= -0.05 ? Math.trunc(meterSize / 6) : (hi <= 0.05 ? -Math.trunc(meterSize / 6) : 0);
        if (valign === 0 || (hi - low) * r > areaBot - areaTop) shift = vshift;
        else shift = Math.round((valign === 1 ? areaTop + hi * r : areaBot + low * r) - cellMid);
      }
      const R = meterSize / 2 - mp;
      return { size: meterSize, R, cx: rw / 2 + (Number(c.dial_x) || 0), cy: rh / 2 + shift + (Number(c.dial_y) || 0),
               capSize: capSize || 14, capY: capBottom - ry - capH / 2,
               unitsSize: unitsSize || 14, unitsY: capBottom - ry - capH - (onFace ? 0 : 2) - unitsH / 2,
               valSize: valSize || 28, valY: stackTop - ry + (showValue ? HM.valLH[valSize] / 2 : 0) };
    }
    // ---- bars (screens 280): gauge_app.c's box (the trend graph's fit on the round glass, roughly) ----
    function mixc(a, b, k) {   // LVGL lv_color_mix(a, b, k*255): k of a, the rest b
      const A = Number(a) >>> 0, B = Number(b) >>> 0, ch = s => Math.round(((A >> s) & 255) * k + ((B >> s) & 255) * (1 - k));
      return "#" + [16, 8, 0].map(s => ch(s).toString(16).padStart(2, "0")).join("");
    }
    function barZoneColor(c) {
      const v = Number(c.min) + (Number(c.max) - Number(c.min)) * previewFrac(c);
      if ((c.low_crit_on && v <= c.low_crit) || (c.high_crit_on && v >= c.high_crit)) return "#ff3030";
      if ((c.low_warn_on && v <= c.low_warn) || (c.high_warn_on && v >= c.high_warn)) return "#ffb020";
      return null;
    }
    // gauge_app.c fit_chart_rect(): the biggest box in the cell whose corners stay on the glass (radius - 8), leaving a band
    // for the caption under it, wide shapes preferred. In the cell's own coordinates.
    function fitBox(layout, cIdx, capBand) {
      const [rx, ry, rw, rh] = cellRect(layout, cIdx), R = SCREEN_PX / 2 - 8, C = SCREEN_PX / 2, pad = 6, step = 4;
      const top = ry + pad, bot = ry + rh - capBand;
      let best = 0, bx = 0, bw = 0, y0b = 0, y1b = 0;
      for (let y0 = top; y0 + 40 <= bot; y0 += step) for (let y1 = y0 + 40; y1 <= bot; y1 += step) {
        const dy = Math.max(Math.abs(y0 - C), Math.abs(y1 - C)); if (dy >= R) continue;
        const half = Math.sqrt(R * R - dy * dy), xl = Math.max(rx + pad, C - half), xr = Math.min(rx + rw - pad, C + half), w = xr - xl, h = y1 - y0;
        if (w < 60) continue;
        const a = w / h, sc = w * h * (a >= 1.4 ? 1 : a / 1.4);
        if (sc > best) { best = sc; bx = xl; bw = w; y0b = y0; y1b = y1; }
      }
      if (best <= 0) return { x: pad, y: pad, w: rw - 2 * pad, h: rh - capBand - pad };
      return { x: bx - rx, y: y0b - ry, w: bw, h: y1b - y0b };
    }
    function barGeom(c, layout, cIdx) {   // where gauge_app.c puts the bar, its readout and its caption
      const capSize = Number(c.caption_font_size) > 0 ? Number(c.caption_font_size) : 16;
      const F = fitBox(layout, cIdx, capSize + 18), fx = F.x, fy = F.y, fw = F.w, fh = F.h, vert = Number(c.bar_dir) === 1;
      let x, y, bw, bh, valX, valY;
      if (vert) { bw = Math.max(22, Math.min(90, fw * 0.28)); bh = fh; y = fy; x = c.show_value ? fx + fw * 0.3 - bw / 2 : fx + (fw - bw) / 2; valX = x + bw + (fx + fw - x - bw) / 2; valY = fy + fh / 2; }
      else { bh = Math.min(fh, Math.max(18, Math.min(80, fh * 0.42))); bw = fw; x = fx; y = c.show_value ? fy + fh - bh : fy + (fh - bh) / 2; valX = fx + fw / 2; valY = fy + (fh - bh) / 2; }
      return { x, y, w: bw, h: bh, vert, valX, valY, capX: x + bw / 2, capY: y + bh + 4 + capSize / 2 };
    }
    function previewSvg(c, layout, cIdx, bodyOnly, partner) {
      const [w, h] = cellSize(layout, cIdx), cx0 = w / 2, cy0 = h / 2, type = Number(c.gauge_type) || 0;
      const f = v => (+v).toFixed(1), esc = escHtml;
      const bg = hexc(c.bg_color), tick = hexc(c.tick_color), needle = hexc(c.needle_color);
      let out = `<rect x="0" y="0" width="${w}" height="${h}" fill="${bg}"/>`;
      const capSize = Number(c.caption_font_size) > 0 ? Number(c.caption_font_size) : 20;
      const valSize = Number(c.value_font_size) || 28;
      let capX = cx0, capY, valX = cx0, valY, capColor = type === 0 || type === 2 ? "#ffffff" : "#4dd0e1";
      const showValue = type === 1 || !!c.show_value;
      let hm = null, unitsAt = null;
      if (type === 0 || type === 2) {
        const half = type === 2;
        hm = half ? halfMoonGeom(c, layout, cIdx, partner) : null;   // half moons: the screen's own size and place
        const R = hm ? hm.R : Math.min(w, h) / 2 - 10;
        const dcx = hm ? hm.cx : cx0 + (Number(c.dial_x) || 0), dcy = hm ? hm.cy : cy0 + (Number(c.dial_y) || 0);
        const g = dialGeometry(c), pt = (deg, r) => [dcx + r * Math.sin(deg * Math.PI / 180), dcy - r * Math.cos(deg * Math.PI / 180)];
        const n = Math.max(2, Math.min(60, parseInt(c.tick_count) || 26)), major = Math.max(1, parseInt(c.major_nth) || 5);
        for (let i = 0; i < n; i++) {
          const a = g.start + g.sweep * i / (n - 1), len = (i % major === 0) ? 18 : 10, p0 = pt(a, R), p1 = pt(a, R - len);
          out += `<line x1="${f(p0[0])}" y1="${f(p0[1])}" x2="${f(p1[0])}" y2="${f(p1[1])}" stroke="${tick}" stroke-width="${i % major === 0 ? 4 : 2}"/>`;
        }
        const trim = resolveTrim(c), at = g.start + g.sweep * previewFrac(c), nw = Number(c.needle_w) || 6;
        const n0 = pt(at, R * trim.hub / 100), n1 = pt(at, R * (0.94 - trim.tip / 100) - 12);
        if (c.needle_glow) {
          out += `<line x1="${f(n0[0])}" y1="${f(n0[1])}" x2="${f(n1[0])}" y2="${f(n1[1])}" stroke="${needle}" stroke-opacity="0.25" stroke-width="${nw * 3 + 4}" stroke-linecap="round"/>`;
          out += `<line x1="${f(n0[0])}" y1="${f(n0[1])}" x2="${f(n1[0])}" y2="${f(n1[1])}" stroke="${needle}" stroke-opacity="0.45" stroke-width="${nw * 2 + 2}" stroke-linecap="round"/>`;
        }
        out += `<line x1="${f(n0[0])}" y1="${f(n0[1])}" x2="${f(n1[0])}" y2="${f(n1[1])}" stroke="${needle}" stroke-width="${nw}" stroke-linecap="round"/>`;
        valY = dcy + R * 0.45;
        capY = c.caption_on_face ? dcy - R * 0.35 : h - 12 - capSize / 2;
        if (hm) {   // the text stack at the bottom of the cell, as the screen stacks it: readout, units, caption
          valY = hm.valY; if (!c.caption_on_face) capY = hm.capY; unitsAt = hm.unitsY;
        }
      } else if (type === 4) {
        const r = barGeom(c, layout, cIdx), fr = previewFrac(c), zc = barZoneColor(c), fill = zc || needle;
        out += `<rect x="${f(r.x)}" y="${f(r.y)}" width="${f(r.w)}" height="${f(r.h)}" rx="6" fill="${mixc(c.tick_color, c.bg_color, 40 / 255)}" stroke="${mixc(c.tick_color, c.bg_color, 110 / 255)}" stroke-width="2"/>`;
        if (r.vert) { const fh = (r.h - 6) * fr; out += `<rect x="${f(r.x + 3)}" y="${f(r.y + 3 + (r.h - 6) - fh)}" width="${f(r.w - 6)}" height="${f(fh)}" rx="5" fill="${fill}"/>`; }
        else out += `<rect x="${f(r.x + 3)}" y="${f(r.y + 3)}" width="${f((r.w - 6) * fr)}" height="${f(r.h - 6)}" rx="5" fill="${fill}"/>`;
        valX = r.valX; valY = r.valY; capY = r.capY; capX = r.capX;
      } else if (type === 3) {
        const pts = []; for (let i = 0; i <= 20; i++) pts.push(`${f(w * 0.1 + w * 0.8 * i / 20)},${f(h * 0.55 - Math.sin(i / 3) * h * 0.18)}`);
        out += `<rect x="${f(w * 0.08)}" y="${f(h * 0.2)}" width="${f(w * 0.84)}" height="${f(h * 0.6)}" fill="none" stroke="${tick}" stroke-width="2"/>`;
        out += `<polyline points="${pts.join(" ")}" fill="none" stroke="${needle}" stroke-width="3"/>`;
        valY = h * 0.14; capY = h * 0.9;
      } else {
        valY = cy0; capY = cy0 - valSize * 0.75 - capSize * 0.4;
      }
      if (c.text_xy) { capX = cx0 + (Number(c.cap_x) || 0); capY = cy0 + (Number(c.cap_y) || 0); valX = cx0 + (Number(c.val_x) || 0); valY = cy0 + (Number(c.val_y) || 0); }
      if (showValue) {
        const vs = hm && !c.text_xy ? hm.valSize : valSize;
        out += `<text x="${f(valX)}" y="${f(valY)}" font-size="${vs}" fill="#ffffff" text-anchor="middle" dominant-baseline="central" font-family="sans-serif" font-weight="600">${sampleValue(c)}</text>`;
        if (c.units && type !== 4) {
          const us = hm && !c.text_xy ? hm.unitsSize : Math.max(14, Math.round(valSize * 0.4));
          const uy = hm && !c.text_xy ? unitsAt : valY + valSize * 0.5 + 12;
          out += `<text x="${f(valX)}" y="${f(uy)}" font-size="${us}" fill="#bbbbbb" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${esc(c.units)}</text>`;
        }
      }
      const ic = (typeof ICONS !== "undefined" && c.icon && ICONS[c.icon]) ? ICONS[c.icon] : null;
      const pos = Number(c.icon_pos) || 0, hideCap = ic && (pos === 2 || !c.caption);
      const capText = type === 4 && c.units ? (c.caption ? c.caption + " " : "") + c.units : c.caption;   // a bar's units sit with its caption
      if (capText && !hideCap) out += `<text x="${f(capX)}" y="${f(capY)}" font-size="${capSize}" fill="${capColor}" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">${esc(capText)}</text>`;
      if (ic) {
        const s = [14, 20, 28, 36, 48].includes(Number(c.icon_size)) ? Number(c.icon_size) : (hideCap ? capSize + 12 : capSize), textW = c.caption && !hideCap ? c.caption.length * capSize * 0.58 : 0;
        let ix = capX - s / 2, iy = capY - s / 2;
        if (!hideCap && pos === 1) iy = capY - capSize / 2 - s - 2;
        else if (!hideCap) ix = capX - textW / 2 - 6 - s;
        out += `<g transform="translate(${f(ix)},${f(iy)}) scale(${(s / 24).toFixed(3)})"><path d="${ic[1]}" fill="${capColor}"/></g>`;
      }
      if (bodyOnly) return out;
      const dispW = Math.round(w * 0.42), dispH = Math.round(h * 0.42);
      return `<svg class="screenprev" viewBox="0 0 ${w} ${h}" width="${dispW}" height="${dispH}" role="img" aria-label="screen preview">${out}</svg>` +
             `<div class="dialcap">Screen preview at a sample value (${sampleValue(c)})</div>`;
    }

    // ---- copying a cell or a page to this or another screen ----
    let PEERS = [];   // [{name, ip}] other screens heard on the link (status.json)
    const MAX_PAGES_JS = 8;
    function copyMsg(t) { document.getElementById("status").innerHTML = t; }
    function clone(o) { return JSON.parse(JSON.stringify(o)); }
    function copyCellHtml(pIdx, cIdx) {
      const scr = '<option value="">This screen</option>' + PEERS.map(b => `<option value="${b.ip}">${escHtml(b.name)}</option>`).join("");
      const pg = Array.from({ length: MAX_PAGES_JS }, (_, i) => `<option value="${i}">page ${i + 1}</option>`).join("");
      const cl = [0, 1, 2, 3].map(i => `<option value="${i}">cell ${i + 1}</option>`).join("");
      return `<div class="copyrow">Copy this cell to <select id="cs_${pIdx}_${cIdx}">${scr}</select><select id="cp_${pIdx}_${cIdx}">${pg}</select><select id="cc_${pIdx}_${cIdx}">${cl}</select>` +
             `<button type="button" onclick="copyCell(${pIdx},${cIdx})">Copy</button></div>`;
    }
    // Where a copied cell can go: a gauge page (not lamps) whose layout has that many cells.
    function cellSlotOk(pg, tp, tc) { const p = pg[tp]; return p && p.kind !== 1 && tc < CELLS_PER_LAYOUT[p.layout]; }
    async function remotePages(ip) { const r = await fetch("http://" + ip + "/gauges.json", { cache: "no-store" }); if (!r.ok) throw new Error("could not read it"); return r.json(); }
    async function remoteSave(ip, pg) {
      const r = await fetch("http://" + ip + "/gauges", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(pg) });
      if (!r.ok) throw new Error((await r.text()) || ("it returned " + r.status));
    }
    function restartBtn(ip, name) { return ` <button type="button" onclick="restartPeer('${ip}','${escHtml(name).replace(/'/g, "")}')">Restart ${escHtml(name)} now</button>`; }
    async function restartPeer(ip, name) {
      try { await fetch("http://" + ip + "/reboot", { method: "POST", headers: { "X-MSP": "1" } }); } catch (e) {}
      copyMsg(escHtml(name) + " is restarting.");
    }
    async function copyCell(pIdx, cIdx) {
      const ip = document.getElementById(`cs_${pIdx}_${cIdx}`).value, tp = +document.getElementById(`cp_${pIdx}_${cIdx}`).value, tc = +document.getElementById(`cc_${pIdx}_${cIdx}`).value;
      const cell = clone(pages[pIdx].cells[cIdx]);
      if (!ip) {
        if (tp === pIdx && tc === cIdx) { copyMsg("That is this cell."); return; }
        if (!cellSlotOk(pages, tp, tc)) { copyMsg(`This screen has no gauge page ${tp + 1} with a cell ${tc + 1}.`); return; }
        pages[tp].cells[tc] = cell; SELECTED[tp] = tc; renderPages();
        copyMsg(`Copied to page ${tp + 1}, cell ${tc + 1}. Save to keep it.`); return;
      }
      const name = (PEERS.find(b => b.ip === ip) || { name: ip }).name;
      try {
        copyMsg("Copying to " + escHtml(name) + "...");
        const pg = await remotePages(ip);
        if (!cellSlotOk(pg, tp, tc)) { copyMsg(`${escHtml(name)} has no gauge page ${tp + 1} with a cell ${tc + 1}.`); return; }
        pg[tp].cells[tc] = cell; await remoteSave(ip, pg);
        copyMsg(`Copied to ${escHtml(name)}, page ${tp + 1}, cell ${tc + 1}. It shows after ${escHtml(name)} restarts.` + restartBtn(ip, name));
      } catch (e) { copyMsg("Copy to " + escHtml(name) + " FAILED: " + escHtml(e.message || String(e))); }
    }
    async function copyPage(pIdx) {
      const ip = document.getElementById(`pc_${pIdx}`).value; if (!ip) return;
      const name = (PEERS.find(b => b.ip === ip) || { name: ip }).name;
      try {
        copyMsg("Copying the page to " + escHtml(name) + "...");
        const pg = await remotePages(ip);
        if (pg.length >= MAX_PAGES_JS) { copyMsg(escHtml(name) + " already has " + MAX_PAGES_JS + " pages."); return; }
        pg.push(clone(pages[pIdx])); await remoteSave(ip, pg);
        copyMsg(`Page ${pIdx + 1} added to ${escHtml(name)} as its page ${pg.length}. It shows after ${escHtml(name)} restarts.` + restartBtn(ip, name));
      } catch (e) { copyMsg("Copy to " + escHtml(name) + " FAILED: " + escHtml(e.message || String(e))); }
    }

    // ---- the page's layout as a picture of the round screen: click a cell to edit it ----
    const SELECTED = {};   // page index -> the cell being edited
    function cellRect(layout, ci) {   // where cell ci sits on the 466 px screen
      const S = SCREEN_PX, H = S / 2;
      if (layout === 0) return [0, 0, S, S];
      if (layout === 1) return [0, ci * H, S, H];
      if (layout === 2) return ci === 0 ? [0, 0, S, H] : [(ci - 1) * H, H, H, H];
      return [(ci % 2) * H, Math.floor(ci / 2) * H, H, H];
    }
    function layoutMap(pIdx, p, needed, sel) {
      const S = SCREEN_PX, layout = Number(p.layout) || 0;
      let g = "";
      for (let ci = 0; ci < needed; ci++) {
        const [x, y, w, h] = cellRect(layout, ci), c = p.cells[ci];
        const inner = c.enabled ? previewSvg(c, layout, ci, true, layout === 1 ? p.cells[1 - ci] : null) : `<rect width="${w}" height="${h}" fill="#050505"/><text x="${w / 2}" y="${h / 2}" fill="#555" font-size="28" text-anchor="middle" dominant-baseline="central" font-family="sans-serif">off</text>`;
        g += `<g transform="translate(${x},${y})" style="cursor:pointer" onclick="selectCell(${pIdx},${ci})">${inner}` +
             `<rect x="3" y="3" width="${w - 6}" height="${h - 6}" fill="none" stroke="${ci === sel ? "#4dd0e1" : "#333"}" stroke-width="${ci === sel ? 8 : 2}"/>` +
             `<text x="14" y="34" fill="${ci === sel ? "#4dd0e1" : "#888"}" font-size="26" font-family="sans-serif">${ci + 1}</text></g>`;
      }
      return `<div class="lmap"><svg viewBox="0 0 ${S} ${S}" width="210" height="210" role="img" aria-label="page layout">` +
             `<defs><clipPath id="round_${pIdx}"><circle cx="${S / 2}" cy="${S / 2}" r="${S / 2}"/></clipPath></defs>` +
             `<g clip-path="url(#round_${pIdx})"><rect width="${S}" height="${S}" fill="#000"/>${g}</g><circle cx="${S / 2}" cy="${S / 2}" r="${S / 2 - 2}" fill="none" stroke="#444" stroke-width="4"/></svg>` +
             `<div class="hint">${needed > 1 ? "Click a cell to edit it. Editing cell " + (sel + 1) + " of " + needed + "." : "One cell on this page."}</div></div>`;
    }
    function selectCell(pIdx, ci) { SELECTED[pIdx] = ci; renderPages(); }
    function refreshPreviews() {
      pages.forEach((p, pi) => (p.cells || []).forEach((c, ci) => {
        const el = document.getElementById("prev_" + pi + "_" + ci);
        if (el) el.innerHTML = previewSvg(c, Number(p.layout) || 0, ci, false, Number(p.layout) === 1 ? p.cells[1 - ci] : null);
      }));
    }
    // Any change in the editor redraws the previews (fields that do not re-render the page included).
    if (document.addEventListener) {
      document.addEventListener("input", () => setTimeout(refreshPreviews, 0));
      document.addEventListener("change", () => setTimeout(refreshPreviews, 0));
    }

    // Typing in a number box redraws just that cell's picture, so the box keeps focus.
    function refreshDial(pIdx, cIdx) {
      const el = document.getElementById("dial_" + pIdx + "_" + cIdx);
      if (el) el.innerHTML = dialSvg(pages[pIdx].cells[cIdx]);
    }

    function setAngle(pIdx, cIdx, key, value) {
      const n = parseInt(value);
      if (!isNaN(n)) pages[pIdx].cells[cIdx][key] = n;
      refreshDial(pIdx, cIdx);
    }

    function setZone(pIdx, cIdx, key, value) {
      const n = parseInt(value);
      if (!isNaN(n)) pages[pIdx].cells[cIdx][key] = n;
      refreshDial(pIdx, cIdx);
    }

    function setTrim(pIdx, cIdx, key, value) {
      const n = parseInt(value);
      if (!isNaN(n)) pages[pIdx].cells[cIdx][key] = Math.max(0, Math.min(60, n));
      refreshDial(pIdx, cIdx);
    }

    // Switching a threshold on for the first time offers a sensible value inside the scale instead of 0.
    function toggleZone(pIdx, cIdx, key, on) {
      const c = pages[pIdx].cells[cIdx];
      c[key + "_on"] = on;
      if (on && !c[key]) {
        const mn = parseInt(c.min) || 0, mx = parseInt(c.max) || 0;
        const frac = { low_crit: 0.1, low_warn: 0.25, high_warn: 0.75, high_crit: 0.9 }[key];
        c[key] = Math.round(mn + (mx - mn) * frac);
      }
      renderPages();
    }

    function setZoneStyle(pIdx, cIdx, style) {
      pages[pIdx].cells[cIdx].zone_style = style;
      refreshDial(pIdx, cIdx);
    }

    // Switching between Needle and Half-Moon keeps that type's standard dial - unless the dial was customised.
    function changeGaugeType(pIdx, cIdx, type) {
      const c = pages[pIdx].cells[cIdx];
      c.gauge_type = type;
      if (type === 2 && c.start_deg === 225 && c.end_deg === 135) { c.start_deg = 270; c.end_deg = 90; }
      else if (type === 0 && c.start_deg === 270 && c.end_deg === 90) { c.start_deg = 225; c.end_deg = 135; }
      renderPages();
    }

    // Turning coordinates on starts from a sensible spot: value at the centre, caption a bit lower.
    function setTextXY(pIdx, cIdx, on) {
      const c = pages[pIdx].cells[cIdx];
      c.text_xy = on;
      if (on && !c.cap_x && !c.cap_y && !c.val_x && !c.val_y) { c.cap_y = 70; c.val_y = 0; }
      renderPages();
    }

    function changeLayout(pIdx, newLayout) {
      pages[pIdx].layout = newLayout;
      const needed = CELLS_PER_LAYOUT[newLayout];
      while (pages[pIdx].cells.length < needed) pages[pIdx].cells.push(emptyCell());
      // 2-Up: a cell that is not set up yet becomes a Half-Moon (the dial that fits a short, wide cell)
      if (newLayout === 1) pages[pIdx].cells.forEach((c, i) => { if (i < needed && !c.enabled && c.gauge_type === 0) { c.gauge_type = 2; c.start_deg = 270; c.end_deg = 90; } });
      renderPages();
    }

    function pageAction(pIdx, action) {
      if (action === "delete") {
        pages.splice(pIdx, 1);
      } else if (action === "empty") {
        if (pages[pIdx].kind === 1) pages[pIdx].indicators = [];
        else pages[pIdx].cells = pages[pIdx].cells.map(() => emptyCell());
      } else if (action === "copy") {
        const copy = JSON.parse(JSON.stringify(pages[pIdx]));
        pages.push(copy);
      } else if (action === "up" || action === "down") {   // swap with the page before / after
        const to = action === "up" ? pIdx - 1 : pIdx + 1;
        if (to < 0 || to >= pages.length) return;
        [pages[pIdx], pages[to]] = [pages[to], pages[pIdx]];
      }
      renderPages();
    }

    function addPage() {
      pages.push({ enabled:true, layout:0, cells:[emptyCell()] });
      renderPages();
    }

    function renderPages() {
      const container = document.getElementById("pages");
      container.innerHTML = pages.map((p, pIdx) => {
        if (p.kind === 1) return renderIndicatorPage(pIdx, p);
        const needed = CELLS_PER_LAYOUT[p.layout];
        while (p.cells.length < needed) p.cells.push(emptyCell());
        const sel = Math.min(SELECTED[pIdx] || 0, needed - 1);
        const cellsHtml = `<div class="pagebody">${layoutMap(pIdx, p, needed, sel)}<div class="pagecell">${renderCell(pIdx, sel, p.cells[sel])}</div></div>`;
        return `
          <div class="page-card">
            <div class="page-header">
              <strong>Page ${pIdx + 1}</strong>
              <input type="text" class="pname" maxlength="15" placeholder="Name" value="${escHtml(p.name || "")}" oninput="pages[${pIdx}].name=this.value" title="Page name (up to 15 characters)">
              <select onchange="changeLayout(${pIdx}, parseInt(this.value))">
                ${LAYOUTS.map((l,v)=>`<option value="${v}" ${p.layout===v?"selected":""}>${l}</option>`).join("")}
              </select>
              <button type="button" title="Move up" onclick="pageAction(${pIdx},'up')" ${pIdx === 0 ? "disabled" : ""}>&uarr;</button>
              <button type="button" title="Move down" onclick="pageAction(${pIdx},'down')" ${pIdx === pages.length - 1 ? "disabled" : ""}>&darr;</button>
              <button type="button" onclick="pageAction(${pIdx},'copy')">Copy</button>
              ${PEERS.length ? `<select id="pc_${pIdx}" onchange="if(this.value)copyPage(${pIdx})"><option value="">Copy to screen...</option>${PEERS.map(b => `<option value="${b.ip}">${escHtml(b.name)}</option>`).join("")}</select>` : ""}
              <button type="button" onclick="pageAction(${pIdx},'empty')">Empty</button>
              <button type="button" class="danger" onclick="pageAction(${pIdx},'delete')">Delete</button>
            </div>
            ${cellsHtml}
          </div>
        `;
      }).join("");
    }

    async function load() {
      document.getElementById("status").textContent = "Loading...";
      try {
        // Sequential, not Promise.all - this board juggles CAN
        // polling, LVGL rendering and the web server all at once, and
        // firing two requests at the exact same instant occasionally
        // stalls one of them with no error shown (looked like the page
        // just hanging with nothing below the bulk-color section).
        const pagesRes = await fetch("/gauges.json");
        pages = await pagesRes.json();
        const signalsRes = await fetch("/signals.json");
        signalActivity = await signalsRes.json();
        try {   // the other screens, for "copy to another screen"
          const st = await (await fetch("/status.json")).json();
          PEERS = ((st.link && st.link.boards) || []).filter(b => b.ip && b.ip !== "0.0.0.0" && b.ip !== st.ip && b.name && b.age_ms < 15000).map(b => ({ name: b.name, ip: b.ip }));
        } catch (e) { PEERS = []; }
        renderPages();
        loaded = true;
        document.getElementById("status").textContent = "";
      } catch (e) {
        document.getElementById("status").innerHTML = "Failed to load - " + e.message + ' <button type="button" onclick="load()">Retry</button>';
      }
    }

    async function save() {
      // Never save a list that failed to load - an empty array would wipe every page on the board.
      if (!loaded) { document.getElementById("status").textContent = "Not saved: page has not finished loading. Reload and try again."; return false; }
      if (pages.length === 0 && !confirm("This will remove ALL pages. Save anyway?")) return false;
      document.getElementById("status").textContent = "Saving...";
      try {
        const r = await fetch("/gauges", { method: "POST", headers: {"Content-Type":"application/json"}, body: JSON.stringify(pages) });
        if (!r.ok) throw new Error((await r.text()) || ("board returned " + r.status));
        document.getElementById("status").textContent = "Saved to the board's flash. The round display shows it after a reboot - press Save & Reboot Board.";
        return true;
      } catch (e) { document.getElementById("status").textContent = "Save FAILED: " + e.message; return false; }
    }

    // Save, restart the board so the round display rebuilds its pages, and wait for it to come back.
    async function saveAndReboot() {
      if (!(await save())) return;
      const st = document.getElementById("status");
      try { await fetch("/reboot", { method: "POST", headers: {"X-MSP": "1"} }); }
      catch (e) { st.textContent = "Saved, but the reboot request failed: " + e.message; return; }
      st.textContent = "Saved. The board is restarting...";
      const deadline = Date.now() + 45000;
      let wentDown = false;
      while (Date.now() < deadline) {
        await new Promise(r => setTimeout(r, 1500));
        try {
          const r = await fetch("/status.json", { cache: "no-store" });
          if (r.ok && wentDown) { const j = await r.json(); st.textContent = "Board restarted (build " + j.build + "). The round display now shows your changes."; return; }
        } catch (e) { wentDown = true; }
      }
      st.textContent = wentDown ? "Saved, but the board has not come back after 45 seconds. Check its power, then reload this page."
                                : "Saved, but the board never restarted. Press Save & Reboot Board again, or restart it by hand.";
    }

    // Caption text size on every cell (the same choices as each cell's own setting).
    function applyCaptionToAll() {
      const v = parseInt(document.getElementById("bulkCap").value) || 0;
      for (const p of pages) for (const c of p.cells) c.caption_font_size = v;
      renderPages();
      document.getElementById("status").textContent = "Caption size applied locally - click Save to persist.";
    }

    // Needle length (gap + tip trim) and thickness on every cell, without touching colors.
    function applyNeedleToAll() {
      const num = (id, lo, hi, d) => { const v = parseInt(document.getElementById(id).value); return isNaN(v) ? d : Math.min(hi, Math.max(lo, v)); };
      const nw = num("bulkNw", 1, 20, 6), hub = num("bulkHub", 0, 60, 0), tip = Math.min(num("bulkTip", 0, 60, 0), 85 - hub);
      for (const p of pages) for (const c of p.cells) { c.needle_w = nw; c.needle_hub_pct = hub; c.needle_tip_pct = tip; }
      renderPages();
      document.getElementById("status").textContent = "Needle applied locally - click Save to persist.";
    }

    // Ten colour sets seen on real gauges, each with strong contrast between the needle, the ticks and the face.
    // [name, needle, ticks/dial, background]
    const COLOR_PRESETS = [
      ["Classic: white on black, red needle", 0xFF3B30, 0xFFFFFF, 0x000000],
      ["Racing orange",                      0xFF8C00, 0xE8E8E8, 0x000000],
      ["Night amber (easy on the eyes)",     0xFF5A00, 0xFFB000, 0x000000],
      ["Arctic blue",                        0x00B4FF, 0xCFE8FF, 0x06121F],
      ["Neon: cyan ticks, magenta needle",   0xFF2E88, 0x7DF9FF, 0x000000],
      ["Teal dial, coral needle",            0xFF6B3D, 0x66FFD9, 0x001414],
      ["Motorsport yellow needle",           0xFFE600, 0xFFFFFF, 0x000000],
      ["Vintage: cream dial, red needle",    0xD7262E, 0xF2E6C9, 0x1C1A14],
      ["Carbon grey",                        0xFF1744, 0xF5F5F5, 0x1E1E1E],
      ["Green phosphor",                     0xFFFFFF, 0x39FF14, 0x000000],
    ];
    // A small preview of a caption icon (same Material Design Icons path the screen's icon font is made from).
    function iconSvg(i) {
      const ic = (typeof ICONS !== "undefined" && ICONS[i]) || null;
      if (!ic || !ic[1]) return "";
      return `<svg viewBox="0 0 24 24" width="20" height="20" style="vertical-align:middle;fill:#4dd0e1"><path d="${ic[1]}"/></svg>`;
    }
    function presetOptions() { return '<option value="">Pick one...</option>' + COLOR_PRESETS.map((p, i) => `<option value="${i}">${p[0]}</option>`).join(""); }
    function applyCellPreset(pIdx, cIdx, i) {
      const p = COLOR_PRESETS[i]; if (!p) return;
      const c = pages[pIdx].cells[cIdx];
      c.needle_color = p[1]; c.tick_color = p[2]; c.bg_color = p[3];
      renderPages();
      document.getElementById("status").textContent = p[0] + " applied - click Save to keep it.";
    }
    function pickBulkPreset(i) {   // fills the three pickers above "Apply colors to All"
      const p = COLOR_PRESETS[i]; if (!p) return;
      const hex = v => "#" + v.toString(16).padStart(6, "0");
      document.getElementById("bulkNeedle").value = hex(p[1]);
      document.getElementById("bulkTick").value = hex(p[2]);
      document.getElementById("bulkBg").value = hex(p[3]);
    }

    async function applyColorsToAll() {
      const needle = document.getElementById("bulkNeedle").value.substring(1);
      const tick = document.getElementById("bulkTick").value.substring(1);
      const bg = document.getElementById("bulkBg").value.substring(1);
      for (const p of pages) {
        for (const c of p.cells) {
          c.needle_color = parseInt(needle, 16);
          c.tick_color = parseInt(tick, 16);
          c.bg_color = parseInt(bg, 16);
        }
      }
      renderPages();
      document.getElementById("status").textContent = "Applied locally - click Save to persist.";
    }

)rawliteral"
#include "web_indicator_editor.h"
R"rawliteral(
    { const sel = document.getElementById("bulkPreset"); if (sel) sel.innerHTML = presetOptions(); }
    load();
  </script>
</body>
</html>
)rawliteral";

static const char SD_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH SD Card</title>" PH_STYLE
R"rawliteral(<style>
    .tablewrap { overflow-x:auto; }
    table { width:100%; border-collapse:collapse; margin-top:8px; font-size:0.85em; }
    th, td { text-align:left; padding:8px 6px; border-bottom:1px solid #333; }
    th { color:#4dd0e1; }
    td:first-child { word-break:break-all; }
    td:nth-child(2), td:nth-child(3) { white-space:nowrap; }
    a.dl { color:#4dd0e1; text-decoration:none; }
    #uploadForm { margin-top:20px; background:#111; padding:16px; border-radius:8px; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>SD Card Files</h1>
  <div class="tablewrap">
  <table>
    <thead><tr><th>File</th><th>Size</th><th></th></tr></thead>
    <tbody id="rows"></tbody>
  </table>
  </div>
  <form id="uploadForm">
    <input type="file" id="fileInput">
    <button type="submit">Upload to SD Card</button>
    <div id="uploadStatus"></div>
  </form>
  
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
    async function refresh() {
      const res = await fetch("/sd/list");
      const files = await res.json();
      document.getElementById("rows").innerHTML = files.map(f =>
        `<tr><td>${f.name}</td><td>${f.size}</td><td><a class="dl" href="/sd/download?file=${encodeURIComponent(f.name)}">Download</a></td></tr>`
      ).join("");
    }
    document.getElementById("uploadForm").addEventListener("submit", async (e) => {
      e.preventDefault();
      const file = document.getElementById("fileInput").files[0];
      if (!file) return;
      const status = document.getElementById("uploadStatus");
      status.textContent = "Uploading...";
      const formData = new FormData();
      formData.append("file", file);
      const r = await fetch("/sd/upload", { method: "POST", body: formData });
      status.textContent = r.ok ? "Upload complete." : await r.text();
      refresh();
    });
    refresh();
  </script>
</body>
</html>
)rawliteral";

static const char LOGCHANS_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH Logging</title>" PH_STYLE
R"rawliteral(<style>
    label { display:flex; align-items:center; gap:10px; padding:10px; background:#111; border-radius:6px; margin-bottom:6px; }
    button { margin-top:10px; }
    #status, #boot { text-align:center; margin-top:10px; color:#4dd0e1; min-height:1.2em; }
    #status:empty, #boot:empty { display:none; }
    .trig { background:#111; border-radius:6px; padding:10px; margin-bottom:12px; }
    .trig select, .trig input { width:100%; box-sizing:border-box; margin:4px 0 8px; }
    .trig .lab { color:#4dd0e1; font-size:0.85em; }
    .now { text-align:center; padding:8px; border-radius:6px; background:#111; margin-bottom:12px; color:#4dd0e1; }
    #tmsg { text-align:center; color:#4dd0e1; min-height:1.2em; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>Logging</h1>
  <div class="now" id="now">Loading...</div>
  <h2>Log now</h2>
  <div class="trig">
    <button onclick="logNow()" id="bNow">Start logging now</button>
    <button onclick="logDebug()" id="bDbg">Start the debug log</button>
    <div class="lab" style="margin-top:6px">Log now runs until stopped, whatever the start condition says. The debug log is a separate CSV with every signal and the board's health, 10 rows a second. Neither survives a restart. Also: tap twice on the top third of the screen (logging), three times on the bottom third (debug log), or a hub button.</div>
    <div id="nmsg"></div>
  </div>
  <h2>Start logging when</h2>
  <div class="trig">
    <select id="tmode" onchange="showTrig()">
      <option value="0">The key is on (the ECU is sending data)</option>
      <option value="1">The engine is running (RPM above 400)</option>
      <option value="2">The car is moving (speed above 2 mph)</option>
      <option value="3">A sensor goes above or below a level</option>
      <option value="4">Only when I start it (Log now)</option>
    </select>
    <div id="tsigbox">
      <div class="lab">Sensor</div><select id="tsig"></select>
      <div class="lab">Starts when it is</div><select id="tabove"><option value="1">above</option><option value="0">below</option></select>
      <div class="lab">Level</div><input type="number" step="any" id="tlevel">
    </div>
    <div class="lab">Keep logging after it ends (seconds, 0 to 600)</div><input type="number" min="0" max="600" id="tstop">
    <div class="lab">File format</div><select id="tfmt"><option value="mlg">MegaLogViewer (.mlg)</option><option value="csv">CSV (.csv, for spreadsheets)</option></select>
    <button onclick="saveTrig()">Save start condition</button>
    <div id="tmsg"></div>
  </div>
  <p style="color:#888; font-size:0.9em;">Each time logging starts it makes a new file on the SD card, named by the GPS date and time (or log_1, log_2, ...). A new format or channel list applies from the next file. Nothing is logged while the simulator runs.</p>
  <h2>Channels</h2>
  <p style="text-align:center; color:#888; font-size:0.9em;">Choose which signals get written to the log - independent of what's shown on any display.</p>
  <div id="channels"></div>
  <button onclick="save()">Save</button>
  <div id="status"></div>
  <div id="boot">Page script has not started yet...</div>
  
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
    window.onerror = function(msg, src, line) { document.getElementById("boot").textContent = "Script error: " + msg + " (line " + line + ")"; };
    document.getElementById("boot").textContent = "";
    let loaded = false;
    let channels = [];
    function render() {
      document.getElementById("channels").innerHTML = channels.map((c, i) => `
        <label><input type="checkbox" ${c.enabled?"checked":""} onchange="channels[${i}].enabled=this.checked"> ${c.name}</label>
      `).join("");
    }
    async function load() {
      document.getElementById("status").textContent = "Loading...";
      try {
        const res = await fetch("/log-channels.json");
        channels = (await res.json()).sort((a, b) => a.name.localeCompare(b.name));
        render();
        loaded = true;
        document.getElementById("status").textContent = "";
      } catch (e) {
        document.getElementById("status").innerHTML = "Failed to load - " + e.message + ' <button type="button" onclick="load()">Retry</button>';
      }
    }
    async function save() {
      if (!loaded) { document.getElementById("status").textContent = "Not saved: page has not finished loading. Reload and try again."; return; }
      document.getElementById("status").textContent = "Saving...";
      try {
        const r = await fetch("/log-channels", { method: "POST", headers: {"Content-Type":"application/json"}, body: JSON.stringify(channels) });
        if (!r.ok) throw new Error("board returned " + r.status);
        document.getElementById("status").textContent = "Saved.";
      } catch (e) { document.getElementById("status").textContent = "Save FAILED: " + e.message; }
    }
    // ---- start condition ----
    const $ = id => document.getElementById(id);
    let trigLoaded = false;
    function showTrig() { $("tsigbox").style.display = $("tmode").value === "3" ? "" : "none"; }
    async function loadTrig() {
      try {
        const t = await (await fetch("/log-trigger.json")).json();
        t.signals.sort((a, b) => a.name.localeCompare(b.name));
        $("tsig").innerHTML = t.signals.map(s => `<option value="${s.id}">${s.name}</option>`).join("");
        $("tmode").value = String(t.mode); $("tsig").value = String(t.sig); $("tabove").value = t.above ? "1" : "0";
        $("tlevel").value = t.level; $("tstop").value = t.stop_delay_s; $("tfmt").value = t.format === "csv" ? "csv" : "mlg";
        showTrig(); trigLoaded = true;
      } catch (e) { $("tmsg").textContent = "Could not load the start condition - " + e.message; }
    }
    async function saveTrig() {
      if (!trigLoaded) { $("tmsg").textContent = "Not saved: the page has not finished loading."; return; }
      const p = { mode: $("tmode").value, sig: $("tsig").value, above: $("tabove").value, level: $("tlevel").value, stop: $("tstop").value, format: $("tfmt").value };
      try {
        const r = await fetch("/log-trigger", { method: "POST", headers: {"Content-Type": "application/x-www-form-urlencoded"}, body: new URLSearchParams(p).toString() });
        const t = await r.text();
        $("tmsg").textContent = r.ok ? "Saved." : "Not saved: " + t;
      } catch (e) { $("tmsg").textContent = "Save FAILED: " + e.message; }
    }
    let nowOn = false, dbgOn = false;
    async function logNow() { const r = await fetch("/log/now?on=" + (nowOn ? 0 : 1)); $("nmsg").textContent = await r.text(); pollNow(); }
    async function logDebug() { const r = await fetch("/log/debug?on=" + (dbgOn ? 0 : 1)); $("nmsg").textContent = await r.text(); pollNow(); }
    async function pollNow() {
      try { const st = await (await fetch("/status.json")).json(); $("now").textContent = st.logging ? st.logging : "No status";
            nowOn = !!st.log_now; dbgOn = !!st.log_debug;
            $("bNow").textContent = nowOn ? "Stop logging" : "Start logging now"; $("bDbg").textContent = dbgOn ? "Stop the debug log" : "Start the debug log"; }
      catch (e) { $("now").textContent = "Could not reach the board"; }
    }
    load(); loadTrig(); pollNow(); setInterval(pollNow, 2000);
  </script>
</body>
</html>
)rawliteral";

// First-boot setup (factory setup): where this screen goes, and the home Wi-Fi.
static const char SETUP_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH Setup</title>" PH_STYLE
R"rawliteral(<style>
    .card { background:#111; padding:14px 16px; border-radius:8px; margin:14px 0; }
    .card label { display:block; margin:10px 0 4px; }
    .card input, .card select { width:100%; box-sizing:border-box; }
    .note { color:#999; font-size:13px; }
    .msg { color:#7fdf7f; min-height:1em; margin-top:8px; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>Setup</h1>
  <p class="note" id="who"></p>
  <div class="card">
    <label>Where does this screen go?<select id="pos"><option value="">Pick one</option><option>Left</option><option>Center</option><option>Right</option><option>Single</option></select></label>
    <p class="note">Single: the only screen. With more than one, their names set their order (shift light, buttons). A screen with the CAN wire becomes the main one by itself.</p>
    <label>Home Wi-Fi name (optional)<input id="ssid" maxlength="32" autocomplete="off"></label>
    <label>Home Wi-Fi password<input id="pass" type="password" maxlength="63" autocomplete="new-password"></label>
    <p class="note">For updates and these pages at home. In the car the screens need no network; with a hub they join its own.</p>
    <button type="button" onclick="save()">Save and restart</button>
    <div class="msg" id="msg"></div>
  </div>
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
  fetch("/setup.json").then(r => r.json()).then(s => {
    document.getElementById("who").textContent = (s.setup ? "New screen. " : "Set up as " + s.name + ". ") + (s.hub ? "A hub is sending data." : "No hub heard yet.");
    if (["Left","Center","Right","Single"].includes(s.name)) document.getElementById("pos").value = s.name;
    document.getElementById("ssid").value = s.ssid || "";
  }).catch(() => {});
  async function save() {
    const m = document.getElementById("msg"), q = new URLSearchParams({ pos: document.getElementById("pos").value, ssid: document.getElementById("ssid").value, pass: document.getElementById("pass").value });
    try { const r = await fetch("/setup/save?" + q); m.style.color = r.ok ? "#7fdf7f" : "#ff8080"; m.textContent = await r.text(); }
    catch (e) { m.style.color = "#ff8080"; m.textContent = "No answer from the screen."; }
  }
</script></body></html>)rawliteral";

static const char SETTINGS_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH Board Settings</title>" PH_STYLE
R"rawliteral(<style>
    .card { background:#111; padding:14px 16px; border-radius:8px; margin:14px 0; }
    .card h2 { margin:0 0 8px; font-size:17px; color:#4dd0e1; }
    .card label { display:block; margin:8px 0 4px; }
    .card input[type=text], .card input[type=number], .card select { width:100%; box-sizing:border-box; }
    .card .chk { display:flex; gap:8px; align-items:center; }
    .card .chk input { width:auto; }
    .note { color:#999; font-size:13px; margin:6px 0 0; }
    .msg { color:#7fdf7f; font-size:13px; min-height:1em; margin-top:6px; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>Board Settings</h1>
  <p id="who" style="text-align:center;color:#4dd0e1;margin:4px 0">Loading...</p>

  <div class="card"><h2>Name</h2>
    <label>Board name (up to 20 characters)<input type="text" id="name" maxlength="20"></label>
    <button type="button" onclick="go('/name?set=' + encodeURIComponent(v('name')), 'mName')">Save name</button>
    <div class="msg" id="mName"></div></div>

  <div class="card"><h2>Display</h2>
    <label class="chk"><input type="checkbox" id="sweep"> Sweep all needles at startup</label>
    <label class="chk"><input type="checkbox" id="demo"> Demo: needles sweep while there is no data</label>
    <label class="chk"><input type="checkbox" id="perf"> Show FPS on the screen (until the next reboot)</label>
    <button type="button" onclick="saveDisplay()">Save display options</button>
    <p class="note">Demo and FPS change at once. The startup sweep applies at the next boot.</p>
    <div class="msg" id="mDisp"></div>
    <label class="chk"><input type="checkbox" id="gpsdot" onchange="go('/display?gpsdot=' + (this.checked ? 1 : 0), 'mRot')"> GPS lock dot (green with a fix, grey without)</label>
    <label>Turn the picture<select id="rot"><option value="d">As built for this board</option><option value="0">0&deg;</option><option value="1">90&deg;</option><option value="2">180&deg;</option><option value="3">270&deg;</option></select></label>
    <button type="button" onclick="go('/display?rot=' + document.getElementById('rot').value, 'mRot')">Turn now</button>
    <p class="note">For a screen that sits upside down or sideways. Applies at once and is saved; touch turns with it.</p>
    <div class="msg" id="mRot"></div>
    <label>Screen diameter, px (300 to 560; 466 is the whole panel)<input type="number" id="diam" min="300" max="560" step="2"></label>
    <button type="button" onclick="reboot('/diameter?set=' + v('diam'), 'mDiam')">Save diameter and reboot</button>
    <div class="msg" id="mDiam"></div></div>

  <div class="card"><h2>Touch</h2>
    <label class="chk"><input type="checkbox" id="tOn"> Use touch on this screen</label>
    <p class="note">Off: touching the screen does nothing (a tap still hides a full-screen warning). On: each gesture runs an action, like one of the hub's buttons. Page actions and Clear warning work on this screen alone; the others go to the hub.</p>
    <div id="tRows"></div>
    <button type="button" onclick="saveTouch()">Save touch</button>
    <div class="msg" id="mTouch"></div></div>

  <div class="card"><h2>Network</h2>
    <label class="chk"><input type="checkbox" id="static" onchange="showNet()"> Static IP</label>
    <div id="netFields">
      <label>IP address<input type="text" id="ip" placeholder="192.168.1.201"></label>
      <label>Gateway<input type="text" id="gw" placeholder="192.168.1.1"></label>
      <label>Subnet mask<input type="text" id="mask" placeholder="255.255.255.0"></label>
    </div>
    <button type="button" onclick="saveNet()">Save network and reboot</button>
    <p class="note">After a reboot the board is at its new address. If it can't be reached, type dhcp in the USB serial monitor.</p>
    <div class="msg" id="mNet"></div></div>

  <div class="card"><h2>ESP-NOW role</h2>
    <label>This board is<select id="role"><option value="auto">Automatic (remote if a hub or another screen sends data, main if only CAN is heard)</option><option value="main">Main (reads CAN, sends to the others)</option><option value="remote">Remote (shows the main board's data)</option></select></label>
    <button type="button" onclick="reboot('/role?set=' + v('role'), 'mRole')">Save role and reboot</button>
    <div class="msg" id="mRole"></div></div>

  <div class="card"><h2>Settings backup</h2>
    <p class="note">One file with this screen's settings: pages, gauges, colours, warnings, name, logging channels, display. With a hub, its Backup page saves every board at once.</p>
    <label class="chk"><input type="checkbox" id="bkpw"> Include Wi-Fi passwords</label>
    <button type="button" onclick="location.href='/backup.txt?pw=' + ck('bkpw')">Export</button>
    <label>Restore from a file (this screen's export, or the hub's whole-system backup)<input type="file" id="bkfile" accept=".txt,.json"></label>
    <button type="button" onclick="restoreFile()">Restore</button>
    <div class="msg" id="mBk"></div></div>

  <div class="card"><h2>Hub pairing</h2>
    <p class="note">This screen listens to one hub only: the first one it heard. Packets from any other board are ignored.
    After swapping the hub board, press Unpair; the next hub heard is taken.</p>
    <p>Paired hub: <b id="pairMac">--</b></p>
    <button type="button" onclick="unpair()">Unpair</button>
    <div class="msg" id="mPair"></div></div>

  <div class="card"><h2>Factory reset</h2>
    <p class="note">Erases every setting on this screen (name, role, network, pages, gauges, colours, logging channels, hub pairing) and restarts it into its first-boot setup. The firmware and the SD card's logs stay.
    Without the web page: hold BOOT while powering on, and press it again when the screen asks; or type <b>factory reset</b> in the USB serial monitor.</p>
    <button type="button" class="danger" onclick="factory()">Factory reset</button>
    <div class="msg" id="mFac"></div></div>
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
  const v = id => document.getElementById(id).value.trim();
  const ck = id => document.getElementById(id).checked ? 1 : 0;
  async function go(url, msgId) {
    const m = document.getElementById(msgId);
    try { const r = await fetch(url); m.style.color = r.ok ? "#7fdf7f" : "#ff8080"; m.textContent = await r.text(); }
    catch (e) { m.style.color = "#ff8080"; m.textContent = "No answer from the board."; }
  }
  function reboot(url, msgId) { if (confirm("The board will save this and reboot. Continue?")) go(url, msgId); }
  async function restoreFile() {
    const m = document.getElementById("mBk"), f = document.getElementById("bkfile").files[0];
    if (!f) { m.style.color = "#ff8080"; m.textContent = "Pick a file first."; return; }
    let body = await f.text();
    // A whole-system file from the hub's Backup page (.json): take this screen's part, by its name.
    try { const j = JSON.parse(body);
      if (j && j.msp_dash_backup && Array.isArray(j.parts)) {
        const st = await (await fetch("/status.json")).json(), nm = st && st.link ? st.link.name : "";
        const part = j.parts.find(p => p.kind === "screen" && p.board === nm);
        if (!part) { m.style.color = "#ff8080"; m.textContent = "That backup has no part for " + (nm || "this screen") + " (it has: " + j.parts.map(p => p.board).join(", ") + "). Use the hub's Backup page to put another screen's part here."; return; }
        body = part.text;
      } } catch (e) { /* not JSON: this screen's own .txt export */ }
    if (!confirm("Restore " + f.name + " onto this screen? Its current settings are replaced and it restarts.")) return;
    try { const r = await fetch("/restore", { method: "POST", headers: { "X-MSP": "1" }, body: body });
      m.style.color = r.ok ? "#7fdf7f" : "#ff8080"; m.textContent = await r.text(); }
    catch (e) { m.style.color = "#ff8080"; m.textContent = "No answer from the board."; }
  }
  async function unpair() {
    if (!confirm("Unpair this screen from its hub? It takes the next hub it hears.")) return;
    const m = document.getElementById("mPair");
    try { const r = await fetch("/unpair", { method: "POST", headers: { "X-MSP": "1" } }); m.style.color = r.ok ? "#7fdf7f" : "#ff8080"; m.textContent = await r.text();
      if (r.ok) document.getElementById("pairMac").textContent = "-- (waiting for a hub)"; }
    catch (e) { m.style.color = "#ff8080"; m.textContent = "No answer from the board."; }
  }
  async function factory() {
    if (!confirm("Factory reset this screen? Every setting is erased.")) return;
    if (!confirm("Really? This cannot be undone (export a backup first if unsure).")) return;
    const m = document.getElementById("mFac");
    try { const r = await fetch("/factory", { method: "POST", headers: { "X-MSP": "1" } }); m.textContent = await r.text(); }
    catch (e) { m.style.color = "#ff8080"; m.textContent = "No answer from the board."; }
  }
  let tNames = [], tActs = [];
  function tParam(a) { return a === "Go to page" || a === "Race mode" ? "page" : a === "Color scheme" ? "color" : a === "Toggle output" ? "out" : ""; }
  function tRow(k, label, a, p) {
    const opts = tActs.map(x => `<option value="${x.id}"${x.id === a ? " selected" : ""}>${x.name}</option>`).join("");
    return `<div class="row"><label>${label}<select id="ta_${k}" onchange="tShow('${k}')">${opts}</select></label>` +
      `<label id="tpl_${k}">Value<input type="number" id="tp_${k}" min="0" max="255" value="${p}"></label></div>`;
  }
  function tShow(k) {
    const s = document.getElementById("ta_" + k), n = s.options[s.selectedIndex].text, t = tParam(n);
    document.getElementById("tpl_" + k).style.display = t ? "" : "none";
    document.getElementById("tpl_" + k).firstChild.textContent = t === "page" ? "Page (1-8)" : t === "color" ? "Preset (255 = next)" : "Output (1-n)";
  }
  async function loadTouch() {
    try {
      const t = await (await fetch("/touch.json")).json();
      tActs = t.actions; tNames = t.gestures;
      document.getElementById("tOn").checked = !!t.on;
      document.getElementById("tRows").innerHTML = t.gestures.map(g => tRow(g.key, g.name, g.act, g.param)).join("");
      t.gestures.forEach(g => tShow(g.key));
    } catch (e) {}
  }
  async function saveTouch() {
    let q = "on=" + ck("tOn");
    for (const g of tNames) q += "&" + g.key + "=" + document.getElementById("ta_" + g.key).value + "," + (Number(document.getElementById("tp_" + g.key).value) || 0);
    await go("/touch?" + q, "mTouch");
  }
  loadTouch();
  async function saveDisplay() {
    await go("/display?sweep=" + ck("sweep") + "&demo=" + ck("demo"), "mDisp");
    await fetch("/perf?on=" + ck("perf")).catch(() => {});
  }
  function showNet() { document.getElementById("netFields").style.display = document.getElementById("static").checked ? "" : "none"; }
  function saveNet() {
    if (!document.getElementById("static").checked) return reboot("/net?dhcp=1", "mNet");
    reboot("/net?ip=" + encodeURIComponent(v("ip")) + "&gw=" + encodeURIComponent(v("gw")) + "&mask=" + encodeURIComponent(v("mask")), "mNet");
  }
  fetch("/status.json").then(r => r.json()).then(st => {
    const L = st.link || {};
    document.getElementById("who").textContent = (L.name || "") + " | build " + st.build + " | " + (st.ip || "");
    document.getElementById("name").value = L.name || "";
    document.getElementById("role").value = L.auto ? "auto" : (L.role === "remote" ? "remote" : "main");
    document.getElementById("pairMac").textContent = L.paired || "-- (waiting for a hub)";
    document.getElementById("sweep").checked = st.startup_sweep !== false;
    document.getElementById("demo").checked = st.demo !== false;
    document.getElementById("perf").checked = !!st.perf_overlay;
    document.getElementById("diam").value = st.diameter || 520;
    document.getElementById("gpsdot").checked = !!st.gps_dot;
    document.getElementById("rot").value = st.rot_saved === undefined || st.rot_saved === null ? "d" : String(st.rot_saved);
    document.getElementById("static").checked = !!st.static_ip;
    const n = st.net || {};
    document.getElementById("ip").value = n.ip || st.ip || "";
    document.getElementById("gw").value = n.gw || "";
    document.getElementById("mask").value = n.mask || "255.255.255.0";
    showNet();
  }).catch(() => { document.getElementById("who").textContent = "Could not read the board's settings."; });
</script>
</body></html>)rawliteral";

static const char OTA_HTML[] PROGMEM = PH_HEAD "<title>MSP-DASH Firmware Update</title>" PH_STYLE
R"rawliteral(<style>
    #updateForm { margin-top:20px; background:#111; padding:16px; border-radius:8px; }
    #bar { width:100%; background:#222; border-radius:6px; margin-top:10px; height:20px; overflow:hidden; }
    #barFill { height:100%; width:0%; background:#4dd0e1; }
    .warn { color:#ff8800; }
  </style>)rawliteral" PH_OPEN
R"rawliteral(<div class="pad">
  <h1>Firmware Update (OTA)</h1>
  <p id="buildinfo" style="text-align:center;color:#4dd0e1;margin:4px 0">Running build ...</p>
  <div style="background:#111;padding:12px;border-radius:8px;margin:10px 0"><b>From GitHub</b>
    <p id="rel" style="margin:6px 0">Latest release: not checked yet.</p>
    <button type="button" id="relInst" style="display:none" onclick="relInstall()">Install</button> <button type="button" onclick="relCheck()">Check now</button>
    <p style="color:#888;font-size:13px;margin:6px 0 0">Checked once a day on the home network. Installs only when you click: it downloads this board's file, checks it against the release and restarts. Uses the update password below.</p></div>
  <p class="warn">Upload the .ino.bin file from your build output. The board reboots automatically on success - do not close this page or power off the board during upload.</p>
  <form id="updateForm">
    <input type="file" id="fileInput" accept=".bin">
    <label>Update password (OTA_PASSWORD in wifi_config.h; empty if none is set) <input type="password" id="otaPw" autocomplete="current-password"></label>
    <button type="submit">Upload and Flash</button>
    <div id="bar"><div id="barFill"></div></div>
    <div id="status"></div>
  </form>
  
</div>)rawliteral" PH_CLOSE
R"rawliteral(
<script>
    let relBusy = false;
    async function relLoad() {
      try {
        const f = await (await fetch("/fw.json")).json(), L = f.latest && f.latest.screens;
        document.getElementById("rel").textContent = (L ? "Latest release " + L.tag + ", build " + L.build + ". " : "") +
          (f.installing && f.pct >= 0 ? "Downloading " + f.pct + " %" : f.msg || "");
        document.getElementById("relInst").style.display = L && L.build > f.build && !f.installing ? "" : "none";
        if (L) document.getElementById("relInst").textContent = "Install build " + L.build;
      } catch (e) { if (relBusy) document.getElementById("rel").textContent = "Restarting..."; }
    }
    async function relCheck() { try { document.getElementById("rel").textContent = await (await fetch("/fw/check")).text(); } catch (e) {} }
    async function relInstall() {
      if (!confirm("Install the new build from GitHub? The screen restarts at the end.")) return;
      const r = await fetch("/fw/install?pw=" + encodeURIComponent(document.getElementById("otaPw").value));
      document.getElementById("rel").textContent = await r.text();
      if (r.ok) relBusy = true;
    }
    relLoad(); setInterval(relLoad, 2000);
    fetch("/status.json").then(r => r.json()).then(st => {
      document.getElementById("buildinfo").textContent = "Running build " + st.build + " (compiled " + st.compiled + ")";
    }).catch(() => { document.getElementById("buildinfo").textContent = ""; });
    document.getElementById("updateForm").addEventListener("submit", async (e) => {
      e.preventDefault();
      const file = document.getElementById("fileInput").files[0];
      if (!file) return;
      const status = document.getElementById("status");
      const barFill = document.getElementById("barFill");
      status.textContent = "Uploading...";

      const xhr = new XMLHttpRequest();
      xhr.open("POST", "/update?pw=" + encodeURIComponent(document.getElementById("otaPw").value));
      xhr.upload.onprogress = (evt) => {
        if (evt.lengthComputable) {
          const pct = Math.round((evt.loaded / evt.total) * 100);
          barFill.style.width = pct + "%";
          status.textContent = "Uploading... " + pct + "%";
        }
      };
      xhr.onload = () => {
        if (xhr.status === 200) {
          status.textContent = "Update successful - rebooting...";
        } else {
          status.textContent = "Update FAILED: " + xhr.responseText;
        }
      };
      xhr.onerror = () => { status.textContent = "Upload error - connection lost (board may have already rebooted)."; };

      const formData = new FormData();
      formData.append("file", file);
      xhr.send(formData);
    });
  </script>
</body>
</html>
)rawliteral";

#define MAX_CAN_IDS 32
typedef struct {
  uint32_t id;
  uint8_t data[8];
  uint8_t dlc;
  unsigned long lastSeen;
  uint32_t countSinceLastCalc;
  uint32_t hz;
} CanMonitorEntry;

static CanMonitorEntry s_canTable[MAX_CAN_IDS];
static int s_canTableCount = 0;
static unsigned long s_lastHzCalc = 0;

static unsigned long s_lastBroadcast = 0;
static const unsigned long BROADCAST_INTERVAL_MS = 500;

// The CAN frame table is written by the dedicated CAN receive task
// (can_parsing.h), read by the web server task, and has its Hz values
// recomputed from loop() - so every access goes through this short
// spinlock. Without it, the once-a-second Hz reset could race with a
// frame increment and briefly show a doubled rate in the frames/s count.
static portMUX_TYPE s_canTableMux = portMUX_INITIALIZER_UNLOCKED;

void web_monitor_track_can_frame(uint32_t id, uint8_t *data, uint8_t dlc) {
  if (dlc > 8) dlc = 8;
  unsigned long now = millis();
  portENTER_CRITICAL(&s_canTableMux);
  for (int i = 0; i < s_canTableCount; i++) {
    if (s_canTable[i].id == id) {
      memcpy(s_canTable[i].data, data, dlc);
      s_canTable[i].dlc = dlc;
      s_canTable[i].lastSeen = now;
      s_canTable[i].countSinceLastCalc++;
      portEXIT_CRITICAL(&s_canTableMux);
      return;
    }
  }
  if (s_canTableCount < MAX_CAN_IDS) {
    CanMonitorEntry *e = &s_canTable[s_canTableCount];
    e->id = id;
    memcpy(e->data, data, dlc);
    e->dlc = dlc;
    e->lastSeen = now;
    e->countSinceLastCalc = 1;
    e->hz = 0;
    s_canTableCount++;
  }
  portEXIT_CRITICAL(&s_canTableMux);
  // If the table is full, new/unseen IDs are silently dropped - 32 is
  // generous headroom for a typical ECU broadcast set, and this is a
  // diagnostic tool, not a requirement for correctness elsewhere.
}

// Total CAN frames/second across every ID seen, and how many distinct IDs -
// lets the web page tell "no CAN traffic at all" apart from "traffic is
// arriving but nothing was decoded".
static void canTableTotals(uint32_t *fps, int *ids) {
  uint32_t total = 0;
  portENTER_CRITICAL(&s_canTableMux);
  for (int i = 0; i < s_canTableCount; i++) total += s_canTable[i].hz;
  *ids = s_canTableCount;
  portEXIT_CRITICAL(&s_canTableMux);
  *fps = total;
}

static void recomputeCanHz() {
  portENTER_CRITICAL(&s_canTableMux);
  for (int i = 0; i < s_canTableCount; i++) {
    s_canTable[i].hz = s_canTable[i].countSinceLastCalc;
    s_canTable[i].countSinceLastCalc = 0;
  }
  portEXIT_CRITICAL(&s_canTableMux);
}


// ---- static IP (per board, saved in NVS "net"; empty = DHCP) ----
// Set: /net?ip=192.168.1.201&gw=192.168.1.1&mask=255.255.255.0 (&dns= optional, default = gw). Back to DHCP: /net?dhcp=1
// Recovery if a board becomes unreachable: type "dhcp" + Enter in the USB serial monitor.
static bool parseIp(const String &s, IPAddress &out) { return s.length() && out.fromString(s); }

static void netSave(const String &ip, const String &gw, const String &mask, const String &dns) {
  Preferences pr; pr.begin("net", false);
  pr.putString("ip", ip); pr.putString("gw", gw); pr.putString("mask", mask); pr.putString("dns", dns);
  pr.end();
}

static bool netLoad(IPAddress &ip, IPAddress &gw, IPAddress &mask, IPAddress &dns) {
  Preferences pr; pr.begin("net", true);
  String a = pr.getString("ip", ""), b = pr.getString("gw", ""), c = pr.getString("mask", ""), d = pr.getString("dns", "");
  pr.end();
  if (!parseIp(a, ip) || !parseIp(b, gw) || !parseIp(c, mask)) return false;
  if (!parseIp(d, dns)) dns = gw;
  return true;
}

// ---- the home network: set in the first-boot setup (NVS "wifi"), else the one built in (wifi_config.h) ----
static String s_homeSsid, s_homePass;
static bool s_setupMode = false;          // no position chosen yet (new or reset board): setup network + /setup
static char s_setupSsid[33] = "";
#define SETUP_PASS "mspdash123"
const char *web_monitor_home_ssid(void) { return s_homeSsid.c_str(); }
bool web_monitor_setup_mode(void) { return s_setupMode; }
// Screens 279: what wifi_config.h held is remembered (NVS "built"), so a build without it (a release or a nightly from
// the app) still joins the home network and asks for the same update password.
static String s_builtSsid, s_builtPass;
static char s_otaSaved[65] = "";
static void builtRemember() {
  Preferences p; p.begin("built", false);
  bool hasSsid = WIFI_SSID[0] && strcmp(WIFI_SSID, "YOUR_SSID_HERE");
  if (hasSsid) {
    if (p.getString("ssid", "") != WIFI_SSID) p.putString("ssid", WIFI_SSID);
    if (p.getString("pass", "") != WIFI_PASSWORD) p.putString("pass", WIFI_PASSWORD);
  }
  if (OTA_PASSWORD[0] && p.getString("otapw", "") != OTA_PASSWORD) p.putString("otapw", OTA_PASSWORD);
  s_builtSsid = p.getString("ssid", ""); s_builtPass = p.getString("pass", "");
  if (p.isKey("otapw")) p.getString("otapw", s_otaSaved, sizeof s_otaSaved);
  p.end();
  ota_set_saved_password(s_otaSaved);
}
static void homeLoad() {
  Preferences p; p.begin("wifi", true);
  s_homeSsid = p.getString("ssid", ""); s_homePass = p.getString("pass", "");
  p.end();
  if (!s_homeSsid.length()) { s_homeSsid = s_builtSsid; s_homePass = s_builtPass; }
  Preferences l; l.begin("link", true); s_setupMode = !l.isKey("name"); l.end();
}
// The settings this board backs up: its namespaces (the Wi-Fi passwords only on request) and its gauge file.
static const char *const BK_NS[] = { "disp", "hubnet", "link", "logchans", "net", "sdlog", "slots", "touch", "wifi", "seen" };
static const char *const BK_SECRET[] = { "wifi", "hubnet" };
static const char *const BK_FILES[] = { "cfg_display.json" };
static bool bkFileWrite(const char *name, const uint8_t *d, size_t n) {
  if (strcmp(name, "cfg_display.json")) return false;
  FILE *f = fopen("/ffat/cfg_display.json", "wb"); if (!f) return false;
  bool ok = fwrite(d, 1, n, f) == n; fclose(f); return ok;
}
// Factory reset: every setting and the gauge file gone; restarts into the first-boot setup. Keeps firmware and SD logs.
void web_monitor_factory_reset(void) {
  remove("/ffat/cfg_display.json");
  bk_factory_wipe();
  Serial.println("Factory reset done, restarting");
  delay(200); ESP.restart();
}

// ---- updates from GitHub (fw_update.h): only on the home network, never on the hub's own network in the car ----
static FwWant s_fwFiles[] = { { "screens", BOARD_FW_NAME, {}, 0 } };   // this board's file only (board.h)
// Asked of the WiFi driver at most once a second (screens 256): asked every loop (252-255) it took CPU time and WiFi
// locks away from the display, and the needle and text tore.
static bool fw_online() {
  static uint32_t lastMs = 0; static bool online = false;
  uint32_t now = millis();
  if (!lastMs || now - lastMs >= 1000) {
    lastMs = now ? now : 1;
    online = WiFi.status() == WL_CONNECTED && s_homeSsid.length() && WiFi.SSID() == s_homeSsid;
  }
  return online;
}

// Board health columns for the debug log (sd_logging_set_health)
static void debugHealth(char *buf, int size) {
  static uint32_t rssiMs = 0; static int rssi = 0;
  if (millis() - rssiMs > 1000) { rssiMs = millis(); rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }   // once a second: it asks the WiFi driver
  snprintf(buf, size, ",%lu,%lu,%u,%u,%ld,%lu,%d", (unsigned long)lcd_perf_fps(), (unsigned long)lcd_perf_busy_pct(),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           (long)espnow_link_last_ms(), (unsigned long)espnow_link_pps(), rssi);
}

void web_monitor_init(void) {
  fw_update_setup(s_fwFiles, 1, 0, FW_BUILD_NUMBER);
  sd_logging_set_health("fps,draw_pct,ram_kb,psram_kb,link_age_ms,link_pps,rssi", debugHealth);
  builtRemember();
  homeLoad();
  WiFi.mode(WIFI_STA);
  { char nm[ESPNOW_NAME_LEN + 1], hn[32]; espnow_link_name(nm); mdns_host(nm, hn); WiFi.setHostname(hn); }   // msp-dash-left in the router
  {   // answer the build scripts' broadcast search
    static AsyncUDP s_disc;
    if (s_disc.listen(DISCOVER_PORT)) s_disc.onPacket([](AsyncUDPPacket &p) {
      if (p.length() >= 8 && !memcmp(p.data(), DISCOVER_ASK, 8)) {
        char nm[ESPNOW_NAME_LEN + 1], r[64]; espnow_link_name(nm);
        int n = discover_reply("screen", nm, FW_BUILD_NUMBER, r, sizeof r); p.write((const uint8_t *)r, n);
      }
    });
  }
  {
    IPAddress ip, gw, mask, dns;
    if (netLoad(ip, gw, mask, dns)) {
      WiFi.config(ip, gw, mask, dns);
      Serial.printf("Static IP %s (gateway %s)\n", ip.toString().c_str(), gw.toString().c_str());
    }
  }
  // Quick look for the home network first (about 1.5 s). Not in range (in the car): skip the join entirely, so ESP-NOW
  // starts right away instead of after a 20 s wait. In range: join as before.
  bool homeSeen = false;
  {
    int n = WiFi.scanNetworks(false, false, false, 100);
    for (int i = 0; i < n && !homeSeen; i++) if (s_homeSsid.length() && WiFi.SSID(i) == s_homeSsid) homeSeen = true;
    WiFi.scanDelete();
    Serial.printf("WiFi scan: %d networks, \"%s\" %s\n", n, s_homeSsid.c_str(), homeSeen ? "found" : "not found - skipping WiFi");
  }
  if (homeSeen) WiFi.begin(s_homeSsid.c_str(), s_homePass.c_str());
  Serial.printf("Connecting to WiFi network \"%s\"", s_homeSsid.c_str());

  unsigned long startAttempt = millis();
  while (homeSeen && WiFi.status() != WL_CONNECTED && millis() - startAttempt < 15000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.print("WiFi connected. IP address: ");
    Serial.println(WiFi.localIP());
    char name[ESPNOW_NAME_LEN + 1], host[32]; espnow_link_name(name); mdns_host(name, host);   // msp-dash-left.local, ...
    if (MDNS.begin(host)) { MDNS.addService("http", "tcp", 80); Serial.printf("Name on the network: %s.local\n", host); }
  } else {
    Serial.println();
    Serial.println("WiFi connection FAILED - web monitor will not be reachable.");
  }

  // First-boot setup: its own network ("MSP-DASH-Setup-XXXX", on the car channel, or the home one's) and /setup.
  if (s_setupMode) {
    uint8_t mac[6]; WiFi.macAddress(mac);
    snprintf(s_setupSsid, sizeof s_setupSsid, "MSP-DASH-Setup-%02X%02X", mac[4], mac[5]);
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(s_setupSsid, SETUP_PASS, WiFi.status() == WL_CONNECTED ? WiFi.channel() : ESPNOW_CAR_CHANNEL);
    Serial.printf("First-boot setup: join \"%s\" (password %s), open http://192.168.4.1/setup\n", s_setupSsid, SETUP_PASS);
  }
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (s_setupMode) { request->redirect("/setup"); return; }
    request->send_P(200, "text/html", INDEX_HTML);
  });
  server.on("/setup/save", HTTP_GET, [](AsyncWebServerRequest *request) {   // position, and the home network (optional)
    auto P = [&](const char *k) { return request->hasParam(k) ? request->getParam(k)->value() : String(""); };
    String pos = P("pos"), ss = P("ssid"), pw = P("pass"); ss.trim();
    if (pos != "Left" && pos != "Center" && pos != "Right" && pos != "Single") { request->send(400, "text/plain", "Pick where this screen goes"); return; }
    if (ss.length() > 32 || pw.length() > 63 || (ss.length() && pw.length() && pw.length() < 8)) { request->send(400, "text/plain", "Network name up to 32 characters; password 8 to 63 (or none for an open network)"); return; }
    espnow_link_set_name(pos.c_str());
    if (ss.length()) { Preferences p; p.begin("wifi", false); p.putString("ssid", ss); p.putString("pass", pw); p.end(); }
    request->send(200, "text/plain", "Saved. The screen restarts as " + pos + (ss.length() ? " and joins " + ss : String("")) + ".");
    s_rebootAtMs = millis() + 1500;
  });
  server.on("/setup.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm);
    String j = String("{\"setup\":") + (s_setupMode ? "true" : "false") + ",\"name\":\"" + nm + "\",\"ssid\":\"" + s_homeSsid + "\",\"hub\":" + (espnow_link_hub_heard() ? "true" : "false") + "}";
    request->send(200, "application/json", j);
  });
  // After /setup/save and /setup.json: AsyncWebServer's "/setup" also answers "/setup/<anything>", so registered first it
  // swallowed the Save request (build 227 fix).
  server.on("/setup", HTTP_GET, [](AsyncWebServerRequest *request) { request->send_P(200, "text/html", SETUP_HTML); });
  // ---- settings backup (factory setup): export as lines, restore (checked first), factory reset ----
  server.on("/backup.txt", HTTP_GET, [](AsyncWebServerRequest *request) {
    bool pw = request->hasParam("pw") && request->getParam("pw")->value() == "1";
    char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm);
    String out = String("# msp-dash screen ") + nm + " build " + FW_BUILD_NUMBER + "\n";
    out += bk_export(BK_NS, sizeof BK_NS / sizeof *BK_NS, BK_SECRET, sizeof BK_SECRET / sizeof *BK_SECRET, pw);
    FILE *f = fopen("/ffat/cfg_display.json", "rb");
    if (f) {
      fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
      if (n > 0 && n < 100000) {
        uint8_t *b = (uint8_t *)ps_malloc(n); char *h = (char *)ps_malloc(2 * n + 1);
        if (b && h && fread(b, 1, n, f) == (size_t)n) { bk_hex(b, (int)n, h); out += "f cfg_display.json "; out += h; out += "\n"; }
        free(b); free(h);
      }
      fclose(f);
    }
    AsyncWebServerResponse *r = request->beginResponse(200, "text/plain", out);
    r->addHeader("Content-Disposition", String("attachment; filename=\"msp-dash-") + nm + ".txt\"");
    request->send(r);
  });
  server.on("/restore", HTTP_POST,
    [](AsyncWebServerRequest *request) {
      char *body = (char *)request->_tempObject;
      if (!request->hasHeader("X-MSP")) { request->send(403, "text/plain", "Forbidden"); return; }
      if (!body) { request->send(400, "text/plain", "Nothing received"); return; }
      int bad = bk_check(body, BK_NS, sizeof BK_NS / sizeof *BK_NS, BK_FILES, 1);
      if (bad) { request->send(400, "text/plain", "Not restored: line " + String(bad) + " is not a setting this screen knows. Nothing was changed."); return; }
      bool ok = bk_apply(body, BK_NS, sizeof BK_NS / sizeof *BK_NS, BK_FILES, 1, bkFileWrite);
      request->send(ok ? 200 : 500, "text/plain", ok ? "Restored. The screen restarts." : "Restored with errors; the screen restarts.");
      s_rebootAtMs = millis() + 1500;
    },
    NULL,
    [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
      if (total > 400000) return;
      if (index == 0) { request->_tempObject = ps_malloc(total + 1); }
      char *b = (char *)request->_tempObject; if (!b) return;
      memcpy(b + index, data, len);
      if (index + len == total) b[total] = 0;
    });
  server.on("/unpair", HTTP_POST, [](AsyncWebServerRequest *request) {    // forget the hub (link_pair.h); POST with X-MSP
    if (!request->hasHeader("X-MSP")) { request->send(403, "text/plain", "Forbidden"); return; }
    espnow_link_unpair();
    request->send(200, "text/plain", "Unpaired. The next hub this screen hears becomes its hub.");
  });
  server.on("/factory", HTTP_POST, [](AsyncWebServerRequest *request) {   // POST with the X-MSP header, like /reboot
    if (!request->hasHeader("X-MSP")) { request->send(403, "text/plain", "Forbidden"); return; }
    request->send(200, "text/plain", "Factory reset: every setting is erased and the screen restarts into its first-boot setup.");
    s_factoryAtMs = millis() + 1200;
  });




  // Everything needed to answer "is the board running what I think, and is
  // CAN actually flowing?" - build number, uptime, memory, WiFi, CAN driver
  // health, and per-signal data status.
  server.on("/net", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (request->hasParam("dhcp")) {
      netSave("", "", "", "");
      request->send(200, "text/plain", "DHCP set. Rebooting; find the new IP in your router.");
      s_rebootAtMs = millis() + 800; return;
    }
    auto P = [&](const char *k) { return request->hasParam(k) ? request->getParam(k)->value() : String(""); };
    String ip = P("ip"), gw = P("gw"), mask = P("mask"), dns = P("dns");
    IPAddress a, g, m, d;
    if (!parseIp(ip, a) || !parseIp(gw, g) || !parseIp(mask, m) || (dns.length() && !parseIp(dns, d))) {
      request->send(400, "text/plain", "use /net?ip=192.168.1.201&gw=192.168.1.1&mask=255.255.255.0 (&dns= optional) or /net?dhcp=1");
      return;
    }
    if (((uint32_t)a & (uint32_t)m) != ((uint32_t)g & (uint32_t)m) || a == g) {
      request->send(400, "text/plain", "ip and gw must be in the same subnet and not equal; nothing saved");
      return;
    }
    netSave(ip, gw, mask, dns);
    request->send(200, "text/plain", "Static IP " + ip + " saved. Rebooting; open http://" + ip + "/");
    s_rebootAtMs = millis() + 800;
  });

  // Board name (shown on its page and in the main board's list): /name?set=Remote%201 . No reboot needed.
  server.on("/name", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (!request->hasParam("set")) { request->send(400, "text/plain", "use /name?set=Remote 1"); return; }
    String n = request->getParam("set")->value(); n.trim();
    espnow_link_set_name(n.c_str());
    request->send(200, "text/plain", "Name set to " + n);
  });

  // Performance overlay on the screen: /perf?on=1 or /perf?on=0 (not saved; off after a reboot)
  server.on("/perf", HTTP_GET, [](AsyncWebServerRequest *request) {
    bool on = request->hasParam("on") && request->getParam("on")->value() == "1";
    lcd_perf_overlay(on);
    request->send(200, "text/plain", String("Perf overlay ") + (on ? "on" : "off") + ": " + lcd_perf_fps() + " fps, drawing " + lcd_perf_busy_pct() + "%");
  });

  // Visible screen diameter for the gauge layout: /diameter?set=440 (300-560, 466 = the whole panel). Saved, reboots.
  server.on("/diameter", HTTP_GET, [](AsyncWebServerRequest *request) {
    int d = request->hasParam("set") ? request->getParam("set")->value().toInt() : 0;
    if (d < GAUGE_DIAMETER_MIN || d > GAUGE_DIAMETER_MAX) { request->send(400, "text/plain", "use /diameter?set=466 (300 to 560)"); return; }
    Preferences dp; dp.begin("disp", false); dp.putInt("diam", d); dp.end();
    request->send(200, "text/plain", "Diameter " + String(d) + " saved. Rebooting.");
    s_rebootAtMs = millis() + 800;
  });

  // Touch (screens 254): /touch.json = on/off, each gesture's action and value, and the actions to pick from;
  // /touch?on=1&tap=<action>,<value>&long=...&left=...&right=...&up=...&down=... saves and applies at once.
  // Log now and the debug log (screens 257): ?on=1|0. Not saved: a restart turns both off.
  server.on("/log/now", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (!sd_storage_is_mounted()) { request->send(409, "text/plain", "No SD card on this screen"); return; }
    bool on = sd_logging_manual(request->hasParam("on") ? request->getParam("on")->value().toInt() : -1);
    request->send(200, "text/plain", on ? "Logging now (until stopped or a restart)" : "Log now stopped");
  });
  server.on("/log/debug", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (!sd_storage_is_mounted()) { request->send(409, "text/plain", "No SD card on this screen"); return; }
    bool on = sd_logging_debug(request->hasParam("on") ? request->getParam("on")->value().toInt() : -1);
    request->send(200, "text/plain", on ? "Debug log on (CSV, until stopped or a restart)" : "Debug log stopped");
  });
  server.on("/touch.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    TouchCfg c; touch_settings_get(&c);
    String j = "{\"on\":"; j += c.on ? "true" : "false"; j += ",\"gestures\":[";
    for (int g = 1; g < TG_COUNT; g++) {
      if (g > 1) j += ",";
      j += "{\"key\":\""; j += TG_KEYS[g]; j += "\",\"name\":\""; j += TG_NAMES[g];
      j += "\",\"act\":" + String(c.act[g]) + ",\"param\":" + String(c.param[g]) + "}";
    }
    j += "],\"actions\":[";
    bool first = true;
    for (int a = 0; a < BA_COUNT; a++) {
      if (!touch_action_ok(a)) continue;
      if (!first) j += ","; first = false;
      j += "{\"id\":" + String(a) + ",\"name\":\""; j += BA_NAMES[a]; j += touch_action_local(a) ? " (this screen)" : ""; j += "\"}";
    }
    request->send(200, "application/json", j + "]}");
  });
  server.on("/touch", HTTP_GET, [](AsyncWebServerRequest *request) {
    TouchCfg c; touch_settings_get(&c);
    if (request->hasParam("on")) c.on = request->getParam("on")->value() == "1";
    for (int g = 1; g < TG_COUNT; g++) {
      if (!request->hasParam(TG_KEYS[g])) continue;
      String v = request->getParam(TG_KEYS[g])->value();
      int comma = v.indexOf(',');
      int a = (comma < 0 ? v : v.substring(0, comma)).toInt(), p = comma < 0 ? 0 : v.substring(comma + 1).toInt();
      if (!touch_action_ok(a)) { request->send(400, "text/plain", String("Not an action for touch: ") + v); return; }
      if (p < 0 || p > 255) { request->send(400, "text/plain", "Value: 0 to 255"); return; }
      c.act[g] = (uint8_t)a; c.param[g] = (uint8_t)p;
    }
    touch_settings_set(&c);
    request->send(200, "text/plain", c.on ? "Touch ON: saved" : "Touch OFF: saved");
  });

  // Startup sweep and demo sweep: /display?sweep=1|0 and/or &demo=1|0. Saved; demo applies at once, sweep at next boot.
  // rot=0..3 turns the picture (90 degree steps), rot=d goes back to the board's own; saved, at once (screens 254).
  server.on("/display", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (request->hasParam("gpsdot")) {   // the GPS lock dot on this screen (screens 257), saved
      bool on = request->getParam("gpsdot")->value() == "1";
      gps_dot_set(on);
      request->send(200, "text/plain", on ? "GPS lock dot on" : "GPS lock dot off");
      return;
    }
    if (request->hasParam("rot")) {
      String r = request->getParam("rot")->value();
      int v = r == "d" ? ROT_DEFAULT : r.toInt();
      if (r != "d" && (r.length() != 1 || v < 0 || v > 3)) { request->send(400, "text/plain", "rot: 0, 1, 2, 3 or d"); return; }
      rotation_set(v);
      request->send(200, "text/plain", String("Turned to ") + rot_degrees(rot_pick(v, BOARD_LCD_ROTATE)) + " degrees" + (v == ROT_DEFAULT ? " (this board's own)" : ""));
      return;
    }
    Preferences dp; dp.begin("disp", false);
    if (request->hasParam("sweep")) dp.putBool("sweep", request->getParam("sweep")->value() == "1");
    if (request->hasParam("demo")) dp.putBool("demo", request->getParam("demo")->value() == "1");
    bool sw = dp.getBool("sweep", true), de = dp.getBool("demo", true); dp.end();
    gauge_app_set_options(sw, de);
    request->send(200, "text/plain", String("Startup sweep ") + (sw ? "ON" : "OFF") + ", demo " + (de ? "ON" : "OFF"));
  });

  // Board role for the ESP-NOW link: /role?set=main or /role?set=remote, saved, then the board reboots.
  server.on("/role", HTTP_GET, [](AsyncWebServerRequest *request) {
    String r = request->hasParam("set") ? request->getParam("set")->value() : "";
    if (r != "main" && r != "remote" && r != "auto") { request->send(400, "text/plain", "use /role?set=auto, main or remote"); return; }
    if (r == "auto") espnow_link_set_auto(); else espnow_link_set_remote(r == "remote");
    request->send(200, "text/plain", "Role set to " + r + ". Rebooting.");
    s_rebootAtMs = millis() + 800;
  });

  server.on("/status.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc(json_psram_allocator());
    doc["build"] = FW_BUILD_NUMBER;
    doc["logging"] = sd_logging_status_text();
    doc["log_now"] = sd_logging_manual_on(); doc["log_debug"] = sd_logging_debug_on(); doc["gps_dot"] = (bool)g_gps_dot_on;
    doc["compiled"] = FW_COMPILED;
    doc["uptime_s"] = (uint32_t)(millis() / 1000);
    doc["page"] = gauge_app_current_page() + 1; doc["pages"] = gauge_app_page_count();   // 1-based (screens 278: the Setup app follows it)
    doc["heap_internal_free"] = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    doc["heap_internal_lowest"] = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    doc["psram_free"] = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    doc["wifi_rssi"] = WiFi.RSSI();
    doc["ws_clients"] = ws.count();
    { Preferences dp; dp.begin("disp", true); doc["diameter"] = dp.getInt("diam", GAUGE_DIAMETER_BOARD_DEFAULT);
      doc["startup_sweep"] = dp.getBool("sweep", true); doc["demo"] = dp.getBool("demo", true); dp.end(); }
    { int r = rotation_saved(); if (r == ROT_DEFAULT) doc["rot_saved"] = nullptr; else doc["rot_saved"] = r;
      doc["rot"] = lcd_get_rotation(); doc["rot_board"] = BOARD_LCD_ROTATE; doc["board"] = BOARD_LABEL; }
    doc["fps"] = lcd_perf_fps();
    doc["lvgl_busy"] = lcd_perf_busy_pct();
    JsonObject link = doc["link"].to<JsonObject>();
    char mac[18]; espnow_link_peer_mac(mac);
    link["role"] = espnow_link_is_remote() ? "remote" : "main";
    link["auto"] = espnow_link_is_auto();       // no saved role: worked out at start (factory setup)
    doc["hub"] = espnow_link_hub_heard();       // a hub is sending: the full system
    { char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm); link["name"] = nm; }
    link["pps"] = espnow_link_pps();
    link["last_ms"] = espnow_link_last_ms();
    link["from"] = mac;
    { char pm[18]; if (espnow_link_paired_mac(pm)) link["paired"] = pm; }   // the one hub it listens to (link_pair.h)
    link["channel"] = espnow_link_channel();
    link["my_mac"] = WiFi.macAddress();
    { LinkBoard bs[ESPNOW_MAX_BOARDS]; int nb = espnow_link_boards(bs);
      JsonArray arr = link["boards"].to<JsonArray>();
      for (int i = 0; i < nb; i++) { JsonObject o = arr.add<JsonObject>(); o["mac"] = bs[i].mac; o["ip"] = bs[i].ip; o["build"] = bs[i].build; o["name"] = bs[i].name; o["age_ms"] = bs[i].age_ms; } }
    { IPAddress i, g, m, d; bool st = netLoad(i, g, m, d); doc["static_ip"] = st; doc["ip"] = WiFi.localIP().toString();
      if (st) { JsonObject n = doc["net"].to<JsonObject>(); n["ip"] = i.toString(); n["gw"] = g.toString(); n["mask"] = m.toString(); } }
    doc["perf_overlay"] = lcd_perf_overlay_on();
    doc["brightness"] = lcd_get_brightness_pct();

    JsonObject can = doc["can"].to<JsonObject>();
    uint32_t fps; int ids;
    canTableTotals(&fps, &ids);
    can["frames_per_s"] = fps;
    can["ids_seen"] = ids;
    twai_status_info_t st;
    if (twai_get_status_info(&st) == ESP_OK) {
      const char *stateName = st.state == TWAI_STATE_RUNNING ? "running"
                            : st.state == TWAI_STATE_BUS_OFF ? "bus-off"
                            : st.state == TWAI_STATE_RECOVERING ? "recovering" : "stopped";
      can["state"] = stateName;
      can["rx_queue"] = st.msgs_to_rx;
      can["rx_missed"] = st.rx_missed_count;
      can["rx_overrun"] = st.rx_overrun_count;
      can["bus_errors"] = st.bus_error_count;
    } else {
      can["state"] = "driver not installed";
    }

    JsonObject simObj = doc["simulator"].to<JsonObject>();
    simObj["active"] = sim_is_active();
    simObj["manual"] = sim_is_manual();
    simObj["seconds_left"] = sim_seconds_left();
    simObj["last_stop"] = sim_last_stop_reason();

    JsonObject store = doc["storage"].to<JsonObject>();
    store["mounted"] = gauge_config_storage_ok();
    store["last_error"] = gauge_config_last_error();
    store["display_cfg_bytes"] = (uint32_t)gauge_config_saved_bytes(0);
    store["flash_free"] = (uint32_t)FFat.freeBytes();

    JsonArray sigs = doc["signals"].to<JsonArray>();
    for (int sig = 1; sig < SIG_COUNT; sig++) {
      JsonObject o = sigs.add<JsonObject>();
      o["name"] = gauge_config_signal_name((SignalId)sig);
      o["has_data"] = gauge_config_signal_has_data((SignalId)sig);
      o["age_ms"] = gauge_config_signal_age_ms((SignalId)sig);
    }
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  // Restart the board (so the round display rebuilds its pages from the saved config). Needs a custom
  // header: a web page on another site cannot add one to a request without the browser asking this
  // board's permission first (which it never grants), so nobody can reboot the board from a random page.
  server.on("/reboot", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (!request->hasHeader("X-MSP")) { request->send(403, "text/plain", "Forbidden"); return; }
    s_rebootAtMs = millis() + 800;   // let this reply go out first
    if (s_rebootAtMs == 0) s_rebootAtMs = 1;
    request->send(200, "text/plain", "Rebooting");
  });

  server.on("/page-nav", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (request->hasParam("page", true)) {   // a page by number, 1-based (screens 278: the Setup app's Live view)
      int pg = request->getParam("page", true)->value().toInt();
      if (pg >= 1) g_requested_page = pg - 1;
    }
    if (request->hasParam("delta", true)) {
      int delta = request->getParam("delta", true)->value().toInt();
      g_page_nav_delta = (delta > 0) ? 1 : (delta < 0) ? -1 : 0;
    }
    request->send(200, "text/plain", "OK");
  });

  server.on("/gauges", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", GAUGES_HTML);
  });





  server.on("/signals.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc(json_psram_allocator());
    JsonArray arr = doc.to<JsonArray>();
    for (int sig = 0; sig < SIG_COUNT; sig++) {
      JsonObject o = arr.add<JsonObject>();
      o["id"] = sig;
      o["name"] = gauge_config_signal_name((SignalId)sig);
      o["age_ms"] = gauge_config_signal_age_ms((SignalId)sig);
      o["flag"] = gauge_signal_is_flag(sig);   // an ECU on/off flag: 1 or 0
      o["nosrc"] = !gauge_config_signal_ever_seen((SignalId)sig);   // never had data on this system: hidden from the lists
      if (gauge_signal_is_custom(sig)) {        // a custom slot, set up on the hub's /custom page
        const CustomSlotInfo *in = custom_slot_info(sig - SIG_C1);
        o["custom"] = true;
        o["unused"] = in->name[0] == 0;         // not set up yet: hidden from the signal lists
        o["unit"] = in->unit; o["dec"] = in->decimals; o["min"] = in->min; o["max"] = in->max;
      }
    }
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  server.on("/gauges.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc(json_psram_allocator());
    gauge_config_pages_to_json(gauge_config_get_pages(), doc);
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  // POST body arrives in chunks - accumulate into a static buffer, parse
  // once the full body has been received (index + len == total). Buffer
  // is larger now (nested pages/cells structure) - up to 8 pages x 4
  // cells x ~250 bytes/cell is comfortably under 8KB.
  server.on("/gauges", HTTP_POST,
    [](AsyncWebServerRequest *request) {
      // Runs after the whole body has been received and handled below, so the
      // answer can say whether the settings were REALLY saved.
      request->send(s_displaySave.ok ? 200 : 500, "text/plain", s_displaySave.ok ? "OK" : s_displaySave.msg);
    },
    NULL,
    [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
      static char *buf = NULL;
      if (!buf) buf = allocPostBuf(CONFIG_POST_MAX);
      if (index == 0) {
        s_displaySave.ok = false;
        strlcpy(s_displaySave.msg, "The board did not finish receiving the settings", sizeof(s_displaySave.msg));
      }
      if (!buf) { strlcpy(s_displaySave.msg, "Out of memory on the board", sizeof(s_displaySave.msg)); return; }
      if (index + len < CONFIG_POST_MAX) memcpy(buf + index, data, len);
      if (index + len == total) {
        if (total < CONFIG_POST_MAX) buf[total] = '\0';
        applyConfigBody(buf, total);
      }
    }
  );

  server.on("/sd", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", SD_HTML);
  });

  server.on("/sd/list", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc(json_psram_allocator());
    JsonArray arr = doc.to<JsonArray>();
    if (sd_storage_is_mounted()) {
      DIR *dir = opendir(SD_MOUNT_POINT);
      if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
          if (entry->d_type != DT_REG) continue; // regular files only
          char fullpath[300];
          snprintf(fullpath, sizeof(fullpath), "%s/%s", SD_MOUNT_POINT, entry->d_name);
          struct stat st;
          long size = (stat(fullpath, &st) == 0) ? st.st_size : 0;
          JsonObject o = arr.add<JsonObject>();
          o["name"] = entry->d_name;
          o["size"] = size;
        }
        closedir(dir);
      }
    }
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  server.on("/sd/download", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (!request->hasParam("file") || !sd_storage_is_mounted()) {
      request->send(404, "text/plain", "File not found");
      return;
    }
    String filename = request->getParam("file")->value();
    if (!sd_file_name_ok(filename.c_str())) { request->send(400, "text/plain", "Not a file name on the SD card"); return; }
    char fullpath[300];
    snprintf(fullpath, sizeof(fullpath), "%s/%s", SD_MOUNT_POINT, filename.c_str());

    struct stat st;
    if (stat(fullpath, &st) != 0) {
      request->send(404, "text/plain", "File not found");
      return;
    }
    size_t fileSize = st.st_size;

    // Static path string kept alive for the lifetime of this one
    // response's streaming callback (simplest safe approach given the
    // lambda can't easily capture a local buffer safely across calls
    // otherwise, since ESPAsyncWebServer invokes this callback
    // repeatedly over multiple event-loop iterations).
    static char s_downloadPath[300];
    strlcpy(s_downloadPath, fullpath, sizeof(s_downloadPath));
    static FILE *s_downloadFile = NULL;

    AsyncWebServerResponse *response = request->beginResponse(
      "application/octet-stream", fileSize,
      [](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
        if (index == 0) {
          s_downloadFile = fopen(s_downloadPath, "rb");
        }
        if (!s_downloadFile) return 0;
        size_t bytesRead = fread(buffer, 1, maxLen, s_downloadFile);
        if (bytesRead == 0) {
          fclose(s_downloadFile);
          s_downloadFile = NULL;
        }
        return bytesRead;
      }
    );
    response->addHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
    request->send(response);
  });

  static bool s_uploadNameBad = false;   // the last upload's file name was refused (sd_file_name.h)
  server.on("/sd/upload", HTTP_POST,
    [](AsyncWebServerRequest *request) {
      if (s_uploadNameBad) request->send(400, "text/plain", "Not saved: use a plain file name (no folders, no quotes)");
      else request->send(200, "text/plain", "OK");
    },
    [](AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final) {
      static FILE *s_uploadFile = NULL;
      if (index == 0) {
        if (s_uploadFile) { fclose(s_uploadFile); s_uploadFile = NULL; }   // an earlier upload that broke off
        s_uploadNameBad = !sd_file_name_ok(filename.c_str());
        if (s_uploadNameBad) return;
        char fullpath[300];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", SD_MOUNT_POINT, filename.c_str());
        s_uploadFile = fopen(fullpath, "wb");
      }
      if (s_uploadFile) {
        fwrite(data, 1, len, s_uploadFile);
      }
      if (final && s_uploadFile) {
        fclose(s_uploadFile);
        s_uploadFile = NULL;
      }
    }
  );

  // ---- when logging starts (sd_logging.h) ----
  server.on("/log-trigger.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    SdLogTrigger t; sd_logging_get_trigger(&t);
    JsonDocument doc(json_psram_allocator());
    doc["mode"] = t.mode; doc["sig"] = t.sig; doc["above"] = t.above; doc["level"] = t.level; doc["stop_delay_s"] = t.stop_delay_s; doc["format"] = t.format == LOG_FORMAT_MLG ? "mlg" : "csv";
    JsonArray arr = doc["signals"].to<JsonArray>();
    for (int sig = 1; sig < SIG_COUNT; sig++) {
      if (gauge_signal_is_flag(sig)) continue;   // on/off flags have no level
      if (gauge_signal_is_custom(sig) && !custom_slot_info(sig - SIG_C1)->name[0]) continue;   // custom slot not set up
      if (sig == SIG_CLOCK) continue;   // not a reading to log or to start logging on
      JsonObject o = arr.add<JsonObject>(); o["id"] = sig; o["name"] = gauge_config_signal_name((SignalId)sig);
    }
    String out; serializeJson(doc, out);
    request->send(200, "application/json", out);
  });
  server.on("/log-trigger", HTTP_POST, [](AsyncWebServerRequest *request) {
    auto P = [&](const char *k) { return request->hasParam(k, true) ? request->getParam(k, true)->value() : String(""); };
    SdLogTrigger t; sd_logging_get_trigger(&t);
    t.mode = (uint8_t)P("mode").toInt();
    t.sig = (uint8_t)P("sig").toInt();
    t.above = P("above") != "0";
    t.level = P("level").length() ? P("level").toFloat() : NAN;
    long stop = P("stop").toInt();
    if (stop < 0 || stop > LOG_STOP_DELAY_MAX) { request->send(400, "text/plain", "Keep logging must be 0 to 600 seconds"); return; }
    t.stop_delay_s = (uint16_t)stop;
    String fmt = P("format");
    if (fmt.length()) {   // left out (an older page): keep the current format
      if (fmt != "mlg" && fmt != "csv") { request->send(400, "text/plain", "Format must be mlg or csv"); return; }
      t.format = fmt == "mlg" ? LOG_FORMAT_MLG : LOG_FORMAT_CSV;
    }
    if (t.mode != LOG_START_SIGNAL && !(t.level == t.level)) t.level = 90.0f;   // the level only matters for "a sensor"
    if (!sd_logging_set_trigger(&t)) { request->send(400, "text/plain", "Pick a sensor and type a level"); return; }
    request->send(200, "text/plain", "OK");
  });

  server.on("/log-channels", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", LOGCHANS_HTML);
  });

  server.on("/log-channels.json", HTTP_GET, [](AsyncWebServerRequest *request) {
    JsonDocument doc(json_psram_allocator());
    JsonArray arr = doc.to<JsonArray>();
    for (int sig = 1; sig < SIG_COUNT; sig++) { // skip SIG_NONE
      if (gauge_signal_is_custom(sig) && !custom_slot_info(sig - SIG_C1)->name[0]) continue;   // custom slot not set up
      if (sig == SIG_CLOCK) continue;   // not a reading to log or to start logging on
      JsonObject o = arr.add<JsonObject>();
      o["id"] = sig;
      o["name"] = gauge_config_signal_name((SignalId)sig);
      o["enabled"] = gauge_config_is_log_enabled((SignalId)sig);
    }
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  server.on("/log-channels", HTTP_POST,
    [](AsyncWebServerRequest *request) {
      request->send(200, "text/plain", "OK");
    },
    NULL,
    [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
      static const size_t logChanBufSize = 2048;
      static char *logChanBuf = NULL;
      if (!logChanBuf) logChanBuf = allocPostBuf(logChanBufSize);
      if (!logChanBuf) return; // out of memory - drop this save rather than crash
      if (index == 0) memset(logChanBuf, 0, logChanBufSize);
      if (index + len < logChanBufSize) {
        memcpy(logChanBuf + index, data, len);
      }
      if (index + len == total) {
        JsonDocument doc(json_psram_allocator());
        DeserializationError err = deserializeJson(doc, logChanBuf);
        if (!err) {
          JsonArray arr = doc.as<JsonArray>();
          for (JsonObject o : arr) {
            int id = o["id"] | 0;
            bool enabled = o["enabled"] | false;
            gauge_config_set_log_enabled((SignalId)id, enabled);
          }
          gauge_config_log_save();
        }
      }
    }
  );

  server.on("/update", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", OTA_HTML);
  });

  server.on("/fw.json", HTTP_GET, [](AsyncWebServerRequest *request) { request->send(200, "application/json", fw_update_json()); });
  server.on("/fw/check", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (!fw_online()) { request->send(409, "text/plain", "Not on the home network"); return; }
    fw_update_check_now(); request->send(200, "text/plain", "Checking...");
  });
  server.on("/fw/install", HTTP_GET, [](AsyncWebServerRequest *request) {   // the hub's Firmware page or this board's Update page
    if (!ota_password_ok(request->hasParam("pw") ? request->getParam("pw")->value().c_str() : "")) { request->send(403, "text/plain", OTA_WRONG_PASSWORD); return; }
    const char *why = ota_refusal();
    if (!why) why = fw_update_install(fw_online());
    if (why) { request->send(409, "text/plain", why); return; }
    request->send(200, "text/plain", "Installing");
  });
  server.on("/settings", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send_P(200, "text/html", SETTINGS_HTML);
  });

  // OTA: needs the update password (/update?pw=, OTA_PASSWORD in wifi_config.h) and is refused while the engine runs
  // or the car moves (ota_guard.h); restarts only after a good image
  static const char *s_otaRefused = nullptr;
  static int s_otaCode = 409;
  static bool s_otaStarted = false;
  server.on("/update", HTTP_POST,
    [](AsyncWebServerRequest *request) {
      if (s_otaRefused) { request->send(s_otaCode, "text/plain", s_otaRefused); return; }
      bool ok = s_otaStarted && !Update.hasError() && Update.isFinished();
      AsyncWebServerResponse *response = request->beginResponse(ok ? 200 : 500, "text/plain", ok ? "OK" : "Update failed");
      response->addHeader("Connection", "close");
      request->send(response);
      // Restart from the loop a moment later, never here: a delay in this handler holds up the web task, so "OK" never
      // went out and the scripts saw no answer (HTTP 000) although the update had worked.
      if (ok) s_rebootAtMs = millis() + 800;
    },
    [](AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final) {
      if (index == 0) {
        bool pwOk = ota_password_ok(request->hasParam("pw") ? request->getParam("pw")->value().c_str() : "");
        s_otaCode = pwOk ? 409 : 403;
        s_otaRefused = pwOk ? ota_refusal() : OTA_WRONG_PASSWORD;
        s_otaStarted = false;
        if (s_otaRefused) { RT_LOG("OTA %s\n", s_otaRefused); return; }
        RT_LOG("OTA update starting: %s\n", filename.c_str());
        // UPDATE_SIZE_UNKNOWN since AsyncWebServer doesn't give us the
        // total content-length at this callback point - Update.h
        // handles this fine, sizing itself from the actual data written.
        s_otaStarted = Update.begin(UPDATE_SIZE_UNKNOWN);
        if (!s_otaStarted) {
          Update.printError(Serial);
        }
      }
      if (!s_otaStarted) return;   // refused, or Update.begin failed: drop the rest of the file
      if (Update.write(data, len) != len) {
        Update.printError(Serial);
      }
      if (final) {
        if (Update.end(true)) {
          RT_LOG("OTA update complete: %u bytes\n", (unsigned)(index + len));
        } else {
          Update.printError(Serial);
        }
      }
    }
  );

  // Cross-origin access: the gauge editor on one screen copies cells and pages to another screen, and the hub's
  // Dashboard reads the center screen's logging status. All boards are on the car's own network.
  DefaultHeaders::Instance().addHeader("Access-Control-Allow-Origin", "*");
  DefaultHeaders::Instance().addHeader("Access-Control-Allow-Headers", "Content-Type, X-MSP");
  DefaultHeaders::Instance().addHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  server.onNotFound([](AsyncWebServerRequest *request) {   // a browser's pre-flight check before a cross-origin POST
    if (request->method() == HTTP_OPTIONS) request->send(200); else request->send(404, "text/plain", "Not found");
  });
  server.addHandler(&ws);
  server.begin();
  Serial.println("Web server started.");   // last line of web_monitor_init(): if this never prints, something above hung or crashed first
}

void web_monitor_loop(void) {
  unsigned long now = millis();
  fw_update_loop(fw_online());   // update check on the home network only

  // USB serial commands (115200, end with Enter):
  //   ip <ip> <gateway> <mask> [dns]   static IP, saved, reboots     dhcp           back to DHCP, reboots
  //   role main | role remote          ESP-NOW role, saved, reboots  info           role, IP, build
  static char line[80]; static uint8_t n = 0;
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') {
      line[n] = 0; n = 0;
      char a[20] = "", b[20] = "", c[20] = "", d[20] = "", cmd[8] = "";
      int k = sscanf(line, "%7s %19s %19s %19s %19s", cmd, a, b, c, d);
      if (k <= 0) continue;
      if (!strcmp(cmd, "factory") && !strcmp(a, "reset")) { Serial.println("Factory reset..."); web_monitor_factory_reset(); }
      if (!strcmp(cmd, "dhcp")) { netSave("", "", "", ""); Serial.println("OK: DHCP, rebooting"); delay(100); ESP.restart(); }
      else if (!strcmp(cmd, "ip")) {
        IPAddress i, g, m, x;
        if (k < 4 || !parseIp(a, i) || !parseIp(b, g) || !parseIp(c, m) || (k == 5 && !parseIp(d, x))) Serial.println("usage: ip 192.168.1.231 192.168.1.1 255.255.255.0 [dns]");
        else if (((uint32_t)i & (uint32_t)m) != ((uint32_t)g & (uint32_t)m) || i == g) Serial.println("ERROR: ip and gateway must be in the same subnet and not equal; nothing saved");
        else { netSave(a, b, c, k == 5 ? d : ""); Serial.printf("OK: static IP %s, rebooting\n", a); delay(100); ESP.restart(); }
      }
      else if (!strcmp(cmd, "role")) {
        if (!strcmp(a, "main") || !strcmp(a, "remote")) { espnow_link_set_remote(!strcmp(a, "remote")); Serial.printf("OK: role %s, rebooting\n", a); delay(100); ESP.restart(); }
        else Serial.println("usage: role main | role remote");
      }
      else if (!strcmp(cmd, "name")) {
        const char *nm = line + 4; while (*nm == ' ') nm++;
        espnow_link_set_name(nm); Serial.printf("OK: name \"%s\"\n", nm);
      }
      else if (!strcmp(cmd, "perf")) {
        bool on = !strcmp(a, "on"); lcd_perf_overlay(on);
        Serial.printf("OK: perf overlay %s | %lu fps, drawing %lu%%, odd areas %lu\n", on ? "on" : "off", (unsigned long)lcd_perf_fps(), (unsigned long)lcd_perf_busy_pct(), (unsigned long)lcd_odd_areas());
      }
      else if (!strcmp(cmd, "logsig")) {
        if (!strcmp(a, "off")) { gauge_app_debug_signal(0); Serial.println("OK: logsig off"); }
        else {
          int found = 0;
          for (int s = 1; s < SIG_COUNT; s++) if (!strcasecmp(gauge_config_signal_name((SignalId)s), a)) { found = s; break; }
          if (!found) Serial.println("usage: logsig <signal name, as shown on the web dashboard> | logsig off");
          else { gauge_app_debug_signal(found); Serial.printf("OK: logging %s (%d) every tick it updates\n", a, found); }
        }
      }
      else if (!strcmp(cmd, "diameter")) {
        int d = atoi(a);
        if (d < GAUGE_DIAMETER_MIN || d > GAUGE_DIAMETER_MAX) Serial.println("usage: diameter 466 (300 to 560)");
        else { Preferences dp; dp.begin("disp", false); dp.putInt("diam", d); dp.end(); Serial.printf("OK: diameter %d, rebooting\n", d); delay(100); ESP.restart(); }
      }
      else if (!strcmp(cmd, "sweep") || !strcmp(cmd, "demo")) {
        bool on = !strcmp(a, "on");
        Preferences dp; dp.begin("disp", false); dp.putBool(cmd, on);
        bool sw = dp.getBool("sweep", true), de = dp.getBool("demo", true); dp.end();
        gauge_app_set_options(sw, de);
        Serial.printf("OK: startup sweep %s, demo %s\n", sw ? "on" : "off", de ? "on" : "off");
      }
      else if (!strcmp(cmd, "info")) {
        IPAddress i, g, m, x; bool st = netLoad(i, g, m, x);
        char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm);
        Serial.printf("%s | build %d | role %s | IP %s (%s) | MAC %s\n", nm, FW_BUILD_NUMBER, espnow_link_is_remote() ? "remote" : "main",
                      WiFi.localIP().toString().c_str(), st ? "static" : "DHCP", WiFi.macAddress().c_str());
      }
      else Serial.println("commands: info | ip <ip> <gw> <mask> [dns] | dhcp | role main|remote | name <text> | perf on|off | diameter <px> | sweep on|off | demo on|off | logsig <name>|off");
    } else if (n < sizeof(line) - 1) line[n++] = ch;
  }

  if (s_factoryAtMs && (long)(millis() - s_factoryAtMs) >= 0) web_monitor_factory_reset();
  { static uint32_t last = 0; static uint8_t k = 0;   // first-boot setup: how to reach the setup page, on the screen
    if (s_setupMode && millis() - last > 4000) {
      last = millis(); char t[48];
      if (k++ % 2 == 0) snprintf(t, sizeof t, "Setup: join %s", s_setupSsid); else snprintf(t, sizeof t, "Pass %s, 192.168.4.1", SETUP_PASS);
      gauge_app_popup_ms(t, 3800);
    } }
  { static uint32_t last = 0; if (millis() - last > 30000) { last = millis(); gauge_config_seen_save(); } }   // signals that have a source
  if (s_rebootAtMs != 0 && (long)(now - s_rebootAtMs) >= 0) {
    Serial.println("Rebooting (requested from the web page)");
    delay(50);
    ESP.restart();
  }

  // Heap readout every 10s - lets us see whether free internal RAM
  // (and the largest single free block) is getting dangerously low
  // while the web pages are misbehaving.
  static unsigned long s_lastHeapLog = 0;
  if (now - s_lastHeapLog >= 10000) {
    s_lastHeapLog = now;
    RT_LOG("Build %d | Heap: internal free=%u largest=%u lowest-ever=%u | PSRAM free=%u\n",
      FW_BUILD_NUMBER,
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  }

  // Recompute Hz for each tracked CAN ID once per second.
  if (now - s_lastHzCalc >= 1000) {
    s_lastHzCalc = now;
    recomputeCanHz();
  }

  if (now - s_lastBroadcast < BROADCAST_INTERVAL_MS) return;
  s_lastBroadcast = now;

  ws.cleanupClients();
  if (ws.count() == 0) return; // no connected clients - skip building/sending JSON

  // Generic broadcast - every signal's current value, keyed by its
  // SignalId number. Replaces the old fixed set of named fields
  // (clt/map/afr/etc), since the web dashboard's cells can now be
  // configured to show ANY signal in ANY arrangement, independent of
  // the physical display's own configuration.
  // Message shape: {"v":{"<signal id>":value,...},"fps":<CAN frames/s>,"ids":<distinct CAN IDs>}
  // "v" only holds signals that currently have live data; the page shows
  // "--" for the rest. fps/ids let the page say WHY there is no data
  // (no CAN traffic at all vs traffic that isn't being decoded). The
  // message goes out every 500ms even when "v" is empty, so it doubles as
  // the page's heartbeat.
  JsonDocument doc(json_psram_allocator());
  JsonObject values = doc["v"].to<JsonObject>();
  for (int sig = 1; sig < SIG_COUNT; sig++) { // skip SIG_NONE (0)
    // No live data (never seen, or the bus went quiet): omit it, and the
    // page shows "--" instead of 0.0 or a frozen last reading.
    if (!gauge_config_signal_has_data((SignalId)sig)) continue;
    char key[4];
    snprintf(key, sizeof(key), "%d", sig);
    values[key] = gauge_config_signal_value((SignalId)sig);
  }
  uint32_t canFps; int canIds;
  canTableTotals(&canFps, &canIds);
  doc["fps"] = canFps;
  doc["ids"] = canIds;
  doc["sim"] = sim_is_active(); // the page shows a SIMULATED bar whenever this is true
  String json;
  serializeJson(doc, json);
  ws.textAll(json);
}
