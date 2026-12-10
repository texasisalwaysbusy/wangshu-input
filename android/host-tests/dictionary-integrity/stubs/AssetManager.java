package android.content.res;
import java.io.*;import java.util.zip.*;
public final class AssetManager {
 private final ZipFile zip;public String damaged="";public int opens=0;
 public AssetManager(String apk)throws IOException {zip=new ZipFile(apk);}
 public InputStream open(String name)throws IOException{
  if(!name.equals("version.json"))opens++;
  if(name.equals(damaged))return new ByteArrayInputStream("broken".getBytes("UTF-8"));
  return zip.getInputStream(zip.getEntry("assets/"+name));
 }
}
