package org.wangshu.ime;
import android.app.Instrumentation;
import android.content.*;
import android.os.PersistableBundle;
import org.json.*;
import java.io.*;
import java.util.*;

final class ClipboardStoreChecks {
    private static int count;private static StringBuilder log;
    private static void check(boolean value,String label){if(!value)throw new AssertionError(label);count++;log.append("PASS ").append(label).append('\n');}
    private static boolean findText(ClipboardStore store,long now,String value)throws Exception {JSONArray rows=store.list(now,7);for(int i=0;i<rows.length();i++)if(value.equals(rows.getJSONObject(i).getString("text")))return true;return false;}
    private static void readLegacyHistory(File parent) throws Exception {
        File path = new File(parent, "clipboard-legacy-" + UUID.randomUUID() + ".json");
        String id = "00000000-0000-0000-0000-000000000001";
        String text = "数学\uFEFFα";
        String history = "{\"version\":1,\"items\":[{\"id\":\"" + id + "\",\"text\":\"" +
                text + "\",\"at\":100,\"pinned\":true}]}";
        byte[] marked = ("\uFEFF" + history).getBytes(java.nio.charset.StandardCharsets.UTF_8);
        java.nio.file.Files.write(path.toPath(), marked, java.nio.file.StandardOpenOption.CREATE_NEW);
        ClipboardStore opened = new ClipboardStore(path);
        check(findText(opened, 200, text), "legacy marker permits exact clipboard text");
        check(Arrays.equals(marked, java.nio.file.Files.readAllBytes(path.toPath())),
                "reading legacy clipboard history preserves the original bytes");
        ClipboardStore older = new ClipboardStore(path);
        opened.edit(id, text, "已编辑", 200, 7);
        byte[] edited = java.nio.file.Files.readAllBytes(path.toPath());
        JSONArray rows = new ClipboardStore(path).list(200, 7);
        check(rows.length() == 1 && rows.getJSONObject(0).getBoolean("pinned") &&
                rows.getJSONObject(0).getString("text").equals("已编辑") && edited[0] == '{',
                "explicit edit of marked clipboard history reopens with pin and canonical encoding");
        try {
            older.edit(id, text, "过期", 200, 7);
            throw new AssertionError("stale clipboard edit accepted");
        } catch (IOException expected) {
            check(Arrays.equals(edited, java.nio.file.Files.readAllBytes(path.toPath())),
                    "old clipboard instance cannot replace an edit after marker removal");
        }
    }
    private static void rejectAmbiguousFile(File parent) throws Exception {
        String[] bad = {
            "\uFEFF\uFEFF{\"version\":1,\"items\":[]}",
            " \uFEFF{\"version\":1,\"items\":[]}",
            "\uFEFF{\"version\":1,\"items\":[],\"\\u0069tems\":[]}",
            "\uFEFF{\"version\":1,\"items\":[]}" + (char) 0,
            "{\"version\":1,\"items\":[],\"\\u0069tems\":[]}",
            "{\"version\":1,\"items\":[]}" + (char) 0 + "{}"
        };
        for (String value : bad) {
            File path = new File(parent, "clipboard-format-" + UUID.randomUUID() + ".json");
            byte[] original = value.getBytes(java.nio.charset.StandardCharsets.UTF_8);
            java.nio.file.Files.write(path.toPath(), original, java.nio.file.StandardOpenOption.CREATE_NEW);
            try {
                new ClipboardStore(path);
                throw new AssertionError("ambiguous clipboard history accepted");
            } catch (IOException expected) {
                check(Arrays.equals(original, java.nio.file.Files.readAllBytes(path.toPath())),
                        "ambiguous clipboard history rejected without rewriting");
            }
        }
    }
    private static void editRetention(File folder) throws Exception {
        File file = new File(folder, "clipboard-retention-" + UUID.randomUUID() + ".json");
        ClipboardStore history = new ClipboardStore(file);
        long at = 50 * ClipboardStore.DAY;
        history.add("first", at, 7);
        String id = history.list(at, 7).getJSONObject(0).getString("id");
        history.add("other", at + 1, 7);
        history.edit(id, "first", "at boundary", at + ClipboardStore.DAY, 1);
        byte[] before = java.nio.file.Files.readAllBytes(file.toPath());
        try {
            history.edit(id, "at boundary", "expired", at + ClipboardStore.DAY + 1, 1);
            throw new AssertionError("expired edit was accepted");
        } catch (ClipboardStore.StaleEntryException expected) {
            check(Arrays.equals(before, java.nio.file.Files.readAllBytes(file.toPath())),
                    "a stale draft cannot edit past the deadline or prune unrelated entries");
        }
        long later = at + 2 * ClipboardStore.DAY;
        ClipboardStore reopened = new ClipboardStore(file);
        reopened.edit(id, "at boundary", "current", later, 7);
        check(findText(reopened, later, "current") && findText(reopened, later, "other"),
                "the active retention period is applied to the same id after reordering");
        reopened.pin(id, true);
        reopened.edit(id, "current", "pinned", later, 1);
        JSONObject saved = new ClipboardStore(file).list(later, 7).getJSONObject(0);
        check(saved.getBoolean("pinned") && "pinned".equals(saved.getString("text"))
                        && saved.getLong("at") == at,
                "pinned edits survive reopen without extending the original timestamp");
        reopened.pin(id, false);
        try {
            reopened.edit(id, "pinned", "too late", later, 1);
            throw new AssertionError("expired unpinned edit was accepted");
        } catch (ClipboardStore.StaleEntryException expected) {
            check(findText(new ClipboardStore(file), later, "pinned"),
                    "an unpinned stale draft leaves the prior text untouched");
        }
    }

