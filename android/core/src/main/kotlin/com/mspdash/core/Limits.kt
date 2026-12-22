// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

/** A warning range for one signal. NaN = no warning on that side. */
data class Limit(val lo: Float, val hi: Float) {
    fun breached(v: Float): Boolean = !v.isNaN() && ((!lo.isNaN() && v < lo) || (!hi.isNaN() && v > hi))
}

/**
 * Which signals are past their warning level now. Oil pressure only warns with the engine running (RPM over 500),
 * so it does not alarm with the key on and the engine off.
 */
object Warnings {
    val OILP = Signals.index("OILP")
    fun active(values: FloatArray, limits: Array<Limit>): List<Int> {
        val running = (values.getOrNull(Signals.RPM) ?: Float.NaN).let { !it.isNaN() && it > 500f }
        val out = ArrayList<Int>()
        for (i in 1 until minOf(values.size, limits.size)) {
            if (i == OILP && !running) continue
            if (limits[i].breached(values[i])) out.add(i)
        }
        return out
    }
    fun defaults(): Array<Limit> = Array(Signals.COUNT) { Limit(Signals.ALL[it].warnLo, Signals.ALL[it].warnHi) }
}

/** The shift light (the hub's /shift.json: start, shift, over). Returns 0..1 fill and whether it should flash. */
data class ShiftPoints(val start: Int = 5500, val shift: Int = 7000, val over: Int = 7400) {
    fun fill(rpm: Float): Float = if (rpm.isNaN() || rpm <= start) 0f else ((rpm - start) / (shift - start)).coerceIn(0f, 1f)
    fun flash(rpm: Float): Boolean = !rpm.isNaN() && rpm >= shift
}

/**
 * Logging start and stop (like the center screen's "RPM" start condition). Automatic logging never logs simulated
 * data; a log started by hand (forced) does, for bench tests (tablet t3).
 */
class LogTrigger(var startRpm: Float = 300f, var stopAfterMs: Long = 10_000) {
    var logging = false; private set
    private var quietSince = -1L
    /** Feed every packet. Returns true while a log should be open. */
    fun update(rpm: Float, speed: Float, simulated: Boolean, nowMs: Long, forced: Boolean = false): Boolean {
        val running = (!rpm.isNaN() && rpm >= startRpm) || (!speed.isNaN() && speed >= 3f)
        val active = forced || (!simulated && running)
        if (active) { logging = true; quietSince = -1 }
        else if (logging) {
            if (quietSince < 0) quietSince = nowMs
            if (simulated || nowMs - quietSince >= stopAfterMs) { logging = false; quietSince = -1 }
        }
        return logging
    }
}

/** The columns of a new log: the chosen signals, or with none chosen, every signal that has data now (RPM always). */
fun channelsFor(chosen: Set<String>, values: FloatArray): IntArray {
    val list = (1 until Signals.COUNT).filter { i ->
        if (chosen.isEmpty()) !values[i].isNaN() || i == Signals.RPM else Signals.ALL[i].key in chosen
    }
    return (if (list.isEmpty()) listOf(Signals.RPM) else list).toIntArray()
}

/** The last [size] values of one signal, for trend lines. */
class Trend(val size: Int) {
    private val v = FloatArray(size) { Float.NaN }
    private var head = 0
    var count = 0; private set
    fun add(x: Float) { v[head] = x; head = (head + 1) % size; if (count < size) count++ }
    /** Oldest first, i in 0 until count. */
    operator fun get(i: Int): Float = v[(head - count + i + size * 2) % size]
    fun minMax(): Pair<Float, Float> {
        var lo = Float.NaN; var hi = Float.NaN
        for (i in 0 until count) { val x = get(i); if (x.isNaN()) continue; if (lo.isNaN() || x < lo) lo = x; if (hi.isNaN() || x > hi) hi = x }
        return lo to hi
    }
}
