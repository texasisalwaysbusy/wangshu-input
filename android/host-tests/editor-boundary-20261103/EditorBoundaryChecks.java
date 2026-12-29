package org.wangshu.ime;
import android.text.Spanned;import android.view.*;import android.view.inputmethod.*;
public final class EditorBoundaryChecks {
 static int checks,failures;static void check(boolean b,String s){checks++;if(!b)failures++;System.out.println((b?"PASS ":"FAIL ")+s);}
 static final class Fixture {final WangshuIme ime=new WangshuIme();final Conn first=new Conn(this),second=new Conn(this);final EditorActions actions=new EditorActions(ime);Fixture(){ime.connection=first;}void swap(){ime.connection=second;ime.inputSession++;}}
 static final class Conn implements InputConnection {
  final Fixture f;String text="abcXYZ";int start=3,end=3,extracts,selections,commits,deletes,selectedReads,beforeReads,afterReads,downs,ups,menus;Runnable extractHook,selectedHook,beforeHook,afterHook,selectionHook,keyHook,menuHook;boolean reject,throwExtract,throwSelected,throwSelection,omitExtract,partial;CharSequence styled;int requestFlags,finishes;boolean rejectFinish,throwFinish;Runnable finishHook;
  ExtractedText delayedSnapshot;
  int surroundingReads;
  boolean visibleWindow, relative, throwWindow;
  boolean markWindow, markSide;
  CharSequence localAnswer(String text, boolean mark, int flags) {
      return mark && (flags & GET_TEXT_WITH_STYLES) != 0 ? new Styled(text) : text;
  }
  int limit = 128;
  SurroundingText savedWindow;
  Runnable onWindow;

  public SurroundingText getSurroundingText(int left, int right, int flags) {
      surroundingReads++;
      if (onWindow != null) onWindow.run();
      if (throwWindow) throw new IllegalStateException();
      if (savedWindow != null) return savedWindow;
      if (!visibleWindow) return null;
      int from = Math.max(0, Math.min(start, end) - Math.min(left, limit));
      int to = Math.min(text.length(), Math.max(start, end) + Math.min(right, limit));
      return new SurroundingText(localAnswer(text.substring(from, to), markWindow, flags),
              start - from, end - from,
              relative ? -1 : from);
  }

