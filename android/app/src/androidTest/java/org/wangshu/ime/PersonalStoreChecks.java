package org.wangshu.ime;

import android.app.Instrumentation;
import android.content.Context;
import android.util.AtomicFile;
import org.json.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;

final class PersonalStoreChecks {
    private static int count;private static StringBuilder log;
    private static void check(boolean value,String label){if(!value)throw new AssertionError(label);count++;log.append("PASS ").append(label).append('\n');System.out.println("PERSONAL_STORE_PASS "+label);}
    interface Action{void run()throws Exception;}
    private static void rejects(Action action,String label)throws Exception {boolean refused=false;try{action.run();}catch(IOException expected){refused=true;}check(refused,label);}
    private static String repeated(String value,int count){StringBuilder out=new StringBuilder(value.length()*count);for(int i=0;i<count;i++)out.append(value);return out.toString();}
    private static byte[] utf8(String value){return value.getBytes(StandardCharsets.UTF_8);}
    private static void rejectsLine(Action action,int line,String label)throws Exception {String reason=null;try{action.run();}catch(IOException expected){reason=expected.getMessage();}check(reason!=null&&reason.contains("第 "+line+" 行"),label);}
    private static void rejectsReason(Action action,String reason,String label)throws Exception {String actual=null;try{action.run();}catch(IOException expected){actual=expected.getMessage();}check(actual!=null&&actual.contains(reason),label);}
    private static void exactBackups(File parent) throws Exception {
        File folder = new File(parent, "exact-" + UUID.randomUUID());
        if (!folder.mkdir()) throw new IOException("Cannot create test directory");
        File path = new File(folder, "test.json");
        PersonalStore current = new PersonalStore(path);
        current.putWord(-1, "wan", "晚");
        current.putPhrase(-1, "晚安", "wa");
        current.setFavorite("😀", true, current.revision());
        PersonalStore empty = new PersonalStore(new File(folder, "empty.json"));
        byte[] blank = empty.confirmBackup(empty.prepareBackup(false), false);
        current.confirmImport(current.prepareImport(PersonalStore.parseImport(blank)));
        byte[] old = current.export();
        check(Arrays.equals(new PersonalStore(path).export(), old) && current.words("wan").length == 1,
                "ordinary import retains existing entries");
        rejects(() -> current.prepareExact(empty.export()), "V1 cannot clear a healthy dictionary");
        PersonalStore.ExactPreview preview = current.prepareExact(blank);
        check(preview.removedWords == 1 && preview.removedPhrases == 1 && preview.removedFavorites == 1
                && preview.words == 0 && preview.phrases == 0 && preview.favorites == 0,
                "exact restore previews all removals");
        rejects(() -> current.confirmExact(preview, utf8("{}")), "source changed after exact preview");
        rejects(() -> new PersonalStore(path).confirmExact(preview, blank), "wrong restore owner");
        check(Arrays.equals(old, Files.readAllBytes(path.toPath())), "preview cannot publish changes");
        current.putWord(-1, "xin", "新");
        rejects(() -> current.confirmExact(preview, blank), "edits invalidate exact restore");
        byte[] original = Files.readAllBytes(path.toPath());
        PersonalStore.ExactPreview accepted = current.prepareExact(blank);
        File archive = current.confirmExact(accepted, blank);
        check(Arrays.equals(original, Files.readAllBytes(new File(archive, path.getName()).toPath())),
                "confirmed replacement keeps original bytes");
        check(Arrays.equals(empty.export(), new PersonalStore(path).export()),
                "confirmed complete V2 survives reopening");
        rejects(() -> current.confirmExact(accepted, blank), "duplicate restore confirmation");

        // A marked external backup is valid, but adding or removing its
        // marker after review must invalidate the confirmation.
        current.putPhrase(-1, "行一\uFEFF行二", "line");
        byte[] full = current.confirmBackup(current.prepareBackup(false), false);
        String json = new String(full, StandardCharsets.UTF_8);
        byte[] marked = utf8("\uFEFF" + json);
        byte[] prior = Files.readAllBytes(path.toPath());
        rejects(() -> current.prepareExact(utf8("\uFEFF\uFEFF" + json)), "duplicate external marker");
        rejects(() -> current.prepareExact(utf8(" \uFEFF" + json)), "misplaced external marker");
        rejects(() -> current.prepareExact(utf8("\uFEFF" + new String(empty.export(), StandardCharsets.UTF_8))),
                "marked V1 cannot replace the local dictionary");
        PersonalStore.ExactPreview markedPlan = current.prepareExact(marked);
        rejects(() -> current.confirmExact(markedPlan, full), "removing the marker changes the selected file");
        check(Arrays.equals(prior, Files.readAllBytes(path.toPath())),
                "rejected marked previews preserve the current file");
        PersonalStore target = new PersonalStore(new File(folder, "marked-target.json"));
        target.confirmExact(target.prepareExact(marked), marked);
        PersonalStore fresh = new PersonalStore(new File(folder, "marked-target.json"));
        check(Arrays.equals(full, fresh.confirmBackup(fresh.prepareBackup(false), false)),
                "marked V2 survives exact restore, reopen and export with embedded marker");
    }

