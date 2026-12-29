package org.wangshu.ime;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.AtomicFile;
import java.io.*;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/** Local opt-in selection weights only. Never receives raw keys, surrounding text or audio. */
final class LearningStore {
    static final String PREFERENCES="candidate-learning",ENABLED="enabled";
    private static volatile LearningStore instance,loadedBacking;
    private static volatile boolean paused,ready,enabledValue;
    private static volatile IOException loadFailure;
    private static boolean loading;
    private static final ArrayList<Runnable> loadListeners=new ArrayList<>();
    private static final Object epochGate=new Object();
    // Identity tickets avoid numeric wraparound. Changing this cancels only unclaimed automatic jobs.
    private static Object automaticEpoch=new Object();
    private static Object preferenceEpoch=new Object();
    private static boolean preferenceFailureSuspends;
    private static final java.util.concurrent.atomic.AtomicReference<Outcome> pendingNotice=new java.util.concurrent.atomic.AtomicReference<>();
    private static SharedPreferences observedPreferences;
    private static final SharedPreferences.OnSharedPreferenceChangeListener preferenceListener=(prefs,key)->{
        if(!ENABLED.equals(key))return;
        boolean value;try{value=prefs.getBoolean(ENABLED,false);}catch(ClassCastException invalid){value=false;}
        synchronized(epochGate){preferenceEpoch=new Object();enabledValue=value&&!preferenceFailureSuspends;if(!enabledValue)automaticEpoch=new Object();}
    };
    private final AtomicFile file;
    private final File target;
    // Raw bytes can differ from encode() for a valid pre-migration file (e.g. CRLF).
    // Keep only the digest. Null means this role was absent at the last verified read.
    private byte[] observedDigest;
    private volatile CandidateLearning model;
    private final Object diskGate=new Object();
    private volatile boolean writeUncertain;
    private final ThreadPoolExecutor writer=new ThreadPoolExecutor(1,1,0,TimeUnit.MILLISECONDS,
            new ArrayBlockingQueue<Runnable>(16),r->{Thread t=new Thread(r,"ime-candidate-writer");t.setDaemon(true);return t;},new ThreadPoolExecutor.AbortPolicy());
    enum Action { RECORD,PIN,UNPIN,FORGET }
    enum Outcome { CHANGED,UNCHANGED,CAPACITY_BLOCKED,CANCELLED,FAILED,REJECTED }
    interface Completion {void completed(Outcome outcome);}
    static final class LoadingException extends IOException {LoadingException(){super("个人排序正在后台加载");}}