  void moveSilently(String live, int a, int b) {
      delayedSnapshot = new ExtractedText();
      delayedSnapshot.text = text;
      delayedSnapshot.selectionStart = start;
      delayedSnapshot.selectionEnd = end;
      text = live;
      start = a;
      end = b;
  }
  void moveWithDelayedSnapshot(int a,int b) {
      // Deliver the fresh selection callback before a host's cached extraction has caught up.
      delayedSnapshot=new ExtractedText();
      delayedSnapshot.text=text;
      delayedSnapshot.selectionStart=start;
      delayedSnapshot.selectionEnd=end;
      start=a;end=b;
      f.actions.selection(a,b);
  }
  boolean acknowledgeWithoutApplying;
  Runnable afterDelete;
  boolean chromeSnapshot,honorExtractionHints;int partialStart=-1,startOffset;
  Conn(Fixture f){this.f=f;}void once(int kind){Runnable r=kind==0?extractHook:kind==1?selectedHook:kind==2?beforeHook:afterHook;if(kind==0)extractHook=null;else if(kind==1)selectedHook=null;else if(kind==2)beforeHook=null;else afterHook=null;if(r!=null)r.run();}
  public ExtractedText getExtractedText(ExtractedTextRequest r,int flags){extracts++;requestFlags=r.flags;if(throwExtract)throw new IllegalStateException();if(omitExtract)return null;
      if(delayedSnapshot!=null){
          ExtractedText snapshot=delayedSnapshot;delayedSnapshot=null;return snapshot;
      }
      ExtractedText x=new ExtractedText();x.text=styled==null?(honorExtractionHints?r.capForTest(text):text):styled;x.startOffset=startOffset;x.partialStartOffset=partialStart;if(chromeSnapshot)x.partialEndOffset=text.length();if(partial)x.partialStartOffset=0;x.selectionStart=start;x.selectionEnd=end;once(0);return x;}
  public CharSequence getSelectedText(int flags){selectedReads++;if(throwSelected)throw new IllegalStateException();String s=text.substring(Math.min(start,end),Math.max(start,end));once(1);return s.isEmpty()?null:s;}
  public CharSequence getTextBeforeCursor(int n,int flags){beforeReads++;String s=text.substring(Math.max(0,Math.min(start,end)-n),Math.min(start,end));once(2);return localAnswer(s, markSide, flags);}
  public CharSequence getTextAfterCursor(int n,int flags){afterReads++;String s=text.substring(Math.max(start,end),Math.min(text.length(),Math.max(start,end)+n));once(3);return localAnswer(s, markSide, flags);}
  public boolean setSelection(int a,int b){selections++;if(throwSelection)throw new IllegalStateException();if(!reject&&!acknowledgeWithoutApplying){start=a;end=b;}if(selectionHook!=null){Runnable r=selectionHook;selectionHook=null;r.run();}return !reject;}
  public boolean finishComposingText(){finishes++;if(throwFinish)throw new IllegalStateException();if(finishHook!=null)finishHook.run();return !rejectFinish;}
  public boolean commitText(CharSequence v,int p){commits++;if(!acknowledgeWithoutApplying){text=text.substring(0,Math.min(start,end))+v+text.substring(Math.max(start,end));start=end=Math.min(start,end)+v.length();}return !reject;}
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
  public boolean deleteSurroundingText(int b,int a){deletes++;if(!acknowledgeWithoutApplying){text=text.substring(0,start-b)+text.substring(end+a);start-=b;end=start;}if(afterDelete!=null)afterDelete.run();return !reject;}
  public boolean sendKeyEvent(KeyEvent e){if(e.action==KeyEvent.ACTION_DOWN){downs++;if(keyHook!=null){Runnable r=keyHook;keyHook=null;r.run();}}else ups++;return !reject;}
  public boolean performContextMenuAction(int id){menus++;if(menuHook!=null)menuHook.run();return !reject;}
 }
 static final class Styled implements Spanned {final String text;Styled(String t){text=t;}public int length(){return text.length();}public char charAt(int n){return text.charAt(n);}public CharSequence subSequence(int a,int b){return text.subSequence(a,b);}public String toString(){return text;}public Object[] getSpans(int a,int b,Class<?> c){return new Object[]{this};}public int getSpanFlags(Object o){return SPAN_COMPOSING;}}
 interface Operation {boolean run(Fixture f);}
 static void attempt(String name,Operation op){try{check(op.run(new Fixture()),name);}catch(RuntimeException e){check(false,name+" (threw "+e.getClass().getSimpleName()+")");}}
 static void silentChange(String name, String original, int a, int b, String live,
                          int x, int y, boolean forward, boolean relative) {
     attempt("window conflict " + name, f -> {
         Conn c = f.first;
         c.visibleWindow = true;
         c.relative = relative;
         c.text = original;
         c.start = a;
         c.end = b;
         c.finishHook = () -> c.moveSilently(live, x, y);
         boolean ok = f.actions.delete(forward);
         System.out.println("WINDOW " + name + " writes=" + (c.commits + c.deletes)
                 + " valid=" + EditorActions.validUtf16(c.text) + " reads=" + c.surroundingReads);
         return !ok && c.deletes + c.commits == 0 && live.equals(c.text);
     });
 }