    private static void reopenEditor(File folder) throws Exception {
        File file = new File(folder, "clipboard-editor-" + UUID.randomUUID() + ".json");
        ClipboardStore history = new ClipboardStore(file);
        long now = System.currentTimeMillis();
        history.add("older", now - 10 * ClipboardStore.DAY, 30);
        String older = history.list(now, 30).getJSONObject(0).getString("id");
        history.add("newer", now, 30);
        String newer = history.list(now, 30).getJSONObject(0).getString("id");
        byte[] before = java.nio.file.Files.readAllBytes(file.toPath());
        try {
            history.textForEdit(older, 7);
            throw new AssertionError("expired source was shown");
        } catch (ClipboardStore.StaleEntryException expected) {
            check("newer".equals(history.textForEdit(newer, 1))
                            && Arrays.equals(before, java.nio.file.Files.readAllBytes(file.toPath())),
                    "editor lookup never prunes its source or unrelated history");
        }
        check("older".equals(new ClipboardStore(file).textForEdit(older, 30)),
                "restored retention permits a read-only lookup of the same source");
        history.pin(older, true);
        check("older".equals(history.textForEdit(older, 1)),
                "a pinned source remains available to the editor");
        history.remove(older, "older", true);
        check(history.textForEdit(older, 30) == null,
                "a missing row is distinct from temporarily expired history");
    }
    // A private fixture exercises the same source checks as the native panel. No OS clipboard.
    private static void phraseSources(File parent) throws Exception {
        File folder = new File(parent, "phrase-sources-" + UUID.randomUUID());
        if (!folder.mkdir()) throw new IOException("Cannot create phrase fixture");
        File file = new File(folder, "data.json");
        PersonalStore store = new PersonalStore(file);
        store.putPhrase(-1, "甲乙", "k");
        PersonalStore.PhraseRows initial = store.panelPhrases();
        JSONObject displayed = initial.items.getJSONObject(0);
        store.putPhrase(0, "甲乙", "k");
        check(initial.source.getAsBoolean(), "unchanged phrase save keeps the displayed source");

        store.putPhrase(0, "丙丁", "k");
        store.putPhrase(0, "甲乙", "k");
        check(!initial.source.getAsBoolean(), "editing and restoring equal bytes retires old actions");
        try {
            initial.source.saveSelection("甲");
            throw new AssertionError("old split re-created text");
        } catch (PersonalStore.StaleDataException expected) {
            check(store.panelPhrases().items.length() == 1, "old split cannot append to a changed store");
        }
        try {
            initial.source.removeRow(0, displayed);
            throw new AssertionError("old row removed an identically named replacement");
        } catch (PersonalStore.StaleDataException expected) {
            check(store.panelPhrases().items.length() == 1, "stale row cannot remove a new identical row");
        }

        PersonalStore.PhraseSource fresh = store.panelPhrases().source;
        fresh.saveSelection("甲");
        check(fresh.getAsBoolean() && store.panelPhrases().items.length() == 2,
                "adding a selected block leaves the current split usable");
        byte[] backup = store.confirmBackup(store.prepareBackup(false), false);
        store.putPhrase(0, "丙丁", "k");
        PersonalStore.PhraseSource beforeRestore = store.panelPhrases().source;
        store.confirmExact(store.prepareExact(backup), backup);
        check(!beforeRestore.getAsBoolean() && !fresh.getAsBoolean()
                        && "甲乙".equals(store.panelPhrases().items.getJSONObject(0).getString("text")),
                "exact restore retires the previous source and exposes the recovered row");

        PersonalStore.PhraseSource beforeRepair = store.panelPhrases().source;
        File marker = new File(file + ".pending");
        if (!marker.createNewFile()) throw new IOException("Cannot simulate interrupted save");
        store.restore(PersonalRecoveryFiles.prepare(file, null));
        check(!beforeRepair.getAsBoolean() && store.panelPhrases().source.getAsBoolean(),
                "local recovery retires earlier actions even when the row did not change");
        check(new PersonalStore(file).panelPhrases().items.length() == 2,
                "both synthetic rows survive reopening after recovery");
    }

