// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.core

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * The hub's "MSD1" packet (esp32s3-amoled-bsp-base/link_packets.h, LinkPacket), the same bytes the screens get over
 * ESP-NOW, sent to the tablet over UDP 20 times a second. Little endian:
 * magic u32, seq u16, count u16 (top bit = from a hub), has_mask u64, float v[count].
 * Values without data come out as NaN. Bit 0 of has_mask = the hub's simulator is running (fake data).
 */
class LivePacket(val seq: Int, val values: FloatArray, val simulated: Boolean, val fromHub: Boolean) {
    fun has(i: Int) = i in values.indices && !values[i].isNaN()
    operator fun get(i: Int): Float = if (i in values.indices) values[i] else Float.NaN

    companion object {
        const val MAGIC = 0x4D534431
        const val HEADER = 16
        const val COUNT_FROM_HUB = 0x8000
        const val COUNT_MASK = 0x7FFF

        /** Decodes one packet; null when it is not a live packet or is cut short. */
        fun decode(buf: ByteArray, len: Int = buf.size): LivePacket? {
            if (len < HEADER) return null
            val b = ByteBuffer.wrap(buf, 0, len).order(ByteOrder.LITTLE_ENDIAN)
            if (b.getInt(0) != MAGIC) return null
            val seq = b.getShort(4).toInt() and 0xFFFF
            val countRaw = b.getShort(6).toInt() and 0xFFFF
            val mask = b.getLong(8)
            val sent = countRaw and COUNT_MASK
            val inBuf = (len - HEADER) / 4
            val n = minOf(sent, inBuf, Signals.COUNT, 64)
            val v = FloatArray(Signals.COUNT) { Float.NaN }
            for (i in 1 until n) if ((mask ushr i) and 1L == 1L) v[i] = b.getFloat(HEADER + i * 4)
            return LivePacket(seq, v, (mask and 1L) == 1L, (countRaw and COUNT_FROM_HUB) != 0)
        }

        /** Builds a packet (for tests and the demo mode). */
        fun encode(seq: Int, values: FloatArray, simulated: Boolean = false): ByteArray {
            val n = values.size
            val b = ByteBuffer.allocate(HEADER + n * 4).order(ByteOrder.LITTLE_ENDIAN)
            var mask = if (simulated) 1L else 0L
            for (i in 1 until n) if (!values[i].isNaN()) mask = mask or (1L shl i)
            b.putInt(MAGIC).putShort(seq.toShort()).putShort((n or COUNT_FROM_HUB).toShort()).putLong(mask)
            for (i in 0 until n) b.putFloat(if (values[i].isNaN()) 0f else values[i])
            return b.array()
        }
    }
}

/** Finding the hub: the reply to "MSPDASH?" is "MSPDASH <kind> <name> <build>" (link_packets.h discover_reply). */
data class BoardReply(val kind: String, val name: String, val build: Int) {
    companion object {
        const val PORT = 47474
        const val ASK = "MSPDASH?"
        const val LIVE_ASK = "MSPLIVE?"
        /** Hub 101: ask for 50 packets a second (older hubs read it as a plain ask and send 20). */
        const val LIVE_ASK_FAST = "MSPLIVE?50"
        fun parse(text: String): BoardReply? {
            val p = text.trim().split(' ')
            if (p.size < 4 || p[0] != "MSPDASH") return null
            return BoardReply(p[1], p[2].replace('_', ' '), p[3].toIntOrNull() ?: 0)
        }
    }
}
