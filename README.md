# iScreen

mac mini / Windows 桌面副屏。一根 USB 数据线连接微雪 T5AI 1.75 英寸圆屏：日常轮播 166 件板载 Halftone 作品、支持「小智同学」语音交互，并在电脑显示器唤醒时展示经云端筛选的系统通知点阵卡片。

## 核心架构

- **单固件合流与统一显示调度**：T5AI 主固件集成 166 件 Halftone 动画与 `iScreenPhoto` 1.06 秒点阵变形通知卡（Codex、Claude Code、微信及通用通知图标 + 0–99 动态数字拼合 + 主机自定义点集 PSRAM 槽位）。由 `iscreen_ascii.c` 唯一持有 framebuffer、QSPI/DMA、QMI8658 重力旋转与亮度调度；弹卡或进入拍照演示模式时自动冻结并无缝恢复被暂停的艺术作品帧，轻点屏幕优先关闭当前卡片，语音激活期间自动暂缓弹卡。
- **提醒来源：操作系统通知**。Windows 使用原生 WinRT `UserNotificationListener`。macOS 提供基于辅助功能的通知转发（实验性）：只读取通知中心公开给辅助功能的节点，只有可读的新横幅或提醒会参与云端筛选；锁屏、息屏或未连接圆屏时不转发。两端共享通知去重、合并及规则处理。
- **纯云端 DeepSeek 一句话规则与在线语音**：不引入本地小模型或断网回退。通知一句话自然语言规则判断、16 kHz USB PCM 录音 ASR 转写与 TTS（`stella`）播报统一复用单个 DeepSeek API Key；云端超时或限流时直接跳过当次卡片且不阻塞 USB 心跳，规则修改即时递增版本号丢弃在途旧结果。USB 与 BaoCode 配对启动解耦，未配对 BaoCode 时通知卡片仍独立工作。
- **Material Design You 高分屏桌面端**：基于 `source/shared/ui/` 共享前端、动态色彩 Token 与 HCT / OKLCH 等感知色阶引擎，Windows 采用 `.NET 8` 单文件原生宿主 + `WebView2`（PerMonitorV2 物理像素高清渲染、Windows 11 DWM 原生圆角阴影、WinRT 通知监听与 DPAPI 本机凭据加密，托盘收起时自动挂起渲染内核），macOS 用 AppKit 管理窗口和菜单栏弹窗，通过 `WKWebView` 渲染同一套共享前端，凭据保存在 Keychain。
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

需要 macOS 13+、Xcode Command Line Tools 和带 `pip` 的 Python 3.9+。在项目根目录构建并打开设置窗口：

```sh
bash source/host/desktop/macos/build.sh --run
```

去掉 `--run` 只构建。生成的 `iScreen.app` 位于构建脚本旁的 `build` 目录；后续也可双击打开，或从菜单栏图标进入设置。更新前先从菜单栏退出旧版本。应用包内含 Python 后台代码与固定版本的 PySerial，不修改全局 Python；运行时仍需本机 Python 3.9+。

- 「工作模式」可在不配置账号或密钥的情况下启动本地 USB 服务和麦克风直通。语音助手、通知筛选和余额查询需要在「云端配对」保存 DeepSeek API Key；BaoCode 和 Dart 只用于语音助手，配对失败不会中断 USB 服务。
- 先在「工作模式」点击「辅助功能授权」，到系统设置勾选 iScreen；授权后应用会自动重启以加载新权限。macOS 没有独立的「通知访问」权限，辅助功能读取的是通知中心显示在屏幕上的横幅/提醒，因此锁屏、息屏或横幅已消失时不会读取。配置密钥后，只有在圆屏已连接、会话解锁时，新横幅的可见预览才会发送给 DeepSeek 筛选；未配置密钥时只读取来源和预览，不转发。设置里的最近通知记录会把实际读到的横幅保存在本机（最多 60 条，重启后仍在），但锁屏、息屏或应用未运行期间的通知无法补录。通知来源和预览以系统实际暴露的内容为准，不能保证覆盖所有应用和通知样式。
- 「外观系统」可选择登录时启动。系统批准登录项后，普通启动会尝试自动连接圆屏；`--settings` 打开的仍是手动设置模式。
- macOS 构建随附实验性的 **iScreen 麦克风**驱动，不会静默安装。应用首次激活时检测到未安装或需要更新，会直接请求一次系统管理员授权；也可在「工作模式」点击「自动启用驱动」重试。应用会显示已安装、未加载或已就绪状态，也可以继续手动执行 `sudo bash source/host/desktop/macos/VirtualMicDriver/install-driver.sh`。`--check` 只比较驱动内容版本、不改动系统。Core Audio 已识别该设备时会使用它。在 iScreen 选择「跟随屏幕自动切换」或「固定电脑麦克风」，再在录音或通话应用内选择当前显示的输入设备。息屏、锁屏、USB 断开或音频端点失效时会停止直通并回到小智唤醒。iScreen 不修改系统默认音频设备，也不刷写固件。
