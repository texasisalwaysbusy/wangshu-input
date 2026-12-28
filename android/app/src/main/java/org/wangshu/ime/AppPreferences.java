package org.wangshu.ime;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.IOException;
import java.io.File;
import java.util.*;

/** One atomic settings file, with legacy group views. Original files are never removed. */
final class AppPreferences {
    static final String FILE="wangshu-settings-v2",MIGRATED="@legacy-imported",RECOVERY_FENCE="@recovery-fence";
    private static final Object LOCK=new Object();
    private static final String[] LEGACY={"keyboard","associations","fuzzy-pinyin-v1","clipboard","candidate-learning"};
    static final List<String> CAPTURE_GROUPS=Collections.unmodifiableList(Arrays.asList("clipboard","candidate-learning"));
    private static final WeakHashMap<SharedPreferences,Store> STORES=new WeakHashMap<>();
    private static final class Store {
        final SharedPreferences file;final Context context;final Map<String,Group> groups=new HashMap<>();final boolean ready;boolean recoveryAttempted;
        Map<String,Object> confirmed=Collections.emptyMap();
        final Set<String> capturePaused=new HashSet<>();
        final List<Runnable> deferred=new ArrayList<>();
        boolean publishing,writeUnconfirmed;
        Store(Context context,SharedPreferences file){this.context=context;this.file=file;boolean ok=false;
            try{
                File files=context.getFilesDir(),data=context.getDataDir();
                if(files==null||data==null||!files.isDirectory())throw new IOException("App settings storage unavailable");
                File marker=new File(files,FILE+".migration-attempted");
                File xml=new File(new File(data,"shared_prefs"),FILE+".xml");
                boolean existing=xml.exists()||new File(xml.getPath()+".bak").exists();
                // A repair attempt leaves an append-only fence before touching preferences.
                // Only the corresponding atomic settings transaction can acknowledge it.
                String fence=SettingsRecoveryFiles.currentFence(files);
                if(!Objects.equals(fence,file.getString(RECOVERY_FENCE,null)))throw new IOException("Unconfirmed settings recovery");
                Map<String,Object> migrated=null;
                List<SettingsRecoveryFiles.CaptureChange> pending = new ArrayList<>();
                if(file.getBoolean(MIGRATED,false)){
                    if(!marker.exists())markAttempt(marker);ok=true;
                }else if(!existing&&!marker.exists()){
                    // Persist the attempt before copying. A crash, corrupt/absent XML,
                    // or failed commit must never re-import old capture consent later.
                    markAttempt(marker);
                    // No unified XML exists. Never merge residual cached entries
                    // into the newly imported consent settings.
                    if (!memory(this).isEmpty()) throw new IOException("Unexpected cached settings");
                    migrated=new HashMap<>();
                    for(String group:LEGACY)for(Map.Entry<String,?> entry:context.getSharedPreferences(group,0).getAll().entrySet())
                        migrated.put(group+':'+entry.getKey(),entry.getValue());
                    migrated.put(MIGRATED,true);
                    validateLoaded(migrated);
                    // A failed or interrupted migration may already have written
                    // preferences. Keep capture paused across process restarts
                    // until the complete settings image has been read back.
                    for (String group : CAPTURE_GROUPS) {
                        if (!SettingsRecoveryFiles.captureBlocked(files, group))
                            pending.add(SettingsRecoveryFiles.beginCaptureChange(files, group));
                    }
                    SharedPreferences.Editor edit=file.edit();
                    for(Map.Entry<String,Object> entry:migrated.entrySet())put(edit,entry.getKey(),entry.getValue());
                    ok=edit.commit();
                }
                if(ok){
                    Map<String,Object> loaded=memory(this);
                    if(migrated==null)validateLoaded(loaded);
                    else if(!migrated.equals(loaded))throw new IOException("Unconfirmed settings migration");
                    // Only acknowledge markers created for this migration.
                    for (SettingsRecoveryFiles.CaptureChange change : pending) change.confirm();
                    confirmed=loaded;
                    for(String group:CAPTURE_GROUPS)
                        if(SettingsRecoveryFiles.captureBlocked(files,group))capturePaused.add(group);
                }
            }catch(IOException|RuntimeException unavailable){ok=false;}ready=ok;
        }
        private static void validateLoaded(Map<String,Object> values)throws IOException {
            // Validate once on open, before exposing any group. Missing keys use the
            // codec defaults without materializing them or discarding future fields.
            if(values.size()==1&&Boolean.TRUE.equals(values.get(MIGRATED)))return;
            for(String group:CAPTURE_GROUPS)
                if(!(values.getOrDefault(group+":enabled",Boolean.FALSE) instanceof Boolean))
                    throw new IOException("Invalid recording or learning preference");
            SettingsBackup.encode(key->values.getOrDefault(key.group+':'+key.name,key.fallback));
        }
        boolean writable(){return ready&&!publishing&&!writeUnconfirmed;}
        void changed(Runnable callback){
            synchronized(LOCK){ if(publishing){deferred.add(callback);return;} }
            callback.run();
        }
        boolean publish(Map<String,Object> changes,String captureGroup){
            if(!writable()){
                if(captureGroup!=null&&ready&&!publishing&&writeUnconfirmed){
                    // A refused off request must still take effect for capture, even
                    // though earlier tentative settings cannot safely be written.
                    capturePaused.add(captureGroup);
                    try{SettingsRecoveryFiles.beginCaptureChange(context.getFilesDir(),captureGroup);}
                    catch(IOException|RuntimeException unavailable){/* Pause remains active in process. */}
                    Group group=groups.get(captureGroup);
                    if(group!=null)group.captureChanged();
                }
                return false;
            }
            if(changes.isEmpty())return true;
            publishing=true;
            boolean saved=false;
            try{
                SettingsRecoveryFiles.CaptureChange capture=null;
                if(captureGroup!=null){
                    capturePaused.add(captureGroup);
                    capture=SettingsRecoveryFiles.beginCaptureChange(context.getFilesDir(),captureGroup);
                }
                Map<String,Object> expected=new HashMap<>(confirmed);
                SharedPreferences.Editor edit=file.edit();
                for(Map.Entry<String,Object> item:changes.entrySet()){
                    String key=item.getKey();
                    Object value=item.getValue();
                    if(value==null)expected.remove(key);else expected.put(key,value);
                    put(edit,key,value);
                }
                if(!edit.commit())return false;
                Map<String,Object> committed=memory(this);
                if(!expected.equals(committed))return false;
                if(capture!=null){
                    capture.confirm();
                    capturePaused.remove(captureGroup);
                }
                confirmed=committed;
                saved=true;
                return true;
            }catch(IOException|RuntimeException unconfirmed){
                return false;
            }finally{
                publishing=false;
                writeUnconfirmed=!saved;
                List<Runnable> callbacks=new ArrayList<>(deferred);
                deferred.clear();
                if(saved) for(Runnable callback:callbacks)notifySafely(callback);
                // A new explicit attempt after a paused restart can leave the raw
                // value unchanged; notify using the effective consent instead.
                if(captureGroup!=null){
                    Group group=groups.get(captureGroup);
                    if(group!=null)group.captureChanged();
                }
            }
        }
    }
    private static void markAttempt(File path)throws IOException {
        try(java.nio.channels.FileChannel channel=java.nio.channels.FileChannel.open(path.toPath(),java.nio.file.StandardOpenOption.CREATE_NEW,java.nio.file.StandardOpenOption.WRITE)){
            java.nio.ByteBuffer bytes=java.nio.charset.StandardCharsets.UTF_8.encode("WANGSHU-SETTINGS-MIGRATION\t2\n");while(bytes.hasRemaining())channel.write(bytes);channel.force(true);
        }
        SettingsRecoveryFiles.forceDirectory(path.getParentFile().toPath());
    }
    static boolean managed(String group){return Arrays.asList(LEGACY).contains(group);}
    static SharedPreferences open(Context context,String group){
        synchronized(LOCK){Context owner=context.getApplicationContext();if(owner==null)owner=context;
            SharedPreferences file=owner.getSharedPreferences(FILE,0);Store store=STORES.get(file);
            if(store==null){store=new Store(owner,file);STORES.put(file,store);}
            Group view=store.groups.get(group);if(view==null){view=new Group(store,group);store.groups.put(group,view);}return view;
        }
    }
    static boolean writable(Context context){synchronized(LOCK){return ((Group)open(context,LEGACY[0])).store.writable();}}
    interface ClipboardOperation<T> {
        T run(int days) throws IOException;
    }

