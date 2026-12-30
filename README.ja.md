# open-remoteplay

一から書いた、オープンソースの PS5 リモートプレイです。Android アプリが動かない
**Vega OS の Fire TV Stick** で遊ぶために始めました。[English](README.md)

> まだ始まったばかりです。1軒の家の Fire TV Stick（Vega OS 2.1）1台で遊べています。
> すぐ入れられる配布版はまだありません。

- 1080p・60fps。HEVC / H.264 を、テレビ側の専用回路で復号
- 1コマの最初のデータが届いてから表示に渡すまで、約5〜19ミリ秒
- CPU は Fire TV Stick 全体の約1割
- データを12個に1個失っても 60fps を保つ
- Android では、家の外からも VPN やルーターの設定なしでつながる。PSN にサインインすれば、家の中に
  いなければ自動で切り替わる（携帯回線で確認。[しくみ](docs/protocol/ja.md#6-家の外からつなぐ)）
- 回線が細くなると、止まる前に画質を下げる。2 Mbps の回線でも約60fps（動きの少ない場面で測定）
- Bluetooth コントローラー、音、スタンバイからの起動（起動は未確認）

まだできないこと: Fire TV での振動、モーション操作、HDR、PS4、
Android 以外での、家の外からの接続。Fire TV でのスワイプは、
タッチパッドを押し込んだまま右スティックを動かします（実機では未確認）。

| 機種 | 状態 |
|---|---|
| Fire TV（Vega OS） | 遊べる |
| Linux | 映像を GPU（VAAPI）で復号して動く。試験は少しだけ |
| Windows、macOS | ビルドできる。PS5 につなぐのはまだ試していない |
| Android、Fire OS 7 以降 | Galaxy Note10+（60fps・約11ミリ秒）と Galaxy S26 Ultra で動く。ほかの機種では未確認 |
| iOS | 仮想の iPhone で開く。署名した版はなく、実機では未確認 |

## 使い方と作り

使い方の手順は [English の README](README.md#how-its-built)、作りと実測は
[設計](docs/00-design.md)にあります。

通信の仕様は、図つきの[PS5 リモートプレイのしくみ](docs/protocol/ja.md)で解説しています。

## 感謝

PS5 の通信の仕組みを解き明かしたのは、
[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) と
[chiaki-ng](https://github.com/streetpea/chiaki-ng) をはじめとする方々です。
これはその成果を読んで新しく書いたもので、`core/src/ps5_tables.h` の数値の表は
chiaki-ng から取り、試験の答え合わせにも chiaki-ng を使いました。Vega の復号器の使い方は
[moonlight-vegaos](https://github.com/Daniele-Villani/moonlight-vegaos) から学びました。

コードのほとんどは、人が方針を決めて実機で試し、AI の Claude が書きました。

## ライセンス

[AGPL-3.0](LICENSE)。chiaki-ng から取った部分には、OpenSSL とのリンクを認める追加の許可が付きます。

Sony Interactive Entertainment・Amazon とは関係のない非公式のソフトです。Sony が公式に
認めていない使い方なので、自分の責任で使ってください。
