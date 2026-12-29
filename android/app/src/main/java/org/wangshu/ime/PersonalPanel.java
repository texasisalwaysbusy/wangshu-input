package org.wangshu.ime;

import android.content.*;
import android.view.*;
import android.widget.*;
import org.json.*;
import java.util.*;

/** Native keyboard panels. Clipboard is opt-in and every new opening starts there. */
final class PersonalPanel {
    interface Host {
        // Hosts that snapshot again before committing must carry the check to the final write.
        default Object bindClipboard(Object owner,java.util.function.BooleanSupplier check){
            return check.getAsBoolean()?owner:null;
        }
        // Unlike clipboard policy checks, a phrase receipt is an in-memory identity check.
        default Object bindPhrase(Object owner, java.util.function.BooleanSupplier check) {
            return bindClipboard(owner, check);
        }
        Context context();boolean insert(Object owner,String value);void close();void redraw();boolean privateInput();SplitSelection.Snapshot snapshot();Object splitOwner();boolean splitCurrent(Object owner);SplitSelection.Snapshot snapshotSplit(Object owner);boolean replaceSplit(Object owner,SplitSelection.Snapshot before,int start,int end,String value,int caretAfter);}
    private final Host host;private final Context c;private boolean phrases;private EntryRef splitSource;private SplitSelection split;private ArrayList<String> tokens;private int tokenPage;
    private ClipboardStore.ClearPreview clearPreview;
    private long viewGeneration;private Object splitEditorOwner;
    // Each button belongs to one rendering. A read from the editor or
    // history may synchronously rebuild this panel before the click returns.
    private boolean dispatching;
    private long dispatchGeneration;

    boolean actionCurrent() {
        return !dispatching || dispatchGeneration == viewGeneration;
    }

    private void dispatch(long generation, Runnable click) {
        if (dispatching || generation != viewGeneration) return;
        dispatchGeneration = generation;
        dispatching = true;
        try {
            click.run();
        } finally {
            dispatching = false;
        }
    }

