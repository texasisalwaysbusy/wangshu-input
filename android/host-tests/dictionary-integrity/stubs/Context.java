package android.content;
import android.content.res.AssetManager;
import java.io.File;
public class Context {
 private final File dir; private final AssetManager assets;
 public Context(File dir,AssetManager assets){this.dir=dir;this.assets=assets;}
 public File getFilesDir(){return dir;}
 public AssetManager getAssets(){return assets;}
}
