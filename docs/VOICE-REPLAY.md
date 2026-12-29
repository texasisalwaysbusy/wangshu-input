# 离线语音单段复核 / Offline speech replay

此工具供开发者用同一段公开或合成输入检查模型选择、送音顺序、尾部、预览和数字格式。文件回放不操作麦克风、输入框或系统设置。每次选择一种配置、一个输入和一条路径。项目不随工具分发语音样本或模型，缺件须记录为 **BLOCKED**。

Use one explicit profile, fixture and flow per invocation. These checks cover file input only. They do not establish microphone quality, editor delivery, device latency or release readiness. An unavailable asset or an identity mismatch blocks that run. There is no automatic model selection or substitution.

## 固定配置 / Profiles

|选择 / Profile|模型 / Model|类型 / Model type|补零样点 / Tail at 16 kHz|
|---|---|---|---:|
|`production`|[双语 Zipformer](voice-model-source.json)|`zipformer`|8,000|
|`xasr-dev`|[X-ASR 480 ms streaming zh-en punct INT8](https://k2-fsa.github.io/sherpa/onnx/x-asr/index.html)，仅开发对照| `zipformer2`|30,720|

两者都使用 16 kHz 单声道 PCM16、80 维特征、双 CPU 线程、四路 `modified_beam_search`，关闭自动端点。尾部只向解码器送零。X 的四个模型组件与正式模型独立，现有完整应用与正式 Windows 助手的模型选择保持原状。模型许可与发布授权须单独核对。

The fixed model hashes are in the [native probe](../tools/speech_profile_probe.cpp) and [Full test class](../android/app/src/androidTestFull/java/org/wangshu/ime/VoiceProfileReplay.java). Submit the encoder, decoder, joiner and matching token file together. The X configuration is a local experiment. Consult the [model card](https://huggingface.co/GilgameshWind/X-ASR-zh-en) and the export notice before using an approved local copy.

## Windows x64 主机 / Host

在仓库根用已核验的本地 MinGW、Python 与隔离工作目录。下方变量仅表示本地已批准的输入或新的可执行文件输出。探针锁定 Sherpa-ONNX C API 1.13.4 及匹配的 ONNX Runtime 1.27.0 DLL。正式交付须另核[当前运行库](speech-dependencies.json)。不要将探针或实验库复制到输入法安装目录。

Use a trusted toolchain and a fresh scratch output. The following shell variables stand for existing local inputs and a new probe executable. The first test checks the protocol and rejection paths without requiring a model. The replay example uses a generated second of silence.

```sh
g++ -std=c++17 -O2 -static -s -municode tools/speech_profile_probe.cpp -lbcrypt -lpsapi -o "$PROBE"
python -I -B tests/voice_profile_probe_test.py "$PROBE"
python -I -B tests/voice_profile_probe_test.py --replay "$PROBE" production android-stream silence-1s "$RUNTIME" "$ENCODER" "$DECODER" "$JOINER" "$TOKENS"
```

[回放入口](../tests/voice_profile_probe_test.py)的 `INPUTS` 定义六项输入及 PCM 帧数与哈希。`silence-1s` 在内存生成，禁止另给文件。其余五项为 `public-zh`、`public-en`、`public-mixed`、`synthetic-pulse`、`synthetic-tone`，须另给 `--wav "$APPROVED_WAV"`。测试不接受私人录音或任意新音源。

Only these six fixed inputs are accepted. For the five file fixtures also supply `--wav "$APPROVED_WAV"`. Reusing the same fixture across profiles keeps the PCM identical. Preserve the source and executable hashes, model/runtime identities, profile, flow, fixture, PCM digest, exit status and result together. A fresh attempt gets its own record.

|主机路径 / Host flow|原音与预览 / Input|解码顺序 / Decode order|
|---|---|---|
|`android-file`|一次提交整段，无预览 / whole file|音频与补零后标记结束，再统一解码 / drain after finish|
|`windows-file`|一次提交整段，无预览 / whole file|原音、补零、标记结束后各排空 / drain at each stage|
|`android-stream`|每 1,600 帧观察一次，共享音调保护 / guarded blocks|原音分块解码，补零后标记结束再排空。有效区不足 100 ms 时不送尾。|
|`guarded`|Windows 分块路径，共享音调保护 / guarded blocks|原音分块、补零、标记结束后各排空。|
|`raw`|无保护的 100 ms 对照 / unguarded reference|只作定位，按 Windows 分块次序解码。|

The Windows process models the submission order of both platforms using the same C API. It does not execute Android JNI. A nonempty unguarded negative control is a decoder observation, with no text submitted to an editor. The probe polls previews after each audio block. UI throttling, display and cancellation require separate verification.

## Android Full 专用测试 / Full-only instrumentation

使用独立的 [Full 测试源集](https://developer.android.com/studio/test/advanced-test-setup)。只读取测试 APK 内预先核准的固定 assets。不会读取目标应用模型目录、安装模型、申请权限或调用系统语音。正常检出的仓库没有这些资产，默认结果为 **BLOCKED**。禁止将模型、WAV 或带这些资产的测试 APK 提交到仓库或复制到正式产品。

The dedicated test branch uses the test APK's asset manager. A separately approved test package would need `voice-replay/<profile>/` with `encoder.onnx`, `decoder.onnx`, `joiner.onnx`, `tokens.txt`, plus `voice-replay/wav/<fixture>.wav` for a file fixture. The verifier checks the complete WAV digest, including its header. The test never accepts a filesystem path from the caller.

|测试参数 / Test argument|可接受值 / Allowed values|
|---|---|
|`suite`|`voice-profile-replay`|
|`replayProfile`|`production` 或 `xasr-dev`|
|`replayFlow`|`file` 或 `stream`|
|`replayInput`|上述六个标签之一 / one of the six fixture labels|

专用参数不完整、错误套件、基础打字预览、缺少资产、模型不匹配或解码器不可用均应中止。旧的 `voice`、`voice-readonly` 和 `voice-english-readonly` 用途不同，不能代替此验证。实际设备上的任何测试都需要先核对包身份、数据影响与授权。

## 读数 / Interpretation

- 主机按阶段记录 `beforePaddingSteps`、`afterPaddingSteps`、`afterFinishSteps` 与 `submittedTail`。以单声道 PCM 帧数除以 16 得到已送入音频毫秒。首显帧为 -1 表示未观察到预览。
- `raw` 保留解码原稿。主机 `windowsNumbers` 调用 Windows 数字格式器。Android 测试另列 `trimmed` 与 `numbers`。格式化结果不能用于替换原始识别分数。文件模式不产生预览。只有流式的 `finishMs` 适合观察模拟松手后的解码成本。
- Keep model creation, first preview audio position, elapsed inference, finalization time and peak process working set separate. Timings are milliseconds, working set is bytes. A completed test does not grade the transcript. Preserve references for a separate scorer and keep public audio, synthetic controls, live microphones and application-host evidence distinct.
