# 可选本地语音 / Optional local speech

## Android Full Beta

包名 `org.wangshu.ime`。完整变体包含 sherpa-onnx ASR 运行路径，可在设置中导入该发布版本指定的 `wangshu-voice-zh-en-v1.zip`。模型独立于 APK，使用前须校验来源和 SHA-256，并由用户授予麦克风权限。只接受项目锁定的指定模型包，不是任意 ONNX 导入器。

当前模型来源为 sherpa-onnx 的中英 streaming Zipformer 2023-02-20，具体来源与成员身份记录在 `voice-model-source.json`。模型包通常约 176 MB，展开约 199 MB，替换或修复包时仍需为新副本准备空间。当前开发版在导入线程二次核验现有目录和接收标识，同时完整校验传入文件。两者满足同一配置时复用原目录。校验过程可能耗时，不清除已有备份。实际文件以发布清单为准。识别质量、英语/混合语言、partial、数字标点与真实设备速度均有未验证范围。

语音结果需要核对。长按空格和可配右侧动作存在宿主兼容边界；“结果已保留”不等于编辑器已经收到文本。无可用模型或设备端服务时不转云。麦克风图标颜色不是录音状态的独立证明。

当前开发候选的工具栏语音在使用随附的本地识别器时，将实时文字显示在键盘状态行。点击完成后，在独立核对区查看最终转写，再选择插入。取消、切换输入框或隐藏键盘会清除预览。

在未导入模型且系统支持的 Android 12 及以上设备，普通 Full 的工具栏还可以尝试设备端中文听写。开始、聆听和等待结果分开显示，点击取消会丢弃本次内容。30 秒内未收到终稿会请求取消并提示核对。临时文字只作预览，服务可以不返回临时稿。[Android 临时结果选项](https://developer.android.com/reference/android/speech/RecognizerIntent#EXTRA_PARTIAL_RESULTS)和[识别回调](https://developer.android.com/reference/android/speech/RecognitionListener#onPartialResults(android.os.Bundle))说明了这一限制。仅终稿进入手动核对区。X 研发版不使用这个后备服务。

Package `org.wangshu.ime` includes the sherpa-onnx ASR path. Import the release's specified `wangshu-voice-zh-en-v1.zip` through settings. The model is separate from the APK; verify its source and SHA-256, and grant microphone access when using speech. Only the pinned model package is supported, not arbitrary ONNX files.

The current source is sherpa-onnx bilingual streaming Zipformer 2023-02-20, identified by `voice-model-source.json`. The package is typically about 176 MB compressed and 199 MB extracted; replacement and repair need extra space. The development importer validates the input and revalidates the installed files before reusing a current, identical installation. Existing backups are retained. Consult the actual release manifest. English/mixed quality, partials, number/punctuation formatting and real-device latency remain incompletely validated.

Review results. Hold-space and configurable right-side actions have host-specific limits. A retained result is not proof of editor insertion. Unavailable models or on-device services do not trigger cloud fallback. Microphone icon color alone does not prove capture state.

The current development candidate displays live text from the bundled recognizer in the keyboard status row when recording from the toolbar. After tapping Finish, review the final transcript before choosing Insert. Cancelling, switching fields or hiding the keyboard clears the preview.

On Android 12 or later, Full can request on-device Chinese dictation from the toolbar if no model is installed and the service is available. Partial text is optional and display-only. The service gets a 30-second deadline. Cancel discards the attempt. Only a final result can enter manual review. The X development flavor has no system fallback.

## Basic Typing Preview

`org.wangshu.ime.typingpreview` 刻意无语音，不请求麦克风权限，不能导入模型以解锁完整变体功能。

`org.wangshu.ime.typingpreview` deliberately excludes speech and microphone permission. Importing a model does not turn it into the full variant.

## Windows

仓库保留本地识别子进程与系统 SAPI 的开发实现。真实 Windows TSF、注册和麦克风尚未验收。本说明不声称 Windows 语音包已经发布或可日用；只有实际发布说明列出的附件才是交付物。

The repository retains development implementations for a local recognition subprocess and system SAPI. Real Windows TSF, registration and microphone acceptance are incomplete. This note does not claim a Windows speech package has been released or is ready for daily use. Only assets actually listed and attached to a release are deliverables.

只有确认未安装可选 voice 目录且未发现散放的模型目录、配套运行库或 voice-x86 时，才尝试系统中文听写。单独随基础包提供的助手不表示已安装语音包。目录不完整、文件为空、架构不支持或目录状态无法判断时，停止本次启动。请核对配套清单并在实际语音目录做模型预检。界面将准备、录音和系统中文听写分开显示。

System Chinese dictation is attempted only when the optional voice directory is absent and the adjacent models directory, companion libraries and voice-x86 are also absent. The standalone helper in the base package does not count as an installed pack. Incomplete layouts, empty components, unsupported architectures or indeterminate directories stop startup. Check the companion manifest and test the model in the actual speech directory. Preparation, recording and system Chinese dictation have separate labels.
