#!/bin/bash
# Run by CI on an emulator: does the app open, load its C++, stay up, and look
# right in both languages? `smoke-test.sh tv` is for a TV, without a touch screen.
# All the accounts, keys and consoles here are made up.
set -euo pipefail
app=org.helloidea.openremoteplay
kind=${1:-phone}
apk=${APK:-android/app/build/outputs/apk/debug/app-debug.apk}
mkdir -p screens
adb root > /dev/null || true; sleep 3; adb wait-for-device  # for Chrome's settings; a TV refuses
adb install -r "$apk"
# Its explanation of full screens would cover them.
adb shell settings put secure immersive_mode_confirmations confirmed
# The emulator's own first screen is at times too slow, and says so on top of ours. What we do wrong is in the log.
adb shell settings put global hide_error_dialogs 1
adb logcat -c

trap 'echo "FAILED: line $LINENO, $BASH_COMMAND"; adb logcat -d > log.txt || true' ERR
set -E
fail() { trap - ERR; echo "FAILED: $1"; adb exec-out screencap -p > screens/failed.png || true; adb logcat -d > log.txt; grep -E "RemotePlay|AndroidRuntime|DEBUG" log.txt | tail -40; exit 1; }
screen() { sleep "${2:-1}"; adb exec-out screencap -p > "screens/$kind-$lang-$1.png"; }
texts() { adb exec-out uiautomator dump /dev/tty 2>/dev/null || true; }
# Waits for one of the texts, given as English|Japanese.
await() {
    local shown
    for _ in $(seq 1 "${2:-15}"); do
        shown=$(texts)
        if grep -qE "$1" <<< "$shown"; then return; fi
        # The emulator's own first screen, not us.
        if grep -q "Launcher isn.t responding" <<< "$shown"; then press Wait; fi
        sleep 1
    done
    fail "'$1' doesn't show"
}
key() { adb shell input keyevent "$@"; }
pad() { adb shell input gamepad keyevent "$@"; }
# Presses what has this text, wherever it is.
press() {
    local at
    at=$(texts | grep -oE "(text|content-desc)=\"($1)\"[^>]*bounds=\"\[[0-9]+,[0-9]+\]\[[0-9]+,[0-9]+\]" | head -1 | grep -oE '[0-9]+,[0-9]+' | tr ',\n' '  ' || true)
    [ -n "$at" ] || fail "no '$1' to press"
    set -- $at
    adb shell input tap $((($1 + $3) / 2)) $((($2 + $4) / 2))
}
resumed() { adb shell dumpsys activity activities | grep -qE "ResumedActivity.*$1"; }
expect() { for _ in $(seq 1 "${2:-8}"); do resumed "$1" && return; sleep 1; done; fail "$1 isn't on the screen"; }
# Captured, a controller's touchpad only tells the view with the focus: without one, swipes go nowhere.
picture_listens() {
    adb shell dumpsys activity top | grep -E 'SurfaceView\{[0-9a-f]+ [A-Z.]+ \.F' > /dev/null || fail "the touchpad would be ignored $1"
}
# While it's open its numbers change every second, too often for uiautomator to read it. The focus tells as well.
panel_open() { adb shell dumpsys activity top | grep -E 'TextView\{[0-9a-f]+ [A-Z.]+ \.F' > /dev/null; }
panel_opens() {
    adb shell input gamepad keycombination BUTTON_L1 BUTTON_R1 BUTTON_SELECT
    sleep 1
    panel_open || fail "the panel doesn't open"
}
# Answers the search as a PS5 that's on, and nothing else: enough to be found, and to be refused.
python3 android/fake-console.py & console=$!
trap 'kill $console' EXIT
home() { adb shell am force-stop $app; adb shell am start -W -n $app/.MainActivity > /dev/null; }
stage() { home; adb shell am start -W -n $app/.Stage --es scene "$1" > /dev/null; }
configure() { adb shell "run-as $app sh -c 'mkdir -p shared_prefs && cat > shared_prefs/console.xml'"; }
# An account whose number is only right without a sign.
number=17293822569226161429
registered='<string name="account">Fc1bBwAAAPA=</string><string name="address">192.0.2.1</string><string name="name">Test</string><string name="id">000000000000</string><string name="key">1a2b3c4d</string><string name="session">000102030405060708090a0b0c0d0e0f</string>'

