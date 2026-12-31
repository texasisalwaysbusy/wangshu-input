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

## 应用身份与本地校验 / Application identities and local checks

|构建|应用包及测试包|允许的语音路径|
|---|---|---|
|普通 Full| `org.wangshu.ime` 和 `org.wangshu.ime.test` |键盘只加载原 P。未安装本地包时保留原工具栏设备端识别路径。独立资产回放可指定 P 或 X。|
|打字预览| `org.wangshu.ime.typingpreview` 和 `org.wangshu.ime.typingpreview.test` |无语音运行库，不支持导入、准备、录音或资产回放。|
|隔离研发 Full| `org.wangshu.ime.xasrlab` 和 `org.wangshu.ime.xasrlab.test` |仅 X，禁用系统识别兜底。测试入口只允许下文指定的 X 资产回放，拒绝历史套件。|

[两套模型清单](voice-profiles.json)包含各自的上游来源、文件映射、长度、SHA-256、运行库和解码参数。核对原作者的[固定版本卡片](https://huggingface.co/GilgameshWind/X-ASR-zh-en/tree/689ff18c584d29910da37b6fe904db0c1489c9d1)及导出说明。X 的 NOTICE 明示仅限开发测试。模型、运行库与语料的许可和分发权限各自独立。未获得具体授权时不得把模型或测试资产随产品上传、安装或分发。

在仓库根使用已审查的工具。前两项只需 Python 3.11+，无需模型。其余命令仅适用于已批准的本地原件。变量分别代表两个原 ZIP、JDK 的 Java 可执行文件与全新的隔离临时目录。

```sh
python -I -B tools/check_voice_profiles.py
python -I -B tests/voice_profiles_test.py
python -I -B tools/check_voice_profiles.py --profile production --package "$P_ZIP"
python -I -B tools/check_voice_profiles.py --profile xasr-dev --package "$X_ZIP"
python -I -B tests/voice_archive_host_test.py "$JAVA" "$SCRATCH" "$P_ZIP" "$X_ZIP"
```

The package checker binds the exact rebuilt archives, including their distinct notices. The JVM test uses the app parser with no staging directory. It compiles synthetic contexts in scratch, streams the original archives, and never extracts or loads a model. A successful run establishes archive identity and parser behavior only. Ordinary Full retains its earlier four-component import contract.

## Android 研发构建 / Isolated Android lab build

推荐从仓库根使用同一构建入口。先核对已有离线 Gradle、SDK、NDK、签名配置与 ASR-only AAR。需要独立构建空间。下列命令只构建或检查，均不安装应用或导入模型。

```text
python -I -B tools/build_android.py --flavor full --dev-xasr --preflight
python -I -B tools/build_android.py --flavor full --dev-xasr assembleFullDebug assembleFullDebugAndroidTest lintFullDebug testFullDebugUnitTest
python -I -B tests/android_build_profiles_test.py
```

`--dev-xasr` 仅对完整版开放。预检回执中的 `expected_application_id` 只是预期包名，最终身份以产物核验为准。直接调用 Gradle 时，从 `android/` 执行等价的组装与 lint 命令。

```sh
gradle --offline --no-daemon -Pandroid.builder.sdkDownload=false -PwangshuDevXasr=1 :app:assembleFullDebug :app:assembleFullDebugAndroidTest :app:lintFullDebug
```

只有本次 Gradle 命令的项目参数 `-PwangshuDevXasr=1` 选择研发模式。该模式只构建 Full Debug，版本后缀为 `-xasr-dev`。普通构建省略该参数。两套 Full 使用相同的源码命名空间和相同的产物文件名，须按完整目录、包名、签名、版本及 APK SHA-256 区分。

- 研发主包为 `android/app/build/xasr-lab/outputs/apk/full/debug/app-full-debug.apk`。测试包位于同一 `outputs/apk/` 下的 `androidTest/full/debug/app-full-debug-androidTest.apk`。原生构建中间目录为 `android/app/.cxx/xasr-lab/`。
- 此应用独立于早期 `.xasrdev` 实验。不得继承旧测试、授权、数据或安装结论。两个普通版本与研发应用各自拥有设置、学习数据和权限。切回普通 P 需选择普通 Full，不能把 X 包导入普通应用。
- X 导入仅校验并保存完整语音包，四件、NOTICE 与原 ZIP 全部匹配后才提交到私有版本目录。导入不加载识别器或打开麦克风。P 与 X 在键盘发起语音后按需加载。模型准备中结束操作只提示尚未进入聆听，不提交文字或换行。取消或失焦不提示。
- 冷准备可能明显慢于 P。只在界面确认聆听后说话。对比须记录原始输出、首个非空预览对应的输入进度、实际等待时长与松手耗时。两种模型的补零时长均不计入录音时长。研发模式的质量与延迟仍须单独评测。

The lab build has separate app data and does not replace the ordinary IME. No model is bundled. Keep the original packages and rollback evidence. Never assume an installation, microphone grant or successful recording from a build or host check.

## Windows x64 与 x86 主机 / Host

在仓库根用已核验的本地 MinGW、Python 与隔离工作目录。下方变量仅表示本地已批准的输入或新的可执行文件输出。探针锁定 Sherpa-ONNX C API 1.13.4 及匹配的 ONNX Runtime 1.27.0 DLL。正式交付须另核[当前运行库](speech-dependencies.json)。不要将探针或实验库复制到输入法安装目录。

按目标位数分别编译，给两份探针使用不同的输出路径。每份可执行程序只认其编译目标对应的一对开发 DLL，加载前核 SHA-256，加载后核实际模块路径。位数取决于编译目标。64 位系统运行 32 位探针属于 x86 进程验证，无法代表纯 32 位设备。

Use a trusted toolchain and a fresh scratch output. The following shell variables stand for existing local inputs and a new probe executable. The first test checks the protocol and rejection paths without requiring a model. The replay example uses a generated second of silence. Set `$ARCH` to `x64` or `x86` for the matching compiler, executable and DLL directory.

```sh
g++ -std=c++17 -O2 -static -s -municode tools/speech_profile_probe.cpp -lbcrypt -lpsapi -o "$PROBE"
python -I -B tests/voice_profile_probe_test.py "$PROBE"
python -I -B tests/voice_profile_probe_test.py --replay "$PROBE" production android-stream silence-1s "$RUNTIME" "$ENCODER" "$DECODER" "$JOINER" "$TOKENS" --expect-arch "$ARCH"
```

新探针在 `LOAD3` 头末尾附带 `x64` 或 `x86`，解析后的字段为 `architecture`。`--expect-arch` 只核对回执，不选择运行库。旧 `LOAD` 和 `LOAD2` 回执没有位数字段，指定预期位数时会拒绝。应同时保留探针与两个 DLL 的 SHA-256 和 PE 目标架构记录。

New `LOAD3` receipts carry the probe architecture. `--expect-arch` rejects mismatched or untagged receipts without changing the runtime. Retain executable and DLL identities separately.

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

## 回放筛查 / Fixture checks

主机单段回放和 Android Full 测试分别记录 `pcmSha256`、`screen`、`status` 和 `accuracy`。原文及预览照常保留。没有样本身份的历史多段主机回执沿用旧格式。

|筛查 / Screen|输入 / Inputs|失败条件 / Failure|
|---|---|---|
|`negative-empty`|`silence-1s`、`synthetic-pulse`、`synthetic-tone`|解码器曾给出非空预览或终稿。撤回过的预览也计入。|
|`speech-present`|`public-zh`、`public-en`、`public-mixed`|终稿为空或仅含空白。只有预览也会失败。|

主机命令 `--replay` 已取得有效回执时，会先输出 JSON，再按筛查结果退出。通过为 0，失败为 1。进程错误、缺件或身份检查失败时不要从退出码推断已得到有效的语音结果。普通文件路径和带保护的流式路径分别记录。某条路径通过不得抵消另一条路径误出字。屏幕上看到的实际预览、松手落点、编辑器写入和用户选择均需另验。

The V2 CLI retains its JSON when a fixture check fails and exits with code 1. A missing valid receipt cannot establish a transcript. A nonblank result can still be wrong. The separate `accuracy` field stays `NOT_RUN` until a reference-based evaluation is performed. Negative fixture checks inspect decoder snapshots, not actual screen rendering.

以下命令只检查合成回执和离线诊断。第二项使用已核准的 JDK、项目 ASR-only AAR 和 Kotlin 2.2.21 标准库，在新目录中编译 Full 测试类。不加载识别模型或 JNI。

```sh
python -I -B tests/voice_trial_diagnostics_test.py
python -I -B tests/voice_replay_screen_test.py "$JAVA" "$NEW_SCRATCH" "$KOTLIN_STDLIB_JAR"
```

[开发诊断](../tools/voice_trial_diagnostics.py)接收已核准的样点或文字。首末快照中的英文位置指参考词序。重复词不能唯一定位时标出歧义。拼读连写只供独立比较，原始得分保持原样。低电平只描述输入信号，不能确定一次漏词的原因。

## 先核对要运行的两个 APK / Test entry and identity

本版测试 APK 要求显式的 `suite`，并要求提供已核准构建的两个 SHA-256。主包和测试包必须分别取自冻结清单。所有套件均使用下表的身份参数。未指定套件、参数不符、分包安装或无法读取原件时停止。包名、版本号、签名和测试 APK 摘要都不能单独确认实际主包。不要根据设备回传的未知摘要反向填写期望值。

|参数|取值|
|---|---|
|`mainApkSha256`|对应变体的主 APK，64 位小写十六进制|
|`testApkSha256`|同一变体配套的测试 APK，64 位小写十六进制|
|`suite`|只测身份时明确用 `apk-identity`，不传回放参数。要运行特定功能时写已批准的套件名|

测试入口分别从[被测与测试上下文](https://developer.android.com/reference/android/app/Instrumentation#getTargetContext())取得[主包文件和拆分信息](https://developer.android.com/reference/android/content/pm/ApplicationInfo#sourceDir)。只按系统提供的路径读取当前这对 APK。身份匹配会报告两个包名及实际摘要。单独查身份时，`functional=NOT_RUN` 表示尚未测功能。其他套件会在分发前单独发出身份回执。一次核对不保证下次运行仍是同一个版本。没有可核实的完整身份回执时，实测归属记 BLOCKED。

这项核对不能替代本地独立验签、权限和来源检查。即使只查身份，启动 instrumentation 也可能重启目标进程，须先确认设备归属、测试包、用户授权和可能影响。身份检查本身不会打开合成编辑器、读取学习库、访问剪贴板、录音或请求权限。旧套件各自的设置、数据和截图边界继续适用。请先核对应源码，禁止在私人输入环境执行。研发 X 在核对身份后仍仅允许绑定的资产回放。

All instrumentation suites require an explicit suite name and independently pinned, lower-case SHA-256 digests of the main and test APKs. Use `apk-identity` alone for an identity report. It does not run a functional suite. Device access and any subsequent operation require their own approval. Hash matching does not verify the signer or the authenticity of the supplied expectations.

## Android Full 专用测试 / Full-only instrumentation

使用独立的 [Full 测试源集](https://developer.android.com/studio/test/advanced-test-setup)。身份通过后，回放分支只使用测试 APK 内预先核准的固定 assets。不会读取目标应用模型目录、安装模型、申请权限或调用系统语音。正常检出的仓库没有这些资产，默认结果为 **BLOCKED**。禁止将模型、WAV 或带这些资产的测试 APK 提交到仓库或复制到正式产品。

The dedicated test branch uses the test APK's asset manager. A separately approved test package would need `voice-replay/<profile>/` with `encoder.onnx`, `decoder.onnx`, `joiner.onnx`, `tokens.txt`, plus `voice-replay/wav/<fixture>.wav` for a file fixture. The verifier checks the complete WAV digest, including its header. The test never accepts a filesystem path from the caller.

|测试参数 / Test argument|可接受值 / Allowed values|
|---|---|
|`suite`|`voice-profile-replay`|
|`replayProfile`|普通 Full 可选 `production` 或 `xasr-dev`，隔离研发版只接受 `xasr-dev`|
|`replayFlow`|`file` 或 `stream`|
|`replayInput`|上述六个标签之一 / one of the six fixture labels|

专用参数不完整、错误套件、基础打字预览、缺少资产、模型不匹配或解码器不可用均应中止。旧的 `voice`、`voice-readonly` 和 `voice-english-readonly` 用途不同，不能代替此验证。实际设备上的任何测试都需要先核对包身份、数据影响与授权。

## 读数 / Interpretation

- 主机按阶段记录 `beforePaddingSteps`、`afterPaddingSteps`、`afterFinishSteps` 与 `submittedTail`。以单声道 PCM 帧数除以 16 得到已送入音频毫秒。首显帧为 -1 表示未观察到预览。
- `raw` 保留解码原稿。主机 `windowsNumbers` 调用 Windows 数字格式器。Android 测试另列 `trimmed` 与 `numbers`。格式化结果不能用于替换原始识别分数。文件模式不产生预览。只有流式的 `finishMs` 适合观察模拟松手后的解码成本。
- Keep model creation, first preview audio position, elapsed inference, finalization time and peak process working set separate. Timings are milliseconds, working set is bytes. A completed test does not grade the transcript. Preserve references for a separate scorer and keep public audio, synthetic controls, live microphones and application-host evidence distinct.
