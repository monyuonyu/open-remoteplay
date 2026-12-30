# open-remoteplay

An open source remote play client for the PS5, written from scratch. It
started on **Fire TV sticks with Vega OS**, where Android apps don't run.
[日本語](README.ja.md)

> Early days: it plays games on one Fire TV Stick (Vega OS 2.1) in one home.
> There's no packaged release yet.

- 1080p at 60 frames a second, HEVC or H.264, decoded by the TV's own hardware
- About 5–19 ms from a picture's first packet to handing it to the display
- About a tenth of the stick's processor
- Keeps 60 frames a second with one packet in twelve lost
- On Android, plays away from home without a VPN or changes to the router: signed in to PSN, it switches
  over by itself when the console isn't at home (tried on a mobile network;
  [how it works](docs/protocol/en.md#6-connecting-from-away))
- Lowers the picture quality before a narrow line stalls: about 60 frames a second
  even at 2 Mbit/s (measured in a calm scene)
- Bluetooth controllers, sound, waking the console from rest mode (untested)

Not there yet: rumble on the Fire TV, motion controls, HDR, PS4, and
playing away from home on anything but Android. On the Fire TV,
hold the touchpad button and move the right stick to swipe.

| Platform | State |
|---|---|
| Fire TV (Vega OS) | plays |
| Linux | streams, decoded by the graphics hardware (VAAPI); its screens are new and not yet used with a console |
| Windows, macOS | its screens are tried automatically with a pretended console; not run against a real one yet |
| Android, Fire OS 7 and later | runs on a Galaxy Note10+ (60 fps, about 11 ms) and a Galaxy S26 Ultra; not tried on others |
| iOS | opens on the simulator; no signed build, not run on a device |

## On a computer

Unpack it and open `open-remoteplay`. The packages aren't signed, so the system
may ask first: on macOS, open it once and then allow it under System Settings →
Privacy & Security, and let it use the local network when it asks. On Windows,
choose "More info" and "Run anyway". On Linux it needs the VA-API libraries
(`libva2` and `libva-drm2` on Debian and Ubuntu) and a glibc as new as Ubuntu 24.04's.

1. **Set up a PS5**: sign in on Sony's own page, paste the address you end up
   at, choose your PS5, and type the number it shows under Settings → System →
   Remote Play → Link Device. It's needed once.
2. **Play**. It wakes the console if it's resting.
3. **F1**, or moving the mouse, shows what the connection is like, the data it
   takes, and the qualities to change to. **F11** is the full screen, and **Esc**
   leaves. On a controller, L1 + R1 + OPTIONS opens the same panel.

A controller, the keyboard or the mouse works everywhere; "Keys" on the first
screen shows which key is which button.

| If | then |
|---|---|
| the PS5 isn't found | both have to be on the same home network, and not on its guest Wi-Fi. A firewall can be in the way, too. Its IP address can be typed instead |
| the PS5 refuses the number | it's only good for a few minutes, and the account has to be the one that's signed in on the PS5 |
| the address isn't accepted | it works once, for a few minutes: sign in again |
| there's no picture, or it stutters | choose a lower quality. `RP_SOFTWARE=1` in the environment decodes without the graphics card |

With any argument it plays at once and quits afterwards, for scripts:
`open-remoteplay [play] [--address A] [--h264] [--720] [--least] [--kbps N] [--window]`.
`setup` asks everything on the terminal instead, and `--version` says which one it is.

## How it's built

`core/` is a C++17 library that finds, registers with and streams from a
console, and knows nothing of any platform. `native/` and `app/` are the Vega
app around it. [How PS5 remote play works](docs/protocol/en.md) explains the
protocol, with pictures. See also [docs/00-design.md](docs/00-design.md) (in Japanese).

    git clone --recurse-submodules https://github.com/monyuonyu/open-remoteplay
    cmake -S core -B build/asan -G Ninja -DRP_SANITIZE=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build/asan && ctest --test-dir build/asan
    build/asan/rp-find                 # finds the consoles at home

Registering takes your PSN account ID and the number the console shows under
Settings → System → Remote Play → Link Device:

    tools/psn_account_id.py            # sign in on Sony's own page; only the ID is kept
    echo 12345678 | tools/register.py CONSOLE_ADDRESS
    tools/capture.py 10 video.h265 hevc 1080 60

To build it for a computer (needs FFmpeg's libavcodec):

    cmake -S desktop -B build/desktop -G Ninja && cmake --build build/desktop
    build/desktop/open-remoteplay

For the Fire TV, with the [Vega SDK](https://developer.amazon.com/docs/vega/latest/install-vega-sdk.html)
installed and the stick in developer mode over TCP/IP:

    (cd native && npm install) && (cd app && npm install)
    TV=TV_ADDRESS:5555 tools/tv.sh build
    TV=TV_ADDRESS:5555 tools/setup_tv.py    # hands your registration to the app

The keys stay in `~/.config/open-remoteplay` on your computer and in the app's
own folder on the TV. Anyone who has them can use your console, so never share
a package made while `setup_tv.py` runs.

## Thanks

The PS5's protocol was worked out by others, above all the people behind
[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) and
[chiaki-ng](https://github.com/streetpea/chiaki-ng). This is a new
implementation made by reading theirs: the tables of constants in
`core/src/ps5_tables.h` are taken from chiaki-ng, and its code made the values
the tests compare against. How to reach Vega's decoder was learned from
[moonlight-vegaos](https://github.com/Daniele-Villani/moonlight-vegaos).
It also uses [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) and
[Opus](https://opus-codec.org).

Most of the code was written by an AI, Claude, directed and tested by a human.

## License

[AGPL-3.0](LICENSE), with chiaki-ng's additional permission to link with
OpenSSL for the parts that come from it.

Not affiliated with, or approved by, Sony Interactive Entertainment or Amazon.
PlayStation and PS5 are trademarks of Sony Interactive Entertainment. It uses
the console in ways Sony doesn't officially support: use it at your own risk.