 static void windowChecks() {
     for (boolean relative : new boolean[]{false, true}) {
         String mode = relative ? "-relative" : "-absolute";
         silentChange("back" + mode,"A😀B",1,1,"A😀B",3,3,false,relative);
         silentChange("forward" + mode,"A😀B",3,3,"A😀B",1,1,true,relative);
         silentChange("select" + mode,"abcXYZ",0,3,"abcXYZ",3,6,false,relative);
         silentChange("reverse" + mode,"abcXYZ",3,0,"abcXYZ",6,3,false,relative);
         silentChange("replace" + mode,"abcXYZ",3,3,"abZXYZ",3,3,false,relative);
         silentChange("accent" + mode,"éxy",3,3,"éxy",2,2,false,relative);
         silentChange("range" + mode,"abcXYZ",3,3,"abcXYZ",3,5,false,relative);
         silentChange("collapsed" + mode,"abcXYZ",3,5,"abcXYZ",1,1,true,relative);
     }
     String same = "a".repeat(256);
     silentChange("repetition",same,110,110,same,120,120,false,false);
     for (int mode = 0; mode < 4; mode++) {
         final int i = mode;
         attempt("window invalid or retired " + i, f -> {
             Conn c = f.first;
             c.visibleWindow = true;
             if (i == 0) c.onWindow = f::swap;
             if (i == 1) c.onWindow = () -> f.actions.selection(2,2);
             if (i == 2) c.throwWindow = true;
             if (i == 3) c.savedWindow = new SurroundingText("abcXYZ",3,3,Integer.MAX_VALUE);
             return !f.actions.delete(false) && c.deletes + c.commits == 0
                     && f.second.deletes + f.second.commits == 0;
         });
     }
     attempt("window release cancels repeat before write", f -> {
         boolean[] held = {true};
         f.first.onWindow = () -> held[0] = false;
         return !f.actions.deleteDetails(false,null,-1,null,() -> held[0]).accepted
                 && f.first.deletes == 0;
     });
     for (int mode = 0; mode < 7; mode++) {
         final int i = mode;
         attempt("compatible window " + i, f -> {
             Conn c = f.first;
             c.visibleWindow = i != 0;
             c.text = "A😀B";
             c.start = c.end = 3;
             if (i == 1) c.relative = true;
             if (i == 2) c.end = 1;
             if (i == 3) c.limit = 2;
             if (i == 4) f.ime.restricted = true;
             if (i == 5) android.os.Build.VERSION.SDK_INT = 30;
             if (i == 6) c.start = c.end = 1;
             try {
                 boolean ok = f.actions.delete(i == 6);
                 return ok && c.text.equals("AB") && c.commits + c.deletes == 1
                         && c.surroundingReads <= 1 && ((i != 4 && i != 5) || c.surroundingReads == 0);
             } finally { android.os.Build.VERSION.SDK_INT = 36; }
         });
     }
 }

