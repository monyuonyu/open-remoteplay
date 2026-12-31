**English** | [日本語](README.ja.md) | [简体中文](README.zh-CN.md)

# open-remoteplay

Play your PS5 on another screen: Android, Fire TV, Windows, macOS, Linux and iPhone. Open source, and written from scratch.

![The first screen](docs/images/home-en.jpg)

- Smooth first: up to 1080p at 60 fps, decoded by the device's own hardware
- Little data when you want it: about 0.5 GB an hour in one game
- Plays away from home without a VPN (Android)
- The keys to your PS5 stay on your device

It also runs on Fire TV Sticks with Vega OS, where Android apps don't.

## Use it

| | How to install | With a real PS5 |
|---|---|---|
| **Android** 8 or later, phones, tablets and TVs | [Android](docs/guide.md#android) | ✅ played a lot |
| **Fire TV** with Fire OS 7 or later | [the same app](docs/guide.md#android) | not tried |
| **Fire TV** with Vega OS | [Fire TV](docs/guide.md#fire-tv-with-vega-os) | ✅ played |
| **Windows** 10 or later | [Windows](docs/guide.md#windows) | ✅ picture and sound at 60 fps, waking it and putting it to rest |
| **macOS** 12 or later, Apple silicon | [macOS](docs/guide.md#macos) | not yet |
| **Linux** x64, as new as Ubuntu 24.04 | [Linux](docs/guide.md#linux) | a little |
| **iPhone, iPad** with iOS 16 or later | [iOS](docs/guide.md#ios) | not yet |

**The first version is being prepared.** The files will be on the [releases page](https://github.com/monyuonyu/open-remoteplay/releases); until then you can [build it yourself](docs/building.md).

Once it's installed: *Set up a PS5*, sign in to PSN on Sony's page, and enter the number your PS5 shows. Then *Play*.

[Playing, and when something doesn't work](docs/guide.md#play) · [What measuring a PS5 taught us](docs/findings/en.md) · [How it works](docs/protocol/en.md) · [Building it](docs/building.md)

## Thanks

To [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) and [chiaki-ng](https://github.com/streetpea/chiaki-ng), whose people worked out the PS5's protocol.
Most of the code was written by an AI, Claude, directed and tested by a human.

[AGPL-3.0](LICENSE). Not affiliated with Sony Interactive Entertainment or Amazon; use it at your own risk.
