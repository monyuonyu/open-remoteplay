#!/bin/bash
# Run by CI on an emulator: does the app open, load its C++ and stay up?
set -euo pipefail
app=org.helloidea.openremoteplay
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
adb logcat -c
screen() { sleep "$2"; adb exec-out screencap -p > "$1.png"; }
adb shell am start -W -n $app/.MainActivity
screen home 3
# With an account and a console that isn't there, so nothing real is needed.
adb shell "run-as $app sh -c 'mkdir -p shared_prefs && cat > shared_prefs/console.xml'" <<'X'
<?xml version='1.0' encoding='utf-8' standalone='yes' ?>
<map><string name="account">AQIDBAUGBwg=</string><string name="address">192.0.2.1</string><string name="name">Test</string><string name="id">000000000000</string><string name="key">1a2b3c4d</string><string name="session">000102030405060708090a0b0c0d0e0f</string></map>
X
adb shell am force-stop $app
adb shell am start -W -n $app/.MainActivity
screen registered 3
adb shell input keyevent KEYCODE_DPAD_CENTER || true
adb shell run-as $app am start -n $app/.PlayActivity || true
screen playing 2
screen not-found 8
adb logcat -d > log.txt
if grep -E "FATAL EXCEPTION|Fatal signal|UnsatisfiedLinkError" -A20 log.txt; then exit 1; fi
adb shell pidof $app
