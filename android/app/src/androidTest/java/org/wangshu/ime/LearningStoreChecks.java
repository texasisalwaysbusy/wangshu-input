package org.wangshu.ime;

import android.app.Instrumentation;
import android.content.*;
import android.os.Process;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Real Android AtomicFile/prefs on new UUID fixtures. Never changes the real learning file/prefs. */
final class LearningStoreChecks {
    private static int checks;private static StringBuilder log;
    private static void check(boolean ok,String name){if(!ok)throw new AssertionError(name);checks++;log.append("PASS ").append(name).append('\n');}
    private static byte[] bytes(File file)throws IOException{try(InputStream in=new FileInputStream(file);ByteArrayOutputStream out=new ByteArrayOutputStream()){byte[] b=new byte[4096];int n;while((n=in.read(b))!=-1)out.write(b,0,n);return out.toByteArray();}}
    private static void write(File file,byte[] data)throws IOException{try(FileOutputStream out=new FileOutputStream(file)){out.write(data);out.getFD().sync();}}
    private static void checkFullReplacement(File parent, long now) throws IOException {
        for (boolean addPlain : new boolean[]{false, true}) {
            File dir = new File(parent, "full-replacement-" + addPlain);
            check(dir.mkdir(), "isolated capacity fixture");
            File active = new File(dir, "candidate-learning-v2.tsv");
            File mirror = new File(dir, "candidate-learning-v1.tsv");
            File base = new File(dir, "candidate-learning-migration-base.tsv");
            CandidateLearning expected = new CandidateLearning();
            expected.recordSelection(addPlain ? "xi'an" : "xian", "先", now);
            for (int i = 1; i < CandidateLearning.MAX_ENTRIES; i++) expected.pin("keep", "保留" + i, now);
            write(active, expected.encode());
            write(mirror, expected.legacyProjection().encode());
            write(base, bytes(mirror));
            LearningStore store = LearningStore.openVersioned(dir);
            check(new File(active + ".new").mkdir(), "block staged v2 write");
            String key = addPlain ? "xian" : "xi'an";
            try {
                check(store.pin(key, "西安", now) == CandidateLearning.Update.CHANGED,
                        "older AtomicFile without .new commits the full replacement");
                expected.pin(key, "西安", now);
            } catch (IOException rejected) {
                check(store.writeUncertain(), "failed replacement suspends subsequent writes");
            }
            byte[] projected = expected.legacyProjection().encode();
            check(Arrays.equals(bytes(active), expected.encode()) && Arrays.equals(bytes(mirror), projected)
                    && Arrays.equals(bytes(base), projected), "no partial cross-format eviction " + addPlain);
        }
    }

