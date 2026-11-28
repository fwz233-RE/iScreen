# 「客服小祥」离线唤醒词训练

`train_wake.py` 在 WSL 上运行。训练用 TensorFlow CPU 和 SciPy，生成合成语料用 Sherpa-ONNX Fanchen-C。训练和 WAV 评分在本机完成。本文保留第四版「客服小祥」的实验记录。当前固件构建使用 SDK 的「小智同学」，自训模型源码不参与构建。

## 真人录音

每条录音存为单独的 16 kHz、单声道、16-bit PCM WAV。唤醒词前后各留一点环境声。用自然语速录「客服小祥」，覆盖平时使用的距离、音量和房间环境。负样本录「客服小强」「客户小祥」「客服小象」、日常对话及电脑播报。校准和测试录音使用独立说话人。

在录音目录创建 `recordings.csv`。路径相对于清单所在目录，同一个说话人必须始终使用同一个代号和分组。文件名和代号可自行指定。

```csv
path,speaker,split,label
train-wake-01.wav,p01,train,wake
train-near-01.wav,p01,train,negative
cal-wake-01.wav,p02,cal,wake
cal-near-01.wav,p02,cal,negative
test-wake-01.wav,p03,test,wake
test-near-01.wav,p03,test,negative
```

## 本机复测和重训

从项目根目录打开 WSL。下面使用已建立的训练环境和扩充语料训练出的第四版模型。

```bash
work=source/embedded/.build/wake-training
IFS= read -r wake_tf_env < "$work/tf-env-path"

python3 -I source/embedded/tools/train_wake.py evaluate "$work" \
  --tf-env "$wake_tf_env" \
  --model "$work/candidate-v4-expanded/kefu_xiaoxiang_int8.tflite" \
  --wav /path/to/recordings/*.wav --threshold 0.90

python3 -I source/embedded/tools/train_wake.py train "$work" \
  --tf-env "$wake_tf_env" --expand \
  --recordings /path/to/recordings/recordings.csv \
  --results "$work/candidate-with-recordings"
```

重训将录音和已有合成语料合并，分别报告真人及合成样本的命中和误触发。`evaluate` 输出文件名、最高唤醒得分和判定。试用固件的串口日志已记录板载麦克风推理，语音片段的处理耗时约 1.0–1.4 秒，采样期间轮播没有跳帧。电脑扬声器回放了三条目标词样本，日志未记录到唤醒。真人识别率待测。

## 扩充语料实验

`--expand` 使用扩充语料，合计覆盖 98 种合成音色。训练、校准、原测试和新增测试的音色互不重叠。`--pitch` 在声谱特征上增加相对音高及有声帧标记。

阈值 0.90 时，第三版在新增音色的原始合成片段上命中 10/50、误触发 3/140。第四版命中 20/50、误触发 0/140，在加入模拟噪声与声学扰动后命中 27/50、误触发 5/140。音高版在同一批片段上分别命中 23/50 和 28/50，误触发 4/140 和 6/140。第四版在原测试集的干净片段上仍误触发 7/84。用相同的 0.90 阈值要求两版都通过时，新增音色干净片段命中 15/50、误触发 0/140，原测试集干净片段仍误触发 6/84。

两版量化模型的 Softmax 都有分数饱和。改用量化模型的原始类别分差，并用校准集的最高负样本分差加一作为阈值时，音高版在新增音色干净片段上命中 10/50、误触发 0/140，在原测试集上命中 10/30、误触发 1/84。这个阈值仍有较多漏唤醒。

同一批新增音色的干净片段用电脑上的 Sherpa-ONNX 预训练中文识别器复测，命中 37/50、误触发 1/140。该结果仅作为电脑端对照。第四版已有板端试运行数据，两版的真人识别率均待测。发音完全相同的词，例如「客服小翔」，应视为同一个声学触发词。
