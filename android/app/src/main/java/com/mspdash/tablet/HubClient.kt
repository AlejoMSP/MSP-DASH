// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.content.Context
import android.net.wifi.WifiManager
import android.os.SystemClock
import com.mspdash.core.BoardReply
import com.mspdash.core.HubJson
import com.mspdash.core.LivePacket
import com.mspdash.core.ShiftPoints
import com.mspdash.core.Signals
import com.mspdash.core.Trend
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.SocketTimeoutException
import java.net.URL
import kotlin.math.sin

/**
 * Talks to the hub. Read only: it only ever asks for the live stream and reads two small JSON pages.
 *  - finds the hub: broadcasts "MSPDASH?" on UDP 47474 (and asks the Wi-Fi gateway, which is the hub on its own car
 *    network); the hub answers "MSPDASH hub hub <build>"
 *  - asks "MSPLIVE?50" every 2 s; the hub sends this app live packets for 5 s after each ask (hub 101: 50 a second;
 *    hub 100: 20 a second, it reads the ask as a plain "MSPLIVE?")
 *  - reads /custom.json (custom sensor names) and /shift.json (shift light points) every 30 s
 * Everything the screens draw comes from [snapshot]; the UI polls it, so a slow screen never holds up the network.
 */
class HubClient(private val ctx: Context, private val prefs: Prefs, private val logger: Logger) {
    enum class State { SEARCHING, WAITING, LIVE, DEMO }

    class Snapshot(
        val values: FloatArray, val state: State, val hubIp: String, val hubBuild: Int, val pps: Int,
        val simulated: Boolean, val ageMs: Long, val logging: Boolean, val logName: String,
    )

    private val lock = Any()
    private val values = FloatArray(Signals.COUNT) { Float.NaN }
    val trends = Array(Signals.COUNT) { Trend(TREND_SAMPLES) }   // read on the UI thread under trendLock
    val trendLock = Any()
    @Volatile var names: List<Pair<String, String>> = List(16) { "" to "" }; private set
    @Volatile var shift = ShiftPoints(); private set
    @Volatile var shiftFromHub = false; private set
    private var state = State.SEARCHING
    private var hub: InetAddress? = null
    private var hubBuild = 0
    private var lastPacketAt = 0L
    private var lastTrendAt = 0L
    private var simulated = false
    private var pps = 0; private var ppsCount = 0; private var ppsAt = 0L
    @Volatile private var running = false
    private var thread: Thread? = null
    private var httpThread: Thread? = null
    private var socket: DatagramSocket? = null

    fun displayName(sig: Int): String =
        if (Signals.isCustom(sig)) names[sig - Signals.C1].first.ifEmpty { Signals.ALL[sig].name } else Signals.ALL[sig].name
    fun displayUnit(sig: Int): String =
        if (Signals.isCustom(sig)) names[sig - Signals.C1].second else Signals.ALL[sig].unit

    fun snapshot(): Snapshot = synchronized(lock) {
        val now = SystemClock.elapsedRealtime()
        Snapshot(values.copyOf(), state, hub?.hostAddress ?: "", hubBuild, pps, simulated,
            if (lastPacketAt == 0L) -1 else now - lastPacketAt, logger.isOpen, logger.fileName)
    }

    fun start() {
        if (running) return
        running = true
        thread = Thread({ loop() }, "hub-udp").apply { isDaemon = true; start() }
        httpThread = Thread({ httpLoop() }, "hub-http").apply { isDaemon = true; start() }
    }

    fun stop() {
        running = false
        socket?.close()
        thread?.interrupt(); httpThread?.interrupt()
        logger.close()
    }

    private fun loop() {
        val buf = ByteArray(1024)
        var lastAsk = 0L
        while (running) {
            if (prefs.demo) { demoStep(); continue }
            try {
                val s = socket ?: DatagramSocket().also { it.broadcast = true; it.soTimeout = 250; socket = it }
                val now = SystemClock.elapsedRealtime()
                if (now - lastAsk >= ASK_MS) { lastAsk = now; ask(s) }
                val pk = DatagramPacket(buf, buf.size)
                try { s.receive(pk) } catch (e: SocketTimeoutException) { checkTimeout(); continue }
                val text = if (pk.length < 64 && buf[0] == 'M'.code.toByte() && buf[1] == 'S'.code.toByte() && buf[2] == 'P'.code.toByte())
                    String(buf, 0, pk.length, Charsets.US_ASCII) else null
                if (text != null) {
                    val r = BoardReply.parse(text)
                    if (r != null && r.kind == "hub") synchronized(lock) {
                        if (hub == null) { hub = pk.address; state = State.WAITING; lastAsk = 0 }
                        hubBuild = r.build
                    }
                    continue
                }
                val p = LivePacket.decode(buf, pk.length) ?: continue
                synchronized(lock) { if (hub == null) hub = pk.address }
                onPacket(p)
            } catch (e: Exception) {
                socket?.close(); socket = null
                try { Thread.sleep(1000) } catch (_: InterruptedException) {}
            }
        }
    }

    private fun ask(s: DatagramSocket) {
        val h = synchronized(lock) { hub } ?: fixedHub()
        if (h != null) {
            send(s, BoardReply.LIVE_ASK_FAST, h)
            if (hubBuild == 0) send(s, BoardReply.ASK, h)
        } else {
            send(s, BoardReply.ASK, InetAddress.getByName("255.255.255.255"))
            gateway()?.let { send(s, BoardReply.ASK, it) }
        }
    }

