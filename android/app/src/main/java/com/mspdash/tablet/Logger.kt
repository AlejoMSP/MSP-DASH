// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context
import com.mspdash.core.LogTrigger
import com.mspdash.core.channelsFor
import com.mspdash.core.Mlg
import com.mspdash.core.Signals
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Logs to the tablet as .mlg (MegaLogViewer), like the center screen. Starts by itself at the start RPM (or moving),
 * stops 10 s after the engine stops. Never logs simulated data. Files: Android/data/com.mspdash.tablet/files/logs
 * (seen over USB on a PC, and by adb).
 */
class Logger(ctx: Context, private val prefs: Prefs) {
    val dir: File = File(ctx.getExternalFilesDir(null) ?: ctx.filesDir, "logs").apply { mkdirs() }
    private val trigger = LogTrigger()
    private var out: BufferedOutputStream? = null
    private var writer: Mlg.Writer? = null
    private var startedAt = 0L
    private var lastFlush = 0L
    private var periodMs = 20L; private var lastRowAt = 0L
    @Volatile var isOpen = false; private set
    @Volatile var fileName = ""; private set
    @Volatile var forced = false   // the LOG button on the status bar (the tablet's own log; changes nothing on the hub)

    @Synchronized fun update(values: FloatArray, simulated: Boolean, nowMs: Long, hub: HubClient) {
        trigger.startRpm = prefs.logStartRpm.toFloat()
        val rpm = values[Signals.RPM]
        val speed = values[Signals.VSS].takeUnless { it.isNaN() } ?: values[Signals.GPS_SPD]
        val want = (prefs.autoLog || forced) && trigger.update(rpm, speed, simulated, nowMs, forced)
        val noData = values.all { it.isNaN() }
        if (want && out == null && !noData) open(hub, nowMs, values, simulated)   // never a log that starts empty
        if (!want && out != null) close()
        val w = writer ?: return
        if (noData) return   // no data this moment: skip the row (the Time column shows the gap)
        // The log rate: a row when its time has come (a quarter period early still counts: packets jitter). The file
        // holds only what the hub sent; the graphs smooth it, never the log.
        if (lastRowAt != 0L && nowMs - lastRowAt < periodMs - periodMs / 4) return
        lastRowAt = nowMs
        try {
            w.write(values, nowMs - startedAt)
            if (nowMs - lastFlush > 1000) { out?.flush(); lastFlush = nowMs }
        } catch (e: Exception) { close() }
    }

    private fun open(hub: HubClient, nowMs: Long, values: FloatArray, simulated: Boolean) {
        val name = SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(Date()) + (if (simulated) "_SIM" else "") + ".mlg"
        try {
            val f = File(dir, name)
            val o = BufferedOutputStream(FileOutputStream(f), 64 * 1024)
            val channels = channelsFor(prefs.logChannels, values)
            periodMs = 1000L / prefs.logRate; lastRowAt = 0L
            writer = Mlg.Writer(o, channels, { hub.displayName(it) }, System.currentTimeMillis() / 1000)
            out = o; startedAt = nowMs; lastFlush = nowMs; isOpen = true; fileName = name
        } catch (e: Exception) { out = null; writer = null }
    }

    @Synchronized fun close() {
        val rows = writer?.rows ?: -1
        try { out?.flush(); out?.close() } catch (_: Exception) {}
        if (rows == 0) File(dir, fileName).delete()   // a log with no rows is only a header: do not keep it
        out = null; writer = null; isOpen = false
    }

    /** Deletes a log, unless it is the one being written. Returns false if it was refused or failed. */
    @Synchronized fun delete(f: File): Boolean = if (isOpen && f.name == fileName) false else f.delete()

    fun files(): List<File> = (dir.listFiles { f -> f.name.endsWith(".mlg") } ?: emptyArray()).sortedByDescending { it.name }
}
