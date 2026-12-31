from pathlib import Path
import subprocess,sys,json,hashlib
r=Path(__file__).resolve().parents[1];source=Path(sys.argv[1]).resolve() if len(sys.argv)>1 else r/'source';out=Path(sys.argv[2]).resolve();out.mkdir(exist_ok=False,parents=True)
helper=(Path(__file__).resolve().parent/'run_render_checks.py').read_text();ns={};exec(helper[helper.index('def take('):helper.index('fragments=')],ns);take=ns['take'];java=source/'android/app/src/main/java/org/wangshu/ime';s=(java/'WangshuIme.java').read_text();sigs=['private final class KeyTarget','private static final class TextWrite','private boolean textWriteFields(','private boolean textWriteCurrent(','private boolean prepareTextWrite(','private void retireAcceptedEntry(', 'private static final class EntryField', 'private void bindEntrySuffix(', 'private PendingTextCommit.Result writeBound(','private boolean commitText(','private boolean commitPending(','private boolean finishRaw(','private boolean commitCandidate(','private boolean insertEditorText(','static boolean verifiedCandidateInsertion(','private void discardPreedit()', 'private boolean pendingTargetMatches(','static boolean sameVoiceSnapshot('];parts={sig:take(s,sig) for sig in sigs}
code='''package org.wangshu.ime;
import java.util.function.BooleanSupplier;
public class BoundCommitChecks {
 // This suite only models external editors. ChromeChecks and the Link
 // fixture execute the actual opt-in channel against the local editors.
 final String localEditConnectionId=null, typingConnectionId=null;
 int positionSession;
 boolean password;
 static final class VoiceEditChannel {
    static String editConnection(EditorInfo info){return null;}
    static boolean type(String local,String value,BooleanSupplier ordinary){
        if(local!=null)throw new AssertionError("external editor only");
        return ordinary.getAsBoolean();
    }
    static BooleanSupplier observePrefix(String local,String value){
        if(local!=null)throw new AssertionError("unexpected local field");
        return ()->local==null;
    }
 }
 KeyTarget activeKeyTarget; long emojiViewGeneration; boolean isInputViewShown(){return true;}
 interface InputConnection {boolean commitText(String text,int c);}
 String document="SELECTED";int writes,inputSession,page;long shownGeneration;boolean reject,pendingCommitInFlight,candidateChoiceInFlight,inputEntryInFlight;StringBuilder buffer=new StringBuilder();InputConnection owner=(text,c)->{writes++;if(reject)return false;document=text;return true;};Runnable onOwner=()->{};
 EntryField preeditField;InputConnection preeditOwner;SplitSelection.Snapshot preeditSnapshot;final PreeditSelection preeditSelection=new PreeditSelection();long emojiSelectionRevision;
 static class EditorInfo {int actionId,fieldId,inputType,imeOptions;String fieldName,packageName;}
 EditorInfo getCurrentInputEditorInfo(){return new EditorInfo();}
 boolean hostReportsComposing(){return false;}
 boolean privateInput(){return false;}
 SplitSelection.Snapshot writableSnapshot(InputConnection editor){return editor==owner?new SplitSelection.Snapshot(document,0,document.length()):null;}
 InputConnection getCurrentInputConnection(){onOwner.run();return owner;}int candidateModes(){return 0;}boolean hasVoiceWork(){return false;}void cancelVoice(){}void refresh(){}void refreshAfterCandidate(boolean b){}void toast(String s){}void textWriteWarning(PendingTextCommit.Result r){}
 // External field with local preedit only. There is no opening notice,
 // pending position receipt, prefix transaction or held draft in these cases.
 // A path needing real cursor evidence belongs in the CursorWatch tests.
 final class IdleCursorWatch {
    final int earlySession=-1, receiptSession=-1;
    final boolean checkingPosition=false;
    void requireIdle(){
        if(preeditField!=null || preeditSnapshot!=null || inputEntryInFlight
                || activeKeyTarget!=null || preeditSelection.needsReadback())
            throw new AssertionError("unexpected active cursor state");
    }
    boolean holding(){requireIdle();return false;}
    boolean awaitingPrefix(){requireIdle();return false;}
    boolean awaitingEvidence(){requireIdle();return false;}
    boolean knownOpening(){requireIdle();return false;}
    boolean retireChangedPreedit(EntryField origin,EditorInfo info,Object connection){
        throw new AssertionError("unexpected tracked preedit field");
    }
    boolean confirmPosition(InputConnection connection){
        throw new AssertionError("unexpected cursor read");
    }
    boolean confirmPosition(InputConnection connection,EntryField field,long notice){
        throw new AssertionError("unexpected gesture position check");
    }
    void accepted(int session,InputConnection connection,int units){
        requireIdle();
        if(session!=inputSession || connection!=owner || reject || writes!=1
                || units<=0 || units!=document.length())
            throw new AssertionError("unexpected editor acceptance");
    }
 }
 final IdleCursorWatch cursorWatch=new IdleCursorWatch();
 static final class Undo {boolean hasUndo(){return false;}void invalidate(){}}Undo beforeCaret=new Undo();
 static final class Association {void textEdited(){}}Association phraseAssociation;
 static final class CandidateClick {TextWrite entry;InputConnection owner;String raw;int session;CandidateClick(BoundCommitChecks h){entry=new TextWrite(h);owner=entry.owner;raw=h.buffer.toString();session=h.inputSession;}}
 boolean candidateClickCurrent(CandidateClick c){return c.owner==owner&&c.session==inputSession&&c.raw.equals(buffer.toString());}
 boolean candidateClickFields(CandidateClick c,boolean committed){return candidateClickCurrent(c);}
'''+ '\n'.join(parts.values()).replace('TextWrite(WangshuIme host)','TextWrite(BoundCommitChecks host)')+'''
 static int checks,failures;static void check(boolean b,String label){checks++;if(!b)failures++;System.out.println((b?"PASS ":"FAIL ")+label);}
 public static void main(String[]args){
 BoundCommitChecks h=new BoundCommitChecks();h.buffer.append("`");check(h.finishRaw()&&h.buffer.length()==0&&h.writes==0&&h.document.equals("SELECTED"),"marker-only raw finalize clears local state without deleting selection");
 h=new BoundCommitChecks();h.buffer.append("``");check(h.commitPending("")&&h.buffer.length()==0&&h.writes==0&&h.document.equals("SELECTED"),"marker-only Escape cancellation preserves selection");
 h=new BoundCommitChecks();h.buffer.append("`");check(h.commitCandidate(new CandidateClick(h),"")&&h.buffer.length()==0&&h.writes==0&&h.document.equals("SELECTED"),"marker-only no-candidate confirmation preserves selection");
 h=new BoundCommitChecks();h.buffer.append("nihao`OpenAI`");check(h.finishRaw()&&h.document.equals("nihaoOpenAI")&&h.buffer.length()==0&&h.writes==1,"raw finalize commits rendered text once and clears raw provenance");
 h=new BoundCommitChecks();h.buffer.append("nihao`OpenAI`");check(h.commitCandidate(new CandidateClick(h),"你好OpenAI")&&h.document.equals("你好OpenAI")&&h.buffer.length()==0&&h.writes==1,"selected mixed candidate commits once through actual bound adapter");
 h=new BoundCommitChecks();h.buffer.append("nihao`OpenAI`");h.reject=true;check(!h.finishRaw()&&h.buffer.toString().equals("nihao`OpenAI`")&&h.writes==1,"rejected raw finalize preserves grammar without retry");
 h=new BoundCommitChecks();h.buffer.append("nihao`OpenAI`");h.reject=true;check(!h.commitCandidate(new CandidateClick(h),"你好OpenAI")&&h.buffer.toString().equals("nihao`OpenAI`")&&h.writes==1,"rejected candidate preserves pending grammar without retry");
 h=new BoundCommitChecks();h.buffer.append("`");final BoundCommitChecks target=h;h.onOwner=()->{target.inputSession++;};check(!h.finishRaw()&&h.buffer.toString().equals("`")&&h.writes==0,"marker-only stale session cannot clear a newer pending binding");
 h=new BoundCommitChecks();h.buffer.append("nihao`OpenAI`");check(h.commitPending("")&&h.document.equals("SELECTED")&&h.writes==0&&h.buffer.length()==0,"Escape discards local preedit without deleting the selected host text");
 h=new BoundCommitChecks();h.buffer.append("ni");h.preeditOwner=h.owner;h.owner=(text,c)->{throw new AssertionError("wrong editor write");};check(!h.finishRaw()&&h.writes==0,"a replacement connection cannot claim older local preedit");
 check(verifiedCandidateInsertion(new SplitSelection.Snapshot("niZ",2,2),new SplitSelection.Snapshot("ni你Z",3,3),"ni","你"),"verified learning preserves an identical raw suffix already in the document");
 check(verifiedCandidateInsertion(new SplitSelection.Snapshot("A𐐀Z",1,3),new SplitSelection.Snapshot("A你Z",2,2),"ni","你"),"verified learning recognizes exact UTF-16 selection replacement");
 check(!verifiedCandidateInsertion(new SplitSelection.Snapshot("niZ",2,2),new SplitSelection.Snapshot("你Z",1,1),"ni","你"),"readback that deletes original text cannot count toward learning");
 System.out.println("TOTAL "+checks+" checks; failures="+failures+"; actual TextWrite/PendingTextCommit/commitCandidate bodies, synthetic editor only");if(failures>0)System.exit(1);
 }
}
'''
p=out/'BoundCommitChecks.java';p.write_text(code)
for label,cmd in [('compile',['java','-m','jdk.compiler/com.sun.tools.javac.Main','-d',str(out/'classes'),str(p),str(java/'MixedComposition.java'),str(java/'PendingTextCommit.java'),str(java/'PreeditSelection.java'),str(java/'SplitSelection.java')]),('run',['java','-cp',str(out/'classes'),'org.wangshu.ime.BoundCommitChecks'])]:
 x=subprocess.run(cmd,capture_output=True,text=True);(out/(label+'.txt')).write_text(x.stdout+x.stderr);print(x.stdout+x.stderr,end='')
 if label=='compile' and x.returncode:raise SystemExit(x.returncode)
(out/'receipt.json').write_text(json.dumps({'source_sha256':hashlib.sha256(s.encode()).hexdigest(),'fragments':{n:hashlib.sha256(v.encode()).hexdigest() for n,v in parts.items()},'test_exit':x.returncode,'scope':'Production TextWrite/bound commit bodies; actual PendingTextCommit class. Synthetic external editor with idle CursorWatch only. Active cursor cases and Android framework NOT_RUN.'},indent=2))
raise SystemExit(x.returncode)