    // A background restore can publish a new retention policy. Serialize the
    // confirmed policy read and the history operation in that order. Callers
    // must not hold a history monitor or call the host/OS clipboard from here.
    static <T> T withClipboardPolicy(Context context, boolean recording,
                                     ClipboardOperation<T> operation) throws IOException {
        synchronized (LOCK) {
            final int days;
            try {
                Group group = (Group) open(context, "clipboard");
                if (!group.store.writable() || (recording && !group.getBoolean("enabled", false)))
                    throw new IOException("剪贴板设置暂时无法核对");
                days = group.getInt("days", 7);
            } catch (RuntimeException unavailable) {
                throw new IOException("无法核对剪贴板保存期限，请检查设置后再试。", unavailable);
            }
            if (days != 1 && days != 7 && days != 30)
                throw new IOException("剪贴板保存期限无效");
            return operation.run(days);
        }
    }

    private static void notifySafely(Runnable callback){try{callback.run();}catch(RuntimeException unavailable){/* Committed state is still authoritative. */}}
    private static void put(SharedPreferences.Editor editor,String key,Object value){
        if(value==null)editor.remove(key);else if(value instanceof String)editor.putString(key,(String)value);
        else if(value instanceof Boolean)editor.putBoolean(key,(Boolean)value);else if(value instanceof Integer)editor.putInt(key,(Integer)value);
        else if(value instanceof Long)editor.putLong(key,(Long)value);else if(value instanceof Float)editor.putFloat(key,(Float)value);
        else if(value instanceof Set){HashSet<String> strings=new HashSet<>();for(Object item:(Set<?>)value){if(!(item instanceof String))throw new IllegalArgumentException("Unsupported settings set");strings.add((String)item);}editor.putStringSet(key,strings);}
        else throw new IllegalArgumentException("Unsupported settings type");
    }
    private static final class Group implements SharedPreferences {
        final Store store;final String name,prefix;final Map<OnSharedPreferenceChangeListener,OnSharedPreferenceChangeListener> listeners=new IdentityHashMap<>();
        Group(Store store,String name){this.store=store;this.name=name;prefix=name+':';}
        String key(String value){return prefix+value;}
        boolean consentKey(String name){return "enabled".equals(name)&&CAPTURE_GROUPS.contains(this.name);}
        Object effective(String name){
            if(consentKey(name)&&(!store.ready||store.capturePaused.contains(this.name)))return false;
            return store.ready?store.confirmed.get(key(name)):null;
        }
        <T> T read(String key,T fallback,Class<T> type){
            synchronized(LOCK){Object value=effective(key);return value==null?fallback:type.cast(value);}
        }
        public Map<String,?> getAll(){
            synchronized(LOCK){
                Map<String,Object> copy=new HashMap<>();
                if(!store.ready)return copy;
                for(String entry:store.confirmed.keySet())if(entry.startsWith(prefix)){
                    String name=entry.substring(prefix.length());
                    Object value=effective(name);
                    copy.put(name,value instanceof Set?new HashSet<>((Set<?>)value):value);
                }
                return copy;
            }
        }
        public String getString(String key,String fallback){return read(key,fallback,String.class);}
        @SuppressWarnings("unchecked")
        public Set<String> getStringSet(String key,Set<String> fallback){Set<String> value=read(key,fallback,Set.class);return value==null?null:new HashSet<>(value);}
        public int getInt(String key,int fallback){return read(key,fallback,Integer.class);}
        public long getLong(String key,long fallback){return read(key,fallback,Long.class);}
        public float getFloat(String key,float fallback){return read(key,fallback,Float.class);}
        public boolean getBoolean(String key,boolean fallback){return read(key,fallback,Boolean.class);}
        public boolean contains(String key){synchronized(LOCK){return store.ready&&store.confirmed.containsKey(key(key));}}
        public Editor edit(){return new Changes(this);}
        public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener){
            synchronized(LOCK){
                if(!store.ready||listeners.containsKey(listener))return;
                OnSharedPreferenceChangeListener bridge=(prefs,key)->{
                    if(key==null||!key.startsWith(prefix))return;
                    String name=key.substring(prefix.length());
                    if(!consentKey(name))store.changed(()->listener.onSharedPreferenceChanged(this,name));
                };
                listeners.put(listener,bridge);
                store.file.registerOnSharedPreferenceChangeListener(bridge);
            }
        }
        void captureChanged(){
            for(OnSharedPreferenceChangeListener listener:new ArrayList<>(listeners.keySet()))
                notifySafely(()->listener.onSharedPreferenceChanged(this,"enabled"));
        }
        public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener){synchronized(LOCK){OnSharedPreferenceChangeListener bridge=listeners.remove(listener);if(bridge!=null)store.file.unregisterOnSharedPreferenceChangeListener(bridge);}}
    }
    private static final class Changes implements SharedPreferences.Editor {
        final Group group;final Map<String,Object> values=new HashMap<>();boolean clear;
        Changes(Group group){this.group=group;}
        public SharedPreferences.Editor putString(String key,String value){synchronized(LOCK){values.put(key,value);return this;}}
        public SharedPreferences.Editor putStringSet(String key,Set<String> value){synchronized(LOCK){values.put(key,value==null?null:new HashSet<>(value));return this;}}
        public SharedPreferences.Editor putInt(String key,int value){synchronized(LOCK){values.put(key,value);return this;}}
        public SharedPreferences.Editor putLong(String key,long value){synchronized(LOCK){values.put(key,value);return this;}}
        public SharedPreferences.Editor putFloat(String key,float value){synchronized(LOCK){values.put(key,value);return this;}}
        public SharedPreferences.Editor putBoolean(String key,boolean value){synchronized(LOCK){values.put(key,value);return this;}}
        public SharedPreferences.Editor remove(String key){synchronized(LOCK){values.put(key,null);return this;}}
        public SharedPreferences.Editor clear(){synchronized(LOCK){clear=true;return this;}}
        public boolean commit(){
            synchronized(LOCK){
                boolean changesConsent=group.consentKey("enabled")&&(clear||values.containsKey("enabled"));
                Map<String,Object> changes=new HashMap<>();
                if(clear)for(String key:group.store.confirmed.keySet())if(key.startsWith(group.prefix))changes.put(key,null);
                for(Map.Entry<String,Object> entry:values.entrySet())changes.put(group.key(entry.getKey()),entry.getValue());
                if(changesConsent&&clear&&!values.containsKey("enabled"))changes.put(group.key("enabled"),null);
                values.clear();clear=false;
                return group.store.publish(changes,changesConsent?group.name:null);
            }
        }
        public void apply(){commit();}
    }
    static byte[] snapshot(Context context)throws IOException {
        synchronized(LOCK){return SettingsBackup.encode(key->{Group group=(Group)open(context,key.group);if(!group.store.writable())throw new IOException("设置保存或完整性未确认；写入及导出已暂停，请先自行重启后核对");Object value=group.effective(key.name);return value==null?key.fallback:value;});}
    }
    interface RestoreConfirmation {
        boolean current();
    }

    static final class ConfirmationExpired extends IOException {}

    // Check page ownership after waiting for other settings or clipboard operations.
    // The check only reads lifecycle state. Never open a document while holding LOCK.
    static File restoreConfirmed(Context context, byte[] expected, Map<SettingsBackup.Key,Object> incoming,
                                 RecoveryPreview recovery, RestoreConfirmation confirmation) throws IOException {
        if (!confirmation.current()) throw new ConfirmationExpired();
        synchronized (LOCK) {
            if (!confirmation.current()) throw new ConfirmationExpired();
            if (recovery != null) return recover(context, recovery);
            restore(context, expected, incoming);
            return null;
        }
    }

    static void restore(Context context,byte[] expected,Map<SettingsBackup.Key,Object> incoming)throws IOException {
        synchronized(LOCK){if(!Arrays.equals(expected,snapshot(context)))throw new IOException("预览后本机设置已变化，请重新选择文件并核对");
            // Validate again through the production codec before constructing the single transaction.
            Map<SettingsBackup.Key,Object> checked=SettingsBackup.decode(SettingsBackup.encode(incoming::get));
            Store store=((Group)open(context,SettingsBackup.KEYS.get(0).group)).store;
            Map<String,Object> changes=new HashMap<>();
            for(Map.Entry<SettingsBackup.Key,Object> item:checked.entrySet())changes.put(item.getKey().group+':'+item.getKey().name,item.getValue());
            if(!store.publish(changes,null))throw new IOException("整组设置保存或读回未确认；当前继续显示上次确认值，写入及导出已暂停。请自行重启后核对");
        }
    }
    /** Opaque, single-use confirmation token. Constructed only from a fully valid backup. */
    static final class RecoveryPreview {
        private final Store store;private final Map<String,Object> before;
        private final SettingsRecoveryFiles.State evidence;private boolean used;
        final Map<SettingsBackup.Key,Object> incoming;
        private RecoveryPreview(Store store,Map<String,Object> before,SettingsRecoveryFiles.State evidence,Map<SettingsBackup.Key,Object> incoming){this.store=store;this.before=before;this.evidence=evidence;this.incoming=incoming;}
    }
    private static Map<String,Object> memory(Store store)throws IOException {
        try{Map<String,Object> copy=new HashMap<>();for(Map.Entry<String,?> entry:store.file.getAll().entrySet()){Object value=entry.getValue();if(value instanceof Set)value=Collections.unmodifiableSet(new HashSet<>((Set<?>)value));copy.put(entry.getKey(),value);}return Collections.unmodifiableMap(copy);}
        catch(RuntimeException error){throw new IOException("无法核对本地设置；尚未写入设置",error);}
    }
    static RecoveryPreview previewRecovery(Context context,byte[] backup)throws IOException {
        synchronized(LOCK){
            Map<SettingsBackup.Key,Object> checked=SettingsBackup.decode(backup);
            Store store=((Group)open(context,LEGACY[0])).store;
            if(store.ready)throw new IOException(store.writeUnconfirmed?"设置保存未确认，请先自行重启后核对；未自动重试":"本地设置未暂停，请使用普通还原并重新核对");
            if(store.recoveryAttempted)throw new IOException("本次进程已尝试修复，请先自行重启应用及输入法后核对；未自动重试");
            return new RecoveryPreview(store,memory(store),SettingsRecoveryFiles.inspect(store.context.getFilesDir(),store.context.getDataDir()),checked);
        }
    }
    static File recover(Context context,RecoveryPreview preview)throws IOException {
        synchronized(LOCK){
            Store store=((Group)open(context,LEGACY[0])).store;
            if(preview==null||preview.store!=store||preview.used||store.ready||store.recoveryAttempted)throw new IOException("修复确认已失效，请重新选择备份并核对；若已尝试保存，请先自行重启应用及输入法");
            preview.used=true;
            if(!preview.before.equals(memory(store)))throw new IOException("预览后本机设置已变化，请重新选择备份并核对；尚未写入设置");
            Map<SettingsBackup.Key,Object> checked=SettingsBackup.decode(SettingsBackup.encode(preview.incoming::get));
            File saved=SettingsRecoveryFiles.preserve(preview.evidence);
            // No editor is constructed before all observed surviving bytes are preserved.
            if (!preview.before.equals(memory(store))) throw new IOException("保存故障证据时本机设置已变化，尚未写入设置。请保留现场。");
            SettingsRecoveryFiles.verifyArchive(preview.evidence, saved);
            // The fence survives failed commits and rejects an older consent-bearing XML
            // after restart. Any failure from here is uncertain and is never retried here.
            store.recoveryAttempted=true;
            try{
                String fence=SettingsRecoveryFiles.beginRecovery(preview.evidence);
                File marker=new File(store.context.getFilesDir(),FILE+".migration-attempted");
                if(!marker.exists())markAttempt(marker);
                SharedPreferences.Editor edit=store.file.edit();
                for(Map.Entry<SettingsBackup.Key,Object> item:checked.entrySet())put(edit,item.getKey().group+':'+item.getKey().name,item.getValue());
                edit.putBoolean("clipboard:enabled",false).putBoolean("candidate-learning:enabled",false).putBoolean(MIGRATED,true).putString(RECOVERY_FENCE,fence);
                // commit(false) can still replace process memory. Never retry in this process,
                // and keep all Group views fail-closed even after a successful recovery.
                SettingsRecoveryFiles.checkBeforeCommit(preview.evidence, saved, fence);
                if (!edit.commit()) throw new IOException("修复写入未确认");
                Map<String,Object> readback=memory(store);
                if(!fence.equals(readback.get(RECOVERY_FENCE))||!fence.equals(SettingsRecoveryFiles.currentFence(store.context.getFilesDir()))||!Boolean.TRUE.equals(readback.get(MIGRATED))||!Boolean.FALSE.equals(readback.get("clipboard:enabled"))||!Boolean.FALSE.equals(readback.get("candidate-learning:enabled")))throw new IOException("修复读回未确认");
                for(Map.Entry<SettingsBackup.Key,Object> item:checked.entrySet())if(!item.getValue().equals(readback.get(item.getKey().group+':'+item.getKey().name)))throw new IOException("修复读回未确认");
                SettingsRecoveryFiles.verifyArchive(preview.evidence, saved);
            } catch (IOException | RuntimeException uncertain) {
                throw new IOException("修复结果未确认，内存或磁盘可能已变化。请保留现场和故障目录（"
                        + saved.getName() + "），自行重启应用及输入法后核对。未自动重试。", uncertain);
            }
            return saved;
        }
    }
    private AppPreferences(){}
}
