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

最初の版を準備中です。できたら[リリースのページ](https://github.com/monyuonyu/open-remoteplay/releases)に置きます。
**本物の PS5 で確かめたのは Android・Fire TV・Linux です。Windows・macOS・iPhone はまだです。**

[入れ方・遊び方・困ったとき](docs/guide.ja.md)・[測って分かったこと](docs/findings/ja.md)・[しくみ](docs/protocol/ja.md)・[ビルド](docs/building.md)（英語）

## 感謝

PS5 の通信のしくみは、[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) と [chiaki-ng](https://github.com/streetpea/chiaki-ng) の方々が明らかにしたものです。
コードの大部分は AI の Claude が書き、人が方針を決めて試しています。

[AGPL-3.0](LICENSE)。ソニー・インタラクティブエンタテインメントや Amazon とは関係がありません。自分の責任で使ってください。
