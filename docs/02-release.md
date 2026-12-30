# 公開できる、とは（最初の版 0.1.0 の条件）

どの機種でも、説明を読まずに「登録する → 遊ぶ → 終わる」ができること。機種ごとの違いは表に書いて隠さない。

## 全機種
- [ ] 日本語と英語。端末の言葉に合わせる。どちらでもなければ英語。
- [ ] 登録（PSN のサインインと8桁の番号）、つなぐ、起こす、失敗の理由と「もう一度」が画面だけでできる。
- [ ] 画質4つ（最小・節約・標準・高画質）。「最小」は Thrift で自動（`thrifty`・`enoughKbps` を覚える）。
- [ ] つなぐ途中の段階（Android の StepsView と同じ考え）。
- [ ] 落ちない。PS5 がいない・途中で切れる・電源が落ちる、で理由を出して戻れる。
- [ ] 鍵は端末の中だけ。記録にも、控えにも出さない。
- [ ] 自動の試験（CI）が全部合格。

## 配布
- [ ] 版の番号は1か所（`VERSION`）。
- [ ] 使っている部品とライセンスの一覧（`THIRD-PARTY.md`）を配布物に入れる。
- [ ] 配布物: Android（APK、いつも同じ鍵で署名）、Windows（zip）、macOS（zip、署名なしなら開き方を書く）、Linux（tar.gz）、Fire TV（vpkg、開発者モード用）、iOS（署名なしの ipa。各自で署名）。
- [ ] README に機種ごとの入れ方・使い方・困ったとき。
- [ ] 「実機で確かめたこと」と「まだのこと」を機種ごとに正直に書く。

## 言葉の決まり
| 日本語 | English |
|---|---|
| 遊ぶ | Play |
| 起動中 / スタンバイ・遊ぶと起こします / 家の中に見つかりません | On / Resting · playing wakes it / Not found at home |
| 画質: 最小 / 節約 / 標準 / 高画質 | Quality: Least / Saver / Standard / High |
| 遊べるぎりぎりまで、自動で減らし続けます | Keeps finding the least data that still plays |
| PS5 を登録する / 登録し直す | Set up a PS5 / Set up again |
| 外でも遊べるようにする | Play away from home, too |
| 家の中 / 外から / 混んでいます / 良好 | At home / From away / Busy / Good |
| 通信量をいつも小さく出す | Always show data use |
| もう一度 / 戻る / 隠す | Try again / Back / Hide |
| PS5 に出ている8桁の番号 | The 8-digit number on your PS5 |
