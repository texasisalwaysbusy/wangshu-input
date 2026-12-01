# 英文整句续写开发筛选

在 24 条事先冻结的合成日常英文前缀上，当前共享引擎显示 10 条非空补全或下一词，完整句尾为 0。用同一组前缀比较紧凑的本地句尾生成。开发门槛沿用一期规则，结构覆盖至少 75%，可见首项至少 80% 可直接接续，暖查询 P95 不超过 80 ms。

| Windows x64 CPU 配置 | 完整句尾 | 盲化开发判定可直接用／存疑 | 暖查询 P95 |
|---|---:|---:|---:|
| SmolLM2-135M INT8，4 线程 | 21/24 | 8／4 | 265.00 ms |
| 同图，8 线程 | 21/24 | 8／4 | 276.24 ms |
| 同图，4 线程、固定风格示例 | 24/24 | 11／5 | 182.95 ms |
| SmolLM2-135M Q4 FP32 和 Q4F16 | 控制 FAIL | 开发集 NOT_RUN | — |
| DistilGPT2 INT8 | 控制 FAIL | 开发集 NOT_RUN | — |

首项的精确参考命中均为 0。风格示例使结构覆盖提高，也让 8 条输出与示例共享连续五词以上。即使把首词元前的全部时间去掉，该组剩余生成 P95 仍为 138.17 ms。独立确认集保持冻结。开发评分隐去模型和参考，独立评审待验。

对已经给定的候选，另用 INT8 单次前向读取相邻位置的词元概率。对原来生成的候选，评分 P95 为 40.95 ms。逐词元模式复现全部 24 个首词元，单次前向只复现 15 个，完整序列复现 2 个。该图存在按张量动态量化，序列长度会影响量化尺度是候选解释，原因未证。此结果给出了候选评分的耗时，并暴露了直接把它当作等价解码的错误。 [ONNX 算子定义](https://onnx.ai/onnx/operators/onnx__DynamicQuantizeLinear.html)

后续需要分开验证候选来源的可用覆盖、不同长度下的评分稳定性及组合时延。结果限隔离 CPU 筛选，产品模型和 Beta APK 未采用这些实验。 [SmolLM2 原模型](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) · [固定 ONNX 转换](https://huggingface.co/onnx-community/SmolLM2-135M-ONNX/tree/d0ae6834f1df45e0e95b5fdae95e536f9ca7cd3f) · [DistilGPT2 原模型](https://huggingface.co/distilbert/distilgpt2) · [固定 DistilGPT2 转换](https://huggingface.co/Xenova/distilgpt2/tree/a41c10485c18a64b6606729b6a082330cbd8f49e)
