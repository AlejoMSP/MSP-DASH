// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// clusteradd.js - Live > Cluster > Add cluster: pick a bezel picture (PNG or JPG), the app finds its openings and
// makes the cluster on this PC. See-through openings (alpha) are found by themselves; a picture without them gets
// its openings cut with the magic wand (click inside one). Each found opening is a gauge (round screen), a readout
// (square number) or a lamp; click one to change it, or to skip it. Screw holes are skipped. Share (toolbar) puts
// the cluster in Documents\MSP-DASH clusters as the repo keeps it.
"use strict";

const CA_W = 1600;                       // clusters are kept about 1600 px wide (clusters/README.md)
const CA_KINDS = ["gauge", "readout", "lamp", "skip"];
const CA_COL = { gauge: "#f59e0b", readout: "#a78bfa", lamp: "#38bdf8", skip: "#ef4444" };

// ---- finding the openings: see-through areas that do not touch the picture's edge ----
// px: RGBA bytes, w x h. Returns [{x0,y0,x1,y1,area}], biggest first.
function caFindOpenings(px, w, h) {
  const clear = new Uint8Array(w * h);
  for (let i = 0; i < w * h; i++) clear[i] = px[i * 4 + 3] < 20 ? 1 : 0;
  const seen = new Uint8Array(w * h), out = [], stack = new Int32Array(w * h);
  for (let s = 0; s < w * h; s++) {
    if (!clear[s] || seen[s]) continue;
    let n = 0, top = 0, edge = false, x0 = w, y0 = h, x1 = 0, y1 = 0;
    stack[top++] = s; seen[s] = 1;
    while (top) {
      const p = stack[--top], x = p % w, y = (p - x) / w; n++;
      if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
      if (x === 0 || y === 0 || x === w - 1 || y === h - 1) edge = true;
      if (x > 0 && clear[p - 1] && !seen[p - 1]) { seen[p - 1] = 1; stack[top++] = p - 1; }
      if (x < w - 1 && clear[p + 1] && !seen[p + 1]) { seen[p + 1] = 1; stack[top++] = p + 1; }
      if (y > 0 && clear[p - w] && !seen[p - w]) { seen[p - w] = 1; stack[top++] = p - w; }
      if (y < h - 1 && clear[p + w] && !seen[p + w]) { seen[p + w] = 1; stack[top++] = p + w; }
    }
    if (!edge) out.push({ x0, y0, x1, y1, area: n });
  }
  return out.sort((a, b) => b.area - a.area);
}

// What each opening most likely holds. Round ones (they fill about 79% of their box) and big rounded squares take a
// screen; smaller squares a readout; small ones a lamp; tiny ones (screw and mounting holes) nothing.
function caClassify(op, w) {
  const big = op.length ? Math.max(...op.map(o => Math.max(o.x1 - o.x0, o.y1 - o.y0))) : 1;
  return op.map(o => {
    const bw = o.x1 - o.x0 + 1, bh = o.y1 - o.y0 + 1, m = Math.max(bw, bh), fill = o.area / (bw * bh);
    const round = fill < 0.83 && Math.abs(bw - bh) < 0.2 * m;
    let kind;
    if (m < 0.025 * w) kind = "skip";
    else if (m < 0.06 * w) kind = "lamp";
    else if (round || m >= 0.6 * big) kind = "gauge";
    else kind = "readout";
    return Object.assign({}, o, { kind, round });
  });
}

// The holes for cluster.json, numbered left to right
function caHoles(found) {
  return found.filter(o => o.kind !== "skip").sort((a, b) => (a.x0 + a.x1) - (b.x0 + b.x1)).map((o, i) => {
    const x = Math.round((o.x0 + o.x1) / 2), y = Math.round((o.y0 + o.y1) / 2), bw = o.x1 - o.x0 + 1, bh = o.y1 - o.y0 + 1;
    const h = (o.kind === "gauge" || (o.kind === "lamp" && o.round))
      ? { shape: "round", x, y, r: Math.round(Math.max(bw, bh) / 2) }   // a round screen fills an odd opening: the bezel hides the rest
      : { shape: "square", x, y, w: bw, h: bh };
    return Object.assign(h, { kind: o.kind, id: "h" + (i + 1) });
  });
}

