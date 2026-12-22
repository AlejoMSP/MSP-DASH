// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import android.widget.ArrayAdapter
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import com.mspdash.core.Signals
import com.mspdash.core.Warnings

/**
 * The dash: full screen, landscape, screen always on. Pages: DASH, LIVE, LOGS, and Settings. A red banner across the
 * top lists anything past its warning level (tap it to hide it for 30 s). Read only: nothing here changes the hub.
 */
class MainActivity : Activity() {
    private lateinit var prefs: Prefs
    private lateinit var logger: Logger
    private lateinit var hub: HubClient
    private lateinit var dash: DashView
    private lateinit var live: LiveView
    private lateinit var logs: ListView
    private lateinit var banner: TextView
    private lateinit var status: TextView
    private lateinit var logBtn: TextView
    private val tabs = ArrayList<TextView>()
    private var page = 0
    private val ui = Handler(Looper.getMainLooper())
    private var snoozeUntil = 0L
    private var limits = Warnings.defaults()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        prefs = Prefs(this)
        logger = App.logger(this, prefs)
        hub = App.hub(this, prefs)
        dash = DashView(this, hub, prefs)
        live = LiveView(this, hub)
        logs = ListView(this).apply { setBackgroundColor(Look.BG) }
        logs.setOnItemClickListener { _, _, pos, _ ->
            val f = logger.files().getOrNull(pos) ?: return@setOnItemClickListener
            startActivity(Intent(this, LogViewerActivity::class.java).putExtra("path", f.absolutePath))
        }

        val content = FrameLayout(this)
        content.addView(dash); content.addView(live); content.addView(logs)
        banner = TextView(this).apply {
            setBackgroundColor(Look.RED); setTextColor(Color.WHITE); textSize = 26f; typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER; setPadding(16, 10, 16, 10); visibility = View.GONE
            setOnClickListener { snoozeUntil = SystemClock.elapsedRealtime() + 30_000; visibility = View.GONE }
        }
        content.addView(banner, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP))

        val bar = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; setBackgroundColor(Look.PANEL); gravity = Gravity.CENTER_VERTICAL }
        for ((i, name) in listOf("DASH", "LIVE", "LOGS").withIndex()) {
            val t = barButton(name) { show(i) }
            tabs += t; bar.addView(t, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
        }
        logBtn = barButton("LOG") { logger.forced = !logger.forced }
        bar.addView(logBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
        bar.addView(barButton("SETTINGS") { startActivity(Intent(this, SettingsActivity::class.java)) },
            LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
        status = TextView(this).apply { setTextColor(Look.DIM); textSize = 15f; gravity = Gravity.CENTER_VERTICAL or Gravity.END; setPadding(8, 0, 24, 0) }
        bar.addView(status, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 2.2f))

        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(Look.BG) }
        root.addView(content, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))
        root.addView(bar, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (resources.displayMetrics.density * 52).toInt()))
        setContentView(root)
        show(0)
    }

    private fun barButton(text: String, onClick: () -> Unit) = TextView(this).apply {
        this.text = text; setTextColor(Look.TEXT); textSize = 17f; typeface = Typeface.DEFAULT_BOLD; gravity = Gravity.CENTER
        setOnClickListener { onClick() }
    }

    private fun show(i: Int) {
        page = i
        dash.visibility = if (i == 0) View.VISIBLE else View.GONE
        live.visibility = if (i == 1) View.VISIBLE else View.GONE
        logs.visibility = if (i == 2) View.VISIBLE else View.GONE
        tabs.forEachIndexed { k, t -> t.setTextColor(if (k == i) Look.ACCENT else Look.TEXT) }
        if (i == 2) refreshLogs()
    }

    private fun refreshLogs() {
        val files = logger.files()
        val items = files.map { f -> "%s    %.1f MB".format(f.name.removeSuffix(".mlg"), f.length() / 1_048_576.0) }
        logs.adapter = object : ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, if (items.isEmpty()) listOf("No logs yet") else items) {
            override fun getView(position: Int, convertView: View?, parent: android.view.ViewGroup): View =
                (super.getView(position, convertView, parent) as TextView).apply { setTextColor(Look.TEXT); textSize = 22f; setPadding(32, 24, 32, 24) }
        }
    }

    private val tick = object : Runnable {
        override fun run() {
            val s = hub.snapshot()
            val now = SystemClock.elapsedRealtime()
            val flash = (now / 250) % 2 == 0L
            val warn = Warnings.active(s.values, limits).toSet()
            if (page == 0) { dash.snap = s; dash.warnings = warn; dash.flashOn = flash; dash.invalidate() }
            if (page == 1) { live.snap = s; live.warnings = warn; live.flashOn = flash; live.invalidate() }
            if (warn.isNotEmpty() && now > snoozeUntil) {
                banner.text = warn.joinToString("   ") { "${hub.displayName(it).uppercase()} ${Signals.format(it, s.values[it])}" }
                banner.visibility = View.VISIBLE
                banner.alpha = if (flash) 1f else 0.75f
            } else banner.visibility = View.GONE
            status.text = when (s.state) {
                HubClient.State.SEARCHING -> "LOOKING FOR THE HUB"
                HubClient.State.WAITING -> "HUB ${s.hubIp}: NO DATA" + if (s.hubBuild in 1..99) " (needs hub 100)" else ""
                HubClient.State.LIVE -> "HUB ${s.hubIp}  hub ${s.hubBuild}  ${s.pps}/s" + if (s.simulated) "  SIMULATED" else ""
                HubClient.State.DEMO -> "DEMO DATA"
            }
            status.setTextColor(if (s.state == HubClient.State.LIVE && !s.simulated) Look.DIM else Look.AMBER)
            logBtn.text = if (s.logging) "● LOG" else "LOG"
            logBtn.setTextColor(if (s.logging) Look.RED else if (logger.forced) Look.AMBER else Look.TEXT)
            ui.postDelayed(this, 50)
        }
    }

    override fun onResume() {
        super.onResume()
        hideSystemBars()
        limits = prefs.limits()
        dash.reloadTiles()
        hub.start()
        ui.post(tick)
        if (page == 2) refreshLogs()
    }

    override fun onPause() {
        super.onPause()
        ui.removeCallbacks(tick)   // keeps receiving and logging in the background; only the drawing stops
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) { super.onWindowFocusChanged(hasFocus); if (hasFocus) hideSystemBars() }

    @Suppress("DEPRECATION")
    private fun hideSystemBars() {
        window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN)
    }

    @Deprecated("Back does nothing on the dash (it is the home app in the car)")
    override fun onBackPressed() { if (page != 0) show(0) }
}
