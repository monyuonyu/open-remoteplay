**English** | [日本語](guide.ja.md)

# open-remoteplay

Play your PS5 on another screen: a TV stick, a phone, a tablet or a computer.
Open source, and written from scratch. [日本語](../README.ja.md)

- **Smooth first.** Up to 1080p at 60 frames a second, decoded by the device's own hardware.
  When the line gets narrow, the picture gets simpler before it stalls.
- **Little data.** *Least* keeps finding the least data that still plays: about
  0.5 GB an hour in one game we measured.
- **Home or away.** On Android it looks for the PS5 at home, and calls it over the internet when
  it isn't there. No VPN, and nothing to change on your router.
- **Yours.** The keys to your console stay on your device. There's no server of ours, and nothing is
  collected.

It also runs on **Fire TV Sticks with Vega OS**, where Android apps don't: that's what it began for.

## Get it

The first version is being prepared, and will be on the [releases page](https://github.com/monyuonyu/open-remoteplay/releases).
This is an early version. What has and hasn't been tried:

| For | File | Tried on real devices | From away |
|---|---|---|---|
| Android 8+, Fire OS 7+ | `…-android.apk` | Galaxy Note10+ and S26 Ultra; no Fire OS device yet | yes |
| Fire TV with Vega OS | `…-firetv.vpkg` | Fire TV Stick, Vega OS 2.1 | not yet |
| Linux | `…-linux-x64.tar.gz` | a little, on Ubuntu | not yet |
| Windows 10+ | `…-windows-x64.zip` | on one computer | not yet |
| macOS 12+ (Apple silicon) | `…-macos-arm64.zip` | **not with a PS5 yet** | not yet |
| iOS 16+ | `…-ios-unsigned.ipa` | **only on the simulator** | made, not tried |

If you try one of these, [tell us how it went](https://github.com/monyuonyu/open-remoteplay/issues).

### Android

Open the APK on the device, and allow your browser or file manager to install apps when Android asks.

### Fire TV with Vega OS

It isn't in Amazon's store, so it goes in from a computer, using Amazon's tools and a free
[Amazon developer account](https://developer.amazon.com):

1. On the computer, install the [Vega SDK](https://developer.amazon.com/docs/vega/latest/install-vega-sdk.html).
2. On the Fire TV: Settings → My Fire TV → About, and press the select button seven times on the device's name. Go back,
   and choose Developer options → Developer Mode. It shows a code.
3. On the computer: `vega devmode login`, then `vega devmode enable-device --code THE_CODE`. The Fire TV restarts.
4. On the Fire TV: Developer options → Connection Mode → TCP/IP, port 5555. It restarts again. Its address is under About → Network.
5. On the computer:

       vega exec vda connect TV_ADDRESS:5555
       vega device install-app -d TV_ADDRESS:5555 --packagePath open-remoteplay-…-firetv.vpkg

6. Set Connection Mode back to USB, so that nobody else on your network can install things.

It asks for your **PSN account number**, since there's no browser to sign in with. open-remoteplay on an Android phone
shows it once set up, or run [tools/psn_account_id.py](../tools/psn_account_id.py) on a computer.

### Windows

Unpack the zip and open `open-remoteplay.exe`. The program isn't signed, so Windows may ask first:
More info → Run anyway. Allow it on private networks when the firewall asks.

### macOS

Unpack the zip and open the app. It isn't signed by Apple, so macOS refuses it the first time:
System Settings → Privacy & Security → Open Anyway. Allow it to find devices on your local network.

### Linux

Unpack and run `./open-remoteplay`. It needs the VA-API libraries (`libva2` and `libva-drm2` on Debian and Ubuntu),
curl, and a system as new as Ubuntu 24.04; for an older one, [build it yourself](building.md).

### iOS

The file isn't signed: sign it with your own Apple account, with a tool such as Sideloadly or AltStore, or
[build it](building.md) with Xcode. With a free account it has to be renewed every week.

## Play

1. **On the PS5**: Settings → System → Remote Play → turn on *Enable Remote Play*. To wake it from
   rest mode, also Settings → System → Power Saving → Features Available in Rest Mode → *Stay Connected
   to the Internet* and *Enable Turning On PS5 from Network*.
2. **In the app**: *Set up a PS5*. Sign in to PSN on Sony's own page, choose your PS5, and enter the
   8-digit number that the PS5 shows under Settings → System → Remote Play → *Link Device*. Do this at home,
   once.
3. **Play.** A controller connected by Bluetooth works best; phones have one on the screen as well.

| Quality | Picture | Up to |
|---|---|---|
| Least | 720p, 60 fps | finds it by itself, about 1–2 Mbps |
| Saver | 1080p, 60 fps | 8 Mbps |
| Standard | 1080p, 60 fps | 15 Mbps |
| High | 1080p, 60 fps | whatever the line takes |

**L1 + R1 + OPTIONS** on the controller ends the game on the Fire TV, Android and iOS. On a computer it opens the
panel, F1 does too, and Esc stops; "Keys" on its first screen shows how to play with the keyboard.

On the Fire TV and Android, **L1 + R1 + CREATE** changes the quality while you play. On the Fire TV that's in the menu,
which Back on the remote opens too.

The Fire TV doesn't pass on the controller's touchpad. **CREATE** stands in for it there; hold it and move the right stick to
swipe. For the button's own use, screenshots and video, choose *Press CREATE* in the menu.

To leave the PS5 in rest mode as you stop, open the panel (on the Fire TV, the menu) and choose
*Put the PS5 in rest mode and stop*.

## When something doesn't work

- **No PS5 found.** Both have to be on the same network, and not on a guest network. Turn on the PS5: resting
  too deeply, it doesn't answer.
- **It says the console is in use.** Another device is connected, or a connection broke off. Wait three minutes.
  If it stays that way, restart the PS5.
- **It jerks.** Use 5 GHz Wi-Fi instead of 2.4 GHz, on the player's side too: here, that took lost data from
  about 2 % to none. Best of all is a cable to the PS5.
- **No picture on a computer.** Start it with `RP_SOFTWARE=1` in the environment: then it doesn't need the graphics card.
- **It doesn't connect from away.** Some networks don't let two devices reach each other directly. Try another one,
  or use a VPN to your home.
- **The number isn't accepted.** It changes each time that page is opened. The account that's signed in here
  has to be on that PS5.

Not there yet: rumble and touch on the Fire TV, motion controls, HDR, 4K and PS4.

## Privacy

Signing in happens on Sony's page: the app never sees your password. What it keeps, on the device
only, is your account's number, the keys to your console and, for playing from away, a key to call it.
Anyone who has those can use your console. Logs don't hold them.

## More

- [Building it](building.md) · [Contributing](../CONTRIBUTING.md) · [What it's made with](../THIRD-PARTY.md)
- [What measuring it taught us](findings/en.md): how high and how low the data can go, and our mistakes
- [How PS5 remote play works](protocol/en.md): the protocol, with pictures
- [Design](00-design.md) (Japanese)

## Thanks

The PS5's protocol was worked out by others, above all the people behind
[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) and
[chiaki-ng](https://github.com/streetpea/chiaki-ng). This is a new
implementation made by reading theirs: the tables of constants in
`core/src/ps5_tables.h` are taken from chiaki-ng, and its code made the values
the tests compare against. How to reach Vega's decoder was learned from
[moonlight-vegaos](https://github.com/Daniele-Villani/moonlight-vegaos).

Most of the code was written by an AI, Claude, directed and tested by a human.

## License

[AGPL-3.0](../LICENSE), with chiaki-ng's additional permission to link with
OpenSSL for the parts that come from it.

Not affiliated with, or approved by, Sony Interactive Entertainment or Amazon.
PlayStation and PS5 are trademarks of Sony Interactive Entertainment. It uses
the console in ways Sony doesn't officially support: use it at your own risk.
