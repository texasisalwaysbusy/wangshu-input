"""Synthetic connection races. No microphone, user data, Android device or network access."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

root, out = (Path(value).resolve() for value in sys.argv[1:3])
src = root / "android/app/src/main/java/org/wangshu/ime"
here = Path(__file__).resolve().parent
java = Path(os.environ["JAVA_HOME"]) / "bin/java.exe"
assert java.resolve().drive == out.drive == src.drive == "E:"
out.mkdir()
base = out / "external"
# First run the same extracted production methods on ordinary, unmodified hosts.
subprocess.run([sys.executable, "-I", "-B", "-X", "utf8", here / "run_commit.py", root, base],
               check=True, timeout=180)
fixtures = {
    "annotation/TargetApi": "public @interface TargetApi { int value(); }",
    "content/Context": "public class Context {}",
    "graphics/Rect": "public class Rect {}",
    "os/Build": "public class Build { public static class VERSION { public static int SDK_INT; } }",
    "os/SystemClock": "public class SystemClock { public static long now, fraction; public static long elapsedRealtimeNanos(){return now*1000000L+(++fraction);} public static long elapsedRealtime(){return now;} }",
    "os/Bundle": """
public class Bundle extends java.util.HashMap<String,Object> {
    public Bundle(){}
    public Bundle(Bundle b){ super(b); }
    public void putString(String k,String v){put(k,v);}
    public void putLong(String k,long v){put(k,v);}
    public String getString(String k){return (String)get(k);}
    public long getLong(String k,long def){return (Long)getOrDefault(k,def);}
}
""",
    "text/Annotation": """
public record Annotation(String key,String value) {
    public String getKey(){return key;}
    public String getValue(){return value;}
}
""",
    "text/Spanned": """
public interface Spanned extends CharSequence {
    int SPAN_COMPOSING=256, SPAN_EXCLUSIVE_EXCLUSIVE=33;
    <T> T[] getSpans(int s,int e,Class<T> c);
    int getSpanFlags(Object o);
    default int getSpanStart(Object o){return 0;}
    default int getSpanEnd(Object o){return length();}
}
""",
    "text/SpannableString": """
public class SpannableString implements Spanned {
    String data;
    Annotation marker;
    public SpannableString(String value){data=value;}
    public void setSpan(Annotation item,int s,int e,int flags){
        if(s!=0 || e!=data.length() || flags!=33)throw new AssertionError("bad annotation");
        marker=item;
    }
    public <T> T[] getSpans(int s,int e,Class<T> type){
        return (T[])new Annotation[]{marker};
    }
    public int getSpanFlags(Object o){return 33;}
    public String toString(){return data;}
    public int length(){return data.length();}
    public char charAt(int n){return data.charAt(n);}
    public CharSequence subSequence(int s,int e){return data.substring(s,e);}
}
""",
    "text/Editable": """
public class Editable implements CharSequence {
    public String text="AZ";
    public int composing=-1, deletes, deleteStart, deleteLength, replacement;
    public String mode = "";
    public Runnable onDelete;
    public Editable replace(int s,int e,CharSequence value){
        if (mode.equals("ignore")) return this;
        deleteStart=s;
        deleteLength=e-s;
        replacement=value.length();
        text=text.substring(0,s)+value+text.substring(e);
        onDelete.run();
        return this;
    }
    public Editable delete(int s,int e){
        deletes++;
        if (mode.equals("ignore")) return this;
        deleteStart=s;
        deleteLength=e-s;
        replacement=mode.equals("filter") ? 1 : 0;
        text=text.substring(0,s)+(replacement>0 ? "?" : "")+text.substring(e);
        if (mode.equals("context")) text="B"+text.substring(1);
        onDelete.run();
        return this;
    }
    public int length(){return text.length();}
    public String toString(){return text;}
    public char charAt(int i){return text.charAt(i);}
    public CharSequence subSequence(int s,int e){return text.substring(s,e);}
}
""",
    "view/inputmethod/EditorInfo": "public class EditorInfo { public android.os.Bundle extras; public String packageName=\"org.wangshu.ime\"; }",
    "view/inputmethod/TextAttribute": "public class TextAttribute {}",
    "view/inputmethod/BaseInputConnection": """