    PersonalPanel(Host value){host=value;c=host.context();}
    void open(){phrases=false;resetSplit();}
    boolean splitSelectionChanged(){
        SplitSelection active=split;
        return active!=null&&active.invalidateIfChanged()&&active==split;
    }
    void resetSplit(){viewGeneration++;splitSource=null;split=null;tokens=null;tokenPage=0;splitEditorOwner=null;clearPreview=null;}
    private boolean current(long generation,Object owner){try{return generation==viewGeneration&&host.splitCurrent(owner)&&generation==viewGeneration;}catch(RuntimeException unavailable){return false;}}
    private boolean historyHidden(){try{return host.privateInput();}catch(RuntimeException unavailable){return true;}}
    private int dp(int n){return Math.round(n*c.getResources().getDisplayMetrics().density);}
    private LinearLayout column(){LinearLayout l=new LinearLayout(c);l.setOrientation(LinearLayout.VERTICAL);return l;}
    private LinearLayout row(){LinearLayout l=new LinearLayout(c);l.setGravity(Gravity.CENTER);return l;}
    private Button button(String text,Runnable click){Button b=new Button(c);b.setText(text);b.setAllCaps(false);b.setTextColor(c.getColor(R.color.ink));b.setTextSize(14);b.setMinWidth(0);b.setMinimumWidth(0);b.setPadding(dp(4),dp(3),dp(4),dp(3));b.setMaxLines(1);b.setEllipsize(android.text.TextUtils.TruncateAt.END);b.setAutoSizeTextTypeUniformWithConfiguration(10,14,1,android.util.TypedValue.COMPLEX_UNIT_SP);KeyboardSkin.key(c,b,false);final long generation=viewGeneration;b.setOnClickListener(v->dispatch(generation, click));return b;}
    private void action(LinearLayout row,String title,float weight,int height,Runnable click){row.addView(button(title,click),new LinearLayout.LayoutParams(0,dp(height),weight));}
    private void text(LinearLayout target,String content){TextView v=new TextView(c);v.setText(content);v.setTextColor(c.getColor(R.color.muted));v.setTextSize(14);v.setPadding(dp(12),dp(10),dp(12),dp(10));target.addView(v);}
    private void failure(Exception error){Toast.makeText(c,error instanceof PersonalStore.UnconfirmedSaveException||error instanceof PersonalStore.StaleDataException||error instanceof ClipboardStore.UnconfirmedSaveException||error instanceof ClipboardStore.StaleClearException||error instanceof ClipboardStore.StaleEntryException?error.getMessage():"操作未完成，请重新打开后检查",Toast.LENGTH_LONG).show();}
    // A failed settings load also returns the seven-day default. Never use that
    // fallback to discard history or resume a pending action.
    private boolean historyReady() {
        try { return AppPreferences.writable(c); }
        catch (RuntimeException unavailable) { return false; }
    }
    // An existing history row remains usable when recording is off. Its position is not its identity.
    private final class EntryRef {
        final ClipboardStore history;
        final String id,text;
        final PersonalStore.PhraseSource phrase;
        EntryRef(ClipboardStore history, PersonalStore.PhraseSource phrase, String id, String text) {
            this.history=history;this.phrase=phrase;this.id=id;this.text=text;
        }
        void check()throws java.io.IOException {
            if (phrase != null) { phrase.check(); return; }
            AppPreferences.withClipboardPolicy(c, false, days -> {
                check(days);
                return null;
            });
        }
        void check(int days)throws java.io.IOException {
            history.requireVisible(id,text,System.currentTimeMillis(),days);
        }
        Object bind(Object owner){
            if(phrase!=null)return host.bindPhrase(owner,phrase);
            return host.bindClipboard(owner,()->{
                try{
                    return AppPreferences.withClipboardPolicy(c, false, days -> {
                        history.checkLive(id, text, System.currentTimeMillis(), days);
                        return true;
                    });
                }catch(java.io.IOException|RuntimeException changed){return false;}
            });
        }
        boolean available(){
            try{check();return true;}
            catch(java.io.IOException|RuntimeException error){failure(error);return false;}
        }
    }
    private void previewClear(){
        if(historyHidden() || !historyReady())return;
        try{
            if(clearPreview==null){
                ClipboardStore.ClearPreview preview=ClipboardStore.get(c).previewClear();
                if(preview.count==0)return;
                clearPreview=preview;
            }else clearPreview=null;
            host.redraw();
        }catch(java.io.IOException error){failure(error);}
    }
    View build(boolean compact,int height){
        final long generation=++viewGeneration;
        if (splitSource != null) {
            boolean visible = !historyHidden() && (splitSource.history == null || historyReady());
            if (generation != viewGeneration) return column();
            if (visible) return splitView(compact, height);
            resetSplit();
            return build(compact, height);
        }
        LinearLayout panel=column(),header=row();action(header,"返回",1,height,host::close);action(header,"剪贴板",2,height,()->{phrases=false;clearPreview=null;host.redraw();});action(header,"常用语",2,height,()->{phrases=true;clearPreview=null;host.redraw();});action(header,phrases?"＋":"清空",1,height,()->{if(phrases)c.startActivity(new Intent(c,PersonalActivity.class).putExtra("phrases",true).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));else previewClear();});header.getChildAt(1).setContentDescription("剪贴板标签");header.getChildAt(2).setContentDescription("常用语标签");header.getChildAt(1).setSelected(!phrases);header.getChildAt(2).setSelected(phrases);KeyboardSkin.key(c,header.getChildAt(1),!phrases);KeyboardSkin.key(c,header.getChildAt(2),phrases);panel.addView(header);
        if(historyHidden()){clearPreview=null;text(panel,"此输入框不展示个人历史或常用语");return panel;}
        final Object editorOwner=host.splitOwner();
        if(generation!=viewGeneration)return panel;
        if(historyHidden()){clearPreview=null;text(panel,"此输入框不展示个人历史或常用语");return panel;}
        if (!phrases && !historyReady()) {
            clearPreview = null;
            header.getChildAt(3).setEnabled(false);
            text(panel, "暂时无法核对保存期限，历史记录已保留。请检查设置后重新打开。");
            LinearLayout footer = row();
            action(footer, "历史设置", 1, 40, () -> c.startActivity(new Intent(c, ClipboardSettingsActivity.class)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)));
            panel.addView(footer);
            return panel;
        }
        ClipboardStore.ClearPreview preview=clearPreview;
        if(preview!=null){
            text(panel,"清空这 "+preview.count+" 条历史，包括置顶？系统剪贴板保留。");
            LinearLayout confirmation=row();
            action(confirmation,"取消",1,height,()->{clearPreview=null;host.redraw();});
            action(confirmation,"确认清空",1,height,()->{
                if(!current(generation,editorOwner)||historyHidden()||
                        generation!=viewGeneration||clearPreview!=preview)return;
                clearPreview=null;
                if (!historyReady()) { host.redraw(); return; }
                try {
                    ClipboardStore history = ClipboardStore.get(c);
                    AppPreferences.withClipboardPolicy(c, false, days -> {
                        history.confirmClear(preview);
                        return null;
                    });
                }
                catch(java.io.IOException error){failure(error);}
                host.redraw();
            });
            panel.addView(confirmation);
            return panel;
        }
        ScrollView scroll=new ScrollView(c);LinearLayout list=column();scroll.addView(list);panel.addView(scroll,new LinearLayout.LayoutParams(-1,dp(compact?100:180)));
        try{
            ClipboardStore history=phrases?null:ClipboardStore.get(c);
            PersonalStore.PhraseRows phraseRows = phrases ? PersonalStore.get(c).panelPhrases() : null;
            JSONArray items = phraseRows != null ? phraseRows.items
                    : AppPreferences.withClipboardPolicy(c, false,
                            days -> history.list(System.currentTimeMillis(), days));
            if(!phrases&&!AppPreferences.open(c,"clipboard").getBoolean("enabled",false))text(list,"历史记录已关闭，已有条目仍可管理。可在下方设置中主动开启。");
            if(items.length()==0)text(list,phrases?"还没有常用语，点击右上角＋添加。":"暂无保存的历史。只有开启记录后才保存纯文本。");
            for(int i=0;i<items.length();i++){JSONObject item=items.getJSONObject(i);String value=item.getString("text");final int index=i;String id=phrases?"":item.getString("id");boolean pin=!phrases&&item.getBoolean("pinned");
                FrameLayout card=new FrameLayout(c);LinearLayout operations=column();LinearLayout first=row(),second=row();operations.addView(first);operations.addView(second);
                final boolean phraseRow = phrases;
                final EntryRef source=new EntryRef(history,phraseRows==null?null:phraseRows.source,id,value);
                action(first,"拆词",1,48,()->startSplit(source,generation,editorOwner));
                action(first,"编辑",1,48,()->{
                    if (!current(generation, editorOwner)) return;
                    if (phraseRow) c.startActivity(new Intent(c,PersonalActivity.class).putExtra("phrases",true).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                    else if(source.available()) edit(id);
                });
                if (!phraseRow) {
                    action(first,pin?"取消置顶":"置顶",1,48,()->{
                        if (!current(generation, editorOwner)) return;
                        try {
                            AppPreferences.withClipboardPolicy(c, false, days -> {
                                synchronized (history) {
                                    source.check(days);
                                    history.pin(id,value,!pin);
                                }
                                return null;
                            });
                            host.redraw();
                        } catch (Exception e) { failure(e); }
                    });
                    action(second,"＋ 常用语",2,48,()->{
                        if (current(generation, editorOwner) && source.available()) savePhrase(source,value);
                    });
                }
                action(second,"删除",1,48,()->{
                    if (!current(generation, editorOwner)) return;
                    try {
                        if (phraseRow) source.phrase.removeRow(index,item);
                        else {
                            AppPreferences.withClipboardPolicy(c, false, days -> {
                                synchronized (history) {
                                    source.check(days);
                                    history.remove(id,value,pin);
                                }
                                return null;
                            });
                        }
                        host.redraw();
                    } catch (Exception e) { failure(e); }
                });
                FrameLayout.LayoutParams back=new FrameLayout.LayoutParams(dp(280),dp(100),Gravity.END);card.addView(operations,back);
                LinearLayout front=row();front.setBackgroundColor(c.getColor(R.color.paper));Button body=button((pin?"置顶 · ":"")+value,()->{if(!current(generation,editorOwner)||!source.available()||!actionCurrent())return;if(!host.insert(source.bind(editorOwner),value))Toast.makeText(c,"插入结果未确认或输入位置已变化，请核对；未自动重试",Toast.LENGTH_LONG).show();});body.setMaxLines(3);body.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);body.setContentDescription((phrases?"插入常用语 ":"插入剪贴板条目 ")+(i+1));front.addView(body,new LinearLayout.LayoutParams(0,-1,1));Button more=button("⋯",()->{float distance=Math.min(dp(280),Math.max(0,card.getWidth()-dp(44)));front.animate().translationX(front.getTranslationX()!=0?0:front.getLayoutDirection()==View.LAYOUT_DIRECTION_RTL?distance:-distance).setDuration(180).start();});more.setContentDescription((phrases?"常用语更多操作 ":"剪贴板更多操作 ")+(i+1));front.addView(more,new LinearLayout.LayoutParams(dp(44),-1));card.addView(front,new FrameLayout.LayoutParams(-1,dp(100)));LinearLayout.LayoutParams entry=new LinearLayout.LayoutParams(-1,dp(100));entry.setMargins(dp(3),dp(3),dp(3),dp(3));list.addView(card,entry);
            }
        }catch(Exception e){text(list,e instanceof ClipboardStore.UnconfirmedSaveException?e.getMessage():"本地数据暂不可读，文件保留，请在设置中检查。");}
        LinearLayout footer=row();action(footer,phrases?"管理常用语":"历史设置",1,40,()->c.startActivity(new Intent(c,phrases?PersonalActivity.class:ClipboardSettingsActivity.class).putExtra("phrases",phrases).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)));panel.addView(footer);return panel;
    }
    private void edit(String id){c.startActivity(new Intent(c,ClipboardEditActivity.class).putExtra("id",id).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));}
    private void savePhrase(EntryRef source, String value) {
        try {
            if (source.phrase != null) source.phrase.saveSelection(value);
            else PersonalStore.get(c).putPhrase(-1,value,"");
            Toast.makeText(c,"已加入常用语",Toast.LENGTH_SHORT).show();
        } catch (Exception e) { failure(e); }
    }
    private void startSplit(EntryRef source,long generation,Object owner){
        if(!current(generation,owner)||!source.available())return;
        ArrayList<String> nextTokens = tokenize(source.text);
        if (nextTokens.isEmpty()) return;
        SplitSelection next = new SplitSelection(new SplitSelection.Editor() {
            public boolean current() { return host.splitCurrent(owner); }
            public SplitSelection.Snapshot read() { return host.snapshotSplit(owner); }
            public boolean replace(SplitSelection.Snapshot before, int start, int end, String value, int caretAfter) {
                // A source mutation may have occurred during the host snapshot. An explicit undo
                // needs only its original editor and exact span, never a new copy of the source.
                if(!value.isEmpty())try{source.check();}catch(java.io.IOException changed){return false;}
                return host.replaceSplit(value.isEmpty()?owner:source.bind(owner), before, start, end, value, caretAfter);
            }
        });
        // A snapshot may synchronously trigger lifecycle cleanup or a newer panel.
        if(!current(generation,owner)||!source.available()||generation!=viewGeneration)return;
        splitSource=source;tokens=nextTokens;tokenPage=0;split=next;splitEditorOwner=owner;host.redraw();
    }
    static ArrayList<String> tokenize(String value) {
        ArrayList<String> tokens = new ArrayList<>();
        GraphemeMap boundaries = new GraphemeMap(value);
        if (!boundaries.available()) return tokens;
        StringBuilder latin = new StringBuilder();
        for (int previous = 0; previous < value.length();) {
            int next = boundaries.following(previous);
            String piece = value.substring(previous, next);
            char first = piece.charAt(0);
            if (piece.length() == 1 && first < 128 && (Character.isLetterOrDigit(first) || first == '_')) {
                latin.append(piece);
            } else {
                if (latin.length() > 0) {
                    tokens.add(latin.toString());
                    latin.setLength(0);
                }
                tokens.add(piece);
            }
            previous = next;
        }
        if (latin.length() > 0) tokens.add(latin.toString());
        return tokens;
    }
    private void saveSplitPhrase(SplitSelection active, Object owner, long generation) {
        if (!current(generation, owner) || split != active) return;
        EntryRef source = splitSource;
        String value = active.selectedText();
        if (!value.isEmpty() && source != null && source.available() && generation == viewGeneration
                && split == active && current(generation, owner)) savePhrase(source, value);
    }
    private View splitView(boolean compact,int height){final SplitSelection active=split;final Object owner=splitEditorOwner;final long generation=viewGeneration;LinearLayout panel=column(),header=row();action(header,"返回",1,height,()->{resetSplit();host.redraw();});action(header,"＋ 常用语",2,height,()->saveSplitPhrase(active,owner,generation));header.getChildAt(1).setEnabled(active.ready()&&!active.selectedText().isEmpty());panel.addView(header);text(panel,active.ready()?"按点击先后直接输入 · 再点撤回本块":"当前拆词会话暂不可核对；操作已暂停，选中标记已隐藏。文字可能已改变，请检查编辑器；不会自动重试或撤回。");ScrollView scroll=new ScrollView(c);LinearLayout grid=column();scroll.addView(grid);int end=Math.min(tokens.size(),(tokenPage+1)*48);LinearLayout row=null;for(int i=tokenPage*48;i<end;i++){if((i-tokenPage*48)%6==0){row=row();grid.addView(row);}final int index=i;String value=tokens.get(i);Button b=button(value.equals(" ")?"空格":value.equals("\n")?"换行":value,()->{if(!current(generation,owner)||split!=active)return;if(!active.selected(index)&&!splitSource.available())return;if(!actionCurrent()||split!=active)return;if(!active.toggle(index,value))Toast.makeText(c,"请核对正文和选区，点回要输入的位置。文字可能稍后改变，未自动重试或撤回",Toast.LENGTH_LONG).show();host.redraw();});b.setContentDescription("拆词块 "+i+" "+value);b.setEnabled(active.ready());KeyboardSkin.key(c,b,active.selected(i));row.addView(b,new LinearLayout.LayoutParams(0,dp(height),1));}if(row!=null)while(row.getChildCount()<6)row.addView(new View(c),new LinearLayout.LayoutParams(0,dp(height),1));panel.addView(scroll,new LinearLayout.LayoutParams(-1,dp(compact?90:150)));LinearLayout paging=row();Button previous=button("上一页",()->{if(tokenPage>0){tokenPage--;host.redraw();}});previous.setEnabled(tokenPage>0);paging.addView(previous,new LinearLayout.LayoutParams(0,dp(height),1));TextView number=new TextView(c);number.setText(c.getString(R.string.personal_page_number,String.valueOf(tokenPage+1),String.valueOf(Math.max(1,(tokens.size()+47)/48))));number.setGravity(Gravity.CENTER);number.setTextColor(c.getColor(R.color.muted));paging.addView(number,new LinearLayout.LayoutParams(dp(60),dp(height)));Button next=button("下一页",()->{if((tokenPage+1)*48<tokens.size()){tokenPage++;host.redraw();}});next.setEnabled((tokenPage+1)*48<tokens.size());paging.addView(next,new LinearLayout.LayoutParams(0,dp(height),1));panel.addView(paging);return panel;}
}
