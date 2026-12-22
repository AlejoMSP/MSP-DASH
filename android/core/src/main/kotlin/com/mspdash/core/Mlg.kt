// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

import java.io.DataInputStream
import java.io.InputStream
import java.io.OutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * MegaLogViewer binary log (.mlg, "MLVLG" version 2), the same layout as the center screen writes
 * (esp32s3-amoled-bsp-base/mlg_log.h). Big endian. Columns: Time (u32 ms, scale 0.001 = seconds), the channels as f32,
 * Marker (u16).
 */
object Mlg {
    const val HEADER = 24
    const val FIELD = 89
    const val U16 = 2; const val U32 = 4; const val F32 = 7

    class Field(val type: Int, val name: String, val unit: String, val scale: Float, val digits: Int)

    class Writer(private val out: OutputStream, private val channels: IntArray, names: (Int) -> String, unixTime: Long) {
        private val rowLen = 4 + channels.size * 4 + 2
        private val row = ByteBuffer.allocate(4 + rowLen + 1).order(ByteOrder.BIG_ENDIAN)
        private var counter = 0
        private val t0 = System.nanoTime()
        var rows = 0; private set

        init {
            val fields = ArrayList<Field>()
            fields += Field(U32, "Time", "s", 0.001f, 3)
            for (c in channels) { val d = Signals.ALL[c]; fields += Field(F32, names(c), d.unit.replace("°", "deg"), 1f, d.decimals) }
            fields += Field(U16, "Marker", "", 1f, 0)
            val h = ByteBuffer.allocate(HEADER + FIELD * fields.size).order(ByteOrder.BIG_ENDIAN)
            h.put("MLVLG".toByteArray()).put(0).putShort(2).putInt(unixTime.toInt()).putInt(0)
            h.putInt(HEADER + FIELD * fields.size).putShort(rowLen.toShort()).putShort(fields.size.toShort())
            for (f in fields) {
                val start = h.position()
                h.put(f.type.toByte()); putText(h, f.name, 34); putText(h, f.unit, 10); h.put(0)
                h.putFloat(f.scale).putFloat(0f).put(f.digits.toByte()); putText(h, "MSP-DASH tablet", 34)
                check(h.position() - start == FIELD)
            }
            out.write(h.array())
        }

        private fun putText(b: ByteBuffer, s: String, n: Int) {
            val bytes = s.toByteArray(Charsets.US_ASCII).copyOf(n - 1)
            b.put(bytes); b.put(0)
        }

        /** One row. msSinceStart: the Time column. Missing values are written as NaN. */
        fun write(values: FloatArray, msSinceStart: Long, marker: Int = 0) {
            row.clear()
            val ts = ((System.nanoTime() - t0) / 10_000).toInt()   // 10 us ticks, wraps
            row.put(0).put(counter.toByte()).putShort(ts.toShort())
            val vStart = row.position()
            row.putInt(msSinceStart.toInt())
            for (c in channels) row.putFloat(values.getOrElse(c) { Float.NaN })
            row.putShort(marker.toShort())
            var sum = 0
            for (i in vStart until row.position()) sum += row.get(i).toInt() and 0xFF
            row.put(sum.toByte())
            out.write(row.array(), 0, row.position())
            counter = (counter + 1) and 0xFF; rows++
        }
    }

    /** A whole log read back: column names, units and the rows (Time in seconds first). */
    class Log(val fields: List<Field>, val rows: List<FloatArray>) {
        fun column(i: Int) = FloatArray(rows.size) { rows[it][i] }
    }

    fun read(input: InputStream): Log {
        val d = DataInputStream(input.buffered())
        val head = ByteArray(HEADER); d.readFully(head)
        val h = ByteBuffer.wrap(head).order(ByteOrder.BIG_ENDIAN)
        require(String(head, 0, 5, Charsets.US_ASCII) == "MLVLG") { "not an .mlg file" }
        val dataStart = h.getInt(16); val rowLen = h.getShort(20).toInt() and 0xFFFF; val n = h.getShort(22).toInt() and 0xFFFF
        val fields = ArrayList<Field>()
        val fb = ByteArray(FIELD)
        for (i in 0 until n) {
            d.readFully(fb); val b = ByteBuffer.wrap(fb).order(ByteOrder.BIG_ENDIAN)
            fields += Field(fb[0].toInt(), text(fb, 1, 34), text(fb, 35, 10), b.getFloat(46), fb[54].toInt())
        }
        d.skipBytes(dataStart - HEADER - FIELD * n)
        val rows = ArrayList<FloatArray>()
        val rec = ByteArray(4 + rowLen + 1)
        while (true) {
            val first = d.read(); if (first < 0) break
            rec[0] = first.toByte()
            try { d.readFully(rec, 1, rec.size - 1) } catch (e: java.io.EOFException) { break }
            if (first != 0) break   // only data blocks are written
            val b = ByteBuffer.wrap(rec, 4, rowLen).order(ByteOrder.BIG_ENDIAN)
            rows += FloatArray(n) { i ->
                val f = fields[i]
                val raw = when (f.type) { U16 -> (b.short.toInt() and 0xFFFF).toFloat(); U32 -> (b.int.toLong() and 0xFFFFFFFFL).toFloat(); F32 -> b.float; else -> 0f }
                raw * f.scale
            }
        }
        return Log(fields, rows)
    }

    /** Rows in a log file, from its header and size, without reading it all (-1 = not an .mlg). */
    fun rowCount(f: java.io.File): Int = try {
        val head = ByteArray(HEADER)
        java.io.FileInputStream(f).use { if (it.read(head) != HEADER) return -1 }
        val h = ByteBuffer.wrap(head).order(ByteOrder.BIG_ENDIAN)
        if (String(head, 0, 5, Charsets.US_ASCII) != "MLVLG") -1
        else ((f.length() - h.getInt(16)) / ((h.getShort(20).toInt() and 0xFFFF) + 5)).toInt()
    } catch (e: Exception) { -1 }

    private fun text(b: ByteArray, off: Int, n: Int): String {
        var end = off; while (end < off + n && b[end] != 0.toByte()) end++
        return String(b, off, end - off, Charsets.US_ASCII)
    }
}
