package org.wangshu.ime;

import android.app.*;
import android.content.*;
import android.os.Bundle;
import android.view.*;
import android.widget.*;
import org.json.*;
import java.io.*;

/** Local authored dictionary and phrases, including backup and blocked-store recovery. */
public final class PersonalActivity extends Activity {
    private static final int IMPORT = 21, RECOVER = 23, EXACT = 25;
    @Override public android.content.SharedPreferences getSharedPreferences(String name,int mode){return AppPreferences.managed(name)?AppPreferences.open(this,name):super.getSharedPreferences(name,mode);}

    private String tab="words";
    // A tab change may replace the panel while the worker reads a document.
    private volatile LinearLayout panel;
    private volatile PersonalStore store;
    private final java.util.concurrent.ExecutorService io=java.util.concurrent.Executors.newSingleThreadExecutor();
    private boolean busy;
    private TextView operationStatus;
    private AlertDialog activeDataPreview;
    private AlertDialog activeFavorite;
    private Runnable refreshFavorites;
    // Entry editor ownership is separate from import and recovery previews.
    private boolean foreground;
    private EntryEditor activeEntryEditor;
    private AlertDialog activeEntryDelete;
    private EntryDraft pausedEntryDraft;

    private static final class EntryDraft {
        final PersonalStore.EntrySource source;
        final int index;
        final JSONObject item;
        final String key;
        final String text;

        EntryDraft(PersonalStore.EntrySource source, int index, JSONObject item, String key, String text) {
            this.source = source;
            this.index = index;
            this.item = item;
            this.key = key;
            this.text = text;
        }
    }

    private static final class EntryEditor {
        final EntryDraft draft;
        final AlertDialog dialog;
        final EditText key;
        final EditText value;

        EntryEditor(EntryDraft draft, AlertDialog dialog, EditText key, EditText value) {
            this.draft = draft;
            this.dialog = dialog;
            this.key = key;
            this.value = value;
        }
    }