    private static void portableBackups(File parent) throws Exception {
        File path = new File(parent, "backup-" + java.util.UUID.randomUUID() + ".json");
        PersonalStore current = new PersonalStore(path);
        current.putWord(-1, "wan", "晚");
        PersonalStore.BackupPlan full = current.prepareBackup(false);
        byte[] before = java.nio.file.Files.readAllBytes(path.toPath());
        byte[] payload = current.confirmBackup(full, false);
        org.json.JSONObject selected = new org.json.JSONObject(new String(payload, StandardCharsets.UTF_8));
        check(selected.getInt("version") == 2 && selected.getJSONArray("favorites").length() == 0,
                "full V2 export includes an explicit empty favorites list");
        check(java.util.Arrays.equals(before, java.nio.file.Files.readAllBytes(path.toPath())),
                "full backup leaves local encoding untouched");
        PersonalStore.BackupPlan compat = current.prepareBackup(true);
        org.json.JSONObject legacy = new org.json.JSONObject(
                new String(current.confirmBackup(compat, true), StandardCharsets.UTF_8));
        check(legacy.getInt("version") == 1 && !legacy.has("favorites"),
                "legacy backup preserves the V1 contract");
        rejects(() -> current.confirmBackup(full, true), "cannot change backup format after choosing a file");
        PersonalStore other = new PersonalStore(path);
        rejects(() -> other.confirmBackup(full, false), "cannot transfer a backup request between stores");
        current.putWord(-1, "xin", "新");
        rejects(() -> current.confirmBackup(full, false), "local edit invalidates the pending export");
        PersonalStore.BackupPlan changed = current.prepareBackup(false);
        new PersonalStore(path).putWord(-1, "wai", "外");
        rejects(() -> current.confirmBackup(changed, false), "another writer invalidates the pending export");
        rejects(() -> current.prepareBackup(false), "stale in-memory data cannot start an export");
        PersonalStore reopened = new PersonalStore(path);
        reopened.putWord(-1, "zi", "字\uFDD0段");
        rejects(() -> reopened.prepareBackup(true), "no incompatible legacy word file is published");
        byte[] special = reopened.confirmBackup(reopened.prepareBackup(false), false);
        check(PersonalStore.parseImport(special).getJSONArray("words").length() == 4,
                "full backup retains noncharacters without dropping any terms");
    }

