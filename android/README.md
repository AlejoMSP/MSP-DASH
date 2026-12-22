# MSP-DASH tablet app (Android)

A read only dash for an Android tablet in the car (built for the Lenovo Tab M10 FHD Plus, TB-X606F, 1920x1200,
Android 9 or later). It shows what the hub sends the round screens and logs it on the tablet. It never changes anything
on the hub or the screens.

Needs **hub 100** or later (the live stream on the hub's own car Wi-Fi, and to more than one app at once).

## Pages

- **DASH**: shift light bar (the hub's shift points from its Shift light page), big RPM, speed, gear and 8 tiles.
  Hold a tile, or the SPEED or GEAR box, to pick what it shows (signals with data now; Default puts it back).
- **LIVE**: every signal the hub has data for, with the last 60 s as a trend line. On/off flags as chips.
- **LOGS**: the tablet's logs. Tap one to open it: stacked graphs, drag for the cursor, pinch to zoom, FIT, CHANNELS.
  Hold one to delete it; DELETE ALL LOGS at the top. Both ask first, and the log that is recording is never deleted.
- **LOG** button: start a log now (tap again to go back to automatic). Amber = on by hand, red dot = recording.
- **SETTINGS**: hub address (blank = found by itself), demo data, logging, dash tiles, warning levels, Home app.

Warnings: anything past its level turns red and shows in a red banner across the top (tap it to hide it for 30 s).

Logs are .mlg (MegaLogViewer). Settings > Signals to log picks the columns (nothing ticked, the default = every
signal that has data when the log starts); Settings > Log rate: 50, 20, 10, 5 or 1 rows a second (50 needs hub 101; hub 100 sends 20). The graphs draw
straight lines between readings (Settings > Smooth graphs, and SMOOTH in the log viewer); the file keeps the raw
readings. They start at the start RPM (or moving) and stop 10 s
after the engine stops. Automatic logging skips simulated data (the hub's simulator, demo data); a log started with
the LOG button records it too, with `_SIM` in the file name. A log that ends with no rows is not kept. Where they are:
`Android/data/com.mspdash.tablet/files/logs` (plug the tablet into a PC, or `adb pull`).

## Install (Windows PowerShell)

The APK is built by GitHub on every push (Actions > "Android tablet app" > the run > Artifacts > MSP-DASH-tablet,
a zip with `MSP-DASH-tablet.apk` in it).

One time, on the PC: install adb.

```
winget install --id Google.PlatformTools -e
```

On the tablet: Settings > About tablet > tap Build number 7 times, then Settings > System > Developer options >
USB debugging on. Plug it in and allow the PC.

```
cd $HOME\Downloads
Expand-Archive MSP-DASH-tablet.zip -DestinationPath MSP-DASH-tablet -Force
adb devices
adb install -r MSP-DASH-tablet\MSP-DASH-tablet.apk
```

`-r` installs over the last version and keeps the settings and logs (every build uses the same signing key,
`android/debug.keystore`).

Start at power on: open MSP-DASH > SETTINGS > Choose the Home app > MSP-DASH. To get back to Android: SETTINGS >
Open Android settings, or set the Home app back.

Copy the logs to the PC:

```
adb pull /sdcard/Android/data/com.mspdash.tablet/files/logs C:\code\MSP-DASH\logs\tablet
```

## Build it yourself

Needs the Android SDK (Android Studio installs it) and JDK 17.

```
cd C:\code\MSP-DASH\android
.\gradlew.bat :core:test :app:assembleRelease
adb install -r app\build\outputs\apk\release\app-release.apk
```

`core/` is plain Kotlin (live packet, signal list, warnings, .mlg writer and reader) with its own tests; `app/` is the
Android part. The signal list must stay in the order of `SignalId` in `esp32s3-amoled-bsp-base/gauge_config.h`
(checked by `tests/host/check_android_signals.sh`).
