#!/bin/bash
# photos.sh <app> <folder>: photographs every screen on the simulator, in both languages. See src/Trial.swift.
# Nothing here reaches a console or Sony: the pretended PS5 is at 192.0.2.1, which nobody has.
set -euo pipefail
app=$1 out=$2 id=org.helloidea.openremoteplay
mkdir -p "$out"

boot() {  # the first there is of these
  local name
  for name in "$@"; do
    device=$(xcrun simctl list devices available | grep -F "    $name (" | tail -1 | grep -oE '[0-9A-F]{8}-[0-9A-F-]{27}' || true)
    [ -n "$device" ] && break
  done
  echo "$name: $device"
  xcrun simctl boot "$device" && xcrun simctl bootstatus "$device" -b >/dev/null
  xcrun simctl install "$device" "$app"
}

photo() {  # <language> <name> <seconds> <arguments...>
  local language=$1 name=$2 wait=$3
  shift 3
  xcrun simctl terminate "$device" $id 2>/dev/null || true
  xcrun simctl launch "$device" $id -AppleLanguages "($language)" "$@" >/dev/null
  sleep "$wait"
  xcrun simctl io "$device" screenshot --type=jpeg "$out/$size-$language-$name.jpg" 2>/dev/null
  # It has to be running still. (With -q, grep would leave early, and that counts as a failure here.)
  xcrun simctl spawn "$device" launchctl list | grep "$id" >/dev/null || { echo "$name: the app is gone"; exit 1; }
}

size=phone
boot "iPhone 17 Pro" "iPhone 16 Pro" "iPhone 15 Pro"
photo en first 8
for language in ja en; do
  photo $language welcome 3
  photo $language home-on 5 -pretend -power on
  photo $language home-away 6 -pretend -away
  photo $language home-wide 6 -pretend -power resting -wide
  photo $language setup-account 4 -setup
  photo $language setup-console 7 -pretend -setup
  for scene in steps afar failed panel meter change; do photo $language $scene 5 -pretend -scene $scene; done
done
photo en looking 0.3 -pretend -play
photo en not-found 9 -pretend -play
photo fr other-language 3 -pretend -power on
# What was kept has to be there the next time.
photo en keep 3 -keep
photo en kept 4
xcrun simctl shutdown "$device"

size=small
boot "iPhone SE (3rd generation)" "iPhone 16e" "iPhone 17e"
for language in ja en; do
  photo $language home 7 -pretend
  photo $language home-wide 6 -pretend -power resting -wide
  photo $language setup-account 4 -setup
  for scene in afar failed panel; do photo $language $scene 5 -pretend -scene $scene; done
done
# The longest words and the other letters, where there's the least room.
for language in de fr ko zh-Hans zh-Hant; do
  photo $language home 5 -pretend -power on
  photo $language failed 4 -pretend -scene failed
done
xcrun simctl shutdown "$device"

size=pad
boot "iPad Pro 11-inch (M5)" "iPad Pro 11-inch (M4)" "iPad (A16)"
photo ja home 9 -pretend
photo ja panel 6 -pretend -scene panel
photo en failed 5 -pretend -scene failed
xcrun simctl shutdown "$device"
