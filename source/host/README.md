# iScreen 桌面语音桥

桌面端通过 USB 接收圆屏录音，把语音交给 DeepSeek 转写，再把文字发送给已配对的 BaoCode Bot。BaoCode 回复通过 DeepSeek 合成为语音，并从电脑默认扬声器播放。

设备上的「小智同学」唤醒检测独立运行。待机音频不会离开设备。轻点屏幕可以绕过语音唤醒开始一轮对话，聆听或思考时轻点可以取消。

## 运行链路

```text
圆屏麦克风
    ↓ USB UART 921600 8N1
desktop_worker.py
    ├── DeepSeek ASR
    ├── BaoCode bridge
    └── DeepSeek TTS → 电脑扬声器
```

圆屏和电脑之间不需要同一个 Wi-Fi，也不需要设备端 IP、TLS 证书、设备令牌或 HTTP 监听端口。电脑本身仍需联网访问 DeepSeek 和 BaoCode。

## 构建 BaoCode bridge

发布给用户的 macOS 应用会把 BaoCode bridge 和它需要的原生传输库打进应用包，运行时不需要另装 Dart，也不需要 BaoCode 源码 checkout。桥接依赖固定在 BaoCode revision `d759d8c6315542a58528abc927310e5c31274d7f`；构建机需要 Xcode Command Line Tools、Python 3、Dart 3.13.4 和该 revision 的本地 checkout。构建脚本不会自动下载或安装这些依赖。

先用固定版本的 Dart SDK 和本地 checkout 构建一个新的 bridge 目录，再构建 app：

```sh
python3 -I desktop/macos/build-bridge.py \
  --dart /path/to/dart-sdk/bin/dart \
  --baocode-source /path/to/baocode-d759d8c \
  --baocode-license /path/to/baocode/LICENSE \
  --transport /path/to/bao_iroh \
  --output /tmp/iscreen-bridge
ISCREEN_BRIDGE_BUNDLE=/tmp/iscreen-bridge \
  bash desktop/macos/build.sh /tmp/iscreen-app
```

`--transport` 必须是与 pinned Dart FFI 声明 ABI 兼容的 macOS `bao_iroh` 动态库；构建会记录 SHA-256、Dart 版本和依赖锁文件到 app 内 `Contents/Resources/bridge/licenses/`，并在构建前后执行无网络的 bridge self-check。不要把临时 checkout、API key 或配对链接放进应用包。

Windows 仍可使用本机 Dart/项目准备脚本的开发模式；macOS worker 在缺少内置 bridge 时会明确报错，而不会把“请安装 Dart”伪装成可用的配对功能。

## 桌面客户端

Windows 使用 `desktop/windows/iScreen.exe`。macOS 13+ 在本目录执行 `bash desktop/macos/build.sh --run`，直接打开菜单栏客户端的设置窗口。两端的主窗口与快捷弹窗使用同一套共享前端。macOS 构建需要 Xcode Command Line Tools 和带 `pip` 的 Python 3.9+，PySerial 随应用包构建。macOS 的 USB 串口枚举和麦克风直通无需配对或填写 API Key；使用语音助手和通知筛选需要在「云端配对」保存 DeepSeek API Key。

设置窗口包含以下内容。

- USB 设备发现和当前连接状态
- BaoCode 一次性配对链接
- DeepSeek API Key 和账户余额
- 通知来源、自然语言筛选规则和最近通知记录
- 登录时启动、外观以及后台内存清理
- 两端都支持圆屏麦克风直通及自动切换；macOS 默认使用板载「小智同学」唤醒，直通需要 Core Audio 识别可用端点

macOS 通知读取是实验功能。macOS 没有独立的「通知访问」权限，读取其他应用的通知必须使用辅助功能遍历通知中心；因此先在系统设置勾选当前 iScreen 副本，应用会在当前进程内检查权限；如果系统设置已勾选但当前进程仍未确认，设置页只提供用户主动触发的安全重启，不会自动创建新进程。辅助功能只能看到当时显示在屏幕上的横幅/提醒，锁屏、息屏、横幅已消失或通知样式不暴露辅助功能节点时都读不到。设置里的最近通知记录会把实际读到的横幅保存在本机 UserDefaults（最多 60 条，重启后仍在），但锁屏、息屏或应用未运行期间的通知无法补录。配置 DeepSeek 密钥后，圆屏连接且会话解锁时，可访问的新横幅预览会交给 DeepSeek 筛选。未配置密钥时只读取来源和预览，不转发。读取器会同时检查通知卡片的子节点、父节点、`AXStackingIdentifier`、`AXAttributedDescription` 和图标说明，尽量还原 Sequoia 上的来源与内容。能解析到应用时，圆屏卡片和设置里的来源/记录列表优先使用该应用图标的点阵与主色；无法解析时回退到程序生成的图标。

配对状态由桥接程序保存到当前用户的本地状态目录。DeepSeek API Key 只由桌面进程使用，不会写入固件或 USB 帧。macOS 端每次启动最多读取一次钥匙串；钥匙串访问仍由系统授权策略决定，不能保证选择「始终允许」后就永远不再询问。

### macOS 签名与固定安装位置

`desktop/macos/build.sh` 使用 `ISCREEN_CODESIGN_IDENTITY` 指定签名身份；未设置或为空时默认 `-`（ad-hoc），并输出警告。脚本使用同一身份依次签署复制进 app 的 bridge 动态库、bridge 可执行文件、麦克风 helper、随包 HAL 驱动和最外层 app；bridge 可执行文件已有的 entitlements 和签名 flags 会保留。独立驱动构建脚本仍使用 ad-hoc，app 构建只重新签署它生成的随包副本，不会安装驱动，也不会修改 bridge 输入目录。

