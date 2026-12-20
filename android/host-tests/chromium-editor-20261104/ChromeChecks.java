package org.wangshu.ime;
import android.view.inputmethod.*;
public final class ChromeChecks {
 static int checks,failures;static void check(boolean value,String label){checks++;if(!value)failures++;System.out.println((value?"PASS ":"FAIL ")+label);}
 static class Connection implements InputConnection {
  int extractions;String text;int start,end,deletes,commits,finishes,compositions,partial=-1,offset;int composingStart=-1,composingEnd=-1;boolean omit,rejectFinish,honorExtractionHints;Runnable extractHook,finishHook,commitHook;boolean rejectCommit,throwCommit;
  Connection(String t,int caret){text=t;start=end=caret;}
  public ExtractedText getExtractedText(ExtractedTextRequest request,int flags){extractions++;if(omit)return null;ExtractedText x=new ExtractedText();x.text=honorExtractionHints?request.capForTest(text):text;x.startOffset=offset;x.partialStartOffset=partial;x.partialEndOffset=text.length();x.selectionStart=start;x.selectionEnd=end;if(extractHook!=null){Runnable r=extractHook;extractHook=null;r.run();}return x;}
  public boolean finishComposingText(){finishes++;composingStart=composingEnd=-1;if(finishHook!=null){Runnable r=finishHook;finishHook=null;r.run();}return !rejectFinish;}
  public boolean deleteSurroundingText(int b,int a){deletes++;text=text.substring(0,start-b)+text.substring(end+a);start=end=start-b;return true;}
  public boolean setSelection(int a,int b){start=a;end=b;return true;}
  public boolean beginBatchEdit(){return true;}public boolean endBatchEdit(){return false;}
  public boolean commitText(CharSequence s,int p){commits++;if(rejectCommit)return false;int a=composingStart<0?Math.min(start,end):composingStart,b=composingEnd<0?Math.max(start,end):composingEnd;text=text.substring(0,a)+s+text.substring(b);start=end=a+s.length();composingStart=composingEnd=-1;if(commitHook!=null){Runnable r=commitHook;commitHook=null;r.run();}if(throwCommit)throw new IllegalStateException("uncertain");return true;}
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
 static void repeatOwnershipChecks() {
  for (String mode : new String[] {"preview", "resume", "cancel", "private", "pending", "end"}) {
   PanelEditor e = new PanelEditor();
   WangshuIme ime = new WangshuIme(e);
   BackspaceGesture g = ime.backspaceGesture;
   if (mode.equals("private")) ime.password = true;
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
     case "select": case "undoSelect": e.selectionHook = conflict; break;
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
   e.selectionHook = () -> e.extractHook = () -> {
    int oldStart = e.start, oldEnd = e.end;
    e.start = undo ? 1 : 5;
    e.end = undo ? 1 : 6;
    ime.onUpdateSelection(oldStart,oldEnd,e.start,e.end,-1,-1);
   };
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
 static final class PanelEditor extends Connection {
  int batches, ends, positions;
  Runnable beginHook, selectionHook;
  PanelEditor(){super("abcdefZ",6);}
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
     if(at.equals("position"))e.selectionHook=event;
     boolean normal=kind.equals("same")||kind.equals("equivalent");
     boolean accepted=raw?ime.insert(owner,"x"):parts.toggle(1,"x");
     boolean safe=accepted==normal&&e.text.equals(normal?(undo?"abcdefZ":"abcdefxZ"):old)
       &&e.commits==writes+(normal?1:0)&&e.batches==e.ends;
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
 public static void main(String[] args){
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
  System.out.println("TOTAL "+checks+" checks; failures="+failures+"; Android and Chrome NOT_RUN");if(failures>0)System.exit(1);
 }
}
