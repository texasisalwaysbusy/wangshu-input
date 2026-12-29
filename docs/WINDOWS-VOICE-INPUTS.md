# Windows 离线语音清单的输入 / Windows voice companion inputs

[清单生成器](../tools/derive_windows_voice_lock.py)为已经核对的 Windows 双架构二进制基包生成一个独立的 `wangshu-windows-dual-voice` 清单。它从原始本地输入读取证据，输出一个小 JSON。请保留原包、构建回执、上游归档和许可文件。工具不接受待安装目录为来源。

The generator reads a pinned binary base ZIP, original x86 helper evidence, both local upstream releases and the production model ZIP. It writes metadata only. There is no extraction to disk, download, process launch, DLL loading, model import, registration or installation. Missing real inputs leave actual bundle verification **BLOCKED**.

## 准备输入 / Reviewed inputs

Use the same trusted checkout and Python 3.11 or newer. Keep inputs read-only throughout the operation. Obtain the three external hashes independently from the reviewed build and handoff records. A digest computed from an unverified staged tree would make the check circular.

|输入 / Input|核验 / Binding|
|---|---|
|二进制基包|原始 `wangshu-ime-windows-personal-dev.zip` 与配套的 `artifact.json`，两者的 SHA-256 均取自独立复核记录。调用[原基包工具](../tools/verify_windows_package.py)验证成员、CRC 和 PE，从包内读取生产构建凭据与 x64 助手。源码候选或合成回执不适用。|
|独立 x86 助手|原构建目录的 `voice-helper-source-attestation.json` 及同级 `wangshu-voice-helper.exe`。用外部复核过的回执哈希锁定文件，核对助手的 PE 头和摘要。两次构建均须来自当前源码集合，x86 编译器摘要相同，助手编译命令符合[当前构建器](../tools/build_windows_personal.py)。不重新运行编译器。|
|x64 与 x86 运行库|[共享锁](speech-dependencies.json)和[独立 x86 补充锁](windows-speech-x86.json)绑定两个不同的[上游发布归档](https://github.com/k2-fsa/sherpa-onnx/releases/tag/v1.13.6)。仅接受这两份原始 `.tar.bz2` 文件。开发回放 DLL、AAR、旧版本以及散装 DLL 均不可替代。|
|正式模型|[模型清单](voice-model-source.json)的四个选中成员以及 [Apache 许可正文](../data/SHERPA-ONNX-LICENSE.txt)。使用已核对的下列重建 ZIP。按[打包脚本](../tools/package_voice.py)的格式从来源、模型卡与许可正文独立核对 NOTICE。历史清单的 `local_voice_pack` 是早期归档，不能替换本次输入。|

Exact archive pins are checked **before** reading members. The dependency lock selects Sherpa-ONNX 1.13.6 and ONNX Runtime 1.27.1. Archive hashes and lengths specify required inputs. Their presence in this table alone does not demonstrate local availability, an upstream signature or permission to distribute.

|本地归档或成员 / Required file|字节 / Bytes|SHA-256|
|---|---:|---|
|sherpa-onnx-v1.13.6-win-x64-shared-MT-Release-no-tts.tar.bz2|22,926,419|`f85c43bcc9ebe66fab88bc01a84c519e63880fd608561eb5e92d8a6f119aa965`|
|sherpa-onnx-v1.13.6-win-x86-shared-MT-Release-no-tts.tar.bz2|19,475,695|`e4227dee4b639a0cc1417497857cda8c96b633379b63a94c99522d9072956c5f`|
|wangshu-voice-zh-en-v1.zip|176,343,655|`72a9ce9934c65b737d9e54b19c51541735f2d34bcea78e92b3927a7f41c8a65c`|
|模型 ZIP 的 NOTICE.txt|11,664|`81e23ab63369129f3fa981c2d78b48109eabd69c8118ec4edc1d0bf6624ecf36`|

## 操作 / Procedure

从维护仓根目录操作。下方占位符均指已有且获准的本地输入。首次使用 `--verify-only`，没有写入。成功后仅将该参数替换为 `--output <new-voice-lock.json>`。输出的父目录必须已经存在，位于源码和所有输入目录之外，输出文件不得已存在。保留两次摘要并核对一致。任何输入变化都需要重新核对。

```text
python -I -B tools/derive_windows_voice_lock.py <base.zip> --sha256 <reviewed-base-hash> --receipt <artifact.json> --receipt-sha256 <reviewed-receipt-hash> --x86-build <voice-helper-source-attestation.json> --x86-sha256 <reviewed-x86-receipt-hash> --x64-archive <original-x64.tar.bz2> --x86-archive <original-x86.tar.bz2> --models-zip <wangshu-voice-zh-en-v1.zip> --verify-only
```

A second reviewer can derive the same `voice_sha256` independently using the original inputs. The lock records the exact working-tree model manifest digest, both runtime archive hashes, the full archive member paths, DLL lengths and digests, helper identities, model hashes and notice identity. Preserve the checked companion digest separately. The shared dependency and x86 supplement locks use fixed LF bytes. Only the two explicitly pinned LF and CRLF model manifest forms are accepted. Verify the assembled package with the same checkout bytes.

|退出 / Exit|含义 / Meaning|
|---|---|
|0 · PASS|只证明本地输入、选择的成员与 PE 头通过检查。使用 `--verify-only` 时只报告将生成的摘要和大小。|
|3 · BLOCKED|缺少所需输入。保留已核对的旧版本，记录缺件，不从其他目录选择替代文件。|
|2 · FAIL|文件身份、路径、结构或校验不一致，或参数错误。保留异常记录。后续重试另选新输出。|

### 结构约束 / Layout limits

- Read one complete bzip2 stream per release. Limit total uncompressed data to 256 MiB, each regular file to 96 MiB and each archive to 4,096 visible entries. The release root must match the archive stem. The reader rejects duplicate names, conflicting parents, case collisions, reserved Windows names, links, extra compressed streams and unexpected target locations.
- Only a single exact occurrence of each of `onnxruntime.dll` and `sherpa-onnx-c-api.dll` in the release root's `bin` or `lib` directory is accepted. Include `onnxruntime_providers_shared.dll` only if present and independently validated. Each selected DLL needs the matching architecture and DLL kind. A changed upstream layout must be reviewed before adjusting the reader.
- The model ZIP contains exactly `encoder.onnx`, `decoder.onnx`, `joiner.onnx`, `tokens.txt` and `NOTICE.txt`. Only the production model is supported. The experimental speech profiles are excluded.
- This tool checks unsigned local evidence. It does not authenticate the publisher, check runtime behavior or review redistribution rights. The [assembled bundle verifier](../tools/verify_windows_voice_bundle.py) must still check every actual file against the independent digest before any separately authorized use. Refer to [Windows receipts and recovery](WINDOWS-RECEIPT-TOOLS.md).

## 本地组装与复核 / Offline staging and readback

清单生成器还会从 x64 原始归档核对 `include/sherpa-onnx/c-api/c-api.h`。按共享依赖记录将 CRLF 转成 LF，并仅删除行尾空格和制表符。保留上游成员原始摘要、签入工作区字节摘要以及规范化后的共同摘要。声明、前置空格和最后一个换行的变化都会导致失败。此前未含此证据的清单需要另存新版，保留原记录。

取得独立核对的清单后，用[组装器](../tools/assemble_windows_voice_bundle.py)检查一次。保留原始输入和外部回执，确保核对期间目录没有其他写入者。需要先通过项目空间预算。两套离线语音树都含完整模型，按未压缩总量估计所需空间。

```text
python -I -B tools/assemble_windows_voice_bundle.py <base.zip> --sha256 <reviewed-base-hash> --receipt <artifact.json> --receipt-sha256 <reviewed-receipt-hash> --x86-build <voice-helper-source-attestation.json> --x86-sha256 <reviewed-x86-receipt-hash> --x64-archive <original-x64.tar.bz2> --x86-archive <original-x86.tar.bz2> --models-zip <wangshu-voice-zh-en-v1.zip> --voice-lock <voice-lock.json> --voice-sha256 <reviewed-voice-hash> --verify-only
```

1. 预检只核对来源与布局，输出 `VERIFIED_NOT_STAGED`、文件数和预计明文字节数。路径使用完整本地路径。预检通过后可将最后一个参数换成 `--destination <new-folder>`。父目录须已存在，目标在源码和所有输入目录以外。已有目录或中断的目录不能复用。
2. 组装器逐项核对名称、长度和摘要，在 `payload/` 内放置完整基包及两套语音文件。回读所有成员并复核 PE 架构和原始输入后才写同级 `READY.json`。保留终端返回的 `receipt_sha256` 到该目录以外的独立记录。失败时停止使用该目录，保存失败现状和原有可恢复版本。
3. 独立复查时将原命令末尾换为 `--check-staged <existing-folder> --ready-sha256 <reviewed-ready-hash>`。只读重算来源、目录树、成员、外部回执与语音清单，额外空目录、改名或硬链接也会失败。请从独立记录取得摘要。仅凭目录里存在 READY 文件无法确认身份。

`STAGED_FILES_VERIFIED` covers the reviewed layout and file identities. It leaves code signing, opt-in model loading, registration, installation, upgrade, recovery and real-host tests outstanding. No runtime files are fetched, executed or committed by these tools. Keep the verified base and receipts outside the staging folder for independent recovery.

## 合成回归 / Synthetic contract

```text
python -I -B tests/derive_windows_voice_lock_test.py <new-derive-scratch>
python -I -B tests/assemble_windows_voice_bundle_test.py <new-stage-scratch>
python -I -B tests/windows_voice_bundle_test.py
```

[来源测试](../tests/derive_windows_voice_lock_test.py)和[组装测试](../tests/assemble_windows_voice_bundle_test.py)使用惰性 PE 头和极小的合成归档，不需要官方归档、模型、签名或已安装输入法。畸形归档仅在内存中构造。正向流程与文件检查把小型夹具留在新目录的 `SYNTHETIC-ONLY` 下供复核。不得将夹具用于交付。保留失败记录，按项目规则安排后续清理。
