package org.wangshu.ime;

import android.content.*;
import android.os.PersistableBundle;
import android.util.AtomicFile;
import org.json.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.*;

/** Opt-in bounded plain-text history; private app storage, never follows URIs. */
final class ClipboardStore {
    static final int MAX_ENTRIES=100,MAX_TEXT=8000;
    static final long DAY=86400000L;
    private static ClipboardStore instance;
    private static IOException startupFailure;
    private final AtomicFile file;
    private final File path,marker;
    private JSONArray rows;
    private byte[] baseline;
    private boolean frozen,initialized;
    static final class UnconfirmedSaveException extends IOException {UnconfirmedSaveException(){super("剪贴板历史结果未确认，已暂停记录和修改；请保留本机文件，不要重复操作");}UnconfirmedSaveException(Throwable cause){super("剪贴板历史结果未确认，已暂停记录和修改；请保留本机文件，不要重复操作",cause);}}
    static final class StaleClearException extends IOException {
        StaleClearException(){super("剪贴板历史已更新，请重新核对后再清空。");}
    }
    static final class StaleEntryException extends IOException {
        StaleEntryException(){super("剪贴板条目已改变，请重新打开后核对。");}
    }
    static synchronized ClipboardStore get(Context context)throws IOException {if(startupFailure!=null)throw startupFailure;if(instance==null)try{instance=new ClipboardStore(new File(context.getFilesDir(),"clipboard-v1.json"));}catch(IOException e){startupFailure=new UnconfirmedSaveException(e);throw startupFailure;}instance.ensureReady();return instance;}
    ClipboardStore(File target)throws IOException {
        path = target;
        marker = new File(target + ".pending");
        file = new AtomicFile(target);
        rows = new JSONArray();
        ensureReady();
        baseline = readBase();
        if (baseline != null) {
            String decoded = decodeUtf8(baseline);
            // Only the parser skips a legacy UTF-8 marker. Keep the original bytes for stale-write checks.
            if (decoded.startsWith("\uFEFF")) decoded = decoded.substring(1);
            new PersonalStore.JsonSyntax(decoded).validate();
            try {
                JSONObject source = new JSONObject(decoded);
                if (!(source.get("version") instanceof Integer) || source.getInt("version") != 1)
                    throw new IOException("不支持的剪贴板版本");
                rows = validate(source.getJSONArray("items"));
            } catch (JSONException e) {
                throw new IOException("剪贴板历史不可读，原文件保留", e);
            }
        }
        initialized = true;
    }
    private static String decodeUtf8(byte[] bytes)throws IOException {try{return StandardCharsets.UTF_8.newDecoder().onMalformedInput(java.nio.charset.CodingErrorAction.REPORT).onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT).decode(java.nio.ByteBuffer.wrap(bytes)).toString();}catch(java.nio.charset.CharacterCodingException e){throw new IOException("剪贴板历史编码无效，原文件保留",e);}}
    private static boolean regularFileExists(File candidate)throws IOException {try{BasicFileAttributes a=Files.readAttributes(candidate.toPath(),BasicFileAttributes.class,LinkOption.NOFOLLOW_LINKS);if(!a.isRegularFile())throw new UnconfirmedSaveException();return true;}catch(NoSuchFileException absent){return false;}catch(RuntimeException denied){throw new UnconfirmedSaveException(denied);}}
    private byte[] readBase()throws IOException {if(!regularFileExists(path))return null;try(InputStream in=Files.newInputStream(path.toPath(),StandardOpenOption.READ,LinkOption.NOFOLLOW_LINKS)){return PersonalStore.read(in);}catch(RuntimeException e){throw new UnconfirmedSaveException(e);}}
    // Compare the original bytes, including any legacy marker, without copying the whole file.
    private boolean baselineMatches()throws IOException {
        if(!regularFileExists(path))return baseline==null;
        if(baseline==null)return false;
        try(InputStream in=Files.newInputStream(path.toPath(),StandardOpenOption.READ,LinkOption.NOFOLLOW_LINKS)){
            byte[] block=new byte[Math.min(32768,Math.max(1,baseline.length))];
            int offset=0;
            for(int count;(count=in.read(block))!=-1;){
                if(count<=0||count>baseline.length-offset)return false;
                if(!java.nio.ByteBuffer.wrap(baseline,offset,count).equals(
                        java.nio.ByteBuffer.wrap(block,0,count)))return false;
                offset+=count;
            }
            return offset==baseline.length;
        }catch(RuntimeException error){throw new UnconfirmedSaveException(error);}
    }
    private synchronized void ensureReady()throws IOException {if(frozen)throw new UnconfirmedSaveException();try{if(regularFileExists(marker)||regularFileExists(new File(path+".new"))||regularFileExists(new File(path+".bak"))||(initialized&&!baselineMatches()))throw new UnconfirmedSaveException();}catch(IOException e){frozen=true;throw new UnconfirmedSaveException(e);}}
    static String allowedText(ClipData clip,boolean enabled,boolean privateEditor){
        if(!enabled||privateEditor||clip==null||clip.getItemCount()!=1)return null;
        ClipDescription description=clip.getDescription();PersistableBundle extras=description.getExtras();if(extras!=null&&extras.getBoolean("android.content.extra.IS_SENSITIVE",false))return null;
        if(!description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN))return null;
        ClipData.Item item=clip.getItemAt(0);if(item.getUri()!=null||item.getIntent()!=null||item.getText()==null)return null;
        try{return PersonalStore.text(item.getText().toString(),MAX_TEXT,true);}catch(IOException e){return null;}
    }
    private static JSONArray validate(JSONArray source)throws IOException {
        if(source.length()>MAX_ENTRIES)throw new IOException("历史条目超过100条");JSONArray out=new JSONArray();HashSet<String> ids=new HashSet<>();try{for(int i=0;i<source.length();i++){JSONObject item=source.getJSONObject(i);if(!(item.get("id") instanceof String)||!(item.get("text") instanceof String)||(!(item.get("at") instanceof Long)&&!(item.get("at") instanceof Integer)))throw new IOException("历史字段类型无效");String id=item.getString("id");if(!UUID.fromString(id).toString().equals(id)||!ids.add(id))throw new IOException("历史编号无效");String text=PersonalStore.text(item.getString("text"),MAX_TEXT,true);long at=item.getLong("at");if(at<0||!(item.get("pinned") instanceof Boolean))throw new IOException("历史记录格式无效");out.put(new JSONObject().put("id",id).put("text",text).put("at",at).put("pinned",item.getBoolean("pinned")));}}catch(JSONException|IllegalArgumentException e){throw new IOException("历史记录格式无效",e);}return out;
    }
    private void save(JSONArray next)throws IOException {
        JSONArray checked=validate(next);byte[] bytes;try{bytes=new JSONObject().put("version",1).put("items",checked).toString().getBytes(StandardCharsets.UTF_8);}catch(JSONException e){throw new IOException("历史保存失败",e);}if(bytes.length>PersonalStore.MAX_BYTES)throw new IOException("历史文件超过1MiB");
        ensureReady();FileOutputStream out=null;try{
            if(!marker.createNewFile())throw new UnconfirmedSaveException();
            try(FileOutputStream pending=new FileOutputStream(marker)){pending.write(1);pending.getFD().sync();}
            if(regularFileExists(new File(path+".new"))||regularFileExists(new File(path+".bak")))throw new UnconfirmedSaveException();
            if(!Arrays.equals(baseline,readBase()))throw new UnconfirmedSaveException();
            out=file.startWrite();out.write(bytes);out.getFD().sync();file.finishWrite(out);out=null;
            if(regularFileExists(new File(path+".new"))||regularFileExists(new File(path+".bak"))||!Arrays.equals(bytes,readBase()))throw new UnconfirmedSaveException();
            if(!marker.delete())throw new UnconfirmedSaveException();
            baseline=bytes;ensureReady();rows=checked;
        }catch(IOException|RuntimeException e){frozen=true;if(out!=null)try{out.close();}catch(IOException ignored){}throw new UnconfirmedSaveException(e);}
    }
    private JSONArray copy()throws IOException {try{return new JSONArray(rows.toString());}catch(JSONException e){throw new IOException("历史读取失败",e);}}
    private static long window(int days)throws IOException {if(days!=1&&days!=7&&days!=30)throw new IOException("无效保存期限");return days*DAY;}
    private JSONArray visible(long now,int days)throws IOException {
        long age=window(days);JSONArray result=new JSONArray();try{for(int pinned=1;pinned>=0;pinned--)for(int i=0;i<rows.length();i++){JSONObject item=rows.getJSONObject(i);boolean pin=item.getBoolean("pinned");if(pin!=(pinned==1))continue;if(pin||now-item.getLong("at")<=age)result.put(new JSONObject(item.toString()));}}catch(JSONException e){throw new IOException("历史读取失败",e);}return result;
    }
    // Check the exact displayed entry without expiring or rewriting unrelated rows.
    synchronized void requireVisible(String id,String expected,long now,int days)throws IOException {
        ensureReady();
        checkLive(id,expected,now,days);
    }
    // Called immediately before a host commit. No disk I/O or lock held across the host call.
    synchronized void checkLive(String id,String expected,long now,int days)throws IOException {
        if(frozen)throw new UnconfirmedSaveException();
        long age=window(days);
        try {
            for(int i=0;i<rows.length();i++){
                JSONObject row=rows.getJSONObject(i);
                if(!id.equals(row.getString("id")))continue;
                if(expected.equals(row.getString("text")) &&
                        (row.getBoolean("pinned") || now-row.getLong("at")<=age))return;
                break;
            }
        }catch(JSONException error){throw new IOException("历史读取失败",error);}
        throw new StaleEntryException();
    }
    // Editor recreation must never prune the source or other history. A missing
    // row is final. An expired one may become visible if the policy is restored.
    synchronized String textForEdit(String id, int days) throws IOException {
        ensureReady();
        try {
            for (int i = 0; i < rows.length(); i++) {
                JSONObject row = rows.getJSONObject(i);
                if (!row.getString("id").equals(id)) continue;
                String text = row.getString("text");
                checkLive(id, text, System.currentTimeMillis(), days);
                return text;
            }
            return null;
        } catch (JSONException invalid) {
            throw new IOException("历史读取失败", invalid);
        }
    }
    synchronized JSONArray list(long now,int days)throws IOException {ensureReady();JSONArray current=visible(now,days);if(current.length()!=rows.length())save(current);return current;}
    synchronized boolean add(String value,long now,int days)throws IOException {
        ensureReady();PersonalStore.text(value,MAX_TEXT,true);JSONArray fresh=visible(now,days),next=new JSONArray();boolean pin=false;String id=UUID.randomUUID().toString();try{for(int i=0;i<fresh.length();i++){JSONObject item=fresh.getJSONObject(i);if(value.equals(item.getString("text"))){pin=item.getBoolean("pinned");id=item.getString("id");now=Math.max(now,item.getLong("at"));}else next.put(item);}if(next.length()>=MAX_ENTRIES){int victim=-1;long oldest=Long.MAX_VALUE;for(int i=0;i<next.length();i++){JSONObject item=next.getJSONObject(i);if(!item.getBoolean("pinned")&&item.getLong("at")<oldest){victim=i;oldest=item.getLong("at");}}if(victim<0)return false;next.remove(victim);}JSONArray ordered=new JSONArray().put(new JSONObject().put("id",id).put("text",value).put("at",now).put("pinned",pin));for(int i=0;i<next.length();i++)ordered.put(next.getJSONObject(i));save(ordered);return true;}catch(JSONException e){throw new IOException("历史保存失败",e);}
    }
    synchronized void edit(String id, String expected, String value, int days) throws IOException {
        // Check time after acquiring the store lock, not when the editor was opened.
        edit(id, expected, value, System.currentTimeMillis(), days);
    }
    synchronized void edit(String id, String expected, String value, long now, int days) throws IOException {
        // Do not call list(): a refused edit must not rewrite or prune other rows.
        requireVisible(id, expected, now, days);
        PersonalStore.text(value, MAX_TEXT, true);
        JSONArray next = copy();
        try {
            JSONObject target = null;
            for (int i = 0; i < next.length(); i++) {
                JSONObject item = next.getJSONObject(i);
                if (id.equals(item.getString("id"))) target = item;
                else if (value.equals(item.getString("text"))) throw new IOException("已有相同内容的条目");
            }
            if (target == null) throw new StaleEntryException();
            target.put("text", value);
            save(next);
        } catch (JSONException invalid) {
            throw new IOException("历史保存失败", invalid);
        }
    }
    synchronized void pin(String id, boolean pin) throws IOException {
        pin(id, null, pin);
    }
    synchronized void pin(String id, String expectedText, boolean pin) throws IOException {
        ensureReady();
        JSONArray next = copy();
        try {
            for (int i = 0; i < next.length(); i++) {
                JSONObject item = next.getJSONObject(i);
                if (!id.equals(item.getString("id"))) continue;
                if (expectedText != null && (!expectedText.equals(item.getString("text")) ||
                        pin == item.getBoolean("pinned"))) throw new StaleEntryException();
                item.put("pinned",pin);
                save(next);
                return;
            }
            throw new StaleEntryException();
        } catch (JSONException e) {
            throw new IOException("历史保存失败",e);
        }
    }

    synchronized void remove(String id, String expected) throws IOException {
        remove(id, expected, null);
    }
    synchronized void remove(String id, String expected, Boolean expectedPin) throws IOException {
        ensureReady();
        JSONArray next = copy();
        try {
            for (int i = 0; i < next.length(); i++) {
                JSONObject item = next.getJSONObject(i);
                if (!id.equals(item.getString("id"))) continue;
                if (!expected.equals(item.getString("text")) ||
                        (expectedPin != null && expectedPin != item.getBoolean("pinned"))) {
                    throw new StaleEntryException();
                }
                next.remove(i);
                save(next);
                return;
            }
            if (expectedPin != null) throw new StaleEntryException();
        } catch (JSONException e) {
            throw new IOException("历史保存失败",e);
        }
    }
    static final class ClearPreview {
        private final ClipboardStore owner;
        private final byte[] expected;
        private boolean used;
        final int count;

        private ClearPreview(ClipboardStore owner,byte[] expected,int count) {
            this.owner=owner;
            this.expected=expected;
            this.count=count;
        }
    }

    synchronized ClearPreview previewClear()throws IOException {
        ensureReady();
        // Each confirmed save replaces this byte array, even if its length is unchanged.
        return new ClearPreview(this,baseline,rows.length());
    }

    synchronized void confirmClear(ClearPreview preview)throws IOException {
        if(preview==null||preview.owner!=this||preview.used||preview.expected!=baseline)
            throw new StaleClearException();
        preview.used=true;
        ensureReady();
        if(preview.count!=0)save(new JSONArray());
    }
}