// ---- magic wand: the area of about the same colour around a click becomes see-through ----
function caWand(px, w, h, sx, sy, tol) {
  const s = sy * w + sx, r0 = px[s * 4], g0 = px[s * 4 + 1], b0 = px[s * 4 + 2];
  if (px[s * 4 + 3] < 20) return 0;
  const t2 = tol * tol * 3, seen = new Uint8Array(w * h), stack = new Int32Array(w * h);
  const like = p => { const dr = px[p * 4] - r0, dg = px[p * 4 + 1] - g0, db = px[p * 4 + 2] - b0; return px[p * 4 + 3] >= 20 && dr * dr + dg * dg + db * db <= t2; };
  let top = 0, n = 0; stack[top++] = s; seen[s] = 1;
  while (top) {
    const p = stack[--top], x = p % w; px[p * 4 + 3] = 0; n++;
    for (const q of [x > 0 ? p - 1 : -1, x < w - 1 ? p + 1 : -1, p >= w ? p - w : -1, p < w * (h - 1) ? p + w : -1])
      if (q >= 0 && !seen[q]) { seen[q] = 1; if (like(q)) stack[top++] = q; }
  }
  return n;
}

function caSlug(name) {
  let id = String(name).toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-+|-+$/g, "").slice(0, 48) || "my-cluster";
  const taken = new Set(CLLIST.remote.map(c => c.id).concat(CLLIST.local.map(c => c.id)));
  let k = id, n = 2; while (taken.has(k)) k = id + "-" + n++;
  return k;
}

