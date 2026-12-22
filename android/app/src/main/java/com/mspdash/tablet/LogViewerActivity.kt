// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.app.Activity
import android.app.AlertDialog
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.os.Bundle
import android.view.Gravity
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import android.view.WindowManager
import android.widget.LinearLayout
import android.widget.TextView
import com.mspdash.core.Mlg
import java.io.File
import java.io.FileInputStream

/**
 * A log on the tablet: up to 4 channels as stacked graphs over time. Tap or drag to move the cursor (values at the
 * cursor in each graph's title), pinch to zoom in time, FIT to see the whole log, CHANNELS to pick what is shown.
 */
class LogViewerActivity : Activity() {
    private var log: Mlg.Log? = null
    private lateinit var graph: GraphView
    private lateinit var title: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val f = File(intent.getStringExtra("path") ?: run { finish(); return })
        graph = GraphView(this)
        title = TextView(this).apply { setTextColor(Look.TEXT); textSize = 18f; setPadding(24, 0, 24, 0); gravity = Gravity.CENTER_VERTICAL; text = "Loading ${f.name}..." }
        val bar = LinearLayout(this).apply { setBackgroundColor(Look.PANEL) }
        bar.addView(title, LinearLayout.LayoutParams(0, -1, 3f))
        bar.addView(button("CHANNELS") { pickChannels() }, LinearLayout.LayoutParams(0, -1, 1f))
        val prefs = Prefs(this)
        graph.smooth = prefs.smooth
        val smoothBtn = button(if (graph.smooth) "SMOOTH ON" else "SMOOTH OFF") {}
        smoothBtn.setOnClickListener {
            graph.smooth = !graph.smooth; prefs.smooth = graph.smooth
            smoothBtn.text = if (graph.smooth) "SMOOTH ON" else "SMOOTH OFF"; graph.invalidate()
        }
        bar.addView(smoothBtn, LinearLayout.LayoutParams(0, -1, 1f))
        bar.addView(button("FIT") { graph.fit() }, LinearLayout.LayoutParams(0, -1, 1f))
        bar.addView(button("CLOSE") { finish() }, LinearLayout.LayoutParams(0, -1, 1f))
        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(Look.BG) }
        root.addView(bar, LinearLayout.LayoutParams(-1, (resources.displayMetrics.density * 52).toInt()))
        root.addView(graph, LinearLayout.LayoutParams(-1, 0, 1f))
        setContentView(root)
        Thread {
            val l = try { FileInputStream(f).use { Mlg.read(it) } } catch (e: Exception) { null }
            runOnUiThread {
                if (l == null || l.rows.isEmpty()) { title.text = "${f.name}: empty or unreadable"; return@runOnUiThread }
                log = l
                val dur = l.rows.last()[0]
                title.text = "%s   %d rows   %.0f s".format(f.name, l.rows.size, dur)
                graph.setLog(l, defaultChannels(l))
            }
        }.start()
    }

    private fun defaultChannels(l: Mlg.Log): IntArray {
        val want = listOf("RPM", "MAP/Boost", "AFR", "Coolant Temp")
        val picked = want.mapNotNull { n -> l.fields.indexOfFirst { it.name == n }.takeIf { it > 0 && hasData(l, it) } }.toMutableList()
        for (i in 1 until l.fields.size - 1) if (picked.size < 4 && i !in picked && hasData(l, i)) picked += i
        return picked.toIntArray()
    }
    private fun hasData(l: Mlg.Log, c: Int) = l.rows.any { !it[c].isNaN() }

    private fun pickChannels() {
        val l = log ?: return
        val idx = (1 until l.fields.size - 1).filter { hasData(l, it) }
        val names = idx.map { l.fields[it].name }.toTypedArray()
        val checked = BooleanArray(idx.size) { idx[it] in graph.channels }
        AlertDialog.Builder(this).setTitle("Up to 4 channels")
            .setMultiChoiceItems(names, checked) { _, which, on -> checked[which] = on }
            .setPositiveButton("Show") { _, _ -> graph.setLog(l, idx.filterIndexed { k, _ -> checked[k] }.take(4).toIntArray()) }
            .setNegativeButton("Cancel", null).show()
    }

    private fun button(t: String, onClick: () -> Unit) = TextView(this).apply {
        text = t; setTextColor(Look.TEXT); textSize = 17f; typeface = Typeface.DEFAULT_BOLD; gravity = Gravity.CENTER; setOnClickListener { onClick() }
    }
}

