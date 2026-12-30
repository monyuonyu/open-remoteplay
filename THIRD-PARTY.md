# What open-remoteplay is made with

open-remoteplay itself is [AGPL-3.0](LICENSE). Its source, for every version
that's given out, is at https://github.com/monyuonyu/open-remoteplay.
The full texts are in [LICENSES](LICENSES), which goes along with every package.

| Part | Used for | In | License |
|---|---|---|---|
| Tables in `core/src/ps5_tables.h`, from [chiaki-ng](https://github.com/streetpea/chiaki-ng) | the PS5's protocol | all | AGPL-3.0-only, with permission to link with OpenSSL: [text](LICENSES/AGPL-3.0-only-OpenSSL.txt) |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | encryption | all | Apache-2.0 (or GPL-2.0-or-later): [text](LICENSES/Apache-2.0.txt) |
| [Opus](https://opus-codec.org) | sound | all | BSD-3-Clause: [text](LICENSES/Opus-BSD-3-Clause.txt) |
| [SDL](https://libsdl.org) | window, sound, controllers | Windows, macOS, Linux | Zlib: [text](LICENSES/SDL-Zlib.txt) |
| [FFmpeg](https://ffmpeg.org) (libavcodec, libavutil, libswresample) | decoding pictures | Windows, macOS, Linux | LGPL, in `licenses/FFmpeg.txt` of each package. On Windows its DLLs come along, unchanged, from [BtbN's LGPL build](https://github.com/BtbN/FFmpeg-Builds), and can be replaced by your own. For macOS and Linux [tools/build_ffmpeg.sh](tools/build_ffmpeg.sh) builds it from its own source and it becomes part of the program: change it there and build again |
| [stb_truetype](https://github.com/nothings/stb) | drawing text | Windows, macOS, Linux | public domain or MIT, at the end of `third_party/stb/stb_truetype.h` |
| [React](https://react.dev) | the screens | Fire TV | MIT: [text](LICENSES/React-MIT.txt). React Native itself is part of Vega OS |
| [Kotlin](https://kotlinlang.org) standard library | the app | Android | Apache-2.0: [text](LICENSES/Apache-2.0.txt) |
| LLVM's libc++ | C++ standard library | Android | Apache-2.0 with LLVM exceptions: [text](https://llvm.org/LICENSE.txt) |

`tools/certs/comodo-rsa-dv.pem` and its copies in the apps are a certificate
authority's public certificate, which Sony's server leaves out of its answers.

Not used in the program, but learned from: Chiaki, chiaki-ng and
moonlight-vegaos; see the thanks in the [README](README.md).
