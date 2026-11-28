# iScreen 点阵通知拍照固件

适配微雪 T5AI 1.75 寸圆形 AMOLED（466 × 466）。USB 供电后，圆屏以 100% 亮度循环展示四条预设通知，一圈约 35 秒。[微信变形动图](concepts/dot-morph/wechat.gif) · [四张文字定格](concepts/dot-morph/layouts.png) · [完整轮播](carousel.gif) · [0.3.0 烧录镜像](firmware/iScreenPhoto_QIO_0.3.0.bin)

## 动效与排版

图标停稳后，同一批圆点用 1.06 秒沿弧线排成文字。固件内置每个点的起点、落点、笔画粗细和到达时刻。微信前景的小气泡变成左侧绿色数字「3」，后景大气泡排成右侧的「位联系人」「发来新消息」两行。

- Codex 完成通知用小字「您的所有任务」引出大字「已完成」。
- Codex 额度通知分三层显示「您的 5 小时额度」「已用尽」「还有 3 个任务待完成」。
- Claude Code 把「有一个任务」「已完成」沿同一条左边线对齐。结果使用吉祥物的橘色。
- 微信把数量、对象和消息分别排在左侧、右上和右下，读作「3 位联系人发来新消息」。

轻点跳到下一条的图标。长按定格，再长按继续。短消息停留 4.4 秒，额度提醒停留 6.4 秒。图标、运动轨迹和字形一起随重力调平。[图标来源](art/SOURCES.txt) · [中文字库来源](art/CAPTION_SOURCES.txt)

## 构建与预览

保留本目录在 iScreen 仓库中的位置，构建会复用主工程的触控启动和重力调平模块。TuyaOpen IDE 可直接打开本工程构建，也可以运行下面的命令。

```sh
tuyaopen-cli firmware build --project-root /absolute/path/to/iScreen/photo-icons --timeout 1800 --json
```

排版、字号、字距和轨迹的源数据在 [generate_morph.py](art/generate_morph.py)。调整后，用装有 NumPy 和 Pillow 的 Python 运行 `python -I art/generate_morph.py --font /path/to/NotoSansSC-VF.ttf`，即可重新生成轨迹表。

在有 C 编译器和 Pillow 的 Linux、WSL 或 macOS 上运行 `python3 -I tools/preview.py`，可使用固件的渲染代码生成动图和定格图，检查转场首尾连续性及旋转后的圆屏边界。
