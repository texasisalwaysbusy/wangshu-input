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