try_language() {
    lang=$1
    adb shell am force-stop $app
    adb shell cmd locale set-app-locales $app --user 0 --locales "$lang"
    echo '<map></map>' | configure
    home
    await 'Set up a PS5|PS5 を登録する'
    screen 1-welcome
    if [ "$kind" = phone ]; then press 'Set up a PS5|PS5 を登録する'; else key DPAD_CENTER; fi
    await 'Sign in to PSN|PSN にサインイン'
    screen 2-sign-in
    # With an account, but no console anywhere near.
    echo '<map><string name="account">Fc1bBwAAAPA=</string></map>' | configure
    home
    await 'Set up a PS5|PS5 を登録する'
    if [ "$kind" = phone ]; then press 'Set up a PS5|PS5 を登録する'; else key DPAD_CENTER; fi
    await 'No PS5 found|PS5 が見つかりません'
    screen 3-none-found

    # One that's there but doesn't wait for a device, and then one that doesn't let us in.
    echo '<map><string name="account">Fc1bBwAAAPA=</string></map>' | configure
    touch console-on
    home
    await 'Set up a PS5|PS5 を登録する'
    if [ "$kind" = phone ]; then press 'Set up a PS5|PS5 を登録する'; else key DPAD_CENTER; fi
    await 'The 8-digit number on your PS5|PS5 に出ている8桁の番号'
    screen 3-pin
    adb shell input text 12345678; key ENTER
    await 'isn.t waiting for a device|登録を待っていません' 20
    screen 3-refused
    echo "<map>${registered/000000000000/0A0B0C0D0E0F}</map>" | configure
    home
    await '"On"|起動中'
    screen 4-home-on
    if [ "$kind" = phone ]; then press 'Play|遊ぶ'; else key DPAD_CENTER; fi
    await 'Can.t connect to the PS5|PS5 につながりません' 30
    screen 7-refused
    rm console-on

    echo "<map>$registered</map>" | configure
    home
    await 'Not found at home|家の中に見つかりません'
    screen 4-home
    if [ "$kind" = phone ]; then
        press 'PSN account number|PSN のアカウント番号'
        await "$number"
        screen 5-number
        key BACK
        await 'Not found at home|家の中に見つかりません'
        press 'Play|遊ぶ'
    else
        key DPAD_CENTER
    fi
    expect PlayActivity
    screen 6-connecting 0
    # With no console there it has to give up, say why, and let one try again or leave.
    await 'The PS5 can.t be found|PS5 が見つかりません' 25
    screen 7-not-found
    pad BUTTON_A
    sleep 1
    if texts | grep -qE 'The PS5 can.t be found|PS5 が見つかりません'; then fail "Try again does nothing"; fi
    await 'The PS5 can.t be found|PS5 が見つかりません' 25
    pad BUTTON_B
    expect MainActivity

    # The rest without a console: see Stage.kt.
    stage way; screen 8-way 2
    stage no-path; await 'PS5'; screen 9-no-path 3
    stage playing; screen 10-playing 2
    picture_listens "from the start"
    if [ "$kind" = phone ]; then
        adb shell input tap 300 300; sleep 1
        picture_listens "after touching the screen"
        sleep 5
        picture_listens "once the panel has gone"
    fi
    for q in busy playing; do
        stage $q; sleep 3
        panel_opens
        screen "11-panel-$q" 2
    done
    # Chosen with the controller alone, and closed with it.
    key DPAD_RIGHT; sleep 1; pad BUTTON_A; sleep 1
    adb shell "run-as $app cat shared_prefs/console.xml" | grep -q 'name="kbps" value="100000"' || fail "the quality didn't change"
    screen 12-changed 0
    sleep 2
    panel_opens
    pad BUTTON_B; sleep 1
    if panel_open; then fail "the panel doesn't close"; fi
    resumed Stage || fail "closing the panel left the game"
    picture_listens "after the panel was used with the controller"
    adb shell input gamepad keycombination BUTTON_L1 BUTTON_R1 BUTTON_START
    expect MainActivity
}

if [ "$kind" = phone ]; then
    # The size of a usual phone. The emulator's own is that of a small one, for the end.
    adb shell wm size 1080x2340; adb shell wm density 450
    try_language en; try_language ja
    adb shell wm size 720x1280; adb shell wm density 320
    kind=small
    for lang in en ja de fr ko zh-CN zh-TW; do
        adb shell cmd locale set-app-locales $app --user 0 --locales $lang
        echo "<map>$registered</map>" | configure
        home; screen 1-home 4
        adb shell settings put system accelerometer_rotation 0; adb shell settings put system user_rotation 1
        screen 2-home-wide 3
        adb shell settings put system user_rotation 0
        stage no-path; screen 3-no-path 4
        stage playing; sleep 3; adb shell input gamepad keycombination BUTTON_L1 BUTTON_R1 BUTTON_SELECT; screen 4-panel 2
    done
else
    try_language en; try_language ja
fi

# The browser's button hands the address over. The page is one of our own, so it's
# turned down: that it says so shows that the address came.
if adb shell pm list packages | grep -q com.android.chrome; then
    lang=en
    adb shell cmd locale set-app-locales $app --user 0 --locales en
    mkdir -p page; echo '<title>redirect</title>redirect' > page/index.html
    python3 -m http.server 8000 -d page > /dev/null 2>&1 & server=$!
    trap 'kill $server $console' EXIT
    adb shell 'echo "chrome --disable-fre --no-first-run --no-default-browser-check" > /data/local/tmp/chrome-command-line'
    adb shell am set-debug-app --persistent com.android.chrome
    echo '<map></map>' | configure
    adb shell am force-stop $app; adb shell am start -W -n $app/.SignInStage > /dev/null
    press 'Set up a PS5'; await 'Open Sony'
    press "Open Sony&apos;s page|Open Sony's page"
    sleep 12; screen 13-browser
    press 'Go on in open-remoteplay'
    await 'That isn.*t the address of the page'
    screen 14-came-back
fi

# Leaving while something hangs mustn't make the screen wait.
lang=en
stage stuck; sleep 2
key HOME; sleep 2
adb shell am start -W -n $app/.MainActivity | tee start.txt
grep -q 'Status: ok' start.txt || fail "it hangs"
# Lost again and again, it keeps trying and shows so.
stage lost; await 'Connecting again|つなぎ直しています'

adb logcat -d > log.txt
trap - ERR
# Only what's ours: a TV's own services fall over by themselves.
if grep -E "FATAL EXCEPTION" -A2 log.txt | grep "Process: $app" || grep -E ">>> $app <<<|ANR in $app" -A20 log.txt; then
    grep -E "AndroidRuntime|DEBUG" log.txt | tail -60; exit 1
fi
# Neither the keys nor the account may be in the log.
if grep -iE "1a2b3c4d|0001020304050607|Fc1bBwAAAPA|$number" log.txt; then echo "a key is in the log"; exit 1; fi
adb shell pidof $app
