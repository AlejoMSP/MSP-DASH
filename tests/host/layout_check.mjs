import os from 'os';
// Looks at every web page in a real browser the way a desktop and an iPhone would, and fails if the layout rules are broken.
//   cd tests/host && npm install --no-save puppeteer-core@24 ws@8
//   CHROME_PATH=/usr/bin/google-chrome node layout_check.mjs [screenshot-folder]
// Chrome: set CHROME_PATH (a normal Chrome, run in its new headless mode; GitHub Actions does this on every push), or
// install @sparticuz/chromium (it ships a headless Chromium inside the npm package).
// "Desktop" and "phone" are real browser settings (mouse vs touch-only), not just window sizes. One design for every
// device since build 217 (the iPhone frame is gone): no bezel anywhere, the shared header and menu on every page, no
// script errors; on a phone (portrait or sideways) nothing wider than the screen and form fields 16px or larger (so
// Safari does not zoom in when tapped).
import puppeteer from 'puppeteer-core';
import { createRequire } from 'module';
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';
const here = path.dirname(fileURLToPath(import.meta.url));
const require = createRequire(import.meta.url);
const { makeServer, WEB_PAGES, WS_VALUES } = require(path.join(here, 'mock_board.js'));
async function chromePath() {
  if (process.env.CHROME_PATH) return { exe: process.env.CHROME_PATH, args: [] };
  const mod = (await import('@sparticuz/chromium')).default;
  return { exe: await mod.executablePath(), args: mod.args };
}
const outDir = process.argv[2] || path.join(os.tmpdir(), 'layout_shots'); fs.mkdirSync(outDir, { recursive: true });
const PAGES = [['/', 'front'], ['/gauges', 'gauges'], ['/sd', 'sd'], ['/update', 'update'], ['/log-channels', 'logchans']];
const IPHONE_UA = 'Mozilla/5.0 (iPhone; CPU iPhone OS 17_5 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.5 Mobile/15E148 Safari/604.1';
const PROFILES = [
  { name: 'desktop', pointer: { type: 4, hover: 2 }, viewport: { width: 1280, height: 1000, deviceScaleFactor: 1 }, phone: false },
  { name: 'iphone', pointer: { type: 2, hover: 1 }, viewport: { width: 430, height: 932, deviceScaleFactor: 2, isMobile: true, hasTouch: true }, phone: true },
  { name: 'iphone-landscape', pointer: { type: 2, hover: 1 }, viewport: { width: 932, height: 430, deviceScaleFactor: 2, isMobile: true, hasTouch: true }, phone: true },
];
const { exe, args } = await chromePath();
const server = makeServer(); await new Promise(r => server.listen(0, r)); const base = 'http://localhost:' + server.address().port;
const problems = []; let checked = 0;
for (const prof of PROFILES) {
  const browser = await puppeteer.launch({ executablePath: exe, headless: process.env.CHROME_PATH ? true : 'shell',   // a regular Chrome has no old 'shell' mode
   
    args: [...args, `--blink-settings=primaryPointerType=${prof.pointer.type},availablePointerTypes=${prof.pointer.type},primaryHoverType=${prof.pointer.hover},availableHoverTypes=${prof.pointer.hover}`] });
  for (const [route, label] of PAGES) {
    const page = await browser.newPage(); await page.setViewport(prof.viewport);
    if (prof.phone) await page.setUserAgent(IPHONE_UA);
    const errors = []; page.on('pageerror', e => errors.push(String(e)));
    await page.goto(base + route, { waitUntil: 'networkidle2', timeout: 20000 }); await new Promise(r => setTimeout(r, 600));
    const m = await page.evaluate(() => {
      const bezel = !!document.querySelector('.phone-outer, .phone-screen');
      const vw = document.documentElement.clientWidth; const wide = [];
      // everything on the page except the side menu, which slides in from off the screen's edge
      document.querySelectorAll('body *').forEach(e => { if (e.closest('.nav')) return; const r = e.getBoundingClientRect(); if (r.width > 0 && (r.right > vw + 1 || r.left < -1)) wide.push(e.tagName.toLowerCase() + (e.id ? '#' + e.id : '')); });
      const smallInputs = [...document.querySelectorAll('input:not([type=checkbox]):not([type=color]):not([type=file]):not([type=range]),select,textarea')].filter(e => parseFloat(getComputedStyle(e).fontSize) < 16 && e.getBoundingClientRect().width > 0).length;
      // the "apply to all" box on the editors: its row of colour pickers holds 3, the same width, side by side (the box's
      // other rows, needle settings and caption size, are ordinary fields)
      const groups = [...document.querySelectorAll('.bulk-colors')].filter(g => g.getBoundingClientRect().width > 0 && g.querySelector('input[type=color]'))
        .map(g => [...g.querySelectorAll('input[type=color]')].map(e => e.getBoundingClientRect()));
      const spread = (rs, k) => rs.length ? Math.max(...rs.map(r => r[k])) - Math.min(...rs.map(r => r[k])) : 0;
      const box = document.querySelector('.bulk'), apply = document.querySelector('.bulk-apply');
      const bulkInfo = groups.length ? { counts: groups.map(g => g.length), widthSpread: Math.max(...groups.map(g => spread(g, 'width'))), topSpread: Math.max(...groups.map(g => spread(g, 'top'))),
        applyFill: apply.getBoundingClientRect().width / (box.getBoundingClientRect().width - 28) } : null;
      const lf = (document.body.innerText.match(/Could not (load|reach)[^\n]*/) || [])[0] || '';
      return { bulkInfo, bezel, loadFail: lf,
               scrollW: document.documentElement.scrollWidth, vw, wide: [...new Set(wide)].slice(0, 4), nav: !!document.querySelector('.nav') && !!document.querySelector('.navbtn'), smallInputs };
    });
    // The front page (one design since build 217): a list of every page's readings and lamps, filled by the live
    // WebSocket data. Its content is checked in test_front_page.js; here: it really renders, with live numbers, in a browser.
    m.front = null;
    if (route === '/') {
      await page.waitForFunction(() => Object.keys(signalValues).length > 0, { timeout: 8000 });   // wait for the first live message
      await new Promise(r => setTimeout(r, 300));
      m.front = await page.evaluate(() => ({ pages: document.querySelectorAll('#cellgrid .spage').length, rows: document.querySelectorAll('#cellgrid .srow').length,
        live: [...document.querySelectorAll('#cellgrid .srow .vv')].filter(v => /\d/.test(v.textContent)).length }));
    }
    m.lampCards = await page.evaluate(() => document.querySelectorAll('.lamp-card').length);
    m.chips = await page.evaluate(() => document.querySelectorAll('.lamp-card .chip').length);
    await page.screenshot({ path: `${outDir}/${prof.name}_${label}.png`, fullPage: prof.phone });
    checked++;
    const bad = (why) => problems.push(`${prof.name} ${label}: ${why}`);
    if (m.bezel) bad('the iPhone frame is back (the site dropped it at build 217)');
    if (prof.phone && m.smallInputs) bad(`${m.smallInputs} form field(s) under 16px: Safari would zoom in when tapped`);
    if (prof.phone && m.scrollW > m.vw + 1) bad(`page scrolls sideways (${m.scrollW}px wide on a ${m.vw}px screen)`);
    if (prof.phone && m.wide.length) bad(`sticks out past the screen edge: ${m.wide.join(', ')}`);
    if (m.bulkInfo) {   // the "apply colours to all" box on the two editors
      if (m.bulkInfo.counts.some(n => n !== 3)) bad('each row of the colour box should have 3 pickers, found ' + m.bulkInfo.counts.join(', '));
      if (m.bulkInfo.widthSpread > 1) bad(`colour pickers are different widths (${m.bulkInfo.widthSpread.toFixed(0)}px apart)`);
      if (m.bulkInfo.topSpread > 1) bad(`colour pickers are not on one row (${m.bulkInfo.topSpread.toFixed(0)}px apart vertically)`);
      if (m.bulkInfo.applyFill < 0.95) bad('the Apply to All button does not span the box');
    }
    if (m.front) {

      if (!m.front.pages) bad('front page lists no pages');   // the screen's own display pages (/gauges.json)
      if (!m.front.rows) bad('front page shows no readings');
      if (!m.front.live) bad('front page shows no live numbers (the WebSocket data did not arrive or is not drawn)');
    }
    const mockLamps = WEB_PAGES[WEB_PAGES.length - 1].indicators;
    if (route === '/gauges' && m.lampCards !== mockLamps.length) bad(`the editor should show ${mockLamps.length} lamp cards, shows ${m.lampCards}`);
    if (route === '/gauges' && m.chips !== 2 * mockLamps.length) bad(`each lamp card should have an ON and an OFF preview chip (${2 * mockLamps.length} expected, ${m.chips} found)`);
    if (!m.nav) bad('missing the shared header / menu');
    if (errors.length) bad('script error: ' + errors.join('; '));
    if (m.loadFail) bad('the page says it could not load something: ' + m.loadFail);   // a mock route missing, or the page asking the wrong one
  }
  await browser.close();
}
server.close();
console.log(`${checked} page views checked (${PAGES.length} pages x ${PROFILES.length} devices); screenshots in ${outDir}`);
if (problems.length) { console.log(`${problems.length} PROBLEM(S):`); problems.forEach(p => console.log('  - ' + p)); process.exit(1); }
console.log('all layout rules hold'); process.exit(0);