public class BaseInputConnection {
    public static int getComposingSpanStart(android.text.Editable e){return e.composing;}
    public static int getComposingSpanEnd(android.text.Editable e){return e.composing;}
}
""",
    "view/inputmethod/InputConnection": """
public interface InputConnection {
    boolean commitText(CharSequence text,int pos);
    default boolean commitText(CharSequence text,int pos,TextAttribute attrs){return commitText(text,pos);}
    default boolean setComposingRegion(int a,int b){return true;}
    default boolean setComposingRegion(int a,int b,TextAttribute attrs){return true;}
    default boolean setComposingText(CharSequence value,int pos){return true;}
    default boolean setComposingText(CharSequence value,int pos,TextAttribute attrs){return true;}
    default void closeConnection(){}
    default boolean performPrivateCommand(String action,android.os.Bundle args){return false;}
}
""",
    "view/inputmethod/InputConnectionWrapper": """
public class InputConnectionWrapper implements InputConnection {
    final InputConnection raw;
    public InputConnectionWrapper(InputConnection target, boolean mutable){raw=target;}
    public boolean commitText(CharSequence text,int pos){return raw.commitText(text,pos);}
    public boolean commitText(CharSequence text,int pos,TextAttribute attrs){return raw.commitText(text,pos,attrs);}
    public void closeConnection(){raw.closeConnection();}
    public boolean performPrivateCommand(String action,android.os.Bundle args){return raw.performPrivateCommand(action,args);}
}
""",
    "view/View": """
public class View {
    public static final int VISIBLE=0, INVISIBLE=4, GONE=8;
    private int visibility = VISIBLE;
    private int windowVisibility = VISIBLE;
    public boolean isShown() { return visibility == VISIBLE; }
    public int getWindowVisibility() { return windowVisibility; }
    protected void onVisibilityChanged(View changed, int visibility) {}
    protected void onWindowVisibilityChanged(int visibility) {}
    public void setVisibility(int next) {
        if (visibility == next) return;
        visibility = next;
        onVisibilityChanged(this, next);
    }
    public void setWindowState(int next) {
        windowVisibility = next;
        onWindowVisibilityChanged(next);
    }
}
""",
    "widget/EditText": """
