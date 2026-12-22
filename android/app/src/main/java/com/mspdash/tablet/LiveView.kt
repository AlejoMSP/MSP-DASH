// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.View
import com.mspdash.core.Signals
import kotlin.math.ceil
import kotlin.math.sqrt

/**
 * Every signal the hub has data for, each with its value and the last 60 s as a trend line. On/off flags (fans,
 * fuel pump, CEL...) go in a row of chips at the bottom. The grid sizes itself to what is there.
 */
class LiveView(ctx: Context, private val hub: HubClient) : View(ctx) {
    var snap: HubClient.Snapshot? = null
    var warnings: Set<Int> = emptySet()
    var flashOn = false
    var smooth = true   // straight lines between real changes instead of steps (Settings; display only)
    private val r = RectF()
    private val path = Path()
    private val pText = Look.text(Look.DIM, 20f)
    private val pNum = Look.text(Look.TEXT, 20f, Look.NUM)
    private val pLine = Look.stroke(Look.ACCENT, 3f)
    private val pFill = Look.fill(Look.PANEL)

    override fun onDraw(c: Canvas) {
        val s = snap ?: return
        c.drawColor(Look.BG)
        val w = width.toFloat(); val h = height.toFloat(); val pad = w * 0.007f; val rad = w * 0.007f
        val nums = ArrayList<Int>(); val flags = ArrayList<Int>()
        for (i in 1 until Signals.COUNT) if (!s.values[i].isNaN()) (if (Signals.ALL[i].flag) flags else nums).add(i)
        if (nums.isEmpty() && flags.isEmpty()) {
            pText.textSize = h * 0.05f; pText.textAlign = Paint.Align.CENTER
            c.drawText("No data from the hub yet", w / 2, h / 2, pText); pText.textAlign = Paint.Align.LEFT
            return
        }
        val chipH = if (flags.isEmpty()) 0f else h * 0.08f
        val gridH = h - chipH - pad * (if (flags.isEmpty()) 1 else 2)
        val cols = maxOf(3, ceil(sqrt(nums.size * 1.8)).toInt()).coerceAtMost(6)
        val rows = maxOf(1, ceil(nums.size / cols.toDouble()).toInt())
        val cw = (w - pad * (cols + 1)) / cols; val ch = (gridH - pad * rows) / rows
        val trendCopy = FloatArray(HubClient.TREND_SAMPLES)
        for ((k, sig) in nums.withIndex()) {
            val x = pad + (k % cols) * (cw + pad); val y = pad + (k / cols) * (ch + pad)
            r.set(x, y, x + cw, y + ch)
            val warn = sig in warnings
            Look.panel(c, r, warn, flashOn, rad)
            pText.textSize = minOf(ch * 0.12f, cw * 0.08f); pText.color = Look.DIM
            c.drawText(hub.displayName(sig).uppercase(), x + cw * 0.05f, y + ch * 0.17f, pText)
            pText.textAlign = Paint.Align.RIGHT; c.drawText(hub.displayUnit(sig), x + cw * 0.95f, y + ch * 0.17f, pText); pText.textAlign = Paint.Align.LEFT
            pNum.color = if (warn) Look.RED else Look.TEXT
            Look.fit(pNum, "-888.8", cw * 0.55f, ch * 0.38f)
            c.drawText(Signals.format(sig, s.values[sig]), x + cw * 0.05f, y + ch * 0.52f, pNum)
            // trend
            var n: Int
            synchronized(hub.trendLock) { val t = hub.trends[sig]; n = t.count; for (i in 0 until n) trendCopy[i] = t[i] }
            drawTrend(c, trendCopy, n, x + cw * 0.05f, y + ch * 0.6f, x + cw * 0.95f, y + ch * 0.93f, warn)
        }
        // flag chips
        if (flags.isNotEmpty()) {
            val cy = h - pad - chipH
            val chipW = (w - pad * (flags.size + 1)) / flags.size.coerceAtLeast(6)
            for ((k, sig) in flags.withIndex()) {
                val x = pad + k * (chipW + pad)
                r.set(x, cy, x + chipW, cy + chipH)
                val on = s.values[sig] >= 0.5f
                pFill.color = if (on) (if (sig == Signals.index("CEL") || sig == Signals.index("REVLIM")) Look.RED else Look.ACCENT) else Look.PANEL
                c.drawRoundRect(r, rad, rad, pFill)
                pText.color = if (on) Look.BG else Look.DIM; pText.textAlign = Paint.Align.CENTER
                Look.fit(pText, hub.displayName(sig), chipW * 0.9f, chipH * 0.4f)
                c.drawText(hub.displayName(sig), r.centerX(), r.centerY() + pText.textSize * 0.35f, pText)
                pText.textAlign = Paint.Align.LEFT
            }
        }
    }

    private fun drawTrend(c: Canvas, v: FloatArray, n: Int, l: Float, t: Float, rr: Float, b: Float, warn: Boolean) {
        if (n < 2) return
        var lo = Float.NaN; var hi = Float.NaN
        for (i in 0 until n) { val x = v[i]; if (x.isNaN()) continue; if (lo.isNaN() || x < lo) lo = x; if (hi.isNaN() || x > hi) hi = x }
        if (lo.isNaN()) return
        if (hi - lo < 1e-3f) { hi += 0.5f; lo -= 0.5f }
        path.reset()
        val total = HubClient.TREND_SAMPLES
        val step = maxOf(1, n / ((rr - l) / 2).toInt().coerceAtLeast(1))   // about one point per 2 px
        var started = false
        var i = 0
        var last = Float.NaN
        while (i < n) {
            val x = v[i]
            // smooth: only the samples where the value changed (and the newest one), joined by straight lines, so a
            // value the ECU sends less often than 20 a second ramps instead of stepping
            val keep = !smooth || i == 0 || i >= n - step || x != last
            if (!x.isNaN()) {
                if (keep) {
                    val px = rr - (rr - l) * (n - 1 - i) / (total - 1)
                    val py = b - (b - t) * (x - lo) / (hi - lo)
                    if (started) path.lineTo(px, py) else { path.moveTo(px, py); started = true }
                }
            } else started = false
            last = x
            i += if (smooth) 1 else step
        }
        pLine.color = if (warn) Look.RED else Look.ACCENT
        pLine.strokeWidth = (b - t) * 0.04f
        c.drawPath(path, pLine)
    }
}
