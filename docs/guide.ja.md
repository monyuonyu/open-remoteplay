[English](guide.md) | **日本語**

# open-remoteplay

PS5 を、別の画面で遊ぶためのアプリです。テレビにさすスティック、スマホ、タブレット、パソコンで動きます。
オープンソースで、一から書きました。[English](../README.md)

- **快適さがいちばん。** 最大 1080p・60fps。映像は端末の専用回路で復号します。
  回線が細くなると、止まる前に絵を簡単にします。
- **通信量が少ない。** 画質「最小」は、遊べるぎりぎりの量を自動で探し続けます。
  あるゲームで測ったときは、1時間あたり約 0.5 GB でした。
- **家でも外でも。** Android 版は、まず家の中で PS5 を探し、いなければインターネット越しに呼び出します。
  VPN も、ルーターの設定も要りません。
- **鍵はあなたの手元だけ。** PS5 の鍵は端末の外に出ません。私たちのサーバーは無く、何も集めません。

Android アプリが動かない **Vega OS の Fire TV Stick** でも遊べます。もともと、そのために始めました。

## 手に入れる

最初の版を準備中です。できたら [リリースのページ](https://github.com/monyuonyu/open-remoteplay/releases) に置きます。
まだ早い段階の版です。確かめたことと、まだのことは次のとおりです。

| 機種 | ファイル | 実機で | 外から |
|---|---|---|---|
| Android 8 以降、Fire OS 7 以降 | `…-android.apk` | Galaxy Note10+ と S26 Ultra。Fire OS の端末は未確認 | できる |
| Vega OS の Fire TV | `…-firetv.vpkg` | Fire TV Stick（Vega OS 2.1） | まだ |
| Linux | `…-linux-x64.tar.gz` | Ubuntu で少しだけ | まだ |
| Windows 10 以降 | `…-windows-x64.zip` | **PS5 とはまだ試していない** | まだ |
| macOS 12 以降（Apple シリコン） | `…-macos-arm64.zip` | **PS5 とはまだ試していない** | まだ |
| iOS 16 以降 | `…-ios-unsigned.ipa` | **仮想の iPhone だけ** | 作ったが未確認 |

試したら、[どうだったか教えてください](https://github.com/monyuonyu/open-remoteplay/issues)。

<details><summary><b>Android</b></summary>

端末で APK を開きます。Android に聞かれたら、ブラウザやファイル管理アプリからのインストールを許可してください。
</details>

<details><summary><b>Vega OS の Fire TV</b></summary>

Amazon のストアには無いので、パソコンから入れます。Amazon の道具と、無料の
[Amazon 開発者アカウント](https://developer.amazon.com) を使います。

1. パソコンに [Vega SDK](https://developer.amazon.com/docs/vega/latest/install-vega-sdk.html) を入れます。
2. Fire TV で「設定 → My Fire TV → バージョン情報」を開き、機種名の上で決定ボタンを7回押します。
   1つ戻って「開発者オプション → 開発者モード」を選ぶと、コードが出ます。
3. パソコンで `vega devmode login`、続けて `vega devmode enable-device --code 出たコード`。Fire TV が再起動します。
4. Fire TV の「開発者オプション → 接続モード」を TCP/IP（ポート 5555）にします。もう一度再起動します。
   番地は「バージョン情報 → ネットワーク」に出ています。
5. パソコンで:

       vega exec vda connect FireTVの番地:5555
       vega device install-app -d FireTVの番地:5555 --packagePath open-remoteplay-…-firetv.vpkg

6. 接続モードを USB に戻します。同じネットワークの他の人に、勝手に入れられないようにするためです。

ブラウザでサインインできないので、最初に **PSN のアカウント番号** を聞かれます。登録済みの Android 版の open-remoteplay で
見るか、パソコンで [tools/psn_account_id.py](../tools/psn_account_id.py) を動かして調べてください。
</details>

<details><summary><b>Windows</b></summary>

zip を展開して `open-remoteplay.exe` を開きます。署名が無いので、Windows に止められたら
「詳細情報 → 実行」を選びます。ファイアウォールに聞かれたら、プライベートネットワークを許可してください。
</details>

<details><summary><b>macOS</b></summary>

zip を展開してアプリを開きます。Apple の署名が無いので、初めは開けません。
「システム設定 → プライバシーとセキュリティ → このまま開く」を選びます。ローカルネットワーク上の機器を探すのも許可してください。
</details>

<details><summary><b>Linux</b></summary>

展開して `./open-remoteplay` を動かします。VA-API のライブラリ（Debian・Ubuntu では `libva2` と `libva-drm2`）と
curl、Ubuntu 24.04 と同じかより新しい環境が要ります。古い環境では[自分でビルド](building.md)してください。
</details>

<details><summary><b>iOS</b></summary>

署名していないファイルです。Sideloadly や AltStore などを使い、自分の Apple アカウントで署名するか、
Xcode で[ビルド](building.md)してください。無料のアカウントでは、1週間ごとに入れ直しが要ります。
</details>

## 遊ぶ

1. **PS5 で**「設定 → システム → リモートプレイ」の「リモートプレイを有効にする」をオンにします。
   スタンバイから起こすには「設定 → システム → 省電力 → レストモード中に使う機能」の「常にインターネットに接続」と
   「ネットワーク経由で PS5 の電源を入れる」もオンにします。
2. **アプリで**「PS5 を登録する」を選びます。ソニーのページで PSN にサインインし、PS5 を選んで、
   PS5 の「設定 → システム → リモートプレイ → 機器をリンク」に出る8桁の番号を入れます。
   家の中で、1回だけです。
3. **遊ぶ。** Bluetooth でつないだコントローラーがいちばん快適です。スマホでは画面のボタンでも遊べます。

| 画質 | 映像 | 上限 |
|---|---|---|
| 最小 | 720p・60fps | 自動で探す。約 1〜2 Mbps |
| 節約 | 1080p・60fps | 8 Mbps |
| 標準 | 1080p・60fps | 15 Mbps |
| 高画質 | 1080p・60fps | 回線に合わせる（Vega OS は 30 Mbps） |

コントローラーの **L1 + R1 + OPTIONS** で、Fire TV・Android・iOS では終わります。パソコンでは操作パネルが開きます
（F1 でも開きます。Esc で終わり）。
キーボードでの遊び方は、はじめの画面の「キーの割り当て」にあります。

操作パネル（Fire TV ではリモコンの「戻る」）の「PS5 をスタンバイにして終わる」を選ぶと、PS5 をスタンバイにしてから終わります。

## うまくいかないとき

- **PS5 が見つからない。** 同じネットワークにつないでください（ゲスト用の Wi-Fi は不可）。
  スタンバイ中に返事をしないことがあるので、PS5 の電源を入れてみてください。
- **「使用中」と出る。** 別の端末がつながっているか、前の接続が途中で切れています。3分ほど待ってください。
  続くようなら PS5 を再起動します。
- **カクつく。** 遊ぶ側の Wi-Fi を 2.4 GHz から 5 GHz に替えてみてください。私たちの環境では、それだけで
  約2% あった抜けが無くなりました。PS5 を有線でつなぐと、いちばん安定します。
- **パソコンで映像が出ない。** 環境変数 `RP_SOFTWARE=1` を付けて開くと、GPU を使わずに復号します。
- **外からつながらない。** 端末どうしが直接つながるのを許さない回線があります。別の回線か、家への VPN を試してください。
- **番号が通らない。** 番号は、画面を開くたびに変わります。また、サインインしたアカウントが、その PS5 に入っている必要があります。

まだできないこと: Fire TV での振動とタッチ操作、モーション操作、HDR、4K、PS4。

## プライバシー

サインインはソニーのページで行い、パスワードはアプリに渡りません。端末の中だけに残すのは、アカウントの番号と
PS5 の鍵、外から遊ぶときに PS5 を呼び出すための鍵です。これを持つ人は、あなたの PS5 を使えてしまいます。
記録（ログ）には出しません。

## もっと

- [ビルドのしかた](building.md)（英語）・[開発に加わる](../CONTRIBUTING.md)（英語）・[使っている部品](../THIRD-PARTY.md)（英語）
- [測って分かったこと](findings/ja.md): データはどこまで増やせて、どこまで減らせるか。間違えたことも
- [PS5 リモートプレイのしくみ](protocol/ja.md): 図つきの解説
- [設計](00-design.md)

## 感謝

PS5 の通信のしくみは、[Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) と
[chiaki-ng](https://github.com/streetpea/chiaki-ng) の方々をはじめ、先に調べた人たちが明らかにしました。
これは、それを読んで新しく書いたものです。`core/src/ps5_tables.h` の定数の表は chiaki-ng から写し、
試験で比べる値も chiaki-ng で作りました。Vega の復号回路の使い方は
[moonlight-vegaos](https://github.com/Daniele-Villani/moonlight-vegaos) から学びました。

コードの大部分は AI の Claude が書き、人が方針を決めて試しています。

## ライセンス

[AGPL-3.0](../LICENSE)。chiaki-ng から来た部分には、OpenSSL とのリンクを認める追加の許可が付きます。

ソニー・インタラクティブエンタテインメントや Amazon とは関係がなく、承認も受けていません。
PlayStation と PS5 は、ソニー・インタラクティブエンタテインメントの商標です。ソニーが公式には認めていない使い方なので、
自分の責任で使ってください。