import android.view.inputmethod.*;
import android.text.Editable;
public class EditText extends android.view.View {
    public void setEnabled(boolean enabled){this.enabled=enabled;}
    final Editable document = new Editable();
    int start=1, end=1;
    public boolean enabled=true, focus=true, window=true, attached=true;
    public int annotated;
    public boolean misreport;
    public EditText(android.content.Context context){
        document.onDelete=()->{
            start=end=document.deleteStart+document.replacement;
            int from=document.mode.equals("altered-range") ? 0 : document.deleteStart;
            onTextChanged(document,from,document.deleteLength,document.replacement);
            onSelectionChanged(start,end);
        };
    }
    public boolean isAttachedToWindow(){return attached;}
    public boolean isEnabled(){return enabled;}
    public boolean hasWindowFocus(){return window;}
    public boolean hasFocus(){return focus;}
    public int getSelectionStart(){return start;}
    public int getSelectionEnd(){return end;}
    public Editable getText(){return document;}
    protected void onTextChanged(CharSequence s,int start,int before,int count){}
    protected void onSelectionChanged(int s,int e){}
    protected void onFocusChanged(boolean b,int direction,android.graphics.Rect rect){}
    protected void onDetachedFromWindow(){}
    public void onWindowFocusChanged(boolean b){}
    public void focus(boolean b){focus=b;onFocusChanged(b,0,null);}
    public void detach(){attached=false;onDetachedFromWindow();}
    public void select(int a,int b){start=a;end=b;onSelectionChanged(a,b);}
    public void setSelection(int at){select(at,at);}
    public void replace(String next,int caret){
        String old=document.text;
        document.text=next;
        onTextChanged(document,0,old.length(),next.length());
        select(caret,caret);
    }
    public InputConnection onCreateInputConnection(EditorInfo info){
        return (text,pos)->{
            if(!(text instanceof String))annotated++;
            int n=start;
            if (document.mode.equals("ignore")) return true;
            if (document.mode.equals("filter")) text="示例";
            document.text=document.text.substring(0,n)+text+document.text.substring(end);
            if (document.mode.equals("context")) document.text="B"+document.text.substring(1);
            boolean wrong = misreport || document.mode.equals("altered-range");
            onTextChanged(document,wrong?0:n,end-n,text.length());
            select(n+text.length(),n+text.length());
            return true;
        };
    }
}
"""
}

stubs = []
for key, body in fixtures.items():
    f = out / "android" / (key + ".java")
    f.parent.mkdir(exist_ok=True,parents=True)
    package = "android." + key.rsplit("/",1)[0].replace("/",".")
    f.write_text("package " + package + ";\n" + body, encoding="utf8")
    stubs.append(f)
for name in ["ExtractedText","ExtractedTextRequest"]:
    stubs.append(base / "android/view/inputmethod" / (name + ".java"))
body = (base / "VoiceCommitChecks.java").read_text(encoding="utf8")
body = body[:body.index("    // Ordinary external editor.")] + body[body.index("    private EditorInfo getCurrentInputEditorInfo()"):]
def edit(before, after):
    global body
    assert body.count(before)==1, before
    body = body.replace(before,after)
edit("class EditorInfo {", "class EditorInfo extends android.view.inputmethod.EditorInfo {")
edit(', packageName = "test"', '')
edit("public Object[] getSpans(int s, int e, Class<?> type) { return new Object[]{this}; }",
     "public <T> T[] getSpans(int s,int e,Class<T> type) { return (T[]) new Object[]{this}; }")
fragment = here / "VoiceEditLinkChecks.java.in"
bridge, cases = fragment.read_text(encoding="utf8").split("/* TESTS */")
edit("private final class InputConnection {",
     "private final class InputConnection implements android.view.inputmethod.InputConnection {" + bridge)
edit("boolean commitText(String text, int cursor) {",
     'boolean commitText(String text, int cursor) { if(view!=null)throw new AssertionError("unexpected plain commit");')
edit("public static void main(String[] args) {", cases + "\n    static void external(String[] args) {")
test = out / "VoiceCommitChecks.java"
test.write_text(body,encoding="utf8")
production = [src / (name + ".java") for name in ("SplitSelection","PreeditSelection","VoiceCommitUndo",
                                                  "VoiceEditText","VoiceEditChannel")]
commands = [
    [java,"-m","jdk.compiler/com.sun.tools.javac.Main","-encoding","UTF-8","-d",out,test,*stubs,*production],
    [java,"-cp",out,"org.wangshu.ime.VoiceCommitChecks"]
]
steps = []
for name, command in zip(["compile","run"],commands,strict=True):
    p = subprocess.run(command,cwd=out,capture_output=True,timeout=90)
    (out / (name+".log")).write_bytes(p.stdout+p.stderr)
    print((p.stdout+p.stderr).decode("utf8"),end="")
    steps.append({"name":name, "exit_code":p.returncode})
    if p.returncode:
        break
files = [Path(__file__),fragment,test,base / "RESULT.json",*production,*stubs]
(out / "RESULT.json").write_text(json.dumps({
    "steps":steps, "sha256":{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in files},
    "scope":"Production commit/undo methods and editor wrapper with simulated Android APIs. No IPC, device or recording.",
}, indent=2), encoding="utf8")
raise SystemExit(steps[-1]["exit_code"])
