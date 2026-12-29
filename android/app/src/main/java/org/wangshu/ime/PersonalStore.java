package org.wangshu.ime;

import android.content.Context;
import android.util.AtomicFile;
import org.json.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.text.Normalizer;
import java.util.*;

/** Explicitly authored local data only. No key logging, clipboard capture or audio. */
final class PersonalStore {
    static final int MAX_BYTES=1024*1024, MAX_WORDS=2000, MAX_PHRASES=1000, MAX_FAVORITES=64;
    private static final int MAX_JSON_DEPTH=16, MAX_JSON_CONTAINERS=4096, MAX_JSON_SEPARATORS=32000;
    private static volatile PersonalStore instance;
    // The final editor callback must not acquire the store lock or inspect files.
    // Drop this receipt before publication, including a write whose outcome is uncertain.
    private volatile PhraseSource activePhrases;
    private volatile Object entryGeneration;

    private void invalidateViews() {
        activePhrases = null;
        entryGeneration = null;
    }

    private final AtomicFile file;
    private final File path,pendingMarker,staged;
    static final class UnconfirmedSaveException extends IOException {UnconfirmedSaveException(){super("保存结果未确认，个人数据已暂停修改；请保留文件并检查");}UnconfirmedSaveException(Throwable cause){super("保存结果未确认，个人数据已暂停修改；请保留文件并检查",cause);}}
    static final class StaleDataException extends IOException {
        StaleDataException(){super("本机个人数据已更新，请重新打开或预览后再确认。");}
    }
    private JSONObject data;
    private long revision;
    private boolean recovering;
    // A prior AtomicFile write can leave its staging file beside a readable base.
    // Only explicit recovery may archive it and unblock normal writes.
    private boolean hasStage(){
        return !java.nio.file.Files.notExists(staged.toPath(),java.nio.file.LinkOption.NOFOLLOW_LINKS);
    }
    private boolean blocked(){
        boolean unavailable = recovering || pendingMarker.exists() || hasStage();
        if (unavailable) invalidateViews();
        return unavailable;
    }
    private void ensureReadable()throws IOException {if(blocked())throw new UnconfirmedSaveException();}
    synchronized long revision(){return blocked()?-1:revision;}
    private static File target(Context context){return new File(context.getFilesDir(),"personal-v1.json");}
    static synchronized PersonalStore get(Context context)throws IOException {
        if(instance==null)instance=new PersonalStore(target(context));
        return instance;
    }
    static PersonalRecoveryFiles.Plan prepareRecovery(Context context,byte[] external)throws IOException {
        return PersonalRecoveryFiles.prepare(target(context),external);
    }
    static File recover(Context context,PersonalRecoveryFiles.Plan plan)throws IOException {
        PersonalStore loaded;
        synchronized(PersonalStore.class){loaded=instance;}
        return loaded==null?PersonalRecoveryFiles.restore(target(context),plan):loaded.restore(plan);
    }
    File restore(PersonalRecoveryFiles.Plan plan)throws IOException {
        return restore(plan, -1);
    }
    private File restore(PersonalRecoveryFiles.Plan plan, long expected) throws IOException {
        if (plan == null || plan.exact != (expected >= 0)) throw new StaleDataException();
        // Compare subsequent writes against the same canonical representation as a cold open.
        JSONObject replacement=plan.canonicalData();
        synchronized(this){
            if (plan.exact) {
                ensureReadable();
                if (revision != expected) throw new StaleDataException();
            }
            if(recovering)throw new UnconfirmedSaveException();
            invalidateViews();
            recovering=true;
        }
        try{
            // Fault copies and directory sync can take time. Candidate reads fail fast meanwhile.
            File archive=PersonalRecoveryFiles.restore(path,plan);
            synchronized(this){data=replacement;revision++;}
            return archive;
        }finally{
            synchronized(this){recovering=false;}
        }
    }
    PersonalStore(File path)throws IOException {
        this.path=path;pendingMarker=new File(path.getPath()+".pending");file=new AtomicFile(path);
        File backup=new File(path+".bak");
        staged=new File(path+".new");
        if(!path.exists()&&!backup.exists()&&!blocked()){
            data=empty();
            return;
        }
        try(PersonalRecoveryFiles.Lock ignored=PersonalRecoveryFiles.lock(path)){
            ensureReadable();
            File effective=backup.exists()?backup:path;
            if(effective.exists()){
                // Opening a blocked store must preserve AtomicFile's backup and staging evidence.
                try(InputStream in=new FileInputStream(effective)){data=parse(read(in));}
            }else data=empty();
        }
    }
    static JSONObject empty(){try{return new JSONObject().put("kind","wangshu-personal").put("version",1).put("words",new JSONArray()).put("phrases",new JSONArray());}catch(JSONException e){throw new AssertionError(e);}}
    static byte[] read(InputStream stream)throws IOException {
        if(stream==null)throw new IOException("无法读取文件");
        ByteArrayOutputStream out=new ByteArrayOutputStream();byte[] block=new byte[8192];int n;
        while ((n = stream.read(block)) != -1) {
            if (n <= 0 || n > block.length) throw new IOException("文件提供方返回了无效的读取长度");
            if (n > MAX_BYTES - out.size()) throw new IOException("文件超过 1 MiB 限制");
            out.write(block, 0, n);
        }
        return out.toByteArray();
    }
    static String text(String value,int limit,boolean multiline)throws IOException {
        if(value==null||value.trim().isEmpty()||value.codePointCount(0,value.length())>limit)throw new IOException("内容为空或超过长度限制");
        for(int i=0;i<value.length();){int c=value.codePointAt(i);if((c<32&&!(multiline&&(c=='\n'||c=='\t')))||(c>=127&&c<=159)||(c>=0xD800&&c<=0xDFFF))throw new IOException("内容包含不支持的控制字符");i+=Character.charCount(c);}return value;
    }
    // Only dictionary words are canonicalized; phrases and clipboard call text() unchanged.
    private static String wordText(String value)throws IOException {
        if(value==null)throw new IOException("词条不能为空");
        return text(Normalizer.normalize(value,Normalizer.Form.NFC),200,false);
    }
    static String key(String input)throws IOException {
        if(input==null)throw new IOException("拼音不能为空");
        String value=input.trim().replace("'","");
        if(!value.matches("[a-zA-Z]{1,64}"))throw new IOException("拼音仅支持 1–64 个英文字母，ü 请用 v");
        return value.toLowerCase(Locale.ROOT);
    }
    private static String field(JSONObject object,String name)throws JSONException,IOException {Object value=object.get(name);if(!(value instanceof String))throw new IOException("文本字段必须是字符串");return (String)value;}
    private static void fields(JSONObject object,String... allowed)throws IOException {for(Iterator<String> it=object.keys();it.hasNext();)if(!Arrays.asList(allowed).contains(it.next()))throw new IOException("条目包含未知字段，未导入");}
    private static String decode(byte[] bytes)throws IOException {
        if(bytes.length>MAX_BYTES)throw new IOException("文件超过 1 MiB 限制");
        java.nio.ByteBuffer input=java.nio.ByteBuffer.wrap(bytes);
        try{return StandardCharsets.UTF_8.newDecoder().onMalformedInput(java.nio.charset.CodingErrorAction.REPORT).onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT).decode(input).toString();}
        catch(java.nio.charset.CharacterCodingException e){int line=1;boolean carriage=false;for(int i=0;i<input.position();i++){int c=bytes[i]&255;if(c==13){line++;carriage=true;}else if(c==10){if(!carriage)line++;carriage=false;}else carriage=false;}throw new IOException("第 "+line+" 行：文件不是有效的 UTF-8",e);}
    }
    /** Bounds allocation and recursion before Android's permissive JSONTokener runs. */
    static final class JsonSyntax {
        private final String input;private int at,containers,separators;
        JsonSyntax(String value){input=value;}
        private void fail()throws IOException {throw new IOException("JSON 格式不正确，位置 "+(at+1));}
        private void space(){while(at<input.length()&&(input.charAt(at)==' '||input.charAt(at)=='\t'||input.charAt(at)=='\r'||input.charAt(at)=='\n'))at++;}
        private boolean take(char c){if(at<input.length()&&input.charAt(at)==c){at++;return true;}return false;}
        private void expect(char c)throws IOException {if(!take(c))fail();}
        private boolean digit(){return at<input.length()&&input.charAt(at)>='0'&&input.charAt(at)<='9';}
        private void string()throws IOException {
            expect('"');while(at<input.length()){char c=input.charAt(at++);if(c=='"')return;if(c<32)fail();if(c=='\\'){if(at==input.length())fail();char escape=input.charAt(at++);if(escape=='u'){for(int i=0;i<4;i++){if(at==input.length())fail();char hex=input.charAt(at++);if(!((hex>='0'&&hex<='9')||(hex>='a'&&hex<='f')||(hex>='A'&&hex<='F')))fail();}}else if("\"\\/bfnrt".indexOf(escape)<0)fail();}}fail();
        }
        private void number()throws IOException {
            take('-');if(!take('0')){if(!digit()||input.charAt(at)=='0')fail();while(digit())at++;}
            if(take('.')){if(!digit())fail();while(digit())at++;}
            if(take('e')||take('E')){if(!take('+'))take('-');if(!digit())fail();while(digit())at++;}
        }
        private void comma()throws IOException {expect(',');if(++separators>MAX_JSON_SEPARATORS)throw new IOException("JSON 项目数量超过格式限制");}
        private String memberName() throws IOException {
            int start = at;
            string();
            String name = input.substring(start + 1, at - 1);
            if (name.indexOf('\\') < 0) return name;
            // Compare escaped names as the Android parser will see them.
            try {
                Object decoded = new JSONTokener(input.substring(start, at)).nextValue();
                if (decoded instanceof String) return (String) decoded;
            } catch (JSONException invalid) {
                throw new IOException("JSON 字段名格式错误", invalid);
            }
            throw new IOException("JSON 字段名格式错误");
        }

        private void value(int depth)throws IOException {
            space();if(at==input.length())fail();char first=input.charAt(at);
            if (first == '{' || first == '[') {
                if (depth >= MAX_JSON_DEPTH || ++containers > MAX_JSON_CONTAINERS)
                    throw new IOException("JSON 层级或项目数量超过格式限制");
                at++;
                space();
                if (first == '{') {
                    if (take('}')) return;
                    Set<String> keys = new HashSet<>();
                    while (true) {
                        if (!keys.add(memberName())) throw new IOException("JSON 对象包含重复字段");
                        space();
                        expect(':');
                        value(depth + 1);
                        space();
                        if (take('}')) return;
                        comma();
                        space();
                    }
                } else {
                    if (take(']')) return;
                    while (true) {
                        value(depth + 1);
                        space();
                        if (take(']')) return;
                        comma();
                    }
                }
            }
            else if(first=='"')string();else if(first=='-'||(first>='0'&&first<='9'))number();
            else {for(String literal:new String[]{"true","false","null"})if(input.startsWith(literal,at)){at+=literal.length();return;}fail();}
        }
        void validate()throws IOException {value(0);space();if(at!=input.length())fail();}
    }
    static JSONObject parse(byte[] bytes)throws IOException {return parseJson(decode(bytes));}
    private static JSONObject parseJson(String decoded)throws IOException {
        return parseJson(decoded, false);
    }
    // Only external imports may carry a single UTF-8 marker. Validate size
    // and encoding first. Exact previews still bind the original bytes.
    private static String decodeExternal(byte[] source) throws IOException {
        String decoded = decode(source);
        return decoded.startsWith("\uFEFF") ? decoded.substring(1) : decoded;
    }
    static JSONObject parseExact(byte[] source) throws IOException {
        return parseJson(decodeExternal(source), true);
    }
    private static JSONObject parseJson(String decoded, boolean exact) throws IOException {
        new JsonSyntax(decoded).validate();
        try{
            JSONTokener tokens=new JSONTokener(decoded);Object value=tokens.nextValue();
            if(!(value instanceof JSONObject)||tokens.nextClean()!=0)throw new IOException("需要单个 JSON 对象");JSONObject input=(JSONObject)value;
            if(!"wangshu-personal".equals(input.getString("kind"))||!(input.get("version") instanceof Integer))throw new IOException("不支持的个人词库格式或版本");
            int version=input.getInt("version");
            // Normalizing an empty favorites array to local V1 loses its explicit presence.
            if (exact && (version != 2 || input.optJSONArray("favorites") == null))
                throw new IOException("替换需要明确包含收藏列表的完整 V2 备份。旧版请使用合并导入。");
            if(version==2)fields(input,"kind","version","words","phrases","favorites");
            else if(version==1)fields(input,"kind","version","words","phrases");
            else throw new IOException("不支持的个人词库格式或版本");
            JSONArray words=input.getJSONArray("words"),phrases=input.getJSONArray("phrases");
            if(words.length()>MAX_WORDS||phrases.length()>MAX_PHRASES)throw new IOException("条目超过词库 2000 / 常用语 1000 限制");
            JSONObject clean=empty();Set<String> seen=new HashSet<>();
            for(int i=0;i<words.length();i++){JSONObject w=words.getJSONObject(i);fields(w,"pinyin","text");String k=key(field(w,"pinyin")),t=wordText(field(w,"text"));if(seen.add(k+"\u0000"+t))clean.getJSONArray("words").put(new JSONObject().put("pinyin",k).put("text",t));}
            seen.clear();
            for(int i=0;i<phrases.length();i++){
                JSONObject p=phrases.getJSONObject(i);fields(p,"text","shortcut");
                String t=text(field(p,"text"),4000,true),s=p.has("shortcut")?field(p,"shortcut").trim():"";
                if(!s.isEmpty()&&!s.matches("[a-zA-Z]{1,32}"))throw new IOException("常用语简称仅支持 1–32 个英文字母");
                s=s.toLowerCase(Locale.ROOT);
                if(seen.add(s+"\u0000"+t))clean.getJSONArray("phrases").put(new JSONObject().put("text",t).put("shortcut",s));
            }
            if(version==2)writeFavorites(clean,readFavorites(input.getJSONArray("favorites")));
            if (exact && (clean.getJSONArray("words").length() != words.length()
                    || clean.getJSONArray("phrases").length() != phrases.length()
                    || favoriteCount(clean) != input.getJSONArray("favorites").length()))
                throw new IOException("完整备份包含重复条目，请先核对，未替换。");
            return clean;
        }catch(JSONException e){throw new IOException("个人词库文件不完整或格式不正确",e);}
    }
    private static LinkedHashSet<String> readFavorites(JSONArray entries)throws IOException {
        LinkedHashSet<String> favorites=new LinkedHashSet<>();
        if(entries==null)return favorites;
        if(entries.length()>MAX_FAVORITES)throw new IOException("表情和颜文字收藏最多 64 项");
        for(int i=0;i<entries.length();i++){
            Object value=entries.opt(i);
            if(!(value instanceof String)||EmojiCatalog.find((String)value)==null)
                throw new IOException("收藏项不在内置表情和颜文字目录");
            favorites.add((String)value);
        }
        return favorites;
    }
    private static void writeFavorites(JSONObject data,Set<String> favorites)throws IOException,JSONException {
        if(favorites.size()>MAX_FAVORITES)throw new IOException("表情和颜文字收藏最多 64 项");
        data.put("version",favorites.isEmpty()?1:2);
        if(favorites.isEmpty())data.remove("favorites");
        else data.put("favorites",new JSONArray(favorites));
    }
    static int favoriteCount(JSONObject data) {
        JSONArray favorites=data.optJSONArray("favorites");
        return favorites==null?0:favorites.length();
    }
    static final class ImportData {
        final JSONObject data;final String format;
        ImportData(JSONObject value,String name){data=value;format=name;}
    }
    static ImportData importFile(byte[] bytes)throws IOException {
        String decoded = decodeExternal(bytes);
        String trimmed=decoded.trim();if(trimmed.startsWith("{")||trimmed.startsWith("["))return new ImportData(parseJson(decoded),"JSON");
        return new ImportData(parseTsv(decoded),"TSV");
    }
    static JSONObject parseImport(byte[] bytes)throws IOException {return importFile(bytes).data;}
    private static JSONObject parseTsv(String decoded)throws IOException {
        JSONObject result=empty();Set<String> seen=new HashSet<>();int lineNumber=0;boolean first=true;
        try(BufferedReader lines=new BufferedReader(new StringReader(decoded))){String line;
            while((line=lines.readLine())!=null){lineNumber++;String trimmed=line.trim();if(trimmed.isEmpty()||trimmed.startsWith("#"))continue;
                int tab=line.indexOf('\t');if(tab<0||line.indexOf('\t',tab+1)>=0)throw new IOException("第 "+lineNumber+" 行：需要恰好两列（拼音、词条），以一个制表符分隔；未实现权重或来源列");
                String pinyin=line.substring(0,tab),raw=line.substring(tab+1);
                String firstColumn=pinyin.trim(),secondColumn=raw.trim();
                boolean header=(firstColumn.matches("(?i)pinyin")&&secondColumn.matches("(?i)text"))||
                        (firstColumn.equals("拼音")&&secondColumn.equals("词条"));
                if(header){if(!first)throw new IOException("第 "+lineNumber+" 行：表头只能出现在第一条记录之前");first=false;continue;}first=false;
                try{String k=key(pinyin),t=wordText(raw);if(seen.add(k+"\u0000"+t)){if(seen.size()>MAX_WORDS)throw new IOException("去重后词条超过 2000 条限制");result.getJSONArray("words").put(new JSONObject().put("pinyin",k).put("text",t));}}
                catch(IOException e){throw new IOException("第 "+lineNumber+" 行："+e.getMessage(),e);}
            }
            if(seen.isEmpty())throw new IOException("文件没有可导入词条；TSV 每行需要拼音和词条两列");
            return parse(bytes(result));
        }catch(JSONException e){throw new IOException("第 "+lineNumber+" 行：词条格式不正确",e);}
    }
    synchronized JSONObject snapshot()throws IOException {ensureReadable();return parse(bytes(data));}
    // A split session retains the receipt and its own row, never the other phrases.
    final class PhraseSource implements java.util.function.BooleanSupplier {
        private final boolean shared = instance == PersonalStore.this;
        private PhraseSource() {}

        @Override public boolean getAsBoolean() {
            return (!shared || instance == PersonalStore.this) && activePhrases == this;
        }

        void check() throws StaleDataException {
            if (!getAsBoolean()) throw new StaleDataException();
        }

        void saveSelection(String text) throws IOException {
            synchronized (PersonalStore.this) {
                check();
                putPhrase(-1, text, "");
                // This append cannot change any displayed row. Keep the split usable.
                activePhrases = this;
            }
        }

        void removeRow(int index, JSONObject item) throws IOException {
            synchronized (PersonalStore.this) {
                check();
                remove("phrases", index, item);
            }
        }
    }

    static final class PhraseRows {
        final JSONArray items;
        final PhraseSource source;
        private PhraseRows(JSONArray items, PhraseSource source) {
            this.items = items;
            this.source = source;
        }
    }

    synchronized PhraseRows panelPhrases() throws IOException {
        try {
            JSONArray rows = snapshot().getJSONArray("phrases");
            if (activePhrases == null) activePhrases = new PhraseSource();
            return new PhraseRows(rows, activePhrases);
        } catch (JSONException invalid) {
            throw new IOException("常用语暂不可读，原数据保留", invalid);
        }
    }

    synchronized long phraseRevision()throws IOException {ensureReadable();return revision;}
    synchronized PersonalPhraseAssociation.PhraseData associationPhrases()throws IOException {
        ensureReadable();
        try{JSONArray rows=data.getJSONArray("phrases");ArrayList<String> out=new ArrayList<>();for(int i=0;i<rows.length();i++)out.add(rows.getJSONObject(i).getString("text"));return new PersonalPhraseAssociation.PhraseData(revision,out);}
        catch(JSONException invalid){throw new IOException("个人短语暂不可读，原数据保留",invalid);}
    }
    // Both readers supply an empty shortcut for older text-only phrases.
    // Only compact an oversized encoding. Never change the in-memory rows.
    private static JSONObject withoutEmptyShortcuts(JSONObject value) throws IOException {
        JSONArray rows = value.optJSONArray("phrases");
        if (rows == null || rows.length() > MAX_PHRASES) return value;
        try {
            JSONArray phrases = new JSONArray();
            boolean changed = false;
            for (int i = 0; i < rows.length(); i++) {
                JSONObject row = rows.optJSONObject(i);
                if (row != null && row.length() == 2 && row.has("text")
                        && "".equals(row.opt("shortcut"))) {
                    phrases.put(new JSONObject().put("text", row.get("text")));
                    changed = true;
                } else {
                    phrases.put(rows.get(i));
                }
            }
            if (!changed) return value;
            JSONObject copy = new JSONObject();
            for (Iterator<String> it = value.keys(); it.hasNext();) {
                String key = it.next();
                copy.put(key, "phrases".equals(key) ? phrases : value.get(key));
            }
            return copy;
        } catch (JSONException invalid) {
            throw new IOException("常用语数据格式不正确", invalid);
        }
    }

    static byte[] bytes(JSONObject value) throws IOException {
        java.nio.ByteBuffer encoded = encode(value);
        if (encoded.remaining() > MAX_BYTES) {
            JSONObject compact = withoutEmptyShortcuts(value);
            if (compact != value) encoded = encode(compact);
            if (encoded.remaining() > MAX_BYTES) throw new IOException("文件超过 1 MiB 限制");
        }
        byte[] bytes = new byte[encoded.remaining()];
        encoded.get(bytes);
        return bytes;
    }

    private static java.nio.ByteBuffer encode(JSONObject value) throws IOException {
        String json=value.toString();
        if(json.contains("\\/")){
            // Match the shared file's compact slash representation. Consume
            // whole escapes so a literal backslash followed by a slash stays intact.
            StringBuilder compact=new StringBuilder(json.length());
            for(int i=0;i<json.length();i++){
                char current=json.charAt(i);
                if(current=='\\'&&i+1<json.length()){
                    char escaped=json.charAt(++i);
                    if(escaped!='/')compact.append(current);
                    compact.append(escaped);
                }else compact.append(current);
            }
            json=compact.toString();
        }
        try{
            return StandardCharsets.UTF_8.newEncoder()
                    .onMalformedInput(java.nio.charset.CodingErrorAction.REPORT)
                    .onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT)
                    .encode(java.nio.CharBuffer.wrap(json));
        }catch(java.nio.charset.CharacterCodingException e){
            throw new IOException("个人数据包含不完整的 Unicode 字符",e);
        }
    }
    private void save(JSONObject next) throws IOException {
        ensureReadable();
        try(PersonalRecoveryFiles.Lock ignored=PersonalRecoveryFiles.lock(path)){
            ensureReadable();
            saveLocked(next);
        }
    }
    // Edits and merges may leave all collections unchanged. Only a canonical
    // primary can take this shortcut. A legacy backup is a recovery input.
    private boolean cleanSaveTarget() {
        return java.nio.file.Files.notExists(new File(path + ".bak").toPath(),
                    java.nio.file.LinkOption.NOFOLLOW_LINKS)
                && java.nio.file.Files.notExists(pendingMarker.toPath(),
                    java.nio.file.LinkOption.NOFOLLOW_LINKS)
                && !hasStage();
    }

    private void saveLocked(JSONObject next) throws IOException {
        JSONObject checked=parse(bytes(next));byte[] payload=bytes(checked);FileOutputStream out=null;boolean reserved=false,started=false,finishInvoked=false;
        try{
            // Compare the exact persisted bytes under the writer lock. A stale
            // or noncanonical file must still pass through the normal checks.
            if (Arrays.equals(payload, bytes(data)) && cleanSaveTarget()
                    && Arrays.equals(payload, PersonalRecoveryFiles.readForExport(path))
                    && cleanSaveTarget()) return;
            invalidateViews();
            // The durable marker fails closed if the write stops before confirmation.
            if(!pendingMarker.createNewFile())throw new UnconfirmedSaveException();reserved=true;
            try(FileOutputStream marker=new FileOutputStream(pendingMarker)){marker.write(1);marker.getFD().sync();}
            // Inspect the same effective data as AtomicFile without renaming its
            // legacy backup or discarding a staged file during a stale check.
            File backup=new File(path.getPath()+".bak");
            File effective=backup.exists()?backup:path;
            JSONObject disk;
            if(effective.exists()){try(InputStream current=new FileInputStream(effective)){disk=parse(read(current));}}
            else disk=empty();
            if(!Arrays.equals(bytes(disk),bytes(data))){
                if(!pendingMarker.delete())throw new UnconfirmedSaveException();
                reserved=false;
                data=disk;
                revision++;
                throw new StaleDataException();
            }
            if(hasStage())throw new UnconfirmedSaveException();
            started=true;out=file.startWrite();out.write(payload);out.getFD().sync();finishInvoked=true;file.finishWrite(out);out=null;
            try(InputStream confirmed=file.openRead()){if(!Arrays.equals(payload,read(confirmed)))throw new IOException("个人词库保存结果未确认");}
            if(!pendingMarker.delete())throw new UnconfirmedSaveException();reserved=false;data=checked;revision++;
        }catch(IOException|RuntimeException e){if(out!=null&&!finishInvoked)file.failWrite(out);if(reserved||started||e instanceof UnconfirmedSaveException)throw new UnconfirmedSaveException(e);if(e instanceof IOException)throw (IOException)e;throw e;}
    }
    synchronized void putWordAtRevision(long expectedRevision,String pinyin,String word)throws IOException {
        ensureReadable();
        if(revision!=expectedRevision)throw new StaleDataException();
        putWord(-1,pinyin,word);
    }

    // A row can disappear and return byte-for-byte, even at the same index.
    // Bind editor actions to the listing, without retaining its other rows.
    final class EntrySource {
        final String type;
        private final Object generation;
        private final boolean shared = instance == PersonalStore.this;

        private EntrySource(String type, Object generation) {
            this.type = type;
            this.generation = generation;
        }

        boolean current(PersonalStore owner) {
            return owner == PersonalStore.this && (!shared || instance == owner)
                && generation == entryGeneration;
        }
    }

    static final class EntryRows {
        final JSONArray items;
        final EntrySource source;

        private EntryRows(JSONArray items, EntrySource source) {
            this.items = items;
            this.source = source;
        }
    }

    synchronized EntryRows editorRows(String type) throws IOException, JSONException {
        if (!"words".equals(type) && !"phrases".equals(type)) throw new StaleDataException();
        JSONArray items = snapshot().getJSONArray(type);
        if (entryGeneration == null) entryGeneration = new Object();
        return new EntryRows(items, new EntrySource(type, entryGeneration));
    }

    synchronized void saveEntry(EntrySource source, int index, JSONObject expected,
                                String key, String value) throws IOException {
        if (source == null || !source.current(this)) throw new StaleDataException();
        if ("words".equals(source.type)) putWord(index, expected, key, value);
        else putPhrase(index, expected, value, key);
    }

    synchronized void deleteEntry(EntrySource source, int index, JSONObject expected) throws IOException {
        if (source == null || !source.current(this)) throw new StaleDataException();
        remove(source.type, index, expected);
    }

    // Keep the reviewed row check and the write under the same store lock.
    private void checkEditorRow(String type, int index, JSONObject expected) throws IOException {
        ensureReadable();
        if (index == -1 && expected == null) return;
        JSONArray rows = data.optJSONArray(type);
        JSONObject current = rows == null ? null : rows.optJSONObject(index);
        if (expected == null || current == null || !current.toString().equals(expected.toString())) {
            throw new StaleDataException();
        }
    }

    synchronized void putWord(int index, JSONObject expected, String pinyin, String word) throws IOException {
        checkEditorRow("words", index, expected);
        putWord(index, pinyin, word);
    }

    synchronized void putPhrase(int index, JSONObject expected, String value, String shortcut) throws IOException {
        checkEditorRow("phrases", index, expected);
        putPhrase(index, value, shortcut);
    }

    synchronized void remove(String type, int index, JSONObject expected) throws IOException {
        checkEditorRow(type, index, expected);
        remove(type, index);
    }

    synchronized void putWord(int index,String pinyin,String word)throws IOException {
        try{JSONObject next=snapshot();JSONArray list=next.getJSONArray("words");JSONObject w=new JSONObject().put("pinyin",key(pinyin)).put("text",wordText(word));
            if(index>=0){if(index>=list.length())throw new IOException("条目已改变，请重新打开");list.put(index,w);}else list.put(w);save(next);
        }catch(JSONException e){throw new IOException("无法保存词条",e);}
    }
    synchronized void putPhrase(int index,String value,String shortcut)throws IOException {
        try{JSONObject next=snapshot();JSONArray list=next.getJSONArray("phrases");JSONObject p=new JSONObject().put("text",text(value,4000,true)).put("shortcut",shortcut.trim());
            if(index>=0){if(index>=list.length())throw new IOException("条目已改变，请重新打开");list.put(index,p);}else list.put(p);save(next);
        }catch(JSONException e){throw new IOException("无法保存常用语",e);}
    }
    synchronized void remove(String type,int index)throws IOException {
        try{JSONObject next=snapshot();JSONArray list=next.getJSONArray(type);if(index<0||index>=list.length())throw new IOException("条目已改变，请重新打开");list.remove(index);save(next);}catch(JSONException e){throw new IOException("无法删除条目",e);}
    }
    static final class FavoriteSnapshot {
        final long revision;
        final Set<String> glyphs;
        FavoriteSnapshot(long revision,Set<String> glyphs){
            this.revision=revision;
            this.glyphs=Collections.unmodifiableSet(glyphs);
        }
    }
    synchronized FavoriteSnapshot favoriteSnapshot()throws IOException {
        ensureReadable();
        return new FavoriteSnapshot(revision,readFavorites(data.optJSONArray("favorites")));
    }
    synchronized void setFavorite(String glyph,boolean pin,long expected)throws IOException {
        ensureReadable();
        if(revision!=expected)throw new StaleDataException();
        if(EmojiCatalog.find(glyph)==null)throw new IOException("只可收藏内置表情或颜文字");
        try{
            JSONObject next=snapshot();
            LinkedHashSet<String> favorites=readFavorites(next.optJSONArray("favorites"));
            boolean changed=pin?favorites.add(glyph):favorites.remove(glyph);
            if(changed){writeFavorites(next,favorites);save(next);}
        }catch(JSONException invalid){throw new IOException("收藏未保存",invalid);}
    }
    synchronized JSONObject previewMerge(JSONObject incoming)throws IOException {
        try{JSONObject current=snapshot(),checked=parse(bytes(incoming)),merged=empty();
            for(String type:new String[]{"words","phrases"}){Set<String> seen=new HashSet<>();JSONArray target=merged.getJSONArray(type);
                for(JSONObject source:new JSONObject[]{current,checked}){JSONArray entries=source.getJSONArray(type);for(int i=0;i<entries.length();i++){JSONObject item=entries.getJSONObject(i);String identity=item.getString(type.equals("words")?"pinyin":"shortcut")+"\u0000"+item.getString("text");if(seen.add(identity))target.put(item);}}
                if(target.length()>(type.equals("words")?MAX_WORDS:MAX_PHRASES))throw new IOException("合并后条目超过词库 2000 / 常用语 1000 限制");
            }
            LinkedHashSet<String> favorites=readFavorites(current.optJSONArray("favorites"));
            favorites.addAll(readFavorites(checked.optJSONArray("favorites")));
            writeFavorites(merged,favorites);
            return parse(bytes(merged));
        }catch(JSONException e){throw new IOException("无法合并文件",e);}
    }
    synchronized void merge(JSONObject incoming) throws IOException {
        save(previewMerge(incoming));
    }
    static final class ImportPreview {
        private final PersonalStore owner;
        private final long revision;
        private final byte[] payload;
        private boolean confirmed;
        final int wordCount,phraseCount,favoriteCount,addedWords,addedPhrases,addedFavorites;

        private ImportPreview(PersonalStore owner,long revision,JSONObject merged)throws JSONException,IOException {
            this.owner=owner;
            this.revision=revision;
            payload=bytes(merged);
            wordCount=merged.getJSONArray("words").length();
            phraseCount=merged.getJSONArray("phrases").length();
            favoriteCount=PersonalStore.favoriteCount(merged);
            addedWords=wordCount-owner.data.getJSONArray("words").length();
            addedPhrases=phraseCount-owner.data.getJSONArray("phrases").length();
            addedFavorites=favoriteCount-PersonalStore.favoriteCount(owner.data);
        }
    }
    synchronized ImportPreview prepareImport(JSONObject incoming)throws IOException {
        try{return new ImportPreview(this,revision,previewMerge(incoming));}
        catch(JSONException invalid){throw new IOException("导入预览未完成",invalid);}
    }
    synchronized void confirmImport(ImportPreview preview) throws IOException {
        if (preview == null || preview.owner != this || preview.confirmed || preview.revision != revision)
            throw new StaleDataException();
        save(parse(preview.payload));
        // A successful no-op consumes its own preview without invalidating
        // unrelated exports or other views of the unchanged data.
        preview.confirmed = true;
    }
    static final class ExactPreview {
        private final PersonalStore owner;
        private final long revision;
        private final byte[] selected;
        private final PersonalRecoveryFiles.Plan plan;
        final int words, phrases, favorites;
        final int removedWords, removedPhrases, removedFavorites;

        private static int removed(JSONObject old, JSONObject next, String key) {
            Set<String> keep = new HashSet<>();
            JSONArray before = old.optJSONArray(key), after = next.optJSONArray(key);
            if (after != null) for (int i = 0; i < after.length(); i++) keep.add(after.opt(i).toString());
            int removed = 0;
            if (before != null) for (int i = 0; i < before.length(); i++)
                if (!keep.contains(before.opt(i).toString())) removed++;
            return removed;
        }

        private ExactPreview(PersonalStore owner, long revision, byte[] selected,
                             JSONObject current) throws IOException {
            this.owner = owner;
            this.revision = revision;
            this.selected = selected;
            plan = PersonalRecoveryFiles.prepareExact(owner.path, bytes(current), selected);
            // A compact backup may omit empty shortcuts. Compare logical rows.
            JSONObject next = plan.canonicalData();
            words = plan.words;
            phrases = plan.phrases;
            favorites = plan.favorites;
            removedWords = removed(current, next, "words");
            removedPhrases = removed(current, next, "phrases");
            removedFavorites = removed(current, next, "favorites");
        }
    }

    ExactPreview prepareExact(byte[] external) throws IOException {
        if (external == null || external.length > MAX_BYTES) throw new IOException("备份为空或过大");
        byte[] source = external.clone();
        long expected;
        JSONObject current;
        synchronized (this) {
            current = snapshot();
            expected = revision;
        }
        return new ExactPreview(this, expected, source, current);
    }

    File confirmExact(ExactPreview preview, byte[] selectedAgain) throws IOException {
        if (preview == null || preview.owner != this || !Arrays.equals(preview.selected, selectedAgain))
            throw new StaleDataException();
        return restore(preview.plan, preview.revision);
    }

    synchronized byte[] export()throws IOException {return bytes(snapshot());}
    static final class LegacyWordException extends IOException {
        LegacyWordException() { super("词条包含旧版 Windows 无法导入的字符，请改用完整 V2 备份。"); }
    }

    static final class BackupPlan {
        private final PersonalStore owner;
        private final long revision;
        private final boolean legacy;
        private final byte[] payload;

        private BackupPlan(PersonalStore owner, boolean legacy, byte[] payload) {
            this.owner = owner;
            this.revision = owner.revision;
            this.legacy = legacy;
            this.payload = payload;
        }
    }

    private void verifyBackupSource() throws IOException {
        ensureReadable();
        try (PersonalRecoveryFiles.Lock ignored = PersonalRecoveryFiles.lock(path)) {
            ensureReadable();
            byte[] source = PersonalRecoveryFiles.readForExport(path);
            JSONObject disk = source == null ? empty() : parse(source);
            if (!Arrays.equals(bytes(disk), bytes(data))) throw new StaleDataException();
        }
    }

    synchronized BackupPlan prepareBackup(boolean legacy) throws IOException {
        verifyBackupSource();
        if (legacy) return new BackupPlan(this, true, exportLegacy());
        try {
            // A full backup must distinguish an empty list from an omitted legacy collection.
            JSONObject full = snapshot();
            full.put("version", 2);
            if (!full.has("favorites")) full.put("favorites", new JSONArray());
            byte[] payload = bytes(full);
            parse(payload);
            return new BackupPlan(this, false, payload);
        } catch (JSONException invalid) {
            throw new IOException("无法生成完整 V2 备份", invalid);
        }
    }

    synchronized byte[] confirmBackup(BackupPlan plan, boolean legacy) throws IOException {
        if (plan == null || plan.owner != this || plan.revision != revision || plan.legacy != legacy)
            throw new StaleDataException();
        verifyBackupSource();
        return plan.payload.clone();
    }

    private static void checkLegacyWords(JSONArray words) throws JSONException, IOException {
        for (int i = 0; i < words.length(); i++) {
            String value = words.getJSONObject(i).getString("text");
            for (int offset = 0; offset < value.length();) {
                int point = value.codePointAt(offset);
                // The legacy Windows word normalizer rejects all 66 Unicode noncharacters.
                if ((point >= 0xFDD0 && point <= 0xFDEF) || (point & 0xFFFF) >= 0xFFFE)
                    throw new LegacyWordException();
                offset += Character.charCount(point);
            }
        }
    }

    synchronized byte[] exportLegacy()throws IOException {
        try{
            JSONObject copy=snapshot();
            checkLegacyWords(copy.getJSONArray("words"));
            writeFavorites(copy,Collections.emptySet());
            return bytes(copy);
        }catch(JSONException invalid){throw new IOException("无法导出旧版词库",invalid);}
    }
    enum PinyinOrigin { WORD, SHORTCUT }

    // A manual word wins a text collision. The IME keeps this snapshot with
    // the displayed page so a shortcut is never classified by its label.
    synchronized Map<String, PinyinOrigin> pinyinSources(String input) throws IOException {
        ensureReadable();
        final String normalized;
        try {
            normalized = key(input);
        } catch (IOException invalid) {
            return Collections.emptyMap();
        }
        Map<String, PinyinOrigin> matches = new LinkedHashMap<>();
        try {
            JSONArray words = data.getJSONArray("words");
            for (int i = 0; i < words.length(); i++) {
                JSONObject row = words.getJSONObject(i);
                if (normalized.equals(row.getString("pinyin"))) {
                    matches.put(row.getString("text"), PinyinOrigin.WORD);
                }
            }
            JSONArray phrases = data.getJSONArray("phrases");
            for (int i = 0; i < phrases.length(); i++) {
                JSONObject row = phrases.getJSONObject(i);
                if (normalized.equals(row.optString("shortcut", "").toLowerCase(Locale.ROOT))) {
                    matches.putIfAbsent(row.getString("text"), PinyinOrigin.SHORTCUT);
                }
            }
        } catch (JSONException invalid) {
            throw new IOException("无法读取个人词库", invalid);
        }
        return Collections.unmodifiableMap(matches);
    }

    synchronized String[] words(String input) throws IOException {
        return pinyinSources(input).keySet().toArray(new String[0]);
    }
}
