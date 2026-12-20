from pathlib import Path
import os,subprocess,sys
root=Path(sys.argv[1]);tmp=Path(sys.argv[2]);src=root/'android/app/src/main/java/org/wangshu/ime/WangshuIme.java'
service = src.read_text(encoding="utf-8")


def method(signature):
    start = "    " + signature
    assert service.count(start) == 1, signature
    offset = service.index(start)
    opening = service.index("{", offset)
    depth = 1
    for index in range(opening + 1, len(service)):
        if service[index] == "{":
            depth += 1
        elif service[index] == "}":
            depth -= 1
            if not depth:
                return service[offset:index + 1]
    raise AssertionError(signature)


capture = method("private void captureClipboard(boolean userRequested)")
current = method("private boolean clipboardCaptureCurrent(")
code='''package org.wangshu.ime;
class ClipboardStore {
 static boolean blocked=true;static int adds;static Runnable onAdd;
 static class UnconfirmedSaveException extends Exception {UnconfirmedSaveException(){super("SYNTHETIC PAUSED");}}
 static ClipboardStore get(CaptureChecks c)throws UnconfirmedSaveException{if(blocked)throw new UnconfirmedSaveException();return new ClipboardStore();}
 static String allowedText(String clip,boolean enabled,boolean privateEditor){return clip;}
 boolean add(String s,long t,int d){adds++;if(onAdd!=null)onAdd.run();return true;}
}
public class CaptureChecks {
 static final class AppPreferences {
  static boolean writable(CaptureChecks owner) { return true; }
  interface ClipboardOperation<T> {
   T run(int days) throws java.io.IOException;
  }
  static <T> T withClipboardPolicy(CaptureChecks owner, boolean recording,
                                   ClipboardOperation<T> operation) throws java.io.IOException {
   if (recording && !owner.enabled) throw new java.io.IOException("recording disabled");
   return operation.run(owner.confirmedDays);
  }
 }
 int confirmedDays=7;
 boolean clipboardListening=true,suppressClipboardUntilChange=false,clipboardPausedWarned=false,phrasesOpen=false,privateNow=false,enabled=true;Object clipboardRegistration=new Object(),clipboardListener=new Object();String lastClipboardText;int notices,inputSession=1;Runnable onRead;
 class ClipboardManager {int reads;String getPrimaryClip(){reads++;if(onRead!=null)onRead.run();return "SYNTHETIC";}}ClipboardManager clipboardManager=new ClipboardManager();
 class Prefs {boolean getBoolean(String k,boolean d){return enabled;}int getInt(String k,int d){return 7;}}
 Prefs getSharedPreferences(String s,int m){return new Prefs();}boolean isInputViewShown(){return true;}boolean privateInput(){return privateNow;}void toast(String s){notices++;}void rebuild(){}
 '''+current+'\n'+capture.replace('android.content.ClipData clip','String clip')+'''
 static void check(boolean v,String m){if(!v)throw new AssertionError(m);}
 public static void main(String[] args){CaptureChecks c=new CaptureChecks();c.captureClipboard(false);c.captureClipboard(false);check(c.clipboardManager.reads==0&&ClipboardStore.adds==0,"locked capture must not access clipboard or retry save");check(c.notices==1,"paused notice once");ClipboardStore.blocked=false;c.captureClipboard(false);check(c.clipboardManager.reads==1&&ClipboardStore.adds==1,"normal capture");
  ClipboardStore.adds=0;CaptureChecks s=new CaptureChecks();s.onRead=()->s.inputSession++;s.captureClipboard(false);check(ClipboardStore.adds==0,"session switch during read must not save");
  ClipboardStore.adds=0;CaptureChecks p=new CaptureChecks();p.onRead=()->p.privateNow=true;p.captureClipboard(false);check(ClipboardStore.adds==0,"private field during read must not save");
  ClipboardStore.adds=0;CaptureChecks e=new CaptureChecks();e.onRead=()->e.enabled=false;e.captureClipboard(false);check(ClipboardStore.adds==0,"disabled during read must not save");
  ClipboardStore.adds=0;CaptureChecks a=new CaptureChecks();ClipboardStore.onAdd=()->a.inputSession++;a.captureClipboard(false);check(ClipboardStore.adds==1&&a.lastClipboardText==null,"session change during already-started add does not cache old-session text");
  ClipboardStore.onAdd=null;
  ClipboardStore.adds=0;
  CaptureChecks changed=new CaptureChecks();
  changed.confirmedDays=1;
  changed.captureClipboard(false);
  check(ClipboardStore.adds==0 && changed.lastClipboardText==null,"stale policy must not save or cache");
  changed.confirmedDays=7;
  changed.captureClipboard(true);
  check(ClipboardStore.adds==1 && "SYNTHETIC".equals(changed.lastClipboardText),"fresh request may save");
  System.out.println("PASS 9 extracted capture checks, fake manager and storage; Android NOT RUN");}
}'''
java=tmp/'CaptureChecks.java';java.write_text(code)
jdk=Path(os.environ['JAVA_HOME'])/'bin'
assert jdk.resolve().drive == tmp.resolve().drive == root.resolve().drive == 'E:'
subprocess.run([str(jdk/'java'),'-m','jdk.compiler/com.sun.tools.javac.Main','-proc:none','-d',str(tmp),str(java)],check=True)
subprocess.run([str(jdk/'java'),'-XX:-UsePerfData','-cp',str(tmp),'org.wangshu.ime.CaptureChecks'],check=True)