 public static void main(String[] args){
  boolean live = args.length == 1 && args[0].equals("--require-live-range");
  if (!live && args.length != 0) throw new IllegalArgumentException("unexpected editor test mode");
  windowChecks();
  for (boolean forward : new boolean[]{false, true}) {
      for (boolean window : new boolean[]{false, true}) {
          attempt("live composition after finish forward=" + forward + " window=" + window, f -> {
              Conn c = f.first;
              c.text = "Ae\u0301Z";
              c.start = c.end = forward ? 1 : 3;
              c.visibleWindow = true;
              c.markWindow = window;
              c.markSide = !window;
              return !f.actions.delete(forward) && c.finishes == 1
                      && c.surroundingReads == 1 && c.deletes + c.commits == 0
                      && c.beforeReads + c.afterReads == (window ? 0 : 1)
                      && "Ae\u0301Z".equals(c.text);
          });
      }
      attempt("selected composition after finish reverse=" + forward, f -> {
          Conn c = f.first;
          c.visibleWindow = c.markWindow = true;
          c.start = forward ? 3 : 1;
          c.end = forward ? 1 : 3;
          return !f.actions.delete(false) && c.surroundingReads == 1
                  && c.deletes + c.commits == 0 && "abcXYZ".equals(c.text);
      });
  }
  attempt("a delayed matching callback cannot authorize backspace after an intervening caret change",f->{
      f.first.text="A😀B";f.first.start=f.first.end=1;
      f.first.finishHook=()->{
          f.first.moveWithDelayedSnapshot(3,3);
          f.actions.selection(1,1);
      };
      boolean accepted=f.actions.delete(false);
      System.out.println("OBS mixed backward writes="+f.first.deletes+" valid="+EditorActions.validUtf16(f.first.text));
      return !accepted&&f.first.deletes==0&&f.first.commits==0&&f.first.text.equals("A😀B");
  });
  attempt("matching callbacks on both sides of a caret change cannot authorize forward deletion",f->{
      f.first.text="A😀B";f.first.start=f.first.end=3;
      f.first.finishHook=()->{
          f.actions.selection(3,3);
          f.first.moveWithDelayedSnapshot(1,1);
          f.actions.selection(3,3);
          f.actions.selection(3,3);
      };
      boolean accepted=f.actions.delete(true);
      System.out.println("OBS mixed forward writes="+f.first.deletes+" valid="+EditorActions.validUtf16(f.first.text));
      return !accepted&&f.first.deletes==0&&f.first.commits==0&&f.first.text.equals("A😀B");
  });
  attempt("an old selection callback cannot hide a move to a different selected range",f->{
      f.first.start=0;f.first.end=3;
      f.first.finishHook=()->{
          f.first.moveWithDelayedSnapshot(3,6);
          f.actions.selection(0,3);
      };
      boolean accepted=f.actions.delete(false);
      System.out.println("OBS mixed selection commits="+f.first.commits+" text="+f.first.text);
      return !accepted&&f.first.deletes==0&&f.first.commits==0&&f.first.text.equals("abcXYZ");
  });
  attempt("a refused edit does not block the next stable edit with repeated matching callbacks",f->{
      f.first.finishHook=()->{f.first.start=f.first.end=5;f.actions.selection(5,5);};
      if(f.actions.delete(false)||f.first.deletes!=0)return false;
      f.first.finishHook=()->{for(int i=0;i<4;i++)f.actions.selection(5,5);};
      return f.actions.delete(false)&&f.first.deletes==1&&f.first.text.equals("abcXZ");
  });
  attempt("notifications from before the action do not poison a stable selected deletion",f->{
      f.first.start=0;f.first.end=3;
      f.actions.selection(6,6);
      f.first.finishHook=()->{f.actions.selection(0,3);f.actions.selection(0,3);};
      return f.actions.delete(false)&&f.first.commits==1&&f.first.text.equals("XYZ");
  });
  attempt("a stale post-finish snapshot must not split a supplementary character on backspace",f->{
      f.first.text="A😀B";f.first.start=f.first.end=1;
      f.first.finishHook=()->f.first.moveWithDelayedSnapshot(3,3);
      boolean accepted=f.actions.delete(false);
      System.out.println("OBS stale backspace writes="+f.first.deletes+" utf16="+EditorActions.validUtf16(f.first.text));
      return !accepted&&f.first.deletes==0&&f.first.commits==0&&f.first.text.equals("A😀B");
  });
  attempt("a stale post-finish snapshot must not split a supplementary character on forward delete",f->{
      f.first.text="A😀B";f.first.start=f.first.end=3;
      f.first.finishHook=()->f.first.moveWithDelayedSnapshot(1,1);
      boolean accepted=f.actions.delete(true);
      System.out.println("OBS stale forward writes="+f.first.deletes+" utf16="+EditorActions.validUtf16(f.first.text));
      return !accepted&&f.first.deletes==0&&f.first.commits==0&&f.first.text.equals("A😀B");
  });
  attempt("a stale post-finish snapshot must not erase a different selection",f->{
      f.first.start=0;f.first.end=3;
      f.first.finishHook=()->f.first.moveWithDelayedSnapshot(3,6);
      boolean accepted=f.actions.delete(false);
      System.out.println("OBS stale selection commits="+f.first.commits+" text="+f.first.text);
      return !accepted&&f.first.commits==0&&f.first.deletes==0&&f.first.text.equals("abcXYZ");
  });
  attempt("repeated matching selection notifications while finishing still permit a single deletion",f->{
      f.first.finishHook=()->{f.actions.selection(3,3);f.actions.selection(3,3);};
      return f.actions.delete(false)&&f.first.deletes==1&&f.first.text.equals("abXYZ");
  });
  attempt("cancel selection refuses a relocated active end inside a combining character",f->{
      f.first.text="Ae\u0301Z";f.first.start=f.first.end=1;
      if(!f.actions.toggle())return false;
      f.first.start=3;f.first.end=2;
      return !f.actions.toggle()&&f.actions.selecting&&f.first.selections==0
              &&f.first.start==3&&f.first.end==2;
  });
  attempt("left arrow never collapses a reversed range inside a surrogate pair",f->{
      f.first.text="A👩🏽‍💻Z";f.first.start=8;f.first.end=2;
      return !f.actions.move(-1,false)&&f.first.selections==0&&f.first.start==8&&f.first.end==2;
  });
  attempt("right arrow can still collapse to the intact end of that range",f->{
      f.first.text="A👩🏽‍💻Z";f.first.start=8;f.first.end=2;
      return f.actions.move(1,false)&&f.first.start==8&&f.first.end==8;
  });
  attempt("move never writes a replacement connection after extraction",f->{f.first.extractHook=f::swap;return !f.actions.move(1,false)&&f.first.selections==0&&f.second.selections==0;});
  attempt("same connection new session rejects stale snapshot",f->{f.first.extractHook=()->f.ime.inputSession++;return !f.actions.move(1,false)&&f.first.selections==0;});
  attempt("connection lookup reentry cannot recapture new owner",f->{f.ime.onConnection=f::swap;return !f.actions.move(1,false)&&f.first.extracts==0&&f.second.selections==0;});
  attempt("lifecycle reset during extraction invalidates move",f->{f.first.extractHook=f.actions::reset;return !f.actions.move(1,false)&&f.first.selections==0;});
  attempt("toggle collapse never writes replacement editor",f->{f.actions.toggle();f.first.extractHook=f::swap;return !f.actions.toggle()&&f.first.selections==0&&f.second.selections==0;});
  if (live) {
   // A verified absolute window can confirm an existing range. A relative
   // reply can veto an edit but cannot choose the destination.
   attempt("confirmed absolute selection stays on the original field", f -> {
    f.first.visibleWindow=true;
    f.first.start=1;f.first.end=3;f.first.selectedHook=f::swap;
    return f.actions.delete(false) && f.first.surroundingReads>0
        && f.first.selectedReads==0 && f.first.commits==1 && "aXYZ".equals(f.first.text)
        && f.second.commits==0;
   });
   attempt("field change during a local selection check vetoes both writes", f -> {
    f.first.start=1;f.first.end=3;f.first.selectedHook=f::swap;
    return !f.actions.delete(false) && f.first.selectedReads==1
        && f.first.commits==0 && f.first.deletes==0 && f.second.commits==0 && f.second.deletes==0
        && "abcXYZ".equals(f.first.text) && "abcXYZ".equals(f.second.text);
   });
   attempt("uncertain full snapshot cannot borrow a relative range", f -> {
    f.first.start=1;f.first.end=3;f.first.omitExtract=true;
    return !f.actions.delete(false) && f.first.selectedReads==0 && f.first.beforeReads==0
        && f.first.afterReads==0 && f.first.commits==0 && f.first.deletes==0;
   });
  } else {
    attempt("delete never guesses a range from separate selected/surrounding reads",f->{f.first.start=1;f.first.end=3;f.first.selectedHook=f::swap;return f.actions.delete(false)&&f.first.selectedReads==0&&f.first.beforeReads==0&&f.first.afterReads==0&&f.first.commits==1;});
  }
  attempt("delete owner switch during full snapshot prevents every write",f->{f.first.extractHook=f::swap;return !f.actions.delete(false)&&f.first.deletes==0&&f.first.commits==0;});
  attempt("delete same-connection new session during snapshot prevents write",f->{f.first.extractHook=()->f.ime.inputSession++;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("reentrant move cannot duplicate editor writes",f->{final boolean[] nested={true};f.first.extractHook=()->nested[0]=f.actions.move(1,false);return f.actions.move(1,false)&&!nested[0]&&f.first.selections==1;});
  attempt("snapshot exception rejects without crash",f->{f.first.throwExtract=true;return !f.actions.move(1,false)&&f.first.selections==0;});
  attempt("unavailable selected-text API does not trigger an unsafe fallback",f->{f.first.throwSelected=true;return f.actions.delete(false)&&f.first.selectedReads==0&&f.first.deletes==1;});
  attempt("selection exception is not retried",f->{f.first.throwSelection=true;return !f.actions.move(1,false)&&f.first.selections==1;});
  attempt("same-owner selection drift during snapshot never deletes new range",f->{f.first.start=1;f.first.end=3;f.first.extractHook=()->{f.first.start=4;f.first.end=6;f.actions.selection(4,6);};return !f.actions.delete(false)&&f.first.commits==0&&f.first.deletes==0;});
  attempt("same-owner selection drift during extraction cannot overwrite new caret",f->{f.first.extractHook=()->{f.first.start=f.first.end=5;f.actions.selection(5,5);};return !f.actions.move(1,false)&&f.first.selections==0&&f.first.end==5;});
  attempt("expected synchronous selection callback preserves successful navigation",f->{f.first.selectionHook=()->f.actions.selection(f.first.start,f.first.end);return f.actions.move(1,false)&&f.first.end==4;});
  attempt("unexpected synchronous selection callback is not confirmed success",f->{f.first.selectionHook=()->{f.first.start=f.first.end=1;f.actions.selection(1,1);};return !f.actions.move(1,false)&&f.first.selections==1;});
  attempt("truncated RI context cannot invent a flag boundary for forward delete",f->{f.first.text="🇦".repeat(2051);f.first.start=f.first.end=4098;return !f.actions.delete(true)&&f.first.deletes==0;});
  attempt("truncated RI context cannot invent a flag boundary for backspace",f->{f.first.text="🇦".repeat(2051);f.first.start=f.first.end=4098;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("long complete snapshot permits safe ordinary backspace",f->{f.first.text="a".repeat(12000);f.first.start=f.first.end=6000;return f.actions.delete(false)&&f.first.text.length()==11999&&f.first.extracts==3;});
  attempt("request limit cannot silently split a combining cluster before forward delete",f->{
      f.first.honorExtractionHints=true;
      String original="a".repeat(99999)+"e\u0301Z";
      f.first.text=original;
      f.first.start=f.first.end=99999;
      EditorActions.Deletion result=f.actions.deleteDetails(true);
      System.out.println("OBS cap-edge forward delete writes="+f.first.deletes);
      return !result.accepted&&f.first.text.equals(original)&&f.first.deletes==0&&f.first.finishes==0;
  });
  attempt("Unicode-aligned extraction cannot hide a supplementary scalar beyond the limit",f->{
      f.first.honorExtractionHints=true;
      String original="a".repeat(100000)+"🧪";
      f.first.text=original;
      f.first.start=f.first.end=50000;
      boolean deleted=f.actions.delete(false);
      System.out.println("OBS scalar cap backspace writes="+f.first.deletes);
      return !deleted&&f.first.text.equals(original)&&f.first.finishes==0&&f.first.deletes==0;
  });
  attempt("exactly 100000 units with request limit honored remain editable",f->{
      f.first.honorExtractionHints=true;
      f.first.text="a".repeat(100000);
      f.first.start=f.first.end=50000;
      return f.actions.delete(false)&&f.first.deletes==1&&f.first.extracts==3&&f.first.text.length()==99999;
  });
  attempt("end navigation reaches all lines within the document size limit",f->{
      f.first.honorExtractionHints=true;
      f.first.text="a\n".repeat(10000)+"LAST";
      f.first.start=f.first.end=0;
      boolean moved=f.actions.move(1,true);
      System.out.println("OBS end navigation caret="+f.first.end+" length="+f.first.text.length());
      return moved&&f.first.end==f.first.text.length()&&f.first.selections==1;
  });
  attempt("long text above complete-snapshot bound fails closed",f->{f.first.text="a".repeat(100001);f.first.start=f.first.end=6000;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("withheld full snapshot fails closed without surrounding-text fallback",f->{f.first.omitExtract=true;return !f.actions.delete(false)&&f.first.deletes==0&&f.first.selectedReads==0&&f.first.beforeReads==0;});
  attempt("partial full snapshot fails closed",f->{f.first.partial=true;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("composing span snapshot never replaces composing text on delete",f->{f.first.start=1;f.first.end=3;f.first.styled=new Styled(f.first.text);return !f.actions.delete(false)&&f.first.commits==0&&f.first.requestFlags==InputConnection.GET_TEXT_WITH_STYLES;});
  attempt("off-main editing is rejected before any read or write",f->{final boolean[] value={true};Thread thread=new Thread(()->value[0]=f.actions.move(1,false));thread.start();try{thread.join(2000);}catch(InterruptedException e){throw new IllegalStateException(e);}return !thread.isAlive()&&!value[0]&&f.first.extracts==0&&f.first.selections==0;});
  attempt("composition finish refusal never sends a text deletion",f->{f.first.rejectFinish=true;return !f.actions.delete(false)&&f.first.finishes==1&&f.first.deletes==0;});
  attempt("composition finish exception never retries or deletes",f->{f.first.throwFinish=true;return !f.actions.delete(false)&&f.first.finishes==1&&f.first.deletes==0;});
  attempt("composition finish selection drift rejects a new range",f->{f.first.finishHook=()->{f.first.start=f.first.end=5;f.actions.selection(5,5);};return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("unchanged selection notification while finishing composition remains usable",f->{f.first.finishHook=()->f.actions.selection(f.first.start,f.first.end);return f.actions.delete(false)&&f.first.finishes==1&&f.first.deletes==1;});
  attempt("composition finish owner switch never reads replacement editor",f->{f.first.finishHook=f::swap;return !f.actions.delete(false)&&f.first.deletes==0&&f.second.extracts==0;});
  attempt("normal navigation and reversed selection collapse",f->{boolean ok=f.actions.move(1,false)&&f.first.end==4;f.first.start=5;f.first.end=2;return ok&&f.actions.move(-1,false)&&f.first.start==2&&f.first.end==2;});
  attempt("whole emoji and combining grapheme movement",f->{f.first.text="A👩🏽‍💻e\u0301Z";f.first.start=f.first.end=1;return f.actions.move(1,false)&&f.first.end==8&&f.actions.move(1,false)&&f.first.end==10;});
  attempt("navigation leaves an interior grapheme caret safely",f->{f.first.text="A👩🏽‍💻B";f.first.start=f.first.end=2;return f.actions.move(1,false)&&f.first.end==8;});
  attempt("toggle selection extends anchor then collapses",f->{return f.actions.toggle()&&f.actions.move(1,false)&&f.first.start==3&&f.first.end==4&&f.actions.toggle()&&f.first.start==4&&f.first.end==4&&!f.actions.selecting;});
  attempt("host caret relocation resets the anchor before extending and deleting",f->{
      if(!f.actions.toggle()||!f.actions.move(-1,false))return false;
      f.first.start=f.first.end=5;
      f.actions.selection(5,5);
      if(!f.actions.move(1,false))return false;
      int start=f.first.start,end=f.first.end;
      boolean removed=f.actions.delete(false);
      System.out.println("synthetic caret relocation: range="+start+".."+end+", after backspace="+f.first.text);
      return removed&&start==5&&end==6&&f.first.text.equals("abcXY");
  });
  attempt("host reverse selection with no notification can extend then collapse at its active end",f->{
      if(!f.actions.toggle())return false;
      f.first.start=5;f.first.end=2;
      return f.actions.move(-1,false)&&f.first.start==5&&f.first.end==1
              &&f.actions.toggle()&&f.first.start==1&&f.first.end==1;
  });
  attempt("late notification cannot revive an old anchor",f->{
      if(!f.actions.toggle()||!f.actions.move(1,false))return false;
      f.first.start=f.first.end=1;
      f.actions.selection(3,4);
      return f.actions.move(1,true)&&f.first.start==1&&f.first.end==6;
  });
  attempt("interior emoji anchor cannot start a partial character selection",f->{
      f.first.text="A👩🏽‍💻Z";f.first.start=f.first.end=2;
      return !f.actions.toggle()&&!f.actions.selecting&&f.first.selections==0;
  });
  attempt("host anchor inside a combining character prevents extension",f->{
      f.first.text="Ae\u0301Z";f.first.start=f.first.end=0;
      if(!f.actions.toggle())return false;
      f.first.start=2;f.first.end=3;
      return !f.actions.move(1,true)&&f.first.selections==0&&f.first.start==2&&f.first.end==3;
  });
  attempt("edge navigation preserves entire UTF16 range",f->{return f.actions.move(-1,true)&&f.first.end==0&&f.actions.move(1,true)&&f.first.end==6;});
  attempt("normal backspace removes one grapheme",f->{f.first.text="A👩🏽‍💻Z";f.first.start=f.first.end=8;EditorActions.Deletion d=f.actions.deleteDetails(false);return d.accepted&&d.changed&&!d.newline&&f.first.text.equals("AZ")&&f.first.deletes==1;});
  attempt("selected newline deletion reports slowdown",f->{f.first.text="A\r\nZ";f.first.start=1;f.first.end=3;EditorActions.Deletion d=f.actions.deleteDetails(false);return d.accepted&&d.changed&&d.newline&&f.first.text.equals("AZ");});
  attempt("acknowledged backspace without a document change stops the gesture",f->{
      f.first.text="A👩🏽‍💻e\u0301Z";
      f.first.start=f.first.end=10;
      f.first.acknowledgeWithoutApplying=true;
      EditorActions.Deletion deletion=f.actions.deleteDetails(false);
      return !deletion.accepted&&!deletion.changed&&deletion.failure==EditorActions.DeleteFailure.READBACK
              &&f.first.deletes==1&&f.first.start==10&&f.first.text.equals("A👩🏽‍💻e\u0301Z");
  });
  attempt("verified backspace reads exact combining-grapheme deletion and caret",f->{
      f.first.text="A👩🏽‍💻e\u0301Z";
      f.first.start=f.first.end=10;
      return f.actions.delete(false)&&f.first.text.equals("A👩🏽‍💻Z")&&f.first.start==8;
  });
  attempt("acknowledged selected delete requires exact readback",f->{
      f.first.start=1;f.first.end=3;f.first.acknowledgeWithoutApplying=true;
      return !f.actions.delete(false)&&f.first.commits==1&&f.first.text.equals("abcXYZ");
  });
  attempt("successful-looking move with an unchanged caret is unverified",f->{
      f.first.acknowledgeWithoutApplying=true;
      return !f.actions.move(1,false)&&f.first.selections==1&&f.first.end==3;
  });
  attempt("unverified selection collapse does not report successful exit",f->{
      if(!f.actions.toggle()||!f.actions.move(1,false))return false;
      f.first.acknowledgeWithoutApplying=true;
      return !f.actions.toggle()&&f.actions.selecting&&f.first.start==3&&f.first.end==4;
  });
  attempt("lost readback after an applied deletion remains uncertain without replay",f->{
      f.first.afterDelete=()->f.first.omitExtract=true;
      EditorActions.Deletion deletion=f.actions.deleteDetails(false);
      return !deletion.changed&&deletion.failure==EditorActions.DeleteFailure.READBACK
              &&f.first.text.equals("abXYZ")&&f.first.deletes==1;
  });
  attempt("focus change while deleting forbids reading the replacement editor",f->{
      f.first.afterDelete=f::swap;
      return !f.actions.delete(false)&&f.first.deletes==1&&f.second.extracts==0;
  });
  attempt("unexpected text change after a selection request is not navigation success",f->{
      f.first.selectionHook=()->f.first.text="ab!";
      return !f.actions.move(1,false)&&f.first.selections==1;
  });
  attempt("document boundary deletion is accepted no-op",f->{f.first.start=f.first.end=0;EditorActions.Deletion d=f.actions.deleteDetails(false);return d.accepted&&!d.changed&&f.first.deletes==0;});
  attempt("interior surrogate selection cannot delete",f->{f.first.text="A😀Z";f.first.start=2;f.first.end=3;return !f.actions.delete(false)&&f.first.commits==0;});
  attempt("malformed UTF16 cannot delete",f->{f.first.text="A\ud800Z";f.first.start=f.first.end=2;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("vertical key cleanup stays on captured old connection",f->{f.first.keyHook=f::swap;boolean value=f.actions.vertical(1);return !value&&f.first.downs==1&&f.first.ups==1&&f.second.downs==0&&f.second.ups==0;});
  attempt("menu reentry does not report replacement success",f->{f.first.menuHook=f::swap;return !f.actions.menu(android.R.id.copy)&&f.first.menus==1&&f.second.menus==0;});

  attempt("Chromium full snapshot first backspace deletes e+combining exactly at DOM10",f->{f.first.chromeSnapshot=true;f.first.text="A👩🏽‍💻e\u0301Z";f.first.start=f.first.end=10;EditorActions.Deletion d=f.actions.deleteDetails(false);return d.accepted&&d.changed&&f.first.text.equals("A👩🏽‍💻Z")&&f.first.start==8&&f.first.end==8&&f.first.deletes==1&&f.second.deletes==0&&f.second.commits==0;});
  attempt("Chromium full snapshot whole ZWJ emoji backspace is synthetic coverage only",f->{f.first.chromeSnapshot=true;f.first.text="A👩🏽‍💻Z";f.first.start=f.first.end=8;return f.actions.delete(false)&&f.first.text.equals("AZ")&&f.first.start==1&&f.first.deletes==1;});
  attempt("Chromium full snapshot navigation remains grapheme bounded",f->{f.first.chromeSnapshot=true;f.first.text="A👩🏽‍💻e\u0301Z";f.first.start=f.first.end=10;return f.actions.move(-1,false)&&f.first.start==8;});
  attempt("Chromium full snapshot drift during read still blocks deletion",f->{f.first.chromeSnapshot=true;f.first.extractHook=f::swap;return !f.actions.delete(false)&&f.first.deletes==0&&f.first.finishes==0&&f.second.deletes==0;});
  attempt("Chromium full snapshot drift during finish still blocks deletion",f->{f.first.chromeSnapshot=true;f.first.finishHook=f::swap;return !f.actions.delete(false)&&f.first.deletes==0&&f.second.extracts==0&&f.second.deletes==0;});
  attempt("Chromium full snapshot selection drift after finish still blocks deletion",f->{f.first.chromeSnapshot=true;f.first.finishHook=()->{f.first.start=f.first.end=5;f.actions.selection(5,5);};return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("actual partial change remains rejected with a positive end",f->{f.first.chromeSnapshot=true;f.first.partial=true;return !f.actions.delete(false)&&f.first.deletes==0&&f.first.finishes==0;});
  attempt("nonzero snapshot origin still rejected",f->{f.first.chromeSnapshot=true;f.first.startOffset=1;return !f.actions.delete(false)&&f.first.deletes==0;});
  attempt("unknown negative partial sentinel rejected",f->{f.first.partialStart=-2;return !f.actions.delete(false)&&f.first.deletes==0;});
  System.out.println("TOTAL editor "+checks+" checks; failures="+failures+"; synthetic boundaries only");if(failures>0)System.exit(1);
 }
}
