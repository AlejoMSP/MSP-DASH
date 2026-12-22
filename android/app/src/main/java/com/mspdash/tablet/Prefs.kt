// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context
import android.content.SharedPreferences
import com.mspdash.core.Limit
import com.mspdash.core.Signals
import com.mspdash.core.Warnings

/** The tablet's own settings (nothing here is sent to the hub: the app is read only). */
class Prefs(ctx: Context) {
    private val p: SharedPreferences = ctx.getSharedPreferences("msp-dash", Context.MODE_PRIVATE)

    var hubAddress: String get() = p.getString("hub", "") ?: ""; set(v) = p.edit().putString("hub", v.trim()).apply()
    var smooth: Boolean get() = p.getBoolean("smooth", true); set(v) = p.edit().putBoolean("smooth", v).apply()
    var demo: Boolean get() = p.getBoolean("demo", false); set(v) = p.edit().putBoolean("demo", v).apply()
    var autoLog: Boolean get() = p.getBoolean("autolog", true); set(v) = p.edit().putBoolean("autolog", v).apply()
    var logStartRpm: Int get() = p.getInt("logrpm", 300); set(v) = p.edit().putInt("logrpm", v).apply()

    /** Signals to log, by key. Empty = automatic: every signal that has data when the log starts. */
    var logChannels: Set<String> get() = p.getStringSet("logch", emptySet()) ?: emptySet(); set(v) = p.edit().putStringSet("logch", v).apply()
    var logRate: Int get() = p.getInt("lograte", 50).let { if (it in LOG_RATES) it else 50 }; set(v) = p.edit().putInt("lograte", v).apply()

    /** The SPEED and GEAR boxes on DASH (hold them to change). */
    var speedSig: Int get() = sig("speedsig", "VSS"); set(v) = p.edit().putString("speedsig", Signals.ALL[v].key).apply()
    var gearSig: Int get() = sig("gearsig", "GEAR"); set(v) = p.edit().putString("gearsig", Signals.ALL[v].key).apply()
    private fun sig(k: String, def: String) = Signals.index(p.getString(k, def) ?: def).takeIf { it > 0 } ?: Signals.index(def)

    val tiles: IntArray get() = IntArray(TILE_COUNT) { i ->
        val k = p.getString("tile$i", DEFAULT_TILES[i]) ?: DEFAULT_TILES[i]
        Signals.index(k).takeIf { it > 0 } ?: Signals.index(DEFAULT_TILES[i])
    }
    fun setTile(i: Int, sig: Int) = p.edit().putString("tile$i", Signals.ALL[sig].key).apply()

    fun limits(): Array<Limit> {
        val d = Warnings.defaults()
        return Array(Signals.COUNT) { i ->
            val k = Signals.ALL[i].key
            Limit(p.getFloat("lo_$k", d[i].lo), p.getFloat("hi_$k", d[i].hi))
        }
    }
    fun setLimit(sig: Int, l: Limit) {
        val k = Signals.ALL[sig].key
        p.edit().putFloat("lo_$k", l.lo).putFloat("hi_$k", l.hi).apply()
    }
    fun resetLimits() { val e = p.edit(); p.all.keys.filter { it.startsWith("lo_") || it.startsWith("hi_") }.forEach { e.remove(it) }; e.apply() }

    companion object {
        const val TILE_COUNT = 8
        val LOG_RATES = intArrayOf(50, 20, 10, 5, 1)   // 50 needs hub 101 (older hubs send 20 a second)
        val DEFAULT_TILES = arrayOf("CLT", "OILP", "AFR", "MAP", "IAT", "BATTV", "OILT", "FUEL")
    }
}
