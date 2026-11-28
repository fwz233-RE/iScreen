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

## 准备 BaoCode bridge

需要 Python 3、PySerial、Dart 和 BaoCode 的本机构建依赖。在本目录执行项目已有的准备脚本。

```sh
python prepare_baocode.py /path/to/baocode-checkout
dart pub get
```

工作区缺少 Dart 依赖时，worker 会尝试使用本机已有运行时的 package 配置。准备脚本支持使用固定版本的本地 BaoCode checkout。

## 桌面客户端

Windows 使用 `desktop/windows/iScreen.exe`。macOS 在 Mac 上执行 `desktop/macos/build.sh`，然后打开生成的 `iScreen.app`。

设置窗口包含以下内容。

- USB 设备发现和当前连接状态
- BaoCode 一次性配对链接
- DeepSeek API Key
- 是否启用板载「小智同学」唤醒

配对状态由桥接程序保存到当前用户的本地状态目录。DeepSeek API Key 只由桌面进程使用，不会写入固件或 USB 帧。

## USB 端口

worker 会发现 VID `0x1A86`、PID `0x55D2` 的 CH342 接口，并过滤描述中包含 `SERIAL-B` 的日志接口。运行通信使用当次发现到的通信接口和 921600 波特率。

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
