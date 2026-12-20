// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Hub Firmware page (/firmware): the gauge board row (one per board, from /aircore.json) and its update going to
// /aircore/update with the board's address and the update password. Hub 98: no GitHub checks or installs on this page.
const vm = require('vm');
const { hubPage, hubScript } = require('./hub_page');
let pass = 0, fail = 0;
const check = (c, m) => { if (c) { pass++; console.log('  ok   ' + m); } else { fail++; console.log('  FAIL ' + m); } };
const els = {};
const el = id => els[id] || (els[id] = { id, innerHTML: '', textContent: '', value: '', checked: false, disabled: false, style: {}, files: [] });
const data = {
  '/state': { ip: '192.168.1.23', build: 79 },
  '/screens.json': [{ name: 'Left', ip: '192.168.1.78', build: 251, online: true }],
  '/aircore.json': { gauges: [{ mac: 'AA:BB:CC:00:00:10', g: 0, build: 13, age: 300 }, { mac: 'AA:BB:CC:00:00:10', g: 1, build: 13, age: 200 }] },
};
const sent = [];
class XHR { constructor() { this.upload = {}; } open(m, u) { this.url = u; } send(b) { sent.push(this.url); } }
class FormData { append() {} }
const fetched = [];
const ctx = vm.createContext({ document: { getElementById: el }, fetch: async u => { fetched.push(u); return { ok: true, json: async () => data[u], text: async () => 'Installing' }; }, setTimeout: f => f(), setInterval() {},
  alert(m) { ctx._alert = m; }, confirm: () => true, XMLHttpRequest: XHR, FormData, encodeURIComponent, Date, Object, Math, console });
const settle = () => new Promise(r => setImmediate(r));
(async () => {
  console.log('Hub Firmware page');
  check(/Update the gauge board/.test(hubPage('FIRMWARE_HTML')), 'a gauge board update card');
  vm.runInContext(hubScript('FIRMWARE_HTML'), ctx); await settle(); await settle();
  const rows = el('b').innerHTML;
  check((rows.match(/Gauge board/g) || []).length === 1, 'one row for the board (both gauges report the same address)');
  check(/AA:BB:CC:00:00:10/.test(rows) && /<td>13<\/td>/.test(rows) && /online/.test(rows), 'its address, build 13, online');
  el('gbin').files = [{ name: 'aircore.ino.bin' }]; el('otapw').value = 'pw 1';
  vm.runInContext('updGauges()', ctx); await settle();
  check(sent.length === 1 && sent[0] === '/aircore/update?mac=AA%3ABB%3ACC%3A00%3A00%3A10&pw=pw%201', 'sent to /aircore/update with the address and password');
  data['/aircore.json'].gauges.forEach(g => g.age = 9000); sent.length = 0; ctx._alert = '';
  vm.runInContext('load()', ctx); await settle(); await settle();
  check(/not heard/.test(el('b').innerHTML), 'a quiet board shows "not heard"');
  vm.runInContext('updGauges()', ctx); await settle();
  check(sent.length === 0 && /No gauge board heard/.test(ctx._alert), 'no update when no board is heard');
  // hub 98: no GitHub on the hub. No release line, no Install buttons, nothing asks /fw/check or /fw/install
  data['/aircore.json'].gauges.forEach(g => g.age = 300); fetched.length = 0;
  vm.runInContext('load()', ctx); await settle(); await settle();
  const page = hubPage('FIRMWARE_HTML');
  check(!/Install|relCheck|fw\/check|fw\/install|Latest/.test(page), 'no GitHub check or install on the hub page');
  check(/MSP-DASH app/.test(page), 'it points to the PC app for new releases');
  check(!fetched.some(u => /fw/.test(u)), 'loading the page asks the hub nothing about releases');
  console.log(`\n${pass} passed, ${fail} failed`); process.exit(fail ? 1 : 0);
})();