    private static void extended(File folder)throws Exception {
        portableBackups(folder);
        exactBackups(folder);
        String start = "{\"kind\":\"wangshu-personal\",\"version\":1,\"phrases\":[],\"words\":";
        String word = "{\"pinyin\":\"nihao\",\"text\":\"你好\"}";
        String duplicate = start + "[" + word + "],\"\\u0077ords\":[]}";
        rejects(() -> PersonalStore.importFile(utf8(duplicate)), "escaped duplicate collection rejected before merge");
        rejects(() -> PersonalStore.parse(utf8(start + "[{\"pinyin\":\"nihao\",\"text\":\"甲\",\"text\":\"乙\"}]}")),
                "duplicate word field rejected on local read");
        check(PersonalStore.parse(utf8(start + "[" + word + "," + word + "]}"))
                .getJSONArray("words").length() == 1, "independent rows may reuse names and deduplicate words");
        PersonalStore unicode=new PersonalStore(new File(folder,"unicode.json"));unicode.putWord(-1,"cafe","Cafe\u0301");unicode.putWord(-1,"CAFE","Café");
        check(unicode.snapshot().getJSONArray("words").length()==1&&unicode.words("cafe")[0].equals("Café"),"dictionary words canonicalize NFC before deduplicating");
        unicode.putWord(-1,"math","𝕏");unicode.putWord(-1,"math","X");check(Arrays.equals(unicode.words("math"),new String[]{"𝕏","X"}),"NFC preserves distinct mathematical compatibility characters instead of NFKC folding");
        String phrase="Cafe\u0301\n 𝕏";unicode.putPhrase(-1,phrase,"exact");check(unicode.words("exact")[0].equals(phrase),"phrase content remains exact without NFC normalization");check(PersonalStore.text(phrase,4000,true).equals(phrase),"shared clipboard text validator retains original Unicode sequence");
        PersonalStore.ImportData tsv=PersonalStore.importFile(utf8("\uFEFFpinyin\ttext\r\n# comment\r\n\r\nCAFE\tCafe\u0301\r\ncafe\tCafé\r\nni'hao\t你好\r\n"));
        check(tsv.format.equals("TSV")&&tsv.data.getJSONArray("words").length()==2,"TSV accepts BOM header blank lines comments and NFC duplicates");
        check(tsv.data.getJSONArray("words").getJSONObject(0).getString("text").equals("Café")&&tsv.data.getJSONArray("words").getJSONObject(1).getString("pinyin").equals("nihao"),"TSV preserves first unique record order and canonical pinyin");
        check(PersonalStore.parseImport(utf8("quantum\t量子\nalpha\tα")).getJSONArray("words").length()==2,"headerless TSV remains a usable two-column import");
        check(PersonalStore.parseImport(utf8("拼音\t词条\nmath\t𝕏")).getJSONArray("words").getJSONObject(0).getString("text").equals("𝕏"),"Chinese TSV header and non-BMP math word accepted");
        check(PersonalStore.importFile(unicode.export()).format.equals("JSON"),"existing strict JSON v1 backup remains an import format");
        check(PersonalStore.importFile(utf8("\uFEFF"+new String(unicode.export(),StandardCharsets.UTF_8))).data.getJSONArray("phrases").getJSONObject(0).getString("text").equals(phrase),"BOM JSON import preserves exact multiline phrases");
        rejectsLine(()->PersonalStore.parseImport(utf8("# comment\npinyin\ttext\nnihao\t你好\t999")),3,"unsupported TSV weight/source column reports physical row instead of ignoring it");
        rejectsLine(()->PersonalStore.parseImport(utf8("pinyin\ttext\nni3hao3\t你好")),2,"invalid TSV pinyin reports exact row");
        rejectsLine(()->PersonalStore.parseImport(utf8("pinyin\ttext\nnihao\t")),2,"empty TSV word reports exact row");
        rejectsLine(()->PersonalStore.parseImport(utf8("pinyin\ttext\nmissing delimiter")),2,"missing TSV tab reports exact row");
        rejectsLine(()->PersonalStore.parseImport(utf8("pinyin\ttext\npinyin\ttext")),2,"repeated TSV header is not silently inserted as a word");
        rejects(()->PersonalStore.parseImport(utf8("# comment only\npinyin\ttext\n")),"empty TSV import is explicitly refused");
        byte[] validPrefix=utf8("pinyin\ttext\r\nnihao\t你好\r\nbad\t");byte[] invalidUtf8=Arrays.copyOf(validPrefix,validPrefix.length+1);invalidUtf8[invalidUtf8.length-1]=(byte)0xff;
        rejectsLine(()->PersonalStore.parseImport(invalidUtf8),3,"malformed UTF8 locates physical row without leaking its contents");
        byte[] stable=unicode.export();rejectsLine(()->unicode.merge(PersonalStore.parseImport(utf8("pinyin\ttext\nvalid\t应不写入\ninvalid line"))),3,"later invalid TSV row prevents the entire merge");check(Arrays.equals(stable,unicode.export())&&unicode.words("valid").length==0,"failed TSV batch preserves every saved byte and makes no partial insert");
        JSONObject preview=unicode.previewMerge(tsv.data);check(preview.getJSONArray("words").length()==4&&Arrays.equals(stable,unicode.export()),"validated TSV preview can be discarded without changing stored bytes");
        String schema=new String(PersonalStore.empty().toString().getBytes(StandardCharsets.UTF_8),StandardCharsets.UTF_8);
        rejects(()->PersonalStore.parse(utf8(schema.replaceFirst("\\{","{/*comment*/"))),"JSON comments refused rather than accepted by permissive tokenizer");
        rejects(()->PersonalStore.parse(utf8(schema.replace('\"','\''))),"single-quoted JSON is refused before parsing");
        rejects(()->PersonalStore.parse(utf8(schema.substring(0,schema.length()-1)+",}")),"trailing JSON comma is refused");
        rejectsReason(()->PersonalStore.parse(utf8(repeated("[",17)+"0"+repeated("]",17))),"层级","deep JSON is refused before recursive object allocation");
        rejectsReason(()->PersonalStore.parse(utf8("["+repeated("{},",4096)+"{}]")),"数量","wide JSON container budget prevents disproportionate allocation");
        rejectsReason(()->PersonalStore.parse(utf8("["+repeated("0,",32001)+"0]")),"数量","wide scalar array budget is bounded before tokenizer allocation");
        new PersonalStore.JsonSyntax("\""+repeated(",",32001)+"\"").validate();check(true,"quoted commas do not consume structural separator budget");
        JSONObject full=PersonalStore.empty();for(int i=0;i<2000;i++)full.getJSONArray("words").put(new JSONObject().put("pinyin","same").put("text","word-"+i));for(int i=0;i<1000;i++)full.getJSONArray("phrases").put(new JSONObject().put("shortcut","").put("text","phrase-"+i));
        JSONObject checked=PersonalStore.parse(utf8(full.toString()));check(checked.getJSONArray("words").length()==2000&&checked.getJSONArray("phrases").length()==1000,"full legal 2000-word and 1000-phrase schema fits JSON structural budgets");
        PersonalStore capacity=new PersonalStore(new File(folder,"capacity.json"));capacity.merge(full);byte[] maximum=capacity.export();JSONObject idempotent=capacity.previewMerge(full);check(idempotent.getJSONArray("words").length()==2000&&idempotent.getJSONArray("phrases").length()==1000&&Arrays.equals(maximum,capacity.export()),"full-capacity repeated preview deduplicates before final capacity checking");capacity.merge(full);check(Arrays.equals(maximum,capacity.export()),"full-capacity repeated commit remains byte stable");
        rejects(()->capacity.merge(PersonalStore.parseImport(utf8("extra\tnew distinct word"))),"combined unique entries over capacity are refused");check(Arrays.equals(maximum,new PersonalStore(new File(folder,"capacity.json")).export()),"over-capacity merge leaves prior complete file unchanged on disk");
    }
    private static void unchangedEditChecks(File folder) throws Exception {
        File path = new File(folder, "same-edit.json");
        PersonalStore store = new PersonalStore(path);
        store.putWord(-1, "ceshi", "测试");
        store.putPhrase(-1, "测试短语\n树🌲", "tr");
        byte[] original = Files.readAllBytes(path.toPath());
        long revision = store.revision();
        PersonalStore.BackupPlan plan = store.prepareBackup(false);
        PersonalStore.ImportPreview preview = store.prepareImport(store.snapshot());
        store.putWord(0, "ceshi", "测试");
        store.putPhrase(0, "测试短语\n树🌲", "tr");
        store.putWord(-1, "ceshi", "测试");
        store.putPhrase(-1, "测试短语\n树🌲", "tr");
        check(store.revision() == revision && Arrays.equals(original, Files.readAllBytes(path.toPath())),
                "unchanged and duplicate edits preserve revision and bytes");
        check(store.confirmBackup(plan, false).length > 0, "unchanged edit preserves a verified export");
        store.confirmImport(preview);
        rejects(() -> store.confirmImport(preview), "unchanged edit cannot enable replay");
        store.putWord(0, "ceshi", "测式");
        rejects(() -> store.confirmBackup(plan, false), "actual edit retires the old export");
        check(Arrays.equals(new PersonalStore(path).export(), store.export()), "changed edit reopens");
        for (int invalid : new int[]{0, -2, 8193}) {
            InputStream broken = new InputStream() {
                int step;
                @Override public int read() { throw new AssertionError("single byte read"); }
                @Override public int read(byte[] buffer, int offset, int length) {
                    if (++step == 1) { buffer[offset] = 65; return 1; }
                    if (step == 2) return invalid;
                    throw new AssertionError("continued after invalid read");
                }
            };
            rejects(() -> PersonalStore.read(broken), "invalid provider read refused " + invalid);
        }
    }