    private fun send(s: DatagramSocket, msg: String, to: InetAddress) {
        val b = msg.toByteArray(Charsets.US_ASCII)
        try { s.send(DatagramPacket(b, b.size, to, BoardReply.PORT)) } catch (_: Exception) {}
    }

    private fun fixedHub(): InetAddress? = prefs.hubAddress.takeIf { it.isNotEmpty() }?.let {
        try { InetAddress.getByName(it) } catch (_: Exception) { null }
    }

    @Suppress("DEPRECATION")
    private fun gateway(): InetAddress? {
        val wm = ctx.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager ?: return null
        val g = wm.dhcpInfo?.gateway ?: 0
        if (g == 0) return null
        return InetAddress.getByAddress(byteArrayOf(g.toByte(), (g shr 8).toByte(), (g shr 16).toByte(), (g shr 24).toByte()))
    }

    private fun checkTimeout() {
        val now = SystemClock.elapsedRealtime()
        synchronized(lock) {
            if (state == State.LIVE && now - lastPacketAt > LOST_MS) {
                state = State.WAITING
                for (i in values.indices) values[i] = Float.NaN
            }
            if (state != State.LIVE && hub != null && now - lastPacketAt > FORGET_MS && prefs.hubAddress.isEmpty()) {
                hub = null; hubBuild = 0; state = State.SEARCHING   // the hub may have a new address: search again
            }
            if (state == State.DEMO) state = State.SEARCHING
        }
        // A gap in the packets: tell the logger (it stops 10 s after the data stops). Keep the last simulated state:
        // an empty reading marked "real" used to open a log between two simulated packets (t2 flicker, empty files).
        val sim = synchronized(lock) { simulated }
        logger.update(FloatArray(Signals.COUNT) { Float.NaN }, sim, now, this)
    }

    private fun onPacket(p: LivePacket) {
        val now = SystemClock.elapsedRealtime()
        synchronized(lock) {
            System.arraycopy(p.values, 0, values, 0, Signals.COUNT)
            simulated = p.simulated; lastPacketAt = now; state = State.LIVE
            ppsCount++
            if (now - ppsAt >= 1000) { pps = ppsCount; ppsCount = 0; ppsAt = now }
        }
        if (now - lastTrendAt >= 45) {   // trends stay at 20 a second (60 s) whatever rate the hub sends
            lastTrendAt = now
            synchronized(trendLock) { for (i in 1 until Signals.COUNT) trends[i].add(p.values[i]) }
        }
        logger.update(p.values, p.simulated, now, this)
    }

    // Demo data (Settings): moving values so the pages can be tried away from the car. Marked simulated: never logged.
    private var demoT = 0.0
    private fun demoStep() {
        try { Thread.sleep(50) } catch (_: InterruptedException) { return }
        demoT += 0.05
        val v = FloatArray(Signals.COUNT) { Float.NaN }
        val rpm = (3800 + 3300 * sin(demoT * 0.6)).toFloat()
        v[Signals.RPM] = rpm
        v[Signals.index("CLT")] = (195 + 8 * sin(demoT * 0.05)).toFloat()
        v[Signals.index("MAP")] = (rpm / 7100f * 22f - 12f)
        v[Signals.index("AFR")] = (13.2 + 1.5 * sin(demoT * 1.3)).toFloat()
        v[Signals.index("OILP")] = 15f + rpm / 120f
        v[Signals.index("OILT")] = 215f; v[Signals.index("TPS")] = (50 + 50 * sin(demoT * 0.6)).toFloat()
        v[Signals.index("BATTV")] = 14.1f; v[Signals.index("IAT")] = 95f; v[Signals.index("FUEL")] = 62f
        v[Signals.VSS] = rpm / 70f; v[Signals.GEAR] = 3f
        v[Signals.index("GLAT")] = (0.8 * sin(demoT * 0.9)).toFloat(); v[Signals.index("GLONG")] = (0.4 * sin(demoT * 0.6 + 1)).toFloat()
        val now = SystemClock.elapsedRealtime()
        synchronized(lock) { System.arraycopy(v, 0, values, 0, Signals.COUNT); simulated = true; lastPacketAt = now; state = State.DEMO; pps = 20 }
        synchronized(trendLock) { for (i in 1 until Signals.COUNT) trends[i].add(v[i]) }
        logger.update(v, true, now, this)
    }

    private fun httpLoop() {
        while (running) {
            val h = synchronized(lock) { hub }
            if (h != null && !prefs.demo) {
                get("http://${h.hostAddress}/custom.json")?.let { names = HubJson.customNames(it) }
                get("http://${h.hostAddress}/shift.json")?.let { j -> HubJson.shift(j)?.let { shift = it; shiftFromHub = HubJson.shiftOn(j) } }
            }
            try { Thread.sleep(if (h == null) 3000 else 30_000) } catch (_: InterruptedException) { return }
        }
    }

    private fun get(url: String): String? = try {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 2000; c.readTimeout = 3000
        try { if (c.responseCode == 200) c.inputStream.bufferedReader().readText() else null } finally { c.disconnect() }
    } catch (_: Exception) { null }

    companion object {
        const val ASK_MS = 2000L
        const val LOST_MS = 1500L
        const val FORGET_MS = 15_000L
        const val TREND_SAMPLES = 1200   // 60 s at 20 a second
    }
}