    private static void checkMissingPrimary(File parent, long now) throws IOException {
        for (int kind = 0; kind < 3; ++kind) {
            CandidateLearning original = new CandidateLearning();
            if (kind == 1) original.pin("xian", "先", now);
            byte[] plain = original.encode();
            original.pin("xi'an", "西安", now);
            byte[] complete = original.encode();
            for (String phase : new String[]{"old", "staged", "first-write", "changed", "unexpected"}) {
                String label = "migration " + kind + "/" + phase;
                File directory = new File(parent, "missing-primary-" + kind + "-" + phase);
                if (!directory.mkdir()) throw new IOException("new migration fixture");
                File mirror = new File(directory, "candidate-learning-v1.tsv");
                File baseline = new File(directory, "candidate-learning-migration-base.tsv");
                File current = new File(directory, "candidate-learning-v2.tsv");
                File starting = new File(directory, "candidate-learning-migration-start.tsv");
                if (kind != 2) write(mirror, plain);
                boolean old = phase.equals("old");
                boolean unexpected = phase.equals("unexpected");
                boolean changed = phase.equals("changed");
                if (!old) write(starting, plain);
                if (old || unexpected) write(baseline, plain);
                if (changed || unexpected) write(current, complete);
                if (phase.equals("first-write")) write(current, plain);
                if (old || changed || unexpected) {
                    for (int attempt = 0; attempt < 2; ++attempt) {
                        try {
                            LearningStore.openVersioned(directory);
                            throw new AssertionError("accepted incomplete " + label);
                        } catch (LearningStore.IncompleteMigration expected) {
                            check((kind == 2 ? !mirror.exists() : Arrays.equals(bytes(mirror), plain))
                                    && (old ? !starting.exists() : Arrays.equals(bytes(starting), plain))
                                    && (old ? !current.exists() : Arrays.equals(bytes(current), complete))
                                    && (changed ? !baseline.exists() : Arrays.equals(bytes(baseline), plain)),
                                    label + " untouched " + attempt);
                        }
                    }
                    if (!old) continue;
                    write(current, complete);
                }
                LearningStore opened = LearningStore.openVersioned(directory);
                check(opened.pinned("xi'an", "西安") == old && opened.pinned("xian", "先") == (kind == 1)
                        && !starting.exists() && Arrays.equals(bytes(baseline), plain)
                        && Arrays.equals(bytes(current), old ? complete : plain), label + " recovered");
                if (!old) opened.pin("xi'an", "西安", now);
                check(LearningStore.openVersioned(directory).pinned("xi'an", "西安"), label + " reopened");
                if (phase.equals("staged")) {
                    write(starting, plain);
                    byte[] before = bytes(current);
                    try {
                        opened.pin("nihao", "你好", now);
                        throw new AssertionError("stale writer accepted a new migration");
                    } catch (IOException expected) {
                        check(opened.writeUncertain() && Arrays.equals(bytes(current), before)
                                && Arrays.equals(bytes(starting), plain), label + " stale writer stopped");
                    }
                }
            }
        }
    }

    private static void checkMigration(File folder, long now) throws IOException {
        File source = new File(folder, "migration");
        File missing = new File(folder, "missing-mirror");
        check(source.mkdir() && missing.mkdir(), "new migration fixtures");
        LearningStore seed = LearningStore.openVersioned(source);
        seed.pin("xian", "先", now);
        seed.pin("xi'an", "西安", now);
        File current = new File(missing, "candidate-learning-v2.tsv");
        File baseline = new File(missing, "candidate-learning-migration-base.tsv");
        File mirror = new File(missing, "candidate-learning-v1.tsv");
        byte[] model = bytes(new File(source, current.getName()));
        byte[] base = bytes(new File(source, baseline.getName()));
        write(current, model);
        write(baseline, base);
        for (int attempt = 0; attempt < 2; attempt++) {
            try {
                LearningStore.openVersioned(missing);
                throw new AssertionError("missing mirror treated as an empty ranking");
            } catch (IOException expected) {
                check(!mirror.exists() && Arrays.equals(model, bytes(current)) &&
                        Arrays.equals(base, bytes(baseline)), "missing mirror preserves both generations");
            }
        }
        write(mirror, bytes(new File(source, mirror.getName())));
        LearningStore restored = LearningStore.openVersioned(missing);
        check(restored.size() == 2 && restored.pinned("xian", "先") && restored.pinned("xi'an", "西安"),
                "restoring the matching mirror recovers plain and segmented pins");
    }

    private static void checkPendingFiles(File parent, long now) throws IOException {
        CandidateLearning data = new CandidateLearning();
        data.pin("xian", "先", now);
        byte[] plain = data.encode();
        data.pin("xi'an", "西安", now);
        byte[] full = data.encode();
        String[] names = {"candidate-learning-v1.tsv", "candidate-learning-migration-base.tsv",
                "candidate-learning-v2.tsv"};
        for (int slot = 0; slot < names.length; slot++) {
            for (String mode : new String[]{"bad-backup", "unfinished", "orphan", "different", "backup-only"}) {
                File folder = new File(parent, "pending-" + slot + "-" + mode);
                if (!folder.mkdir()) throw new IOException("fixture");
                boolean absent = mode.equals("orphan") || mode.equals("backup-only");
                for (int i = 0; i < names.length; i++)
                    if (i != slot || !absent) write(new File(folder, names[i]), i == 2 ? full : plain);
                File primary = new File(folder, names[slot]);
                File side = new File(primary + (mode.equals("orphan") || mode.equals("unfinished") ? ".new" : ".bak"));
                byte[] original = slot == 2 ? full : plain;
                byte[] other = mode.equals("bad-backup") ? (slot == 2 ? new byte[]{0} : full)
                        : mode.equals("different") ? new CandidateLearning().encode()
                        : mode.equals("unfinished") ? new byte[]{0} : original;
                write(side, other);
                for (int attempt = 0; attempt < 2; attempt++) {
                    if (mode.equals("backup-only")) {
                        LearningStore restored = LearningStore.openVersioned(folder);
                        check(restored.pinned("xi'an", "西安") && restored.pinned("xian", "先"),
                              "valid backup-only recovery " + slot + "/" + attempt);
                        continue;
                    }
                    try {
                        LearningStore.openVersioned(folder);
                        throw new AssertionError("ambiguous pending file accepted");
                    } catch (IOException expected) {
                        check(Arrays.equals(other, bytes(side)) && (absent ? !primary.exists()
                                : Arrays.equals(original, bytes(primary))), "retained " + slot + "/" + mode + "/" + attempt);
                    }
                }
            }
        }
    }

