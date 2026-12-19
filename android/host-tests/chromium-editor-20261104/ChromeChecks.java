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
 public static void main(String[] args){
  initialBoundaryChecks();
  directCandidateLifetimeChecks();
  fieldOwnershipChecks();
  prefixTargetChecks();
  continuationChecks();
  bulkPreviewChecks();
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
