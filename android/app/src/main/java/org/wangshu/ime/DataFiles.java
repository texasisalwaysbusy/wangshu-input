package org.wangshu.ime;

import android.content.Context;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

final class DataFiles {
    static volatile boolean ready=false;
    static volatile long entries=0;
    static volatile String failure="";
    static volatile long loadMilliseconds=0;

    static synchronized long initialize(Context context) throws Exception {
        long started=android.os.SystemClock.elapsedRealtime();
        failure="";
        try {
            File folder=new File(context.getFilesDir(),"ime-data");
            if (!folder.mkdirs() && !folder.isDirectory()) throw new IOException("词典目录不可用");
            String desired=read(context.getAssets().open("version.json"));
            File marker=new File(folder,"version.json");
            boolean sameVersion=marker.isFile() && marker.length()==desired.getBytes(StandardCharsets.UTF_8).length
                    && desired.equals(read(new FileInputStream(marker)));
            if (ready && sameVersion) return entries;

            JSONObject manifest=new JSONObject(desired);
            ensureAsset(context,folder,"pinyin.tsv",manifest.getString("pinyin_sha256"));
            ensureAsset(context,folder,"symbols.tsv",manifest.getString("symbols_sha256"));
            long loaded=NativeBridge.load(folder.getPath());
            if (loaded<=0) throw new IOException("内置词典解析失败");
            if (!sameVersion) {
                byte[] contents=desired.getBytes(StandardCharsets.UTF_8);
                replace(marker,new ByteArrayInputStream(contents),null);
            }
            entries=loaded;
            loadMilliseconds=android.os.SystemClock.elapsedRealtime()-started;
            ready=true;
            android.util.Log.i("WangshuImeData","Loaded "+entries+" built-in entries in "+loadMilliseconds+" ms");
            return entries;
        } catch(Exception|LinkageError error) {
            entries=0;
            ready=false;
            failure=error.getClass().getSimpleName();
            android.util.Log.e("WangshuImeData","Built-in data initialization failed: "+failure);
            throw error;
        }
    }

    private static void ensureAsset(Context context,File folder,String name,String expected) throws IOException {
        File target=new File(folder,name);
        if (target.isFile() && expected.equals(digest(target))) return;
        replace(target,context.getAssets().open(name),expected);
    }

    private static String digest(File file) throws IOException {
        MessageDigest digest;
        try { digest=MessageDigest.getInstance("SHA-256"); }
        catch(NoSuchAlgorithmException e) { throw new IOException(e); }
        try(InputStream in=new FileInputStream(file)) {
            byte[] buffer=new byte[65536];
            int count;
            while ((count=in.read(buffer))!=-1) digest.update(buffer,0,count);
        }
        char[] digits="0123456789abcdef".toCharArray();
        StringBuilder hex=new StringBuilder(64);
        for(byte b:digest.digest()) hex.append(digits[(b&255)>>>4]).append(digits[b&15]);
        return hex.toString();
    }

    private static void replace(File target,InputStream source,String expected) throws IOException {
        try(InputStream in=source) {
            File temp=File.createTempFile(target.getName(),".part",target.getParentFile());
            try {
                try(FileOutputStream out=new FileOutputStream(temp)) {
                    byte[] buffer=new byte[65536];
                    int count;
                    while ((count=in.read(buffer))!=-1) out.write(buffer,0,count);
                    out.getFD().sync();
                }
                if (expected!=null && !expected.equals(digest(temp))) throw new IOException("内置词典校验失败");
                Files.move(temp.toPath(),target.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
            } finally {
                Files.deleteIfExists(temp.toPath());
            }
        }
    }

    static String read(InputStream input)throws IOException{try(InputStream in=input;ByteArrayOutputStream out=new ByteArrayOutputStream()){byte[] b=new byte[8192];int n;while((n=in.read(b))!=-1)out.write(b,0,n);return out.toString("UTF-8");}}
}
