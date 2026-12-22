// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface

/** MSP-DASH tablet colours and paints (dark, high contrast for sunlight; green accent, red warnings). */
object Look {
    val BG = Color.rgb(10, 14, 18)
    val PANEL = Color.rgb(20, 26, 33)
    val EDGE = Color.rgb(38, 48, 58)
    val TEXT = Color.rgb(236, 240, 244)
    val DIM = Color.rgb(130, 142, 154)
    val ACCENT = Color.rgb(61, 220, 151)
    val AMBER = Color.rgb(255, 176, 32)
    val RED = Color.rgb(255, 77, 77)
    val TRACK = Color.rgb(32, 40, 48)

    val NUM: Typeface = Typeface.create("sans-serif-condensed", Typeface.BOLD)
    val LABEL: Typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)

    fun fill(c: Int) = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = c; style = Paint.Style.FILL }
    fun stroke(c: Int, w: Float) = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = c; style = Paint.Style.STROKE; strokeWidth = w }
    fun text(c: Int, size: Float, tf: Typeface = LABEL, align: Paint.Align = Paint.Align.LEFT) =
        Paint(Paint.ANTI_ALIAS_FLAG).apply { color = c; textSize = size; typeface = tf; textAlign = align }

    /** Largest text size (up to max) that fits text in width w. */
    fun fit(p: Paint, text: String, w: Float, max: Float): Float {
        p.textSize = max
        val m = p.measureText(text)
        if (m > w && m > 0) p.textSize = max * w / m
        return p.textSize
    }

    fun panel(c: android.graphics.Canvas, r: RectF, warn: Boolean, flashOn: Boolean, radius: Float) {
        c.drawRoundRect(r, radius, radius, fill(if (warn && flashOn) Color.rgb(90, 20, 20) else PANEL))
        c.drawRoundRect(r, radius, radius, stroke(if (warn) RED else EDGE, if (warn) radius / 3 else 2f))
    }
}
