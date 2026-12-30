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
# The first press only leaves touch mode.
for i in 1 2 3; do
    adb shell input keyevent KEYCODE_ENTER
    sleep 1
    if adb shell dumpsys activity activities | grep -q 'ResumedActivity.*PlayActivity'; then opened=yes; break; fi
done
screen playing 0
[ "${opened:-}" = yes ] || { echo "the game screen didn't open"; exit 1; }
# With no console there it has to give up, and say why.
for i in $(seq 1 20); do
    sleep 1
    adb exec-out uiautomator dump /dev/tty 2>/dev/null | grep -q 'PS5 が見つかりません' && { told=yes; break; }
done
screen not-found 0
[ "${told:-}" = yes ] || { echo "it didn't say that the console is missing"; exit 1; }
adb logcat -d > log.txt
if grep -E "FATAL EXCEPTION|Fatal signal|UnsatisfiedLinkError" -A20 log.txt; then exit 1; fi
adb shell pidof $app