class GraphView(ctx: android.content.Context) : View(ctx) {
    var channels = IntArray(0); private set
    /** Zoomed in, draw straight lines between the readings where the value changed instead of steps (display only). */
    var smooth = true
    private var log: Mlg.Log? = null
    private var time = FloatArray(0)
    private var t0 = 0f; private var t1 = 1f
    private var cursor = Float.NaN
    private val colors = intArrayOf(Look.ACCENT, Look.AMBER, android.graphics.Color.rgb(90, 170, 255), android.graphics.Color.rgb(230, 120, 255))
    private val pLine = Look.stroke(Look.ACCENT, 3f)
    private val path = android.graphics.Path()
    private val pText = Look.text(Look.TEXT, 28f)
    private val pGrid = Look.stroke(Look.EDGE, 1.5f)
    private val pCursor = Look.stroke(Look.TEXT, 2f)
    private val scale = ScaleGestureDetector(ctx, object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(d: ScaleGestureDetector): Boolean {
            val total = time.lastOrNull() ?: return true
            val span = (t1 - t0) / d.scaleFactor
            val focus = t0 + (t1 - t0) * d.focusX / width
            val newSpan = span.coerceIn(1f, maxOf(1f, total))
            t0 = (focus - newSpan * d.focusX / width).coerceIn(0f, maxOf(0f, total - newSpan)); t1 = t0 + newSpan
            invalidate(); return true
        }
    })

    fun setLog(l: Mlg.Log, ch: IntArray) {
        log = l; channels = ch; time = l.column(0)
        if (t1 <= t0 || t1 == 1f) fit() else invalidate()
    }
    fun fit() { t0 = 0f; t1 = maxOf(1f, time.lastOrNull() ?: 1f); cursor = Float.NaN; invalidate() }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        scale.onTouchEvent(e)
        if (!scale.isInProgress && e.pointerCount == 1 && (e.action == MotionEvent.ACTION_DOWN || e.action == MotionEvent.ACTION_MOVE)) {
            cursor = t0 + (t1 - t0) * e.x / width; invalidate()
        }
        return true
    }

    override fun onDraw(c: Canvas) {
        c.drawColor(Look.BG)
        val l = log ?: return
        if (channels.isEmpty()) return
        val w = width.toFloat(); val h = height.toFloat()
        val bandH = h / channels.size
        val i0 = firstAtOrAfter(t0); val i1 = firstAtOrAfter(t1).coerceAtMost(time.size - 1)
        val ci = if (cursor.isNaN()) -1 else firstAtOrAfter(cursor).coerceAtMost(time.size - 1)
        for ((k, ch) in channels.withIndex()) {
            val top = k * bandH; val bot = top + bandH
            c.drawLine(0f, bot, w, bot, pGrid)
            var lo = Float.NaN; var hi = Float.NaN
            for (i in i0..i1) { val v = l.rows[i][ch]; if (v.isNaN()) continue; if (lo.isNaN() || v < lo) lo = v; if (hi.isNaN() || v > hi) hi = v }
            val f = l.fields[ch]
            val curTxt = if (ci >= 0) "  %.${f.digits.coerceIn(0, 3)}f".format(l.rows[ci][ch]) else ""
            pText.color = colors[k % colors.size]; pText.textSize = minOf(bandH * 0.16f, 30f)
            c.drawText("${f.name} ${f.unit}$curTxt", 16f, top + pText.textSize * 1.2f, pText)
            if (lo.isNaN()) continue
            if (hi - lo < 1e-3f) { hi += 0.5f; lo -= 0.5f }
            pText.color = Look.DIM; pText.textSize = minOf(bandH * 0.12f, 22f); pText.textAlign = Paint.Align.RIGHT
            c.drawText("%.1f".format(hi), w - 12, top + pText.textSize * 1.3f, pText)
            c.drawText("%.1f".format(lo), w - 12, bot - 8, pText); pText.textAlign = Paint.Align.LEFT
            pLine.color = colors[k % colors.size]; pLine.strokeWidth = 2.5f
            val pt = top + bandH * 0.18f; val pb = bot - bandH * 0.06f
            if (smooth && i1 - i0 < w * 2) { drawSmooth(c, l, ch, i0, i1, lo, hi, pt, pb, w); continue }
            // zoomed out: one min/max pair per pixel column
            var px = -1; var cmin = 0f; var cmax = 0f; var lastY = Float.NaN
            for (i in i0..i1) {
                val v = l.rows[i][ch]; if (v.isNaN()) continue
                val x = ((time[i] - t0) / (t1 - t0) * w).toInt()
                if (x != px) {
                    if (px >= 0) { drawCol(c, px, cmin, cmax, lo, hi, pt, pb, lastY); lastY = pb - (pb - pt) * (cmax - lo) / (hi - lo) }
                    px = x; cmin = v; cmax = v
                } else { if (v < cmin) cmin = v; if (v > cmax) cmax = v }
            }
            if (px >= 0) drawCol(c, px, cmin, cmax, lo, hi, pt, pb, lastY)
        }
        if (!cursor.isNaN()) { val x = (cursor - t0) / (t1 - t0) * w; c.drawLine(x, 0f, x, h, pCursor) }
        pText.color = Look.DIM; pText.textSize = 22f
        c.drawText("%.1f s".format(t0), 12f, h - 8, pText)
        pText.textAlign = Paint.Align.RIGHT; c.drawText("%.1f s".format(t1), w - 12, h - 8, pText); pText.textAlign = Paint.Align.LEFT
        if (!cursor.isNaN()) { pText.textAlign = Paint.Align.CENTER; c.drawText("%.2f s".format(cursor), w / 2, h - 8, pText); pText.textAlign = Paint.Align.LEFT }
    }

    private fun drawSmooth(c: Canvas, l: Mlg.Log, ch: Int, i0: Int, i1: Int, lo: Float, hi: Float, t: Float, b: Float, w: Float) {
        path.reset()
        var started = false; var prev = Float.NaN
        val from = maxOf(0, i0 - 1); val to = minOf(time.size - 1, i1 + 1)
        for (i in from..to) {
            val v = l.rows[i][ch]
            if (v.isNaN()) { started = false; prev = v; continue }
            if (i == from || i == to || v != prev || !started) {
                val x = (time[i] - t0) / (t1 - t0) * w; val y = b - (b - t) * (v - lo) / (hi - lo)
                if (started) path.lineTo(x, y) else { path.moveTo(x, y); started = true }
            }
            prev = v
        }
        c.drawPath(path, pLine)
    }

    private fun drawCol(c: Canvas, x: Int, mn: Float, mx: Float, lo: Float, hi: Float, t: Float, b: Float, lastY: Float) {
        val y1 = b - (b - t) * (mn - lo) / (hi - lo); val y2 = b - (b - t) * (mx - lo) / (hi - lo)
        if (!lastY.isNaN()) c.drawLine(x - 1f, lastY, x.toFloat(), y2, pLine)
        c.drawLine(x.toFloat(), y1, x.toFloat(), y2 - 0.5f, pLine)
    }

    private fun firstAtOrAfter(t: Float): Int {
        var a = 0; var b = time.size
        while (a < b) { val m = (a + b) ushr 1; if (time[m] < t) a = m + 1 else b = m }
        return a.coerceAtMost(maxOf(0, time.size - 1))
    }
}
