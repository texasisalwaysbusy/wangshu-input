# Windows 个人数据开发边界 / Personal-data development scope

Windows 源码包含本地个人词库/常用语存储与原生管理程序，并与 TSF 候选路径连接。它们属于开发实现，不代表真实 Windows GUI、宿主、辅助功能或持久化故障恢复已经验收。

The Windows source contains local personal-word/phrase storage and a native management application connected to the TSF candidate path. These are development implementations, not acceptance of real-Windows GUI, host integration, accessibility or persistence recovery.

词库导入确认使用预览中已计算的结果。若本机词库或备份文件在对话框打开期间变化，请重新预览。故障修复确认会保留损坏文件副本。

Import confirmation applies the result computed for the preview. If the local dictionary or its backup changes while the dialog is open, preview again. Confirmed repair preserves copies of damaged files.

「恢复有效备份」适用于词库或个人排序的本机上一版。确认前会读取主文件与备份。若对话框打开期间任一文件变化，请刷新后重新确认。恢复排序会恢复该备份中的个人词频、固定项和随排序保存的设置。

Restore uses the previous local version of the dictionary or personal ranking. If either the main file or the backup changes while the dialog is open, refresh and confirm again. Restoring ranking also restores the candidate counts, pins, and settings saved in that backup.

词库正在使用本机有效备份时，可以查看和导出。要恢复编辑，先确认「恢复有效备份」，或在明确说明将从本机备份合并的导入预览中确认。词库或学习设置保存时，如果主文件被占用而无法替换，原主文件和上一版备份仍可用。若提示主文件已保存、备份轮换未确认，先刷新或重开，核对本次改动及备份，再决定是否重试。

When the local dictionary is reading from a valid backup, view or export it until you confirm a restore or confirm an import preview that names the local backup as the merge base. If replacing the main dictionary or learning-settings file fails because it is in use, the main file and previous backup remain available. If the app reports that the main file was saved but backup rotation is unconfirmed, refresh or reopen to check the change and backup before retrying.

恢复本机排序备份也会恢复其中的设置。确认前请查看自动学习将开启还是关闭。默认按钮为取消。保存模糊拼音或导入共用设置后，请在刷新的列表中重新选择要取消固定或忘记的词。正在新增但还没保存的固定词会留在可编辑的输入框中。若列表加载不完整，请刷新后核对。

Restoring a local ranking backup also restores its settings. Check whether automatic learning will be on or off before confirming. The default is Cancel. After changing fuzzy pinyin or importing shared settings, reselect a word in the refreshed list before unpinning or forgetting it. A new unsaved pin stays in the editable fields. If the list cannot load completely, refresh and review the entries.

## 收藏、交换与旧版恢复 / Favorites, exchange and recovery

在本地个人数据管理选择「收藏表情」，选择内置条目后按「收藏」或「取消收藏」。在中文模式键入两个反斜杠，翻到符号菜单第三页，选择「收藏表情与颜文字」即可输入。使用两个反斜杠加 `favorites` 可直接打开。备份预览显示收藏数量，完整恢复保留收藏顺序。

In the local personal-data manager, open Favorites and select an authored emoji or kaomoji to add or remove it. The third page of the Chinese-mode symbol menu provides the saved list. Two backslashes followed by `favorites` open it directly. Import previews include the number of favorites.

JSON v1 保留词库与常用语。完整备份始终写为 JSON v2，`favorites` 为至多 64 个内置字形，去重后保留原顺序。精确恢复以备份为准，空列表会清空当前收藏。想保留已有条目时，请先查看合并导入的预览。Android 和 Windows 都可读取两种格式。准备回退到只读 v1 的旧版本时，先保留完整备份，再在新版选择旧版兼容导出。按旧版对应的恢复方案使用 v1 文件，收藏仍可从完整备份在支持 v2 的版本恢复。

「数学模式的补全和数字续写」与普通补全分别保存，修改后在下一次联想查询中生效。旧本机排序文件沿用以往的普通联想选择。两个开关不同才需要本机排序 v7，相同则保持可表达该状态的旧格式。旧版恢复需要升级前留存的原本机排序文件。

共用设置 TSV v2 增加数字面板联想，v1 仍可导入并保留接收端的这项设置。在两端用预览确认后保存。回退前留存原版导出的共用设置 v1、完整个人数据和本机排序，保留新版备份供新版恢复。

回退到能读取 v7 排序、尚不识别 v8 分词的版本前，先切换到其他输入法并关闭使用望舒的编辑器。保留完整个人数据和原包。若当前个人排序是 v8，在新版管理器的「个人排序」页选择「准备回退到旧版」并确认。管理器先核对并保留完整排序副本，再将主文件换成旧版可读的设置和普通拼音。确认准备完成后再运行旧版。

再次打开新版时，在「个人排序」页检查旧版期间新增、删除的普通拼音和改动的设置，同时核对显式分词的固定项和权重。首次成功保存排序会写入完整的 v8 文件。若兼容文件丢失、两类词条合计超过容量，或保留的副本无法读取，先保留文件并核对备份。实际回退、再升级和管理界面仍需验收。

JSON v1 contains words and phrases. A full backup always uses JSON v2 and includes an ordered list of up to 64 catalog glyphs. Exact restore replaces the saved list. An empty list clears current favorites. Review the merge preview if you want to keep existing entries. Both platforms read both versions. Before a downgrade to a v1-only build, keep a complete backup and create a separate legacy export in the newer version. Use the v1 file with the older build's recovery procedure. Keep the complete backup for restoring favorites in a v2-capable build.

Before returning to a build that reads ranking v7 but does not understand segmented v8 keys, switch to another input method and close applications using Wangshu. Keep the original package and full data backup. In the newer manager, open Personal Ranking, choose the downgrade preparation action, and confirm. The manager preserves the full ranking before putting older-compatible settings and unsegmented keys in the active file. Open the older build once preparation is confirmed. When returning to the newer build, check older-build additions, deletions and settings alongside preserved segmented pins and weights. The first successful ranking save publishes the combined v8 file. If the compatible file is missing, the combined ranking exceeds capacity, or the preserved file cannot be read, keep the files and check the backups.

Windows 与 Android 使用各自的平台存储实现。不要以 Android 的导入/导出、设置、隐私或生命周期结果推断 Windows 已完成。个人词条与常用语可能包含私人文字，JSON/TSV 不是加密格式；不要将真实备份附在公开 Issue 或开发包中。

Windows and Android use separate platform storage implementations. Android import/export, settings, privacy or lifecycle results do not validate Windows. Personal entries can contain private text; JSON/TSV are not encrypted formats. Do not attach real backups to public issues or development packages.

公开源码与示例仅应用合成内容，不随开发包播种真实用户记录。后续二进制如果交付，需在自己的发布说明中明确版本、来源、签名、测试范围和剩余限制。本次文档不承诺也不安排新的人工或真机测试。

Public source and examples should use synthetic data only, without seeded real-user records. A later binary delivery must identify its version, provenance, signature, tests and remaining limitations in its own release notes. This document does not promise or schedule additional manual or physical-device tests.