    /** Starts one process-wide background load; callback runs off the UI thread. */
    static void prepare(Context context,Runnable completion){
        Context app=context.getApplicationContext();if(app==null)app=context;
        synchronized(LearningStore.class){
            if(ready){if(completion!=null)completion.run();return;}
            if(completion!=null)loadListeners.add(completion);
            if(loading)return;loading=true;
        }
        final Context owner=app;
        Thread load=new Thread(()->{
            LearningStore loaded=null;IOException failure=null;SharedPreferences prefs=null;boolean value=false;Object preferenceTicket=null;
            try{
                prefs=AppPreferences.open(owner,PREFERENCES);prefs.registerOnSharedPreferenceChangeListener(preferenceListener);
                synchronized(epochGate){preferenceTicket=preferenceEpoch;}
                try{value=prefs.getBoolean(ENABLED,false);}catch(ClassCastException invalid){value=false;}
                loaded=openVersioned(owner.getFilesDir());
            }catch(IncompleteMigration incomplete){
                failure=incomplete;
            }catch(IOException|RuntimeException error){failure=new IOException("本机个人排序文件无法读取，原文件保留",error);}
            ArrayList<Runnable> notify;
            synchronized(LearningStore.class){
                // Test-owned or already initialized instance wins; never redirect an in-flight writer.
                loadedBacking=loaded;if(instance==null&&loaded!=null)instance=loaded;
                observedPreferences=prefs;loadFailure=failure;
                synchronized(epochGate){if(preferenceTicket==preferenceEpoch)enabledValue=value&&!preferenceFailureSuspends;}
                ready=true;loading=false;
                notify=new ArrayList<>(loadListeners);loadListeners.clear();
            }
            for(Runnable listener:notify)try{listener.run();}catch(RuntimeException ignored){/* Loading result remains available. */}
        },"ime-candidate-load");load.setDaemon(true);load.start();
    }
    /** Never waits for loading or persistence; an unavailable overlay does not block basic input. */
    static LearningStore get(Context context)throws IOException {
        LearningStore current=instance;if(current!=null)return current;
        if(ready&&loadedBacking!=null){synchronized(LearningStore.class){if(instance==null)instance=loadedBacking;return instance;}}
        if(!ready){prepare(context,null);throw new LoadingException();}
        if (loadFailure instanceof IncompleteMigration) throw new IncompleteMigration();
        if(loadFailure!=null)throw new IOException("本机个人排序文件无法读取，原文件保留",loadFailure);
        throw new IOException("本机个人排序不可用");
    }
    static boolean ready(){return ready;}
    static Outcome takeNotice(){return pendingNotice.getAndSet(null);}
    static boolean paused(){return paused;}
    static void pause(boolean value){synchronized(epochGate){paused=value;if(value)automaticEpoch=new Object();}}
    static boolean enabled(Context context){if(!ready)prepare(context,null);return ready&&enabledValue;}
    static boolean mayLearn(Context context,boolean privateInput){return !privateInput&&!paused&&enabled(context);}
    /** Cancels unclaimed automatic work on input/session/private transitions. Claimed work may complete. */
    static void cancelPendingAutomatic(){synchronized(epochGate){automaticEpoch=new Object();}}
    /** Called before the explicit off switch writes its preference. */
    static void disableAutomatic(){synchronized(epochGate){preferenceEpoch=new Object();enabledValue=false;automaticEpoch=new Object();}}
    static void enableAutomatic(){synchronized(epochGate){preferenceEpoch=new Object();preferenceFailureSuspends=false;enabledValue=true;}}
    static void preferenceSaveFailed(){synchronized(epochGate){preferenceFailureSuspends=true;preferenceEpoch=new Object();enabledValue=false;automaticEpoch=new Object();}}
    boolean writeUncertain(){return writeUncertain;}

    private LearningStore legacyMirror, migrationBase;

    // Publish the baseline last. A v1 mirror cannot represent segmented keys,
    // so an already published baseline must never recreate a missing primary.
    private static final String INITIAL_BASE = "candidate-learning-migration-start.tsv";
    static final class IncompleteMigration extends IOException {
        private static final long serialVersionUID = 1L;
        IncompleteMigration() {
            super("个人排序文件不完整，已停止写入。请保留现有文件，恢复同一份完整备份后重启。");
        }
    }

    private static byte[] committedBytes(File source) throws IOException {
        File backup = new File(source + ".bak");
        return readExisting(backup.exists() ? backup : source);
    }

    private static void requireNoInitialBase(File directory) throws IOException {
        for (String suffix : new String[]{"", ".bak", ".new"}) {
            File stage = new File(directory, INITIAL_BASE + suffix);
            if (!java.nio.file.Files.notExists(stage.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS))
                throw new IncompleteMigration();
        }
    }

    private static LearningStore initialize(File baseline, File starting, LearningStore previous,
                                            LearningStore active) throws IOException {
        // If the first start was interrupted, accept only a complete copy of
        // the same original. No side may contain a later, divergent update.
        LearningStore stage = new LearningStore(starting, true);
        byte[] original = previous.model.encode();
        if (stage.observedDigest == null) {
            stage.save(previous.model.copy(), CandidateLearning.Update.CHANGED);
        }
        if (!Arrays.equals(original, readExisting(starting))) throw new IncompleteMigration();
        if (active.observedDigest == null) {
            active.save(previous.model.copy(), CandidateLearning.Update.CHANGED);
        }
        if (!Arrays.equals(original, readExisting(active.target))) throw new IncompleteMigration();
        previous.requireCurrent();
        active.requireCurrent();
        stage.requireCurrent();
        for (String suffix : new String[]{"", ".bak", ".new"}) {
            File dest = new File(baseline + suffix);
            if (!java.nio.file.Files.notExists(dest.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS))
                throw new IncompleteMigration();
        }
        // Same private directory. Do not request replacement of an existing file.
        java.nio.file.Files.move(starting.toPath(), baseline.toPath());
        requireNoInitialBase(baseline.getParentFile());
        if (!Arrays.equals(original, readExisting(baseline))) throw new IncompleteMigration();
        return new LearningStore(baseline, true);
    }

    private static final Object migrationGate = new Object();
    static LearningStore openVersioned(File directory) throws IOException {
        synchronized (migrationGate) {
            return openUnderLock(directory);
        }
    }

