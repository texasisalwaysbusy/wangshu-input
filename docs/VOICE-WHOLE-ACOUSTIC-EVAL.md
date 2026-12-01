# Whole-utterance ASR comparison for phase one

The same frozen development set of 30 public 16 kHz ASCEND WAV files was replayed through Sherpa-ONNX 1.13.4 on Windows x64 with two CPU threads. Each language group had ten clips. SenseVoice used automatic language and ITN. Whisper used automatic language and transcription mode. Model, token table, runtime and WAV identities were checked before scoring.

| Configuration | Chinese CER | English WER | Worst English clip | Mixed CER | Mixed English tokens | Empty silence outputs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| X-ASR 480 ms streaming reference | 5/207 | 27/103 | 71.4% | 31/302 | 19/31 | 2/2 |
| SenseVoice 2025-09-09 INT8 | 5/207 | 34/103 | 57.1% | 66/302 | 13/31 | 0/2 |
| Whisper large-v3-turbo INT8 | 44/207 | 22/103 | 61.5% | 96/302 | 15/31 | 0/2 |

Scoring uses NFKC, lowercase and Unicode punctuation mapped to spaces, with whitespace removed for CER and whitespace tokenization for WER. English token retention uses per-utterance counts. Both tested offline models had five mixed clips that preserved less than half the English tokens. The two one- and three-second silence fixtures contained zero-valued PCM. Both offline models produced text on both probes. The prior development gates include WER of at most 60% per English clip and at least half the English tokens retained in every mixed clip.

Whisper Turbo lowered aggregate English WER by 4.9 percentage points and increased Chinese and mixed CER. Warm decode P95 was 255 ms for SenseVoice and 3.32 s for Turbo. Peak process working set was 328 MiB and 1,526 MiB, respectively. Reference-assisted pooling stayed at 28/31 mixed English tokens. This count measures candidate coverage with known reference text.

Both models failed development selection. Results cover native Windows file replay. The speaker holdout, microphone workflows, target-device performance, and product integration were NOT_RUN.

[SenseVoice conversion](https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2025-09-09/tree/355f4d4884d8afd08aef04b9007a8556d7b463b2) · [Whisper Turbo conversion](https://huggingface.co/csukuangfj/sherpa-onnx-whisper-turbo/tree/2ca6ff69fc878651b770880507669577ac41c2ff) · [ASCEND corpus paper](https://aclanthology.org/2022.lrec-1.788/)

## Matched Mandarin–English prefixes in Whisper Small

A separate CTranslate2 4.8.2 CPU INT8 replay used the same 30 development clips and the same Whisper Small weights across all prefixes. Automatic and Mandarin-or-English single-token assignment produced identical prompts. A 0.90 threshold used the two-language prefix on four mixed clips. Chinese CER was 66/207 and English WER was 21/103 in both the automatic and threshold configurations. Mixed CER changed from 128/302 to 117/302. Retention changed from 8/31 to 9/31, with six mixed clips below the per-utterance threshold in both configurations. Always supplying both tokens gave Chinese CER 47/207, English WER 18/103 and mixed CER 116/302, but retained only 7/31 mixed English tokens.

The raw decoder produced text on both zero-PCM files in every configuration. Those files became an identical input after fixed-length padding. Combined reference-assisted candidate coverage stayed at 28/31. Warm file latency P95 was about 2.06 seconds on this host. The offline screening result was FAIL. The holdout, microphone, devices, and product changes were NOT_RUN.

[Published dual-language prefix method](https://www.isca-archive.org/interspeech_2023/peng23d_interspeech.html) · [Pinned Whisper Small conversion](https://huggingface.co/Systran/faster-whisper-small/tree/536b0662742c02347bc0e980a01041f333bce120)


## Paired mixed-speech adaptation and a single-row experiment

Two independently published INT8 CTranslate2 conversions of Whisper Large V2 and Breeze-ASR-25 were tested with the same configuration, 51,865-entry vocabulary, CPU backend, WAV files and decoding settings. Breeze raised mixed English retention from 7/31 to 19/31 and reduced strict mixed CER from 126/302 to 59/302. Its English WER was 16/103 with a worst clip of 38.5%. Mapping both reference and transcription to simplified Chinese for a separate diagnostic gave mixed CER of 108/302 and 31/302, respectively. The two models each produced text on both zero-PCM fixtures. Warm file P95 was approximately ten seconds for each model, with peak process working sets of approximately 2.05 GiB.

In a separate Whisper Small copy, the equal-weight average of the Mandarin and English embeddings replaced one experimental token row of 768 coordinates. Under the original automatic prefix, all 32 token sequences reproduced exactly. Four mixed clips used the new row under the pre-existing 0.90 confidence route. That route increased mixed English retention from 8/31 to 11/31 and changed strict mixed CER from 128/302 to 126/302. All three recovered tokens came from one clip. Five mixed clips remained below half of their expected English words, and every silence probe still returned text.

Both experiments failed the frozen development selection. Reference-assisted candidate coverage stayed at 28/31. The raw WAV replay was completed on Windows x64. Speaker holdout, application integration, microphone validation and device validation were NOT_RUN.

[Adaptation method and checkpoints](https://arxiv.org/html/2506.11130v1) · [Breeze INT8 conversion](https://huggingface.co/shdennlin/breeze-asr-25-ct2/tree/70660216b01a6f6b7b8c5690767a4763df61755f/int8) · [Base INT8 conversion](https://huggingface.co/mukowaty/faster-whisper-int8/tree/db1cdb5990df067cf53670d86241330c7ea454cf/faster-whisper-large-v2-int8)


## Quiet speech, pauses and non-speech controls

The frozen Windows x64 file replay used the current bilingual Zipformer helper and a previously fixed X-ASR research configuration. All 30 clean transcripts reproduced their prior results. At 30 dB digital attenuation, English WER was 80/103 for Zipformer and 30/103 for X-ASR. At 18 dB attenuation with added broadband noise at 10 dB SNR the corresponding counts were 74/103 and 36/103. Mixed CER at 30 dB attenuation was 133/302 and 40/302, respectively. Both use the same PCM in these comparisons. Model weights, streaming chunk size, search and final padding differ.

With 44 negative controls, the current Zipformer emitted one letter in two synthetic pulse trains. X-ASR had empty final transcripts and no reported nonempty preview onset on all 44. Audio includes synthetic controls and the environmental categories from a fixed ESC-10 snapshot. No microphone was opened.

Six Silero VAD configurations were compared. The stricter pair blocked both of the current model's pulse outputs and suppressed 18 or 20 nonempty speech transcripts. At a threshold of 0.25 and a minimum speech duration of 96 ms, adding a single 512-sample zero window only to the detector recovered its one missed short speech clip. These two configurations still accepted 10 or 9 negative controls, respectively. All profiles failed the development selection. Holdout and target-device validation were NOT_RUN.

[Detector exports](https://k2-fsa.github.io/sherpa/onnx/vad/silero-vad.html) · [ESC-10 source and attribution](https://github.com/karolpiczak/ESC-50/tree/33c8ce9eb2cf0b1c2f8bcf322eb349b6be34dbb6)
