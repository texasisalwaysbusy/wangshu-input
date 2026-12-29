# 联想与补全评测

[主机探针](../tests/phase_one_prediction_probe.cpp)只调用共享 C++ 核心。默认模式用于复核历史结果。要看 Android 与 Windows 使用的基础候选顺序，请在命令最前加 `--display`。两种模式都不加载可选模型，不操作设备或编辑器。

|调用方式|查询|输出边界|
|---|---|---|
|默认|`Engine::predict(..., 5)`|最多五项，保留旧字段，忽略数字面板标记|
|`--display`|`Engine::predictForDisplay`|最多八项，每项来源和分值按相同顺序保存在 `details`，同时记录 `numeric_panel`|

## 复现

在仓库根目录使用已有的 C++17 编译器。下面是 POSIX shell 示例。先将 `OUT` 指向新的空目录，编译器和缓存位置应符合本地工作区规则。只用合成或获准公开的数据。样本 UTF-8 编码，无 BOM，每行一个 JSON 对象。用 `before` 和 `after` 分别表示光标两侧的原文，保留空格。英文用 `en`，中文用 `zh`。`numeric_panel` 可选，默认关闭。

```sh
set -eu
test -d "$OUT"
export TMPDIR="$OUT" TEMP="$OUT" TMP="$OUT"
build=$(git rev-parse HEAD)
g++ -std=c++17 -Os -c core/engine.cpp -o "$OUT/engine.o"
g++ -std=c++17 -Os tests/phase_one_prediction_probe.cpp "$OUT/engine.o" -o "$OUT/probe"
g++ -std=c++17 -Os tests/prediction_display_test.cpp "$OUT/engine.o" -o "$OUT/display-test"
cat > "$OUT/sample.jsonl" <<'JSONL'
{"id":"next","language":"en","before":"In a ","after":""}
{"id":"gap","language":"en","before":"sil","after":"nce"}
{"id":"filled","language":"en","before":"sil","after":"ence"}
{"id":"numeric","language":"zh","before":"日期：2026","after":"","numeric_panel":true}
JSONL
"$OUT/display-test" data
"$OUT/probe" "$OUT/sample.jsonl" "$build" host data > "$OUT/legacy.json"
"$OUT/probe" --display "$OUT/sample.jsonl" "$build" host data > "$OUT/display.json"
```

末尾的 `data` 指向含 `pinyin.tsv` 和 `symbols.tsv` 的词典目录。省略它只测内置表。构建号和平台名来自调用者。正式对照应另外记录工作树改动、样本、词典及二进制哈希。展示模式下，`gap` 仅给出 `e`，`filled` 不给建议，`numeric` 给出“年”。八项列表中原前四位的对照基准是四项查询，见[回归测试](../tests/prediction_display_test.cpp)。

## 计分与验收

- 冻结输入、预期插入串和评分规则，先封存候选，再比较 NFC 规范化后的完整插入串。大小写和空格保留。覆盖率与 Top-K 命中率均用整组输入作分母，另列有答时的准确率。按语言、语料、词内补全、下一词和移动光标分组。引擎排名与实际首屏可见排名分别记录。
- 每例首查独立计时，随后七次暖查。`latency_ms` 为七次中的最大值。报告组内 p95 和最大值。逐键另测同一输入序列在关闭和并发开启预测时的查词延迟、候选一致性及失焦后过期结果。数字面板还需验开关、已有数字后缀和重复插入保护。
- [一期门槛](public/PHASE-ONE.md)要求中英文补全、下一词和光标联想分别覆盖至少 80%，前三命中至少 60%。暖查询 p95 至多 80 ms，同设备逐键 p95 增幅至多 10%。通用整句须独立分语种评测，及时覆盖至少 75%，展示首项盲评可用至少 80%。例句、单词和短语命中不能替代整句盲评。最终验收另测真实宿主、文档切换、主动点选和撤销。