    private static void checkMigrationRoles(File parent, long now) throws IOException {
        CandidateLearning data = new CandidateLearning();
        data.pin("xian", "先", now);
        byte[] plain = data.encode();
        data.pin("xi'an", "西安", now);
        byte[] full = data.encode();
        byte[] emptyV2 = "wangshu-candidate-learning\t2\n".getBytes(StandardCharsets.UTF_8);
        for (int index = 0; index < 3; index++) {
            File dir = new File(parent, "role-" + index);
            check(dir.mkdir(), "isolated migration role " + index);
            File active = new File(dir, "candidate-learning-v2.tsv");
            File mirror = new File(dir, "candidate-learning-v1.tsv");
            File base = new File(dir, "candidate-learning-migration-base.tsv");
            byte[] oldMirror = index == 0 ? plain : index == 1 ? full : emptyV2;
            byte[] oldBase = index == 0 ? full : plain;
            write(active, full);
            write(mirror, oldMirror);
            write(base, oldBase);
            try {
                LearningStore.openVersioned(dir);
                throw new AssertionError("wrong migration file accepted");
            } catch (IOException expected) {
                check(Arrays.equals(full, bytes(active)) && Arrays.equals(oldMirror, bytes(mirror))
                        && Arrays.equals(oldBase, bytes(base)), "reject wrong migration role before merge " + index);
            }
            write(index == 0 ? base : mirror, plain);
            LearningStore restored = LearningStore.openVersioned(dir);
            check(restored.pinned("xian", "先") && restored.pinned("xi'an", "西安"),
                    "both pins readable after matching role restored " + index);
            write(mirror, new CandidateLearning().encode());
            LearningStore cleared = LearningStore.openVersioned(dir);
            check(cleared.size() == 1 && cleared.pinned("xi'an", "西安"),
                    "an intentional v1 clear keeps segmented pins " + index);
        }
    }