    private static void unchangedMergeChecks(File folder) throws Exception {
        File path = new File(folder, "same-import.json");
        PersonalStore store = new PersonalStore(path);
        store.putWord(-1, "cafe", "Café");
        store.putPhrase(-1, "行一\n数学 𝕏", "sh");
        store.setFavorite("😀", true, store.revision());
        byte[] original = Files.readAllBytes(path.toPath());
        long rev = store.revision();
        PersonalStore.BackupPlan backup = store.prepareBackup(false);
        byte[] full = store.confirmBackup(backup, false);
        PersonalStore.ImportPreview words = store.prepareImport(
                PersonalStore.parseImport(utf8("CAFE\tCafe\u0301")));
        PersonalStore.ImportPreview all = store.prepareImport(PersonalStore.parseImport(full));
        store.confirmImport(words);
        rejects(() -> store.confirmImport(words), "a no-change word import cannot be replayed");
        store.confirmImport(all);
        rejects(() -> store.confirmImport(all), "a no-change full merge cannot be replayed");
        store.merge(store.snapshot());
        check(store.revision() == rev && Arrays.equals(original, Files.readAllBytes(path.toPath())),
                "unchanged word, phrase and favorite merges preserve the same data revision");
        check(Arrays.equals(full, store.confirmBackup(backup, false)),
                "a pending backup remains usable after an identical merge");
        PersonalStore.ImportPreview busy = store.prepareImport(store.snapshot());
        try (PersonalRecoveryFiles.Lock ignored = PersonalRecoveryFiles.lock(path)) {
            rejects(() -> store.confirmImport(busy), "an identical import still checks the writer lock");
        }
        PersonalStore.ImportPreview pending = store.prepareImport(store.snapshot());
        PersonalStore other = new PersonalStore(path);
        other.putPhrase(-1, "后写入", "later");
        rejects(() -> store.confirmImport(pending), "an identical import still checks the live file");
        check(Arrays.equals(store.export(), other.export()) && store.revision() > rev,
                "a stale identical preview refreshes the cache without overwriting the new record");
        rejects(() -> store.confirmBackup(backup, false), "a real change still invalidates the export");

        for (String suffix : new String[]{".new", ".pending", ".bak"}) {
            File base = new File(folder, "same-import-" + suffix.substring(1) + ".json");
            PersonalStore guarded = new PersonalStore(base);
            guarded.putPhrase(-1, "保留原件", "keep");
            PersonalStore.ImportPreview same = guarded.prepareImport(guarded.snapshot());
            byte[] saved = Files.readAllBytes(base.toPath());
            File sidecar = new File(base + suffix);
            byte[] evidence = PersonalStore.bytes(PersonalStore.empty());
            Files.write(sidecar.toPath(), evidence);
            rejects(() -> guarded.confirmImport(same), "a late " + suffix + " blocks the old merge");
            check(Arrays.equals(saved, Files.readAllBytes(base.toPath()))
                            && Arrays.equals(evidence, Files.readAllBytes(sidecar.toPath())),
                    "preserve primary and " + suffix + " evidence during an identical import");
        }

        File legacy = new File(folder, "legacy-merge.json");
        byte[] pretty = utf8(" \n" + new String(original, StandardCharsets.UTF_8));
        Files.write(legacy.toPath(), pretty);
        PersonalStore upgraded = new PersonalStore(legacy);
        PersonalStore.ImportPreview normalized = upgraded.prepareImport(upgraded.snapshot());
        upgraded.confirmImport(normalized);
        check(Arrays.equals(original, Files.readAllBytes(legacy.toPath())),
                "identical records do not bypass existing file normalization");
    }

