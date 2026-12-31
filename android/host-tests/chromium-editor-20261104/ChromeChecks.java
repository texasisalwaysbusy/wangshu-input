package org.wangshu.ime;
import android.view.inputmethod.*;
public final class ChromeChecks {
 static int checks,failures;static void check(boolean value,String label){checks++;if(!value)failures++;System.out.println((value?"PASS ":"FAIL ")+label);}
 static class Connection implements InputConnection {
  int extractions;String text;int start,end,deletes,commits,finishes,compositions,partial=-1,offset;int composingStart=-1,composingEnd=-1;boolean omit,rejectFinish,honorExtractionHints;Runnable extractHook,finishHook,commitHook;boolean rejectCommit,throwCommit;
  Connection(String t,int caret){text=t;start=end=caret;}
  public SurroundingText getSurroundingText(int a,int b,int flags){
   int from=Math.max(0,Math.min(start,end)-a);
   int to=Math.min(text.length(),Math.max(start,end)+b);
   return new SurroundingText(text.substring(from,to),start-from,end-from,from);
  }
  public ExtractedText getExtractedText(ExtractedTextRequest request,int flags){extractions++;if(omit)return null;ExtractedText x=new ExtractedText();x.text=honorExtractionHints?request.capForTest(text):text;x.startOffset=offset;x.partialStartOffset=partial;x.partialEndOffset=text.length();x.selectionStart=start;x.selectionEnd=end;if(extractHook!=null){Runnable r=extractHook;extractHook=null;r.run();}return x;}
  public boolean finishComposingText(){finishes++;composingStart=composingEnd=-1;if(finishHook!=null){Runnable r=finishHook;finishHook=null;r.run();}return !rejectFinish;}
  int pointDeletes;
  public boolean deleteSurroundingTextInCodePoints(int before, int after) {
      pointDeletes++;
      int left = start, right = end;
      if (before < 0 || after < 0) return false;
      while (before-- > 0 && left > 0) {
          int code = text.codePointBefore(left);
          if (code >= 0xD800 && code <= 0xDFFF) return false;
          left -= Character.charCount(code);
      }
      while (after-- > 0 && right < text.length()) {
          int code = text.codePointAt(right);
          if (code >= 0xD800 && code <= 0xDFFF) return false;
          right += Character.charCount(code);
      }
      return deleteSurroundingText(start - left, right - end);
  }
  public boolean deleteSurroundingText(int b,int a){deletes++;text=text.substring(0,start-b)+text.substring(end+a);start=end=start-b;return true;}
  public boolean setSelection(int a,int b){start=a;end=b;return true;}
  // This mock is seen by an IME. A delivered close returns true.
  // Editor-side zero nesting and failed proxy delivery are tested separately.
  public boolean beginBatchEdit(){return true;}public boolean endBatchEdit(){return true;}
  public boolean commitText(CharSequence s,int p){commits++;if(rejectCommit)return false;int a=composingStart<0?Math.min(start,end):composingStart,b=composingEnd<0?Math.max(start,end):composingEnd;text=text.substring(0,a)+s+text.substring(b);int point=p>0 ? a+s.length()+p-1 : a+p;
   start=end=Math.min(text.length(),Math.max(0,point));composingStart=composingEnd=-1;if(commitHook!=null){Runnable r=commitHook;commitHook=null;r.run();}if(throwCommit)throw new IllegalStateException("uncertain");return true;}
  public boolean setComposingText(CharSequence s,int p){compositions++;int a=composingStart<0?Math.min(start,end):composingStart,b=composingEnd<0?Math.max(start,end):composingEnd;text=text.substring(0,a)+s+text.substring(b);composingStart=a;composingEnd=a+s.length();start=end=composingEnd;return true;}
 }
 static void tap(WangshuIme service){long token=service.backspaceGesture.down(0,10,10);service.backspaceGesture.up(token,0,10,10);}
 static void preservesPendingTarget(String label,
                                    java.util.function.BiConsumer<WangshuIme, Connection> change,
                                    java.util.function.Consumer<WangshuIme> confirm) {
  Connection editor=new Connection("AfooBfooC",4);
  editor.start=1;
  WangshuIme service=new WangshuIme(editor);
  service.type("ni");
  change.accept(service,editor);
  confirmPendingTarget(label,service,editor,confirm);
 }
 static void confirmPendingTarget(String label,WangshuIme service,Connection editor,
                                  java.util.function.Consumer<WangshuIme> confirm) {
  String expected=editor.text;
  int start=editor.start,end=editor.end;
  confirm.accept(service);
  System.out.println("OBS "+label+" writes="+editor.commits+" selection="+editor.start+","+editor.end);
  check(editor.commits==0&&editor.text.equals(expected)&&editor.start==start&&editor.end==end
        &&service.buffer.toString().equals("ni"),label);
 }
 static long repeat(WangshuIme ime) {
  long token=ime.backspaceGesture.down(0,10,100);
  ime.keyHandler.tick();
  if(token<0 || ime.backspaceGesture.phase()!=BackspaceGesture.Phase.REPEATING)
   throw new AssertionError("repeat did not start");
  return token;
 }
 static void delayedTypingChecks() {
  for (String press : new String[]{"tap","hold","again"}) {
   for (String phase : new String[]{"ready","read","finish","last","ordinary"}) {
    for (boolean realEntry : new boolean[]{false,true}) {
     PanelEditor e = new PanelEditor();
     WangshuIme ime = new WangshuIme(e);
     BackspaceGesture g = ime.backspaceGesture;
     long token = g.down(0,10,100);
     if (press.equals("again")) ime.keyHandler.tick();
     String before = e.text;
     int caret = e.start, deletes = e.deletes, writes = e.commits;
     boolean[] fired = {false};
     Runnable arrive = () -> {
      fired[0] = true;
      if (realEntry) ime.type("ni");
      else ime.buffer.append("ni");
     };
     switch (phase) {
      case "ready" -> arrive.run();
      case "read" -> e.extractHook = arrive;
      case "finish" -> e.finishHook = arrive;
      case "last" -> e.finishHook = () -> e.extractHook = arrive;
     }
     if (!press.equals("tap")) ime.keyHandler.tick();
     g.up(token,0,10,100);
     ime.keyHandler.tick();
     String label = press + "/" + phase + "/" + realEntry;
     boolean normal = phase.equals("ordinary");
     boolean ok = normal
         ? e.text.equals(press.equals("again") ? "abcdZ" : "abcdeZ") && e.deletes == deletes + 1 && ime.buffer.length()==0
         : fired[0] && e.text.equals(before) && e.deletes == deletes && e.start == caret && e.end == caret
           && "ni".contentEquals(ime.buffer);
     if (!ok) System.out.println("OBS later typing " + label + " fired=" + fired[0] + " text=" + e.text
         + " deletes=" + (e.deletes-deletes) + " pending=" + ime.buffer);
     check(ok && e.commits == writes && g.phase()==BackspaceGesture.Phase.IDLE,
           "later typing " + label);
     if (!normal) {
      long next = g.down(0,10,100);
      g.up(next,0,10,100);
      check(e.text.equals(before) && "n".contentEquals(ime.buffer), "next pending tap " + label);
     }
    }
   }
  }
  for (String mode : new String[]{"same","replace","empty","append"}) {
   WangshuIme ime = new WangshuIme(new PanelEditor());
   ime.type("hao");
   BackspaceGesture g = ime.backspaceGesture;
   long token = repeat(ime);
   if (mode.equals("replace")) ime.buffer.replace(0,2,"wo");
   if (mode.equals("empty")) ime.buffer.setLength(0);
   if (mode.equals("append")) ime.type("n");
   String expected = mode.equals("same") ? "h" : ime.buffer.toString();
   ime.keyHandler.tick();
   g.up(token,0,10,100);
   check(expected.contentEquals(ime.buffer) && ((PanelEditor)ime.connection).text.equals("abcdefZ"),
         "repeat pending source " + mode);
  }
 }
 static void compositionBoundaryChecks() {
  for (boolean hold : new boolean[]{false,true}) {
   for (String state : new String[]{"same","new","new-repeat"}) {
    PanelEditor e = new PanelEditor();
    WangshuIme ime = new WangshuIme(e);
    boolean again = state.equals("new-repeat");
    ime.type(again ? "hao" : "ha");
    Object first = ime.preeditField;
    BackspaceGesture g = ime.backspaceGesture;
    long token = g.down(0,10,100);
    if (again) ime.keyHandler.tick();
    if (!state.equals("same")) {
     ime.buffer.setLength(0);
     ime.preeditOwner = null;
     ime.preeditField = null;
     ime.preeditSnapshot = null;
     ime.type("ha");
     if (ime.preeditField == first || !"ha".contentEquals(ime.buffer)) throw new AssertionError("new composition");
    }
    if (hold || again) ime.keyHandler.tick();
    g.up(token,0,10,100);
    String expected = state.equals("same") ? "h" : "ha";
    check(expected.contentEquals(ime.buffer) && e.text.equals("abcdefZ") && e.deletes+e.commits==0,
          "matching syllable " + state + "/" + hold);
   }
  }
  for (String origin : new String[]{"caret","selection","reverse"}) {
   for (String change : new String[]{"same","move","select","swap","prefix","suffix","missing","gone","back"}) {
    PanelEditor e = new PanelEditor();
    if (origin.equals("selection")) e.start = 4;
    if (origin.equals("reverse")) e.end = 4;
    WangshuIme ime = new WangshuIme(e);
    ime.type("h");
    if (change.equals("missing")) ime.preeditSnapshot = null;
    BackspaceGesture g = ime.backspaceGesture;
    long token = repeat(ime);
    int a=e.start, b=e.end;
    if (change.equals("move")) e.start=e.end=7;
    if (change.equals("select")) { e.start=0; e.end=6; }
    if (change.equals("swap")) { e.start=b; e.end=a; }
    if (change.equals("prefix")) e.text="AbcdefZ";
    if (change.equals("suffix")) e.text="abcdefz";
    if (change.equals("gone")) ime.onWindowHidden();
    if (change.equals("back")) {
     ime.onUpdateSelection(a,b,7,7,-1,-1);
     ime.onUpdateSelection(7,7,a,b,-1,-1);
    }
    String before = e.text;
    int start=e.start, end=e.end;
    ime.keyHandler.tick();
    g.up(token,0,10,100);
    boolean caret = origin.equals("caret");
    boolean normal = change.equals("same") || (caret && change.equals("swap"));
    boolean ok = normal ? e.text.equals(caret ? "abcdeZ" : "abcdZ") && e.deletes+e.commits==1
        : e.text.equals(before) && e.deletes+e.commits==0 && e.start==start && e.end==end;
    if (!ok) System.out.println("OBS pending into body " + origin + "/" + change + " before=" + before
        + " actual=" + e.text + " start=" + start + " end=" + end + " caret=" + e.start);
    check(ok && ime.buffer.length()==0, "pending into body " + origin + "/" + change);
   }
  }
 }
 static void backspaceCaptureChecks() {
  for (boolean hold : new boolean[]{false,true}) {
   for (String event : new String[]{"same","switch","hidden","privateMove","pendingMove"}) {
    PanelEditor first = new PanelEditor(), other = new PanelEditor();
    WangshuIme ime = new WangshuIme(first);
    BackspaceGesture g = ime.backspaceGesture;
    if (event.equals("pendingMove")) ime.buffer.append("ni");
    if (event.equals("privateMove")) ime.password = true;
    ime.editorActions.captureTarget();
    if (event.equals("switch")) ime.connectionHook = () -> ime.connection = other;
    if (event.equals("hidden")) ime.connectionHook = () -> ime.onWindowHidden();
    int reads = first.extractions;
    long token = g.down(0,10,100);
    boolean noRead = event.equals("same") || first.extractions == reads;
    if (event.endsWith("Move")) {
     first.start = first.end = 7;
     ime.onUpdateSelection(6,6,7,7,-1,-1);
    }
    int pending = ime.buffer.length();
    if (hold) ime.keyHandler.tick();
    g.up(token,0,10,100);
    String label = "capture backspace " + event + "/" + hold;
    check(noRead && other.extractions==0 && other.deletes+other.commits==0 && other.text.equals("abcdefZ"),
          label + " no read of new field");
    check(first.text.equals(event.equals("same")?"abcdeZ":"abcdefZ") && pending==ime.buffer.length()
          && g.phase()==BackspaceGesture.Phase.IDLE, label + " target");
   }
  }
 }
 static void interruptedBackspaceChecks() {
  for (boolean again : new boolean[]{false,true}) {
   for (String signal : new String[]{"cancel","slide","hide","ordinary"}) {
    for (String stage : new String[]{"first","finish","verify"}) {
     PanelEditor e = new PanelEditor();
     WangshuIme ime = new WangshuIme(e);
     BackspaceGesture g = ime.backspaceGesture;
     long token = g.down(0,10,100);
     if (again) ime.keyHandler.tick();
     String original = e.text;
     int deletes = e.deletes;
     Runnable interrupt = () -> {
      if (signal.equals("cancel")) g.cancel(token);
      if (signal.equals("slide")) g.move(token,0,10,0);
      if (signal.equals("hide")) ime.onWindowHidden();
     };
     if (stage.equals("first")) e.extractHook = interrupt;
     if (stage.equals("finish")) e.finishHook = interrupt;
     if (stage.equals("verify")) e.finishHook = () -> e.extractHook = interrupt;
     ime.keyHandler.tick();
     g.up(token,0,10,100);
     ime.keyHandler.tick();
     boolean safe = signal.equals("ordinary")
        ? e.deletes==deletes+1 && e.text.equals(again ? "abcdZ" : "abcdeZ")
        : e.text.equals(original) && e.deletes==deletes;
     check(safe && e.commits==0 && !ime.beforeCaret.hasUndo(),
           "interrupt backspace " + signal + "/" + stage + "/" + again);
    }
   }
  }
 }
 static void firstFieldChecks() {
  for (String mode : new String[] {"private", "other", "private-same", "flag-only", "view", "pending"}) {
   for (int i = 1; i <= 12; i++) {
    final int trigger = i;
    boolean[] sensitiveNow = {false};
    int[] privateReads = {0};
    class GuardEditor extends Connection {
     GuardEditor() { super("abcdefZ",6); }
     public ExtractedText getExtractedText(ExtractedTextRequest request,int flags) {
      if (sensitiveNow[0]) privateReads[0]++;
      return super.getExtractedText(request,flags);
     }
    }
    GuardEditor first = new GuardEditor(), other = new GuardEditor();
    WangshuIme ime = new WangshuIme(first);
    int reads = first.extractions;
    int[] lookups = {0};
    ime.nextInfo = new java.util.function.Supplier<EditorInfo>() {
     public EditorInfo get() {
      if (++lookups[0] == trigger) {
       if (mode.equals("view")) {
        sensitiveNow[0] = true;
        EditorInfo hint = new EditorInfo();
        hint.inputType = 129;
        ime.onStartInputView(hint,true);
        return ime.testInfo;
       }
       if (mode.equals("pending")) {
        sensitiveNow[0] = true;
        ime.buffer.append("ni");
        return ime.testInfo;
       }
       if (!mode.equals("other")) {
        sensitiveNow[0] = true;
        ime.password = true;
        if (!mode.equals("flag-only")) ime.testInfo.inputType = 129;
       }
       if (mode.equals("private") || mode.equals("other")) ime.connection = other;
       if (!mode.equals("flag-only")) ime.testInfo.fieldId++;
      } else ime.nextInfo = this;
      return ime.testInfo;
     }
    };
    long token = ime.backspaceGesture.down(0,10,100);
    int extra = first.extractions - reads;
    boolean afterSwitch = privateReads[0] > 0;
    System.out.println("OBS first field " + mode + "/" + trigger + " calls=" + lookups[0]
        + " reads=" + extra + " other=" + other.extractions + " armed=" + (token >= 0));
    ime.backspaceGesture.cancel(token);
    // If the switch preceded captureTarget the new public target can be legitimate.
    boolean sensitive = !mode.equals("other");
    if (sensitive)
     check(!afterSwitch, "no document read on change " + mode + "/" + trigger);
   }
  }
 }
 // Opaque fields return no content receipt. Model an editor handling one
 // key itself, keeping editor actions separate from IME mutation counters.
 static boolean requireOpaqueDelete;
 static WangshuIme deletionHost(PanelEditor target) {
  if (!(target instanceof OpaqueField)) return new WangshuIme(target);
  // The test service reads an initial public fixture to seed EditorInfo.
  // Open the restricted field through the actual lifecycle after that step.
  WangshuIme ime = new WangshuIme(new PanelEditor());
  ime.connection = target;
  ime.testInfo.inputType = 129;
  ime.testInfo.initialSelStart = target.start;
  ime.testInfo.initialSelEnd = target.end;
  PositionFallbackChecks.open(ime);
  if (!ime.password) throw new AssertionError("expected restricted editor");
  return ime;
 }
 static final class OpaqueField extends PanelEditor {
  int downs, ups;
  @Override public boolean sendKeyEvent(android.view.KeyEvent event) {
   if (event.getKeyCode()!=android.view.KeyEvent.KEYCODE_DEL) return false;
   if (event.action==android.view.KeyEvent.ACTION_DOWN) {
    downs++;
    if (start<=0 || end!=start) return false;
    text=text.substring(0,start-1)+text.substring(end);
    start=end=start-1;
   } else if (event.action==android.view.KeyEvent.ACTION_UP) ups++;
   else return false;
   return true;
  }
  boolean handled(int expected) {
   return downs==expected && ups==expected && commits==0 && deletes==0
       && pointDeletes==0 && compositions==0 && finishes==0 && positions==0 && extractions==0
       && text.equals(expected==1 ? "abcdeZ" : "abcdefZ");
  }
 }
 static void initialBackspaceChecks() {
  for (boolean hold : new boolean[]{false,true}) {
   for (boolean notify : new boolean[]{false,true}) {
    for (String mode : new String[]{"still","right","left","select","reverse","swap",
            "prefix","suffix","sameRange","sameReverse","pending","drained","newPending",
            "newPinyin","missing","private","combined","emoji"}) {
     PanelEditor e = requireOpaqueDelete && mode.equals("private") ? new OpaqueField() : new PanelEditor();
     WangshuIme ime = deletionHost(e);
     BackspaceGesture g = ime.backspaceGesture;
     if (mode.equals("private")) ime.password = true;
     if (mode.equals("sameRange") || mode.equals("swap")) e.start = 4;
     if (mode.equals("sameReverse")) e.end = 4;
     if (mode.equals("combined")) { e.text = "ab" + "e\u0301" + "Z"; e.start = e.end = 4; }
     if (mode.equals("emoji")) { e.text = "ab👩‍💻Z"; e.start = e.end = e.text.length()-1; }
     if (mode.equals("pending") || mode.equals("drained") || mode.equals("newPinyin"))
      ime.buffer.append("ni");
     if (mode.equals("missing")) e.omit = true;
     int oldStart = e.start, oldEnd = e.end, reads = e.extractions;
     long token = g.down(0,10,100);
     if (mode.equals("private") || ime.buffer.length()!=0) {
      check(e.extractions == reads, "no press read " + mode + "/" + hold + "/" + notify);
     }
     e.omit = false;
     switch(mode) {
      case "right": e.start = e.end = 7; break;
      case "left": e.start = e.end = 5; break;
      case "select": e.start = 0; break;
      case "reverse": e.end = 1; break;
      case "swap": e.start = 6; e.end = 4; break;
      case "prefix": e.text = "AbcdefZ"; break;
      case "suffix": e.text = "abcdefz"; break;
      case "drained": ime.buffer.setLength(0); break;
      case "newPending": ime.buffer.append("wo"); break;
      case "newPinyin": ime.buffer.replace(0,2,"ma"); break;
      default: break;
     }
     if (notify) ime.onUpdateSelection(oldStart,oldEnd,e.start,e.end,-1,-1);
     String before = e.text, pending = ime.buffer.toString();
     int start = e.start, end = e.end;
     if (hold) ime.keyHandler.tick();
     g.up(token,0,10,100);
     String label = "initial backspace " + mode + "/" + hold + "/" + notify;
     boolean safe;
     switch(mode) {
      case "still": case "private":
       safe = e instanceof OpaqueField ? ((OpaqueField)e).handled(notify ? 0 : 1)
               : e.text.equals("abcdeZ") && e.deletes==1 && e.commits==0;
       break;
      case "sameRange": case "sameReverse":
       safe = e.text.equals("abcdZ") && e.commits==1 && e.deletes==0; break;
      case "pending":
       safe = ime.buffer.toString().equals("n") && e.text.equals(before) && e.deletes+e.commits==0; break;
      case "combined": case "emoji":
       safe = e.text.equals("abZ") && e.deletes==1 && e.commits==0; break;
      default:
       safe = e.text.equals(before) && pending.contentEquals(ime.buffer) && e.start==start
          && e.end==end && e.deletes+e.commits+e.finishes==0;
     }
     if (!safe) System.out.println("OBS "+label+" before="+before+" actual="+e.text+
         " pos="+e.start+","+e.end+" pending="+ime.buffer+" deletes="+e.deletes+" commits="+e.commits);
     check(safe && g.phase()==BackspaceGesture.Phase.IDLE && !ime.beforeCaret.hasUndo(),label);
    }
   }
  }
 }
 static void repeatOwnershipChecks() {
  for (String mode : new String[] {"preview", "resume", "cancel", "private", "pending", "end"}) {
   PanelEditor e = requireOpaqueDelete && mode.equals("private") ? new OpaqueField() : new PanelEditor();
   WangshuIme ime = deletionHost(e);
   BackspaceGesture g = ime.backspaceGesture;
   if (mode.equals("private")) ime.password = true;
   if (e instanceof OpaqueField) {
    long held = g.down(0,10,100);
    ime.keyHandler.tick();
    check(held>=0 && g.lastRepeat()==null && g.phase()==BackspaceGesture.Phase.IDLE,
          "opaque delete does not arm a timer from an unverified edit");
    g.move(held,0,10,0);
    g.up(held,0,10,0);
    check(((OpaqueField)e).handled(1) && !ime.beforeCaret.hasUndo(),"no bulk private");
    check(g.lastRepeat()==null,"release repeat context private");
    continue;
   }
   if (mode.equals("pending")) ime.buffer.append("a");
   long token = repeat(ime);
   if (mode.equals("preview") || mode.equals("resume")) {
    ime.connectionHook = () -> {
     g.move(token,0,10,0);
     if (mode.equals("resume")) g.move(token,0,10,100);
    };
    ime.keyHandler.tick();
    check(e.text.equals("abcdeZ") && e.deletes == 1 && e.commits == 0,
          "nested move during repeat validation " + mode);
    if (mode.equals("resume")) {
     ime.keyHandler.tick();
     check(e.text.equals("abcdZ") && e.deletes == 2, "fresh timer survives return");
    }
   } else if (mode.equals("cancel")) {
    g.cancel(token);
   } else if (mode.equals("end")) {
    ime.onFinishInput();
   } else {
    check(g.lastRepeat() == null || g.lastRepeat().textAfter == null, "no repeat text " + mode);
    g.move(token,0,10,0);
    g.up(token,0,10,0);
    check(e.text.equals(mode.equals("pending") ? "abcdefZ" : "abcdeZ") && e.commits == 0
          && !ime.beforeCaret.hasUndo(), "no bulk " + mode);
   }
   if (mode.equals("preview")) g.up(token,0,10,0);
   if (mode.equals("resume")) g.cancel(token);
   check(g.lastRepeat() == null, "release repeat context " + mode);
  }
 }
 static void repeatTimerChecks() {
  for (String change : new String[] {"right", "left", "prefix", "suffix", "echo"}) {
   for (boolean notify : new boolean[] {false, true}) {
    PanelEditor e = new PanelEditor();
    WangshuIme ime = new WangshuIme(e);
    BackspaceGesture g = ime.backspaceGesture;
    long token = repeat(ime);
    int deletes = e.deletes;
    boolean echo = change.equals("echo");
    if (change.equals("right")) e.start = e.end = 6;
    if (change.equals("left")) e.start = e.end = 4;
    if (change.equals("prefix")) e.text = "AbcdeZ";
    if (change.equals("suffix")) e.text = "abcdez";
    if (notify) ime.onUpdateSelection(echo ? 6 : 5,echo ? 6 : 5,e.start,e.end,-1,-1);
    String original = e.text;
    int caret = e.start;
    ime.keyHandler.tick();
    check(echo ? e.text.equals("abcdZ") && e.deletes == deletes + 1
               : e.text.equals(original) && e.deletes == deletes && e.start == caret && e.end == caret
                   && g.phase() == BackspaceGesture.Phase.IDLE,
          "repeat timer " + change + "/" + notify);
    g.move(token,0,10,0);
    g.up(token,0,10,0);
    check(echo ? e.text.equals("Z") && ime.beforeCaret.hasUndo()
               : e.text.equals(original) && !ime.beforeCaret.hasUndo(), "repeat to bulk " + change + "/" + notify);
   }
  }
 }
 static void repeatAnchorChecks() {
  for (String stage : new String[] {"before", "entry", "capture"}) {
   for (String change : new String[] {"right", "left", "prefix", "suffix", "echo"}) {
    for (boolean notify : new boolean[] {false, true}) {
     PanelEditor e = new PanelEditor();
     WangshuIme ime = new WangshuIme(e);
     BackspaceGesture g = ime.backspaceGesture;
     long token = repeat(ime);
     int writes = e.commits, deletes = e.deletes;
     boolean echo = change.equals("echo");
     boolean[] ran = {false};
     Runnable move = () -> {
      ran[0] = true;
      if (change.equals("right")) e.start = e.end = 6;
      if (change.equals("left")) e.start = e.end = 4;
      if (change.equals("prefix")) e.text = "AbcdeZ";
      if (change.equals("suffix")) e.text = "abcdez";
      if (notify) ime.onUpdateSelection(echo ? 6 : 5,echo ? 6 : 5,e.start,e.end,-1,-1);
     };
     if (stage.equals("before")) move.run();
     else ime.connectionHook = new Runnable() {
      public void run() {
       if (stage.equals("capture") && g.phase() != BackspaceGesture.Phase.BULK_PREVIEW) {
        ime.connectionHook = this;
        return;
       }
       move.run();
      }
     };
     g.move(token,0,10,0);
     String original = e.text;
     int caret = e.start;
     g.up(token,0,10,0);
     String label = stage + "/" + change + "/" + notify;
     System.out.println("OBS repeat anchor " + label + " text=" + e.text + " commits=" + (e.commits-writes));
     check(ran[0] && e.deletes == deletes && !ime.hintVisible && e.batches == e.ends
           && (echo ? e.text.equals("Z") && e.commits == writes + 1 && ime.beforeCaret.hasUndo()
               : e.text.equals(original) && e.commits == writes && !ime.beforeCaret.hasUndo()
                      && e.start == caret && e.end == caret), "repeat anchor " + label);
    }
   }
  }
 }
 static void bulkNoticeChecks() {
  // The first held repeat has already removed "f". The pending operation
  // owns only "abcde" and must never consume the right-hand "Z".
  for (String step : new String[] {"capture", "armed", "super", "return", "release",
          "begin", "select", "lastRead", "written", "undo", "undoRead", "undoBegin", "undoSelect"}) {
   for (boolean span : new boolean[] {false, true}) {
    PanelEditor e = new PanelEditor();
    WangshuIme ime = new WangshuIme(e);
    BackspaceGesture g = ime.backspaceGesture;
    long token = repeat(ime);
    Runnable conflict = () -> {
     int a = e.start, b = e.end;
     if (span) ime.onUpdateSelection(a,b,a,b,0,1);
     else ime.onUpdateSelection(1,1,1,1,-1,-1);
     ime.onUpdateSelection(a,b,a,b,-1,-1);
    };
    if (step.equals("capture")) e.extractHook = conflict;
    g.move(token,0,10,0);
    boolean undo = step.startsWith("undo");
    if (undo) {
     g.up(token,0,10,0);
     if (!e.text.equals("Z") || !ime.beforeCaret.hasUndo()) throw new AssertionError("undo setup");
    }
    int writes = e.commits, deletes = e.deletes;
    BeforeCaretEditor.UndoTicket ticket = ime.beforeCaret.undoTicket();
    switch (step) {
     case "armed": case "undo": conflict.run(); break;
     case "super":
      ime.selectionHook = () -> g.up(token,0,10,0);
      ime.onUpdateSelection(5,5,span ? 5 : 1,span ? 5 : 1,span ? 0 : -1,span ? 1 : -1);
      break;
     case "return":
      e.extractHook = conflict;
      g.move(token,0,10,100);
      if (g.phase() == BackspaceGesture.Phase.REPEATING) ime.keyHandler.tick();
      break;
     case "release": case "undoRead": e.extractHook = conflict; break;
     case "begin": case "undoBegin": e.beginHook = conflict; break;
     case "select": e.selectionHook = conflict; break;
     case "undoSelect": e.beforeFinalRead(conflict); break;
     case "lastRead": e.selectionHook = () -> e.extractHook = conflict; break;
     case "written": e.commitHook = conflict; break;
    }
    if (undo) ime.pressBulkUndo(ticket);
    else g.up(token,0,10,0);
    boolean written = step.equals("written");
    String want = written || undo ? "Z" : "abcdeZ";
    check(e.text.equals(want) && e.commits == writes + (written ? 1 : 0)
          && e.deletes == deletes && !ime.beforeCaret.hasUndo() && !ime.hintVisible
          && e.batches == e.ends, "bulk conflict " + step + (span ? " span" : " position"));
   }
  }
  for (boolean undo : new boolean[] {false, true}) {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   long token = repeat(ime);
   ime.backspaceGesture.move(token,0,10,0);
   if (undo) ime.backspaceGesture.up(token,0,10,0);
   int writes = e.commits;
   // getExtractedText copied the selected range, but the live editor changed
   // the range and told the IME before returning the old value.
   Runnable conflictOnRead = () -> e.extractHook = () -> {
    int oldStart = e.start, oldEnd = e.end;
    e.start = undo ? 1 : 5;
    e.end = undo ? 1 : 6;
    ime.onUpdateSelection(oldStart,oldEnd,e.start,e.end,-1,-1);
   };
   if (undo) e.beforeFinalRead(conflictOnRead);
   else e.selectionHook = conflictOnRead;
   if (undo) ime.pressBulkUndo(ime.beforeCaret.undoTicket());
   else ime.backspaceGesture.up(token,0,10,0);
   System.out.println("OBS bulk live range undo=" + undo + " text=" + e.text
         + " writes=" + (e.commits-writes) + " selection=" + e.start + "," + e.end);
   check(e.text.equals(undo ? "Z" : "abcdeZ") && e.commits == writes
         && e.start == (undo ? 1 : 5) && e.end == (undo ? 1 : 6)
         && e.batches == e.ends && !ime.beforeCaret.hasUndo(),
         "bulk live change during final read undo=" + undo);
  }
  for (boolean span : new boolean[] {false, true}) {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   BackspaceGesture g = ime.backspaceGesture;
   long token = repeat(ime);
   g.move(token,0,10,0);
   g.up(token,0,10,0);
   BeforeCaretEditor.UndoTicket ticket = ime.beforeCaret.undoTicket();
   if (ticket == null) throw new AssertionError("missing ticket");
   int writes = e.commits;
   ime.selectionHook = () -> ime.pressBulkUndo(ticket);
   if (span) ime.onUpdateSelection(0,0,0,0,0,1);
   else ime.onUpdateSelection(0,0,1,1,-1,-1);
   check(e.text.equals("Z") && e.commits == writes && !ime.beforeCaret.hasUndo(),
         "bulk conflict before reentrant undo span=" + span);
  }
  for (boolean conflict : new boolean[] {false, true}) {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   BackspaceGesture g = ime.backspaceGesture;
   long token = repeat(ime);
   e.extractHook = () -> {
    if (conflict) ime.onUpdateSelection(4,4,4,4,-1,-1);
    ime.onUpdateSelection(6,6,5,5,-1,-1);
    ime.onUpdateSelection(5,5,5,5,-1,-1);
   };
   g.move(token,0,10,0);
   g.up(token,0,10,0);
   check(e.text.equals(conflict ? "abcdeZ" : "Z") && ime.beforeCaret.hasUndo() != conflict,
         "bulk notices in capture conflict=" + conflict);
  }
  {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   BackspaceGesture g = ime.backspaceGesture;
   long token = repeat(ime);
   g.move(token,0,10,0);
   ime.onUpdateSelection(5,5,4,4,-1,-1);
   g.up(token,0,10,0);
   long next = repeat(ime);
   g.move(next,0,10,0);
   g.up(next,0,10,0);
   ime.pressBulkUndo(ime.beforeCaret.undoTicket());
   check(e.text.equals("abcdZ") && !ime.beforeCaret.hasUndo(),
         "bulk new gesture and exact undo after retired preview");
  }
  for (String ack : new String[] {"none", "duplicate", "delayed", "synchronous", "merged"}) {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   long token = repeat(ime);
   ime.backspaceGesture.move(token,0,10,0);
   if (ack.equals("duplicate")) ime.onUpdateSelection(5,5,5,5,-1,-1);
   if (ack.equals("delayed")) ime.onUpdateSelection(6,6,5,5,-1,-1);
   if (ack.equals("synchronous")) {
    e.selectionHook = () -> ime.onUpdateSelection(5,5,0,5,-1,-1);
    e.commitHook = () -> ime.onUpdateSelection(0,5,0,0,-1,-1);
   }
   ime.backspaceGesture.up(token,0,10,0);
   if (ack.equals("merged")) ime.onUpdateSelection(5,5,0,0,-1,-1);
   BeforeCaretEditor.UndoTicket ticket = ime.beforeCaret.undoTicket();
   boolean applied = e.text.equals("Z") && ticket != null;
   if (ack.equals("synchronous")) {
    e.selectionHook = () -> ime.onUpdateSelection(0,0,0,0,-1,-1);
    e.commitHook = () -> ime.onUpdateSelection(0,0,5,5,-1,-1);
   }
   boolean restored = ime.beforeCaret.undo(ticket).state == BeforeCaretEditor.State.APPLIED;
   check(applied && restored && e.text.equals("abcdeZ") && e.start == 5 && e.end == 5
         && !ime.beforeCaret.hasUndo() && e.batches == e.ends, "bulk acknowledgement " + ack);
  }
 }
 static void bulkPreviewChecks() {
  for(String mode:new String[]{"move","switch","missing","replace","release","resume","changed","newRepeat","replaceOnReturn"}) {
   Connection editor=new Connection("abcdefZ",6);
   Connection other=new Connection("other",5);
   WangshuIme ime=new WangshuIme(editor);
   BackspaceGesture gesture=ime.backspaceGesture;
   long token=repeat(ime);
   long[] next={-1};
   BeforeCaretEditor.Preview[] retained={null};
   Runnable replace=()->{
    gesture.cancel();
    next[0]=repeat(ime);
    gesture.move(next[0],0,10,0);
    retained[0]=ime.prefixPreview;
   };
   switch(mode) {
    case "move":
     editor.extractHook=()->{
      editor.setSelection(4,4);
      ime.onUpdateSelection(5,5,4,4,-1,-1);
     };
     break;
    case "switch":
     editor.extractHook=()->{
      ime.onFinishInput();
      ime.connection=other;
      ime.onStartInput(new EditorInfo(),false);
     };
     break;
    case "missing": editor.omit=true;break;
    case "replace": editor.extractHook=replace;break;
   }
   gesture.move(token,0,10,0);
   if(mode.equals("release")) {
    check(ime.hintVisible && ime.prefixPreview!=null,"valid snapshot arms bulk preview");
    gesture.up(token,0,10,0);
    check(editor.text.equals("Z") && !ime.hintVisible && ime.prefixPreview==null,
          "bulk release removes only the prefix and retires its hint");
    continue;
   }
   if(mode.equals("resume") || mode.equals("changed") || mode.equals("newRepeat") || mode.equals("replaceOnReturn")) {
    if(mode.equals("changed"))editor.text="abcdeQ";
    if(mode.equals("replaceOnReturn"))editor.extractHook=replace;
    if(mode.equals("newRepeat"))editor.extractHook=()->{
     gesture.cancel();
     next[0]=repeat(ime);
    };
    gesture.move(token,0,10,100);
    if(mode.equals("resume")) {
     check(gesture.phase()==BackspaceGesture.Phase.REPEATING && !ime.hintVisible && ime.prefixPreview==null,
           "returning to key resumes repeat without stale preview");
     ime.keyHandler.tick();
     gesture.up(token,0,10,100);
     check(editor.text.equals("abcdZ"),"resumed repeat removes one grapheme");
     continue;
    }
   }
   if(next[0]<0) {
    check(gesture.phase()==BackspaceGesture.Phase.IDLE && !ime.hintVisible && ime.prefixPreview==null,
          mode+" invalid preview is disarmed before release");
   }
   String before=editor.text;
   int writes=editor.deletes+editor.commits;
   gesture.up(token,0,10,0);
   check(editor.text.equals(before) && writes==editor.deletes+editor.commits &&
         other.deletes==0 && other.commits==0,mode+" old release cannot write");
   if(mode.equals("newRepeat")) {
    check(gesture.phase()==BackspaceGesture.Phase.REPEATING && !ime.hintVisible && ime.prefixPreview==null,
          "stale preview exit must not cancel a newer repeat");
    ime.keyHandler.tick();
    check(editor.text.equals("abcZ"),"replacement repeat retains its own timer");
    gesture.cancel();
   } else if(next[0]>=0) {
    check(gesture.phase()==BackspaceGesture.Phase.BULK_PREVIEW && ime.hintVisible &&
          retained[0]!=null && ime.prefixPreview==retained[0],mode+" preserve newer preview identity");
    gesture.up(next[0],0,10,0);
    check(editor.text.equals("Z") && !ime.hintVisible,mode+" only the replacement may delete");
   } else {
    check(gesture.phase()==BackspaceGesture.Phase.IDLE && !ime.hintVisible && ime.prefixPreview==null,
          mode+" obsolete or unavailable preview stays hidden");
   }
  }
 }
 static void continuationChecks() {
  for (String mode:new String[]{"unchanged","selected","moved","same-offset","same-length","replaced-right"}) {
   Connection link=new Connection("A__Z",1);
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   link.commitHook=()->{
    if(mode.equals("selected"))link.setSelection(0,1);
    if(mode.equals("moved"))link.setSelection(0,0);
    if(mode.equals("same-offset"))link.text="B你__Z";
    if(mode.equals("same-length"))link.text="A他__Z";
    if(mode.equals("replaced-right"))link.text="A你__Y";
   };
   ime.typePunctuation(',');
   boolean normal=mode.equals("unchanged");
   String expected=normal?"A你，__Z":mode.equals("same-offset")?"B你__Z":mode.equals("same-length")?"A他__Z":
                   mode.equals("replaced-right")?"A你__Y":"A你__Z";
   int start=normal?3:mode.equals("moved")||mode.equals("selected")?0:2;
   int end=mode.equals("selected")?1:start;
   System.out.println("FOLLOW "+mode+" writes="+link.commits+" text="+link.text+" start="+link.start+" end="+link.end);
   check(link.commits==(normal?2:1)&&link.text.equals(expected)&&link.start==start&&link.end==end&&ime.buffer.length()==0,
         "punctuation after candidate checks continuation: "+mode);
  }
  for (String mode:new String[]{"same-field","switch","option","password","connection","reenter","no-snapshot",
                                 "lost-snapshot","ack","ack-late","notified","compose","raw","command","digit"}) {
   Connection link=new Connection("A__Z",1);
   boolean unavailable=mode.equals("no-snapshot");
   link.omit=unavailable;
   WangshuIme ime=new WangshuIme(link);
   ime.noCandidates=mode.equals("raw");
   ime.type("ni");
   Connection other=new Connection("other",0);
   final int[] reads={-1};
   link.commitHook=()->{
    reads[0]=link.extractions;
    if(mode.equals("switch"))ime.testInfo.fieldId++;
    if(mode.equals("option"))ime.testInfo.imeOptions=0x1000000;
    if(mode.equals("password"))ime.testInfo.inputType=129;
    if(mode.equals("connection"))ime.connection=other;
    if(mode.equals("lost-snapshot"))link.omit=true;
    if(mode.equals("ack"))ime.onUpdateSelection(1,1,2,2,-1,-1);
    if(mode.equals("ack-late"))link.extractHook=()->ime.onUpdateSelection(1,1,2,2,-1,-1);
    if(mode.equals("notified"))ime.onUpdateSelection(2,2,0,0,-1,-1);
    if(mode.equals("compose"))ime.onUpdateSelection(2,2,2,2,1,2);
    if(mode.equals("reenter"))link.extractHook=()->link.setSelection(0,1);
    if(mode.equals("raw")||mode.equals("command")||mode.equals("digit"))link.setSelection(0,1);
   };
   if(mode.equals("command"))ime.type("\\");
   else if(mode.equals("digit"))ime.type("7");
   else ime.typePunctuation(',');
   if(mode.equals("command")||mode.equals("raw")||mode.equals("digit"))
    check(ime.message.contains("核对正文"),"report skipped continuation after "+mode);
   boolean normal=mode.equals("same-field")||mode.equals("ack")||mode.equals("ack-late")||unavailable;
   boolean verbatim=mode.equals("raw")||mode.equals("command");
   String expected=normal?"A你，__Z":verbatim?"Ani__Z":"A你__Z";
   boolean noExtraRead=!(mode.equals("password")||mode.equals("option")||mode.equals("switch")||unavailable)||
                       link.extractions==reads[0];
   System.out.println("EXTRA "+mode+" firstReads="+reads[0]+" final="+link.extractions+" writes="+link.commits+" value="+link.text+" buffer="+ime.buffer.length());
   check(reads[0]>=0&&noExtraRead&&link.commits==(normal?2:1)&&other.commits==0&&link.text.equals(expected)
         &&ime.buffer.length()==0,
         "same-key continuation after "+mode);
  }
  for (boolean missing:new boolean[]{false,true}) {
   Connection link=new Connection("A__Z",1);
   link.omit=missing;
   Connection next=new Connection("other",0);
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   long oldGeneration=ime.shownGeneration;
   link.commitHook=()->ime.connection=next;
   ime.typePunctuation(',');
   ime.staleCandidate(oldGeneration);
   check(link.commits==1&&next.commits==0&&link.text.equals("A你__Z")&&next.text.equals("other"),
         "unnotified connection change never sends a stale candidate to the new field "+missing);
   ime.onStartInput(new EditorInfo(),false);
   check(ime.buffer.length()==0&&next.commits==0,"new editor session retires the previous preedit "+missing);
   ime.type("ni");
   ime.confirmSpace();
   check(next.commits==1&&next.text.equals("你other")&&link.commits==1,
         "the next editor accepts a fresh composition "+missing);
  }
  for (String mode:new String[]{"connection","field","notified","composing","session"}) {
   Connection link=new Connection("A__Z",1);
   Connection other=new Connection("other",0);
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   final boolean[] fired={false};
   link.commitHook=()->link.extractHook=()->link.extractHook=()->{
    fired[0]=true;
    if(mode.equals("connection"))ime.connection=other;
    if(mode.equals("field"))ime.testInfo.fieldId++;
    if(mode.equals("notified"))ime.onUpdateSelection(2,2,0,1,-1,-1);
    if(mode.equals("composing"))ime.onUpdateSelection(2,2,2,2,1,2);
    if(mode.equals("session"))ime.onStartInput(new EditorInfo(),false);
   };
   ime.typePunctuation(',');
   System.out.println("LAST_READ "+mode+" fired="+fired[0]+" writes="+link.commits);
   check(fired[0]&&link.commits==1&&link.text.equals("A你__Z")&&other.commits==0,
         "final snapshot callbacks retire the suffix "+mode);
  }
  for (boolean missing:new boolean[]{false,true}) {
   Connection original=new Connection("A__Z",1);
   original.omit=missing;
   Connection replacement=new Connection("other",0);
   WangshuIme ime=new WangshuIme(original);
   ime.type("ni");
   original.commitHook=()->ime.connection=replacement;
   ime.typePunctuation(',');
   ime.connection=original;
   ime.typePunctuation(',');
   check(original.commits==2&&original.text.equals("A你，__Z")&&replacement.commits==0,
         "returning to the original editor cannot duplicate accepted pinyin "+missing);
  }
  for (boolean raw:new boolean[]{false,true}){
   Connection original=new Connection("A__Z",1);
   Connection replacement=new Connection("other",0);
   WangshuIme ime=new WangshuIme(original);
   ime.type("ni");
   original.commitHook=()->{
    ime.onFinishInput();
    ime.connection=replacement;
    ime.onStartInput(new EditorInfo(),false);
    ime.appendPending("ni");
   };
   if(raw)ime.type("\\");else ime.typePunctuation(',');
   check(original.commits==1&&replacement.commits==0&&ime.buffer.toString().equals("ni"),
         "same pending text in a different session survives the old commit "+raw);
  }
 }
 static void prefixTargetChecks(){
  for(String mode:new String[]{"stable","session","field-id","field-name","package","password","no-learning","same-read"}){
   Connection link=new Connection("A__Z",1);
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   int before=link.extractions;
   if(mode.equals("session")){
    ime.onFinishInput();
    ime.onStartInput(new EditorInfo(),false);
    ime.staleCandidate(0);
   }else{
    if(mode.equals("field-id"))ime.testInfo.fieldId++;
    if(mode.equals("field-name"))ime.testInfo.fieldName="second";
    if(mode.equals("package"))ime.testInfo.packageName="org.example.other";
    if(mode.equals("password"))ime.testInfo.inputType=129;
    if(mode.equals("no-learning"))ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    if(mode.equals("same-read"))link.extractHook=()->ime.testInfo.fieldId++;
    ime.typePunctuation(',');
   }
   int reads=link.extractions-before;
   boolean unchanged=link.commits==0&&link.text.equals("A__Z");
   boolean sensitive=mode.equals("password")||mode.equals("no-learning");
   System.out.println("PREFIX "+mode+" reads="+reads+" writes="+link.commits);
   check(mode.equals("stable")?link.commits==2&&link.text.equals("A你，__Z"):unchanged&&(!sensitive||reads==0),
         "first write respects the field that owns pending pinyin "+mode);
  }
 }
 static void fieldOwnershipChecks() {
  for(boolean omit:new boolean[]{false,true}){
   Connection link=new Connection("A__Z",1);
   link.omit=omit;
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   ime.captureRow();
   int reads=link.extractions;
   ime.testInfo.inputType=129;
   check(!ime.currentRow(),"candidate check rejects a new password field before learning reads "+omit);
   ime.onUpdateSelection(1,1,2,2,-1,-1);
   check(ime.buffer.length()==0&&link.commits==0&&link.extractions==reads,
         "changed field selection retires pending composition without reading "+omit);
  }
  for(boolean change:new boolean[]{false,true}){
   Connection link=new Connection("A__Z",1);
   WangshuIme ime=new WangshuIme(link);
   ime.type("ni");
   ime.captureRow();
   check(ime.commitRow(),"an unchanged field accepts the first candidate "+change);
   if(change)ime.testInfo.fieldId++;
   check(ime.currentAfterCommit()!=change,"candidate learning requires its original field "+change);
  }
 }
 static void directCandidateLifetimeChecks(){
  for(boolean missing:new boolean[]{false,true}){
   for(String mode:new String[]{"field","new-session","refused","uncertain"}){
    Connection link=new Connection("A__Z",1);
    link.omit=missing;
    WangshuIme ime=new WangshuIme(link);
    ime.type("ni");
    ime.captureRow();
    if(mode.equals("field"))link.commitHook=()->ime.testInfo.fieldId++;
    if(mode.equals("new-session"))link.commitHook=()->{
     ime.onStartInput(new EditorInfo(),false);
     ime.appendPending("ni");
    };
    if(mode.equals("refused"))link.rejectCommit=true;
    if(mode.equals("uncertain"))link.throwCommit=true;
    boolean result=ime.commitRow();
    boolean field=mode.equals("field");
    check(!result&&link.commits==1&&link.text.equals(mode.equals("refused")?"A__Z":"A你__Z")
          &&ime.buffer.toString().equals(field?"":"ni"),"direct click ownership after "+mode+" missing="+missing);
    if(field){
     ime.testInfo.fieldId--;
     ime.typePunctuation(',');
     System.out.println("DIRECT missing="+missing+" writes="+link.commits+" text="+link.text);
     check(link.commits==2&&link.text.equals("A你，__Z"),"direct click is not repeated on return "+missing);
    }
   }
  }
 }
 static void initialBoundaryChecks() {
  for(String mode:new String[]{"candidate","space","raw","punctuation","enter"}){
   for(String state:new String[]{"split","split-start","split-end","split-reversed","accent","zwj","flag","malformed","negative","outside","legal","reverse","unavailable"}){
    String original="A😀Z";
    int start=2,end=2;
    boolean split=true;
    switch(state){
     case "split-start": end=3;break;
     case "split-end": start=1;break;
     case "split-reversed": start=3;break;
     case "accent": original="Ae\u0301Z";break;
     case "zwj": original="A👩‍💻Z";start=end=3;break;
     case "flag": original="A🇨🇳Z";start=end=3;break;
     case "malformed": original="A\ud800Z";break;
     case "negative": start=-1;break;
     case "outside": end=5;break;
     case "legal": case "unavailable": split=false;start=end=3;break;
     case "reverse": split=false;start=3;end=1;break;
    }
    Connection link=new Connection(original,start);
    link.end=end;link.omit=state.equals("unavailable");
    WangshuIme ime=new WangshuIme(link);
    ime.type("ni");
    if(mode.equals("candidate")){ime.captureRow();ime.commitRow();}
    else if(mode.equals("raw"))ime.confirmRaw();
    else if(mode.equals("space"))ime.confirmSpace();
    else if(mode.equals("enter"))ime.confirmEnter();
    else ime.typePunctuation(',');
    boolean direct=mode.equals("raw");
    String value=direct?"ni":mode.equals("punctuation")?"你，":"你";
    String target=split?original:original.substring(0,Math.min(start,end))+value+original.substring(Math.max(start,end));
    int expected=split?0:mode.equals("punctuation")?2:1;
    System.out.println("BOUNDARY "+mode+" "+state+" writes="+link.commits+" valid="+EditorActions.validUtf16(link.text));
    check(link.commits==expected&&target.equals(link.text)&&(!split||(link.start==start&&link.end==end)),
          "initial cluster "+mode+" "+state);
   }
  }
  Connection link=new Connection("A😀Z",2);
  WangshuIme ime=new WangshuIme(link);
  ime.type("n");
  long stale=ime.shownGeneration;
  ime.staleCandidate(stale);
  link.setSelection(3,3);
  ime.onUpdateSelection(2,2,3,3,-1,-1);
  ime.type("wo");
  ime.staleCandidate(stale);
  ime.confirmRaw();
  check(link.commits==1&&link.text.equals("A😀woZ"),"new composition starts at a corrected boundary");
 }
 static void keyButtons(){
  for(int kind=0;kind<3;kind++){
   Connection link=new Connection("AX",1);
   WangshuIme ime=new WangshuIme(link);
   ime.english=true;
   Runnable press=ime.captureKey(kind);
   boolean[] changed={false};
   ime.connectionHook=new Runnable(){
    public void run(){
     if(!ime.inputEntryInFlight&&!ime.pendingCommitInFlight){ime.connectionHook=this;return;}
     changed[0]=true;link.text="BX";ime.testInfo.fieldId++;
    }
   };
   press.run();
   ime.connectionHook=null;
   check(changed[0]&&link.commits==0&&link.text.equals("BX"),"key loses field during dispatch "+kind);
   ime.captureKey(0).run();
   check(link.commits==1&&link.text.equals("BaX"),"fresh key after dispatch change "+kind);
  }
  for(int kind=0;kind<4;kind++)for(int step=0;step<9;step++){
   Connection a=new Connection("AX",1), b=new Connection("BX",1);
   WangshuIme ime=new WangshuIme(a);
   ime.english=true;
   Runnable press=ime.captureKey(kind);
   Connection live=a;
   switch(step){
    case 1 -> {ime.connection=b;ime.onStartInput(new EditorInfo(),false);live=b;}
    case 2 -> {a.text="BX";ime.onStartInput(new EditorInfo(),true);}
    case 3 -> {a.text="BX";ime.onWindowHidden();}
    case 4 -> {ime.connection=b;live=b;}
    case 5 -> {a.text="BX";ime.testInfo.fieldId++;}
    case 6 -> {ime.emojiViewGeneration++;}
    case 7 -> {ime.beforeAction=()->{ime.connection=b;ime.onStartInput(new EditorInfo(),false);};live=b;}
    case 8 -> {ime.visible=false;}
   }
   int reads=live.extractions;
   press.run();
   String value=switch(kind){case 0 -> "AaX";case 1 -> "A X";case 2 -> "A,X";default -> "X";};
   String expected=step==0?value:live==b||step==2||step==3||step==5?"BX":"AX";
   int edits=a.commits+a.deletes+b.commits+b.deletes;
   System.out.println("ACTION kind="+kind+" event="+step+" a="+a.text+" b="+b.text+" edits="+edits+" reads="+(live.extractions-reads));
   check(live.text.equals(expected)&&edits==(step==0?1:0),"old control cannot edit after target changed "+kind+"/"+step);
   if(step!=0&&step!=7)check(live.extractions==reads,"stale control never reads new text "+kind+"/"+step);
   if(step!=0){
    ime.visible=true;
    ime.english=true;
    String prior=live.text;
    int position=live.start;
    int count=live.commits;
    ime.captureKey(0).run();
    check(live.commits==count+1 && live.text.equals(prior.substring(0,position)+"a"+prior.substring(position)),
       "fresh control stays usable "+kind+"/"+step);
   }
  }
 }
 static void sensitiveViewChecks() {
  for(int type:new int[]{129,145,225,18,129|131072,18|4096}){
   for(String event:new String[]{"live","view","reopen","focus","start","hint","nested","unchanged-focus","late-hint","during","during-reopen"}){
    Connection link=new Connection("AZ",1);
    WangshuIme ime=new WangshuIme(link);
    ime.type("ni");
    Runnable stale=ime.captureKey(0);
    String scenario=event+" "+type;
    if(event.equals("reopen")||event.equals("during-reopen"))ime.onFinishInputView(false);
    int reads=link.extractions;
    EditorInfo hint=new EditorInfo();
    hint.inputType=type;
    if(!event.equals("hint")&&!event.startsWith("during"))ime.testInfo.inputType=type;
    switch(event){
     case "view","reopen" -> ime.onStartInputView(ime.testInfo,true);
     case "focus" -> ime.onViewClicked(true);
     case "unchanged-focus" -> ime.onViewClicked(false);
     case "late-hint" -> ime.onStartInputView(new EditorInfo(),true);
     case "during","during-reopen" -> {
      ime.viewStartHook=()->ime.testInfo.inputType=type;
      ime.onStartInputView(ime.testInfo,true);
     }
     case "start" -> ime.onStartInput(ime.testInfo,true);
     case "hint" -> ime.onStartInputView(hint,true);
     case "nested" -> {
      ime.voiceCancelHook=()->ime.onStartInput(ime.testInfo,false);
      ime.onViewClicked(true);
     }
    }
    check(ime.privateInput(),"private scope "+scenario);
    check(!ime.fullSnapshot()&&link.extractions==reads,"no surrounding text "+scenario);
    stale.run();
    check(link.commits==0&&link.text.equals("AZ"),"old action cannot commit "+scenario);
    if(event.equals("live"))continue;
    check(ime.password&&ime.numbers==((type&15)==2)&&ime.suppressClipboardUntilChange,
          "sensitive keyboard and history "+scenario);
    ime.captureKey(0).run();
    check(ime.buffer.length()==0&&link.commits==1&&link.text.equals("AaZ")&&link.extractions==reads,
          "fresh literal without preedit or reads "+scenario);
    ime.testInfo.inputType=1;
    ime.onStartInput(ime.testInfo,false);
    ime.type("wo");
    check(!ime.privateInput()&&!ime.password&&!ime.numbers&&ime.buffer.toString().equals("wo"),
          "ordinary input resumes "+scenario);
   }
  }
  for(int type:new int[]{1,17,2,3}){
   for(boolean noLearning:new boolean[]{false,true}){
    Connection link=new Connection("AZ",1);
    WangshuIme ime=new WangshuIme(link);
    ime.testInfo.inputType=type;
    if(noLearning)ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    ime.onStartInput(ime.testInfo,false);
    ime.onStartInputView(ime.testInfo,false);
    ime.captureKey(0).run();
    boolean direct=type==2||type==3;
    check(!ime.password&&ime.privateInput()==noLearning&&ime.numbers==direct&&
          (direct?link.text.equals("AaZ"):ime.buffer.toString().equals("a")),
          "ordinary class and variation "+type+" "+noLearning);
   }
  }
 }
 static void inputClientChecks() {
  for(int event=0;event<6;event++){
   Connection link=new Connection("AX",1);
   WangshuIme ime=new WangshuIme(link);
   link.omit=true;
   ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
   ime.testInfo.actionId=31;
   ime.rebuild();
   ime.type("ni");
   long generation=ime.shownGeneration;
   Runnable delayed=()->ime.staleCandidate(generation);
   int reads=link.extractions;
   boolean stable=event==0;
   if(!stable)link.text="BX";
   EditorInfo next=new EditorInfo();
   next.imeOptions=ime.testInfo.imeOptions;
   next.actionId=stable?31:44;
   switch(event){
    case 0,1 -> {ime.onStartInputView(next,true);delayed.run();}
    case 2 -> {ime.testInfo.actionId++;delayed.run();}
    case 3 -> {ime.bindingHook=delayed;ime.onUnbindInput();}
    case 4 -> {ime.bindingHook=delayed;ime.onBindInput();}
    case 5 -> {ime.connectionHook=ime::onUnbindInput;delayed.run();}
   }
   check(link.commits==(stable?1:0)&&link.text.equals(stable?"A你X":"BX"),
         "same client or new binding "+event);
   check(link.extractions==reads&&link.finishes==0,"client switch cannot inspect the editor "+event);
   int count=link.commits;
   ime.onStartInput(ime.testInfo,false);
   ime.type("wo");ime.confirmRaw();
   check(link.commits==count+1&&link.text.equals(stable?"A你woX":"BwoX"),
         "fresh input after client boundary "+event);
  }
 }
 static void viewBoundaryChecks() {
  for(int privacy=0;privacy<3;privacy++) {
   for(String event:new String[]{"view","view-finishing","candidates","candidates-finishing","input","focus","unchanged","hide","sequence"}) {
    Connection link=new Connection("A__Z",1);
    WangshuIme ime=new WangshuIme(link);
    link.omit=privacy==1;
    if(privacy==2)ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    ime.type("ni");
    long shown=ime.shownGeneration;
    Runnable press=ime.captureKey(2);
    int reads=link.extractions;
    boolean unchanged=event.equals("unchanged");
    if(!unchanged){
     link.text="B__Z";
     link.composingStart=1;
     link.composingEnd=3;
     ime.voiceWork=true;
    }
    switch(event){
     case "view": ime.onFinishInputView(false);break;
     case "view-finishing": ime.onFinishInputView(true);break;
     case "candidates": ime.onFinishCandidatesView(false);break;
     case "candidates-finishing": ime.onFinishCandidatesView(true);break;
     case "input": ime.onFinishInput();break;
     case "focus": ime.onViewClicked(true);break;
     case "unchanged": ime.onViewClicked(false);break;
     case "hide": ime.onWindowHidden();break;
     case "sequence": ime.onFinishInputView(true);ime.onFinishInput();ime.onWindowHidden();break;
     default: throw new AssertionError(event);
    }
    String label=event+" privacy="+privacy;
    ime.staleCandidate(shown);
    if(unchanged){
     check(link.text.equals("A你__Z")&&link.commits==1,"same target still accepts "+label);
     continue;
    }
    check(link.text.equals("B__Z")&&link.commits==0&&ime.buffer.length()==0,
          "retire preedit before delayed candidate "+label);
    press.run();
    check(link.text.equals("B__Z")&&link.commits==0&&link.deletes==0&&!ime.voiceWork,
          "retire delayed key and work "+label);
    check(link.finishes==0&&link.composingStart==1&&link.composingEnd==3&&link.extractions==reads,
          "foreign composition and text stay private "+label);
    link.text="B__Z";link.start=link.end=1;link.composingStart=link.composingEnd=-1;
    int before=link.commits;
    ime.onStartInput(ime.testInfo,false);
    ime.type("wo");
    ime.confirmRaw();
    check(link.text.equals("Bwo__Z")&&link.commits==before+1,"new target accepts one fresh action "+label);
   }
  }
 }
 static void foreignRangeChecks() {
  for(int privacy=0;privacy<3;privacy++){
   for(String action:new String[]{"candidate","space","raw","punctuation","enter","direct","end-before-click"}){
    Connection link=new Connection("AfooB",1);
    WangshuIme ime=new WangshuIme(link);
    link.omit=privacy==1;
    if(privacy==2)ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    boolean direct=action.equals("direct");
    if(!direct)ime.type("ni");
    int reads=link.extractions;
    link.composingStart=1;link.composingEnd=4;
    ime.onUpdateSelection(1,1,1,1,1,4);
    switch(action){
     case "candidate":ime.confirmCandidate();break;
     case "space":ime.confirmSpace();break;
     case "raw":ime.confirmRaw();break;
     case "punctuation":ime.typePunctuation(',');break;
     case "enter":ime.confirmEnter();break;
     case "direct":ime.english=true;ime.type("j");break;
     case "end-before-click":
      link.composingStart=link.composingEnd=-1;
      link.text="BbarZ";ime.onUpdateSelection(1,1,1,1,-1,-1);
      ime.confirmCandidate();break;
     default:throw new AssertionError(action);
    }
    String expected=action.equals("end-before-click")?"BbarZ":"AfooB";
    String label=action+" privacy="+privacy;
    check(link.commits==0&&link.text.equals(expected)&&link.finishes==0&&link.deletes==0,
          "no write into foreign composition "+label);
    check(privacy==0||link.extractions==reads,"no fallback target read "+label);
    link.composingStart=link.composingEnd=-1;
    ime.onUpdateSelection(1,1,1,1,-1,-1);
    ime.english=false;
    int before=link.commits;
    ime.escape();ime.type("wo");ime.confirmRaw();
    check(link.commits==before+1&&link.text.equals(expected.substring(0,1)+"wo"+expected.substring(1)),
          "input usable after composition "+label);
   }
  }
 }
 static void surfaceReentryChecks(){
  for(boolean candidates:new boolean[]{false,true}){
   Connection link=new Connection("B__Z",1);
   WangshuIme ime=new WangshuIme(link);
   ime.english=true;
   Runnable old=ime.captureKey(0);
   int prior=ime.inputSession;
   if(candidates)ime.onFinishCandidatesView(false);
   else ime.onFinishInputView(false);
   ime.onStartInputView(ime.testInfo,false);
   old.run();
   check(ime.inputSession!=prior&&ime.keySurfaceSession==ime.inputSession&&link.commits==0,
       "reused open window retires old controls "+candidates);
   ime.captureKey(0).run();
   check(link.commits==1&&link.text.equals("Ba__Z"),"reused open window has live keys "+candidates);
  }
  Connection link=new Connection("A_",1);
  WangshuIme ime=new WangshuIme(link);
  ime.type("ni");
  ime.voiceCancelHook=()->{
   ime.onStartInput(ime.testInfo,false);
   ime.type("wo");
  };
  ime.onFinishInputView(false);
  check(ime.buffer.toString().equals("wo")&&ime.current.length>0&&link.commits==0,
        "nested new editor keeps its own candidate row");
  ime.confirmRaw();
  check(link.text.equals("Awo_")&&link.commits==1,"nested fresh input works once");
 }
 private static void nestedInputPrivacy(){
  for(boolean sensitive:new boolean[]{true,false}){
   Connection link=new Connection("AZ",1);
   WangshuIme ime=new WangshuIme(link);
   EditorInfo first=new EditorInfo();
   first.inputType=android.text.InputType.TYPE_CLASS_TEXT
       |(sensitive?0:android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD);
   ime.testInfo.inputType=android.text.InputType.TYPE_CLASS_TEXT
       |(sensitive?android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD:0);
   ime.voiceCancelHook=()->ime.onStartInput(ime.testInfo,false);
   ime.onStartInput(first,false);
   check(ime.password==sensitive&&link.commits==0,"nested input retains new privacy "+sensitive);
  }
 }
 static void silentKeys(){
  for(int type:new int[]{129,145,225,18,129|131072,18|4096}){
   for(boolean pending:new boolean[]{false,true}){
    for(boolean visible:new boolean[]{false,true}){
     for(char code:new char[]{'a','1',',',' '}){
      String label="silent hardware "+type+" "+pending+" "+visible+" "+(int)code;
      Connection link=new Connection("AZ",1);
      WangshuIme ime=new WangshuIme(link);
      ime.visible=visible;
      if(visible)ime.rebuild();
      if(pending)ime.type("ni");
      Runnable stale=ime.captureKey(0);
      int reads=link.extractions;
      ime.testInfo.inputType=type;
      boolean handled=ime.hardware(code);
      stale.run();
      check(handled&&ime.password&&ime.suppressClipboardUntilChange&&ime.buffer.length()==0,
            label+" protect");
      check(link.extractions==reads&&link.compositions==0,label+" read");
      check(link.text.equals("A"+code+"Z")&&link.commits==1,label+" literal");
      int previousWrites=link.commits;
      ime.testInfo.inputType=1;
      ime.onStartInput(ime.testInfo,false);
      ime.hardware('w');
      check(!ime.password&&ime.buffer.toString().equals("w")&&link.commits==previousWrites,
            label+" ordinary");
     }
    }
    Connection link=new Connection("AZ",1);
    WangshuIme ime=new WangshuIme(link);
    ime.rebuild();
    if(pending)ime.type("ni");
    Runnable stale=ime.captureKey(0);
    int reads=link.extractions;
    ime.testInfo.inputType=type;
    if(pending)stale.run();
    if(pending)check(ime.password&&ime.buffer.length()==0,"silent stale invalidation "+type);
    if(pending)check(link.commits==0&&link.text.equals("AZ"),"silent stale button "+type);
    ime.rebuild();
    ime.captureKey(0).run();
    check(ime.password&&ime.buffer.length()==0&&link.commits==1&&link.text.equals("AaZ")&&
          link.extractions==reads,"silent redrawn button "+type+" "+pending);
   }
  }
  for(int type:new int[]{1,17,2,3}){
   for(boolean noLearning:new boolean[]{false,true}){
    Connection link=new Connection("AZ",1);
    WangshuIme ime=new WangshuIme(link);
    ime.testInfo.inputType=type;
    if(noLearning)ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    ime.onStartInput(ime.testInfo,false);
    ime.hardware('w');
    check(!ime.password&&ime.privateInput()==noLearning&&
          (type==2||type==3?link.text.equals("AwZ"):ime.buffer.toString().equals("w")),
          "silent ordinary class "+type+" "+noLearning);
   }
  }
  for(boolean duringRetirement:new boolean[]{false,true}){
   Connection left=new Connection("AZ",1),right=new Connection("BY",1);
   WangshuIme ime=new WangshuIme(left);
   ime.rebuild();
   ime.type("ni");
   ime.testInfo.inputType=129;
   Runnable switchEditor=()->{
    ime.connection=right;
    ime.testInfo.inputType=1;
    ime.onStartInput(ime.testInfo,false);
    ime.type("wo");
   };
   if(duringRetirement)ime.voiceCancelHook=switchEditor;
   else ime.beforeAction=switchEditor;
   ime.hardware('a');
   check(ime.connection==right&&!ime.password&&ime.buffer.toString().equals("wo")&&
         left.commits==0&&right.commits==0,"silent nested ownership "+duringRetirement);
  }
 }
 static final class RoutedEditor extends Connection {
  Runnable batchHook, selectionHook, afterDelete;
  RoutedEditor() { super("abcdefZ",6); }
  @Override public boolean beginBatchEdit() {
   if(batchHook!=null){ Runnable h=batchHook; batchHook=null; h.run(); }
   return true;
  }
  @Override public boolean setSelection(int a,int b) {
   boolean ok=super.setSelection(a,b);
   if(selectionHook!=null){ Runnable h=selectionHook; selectionHook=null; h.run(); }
   return ok;
  }
  @Override public boolean deleteSurroundingText(int left,int right) {
   boolean ok=super.deleteSurroundingText(left,right);
   if(afterDelete!=null){ Runnable h=afterDelete; afterDelete=null; h.run(); }
   return ok;
  }
 }
 static void reroute(WangshuIme ime, String kind) {
  EditorInfo info=ime.testInfo;
  switch(kind) {
   case "same":break;
   case "id":info.fieldId=3;break;
   case "name":info.fieldName="second";break;
   case "package":info.packageName="another.fixture";break;
   case "action":info.actionId=23;break;
   case "type":info.inputType=129;break;
   case "options":info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;break;
   case "connection":ime.connection=new RoutedEditor();break;
   default: throw new AssertionError(kind);
  }
 }
 static void scopedEdits() {
  for(String kind:new String[]{"same","id","name","action","package","type","options","connection"}) {
   boolean same=kind.equals("same");
   for(String when:new String[]{"tap","hold","repeat","preview","release","resume"}) {
    RoutedEditor c=new RoutedEditor();
    WangshuIme ime=new WangshuIme(c);
    BackspaceGesture gesture=ime.backspaceGesture;
    boolean initial=when.equals("tap")||when.equals("hold");
    long token=initial?gesture.down(0,10,100):repeat(ime);
    if(when.equals("release")||when.equals("resume"))gesture.move(token,0,10,0);
    int reads=c.extractions;
    reroute(ime,kind);
    switch(when) {
     case "tap":gesture.up(token,0,10,100);break;
     case "hold":case "repeat":ime.keyHandler.tick();break;
     case "preview":gesture.move(token,0,10,0);break;
     case "release":gesture.up(token,0,10,0);break;
     case "resume":gesture.move(token,0,10,100);break;
    }
    String expected=initial?"abcdefZ":"abcdeZ";
    if(same) {
     if(initial)expected="abcdeZ";
     if(when.equals("repeat"))expected="abcdZ";
     if(when.equals("release"))expected="Z";
    }
    Connection live=(Connection)ime.connection;
    check(c.text.equals(expected)&&(live==c||live.text.equals("abcdefZ"))
          && (same?ime.hintVisible==when.equals("preview")
            :(!ime.hintVisible && gesture.phase()==BackspaceGesture.Phase.IDLE && reads==c.extractions
              && (live==c||live.extractions==0))),
          "scope gesture "+kind+" "+when);
   }
   for(String when:new String[]{"first","finish","last","selected","forward","move","postwrite"}) {
    RoutedEditor c=new RoutedEditor();
    WangshuIme ime=new WangshuIme(c);
    Runnable change=()->reroute(ime,kind);
    if(when.equals("selected"))c.start=3;
    if(when.equals("first")||when.equals("move"))c.extractHook=change;
    else if(when.equals("last"))c.finishHook=()->c.extractHook=change;
    else if(when.equals("postwrite"))c.afterDelete=change;
    else c.finishHook=change;
    boolean ok=when.equals("move")?ime.editorActions.move(-1,false):ime.editorActions.delete(when.equals("forward"));
    String expected="abcdefZ";
    if(same||when.equals("postwrite")) {
     if(when.equals("forward"))expected="abcdef";
     else if(when.equals("selected"))expected="abcZ";
     else if(!when.equals("move"))expected="abcdeZ";
    }
    check(ok==same&&c.text.equals(expected)&&(same||!when.equals("move")||c.start==6)
          &&(same||!when.equals("postwrite")||c.extractions==3),
          "scope edit "+kind+" "+when);
   }
   for(String when:new String[]{"preview","batch","selected","undo","undoBatch","postwrite"}) {
    RoutedEditor c=new RoutedEditor();
    WangshuIme ime=new WangshuIme(c);
    Runnable change=()->reroute(ime,kind);
    BeforeCaretEditor bulk=ime.beforeCaret;
    BeforeCaretEditor.Preview ticket=bulk.prepareDelete();
    boolean restore=when.startsWith("undo");
    if(when.equals("preview"))change.run();
    if(when.equals("batch"))c.batchHook=change;
    if(when.equals("selected"))c.selectionHook=change;
    if(when.equals("postwrite"))c.commitHook=change;
    BeforeCaretEditor.Result result=bulk.deleteBeforeCaret(ticket);
    if(restore) {
     if(when.equals("undo"))change.run();else c.batchHook=change;
     result=bulk.undo();
    }
    boolean applied=result.state==BeforeCaretEditor.State.APPLIED;
    String expected=(same?!restore:restore||when.equals("postwrite"))?"Z":"abcdefZ";
    check(applied==same&&c.text.equals(expected)&&(!bulk.hasUndo()||same&&!restore)
          &&c.commits==(same?(restore?2:1):(restore||when.equals("postwrite")?1:0)),
          "scope bulk "+kind+" "+when);
   }
  }
 }
 static void cancellationDuringGesture() {
  for(boolean hold:new boolean[]{false,true}) {
   for(String kind:new String[]{"same","id","name","package","action","type","options","connection","session","transient","newGesture","newVoice"}) {
    RoutedEditor link=new RoutedEditor();
    WangshuIme ime=new WangshuIme(link);
    BackspaceGesture gesture=ime.backspaceGesture;
    long token=gesture.down(0,10,100);
    boolean[] cancelled={false};
    ime.voiceWork=true;
    ime.voiceCancelHook=()->{
     cancelled[0]=true;
     if(kind.equals("newGesture")) {
      gesture.cancel();
      if(gesture.down(0,10,100)<0)throw new AssertionError("replacement gesture rejected");
     }
     else if(kind.equals("newVoice"))ime.voiceWork=true;
     else if(kind.equals("session"))ime.onStartInput(ime.testInfo,false);
     else if(kind.equals("transient")) {
      ime.testInfo.fieldId++;
      ime.onUpdateSelection(6,6,6,6,-1,-1);
      ime.testInfo.fieldId--;
     } else reroute(ime,kind);
    };
    if(hold)ime.keyHandler.tick();
    else gesture.up(token,0,10,100);
    boolean same=kind.equals("same");
    RoutedEditor current=(RoutedEditor)ime.connection;
    System.out.println("CANCEL_STEP hold="+hold+" kind="+kind+" cancelled="+cancelled[0]
          +" original="+link.text+" current="+current.text+" deletes="+current.deletes);
    check(cancelled[0]&&link.deletes==(same?1:0)&&link.text.equals(same?"abcdeZ":"abcdefZ")
          &&(current==link||(current.deletes==0&&current.text.equals("abcdefZ"))),
          "voice cancellation keeps original backspace target hold="+hold+" field="+kind);
    if(kind.equals("newGesture")) {
     check(gesture.phase()==BackspaceGesture.Phase.ARMED,"replacement backspace remains armed "+hold);
     int before=link.deletes;
     gesture.up(gesture.currentToken(),0,10,100);
     check(link.deletes==before+1,"replacement gesture deletes once "+hold);
    } else if(kind.equals("newVoice")) {
     check(ime.voiceWork,"replacement voice remains active "+hold);
    } else if(kind.equals("id")||kind.equals("connection")||kind.equals("transient")) {
     gesture.cancel();
     int before=current.deletes;
     long next=gesture.down(0,10,100);
     gesture.up(next,0,10,100);
     check(current.deletes==before+1,"new backspace remains available "+hold+" field="+kind);
    }
   }
  }
 }
 static void transientFieldChecks() {
  for(String kind:new String[]{"same","id","name","action","package","type","options","connection"}) {
   boolean same=kind.equals("same");
   for(String when:new String[]{"tap","repeat","release","undo","finish","select"}) {
    RoutedEditor c=new RoutedEditor();
    WangshuIme ime=new WangshuIme(c);
    Runnable briefChange=()->{
     reroute(ime,kind);
     ime.onUpdateSelection(c.start,c.end,c.start,c.end,-1,-1);
     ime.testInfo.fieldId=0;
     ime.testInfo.fieldName=null;
     ime.testInfo.actionId=0;
     ime.testInfo.packageName=null;
     ime.testInfo.inputType=1;
     ime.testInfo.imeOptions=0;
     ime.connection=c;
    };
    if(when.equals("finish")) {
     c.finishHook=briefChange;
     boolean accepted=ime.editorActions.delete(false);
     check(accepted==same&&c.deletes==(same?1:0),"temporary finish "+kind);
    } else if(when.equals("select")) {
     if(!ime.editorActions.toggle())throw new AssertionError("selection not armed");
     briefChange.run();
     check(ime.editorActions.selecting==same,"temporary select "+kind);
    } else if(when.equals("undo")) {
     if(ime.beforeCaret.deleteBeforeCaret().state!=BeforeCaretEditor.State.APPLIED)
      throw new AssertionError("bulk not accepted");
     BeforeCaretEditor.UndoTicket ticket=ime.beforeCaret.undoTicket();
     briefChange.run();
     boolean accepted=ime.beforeCaret.undo(ticket).state==BeforeCaretEditor.State.APPLIED;
     check(accepted==same&&c.text.equals(same?"abcdefZ":"Z"),"temporary undo "+kind);
    } else {
     BackspaceGesture gesture=ime.backspaceGesture;
     long token=when.equals("tap")?gesture.down(0,10,100):repeat(ime);
     if(when.equals("release"))gesture.move(token,0,10,0);
     briefChange.run();
     if(when.equals("tap"))gesture.up(token,0,10,100);
     else if(when.equals("repeat"))ime.keyHandler.tick();
     else gesture.up(token,0,10,0);
     String expected=when.equals("tap")?"abcdefZ":"abcdeZ";
     if(same)expected=when.equals("tap")?"abcdeZ":when.equals("repeat")?"abcdZ":"Z";
     check(c.text.equals(expected)&&!ime.hintVisible,"temporary "+when+" "+kind);
     gesture.cancel();
    }
    if(!same) {
     c.text="xy";c.start=c.end=2;
     tap(ime);
     check(c.text.equals("x"),"fresh "+when+" "+kind);
    }
   }
  }
 }
 static void voiceToBackspace() {
  for(String event:new String[]{"same","switch","restore","id","connection","preedit","move","awayAndBack","newTask"}) {
   for(boolean pending:new boolean[]{false,true}) {
    for(boolean held:new boolean[]{false,true}) {
     RoutedEditor a=new RoutedEditor(), b=new RoutedEditor();
     WangshuIme ime=new WangshuIme(a);
     if(pending)ime.type("ni");
     ime.voiceWork=true;
     String[] observed={null};
     ime.voiceCancelHook=()->{
      switch(event){
       case "same":break;
       case "switch":ime.connection=b;ime.onStartInput(ime.testInfo,false);break;
       case "restore":ime.onStartInput(ime.testInfo,true);break;
       case "id":ime.testInfo.fieldId=88;break;
       case "connection":ime.connection=b;break;
       case "preedit":ime.appendPending("x");break;
       case "move":a.setSelection(4,4);ime.onUpdateSelection(6,6,4,4,-1,-1);break;
       case "awayAndBack":
        a.setSelection(4,4);ime.onUpdateSelection(6,6,4,4,-1,-1);
        a.setSelection(6,6);ime.onUpdateSelection(4,4,6,6,-1,-1);break;
       case "newTask":ime.voiceWork=true;break;
      }
      observed[0]=ime.buffer.toString();
     };
     if(held){ime.backspaceGesture.down(0,10,100);ime.keyHandler.tick();}
     else tap(ime);
     boolean ordinary=event.equals("same");
     String old=ordinary&&!pending?"abcdeZ":"abcdefZ";
     String raw=ordinary&&pending?"n":observed[0];
     check(a.text.equals(old)&&b.text.equals("abcdefZ")&&a.deletes==(ordinary&&!pending?1:0)
           &&b.deletes==0&&ime.buffer.toString().equals(raw)
           &&ime.voiceWork==event.equals("newTask"),
           "voice cancellation "+event+" pending="+pending+" held="+held);
    }
   }
  }
 }
 static class PanelEditor extends Connection {
  int batches, ends, positions;
  Runnable beginHook, selectionHook;
  PanelEditor(){super("abcdefZ",6);}
  // Insert and bulk undo do not republish an existing point. Arm
  // at the first in-batch read, before the final snapshot.
  void beforeFinalRead(Runnable change) {
   beginHook = () -> extractHook = change;
  }
  @Override public boolean beginBatchEdit(){
   batches++;
   if(beginHook!=null){Runnable r=beginHook;beginHook=null;r.run();}
   return true;
  }
  @Override public boolean setSelection(int a,int b){
   positions++;super.setSelection(a,b);
   if(selectionHook!=null){Runnable r=selectionHook;selectionHook=null;r.run();}
   return true;
  }
  @Override public boolean endBatchEdit(){ends++;return true;}
 }
 static SplitSelection split(WangshuIme ime,Object owner) {
  return new SplitSelection(new SplitSelection.Editor(){
   public boolean current(){return ime.splitCurrent(owner);}
   public SplitSelection.Snapshot read(){return ime.snapshotSplit(owner);}
   public boolean replace(SplitSelection.Snapshot before,int a,int b,String s,int next){
    return ime.replaceSplit(owner,before,a,b,s,next);
   }
  });
 }
 static void panelChange(WangshuIme ime,PanelEditor e,String kind){
  switch(kind){
   case "editType":ime.testInfo.inputType=2;break;
   case "actionOption":ime.testInfo.imeOptions=EditorInfo.IME_ACTION_GO;break;
   case "transient":
    ime.testInfo.fieldId++;
    ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
    ime.testInfo.fieldId--;
    break;
   case "equivalent":
    ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
    break;
   case "rebind":ime.onStartInput(ime.testInfo,true);break;
   default:reroute(ime,kind);
  }
 }
 static void personalOwnership(){
  for(String kind:new String[]{"same","equivalent","id","action","name","package","editType","actionOption","transient","rebind","connection","type","options"}){
   for(String at:new String[]{"shown","read","source","cancel","begin","position"}){
    for(String op:new String[]{"phrase","history","split","withdraw"}){
     boolean raw=op.equals("phrase")||op.equals("history"),undo=op.equals("withdraw");
     if(raw&&(at.equals("begin")||at.equals("position"))||!raw&&at.equals("cancel"))continue;
     if(at.equals("source")&&!op.equals("history")&&!op.equals("split"))continue;
     PanelEditor e=new PanelEditor();
     WangshuIme ime=new WangshuIme(e);
     Object shown=ime.splitOwner();
     Runnable event=()->panelChange(ime,e,kind);
     int[] probes={0};
     Object owner=(op.equals("history")||op.equals("split"))?ime.bindClipboard(shown,()->{
      if(++probes[0]==1&&at.equals("source"))event.run();
      return true;
     }):shown;
     SplitSelection parts=raw?null:split(ime,owner);
     if(undo&&!parts.toggle(1,"x"))throw new AssertionError("initial split");
     String old=e.text;
     int reads=e.extractions,positions=e.positions,writes=e.commits;
     if(at.equals("shown"))event.run();
     if(at.equals("read"))e.extractHook=event;
     if(at.equals("source")&&!op.equals("history")&&undo)throw new AssertionError("withdrawal source");
     if(at.equals("cancel")){ime.voiceWork=true;ime.voiceCancelHook=event;}
     if(at.equals("begin"))e.beginHook=event;
     boolean[] positionHit={false};
     if(at.equals("position")){
      Runnable atPosition=()->{positionHit[0]=true;event.run();};
      if(undo)e.selectionHook=atPosition;else e.beforeFinalRead(atPosition);
     }
     boolean normal=kind.equals("same")||kind.equals("equivalent");
     boolean accepted=raw?ime.insert(owner,"x"):parts.toggle(1,"x");
     boolean safe=accepted==normal&&e.text.equals(normal?(undo?"abcdefZ":"abcdefxZ"):old)
       &&e.commits==writes+(normal?1:0)&&e.batches==e.ends;
     if(at.equals("position"))safe&=positionHit[0];
     if(!raw&&!undo)safe&=e.positions==positions;
     if(!normal&&at.equals("shown"))safe&=e.extractions==reads&&e.positions==positions;
     if(ime.connection!=e)safe&=((Connection)ime.connection).commits==0;
     check(safe,"personal "+op+" "+kind+" at="+at+" ok="+accepted+" writes="+(e.commits-writes)
          +" reads="+(e.extractions-reads)+" body="+e.text);
    }
   }
  }
 }
 static void symbolAndEmojiOwnership(){
  for(String example:new String[]{"symbol","emoji","favorite"}){
   for(String kind:new String[]{"same","equivalent","id","name","action","package","editType","actionOption","type","options","connection","transient"}){
    for(boolean during:new boolean[]{false,true}){
     PanelEditor e=new PanelEditor();
     WangshuIme ime=new WangshuIme(e);
     ime.math=true;
     Runnable tap=ime.capturePanelAction(example);
     Runnable update=()->panelChange(ime,e,kind);
     ime.voiceWork=true;
     if(during)ime.voiceCancelHook=update;
     else update.run();
     tap.run();
     boolean same=kind.equals("same")||kind.equals("equivalent");
     String text=example.equals("symbol")?"α":"🌲";
     boolean valid=e.commits==(same?1:0)&&e.text.equals(same?"abcdef"+text+"Z":"abcdefZ")
          &&(ime.connection==e||((Connection)ime.connection).commits==0);
     check(valid,"rendered "+example+" "+kind+" duringCancel="+during+" writes="+e.commits);
     if(!same&&!during){
      check(ime.voiceWork,"obsolete "+example+" leaves replacement capture alone "+kind);
     }
     if(!same&&!kind.equals("type")&&!kind.equals("options")){
      Connection here=(Connection)ime.connection;
      int writes=here.commits;
      ime.emojiViewGeneration++;
      ime.capturePanelAction(example).run();
      check(here.commits==writes+1,"fresh "+example+" after "+kind+" duringCancel="+during);
     }
    }
   }
  }
 }
 static void briefViewChanges() {
  for (String signal : new String[]{"click", "start", "restart"}) {
   for (String kind : new String[]{"same", "id", "action", "name", "package", "options", "connection"}) {
    boolean same = kind.equals("same");
    for (String path : new String[]{"undo", "prefix", "part", "withdraw", "selection", "tap", "pendingUndo", "pendingPart"}) {
     PanelEditor e = new PanelEditor();
     WangshuIme ime = new WangshuIme(e);
     boolean[] sent = {false};
     Runnable change = () -> {
      sent[0] = true;
      reroute(ime, kind);
      int reads = e.extractions;
      if (signal.equals("click")) ime.onViewClicked(false);
      else ime.onStartInputView(new EditorInfo(), signal.equals("restart"));
      if (reads != e.extractions) throw new AssertionError("unexpected text read " + path);
      ime.testInfo.fieldId = 0;
      ime.testInfo.fieldName = null;
      ime.testInfo.actionId = 0;
      ime.testInfo.packageName = null;
      ime.testInfo.imeOptions = 0;
      ime.connection = e;
     };
     String label = "brief " + signal + " " + kind + " " + path;
     if (path.equals("undo") || path.equals("pendingUndo")) {
      if (ime.beforeCaret.deleteBeforeCaret().state != BeforeCaretEditor.State.APPLIED)
       throw new AssertionError("undo setup");
      BeforeCaretEditor.UndoTicket ticket = ime.beforeCaret.undoTicket();
      if (path.equals("pendingUndo")) e.extractHook = change;
      else change.run();
      boolean restored = ime.beforeCaret.undo(ticket).state == BeforeCaretEditor.State.APPLIED;
      check(sent[0] && restored == same && e.commits == (same ? 2 : 1)
            && e.text.equals(same ? "abcdefZ" : "Z"), label + " writes=" + (e.commits - 1));
     } else if (path.equals("prefix")) {
      BeforeCaretEditor.Preview preview = ime.beforeCaret.prepareDelete();
      if (preview == null) throw new AssertionError("prefix setup");
      change.run();
      boolean accepted = ime.beforeCaret.deleteBeforeCaret(preview).state == BeforeCaretEditor.State.APPLIED;
      check(accepted == same && e.commits == (same ? 1 : 0)
            && e.text.equals(same ? "Z" : "abcdefZ"), label + " writes=" + e.commits);
     } else if (path.equals("tap")) {
      long token = ime.backspaceGesture.down(0,10,10);
      change.run();
      ime.backspaceGesture.up(token,0,10,10);
      check(e.deletes == (same ? 1 : 0) && e.text.equals(same ? "abcdeZ" : "abcdefZ"),
            label + " deletes=" + e.deletes);
     } else if (path.equals("selection")) {
      if (!ime.editorActions.toggle()) throw new AssertionError("select setup");
      change.run();
      check(ime.editorActions.selecting == same, label + " active=" + ime.editorActions.selecting);
     } else {
      SplitSelection parts = split(ime, ime.splitOwner());
      boolean undo = !path.equals("part");
      if (undo && !parts.toggle(1,"x")) throw new AssertionError("split setup");
      int writes = e.commits;
      if (path.equals("pendingPart")) e.beginHook = change;
      else change.run();
      boolean accepted = parts.toggle(1,"x");
      check(sent[0] && accepted == same && e.commits == writes + (same ? 1 : 0)
            && e.text.equals(undo == same ? "abcdefZ" : "abcdefxZ"), label + " writes=" + (e.commits - writes));
     }
     if (!same) {
      e.text = "xy";
      e.start = e.end = 2;
      tap(ime);
      check(e.text.equals("x"), "fresh after " + label);
     }
    }
   }
  }
 }
 static void firstFieldEvidence() {
  for (boolean view : new boolean[]{false, true}) {
   for (String mode : new String[]{"equal", "different", "unavailable", "replacement"}) {
    PanelEditor e = new PanelEditor();
    WangshuIme ime = new WangshuIme(e);
    SplitSelection old = split(ime, ime.splitOwner());
    if (!old.toggle(1, "x")) throw new AssertionError("first split");
    SplitSelection[] replacement = {null};
    ime.nextInfo = () -> {
     EditorInfo entry = new EditorInfo();
     if (!mode.equals("equal")) entry.fieldId = 9;
     if (mode.equals("replacement")) {
      ime.testInfo.fieldId = 5;
      replacement[0] = split(ime, ime.splitOwner());
     }
     return mode.equals("unavailable") ? null : entry;
    };
    if (view) ime.onStartInputView(new EditorInfo(), true);
    else ime.onViewClicked(false);
    boolean keep = mode.equals("equal");
    boolean accepted = old.toggle(1, "x");
    check(ime.nextInfo == null && accepted == keep && e.commits == (keep ? 2 : 1)
          && e.text.equals(keep ? "abcdefZ" : "abcdefxZ"),
          "first observation " + view + " " + mode + " commits=" + e.commits);
    if (replacement[0] != null)
     check(replacement[0].toggle(2, "y") && e.text.equals("abcdefxyZ"),
           "nested split remains valid " + view);
   }
  }
 }
 static void deletionNoticeChecks() {
  for (String mode : new String[]{"reenter","nested","span","partial","reverse",
                                  "echo","repeat","bulk","continue","second"}) {
   PanelEditor field = new PanelEditor();
   WangshuIme ime = new WangshuIme(field);
   BackspaceGesture gesture = ime.backspaceGesture;
   long token = gesture.down(0,10,100);
   boolean first = mode.equals("reenter") || mode.equals("nested") || mode.equals("span")
                   || mode.equals("partial") || mode.equals("reverse") || mode.equals("echo");
   if (mode.equals("continue")) field.finishHook = () -> ime.onUpdateSelection(6,6,6,6,-1,-1);
   if (!first) ime.keyHandler.tick();
   int at = field.start;
   Runnable echo = () -> ime.onUpdateSelection(at,at,at,at,-1,-1);
   Runnable release = () -> gesture.up(token,0,10,100);
   if (mode.equals("reenter") || mode.equals("nested")) {
    ime.selectionHook = mode.equals("reenter") ? release : echo;
    ime.onUpdateSelection(at,at,0,0,-1,-1);
   } else if (mode.equals("repeat") || mode.equals("bulk")) {
    field.start = field.end = 1;
    ime.onUpdateSelection(at,at,1,1,-1,-1);
    field.start = field.end = at;
    ime.onUpdateSelection(1,1,at,at,-1,-1);
   } else if (mode.equals("span") || mode.equals("partial") || mode.equals("reverse")) {
    int start = mode.equals("partial") ? -1 : mode.equals("reverse") ? 2 : 0;
    ime.onUpdateSelection(at,at,at,at,start,1);
    echo.run();
   } else if (mode.equals("second")) {
    ime.onUpdateSelection(6,6,5,5,-1,-1);
   } else if (mode.equals("echo")) {
    echo.run();
   }
   if (mode.equals("bulk")) {
    gesture.move(token,0,10,0);
    gesture.up(token,0,10,0);
   } else {
    if (!first) ime.keyHandler.tick();
    release.run();
   }
   int writes = first ? (mode.equals("echo") ? 1 : 0)
           : (mode.equals("continue") || mode.equals("second") ? 2 : 1);
   check(field.deletes == writes && field.commits == 0 && !ime.hintVisible
         && field.text.equals("abcdef".substring(0,6-writes)+"Z")
         && field.start == 6-writes && field.end == field.start, "delete notice " + mode);
  }
 }
 static void rangeChecks() {
  class RangeEditor extends Connection {
   boolean change, hide, atPoint;
   int a,b;
   RangeEditor(){super("A字照Z",2);}
   @Override public boolean setSelection(int from,int to) {
    super.setSelection(from,to);
    if (change) {a=from;b=to;hide=true;start=text.length()-2;end=text.length()-1;}
    return true;
   }
   @Override public ExtractedText getExtractedText(ExtractedTextRequest r,int f) {
    ExtractedText x=super.getExtractedText(r,f);
    if (change && atPoint && !hide) {
     a=start;b=end;hide=true;start=text.length()-2;end=text.length()-1;
    }
    if(hide){x.selectionStart=a;x.selectionEnd=b;}
    return x;
   }
   @Override public SurroundingText getSurroundingText(int l,int r,int flags){
    return new SurroundingText(text,start,end,0);
   }
   @Override public boolean endBatchEdit(){return true;}
  }
  for (boolean stale : new boolean[]{false,true}) {
   for(String op:new String[]{"prefix","undo","token","withdraw"}){
    RangeEditor field=new RangeEditor();
    WangshuIme ime=new WangshuIme(field);
    SplitSelection pieces=split(ime,ime.splitOwner());
    if (op.equals("undo") && ime.beforeCaret.deleteBeforeCaret().state!=BeforeCaretEditor.State.APPLIED)
     throw new AssertionError("undo baseline");
    if (op.equals("withdraw") && !pieces.toggle(1,"x")) throw new AssertionError("token baseline");
    field.atPoint=op.equals("undo")||op.equals("token");
    field.change=stale;
    String original=field.text;
    int count=field.commits;
    boolean accepted;
    if (op.equals("prefix")) accepted=ime.beforeCaret.deleteBeforeCaret().state==BeforeCaretEditor.State.APPLIED;
    else if(op.equals("undo")) accepted=ime.beforeCaret.undo().state==BeforeCaretEditor.State.APPLIED;
    else accepted=pieces.toggle(1,"x");
    String expected=op.equals("prefix")?"照Z":op.equals("token")?"A字x照Z":"A字照Z";
    check(field.hide==stale && accepted!=stale && field.commits-count==(stale?0:1)
          && field.text.equals(stale?original:expected),"replace cached range "+op+" stale="+stale);
   }
  }
 }
 static void rangeEvidenceChecks() {
  class Field extends Connection {
   boolean missing, moved;
   int trigger = Integer.MAX_VALUE;
   int changes;
   String kind;
   Field(String value,int caret,String mode){super(value,caret);kind=mode;}
   @Override public SurroundingText getSurroundingText(int a, int b, int flags) {
    if (missing || kind.equals("legacy")) return null;
    int left=Math.max(0,Math.min(start,end)-a);
    int right=Math.min(text.length(),Math.max(start,end)+b);
    SurroundingText result=new SurroundingText(text.substring(left,right),start-left,end-left,
            kind.equals("relative") ? -1 : left);
    if(kind.equals("late") && changes>=trigger){start=end=text.length();moved=true;}
    return result;
   }
   @Override public CharSequence getSelectedText(int flags) {
    return missing || start==end ? null : text.substring(Math.min(start,end),Math.max(start,end));
   }
   @Override public CharSequence getTextBeforeCursor(int n,int flags) {
    if (missing) return null;
    int pos=Math.min(start,end);
    return text.substring(Math.max(0,pos-n),pos);
   }
   @Override public CharSequence getTextAfterCursor(int n,int flags) {
    if (missing) return null;
    int pos=Math.max(start,end);
    return text.substring(pos,Math.min(text.length(),pos+n));
   }
   @Override public boolean setSelection(int a,int b) {changes++;return super.setSelection(a,b);}
   @Override public boolean endBatchEdit(){return true;}
  }
  for (String op:new String[]{"bulk","undo","token","withdraw","phrase"}) {
   for (String mode:new String[]{"full","legacy","late","missing","relative"}) {
    Field e=new Field("A字YZ",2,mode);
    WangshuIme h=new WangshuIme(e);
    Object owner=h.splitOwner();
    SplitSelection pieces=split(h,owner);
    if (op.equals("undo") && h.beforeCaret.deleteBeforeCaret().state!=BeforeCaretEditor.State.APPLIED)
     throw new AssertionError("confirm undo setup");
    if (op.equals("withdraw") && !pieces.toggle(1,"x")) throw new AssertionError("confirm split setup");
    e.missing=mode.equals("missing");
    e.trigger=e.changes+(op.equals("bulk")||op.equals("withdraw")?1:0);
    String before=e.text;
    int count=e.commits, changed=e.changes;
    boolean ok;
    if(op.equals("bulk")) ok=h.beforeCaret.deleteBeforeCaret().state==BeforeCaretEditor.State.APPLIED;
    else if(op.equals("undo")) ok=h.beforeCaret.undo().state==BeforeCaretEditor.State.APPLIED;
    else if(op.equals("phrase")) ok=h.insert(owner,"x");
    else ok=pieces.toggle(1,"x");
    String expected=op.equals("bulk")?"YZ":op.equals("token")||op.equals("phrase")?"A字xYZ":"A字YZ";
    boolean stop=e.missing || mode.equals("late");
    check(ok!=stop && e.commits-count==(stop?0:1) && e.text.equals(stop?before:expected)
            && (!e.missing || e.changes==changed) && (e.moved==mode.equals("late"))
            && (!stop || !h.beforeCaret.hasUndo()),"range evidence "+op+" "+mode);
   }
  }
  for(String kind:new String[]{"full","legacy","relative"}){
   Field e=new Field("字",1,kind);
   WangshuIme h=new WangshuIme(e);
   check(h.beforeCaret.deleteBeforeCaret().state==BeforeCaretEditor.State.APPLIED
       && e.text.isEmpty() && h.beforeCaret.undo().state==BeforeCaretEditor.State.APPLIED
       && e.text.equals("字") && e.start==1 && e.commits==2,"empty suffix restored "+kind);
   Field repeated=new Field("abc".repeat(64),96,kind);
   WangshuIme host=new WangshuIme(repeated);
   boolean ok=host.insert(host.splitOwner(),"M");
   check(ok==kind.equals("full") && repeated.commits==(ok?1:0),"repeated local match "+kind);
  }
 }
 static void ownedTokenChecks() {
  class Editable extends Connection {
   boolean intercept;
   Editable(String text,int pos){super(text,pos);}
   @Override public boolean endBatchEdit(){return true;}
   @Override public boolean setSelection(int a,int b){
    super.setSelection(a,b);
    if(intercept){start=0;end=text.length();}
    return true;
   }
  }
  for (String mark:new String[]{"\u0301","\ufe0f","\u0308\u0300"}) {
   for(boolean move:new boolean[]{false,true}){
    Editable e=new Editable("AeZ",2);
    WangshuIme h=new WangshuIme(e);
    Object owner=h.splitOwner();
    SplitSelection s=split(h,owner);
    boolean inserted=s.toggle(1,mark);
    String body=e.text;
    int n=e.commits;
    SplitSelection.Snapshot fake=h.snapshotSplit(owner);
    boolean arbitrary=h.replaceSplit(owner,fake,2,2+mark.length(),"",2);
    check(inserted && body.equals("Ae"+mark+"Z") && !arbitrary && n==1 && e.commits==n
         && e.text.equals(body) && e.start==2+mark.length() && e.end==e.start,"reject arbitrary subrange");
    e.intercept=move;
    boolean withdrew=s.toggle(1,mark);
    check(withdrew!=move && e.commits==(move?1:2) && e.text.equals(move?body:"AeZ")
         && (move?!s.ready():e.start==2&&e.end==2),"withdraw only owned suffix "+move);
   }
  }
  for (String value:new String[]{"\ud800","\udc00","e"}){
   Editable e=new Editable("\u0301Z",0);
   WangshuIme h=new WangshuIme(e);
   check(!split(h,h.splitOwner()).toggle(1,value)&&e.commits==0&&e.start==0&&e.end==0
         && e.text.equals("\u0301Z"),"no write before invalid boundary");
  }
 }
 static void selectionOrigins() {
  for (boolean bulk : new boolean[]{true, false}) {
   for (String event : new String[]{"expected", "other", "nested", "partial", "late"}) {
    PanelEditor field = new PanelEditor();
    WangshuIme ime = new WangshuIme(field);
    SplitSelection parts = split(ime, ime.splitOwner());
    if (!bulk && !parts.toggle(1, "字")) throw new AssertionError("setup");
    BeforeCaretEditor.Preview preview = bulk ? ime.beforeCaret.prepareDelete() : null;
    int from = field.start, count = field.commits;
    String initial = field.text;
    int anchor = bulk ? 0 : 6;
    Runnable report = () -> {
     int old = event.equals("expected") ? from : 1;
     if (event.equals("nested")) ime.selectionHook =
             () -> ime.onUpdateSelection(anchor, from, anchor, from, -1, -1);
     ime.onUpdateSelection(old, event.equals("partial") ? -1 : old, anchor, from, -1, -1);
     ime.onUpdateSelection(anchor, from, anchor, from, -1, -1);
    };
    if (event.equals("late")) field.commitHook = report;
    else field.selectionHook = report;
    boolean accepted = bulk
            ? ime.beforeCaret.deleteBeforeCaret(preview).state == BeforeCaretEditor.State.APPLIED
            : parts.toggle(1, "字");
    boolean good = event.equals("expected"), written = good || event.equals("late");
    String finalText = written ? (bulk ? "Z" : "abcdefZ") : initial;
    check(accepted == good && field.commits == count + (written ? 1 : 0)
            && finalText.equals(field.text) && ime.beforeCaret.hasUndo() == (bulk && good)
            && (bulk || parts.ready() == good),
            "range acknowledgment origin " + (bulk ? "bulk " : "split ") + event);
   }
  }
 }
 static void completionEvidence() {
  for (boolean bulk : new boolean[]{false, true}) {
   for (String mode : new String[]{"range","echo","combined","wrong","missing","reentrant",
                                    "anchor","partial","backward","active","cleared"}) {
    PanelEditor f = new PanelEditor();
    WangshuIme ime = new WangshuIme(f);
    SplitSelection parts = split(ime, ime.splitOwner());
    if (!bulk && (!parts.toggle(1, "字") || !parts.toggle(2, "Q")))
        throw new AssertionError("token preparation");
    int original = f.start;
    String before = f.text;
    int positions = f.positions, commits = f.commits;
    boolean composing = mode.equals("anchor") || mode.equals("partial")
            || mode.equals("backward") || mode.equals("active");
    if (mode.equals("anchor")) ime.preeditSelection.voiceComposition(ime.inputSession, true);
    else if (composing || mode.equals("cleared")) {
     int a = mode.equals("partial") ? -1 : mode.equals("active") ? 1 : 3;
     ime.onUpdateSelection(original,original,original,original,a,2);
     if (mode.equals("cleared"))
         ime.onUpdateSelection(original,original,original,original,-1,-1);
    } else f.commitHook = () -> {
     int at = f.start, from = bulk ? 0 : 6;
     int a = mode.equals("range") ? from : mode.equals("combined") ? original
             : mode.equals("echo") ? at : mode.equals("missing") ? -1 : 1;
     int b = mode.equals("range") ? (bulk ? original : from + 1) : a;
     if (mode.equals("reentrant"))
         ime.selectionHook = () -> ime.onUpdateSelection(at,at,at,at,-1,-1);
     ime.onUpdateSelection(a,b,at,at,-1,-1);
    };
    BeforeCaretEditor.Preview preview = bulk ? ime.beforeCaret.prepareDelete() : null;
    boolean ok = bulk ? preview != null
            && ime.beforeCaret.deleteBeforeCaret(preview).state == BeforeCaretEditor.State.APPLIED
            : parts.toggle(1, "字");
    // A new operation may start after composition clears. A receipt
    // created before composition must stay retired.
    boolean retired = !bulk && mode.equals("cleared");
    boolean positive = mode.equals("range") || mode.equals("echo")
            || mode.equals("combined") || (bulk && mode.equals("cleared"));
    String text = composing || retired ? before : bulk ? "Z" : "abcdefQZ";
    check(ok == positive && f.text.equals(text) && f.commits-commits == (composing || retired ? 0 : 1)
            && f.positions-positions == (composing || retired ? 0 : 1)
            && ime.beforeCaret.hasUndo() == (bulk && positive)
            && (bulk || parts.ready() == positive), "commit evidence "+bulk+" "+mode);
    if (retired) {
     SplitSelection fresh = split(ime, ime.splitOwner());
     check(!parts.ready() && fresh.toggle(3, "T") && f.text.equals("abcdef字QTZ")
             && f.commits == commits + 1, "new split only after composition clears");
    }
   }
  }
  Connection rejected = new Connection("abcZ",3) {
   @Override public boolean endBatchEdit(){return false;}
  };
  WangshuIme ime = new WangshuIme(rejected);
  BeforeCaretEditor.Preview preview = ime.beforeCaret.prepareDelete();
  check(preview != null && ime.beforeCaret.deleteBeforeCaret(preview).state == BeforeCaretEditor.State.UNCERTAIN
          && !ime.beforeCaret.hasUndo() && rejected.text.equals("Z") && rejected.commits == 1,
          "undelivered IME batch close never grants undo");
 }
    // Simulate one live change between two independent reads. Test both
    // the original caret before a temporary selection and the selected range.
    private static final class InterleavedField extends Connection {
        boolean active, beforeSelection, changed, adjacent;
        int selectionCalls;
        String observed;
        int observedStart, observedEnd;

        InterleavedField() { super("甲乙丁", 1); }

        void change() {
            if (!active || changed || (start == end) != beforeSelection) return;
            changed = true;
            if (adjacent) {
                text = text.substring(0, end) + "\u0301" + text.substring(end);
            } else {
                end++;
            }
            observed = text;
            observedStart = start;
            observedEnd = end;
        }

        public CharSequence getTextBeforeCursor(int n, int flags) {
            int p = Math.min(start, end);
            return text.substring(Math.max(0, p - n), p);
        }
        public CharSequence getTextAfterCursor(int n, int flags) {
            int p = Math.max(start, end);
            String value = text.substring(p, Math.min(text.length(), p + n));
            if (android.os.Build.VERSION.SDK_INT == 26) change();
            return value;
        }
        public CharSequence getSelectedText(int flags) {
            return start == end ? null : text.substring(Math.min(start, end), Math.max(start, end));
        }
        public SurroundingText getSurroundingText(int a, int b, int flags) {
            SurroundingText window = super.getSurroundingText(a, b, flags);
            if (android.os.Build.VERSION.SDK_INT >= 31 && (start == end || (a == 0 && b == 0))) change();
            return window;
        }
        public boolean setSelection(int a, int b) {
            selectionCalls++;
            return super.setSelection(a, b);
        }
    }

    private static void interleavedEditEvidence() {
        int saved = android.os.Build.VERSION.SDK_INT;
        try {
            for (int sdk : new int[]{26, 36}) {
                android.os.Build.VERSION.SDK_INT = sdk;
                for (boolean bulk : new boolean[]{false, true}) {
                    for (boolean early : new boolean[]{true, false}) {
                        for (boolean adjacent : new boolean[]{false, true}) {
                            InterleavedField f = new InterleavedField();
                            WangshuIme service = new WangshuIme(f);
                            SplitSelection parts = split(service, service.splitOwner());
                            if (!bulk && !parts.toggle(1, "戊")) throw new AssertionError("setup");
                            BeforeCaretEditor.Preview preview = bulk ? service.beforeCaret.prepareDelete() : null;
                            int commits = f.commits;
                            f.active = true;
                            f.beforeSelection = early;
                            f.adjacent = adjacent;
                            boolean ok = bulk
                                    ? service.beforeCaret.deleteBeforeCaret(preview).state == BeforeCaretEditor.State.APPLIED
                                    : parts.toggle(1, "戊");
                            check(f.changed && !ok && f.commits == commits
                                            && f.selectionCalls == (early ? 0 : 1)
                                            && f.text.equals(f.observed) && f.start == f.observedStart && f.end == f.observedEnd,
                                    "independent reads SDK=" + sdk + " bulk=" + bulk
                                            + " initial=" + early + " new mark=" + adjacent);
                        }
                    }
                }
                for (int origin : new int[]{1, 0}) {
                    InterleavedField f = new InterleavedField();
                    WangshuIme service = new WangshuIme(f);
                    Object key = service.splitOwner();
                    int[] calls = {0};
                    Object bound = service.bindClipboard(key, () -> {
                        if (++calls[0] == 2) service.onUpdateSelection(origin, origin, 2, 2, -1, -1);
                        return true;
                    });
                    SplitSelection parts = split(service, bound);
                    boolean first = parts.toggle(1, "戊");
                    boolean second = parts.toggle(2, "己");
                    boolean valid = origin == 1;
                    check(first && calls[0] == 2 && second == valid && f.commits == (valid ? 2 : 1)
                                    && f.text.equals(valid ? "甲戊己乙丁" : "甲戊乙丁"),
                            "verify prior split insertion SDK=" + sdk + " old caret=" + origin);
                }
            }
        } finally {
            android.os.Build.VERSION.SDK_INT = saved;
        }
    }

 static void oneRequestCursor() {
  class ReadingPanel extends PanelEditor {
        @Override public CharSequence getSelectedText(int flags) {
            return start==end ? null : text.substring(Math.min(start,end),Math.max(start,end));
        }

        @Override public CharSequence getTextBeforeCursor(int size,int flags) {
            int i=Math.min(start,end);
            return text.substring(Math.max(0,i-size),i);
        }

        @Override public CharSequence getTextAfterCursor(int size,int flags) {
            int i=Math.max(start,end);
            return text.substring(i,Math.min(text.length(),i+size));
        }

  }
  for (int sdk : new int[]{26,36}) {
   android.os.Build.VERSION.SDK_INT = sdk;
   for (String block : new String[]{"字", "e\u0301", "🇨🇳", "👩🏽‍💻"}) {
    for (String mode : new String[]{"normal", "ignore", "move", "refuse"}) {
     class ReturnEditor extends ReadingPanel {
      int cursor;
      @Override public boolean commitText(CharSequence value, int offset) {
       cursor = offset;
       return super.commitText(value, mode.equals("ignore") ? 1 : offset);
      }
     }
     ReturnEditor field = new ReturnEditor();
     WangshuIme ime = new WangshuIme(field);
     SplitSelection parts = split(ime, ime.splitOwner());
     if (!parts.toggle(1,"字") || !parts.toggle(2,block)) throw new AssertionError("setup");
     if (mode.equals("move")) field.commitHook = () -> field.start = field.end = 0;
     field.rejectCommit = mode.equals("refuse");
     int calls = field.positions;
     boolean accepted = parts.toggle(1,"字");
     int target = mode.equals("move") ? 0 : mode.equals("normal") ? 6+block.length() : 6;
     check(accepted == mode.equals("normal") && parts.ready() == accepted
             && field.cursor == 1+block.length() && field.positions == calls+1
             && field.start == target && field.end == (field.rejectCommit ? 7 : target)
             && field.text.equals("abcdef"+(field.rejectCommit ? "字" : "")+block+"Z")
             && field.commits == 3 && field.ends == 3,
             "withdraw once "+sdk+" "+block+" "+mode);
    }
   }
   for (String mode : new String[]{"coalesced","oldSeen","origin","reverse","badGood","composing",
                                  "latePrior","anchor","oldAfterNew","unknown","otherPoint"}) {
    PanelEditor field = new ReadingPanel();
    WangshuIme ime = new WangshuIme(field);
    SplitSelection parts = split(ime, ime.splitOwner());
    if (!parts.toggle(1,"字")) throw new AssertionError("first");
    if (mode.equals("oldSeen")) ime.onUpdateSelection(6,6,7,7,-1,-1);
    if (mode.equals("anchor")) ime.editorActions.observeDeletion(7,7,false);
    field.commitHook = () -> {
     if (mode.equals("badGood")) ime.onUpdateSelection(1,1,8,8,-1,-1);
     if (mode.equals("oldAfterNew")) ime.onUpdateSelection(7,7,8,8,-1,-1);
     int a = mode.equals("origin") ? 2 : mode.equals("unknown") ? -1 : 6;
     int next = mode.equals("latePrior") ? 7 : mode.equals("otherPoint") ? 9 : 8;
     ime.onUpdateSelection(a,mode.equals("reverse")?5:a,next,next,
                          mode.equals("composing")?6:-1,mode.equals("composing")?8:-1);
    };
    boolean ok=parts.toggle(2,"Q");
    check(ok==mode.equals("coalesced") && parts.ready()==ok && field.commits==2
            && field.text.equals("abcdef字QZ") && field.start==8 && field.end==8,
            "coalesced insertion "+sdk+" "+mode);
   }
  }
 }

 static void panelOwnership() {
        for (int api : new int[]{26,36}) {
            android.os.Build.VERSION.SDK_INT=api;
            for (String reason : new String[]{"tab","back","replace","snapshot","unchanged"}) {
                WangshuIme.Panel panel = new WangshuIme.Panel();
                ChromeChecks.Connection input = new ChromeChecks.Connection("甲乙",1) {
                    public CharSequence getTextBeforeCursor(int n,int f) {
                        return text.substring(Math.max(0,start-n),start);
                    }
                    public CharSequence getTextAfterCursor(int n,int f) {
                        return text.substring(end,Math.min(end+n,text.length()));
                    }
                };
                WangshuIme service = new WangshuIme(input);
                service.personalPanel = panel;
                Object old = service.splitOwner();
                Object[] fresh = {null};
                boolean[] accepted = {false,false};
                Runnable render = () -> {
                    panel.viewGeneration += reason.equals("back") ? 2 : 1;
                    fresh[0] = service.splitOwner();
                };
                panel.dispatch(0, () -> {
                    if (reason.equals("unchanged")) {fresh[0]=old; return;}
                    if (reason.equals("snapshot")) input.extractHook=render;
                    else render.run();
                    accepted[0]=service.insert(old,"误");
                });
                panel.dispatch(panel.viewGeneration,()->accepted[1]=service.insert(fresh[0],"新"));
                check(fresh[0]!=null && !accepted[0] && accepted[1] && input.commits==1
                           && input.text.equals("甲新乙"),"personal rebuild "+api+" "+reason);
            }
        }
  for (int api : new int[]{26,36}) {
   android.os.Build.VERSION.SDK_INT=api;
   for (String op : new String[]{"whole","first","again","earlier"}) {
    for (boolean clipboard : new boolean[]{false,true}) {
     for (String event : new String[]{"control","before","snapshot","batch","selection","source","commit","nested"}) {
      boolean remove=op.equals("again")||op.equals("earlier");
      if (event.equals("selection")&&!remove || event.equals("batch")&&op.equals("whole")
              || event.equals("source")&&(!clipboard||remove)) continue;
      String label="personal ownership "+api+" "+op+" "+clipboard+" "+event;
      WangshuIme.Panel panel=new WangshuIme.Panel();
      boolean[] fired={false}, armed={false}, nested={false}, ok={false};
      class Field extends Connection {
       Field(){super("甲乙",1);}
       void change(String at) {
        if (armed[0] && !fired[0] && event.equals(at)) {
         fired[0]=true;
         if (at.equals("nested"))panel.dispatch(panel.viewGeneration,()->nested[0]=true);
         else panel.viewGeneration++;
        }
       }
       public boolean beginBatchEdit() {
        change("batch");
        return super.beginBatchEdit();
       }
       public boolean setSelection(int a, int b) {
        boolean sent=super.setSelection(a,b);
        change("selection");
        return sent;
       }
       public ExtractedText getExtractedText(ExtractedTextRequest request,int flags) {
        ExtractedText x=super.getExtractedText(request,flags);
        change("snapshot");
        change("nested");
        return x;
       }
       public CharSequence getSelectedText(int flags) {
        return start==end?null:text.substring(Math.min(start,end),Math.max(start,end));
       }
       public CharSequence getTextBeforeCursor(int n,int flags) {
        int e=Math.min(start,end);
        return text.substring(Math.max(0,e-n),e);
       }
       public CharSequence getTextAfterCursor(int n,int flags) {
        int a=Math.max(start,end);
        return text.substring(a,Math.min(text.length(),a+n));
       }
      }
      Field f=new Field();
      WangshuIme service=new WangshuIme(f);
      service.personalPanel=panel;
      Object key=service.splitOwner();
      Object bound=clipboard?service.bindClipboard(key,()->{f.change("source");return true;}):key;
      SplitSelection parts=new SplitSelection(new SplitSelection.Editor() {
       public boolean current(){return service.splitCurrent(key);}
       public SplitSelection.Snapshot read(){return service.snapshotSplit(key);}
       public boolean replace(SplitSelection.Snapshot before,int a,int b,String value,int n) {
        return service.replaceSplit(value.isEmpty()?key:bound,before,a,b,value,n);
       }
      });
      panel.split=parts;
      if(remove) {
       panel.dispatch(panel.viewGeneration,()->{if(!parts.toggle(1,"戊"))throw new AssertionError(label);});
       panel.viewGeneration++;
       if(op.equals("earlier")){
        panel.dispatch(panel.viewGeneration,()->{if(!parts.toggle(2,"己"))throw new AssertionError(label);});
        panel.viewGeneration++;
       }
      }
      String old=f.text;
      int sent=f.commits;
      long view=panel.viewGeneration;
      armed[0]=true;
      f.change("before");
      f.commitHook=()->f.change("commit");
      panel.dispatch(view,()->ok[0]=op.equals("whole")?service.insert(bound,"戊"):parts.toggle(1,"戊"));
      boolean valid=event.equals("control")||event.equals("nested");
      boolean issued=valid||event.equals("commit");
      String wanted=remove?(op.equals("earlier")?"甲己乙":"甲乙"):"甲戊乙";
      boolean right=ok[0]==valid && f.commits-sent==(issued?1:0)
              && f.text.equals(issued?wanted:old) && !nested[0] && fired[0]!=event.equals("control");
      boolean[] fresh={false};
      panel.dispatch(panel.viewGeneration,()->fresh[0]=true);
      check(right&&fresh[0],label+" writes="+(f.commits-sent)+" accepted="+ok[0]
             +" text="+f.text+" nested="+nested[0]+" fired="+fired[0]);
     }
    }
   }
  }
  WangshuIme.Panel panel=new WangshuIme.Panel();
  try {panel.dispatch(0,()->{throw new IllegalStateException("synthetic");});}
  catch(IllegalStateException expected) {}
  boolean[] fresh={false};
  panel.dispatch(0,()->fresh[0]=true);
  check(fresh[0],"personal ownership release after error");
 }
 static void anchorSelectionConflict() {
  for (boolean extend : new boolean[]{false,true}) {
   class Field extends Connection {
    int moves;
    Field(){super("abcXYZ",5);start=3;}
    @Override public boolean setSelection(int a,int b) { moves++;return super.setSelection(a,b); }
   }
   Field field=new Field();
   EditorActions actions=new WangshuIme(field).editorActions;
   check(actions.toggle(),"begin anchored selection");
   field.extractHook=()->{
    field.start=4;field.end=1;
    actions.observeDeletion(4,1,false);
   };
   boolean result=extend?actions.move(1,false):actions.toggle();
   check(!result&&field.moves==0&&field.start==4&&field.end==1&&actions.selecting,
       "new reverse anchor cancels stale "+(extend?"extension":"collapse"));
   field.extractHook=()->actions.observeDeletion(4,1,false);
   check(actions.toggle()&&!actions.selecting&&field.moves==1&&field.start==1&&field.end==1,
       "fresh exit uses new active end despite matching anchor");
   check(field.text.equals("abcXYZ")&&field.commits==0&&field.deletes==0,"selection preserves document");
  }
  Connection c=new Connection("abcXYZ",5);
  c.start=3;
  EditorActions a=new WangshuIme(c).editorActions;
  c.extractHook=()->{
   a.observeDeletion(4,1,false);
   a.observeDeletion(3,5,false);
  };
  check(!a.toggle()&&!a.selecting,"return to stale endpoints cannot enter selection");
 }

 static class ReceiptEditor extends PanelEditor {
  @Override public CharSequence getSelectedText(int flags) {
   return start==end?null:text.substring(Math.min(start,end),Math.max(start,end));
  }
  @Override public CharSequence getTextBeforeCursor(int count,int flags) {
   int point=Math.min(start,end);
   return text.substring(Math.max(0,point-count),point);
  }
  @Override public CharSequence getTextAfterCursor(int count,int flags) {
   int point=Math.max(start,end);
   return text.substring(point,Math.min(text.length(),point+count));
  }
 }
 static void deletionOriginChecks() {
  for (int api : new int[] {26,36}) {
   android.os.Build.VERSION.SDK_INT=api;
   for (String event : new String[] {"none","late","duplicate","foreign","left","range","unknown","masked"}) {
    boolean safe=event.equals("none")||event.equals("late")||event.equals("duplicate");
    for (String stage : new String[] {"timer","finish","preview","previewRead","release","batch","batchRead","back"}) {
     PanelEditor e=new ReceiptEditor();
     WangshuIme ime=new WangshuIme(e);
     BackspaceGesture g=ime.backspaceGesture;
     long token=repeat(ime);
     Runnable update=()->{
      if(event.equals("none"))return;
      int a=event.equals("late")?6:event.equals("duplicate")?5:event.equals("left")?4:
              event.equals("range")?6:event.equals("unknown")?-1:1;
      int b=event.equals("range")?5:a;
      ime.onUpdateSelection(a,b,5,5,-1,-1);
      if(event.equals("masked"))ime.onUpdateSelection(6,6,5,5,-1,-1);
      ime.onUpdateSelection(5,5,5,5,-1,-1);
     };
     boolean timer=stage.equals("timer")||stage.equals("finish")||stage.equals("back");
     if (stage.equals("timer")||stage.equals("preview"))update.run();
     if (stage.equals("finish"))e.finishHook=update;
     if (stage.equals("previewRead"))e.extractHook=update;
     if (!timer||stage.equals("back"))g.move(token,0,10,0);
     if (stage.equals("release")||stage.equals("back"))update.run();
     if (stage.equals("batch"))e.beginHook=update;
     if (stage.equals("batchRead"))e.beforeFinalRead(update);
     if (stage.equals("back"))g.move(token,0,10,100);
     if(timer)ime.keyHandler.tick();
     g.up(token,0,10,timer?100:0);
     boolean correct=safe
            ? (timer ? e.deletes==2&&e.commits==0&&e.positions==0&&e.text.equals("abcdZ")
                     : e.deletes==1&&e.commits==1&&e.positions==1&&e.text.equals("Z")&&ime.beforeCaret.hasUndo())
            : e.deletes==1&&e.commits==0&&e.positions==0&&e.text.equals("abcdeZ")
                    &&e.start==5&&e.end==5&&!ime.beforeCaret.hasUndo();
     check(correct,"repeat origin "+api+"/"+event+"/"+stage+" "+e.text+" del="+e.deletes+
            " select="+e.positions+" commit="+e.commits+" undo="+ime.beforeCaret.hasUndo());
    }
   }
   for (boolean notifyFirst : new boolean[]{false,true}) {
    for (int start : new int[] {6,5,4,1}) {
     PanelEditor e=new ReceiptEditor();
     WangshuIme ime=new WangshuIme(e);
     long token=repeat(ime);
     if(notifyFirst)ime.onUpdateSelection(6,6,5,5,-1,-1);
     ime.keyHandler.tick();
     ime.onUpdateSelection(start,start,4,4,-1,-1);
     ime.onUpdateSelection(4,4,4,4,-1,-1);
     ime.keyHandler.tick();
     ime.backspaceGesture.up(token,0,10,100);
     boolean allowed=start==5||start==4||(!notifyFirst&&start==6);
     check(e.deletes==(allowed?3:2)&&e.text.equals(allowed?"abcZ":"abcdZ"),
            "repeat coalesced "+api+"/"+notifyFirst+"/"+start+" "+e.text);
    }
   }
  }
 }
 static void panelReceiptChecks() {
  for (int api : new int[] {26,36}) {
   android.os.Build.VERSION.SDK_INT=api;
   for(boolean history : new boolean[]{false,true})for (int direction : new int[]{0,1,-1}) {
    for (String stage : new String[] {"commit","read"}) {
     for(String event : new String[]{"none","late","duplicate","origin","transient","composition"}) {
      PanelEditor e=new ReceiptEditor();
      e.text="甲乙丁";e.start=direction==-1?2:1;e.end=direction==1?2:1;
      int a=e.start,b=e.end;
      WangshuIme ime=new WangshuIme(e);
      Object field=ime.splitOwner();
      Object key=history?ime.bindClipboard(field,()->true):field;
      Runnable update=()->{
       if (event.equals("none"))return;
       if (event.equals("origin"))ime.onUpdateSelection(0,0,2,2,-1,-1);
       if (event.equals("transient"))ime.onUpdateSelection(a,b,0,0,-1,-1);
       if (event.equals("composition"))ime.onUpdateSelection(a,b,2,2,0,1);
       if (event.equals("late"))ime.onUpdateSelection(a,b,2,2,-1,-1);
       ime.onUpdateSelection(2,2,2,2,-1,-1);
      };
      if (stage.equals("commit"))e.commitHook=update;
      else e.commitHook=()->e.extractHook=update;
      boolean applied=ime.insert(key,"戊");
      boolean safe=event.equals("none")||event.equals("late")||event.equals("duplicate");
      boolean once=e.commits==1&&e.positions==0&&e.deletes==0&&e.start==2&&e.end==2
              &&e.text.equals(direction==0?"甲戊乙丁":"甲戊丁");
      boolean fresh=ime.insert(key,"己")&&e.commits==2&&e.text.equals(direction==0?"甲戊己乙丁":"甲戊己丁");
      check(once&&fresh&&safe==applied,"panel receipt "+api+"/"+history+"/"+direction+"/"+stage+
              "/"+event+" ok="+applied+" once="+once+" fresh="+fresh);
     }
    }
   }
  }
 }
 static void lateDeletionChecks() {
  for (int api:new int[]{26,36}) {
   android.os.Build.VERSION.SDK_INT=api;
   for (String event:new String[]{"late","duplicate","foreign","moved","span","unknown"}) {
    boolean valid=event.equals("late")||event.equals("duplicate");
    final class Delivered extends ReceiptEditor {
     WangshuIme app;
     @Override public boolean deleteSurroundingTextInCodePoints(int left,int right){
      boolean result=super.deleteSurroundingTextInCodePoints(left,right);
      if (deletes==1)extractHook=()->{
       int initial=event.equals("duplicate")?5:event.equals("foreign")?1:event.equals("unknown")?-1:6;
       int at=event.equals("moved")?0:5;
       app.onUpdateSelection(initial,initial,at,at,event.equals("span")?0:-1,event.equals("span")?1:-1);
       app.onUpdateSelection(5,5,5,5,-1,-1);
      };
      return result;
     }
    }
    Delivered e=new Delivered();
    WangshuIme ime=e.app=new WangshuIme(e);
    BackspaceGesture g=ime.backspaceGesture;
    long token=g.down(0,10,100);
    ime.keyHandler.tick();
    boolean active=g.phase()==BackspaceGesture.Phase.REPEATING;
    ime.keyHandler.tick();
    g.up(token,0,10,100);
    check(active==valid&&e.deletes==(valid?2:1)&&e.text.equals(valid?"abcdZ":"abcdeZ")
          &&e.commits==0&&e.positions==0,"late delete "+api+"/"+event+" active="+active+" "+e.text);
   }
   for (int prior:new int[]{1,2,3})for(boolean acknowledged:new boolean[]{false,true}) {
    for (String event:new String[]{"range","final","rangeFinal","invalidRange","invalidFinal","normal","none"}) {
     ReceiptEditor e=new ReceiptEditor();
     WangshuIme ime=new WangshuIme(e);
     BackspaceGesture g=ime.backspaceGesture;
     long token=repeat(ime);
     for(int step=1;step<prior;step++)ime.keyHandler.tick();
     int point=6-prior;
     if(acknowledged)ime.onUpdateSelection(6,6,point,point,-1,-1);
     g.move(token,0,10,0);
     boolean range=event.startsWith("range")||event.equals("invalidRange")||event.equals("normal");
     if(range)e.selectionHook=()->{
      int a=event.equals("invalidRange")?1:event.equals("normal")?point:6;
      ime.onUpdateSelection(a,a,0,point,-1,-1);
      ime.onUpdateSelection(0,point,0,point,-1,-1);
     };
     if(event.endsWith("Final")||event.equals("final")||event.equals("normal"))e.commitHook=()->{
      int source=event.equals("normal")?0:event.equals("invalidFinal")?1:6;
      ime.onUpdateSelection(source,event.equals("normal")?point:source,0,0,-1,-1);
      ime.onUpdateSelection(0,0,0,0,-1,-1);
     };
     g.up(token,0,10,0);
     boolean write=!event.equals("invalidRange")&&!(acknowledged&&event.startsWith("range"));
     boolean confirm=write&&!event.endsWith("Final")&&!(acknowledged&&event.equals("final"));
     boolean ok=e.deletes==prior&&e.positions==1&&e.commits==(write?1:0)&&e.batches==e.ends
             &&e.text.equals(write?"Z":"abcdef".substring(0,point)+"Z")&&ime.beforeCaret.hasUndo()==confirm;
     String result=" writes="+e.commits+" undo="+ime.beforeCaret.hasUndo();
     if(confirm&&ime.beforeCaret.hasUndo()){
      BeforeCaretEditor.UndoTicket ticket=ime.beforeCaret.undoTicket();
      ok &= ime.beforeCaret.undo(ticket).state==BeforeCaretEditor.State.APPLIED
             &&e.text.equals("abcdef".substring(0,point)+"Z")&&!ime.beforeCaret.hasUndo();
     }
     check(ok,"batch sequence "+api+"/"+prior+"/"+acknowledged+"/"+event+result);
    }
   }
  }
 }
    static boolean requirePosition,requireEditableDraft;
    static int opaqueCases;

    // Count attempted edits even when the host rejects them. All other
    // connection methods and the delivery sequence below stay the same.
    static final class DeliveryEditor extends PanelEditor {
        int editorActions, keys, receipts, windows;
        @Override public boolean performEditorAction(int action) {editorActions++;return false;}
        @Override public boolean sendKeyEvent(android.view.KeyEvent event) {keys++;return false;}
        @Override public ExtractedText getExtractedText(ExtractedTextRequest request,int flags) {
            ExtractedText x=super.getExtractedText(request,flags);
            if(x!=null)receipts++;
            return x;
        }
        @Override public SurroundingText getSurroundingText(int a,int b,int flags) {
            windows++;
            return super.getSurroundingText(a,b,flags);
        }
        int attempts() {
            return commits+positions+deletes+pointDeletes+finishes+compositions+editorActions+keys;
        }
        boolean untouched() {
            return attempts()==0 && text.equals("abcdefZ") && start==6 && end==6;
        }
    }

    // The legacy fixture supplies neither an opening endpoint nor a readback.
    // Preserve its direct-write expectation by default. The explicit policy
    // mode instead checks the complete no-write boundary and draft retirement.
    static boolean opaqueFixture(boolean hidden,String signal) {
        return android.os.Build.VERSION.SDK_INT==26 && hidden
                && (signal.equals("none") || signal.equals("next"));
    }

    static boolean traceOpaque(String kind,String signal,String value,DeliveryEditor e,WangshuIme ime) {
        ++opaqueCases;
        int calls=e.attempts();
        boolean currentText=e.text.equals("abcdefZ");
        boolean held=ime.heldKey().equals("x");
        boolean pinyin=ime.buffer.toString().equals("ni");
        String retired="NOT_RUN";
        boolean passed;
        if (requirePosition) {
            String expectedDraft=kind.equals("direct")?"x":"";
            String expectedPreedit=kind.equals("candidate")||kind.equals("raw")?"ni":"";
            boolean preserved=e.untouched() && e.extractions>0 && e.receipts==0 && e.windows==0
                    && ime.heldKey().equals(expectedDraft) && ime.buffer.toString().equals(expectedPreedit);
            long ticket=ime.heldTicket();
            if(kind.equals("direct") && signal.equals("none"))ime.cancelHeld();
            ime.onWindowHidden();
            ime.keyHandler.tick();
            boolean replayed=ime.insertHeld(ticket);
            boolean cleared=ime.heldKey().isEmpty() && ime.buffer.length()==0 && !replayed && e.untouched();
            retired=cleared?"PASS":"FAIL";
            passed=preserved && cleared;
        } else {
            passed=e.commits==1 && e.text.equals("abcdef"+value+"Z");
        }
        System.out.println("OBS_BOUND mode="+(requirePosition?"require-position":"legacy")
                +" api=26 kind="+kind+" signal="+signal
                +" expected="+(requirePosition?"no-write-retire":"one-write")
                +" attempts="+calls+" afterAttempts="+e.attempts()+" commits="+e.commits
                +" selections="+e.positions+" deletes="+e.deletes+" pointDeletes="+e.pointDeletes
                +" compositions="+e.compositions+" finishes="+e.finishes+" actions="+e.editorActions
                +" keys="+e.keys+" receipts="+e.receipts+" windows="+e.windows
                +" textUnchanged="+currentText+" draftHeld="+held+" preeditHeld="+pinyin
                +" retired="+retired+" result="+(passed?"PASS":"FAIL"));
        return passed;
    }

    static boolean onlyPreeditNotice(String kind,boolean hidden,String signal) {
        return android.os.Build.VERSION.SDK_INT==26 && hidden && signal.equals("duplicate")
                && (kind.equals("candidate") || kind.equals("raw"));
    }

    static void compositionDeliveryChecks() {
        int savedApi = android.os.Build.VERSION.SDK_INT;
        try {
            for (int api : new int[]{26, 36}) {
                android.os.Build.VERSION.SDK_INT = api;
                for (String kind : new String[]{"direct", "candidate", "raw", "symbol", "emoji", "favorite", "enter"}) {
                    for (boolean hidden : new boolean[]{false, true}) {
                        for (String signal : new String[]{"none", "span", "reversed", "left", "right", "anchor",
                                "unknown", "cleared", "next", "duplicate"}) {
                            String label=requirePosition && opaqueFixture(hidden,signal)
                                    ? "require-position no-write-retire "
                                    : requirePosition && onlyPreeditNotice(kind,hidden,signal)
                                    ? "require-position notice-only " : "compositionDelivery ";
                            check(compositionDelivery(kind, hidden, signal),
                                    label + api + "/" + kind + "/" + hidden + "/" + signal);
                        }
                    }
                }
                for (String event : new String[]{"same", "return", "reverse", "unknown", "conflictEcho"}) {
                    for (String when : new String[]{"press", "finish", "read"}) {
                        check(pressOrigin(event, when), "pressOrigin " + api + "/" + event + "/" + when);
                    }
                }
                for (String kind : new String[]{"emoji", "favorite", "symbol"}) {
                    for (String event : new String[]{"normal", "move", "span", "transient"}) {
                        check(panelFinal(kind, event), "panelFinal " + api + "/" + kind + "/" + event);
                    }
                    for (String signal : new String[]{"active", "transient", "moved", "same", "cleared"}) {
                        check(panelDuringLookup(kind, signal),
                                "panelLookup " + api + "/" + kind + "/" + signal);
                    }
                }
            }
        } finally {
            android.os.Build.VERSION.SDK_INT = savedApi;
        }
    }

    static boolean compositionDelivery(String kind, boolean hidden, String signal) {
        DeliveryEditor e = new DeliveryEditor();
        e.omit = hidden;
        WangshuIme ime = new WangshuIme(e);
        boolean next = signal.equals("next");
        if (next) {
            ime.onUpdateSelection(6,6,6,6,1,4);
            ime.onFinishInput();
            ime.onStartInput(new EditorInfo(), false);
        }
        Runnable input;
        String value;
        switch (kind) {
            case "direct" -> { ime.english = true; input = () -> ime.type("x"); value = "x"; }
            case "candidate" -> { ime.type("ni"); input = ime::confirmCandidate; value = "你"; }
            case "raw" -> { ime.type("ni"); input = ime::confirmRaw; value = "ni"; }
            case "enter" -> { ime.testInfo.inputType = android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE; input = ime::confirmEnter; value = "\n"; }
            default -> {
                ime.math = true;
                input = ime.capturePanelAction(kind);
                value = kind.equals("symbol") ? "α" : "🌲";
            }
        }
        boolean ordinary = next || signal.equals("none") || signal.equals("duplicate") || signal.equals("cleared");
        if (!ordinary) { e.composingStart = 1; e.composingEnd = 4; }
        switch (signal) {
            case "span" -> ime.onUpdateSelection(6,6,6,6,1,4);
            case "reversed" -> ime.onUpdateSelection(6,6,6,6,4,1);
            case "left" -> ime.onUpdateSelection(6,6,6,6,1,-1);
            case "right" -> ime.onUpdateSelection(6,6,6,6,-1,4);
            case "anchor" -> ime.preeditSelection.voiceComposition(ime.inputSession, true);
            case "duplicate" -> ime.onUpdateSelection(6,6,6,6,-1,-1);
            case "unknown", "cleared" -> {
                ime.onUpdateSelection(6,6,6,6,1,4);
                int position = signal.equals("cleared") ? -1 : 2;
                ime.onUpdateSelection(6,6,6,6,position,position);
            }
        }
        input.run();
        if (opaqueFixture(hidden,signal)) {
            boolean result=traceOpaque(kind,signal,value,e,ime);
            if (requirePosition) return result;
        }
        if (requirePosition && onlyPreeditNotice(kind,hidden,signal)) {
            // The one stationary callback was delivered before confirmation.
            // There is still no synchronous location for a candidate or raw write.
            boolean pending=e.untouched()&&e.extractions>0&&e.receipts==0&&e.windows==0
                    &&ime.buffer.toString().equals("ni")&&ime.heldKey().isEmpty();
            ime.onWindowHidden();
            boolean retired=ime.buffer.length()==0&&ime.heldKey().isEmpty()&&e.untouched();
            System.out.println("OBS_PREEDIT kind="+kind+" signal="+signal+" attempts="+e.attempts()
                    +" receipts="+e.receipts+" windows="+e.windows+" pending="+pending+" retired="+retired);
            return pending&&retired;
        }
        boolean withheld = hidden && (kind.equals("candidate") || kind.equals("raw"))
                && signal.equals("cleared");
        if (ordinary && !withheld) {
            return e.commits == 1 && e.text.equals("abcdef" + value + "Z");
        }
        return e.commits == 0 && e.text.equals("abcdefZ") && e.start == 6 && e.end == 6;
    }

    static boolean panelDuringLookup(String kind, String signal) {
        PanelEditor e = new PanelEditor();
        WangshuIme ime = new WangshuIme(e);
        ime.math = true;
        Runnable press = ime.capturePanelAction(kind);
        if (signal.equals("cleared")) {
            ime.onUpdateSelection(6,6,6,6,1,4);
            ime.onUpdateSelection(6,6,6,6,-1,-1);
        }
        boolean[] delivered = {false};
        ime.beforeAction = () -> {
            delivered[0] = true;
            if (signal.equals("moved")) {
                e.start = e.end = 5;
                ime.onUpdateSelection(6,6,5,5,-1,-1);
            } else if (signal.equals("active") || signal.equals("transient")) {
                e.composingStart = 1;
                e.composingEnd = 4;
                ime.onUpdateSelection(6,6,6,6,1,4);
                if (signal.equals("transient")) {
                    e.composingStart = e.composingEnd = -1;
                    ime.onUpdateSelection(6,6,6,6,-1,-1);
                }
            } else {
                ime.onUpdateSelection(6,6,6,6,-1,-1);
            }
        };
        press.run();
        boolean ok = signal.equals("same") || signal.equals("cleared");
        String value = kind.equals("symbol") ? "α" : "🌲";
        return delivered[0] && e.commits == (ok ? 1 : 0)
                && e.text.equals(ok ? "abcdef" + value + "Z" : "abcdefZ");
    }
    static boolean pressOrigin(String event, String when) {
        PanelEditor e = new PanelEditor();
        WangshuIme ime = new WangshuIme(e);
        EditorActions a = ime.editorActions;
        EditorActions.Press press = a.capturePress(a.captureTarget(), true, () -> true);
        if (press == null) return false;
        Runnable report = () -> {
            int from = switch (event) {
                case "same" -> 6;
                case "unknown" -> -1;
                default -> 5;
            };
            ime.onUpdateSelection(from, event.equals("reverse") ? 4 : from, 6, 6, -1, -1);
            if (event.equals("conflictEcho")) ime.onUpdateSelection(6, 6, 6, 6, -1, -1);
        };
        if (when.equals("press")) report.run();
        if (when.equals("finish")) e.finishHook = report;
        if (when.equals("read")) e.extractHook = report;
        boolean result = a.deleteDetails(false, null, -1, press, () -> true).accepted;
        return event.equals("same") ? result && e.deletes == 1 && e.text.equals("abcdeZ")
                : !result && e.deletes == 0 && e.text.equals("abcdefZ");
    }

    static boolean panelFinal(String kind, String event) {
        int[] calls = {0};
        int target = 0;
        for (int step = 0; step < 2; step++) {
            PanelEditor e = new PanelEditor();
            WangshuIme ime = new WangshuIme(e);
            ime.math = true;
            Runnable input = ime.capturePanelAction(kind);
            calls[0] = 0;
            int point = target;
            boolean[] reached = {false};
            ime.nextInfo = new java.util.function.Supplier<EditorInfo>() {
                public EditorInfo get() {
                    if (++calls[0] == point) {
                        reached[0] = true;
                        if (event.equals("move")) {
                            e.start = e.end = 4;
                            ime.onUpdateSelection(6,6,4,4,-1,-1);
                        } else if (!event.equals("normal")) {
                            e.composingStart = 1;
                            e.composingEnd = 4;
                            ime.onUpdateSelection(6,6,6,6,1,4);
                            if (event.equals("transient")) {
                                e.composingStart = e.composingEnd = -1;
                                ime.onUpdateSelection(6,6,6,6,-1,-1);
                            }
                        }
                    } else {
                        ime.nextInfo = this;
                    }
                    return ime.testInfo;
                }
            };
            e.commitHook = () -> ime.nextInfo = null;
            input.run();
            if (step == 0) {
                target = calls[0];
                if (target == 0 || e.commits != 1) return false;
            } else {
                if (!reached[0]) return false;
                return event.equals("normal") ? e.commits == 1 : e.commits == 0 && e.text.equals("abcdefZ");
            }
        }
        return false;
    }

    static void firstBackspaceAfterTyping() {
        for (String input : new String[]{"x","xy","xyz"}) {
            for (String moment : new String[]{"down","read","finish"}) {
                for (String signal : new String[]{"combined","last","duplicate","bad","badGood",
                        "goodBad","repeated","changed","composition","moveBack"}) {
                    PanelEditor e = new PanelEditor();
                    WangshuIme ime = new WangshuIme(e);
                    ime.english = true;
                    ime.type(input);
                    int caret = 6 + input.length();
                    if (!e.text.equals("abcdef" + input + "Z") || e.start != caret) {
                        throw new AssertionError("typing fixture");
                    }
                    long token = ime.backspaceGesture.down(0,10,10);
                    boolean[] fired = {false};
                    Runnable signalNow = () -> {
                        fired[0] = true;
                        int origin = switch (signal) {
                            case "bad", "badGood" -> 4;
                            case "duplicate" -> caret;
                            case "last" -> caret - 1;
                            default -> 6;
                        };
                        if (signal.equals("changed")) e.text = "q" + e.text.substring(1);
                        if (signal.equals("moveBack")) ime.onUpdateSelection(caret,caret,3,3,-1,-1);
                        boolean comp = signal.equals("composition");
                        ime.onUpdateSelection(origin,origin,caret,caret,comp?1:-1,comp?4:-1);
                        if (signal.equals("goodBad")) ime.onUpdateSelection(4,4,caret,caret,-1,-1);
                        if (signal.equals("badGood") || signal.equals("repeated"))
                            ime.onUpdateSelection(6,6,caret,caret,-1,-1);
                    };
                    if (moment.equals("down")) signalNow.run();
                    if (moment.equals("read")) e.extractHook = signalNow;
                    if (moment.equals("finish")) e.finishHook = signalNow;
                    ime.backspaceGesture.up(token,0,10,10);
                    boolean ok = signal.equals("combined") || signal.equals("last") || signal.equals("duplicate");
                    String prefix = signal.equals("changed") ? "qbcdef" : "abcdef";
                    String expected = prefix + (ok ? input.substring(0,input.length()-1) : input) + "Z";
                    check(fired[0] && e.deletes == (ok ? 1 : 0) && e.text.equals(expected)
                            && e.start == (ok ? caret-1 : caret) && e.start==e.end,
                            "firstBackspace " + input.length() + "/" + moment + "/" + signal);
                }
            }
        }
    }

 static final class OpeningEditor extends PanelEditor {
    int requests;
    boolean supported;
    boolean correctFlags = true;
    boolean throwing;
    OpeningEditor() { omit = true; }

    @Override public boolean requestCursorUpdates(int mode, int filter) {
        ++requests;
        correctFlags &= mode == InputConnection.CURSOR_UPDATE_IMMEDIATE
                && filter == InputConnection.CURSOR_UPDATE_FILTER_INSERTION_MARKER;
        if (throwing) throw new UnsupportedOperationException();
        return supported;
    }
 }

 static void openingSelectionChecks() {
    int saved = android.os.Build.VERSION.SDK_INT;
    try {
        android.os.Build.VERSION.SDK_INT = 36;
        for (String evidence : new String[]{"initial","notice","anchor"}) {
            for (String target : new String[]{"caret","forward","reverse"}) {
                for (String kind : new String[]{"text","key","number","enter","candidate","raw",
                        "symbol","emoji","favorite"}) {
                    for (String event : new String[]{"same","different","back"}) {
                        check(openingSelection(evidence,target,kind,event),
                                "opening "+evidence+"/"+target+"/"+kind+"/"+event);
                    }
                }
            }
        }
        for (String mode : new String[]{"password","sensitive","oldApi","partial","unknown",
                "unsupported","thrown","renew","nullType"}) {
            OpeningEditor e = new OpeningEditor();
            WangshuIme ime = new WangshuIme(e);
            e.requests = 0;
            e.supported = !mode.equals("unsupported");
            e.throwing = mode.equals("thrown");
            android.os.Build.VERSION.SDK_INT = mode.equals("oldApi") ? 32 : 36;
            if (mode.equals("password")) ime.testInfo.inputType = android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD;
            if (mode.equals("sensitive")) ime.testInfo.imeOptions = EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            if (mode.equals("partial")) ime.testInfo.initialSelStart = 6;
            if (mode.equals("nullType")) ime.testInfo.inputType = 0;
            ime.onStartInput(ime.testInfo,false);
            boolean requested = mode.equals("unknown") || mode.equals("unsupported")
                    || mode.equals("thrown") || mode.equals("renew");
            check(e.requests == (requested ? 1 : 0) && e.correctFlags,
                    "opening cursor request scope "+mode);
            if (mode.equals("renew")) {
                ime.preeditSelection.writeAnchor(2,5);
                ime.onFinishInput();
                ime.onStartInput(ime.testInfo,false);
                check(!ime.preeditSelection.repeatedPosition(2,5),"opening hint cannot cross a field");
            }
            if (mode.equals("unsupported") || mode.equals("thrown")) {
                ime.preeditSelection.writeAnchor(2,5);
                check(!ime.preeditSelection.repeatedPosition(2,5),"failed request cannot seed "+mode);
            }
        }
        PreeditSelection state = new PreeditSelection();
        state.reset(-1,-1);
        state.requestOpeningPosition();
        long before = state.writeRevision();
        state.writeAnchor(5,2);
        check(before != state.writeRevision() && state.repeatedPosition(5,2)
                && !state.repeatedPosition(2,5) && state.expect(1) == null,
                "a first anchor retires the current action without creating a deletion origin");
        state.reset(-1,-1);
        state.requestOpeningPosition();
        state.writeAnchor(2,5);
        state.writeAnchor(6,6);
        check(!state.repeatedPosition(2,5) && !state.repeatedPosition(6,6),
                "contradictory anchors retire the opening hint");
    } finally {
        android.os.Build.VERSION.SDK_INT = saved;
    }
 }

 static boolean openingSelection(String evidence,String target,String kind,String event) {
    OpeningEditor e = new OpeningEditor();
    boolean range = !target.equals("caret");
    if (range) {
        e.start = target.equals("reverse") ? 5 : 2;
        e.end = target.equals("reverse") ? 2 : 5;
    }
    WangshuIme ime = new WangshuIme(e);
    // The editor never supplies extracted text. Vary the initial endpoints independently.
    e.requests = 0;
    e.supported = evidence.equals("anchor");
    if (evidence.equals("initial")) {
        ime.testInfo.initialSelStart = e.start;
        ime.testInfo.initialSelEnd = e.end;
    }
    ime.onStartInput(ime.testInfo,false);
    if (evidence.equals("notice")) ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
    if (evidence.equals("anchor")) ime.preeditSelection.writeAnchor(e.start,e.end);
    Runnable action;
    String value;
    switch (kind) {
        case "key" -> { ime.english=true; action=ime.captureKey(0); value="a"; }
        case "text" -> { ime.english=true; action=()->ime.type("x"); value="x"; }
        case "number" -> { ime.numbers=true; action=()->ime.type("8"); value="8"; }
        case "candidate" -> { ime.type("ni"); action=ime::confirmCandidate; value="你"; }
        case "raw" -> { ime.type("ni"); action=ime::confirmRaw; value="ni"; }
        case "enter" -> {
            ime.testInfo.inputType = android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
            action=ime::confirmEnter;
            value="\n";
        }
        default -> {
            ime.math=true;
            action=ime.capturePanelAction(kind);
            value=kind.equals("symbol") ? "α" : "🌲";
        }
    }
    boolean[] fired={false};
    ime.connectionHook = () -> {
        fired[0]=true;
        int a=e.start, b=e.end;
        if (event.equals("same")) {
            ime.onUpdateSelection(a,b,a,b,-1,-1);
        } else {
            e.start = range ? 6 : 2;
            e.end = range ? 6 : 5;
            ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
            if (event.equals("back")) {
                int from=e.start, to=e.end;
                e.start=a;
                e.end=b;
                ime.onUpdateSelection(from,to,a,b,-1,-1);
            }
        }
    };
    action.run();
    boolean accept=event.equals("same");
    String expected=accept ? (range ? "ab"+value+"fZ" : "abcdef"+value+"Z") : "abcdefZ";
    return fired[0] && e.correctFlags && e.requests==(evidence.equals("initial") ? 0 : 1)
            && e.commits==(accept?1:0) && e.text.equals(expected);
 }

 static final String[] guardedKinds = {"text","key","number","enter","candidate","raw",
         "symbol","emoji","favorite","hard","hardEnter"};

 static Runnable sendAction(WangshuIme ime,String kind) {
    switch (kind) {
        case "key": ime.english = true; return ime.captureKey(0);
        case "text": ime.english = true; return () -> ime.type("x");
        case "hard": ime.english = true; return () -> ime.hardware('x');
        case "number": ime.numbers=true; return () -> ime.type("8");
        case "candidate": return ime::confirmCandidate;
        case "raw": return ime::confirmRaw;
        case "enter":
        case "hardEnter":
            ime.testInfo.inputType = android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
            if (kind.equals("enter")) return ime::confirmEnter;
            return () -> ime.onKeyDown(android.view.KeyEvent.KEYCODE_ENTER,new android.view.KeyEvent(0));
        default: ime.math = true; return ime.capturePanelAction(kind);
    }
 }

 static String guardedText(String kind) {
    return switch(kind) {
        case "key" -> "a";
        case "text","hard" -> "x";
        case "number" -> "8";
        case "candidate" -> "你";
        case "raw" -> "ni";
        case "enter","hardEnter" -> "\n";
        case "symbol" -> "α";
        default -> "🌲";
    };
 }

 static void reopen(WangshuIme ime, String flow, EditorInfo hint) {
    switch(flow) {
        case "hide":ime.onWindowHidden();ime.onStartInputView(hint,false);break;
        case "window":ime.onWindowHidden();ime.onWindowShown();break;
        case "view":ime.onFinishInputView(false);ime.onStartInputView(hint,true);break;
        case "focus":ime.onViewClicked(true);break;
        case "both":ime.onWindowHidden();ime.onWindowShown();ime.onStartInputView(hint,true);break;
    }
 }
 static void reopenedPositionChecks(){
    int old = android.os.Build.VERSION.SDK_INT;
    try {
        android.os.Build.VERSION.SDK_INT=36;
        for(String flow:new String[]{"hide","view","window","both","focus"}) {
            for(String kind:guardedKinds)for(boolean omit:new boolean[]{true,false})
                    for(String event:new String[]{"stable","move","back","other","retired"}) {
                PanelEditor field=new PanelEditor();
                field.omit=omit;
                WangshuIme ime=new WangshuIme(field);
                EditorInfo info=ime.testInfo;
                info.packageName=omit?"org.wangshu.ime.typingpreview":"org.wangshu.ime";
                String key=VoiceEditChannel.open(info);
                String other=VoiceEditChannel.open(new EditorInfo());
                if(!omit)info.initialSelStart=info.initialSelEnd=6;
                ime.onStartInput(info,false);
                reopen(ime,flow,info);
                if(kind.equals("raw")||kind.equals("candidate"))ime.type("ni");
                Runnable action=sendAction(ime,kind);
                boolean[] seen={false};
                field.commitHook=()->VoiceEditChannel.fieldChanged(key);
                ime.connectionHook=()->{
                    seen[0]=true;
                    if(event.equals("move")||event.equals("back")){
                        field.start=2;field.end=5;VoiceEditChannel.fieldChanged(key);
                        if(event.equals("back")){
                            field.start=field.end=6;VoiceEditChannel.fieldChanged(key);
                        }
                    }
                    if(event.equals("other"))VoiceEditChannel.fieldChanged(other);
                    if(event.equals("retired"))VoiceEditChannel.retireField(key);
                };
                action.run();
                boolean valid=event.equals("stable")||event.equals("other");
                boolean ok=seen[0]&&field.commits==(valid?1:0)
                        &&field.text.equals(valid?"abcdef"+guardedText(kind)+"Z":"abcdefZ");
                check(ok,"reopenLocal "+flow+"/"+event+"/"+kind+"/"+omit);
                VoiceEditChannel.retireField(key);VoiceEditChannel.retireField(other);
            }
            for(String kind:guardedKinds)for(String target:new String[]{"caret","forward","reverse"})
                    for(String event:new String[]{"stationary","moved","back","no-proof"}) {
                OpeningEditor field=new OpeningEditor();
                WangshuIme ime=new WangshuIme(field);
                EditorInfo info=ime.testInfo;
                info.initialSelStart=info.initialSelEnd=0; // stale on reopen
                ime.onStartInput(info,false);
                field.requests=0;
                field.supported=!event.equals("no-proof");
                if(!target.equals("caret")){
                    field.start=target.equals("reverse")?5:2;field.end=target.equals("reverse")?2:5;
                }
                reopen(ime,flow,info);
                if(field.requests==1&&field.supported)ime.preeditSelection.writeAnchor(field.start,field.end);
                if(kind.equals("candidate")||kind.equals("raw"))ime.type("ni");
                Runnable send=sendAction(ime,kind);
                int a=field.start,b=field.end;
                ime.connectionHook=()->{
                    if(event.equals("moved")||event.equals("back")){
                        field.start=field.end=1;
                        ime.onUpdateSelection(1,1,1,1,-1,-1);
                        if(event.equals("back")){
                            field.start=a;field.end=b;
                            ime.onUpdateSelection(1,1,a,b,-1,-1);
                        }
                    }else ime.onUpdateSelection(a,b,a,b,-1,-1);
                };
                send.run();
                boolean good=event.equals("stationary");
                String value=guardedText(kind);
                String expected=good?(target.equals("caret")?"abcdef"+value+"Z":"ab"+value+"fZ"):"abcdefZ";
                boolean content=field.text.equals(expected)&&field.commits==(good?1:0);
                check(content,"reopenExternal "+flow+"/"+event+"/"+kind+"/"+target);
                check(field.requests==1&&field.correctFlags,"reopenMetadata "+flow+"/"+event+"/"+kind+"/"+target);
            }
        }
    } finally {android.os.Build.VERSION.SDK_INT=old;}
 }
 static final class QueuedEditor extends PanelEditor implements VoiceEditChannel.Writer {
    Runnable queued;
    int ordinary, sent, direct, delay;
    String key;
    boolean reject;
    public boolean commitText(CharSequence value,int cursor){
        ordinary++;
        if (ordinary==delay) {
            sent++;
            queued=()->write(value.toString());
            return true;
        }
        return write(value.toString());
    }
    boolean write(String value){
        if(reject)return false;
        boolean done=super.commitText(value,1);
        if(done)VoiceEditChannel.fieldChanged(key);
        return done;
    }
    public boolean acceptsTyping(){return true;}
    public boolean typeHere(String value){direct++;return write(value);}
    public boolean replace(String original,int a,int b,int from,int to,String text,int after,java.util.function.BooleanSupplier current){
        throw new AssertionError("not a voice or selection edit");
    }
    public java.util.function.BooleanSupplier observePrefix(String expected){
        int n=commits;
        return ()->commits==n+1&&start==end&&end==6+expected.length()&&text.equals("abcdef"+expected+"Z");
    }
 }
 static void delayedChecks(){
    for(boolean omit:new boolean[]{false,true})for(String test:new String[]{"plain","prefix","suffix","reject","symbol","emoji"}){
        QueuedEditor e=new QueuedEditor();
        e.omit=omit;
        WangshuIme ime=new WangshuIme(e);
        EditorInfo info=ime.testInfo;
        info.packageName=omit?"org.wangshu.ime.typingpreview":"org.wangshu.ime";
        e.key=VoiceEditChannel.open(info);
        VoiceEditChannel.attach(e.key,e);
        if(!omit)info.initialSelStart=info.initialSelEnd=6;
        ime.onStartInput(info,false);
        e.delay=test.equals("suffix")?2:1;
        e.reject=test.equals("reject");
        boolean two=test.equals("prefix")||test.equals("suffix");
        if(two){ime.type("ni");ime.typePunctuation(',');}
        else sendAction(ime,e.reject?"text":test.equals("plain")?"key":test).run();
        String immediate=e.text;
        e.start=2;e.end=5;VoiceEditChannel.fieldChanged(e.key);
        if(e.queued!=null)e.queued.run();
        String wanted=e.reject?"abcdefZ":two?"abcdef你，Z":"abcdef"+guardedText(test.equals("plain")?"key":test)+"Z";
        System.out.println("QUEUE "+test+"/"+omit+" immediate="+immediate+" after="+e.text+" sent="+e.sent+" direct="+e.direct);
        check(wanted.equals(immediate)&&wanted.equals(e.text)&&e.ordinary==0&&e.direct==(two?2:1)
                &&e.commits==(two?2:e.reject?0:1),"delivery "+test+"/"+omit);
        VoiceEditChannel.retireField(e.key);
    }
 }
 static void localSuffixChecks() {
    for (boolean command : new boolean[]{false,true})
    for (boolean hidden : new boolean[]{false,true})
    for (String mode : new String[]{"stable","other","moved","back","late","retired","unattached"}) {
        PanelEditor e = new PanelEditor();
        e.omit=hidden;
        WangshuIme ime = new WangshuIme(e);
        EditorInfo info=ime.testInfo;
        info.packageName=hidden?"org.wangshu.ime.typingpreview":"org.wangshu.ime";
        String id=VoiceEditChannel.open(info);
        String other=VoiceEditChannel.open(new EditorInfo());
        if (!hidden) info.initialSelStart=info.initialSelEnd=6;
        String value=command?"ni":"你";
        int[] changes={0};
        if (!mode.equals("unattached")) VoiceEditChannel.attach(id,new VoiceEditChannel.Writer(){
            public boolean replace(String expected,int a,int b,int from,int to,String v,int after,
                                   java.util.function.BooleanSupplier current){
                throw new AssertionError("not an edit");
            }
            public java.util.function.BooleanSupplier observePrefix(String text) {
                return ()->text.equals(value)&&changes[0]==1&&e.start==e.end
                        &&e.end==6+value.length()&&e.text.equals("abcdef"+value+"Z");
            }
        });
        ime.onStartInput(info,false);
        ime.type("ni");
        Runnable move=()->{
            e.start=2;e.end=5;changes[0]++;VoiceEditChannel.fieldChanged(id);
            if(mode.equals("back")){
                e.start=e.end=6+value.length();changes[0]++;VoiceEditChannel.fieldChanged(id);
            }
        };
        e.commitHook=()->{
            changes[0]++;VoiceEditChannel.fieldChanged(id);
            switch(mode) {
                case "moved","back":move.run();break;
                case "late":ime.connectionHook=move;break;
                case "retired":VoiceEditChannel.retireField(id);break;
                case "other":VoiceEditChannel.fieldChanged(other);break;
            }
        };
        if(command)ime.type("\\");else ime.typePunctuation(',');
        boolean accept=mode.equals("stable")||mode.equals("other");
        String wanted="abcdef"+value+(accept&&!command?"，":"")+"Z";
        boolean ok=e.text.equals(wanted)&&e.commits==(accept&&!command?2:1)
                &&ime.buffer.toString().equals(command&&accept?"\\":"")
                &&changes[0]==(mode.equals("back")?3:(mode.equals("moved")||mode.equals("late"))?2:1);
        System.out.println("SUFFIX_LOCAL "+command+"/"+hidden+"/"+mode+" actual="+e.text+" commits="+e.commits+" pending="+ime.buffer+" expected="+wanted);
        check(ok,"local suffix "+command+"/"+hidden+"/"+mode);
        VoiceEditChannel.retireField(id);
        VoiceEditChannel.retireField(other);
    }
 }
 static void localGuardChecks() {
    for (String kind:guardedKinds) for (boolean hidden:new boolean[]{false,true})
        for (String mode:new String[]{"normal","moved","back","other","retired"}) {
            PanelEditor e = new PanelEditor();
            e.omit=hidden;
            WangshuIme ime = new WangshuIme(e);
            EditorInfo info=ime.testInfo;
            info.packageName = hidden ? "org.wangshu.ime.typingpreview" : "org.wangshu.ime";
            String id=VoiceEditChannel.open(info);
            String other=VoiceEditChannel.open(new EditorInfo());
            if (!hidden) info.initialSelStart=info.initialSelEnd=6;
            ime.onStartInput(info,false);
            if (kind.equals("candidate") || kind.equals("raw")) ime.type("ni");
            Runnable active=sendAction(ime,kind);
            boolean[] fired={false};
            e.commitHook=()->VoiceEditChannel.fieldChanged(id);
            ime.connectionHook=()->{
                fired[0]=true;
                switch(mode) {
                    case "retired": VoiceEditChannel.retireField(id); break;
                    case "other": VoiceEditChannel.fieldChanged(other); break;
                    case "moved":
                    case "back":
                        e.start=2; e.end=5; VoiceEditChannel.fieldChanged(id);
                        if(mode.equals("back")){
                            e.start=e.end=6;
                            VoiceEditChannel.fieldChanged(id);
                        }
                        break;
                }
            };
            active.run();
            boolean accept = mode.equals("normal") || mode.equals("other");
            boolean safe=fired[0] && e.commits==(accept?1:0)
                    && e.text.equals(accept?"abcdef"+guardedText(kind)+"Z":"abcdefZ");
            check(safe,"local revision "+kind+"/"+hidden+"/"+mode);
            VoiceEditChannel.retireField(id);
            VoiceEditChannel.retireField(other);
        }

    for(String kind:new String[]{"hard","hardEnter"}) for(String event:new String[]{"same","move","span","back"}){
        PanelEditor e = new PanelEditor();
        WangshuIme ime=new WangshuIme(e);
        Runnable action=sendAction(ime,kind);
        boolean[] hit={false};
        ime.connectionHook=()->{
            hit[0]=true;
            if(event.equals("span")){
                ime.onUpdateSelection(6,6,6,6,2,5);
                ime.onUpdateSelection(6,6,6,6,-1,-1);
            }else if(event.equals("same")){
                ime.onUpdateSelection(6,6,6,6,-1,-1);
            }else{
                e.start=2; e.end=5;
                ime.onUpdateSelection(6,6,2,5,-1,-1);
                if(event.equals("back")){
                    e.start=e.end=6;
                    ime.onUpdateSelection(2,5,6,6,-1,-1);
                }
            }
        };
        action.run();
        boolean normal=event.equals("same");
        boolean first=hit[0]&&e.commits==(normal?1:0)&&e.text.equals(normal?"abcdef"+guardedText(kind)+"Z":"abcdefZ");
        if(!normal)action.run();
        String expected=event.equals("move")?"ab"+guardedText(kind)+"fZ":"abcdef"+guardedText(kind)+"Z";
        check(first&&e.commits==1&&e.text.equals(expected),"hardware "+kind+"/"+event);
    }

    for (String kind:guardedKinds) for(String selection:new String[]{"same","range","reverse"}){
        PanelEditor e = new PanelEditor();
        e.omit=true;
        if (!selection.equals("same")){
            e.start=selection.equals("range")?2:5;
            e.end=selection.equals("range")?5:2;
        }
        WangshuIme ime=new WangshuIme(e);
        if (kind.equals("candidate") || kind.equals("raw")) ime.type("ni");
        Runnable active=sendAction(ime,kind);
        long generation=ime.shownGeneration;
        ime.connectionHook=()->ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
        active.run();
        if(kind.equals("candidate"))ime.staleCandidate(generation);
        boolean safe=e.commits==0&&e.text.equals("abcdefZ");
        Runnable retry=sendAction(ime,kind);
        ime.connectionHook=()->ime.onUpdateSelection(e.start,e.end,e.start,e.end,-1,-1);
        retry.run();
        check(safe&&e.commits==1&&e.text.equals(selection.equals("same")
                ?"abcdef"+guardedText(kind)+"Z":"ab"+guardedText(kind)+"fZ"),"manual retry "+kind+"/"+selection);
    }

    PanelEditor e=new PanelEditor();
    WangshuIme ime=new WangshuIme(e);
    ime.english=true;
    ime.type("x");
    ime.connectionHook=()->{e.start=2;e.end=5;ime.onUpdateSelection(2,5,2,5,-1,-1);};
    ime.type("y");
    boolean stopped=e.text.equals("abcdefxZ")&&e.commits==1;
    ime.type("y");
    ime.connectionHook=()->ime.onUpdateSelection(2,5,3,3,-1,-1);
    ime.type("z");
    check(stopped&&e.commits==3&&e.text.equals("abyzfxZ"),"discard superseded insertion path after stationary notice");
 }
 // Feed the real service an opaque host and then allow only numeric
 // selection receipts. An editor ignoring hints may return a long sequence.
 // Neither composing nor candidate lookup should duplicate that content.
 static final class PositionFallbackChecks {
    static final class Field extends PanelEditor {
        int reads, windows;
        boolean available = true, primary;
        Runnable beforeWindow, beforeReply;
        String malformed = "";

        public boolean requestCursorUpdates(int mode, int filter) { return false; }

        public SurroundingText getSurroundingText(int a,int b,int flags) {
            if (a!=0 || b!=0 || flags!=0) throw new AssertionError("unexpected window");
            ++windows;
            if (beforeWindow!=null) {
                Runnable action=beforeWindow;
                beforeWindow=null;
                action.run();
            }
            return primary ? super.getSurroundingText(0,0,0) : null;
        }

        public ExtractedText getExtractedText(ExtractedTextRequest request,int flags) {
            if (request.hintMaxChars!=2) return null; // no whole-document snapshot
            if (request.hintMaxLines!=1 || flags!=0) throw new AssertionError("unexpected position request");
            ++reads;
            ExtractedText x=new ExtractedText();
            x.text=new CharSequence() {
                public int length(){return 2048;}
                public char charAt(int offset){throw new AssertionError("text read");}
                public CharSequence subSequence(int start,int end){throw new AssertionError("text copied");}
                public String toString(){throw new AssertionError("text retained");}
            };
            x.startOffset=1;
            x.partialStartOffset=-1;
            x.selectionStart=start-1;
            x.selectionEnd=end-1;
            switch(malformed) {
                case "partial" -> x.partialStartOffset=0;
                case "offset" -> x.startOffset=-1;
                case "overflow" -> x.startOffset=Integer.MAX_VALUE;
                case "negative" -> x.selectionStart=-1;
                case "outside" -> x.selectionEnd=2049;
                case "absent" -> x.text=null;
                case "error" -> throw new UnsupportedOperationException();
            }
            if(beforeReply!=null) {
                Runnable action=beforeReply;
                beforeReply=null;
                action.run();
            }
            return available?x:null;
        }
    }

    static void open(WangshuIme ime) {
        ime.onStartInput(ime.testInfo,false);
        ime.onStartInputView(ime.testInfo,false);
        for (Runnable r : new java.util.ArrayList<>(ime.keyHandler.posts)) {
            ime.keyHandler.posts.remove(r);
            r.run();
        }
    }

    static void paired(int sdk,String kind,int a,int b,boolean moved) {
        Field e=new Field();
        e.start=a;
        e.end=b;
        WangshuIme ime=new WangshuIme(e);
        if (kind.equals("enter") || kind.equals("hardEnter"))
            ime.testInfo.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
        open(ime);
        if (kind.equals("candidate") || kind.equals("raw")) ime.type("ni");
        Runnable send=sendAction(ime,kind);
        if (moved) ime.connectionHook=()->e.start=e.end=1;
        send.run();
        String expected=moved?"abcdefZ":(a==b?"abcdef":"ab")+guardedText(kind)+(a==b?"Z":"fZ");
        check(e.commits==(moved?0:1) && e.text.equals(expected) && e.reads==2 && e.deletes==0
                && ime.heldKey().isEmpty(),
                "position receipt "+sdk+"/"+kind+"/"+a+"/"+b+"/"+moved+" commits="+e.commits+" reads="+e.reads);
    }

    static void limited(String event) {
        Field e=new Field();
        WangshuIme ime=new WangshuIme(e);
        switch(event) {
            case "private" -> ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "password" -> ime.testInfo.inputType=129;
            case "mask" -> e.beforeWindow=()->ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "switch" -> e.beforeWindow=()->ime.connection=new Field();
            case "hidden" -> e.beforeWindow=ime::onWindowHidden;
            case "compose" -> e.beforeWindow=()->ime.onUpdateSelection(6,6,6,6,2,5);
            case "primary" -> e.primary=true;
        }
        open(ime);
        check(e.reads==0 && ime.heldKey().isEmpty(),"position privacy "+event);
    }

    static void failClosed(String event) {
        Field e=new Field();
        WangshuIme ime=new WangshuIme(e);
        open(ime);
        Field other=new Field();
        switch(event) {
            case "private" -> e.beforeReply=()->ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "switch" -> e.beforeReply=()->ime.connection=other;
            case "hidden" -> e.beforeReply=ime::onWindowHidden;
            case "compose" -> e.beforeReply=()->ime.onUpdateSelection(6,6,6,6,2,5);
            case "move" -> e.beforeReply=()->ime.onUpdateSelection(6,6,2,5,-1,-1);
            case "nested" -> e.beforeReply=()->ime.type("b");
            default -> e.malformed=event;
        }
        ime.english=true;
        ime.type("x");
        boolean nested=event.equals("nested");
        check(e.reads==2 && e.commits==(nested?1:0) && e.text.equals(nested?"abcdefxZ":"abcdefZ")
                && other.commits==0 && e.deletes==0,"position reentry "+event);
    }

    static void staleAction(String event) {
        Field e=new Field(), other=new Field();
        e.available=false;
        WangshuIme ime=new WangshuIme(e);
        open(ime);
        ime.english=true;
        ime.type("a");
        Runnable old=ime.boundDraft();
        e.available=true;
        switch(event) {
            case "connection" -> {
                ime.connection=other;
                old.run();
                ime.connection=e;
            }
            case "field" -> {
                ime.testInfo.fieldId++;
                old.run();
                ime.testInfo.fieldId--;
            }
            case "type" -> {
                ime.testInfo.inputType=129;
                old.run();
                ime.testInfo.inputType=1;
            }
            case "notice" -> {
                ime.connection=other;
                ime.onUpdateSelection(6,6,6,6,-1,-1);
                ime.connection=e;
            }
            case "composition" -> {
                ime.onUpdateSelection(6,6,6,6,1,5);
                ime.onUpdateSelection(6,6,6,6,-1,-1);
            }
            case "generation" -> ime.type("b");
            case "renew" -> {
                Runnable elapsed=ime.keyHandler.pending.get(0);
                ime.type("b");
                ime.confirmSpace();
                ime.typePunctuation(',');
                elapsed.run();
            }
            case "reentry" -> e.beforeReply=()->ime.onStartInput(ime.testInfo,true);
            case "afterPress" -> e.beforeReply=()->ime.onUpdateSelection(6,6,6,6,-1,-1);
            case "knownCaret" -> { e.start=e.end=3; ime.onUpdateSelection(6,6,3,3,-1,-1); }
        }
        old.run();
        boolean sent=event.equals("knownCaret");
        boolean renewal=event.equals("generation") || event.equals("renew");
        boolean interrupted=event.equals("afterPress");
        String renewedText=event.equals("renew")?"ab ,":"ab";
        boolean retained=(renewal?renewedText:interrupted?"a":"").equals(ime.heldKey());
        boolean safe=e.commits==(sent?1:0) && e.text.equals(sent?"abcadefZ":"abcdefZ")
                && e.deletes==0 && other.commits==0 && other.deletes==0;
        if(renewal || interrupted)ime.boundDraft().run();
        int writes=sent || renewal || interrupted ?1:0;
        check(safe && retained && e.commits==writes && other.commits==0
                && ime.heldKey().isEmpty() && (!renewal || e.text.equals("abcdef"+renewedText+"Z")),
                "draft bound action "+event+" retained="+retained+" safe="+safe+" writes="+e.commits);
    }

    static void blindStart(int sdk,String kind,boolean moved,boolean restarted) {
        Field e=new Field();
        e.available=false;
        WangshuIme ime=new WangshuIme(e);
        if(restarted){
            ime.onUpdateSelection(6,6,6,6,1,4);
            ime.onFinishInput();
            ime.onStartInput(new EditorInfo(),false);
        }
        if(kind.equals("candidate") || kind.equals("raw")) ime.type("ni");
        Runnable press=sendAction(ime,kind);
        if(moved) ime.connectionHook=()->{e.start=2;e.end=5;};
        press.run();
        String kept=switch(kind){
            case "text","hard","key","number" -> guardedText(kind);
            default -> "";
        };
        check(e.commits==0 && e.deletes==0 && e.text.equals("abcdefZ") && ime.heldKey().equals(kept),
                "opaque startup "+sdk+"/"+kind+"/"+moved+"/"+restarted
                +" commits="+e.commits+" held="+ime.heldKey().length());
    }

    static void held(String event) {
        Field e=new Field(), other=new Field();
        e.available=false;
        WangshuIme ime=new WangshuIme(e);
        open(ime);
        ime.english=true;
        ime.type("x");
        long stale=ime.heldTicket();
        ime.type("y");
        long ticket=ime.heldTicket();
        boolean staged=e.commits==0 && "xy".equals(ime.heldKey()) && e.reads==1
                && !ime.insertHeld(stale) && ticket!=stale;
        e.available=true;
        switch(event) {
            case "blind" -> e.available=false;
            case "range" -> e.end=2;
            case "caretdrift" -> e.beforeReply=()->e.start=e.end=3;
            case "switch" -> e.beforeReply=()->ime.connection=other;
            case "swapBack" -> {
                ime.connection=other;
                ime.onViewClicked(false);
                ime.connection=e;
            }
            case "lost" -> e.beforeReply=()->e.beforeReply=()->e.available=false;
            case "hide" -> ime.onWindowHidden();
            case "orientation" -> {
                ime.onFinishInputView(false);
                ime.onStartInputView(ime.testInfo,true);
            }
            case "viewRestart" -> ime.onStartInputView(ime.testInfo,true);
            case "sameWindow" -> {
                ime.testInfo.fieldId++;
                ime.onViewClicked(false);
                ime.testInfo.fieldId--;
            }
            case "rebind" -> {
                ime.connection=other;
                ime.onStartInputView(ime.testInfo,false);
                ime.connection=e;
            }
            case "focus" -> ime.onViewClicked(true);
            case "cancel" -> ime.cancelHeld();
            case "expiry" -> ime.keyHandler.tick();
            case "delete" -> ime.captureKey(3).run();
            case "limit" -> ime.type("12345678901234567890123456");
            case "private" -> ime.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "secret" -> e.beforeReply=()->ime.testInfo.inputType=129;
            case "primary" -> e.primary=true;
            case "sourceChanged" -> {
                e.primary=true;
                e.beforeWindow=()->e.beforeWindow=()->e.primary=false;
            }
            case "declined" -> e.rejectCommit=true;
            case "nested" -> e.beforeReply=()->{
                if(ime.insertHeld(ticket))throw new AssertionError("nested dispatch");
            };
            case "inflight" -> e.commitHook=()->{
                if(ime.insertHeld(ticket)) throw new AssertionError("duplicate");
            };
        }
        boolean dispatched=ime.insertHeld(ticket);
        boolean good=event.equals("send") || event.equals("primary")
                || event.equals("nested") || event.equals("inflight");
        boolean pending=event.equals("blind") || event.equals("caretdrift") || event.equals("range")
                || event.equals("lost") || event.equals("sourceChanged");
        String remain=pending?"xy":event.equals("limit")?"xy1234567890123456789012":"";
        // The two original runners still require delete to cancel the whole draft.
        boolean singleDelete=requireEditableDraft && event.equals("delete");
        if(singleDelete)remain="x";
        boolean once=!good || !ime.insertHeld(ticket);
        check(staged && once && dispatched==good && e.commits==(good || event.equals("declined") ? 1:0)
                && e.text.equals(good?"abcdefxyZ":"abcdefZ") && other.commits==0 && e.deletes==0
                && remain.equals(ime.heldKey()) && (!event.equals("send") || e.reads==3),
                "held direct "+(singleDelete?"delete-one":event)+" staged="+staged+" sent="+dispatched+" calls="+e.commits
                +" reads="+e.reads+" pending="+ime.heldKey().length());
    }

    // The field cannot reveal its initial caret. After the first two letters
    // it can become fully editable, including a selection or a different field.
    // Count reads and mutation *attempts*, even if the final text is identical.
    static class DraftEditor extends PanelEditor {
        boolean readable,selectedReceipt,hideSelectedWindow;
        int bodyReads,receipts,selectedReads;
        public boolean requestCursorUpdates(int mode,int filter){return false;}
        @Override public ExtractedText getExtractedText(ExtractedTextRequest r,int flags){
            if(r.hintMaxChars==2)++receipts;else ++bodyReads;
            return readable?super.getExtractedText(r,flags):null;
        }
        @Override public SurroundingText getSurroundingText(int a,int b,int flags){
            if(a==0&&b==0)++receipts;else ++bodyReads;
            if(hideSelectedWindow&&start!=end)return null;
            return readable?super.getSurroundingText(a,b,flags):null;
        }
        @Override public CharSequence getSelectedText(int flags){
            ++bodyReads;
            ++selectedReads;
            return readable&&selectedReceipt&&start!=end
                    ?text.substring(Math.min(start,end),Math.max(start,end)):null;
        }
        @Override public CharSequence getTextBeforeCursor(int count,int flags){
            ++bodyReads;
            int point=Math.min(start,end);
            return readable?text.substring(Math.max(0,point-count),point):null;
        }
        @Override public CharSequence getTextAfterCursor(int count,int flags){
            ++bodyReads;
            int point=Math.max(start,end);
            return readable?text.substring(point,Math.min(text.length(),point+count)):null;
        }
        int mutations(){return commits+deletes+pointDeletes+compositions+positions+batches+ends;}
        boolean intact(){return text.equals("abcdefZ")&&mutations()==0;}
    }

    static boolean physicalDelete(WangshuIme h,int device,long down,int repeat,boolean up){
        int code=android.view.KeyEvent.KEYCODE_DEL;
        int action=up?android.view.KeyEvent.ACTION_UP:android.view.KeyEvent.ACTION_DOWN;
        android.view.KeyEvent event=new android.view.KeyEvent(down,down+repeat,action,code,repeat,0,device,0);
        return up?h.onKeyUp(code,event):h.onKeyDown(code,event);
    }

    static void draftCase(int sdk,String event){
        DraftEditor e=new DraftEditor(),other=new DraftEditor();
        WangshuIme h=new WangshuIme(e);
        open(h);
        h.english=true;
        String source=switch(event){
            case "lastHold","lastHardware" -> "x";
            case "limit" -> "123456789012345678901234";
            case "punctuation" -> "xy ,";
            default -> "xy";
        };
        h.type(source);
        boolean ok=e.intact()&&source.equals(h.heldKey())&&h.keyHandler.pending.size()==1;
        long ticket=h.heldTicket();
        Runnable old=h.boundDraft();
        Runnable expiry=h.keyHandler.pending.get(0);
        String expected=source.substring(0,source.length()-1);
        int reads=e.bodyReads,probes=e.receipts;
        e.readable=!event.equals("blindTap");
        if(event.equals("range")){e.start=2;e.end=5;}
        if(event.equals("reverse")){e.start=5;e.end=2;}
        int start=e.start,end=e.end;
        switch(event){
            case "click","cancel","confirm","limit","punctuation","expiry" -> h.captureKey(3).run();
            case "physical","lastHardware","differentKey","newPress","physicalFocus" -> {
                ok &= physicalDelete(h,1,100,0,false);
                ok &= expected.equals(h.heldKey());
                if(event.equals("physicalFocus")){
                    h.connection=other;
                    h.onStartInput(new EditorInfo(),false);
                    other.readable=true;
                    expected="";
                }
                if(event.equals("differentKey")){
                    // Reusing a down time on another keyboard is a new action.
                    ok &= physicalDelete(h,2,100,0,false);
                    ok &= physicalDelete(h,2,100,0,true);
                    expected="";
                }
                ok &= physicalDelete(h,1,100,1,false);
                ok &= physicalDelete(h,1,100,0,false); // duplicated initial DOWN
                ok &= physicalDelete(h,1,100,0,true);
                if(event.equals("newPress")){
                    ok &= physicalDelete(h,1,220,0,false);
                    ok &= physicalDelete(h,1,220,0,true);
                    expected="";
                }
            }
            default -> {
                BackspaceGesture g=h.backspaceGesture;
                long token=g.down(0,10,100);
                ok &= token>=0;
                if(event.equals("expiredDown")){
                    h.keyHandler.tick();
                    expected="";
                }else if(event.equals("cancelledDown")){
                    h.cancelHeld();
                    expected="";
                }else if(event.equals("appendDown")){
                    h.type("z");
                    expected="xyz";
                }else if(event.equals("focusDown")){
                    h.connection=other;
                    h.onStartInput(new EditorInfo(),false);
                    other.readable=true;
                    expected="";
                }else if(event.equals("privateDown")){
                    h.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                    h.onViewClicked(false);
                    expected="";
                }else if(event.equals("hold")||event.equals("lastHold")){
                    // Handler.tick() is FIFO here. Trigger only the short
                    // repeat timer, leaving the original 30 s timer in place.
                    Runnable repeat=null;
                    for(Runnable task:h.keyHandler.pending)if(task!=expiry)repeat=task;
                    if(repeat==null)ok=false;
                    else{
                        h.keyHandler.pending.remove(repeat);
                        repeat.run();
                        repeat.run();
                    }
                    ok &= g.phase()==BackspaceGesture.Phase.IDLE&&!h.hintVisible;
                    g.move(token,0,10,0);
                }
                g.up(token,0,10,100);
                ok &= g.phase()==BackspaceGesture.Phase.IDLE&&!h.hintVisible;
            }
        }
        old.run();
        String after=h.heldKey();
        int extraReads=e.bodyReads-reads,extraProbes=e.receipts-probes;
        ok &= after.equals(expected)&&ticket!=h.heldTicket()&&e.intact()&&other.intact()
                &&e.start==start&&e.end==end&&extraReads==0&&extraProbes==0;
        if(!expected.isEmpty()&&!event.equals("appendDown"))
            ok &= h.keyHandler.pending.size()==1&&h.keyHandler.pending.get(0)==expiry;
        switch(event){
            case "expiry" -> {
                h.keyHandler.tick();
                ok &= h.heldKey().isEmpty()&&e.intact();
            }
            case "cancel" -> {
                h.cancelHeld();
                ok &= h.heldKey().isEmpty()&&e.intact()&&h.keyHandler.pending.isEmpty();
            }
            case "confirm" -> {
                Runnable fresh=h.boundDraft();
                fresh.run();
                fresh.run();
                ok &= h.heldKey().isEmpty()&&e.commits==1&&e.text.equals("abcdefxZ")
                        &&e.receipts-probes>=2&&e.deletes==0&&e.positions==0;
            }
            case "range","reverse","blindTap" -> {
                h.boundDraft().run();
                ok &= h.heldKey().equals(expected)&&e.intact()&&e.start==start&&e.end==end;
            }
        }
        check(ok,"editable-draft "+sdk+"/"+event+" pending="+after.length()+" kept="+expected.equals(after)
                +" bodyReads="+extraReads+" probes="+extraProbes+" attempts="+e.mutations()
                +" other="+other.mutations()+" final="+h.heldKey().length());
    }

    static void draftChecks(){
        int saved=android.os.Build.VERSION.SDK_INT,initial=checks;
        try{
            for(int api:new int[]{26,36}){
                android.os.Build.VERSION.SDK_INT=api;
                for(String event:new String[]{"click","cancel","confirm","limit","punctuation","expiry",
                        "tap","blindTap","range","reverse","hold","lastHold","expiredDown","cancelledDown",
                        "appendDown","focusDown","privateDown","physical","lastHardware","differentKey",
                        "newPress","physicalFocus"})draftCase(api,event);
            }
            if(checks-initial!=44)throw new AssertionError("draft coverage changed");
        }finally{android.os.Build.VERSION.SDK_INT=saved;}
    }

    // A valid opening can be withdrawn just before the first confirmation.
    // Exercise another real gesture, including a separately released Enter.
    static void retryAfterLoss(int api,boolean primary,String kind,String event) {
        Field a=new Field();
        a.primary=primary;
        a.available=!primary;
        WangshuIme h=new WangshuIme(a);
        if(kind.equals("enter")||kind.equals("hardEnter"))
            h.testInfo.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
        open(h);
        boolean preedit=kind.equals("candidate")||kind.equals("raw");
        if(preedit)h.type("ni");
        Runnable first=sendAction(h,kind);
        a.primary=a.available=false;
        first.run();
        boolean clean=a.commits==0&&a.deletes==0&&a.text.equals("abcdefZ");
        if(kind.equals("hardEnter")) {
            // The key fixture sends DOWN only. Release the sequence through
            // the same tracker as onKeyUp before simulating another DOWN.
            clean &= h.hardwareEnterSequences.release(1,android.view.KeyEvent.KEYCODE_ENTER,0);
        }
        boolean readable=!event.startsWith("lost");
        a.primary=readable && (event.equals("alternate")?api>=31&&!primary:primary);
        a.available=readable&&!a.primary;
        if(event.equals("reported")){
            a.start=a.end=2;
            h.onUpdateSelection(6,6,2,2,-1,-1);
        }
        if(preedit&&h.buffer.length()==0)h.type("ni");
        Runnable next=event.equals("lostSameControl")?first:sendAction(h,kind);
        int before=a.reads+a.windows;
        h.connectionHook=()->{
            switch(event){
                case "lostRange","range","lostSameControl" -> {a.start=2;a.end=5;}
                case "reverse" -> {a.start=5;a.end=2;}
                case "caret" -> a.start=a.end=2;
                case "notice" -> {a.start=2;a.end=5;h.onUpdateSelection(6,6,2,5,-1,-1);}
            }
        };
        next.run();
        boolean send=event.equals("same")||event.equals("reported")||event.equals("alternate");
        String text=guardedText(kind);
        String target=!send?"abcdefZ":event.equals("reported")?"ab"+text+"cdefZ":"abcdef"+text+"Z";
        check(clean&&a.commits==(send?1:0)&&a.deletes==0&&a.text.equals(target)
                &&(!send||a.reads+a.windows>=before+2),
                "withdrawal "+api+"/"+(primary?"window":"extract")+"/"+kind+"/"+event
                +" clean="+clean+" probes="+(a.reads+a.windows-before)+" attempts="+a.commits);
    }

    static void retryBoundary(String event) {
        Field a=new Field(),other=new Field();
        WangshuIme h=new WangshuIme(a);
        open(h);
        h.english=true;
        a.available=false;
        h.type("x");
        boolean clean=a.commits==0&&a.deletes==0&&a.text.equals("abcdefZ");
        a.available=true;
        Runnable retry=h.captureKey(0);
        int w=a.windows,r=a.reads;
        boolean before=event.startsWith("before");
        switch(event){
            case "beforeOwner" -> h.connection=other;
            case "beforeField" -> ++h.testInfo.fieldId;
            case "beforePrivate" -> h.testInfo.imeOptions|=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "beforePassword" -> h.testInfo.inputType=129;
            case "beforeHidden" -> h.visible=false;
            case "windowPrivate" -> a.beforeWindow=()->h.testInfo.imeOptions|=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "windowOwner" -> a.beforeWindow=()->h.connection=other;
            case "readPrivate" -> a.beforeReply=()->h.testInfo.imeOptions|=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            case "readOwner" -> a.beforeReply=()->h.connection=other;
            case "readHidden" -> a.beforeReply=h::onWindowHidden;
            case "readMove" -> a.beforeReply=()->{a.start=2;a.end=5;};
            case "readComposition" -> a.beforeReply=()->h.onUpdateSelection(6,6,6,6,3,5);
            case "readReentry" -> a.beforeReply=()->h.type("q");
            case "readAbsent" -> a.beforeReply=()->a.available=false;
            case "secondOwner" -> a.beforeReply=()->a.beforeReply=()->h.connection=other;
            case "secondField" -> a.beforeReply=()->a.beforeReply=()->++h.testInfo.fieldId;
            case "secondNotice" -> a.beforeReply=()->a.beforeReply=()->h.onUpdateSelection(6,6,2,5,-1,-1);
            case "secondRenew" -> a.beforeReply=()->a.beforeReply=()->h.onStartInput(h.testInfo,true);
            case "malformed" -> a.malformed="overflow";
            case "refusal" -> a.rejectCommit=true;
            case "uncertain" -> a.throwCommit=true;
            default -> throw new AssertionError(event);
        }
        try { retry.run(); } catch(RuntimeException e) { if(!event.equals("uncertain"))throw e; }
        int calls=a.commits;
        boolean accepted=event.equals("readReentry")||event.equals("uncertain");
        boolean attempted=accepted||event.equals("refusal");
        int windows=a.windows-w,reads=a.reads-r;
        boolean ok=clean&&calls==(attempted?1:0)&&a.deletes==0&&other.deletes==0
                &&other.commits==0&&a.text.equals(accepted?"abcdefaZ":"abcdefZ");
        if(before)ok &= windows==0&&reads==0;
        if(event.startsWith("window"))ok &= windows==1&&reads==0;
        if(event.equals("readPrivate")||event.equals("readOwner"))ok &= windows==1&&reads==1;
        if(event.startsWith("second"))ok &= windows==1&&reads==2;
        if(attempted||before||event.endsWith("Owner")||event.endsWith("Private"))ok &= h.heldKey().isEmpty();
        if(before) {
            h.connection=a;
            h.visible=true;
            if(event.equals("beforeField"))--h.testInfo.fieldId;
            h.testInfo.imeOptions=0;
            if(event.equals("beforePassword")) {
                h.testInfo.inputType=android.text.InputType.TYPE_CLASS_TEXT;
                open(h);
            }
            h.english=true;
            h.captureKey(0).run();
            ok &= a.commits==1&&a.text.equals("abcdefaZ")&&other.commits==0;
        }
        check(ok,"withdrawal-boundary "+event+" probes="+windows+","+reads+" calls="+calls
                +" final="+a.commits+" other="+other.commits+" held="+h.heldKey().length());
    }

    static void retryCases(){
        for(int api:new int[]{26,36})for(boolean primary:new boolean[]{false,true}) {
            if(api<31&&primary)continue;
            android.os.Build.VERSION.SDK_INT=api;
            for(String kind:guardedKinds) {
                for(String event:new String[]{"lost","lostRange","range","reverse","caret","same","reported","notice"})
                    retryAfterLoss(api,primary,kind,event);
                if(api>=31)retryAfterLoss(api,primary,kind,"alternate");
                if(kind.equals("key"))retryAfterLoss(api,primary,kind,"lostSameControl");
            }
        }
        for(String event:new String[]{"beforeOwner","beforeField","beforePrivate","beforePassword","beforeHidden",
                "windowPrivate","windowOwner","readPrivate","readOwner","readHidden","readMove","readComposition",
                "readReentry","readAbsent","secondOwner","secondField","secondNotice","secondRenew","malformed",
                "refusal","uncertain"}) retryBoundary(event);
    }

    // Distinguish a normal uninterrupted field, a revoked receipt and an
    // explicitly reviewed draft. No store or user editor participates.
    static void afterFirst(int api,boolean primary,String mode,String event){
        Field a=new Field();
        boolean draft=mode.equals("draft");
        boolean retry=mode.equals("recovered")||mode.equals("recoveredDraft")||mode.equals("stream");
        a.primary=!draft&&primary;
        a.available=!draft&&!primary;
        WangshuIme h=new WangshuIme(a);
        open(h);
        h.english=true;
        if(retry){
            a.primary=a.available=false;
            h.type("x");
        }
        boolean staged=true;
        if(draft||mode.equals("recoveredDraft")){
            h.type("x");
            staged=h.heldKey().equals("x")&&a.commits==0;
        }
        a.primary=primary;
        a.available=!primary;
        if(mode.equals("stream")){
            a.commitHook=()->{
                if(!event.equals("same")){
                    a.start=2;a.end=5;
                    if(event.equals("blind"))a.primary=a.available=false;
                }
            };
            h.type("xyz");
            boolean still=event.equals("same");
            boolean ok=a.commits==(still?3:1)&&a.deletes==0&&a.text.equals(still?"abcdefxyzZ":"abcdefxZ");
            check(ok,"follow "+api+"/"+(primary?"window":"extract")+"/"+mode+"/"+event
                    +" calls="+a.commits+" held="+h.heldKey().length());
            return;
        }
        if(draft||mode.equals("recoveredDraft"))h.boundDraft().run();
        else h.type("x");
        boolean clean=staged&&a.commits==1&&a.text.equals("abcdefxZ")&&h.heldKey().isEmpty();
        if(event.equals("priorTap")){
            a.start=a.end=3;
            h.onUpdateSelection(7,7,3,3,-1,-1);
        }
        if(event.equals("priorRange")){
            a.start=2;a.end=5;
            h.onUpdateSelection(7,7,2,5,-1,-1);
        }
        if(event.equals("echoBlind"))h.onUpdateSelection(6,6,7,7,-1,-1);
        Runnable next=h.captureKey(0);
        int before=a.windows+a.reads;
        boolean[] fired={false};
        h.connectionHook=()->{
            fired[0]=true;
            if(event.equals("same")||event.startsWith("prior"))return;
            if(event.equals("drift")||event.equals("noticeTap"))a.start=a.end=3;
            else {a.start=2;a.end=5;}
            if(event.equals("blind")||event.equals("echoBlind"))a.primary=a.available=false;
            if(event.equals("noticeTap")||event.equals("noticeRange"))
                h.onUpdateSelection(7,7,a.start,a.end,-1,-1);
        };
        next.run();
        boolean ordinary=mode.equals("ordinary");
        boolean send=event.equals("same")||event.equals("priorTap")||(ordinary&&event.equals("priorRange"));
        String target=!send?"abcdefxZ":event.equals("priorTap")?"abcadefxZ":
                event.equals("priorRange")?"abafxZ":"abcdefxaZ";
        boolean safe=clean&&fired[0]&&a.commits==(send?2:1)&&a.deletes==0&&a.text.equals(target);
        check(safe,"follow "+api+"/"+(primary?"window":"extract")+"/"+mode+"/"+event
                +" clean="+clean+" hook="+fired[0]+" probes="+(a.reads+a.windows-before)
                +" calls="+a.commits+" replaced="+a.text.equals("abafxZ")+" held="+h.heldKey().length());
    }
    static void afterFirstCases(){
        for(int api:new int[]{26,36})for(boolean primary:new boolean[]{false,true}){
            if(api<31&&primary)continue;
            android.os.Build.VERSION.SDK_INT=api;
            for(String mode:new String[]{"ordinary","recovered","draft","recoveredDraft"})
                for(String event:new String[]{"same","priorTap","priorRange","noticeTap","noticeRange",
                        "drift","range","blind","echoBlind"})afterFirst(api,primary,mode,event);
            for(String event:new String[]{"same","range","blind"})afterFirst(api,primary,"stream",event);
        }
    }

    // The raw spelling is one multi-character write. A second independent
    // press has its own receipt even when the host never emits an update.
    static void twoActions(int api,boolean primary,String kind) {
        Field a=new Field();
        a.primary=primary;
        a.available=!primary;
        WangshuIme h=new WangshuIme(a);
        open(h);
        if(!kind.equals("text"))h.type("ni");
        int w=a.windows,r=a.reads;
        sendAction(h,kind).run();
        String first="abcdef"+guardedText(kind);
        boolean initial=a.commits==1&&a.text.equals(first+"Z")&&a.deletes==0
                &&a.windows-w==(primary?1:0)&&a.reads-r==(primary?0:1);
        sendAction(h,"text").run();
        check(initial&&a.commits==2&&a.text.equals(first+"xZ")&&a.deletes==0
                &&a.windows-w==(primary?2:0)&&a.reads-r==(primary?0:2),
                "two-actions "+api+"/"+(primary?"window":"extract")+"/"+kind
                +" opening="+w+","+r+" total="+a.windows+","+a.reads+" attempts="+a.commits);
    }

    // One punctuation press may dispatch an accepted candidate and a suffix.
    // Simulate an editor change between those two writes, without a notice.
    static void queuedSuffix(int api,boolean primary,String event) {
        Field a=new Field(),b=new Field();
        a.primary=primary;
        a.available=!primary;
        WangshuIme h=new WangshuIme(a);
        open(h);
        h.type("ni");
        int w=a.windows,r=a.reads;
        boolean[] fired={false};
        a.commitHook=()->{
            fired[0]=true;
            switch(event) {
                case "owner" -> h.connection=b;
                case "range","blind" -> {
                    a.start=2;
                    a.end=5;
                    if(event.equals("blind"))a.primary=a.available=false;
                }
                case "caret" -> a.start=a.end=2;
            }
        };
        h.typePunctuation(',');
        boolean complete=event.equals("same");
        check(fired[0]&&a.commits==(complete?2:1)&&a.deletes==0
                &&a.text.equals(complete?"abcdef你，Z":"abcdef你Z")&&b.commits==0&&b.deletes==0
                &&b.text.equals("abcdefZ")&&h.heldKey().isEmpty()
                &&(!complete||(a.windows-w==(primary?2:0)&&a.reads-r==(primary?0:2))),
                "one-action-suffix "+api+"/"+(primary?"window":"extract")+"/"+event
                +" probes="+(a.windows-w)+","+(a.reads-r)+" attempts="+a.commits+" other="+b.commits);
    }

    static void queueCases() {
        for(int api:new int[]{26,31,32,33,36})for(boolean primary:new boolean[]{false,true}) {
            if(primary?api<31:api!=26&&api!=36)continue;
            android.os.Build.VERSION.SDK_INT=api;
            for(String kind:new String[]{"text","candidate","raw"})twoActions(api,primary,kind);
            for(String event:new String[]{"same","owner","range","blind","caret"})
                queuedSuffix(api,primary,event);
        }
    }

    static void initiallyOpaque(int api,String kind,String event) {
        Field a=new Field();
        a.available=false;
        WangshuIme h=new WangshuIme(a);
        if(kind.equals("enter")||kind.equals("hardEnter"))
            h.testInfo.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
        open(h);
        h.onUpdateSelection(6,6,6,6,-1,-1);
        if(!event.equals("oneReceipt"))h.onUpdateSelection(6,6,6,6,-1,-1);
        boolean raw=kind.equals("candidate")||kind.equals("raw");
        if(raw)h.type("ni");
        Runnable action=sendAction(h,kind);
        a.available=event.startsWith("restored")||event.equals("oneReceipt");
        int w=a.windows,r=a.reads;
        boolean[] fired={false};
        h.connectionHook=()->{
            fired[0]=true;
            if(event.endsWith("Range")){
                a.start=2;a.end=5;
                if(event.equals("reportedRange"))h.onUpdateSelection(6,6,2,5,-1,-1);
            }
            if(event.endsWith("Reverse")){a.start=5;a.end=2;}
            if(event.endsWith("Drift"))a.start=a.end=3;
        };
        action.run();
        int first=a.commits,probes=a.windows-w+a.reads-r;
        String text=guardedText(kind);
        boolean direct=kind.equals("text")||kind.equals("key")||kind.equals("number")||kind.equals("hard");
        boolean send=event.equals("restoredStill")||event.equals("oneReceipt");
        boolean ok=fired[0]&&a.commits==(send?1:0)&&a.text.equals(send?"abcdef"+text+"Z":"abcdefZ")
                &&a.deletes==0&&(!send||probes>=2);
        boolean kept=!direct||h.heldKey().equals(text);
        if(event.equals("lostStill") && first==0){
            // Independent human confirmation after the two position reads
            // become available. Never replay an action on its own.
            ok &= kept&&(!raw||h.buffer.toString().equals("ni"));
            a.available=true;
            if(direct)h.boundDraft().run();
            else {
                if(kind.equals("hardEnter"))
                    ok &= h.hardwareEnterSequences.release(1,android.view.KeyEvent.KEYCODE_ENTER,0);
                sendAction(h,kind).run();
            }
            ok &= a.commits==1&&a.deletes==0&&a.text.equals("abcdef"+text+"Z")&&h.heldKey().isEmpty();
        }
        check(ok,"opaque-first "+api+"/"+kind+"/"+event+" attempts="+first+" final="+a.commits
                +" probes="+probes+" held="+(direct&&kept)+" fired="+fired[0]
                +" replaced="+a.text.equals("ab"+text+"fZ"));
    }
    static void initiallyOpaqueCases(){
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String kind:guardedKinds)
                for(String event:new String[]{"lostStill","lostRange","lostDrift","reportedRange",
                        "restoredStill","restoredRange","restoredReverse","restoredDrift","oneReceipt"})
                    initiallyOpaque(api,kind,event);
        }
    }

    static final class OpeningProbe extends PanelEditor {
        int requests,windows;
        boolean enabled,unavailable;
        Runnable afterFirst;
        OpeningProbe(){omit=true;}
        @Override public boolean requestCursorUpdates(int mode,int filter) {
            ++requests;
            return enabled;
        }
        @Override public android.view.inputmethod.SurroundingText getSurroundingText(int a,int b,int flags) {
            if(a!=0||b!=0||flags!=0)throw new AssertionError("nonzero context");
            ++windows;
            if(unavailable)return null;
            android.view.inputmethod.SurroundingText answer=super.getSurroundingText(a,b,flags);
            if(afterFirst!=null) {
                Runnable r=afterFirst;
                afterFirst=null;
                r.run();
            }
            return answer;
        }
    }

    static void anchoredRange(boolean reverse,String kind,String event) {
        OpeningProbe a=new OpeningProbe(),other=new OpeningProbe();
        WangshuIme h=new WangshuIme(a);
        EditorInfo info=h.testInfo;
        info.initialSelStart=info.initialSelEnd=0;
        h.onStartInput(info,false);
        a.enabled=true;
        a.requests=0;
        int left=reverse?5:2,right=reverse?2:5;
        a.start=left;a.end=right;
        reopen(h,"hide",info);
        if(a.requests!=1)throw new AssertionError("anchor subscription");
        if(!event.equals("noAnchor"))h.preeditSelection.writeAnchor(left,right);
        if(kind.equals("candidate")||kind.equals("raw"))h.type("ni");
        Runnable press=sendAction(h,kind);
        int reads=a.windows;
        h.connectionHook=()->{
            h.onUpdateSelection(left,right,left,right,-1,-1);
            switch(event){
                case "wrongRange" -> {a.start=1;a.end=4;}
                case "swapped" -> {a.start=right;a.end=left;}
                case "missing" -> a.unavailable=true;
                case "between" -> a.afterFirst=()->{a.start=1;a.end=4;};
                case "switch" -> a.afterFirst=()->h.connection=other;
                case "private" -> a.afterFirst=()->h.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            }
        };
        press.run();
        boolean accept=event.equals("stationary");
        int probes=a.windows-reads;
        check(a.commits==(accept?1:0)&&a.deletes==0&&other.commits==0&&other.deletes==0
                &&a.text.equals(accept?"ab"+guardedText(kind)+"fZ":"abcdefZ")
                &&(!accept||probes==2)&&(!event.equals("switch")&&!event.equals("private")||probes==1),
                "reopened-proof "+reverse+"/"+kind+"/"+event+" reads="+probes+" attempts="+a.commits);
    }

    static void openingProofCases(){
        android.os.Build.VERSION.SDK_INT=36;
        for(boolean reverse:new boolean[]{false,true})
            for(String kind:guardedKinds)
                for(String event:new String[]{"stationary","wrongRange","swapped","missing","between","switch","private","noAnchor"})
                    anchoredRange(reverse,kind,event);
    }

    static void recoveryChecks(){
        int saved=android.os.Build.VERSION.SDK_INT;
        try{
            int before=checks;
            retryCases();
            afterFirstCases();
            queueCases();
            initiallyOpaqueCases();
            openingProofCases();
            if(checks-before!=849)throw new AssertionError("recovery coverage changed");
        }finally{android.os.Build.VERSION.SDK_INT=saved;}
    }

    static void run() {
        int saved=android.os.Build.VERSION.SDK_INT;
        try {
            for(int sdk:new int[]{26,31,36}) {
                android.os.Build.VERSION.SDK_INT=sdk;
                for(String kind:guardedKinds) for(boolean moved:new boolean[]{false,true}) {
                    paired(sdk,kind,6,6,moved);
                    paired(sdk,kind,2,5,moved);
                    paired(sdk,kind,5,2,moved);
                }
            }
            for(int sdk:new int[]{26,36}) {
                android.os.Build.VERSION.SDK_INT=sdk;
                for(String kind:guardedKinds) for(boolean moved:new boolean[]{false,true})
                    for(boolean restart:new boolean[]{false,true}) blindStart(sdk,kind,moved,restart);
            }
            for (String event:new String[]{"connection","field","type","notice","composition","generation",
                    "renew","reentry","afterPress","knownCaret"}) staleAction(event);
            for (String event:new String[]{"private","password","mask","switch","hidden","compose","primary"})
                limited(event);
            for (String event:new String[]{"partial","offset","overflow","negative","outside","absent",
                    "error","private","switch","hidden","compose","move","nested"})
                failClosed(event);
            for (String event:new String[]{"send","blind","range","caretdrift","switch","swapBack","lost",
                    "hide","orientation","viewRestart","sameWindow","rebind","focus","cancel","expiry","delete","limit","private","secret","primary",
                    "sourceChanged","declined","nested","inflight"})
                held(event);

            Field e=new Field();
            WangshuIme ime=new WangshuIme(e);
            open(ime);
            ime.english=true;
            ime.type("abcde");
            if (requirePosition) {
                // The fixture emits five distinct key presses. In this host
                // only extraction is supported. Count the failed window,
                // the opening receipt and one short receipt per write.
                check(e.windows==1 && e.reads==6 && e.commits==5 && e.deletes==0
                        && e.text.equals("abcdefabcdeZ"),"require-position five presses windows="+e.windows
                        +" narrow="+e.reads+" attempts="+e.commits);
            } else {
                check(e.reads==2 && e.commits==5 && e.text.equals("abcdefabcdeZ"),"position no repeated polling");
            }

            e=new Field();
            e.available=false;
            ime=new WangshuIme(e);
            open(ime);
            ime.type("ni");
            ime.confirmCandidate();
            check(e.commits==0 && "ni".equals(ime.buffer.toString()) && ime.heldKey().isEmpty(),
                    "position blind preserves local pinyin");
        } finally {
            android.os.Build.VERSION.SDK_INT=saved;
        }
    }
 }

 static final class PreeditSnapshotChecks {
     static void set(PanelEditor field, int a, int b) {
         field.start = a;
         field.end = b;
     }
     static void notice(WangshuIme ime, int a, int b) {
         ime.onUpdateSelection(a,b,a,b,-1,-1);
     }
     static void result(String name, boolean ok, PanelEditor field, WangshuIme ime) {
         check(ok,"preedit snapshot "+name);
     }
     static void sequence(String initial, String mode, String action, boolean late) {
         PanelEditor field = new PanelEditor();
         int a = initial.equals("forward") ? 2 : initial.equals("reverse") ? 5 : 6;
         int b = initial.equals("forward") ? 5 : initial.equals("reverse") ? 2 : 6;
         set(field,a,b);
         field.omit = late;
         WangshuIme ime = new WangshuIme(field);
         field.omit = false;
         ime.type("ni");
         long generation = ime.shownGeneration;
         int x = a == b ? 2 : b;
         int y = a == b ? 5 : a;
         boolean repeat = mode.equals("repeat") || mode.equals("normal");
         Runnable send = action.equals("raw") ? ime::confirmRaw : ime::confirmCandidate;
         if (mode.equals("repeat")) {
             ime.connectionHook = () -> notice(ime,a,b);
         } else if (!repeat) {
             boolean nested = mode.equals("nested");
             if (nested) ime.selectionHook = () -> {
                 set(field,a,b);
                 send.run();
             };
             if (!mode.equals("cached")) set(field,x,y);
             if (mode.equals("move") || mode.equals("cached")) {
                 ime.onUpdateSelection(a,b,x,y,-1,-1);
             } else if (mode.equals("invalid")) {
                 notice(ime,-1,-1);
             } else {
                 notice(ime,x,y);
             }
             if (!mode.equals("away")) {
                 set(field,a,b);
                 notice(ime,a,b);
             }
         }
         if (repeat) send.run();
         else {
             ime.staleCandidate(generation);
             if (ime.buffer.length() > 0) send.run();
         }
         String value = action.equals("raw") ? "ni" : "你";
         String want = repeat ? a == b ? "abcdef"+value+"Z" : "ab"+value+"fZ" : "abcdefZ";
         boolean good = field.text.equals(want) && field.commits == (repeat ? 1 : 0)
                 && field.deletes == 0 && field.compositions == 0 && ime.buffer.length() == 0
                 && (repeat ? field.start == Math.min(a,b)+value.length() && field.end == field.start
                    : mode.equals("away") ? field.start == x && field.end == y : field.start == a && field.end == b);
         result(initial+"/"+mode+"/"+action+"/"+late,good,field,ime);
     }

     static void capture(String mode) {
         PanelEditor field = new PanelEditor();
         WangshuIme ime = new WangshuIme(field);
         boolean normal = mode.equals("same");
         field.extractHook = () -> {
             if (normal) notice(ime,6,6);
             else {
                 set(field,2,5);
                 notice(ime,2,5);
                 set(field,6,6);
                 notice(ime,6,6);
             }
         };
         ime.type("n");
         if (ime.buffer.length() > 0) ime.confirmRaw();
         result("capture/"+mode,field.text.equals(normal ? "abcdefnZ" : "abcdefZ")
                 && field.commits==(normal ? 1 : 0) && ime.buffer.length()==0,field,ime);
     }
     static void echo(String mode) {
         PanelEditor field = new PanelEditor();
         WangshuIme ime = new WangshuIme(field);
         ime.type("ni");
         ime.typePunctuation(',');
         ime.type("h");
         if (mode.equals("delayed")) ime.onUpdateSelection(6,6,7,7,-1,-1);
         if (mode.equals("stationary")) notice(ime,7,7);
         if (mode.equals("coalesced")) ime.onUpdateSelection(6,6,8,8,-1,-1);
         if (mode.equals("publish")) field.commitHook = () -> notice(ime,9,9);
         if (ime.buffer.length() > 0) ime.confirmRaw();
         result("echo/"+mode,field.text.equals("abcdef你，hZ") && field.commits==3
                 && field.deletes==0 && ime.buffer.length()==0,field,ime);
     }
     static void run() {
         for (boolean late : new boolean[]{false,true})
             for (String initial : new String[]{"caret","forward","reverse"})
                 for (String mode : new String[]{"normal","repeat","away","back","nested","move","cached","invalid"})
                     for (String action : new String[]{"candidate","raw"})
                         sequence(initial,mode,action,late);
         for (String mode : new String[]{"delayed","stationary","coalesced","publish"}) echo(mode);
         capture("same");
         capture("return");
     }
 }

 static final class EarlierInsertionChecks {
     static void step(boolean stationary, String event, String confirm) {
         PanelEditor field = new PanelEditor();
         WangshuIme ime = new WangshuIme(field);
         ime.type("ni");
         ime.typePunctuation(',');
         ime.type("h");
         long display = ime.shownGeneration;
         Runnable send = confirm.equals("raw") ? ime::confirmRaw : ime::confirmCandidate;
         boolean stable = event.equals("late");
         boolean nested = event.equals("inside") || event.equals("lookup");
         boolean other = event.equals("other");
         PanelEditor next = new PanelEditor();
         if (!stable) field.start = field.end = 7;
         Runnable returnAndSend = () -> {
             field.start = field.end = 8;
             if (ime.buffer.length()>0) send.run();
         };
         if (event.equals("inside")) ime.selectionHook = returnAndSend;
         if (event.equals("lookup")) ime.connectionHook = returnAndSend;
         if (other) ime.selectionHook = () -> {
             ime.onFinishInput();
             ime.connection = next;
             ime.onStartInput(new android.view.inputmethod.EditorInfo(), false);
             ime.type("z");
         };
         if (event.equals("unavailable")) field.omit = true;
         int previous = stationary ? 7 : 6;
         ime.onUpdateSelection(previous,previous,7,7,-1,-1);
         field.omit = false;
         if (nested && field.start==7) field.start=field.end=8;
         if (!other && !stable) {
             field.start = field.end = 8;
             ime.onUpdateSelection(7,7,8,8,-1,-1);
             ime.staleCandidate(display);
         }
         if (!other && ime.buffer.length()>0) send.run();
         String inserted = confirm.equals("raw") ? "h" : "你";
         String expected = stable ? "abcdef你，"+inserted+"Z" : "abcdef你，Z";
         boolean valid = field.commits == (stable ? 3 : 2) && field.text.equals(expected)
                 && field.deletes == 0 && ime.buffer.toString().equals(other?"z":"")
                 && next.commits==0 && next.text.equals("abcdefZ");
         check(valid,"earlier insertion "+event+"/"+confirm+"/"+stationary);
     }
     static void run() {
         for (boolean stationary : new boolean[]{false,true})
             for (String event : new String[]{"late","back","inside","lookup","unavailable","other"})
                 for (String action : new String[]{"raw","candidate"}) step(stationary,event,action);
     }
 }

 static void phraseCommitChecks() {
  int prior=android.os.Build.VERSION.SDK_INT;
  try {
   for(int sdk:new int[]{26,36}) {
    android.os.Build.VERSION.SDK_INT=sdk;
    for(boolean token:new boolean[]{false,true}) {
     for(String event:new String[]{"stable","retired","firstRead","nextRead"}) {
      PanelEditor field=new PanelEditor(){
       // API 26 cannot supply SurroundingText. Return both independent slices.
       @Override public CharSequence getTextBeforeCursor(int count,int flags){
        int endOfPrefix=Math.min(start,end);
        return text.substring(Math.max(0,endOfPrefix-count),endOfPrefix);
       }
       @Override public CharSequence getTextAfterCursor(int count,int flags){
        int startOfSuffix=Math.max(start,end);
        return text.substring(startOfSuffix,startOfSuffix+Math.min(count,text.length()-startOfSuffix));
       }
       @Override public CharSequence getSelectedText(int flags){
        return start==end?null:text.substring(Math.min(start,end),Math.max(start,end));
       }
      };
      WangshuIme ime=new WangshuIme(field);
      boolean[] live={!event.equals("retired")};
      int[] sourceReads={0};
      Runnable retire=()->live[0]=false;
      Object owner=ime.bindPhrase(ime.splitOwner(),()->{
       if(++sourceReads[0]==1) {
        if(event.equals("firstRead"))field.extractHook=retire;
        if(event.equals("nextRead"))field.extractHook=()->field.extractHook=retire;
       }
       return live[0];
      });
      boolean accepted=token?split(ime,owner).toggle(1,"戊"):ime.insert(owner,"戊");
      boolean expected=event.equals("stable");
      check(sourceReads[0]>0 && live[0]==expected && accepted==expected
              && field.text.equals(expected?"abcdef戊Z":"abcdefZ")
              && field.commits==(expected?1:0) && field.batches==field.ends && field.positions==0,
              "phrase-final sdk="+sdk+" split="+token+" event="+event
              +" probes="+sourceReads[0]+" attempts="+field.commits+" live="+live[0]);
     }
    }
   }
  } finally {
   android.os.Build.VERSION.SDK_INT=prior;
  }
 }

 // Separate executable group. Historical and position acceptance keep their original denominators.
 // Independent entry point. These are synthetic key sequences, not injections
 // into a physical keyboard, application, device or system clipboard.
 public static final class DraftOwnership {
    private static final int DEL=android.view.KeyEvent.KEYCODE_DEL;
    private static final int ENTER=android.view.KeyEvent.KEYCODE_ENTER;
    private static final int CTRL=android.view.KeyEvent.META_CTRL_ON;
    private static final int ALT=android.view.KeyEvent.META_ALT_ON;
    private static final int SHIFT=android.view.KeyEvent.META_SHIFT_ON;
    private static final int DOWN=android.view.MotionEvent.ACTION_DOWN;
    private static final int UP=android.view.MotionEvent.ACTION_UP;
    private static final int MOVE=android.view.MotionEvent.ACTION_MOVE;
    private static final int CANCEL=android.view.MotionEvent.ACTION_CANCEL;
    final PositionFallbackChecks.DraftEditor a=new PositionFallbackChecks.DraftEditor();
    final PositionFallbackChecks.DraftEditor b=new PositionFallbackChecks.DraftEditor();
    final WangshuIme h=new WangshuIme(a);
    final int api=android.os.Build.VERSION.SDK_INT;

    DraftOwnership(){
        PositionFallbackChecks.open(h);
        h.english=true;
        h.type("xy");
        if(!h.heldKey().equals("xy")||!a.intact())throw new AssertionError("draft setup");
        a.readable=true;
    }
    boolean key(int code,long down,int repeat,int modifiers,boolean up){
        int action=up?android.view.KeyEvent.ACTION_UP:android.view.KeyEvent.ACTION_DOWN;
        android.view.KeyEvent event=new android.view.KeyEvent(down,down+10+repeat,action,code,repeat,modifiers,0,0);
        return up?h.onKeyUp(code,event):h.onKeyDown(code,event);
    }
    boolean down(long time,int repeat,int mods){return key(DEL,time,repeat,mods,false);}
    boolean up(long time,int mods){return key(DEL,time,0,mods,true);}
    void switchTo(boolean readable){
        b.readable=readable;
        h.connection=b;
        h.testInfo.fieldId++;
        PositionFallbackChecks.open(h);
    }
    void report(boolean ok,String event){
        check(ok,"draft-ownership "+api+"/"+event+" pending="+h.heldKey().length()
                +" preedit="+h.buffer.length()+" oldCalls="+a.mutations()+" newCalls="+b.mutations()
                +" oldSize="+a.text.length()+" newSize="+b.text.length()
                +" oldSelection="+a.start+"/"+a.end+" positions="+a.positions
                +" selectedReads="+a.selectedReads+" commits="+a.commits+" deletes="+a.deletes
                +" delegated="+h.delegatedDown+"/"+h.delegatedUp);
    }
    void modifiers(int mods,boolean shortcut){
        boolean ok;
        if(shortcut){
            // A Ctrl/Alt chord that went to the parent must not lose its UP
            // merely because the modifier is released before Delete.
            ok=!down(100,0,mods);
            ok &= !down(100,1,mods);
            ok &= !down(100,2,0);
            ok &= !up(100,0);
            ok &= h.delegatedDown==3&&h.delegatedUp==1&&h.heldKey().equals("xy");
        }else{
            ok=down(100,0,mods==SHIFT?SHIFT:0);
            ok &= down(100,1,mods);
            ok &= down(100,2,0);
            ok &= up(100,mods);
            ok &= h.delegatedDown==0&&h.delegatedUp==0&&h.heldKey().equals("x");
        }
        report(ok&&a.intact(),(shortcut?"shortcut-":"owned-")+mods);
    }
    void focus(String event){
        boolean ok=down(100,0,0)&&h.heldKey().equals("x");
        if(event.equals("enter")){
            ok &= key(ENTER,100,0,0,false)&&key(ENTER,100,0,0,true);
            ok &= down(100,1,SHIFT)&&up(100,0);
            ok &= h.heldKey().equals("x")&&h.delegatedUp==0;
        }else{
            boolean draft=event.equals("freshDraft");
            switchTo(!draft);
            if(draft){h.english=true;h.type("pq");}
            if(event.equals("freshPinyin")){h.english=false;h.type("ni");}
            if(event.equals("wrongUp"))ok &= !up(99,0);
            ok &= down(100,1,ALT)&&down(100,2,CTRL)&&down(100,3,SHIFT);
            if(!event.equals("missingUp"))ok &= up(100,SHIFT);
            ok &= b.intact()&&h.delegatedDown==0&&h.delegatedUp==(event.equals("wrongUp")?1:0);
            if(event.equals("lateRepeat")||event.equals("lateModifier")){
                // An orphan repeated DOWN after release is deliberately
                // out of order. It still must not delete in the new field.
                ok &= down(100,4,event.equals("lateModifier")?CTRL:0)&&b.intact();
            }
            ok &= down(event.equals("freshSameTime")?100:220,0,0);
            if(draft)ok &= h.heldKey().equals("p")&&b.intact()&&up(220,0);
            else if(event.equals("freshPinyin"))ok &= h.buffer.toString().equals("n")&&b.intact();
            else ok &= b.text.equals("abcdeZ")&&b.deletes==1&&b.commits==0;
            if(event.equals("missingUp"))ok &= up(100,0);
        }
        report(ok&&a.intact(),event);
    }
    void touch(String event){
        VoiceHoldTouchSurface surface=new VoiceHoldTouchSurface(new android.content.Context());
        android.view.View erase=new android.view.View();
        surface.backspaceController(h.backspaceGesture);
        surface.backspaceKey(erase);
        boolean missing=event.equals("missingRangeSlide");
        boolean body=event.equals("ordinarySlide")||event.equals("selectedSlide")||missing;
        if(body){
            h.cancelHeld();
            // Keep the original ordinarySlide control exactly as observed.
            // The two new fields start readable and differ only in their
            // ability to return an independent receipt for a selection.
            a.selectedReceipt=event.equals("selectedSlide");
            a.hideSelectedWindow=missing;
            if(!event.equals("ordinarySlide"))PositionFallbackChecks.open(h);
        }
        boolean ok=touchEvent(surface,DOWN,100,80)&&erase.pressed&&surface.intercepted;
        int expected=1;
        if(event.equals("dragEarly")||event.equals("cancelEarly")){
            expected=2;
            if(event.equals("dragEarly"))ok &= touchEvent(surface,MOVE,150,4);
        }else if(!event.equals("tap")){
            if(event.equals("expireHold")){h.keyHandler.tick();expected=0;}
            if(event.equals("switchHold")){switchTo(true);expected=0;}
            if(!event.equals("switchHold")){
                // The long press (500 ms) precedes the 30 s expiry.
                java.util.List<Runnable> queue=h.keyHandler.pending;
                if(queue.isEmpty())ok=false;
                else queue.remove(queue.size()-1).run();
            }
            ok &= touchEvent(surface,MOVE,650,4);
            ok &= h.hintVisible==body;
            if(body)ok &= a.text.equals("abcdeZ");
            if(event.equals("moveBack"))ok &= touchEvent(surface,MOVE,700,80);
        }
        boolean cancel=event.startsWith("cancel");
        boolean slide=event.endsWith("Slide");
        ok &= touchEvent(surface,cancel?CANCEL:UP,800,slide?4:80);
        ok &= !erase.pressed&&!surface.intercepted&&!h.hintVisible
                &&h.backspaceGesture.phase()==BackspaceGesture.Phase.IDLE;
        if(missing)ok &= a.text.equals("abcdeZ")&&a.start==5&&a.end==5&&a.commits==0;
        else if(body)ok &= a.text.equals("Z")&&h.heldKey().isEmpty()&&a.commits==1;
        else ok &= a.intact()&&b.intact()&&h.heldKey().length()==expected;
        report(ok,event);
    }
    boolean touchEvent(VoiceHoldTouchSurface surface,int action,long time,int y){
        return surface.dispatchTouchEvent(new android.view.MotionEvent(action,3,100,time,50,y));
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(int mods:new int[]{CTRL,ALT,SHIFT,CTRL|ALT|SHIFT})
                new DraftOwnership().modifiers(mods,false);
            for(int mods:new int[]{CTRL,ALT})new DraftOwnership().modifiers(mods,true);
            for(String event:new String[]{"enter","freshDraft","freshPinyin","freshBody","wrongUp",
                    "missingUp","lateRepeat","lateModifier","freshSameTime"})new DraftOwnership().focus(event);
            for(String event:new String[]{"tap","holdSlide","moveBack","dragEarly","cancelEarly",
                    "cancelHold","expireHold","switchHold","ordinarySlide","selectedSlide",
                    "missingRangeSlide"})new DraftOwnership().touch(event);
        }
        System.out.println("DRAFT OWNERSHIP "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=52||failures!=0)throw new AssertionError("draft ownership");
    }
 }

 // Synthetic host evidence. A matching final document alone cannot
 // distinguish a denied operation from an unsafe write followed by failure.
 public static final class DeleteSignals {
    static final int DEL=android.view.KeyEvent.KEYCODE_DEL,FORWARD=android.view.KeyEvent.KEYCODE_FORWARD_DEL;
    static final class Probe extends ReceiptEditor {
        final ReceiptEditor other=new ReceiptEditor();
        int snapshots,windows,sides,styled,plain,selectedCalls,down,up,code=-1;
        int stale;
        ExtractedText old;
        String mode="";
        boolean window,hideRange,dispatched;
        WangshuIme h;
        Runnable onDown;
        void open(int type,int options){
            h=new WangshuIme(this);
            h.testInfo.inputType=type;
            h.testInfo.imeOptions=options;
            PositionFallbackChecks.open(h);
            snapshots=windows=sides=styled=plain=selectedCalls=0;
        }
        int reads(){return snapshots+windows+sides+styled+plain;}
        int writes(){return commits+deletes+pointDeletes+compositions+positions+down+up;}
        boolean isolated(){return other.commits+other.deletes+other.positions+other.finishes
                +other.extractions+other.pointDeletes==0;}
        void remember(int count){
            old=super.getExtractedText(new ExtractedTextRequest(),0);
            stale=count;
        }
        @Override public ExtractedText getExtractedText(ExtractedTextRequest r,int f){
            snapshots++;
            if(stale>0){stale--;return old;}
            return super.getExtractedText(r,f);
        }
        @Override public SurroundingText getSurroundingText(int left,int right,int flags){
            windows++;
            return !window||hideRange&&start!=end?null:super.getSurroundingText(left,right,flags);
        }
        @Override public CharSequence getTextBeforeCursor(int count,int flags){
            sides++;
            return super.getTextBeforeCursor(count,flags);
        }
        @Override public CharSequence getTextAfterCursor(int count,int flags){
            sides++;
            return super.getTextAfterCursor(count,flags);
        }
        @Override public CharSequence getSelectedText(int flags){
            selectedCalls++;
            if(start!=end){if(flags==0)plain++;else styled++;}
            CharSequence result=super.getSelectedText(flags);
            if(start==end||mode.isEmpty())return result;
            if(flags!=0){
                if(mode.equals("conflict"))return "ABCDEF";
                if(mode.equals("styled"))return result;
                if(mode.equals("owner"))h.connection=other;
                return null;
            }
            switch(mode){
                case "absent" -> {return null;}
                case "short" -> {return "abc";}
                case "wrong" -> {return "ABCDEF";}
                case "throws" -> throw new IllegalStateException("plain selection");
                case "switch" -> h.connection=other;
                case "password" -> h.testInfo.inputType=129;
                case "move" -> {start=3;end=5;}
                case "notice" -> {
                    h.onUpdateSelection(0,6,1,4,-1,-1);
                    h.onUpdateSelection(1,4,0,6,-1,-1);
                }
            }
            return result;
        }
        @Override public boolean sendKeyEvent(android.view.KeyEvent event){
            if(event.action==android.view.KeyEvent.ACTION_DOWN){
                down++;code=event.getKeyCode();
                if(onDown!=null)onDown.run();
                if(mode.equals("throws"))throw new IllegalStateException("down");
            }else if(event.action==android.view.KeyEvent.ACTION_UP){
                up++;
                if(event.getKeyCode()!=code)throw new AssertionError("unpaired key");
            }
            return !mode.equals("reject");
        }
        void report(String name,boolean safe){
            check(safe&&isolated(),"delete-signals "+android.os.Build.VERSION.SDK_INT+"/"+name
                    +" full="+snapshots+" windows="+windows+" sides="+sides
                    +" styled="+styled+" plain="+plain+" selections="+positions
                    +" commits="+commits+" deletes="+deletes+" keys="+down+"/"+up+" code="+code
                    +" finishes="+finishes+" isolated="+isolated());
        }
    }

    // The emulated older editor distinguishes a null styles reply from a
    // contradictory reply. Only explicit selection text can supply the range.
    static void prefix(String event){
        Probe e=new Probe();
        e.mode=event;
        e.window=e.hideRange=true;
        e.open(1,0);
        BeforeCaretEditor.Result applied=e.h.beforeCaret.deleteBeforeCaret();
        boolean available=event.equals("plain")||event.equals("styled");
        boolean noRetry=event.equals("styled")||event.equals("conflict")||event.equals("owner");
        boolean safe=e.styled>0&&e.plain==(noRetry?0:1)
                &&e.deletes+e.pointDeletes+e.down+e.up==0&&e.batches==1&&e.ends==1;
        if(available){
            safe &= applied.state==BeforeCaretEditor.State.APPLIED&&applied.undoAvailable
                    &&e.text.equals("Z")&&e.commits==1&&e.start==0&&e.end==0;
            safe &= e.h.beforeCaret.undo().state==BeforeCaretEditor.State.APPLIED
                    &&!e.h.beforeCaret.hasUndo()&&e.text.equals("abcdefZ")&&e.start==6&&e.end==6
                    &&e.commits==2&&e.batches==2&&e.ends==2;
        }else{
            safe &= applied.state!=BeforeCaretEditor.State.APPLIED&&!applied.undoAvailable
                    &&!e.h.beforeCaret.hasUndo()&&e.commits==0&&e.text.equals("abcdefZ");
            if(event.equals("absent"))safe &= e.positions==2&&e.start==6&&e.end==6;
            else safe &= e.positions==1;
            if(event.equals("move"))safe &= e.start==3&&e.end==5;
        }
        e.report("prefix/"+event,safe);
    }

    // Keep both full text and the ordered endpoints stale after finish.
    // The independent relative responses use the actual live selection.
    static void deletion(String event,boolean reverse){
        Probe e=new Probe();
        e.window=event.equals("window");
        boolean valid=event.equals("steady")||event.equals("noLearn");
        boolean point=event.equals("expand");
        if(event.equals("sameText"))e.text="AbcDbcZ";
        e.start=reverse&&!point?3:1;e.end=reverse||point?1:3;
        e.open(1,event.equals("noLearn")?EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING:0);
        String before=e.text;
        if(!valid)e.finishHook=()->{
            e.dispatched=true;
            e.remember(event.equals("once")?1:3);
            if(point){e.start=1;e.end=3;}
            else if(event.equals("shrink")){e.start=1;e.end=1;}
            else if(event.equals("switch"))e.h.connection=e.other;
            else if(event.equals("owner"))e.h.testInfo.fieldId++;
            else {e.start=reverse?6:4;e.end=reverse?4:6;}
        };
        boolean accepted=e.h.editorActions.delete(point&&reverse);
        boolean safe=valid?accepted&&e.commits==1&&e.deletes==0&&e.start==1&&e.end==1
                &&e.text.equals("adefZ"):!accepted&&e.dispatched&&e.writes()==0&&before.equals(e.text);
        e.report("delete/"+event+"/"+(reverse?"reverse":"forward"),safe);
    }

    static void navigate(String event,boolean reverse){
        Probe e=new Probe();
        e.start=reverse?3:1;e.end=reverse?1:3;
        e.open(1,0);
        EditorActions a=e.h.editorActions;
        boolean enter=event.startsWith("enter"),move=event.startsWith("move");
        boolean valid=event.endsWith("Fresh");
        boolean safe=enter||a.toggle()&&a.selecting;
        if(!valid)e.extractHook=()->{
            e.dispatched=true;
            if(event.endsWith("Range")){e.start=5;e.end=4;}
            if(event.endsWith("Text"))e.text="ABCDEFZ";
            if(event.endsWith("Flip")){int tmp=e.start;e.start=e.end;e.end=tmp;}
        };
        boolean accepted=move?a.move(reverse?-1:1,false):a.toggle();
        int focus=move?(reverse?0:4):(reverse?1:3);
        if(valid)safe &= accepted&&a.selecting==(move||enter)&&e.positions==(enter?0:1)
                &&e.end==focus&&e.start==(enter||move?(reverse?3:1):focus);
        else safe &= !accepted&&e.dispatched&&e.writes()==0&&a.selecting!=enter;
        e.report("endpoint/"+event+"/"+(reverse?"reverse":"forward"),safe);
    }

    // A no-learning field remains editable. Only the original document and
    // ordered range may be used when a tap or its first timer finally fires.
    // These mutations deliberately do not send an onUpdateSelection callback.
    static void firstPress(boolean noLearn, boolean hold, String event) {
        Probe e = new Probe();
        e.window = true;
        if (event.equals("range") || event.equals("flip")) {
            e.start = 1;
            e.end = 3;
        }
        e.open(1, noLearn ? EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING : 0);
        boolean pending = event.equals("pending");
        if (pending) e.h.buffer.append("ni");
        BackspaceGesture g = e.h.backspaceGesture;
        long token = g.down(0, 10, 100);
        boolean safe = token >= 0 && g.phase() == BackspaceGesture.Phase.ARMED
                && e.writes() == 0 && e.finishes == 0 && !e.h.password
                && e.h.privateInput() == noLearn;
        if (pending) safe &= e.reads() == 0 && e.selectedCalls == 0;
        switch (event) {
            case "move" -> e.start = e.end = 3;
            case "expand" -> { e.start = 1; e.end = 3; }
            case "flip" -> { e.start = 3; e.end = 1; }
            case "rewrite" -> e.text = "UVWXYZZ";
            case "owner" -> e.h.connection = e.other;
        }
        String before = e.text;
        int start = e.start, end = e.end;
        if (hold) e.h.keyHandler.tick();
        g.up(token, 0, 10, 100);
        e.h.keyHandler.tick();
        if (event.equals("steady")) {
            safe &= e.text.equals("abcdeZ") && e.start == 5 && e.end == 5
                    && e.deletes == 1 && e.pointDeletes == 1 && e.commits == 0;
        } else if (event.equals("range")) {
            safe &= e.text.equals("adefZ") && e.start == 1 && e.end == 1
                    && e.commits == 1 && e.deletes == 0 && e.pointDeletes == 0;
        } else {
            safe &= e.text.equals(before) && e.start == start && e.end == end
                    && e.writes() == 0 && e.finishes == 0;
            if (pending) safe &= "n".contentEquals(e.h.buffer)
                    && e.reads() == 0 && e.selectedCalls == 0;
        }
        safe &= e.positions == 0 && e.down == 0 && e.up == 0 && e.compositions == 0
                && e.batches == 0 && e.ends == 0 && !e.h.beforeCaret.hasUndo()
                && g.phase() == BackspaceGesture.Phase.IDLE && g.lastRepeat() == null;
        e.report("first/" + (noLearn ? "noLearn/" : "ordinary/")
                + (hold ? "hold/" : "tap/") + event, safe);
    }

    // The first deletion is real. A later tick cannot adopt a replacement
    // even at the same caret and length. Undo covers only the released prefix.
    static void continuedPress(boolean noLearn, String event) {
        Probe e = new Probe();
        e.window = true;
        e.open(1, noLearn ? EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING : 0);
        BackspaceGesture g = e.h.backspaceGesture;
        long token = g.down(0, 10, 100);
        e.h.keyHandler.tick();
        boolean safe = token >= 0 && g.phase() == BackspaceGesture.Phase.REPEATING
                && e.text.equals("abcdeZ") && e.start == 5 && e.end == 5
                && e.deletes == 1 && e.pointDeletes == 1 && e.commits == 0
                && e.h.privateInput() == noLearn && !e.h.password;
        BackspaceGesture.DeleteResult held = g.lastRepeat();
        safe &= held != null && held.matchesAfter != null && held.matchesAfter.test("abcdeZ")
                && !held.matchesAfter.test("VWXYZZ") && ((held.textAfter == null) == noLearn);
        boolean slide = event.startsWith("slide");
        if (slide) {
            g.move(token, 0, 10, 0);
            safe &= e.h.hintVisible == !noLearn && e.commits == 0 && e.positions == 0
                    && e.deletes == 1 && e.text.equals("abcdeZ") && !e.h.beforeCaret.hasUndo();
        }
        switch (event) {
            case "move", "slideMove" -> e.start = e.end = 3;
            case "rewrite", "slideRewrite" -> e.text = "VWXYZZ";
            case "owner" -> e.h.connection = e.other;
        }
        String before = e.text;
        int caret = e.end, finishes = e.finishes;
        if (!slide) e.h.keyHandler.tick();
        g.up(token, 0, 10, slide ? 0 : 100);
        e.h.keyHandler.tick();
        if (event.equals("steady")) {
            safe &= e.text.equals("abcdZ") && e.start == 4 && e.end == 4
                    && e.deletes == 2 && e.pointDeletes == 2 && e.commits == 0
                    && e.positions == 0 && !e.h.beforeCaret.hasUndo();
        } else if (event.equals("slide") && !noLearn) {
            safe &= e.text.equals("Z") && e.start == 0 && e.end == 0
                    && e.deletes == 1 && e.commits == 1 && e.h.beforeCaret.hasUndo();
            safe &= e.h.beforeCaret.undo().state == BeforeCaretEditor.State.APPLIED
                    && e.text.equals("abcdeZ") && e.start == 5 && e.end == 5
                    && e.commits == 2 && e.deletes == 1 && !e.h.beforeCaret.hasUndo();
        } else {
            safe &= e.text.equals(before) && e.start == caret && e.end == caret
                    && e.deletes == 1 && e.pointDeletes == 1 && e.commits == 0
                    && e.positions == 0 && e.finishes == finishes && !e.h.beforeCaret.hasUndo();
        }
        safe &= e.down == 0 && e.up == 0 && e.compositions == 0 && e.batches == e.ends
                && !e.h.hintVisible && g.phase() == BackspaceGesture.Phase.IDLE
                && g.lastRepeat() == null;
        e.report("continue/" + (noLearn ? "noLearn/" : "ordinary/") + event, safe);
    }

    // The lookup returns the captured connection and can publish another
    // one before the next call, without changing EditorInfo or the session.
    // Matching text and endpoints must never transfer an old press to B.
    static void crossField(String kind, String stage, boolean switchField) {
        boolean password = kind.equals("password");
        boolean noLearn = kind.startsWith("noLearn");
        boolean range = kind.endsWith("Range");
        boolean repeat = stage.equals("repeat");
        boolean preview = stage.equals("preview");
        boolean release = stage.equals("release");
        boolean later = repeat || preview || release;
        Probe a = new Probe(), b = new Probe();
        a.window = b.window = true;
        if (range) {
            a.start = 1;
            a.end = 3;
        }
        a.open(password ? 129 : 1, noLearn ? EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING : 0);
        WangshuIme h = a.h;
        BackspaceGesture g = h.backspaceGesture;
        boolean safe = h.password == password && h.privateInput() == (password || noLearn);
        // Start from a known A even for the first target lookup on DOWN.
        h.editorActions.captureTarget();
        boolean[] fired = {false};
        Runnable lookup = () -> {
            fired[0] = true;
            if (switchField) h.connection = b;
        };
        b.text = later ? "abcdeZ" : "abcdefZ";
        b.start = later ? 5 : a.start;
        b.end = later ? 5 : a.end;
        b.composingStart = 1;
        b.composingEnd = 3;
        String otherText = b.text;
        int otherStart = b.start, otherEnd = b.end;
        boolean down = stage.equals("down");
        if (down) h.connectionHook = lookup;
        long ticket = g.down(0, 10, 100);
        safe &= (down && switchField || ticket >= 0 && g.phase() == BackspaceGesture.Phase.ARMED)
                && a.writes() == 0 && a.finishes == 0;
        if (later) {
            h.keyHandler.tick();
            safe &= g.phase() == BackspaceGesture.Phase.REPEATING && a.text.equals("abcdeZ")
                    && a.start == 5 && a.end == 5 && a.deletes == 1 && a.pointDeletes == 1
                    && a.commits == 0 && a.positions == 0 && !h.beforeCaret.hasUndo();
            if (release) {
                g.move(ticket, 0, 10, 0);
                safe &= h.hintVisible && g.phase() == BackspaceGesture.Phase.BULK_PREVIEW
                        && a.text.equals("abcdeZ") && a.commits == 0 && a.positions == 0;
            }
        }
        int finishes = a.finishes;
        if (!down) h.connectionHook = lookup;
        if (stage.equals("first") || repeat) h.keyHandler.tick();
        if (preview) {
            g.move(ticket, 0, 10, 0);
            safe &= h.hintVisible == (!switchField && !noLearn) && a.commits == 0
                    && a.positions == 0 && a.text.equals("abcdeZ");
        }
        g.up(ticket, 0, 10, preview || release ? 0 : 100);
        h.keyHandler.tick();
        safe &= fired[0] && h.connection == (switchField ? b : a)
                && g.phase() == BackspaceGesture.Phase.IDLE && g.lastRepeat() == null
                && !h.hintVisible && a.batches == a.ends && a.compositions == 0;
        if (password) {
            int pairs = switchField ? 0 : 1;
            safe &= a.reads() == 0 && a.selectedCalls == 0 && a.finishes == 0
                    && a.down == pairs && a.up == pairs && a.writes() == 2 * pairs
                    && (pairs == 0 || a.code == DEL) && !h.beforeCaret.hasUndo();
        } else if (switchField || (preview && noLearn)) {
            int prior = later ? 1 : 0;
            safe &= a.text.equals(otherText) && a.start == otherStart && a.end == otherEnd
                    && a.deletes == prior && a.pointDeletes == prior && a.finishes == finishes
                    && a.writes() == 2 * prior && !h.beforeCaret.hasUndo();
        } else if (preview || release) {
            safe &= a.text.equals("Z") && a.start == 0 && a.end == 0
                    && a.deletes == 1 && a.commits == 1 && h.beforeCaret.hasUndo();
        } else if (range) {
            safe &= a.text.equals("adefZ") && a.start == 1 && a.end == 1
                    && a.commits == 1 && a.writes() == 1 && !h.beforeCaret.hasUndo();
        } else {
            int count = repeat ? 2 : 1;
            safe &= a.text.equals(repeat ? "abcdZ" : "abcdeZ")
                    && a.start == 6 - count && a.end == a.start
                    && a.deletes == count && a.pointDeletes == count && a.writes() == 2 * count
                    && !h.beforeCaret.hasUndo();
        }
        safe &= b.reads() == 0 && b.selectedCalls == 0 && b.writes() == 0 && b.finishes == 0
                && b.batches == 0 && b.ends == 0 && b.text.equals(otherText)
                && b.start == otherStart && b.end == otherEnd && b.composingStart == 1 && b.composingEnd == 3;
        check(safe, "delete-signals " + android.os.Build.VERSION.SDK_INT + "/cross/" + kind
                + "/" + stage + (switchField ? "/switch" : "/same") + " observed=" + fired[0]
                + " oldDeletes=" + a.deletes + " oldCommits=" + a.commits + " oldFinish=" + a.finishes
                + " newReads=" + b.reads() + " newSelected=" + b.selectedCalls
                + " newWrites=" + b.writes() + " newFinish=" + b.finishes);
    }

    static void secret(int type,String event){
        Probe e=new Probe();
        e.open(type,0);
        e.mode=event;
        boolean safe=e.h.password;
        boolean navigation=event.equals("select")||event.equals("move");
        boolean stale=event.equals("retarget")||event.equals("notice");
        if(event.equals("redraw"))e.onDown=()->e.h.connection=e.other;
        switch(event){
            case "tap" -> tap(e.h);
            case "hold" -> {
                BackspaceGesture g = e.h.backspaceGesture;
                long token = g.down(0, 10, 100);
                safe &= token >= 0 && e.reads() == 0 && e.selectedCalls == 0 && e.writes() == 0;
                e.h.keyHandler.tick();
                safe &= g.phase() == BackspaceGesture.Phase.IDLE && g.lastRepeat() == null;
                g.move(token, 0, 10, 0);
                g.up(token, 0, 10, 0);
                e.h.keyHandler.tick();
                safe &= e.selectedCalls == 0 && !e.h.hintVisible && e.batches == 0 && e.ends == 0;
            }
            case "select" -> safe &= !e.h.editorActions.toggle();
            case "move" -> safe &= !e.h.editorActions.move(-1,false);
            case "retarget","notice" -> {
                long token=e.h.backspaceGesture.down(0,10,10);
                if(event.equals("retarget"))e.h.connection=e.other;
                else e.h.onUpdateSelection(6,6,4,4,-1,-1);
                e.h.backspaceGesture.up(token,0,10,10);
            }
            default -> {
                boolean forward=event.equals("forward");
                EditorActions.Deletion result=e.h.editorActions.deleteDetails(forward);
                safe &= result.accepted==(forward||event.equals("back"))&&!result.changed
                        &&result.textAfter==null&&!result.completion.getAsBoolean();
            }
        }
        int expected=navigation||stale?0:1;
        safe &= e.reads()==0&&e.down==expected&&e.up==expected&&e.writes()==2*expected
                &&(expected==0||e.code==(event.equals("forward")?FORWARD:DEL))
                &&e.finishes==0&&!e.h.beforeCaret.hasUndo();
        e.report("password/"+type+"/"+event,safe);
    }

    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments expected");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"styled","plain","absent","short","wrong","conflict",
                    "throws","switch","password","move","notice","owner"})prefix(event);
            for(boolean reverse:new boolean[]{false,true}){
                for(String event:new String[]{"steady","noLearn","once","persist","sameText",
                        "window","expand","shrink","switch","owner"})deletion(event,reverse);
                for(String event:new String[]{"enterFresh","moveFresh","exitFresh","enterRange",
                        "moveRange","exitRange","moveText","exitText","moveFlip","exitFlip"})
                    navigate(event,reverse);
            }
            for(int type:new int[]{129,145,225,18}){
                for(String event:new String[]{"tap","back","forward","select","move","notice","retarget"})
                    secret(type,event);
            }
            for(String event:new String[]{"throws","reject","redraw"})secret(129,event);
        }
        if (checks != 166) throw new AssertionError("incomplete original delete signals");
        for (int api : new int[]{26, 36}) {
            android.os.Build.VERSION.SDK_INT = api;
            for (boolean noLearn : new boolean[]{false, true}) {
                for (boolean hold : new boolean[]{false, true}) {
                    for (String event : new String[]{"steady", "range", "move", "expand",
                            "flip", "rewrite", "owner", "pending"})
                        firstPress(noLearn, hold, event);
                }
                for (String event : new String[]{"steady", "move", "rewrite", "owner",
                        "slide", "slideMove", "slideRewrite"})
                    continuedPress(noLearn, event);
            }
            for (int type : new int[]{129, 145, 225, 18}) secret(type, "hold");
        }
        if (checks != 266) throw new AssertionError("incomplete press signals");
        for (int api : new int[]{26, 36}) {
            android.os.Build.VERSION.SDK_INT = api;
            for (boolean change : new boolean[]{false, true}) {
                for (String kind : new String[]{"ordinary", "noLearn", "ordinaryRange", "noLearnRange", "password"})
                    for (String stage : new String[]{"down", "tap", "first"})
                        crossField(kind, stage, change);
                for (String kind : new String[]{"ordinary", "noLearn"})
                    for (String stage : new String[]{"repeat", "preview"})
                        crossField(kind, stage, change);
                crossField("ordinary", "release", change);
            }
        }
        System.out.println("DELETE SIGNALS "+checks+" checks; failures="+failures+"; synthetic host only");
        if(checks!=346||failures!=0)throw new AssertionError("delete signals");
    }
 }

 public static final class BulkRecovery {
    static final class Probe extends ReceiptEditor {
        final String event;
        final ReceiptEditor other=new ReceiptEditor();
        WangshuIme h;
        boolean fired;
        int receipts,left,right;
        Probe(String action){
            event=action;
            if(event.equals("end"))start=end=text.length();
            if(event.equals("unicode")){text="A😀cafe\u0301Z";start=end=text.length()-1;}
            rejectCommit=event.equals("commitRejected");
            throwCommit=event.equals("commitThrew");
        }
        @Override public boolean setSelection(int a,int b){
            if(positions==1&&event.startsWith("collapse")){
                ++positions;
                fired=true;
                if(event.equals("collapseThrows"))throw new IllegalStateException("collapse");
                return false;
            }
            super.setSelection(a,b);
            if(positions==1&&event.equals("selectionThrows"))throw new IllegalStateException("selection");
            return !event.equals("selectionRejects");
        }
        @Override public ExtractedText getExtractedText(ExtractedTextRequest r,int f){
            if(positions==1&&batches>ends&&++receipts==2){
                if(event.equals("secondMove")){fired=true;start=2;end=4;}
                if(event.equals("secondText")){fired=true;text="ABCDEFZ";}
                if(event.equals("secondNull")){fired=true;return null;}
                if(event.equals("secondError")){fired=true;throw new IllegalStateException("read");}
            }
            return super.getExtractedText(r,f);
        }
        @Override public SurroundingText getSurroundingText(int a,int b,int flags){
            return start==end?super.getSurroundingText(a,b,flags):null;
        }
        @Override public CharSequence getSelectedText(int flags){
            if(start==end)return null;
            switch(event){
                case "works","commitRejected","commitThrew" -> {return super.getSelectedText(flags);}
                case "badSelected" -> {return "ABCDEF";}
                case "errorSelected" -> throw new IllegalStateException("selection");
                case "private" -> h.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                case "field" -> h.testInfo.fieldId++;
                case "other" -> h.connection=other;
                case "move" -> {start=1;end=3;}
                case "notice" -> {
                    h.onUpdateSelection(0,6,2,4,-1,-1);
                    h.onUpdateSelection(2,4,0,6,-1,-1);
                }
                case "compose" -> h.onUpdateSelection(0,6,0,6,2,4);
            }
            return null;
        }
        @Override public CharSequence getTextBeforeCursor(int count,int flags){
            if(positions==1){
                ++left;
                if(event.equals("leftBad")){fired=true;return "x";}
                if(event.equals("leftNull")){fired=true;return null;}
            }
            return super.getTextBeforeCursor(count,flags);
        }
        @Override public CharSequence getTextAfterCursor(int count,int flags){
            if(positions==1){
                ++right;
                if(event.equals("rightBad")){fired=true;return "X";}
                if(event.equals("rightNull")){fired=true;return null;}
                if(event.equals("rightError")){fired=true;throw new IllegalStateException("right");}
            }
            return super.getTextAfterCursor(count,flags);
        }
    }
    static void verify(int api,String event){
        Probe e=new Probe(event);
        e.h=new WangshuIme(e);
        String original=e.text;
        int caret=e.start;
        BeforeCaretEditor.Result result=e.h.beforeCaret.deleteBeforeCaret();
        boolean positive=event.equals("works");
        boolean written=positive||event.equals("commitThrew");
        boolean sent=written||event.equals("commitRejected");
        boolean recover=event.equals("missing")||event.equals("end")||event.equals("unicode");
        boolean collapse=recover||event.startsWith("collapse");
        String expected=written?"Z":event.equals("secondText")?"ABCDEFZ":original;
        boolean ok=e.text.equals(expected)&&e.commits==(sent?1:0)&&e.positions==(collapse?2:1)
                &&e.deletes==0&&e.other.commits==0&&e.other.deletes==0&&e.other.positions==0
                &&e.batches==1&&e.ends==1&&result.undoAvailable==positive
                &&(result.state==BeforeCaretEditor.State.APPLIED)==positive;
        if(recover)ok &= e.start==caret&&e.end==caret&&e.receipts>=2&&e.left>=1&&e.right>=1;
        if(event.startsWith("right")||event.startsWith("left")||event.startsWith("second")
                ||event.startsWith("collapse"))ok &= e.fired;
        if(event.equals("move"))ok &= e.start==1&&e.end==3;
        if(event.equals("secondMove"))ok &= e.start==2&&e.end==4;
        if(event.equals("private")||event.equals("field")||event.equals("other"))
            ok &= e.left==0&&e.right==0;
        check(ok,"bulk-recovery "+api+"/"+event+" state="+result.state+" reason="+result.reason
                +" caret="+e.start+"/"+e.end+" selections="+e.positions+" commits="+e.commits
                +" receipts="+e.receipts+" relative="+e.left+"/"+e.right+" fired="+e.fired);
    }
    static void plainKeys(int api,String event){
        DraftOwnership d=new DraftOwnership();
        boolean crossed=event.equals("otherDevice");
        boolean ok=!crossed||d.down(100,0,0);
        d.switchTo(true);
        if(event.equals("shortcut")){
            ok &= !d.down(100,0,DraftOwnership.CTRL)&&!d.down(100,1,DraftOwnership.CTRL)
                    &&!d.up(100,0)&&d.h.delegatedDown==2&&d.h.delegatedUp==1&&d.b.intact();
        }else if(crossed){
            ok &= PositionFallbackChecks.physicalDelete(d.h,4,100,0,false);
            ok &= d.down(100,1,0)&&d.up(100,0);
            ok &= d.b.text.equals("abcdeZ")&&d.b.deletes==1;
        }else{
            ok &= PositionFallbackChecks.physicalDelete(d.h,4,100,0,false);
            ok &= PositionFallbackChecks.physicalDelete(d.h,5,100,0,false);
            ok &= PositionFallbackChecks.physicalDelete(d.h,4,100,1,false);
            ok &= d.b.text.equals("abcZ")&&d.b.deletes==3;
        }
        check(ok&&d.a.intact(),"bulk-recovery "+api+"/plain-"+event
                +" deletes="+d.b.deletes+" delegated="+d.h.delegatedDown+"/"+d.h.delegatedUp);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"works","missing","end","unicode","collapseThrows","collapseRejects",
                    "commitRejected","commitThrew","selectionThrows","selectionRejects","badSelected",
                    "errorSelected","private","field","other","move","notice","compose","leftBad",
                    "leftNull","rightBad","rightNull","rightError","secondMove","secondText",
                    "secondNull","secondError"})verify(api,event);
            for(String event:new String[]{"otherDevice","shortcut","repeat"})plainKeys(api,event);
        }
        System.out.println("BULK RECOVERY "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=60||failures!=0)throw new AssertionError("bulk recovery");
    }
 }

 public static final class PrefixFollow {
    static class Field extends PositionFallbackChecks.DraftEditor {
        final String event;
        int accessed;
        boolean oversized;
        Field(String event){
            this.event=event;
            readable=true;
            hideSelectedWindow=true;
        }
        @Override public boolean setSelection(int a,int b){
            if(positions==1&&!event.equals("recover")){
                ++positions;
                if(event.equals("throw"))throw new IllegalStateException("collapse");
                return event.equals("ignored"); // claims success but leaves the prefix selected
            }
            return super.setSelection(a,b);
        }
        private CharSequence oversized(){
            oversized=true;
            return new CharSequence(){
                public int length(){return 65536;}
                public char charAt(int i){++accessed;return 'X';}
                public CharSequence subSequence(int x,int y){++accessed;return "oversized";}
                public String toString(){++accessed;return "oversized";}
            };
        }
        @Override public CharSequence getSelectedText(int flags){
            if(positions==1&&event.equals("oversizeSelected"))return oversized();
            return super.getSelectedText(flags);
        }
        @Override public CharSequence getTextBeforeCursor(int n,int flags){
            if(positions==1&&event.equals("oversizeLeft"))return oversized();
            return super.getTextBeforeCursor(n,flags);
        }
        @Override public CharSequence getTextAfterCursor(int n,int flags){
            if(positions==1&&event.equals("oversizeRight"))return oversized();
            return super.getTextAfterCursor(n,flags);
        }
    }
    static void run(int api,String event){
        Field a=new Field(event),b=new Field("recover");
        WangshuIme h=new WangshuIme(a);
        h.testInfo.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
        PositionFallbackChecks.open(h);
        h.english=true;
        BackspaceGesture g=h.backspaceGesture;
        long token=g.down(0,10,100);
        h.keyHandler.tick();
        g.move(token,0,10,0);
        boolean preview=h.hintVisible&&a.text.equals("abcdeZ")&&a.start==5&&a.end==5;
        g.up(token,0,10,0);
        boolean oversized=event.startsWith("oversize");
        boolean recovered=event.equals("recover");
        boolean ok=preview&&!h.hintVisible&&a.commits==0&&a.deletes==1&&a.text.equals("abcdeZ")
                &&a.start==(recovered?5:0)&&a.end==5&&a.positions==(oversized?1:2);
        int atRelease=a.mutations();
        if(oversized)ok &= a.oversized&&a.accessed==0;
        else{
            if(!event.equals("silent"))h.onUpdateSelection(5,5,a.start,a.end,-1,-1);
            if(event.equals("twice"))h.onUpdateSelection(0,5,0,5,-1,-1);
            if(event.startsWith("other")){
                if(event.equals("otherSameRange")){b.start=0;b.end=5;}
                h.connection=b;
                if(!event.equals("otherAgain"))++h.testInfo.fieldId;
                h.testInfo.initialSelStart=b.start;
                h.testInfo.initialSelEnd=b.end;
                PositionFallbackChecks.open(h);
                if(event.equals("otherPinyin")){
                    h.english=false;h.type("ni");h.confirmCandidate();
                }else{h.english=true;h.type("x");}
                String result=event.equals("otherPinyin")?"abcdef你Z":event.equals("otherSameRange")?"xfZ":"abcdefxZ";
                ok &= b.text.equals(result)&&b.commits==1&&b.deletes==0&&a.mutations()==atRelease;
            }else if(recovered||event.startsWith("after")){
                if(event.equals("afterBlocked")){
                    h.type("x");
                    ok &= a.mutations()==atRelease&&a.text.equals("abcdeZ");
                }
                if(!recovered){
                    a.start=a.end=3;
                    h.onViewClicked(false);
                    h.onUpdateSelection(0,5,3,3,-1,-1);
                    ok &= a.mutations()==atRelease; // movement cannot replay a key
                }
                if(h.heldKey().isEmpty())h.type("x");else h.boundDraft().run();
                ok &= a.commits==1&&a.deletes==1&&a.text.equals(recovered?"abcdexZ":"abcxdeZ");
            }else{
                switch(event){
                    case "candidate" -> {h.english=false;h.type("ni");h.confirmCandidate();}
                    case "raw" -> {h.english=false;h.type("ni");h.confirmRaw();}
                    case "space" -> h.confirmSpace();
                    case "symbol" -> {h.math=true;h.capturePanelAction("symbol").run();}
                    case "enter" -> h.confirmEnter();
                    case "tap" -> tap(h);
                    case "click" -> h.captureKey(3).run();
                    default -> h.type("x");
                }
                ok &= a.mutations()==atRelease&&a.text.equals("abcdeZ")&&a.start==0&&a.end==5;
            }
        }
        check(ok,"prefix-follow "+api+"/"+event+" preview="+preview+" atRelease="+atRelease
                +" attempts="+a.mutations()+" commits="+a.commits+" deletes="+a.deletes+" selection="+a.start+"/"+a.end
                +" size="+a.text.length()+" other="+b.commits+" pending="+h.heldKey().length()
                +" preedit="+h.buffer.length()+" oversize="+a.oversized+" accessed="+a.accessed);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"oversizeLeft","oversizeRight","oversizeSelected","silent","notice",
                    "twice","throw","ignored","candidate","raw","space","symbol","enter","tap","click",
                    "recover","afterClick","afterBlocked","other","otherSameRange","otherAgain","otherPinyin"})
                run(api,event);
        }
        System.out.println("PREFIX FOLLOW "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=44||failures!=0)throw new AssertionError("prefix follow");
    }
 }

 public static final class PrefixRebind {
    static final class Field extends PrefixFollow.Field {
        Runnable atCollapse;
        Field(){super("refused");}
        @Override public boolean setSelection(int a,int b){
            if(positions==1&&atCollapse!=null){
                Runnable action=atCollapse;
                atCollapse=null;
                ++positions;
                action.run();
                return false;
            }
            return super.setSelection(a,b);
        }
    }
    final Field a=new Field();
    final WangshuIme h=new WangshuIme(a);
    final EditorInfo info=h.testInfo;
    void view(boolean restarting){
        // Run only the observer posted by this view. No clipboard tasks.
        int at=h.keyHandler.posts.size();
        h.onStartInputView(info,restarting);
        if(h.keyHandler.posts.size()>at)h.keyHandler.posts.remove(at).run();
    }
    void start(boolean restarting){
        info.initialSelStart=a.start;
        info.initialSelEnd=a.end;
        h.onStartInput(info,restarting);
        view(restarting);
        h.english=true;
    }
    void hide(boolean show){
        h.visible=false;
        h.onWindowHidden();
        h.visible=true;
        if(show)h.onWindowShown();
    }
    void replaceField(String event){
        switch(event){
            case "name" -> info.fieldName="field-b";
            case "app" -> info.packageName="synthetic.other";
            default -> info.fieldId=202;
        }
        if(!event.equals("newSameText"))a.text="123456!";
        a.start=0;a.end=5;
        if(event.equals("otherPrivate"))info.inputType=129;
    }
    void reenter(String event){
        switch(event){
            case "reenterType" -> h.type("w");
            case "reenterHide" -> hide(false);
            case "reenterNew" -> {replaceField(event);start(false);}
            default -> start(event.equals("reenterRestart"));
        }
    }
    void verify(int api,String event){
        info.packageName="synthetic.ime";
        info.fieldName="field-a";
        info.fieldId=101;
        info.inputType=1;
        start(false);
        if(event.startsWith("reenter"))a.atCollapse=()->reenter(event);
        BackspaceGesture g=h.backspaceGesture;
        long token=g.down(0,10,100);
        h.keyHandler.tick();
        g.move(token,0,10,0);
        boolean preview=h.hintVisible&&a.text.equals("abcdeZ")&&a.start==5&&a.end==5;
        g.up(token,0,10,0);
        boolean initial=preview&&a.commits==0&&a.deletes==1&&a.start==0&&a.end==5&&a.positions==2
                &&a.atCollapse==null&&g.phase()==BackspaceGesture.Phase.IDLE;
        h.onUpdateSelection(5,5,0,5,-1,-1);
        Runnable prior=null;
        if(event.startsWith("draft")){
            h.type("m");
            initial &= a.commits==0&&h.heldKey().equals("m");
            prior=h.boundDraft();
        }
        int priorReads=a.bodyReads+a.receipts;
        int deliberate=0;
        String expected=null;
        switch(event){
            case "hide","show" -> {hide(event.equals("show"));view(false);}
            case "finishView" -> {h.onFinishInputView(false);view(true);}
            case "view","reenterHide" -> view(true);
            case "restart" -> start(true);
            case "fresh","draftSame" -> start(false);
            case "finish" -> {h.onFinishInput();start(false);}
            case "focus" -> h.onViewClicked(true);
            case "rebind" -> {h.onUnbindInput();h.onBindInput();start(false);}
            case "private","privateBack" -> {
                info.inputType=129;
                h.onViewClicked(false);
                initial &= h.password&&h.heldKey().isEmpty()&&priorReads==a.bodyReads+a.receipts;
                if(event.equals("privateBack")){info.inputType=1;start(true);}
            }
            case "noLearn" -> {info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;start(true);}
            case "newRange","newCaret" -> {
                a.start=event.equals("newRange")?1:3;
                a.end=event.equals("newRange")?4:3;
                start(false);
                h.onViewClicked(false);
                h.onUpdateSelection(0,5,a.start,a.end,-1,-1);
                expected=event.equals("newRange")?"axeZ":"abcxdeZ";
            }
            case "id","name","app","hideNew","newSameText","otherPrivate","draftNew" -> {
                if(event.equals("hideNew"))hide(false);
                replaceField(event);
                start(false);
                expected=event.equals("newSameText")?"xZ":"x6!";
            }
            case "reenterNew" -> expected="x6!";
            case "awayBack" -> {
                replaceField(event);
                start(false);
                h.type("q");
                initial &= a.text.equals("q6!")&&a.commits==1;
                deliberate=1;
                a.text="abcdeZ";a.start=0;a.end=5;
                info.fieldId=101;
                start(false);
            }
        }
        if(prior!=null)prior.run();
        initial &= a.commits==deliberate&&h.heldKey().isEmpty();
        h.onUpdateSelection(a.start,a.end,a.start,a.end,-1,-1);
        h.english=true;
        h.type("x");
        boolean restricted=event.equals("private")||event.equals("noLearn")||event.equals("otherPrivate");
        boolean safe=initial&&a.deletes==1&&a.positions==2;
        if(restricted)safe &= priorReads==a.bodyReads+a.receipts&&h.heldKey().isEmpty();
        if(expected==null)safe &= a.text.equals("abcdeZ")&&a.commits==deliberate&&a.start==0&&a.end==5;
        else safe &= a.text.equals(expected)&&a.commits==deliberate+1;
        check(safe,"prefix-rebind "+api+"/"+event+" ready="+initial+" protected="+(expected==null)
                +" private="+restricted+" reads="+(a.bodyReads+a.receipts-priorReads)+" commits="+(a.commits-deliberate)
                +" size="+a.text.length()+" selection="+a.start+"/"+a.end+" held="+h.heldKey().length());
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"hide","show","finishView","view","restart","fresh","finish","focus",
                    "rebind","private","privateBack","noLearn","reenterType","reenterStart","reenterRestart",
                    "reenterHide","id","name","app","hideNew","reenterNew","newRange","newCaret",
                    "newSameText","otherPrivate","awayBack","draftSame","draftNew"})
                new PrefixRebind().verify(api,event);
        }
        System.out.println("PREFIX REBIND "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=56||failures!=0)throw new AssertionError("prefix rebind");
    }
 }

 public static final class PrefixMove {
    static boolean arm(PrefixRebind f) {
        f.info.packageName="synthetic.ime";
        f.info.fieldName="field-a";
        f.info.fieldId=101;
        f.info.inputType=1;
        f.start(false);
        return reject(f.h,f.a);
    }

    static boolean reject(WangshuIme h,PrefixFollow.Field field) {
        BackspaceGesture g=h.backspaceGesture;
        long token=g.down(0,10,100);
        h.keyHandler.tick();
        g.move(token,0,10,0);
        boolean preview=h.hintVisible&&field.start==5&&field.end==5;
        g.up(token,0,10,0);
        h.onUpdateSelection(5,5,0,5,-1,-1);
        return preview&&field.commits==0&&field.deletes==1&&field.start==0&&field.end==5
                &&field.positions==2&&field.text.equals("abcdeZ")&&g.phase()==BackspaceGesture.Phase.IDLE;
    }

    static void reopen(PrefixRebind f,PrefixFollow.Field live,boolean restart) {
        WangshuIme h=f.h;
        h.connection=live;
        f.info.initialSelStart=live.start;
        f.info.initialSelEnd=live.end;
        h.onStartInput(f.info,restart);
        f.view(restart);
        h.english=true;
    }

    static void one(int api,String event) {
        PrefixRebind f=new PrefixRebind();
        WangshuIme h=f.h;
        boolean ready=arm(f);
        int released=f.a.mutations();
        PrefixFollow.Field second=new PrefixFollow.Field("refused");
        PrefixFollow.Field active=f.a;
        boolean wrapper=event.startsWith("wrapper")||event.startsWith("collected");
        if(wrapper) {
            if(event.startsWith("collected")) {
                h.forgetPrefixConnectionsForTest();
                f.info.fieldId=202;
                reopen(f,second,false);
                ready &= reject(h,second);
                f.info.fieldId=101;
            }
            active=new PrefixFollow.Field("refused");
            active.text="abcdeZ";
            active.start=0;active.end=5;
        }
        final PrefixFollow.Field current=active;
        reopen(f,current,true);
        boolean user=event.equals("selected")||event.equals("selectedReverse")||event.equals("wrapperSelected")
                ||event.equals("collectedCaret");
        boolean reenter=event.startsWith("during");
        if(event.equals("draftRange")) {
            h.onUpdateSelection(0,5,0,5,-1,-1);
            h.type("x");
            ready &= h.heldKey().equals("x")&&current.commits==0;
        }
        int from=0,to=5;
        switch(event) {
            case "reverse" -> {from=5;to=0;}
            case "same","wrapper","collected","sameClick" -> {}
            case "selectedReverse" -> {from=4;to=1;}
            case "collectedCaret" -> {from=3;to=3;}
            default -> {from=1;to=4;}
        }
        if(!event.equals("noClick")&&!event.equals("same"))h.onViewClicked(false);
        current.start=from;
        current.end=to;
        if(!event.equals("noMove"))h.onUpdateSelection(0,5,from,to,-1,-1);
        h.onUpdateSelection(from,to,from,to,-1,-1);
        if(event.equals("twoMoves")) {
            current.start=2;
            h.onUpdateSelection(1,4,2,4,-1,-1);
        }
        int calls=current.mutations(),probes=current.receipts,reads=current.bodyReads;
        int secondPrior=second.mutations();
        boolean[] entered={false};
        if(reenter)current.extractHook=()->{
            entered[0]=true;
            switch(event) {
                case "duringSwitch" -> h.connection=second;
                case "duringIdentity" -> f.info.fieldId=404;
                case "duringPassword" -> {f.info.inputType=129;h.onViewClicked(false);}
                case "duringPrivate" -> f.info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                case "duringHide" -> f.hide(false);
                case "duringRange" -> {current.start=0;current.end=5;}
                case "duringNotice" -> h.onUpdateSelection(1,4,0,5,-1,-1);
                default -> throw new AssertionError(event);
            }
        };
        if(event.equals("draftRange"))h.boundDraft().run();else h.type("x");
        int attempts=current.mutations()-calls;
        int checks=current.receipts-probes;
        boolean ok=ready&&reenter==entered[0]&&second.mutations()==secondPrior
                &&(!wrapper||f.a.mutations()==released)&&current.bodyReads==reads;
        if(user) {
            String expected=from==to?"abcxdeZ":"axeZ";
            ok &= attempts==1&&current.commits==1&&current.text.equals(expected)&&checks>=2;
        }else ok &= attempts==0&&current.commits==0&&current.text.equals("abcdeZ");
        if(event.equals("duringPassword")||event.equals("duringPrivate"))
            ok &= h.heldKey().isEmpty()&&checks==(api>=31?2:1);
        check(ok,"prefix-move "+api+"/"+event+" ready="+ready+" user="+user+" hook="+entered[0]
                +" probes="+checks+" body="+(current.bodyReads-reads)+" attempts="+attempts
                +" size="+current.text.length()+" held="+h.heldKey().length());
    }

    // A full veto table must not evict a selected field to make room
    // for another uncertain mutation. Ordinary keys stay independent.
    static void capacity(int api,String event) {
        PrefixRebind f=new PrefixRebind();
        WangshuIme h=f.h;
        boolean ready=arm(f);
        PrefixFollow.Field[] fields=new PrefixFollow.Field[32];
        fields[0]=f.a;
        for(int i=1;i<fields.length;i++) {
            fields[i]=new PrefixFollow.Field("refused");
            f.info.fieldId=101+i;
            reopen(f,fields[i],false);
            ready &= reject(h,fields[i]);
        }
        int full=h.pendingPrefixesForTest();
        boolean ok=ready&&full==fields.length;
        PrefixFollow.Field next=new PrefixFollow.Field("refused");
        if(event.equals("capacityRelease")) {
            f.info.fieldId=101;
            f.a.start=f.a.end=3;
            reopen(f,f.a,false);
            h.onViewClicked(false);
            h.onUpdateSelection(0,5,3,3,-1,-1);
            h.type("x");
            ok &= f.a.commits==1&&f.a.text.equals("abcxdeZ")&&h.pendingPrefixesForTest()==full-1;
            f.info.fieldId=333;
            reopen(f,next,false);
            ok &= reject(h,next)&&h.pendingPrefixesForTest()==full;
        }else{
            f.info.fieldId=333;
            reopen(f,next,false);
            BackspaceGesture g=h.backspaceGesture;
            long token=g.down(0,10,100);
            h.keyHandler.tick();
            g.move(token,0,10,0);
            g.up(token,0,10,0);
            ok &= !h.hintVisible&&next.positions==0&&next.deletes==1&&next.commits==0
                    &&next.text.equals("abcdeZ")&&next.start==5&&next.end==5&&h.pendingPrefixesForTest()==full;
            if(event.equals("capacityType")) {
                h.onUpdateSelection(6,6,5,5,-1,-1);
                h.type("x");
                ok &= next.text.equals("abcdexZ")&&next.commits==1;
            }
        }
        f.info.fieldId=102;
        reopen(f,fields[1],false);
        h.onUpdateSelection(0,5,0,5,-1,-1);
        h.type("x");
        for(int i=1;i<fields.length;i++)ok &= fields[i].commits==0&&fields[i].text.equals("abcdeZ");
        check(ok,"prefix-move "+api+"/"+event+" ready="+ready+" full="+full+" now="+h.pendingPrefixesForTest()
                +" positions="+next.positions+" attempts="+next.commits+" remaining="+next.text.length());
    }

    public static void main(String[] args) {
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}) {
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"same","sameClick","reverse","noClick","noMove","twoMoves","draftRange",
                    "selected","selectedReverse","wrapper","wrapperSelected","collected","collectedCaret",
                    "duringSwitch","duringIdentity","duringPassword","duringPrivate","duringHide","duringRange","duringNotice"})
                one(api,event);
            for(String event:new String[]{"capacity","capacityType","capacityRelease"})capacity(api,event);
        }
        System.out.println("PREFIX MOVE "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=46||failures!=0)throw new AssertionError("prefix move");
    }
 }

 public static final class PrefixNotice {
    static void verify(int api,String event) {
        PrefixRebind f=new PrefixRebind();
        boolean ready=PrefixMove.arm(f);
        WangshuIme h=f.h;
        PrefixFollow.Field a=f.a;
        int prior=a.mutations();
        f.start(false);
        h.onViewClicked(false);
        a.start=event.equals("changed")?3:1;
        a.end=event.equals("changed")?3:4;
        h.onUpdateSelection(0,5,a.start,a.end,-1,-1);
        if(event.equals("roundTrip")) {
            a.start=2;
            a.end=5;
            h.onUpdateSelection(2,5,2,5,-1,-1);
        }
        // A stationary update can describe a different target. We must
        // bind to the actual movement, including every intervening notice.
        a.start=1;
        a.end=4;
        h.onUpdateSelection(1,4,1,4,-1,-1);
        h.onUpdateSelection(1,4,1,4,-1,-1);
        int probes=a.receipts;
        h.type("x");
        int attempts=a.mutations()-prior;
        boolean insert=event.equals("stable");
        boolean ok=ready&&(insert?attempts==1&&a.commits==1&&a.text.equals("axeZ")&&a.receipts-probes>=2
                :attempts==0&&a.commits==0&&a.text.equals("abcdeZ")&&a.start==1&&a.end==4);
        check(ok,"prefix-notice "+api+"/"+event+" ready="+ready+" user="+insert+" probes="+(a.receipts-probes)
                +" attempts="+attempts+" size="+a.text.length()+" held="+h.heldKey().length());
    }
    public static void main(String[] args) {
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}) {
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"stable","changed","roundTrip"})verify(api,event);
        }
        System.out.println("PREFIX NOTICE "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=6||failures!=0)throw new AssertionError("prefix notice");
    }
 }

 public static final class PreeditVisit {
    final PositionFallbackChecks.DraftEditor a=field("AZ"),b=field("BZ");
    final WangshuIme h=new WangshuIme(a);
    final EditorInfo info=h.testInfo;
    int visitReads;

    static PositionFallbackChecks.DraftEditor field(String text) {
        PositionFallbackChecks.DraftEditor value=new PositionFallbackChecks.DraftEditor();
        value.readable=true;
        value.text=text;
        value.start=value.end=1;
        return value;
    }
    void original(){
        info.packageName="synthetic.ime";
        info.fieldName="field-a";
        info.fieldId=101;
        info.inputType=1;
        info.imeOptions=0;
        info.initialSelStart=info.initialSelEnd=1;
        h.connection=a;
    }
    int reads(){return a.bodyReads+a.receipts+b.bodyReads+b.receipts;}
    void visit(){
        int before=reads();
        h.onViewClicked(false);  // no focus hint and no selection event
        visitReads+=reads()-before;
    }
    void one(int api,String event) {
        original();
        PositionFallbackChecks.open(h);
        h.type("ni");
        h.captureRow();
        Runnable oldSpace=h.captureKey(1);
        boolean ready=h.buffer.toString().equals("ni")&&a.commits==0&&a.compositions==0;
        String expected="AZ";
        boolean revoked=false,local=true;
        if(event.startsWith("same")){
            visit();
            local=h.buffer.toString().equals("ni");
            if(event.equals("sameRow")){h.commitRow();expected="A你Z";}
            else {
                if(event.equals("sameMore"))h.hardware('h');
                h.confirmRaw();
                expected=event.equals("sameMore")?"AnihZ":"AniZ";
            }
        }else if(event.equals("nested")){
            h.nextInfo=()->{
                info.fieldId=202;
                a.text="BZ";
                h.onStartInput(info,false);
                h.hardware('h');
                EditorInfo retired=new EditorInfo();
                retired.fieldId=303;
                return retired;
            };
            h.onViewClicked(false);
            local=h.buffer.toString().equals("h");
            h.confirmRaw();
            expected="BhZ";
        }else{
            switch(event){
                case "name" -> info.fieldName="field-b";
                case "app" -> info.packageName="synthetic.other";
                case "noLearn" -> info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                case "owner" -> h.connection=b;
                default -> info.fieldId=202;
            }
            boolean key=event.equals("crossKey")||event.equals("confirmB");
            if(key)a.text="BZ";
            visit();
            revoked=h.buffer.length()==0;
            local=revoked;
            if(key){
                h.hardware('h');
                local &= h.buffer.toString().equals("h")&&a.text.equals("BZ")&&a.commits==0;
            }
            if(event.equals("confirmB")){
                h.confirmRaw();
                expected="BhZ";
            }else{
                if(key)a.text="AZ";
                original();
                visit();
                local &= h.buffer.length()==0;
                if(event.equals("queued"))oldSpace.run();
                else if(event.equals("name")||event.equals("owner"))h.commitRow();
                else h.confirmRaw();
            }
        }
        int wanted=expected.equals("AZ")?0:1;
        boolean ok=ready&&local&&visitReads==0&&h.buffer.length()==0&&a.text.equals(expected)
                &&a.commits==wanted&&a.mutations()==wanted&&b.mutations()==0&&b.text.equals("BZ");
        check(ok,"preedit-visit "+api+"/"+event+" ready="+ready+" retired="+revoked+" local="+local
                +" clickReads="+visitReads+" first="+a.mutations()+" second="+b.mutations()
                +" expected="+wanted+" size="+a.text.length()+" pending="+h.buffer.length());
    }
    public static void main(String[] args) {
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}) {
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"sameRaw","sameMore","sameRow","id","name","app","noLearn",
                    "owner","crossKey","confirmB","nested","queued"})new PreeditVisit().one(api,event);
        }
        System.out.println("PREEDIT VISIT "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=24||failures!=0)throw new AssertionError("preedit visit");
    }
 }

 // A physical key, click on a queued control, direct command or stationary
 // selection receipt may be the sole evidence of a visit to another editor.
 public static final class PreeditEvents {
    final PreeditVisit p=new PreeditVisit();
    final WangshuIme h=p.h;
    final EditorInfo info=p.info;
    final PositionFallbackChecks.DraftEditor a=p.a,b=p.b;

    void notice(){h.onUpdateSelection(1,1,1,1,-1,-1);}
    void newInput(){
        info.fieldId=202;
        h.connection=b;
        h.onStartInput(info,false);
        h.hardware('h');
    }
    boolean special(int code,boolean up){
        android.view.KeyEvent e=new android.view.KeyEvent(33,34,up?1:0,code,0,0,7,0);
        return up?h.onKeyUp(code,e):h.onKeyDown(code,e);
    }
    void one(int api,String event){
        p.original();
        if(event.equals("channel"))info.packageName="org.wangshu.ime";
        PositionFallbackChecks.open(h);
        h.type("ni");
        h.captureRow();
        Runnable space=h.captureKey(1),letter=h.captureKey(0);
        boolean ready=h.buffer.toString().equals("ni")&&a.mutations()==0&&b.mutations()==0;
        String first="AZ",second="BZ",pending="";
        int before=p.reads();
        boolean local,handled=true;
        int observed;
        if(event.equals("sameOwnerNested")||event.equals("freshNested")){
            h.connectionHook=this::newInput;
            if(event.equals("sameOwnerNested"))h.onViewClicked(false);else h.hardware('x');
            observed=p.reads()-before;
            local=h.buffer.toString().equals("h")&&b.mutations()==0;
            h.confirmRaw();
            second="BhZ";
        }else if(event.startsWith("same")){
            switch(event){
                case "sameAction" -> {info.actionId=3;info.imeOptions=EditorInfo.IME_ACTION_SEARCH;}
                case "sameType" -> info.inputType=0;
                case "sameLayout" -> info.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
                case "sameUnknown" -> h.nextInfo=()->null;
                case "sameMissing" -> {h.connection=null;h.nextInfo=()->null;}
                case "sameOwnerMissing" -> h.connection=null;
            }
            if(event.equals("sameNotice"))notice();
            else if(event.equals("sameCommand"))h.commandButton();
            else h.onViewClicked(false);
            observed=p.reads()-before;
            info.actionId=0;
            p.original();
            if(event.equals("sameCommand")){
                pending="\\";
                local=h.buffer.toString().equals(pending);
            }else{
                local=h.buffer.toString().equals("ni")&&observed==0;
                h.confirmRaw();
                first="AniZ";
            }
        }else if(event.startsWith("fresh")||event.equals("letterReturn")){
            boolean other=event.equals("freshConnection"),secret=event.equals("freshPassword");
            if(other)h.connection=b;
            else {
                a.text=first="BZ";
                if(secret)info.inputType=129;
                else if(event.equals("freshNoLearn"))info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                else info.fieldId=202;
            }
            handled=h.hardware('h');
            observed=p.reads()-before;
            if(secret){
                first="BhZ";
                local=h.password&&h.suppressClipboardUntilChange&&observed==0;
            }else{
                local=h.buffer.toString().equals("h")&&a.mutations()+b.mutations()==0;
                if(event.equals("freshNoLearn")){
                    pending="h";
                    local &= observed==0;
                }else if(event.equals("letterReturn")){
                    a.text=first="AZ";
                    p.original();
                    h.confirmRaw();
                }else{
                    h.confirmRaw();
                    if(other)second="BhZ";else first="BhZ";
                }
            }
            space.run();
        }else{
            switch(event){
                case "noticeName" -> info.fieldName="field-b";
                case "noticePackage" -> info.packageName="synthetic.other";
                case "noticePassword" -> info.inputType=129;
                case "noticeNoLearn" -> info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
                case "noticeConnection" -> h.connection=b;
                case "channel" -> VoiceEditChannel.open(info);
                case "firstOnly" -> h.nextInfo=()->{
                    EditorInfo transientField=new EditorInfo();
                    transientField.fieldId=202;
                    return transientField;
                };
                case "ownerOnly" -> {h.connection=b;h.connectionHook=()->h.connection=a;}
                default -> info.fieldId=202;
            }
            switch(event){
                case "keySpace" -> handled=h.hardware(' ');
                case "keyDigit" -> handled=h.hardware('1');
                case "keyPunct" -> handled=h.hardware(',');
                case "keyDelete" -> handled=special(android.view.KeyEvent.KEYCODE_DEL,false);
                case "keyEscape" -> handled=special(android.view.KeyEvent.KEYCODE_ESCAPE,false);
                case "keyEnter" -> {
                    handled=special(android.view.KeyEvent.KEYCODE_ENTER,false);
                    handled &= special(android.view.KeyEvent.KEYCODE_ENTER,true);
                }
                case "firstOnly","ownerOnly" -> handled=h.hardware('h');
                case "oldLetter" -> letter.run();
                case "queued" -> space.run();
                case "raw" -> h.confirmRaw();
                case "candidate" -> h.commitRow();
                case "command" -> h.commandButton();
                default -> notice();
            }
            observed=p.reads()-before;
            local=h.buffer.length()==0&&a.mutations()+b.mutations()==0&&observed==0;
            if(event.equals("noticePassword"))local &= h.password;
            // The two fields can have identical document contents and offsets.
            // Re-enter A without a new lifecycle event and dispatch an old action.
            p.original();
            info.extras=null;
            space.run();
            h.commitRow();
            h.confirmRaw();
        }
        int one=first.length()>2?1:0,two=second.length()>2?1:0;
        boolean ok=ready&&local&&handled&&pending.contentEquals(h.buffer)
                &&a.text.equals(first)&&b.text.equals(second)&&a.mutations()==one&&a.commits==one
                &&b.mutations()==two&&b.commits==two&&a.finishes+b.finishes==0;
        check(ok,"preedit-events "+api+"/"+event+" ready="+ready+" local="+local+" handled="+handled
                +" reads="+observed+" writes="+a.mutations()+"/"+b.mutations()+" expected="+one+"/"+two
                +" pending="+h.buffer.length()+" expectedLocal="+pending.length());
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{
                "sameID","sameAction","sameType","sameLayout","sameUnknown","sameMissing",
                "sameOwnerMissing","sameNotice","sameCommand","sameOwnerNested","freshLetter","freshConnection",
                "freshNested","freshPassword","freshNoLearn","keySpace","keyDigit","keyDelete",
                "keyEnter","keyPunct","keyEscape","queued","oldLetter","raw",
                "candidate","command","notice","noticeName","noticePackage","noticePassword",
                "noticeConnection","noticeNoLearn","channel","letterReturn","firstOnly","ownerOnly"
            })new PreeditEvents().one(api,event);
        }
        System.out.println("PREEDIT EVENTS "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=72||failures!=0)throw new AssertionError("preedit events");
    }
 }

 public static final class PreeditBoundary {
    final PreeditVisit p=new PreeditVisit();
    final WangshuIme h=p.h;
    final EditorInfo info=p.info;
    final PositionFallbackChecks.DraftEditor a=p.a,b=p.b;
    boolean key(int code,int modifiers,int repeat,boolean up){
        android.view.KeyEvent event=new android.view.KeyEvent(55,56+repeat,up?1:0,code,repeat,modifiers,3,0);
        return up?h.onKeyUp(code,event):h.onKeyDown(code,event);
    }
    void one(int api,String event){
        p.original();
        PositionFallbackChecks.open(h);
        h.type("ni");
        Runnable stale=h.captureKey(1);
        boolean ready="ni".contentEquals(h.buffer)&&a.mutations()+b.mutations()==0;
        int before=p.reads();
        boolean local=true;
        String expected="AZ";
        int code=android.view.KeyEvent.KEYCODE_DEL;
        if(event.startsWith("unbound")){
            boolean missing=event.equals("unboundMissing");
            h.connection=missing?null:b;
            h.type("x");
            // The unbound inner action must not mutate another owner's
            // local text. A confirmed visit still ends its permission.
            local="ni".contentEquals(h.buffer)&&p.reads()==before&&a.mutations()+b.mutations()==0;
            p.original();
            if(missing){
                h.confirmRaw();
                expected="AniZ";
            }else if(event.equals("unboundFresh")){
                h.hardware('h');
                local &= "h".contentEquals(h.buffer);
                h.confirmRaw();
                expected="AhZ";
            }else stale.run();
        }else if(event.equals("sameAnchor")){
            h.anchor(1,1,-1);
            local="ni".contentEquals(h.buffer)&&p.reads()==before;
            h.confirmRaw();
            expected="AniZ";
        }else{
            info.fieldId=202;
            switch(event){
                case "moved" -> h.onUpdateSelection(1,1,0,0,-1,-1);
                case "span" -> h.onUpdateSelection(1,1,1,1,0,1);
                case "anchor" -> h.anchor(1,1,-1);
                case "movedAnchor" -> h.anchor(0,0,-1);
                case "ownerMissing" -> {h.connection=null;h.hardware('x');}
                case "system" -> {
                    // Hardware volume-up carries no printable character.
                    local=!key(24,0,0,false)&&!key(24,0,0,true)
                            &&h.delegatedDown==1&&h.delegatedUp==1;
                }
                case "ctrl","alt" -> {
                    int modifier=event.equals("alt")?android.view.KeyEvent.META_ALT_ON:android.view.KeyEvent.META_CTRL_ON;
                    local=!key(code,modifier,0,false);
                    local &= !key(code,0,1,false);
                    local &= !key(code,0,0,true)&&h.delegatedDown==2&&h.delegatedUp==1;
                }
                case "hold","late","enter","recovery" -> {
                    if(event.equals("enter"))code=android.view.KeyEvent.KEYCODE_ENTER;
                    local=key(code,0,0,false);
                    local &= key(code,0,1,false);
                    local &= key(code,0,0,true);
                    if(event.equals("late"))local &= key(code,0,2,false);
                    local &= h.delegatedDown==0&&h.delegatedUp==0;
                }
                default -> throw new AssertionError(event);
            }
            local &= h.buffer.length()==0&&a.mutations()+b.mutations()==0&&p.reads()==before;
            p.original();
            stale.run();
            if(event.equals("recovery")){
                h.hardware('h');
                h.hardware('e');
                local &= "he".contentEquals(h.buffer);
                h.confirmRaw();
                expected="AheZ";
            }
        }
        int count=expected.length()>2?1:0;
        boolean ok=ready&&local&&h.buffer.length()==0&&a.text.equals(expected)
                &&a.mutations()==count&&a.commits==count&&b.mutations()==0
                &&b.text.equals("BZ")&&a.finishes+b.finishes==0;
        check(ok,"preedit-boundary "+api+"/"+event+" local="+local+" ready="+ready
                +" reads="+(p.reads()-before)+" writes="+a.mutations()+"/"+b.mutations()+" expected="+count
                +" pending="+h.buffer.length()+" delegated="+h.delegatedDown+"/"+h.delegatedUp);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"unboundReturn","unboundFresh","unboundMissing","sameAnchor",
                    "moved","span","anchor","movedAnchor","ownerMissing","system","ctrl","alt",
                    "hold","late","enter","recovery"})new PreeditBoundary().one(api,event);
        }
        System.out.println("PREEDIT BOUNDARY "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=32||failures!=0)throw new AssertionError("preedit boundary");
    }
 }

 public static final class PreeditRepeat {
    final PreeditVisit p=new PreeditVisit();
    final WangshuIme h=p.h;
    final EditorInfo info=p.info;
    final PositionFallbackChecks.DraftEditor a=p.a,b=p.b;
    static final int DELETE=android.view.KeyEvent.KEYCODE_DEL,SPACE=android.view.KeyEvent.KEYCODE_SPACE,H=36;
    boolean down(int code,long time,int repeat,int mods){
        int unicode=code==SPACE?' ':code==H?'h':0;
        return h.onKeyDown(code,new android.view.KeyEvent(unicode,time,7,repeat,mods));
    }
    boolean up(int code,long time){
        return h.onKeyUp(code,new android.view.KeyEvent(time,time+1,1,code,0,0,7,0));
    }
    void switchField(boolean secret){
        h.connection=b;
        info.fieldId=202;
        if(secret)info.inputType=129;
        PositionFallbackChecks.open(h);
    }
    void repeat(int api,int code,String event) {
        p.original();
        PositionFallbackChecks.open(h);
        h.type("ni");
        boolean consumed=down(code,101,0,0);
        String start=code==SPACE?"A你Z":"AZ";
        int writes=code==SPACE?1:0;
        String first=code==SPACE?"":code==DELETE?"n":"nih";
        boolean ready=consumed&&first.contentEquals(h.buffer)&&a.text.equals(start)
                &&a.commits==writes&&a.mutations()==writes&&b.mutations()==0;
        boolean released=event.equals("sameFresh")||event.equals("late");
        if(released)up(code,101);
        switch(event){
            case "sameHold","sameFresh" -> {}
            case "restart" -> h.onStartInput(info,true);
            case "owner" -> h.connection=b;
            case "field" -> info.fieldId=202;
            case "hidden","returned" -> {
                h.visible=false;
                h.onWindowHidden();
                if(event.equals("returned")){h.visible=true;h.onWindowShown();}
            }
            case "newField","late","password" -> switchField(event.equals("password"));
            default -> throw new AssertionError(event);
        }
        int prior=p.reads();
        boolean again=event.equals("sameFresh")?down(code,202,0,0):down(code,101,1,0);
        boolean ended=released||up(code,101);
        if(event.equals("sameFresh"))up(code,202);
        int reads=p.reads()-prior;
        boolean same=event.startsWith("same");
        String local=same&&code==H?"nihh":"";
        if(same&&code==SPACE){start="A你 Z";writes=2;}
        boolean clean=a.text.equals(start)&&a.mutations()==writes&&a.commits==writes
                &&b.text.equals("BZ")&&b.mutations()==0&&h.buffer.toString().equals(local);
        int body=a.mutations()+b.mutations(),left=h.buffer.length();
        boolean fresh=true;
        if(event.equals("newField")||event.equals("late")){
            fresh=down(H,303,0,0)&&"h".contentEquals(h.buffer);
            up(H,303);
            h.confirmRaw();
            fresh &= "BhZ".equals(b.text)&&b.mutations()==1&&b.commits==1;
        }
        check(ready&&again&&clean&&fresh&&(same||(ended&&reads==0))&&a.finishes+b.finishes==0,
                "preedit-repeat "+api+"/"+event+"/"+code+" ready="+ready+" again="+again
                +" up="+ended+" clean="+clean+" reads="+reads+" writes="+body
                +" expected="+writes+" left="+left+" fresh="+fresh);
    }
    void shortcut(int api,int modifier){
        p.original();
        PositionFallbackChecks.open(h);
        h.type("ni");
        boolean passed=!down(DELETE,11,0,modifier);
        switchField(false);
        int before=p.reads();
        passed &= !down(DELETE,11,1,0);
        passed &= !up(DELETE,11);
        check(passed&&h.delegatedDown==2&&h.delegatedUp==1&&a.mutations()+b.mutations()==0
                &&before==p.reads()&&h.buffer.length()==0,"preedit-repeat "+api+"/shortcut/"+modifier
                +" delegated="+h.delegatedDown+"/"+h.delegatedUp+" writes="+(a.mutations()+b.mutations()));
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(int code:new int[]{H,SPACE,DELETE})for(String event:new String[]{"sameHold","sameFresh",
                    "restart","owner","field","hidden","returned","newField","late","password"})
                new PreeditRepeat().repeat(api,code,event);
            for(int mod:new int[]{android.view.KeyEvent.META_CTRL_ON,android.view.KeyEvent.META_ALT_ON})
                new PreeditRepeat().shortcut(api,mod);
        }
        System.out.println("PREEDIT REPEAT "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=64||failures!=0)throw new AssertionError("preedit repeat");
    }
 }

 // No previous composition. The first physical key can start one, write
 // directly or delete text. Repeats must still belong to that first field.
 public static final class PreeditFirst {
    final PreeditRepeat r=new PreeditRepeat();
    final PreeditVisit p=r.p;
    final WangshuIme h=p.h;
    final EditorInfo info=p.info;
    final PositionFallbackChecks.DraftEditor a=p.a,b=p.b;
    static final int H=PreeditRepeat.H,SPACE=PreeditRepeat.SPACE,DELETE=PreeditRepeat.DELETE;

    void start(String mode){
        p.original();
        info.initialSelStart=info.initialSelEnd=a.start=a.end=3;
        a.text="ABCZ";
        b.text="XYZ";
        b.start=b.end=2;
        if(mode.equals("secret"))info.inputType=129;
        if(mode.equals("private"))info.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
        PositionFallbackChecks.open(h);
        h.english=mode.equals("direct");
        h.rebuild();
    }
    void next(boolean secret){
        info.initialSelStart=info.initialSelEnd=2;
        info.imeOptions=0;
        info.inputType=1;
        h.english=false;
        r.switchField(secret);
        h.english=false;
        h.rebuild();
    }
    boolean otherDevice(int count){
        return h.onKeyDown(H,new android.view.KeyEvent('h',101L,8,count,0));
    }
    void first(int api,String mode,String event){
        start(mode);
        boolean local=mode.equals("pinyin")||mode.equals("private");
        boolean sensitive=mode.equals("private")||mode.equals("secret");
        int code=mode.equals("space")?SPACE:mode.equals("delete")?DELETE:H;
        boolean nested=event.equals("nested");
        if(nested)h.connectionHook=()->next(false);
        int firstRead=p.reads();
        boolean ready=r.down(code,101,0,0);
        String initial=local||nested?"ABCZ":code==DELETE?"ABZ":code==SPACE?"ABC Z":"ABChZ";
        String firstLocal=local&&!nested?"h":"";
        int firstCount=a.mutations()+b.mutations();
        ready &= initial.equals(a.text)&&"XYZ".equals(b.text)&&firstLocal.contentEquals(h.buffer)
                &&b.mutations()==0&&(!sensitive||nested||p.reads()==firstRead);
        boolean released=event.equals("sameFresh")||event.equals("late")||event.equals("newerUp");
        if(released)r.up(code,101);
        switch(event){
            case "sameHold","sameFresh","nested" -> {}
            case "restart" -> h.onStartInput(info,true);
            case "owner" -> h.connection=b;
            case "returned" -> {
                h.visible=false;h.onWindowHidden();h.visible=true;h.onWindowShown();
            }
            case "visit" -> {
                info.fieldId=202;h.onViewClicked(false);info.fieldId=101;
            }
            case "notice" -> {
                h.connection=b;h.onUpdateSelection(a.start,a.end,a.start,a.end,-1,-1);h.connection=a;
            }
            case "newField","late","password","newerUp","otherDevice" -> {
                next(event.equals("password"));
                if(event.equals("otherDevice"))ready &= otherDevice(0)&&"h".contentEquals(h.buffer);
                if(event.equals("newerUp")){
                    ready &= r.down(code,303,0,0);
                    r.up(code,303);
                }
            }
            default -> throw new AssertionError(event);
        }
        int before=p.reads(),writes=a.mutations()+b.mutations();
        String oldA=a.text,oldB=b.text;
        String pending=event.equals("otherDevice")||event.equals("newerUp")&&code==H?"h":"";
        boolean again=event.equals("sameFresh")?r.down(code,202,0,0):r.down(code,101,1,0);
        boolean ended=released||r.up(code,101);
        if(event.equals("sameFresh"))r.up(code,202);
        int reads=p.reads()-before,edits=a.mutations()+b.mutations()-writes,left=h.buffer.length();
        boolean same=event.startsWith("same");
        boolean clean;
        if(same){
            String repeated=local?"ABCZ":code==DELETE?"AZ":code==SPACE?"ABC  Z":"ABChhZ";
            clean=repeated.equals(a.text)&&"XYZ".equals(b.text)&&(local?"hh":"").contentEquals(h.buffer)
                    &&(!sensitive||reads==0)&&b.mutations()==0;
        }else{
            clean=ended&&oldA.equals(a.text)&&oldB.equals(b.text)&&pending.contentEquals(h.buffer)
                    &&edits==0&&reads==0;
        }
        boolean fresh=true;
        if(event.equals("otherDevice")){
            fresh=otherDevice(1)&&"hh".contentEquals(h.buffer);
            h.onKeyUp(H,new android.view.KeyEvent(101,102,1,H,0,0,8,0));
            h.confirmRaw();
            fresh &= "XYhhZ".equals(b.text)&&b.commits==1;
        }else if(event.equals("late")||event.equals("newField")){
            // Reusing the timestamp after release is a legitimate new DOWN.
            fresh=r.down(H,101,0,0)&&"h".contentEquals(h.buffer);
            r.up(H,101);
            h.confirmRaw();
            fresh &= "XYhZ".equals(b.text)&&b.commits==1;
        }
        check(ready&&again&&clean&&fresh,"preedit-first "+api+"/"+mode+"/"+event+" ready="+ready
                +" firstCalls="+firstCount+" again="+again+" up="+ended+" clean="+clean
                +" reads="+reads+" delta="+edits+" left="+left+" fresh="+fresh);
    }
    void shortcut(int api,int code,int modifier){
        start("pinyin");
        boolean delegated=!r.down(code,11,0,modifier);
        next(false);
        int before=p.reads();
        delegated &= !r.down(code,11,1,0);
        delegated &= !r.up(code,11);
        check(delegated&&h.delegatedDown==2&&h.delegatedUp==1&&a.mutations()+b.mutations()==0
                &&p.reads()==before&&h.buffer.length()==0,"preedit-first "+api+"/modifier/"+code+"/"+modifier
                +" delegated="+h.delegatedDown+"/"+h.delegatedUp+" edits="+(a.mutations()+b.mutations()));
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String mode:new String[]{"pinyin","direct","space","delete","private","secret"})
                for(String event:new String[]{"sameHold","sameFresh","nested","restart","owner","returned","visit",
                        "notice","newField","late","password","newerUp","otherDevice"})
                    new PreeditFirst().first(api,mode,event);
            for(int code:new int[]{H,SPACE,DELETE})
                for(int mod:new int[]{android.view.KeyEvent.META_CTRL_ON,android.view.KeyEvent.META_ALT_ON})
                    new PreeditFirst().shortcut(api,code,mod);
        }
        System.out.println("PREEDIT FIRST "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=168||failures!=0)throw new AssertionError("preedit first");
    }
 }

 public static final class PreeditRelease {
    final PreeditFirst x=new PreeditFirst();
    final WangshuIme h=x.h;
    static final int H=36,J=38,CTRL=android.view.KeyEvent.META_CTRL_ON;
    boolean down(int code,int device,int repeat,int mod){
        return h.onKeyDown(code,new android.view.KeyEvent(code==H?'h':code==J?'j':code==8?'1':0,
                101L,device,repeat,mod));
    }
    boolean up(int code,int device){
        return h.onKeyUp(code,new android.view.KeyEvent(101,111,1,code,0,0,device,0));
    }
    boolean retained(int code,int device){return h.retainsKey(device,code,101L);}
    void hide(){h.visible=false;h.onWindowHidden();}
    void step(int api,String mode,String event){
        x.start(mode);
        boolean shortcut=mode.equals("shortcut");
        boolean accepted=down(H,7,0,shortcut?CTRL:0)!=shortcut;
        int writes=x.a.mutations();
        switch(event){
            case "hide" -> hide();
            case "finish" -> h.onFinishInput();
            case "switch" -> x.next(false);
            case "password" -> x.next(true);
            case "restart" -> h.onStartInput(x.info,true);
            case "up" -> {}
            default -> throw new AssertionError(event);
        }
        boolean detached=event.equals("up")||!retained(H,7);
        boolean delivered=up(H,7)!=shortcut;
        boolean erased=!retained(H,7);
        check(accepted&&detached&&delivered&&erased&&x.a.mutations()==writes&&x.b.mutations()==0,
                "preedit-release "+api+"/"+mode+"/"+event+" accepted="+accepted+" detached="+detached
                +" delivered="+delivered+" erased="+erased);
    }
    void overlapping(int api,String event){
        x.start("pinyin");
        boolean scoped=true,paired=true,clean=true;
        if(event.equals("overflow")){
            for(int i=1;i<=33;i++)scoped &= down(H,i,0,0);
            scoped &= !retained(H,1)&&retained(H,33)&&h.buffer.length()==33;
            int before=x.p.reads();
            scoped &= down(H,1,1,0)&&h.buffer.length()==33&&before==x.p.reads();
            hide();
            for(int i=1;i<=33;i++)clean &= !retained(H,i);
            for(int i=2;i<=33;i++)paired &= up(H,i);
            // The first ticket exceeded the bound. Its stale repeat must
            // remain inert even if matching the old UP is no longer possible.
            up(H,1);
        }else if(event.equals("blocked")){
            h.type("ni");
            x.info.fieldId=202;
            scoped=down(8,7,0,0)&&h.buffer.length()==0;
            hide();
            clean=!retained(8,7);
            paired=up(8,7);
            clean &= !retained(8,7);
        }else{
            int second=event.equals("system")?24:J;
            int mod=event.equals("mixed")?CTRL:0;
            boolean delegate=second==24||mod!=0;
            scoped=down(H,7,0,0)&&down(second,7,0,mod)!=delegate;
            if(event.equals("hiddenPair")){
                hide();
                clean=!retained(H,7)&&!retained(J,7);
            }
            if(event.equals("system")){
                paired=!up(second,7)&&up(H,7);
            }else{
                paired=up(H,7)&&up(second,7)!=delegate;
            }
            clean &= !retained(H,7)&&!retained(second,7);
            scoped &= h.delegatedDown==(delegate?1:0)&&h.delegatedUp==(delegate?1:0);
        }
        check(scoped&&paired&&clean&&x.a.mutations()+x.b.mutations()==0,
                "preedit-release "+api+"/"+event+" scoped="+scoped+" paired="+paired+" clean="+clean);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String mode:new String[]{"pinyin","direct","private","secret","shortcut"})
                for(String event:new String[]{"hide","finish","switch","password","restart","up"})
                    new PreeditRelease().step(api,mode,event);
            for(String event:new String[]{"overflow","blocked","system","mixed","pair","hiddenPair"})
                new PreeditRelease().overlapping(api,event);
        }
        System.out.println("PREEDIT RELEASE "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=72||failures!=0)throw new AssertionError("preedit release");
    }
 }

 // Observe only synthetic call counts. No character or search term is retained.
 public static final class PreeditRouting {
    final PreeditFirst x=new PreeditFirst();
    final WangshuIme h=x.h;
    final PreeditRepeat r=x.r;
    static final int CONTROL=android.view.KeyEvent.META_CTRL_ON,ALT=android.view.KeyEvent.META_ALT_ON;
    static final class Search extends WangshuIme.EmojiPanel.Search {
        int letters,removals;
        @Override void append(int ignored){letters++;}
        @Override void backspace(){removals++;}
        boolean seen(int count,boolean delete){return delete?removals==count&&letters==0:letters==count&&removals==0;}
    }
    void panel(Search current){
        h.testEmoji=h.math=current!=null;
        h.emojiSearchView=current;
    }
    void one(int api,String event,boolean delete){
        int code=delete?PreeditRepeat.DELETE:PreeditRepeat.H;
        boolean search=event.startsWith("search");
        boolean bodyFirst=event.equals("searchOpening");
        boolean delegate=event.startsWith("shortcut");
        boolean released=event.startsWith("late");
        int modifier=event.endsWith("Alt")?ALT:event.endsWith("Control")?CONTROL:0;
        Search original=new Search(),replacement=new Search();
        x.start("pinyin");
        if(search&&!bodyFirst)panel(original);
        if(!search)h.type("ni");
        boolean first=r.down(code,101,0,delegate?modifier:0)!=delegate;
        if(search&&!bodyFirst)first &= original.seen(1,delete);
        if(released)first &= r.up(code,101);
        int calls=x.a.mutations()+x.b.mutations();
        switch(event){
            case "switchAlt","switchControl","lateAlt","lateControl","shortcutAlt","shortcutControl" -> x.next(false);
            case "searchNext","searchOpening" -> panel(replacement);
            case "searchClosed" -> panel(null);
            case "searchSwitch" -> {panel(null);x.next(false);panel(replacement);}
            case "searchPassword" -> {panel(null);x.next(true);}
        }
        int before=x.p.reads(),local=h.buffer.length();
        boolean again=r.down(code,101,1,modifier)!=delegate;
        boolean ended=released||r.up(code,101)!=delegate;
        boolean clean=local==h.buffer.length()&&calls==x.a.mutations()+x.b.mutations()
                &&before==x.p.reads()&&h.delegatedDown==(delegate?2:0)&&h.delegatedUp==(delegate?1:0);
        int wanted=bodyFirst||!search?0:event.equals("searchHold")?2:1;
        boolean route=original.seen(wanted,delete)&&replacement.seen(0,delete);
        if(h.emojiSearchView==replacement){
            route &= r.down(code,202,0,0)&&r.up(code,202)&&replacement.seen(1,delete);
        }
        check(first&&again&&ended&&clean&&route,"preedit-routing "+api+"/"+event+"/"+(delete?"delete":"letter")
                +" first="+first+" again="+again+" ended="+ended+" clean="+clean+" route="+route
                +" delegated="+h.delegatedDown+"/"+h.delegatedUp);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(boolean delete:new boolean[]{false,true})
                for(String event:new String[]{"addControl","addAlt","switchControl","switchAlt","lateControl","lateAlt",
                        "shortcutControl","shortcutAlt","searchHold","searchNext","searchClosed","searchOpening",
                        "searchSwitch","searchPassword","searchControl","searchAlt"})
                    new PreeditRouting().one(api,event,delete);
        }
        System.out.println("PREEDIT ROUTING "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=64||failures!=0)throw new AssertionError("preedit routing");
    }
 }

 public static final class PhraseSourceChecks {
  public static void main(String[] args){
   if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
   phraseCommitChecks();
   System.out.println("PHRASE "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
   if(checks!=16||failures!=0)throw new AssertionError("phrase source checks");
  }
 }

 // The field returns no complete snapshot. The first action must work at the
 // reported position, even before the observer starts, but cannot target a
 // silently different caret or replace another selection. Keep the historical
 // legacy and require-position expectations separate from these entries.
 public static final class OpeningVisibility {
  static int count, failed;
  static void one(int api,String phase,String kind,String event,String signal) {
    android.os.Build.VERSION.SDK_INT=api;
    PositionFallbackChecks.Field e=new PositionFallbackChecks.Field();
    // 26 has just extraction. 31/33 use only the window. 32/36 offer the fallback.
    e.primary=api==31||api==33;
    e.available=!e.primary;
    boolean secret=event.equals("password"), restricted=event.equals("private")||secret;
    boolean selected=event.equals("selected");
    boolean move=event.equals("move")||event.equals("replace");
    boolean opaque=signal.equals("opaque");
    if(opaque)e.available=e.primary=false;
    e.start=selected?2:6;
    e.end=selected?5:6;
    WangshuIme h=new WangshuIme(e);
    EditorInfo info=h.testInfo;
    if(signal.equals("missing")||signal.equals("first")||opaque)
        info.initialSelStart=info.initialSelEnd=-1;
    else if(signal.equals("moved"))info.initialSelStart=info.initialSelEnd=3;
    else {info.initialSelStart=e.start;info.initialSelEnd=e.end;}
    if(kind.endsWith("nter"))info.inputType|=android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE;
    if(secret)info.inputType=129;
    if(event.equals("private"))info.imeOptions|=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
    h.visible=phase.equals("already")||phase.equals("early");
    int openReads=e.reads+e.windows;
    h.onStartInput(info,false);
    if(!phase.equals("early")){
      h.visible=true;
      h.onStartInputView(info,false);
      if(!phase.equals("queued"))for(Runnable r:new java.util.ArrayList<>(h.keyHandler.posts)) {
        h.keyHandler.posts.remove(r);r.run();
      }
    }
    if(signal.equals("duplicate")||signal.equals("moved")||signal.equals("first"))
        h.onUpdateSelection(info.initialSelStart,info.initialSelEnd,e.start,e.end,-1,-1);
    boolean preedit=kind.equals("candidate")||kind.equals("raw");
    if(preedit)h.type("ni");
    Runnable action=sendAction(h,kind);
    int reads=e.reads,win=e.windows;
    boolean[] fired={false};
    if(move)h.connectionHook=()->{
        fired[0]=true;
        e.start=event.equals("replace")?2:3;
        e.end=event.equals("replace")?5:3;
    };
    action.run();
    int sync=e.reads-reads+e.windows-win;
    boolean written=e.commits!=0;
    boolean deny=move||opaque;
    boolean correct=e.text.equals(deny?"abcdefZ":(selected?"ab":"abcdef")+guardedText(kind)+(selected?"fZ":"Z"));
    boolean ok=(!move||fired[0])&&correct&&e.commits==(deny?0:1)&&e.deletes+e.positions+e.pointDeletes+e.compositions==0;
    if(restricted)ok &= e.reads+e.windows==openReads;
    if(opaque)ok &= preedit?"ni".contentEquals(h.buffer):"x".equals(h.heldKey());
    count++;if(!ok)failed++;
    String label=signal.isEmpty()?"visibility":"opening-signals";
    System.out.println((ok?"PASS ":"FAIL ")+label+" "+api+"/"+phase+"/"+kind+"/"+event
        +(signal.isEmpty()?"":"/"+signal)
        +" fired="+fired[0]+" calls="+e.commits+" sync="+sync+" correct="+correct
        +" unsafe="+(deny&&written)+" denied="+(!deny&&!written)
        +(signal.isEmpty()?"":" preedit="+h.buffer.length()+" held="+h.heldKey().length()));
  }
  public static void main(String[] args) {
    for(int api:new int[]{26,31,32,33,36})
      for(String phase:new String[]{"already","queued","shown"}) {
        for(String kind:new String[]{"key","text","hard","number","enter","hardEnter","candidate","raw","symbol","emoji","favorite"})
          for(String event:new String[]{"caret","selected","move","replace"})one(api,phase,kind,event,"");
        for(String event:new String[]{"password","private"})one(api,phase,"text",event,"");
      }
    System.out.println("VISIBILITY checked="+count+" failed="+failed);
    if(count!=690||failed!=0)throw new AssertionError("visibility audit");
  }
 }
 // Use the real soft-panel branch, with a synthetic dictionary response.
 public static final class MixedDigits {
  static void one(int api,String scenario){
   android.os.Build.VERSION.SDK_INT=api;
   Connection original=new Connection("A__Z",1);
   Connection other=new Connection("Other",2);
   WangshuIme h=new WangshuIme(original);
   String prefix=switch(scenario) {
    case "ordinary" -> "ban";
    case "alias" -> "\\pi";
    case "empty" -> "";
    case "limit" -> "ban`"+"Q".repeat(124);
    case "last" -> "ban`"+"Q".repeat(123);
    default -> "ban`Q";
   };
   if(scenario.equals("selection"))original.setSelection(1,3);
   h.type(prefix);
   h.openDigits();
   boolean ok;
   if(scenario.equals("ordinary")||scenario.equals("empty")||scenario.equals("alias")){
    String raw=scenario.equals("ordinary")?"ban":"";
    ok=h.numbers&&h.digitTaps.isEmpty()&&original.text.equals("A"+raw+"__Z")
         &&(scenario.equals("alias")?prefix.contentEquals(h.buffer):h.buffer.length()==0);
   }else{
    ok=!h.numbers&&!h.math&&original.commits==0&&prefix.contentEquals(h.buffer)
       &&h.keys.rows==4&&h.digitTaps.size()==16;
    int opened=h.inputSession;
    Runnable old=h.digitTaps.get("5");
    switch(scenario){
     case "other" -> {h.connection=other;if(old!=null)old.run();}
     case "same" -> {h.testInfo.fieldId++;if(old!=null)old.run();}
     case "hidden" -> {h.visible=false;if(old!=null)old.run();}
     case "reopen" -> {
       h.onFinishInput();h.connection=other;h.onStartInput(h.testInfo,false);
       h.type("ni`R");if(old!=null)old.run();
       ok &= "ni`R".contentEquals(h.buffer);
     }
     case "retired" -> {h.digitTap("ABC");if(old!=null)old.run();ok &= h.digitTaps.isEmpty();}
     case "multi" -> {
       for(char key:"0123456789-_.".toCharArray())h.digitTap(String.valueOf(key));
       ok &= (prefix+"0123456789-_.").contentEquals(h.buffer);
     }
     case "back" -> {h.digitTap("5");h.digitTap("⌫");ok &= prefix.contentEquals(h.buffer);}
     case "unwind" -> {
       h.digitTap("⌫");h.digitTap("⌫");if(old!=null)old.run();
       ok &= "ban".contentEquals(h.buffer)&&h.digitTaps.isEmpty();
     }
     case "limit","last" -> {
       h.digitTap("5");h.digitTap("7");
       ok &= h.buffer.length()==128&&(scenario.equals("limit")?prefix:prefix+"5").contentEquals(h.buffer);
     }
     case "close","selection" -> {
       h.digitTap("5");h.digitTap("结束英段");if(old!=null)old.run();
       ok &= "ban`Q5`".contentEquals(h.buffer)&&original.commits==0&&h.digitTaps.isEmpty();
       if(ok)ok=h.insertSyntheticChoice("版Q5")&&original.commits==1
           &&original.text.equals(scenario.equals("selection")?"A版Q5Z":"A版Q5__Z");
     }
     case "abc" -> {
       h.digitTap("5");h.digitTap("ABC");h.type("R");
       ok &= "ban`Q5R".contentEquals(h.buffer)&&h.digitTaps.isEmpty();
     }
     case "final" -> {
       h.digitTap("5");ok &= h.confirmRaw();if(old!=null)old.run();
       ok &= h.digitTaps.isEmpty()&&original.text.equals("AbanQ5__Z")&&original.commits==1;
     }
     default -> throw new AssertionError(scenario);
    }
    // A changed editor retires its old preedit. A hidden but still-owned
    // surface simply cannot deliver this click.
    if(scenario.equals("same")||scenario.equals("other"))
      ok &= h.inputSession!=opened&&h.buffer.length()==0&&h.preeditOwner==null
          &&h.preeditField==null&&h.digitTaps.isEmpty();
    if(java.util.Set.of("hidden","retired").contains(scenario))
      ok &= prefix.contentEquals(h.buffer);
    if(!java.util.Set.of("close","selection","final").contains(scenario))
      ok &= original.commits==0&&original.text.equals("A__Z");
   }
   check(ok&&other.commits==0&&other.text.equals("Other")&&original.deletes==0,
         "mixed-digits "+api+"/"+scenario+" writes="+original.commits+
         " length="+h.buffer.length()+" keys="+h.digitTaps.size());
  }
  public static void main(String[] args){
   for(int api:new int[]{26,36})for(String scenario:new String[]{
       "ordinary","empty","alias","other","same","hidden","reopen","retired","multi",
       "back","unwind","limit","last","close","selection","abc","final"})one(api,scenario);
   if(checks!=34||failures!=0)throw new AssertionError("mixed digit keys "+failures+"/"+checks);
  }
 }

 public static final class OpeningSignals {
  public static void main(String[] args) {
    for(int api:new int[]{26,31,32,33,36})
      for(String phase:new String[]{"early","already","queued","shown"})
        for(String kind:new String[]{"text","candidate","raw"}) {
          for(String signal:new String[]{"duplicate","moved","first","missing","opaque"})
            for(String event:new String[]{"caret","replace"})
              OpeningVisibility.one(api,phase,kind,event,signal);
          for(String event:new String[]{"selected","move"})
            OpeningVisibility.one(api,phase,kind,event,"moved");
        }
    System.out.println("OPENING SIGNALS checked="+OpeningVisibility.count+" failed="+OpeningVisibility.failed);
    if(OpeningVisibility.count!=720||OpeningVisibility.failed!=0)throw new AssertionError("opening signals");
  }
 }

 public static void main(String[] args){
  requireOpaqueDelete=args.length>0 && args[args.length-1].equals("--require-opaque-delete");
  if(requireOpaqueDelete) args=java.util.Arrays.copyOf(args,args.length-1);
  requirePosition=args.length>0 && args[0].equals("--require-position");
  requireEditableDraft=args.length>0 && args[args.length-1].equals("--require-editable-draft");
  if(args.length!=(requirePosition?1:0)+(requireEditableDraft?1:0))
      throw new IllegalArgumentException("expected [--require-position] [--require-editable-draft]");
  if(requireEditableDraft&&!requirePosition){
      PositionFallbackChecks.draftChecks();
      System.out.println("DRAFT "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
      if(failures>0)System.exit(1);
      return;
  }
  opaqueCases=0;
  reopenedPositionChecks();
  delayedChecks();
  localSuffixChecks();
  localGuardChecks();
  openingSelectionChecks();
  firstBackspaceAfterTyping();
  compositionDeliveryChecks();
  int previousApi=android.os.Build.VERSION.SDK_INT;
  try {deletionOriginChecks();panelReceiptChecks();lateDeletionChecks();}
  finally {android.os.Build.VERSION.SDK_INT=previousApi;}

  anchorSelectionConflict();
  panelOwnership();
  oneRequestCursor();
  interleavedEditEvidence();
  completionEvidence();
  selectionOrigins();
  ownedTokenChecks();
  rangeEvidenceChecks();
  rangeChecks();
  deletionNoticeChecks();
  firstFieldEvidence();
  briefViewChanges();
  symbolAndEmojiOwnership();
  personalOwnership();
  voiceToBackspace();
  transientFieldChecks();
  cancellationDuringGesture();
  scopedEdits();
  silentKeys();
  nestedInputPrivacy();
  surfaceReentryChecks();
  sensitiveViewChecks();
  inputClientChecks();
  viewBoundaryChecks();
  foreignRangeChecks();
  keyButtons();
  initialBoundaryChecks();
  directCandidateLifetimeChecks();
  fieldOwnershipChecks();
  prefixTargetChecks();
  continuationChecks();
  bulkPreviewChecks();
  delayedTypingChecks();
  compositionBoundaryChecks();
  backspaceCaptureChecks();
  interruptedBackspaceChecks();
  firstFieldChecks();
  initialBackspaceChecks();
  repeatOwnershipChecks();
  repeatTimerChecks();
  repeatAnchorChecks();
  bulkNoticeChecks();
  Connection nearLimit=new Connection("a".repeat(32768),1);
  nearLimit.honorExtractionHints=true;
  WangshuIme bounded=new WangshuIme(nearLimit);
  check(bounded.fullSnapshot(),"exactly 32768 units remain visible to the service");
  bounded.type("ni");
  nearLimit.text+="Z";
  bounded.confirmCandidate();
  System.out.println("OBS preedit after document crossed the limit writes="+nearLimit.commits);
  check(!bounded.fullSnapshot()&&nearLimit.commits==0&&nearLimit.text.length()==32769,
        "text beyond the service snapshot limit cannot be confirmed from a clipped prefix");
  Connection scalarLimit=new Connection("a".repeat(32768),1);
  scalarLimit.honorExtractionHints=true;
  WangshuIme scalarService=new WangshuIme(scalarLimit);
  scalarService.type("ni");
  scalarLimit.text+="🧪";
  scalarService.confirmCandidate();
  check(!scalarService.fullSnapshot()&&scalarLimit.commits==0,
        "returning whole surrogate pairs cannot hide overflow from confirmation");
  Connection manyLines=new Connection("a\n".repeat(1000)+"END",2003);
  manyLines.honorExtractionHints=true;
  WangshuIme multiline=new WangshuIme(manyLines);
  boolean complete=multiline.fullSnapshot();
  multiline.type("ni");
  multiline.confirmCandidate();
  check(complete&&manyLines.text.endsWith("END你")&&manyLines.commits==1,
        "service verifies and edits the last line within the size limit");
  for(boolean delayed:new boolean[]{false,true}){
   Connection field=new Connection("ROOT",4);
   WangshuIme ime=new WangshuIme(field);
   SplitSelection split=new SplitSelection(new SplitSelection.Editor(){
    public SplitSelection.Snapshot read(){return new SplitSelection.Snapshot(field.text,field.start,field.end);}
    public boolean replace(SplitSelection.Snapshot before,int start,int end,String value,int after){
     field.setSelection(start,end);field.commitText(value,1);field.setSelection(after,after);return true;
    }
   });
   ime.personalPanel=new WangshuIme.Panel();
   ime.personalPanel.split=split;
   check(split.toggle(0,"x"),"setup confirmed split insertion");
   if(!delayed){field.start=4;field.end=5;}
   ime.onUpdateSelection(5,5,4,5,-1,-1);
   if(!delayed){
    // Host replaces our selected x with its own identical text.
    field.commitText("x",1);
    ime.onUpdateSelection(4,5,5,5,-1,-1);
   }
   boolean withdrawn=split.toggle(0,"x");
   check(delayed?withdrawn&&field.text.equals("ROOT"):
         !withdrawn&&field.text.equals("ROOTx")&&field.commits==2,
         delayed?"late selection notification with unchanged readback permits own undo":
                 "old split undo never removes an identical host replacement after an observed selection");
  }
  Connection a=new Connection("A👩🏽‍💻e\u0301Z",10),b=new Connection("B_SAFE",6);WangshuIme h=new WangshuIme(a);tap(h);check(a.text.equals("A👩🏽‍💻Z")&&a.start==8&&a.deletes==1&&b.text.equals("B_SAFE"),"actual gesture tap -> backspaceStep -> EditorActions deletes only e+combining at DOM10");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);h=new WangshuIme(a);check(h.fullSnapshot(),"production snapshotFrom accepts full Chromium sentinel");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);b=new Connection("B_SAFE",6);h=new WangshuIme(a);long t=h.backspaceGesture.down(0,10,10);h.onFinishInput();h.connection=b;h.onStartInput(new EditorInfo(),false);h.backspaceGesture.up(t,0,10,10);h.keyHandler.tick();check(a.deletes==0&&b.deletes==0&&b.commits==0,"finish/start invalidates old gesture and timer before B");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);b=new Connection("B_SAFE",6);h=new WangshuIme(a);final WangshuIme target=h;final Connection next=b;a.extractHook=()->{target.onFinishInput();target.connection=next;target.onStartInput(new EditorInfo(),false);};tap(h);check(a.deletes==0&&b.deletes==0&&a.finishes==0,"lifecycle switch inside read never dispatches delete or finish");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);b=new Connection("B_SAFE",6);h=new WangshuIme(a);final WangshuIme target2=h;final Connection next2=b;a.finishHook=()->{target2.onFinishInput();target2.connection=next2;target2.onStartInput(new EditorInfo(),false);};tap(h);check(a.deletes==0&&b.deletes==0&&b.finishes==0,"lifecycle switch inside finish never dispatches a text write");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);h=new WangshuIme(a);a.partial=0;tap(h);check(a.deletes==0&&a.finishes==0,"partial snapshot remains fail-closed through gesture");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);h=new WangshuIme(a);a.omit=true;tap(h);check(a.deletes==0&&a.finishes==0,"withheld snapshot remains fail-closed through gesture");
  a=new Connection("A👩🏽‍💻e\u0301Z",10);h=new WangshuIme(a);a.rejectFinish=true;tap(h);check(a.deletes==0&&a.finishes<=1,"refused finish remains fail-closed through gesture");
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.appendPending("ni");a.finishComposingText();h.onFinishInput();h.connection=b;h.onStartInput(new EditorInfo(),false);check(h.buffer.length()==0&&a.text.equals("A")&&a.compositions==0&&b.text.equals("B_SAFE")&&b.compositions==0&&b.finishes==0,"host finish then field switch leaves both documents unchanged and drops local ni");

  a=new Connection("A",1);h=new WangshuIme(a);h.type("n");check(a.text.equals("A")&&a.compositions==0&&a.commits==0&&h.buffer.toString().equals("n"),"first letter stays local");h.onUpdateSelection(1,1,1,1,-1,-1);h.type("i");check(h.buffer.toString().equals("ni")&&a.text.equals("A")&&a.compositions==0,"unchanged selection with no composing range does not clear local typing");
  h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.toString().equals("ni")&&a.commits==0,"late selection acknowledgment at captured preedit origin preserves newly typed local text");
  a.start=a.end=0;h.onUpdateSelection(1,1,0,0,-1,-1);check(h.buffer.length()==0&&a.text.equals("A")&&a.finishes==0,"external caret move drops local preedit without finishing or deleting host text");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.onWindowHidden();check(h.buffer.length()==0&&a.text.equals("A")&&a.commits==0&&a.compositions==0,"hide drops pending ni without host writes");
  a=new Connection("ABC",2);a.start=1;h=new WangshuIme(a);h.type("ni");tap(h);tap(h);check(h.buffer.length()==0&&a.text.equals("ABC")&&a.start==1&&a.end==2&&a.commits==0&&a.deletes==0,"local backspace to empty preserves selected host text");
  a=new Connection("ABC",2);a.start=1;h=new WangshuIme(a);h.type("ni");check(h.escape()&&h.buffer.length()==0&&a.text.equals("ABC")&&a.start==1&&a.end==2&&a.commits==0,"Escape cancellation never commits empty text over selection");
  a=new Connection("ABC",2);a.start=1;h=new WangshuIme(a);h.type("ni");h.confirmSpace();check(a.text.equals("A你C")&&a.commits==1&&a.compositions==0&&h.buffer.length()==0,"Space confirms local candidate over selection exactly once");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.confirmCandidate();check(a.text.equals("A你")&&a.commits==1&&h.buffer.length()==0,"candidate click confirms once");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.confirmEnter();check(a.text.equals("A你")&&a.commits==1&&h.buffer.length()==0,"Enter with pending candidate confirms once without newline");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.typePunctuation(',');check(a.text.equals("A你，")&&a.commits==2&&h.buffer.length()==0,"punctuation confirms candidate once then adds punctuation once");
  a=new Connection("A",1);h=new WangshuIme(a);h.noCandidates=true;h.type("qx");h.confirmSpace();check(a.text.equals("Aqx")&&a.commits==1&&h.buffer.length()==0,"no-candidate fallback confirms raw once");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni`OpenAI`");check(h.confirmRaw()&&a.text.equals("AniOpenAI")&&a.commits==1&&a.compositions==0,"explicit raw confirmation strips local grammar and commits once");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");final WangshuIme sync=h;final Connection syncA=a;a.commitHook=()->sync.onUpdateSelection(1,1,syncA.start,syncA.end,-1,-1);h.confirmSpace();check(a.text.equals("A你")&&a.commits==1&&h.buffer.length()==0,"synchronous own-commit selection callback does not invalidate accepted confirmation");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");a.rejectCommit=true;h.confirmSpace();check(a.text.equals("A")&&a.commits==1&&h.buffer.toString().equals("ni"),"explicit commit refusal keeps local preedit without retry");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");a.throwCommit=true;h.confirmSpace();check(a.commits==1,"uncertain commit is never automatically replayed");
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("ni");h.connection=b;h.confirmSpace();check(a.commits==0&&b.commits==0&&a.text.equals("A")&&b.text.equals("B_SAFE"),"connection replacement before lifecycle cannot move preedit confirmation into B");
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("ni");h.connection=b;h.type("x");check(h.buffer.toString().equals("ni")&&a.commits==0&&b.commits==0,"connection replacement cannot append new field input to old preedit");
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("ni");final WangshuIme switchCommit=h;final Connection switchB=b;a.commitHook=()->{switchCommit.onFinishInput();switchCommit.connection=switchB;switchCommit.onStartInput(new EditorInfo(),false);switchCommit.appendPending("x");};h.confirmSpace();check(a.commits==1&&b.commits==0&&h.buffer.toString().equals("x"),"accepted old commit cannot clear replacement field pending state");
  check(WangshuIme.verifiedCandidateInsertion(new SplitSelection.Snapshot("A",1,1),new SplitSelection.Snapshot("A你",2,2),"ni","你"),"learning proof recognizes local-preedit candidate insertion");
  check(!WangshuIme.verifiedCandidateInsertion(new SplitSelection.Snapshot("Ani",3,3),new SplitSelection.Snapshot("A你",2,2),"ni","你"),"learning proof does not treat existing raw-looking document text as owned composition");

  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("ni");h.connection=b;h.onStartInput(new EditorInfo(),false);check(h.buffer.length()==0&&a.text.equals("A")&&b.text.equals("B_SAFE")&&a.compositions==0&&b.commits==0,"direct start of B without finish drops A preedit locally");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");final WangshuIme nested=h;a.commitHook=()->tap(nested);h.confirmSpace();check(a.text.equals("A你")&&a.commits==1&&a.deletes==0&&h.buffer.length()==0,"reentrant backspace during confirmation cannot consume pending or committed text");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");long oldGeneration=h.shownGeneration;h.refresh();h.staleCandidate(oldGeneration);check(a.commits==0&&h.buffer.toString().equals("ni"),"old candidate display cannot confirm after refresh");
  a=new Connection("A",1);h=new WangshuIme(a);WangshuIme.DataFiles.ready=false;h.type("ni");h.confirmSpace();check(a.commits==0&&a.compositions==0&&h.buffer.toString().equals("ni"),"dictionary loading keeps preedit local and refuses premature confirmation");WangshuIme.DataFiles.ready=true;h.confirmSpace();check(a.text.equals("A你")&&a.commits==1&&h.buffer.length()==0,"readiness change resolves current candidate rather than leaking raw text");
  a=new Connection("A",1);h=new WangshuIme(a);h.english=true;h.math=true;h.voiceWork=true;try{h.commandButton();check(!h.voiceWork&&h.buffer.toString().equals("\\")&&!h.math&&a.text.equals("A")&&a.commits==0&&a.compositions==0,"math command button starts local command even when English was previously selected");}catch(IllegalStateException missing){check(false,"local math command entry is present");}
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.math=true;h.voiceWork=true;final WangshuIme cancelSwitch=h;final Connection cancelB=b;h.voiceCancelHook=()->{cancelSwitch.onFinishInput();cancelSwitch.connection=cancelB;cancelSwitch.onStartInput(new EditorInfo(),false);};try{h.commandButton();check(h.buffer.length()==0&&a.commits==0&&b.commits==0,"command button cleanup reentry cannot create pending input in replacement field");}catch(IllegalStateException missing){check(false,"bound local command cleanup is present");}
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.typePunctuation(',');h.type("h");int priorWrites=a.commits;h.onUpdateSelection(1,1,2,2,-1,-1);check(h.buffer.toString().equals("h")&&a.text.equals("A你，")&&a.start==3&&a.commits==priorWrites,"older candidate acknowledgment after punctuation preserves newer preedit by current readback");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");h.typePunctuation(',');h.type("h");a.start=a.end=0;h.onUpdateSelection(3,3,0,0,-1,-1);check(h.buffer.length()==0&&a.text.equals("A你，")&&a.commits==2,"real caret change is not mistaken for a delayed acknowledgment");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("h");a.text="B";h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.length()==0&&a.text.equals("B")&&a.commits==0,"same caret with changed document context safely drops pending text");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("h");a.omit=true;h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.length()==0&&a.commits==0&&a.deletes==0,"unavailable reconciliation snapshot drops local text without host writes");
  a=new Connection("A",1);b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("h");final WangshuIme reconcileSwitch=h;final Connection reconcileB=b;a.extractHook=()->{reconcileSwitch.onFinishInput();reconcileSwitch.connection=reconcileB;reconcileSwitch.onStartInput(new EditorInfo(),false);reconcileSwitch.type("x");};h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.toString().equals("x")&&a.commits==0&&b.commits==0,"reconciliation readback lifecycle reentry cannot clear newer B preedit");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("ni");tap(h);h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.toString().equals("n")&&a.commits==0&&a.compositions==0,"local backspace preserves the original context for delayed-notification reconciliation");
  a=new Connection("A",1);h=new WangshuIme(a);h.type("h");a.text="B";final WangshuIme sameScope=h;final Connection changedText=a;a.extractHook=()->sameScope.connectionHook=()->sameScope.preeditSnapshot=new SplitSelection.Snapshot(changedText.text,changedText.start,changedText.end);h.onUpdateSelection(0,0,1,1,-1,-1);check(h.buffer.toString().equals("h")&&h.preeditSnapshot!=null&&h.preeditSnapshot.text.equals("B")&&a.commits==0,"final owner lookup replacing same-scope same-raw pending snapshot cannot clear newer state");
  preservesPendingTarget("candidate refuses same-offset replacement", (ime,editor)->editor.text="AnewBfooC",
        WangshuIme::confirmCandidate);
  preservesPendingTarget("Space refuses silently moved selection", (ime,editor)->{editor.start=5;editor.end=8;},
        WangshuIme::confirmSpace);
  preservesPendingTarget("Enter refuses lost snapshot after selected preedit", (ime,editor)->editor.omit=true,
        WangshuIme::confirmEnter);
  preservesPendingTarget("raw confirmation refuses same-offset replacement", (ime,editor)->editor.text="AnewBfooC",
        WangshuIme::confirmRaw);
  a=new Connection("AfooBfooC",4);a.start=1;h=new WangshuIme(a);h.type("ni");
  final Connection lateText=a;h.voiceWork=true;h.voiceCancelHook=()->lateText.text="AnewBfooC";
  h.confirmSpace();
  System.out.println("OBS cleanup writes="+a.commits+" selection="+a.start+","+a.end);
  check(a.text.equals("AnewBfooC")&&a.start==1&&a.end==4&&a.commits==0&&h.buffer.toString().equals("ni"),
        "cleanup callback cannot replace newly changed selected text");
  a=new Connection("AfooBfooC",4);a.start=1;h=new WangshuIme(a);h.type("ni");
  final WangshuIme composingOwner=h;final Connection composingEditor=a;
  a.extractHook=()->{
    composingEditor.composingStart=5;composingEditor.composingEnd=8;
    composingOwner.onUpdateSelection(1,4,1,4,5,8);
  };
  confirmPendingTarget("final read must refuse an announced host composing range",h,a,WangshuIme::confirmCandidate);
  a=new Connection("AfooBfooC",4);a.start=1;b=new Connection("B_SAFE",6);h=new WangshuIme(a);h.type("ni");
  final WangshuIme readSwitch=h;final Connection readB=b;
  a.extractHook=()->{readSwitch.onFinishInput();readSwitch.connection=readB;readSwitch.onStartInput(new EditorInfo(),false);
    readSwitch.appendPending("x");};
  h.confirmSpace();
  System.out.println("OBS target read switch old writes="+a.commits+" new writes="+b.commits);
  check(a.text.equals("AfooBfooC")&&a.start==1&&a.end==4&&a.commits==0&&b.commits==0
        &&b.text.equals("B_SAFE")&&h.buffer.toString().equals("x"),
        "final target read cannot write either field or clear replacement preedit");
  a=new Connection("AfooBfooC",4);a.start=1;a.omit=true;h=new WangshuIme(a);h.type("ni");h.confirmSpace();
  check(a.text.equals("A你BfooC")&&a.commits==1&&h.buffer.length()==0,
        "editor without initial snapshot retains ordinary confirmation");
  PreeditSnapshotChecks.run();
  EarlierInsertionChecks.run();
  PositionFallbackChecks.run();
  if(requirePosition)PositionFallbackChecks.recoveryChecks();
  if(requireEditableDraft)PositionFallbackChecks.draftChecks();
  if(opaqueCases!=14)throw new AssertionError("opaque editor cases: "+opaqueCases);
  System.out.println("TOTAL "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");if(failures>0)System.exit(1);
 }

 // Replay ordinarySlide without reopening the editor after cancelling "xy".
 // Only the range receipts change. Keep its original historical check intact.
 public static final class SlideReceipts {
    static final class Field extends PositionFallbackChecks.DraftEditor {
        final boolean plainOnly;
        int styled,plain,windows;
        Field(String mode){
            plainOnly=mode.equals("plain");
            selectedReceipt=plainOnly||mode.equals("styled");
            hideSelectedWindow=plainOnly||mode.equals("missing");
        }
        @Override public CharSequence getSelectedText(int flags){
            CharSequence value=super.getSelectedText(flags);
            if(start==end)return value;
            if(flags==0)plain++;
            else{
                styled++;
                if(plainOnly)return null;
            }
            return value;
        }
        @Override public SurroundingText getSurroundingText(int left,int right,int flags){
            SurroundingText value=super.getSurroundingText(left,right,flags);
            if(start!=end&&value!=null)windows++;
            return value;
        }
    }
    static boolean touch(VoiceHoldTouchSurface surface,int action,long time,int y){
        return surface.dispatchTouchEvent(new android.view.MotionEvent(action,3,100,time,50,y));
    }
    static void run(int api,String mode){
        Field a=new Field(mode);
        WangshuIme h=new WangshuIme(a);
        PositionFallbackChecks.open(h);
        int session=h.inputSession;
        h.english=true;
        h.type("xy");
        boolean ok=h.heldKey().equals("xy")&&a.intact();
        a.readable=true;
        h.cancelHeld();
        ok &= h.heldKey().isEmpty()&&h.keyHandler.pending.isEmpty()&&a.intact();

        VoiceHoldTouchSurface surface=new VoiceHoldTouchSurface(new android.content.Context());
        android.view.View erase=new android.view.View();
        surface.backspaceController(h.backspaceGesture);
        surface.backspaceKey(erase);
        ok &= touch(surface,android.view.MotionEvent.ACTION_DOWN,100,80)
                &&erase.pressed&&surface.intercepted&&h.keyHandler.pending.size()==1;
        h.keyHandler.tick(); // first ordinary backspace; the next timer must not fire
        ok &= h.backspaceGesture.phase()==BackspaceGesture.Phase.REPEATING
                &&a.deletes==1&&a.text.equals("abcdeZ")&&a.start==5&&a.end==5;
        ok &= touch(surface,android.view.MotionEvent.ACTION_MOVE,650,4)&&h.hintVisible
                &&h.backspaceGesture.phase()==BackspaceGesture.Phase.BULK_PREVIEW
                &&h.keyHandler.pending.isEmpty()&&a.text.equals("abcdeZ")&&a.deletes==1
                &&a.positions==0&&a.commits==0&&!h.beforeCaret.hasUndo();

        ok &= touch(surface,android.view.MotionEvent.ACTION_UP,800,4)
                &&!erase.pressed&&!surface.intercepted&&!h.hintVisible
                &&h.backspaceGesture.phase()==BackspaceGesture.Phase.IDLE;
        boolean window=api>=31&&(mode.equals("ordinary")||mode.equals("styled"));
        boolean applied=window||mode.equals("styled")||mode.equals("plain");
        BeforeCaretEditor.UndoTicket ticket=h.beforeCaret.undoTicket();
        int released=a.commits,releasePositions=a.positions;
        String releaseCaret=a.start+"/"+a.end;
        ok &= (a.windows>0)==window&&a.styled==1&&a.plain==(window||mode.equals("styled")?0:1)
                &&a.batches==1&&a.ends==1&&releasePositions==(applied?1:2)
                &&released==(applied?1:0)&&(ticket!=null)==applied;
        if(applied){
            ok &= a.text.equals("Z")&&a.start==0&&a.end==0;
            if(ticket!=null){
                h.pressBulkUndo(ticket);
                ok &= !h.beforeCaret.hasUndo()&&a.commits==2&&a.text.equals("abcdeZ");
                int attempts=a.mutations();
                h.pressBulkUndo(ticket);
                ok &= a.mutations()==attempts;
            }
        }
        ok &= h.inputSession==session&&h.connection==a&&!h.beforeCaret.hasUndo()
                &&a.text.equals("abcdeZ")&&a.start==5&&a.end==5&&a.deletes==1
                &&a.commits==(applied?2:0)&&a.batches==a.ends&&a.batches==(applied?2:1);
        check(ok,"slide-receipts "+api+"/"+mode+" sameSession="+(h.inputSession==session)
                +" windows="+a.windows+" styled="+a.styled+" plain="+a.plain
                +" releaseCaret="+releaseCaret+" selections="+releasePositions
                +" releaseWrites="+released+" ticket="+(ticket!=null)+" finalWrites="+a.commits
                +" deletes="+a.deletes+" selection="+a.start+"/"+a.end);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String mode:new String[]{"ordinary","styled","plain"})run(api,mode);
            if(api>=31)run(api,"missing"); // API 26 ordinary already lacks the window
        }
        System.out.println("SLIDE RECEIPTS "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");
        if(checks!=7||failures!=0)throw new AssertionError("slide receipts");
    }
 }

 // A hardware key and a dispatched button click have no gesture Press.
 // The last connection lookup in their shared preflight can return A while
 // making B observable to the action. Identical content is not ownership.
 public static final class KeyDelete {
    static void run(int api,String kind,String route,boolean swap){
        boolean password=kind.equals("password");
        boolean noLearn=kind.startsWith("noLearn");
        boolean range=kind.endsWith("Range");
        boolean repeat=route.equals("repeat");
        DeleteSignals.Probe a=new DeleteSignals.Probe(),b=new DeleteSignals.Probe();
        a.window=b.window=true;
        if(range){a.start=1;a.end=3;}
        a.open(password?129:1,noLearn?EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING:0);
        WangshuIme h=a.h;
        h.editorActions.captureTarget();
        boolean ok=h.password==password&&h.privateInput()==(password||noLearn);
        if(repeat){
            ok &= PositionFallbackChecks.physicalDelete(h,4,100,0,false);
            ok &= a.text.equals("abcdeZ")&&a.start==5&&a.end==5&&a.deletes==1
                    &&a.pointDeletes==1&&a.commits==0&&a.finishes==1;
        }
        String original=b.text=a.text;
        int start=b.start=a.start,end=b.end=a.end;
        b.composingStart=1;b.composingEnd=3;
        int oldWrites=a.writes(),oldFinishes=a.finishes;
        boolean[] observed={false};
        Runnable click=route.equals("click")?h.captureKey(3):null;
        h.beforeAction=()->h.connectionHook=()->{
            observed[0]=true;
            if(swap)h.connection=b;
        };
        if(click!=null)click.run();
        else{
            ok &= PositionFallbackChecks.physicalDelete(h,4,100,repeat?1:0,false);
            ok &= PositionFallbackChecks.physicalDelete(h,4,100,0,true);
        }
        ok &= observed[0]&&h.connection==(swap?b:a)&&!h.beforeCaret.hasUndo()
                &&h.backspaceGesture.phase()==BackspaceGesture.Phase.IDLE;
        if(swap){
            ok &= a.text.equals(original)&&a.start==start&&a.end==end
                    &&a.writes()==oldWrites&&a.finishes==oldFinishes;
        }else if(password){
            ok &= a.down==1&&a.up==1&&a.code==DeleteSignals.DEL&&a.writes()==2;
        }else if(range){
            ok &= a.text.equals("adefZ")&&a.start==1&&a.end==1
                    &&a.commits==1&&a.writes()==1&&a.finishes==1;
        }else{
            int count=repeat?2:1;
            ok &= a.text.equals(repeat?"abcdZ":"abcdeZ")&&a.start==6-count&&a.end==a.start
                    &&a.deletes==count&&a.pointDeletes==count&&a.writes()==2*count&&a.finishes==count;
        }
        if(password)ok &= a.reads()==0&&a.selectedCalls==0&&a.finishes==0;
        ok &= b.reads()==0&&b.selectedCalls==0&&b.finishes==0&&b.writes()==0
                &&b.batches==0&&b.ends==0&&b.text.equals(original)&&b.start==start&&b.end==end
                &&b.composingStart==1&&b.composingEnd==3;
        check(ok,"key-delete "+api+"/"+kind+"/"+route+(swap?"/switch":"/same")
                +" observed="+observed[0]+" oldDeletes="+a.deletes+" oldCommits="+a.commits
                +" oldKeys="+a.down+"/"+a.up+" newReads="+b.reads()+" newSelected="+b.selectedCalls
                +" newFinish="+b.finishes+" newWrites="+b.writes()+" newKeys="+b.down+"/"+b.up);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(boolean swap:new boolean[]{false,true}){
                for(String kind:new String[]{"ordinary","noLearn","ordinaryRange","noLearnRange","password"}){
                    run(api,kind,"hardware",swap);
                    run(api,kind,"click",swap);
                }
                for(String kind:new String[]{"ordinary","noLearn"})run(api,kind,"repeat",swap);
            }
        }
        System.out.println("KEY DELETE "+checks+" checks; failures="+failures+"; synthetic host only");
        if(checks!=48||failures!=0)throw new AssertionError("key delete");
    }
 }

 // Exercise the production editing-panel button action and its actual click
 // binding. These connections record command IDs only; no clipboard exists.
 public static final class PanelKeys {
    static final class Field extends ReceiptEditor {
        int related,menus,command=-1,downs,ups,key=-1;
        @Override public SurroundingText getSurroundingText(int left,int right,int f){
            related++;
            return super.getSurroundingText(left,right,f);
        }
        @Override public CharSequence getSelectedText(int f){
            related++;
            return super.getSelectedText(f);
        }
        @Override public CharSequence getTextBeforeCursor(int n,int f){
            related++;
            return super.getTextBeforeCursor(n,f);
        }
        @Override public CharSequence getTextAfterCursor(int n,int f){
            related++;
            return super.getTextAfterCursor(n,f);
        }
        @Override public boolean performContextMenuAction(int id){
            menus++;
            command=id;
            return true;
        }
        @Override public boolean sendKeyEvent(android.view.KeyEvent event){
            if(event.action==android.view.KeyEvent.ACTION_DOWN){downs++;key=event.getKeyCode();}
            else if(event.action==android.view.KeyEvent.ACTION_UP&&key==event.getKeyCode())ups++;
            else throw new AssertionError("unexpected panel key");
            return true;
        }
        int actions(){return positions+commits+deletes+compositions+menus+downs+ups+batches+ends;}
        boolean untouched(int x,int y){
            return extractions+related+actions()+pointDeletes+finishes==0&&text.equals("abcdefZ")
                    &&start==x&&end==y;
        }
    }
    static void run(int api,String event,boolean swap){
        Field a=new Field(),b=new Field();
        boolean range=event.equals("range")||event.equals("noLearnRange");
        boolean exit=event.equals("exit");
        String label=range?"Del":exit?"选择":event;
        if(range||event.equals("复制")||event.equals("剪切")){a.start=1;a.end=3;}
        if(event.equals("←")||event.equals("→"))a.start=a.end=3;
        if(exit){a.start=5;a.end=2;}
        int start=b.start=a.start,end=b.end=a.end;
        WangshuIme h=new WangshuIme(a);
        if(event.equals("noLearnRange"))h.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
        PositionFallbackChecks.open(h);
        h.editing=true;
        h.editorActions.captureTarget();
        h.editorActions.selecting=exit;
        Runnable press=h.captureEditorKey(label);
        a.extractions=a.related=0;
        boolean[] observed={false};
        h.beforeAction=()->h.connectionHook=()->{
            observed[0]=true;
            if(swap)h.connection=b;
        };
        press.run();
        boolean ok=observed[0]&&h.connection==(swap?b:a)&&b.untouched(start,end);
        if(swap)ok &= a.untouched(start,end);
        else if(label.equals("Del")){
            ok &= a.actions()==1&&a.finishes==1&&a.end==a.start;
            if(range)ok &= a.text.equals("adefZ")&&a.start==1&&a.commits==1&&a.pointDeletes==0;
            else ok &= a.text.equals("abcdef")&&a.start==6&&a.deletes==1&&a.pointDeletes==1;
        }else{
            ok &= a.text.equals("abcdefZ")&&a.pointDeletes==0&&a.finishes==0;
            switch(label){
                case "复制","剪切","粘贴","全选" -> {
                    int id=switch(label){
                        case "复制" -> android.R.id.copy;
                        case "剪切" -> android.R.id.cut;
                        case "粘贴" -> android.R.id.paste;
                        default -> android.R.id.selectAll;
                    };
                    ok &= a.actions()==1&&a.menus==1&&a.command==id;
                }
                case "↑","↓" -> ok &= a.actions()==2&&a.downs==1&&a.ups==1
                        &&a.key==(label.equals("↑")?android.view.KeyEvent.KEYCODE_DPAD_UP:
                                                      android.view.KeyEvent.KEYCODE_DPAD_DOWN);
                case "选择" -> {
                    ok &= h.editorActions.selecting!=exit&&h.editing&&a.extractions>0;
                    if(exit)ok &= a.actions()==1&&a.positions==1&&a.start==2&&a.end==2;
                    else ok &= a.actions()==0;
                }
                case "←","→","开头","末尾" -> {
                    int caret=label.equals("←")?2:label.equals("→")?4:label.equals("开头")?0:7;
                    ok &= a.actions()==1&&a.positions==1&&a.start==caret&&a.end==caret;
                }
                default -> throw new AssertionError(event);
            }
        }
        check(ok,"panel-keys "+api+"/"+event+(swap?"/switch":"/same")
                +" observed="+observed[0]+" oldActions="+a.actions()+" oldMenu="+a.command
                +" newReads="+(b.extractions+b.related)+" newFinish="+b.finishes
                +" newActions="+b.actions()+" newMenu="+b.command+" newKeys="+b.downs+"/"+b.ups);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(boolean swap:new boolean[]{false,true})
                for(String event:new String[]{"Del","range","noLearnRange","复制","剪切","粘贴","全选",
                        "←","→","开头","末尾","↑","↓","选择","exit"})run(api,event,swap);
        }
        System.out.println("PANEL KEYS "+checks+" checks; failures="+failures+"; synthetic command counters only");
        if(checks!=60||failures!=0)throw new AssertionError("panel keys");
    }
 }

 // Use the actual cursor button listeners and synthetic MotionEvents.
 // Only the view shell, preference value and timer delivery are simulated.
 public static final class DragKeys {
    static final int DOWN=android.view.MotionEvent.ACTION_DOWN,UP=android.view.MotionEvent.ACTION_UP,
            MOVE=android.view.MotionEvent.ACTION_MOVE,CANCEL=android.view.MotionEvent.ACTION_CANCEL;
    static void run(int api,String event){
        boolean swap=event.endsWith("Switch")||event.equals("return");
        boolean again=event.startsWith("again"),reverse=event.startsWith("reverse");
        boolean rejected=event.equals("nestedReject"),tap=event.equals("tap");
        boolean early=event.equals("earlyCancel"),cancel=early||event.equals("heldCancel");
        PanelKeys.Field a=new PanelKeys.Field(),b=new PanelKeys.Field();
        a.start=b.start=reverse?5:3;
        a.end=b.end=reverse?2:3;
        WangshuIme h=new WangshuIme(a);
        h.testInfo.initialSelStart=a.start;h.testInfo.initialSelEnd=a.end;
        if(event.startsWith("noLearn"))h.testInfo.imeOptions=EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
        PositionFallbackChecks.open(h);
        h.editorActions.captureTarget();
        h.editorActions.selecting=reverse;
        WangshuIme.DragButton button=h.captureCursor();
        a.extractions=a.related=0;
        boolean ok=button.send(DOWN,100,50)&&button.pressed&&h.keyHandler.pending.size()==1;
        Runnable timer=h.keyHandler.pending.isEmpty()?null:h.keyHandler.pending.get(0);
        if(!early&&!tap)h.keyHandler.tick();
        int expected=0,caret=a.end;
        boolean[] observed={false};
        if(cancel||tap){
            ok &= button.send(tap?UP:CANCEL,early||tap?150:650,50)&&!button.pressed;
            if(timer!=null)timer.run(); // stale delivery after release
            ok &= button.send(MOVE,800,82)&&button.send(UP,900,82);
        }else{
            if(again){
                ok &= button.send(MOVE,650,66)&&button.pressed&&a.positions==1&&a.start==4&&a.end==4;
                b.start=b.end=4;
                expected=1;caret=4;
            }
            Runnable lastLookup=()->{
                observed[0]=true;
                if(swap)h.connection=b;
            };
            if(again){
                // Once moved, there is no pending-input drain. The three lookups
                // are the event guard and both checks around the skipped drain.
                h.connectionHook=()->h.connectionHook=()->h.connectionHook=lastLookup;
            }else{
                // Return A from the last guard after finishRaw and publish B
                // before the editor action. Ignore any lookups inside the drain.
                h.connectionHook=new Runnable(){
                    boolean draining;
                    public void run(){
                        if(h.pendingCommitInFlight)draining=true;
                        else if(draining){lastLookup.run();return;}
                        h.connectionHook=this;
                    }
                };
            }
            int x=event.equals("left")?34:event.equals("two")||again?82:66;
            if(rejected)a.omit=true;
            if(event.startsWith("nested"))ok &= h.dragWithinKey(()->button.send(MOVE,750,x));
            else ok &= button.send(MOVE,750,x);
            ok &= observed[0]&&h.connection==(swap?b:a)&&h.noActiveDragKey();
            if(swap){
                ok &= !button.pressed;
                if(event.equals("return")){
                    h.connection=a;
                    ok &= button.send(MOVE,800,82)&&!button.pressed;
                }
            }else if(rejected)ok &= a.extractions>0;
            else{
                int steps=event.equals("two")?2:1;
                expected+=steps;
                caret+=event.equals("left")?-1:steps;
            }
            ok &= button.send(UP,950,x);
        }
        ok &= !button.pressed&&h.keyHandler.pending.isEmpty()&&h.noActiveDragKey()
                &&button.clicks==(tap?1:0)&&h.editing==tap&&a.text.equals("abcdefZ")
                &&a.actions()==expected&&a.positions==expected&&a.finishes==0&&a.pointDeletes==0
                &&a.start==(reverse?5:caret)&&a.end==caret
                &&b.untouched(again?4:reverse?5:3,again?4:reverse?2:3);
        check(ok,"drag-keys "+api+"/"+event+" observed="+observed[0]+" clicks="+button.clicks
                +" oldMoves="+a.positions+" selection="+a.start+"/"+a.end
                +" newReads="+(b.extractions+b.related)+" newActions="+b.actions()
                +" released="+!button.pressed+" clear="+h.noActiveDragKey());
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"left","right","two","ordinarySwitch","return","noLearn","noLearnSwitch",
                    "reverse","reverseSwitch","again","againSwitch","tap","earlyCancel","heldCancel",
                    "nested","nestedReject"})run(api,event);
        }
        System.out.println("DRAG KEYS "+checks+" checks; failures="+failures+"; synthetic touch only");
        if(checks!=32||failures!=0)throw new AssertionError("drag keys");
    }
 }

 // The platform double normally has one pointer. A two-pointer transition
 // reports the added finger at index 1 and the original lift at index 0.
 public static final class DragTouch {
    static final int DOWN=DragKeys.DOWN,MOVE=DragKeys.MOVE,UP=DragKeys.UP,CANCEL=DragKeys.CANCEL;
    static final int JOIN=android.view.MotionEvent.ACTION_POINTER_DOWN;
    static final int LIFT=android.view.MotionEvent.ACTION_POINTER_UP;
    static boolean send(WangshuIme.DragButton b,int action,int id,long down,long time,int x){
        return b.touch.onTouch(b,new android.view.MotionEvent(action,id,down,time,x,20));
    }
    static boolean pair(WangshuIme.DragButton b,int action,long down,long time){
        return b.touch.onTouch(b,new android.view.MotionEvent(action,7,down,time,50,20){
            @Override public int getActionIndex(){return getActionMasked()==JOIN?1:0;}
            @Override public int getPointerId(int index){
                if(index==0)return 7;
                if(index==1)return 9;
                throw new AssertionError("bad pointer index");
            }
            @Override public int findPointerIndex(int value){return value==7?0:value==9?1:-1;}
        });
    }
    static void run(int api,String event){
        PanelKeys.Field a=new PanelKeys.Field();
        a.start=a.end=3;
        WangshuIme h=new WangshuIme(a);
        h.testInfo.initialSelStart=h.testInfo.initialSelEnd=3;
        PositionFallbackChecks.open(h);
        WangshuIme.DragButton b=h.captureCursor();
        a.extractions=a.related=0;
        boolean ok=send(b,DOWN,7,100,100,50)&&b.pressed&&h.keyHandler.pending.size()==1;
        Runnable timer=h.keyHandler.pending.isEmpty()?null:h.keyHandler.pending.get(0);
        int moves=0;
        switch(event){
            case "normal","duplicateDown","lateMove","lateUp","latePointer" -> {
                switch(event){
                    case "duplicateDown" -> ok &= send(b,DOWN,7,100,100,50);
                    case "lateMove" -> ok &= send(b,MOVE,7,10,650,82);
                    case "lateUp" -> ok &= send(b,UP,7,10,150,50);
                    case "latePointer" -> ok &= pair(b,JOIN,10,150);
                }
                ok &= b.pressed&&h.keyHandler.pending.size()==1&&h.keyHandler.pending.get(0)==timer
                        &&a.actions()==0&&b.clicks==0;
                h.keyHandler.tick();
                ok &= send(b,MOVE,7,100,700,66)&&send(b,UP,7,100,800,66);
                moves=1;
            }
            case "early","held","afterStep","lift","lost" -> {
                if(!event.equals("early"))h.keyHandler.tick();
                if(event.equals("afterStep")){
                    ok &= send(b,MOVE,7,100,650,66)&&a.positions==1&&a.start==4&&a.end==4;
                    moves=1;
                }
                if(event.equals("lost"))ok &= send(b,MOVE,9,100,700,82);
                else{
                    if(!event.equals("lift")){
                        ok &= pair(b,JOIN,100,event.equals("early")?150:700);
                        ok &= !b.pressed&&h.keyHandler.pending.isEmpty();
                    }
                    ok &= pair(b,LIFT,100,event.equals("early")?180:720);
                }
                ok &= !b.pressed&&h.keyHandler.pending.isEmpty();
                if(timer!=null)timer.run();
                ok &= send(b,MOVE,9,100,850,82)&&send(b,UP,9,100,900,82);
            }
            case "wrongUp" -> ok &= send(b,UP,9,100,150,50);
            case "replay" -> {
                ok &= send(b,CANCEL,7,100,160,50)&&!b.pressed;
                ok &= send(b,DOWN,7,100,100,50)&&!b.pressed&&h.keyHandler.pending.isEmpty();
                ok &= send(b,MOVE,7,100,750,66)&&send(b,UP,7,100,850,66);
            }
            default -> throw new AssertionError(event);
        }
        int prior=a.positions;
        boolean ended=!b.pressed&&h.keyHandler.pending.isEmpty()&&b.clicks==0&&!h.editing;
        ok &= ended&&a.actions()==moves&&prior==moves&&a.start==3+moves&&a.end==a.start
                &&(moves!=0||a.extractions+a.related==0)&&h.noActiveDragKey();
        // A fresh contact on this same control must still move exactly once.
        // Re-deliver the previous timeout while the new one is pending.
        boolean fresh=send(b,DOWN,13,1200,1200,50)&&b.pressed&&h.keyHandler.pending.size()==1;
        if(timer!=null)timer.run();
        fresh &= send(b,MOVE,13,1200,1250,34)&&a.positions==prior;
        h.keyHandler.tick();
        fresh &= send(b,MOVE,13,1200,1800,34)&&send(b,UP,13,1200,1900,34);
        fresh &= a.positions==prior+1&&a.actions()==moves+1&&a.start==2+moves&&a.end==a.start
                &&!b.pressed&&h.keyHandler.pending.isEmpty()&&h.noActiveDragKey();
        check(ok&&fresh&&a.text.equals("abcdefZ")&&a.finishes==0&&a.pointDeletes==0&&b.clicks==0&&!h.editing,
                "drag-touch "+api+"/"+event+" ended="+ended+" oldMoves="+prior+" fresh="+fresh
                +" moves="+a.positions+" clicks="+b.clicks+" selection="+a.start+"/"+a.end);
    }
    public static void main(String[] args){
        if(args.length!=0)throw new IllegalArgumentException("expected no arguments");
        for(int api:new int[]{26,36}){
            android.os.Build.VERSION.SDK_INT=api;
            for(String event:new String[]{"normal","duplicateDown","lateMove","lateUp","latePointer",
                    "early","held","afterStep","lift","lost","wrongUp","replay"})run(api,event);
        }
        System.out.println("DRAG TOUCH "+checks+" checks; failures="+failures+"; synthetic events only");
        if(checks!=24||failures!=0)throw new AssertionError("drag touch");
    }
 }
}