    static String run(Instrumentation test)throws Exception{
        checks=0;log=new StringBuilder();Context context=test.getTargetContext();File folder=new File(context.getCacheDir(),"learning-check-"+UUID.randomUUID());check(folder.mkdirs(),"isolated test directory created without replacing existing data");
        File file=new File(folder,"model.tsv");LearningStore store=new LearningStore(file);check(store.size()==0&&store.revision()==0&&!file.exists(),"opening an absent model does not create or record anything");long now=35L*24*60*60*1000;
        check(store.record("nihao","你好",now)==CandidateLearning.Update.CHANGED&&file.isFile(),"verified-selection API persists one isolated record with Android AtomicFile");
        LearningStore reopened=new LearningStore(file);check(Arrays.equals(reopened.candidates("nihao",now),new String[]{"你好"}),"a new Store instance reads the exact committed candidate");
        check(store.pin("nihao","𝕏",now)==CandidateLearning.Update.CHANGED&&store.pinned("nihao","𝕏"),"explicit pin preserves mathematical Unicode without compatibility folding");
        reopened=new LearningStore(file);check(reopened.pinned("nihao","𝕏")&&reopened.candidates("nihao",now)[0].equals("𝕏"),"fixed candidate and its priority survive actual file reload");
        check(store.forget("nihao","𝕏")==CandidateLearning.Update.CHANGED&&!new LearningStore(file).pinned("nihao","𝕏")&&store.size()==1,"forget affects only the isolated matching overlay entry");
        byte[] before=bytes(file);long revision=store.revision();boolean invalid=false;try{store.record("not1pinyin","bad",now);}catch(IllegalArgumentException expected){invalid=true;}
        check(invalid&&store.revision()==revision&&Arrays.equals(before,bytes(file)),"invalid input changes neither committed model nor file bytes");
        File blocker=new File(folder,"retained-blocker");write(blocker,"owned fixture: retain".getBytes(StandardCharsets.UTF_8));byte[] original=bytes(blocker);LearningStore failed=new LearningStore(new File(blocker,"unwritable-child.tsv"));boolean refused=false;try{failed.record("nihao","你好",now);}catch(IOException expected){refused=true;}
        check(refused&&failed.size()==0&&failed.revision()==0&&Arrays.equals(original,bytes(blocker)),"failed AtomicFile start never installs the mutated copy or overwrites the blocker");
        File corrupt=new File(folder,"corrupt.tsv");write(corrupt,new byte[]{(byte)0xff,0,1});before=bytes(corrupt);refused=false;try{new LearningStore(corrupt);}catch(IOException expected){refused=true;}
        check(refused&&Arrays.equals(before,bytes(corrupt)),"corrupt existing data is rejected without replacement");
        checkMigration(folder, now);
        checkMissingPrimary(folder, now);
        checkFullReplacement(folder, now);
        checkMigrationRoles(folder, now);
        checkPendingFiles(folder, now);
        String name = "learning-policy-check-" + UUID.randomUUID();
        File isolatedFiles = new File(folder, name + "-preferences");
        if (!isolatedFiles.mkdir()) throw new AssertionError("settings fixture folder");
        Context isolated = new ContextWrapper(context) {
            @Override public Context getApplicationContext() { return this; }
            @Override public File getFilesDir() { return isolatedFiles; }
            @Override public File getDataDir() { return isolatedFiles; }
            @Override public SharedPreferences getSharedPreferences(String key, int mode) {
                return super.getSharedPreferences(name + "-" + key, mode);
            }
        };
        // Wait on the instrumentation thread. A different process-wide owner must
        // never be paused or have its consent changed by this isolated suite.
        CountDownLatch loaded = new CountDownLatch(1);
        LearningStore.prepare(isolated, loaded::countDown);
        check(loaded.await(10, TimeUnit.SECONDS) &&
                new File(isolatedFiles, "candidate-learning-v2.tsv").isFile() &&
                LearningStore.get(isolated).size() == 0, "isolated learning store loaded in a fresh process");
        SharedPreferences prefs = AppPreferences.open(isolated, LearningStore.PREFERENCES);
        boolean previous=LearningStore.paused();try{
            LearningStore.pause(false);check(!LearningStore.mayLearn(isolated,false),"fresh isolated preferences default automatic learning off");
            check(prefs.edit().putBoolean(LearningStore.ENABLED,true).commit()&&LearningStore.mayLearn(isolated,false),"explicit isolated opt-in permits eligible learning");
            check(!LearningStore.mayLearn(isolated,true),"private or editor no-learning policy always refuses recording");
            LearningStore.pause(true);check(!LearningStore.mayLearn(isolated,false),"temporary pause overrides enabled automatic learning");LearningStore.pause(false);
            check(prefs.edit().putString(LearningStore.ENABLED,"invalid-type").commit()&&!LearningStore.mayLearn(isolated,false),"malformed preference type fails closed without exception");
        }finally{LearningStore.pause(previous);}
        check(LearningStore.paused()==previous,"the original process pause state is restored");
        return "PASS "+checks+" actual Android isolated AtomicFile/preference checks\n"+log+"PID "+Process.myPid()+"; files retained under test-owned UUID cache directory. New Store instance reload is not a separate-process claim. No actual candidate UI, real typing, user dictionary/history, microphone, phone or Windows acceptance.\n";
    }
}