    static String run(Instrumentation test)throws Exception {
        count=0;log=new StringBuilder();File path=new File(test.getTargetContext().getFilesDir(),"clipboard-checks-"+UUID.randomUUID()+".json");ClipboardStore store=new ClipboardStore(path);long now=100*ClipboardStore.DAY;
        rejectAmbiguousFile(test.getTargetContext().getCacheDir());
        readLegacyHistory(test.getTargetContext().getCacheDir());
        editRetention(test.getTargetContext().getCacheDir());
        reopenEditor(test.getTargetContext().getCacheDir());
        phraseSources(test.getTargetContext().getCacheDir());
        ClipData plain=ClipData.newPlainText("synthetic clipboard check","数学 α\nEnglish 👩‍🔬");check(ClipboardStore.allowedText(plain,false,false)==null,"recording disabled refuses clipboard text");check(ClipboardStore.allowedText(plain,true,true)==null,"password or private editor refuses history");check(ClipboardStore.allowedText(plain,true,false).equals("数学 α\nEnglish 👩‍🔬"),"enabled normal editor accepts exact multiline Unicode text");
        ClipData sensitive=ClipData.newPlainText("synthetic sensitive flag","TEST-SECRET");PersistableBundle extras=new PersistableBundle();extras.putBoolean("android.content.extra.IS_SENSITIVE",true);sensitive.getDescription().setExtras(extras);check(ClipboardStore.allowedText(sensitive,true,false)==null,"official sensitive-content flag never enters history");
        ClipData uri=new ClipData(new ClipDescription("synthetic URI",new String[]{"text/plain"}),new ClipData.Item(android.net.Uri.parse("content://example.invalid/not-opened")));check(ClipboardStore.allowedText(uri,true,false)==null,"URI reference refused without resolving content provider");
        ClipData multi=ClipData.newPlainText("synthetic multi","first");multi.addItem(new ClipData.Item("second"));check(ClipboardStore.allowedText(multi,true,false)==null,"ambiguous multiple-item clips refused");
        check(store.add("same",now,7),"first explicit record persists");String id=store.list(now,7).getJSONObject(0).getString("id");store.pin(id,true);store.add("same",now+1,7);check(store.list(now+1,7).length()==1&&store.list(now+1,7).getJSONObject(0).getBoolean("pinned"),"repeat copy deduplicates while retaining stable identity and pin");
        store.add("recent",now,7);store.add("expired",now-8*ClipboardStore.DAY,7);JSONArray visible=store.list(now,7);check(visible.length()==2&&visible.getJSONObject(0).getString("id").equals(id),"expiry removes only old unpinned rows and pins stay first");
        check(new ClipboardStore(path).list(now,7).length()==2,"expired rows physically removed from persisted store");
        store.edit(id,"same","edited",now,7);check(store.list(now,7).getJSONObject(0).getString("text").equals("edited"),"editing targets stable ID and preserves unrelated entry");boolean stale=false;try{store.edit(id,"same","wrong",now,7);}catch(IOException expected){stale=true;}check(stale&&store.list(now,7).getJSONObject(0).getString("text").equals("edited"),"stale edit refuses rather than overwriting a newer value");
        boolean duplicate=false;try{store.edit(id,"edited","recent",now,7);}catch(IOException expected){duplicate=true;}check(duplicate,"editing to another existing row text is explicitly refused");
        boolean staleDelete=false;try{store.remove(id,"old value");}catch(IOException expected){staleDelete=true;}check(staleDelete&&findText(store,now,"edited"),"stale deletion refuses a history row whose content changed");
        store.remove(id,"edited");check(store.list(now,7).length()==1&&store.list(now,7).getJSONObject(0).getString("text").equals("recent"),"individual deletion preserves unrelated history");
        for(int i=0;i<110;i++)store.add("row"+i,now+i,7);check(store.list(now+200,7).length()==100,"bounded history evicts only oldest unpinned content");
        JSONArray rows=store.list(now+200,7);for(int i=0;i<rows.length();i++)store.pin(rows.getJSONObject(i).getString("id"),true);check(!store.add("must not evict a pin",now+300,7)&&store.list(now+300,7).length()==100,"all pinned capacity refuses new record without losing pins");
        ClipboardStore.ClearPreview clear=store.previewClear();
        check(clear.count==100,"clear preview counts all records including pins");
        store.pin(rows.getJSONObject(0).getString("id"),false);
        boolean staleClear=false;
        try{store.confirmClear(clear);}catch(ClipboardStore.StaleClearException expected){staleClear=true;}
        check(staleClear&&new ClipboardStore(path).list(now,7).length()==100,
                "old clear confirmation preserves newer history");
        store.confirmClear(store.previewClear());
        check(new ClipboardStore(path).list(now,7).length()==0,"explicit clear persists an empty history");
        class Host implements SplitSelection.Editor {String text="same|original";int start=5,end=5;public SplitSelection.Snapshot read(){return new SplitSelection.Snapshot(text,start,end);}public boolean replace(SplitSelection.Snapshot before, int a,int b,String value,int caret){text=text.substring(0,a)+value+text.substring(b);start=end=caret;return true;}}
        Host host=new Host();SplitSelection split=new SplitSelection(host);check(split.toggle(2,"丙")&&split.toggle(0,"甲")&&host.text.equals("same|丙甲original"),"split inserts non-contiguous blocks in click order at existing caret");check(split.toggle(2,"丙")&&host.text.equals("same|甲original"),"deselect removes only its earlier insertion and preserves surrounding text");check(split.toggle(2,"丙")&&host.text.equals("same|甲丙original"),"reselect appends at new selection time");
        check(split.toggle(4,"same")&&split.toggle(5,"same")&&split.toggle(4,"same")&&host.text.equals("same|甲丙sameoriginal"),"identical source strings tracked by distinct insertion IDs without global replacement");
        String before=host.text;host.text="external "+host.text;check(!split.toggle(0,"甲")&&host.text.equals("external "+before),"external host text change invalidates undo and preserves all content");
        Host moved=new Host();SplitSelection movedSession=new SplitSelection(moved);moved.start=moved.end=0;check(!movedSession.toggle(0,"x")&&moved.text.equals("same|original"),"external cursor movement refuses stale split insertion");
        String conjunct = "\u0915\u094d\u0937";
        check(PersonalPanel.tokenize("ID_9" + conjunct + "e\u0301").equals(
                Arrays.asList("ID_9", conjunct, "e\u0301")), "split preserves conjunct and accented clusters");
        check(PersonalPanel.tokenize("甲DFS，👩‍🔬乙").equals(new ArrayList<>(Arrays.asList("甲","DFS","，","👩‍🔬","乙"))),"split tokenization keeps English word and modified emoji intact");
        return "PASS "+count+" isolated clipboard/split model checks\n"+log+"Synthetic values only; actual OS clipboard listener and native panel still require separate integration\n";
    }
}
