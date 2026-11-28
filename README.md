# iScreen

mac mini / Windows 桌面副屏。一根 USB 数据线连接微雪 T5AI 1.75 英寸圆屏：日常轮播 166 件板载 Halftone 作品、支持「小智同学」语音交互，并在电脑显示器唤醒时展示经云端筛选的系统通知点阵卡片。

## 核心架构

- **单固件合流与统一显示调度**：T5AI 主固件集成 166 件 Halftone 动画与 `iScreenPhoto` 1.06 秒点阵变形通知卡（Codex、Claude Code、微信及通用通知图标 + 0–99 动态数字拼合 + 主机自定义点集 PSRAM 槽位）。由 `iscreen_ascii.c` 唯一持有 framebuffer、QSPI/DMA、QMI8658 重力旋转与亮度调度；弹卡或进入拍照演示模式时自动冻结并无缝恢复被暂停的艺术作品帧，轻点屏幕优先关闭当前卡片，语音激活期间自动暂缓弹卡。
- **唯一提醒来源：扫描操作系统通知列表**：不接入任何第三方应用私有 Hook。Windows 使用原生 WinRT `UserNotificationListener`（附 `AppxManifest.xml` 与 `register-sparse-msix.ps1`），macOS 使用辅助功能 `AXUIElement` / `AXObserver` 只读扫描 `NotificationCenter`，经滑动快照差分、突发窗口合并、`A → A → B → A` 会话切换去重以及息屏/锁屏自动停发后进入筛选。
- **纯云端 DeepSeek 一句话规则与在线语音**：不引入本地小模型或断网回退。通知一句话自然语言规则判断、16 kHz USB PCM 录音 ASR 转写与 TTS（`stella`）播报统一复用单个 DeepSeek API Key；云端超时或限流时直接跳过当次卡片且不阻塞 USB 心跳，规则修改即时递增版本号丢弃在途旧结果。USB 与 BaoCode 配对启动解耦，未配对 BaoCode 时通知卡片仍独立工作。
- **Material Design You 高分屏桌面端**：基于 `source/shared/ui/` 共享前端、动态色彩 Token 与 HCT / OKLCH 等感知色阶引擎，Windows 采用 `.NET 8` 单文件原生宿主 + `WebView2`（PerMonitorV2 物理像素高清渲染、Windows 11 DWM 原生圆角阴影、WinRT 通知监听与 DPAPI 本机凭据加密，托盘收起时自动挂起渲染内核），macOS 采用原生 AppKit `NSPopover` + Keychain。
- **主屏感知双模式自动切换（内置 `iScreen Microphone` ⇄ 小智同学唤醒）**：Windows 客户端单文件内嵌微软 WHQL 签名的 `usbip2` 驱动与标准 UAC 2.0 纯录音麦克风服务（`IScreenAudio`，不含扬声器端点，绝不篡改系统默认扬声器），首次运行自动完成一次性管理员注册后，USB 圆屏即插即现原生 `iScreen Microphone` 系统录音输入；无需下载或安装 VB-CABLE 等任何第三方软件。支持「跟随主屏幕亮灭自动切换」与手动固定切换：主屏点亮解锁时自动关闭板载「小智同学」唤醒防误触，将圆屏 16 kHz 麦克风实时重采样直通系统麦克风；主屏关闭或锁屏时自动释放麦克风流并毫秒级重装填板载「小智同学」离线唤醒词。

## 目录结构

```text
iScreen/
├── .tuyaopen/              # IDE 与架构元数据
├── photo-icons/            # 点阵图标与转场设计稿基线
├── source/
│   ├── embedded/           # T5AI 合流主固件（艺术轮播 + 点阵通知卡 + 语音 + 虚拟麦）
│   ├── host/               # USB IS2 v2、系统通知扫描差分、云端 DeepSeek 规则、虚拟麦克风与双端宿主
│   ├── shared/ui/          # Material Design 3 (Material You) 动态取色与设计 Token
│   └── miniapp/            # 可选面板
├── tuyaopen.project.ini
└── README.md
```

## 构建与验证

### 1. 固件构建

```powershell
.\.tuyaopen\ide\bin\tuyaopen-cli.cmd firmware build --project-root . --json
```

最新合流构建报告：AP Flash 使用 `89.40%`（`3204 KB / 3584 KB`），RAM 使用 `23.18%`，OTA 压缩镜像 `2928.4 KiB / 2940.0 KiB`（剩余 `11.6 KiB`）。刷写前必须重新枚举下载串口并退出桌面客户端。

### 2. Windows 桌面端构建

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File source\host\desktop\windows\build.ps1
```

直接双击运行生成的单文件 `source\host\desktop\windows\iScreen.exe`。若系统环境对未打包程序限制 `UserNotificationListener`，可执行 `source\host\desktop\windows\register-sparse-msix.ps1` 注册外部位置包标识，并在「Windows 设置 → 隐私和安全性 → 通知」开启通知访问。

### 3. macOS 桌面端构建

在 macOS（13+，已安装 Xcode Command Line Tools）执行：

```sh
bash source/host/desktop/macos/build.sh
```

首次运行在设置窗口点击授权「系统设置 → 隐私与安全性 → 辅助功能」以允许只读扫描通知中心列表。