    private String operationMessage="导入只在预览确认后写入；备份不包含剪贴板或录音。";
    @Override public void onCreate(Bundle saved){super.onCreate(saved);if (saved != null) DocumentPickerRequests.restore(saved.getInt(DocumentPickerRequests.STATE_KEY, 0x100));tab=saved!=null?saved.getString("tab","words"):getIntent().getBooleanExtra("favorites",false)?"favorites":getIntent().getBooleanExtra("phrases",false)?"phrases":"words";openStore();}
    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    private TextView label(String text,int size){TextView v=new TextView(this);v.setText(text);v.setTextSize(size);v.setTextColor(getColor(R.color.ink));v.setPadding(0,dp(8),0,dp(8));return v;}
    private void button(LinearLayout target,String text,Runnable action){Button b=new Button(this);b.setText(text);b.setAllCaps(false);b.setMinHeight(dp(48));KeyboardSkin.key(this,b,false);b.setOnClickListener(v->action.run());target.addView(b,new LinearLayout.LayoutParams(-1,-2));}
    private void openStore(){
        try{store=PersonalStore.get(this);show();}
        catch(IOException unavailable){showRecovery();}
    }
    private void createPanel(){
        refreshFavorites = null;
        closeFavoriteDialog();
        pausedEntryDraft = null;
        closeEntryEditor();
        closeDataPreview();
        ScrollView scroll=new ScrollView(this);scroll.setFillViewport(true);if(android.os.Build.VERSION.SDK_INT>=30)scroll.setOnApplyWindowInsetsListener((v,insets)->{android.graphics.Insets bars=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());android.graphics.Insets ime=insets.getInsets(WindowInsets.Type.ime());v.setPadding(bars.left,bars.top,bars.right,Math.max(bars.bottom,ime.bottom));return insets;});panel=new LinearLayout(this);panel.setOrientation(LinearLayout.VERTICAL);panel.setFocusableInTouchMode(true);panel.setPadding(dp(18),dp(16),dp(18),dp(24));panel.setBackgroundColor(getColor(R.color.paper));scroll.addView(panel);setContentView(scroll);panel.requestFocus();
        operationStatus=null;
        ThemeBars.navigation(this,getWindow());
    }
    private void show(){
        boolean favoritesTab=tab.equals("favorites");
        final PersonalStore.EntryRows rows;
        final PersonalStore.FavoriteSnapshot favorites;
        try{
            rows = favoritesTab ? null : store.editorRows(tab);
            favorites=favoritesTab?store.favoriteSnapshot():null;
        }
        catch(IOException|JSONException unreadable){showRecovery();return;}
        createPanel();
        panel.addView(label("本地个人数据",24));panel.addView(label("只保存你主动添加或导入的内容。",14));
        LinearLayout tabs=new LinearLayout(this);panel.addView(tabs);
        String[] types={"words","phrases","favorites"}, names={"个人词库","常用语","收藏表情"};
        for(int i=0;i<types.length;i++){
            String type=types[i];Button b=new Button(this);b.setText(names[i]);
            KeyboardSkin.key(this,b,tab.equals(type));b.setOnClickListener(v->{tab=type;show();});
            tabs.addView(b,new LinearLayout.LayoutParams(0,dp(48),1));
        }
        operationStatus=label(operationMessage,12);panel.addView(operationStatus);
        if(favoritesTab)showFavorites(favorites);
        else{
        LinearLayout entryPanel = panel;
        PersonalStore.EntrySource source = rows.source;
        JSONArray entries = rows.items;
        button(panel, tab.equals("words") ? "添加词条" : "添加常用语", () -> {
            if (panel == entryPanel) edit(source, -1, null);
        });
        LinearLayout list=new LinearLayout(this);list.setOrientation(LinearLayout.VERTICAL);panel.addView(list);
        try{panel.addView(label(entries.length()+" 条",12));if(entries.length()==0)list.addView(label(tab.equals("words")?"为专业术语添加全拼，之后可直接从候选栏选择。":"保存多行文字；点击键盘工具栏“剪贴板”，切换到“常用语”即可调用。",15));
            for(int i=0;i<entries.length();i++){final int index=i;JSONObject item=entries.getJSONObject(i);String text=item.getString("text"),prefix=tab.equals("words")?item.getString("pinyin"):item.optString("shortcut","");Button b=new Button(this);b.setAllCaps(false);b.setText(prefix.isEmpty()?text:getString(R.string.personal_entry_label,prefix,text));b.setMaxLines(3);b.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);b.setPadding(dp(12),dp(10),dp(12),dp(10));b.setMinHeight(dp(56));b.setContentDescription("编辑个人条目 "+(i+1));KeyboardSkin.key(this,b,false);b.setOnClickListener(v->{if(panel==entryPanel)edit(source,index,item);});list.addView(b,new LinearLayout.LayoutParams(-1,-2));}
        }catch(Exception e){error(e instanceof PersonalStore.UnconfirmedSaveException?e.getMessage():"读取失败，文件保留");}
        }
        button(panel,"从 JSON / TSV 文件合并导入",()->{if(!busy){
            closeDataPreview();
            selectDocument(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_MIME_TYPES,new String[]{"application/json","text/tab-separated-values","text/plain","application/octet-stream"}),IMPORT);
        }});
        LinearLayout backupPanel = panel;
        button(panel, "从完整 V2 备份替换词库、常用语和收藏", () -> {
            if (busy || panel != backupPanel || store == null) return;
            closeDataPreview();
            selectDocument(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                    .putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/json", "text/plain",
                            "application/octet-stream"}), EXACT);
        });
        button(panel,"备份个人数据",()->exportFile(false));
        button(panel,"导出词库与常用语（旧版兼容）",()->exportFile(true));
        panel.addView(label("备份上限为 1 MiB，含至多 2000 个词条、1000 条常用语和 64 项收藏。完整 V2 备份包含收藏列表，即使当前没有收藏。旧版兼容导出只含词库与常用语。TSV 接受拼音和词条两列。",12));button(panel,"返回",this::finish);
    }
    private PersonalStore.BackupPlan pendingExport;
    private int pendingExportRequest;
    private boolean pendingExportLegacy;
    private volatile int preparationGeneration;
    private volatile boolean exportClosed;

    private int pendingReadRequest;
    private int pendingReadKind;
    private LinearLayout pendingReadOwner;
    private AlertDialog exactPreview;

    private void selectDocument(Intent intent, int kind) {
        if (busy || !foreground || exportClosed || pendingExport != null || pendingReadKind != 0) return;
        int code = DocumentPickerRequests.claim();
        if (code < 0) {
            status("文件选择次数已达上限，未打开文件选择器。");
            return;
        }
        pendingReadRequest = code;
        pendingReadKind = kind;
        pendingReadOwner = panel;
        try {
            startActivityForResult(intent, code);
        } catch (RuntimeException unavailable) {
            pendingReadKind = 0;
            pendingReadOwner = null;
            status("无法打开文件选择器，未读取文件。");
        }
    }

    private void exportFile(boolean legacy) {
        if (busy || !foreground || store == null || pendingExport != null || pendingReadKind != 0 || exportClosed) return;
        closeDataPreview();
        final int generation = preparationGeneration;
        final PersonalStore source = store;
        busy = true;
        status("正在核对备份内容…");
        io.execute(() -> {
            try {
                PersonalStore.BackupPlan plan = source.prepareBackup(legacy);
                runOnUiThread(() -> {
                    busy = false;
                    if (exportClosed || isFinishing() || isDestroyed()) return;
                    if (!foreground || generation != preparationGeneration || store != source) {
                        status("备份检查已失效，请重新选择。");
                        return;
                    }
                    int request = DocumentPickerRequests.claim();
                    if (request < 0) {
                        status("备份请求编号已用尽，未打开文件选择器。");
                        return;
                    }
                    pendingExportRequest = request;
                    pendingExportLegacy = legacy;
                    pendingExport = plan;
                    try {
                        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                                .addCategory(Intent.CATEGORY_OPENABLE)
                                .setType("application/json")
                                .putExtra(Intent.EXTRA_TITLE,
                                        legacy ? "wangshu-personal-v1.json" : "wangshu-personal.json");
                        startActivityForResult(intent, request);
                    } catch (RuntimeException unavailable) {
                        pendingExport = null;
                        status("无法打开保存位置，未导出。");
                    }
                });
            } catch (IOException | RuntimeException failure) {
                runOnUiThread(() -> {
                    busy = false;
                    if (exportClosed || isFinishing() || isDestroyed() || !foreground ||
                            generation != preparationGeneration || store != source) return;
                    status("备份检查未通过，未写入文件。");
                    if (failure instanceof PersonalStore.LegacyWordException) error(failure.getMessage());
                    else if (failure instanceof PersonalStore.StaleDataException)
                        error("本机词库已变化，请重新打开并核对。");
                    else error("请检查个人数据、未完成的保存及 1 MiB 大小限制。");
                });
            }
        });
    }
    private void showFavorites(PersonalStore.FavoriteSnapshot favorites){
        LinearLayout owner = panel;
        PersonalStore source = store;
        // Queue the recheck behind any save whose UI callback was retired by onPause.
        int renderedAt = preparationGeneration;
        refreshFavorites = () -> {
            if (renderedAt == preparationGeneration || source != store || owner != panel) return;
            DataSelection page = new DataSelection(null);
            io.execute(() -> {
                if (source.revision() == favorites.revision) return;
                runOnUiThread(() -> {
                    if (!page.current() || busy) return;
                    if (activeFavorite != null) {
                        closeFavoriteDialog();
                        status("个人数据已更新，请重新选择。");
                    }
                    if (canChooseFavorite(owner, source)) show();
                });
            });
        };
        button(panel,"添加收藏",()->{
            if (canChooseFavorite(owner, source)) chooseFavorite(favorites);
        });
        if(favorites.glyphs.isEmpty())panel.addView(label("收藏后可在键盘的表情或颜文字面板打开「收藏」。",15));
        for(String glyph:favorites.glyphs){
            EmojiCatalog.Item item=EmojiCatalog.find(glyph);
            button(panel,glyph+" · "+item.description,()->{
                if (!canChooseFavorite(owner, source)) return;
                DataSelection selected = new DataSelection(null);
                AlertDialog confirmation = new AlertDialog.Builder(this).setTitle("取消收藏？").setMessage(glyph+" · "+item.description)
                        .setNegativeButton("保留",null).setPositiveButton("取消收藏",
                                (dialog,which)->saveFavorite(dialog,selected,glyph,false,favorites.revision)).create();
                showFavoriteDialog(confirmation);
            });
        }
    }
    private boolean canChooseFavorite(LinearLayout owner, PersonalStore source) {
        return owner == panel && source == store && source != null && foreground && !busy
                && !exportClosed && !isFinishing() && !isDestroyed() && activeFavorite == null
                && activeDataPreview == null && pendingReadKind == 0 && pendingExport == null;
    }
    private void showFavoriteDialog(AlertDialog dialog) {
        activeFavorite = dialog;
        dialog.setOnDismissListener(closed -> {
            if (activeFavorite == closed) activeFavorite = null;
        });
        dialog.show();
    }
    private void closeFavoriteDialog() {
        AlertDialog dialog = activeFavorite;
        activeFavorite = null;
        if (dialog != null) dialog.dismiss();
    }
    private void chooseFavorite(PersonalStore.FavoriteSnapshot favorites){
        DataSelection selected = new DataSelection(null);
        java.util.List<EmojiCatalog.Item> choices=new java.util.ArrayList<>();
        java.util.List<String> labels=new java.util.ArrayList<>();
        for(EmojiCatalog.Item item:EmojiCatalog.items()){
            if(favorites.glyphs.contains(item.text))continue;
            choices.add(item);
            labels.add(item.text+" · "+item.description+" · "+item.pinyin);
        }
        int[] index={-1};
        AlertDialog dialog=new AlertDialog.Builder(this).setTitle("选择要收藏的表情或颜文字")
                .setSingleChoiceItems(labels.toArray(new String[0]),-1,(d,which)->{
                    if (d != activeFavorite || !selected.current() || which < 0 || which >= choices.size()) return;
                    index[0]=which;((AlertDialog)d).getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(true);
                })
                .setNegativeButton("取消",null).setPositiveButton("收藏",(d,w)->{
                    if(index[0]>=0)saveFavorite(d,selected,choices.get(index[0]).text,true,favorites.revision);
                }).create();
        dialog.setOnShowListener(d->dialog.getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(false));
        showFavoriteDialog(dialog);
    }
    private void saveFavorite(DialogInterface dialog, DataSelection selected, String glyph, boolean pin, long revision) {
        if (activeFavorite == null || activeFavorite != dialog || !activeFavorite.isShowing()
                || busy || !selected.current()) return;
        busy = true;
        closeFavoriteDialog();
        io.execute(() -> {
            try {
                // A pause or panel replacement can happen while the worker waits for the store.
                synchronized (selected.source) {
                    if (selected.closed()) throw new SelectionChanged();
                    selected.source.setFavorite(glyph, pin, revision);
                }
                runOnUiThread(() -> {
                    busy = false;
                    if (!selected.current()) return;
                    status(pin ? "已收藏。" : "已取消收藏。");
                    show();
                });
            } catch (SelectionChanged retired) {
                runOnUiThread(() -> busy = false);
            } catch (IOException failure) {
                runOnUiThread(() -> {
                    busy = false;
                    if (!selected.current()) return;
                    error(failure.getMessage());
                    if (failure instanceof PersonalStore.StaleDataException) show();
                });
            }
        });
    }
    private void showRecovery(){
        createPanel();
        panel.addView(label("个人数据暂不可读",24));
        panel.addView(label("你可以预览本机留存的副本，或选择以前导出的词库与常用语 JSON 备份。确认恢复后，故障原件会单独保存在本机。",14));
        operationStatus=label("",12);panel.addView(operationStatus);
        button(panel,"预览本机副本",()->prepareRecovery(null));
        button(panel,"选择 JSON 备份",()->{
            if(busy)return;
            closeDataPreview();
            selectDocument(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                    .putExtra(Intent.EXTRA_MIME_TYPES,new String[]{"application/json","text/plain","application/octet-stream"}),RECOVER);
        });
        button(panel,"重新读取",()->{if(!busy)openStore();});
        button(panel,"返回",this::finish);
    }
    private void prepareRecovery(android.net.Uri uri) {
        if (busy || exportClosed || isFinishing() || isDestroyed()) return;
        closeDataPreview();
        DataSelection selected = new DataSelection(uri);
        busy = true;
        status("正在核对可恢复的副本…");
        io.execute(() -> {
            try {
                PersonalRecoveryFiles.Plan plan = PersonalStore.prepareRecovery(this, selected.read());
                runOnUiThread(() -> {
                    busy = false;
                    if (selected.current()) showRecoveryPreview(plan, selected);
                });
            } catch (IOException | RuntimeException failure) {
                runOnUiThread(() -> {
                    busy = false;
                    if (!selected.current()) return;
                    status("预览未完成，原文件未修改。");
                    error(failure instanceof IOException ? failure.getMessage() : "无法读取所选备份，请检查文件权限。");
                });
            }
        });
    }

    // One review owns one selection. Keep its original bytes only in memory.
    // Provider I/O stays on the worker, outside the personal store lock.
    private final class DataSelection {
        final android.net.Uri uri;
        final int generation = preparationGeneration;
        final LinearLayout owner = panel;
        final PersonalStore source = store;
        private byte[] reviewed;

        DataSelection(android.net.Uri uri) { this.uri = uri; }

        byte[] readForPage() throws IOException {
            if (closed()) throw new SelectionChanged();
            byte[] bytes = uri == null ? null : importBytes(uri);
            if (closed()) throw new SelectionChanged();
            return bytes;
        }

        byte[] read() throws IOException {
            reviewed = readForPage();
            return reviewed;
        }

        private boolean closed() {
            return exportClosed || generation != preparationGeneration || owner != panel
                    || source != store || isFinishing() || isDestroyed();
        }

        boolean current() {
            return foreground && !closed();
        }

        void verify() throws SelectionChanged {
            if (closed()) throw new SelectionChanged();
            if (uri == null) return; // Local recovery validates its own file identities and bytes.
            final byte[] again;
            try {
                again = readForPage();
            } catch (IOException | RuntimeException unreadable) {
                throw new SelectionChanged();
            }
            if (closed() || !java.util.Arrays.equals(reviewed, again)) throw new SelectionChanged();
        }
    }

    private static final class SelectionChanged extends IOException {}

    private void selectionChanged() {
        runOnUiThread(() -> {
            busy = false;
            if (!exportClosed && !isFinishing() && !isDestroyed())
                status("页面或文件已变化，或所选文件无法读取。本次未写入，请重新预览。");
        });
    }

    private void closeDataPreview() {
        AlertDialog previous = activeDataPreview;
        activeDataPreview = null;
        exactPreview = null;
        if (previous != null) previous.dismiss();
    }
    private boolean takeDataPreview(DialogInterface dialog) {
        if (dialog != activeDataPreview) return false;
        exactPreview = null;
        activeDataPreview = null;
        return true;
    }
    private void showDataPreview(AlertDialog preview, String cancelMessage) {
        closeDataPreview();
        activeDataPreview = preview;
        preview.setOnCancelListener(dialog -> {
            if (takeDataPreview(dialog)) status(cancelMessage);
        });
        preview.setOnDismissListener(this::takeDataPreview);
        preview.show();
    }
    private void showRecoveryPreview(PersonalRecoveryFiles.Plan plan, DataSelection selected){
        busy=false;
        if(isFinishing()||isDestroyed())return;
        status("等待确认，原文件未修改。");
        String canceled = "已取消恢复，原文件未修改。";
        AlertDialog preview=new AlertDialog.Builder(this).setTitle("故障恢复预览")
                .setMessage(plan.source+"含 "+plan.words+" 个词条、"+plan.phrases+
                        " 条常用语、"+plan.favorites+" 项收藏。确认后以这份副本恢复使用，故障原件另存于应用的私有目录。")
                .setNegativeButton("取消",(dialog,which)->{if(takeDataPreview(dialog))status(canceled);})
                .setPositiveButton("确认恢复",(dialog,which)->{if(takeDataPreview(dialog))confirmRecovery(plan, selected);})
                .create();
        showDataPreview(preview,canceled);
    }
    private void confirmRecovery(PersonalRecoveryFiles.Plan plan, DataSelection selected) {
        if (busy || !selected.current()) return;
        busy=true;status("正在保留故障文件并恢复…");
        io.execute(()->{
            try{
                selected.verify();
                File archive=PersonalStore.recover(this,plan);
                runOnUiThread(()->{
                    busy=false;
                    if(isFinishing()||isDestroyed())return;
                    status("恢复已完成。故障原件保存在 "+archive.getName()+"。");
                    openStore();
                });
            } catch (SelectionChanged changed) {
                selectionChanged();
            } catch (IOException | SecurityException failure) {
                runOnUiThread(()->{
                    busy=false;status("恢复未确认，请重新预览或读取。");
                    error(failure instanceof PersonalStore.StaleDataException?failure.getMessage():
                            "未能确认恢复。请检查本机存储，再重新预览；已保留的故障文件仍在本机。");
                });
            }
        });
    }
    private void edit(PersonalStore.EntrySource source, int index, JSONObject item) {
        if (!foreground || isFinishing() || isDestroyed()) return;
        if (busy) {
            Toast.makeText(this, "文件操作进行中，请稍候", Toast.LENGTH_SHORT).show();
            return;
        }
        if (!source.current(store) || !tab.equals(source.type)) {
            status("个人数据已更新，请在新列表中重新选择。");
            show();
            return;
        }
        String key = item == null ? "" : item.optString(source.type.equals("words") ? "pinyin" : "shortcut", "");
        String text = item == null ? "" : item.optString("text", "");
        openEntryEditor(new EntryDraft(source, index, item, key, text));
    }

    private void openEntryEditor(EntryDraft draft) {
        closeEntryEditor();
        boolean words = draft.source.type.equals("words");
        LinearLayout fields = new LinearLayout(this);
        fields.setOrientation(LinearLayout.VERTICAL);
        fields.setPadding(dp(20), dp(8), dp(20), dp(8));

        EditText key = new VoiceEditText(this);
        key.setSingleLine(true);
        key.setHint(words ? "全拼，例如 wangshu（ü 用 v）" : "可选英文简称，例如 thanks");
        key.setContentDescription(words ? "词条拼音" : "常用语简称");
        key.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        key.setText(draft.key);
        fields.addView(key);

        EditText value = new VoiceEditText(this);
        value.setHint(words ? "词条文字" : "常用语内容（支持换行）");
        value.setContentDescription("个人条目内容");
        value.setMinLines(words ? 1 : 3);
        value.setMaxLines(8);
        value.setInputType(android.text.InputType.TYPE_CLASS_TEXT | (words ? 0 : android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE));
        value.setText(draft.text);
        fields.addView(value);

        AlertDialog dialog = new AlertDialog.Builder(this)
            .setTitle(draft.index < 0 ? (words ? "添加词条" : "添加常用语") : "编辑条目")
            .setView(fields).setPositiveButton("保存", null).setNegativeButton("取消", null)
            .setNeutralButton(draft.index >= 0 ? "删除" : null, null).create();
        EntryEditor editor = new EntryEditor(draft, dialog, key, value);
        activeEntryEditor = editor;
        dialog.setOnDismissListener(ignored -> {
            if (activeEntryEditor != editor) return;
            closeEntryEditor();
            if (foreground && !busy && !isFinishing() && !isDestroyed() && !draft.source.current(store))
                show();
        });
        dialog.setOnShowListener(ignored -> {
            if (!draft.source.current(store)) {
                // The paused draft remains available to copy, never to overwrite a replacement.
                editor.value.setError("个人数据已更新。请保留需要的草稿，再关闭并重新选择。");
                dialog.getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(false);
                if (draft.index >= 0) dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setEnabled(false);
                return;
            }
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> saveEntry(editor));
            if (draft.index >= 0) {
                dialog.getButton(AlertDialog.BUTTON_NEUTRAL)
                    .setOnClickListener(view -> confirmEntryDelete(editor));
            }
        });
        dialog.show();
    }

    private void closeEntryEditor() {
        EntryEditor editor = activeEntryEditor;
        activeEntryEditor = null;
        closeEntryDelete();
        if (editor != null) editor.dialog.dismiss();
    }

    private void closeEntryDelete() {
        AlertDialog confirmation = activeEntryDelete;
        activeEntryDelete = null;
        if (confirmation != null) confirmation.dismiss();
    }

    private boolean canWriteEntry(EntryEditor editor) {
        return foreground && !busy && !isFinishing() && !isDestroyed()
            && editor == activeEntryEditor && editor.dialog.isShowing();
    }

    private void saveEntry(EntryEditor editor) {
        if (!canWriteEntry(editor) || activeEntryDelete != null) return;
        EntryDraft draft = editor.draft;
        String key = editor.key.getText().toString();
        String value = editor.value.getText().toString();
        if (!canWriteEntry(editor) || activeEntryDelete != null) return;
        try {
            store.saveEntry(draft.source, draft.index, draft.item, key, value);
        } catch (IOException failure) {
            editor.value.setError(failure.getMessage());
            return;
        }
        activeEntryEditor = null;
        ((android.view.inputmethod.InputMethodManager) getSystemService(INPUT_METHOD_SERVICE))
            .hideSoftInputFromWindow(editor.value.getWindowToken(), 0);
        editor.dialog.dismiss();
        show();
    }

    private void confirmEntryDelete(EntryEditor editor) {
        if (!canWriteEntry(editor) || activeEntryDelete != null) return;
        EntryDraft draft = editor.draft;
        AlertDialog confirmation = new AlertDialog.Builder(this).setTitle("删除此条目？")
            .setMessage("只删除这条个人数据，不影响内置词库。").setNegativeButton("取消", null)
            .setPositiveButton("删除", (dialog, which) -> {
                AlertDialog current = activeEntryDelete;
                if (current == null || current != dialog || !current.isShowing() || !canWriteEntry(editor)) return;
                closeEntryDelete();
                if (!canWriteEntry(editor) || activeEntryDelete != null) return;
                try {
                    store.deleteEntry(draft.source, draft.index, draft.item);
                } catch (IOException failure) {
                    error(failure instanceof PersonalStore.UnconfirmedSaveException
                        || failure instanceof PersonalStore.StaleDataException
                        ? failure.getMessage() : "删除未完成，请重新打开后检查");
                    return;
                }
                closeEntryEditor();
                show();
            }).create();
        activeEntryDelete = confirmation;
        confirmation.setOnDismissListener(dialog -> {
            if (dialog == activeEntryDelete) activeEntryDelete = null;
        });
        confirmation.show();
    }

    @Override protected void onPause() {
        ++preparationGeneration;
        closeFavoriteDialog();
        if (activeDataPreview != null) {
            boolean exact = exactPreview != null;
            closeDataPreview();
            status(exact ? "替换预览已关闭，请重新选择备份。" : "预览已关闭，请重新核对数据。");
        }
        foreground = false;
        EntryEditor editor = activeEntryEditor;
        if (editor != null && editor.dialog.isShowing()) {
            EntryDraft draft = editor.draft;
            pausedEntryDraft = new EntryDraft(draft.source, draft.index, draft.item,
                editor.key.getText().toString(), editor.value.getText().toString());
        }
        closeEntryEditor();
        super.onPause();
    }

    @Override protected void onResume() {
        super.onResume();
        foreground = true;
        if (refreshFavorites != null && !exportClosed && !isFinishing() && !isDestroyed())
            refreshFavorites.run();
        EntryDraft draft = pausedEntryDraft;
        pausedEntryDraft = null;
        if (draft != null && !isFinishing() && !isDestroyed()) openEntryEditor(draft);
    }

    @Override protected void onSaveInstanceState(Bundle out){out.putInt(DocumentPickerRequests.STATE_KEY, DocumentPickerRequests.nextCode());out.putString("tab",tab);super.onSaveInstanceState(out);}
    private void error(String message){if(!isFinishing()&&!isDestroyed())new AlertDialog.Builder(this).setTitle("未完成").setMessage(message).setPositiveButton("知道了",null).show();}
    private void status(String message){operationMessage=message;if(operationStatus!=null)operationStatus.setText(message);}
    private byte[] importBytes(android.net.Uri uri)throws IOException {
        try(InputStream in=getContentResolver().openInputStream(uri)){return PersonalStore.read(in);}
        catch(IOException e){if("文件超过 1 MiB 限制".equals(e.getMessage()))throw e;throw new IOException("无法读取所选文件，请检查文件权限后重新选择",e);}
    }
    private void prepareExact(android.net.Uri uri, LinearLayout owner) {
        if (owner == null || owner != panel || store == null || busy) return;
        DataSelection selected = new DataSelection(uri);
        busy = true;
        status("正在核对完整 V2 备份，尚未写入。");
        io.execute(() -> {
            try {
                PersonalStore.ExactPreview plan = selected.source.prepareExact(selected.readForPage());
                runOnUiThread(() -> {
                    busy = false;
                    if (!selected.current()) return;
                    String canceled = "已取消替换，本机数据未修改。";
                    status("完整备份已核对，等待确认。");
                    AlertDialog preview = new AlertDialog.Builder(this).setTitle("确认替换本机个人数据？")
                            .setMessage("将移除 " + plan.removedWords + " 个词条、" + plan.removedPhrases
                                    + " 条常用语、" + plan.removedFavorites + " 项收藏。\n替换后共有 "
                                    + plan.words + " 个词条、" + plan.phrases + " 条常用语、"
                                    + plan.favorites + " 项收藏。\n将保留原文件副本。要保留当前条目请取消并选择合并。")
                            .setNegativeButton("取消", (dialog, which) -> {
                                if (takeDataPreview(dialog)) status(canceled);
                            })
                            .setPositiveButton("确认替换", (dialog, which) -> {
                                if (takeDataPreview(dialog) && !busy && selected.current())
                                    confirmExact(selected, plan);
                            }).create();
                    showDataPreview(preview, canceled);
                    exactPreview = preview;
                });
            } catch (IOException | RuntimeException ex) {
                runOnUiThread(() -> {
                    busy = false;
                    if (selected.current()) {
                        status("完整备份预览失败，未替换。");
                        error(ex instanceof IOException ? ex.getMessage() : "请重新选择可读的完整 V2 备份。");
                    }
                });
            }
        });
    }

    private void confirmExact(DataSelection selected, PersonalStore.ExactPreview plan) {
        busy = true;
        status("正在复核并保留原文件，请稍候。");
        io.execute(() -> {
            String result;
            try {
                // ExactPreview already retains and compares the bytes it reviewed.
                byte[] reread = selected.readForPage();
                File archive = selected.source.confirmExact(plan, reread);
                result = "已按完整备份替换。原文件保留在应用内 " + archive.getName() + "。";
            } catch (SelectionChanged changed) {
                selectionChanged();
                return;
            } catch (PersonalStore.StaleDataException stale) {
                result = "备份或本机数据已变化，请核对当前内容并重新预览。";
            } catch (IOException | RuntimeException failure) {
                result = "替换未确认，请保留原件并重新核对本机数据。";
            }
            String message = result;
            runOnUiThread(() -> {
                busy = false;
                if (exportClosed || isFinishing() || isDestroyed()) return;
                status(message);
                show();
            });
        });
    }

    private void importPreview(String format, PersonalStore.ImportPreview plan, DataSelection selected){
        busy=false;
        status("已验证 "+format+" 文件，等待确认；尚未写入。");
        String canceled = "已取消导入，本机数据未修改。";
        AlertDialog preview=new AlertDialog.Builder(this).setTitle("合并导入预览")
                .setMessage("已验证 "+format+" 格式。\n新增 "+plan.addedWords+" 个词条、"+plan.addedPhrases+
                        " 条常用语、"+plan.addedFavorites+" 项收藏。\n合并后将有 "+plan.wordCount+" 个词条、"+plan.phraseCount+
                        " 条常用语、"+plan.favoriteCount+" 项收藏。保留已有顺序。拼音忽略大小写和单引号，同音不同词保留，重复记录只保留一份。本机个人数据变化后，请重新预览。")
                .setNegativeButton("取消",(dialog,which)->{if(takeDataPreview(dialog))status(canceled);})
                .setPositiveButton("确认合并",(dialog,which)->{if(takeDataPreview(dialog))confirmMerge(plan, selected);})
                .create();
        showDataPreview(preview,canceled);
    }
    private void confirmMerge(PersonalStore.ImportPreview plan, DataSelection selected) {
        if (busy || !selected.current()) return;
        busy = true;
        status("正在合并保存，请稍候…");
        io.execute(() -> {
            try {
                selected.verify();
                selected.source.confirmImport(plan);
                runOnUiThread(() -> {
                    busy = false;
                    if (isFinishing() || isDestroyed()) return;
                    status("合并已完成，词库与常用语已保存在本机。");
                    show();
                });
            } catch (SelectionChanged changed) {
                selectionChanged();
            } catch (PersonalStore.StaleDataException stale) {
                runOnUiThread(() -> {
                    busy = false;
                    if (isFinishing() || isDestroyed()) return;
                    status("本机个人数据已变化，本次导入未写入。请重新选择并预览文件。");
                    show();
                });
            } catch (IOException failure) {
                runOnUiThread(() -> {
                    busy = false;
                    if (isFinishing() || isDestroyed()) return;
                    boolean uncertain = failure instanceof PersonalStore.UnconfirmedSaveException;
                    status(uncertain ? failure.getMessage() : "合并未完成，请检查本机存储。");
                    error(uncertain ? failure.getMessage() : "未能完成合并，请检查容量或本机存储空间。");
                });
            }
        });
    }
    @Override protected void onActivityResult(int code, int result, Intent intent) {
        super.onActivityResult(code, result, intent);
        if (exportClosed || isFinishing() || isDestroyed()) return;
        boolean exporting = pendingExport != null && code == pendingExportRequest;
        if (!exporting && (pendingReadKind == 0 || code != pendingReadRequest)) return;
        final int request = exporting ? 0 : pendingReadKind;
        if (!exporting) {
            LinearLayout owner = pendingReadOwner;
            pendingReadKind = 0;
            pendingReadOwner = null;
            if (owner == null || owner != panel) return;
        }
        PersonalStore.BackupPlan selected = exporting ? pendingExport : null;
        final boolean legacy = pendingExportLegacy;
        if (exporting) pendingExport = null;
        if (result != RESULT_OK || intent == null || intent.getData() == null || busy) {
            if (exporting && !busy) status("已取消备份。");
            return;
        }
        android.net.Uri uri = intent.getData();
        if (exporting && (exportClosed || isFinishing() || isDestroyed())) return;
        if (!"content".equals(uri.getScheme()) || uri.getAuthority() == null ||
                uri.getAuthority().isEmpty()) {
            status("文件位置无效，未读写文件。");
            return;
        }
        if (request == RECOVER) { prepareRecovery(uri); return; }
        if (request == EXACT) { prepareExact(uri, panel); return; }
        DataSelection review = request == IMPORT ? new DataSelection(uri) : null;
        busy = true;
        status(request == IMPORT ? "正在验证导入文件，尚未写入…" : "正在写入所选备份文件…");
        io.execute(()->{try{
            if(request==IMPORT){
                PersonalStore.ImportData parsed = PersonalStore.importFile(review.read());
                PersonalStore.ImportPreview plan = review.source.prepareImport(parsed.data);
                runOnUiThread(() -> {
                    busy = false;
                    if (review.current()) importPreview(parsed.format, plan, review);
                });
            }
            else {
                if (exportClosed || isFinishing() || isDestroyed()) return;
                byte[] bytes = store.confirmBackup(selected, legacy);
                ContentResolver resolver = getContentResolver();
                // Opening with "wt" can truncate. Finish a claimed write and its readback.
                if (exportClosed || isFinishing() || isDestroyed()) return;
                VerifiedBackup.write(resolver, uri, bytes);
                runOnUiThread(()->{busy=false;if(!isFinishing()&&!isDestroyed()){status("备份已写入并读回核对。");Toast.makeText(this,"备份文件已核对",Toast.LENGTH_LONG).show();}});
            }
        }catch(Exception e){runOnUiThread(()->{
            busy=false;
            if (review != null && !review.current()) return;
            status("文件操作未完成，个人数据未替换。");
            if (request != IMPORT && e instanceof PersonalStore.StaleDataException)
                error("所选备份内容已变化，未写入个人数据。请重新核对并选择文件。");
            else if(request!=IMPORT) error("导出结果未确认，请保留原备份并核对所选文件。");
            else if(e instanceof IOException) error("导入未写入。\n"+e.getMessage());
            else error("文件操作未完成，个人词库未替换。请检查所选文件权限或本机存储空间。");
        });}});
    }
    @Override protected void onDestroy() {
        exportClosed = true;
        refreshFavorites = null;
        closeFavoriteDialog();
        pendingReadOwner = null;
        pendingReadKind = 0;
        pendingExport = null;
        foreground = false;
        pausedEntryDraft = null;
        closeEntryEditor();
        closeDataPreview();
        io.shutdown();
        super.onDestroy();
    }
}