需要跨重建保持可信身份时，必须使用本机钥匙串中实际可用、长期复用的真实代码签名身份及其私钥（例如自己的 Apple Development 或 Developer ID Application 身份），不能用 ad-hoc 或仅保持相同 bundle identifier 代替。可先只读检查可用身份：

```sh
security find-identity -v -p codesigning
# 将占位内容替换为上一步列出的真实身份名称或 SHA-1；不是创建证书的命令。
ISCREEN_CODESIGN_IDENTITY='<实际可用的签名身份名称或 SHA-1>' \
  ISCREEN_BRIDGE_BUNDLE=/tmp/iscreen-bridge \
  bash desktop/macos/build.sh /tmp/iscreen-app
```

建议构建完成后始终将应用放在固定位置 `/Applications/iScreen.app`，退出旧副本，只从该位置启动并授予辅助功能/钥匙串访问；不要交替运行仓库 build 目录、临时目录或其他路径下的副本。构建脚本不会自动把应用安装到 `/Applications`；不传 `--run` 就不会启动应用。

Ad-hoc 构建适合开发测试，但代码变化后 TCC（包括辅助功能）及钥匙串授权可能失效或再次询问，固定路径本身不能解决签名身份不稳定。真实稳定身份和固定路径是推荐前提，不是权限持久性的保证，也不等于完成 notarization。本机本次检查为 `0 valid identities found`，因此尚未验证真实身份签名，也没有证据表明重建后的权限稳定问题已解决；此更改不创建证书、不重置 TCC，也不自动迁移已有授权。

### macOS 麦克风直通

构建会把实验性的 `iScreenVirtualMic.driver` 和安装脚本放进应用包的 `Contents/Resources/mic/`。构建和普通启动都不会写入系统 HAL 目录或重启 Core Audio。

应用首次激活时会比较随包驱动与已安装副本；需要安装或更新时直接请求一次系统管理员授权，随后脚本校验驱动签名、保留旧副本、复制到 HAL 目录并重启 Core Audio，再等待系统列出「iScreen 麦克风」。也可在「工作模式」点击「自动启用驱动」重试。应用会显示未安装、已安装未加载或已就绪状态；不会静默安装。

也可以继续在项目根目录手动执行；`--check` 只比较版本和已安装副本，不需要管理员权限。

```sh
bash source/host/desktop/macos/VirtualMicDriver/install-driver.sh --check
sudo bash source/host/desktop/macos/VirtualMicDriver/install-driver.sh
```

设置里的内存行现在显示桌面端与 worker 的实际常驻内存及应用图标缓存数量；「释放内存」会同时回收桌面端缓存并向后台发送清理命令，关闭设置窗口时也会释放界面资源。

已在 Apple Silicon Mac mini（macOS 15.3.1）验证实体圆屏经 USB 和第一方驱动录入 FFmpeg（AVFoundation）：显式选择「iScreen 麦克风」，得到约 4.51 秒非静音采样。此结果不代表 QuickTime、通话应用或其他 macOS 版本已通过验证。

Core Audio 能识别第一方驱动时，会直通到「iScreen 麦克风」。启动服务并选择自动切换或固定电脑麦克风后，在通话或录音软件内显式选择界面显示的输入。圆屏需通过 IS2 声明直通能力。音频只在本机路由，不会因直通发送到 DeepSeek；不会切换默认输入或扬声器。选择小智唤醒、锁屏、息屏、USB 断开或端点丢失会停止直通。

## USB 端口

worker 会发现 VID `0x1A86`、PID `0x55D2` 的 CH342 接口。Windows 过滤 `SERIAL-B` 日志接口，macOS 用 IOKit 识别 CDC-ACM 数据接口 1，只选择 UART A 的 callout 端口。运行通信使用当次发现到的端口和 921600 波特率。

不要把旧日志里的 COM 编号写入脚本。每次刷写或重新插拔后先重新枚举。刷写、桌面 worker 和串口监视器不能同时占用同一个接口。

可以只检查当前设备枚举结果。

```sh
python desktop_worker.py --discover
```

返回的 `paired` 只表示本机存在 BaoCode 配对状态文件。真实运行还需要 bridge 报告 `voice-ready`，并完成 USB HELLO、READY 握手。

## 设备协议

帧头使用小端字段，包含魔数 `IS2\0`、类型、保留字段、负载长度和序号。CRC32 覆盖帧头中魔数之后的字段以及负载。音频使用 16 kHz、16 bit、单声道 PCM，每个音频负载最多 640 字节。

电脑发送 HELLO，设备回复 READY。设备发送 START 后连续发送 CHUNK，停顿达到设备端规则后发送 END。触摸取消或连接中断发送 CANCEL。电脑在调用 ASR 之前检查 CRC、音频格式、容量和序号，错误帧或缺帧会丢弃整轮录音。

桌面状态帧包括识别中、等待 BaoCode、电脑播报、完成、没有语音和错误。状态只用于控制屏幕亮度和桌面提示，动画轮播由固件独立完成。

## 本地回归

当前协议已经用模拟串口完成以下检查。

- 超过 10 秒的 11 秒 PCM 流从 START 到 END 保持完整，并进入一次 ASR。
- 损坏 CRC 的帧被丢弃，后续有效帧仍可重新同步。
- 缺失序号在 ASR 前被拒绝并返回错误状态。
- 取消帧在 ASR 前结束本轮，未调用转写。

这些测试不等同于真实串口吞吐、设备麦克风录音、DeepSeek、BaoCode 或电脑扬声器的端到端验证。
