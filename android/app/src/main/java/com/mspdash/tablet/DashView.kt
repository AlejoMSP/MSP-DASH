// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.view.GestureDetector
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import com.mspdash.core.Signals
import kotlin.math.ceil

/**
 * The main page: shift light bar across the top, big RPM in the middle with speed and gear beside it, and 8 tiles
 * below (picked in Settings). Drawn on one canvas; everything scales with the view.
 */
class DashView(ctx: Context, private val hub: HubClient, private val prefs: Prefs) : View(ctx) {
    var snap: HubClient.Snapshot? = null
    var warnings: Set<Int> = emptySet()
    var flashOn = false
    private var tiles = prefs.tiles
    private var speedSig = prefs.speedSig
    private var gearSig = prefs.gearSig
    /** Hold a box to change what it shows: 0..7 = the tiles, SLOT_SPEED, SLOT_GEAR. */
    var onHold: ((Int) -> Unit)? = null
    private val tileRects = Array(Prefs.TILE_COUNT) { RectF() }
    private val speedRect = RectF(); private val gearRect = RectF()
    private val gestures = GestureDetector(ctx, object : GestureDetector.SimpleOnGestureListener() {
        override fun onDown(e: MotionEvent) = true
        override fun onLongPress(e: MotionEvent) {
            val slot = when {
                speedRect.contains(e.x, e.y) -> SLOT_SPEED
                gearRect.contains(e.x, e.y) -> SLOT_GEAR
                else -> tileRects.indexOfFirst { it.contains(e.x, e.y) }
            }
            if (slot >= 0) { performHapticFeedback(HapticFeedbackConstants.LONG_PRESS); onHold?.invoke(slot) }
        }
    })
    override fun onTouchEvent(e: MotionEvent): Boolean = gestures.onTouchEvent(e)
    private val r = RectF()
    private val pFill = Look.fill(Look.PANEL)
    private val pText = Look.text(Look.TEXT, 20f)
    private val pNum = Look.text(Look.TEXT, 20f, Look.NUM, Paint.Align.CENTER)
    private val pDim = Look.text(Look.DIM, 20f)

    fun reloadTiles() { tiles = prefs.tiles; speedSig = prefs.speedSig; gearSig = prefs.gearSig; invalidate() }

    override fun onDraw(c: Canvas) {
        val s = snap ?: return
        val w = width.toFloat(); val h = height.toFloat()
        val pad = w * 0.008f; val rad = w * 0.008f
        c.drawColor(Look.BG)
        val v = s.values

        // shift bar
        val barH = h * 0.15f
        drawShiftBar(c, pad, pad, w - pad, barH, v[Signals.RPM])

        // middle row: speed | RPM | gear
        val midTop = barH + pad * 2; val midH = h * 0.30f
        val sideW = w * 0.22f
        speedRect.set(pad, midTop, pad + sideW, midTop + midH)
        val speed = if (speedSig == Signals.VSS) v[Signals.VSS].takeUnless { it.isNaN() } ?: v[Signals.GPS_SPD] else v[speedSig]
        bigBox(c, speedRect, if (speedSig == Signals.VSS) "SPEED" else hub.displayName(speedSig).uppercase(),
            Signals.format(speedSig, speed), hub.displayUnit(speedSig), speedSig in warnings, rad)
        gearRect.set(w - pad - sideW, midTop, w - pad, midTop + midH)
        bigBox(c, gearRect, if (gearSig == Signals.GEAR) "GEAR" else hub.displayName(gearSig).uppercase(),
            Signals.format(gearSig, v[gearSig]), hub.displayUnit(gearSig), gearSig in warnings, rad)
        // RPM, no box
        val rpmTxt = Signals.format(Signals.RPM, v[Signals.RPM])
        pNum.color = if (Signals.RPM in warnings || hub.shift.flash(v[Signals.RPM])) Look.RED else Look.TEXT
        Look.fit(pNum, "8888", w - 2 * sideW - pad * 8, midH * 0.78f)
        c.drawText(rpmTxt, w / 2, midTop + midH * 0.72f, pNum)
        pDim.textAlign = Paint.Align.CENTER; pDim.textSize = midH * 0.12f
        c.drawText("RPM", w / 2, midTop + midH * 0.95f, pDim); pDim.textAlign = Paint.Align.LEFT

        // 8 tiles, 2 rows of 4
        val gridTop = midTop + midH + pad * 2
        val gridH = h - gridTop - pad
        val tw = (w - pad * 5) / 4; val th = (gridH - pad) / 2
        for (i in 0 until Prefs.TILE_COUNT) {
            val col = i % 4; val row = i / 4
            val x = pad + col * (tw + pad); val y = gridTop + row * (th + pad)
            tileRects[i].set(x, y, x + tw, y + th)
            tile(c, tileRects[i], tiles[i], v[tiles[i]], rad)
        }
    }