// ---- the Add cluster window ----
function clusterAdd() {
  const box = document.createElement("div"); box.className = "modal"; box.style.zIndex = 105;
  box.innerHTML = `<div class="box hp ca"><h2>Add cluster</h2><div class="hpbody">
    <div class="hptop"><label>Picture (PNG or JPG) <input type="file" accept="image/png,image/jpeg" data-k="file"></label>
      <label>Name <input data-k="name" maxlength="48" placeholder="Datsun 510 1970-1973"></label></div>
    <div class="row"><span class="seg"><button data-mode="pick" class="on">Click a hole: change it</button><button data-mode="wand">Magic wand: click inside an opening</button></span>
      <label class="chk">Wand tolerance <input type="range" data-k="tol" min="4" max="80" value="28"></label>
      <button data-k="undo" disabled>Undo wand</button></div>
    <p class="note" data-k="msg">Pick a bezel picture. Openings that are see-through are found by themselves.</p>
    <div class="cawrap"><canvas data-k="cv"></canvas></div>
    <p class="sub"><b style="color:${CA_COL.gauge}">gauge</b> = a round screen, <b style="color:${CA_COL.readout}">readout</b> = a number, <b style="color:${CA_COL.lamp}">lamp</b> = a warning lamp, <b style="color:${CA_COL.skip}">skip</b> = nothing. Fix places and sizes later with Edit holes.</p>
    </div><div class="row end"><span class="grow"></span><button data-k="cancel">Cancel</button><button data-k="save" class="primary" disabled>Add cluster</button></div></div>`;
  document.body.appendChild(box);
  const q = k => box.querySelector(`[data-k="${k}"]`), cv = q("cv"), ctx = cv.getContext("2d");
  const S = { w: 0, h: 0, img: null, found: [], mode: "pick", undo: [] };   // img: ImageData of the picture at CA_W wide

  function analyse() {
    const op = caFindOpenings(S.img.data, S.w, S.h);
    const prev = S.found; S.found = caClassify(op, S.w);
    for (const o of S.found) {   // keep a kind you set on an opening that is still there
      const p = prev.find(a => a.set && Math.abs(a.x0 - o.x0) < 4 && Math.abs(a.y0 - o.y0) < 4 && Math.abs(a.x1 - o.x1) < 4);
      if (p) { o.kind = p.kind; o.set = true; }
    }
    const n = k => S.found.filter(o => o.kind === k).length;
    q("msg").textContent = S.found.length
      ? `Found ${n("gauge")} gauge, ${n("readout")} readout and ${n("lamp")} lamp holes` + (n("skip") ? `, and skipped ${n("skip")} small ones.` : ".")
      : "No see-through openings in this picture. Pick Magic wand and click inside each opening (and the background, to clear it).";
    q("save").disabled = !S.found.some(o => o.kind !== "skip");
    draw();
  }
  function draw() {
    if (!S.img) return;
    cv.width = S.w; cv.height = S.h;
    const t = 24; for (let y = 0; y < S.h; y += t) for (let x = 0; x < S.w; x += t) { ctx.fillStyle = ((x + y) / t) % 2 ? "#3a3f4a" : "#2a2e37"; ctx.fillRect(x, y, t, t); }
    const tmp = document.createElement("canvas"); tmp.width = S.w; tmp.height = S.h; tmp.getContext("2d").putImageData(S.img, 0, 0);
    ctx.drawImage(tmp, 0, 0);
    ctx.lineWidth = 4; ctx.font = "bold 28px sans-serif"; ctx.textAlign = "center";
    for (const o of S.found) {
      const c = CA_COL[o.kind], cx = (o.x0 + o.x1) / 2, cy = (o.y0 + o.y1) / 2, bw = o.x1 - o.x0, bh = o.y1 - o.y0;
      ctx.strokeStyle = c; ctx.setLineDash(o.kind === "skip" ? [8, 8] : []);
      if (o.kind === "gauge") { ctx.beginPath(); ctx.arc(cx, cy, Math.max(bw, bh) / 2, 0, 2 * Math.PI); ctx.stroke(); }
      else ctx.strokeRect(o.x0, o.y0, bw, bh);
      if (Math.max(bw, bh) > 40) { ctx.fillStyle = c; ctx.fillText(o.kind, cx, cy + 10); }
    }
    ctx.setLineDash([]);
  }
  function load(file) {
    const url = URL.createObjectURL(file), im = new Image();
    im.onload = () => {
      S.w = CA_W; S.h = Math.round(im.height * CA_W / im.width);
      const c = document.createElement("canvas"); c.width = S.w; c.height = S.h;
      const g = c.getContext("2d"); g.imageSmoothingQuality = "high"; g.drawImage(im, 0, 0, S.w, S.h);
      S.img = g.getImageData(0, 0, S.w, S.h); S.found = []; S.undo = []; q("undo").disabled = true;
      URL.revokeObjectURL(url);
      if (!q("name").value) q("name").value = file.name.replace(/\.[a-z]+$/i, "").replace(/[_]+/g, " ").trim();
      analyse();
    };
    im.onerror = () => toast("That picture could not be read.", true);
    im.src = url;
  }
  box.addEventListener("change", e => { if (e.target === q("file") && e.target.files[0]) load(e.target.files[0]); });
  box.addEventListener("click", async e => {
    const t = e.target, k = t.dataset && t.dataset.k;
    if (t.dataset && t.dataset.mode) { S.mode = t.dataset.mode; box.querySelectorAll("[data-mode]").forEach(b => b.classList.toggle("on", b === t)); cv.style.cursor = S.mode === "wand" ? "crosshair" : "pointer"; return; }
    if (k === "cancel") { box.remove(); return; }
    if (k === "undo" && S.undo.length) { S.img.data.set(S.undo.pop()); q("undo").disabled = !S.undo.length; analyse(); return; }
    if (t === cv && S.img) {
      const r = cv.getBoundingClientRect(), x = Math.floor((e.clientX - r.left) * S.w / r.width), y = Math.floor((e.clientY - r.top) * S.h / r.height);
      if (S.mode === "wand") {
        const before = S.img.data.slice();
        if (caWand(S.img.data, S.w, S.h, x, y, Number(q("tol").value))) { S.undo.push(before); if (S.undo.length > 10) S.undo.shift(); q("undo").disabled = false; }
        analyse(); return;
      }
      const o = S.found.filter(o => x >= o.x0 && x <= o.x1 && y >= o.y0 && y <= o.y1).sort((a, b) => a.area - b.area)[0];
      if (o) { o.kind = CA_KINDS[(CA_KINDS.indexOf(o.kind) + 1) % CA_KINDS.length]; o.set = true; q("save").disabled = !S.found.some(o => o.kind !== "skip"); draw(); }
      return;
    }
    if (k === "save") {
      const name = q("name").value.trim(); if (!name) { toast("Give the cluster a name.", true); return; }
      const id = caSlug(name), holes = caHoles(S.found);
      const c = document.createElement("canvas"); c.width = S.w; c.height = S.h; c.getContext("2d").putImageData(S.img, 0, 0);
      t.disabled = true;
      try {
        await call("cladd", { id, png: c.toDataURL("image/png"), json: JSON.stringify({ name, width: S.w, height: S.h, holes }, null, 1) });
        box.remove();
        $("clPick").value = id; await clLoadList(false); $("clPick").value = id; await clOpen(id);
        toast(`${name} added with ${holes.length} holes. Right-click a round hole to set it up.`);
      } catch (x) { toast(x.message, true); t.disabled = false; }
    }
  });
}

$("clAdd").addEventListener("click", clusterAdd);
$("clShare").addEventListener("click", async () => {
  if (!CL) return;
  try { const p = await call("clshare", { id: CL.id }); toast("Saved in " + p + ". Send that folder in, or put it in the repo's clusters folder, to share it."); }
  catch (x) { toast(x.message, true); }
});
