# Building open-remoteplay

`core/` is a C++17 library that finds, registers with and streams from a
console, and knows nothing of any platform. Around it are `native/` and `app/`
(Vega OS), `android/`, `ios/` and `desktop/` (Windows, macOS, Linux).
The workflows in `.github/workflows` build all but the Vega one, and are the
exact recipe if something here is missing.

    git clone --recurse-submodules https://github.com/monyuonyu/open-remoteplay

**The core and its tests**

    cmake -S core -B build/asan -G Ninja -DRP_SANITIZE=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build/asan && ctest --test-dir build/asan
    build/asan/rp-find                 # finds the consoles at home

**Computers.** Needs FFmpeg's libavcodec and libavutil, or `tools/build_ffmpeg.sh` for the few parts it uses.

    cmake -S desktop -B build/desktop -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build/desktop && build/desktop/open-remoteplay

**Android.** Needs JDK 17, Gradle 8.10 and the Android SDK with NDK 27.2.12479018.

    gradle -p android assembleDebug

**iOS.** Needs a Mac with Xcode.

    cmake -S ios -B build/ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0
    open build/ios/*.xcodeproj         # choose your team, then run

**Fire TV with Vega OS.** Needs the [Vega SDK](https://developer.amazon.com/docs/vega/latest/install-vega-sdk.html),
and the stick in developer mode over TCP/IP.

    (cd native && npm install) && (cd app && npm install)
    TV=TV_ADDRESS:5555 tools/tv.sh build install run

## Trying things from the command line

    tools/psn_account_id.py            # sign in on Sony's own page; shows the account's number
    echo 12345678 | tools/register.py CONSOLE_ADDRESS
    tools/capture.py 10 video.h265 hevc 1080 60
    TV=TV_ADDRESS:5555 tools/setup_tv.py    # hands this registration to the Fire TV app

The keys are kept in `~/.config/open-remoteplay`. Never share them, or a package
made while `setup_tv.py` runs.

## Making a release

1. Set the number in `VERSION`, write `docs/release-notes.md`, and push to `main`.
2. Push the tag `v` + that number. The *Release* workflow builds and tests everything and writes a draft.
3. `tools/add_tv_package.sh` adds the Fire TV's package, which needs the Vega SDK.
4. Look the draft over, and publish it.

Android's package is only included when it's signed: that takes the repository secrets
`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD` and `ANDROID_KEY_ALIAS`. Without the same key
every time, Android refuses an update.
