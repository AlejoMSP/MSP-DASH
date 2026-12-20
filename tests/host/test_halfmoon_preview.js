// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// The gauge editor's preview sizes and places 2-Up half moons as the screen does (screens 276). The screen's numbers come
// from the REAL gauge_app.c on LVGL 8.4 (probe_halfmoon.c, built and run by run_all.sh); this runs the editor's own
// halfMoonGeom() on the same configs and compares.
//   node test_halfmoon_preview.js cases.json
const fs = require('fs');
const vm = require('vm');
const { pageScript } = require('./extract_page.js');
let pass = 0, fail = 0; const check = (c, m) => { if (c) pass++; else { fail++; console.log("  FAIL:", m); } };
const cases = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
const box = { document: { getElementById: () => ({ innerHTML: "", value: "" }) }, console, setTimeout, Date, JSON, Math, Number, String, parseInt, parseFloat, isNaN, Object, Array,
  fetch: async () => ({ json: async () => [] }) };
box.window = box;
const ctx = vm.createContext(box);
vm.runInContext(pageScript('GAUGES_HTML'), ctx);
const geom = vm.runInContext('halfMoonGeom', ctx);
const base = { enabled: true, min: 10, max: 20, decimals: 1 };
check(cases.length >= 20, "the probe made enough half moons: " + cases.length);
let grown = 0, topGrown = 0;
for (const k of cases) {
  const cells = k.cells.map(c => Object.assign({}, base, c));
  const g = geom(cells[k.cell], 1, k.cell, cells[1 - k.cell]);
  const what = `cell ${k.cell} caption ${cells[k.cell].caption_font_size} value ${cells[k.cell].show_value ? cells[k.cell].value_font_size : "off"} units '${cells[k.cell].units}' align ${cells[k.cell].v_align} dial ${cells[k.cell].start_deg}-${cells[k.cell].end_deg} partner ${cells[1 - k.cell].gauge_type}`;
  check(Math.abs(g.size - k.size) <= 4, `${what}: size ${g.size}, the screen ${k.size}`);
  check(Math.abs(g.cy - k.cy) <= 4, `${what}: dial centre y ${g.cy}, the screen ${k.cy}`);
  if (k.size > 205) grown++;
  if (k.size > 205 && cells[k.cell].v_align === 1) topGrown++;
}
check(topGrown >= 3, "Top-aligned half moons grow on the screen too (screens 277; before, they stayed at 205): " + topGrown);
check(grown >= 10, "most of these half moons grow past the old fixed size on the screen, so the comparison means something: " + grown);
// the old preview drew every 2-Up half moon at radius 106; the screen's is the meter's radius
{ const c = Object.assign({}, base, { gauge_type: 2, caption: "AFR", caption_font_size: 20, start_deg: 270, end_deg: 90 });
  const g = geom(c, 1, 0, Object.assign({}, base, { gauge_type: 1 }));
  check(g.R > 106 + 20, "a 2-Up half moon above a number is drawn bigger than the old fixed size: radius " + g.R); }
console.log(`\n${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