    private static LearningStore openUnderLock(File directory) throws IOException {
        File target = new File(directory, "candidate-learning-v2.tsv");
        File legacy = new File(directory, "candidate-learning-v1.tsv");
        File baseline = new File(directory, "candidate-learning-migration-base.tsv");
        File starting = new File(directory, INITIAL_BASE);
        // AtomicFile.openRead() can replace the primary with a backup or
        // discard a pending write. Inspect all roles before resolving any.
        inspectPending(legacy, true);
        inspectPending(baseline, true);
        inspectPending(target, false);
        boolean hasBase = hasFile(baseline);
        boolean hasTarget = hasFile(target);
        if (hasBase) {
            if (!hasTarget) throw new IncompleteMigration();
            requireNoInitialBase(directory);
        } else {
            inspectPending(starting, true);
            // Existing installations with a missing file are ambiguous. Only
            // a new bootstrap with byte-identical roles can be resumed.
            boolean hasStart = hasFile(starting);
            if (hasTarget && !hasStart) throw new IncompleteMigration();
            if (hasStart) {
                byte[] original = hasFile(legacy)
                        ? CandidateLearning.decodeLegacy(committedBytes(legacy)).encode()
                        : new CandidateLearning().encode();
                if (!Arrays.equals(original, committedBytes(starting)) ||
                        (hasTarget && !Arrays.equals(original, committedBytes(target))))
                    throw new IncompleteMigration();
            }
        }
        // Old builds cannot express segmented identities. A v2 file in either
        // legacy slot could turn a misplaced backup into an apparent deletion.
        LearningStore previous = new LearningStore(legacy, true);
        LearningStore active = new LearningStore(target);
        LearningStore snapshot = hasBase ? new LearningStore(baseline, true)
                : initialize(baseline, starting, previous, active);
        // A missing mirror is not evidence that the old version removed every word.
        if (hasBase && snapshot.size() > 0 && !hasFile(legacy)) {
            throw new IncompleteMigration();
        }
        if (!Arrays.equals(snapshot.model.encode(), previous.model.encode())) {
            CandidateLearning merged = CandidateLearning.mergeAfterRollback(snapshot.model, previous.model, active.model);
            // Commit and verify the result before advancing the legacy snapshot.
            active.save(merged, CandidateLearning.Update.CHANGED);
            snapshot.save(previous.model.copy(), CandidateLearning.Update.CHANGED);
        }
        CandidateLearning projected = active.model.legacyProjection();
        previous.saveIfDifferent(projected);
        snapshot.saveIfDifferent(projected);
        active.legacyMirror = previous;
        active.migrationBase = snapshot;
        return active;
    }

    private static boolean hasFile(File path) {
        return path.exists() || new File(path + ".bak").exists();
    }

