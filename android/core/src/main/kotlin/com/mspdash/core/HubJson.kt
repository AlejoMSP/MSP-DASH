// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

/** Pulls numbers out of the hub's small JSON answers without a JSON library (the core module stays pure Kotlin). */
object HubJson {
    /** /shift.json -> shift points, or null. */
    fun shift(json: String): ShiftPoints? {
        val s = num(json, "start") ?: return null; val sh = num(json, "shift") ?: return null
        val ov = num(json, "over") ?: 0.0
        if (sh <= s) return null
        return ShiftPoints(s.toInt(), sh.toInt(), if (ov > sh) ov.toInt() else sh.toInt() + 400)
    }
    fun shiftOn(json: String): Boolean = Regex("\"on\"\\s*:\\s*true").containsMatchIn(json)

    /** /custom.json -> the 16 custom slot names and units ("" where not named). */
    fun customNames(json: String): List<Pair<String, String>> {
        val out = MutableList(16) { "" to "" }
        Regex("\\{[^{}]*\\}").findAll(json).forEach { m ->
            val o = m.value
            val i = num(o, "i")?.toInt() ?: return@forEach
            if (i in 0 until 16) out[i] = (str(o, "name") ?: "") to (str(o, "unit") ?: "")
        }
        return out
    }

    fun num(json: String, key: String): Double? =
        Regex("\"$key\"\\s*:\\s*(-?[0-9.eE+]+)").find(json)?.groupValues?.get(1)?.toDoubleOrNull()
    fun str(json: String, key: String): String? =
        Regex("\"$key\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"").find(json)?.groupValues?.get(1)?.replace("\\\"", "\"")?.replace("\\\\", "\\")
}
