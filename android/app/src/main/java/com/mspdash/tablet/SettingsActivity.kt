// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
package com.mspdash.tablet

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.provider.Settings
import android.text.InputType
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.GridLayout
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Spinner
import android.widget.Switch
import android.widget.TextView
import com.mspdash.core.Limit
import com.mspdash.core.Signals

/** The tablet's own settings. Saved on the tablet only; nothing is sent to the hub. */
class SettingsActivity : Activity() {
    private lateinit var prefs: Prefs
    private val limitRows = ArrayList<Triple<Int, EditText, EditText>>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = Prefs(this)
        val hub = App.hub(this, prefs)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(48, 32, 48, 64) }

        col.addView(heading("Hub"))
        val addr = edit(prefs.hubAddress, "blank = find it by itself", InputType.TYPE_CLASS_TEXT)
        col.addView(row("Hub address", addr))
        val demo = Switch(this).apply { isChecked = prefs.demo; text = "Demo data (moving values to try the pages; never logged)" }
        col.addView(demo)

        col.addView(heading("Logging"))
        val autoLog = Switch(this).apply { isChecked = prefs.autoLog; text = "Log by itself (from the start RPM, or moving)" }
        col.addView(autoLog)
        val logRpm = edit(prefs.logStartRpm.toString(), "300", InputType.TYPE_CLASS_NUMBER)
        col.addView(row("Start RPM", logRpm))
        val rate = Spinner(this).apply {
            adapter = ArrayAdapter(context, android.R.layout.simple_spinner_dropdown_item, Prefs.LOG_RATES.map { "$it Hz" + if (it == 50) " (needs hub 101)" else "" })
            setSelection(Prefs.LOG_RATES.indexOf(prefs.logRate).coerceAtLeast(0))
        }
        col.addView(row("Log rate", rate))
        val smooth = Switch(this).apply { isChecked = prefs.smooth; text = "Smooth graphs (straight lines between readings; the log file stays as read)" }
        col.addView(smooth)
        col.addView(note("Logs: Android/data/com.mspdash.tablet/files/logs (open the tablet on a PC over USB). .mlg opens in MegaLogViewer."))

        col.addView(heading("Signals to log"))
        col.addView(note("Nothing ticked = every signal that has data when the log starts (the default). Applies from the next log."))
        val chosen = prefs.logChannels
        val logBoxes = ArrayList<Pair<Int, CheckBox>>()
        val grid = GridLayout(this).apply { columnCount = 3 }
        for (i in 1 until Signals.COUNT) {
            val cb = CheckBox(this).apply { text = hub.displayName(i); isChecked = Signals.ALL[i].key in chosen }
            grid.addView(cb, GridLayout.LayoutParams().apply { width = 0; columnSpec = GridLayout.spec(GridLayout.UNDEFINED, 1f) })
            logBoxes += i to cb
        }
        col.addView(grid)
        col.addView(LinearLayout(this).apply {
            addView(Button(context).apply { text = "Tick all"; setOnClickListener { logBoxes.forEach { it.second.isChecked = true } } })
            addView(Button(context).apply { text = "Untick all (automatic)"; setOnClickListener { logBoxes.forEach { it.second.isChecked = false } } })
            addView(Button(context).apply {
                text = "Tick the ones with data now"
                setOnClickListener { val v = hub.snapshot().values; logBoxes.forEach { (i, cb) -> cb.isChecked = !v[i].isNaN() } }
            })
        })

        col.addView(heading("Dash tiles"))
        val choices = (1 until Signals.COUNT).filter { !Signals.ALL[it].flag }
        val labels = choices.map { hub.displayName(it) }
        val tiles = prefs.tiles
        for (i in 0 until Prefs.TILE_COUNT) {
            val sp = Spinner(this)
            sp.adapter = ArrayAdapter(this, android.R.layout.simple_spinner_dropdown_item, labels)
            sp.setSelection(choices.indexOf(tiles[i]).coerceAtLeast(0))
            sp.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
                override fun onItemSelected(p: AdapterView<*>?, v: View?, pos: Int, id: Long) = prefs.setTile(i, choices[pos])
                override fun onNothingSelected(p: AdapterView<*>?) {}
            }
            col.addView(row("Tile ${i + 1}" + if (i < 4) " (top row)" else " (bottom row)", sp))
        }

        col.addView(heading("Warnings (blank = none)"))
        col.addView(note("Units as the hub sends them. Oil pressure only warns with the engine running."))
        val lim = prefs.limits()
        for (i in choices) {
            val lo = edit(num(lim[i].lo), "low", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL or InputType.TYPE_NUMBER_FLAG_SIGNED)
            val hi = edit(num(lim[i].hi), "high", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL or InputType.TYPE_NUMBER_FLAG_SIGNED)
            val pair = LinearLayout(this).apply { addView(lo, LinearLayout.LayoutParams(0, -2, 1f)); addView(hi, LinearLayout.LayoutParams(0, -2, 1f)) }
            col.addView(row("${hub.displayName(i)} ${hub.displayUnit(i)}", pair))
            limitRows += Triple(i, lo, hi)
        }
        col.addView(Button(this).apply { text = "Reset warnings to defaults"; setOnClickListener { prefs.resetLimits(); recreate() } })

        col.addView(heading("Tablet"))
        col.addView(note("Starting at power on: pick MSP-DASH as the Home app (button below). Android 10 does not let an app open itself at start any other way."))
        col.addView(Button(this).apply { text = "Choose the Home app"; setOnClickListener { startActivity(Intent(Settings.ACTION_HOME_SETTINGS)) } })
        col.addView(Button(this).apply { text = "Open Android settings"; setOnClickListener { startActivity(Intent(Settings.ACTION_SETTINGS)) } })
        col.addView(note("MSP-DASH tablet " + packageManager.getPackageInfo(packageName, 0).versionName))

        col.addView(Button(this).apply {
            text = "Save"
            setOnClickListener {
                prefs.hubAddress = addr.text.toString()
                prefs.demo = demo.isChecked
                prefs.autoLog = autoLog.isChecked
                prefs.logStartRpm = logRpm.text.toString().toIntOrNull()?.coerceIn(0, 10000) ?: 300
                prefs.smooth = smooth.isChecked
                prefs.logRate = Prefs.LOG_RATES[rate.selectedItemPosition.coerceIn(0, Prefs.LOG_RATES.size - 1)]
                prefs.logChannels = logBoxes.filter { it.second.isChecked }.map { Signals.ALL[it.first].key }.toSet()
                for ((sig, lo, hi) in limitRows) prefs.setLimit(sig, Limit(parse(lo), parse(hi)))
                finish()
            }
        })
        setContentView(ScrollView(this).apply { addView(col) })
    }

    private fun parse(e: EditText) = e.text.toString().trim().toFloatOrNull() ?: Float.NaN
    private fun num(f: Float) = if (f.isNaN()) "" else if (f == f.toInt().toFloat()) f.toInt().toString() else f.toString()
    private fun heading(t: String) = TextView(this).apply { text = t; textSize = 24f; setTextColor(Look.ACCENT); setPadding(0, 40, 0, 8) }
    private fun note(t: String) = TextView(this).apply { text = t; textSize = 15f; setTextColor(Look.DIM); setPadding(0, 4, 0, 8) }
    private fun edit(v: String, hint: String, type: Int) = EditText(this).apply { setText(v); this.hint = hint; inputType = type; setSingleLine() }
    private fun row(label: String, v: View) = LinearLayout(this).apply {
        orientation = LinearLayout.HORIZONTAL
        addView(TextView(context).apply { text = label; textSize = 18f }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        addView(v, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.4f))
    }
}