    private static byte[] readBounded(InputStream input) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] block = new byte[4096];
        int count;
        while ((count = input.read(block)) != -1) {
            if (bytes.size() + count > CandidateLearning.MAX_BYTES)
                throw new IOException("个人排序文件超过格式限制，未覆盖");
            bytes.write(block, 0, count);
        }
        return bytes.toByteArray();
    }

    private static byte[] readExisting(File path) throws IOException {
        try (InputStream input = java.nio.file.Files.newInputStream(path.toPath(),
                java.nio.file.LinkOption.NOFOLLOW_LINKS)) {
            return readBounded(input);
        }
    }

    private static void inspectPending(File target, boolean legacyOnly) throws IOException {
        File backup = new File(target + ".bak");
        File pending = new File(target + ".new");
        if (!backup.exists() && !pending.exists()) return;
        // A valid backup by itself can still be recovered normally. A staging
        // file by itself has never been committed. Keep ambiguous bytes intact.
        byte[] committed = readExisting(backup.exists() ? backup : target);
        if (legacyOnly) CandidateLearning.decodeLegacy(committed);
        else CandidateLearning.decode(committed);
        if (backup.exists() && target.exists() && !Arrays.equals(committed, readExisting(target)))
            throw new IOException("个人排序文件与备份不一致，已保留原件");
        if (java.nio.file.Files.isDirectory(pending.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS)) {
            // A write blocked before creating a staging file leaves no bytes
            // to reconcile. Preserve normal recovery from the committed copy.
            String[] entries = pending.list();
            if (entries == null || entries.length != 0)
                throw new IOException("个人排序暂存目录异常，已保留原件");
        } else if (pending.exists() && !Arrays.equals(committed, readExisting(pending))) {
            throw new IOException("个人排序存在未确认的写入，已保留原件");
        }
    }

    LearningStore(File target) throws IOException {
        this(target, false);
    }

    private LearningStore(File target, boolean legacyOnly) throws IOException {
        this.target = target;
        file = new AtomicFile(target);
        if (hasFile(target)) {
            try (InputStream input = file.openRead()) {
                byte[] data = readBounded(input);
                model = legacyOnly ? CandidateLearning.decodeLegacy(data) : CandidateLearning.decode(data);
                observedDigest = digest(data);
            }
        }else model=new CandidateLearning();
    }
    private static byte[] digest(byte[] data) throws IOException {
        try {
            return java.security.MessageDigest.getInstance("SHA-256").digest(data);
        } catch (java.security.NoSuchAlgorithmException unavailable) {
            throw new IOException("无法核对个人排序文件", unavailable);
        }
    }

    // Writer / loader only. Do not let AtomicFile resolve another write's sidecars
    // during verification. A pre-existing empty staging directory holds no bytes.
    private void requireCurrent() throws IOException {
        java.nio.file.LinkOption noFollow = java.nio.file.LinkOption.NOFOLLOW_LINKS;
        File pending = new File(target + ".new");
        if (!java.nio.file.Files.notExists(new File(target + ".bak").toPath(), noFollow))
            throw new IOException("个人排序出现待核对的备份，已暂停修改");
        if (!java.nio.file.Files.notExists(pending.toPath(), noFollow)) {
            String[] entries = java.nio.file.Files.isDirectory(pending.toPath(), noFollow) ? pending.list() : null;
            if (entries == null || entries.length != 0)
                throw new IOException("个人排序存在未确认写入，已暂停修改");
        }
        boolean same = observedDigest == null ? java.nio.file.Files.notExists(target.toPath(), noFollow)
                : java.nio.file.Files.isRegularFile(target.toPath(), noFollow)
                && Arrays.equals(observedDigest, digest(readExisting(target)));
        if (!same) throw new IOException("个人排序文件已变化，请重启后核对");
    }

    private void requireCurrentGroup() throws IOException {
        requireNoInitialBase(target.getParentFile());
        requireCurrent();
        legacyMirror.requireCurrent();
        migrationBase.requireCurrent();
    }

    // Published snapshots are never mutated; these bounded reads do not acquire the disk lock.
    long revision(){return model.revision();}
    int size(){return model.size();}
    String[] candidates(String key,long now){return model.candidates(key,now);}
    boolean pinned(String key,String word){return model.isPinned(key,word);}
    CandidateLearning.Update record(String key,String word,long now)throws IOException{return mutate(Action.RECORD,key,word,now);}
    CandidateLearning.Update pin(String key,String word,long now)throws IOException{return mutate(Action.PIN,key,word,now);}
    CandidateLearning.Update unpin(String key,String word,long now)throws IOException{return mutate(Action.UNPIN,key,word,now);}
    CandidateLearning.Update forget(String key,String word)throws IOException{return mutate(Action.FORGET,key,word,0);}

    private static boolean boundedIdentity(String key,String word){return key!=null&&!key.isEmpty()&&key.length()<=CandidateLearning.MAX_PINYIN_LENGTH*2&&word!=null&&!word.isEmpty()&&word.length()<=CandidateLearning.MAX_WORD_CODE_POINTS*4;}
    boolean enqueueAutomatic(String key,String word,long now,Completion completion){
        if(!boundedIdentity(key,word)||now<0){complete(completion,Outcome.FAILED);return false;}
        synchronized(epochGate){
            if(paused||!enabledValue){complete(completion,Outcome.CANCELLED);return false;}
            Object ticket=automaticEpoch;
            return submit(()->{
                synchronized(epochGate){if(ticket!=automaticEpoch||paused||!enabledValue){complete(completion,Outcome.CANCELLED);return;}}
                execute(Action.RECORD,key,word,now,-1,completion);
            },completion);
        }
    }
    boolean enqueueManualAtRevision(Action action,long expectedRevision,String key,String word,long now,Completion completion){
        if(action==null||action==Action.RECORD)throw new IllegalArgumentException("Expected explicit candidate operation");
        if(!boundedIdentity(key,word)||now<0){complete(completion,Outcome.FAILED);return false;}
        if(expectedRevision<0||model.revision()!=expectedRevision){complete(completion,Outcome.CANCELLED);return false;}
        // No queued older automatic operation may resurrect a forgotten/pinned identity.
        synchronized(epochGate){
            automaticEpoch=new Object();
            return submit(()->execute(action,key,word,now,expectedRevision,completion),completion);
        }
    }
    private boolean submit(Runnable action,Completion completion){
        try{writer.execute(action);return true;}catch(RejectedExecutionException full){complete(completion,Outcome.REJECTED);return false;}
    }
    private static void complete(Completion completion,Outcome result){if(result==Outcome.FAILED||result==Outcome.REJECTED||result==Outcome.CAPACITY_BLOCKED)pendingNotice.accumulateAndGet(result,(previous,next)->previous==Outcome.FAILED?previous:next);if(completion!=null)try{completion.completed(result);}catch(RuntimeException ignored){/* Never replay input or corrupt the worker. */}}
    private void execute(Action action,String key,String word,long now,long expectedRevision,Completion completion){
        Outcome outcome;
        try{
            synchronized(diskGate){
                outcome=expectedRevision>=0&&model.revision()!=expectedRevision?Outcome.CANCELLED:
                        Outcome.valueOf(mutate(action,key,word,now).name());
            }
        }catch(IOException|IllegalArgumentException|IllegalStateException failure){outcome=Outcome.FAILED;}
        complete(completion,outcome);
    }
    private CandidateLearning.Update mutate(Action action,String key,String word,long now)throws IOException {
        synchronized(diskGate){
            if(writeUncertain)throw new IOException("上次保存结果不明；请重启后检查个人排序");
            CandidateLearning next=model.copy();CandidateLearning.Update update;
            switch(action){case RECORD:update=next.recordSelection(key,word,now);break;case PIN:update=next.pin(key,word,now);break;case UNPIN:update=next.unpin(key,word,now);break;case FORGET:update=next.forget(key,word);break;default:throw new IllegalArgumentException("Unknown operation");}
            return saveVersioned(next,update);
        }
    }
    private CandidateLearning.Update saveVersioned(CandidateLearning next, CandidateLearning.Update update) throws IOException {
        if (legacyMirror == null || update != CandidateLearning.Update.CHANGED) return save(next, update);
        CandidateLearning projected = next.legacyProjection();
        // Only v2 can replace a segmented entry with a plain one (or vice versa)
        // atomically. A lone mirror update can look like a deletion or an extra entry.
        boolean crossFormatEviction = model.size() == CandidateLearning.MAX_ENTRIES
                && next.size() == model.size() && projected.size() != legacyMirror.size();
        try {
            // Check all roles before the first side effect. A stale mirror must not
            // resurrect a forgotten word, even if this update only changes v2.
            requireCurrentGroup();
            if (crossFormatEviction) persist(next);
            legacyMirror.saveIfDifferent(projected);
            if (!crossFormatEviction) persist(next);
            migrationBase.saveIfDifferent(projected);
            requireCurrentGroup();
            model = next;
        } catch (IOException | RuntimeException failure) {
            writeUncertain = true;
            throw failure;
        }
        return update;
    }

    private void saveIfDifferent(CandidateLearning next) throws IOException {
        if (!Arrays.equals(model.encode(), next.encode())) save(next, CandidateLearning.Update.CHANGED);
    }
    private CandidateLearning.Update save(CandidateLearning next,CandidateLearning.Update update)throws IOException {
        if(update!=CandidateLearning.Update.CHANGED)return update;
        persist(next);
        model=next;return update;
    }
    private void persist(CandidateLearning next) throws IOException {
        byte[] bytes=next.encode();FileOutputStream stream=null;
        try{
            byte[] expected = digest(bytes);
            requireCurrent();
            stream=file.startWrite();stream.write(bytes);stream.getFD().sync();file.finishWrite(stream);stream=null;
            if(!Arrays.equals(bytes,readExisting(target)))throw new IOException("个人排序保存结果未确认");
            observedDigest = expected;
        }catch(IOException|RuntimeException failure){writeUncertain=true;if(stream!=null)try{file.failWrite(stream);}catch(RuntimeException rollback){failure.addSuppressed(rollback);}if(failure instanceof IOException)throw (IOException)failure;throw new IOException("个人排序保存结果未确认",failure);}
    }
}