    private static void confirmedImportChecks(File folder)throws Exception {
        File path=new File(folder,"import-confirm.json");
        PersonalStore store=new PersonalStore(path);
        store.putWord(-1,"before","原词");
        JSONObject incoming=PersonalStore.parseImport(utf8("pending\t预览词"));
        byte[] before=store.export();
        PersonalStore.ImportPreview inProcess=store.prepareImport(incoming);
        check(inProcess.wordCount==2&&inProcess.phraseCount==0&&Arrays.equals(before,store.export()),
                "personal import preview is additive and read-only");
        store.putPhrase(-1,"其他窗口更新","later");
        byte[] current=store.export();
        rejects(()->store.confirmImport(inProcess),"in-process change invalidates earlier import preview");
        check(Arrays.equals(current,new PersonalStore(path).export()),"stale in-process preview writes nothing");

        PersonalStore.ImportPreview external=store.prepareImport(incoming);
        PersonalStore other=new PersonalStore(path);
        other.putWord(-1,"fromother","另一词");
        current=other.export();
        rejects(()->store.confirmImport(external),"different store instance invalidates earlier import preview on disk");
        check(Arrays.equals(current,store.export())&&Arrays.equals(current,new PersonalStore(path).export()),
                "stale import refreshes the cached view while retaining exact saved bytes");
        PersonalStore.ImportPreview fresh=store.prepareImport(incoming);
        check(fresh.wordCount==3&&fresh.phraseCount==1,"fresh preview accounts for the concurrent records");
        incoming.getJSONArray("words").getJSONObject(0).put("text","改变了外部对象");
        store.confirmImport(fresh);
        PersonalStore reopened=new PersonalStore(path);
        check(Arrays.equals(reopened.words("pending"),new String[]{"预览词"})&&reopened.words("later").length==1,
                "confirmation writes the frozen preview and survives reopen");
        rejects(()->store.confirmImport(fresh),"a previously committed Android preview cannot be replayed");
        rejects(()->other.confirmImport(fresh),"Android preview is bound to its original store identity");
    }
    private static void capacityChecks(File folder) throws Exception {
        JSONObject legacy = PersonalStore.empty();
        JSONArray rows = legacy.getJSONArray("phrases");
        String suffix = repeated("a", 3997);
        for (int i = 0; i < 261; i++) {
            String value = String.format(Locale.ROOT, "%03d", i) + suffix;
            rows.put(new JSONObject().put("text", value));
        }
        byte[] original = utf8(legacy.toString());
        File file = new File(folder, "near-limit.json");
        Files.write(file.toPath(), original);
        PersonalStore store = new PersonalStore(file);
        JSONObject canonical = store.snapshot();
        check(original.length == 1047194 && utf8(canonical.toString()).length > PersonalStore.MAX_BYTES,
                "legacy file fits before empty shortcuts are supplied");
        check(Arrays.equals(store.exportLegacy(), original)
                        && canonical.getJSONArray("phrases").getJSONObject(0).getString("shortcut").isEmpty(),
                "compact output preserves all text and canonical empty shortcuts");
        rejects(() -> store.putPhrase(-1, repeated("x", 4000), "abc"),
                "oversize update still fails after compacting");
        check(Arrays.equals(original, Files.readAllBytes(file.toPath())) && store.revision() == 0,
                "oversize update preserves the disk and in-memory version");
        store.putPhrase(17, "测试/😀\\/\n" + repeated("a", 3900), "TrY");
        byte[] full = store.confirmBackup(store.prepareBackup(false), false);
        JSONObject parsed = PersonalStore.parseExact(full);
        check(parsed.getJSONArray("phrases").length() == 261
                        && parsed.getJSONArray("phrases").getJSONObject(17).getString("shortcut").equals("try"),
                "a compact complete backup keeps nonempty shortcuts");
        PersonalStore.ExactPreview preview = store.prepareExact(full);
        check(preview.removedPhrases == 0 && preview.phrases == 261,
                "missing empty shortcuts do not count as removed phrases");
        store.confirmExact(preview, full);
        PersonalStore reopened = new PersonalStore(file);
        check(Arrays.equals(full, reopened.confirmBackup(reopened.prepareBackup(false), false))
                        && Arrays.equals(reopened.words("try"), store.words("try")),
                "exact restore preserves every phrase on reopen");
    }

