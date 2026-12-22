// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class CoreTest {
    @Test fun signalCountMatchesTheHub() {
        assertEquals(51, Signals.COUNT, "SIG_COUNT in gauge_config.h")
        assertEquals(1, Signals.RPM); assertEquals(25, Signals.VSS); assertEquals(50, Signals.GEAR)
    }

    @Test fun packetRoundTrip() {
        val v = FloatArray(Signals.COUNT) { Float.NaN }
        v[Signals.RPM] = 3456f; v[Signals.index("CLT")] = 190.5f
        val p = LivePacket.decode(LivePacket.encode(7, v))
        assertNotNull(p)
        assertEquals(7, p.seq); assertEquals(3456f, p[Signals.RPM]); assertEquals(190.5f, p[Signals.index("CLT")])
        assertTrue(p[Signals.index("AFR")].isNaN(), "no data = NaN, not 0")
        assertTrue(p.fromHub); assertFalse(p.simulated)
    }

    @Test fun packetFromAnOlderHubWithFewerSignals() {
        val v = FloatArray(30) { Float.NaN }; v[Signals.RPM] = 1000f
        val p = LivePacket.decode(LivePacket.encode(1, v, simulated = true))!!
        assertEquals(1000f, p[Signals.RPM]); assertTrue(p[Signals.GEAR].isNaN()); assertTrue(p.simulated)
    }

    @Test fun junkIsRefused() {
        assertNull(LivePacket.decode("MSPLIVE ok".toByteArray()))
        assertNull(LivePacket.decode(ByteArray(40)))
    }

    @Test fun discoveryReply() {
        assertEquals(BoardReply("hub", "hub", 100), BoardReply.parse("MSPDASH hub hub 100"))
        assertEquals("My Left", BoardReply.parse("MSPDASH screen My_Left 279")!!.name)
        assertNull(BoardReply.parse("hello"))
    }

    @Test fun warnings() {
        val lim = Warnings.defaults()
        val v = FloatArray(Signals.COUNT) { Float.NaN }
        v[Signals.index("CLT")] = 230f; v[Warnings.OILP] = 0f; v[Signals.RPM] = 0f
        assertEquals(listOf(Signals.index("CLT")), Warnings.active(v, lim), "no oil pressure warning with the engine off")
        v[Signals.RPM] = 2000f
        assertTrue(Warnings.OILP in Warnings.active(v, lim))
    }

    @Test fun logTrigger() {
        val t = LogTrigger(300f, 10_000)
        assertFalse(t.update(0f, 0f, false, 0))
        assertTrue(t.update(800f, 0f, false, 1000))
        assertTrue(t.update(0f, 0f, false, 2000), "keeps logging a while after the engine stops")
        assertFalse(t.update(0f, 0f, false, 12_500))
        assertFalse(t.update(3000f, 0f, true, 13_000), "simulated data never logs by itself")
        assertTrue(t.update(3000f, 0f, true, 14_000, forced = true), "a log started by hand records simulated data")
        assertFalse(t.update(3000f, 0f, true, 14_050), "and stops at once when the hand log ends")
    }

    @Test fun trend() {
        val t = Trend(3); t.add(1f); t.add(2f); t.add(3f); t.add(4f)
        assertEquals(3, t.count); assertEquals(2f, t[0]); assertEquals(4f, t[2]); assertEquals(2f to 4f, t.minMax())
    }

    @Test fun shift() {
        val s = ShiftPoints(5000, 7000, 7400)
        assertEquals(0f, s.fill(4000f)); assertEquals(0.5f, s.fill(6000f)); assertTrue(s.flash(7100f))
    }

    @Test fun mlgRoundTrip() {
        val out = ByteArrayOutputStream()
        val ch = intArrayOf(Signals.RPM, Signals.index("CLT"))
        val w = Mlg.Writer(out, ch, { Signals.ALL[it].name }, 1_700_000_000L)
        val v = FloatArray(Signals.COUNT) { Float.NaN }
        v[Signals.RPM] = 2500f; v[Signals.index("CLT")] = 180f
        w.write(v, 0); v[Signals.RPM] = 2600f; w.write(v, 50, marker = 2)
        val bytes = out.toByteArray()
        assertEquals(24 + 89 * 4 + 2 * (5 + 4 + 8 + 2), bytes.size)
        val log = Mlg.read(ByteArrayInputStream(bytes))
        assertEquals(listOf("Time", "RPM", "Coolant Temp", "Marker"), log.fields.map { it.name })
        assertEquals("degF", log.fields[2].unit)
        assertEquals(2, log.rows.size)
        val tmp = java.io.File.createTempFile("mlgtest", ".mlg"); tmp.writeBytes(bytes)
        assertEquals(2, Mlg.rowCount(tmp)); tmp.delete()
        assertEquals(0.05f, log.rows[1][0], 1e-6f); assertEquals(2600f, log.rows[1][1]); assertEquals(2f, log.rows[1][3])
    }

    @Test fun hubJson() {
        val s = HubJson.shift("{\"on\":true,\"start\":5500,\"shift\":7000,\"over\":7400,\"order\":\"LCR\",\"level\":0,\"rpm\":0,\"test\":false}")
        assertEquals(ShiftPoints(5500, 7000, 7400), s)
        val c = HubJson.customNames("[{\"i\":0,\"name\":\"Boost \\\"A\\\"\",\"unit\":\"psi\",\"dec\":1},{\"i\":3,\"name\":\"\",\"unit\":\"\"}]")
        assertEquals("Boost \"A\"" to "psi", c[0]); assertEquals("" to "", c[3])
    }

    @Test fun logChannels() {
        val v = FloatArray(Signals.COUNT) { Float.NaN }
        v[Signals.index("CLT")] = 190f
        assertEquals(listOf(Signals.RPM, Signals.index("CLT")), channelsFor(emptySet(), v).toList(), "automatic: with data, RPM always")
        assertEquals(listOf(Signals.index("AFR"), Signals.GEAR), channelsFor(setOf("GEAR", "AFR"), v).toList(), "chosen, in signal order")
        assertEquals(listOf(Signals.RPM), channelsFor(setOf("NOPE"), v).toList(), "never an empty log")
    }

    @Test fun format() {
        assertEquals("R", Signals.format(Signals.GEAR, -1f)); assertEquals("N", Signals.format(Signals.GEAR, 0f))
        assertEquals("14:05", Signals.format(Signals.CLOCK, 845f)); assertEquals("--", Signals.format(1, Float.NaN))
    }
}
