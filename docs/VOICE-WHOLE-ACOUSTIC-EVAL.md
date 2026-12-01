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