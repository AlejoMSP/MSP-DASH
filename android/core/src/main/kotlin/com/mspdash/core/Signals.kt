// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

/**
 * Every signal the hub sends, in the order of SignalId in esp32s3-amoled-bsp-base/gauge_config.h (the index is the
 * position in the live packet). tests/host/check_android_signals.sh keeps the two in step.
 * Units are what the hub sends (F, psi, mph). lo/hi: the default bar range. warnLo/warnHi: default warning levels
 * (NaN = none); the tablet's Settings can change both.
 */
data class SignalDef(
    val key: String, val name: String, val unit: String, val decimals: Int,
    val lo: Float, val hi: Float, val warnLo: Float = Float.NaN, val warnHi: Float = Float.NaN,
    val flag: Boolean = false,
)

object Signals {
    private fun f(key: String, name: String) = SignalDef(key, name, "", 0, 0f, 1f, flag = true)
    private fun c(n: Int) = SignalDef("C$n", "Custom $n", "", 1, 0f, 100f)
    private val N = Float.NaN

    val ALL: List<SignalDef> = listOf(
        SignalDef("NONE", "None", "", 0, 0f, 1f),
        SignalDef("RPM", "RPM", "rpm", 0, 0f, 8000f, N, 7200f),
        SignalDef("CLT", "Coolant Temp", "°F", 0, 100f, 260f, N, 225f),
        SignalDef("MAP", "MAP/Boost", "psi", 1, -15f, 20f, N, 18f),
        SignalDef("AFR", "AFR", ":1", 2, 10f, 20f, N, N),
        SignalDef("OILP", "Oil Pressure", "psi", 0, 0f, 100f, 10f, N),
        SignalDef("OILT", "Oil Temp", "°F", 0, 100f, 300f, N, 260f),
        SignalDef("FUELP", "Fuel Pressure", "psi", 0, 0f, 100f, N, N),
        SignalDef("FLEX", "Ethanol %", "%", 0, 0f, 100f),
        SignalDef("TPS", "Throttle Position", "%", 0, 0f, 100f),
        SignalDef("BATTV", "Battery Voltage", "V", 1, 10f, 16f, 11.8f, 15.2f),
        f("REVLIM", "Rev Limiter Active"),
        f("MAINRELAY", "Main Relay"),
        f("FUELPUMP", "Fuel Pump"),
        f("CEL", "Check Engine Light"),
        f("EGOHEAT", "O2 Heater"),
        f("LAMBDAPROT", "Lambda Protection"),
        f("FAN", "Fan 1"),
        f("FAN2", "Fan 2"),
        f("BRAKE", "Brake Pedal"),
        SignalDef("EGT", "EGT", "°F", 0, 0f, 1800f, N, 1600f),
        SignalDef("IAT", "Intake Air Temp", "°F", 0, 0f, 200f, N, 150f),
        SignalDef("AMBT", "Ambient Temp", "°F", 0, 0f, 120f),
        SignalDef("HUM", "Humidity", "%", 0, 0f, 100f),
        SignalDef("FUEL", "Fuel Level", "%", 0, 0f, 100f, 10f, N),
        SignalDef("VSS", "Speed", "mph", 0, 0f, 160f),
        SignalDef("GPS_SPD", "GPS Speed", "mph", 0, 0f, 160f),
        SignalDef("GPS_SATS", "GPS Satellites", "", 0, 0f, 20f),
        c(1), c(2), c(3), c(4), c(5), c(6), c(7), c(8),
        c(9), c(10), c(11), c(12), c(13), c(14), c(15), c(16),
        SignalDef("CLOCK", "Clock", "", 0, 0f, 1440f),
        SignalDef("GLAT", "Lateral G", "g", 2, -1.5f, 1.5f),
        SignalDef("GLONG", "Accel/Brake G", "g", 2, -1.5f, 1.5f),
        SignalDef("GVERT", "Vertical G", "g", 2, -1.5f, 1.5f),
        SignalDef("YAW", "Yaw Rate", "°/s", 0, -90f, 90f),
        SignalDef("GPS_FIX", "GPS Lock", "", 0, 0f, 1f),
        SignalDef("GEAR", "Gear", "", 0, -1f, 6f),
    )
    val COUNT = ALL.size

    fun index(key: String): Int = ALL.indexOfFirst { it.key == key }
    val RPM = index("RPM"); val VSS = index("VSS"); val GPS_SPD = index("GPS_SPD"); val GEAR = index("GEAR")
    val CLOCK = index("CLOCK"); val C1 = index("C1"); val NONE = 0
    fun isCustom(i: Int) = i in C1 until C1 + 16

    /** Text for a value the way a gauge shows it (clock as h:mm, gear as R/N/1.., flags as ON/OFF). */
    fun format(i: Int, v: Float, decimals: Int = ALL.getOrNull(i)?.decimals ?: 1): String {
        if (v.isNaN()) return "--"
        val d = ALL.getOrNull(i)
        return when {
            i == CLOCK -> { val m = v.toInt().coerceIn(0, 1439); "%d:%02d".format(m / 60, m % 60) }
            i == GEAR -> when { v < -0.5f -> "R"; v < 0.5f -> "N"; else -> v.toInt().toString() }
            d?.flag == true -> if (v >= 0.5f) "ON" else "OFF"
            else -> "%.${decimals.coerceIn(0, 3)}f".format(v)
        }
    }
}