    private fun drawShiftBar(c: Canvas, l: Float, t: Float, rr: Float, b: Float, rpm: Float) {
        val sp = hub.shift
        val max = (ceil((sp.over + 500) / 1000.0) * 1000).toFloat()
        r.set(l, t, rr, b); Look.panel(c, r, false, false, (b - t) * 0.08f)
        val segs = 48
        val innerL = l + (rr - l) * 0.015f; val innerR = rr - (rr - l) * 0.015f
        val segTop = t + (b - t) * 0.14f; val segBot = t + (b - t) * 0.62f
        val segW = (innerR - innerL) / segs
        val flash = sp.flash(rpm) && flashOn
        for (i in 0 until segs) {
            val segRpm = (i + 1) * max / segs
            val lit = !rpm.isNaN() && rpm >= segRpm - max / segs / 2
            val col = when {
                segRpm >= sp.shift -> Look.RED
                segRpm >= sp.start -> Look.AMBER
                else -> Look.ACCENT
            }
            pFill.color = if (flash) Look.RED else if (lit) col else Look.TRACK
            c.drawRect(innerL + i * segW + segW * 0.12f, segTop, innerL + (i + 1) * segW - segW * 0.12f, segBot, pFill)
        }
        pDim.textSize = (b - t) * 0.22f; pDim.textAlign = Paint.Align.CENTER
        val step = 1000f
        var k = 0f
        while (k <= max) {
            val x = innerL + (innerR - innerL) * k / max
            c.drawText((k / 1000).toInt().toString(), x, b - (b - t) * 0.1f, pDim)
            k += step
        }
        pDim.textAlign = Paint.Align.LEFT
    }

    private fun bigBox(c: Canvas, box: RectF, label: String, value: String, unit: String, warn: Boolean, rad: Float) {
        Look.panel(c, box, warn, flashOn, rad)
        val bw = box.width(); val bh = box.height()
        pText.color = Look.DIM; pText.textSize = bh * 0.12f; pText.textAlign = Paint.Align.LEFT
        c.drawText(label, box.left + bw * 0.07f, box.top + bh * 0.18f, pText)
        if (unit.isNotEmpty()) { pText.textAlign = Paint.Align.RIGHT; c.drawText(unit, box.right - bw * 0.07f, box.top + bh * 0.18f, pText) }
        pNum.color = if (warn) Look.RED else Look.TEXT
        Look.fit(pNum, if (value.length < 3) "888" else value, bw * 0.85f, bh * 0.6f)
        c.drawText(value, box.centerX(), box.top + bh * 0.78f, pNum)
    }

    private fun tile(c: Canvas, box: RectF, sig: Int, v: Float, rad: Float) {
        val warn = sig in warnings
        Look.panel(c, box, warn, flashOn, rad)
        val d = Signals.ALL[sig]
        val bw = box.width(); val bh = box.height()
        pText.textSize = bh * 0.13f; pText.color = Look.DIM; pText.textAlign = Paint.Align.LEFT
        c.drawText(hub.displayName(sig).uppercase(), box.left + bw * 0.06f, box.top + bh * 0.2f, pText)
        pText.textAlign = Paint.Align.RIGHT
        c.drawText(hub.displayUnit(sig), box.right - bw * 0.06f, box.top + bh * 0.2f, pText)
        pNum.color = if (warn) Look.RED else Look.TEXT
        Look.fit(pNum, "-88.88", bw * 0.8f, bh * 0.46f)
        c.drawText(Signals.format(sig, v), box.centerX(), box.top + bh * 0.66f, pNum)
        // bar
        val bl = box.left + bw * 0.06f; val br = box.right - bw * 0.06f
        val bt = box.top + bh * 0.76f; val bb = bt + bh * 0.06f
        pFill.color = Look.TRACK; c.drawRoundRect(bl, bt, br, bb, bh, bh, pFill)
        if (!v.isNaN() && !d.flag) {
            val f = ((v - d.lo) / (d.hi - d.lo)).coerceIn(0f, 1f)
            pFill.color = if (warn) Look.RED else Look.ACCENT
            c.drawRoundRect(bl, bt, bl + (br - bl) * f, bb, bh, bh, pFill)
        }
        pText.textSize = bh * 0.1f; pText.color = Look.DIM
        pText.textAlign = Paint.Align.LEFT; c.drawText(fmtRange(d.lo), bl, box.bottom - bh * 0.05f, pText)
        pText.textAlign = Paint.Align.RIGHT; c.drawText(fmtRange(d.hi), br, box.bottom - bh * 0.05f, pText)
    }

    private fun fmtRange(x: Float) = if (x == x.toInt().toFloat()) x.toInt().toString() else "%.1f".format(x)

    init { setBackgroundColor(Color.BLACK) }

    companion object { const val SLOT_SPEED = 100; const val SLOT_GEAR = 101 }
}