    private static void committedOrderChecks(File folder) throws Exception {
        for (boolean backup : new boolean[]{false, true}) {
            String label = backup ? "ordered backup" : "ordered base";
            File path = new File(folder, backup ? "ordered-backup.json" : "ordered-base.json");
            File source = backup ? new File(path + ".bak") : path;
            PersonalStore store = new PersonalStore(path);
            JSONObject saved = new JSONObject()
                    .put("words", new JSONArray().put(new JSONObject().put("text", "甲").put("pinyin", "jia")))
                    .put("phrases", new JSONArray().put(new JSONObject().put("shortcut", "y").put("text", "乙")))
                    .put("kind", "wangshu-personal").put("version", backup ? 2 : 1);
            if (backup) saved.put("favorites", new JSONArray().put("😀"));
            byte[] original = PersonalStore.bytes(saved);
            byte[] canonical = PersonalStore.bytes(PersonalStore.parse(original));
            byte[] stage = PersonalStore.bytes(PersonalStore.empty());
            if (backup) Files.write(path.toPath(), stage);
            Files.write(source.toPath(), original);
            Files.write(new File(path + ".new").toPath(), stage);
            PersonalRecoveryFiles.Plan plan = PersonalRecoveryFiles.prepare(path, null);
            plan.data().getJSONArray("words").getJSONObject(0).put("text", "改");
            check(Arrays.equals(original, PersonalStore.bytes(plan.data()))
                            && !Arrays.equals(original, canonical),
                    label + " keeps root and entry order in an independent preview");
            Files.write(source.toPath(), canonical);
            rejects(() -> store.restore(plan), label + " reordered bytes invalidate prior confirmation");
            Files.write(source.toPath(), original);
            File archive = store.restore(PersonalRecoveryFiles.prepare(path, null));
            check(Arrays.equals(original, Files.readAllBytes(path.toPath()))
                            && Arrays.equals(original, Files.readAllBytes(new File(archive, source.getName()).toPath()))
                            && Arrays.equals(stage, Files.readAllBytes(new File(archive, path.getName() + ".new").toPath())),
                    label + " exact committed bytes restored and stage archived separately");
            check(Arrays.equals(canonical, store.export()) && Arrays.equals(canonical, new PersonalStore(path).export()),
                    label + " warm and cold readers agree on canonical values");
            store.putPhrase(-1, "丙", "b");
            check(Arrays.equals(store.export(), new PersonalStore(path).export())
                            && store.snapshot().getJSONArray("phrases").length() == 2,
                    label + " first ordinary save succeeds without a stale cache");
        }
        File path = new File(folder, "legacy-normalization.json");
        PersonalStore store = new PersonalStore(path);
        JSONObject old = PersonalStore.empty();
        old.getJSONArray("words").put(new JSONObject().put("text", "甲").put("pinyin", " JI'A "));
        old.getJSONArray("words").put(new JSONObject().put("text", "甲").put("pinyin", "jia"));
        old.getJSONArray("phrases").put(new JSONObject().put("text", "乙"));
        old.put("version", 2).put("favorites", new JSONArray());
        byte[] original = PersonalStore.bytes(old);
        Files.write(path.toPath(), original);
        Files.write(new File(path + ".new").toPath(), utf8("partial"));
        PersonalRecoveryFiles.Plan plan = PersonalRecoveryFiles.prepare(path, null);
        JSONObject preview = plan.data();
        check(plan.words == 1 && "jia".equals(preview.getJSONArray("words").getJSONObject(0).getString("pinyin"))
                        && "".equals(preview.getJSONArray("phrases").getJSONObject(0).getString("shortcut"))
                        && preview.getInt("version") == 1 && !preview.has("favorites"),
                "legacy migration still normalizes keys, deduplicates and supplies missing fields");
        File archive = store.restore(plan);
        check(Arrays.equals(PersonalStore.bytes(preview), Files.readAllBytes(path.toPath()))
                        && !Arrays.equals(original, Files.readAllBytes(path.toPath()))
                        && Arrays.equals(original, Files.readAllBytes(new File(archive, path.getName()).toPath())),
                "migration archives unmodified source and publishes the validated preview");
    }

