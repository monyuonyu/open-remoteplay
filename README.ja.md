[English](README.md) | **日本語** | [简体中文](README.zh-CN.md)

# open-remoteplay

PS5 を、別の画面で遊ぶためのアプリです。Android・Fire TV・Windows・macOS・Linux・iPhone 用があります。オープンソースで、一から書きました。

![はじめの画面](docs/images/home-ja.jpg)

- 快適さがいちばん。最大 1080p・60fps を、端末の専用回路で復号
- 通信量も減らせる。あるゲームでは 1 時間に約 0.5 GB
- 外からも、VPN なしで遊べる（Android）
- PS5 の鍵は、端末の外に出ない

Android アプリが動かない、Vega OS の Fire TV Stick でも動きます。

## 使う

| | ダウンロード | 入れ方 | 本物の PS5 で |
|---|---|---|---|
| **Android** 8 以降（スマホ・タブレット・テレビ） | [apk](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-android.apk) | [Android](docs/guide.ja.md#android) | ✅ たくさん遊んだ |
| **Fire TV**（Fire OS 7 以降） | [apk](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-android.apk) | [Android と同じ](docs/guide.ja.md#android) | まだ |
| **Fire TV**（Vega OS） | [vpkg](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-firetv.vpkg) | [Fire TV](docs/guide.ja.md#vega-os-の-fire-tv) | ✅ 遊べた |
| **Windows** 10 以降 | [zip](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-windows-x64.zip) | [Windows](docs/guide.ja.md#windows) | ✅ 映像と音（60fps）、起こす・スタンバイにする |
| **macOS** 12 以降（Apple シリコン） | [zip](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-macos-arm64.zip) | [macOS](docs/guide.ja.md#macos) | まだ |
| **Linux** x64（Ubuntu 24.04 と同じかより新しい） | [tar.gz](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-linux-x64.tar.gz) | [Linux](docs/guide.ja.md#linux) | 少しだけ |
| **iPhone・iPad**（iOS 16 以降） | [ipa](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-ios-unsigned.ipa) | [iOS](docs/guide.ja.md#ios) | まだ |

**まだ早い段階の版（0.1.0）です。** 全部のファイルと照合用の値は[リリースのページ](https://github.com/monyuonyu/open-remoteplay/releases)にあります。[自分でビルド](docs/building.md)（英語）もできます。

入れたら「PS5 を登録する」を選び、ソニーのページで PSN にサインインして、PS5 に出る番号を入れます。あとは「遊ぶ」だけです。

[遊び方・困ったとき](docs/guide.ja.md#遊ぶ)・[測って分かったこと](docs/findings/ja.md)・[しくみ](docs/protocol/ja.md)・[ビルド](docs/building.md)（英語）

## 感謝

PS5 の通信のしくみは、[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) と [chiaki-ng](https://github.com/streetpea/chiaki-ng) の方々が明らかにしたものです。
コードの大部分は AI の Claude が書き、人が方針を決めて試しています。

[AGPL-3.0](LICENSE)。ソニー・インタラクティブエンタテインメントや Amazon とは関係がありません。自分の責任で使ってください。
