[English](README.md) | [日本語](README.ja.md) | **简体中文**

# open-remoteplay

在其他屏幕上玩 PS5：支持 Android、Fire TV、Windows、macOS、Linux 和 iPhone。开源，从零编写。

![首页](docs/images/home-en.jpg)

- 流畅优先：最高 1080p、60 fps，由设备的硬件解码
- 也可以节省流量：某款游戏每小时约 0.5 GB
- 在外面无需 VPN 也能玩（Android）
- PS5 的密钥只保存在您的设备上

也能在无法运行 Android 应用的 Vega OS 版 Fire TV Stick 上使用。

## 使用

| | 下载 | 安装方法（英语） | 真实 PS5 上的验证 |
|---|---|---|---|
| **Android** 8 以上（手机、平板、电视） | [apk](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-android.apk) | [Android](docs/guide.md#android) | ✅ 长时间游玩 |
| **Fire TV**（Fire OS 7 以上） | [apk](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-android.apk) | [与 Android 相同](docs/guide.md#android) | 尚未 |
| **Fire TV**（Vega OS） | [vpkg](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-firetv.vpkg) | [Fire TV](docs/guide.md#fire-tv-with-vega-os) | ✅ 已游玩 |
| **Windows** 10 以上 | [zip](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-windows-x64.zip) | [Windows](docs/guide.md#windows) | ✅ 60fps 画面和声音，唤醒与待机 |
| **macOS** 12 以上（Apple 芯片） | [zip](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-macos-arm64.zip) | [macOS](docs/guide.md#macos) | 尚未 |
| **Linux** x64（Ubuntu 24.04 或更新） | [tar.gz](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-linux-x64.tar.gz) | [Linux](docs/guide.md#linux) | 少量 |
| **iPhone、iPad**（iOS 16 以上） | [ipa](https://github.com/monyuonyu/open-remoteplay/releases/download/v0.1.0/open-remoteplay-0.1.0-ios-unsigned.ipa) | [iOS](docs/guide.md#ios) | 尚未 |

**这是早期版本（0.1.0）。** 所有文件和校验值都在[发布页面](https://github.com/monyuonyu/open-remoteplay/releases)。也可以[自行构建](docs/building.md)（英语）。

安装后选择“设置 PS5”，在索尼的页面登录 PSN，再输入 PS5 上显示的数字，然后点“开始游玩”即可。

[使用和疑难解答](docs/guide.md#play)（英语）·[测量结果](docs/findings/en.md)（英语）·[工作原理](docs/protocol/en.md)（英语）

## 致谢

PS5 的通信协议由 [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) 和 [chiaki-ng](https://github.com/streetpea/chiaki-ng) 的开发者们解析。
大部分代码由 AI（Claude）编写，由人决定方向并进行测试。

[AGPL-3.0](LICENSE)。与索尼互动娱乐和 Amazon 无关，使用风险自负。