    private static void recoveryChecks(File folder)throws Exception {
        File path=new File(folder,"recovery.json");
        File marker=new File(path+".pending"),backup=new File(path+".bak"),staged=new File(path+".new");
        PersonalStore store=new PersonalStore(path);
        store.putWord(-1,"saved","合成词条");
        store.putPhrase(-1,"合成常用语\nα","demo");
        byte[] saved=store.export(), damaged=utf8("{partial"), previousMarker=utf8("interrupted"), stagedBytes=utf8("{unconfirmed");
        long revision=store.revision();
        rejects(()->PersonalRecoveryFiles.prepare(path,saved),"healthy data can only use additive import");
        Files.write(path.toPath(),damaged);
        Files.write(backup.toPath(),saved);
        Files.write(staged.toPath(),stagedBytes);
        Files.write(marker.toPath(),previousMarker);
        rejects(()->new PersonalStore(path),"pending marker blocks automatic opening and AtomicFile cleanup");
        rejects(store::snapshot,"an open instance stops serving data after the pending marker appears");
        long initialFiles;
        try(java.util.stream.Stream<java.nio.file.Path> entries=Files.list(folder.toPath())){initialFiles=entries.count();}
        PersonalRecoveryFiles.Plan plan=PersonalRecoveryFiles.prepare(path,null);
        check(plan.words==1&&plan.phrases==1,"local recovery previews validated original backup counts");
        try(java.util.stream.Stream<java.nio.file.Path> entries=Files.list(folder.toPath())){
            check(entries.count()==initialFiles&&Arrays.equals(damaged,Files.readAllBytes(path.toPath()))
                    &&Arrays.equals(stagedBytes,Files.readAllBytes(staged.toPath())),
                    "preview without confirmation retains the original files byte for byte and creates no output");
        }
        Files.write(staged.toPath(),utf8("changed"));
        rejects(()->store.restore(plan),"change to a staged sidecar invalidates the recovery preview");
        check(Arrays.equals(damaged,Files.readAllBytes(path.toPath()))&&marker.exists(),
                "stale confirmation preserves the live original and blocked marker");
        Files.write(staged.toPath(),stagedBytes);
        PersonalRecoveryFiles.Plan current=PersonalRecoveryFiles.prepare(path,null);
        try(PersonalRecoveryFiles.Lock ignored=PersonalRecoveryFiles.lock(path)){
            rejects(()->store.restore(current),"recovery cannot run while the store writer holds the lock");
            File competing=new File(folder,"competing.json");
            PersonalStore writer=new PersonalStore(competing);
            try(PersonalRecoveryFiles.Lock other=PersonalRecoveryFiles.lock(competing)){
                rejects(()->writer.putWord(-1,"blocked","不得写入"),"normal store mutations use the same exclusive lock");
            }
            check(!competing.exists()&&!new File(competing+".pending").exists(),"writer lock refusal writes no live data or marker");
        }
        File evidence=store.restore(current);
        check(Arrays.equals(damaged,Files.readAllBytes(new File(evidence,path.getName()).toPath()))
                &&Arrays.equals(saved,Files.readAllBytes(new File(evidence,backup.getName()).toPath()))
                &&Arrays.equals(stagedBytes,Files.readAllBytes(new File(evidence,staged.getName()).toPath()))
                &&Arrays.equals(previousMarker,Files.readAllBytes(new File(evidence,marker.getName()).toPath())),
                "confirmed recovery preserves exact primary, backup, staged and pending originals");
        check(!marker.exists()&&!backup.exists()&&!staged.exists()&&Arrays.equals(saved,new PersonalStore(path).export()),
                "confirmed recovery consumes only live fault sidecars and survives a fresh open");
        check(store.revision()==revision+1&&Arrays.equals(saved,store.export()),"successful recovery refreshes the live cached data revision");
        rejects(()->store.restore(current),"a confirmed recovery cannot be replayed");

        File external=new File(folder,"external-recovery.json");
        Files.write(external.toPath(),damaged);
        rejects(()->new PersonalStore(external),"malformed base is reported without resetting it");
        rejects(()->PersonalRecoveryFiles.prepare(external,null),"damaged base with no usable local backup requires an external backup");
        rejects(()->PersonalRecoveryFiles.prepare(external,utf8("only\t一个词")),"TSV is refused as a recovery replacement");
        rejects(()->PersonalRecoveryFiles.prepare(external,utf8("{\"kind\":\"wangshu-personal\",\"version\":1}")),
                "partial external JSON is refused");
        PersonalRecoveryFiles.Plan externalPlan=PersonalRecoveryFiles.prepare(external,saved);
        rejects(()->PersonalRecoveryFiles.restore(path,externalPlan),"recovery confirmation is bound to the original target");
        File externalEvidence=PersonalRecoveryFiles.restore(external,externalPlan);
        check(Arrays.equals(saved,new PersonalStore(external).export())
                &&Arrays.equals(damaged,Files.readAllBytes(new File(externalEvidence,external.getName()).toPath())),
                "external JSON restores a damaged base while preserving the damaged bytes");

        File stageOnly=new File(folder,"stage-only.json");
        Files.write(new File(stageOnly+".new").toPath(),saved);
        rejects(()->new PersonalStore(stageOnly),"a lone stage is treated as an unconfirmed write");
        rejects(()->PersonalRecoveryFiles.prepare(stageOnly,null),"a lone stage is never offered as a saved local copy");
        File huge=new File(folder,"huge-evidence.json");
        try(RandomAccessFile sparse=new RandomAccessFile(huge,"rw")){sparse.setLength(16L*PersonalStore.MAX_BYTES+1);}
        rejects(()->PersonalRecoveryFiles.prepare(huge,saved),"over-budget evidence blocks replacement");
        check(huge.length()==16L*PersonalStore.MAX_BYTES+1,"evidence budget refusal leaves the original file untouched");
    }
    static String run(Instrumentation test)throws Exception {
        count=0;log=new StringBuilder();Context context=test.getTargetContext();File folder=new File(context.getFilesDir(),"personal-store-checks-"+UUID.randomUUID());if(!folder.mkdir())throw new IOException("Test-owned folder unavailable");File path=new File(folder,"data.json");PersonalStore store=new PersonalStore(path);
        check(store.snapshot().getJSONArray("words").length()==0,"new isolated store starts empty without collecting input");
        store.putWord(-1,"WANG'SHU","望舒测试");check(Arrays.equals(store.words("wangshu"),new String[]{"望舒测试"}),"full pinyin normalization and explicit word lookup");
        check(Arrays.equals(new PersonalStore(path).words("wangshu"),new String[]{"望舒测试"}),"atomic data survives a fresh store instance");
        store.putWord(-1,"wangshu","望舒测试");check(store.snapshot().getJSONArray("words").length()==1,"same pinyin and text deduplicate");
        store.putWord(-1,"wangshu","同音另一词");check(store.words("wangshu").length==2,"same pinyin retains distinct words in insertion order");
        store.putPhrase(-1,"First line\n数学 α + 👩‍🔬","hello");check(store.words("hello")[0].contains("👩‍🔬"),"phrase shortcut preserves multiline Unicode and emoji");
        byte[] original=store.export();check(Arrays.equals(new PersonalStore(path).export(),original),"export is byte stable across reopen");
        JSONObject incoming=PersonalStore.empty();incoming.getJSONArray("words").put(new JSONObject().put("pinyin","quantum").put("text","量子"));
        JSONObject preview=store.previewMerge(incoming);check(preview.getJSONArray("words").length()==3&&Arrays.equals(original,store.export()),"import preview computes additive result without writing");
        store.merge(incoming);store.merge(incoming);check(store.snapshot().getJSONArray("words").length()==3,"repeated import is idempotent and retains existing words");
        byte[] before=store.export();rejects(()->store.merge(new JSONObject().put("version",99)),"unsupported or incomplete import refused");check(Arrays.equals(before,store.export()),"invalid import leaves all saved bytes unchanged");
        rejects(()->PersonalStore.parse("{} trailing".getBytes(StandardCharsets.UTF_8)),"trailing data refused");
        JSONObject future=PersonalStore.empty().put("future",true);rejects(()->PersonalStore.parse(future.toString().getBytes(StandardCharsets.UTF_8)),"unknown top-level fields refused without silent loss");
        rejects(()->store.putWord(-1,"ni3hao3","你好"),"invalid pinyin rejected instead of silently changing keys");
        rejects(()->store.putWord(-1,"abc","a\u0000b"),"control characters refused");
        rejects(()->store.putWord(-1,"abc","\ud800"),"unpaired Unicode surrogate refused");
        rejects(()->PersonalStore.parse(new byte[]{(byte)0xff}),"malformed UTF-8 refused");
        rejects(()->PersonalStore.read(new ByteArrayInputStream(new byte[PersonalStore.MAX_BYTES+1])),"oversized stream refused before unbounded allocation");
        rejects(()->store.putPhrase(-1,"text","not a shortcut"),"invalid phrase shortcut refused");
        store.putWord(1,"wangshu","修改的词");check(Arrays.equals(store.words("wangshu"),new String[]{"望舒测试","修改的词"}),"editing one word preserves sibling with same pinyin");
        store.remove("words",1);check(store.words("wangshu").length==1&&store.words("quantum").length==1,"scoped delete preserves unrelated word and phrase");
        byte[] stable=store.export();AtomicFile atomic=new AtomicFile(path);try(FileOutputStream partial=atomic.startWrite()){partial.write("partial interrupted write".getBytes(StandardCharsets.UTF_8));partial.getFD().sync();}
        File stage = new File(path + ".new");
        if (stage.exists()) {
            byte[] pendingBytes = Files.readAllBytes(stage.toPath());
            rejects(() -> new PersonalStore(path), "interrupted stage blocks implicit reuse");
            rejects(store::snapshot, "cached dictionary also waits for explicit recovery");
            PersonalRecoveryFiles.Plan interruptedPlan = PersonalRecoveryFiles.prepare(path, null);
            check(Arrays.equals(stable, PersonalStore.bytes(interruptedPlan.data())),
                    "only the last committed copy is offered");
            File archive = store.restore(interruptedPlan);
            check(Arrays.equals(pendingBytes, Files.readAllBytes(new File(archive, stage.getName()).toPath()))
                            && !stage.exists(),
                    "explicit recovery archives the interrupted stage before resuming");
        }
        check(Arrays.equals(new PersonalStore(path).export(),stable),"interrupted AtomicFile write restores last complete backup");
        File parentFile=new File(folder,"not-a-directory");try(FileOutputStream out=new FileOutputStream(parentFile)){out.write(1);}PersonalStore unwritable=new PersonalStore(new File(parentFile,"data.json"));rejects(()->unwritable.putWord(-1,"abc","未保存"),"write failure reported rather than claiming success");check(unwritable.words("abc").length==0,"failed write does not publish unsaved in-memory word");
        extended(folder);
        confirmedImportChecks(folder);
        unchangedEditChecks(folder);
        unchangedMergeChecks(folder);
        recoveryChecks(folder);
        committedOrderChecks(folder);
        capacityChecks(folder);
        try(FileOutputStream out=new FileOutputStream(new File(folder,"result.txt"))){out.write(log.toString().getBytes(StandardCharsets.UTF_8));}
        return "PASS "+count+" isolated Android AtomicFile/JSON personal-data checks\n"+log+"No real user input or clipboard capture; test-owned files retained\n";
    }
}
