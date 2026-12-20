package org.wangshu.ime;

import android.icu.text.BreakIterator;
import android.text.Spanned;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.inputmethod.*;
import java.util.Locale;
import java.util.function.BooleanSupplier;

/** Bounded ephemeral navigation. Each action is bound to one connection/session; no retries. */
final class EditorActions {
    private static final int MAX_SNAPSHOT=100000;
    private final WangshuIme ime;
    boolean selecting;
    private int generation;
    private FieldTarget target;

    interface FieldGuard extends BooleanSupplier {
        boolean matches(EditorInfo observed);
    }

    // Inspect only an existing binding. A nested lookup can publish a new
    // target which a late callback must not retire on behalf of the old one.
    BooleanSupplier observedTarget() {
        return target;
    }

    void observeTarget(BooleanSupplier previous, EditorInfo observed) {
        FieldTarget active = target;
        if (active == null || active != previous) return;
        if (active.field instanceof FieldGuard && !((FieldGuard) active.field).matches(observed)) {
            target = null;
            clearSelection();
        }
    }

    // The voice observer must see the first connection lookup. Its cancellation
    // can be the only evidence of a temporary switch for another pending edit.
    void verifyTarget(BooleanSupplier previous, boolean retired) {
        if (previous == null || previous != target) return;
        if (retired) {
            target = null;
            clearSelection();
        } else {
            previous.getAsBoolean();
        }
    }

    // One immutable binding is shared by navigation, a held backspace,
    // its bulk preview and its undo. A retired target never becomes valid again.
    private final class FieldTarget implements BooleanSupplier {
        final int session = ime.editorSession();
        final BooleanSupplier field = ime.editorFieldGuard();
        final InputConnection connection = ime.getCurrentInputConnection();

        @Override public boolean getAsBoolean() {
            if (target != this) return false;
            try {
                if (session == ime.editorSession() && connection != null
                        && connection == ime.getCurrentInputConnection() && field.getAsBoolean()
                        && session == ime.editorSession() && target == this) return true;
            } catch (RuntimeException unavailable) { /* Fail closed for this binding only. */ }
            if (target == this) {
                target = null;
                clearSelection();
            }
            return false;
        }
    }

    BooleanSupplier captureTarget() {
        FieldTarget prior = target;
        if (prior != null && prior.getAsBoolean()) return prior;
        if (target != null) return () -> false; // A nested lookup already published a new target.
        FieldTarget next = new FieldTarget();
        if (target != null || next.session != ime.editorSession()) return () -> false;
        target = next;
        return next;
    }
    private boolean busy;
    private long selectionRevision;private int notifiedStart=-1,notifiedEnd=-1;
    private static final class Owner {
        final InputConnection connection;final int session,generation;final long selection;
        final BooleanSupplier field;
        Owner(InputConnection c,int s,int g,long r,BooleanSupplier field){
            connection=c;session=s;generation=g;selection=r;this.field=field;
        }
        Owner atSelection(long revision) {
            return new Owner(connection,session,generation,revision,field);
        }
    }
    EditorActions(WangshuIme service){ime=service;}
    private void clearSelection(){selecting=false;}
    void reset(){
        generation++;
        clearSelection();
        // Resetting selection after a successful batch must preserve its own undo.
        if (target != null && target.session != ime.editorSession()) target = null;
    }
    // Length of the most recent run of identical selection callbacks.
    private long matchingSelectionCount;
    void selection(int start,int end){
        matchingSelectionCount = start == notifiedStart && end == notifiedEnd ? matchingSelectionCount + 1 : 1;
        selectionRevision++;
        notifiedStart = start;
        notifiedEnd = end;
        // Even a duplicate selection may be the only notice of a field switch.
        if (target != null) target.getAsBoolean();
    }
    private boolean sameOwner(Owner owner){
        return owner!=null&&owner.connection!=null&&owner.generation==generation
            &&owner.session==ime.editorSession()&&owner.field.getAsBoolean()
            &&owner.session==ime.editorSession()&&owner.generation==generation;
    }
    private boolean current(Owner owner){return sameOwner(owner)&&owner.selection==selectionRevision;}
    private Owner begin(){
        if(Looper.myLooper()!=Looper.getMainLooper()||busy)return null;busy=true;
        try{
            int epoch=generation,session=ime.editorSession();long revision=selectionRevision;
            BooleanSupplier field=captureTarget();
            if(!field.getAsBoolean()){busy=false;return null;}
            Owner owner=new Owner(target.connection,session,epoch,revision,field);
            if(!current(owner)){busy=false;return null;}
            return owner;
        }catch(RuntimeException unavailable){busy=false;return null;}
    }
    static boolean validUtf16(String text){
        for(int i=0;i<text.length();i++){
            char c=text.charAt(i);
            if(Character.isHighSurrogate(c)){if(++i>=text.length()||!Character.isLowSurrogate(text.charAt(i)))return false;}
            else if(Character.isLowSurrogate(c))return false;
        }
        return true;
    }
    private ExtractedText snapshot(Owner owner){return snapshot(owner,false);}
    private ExtractedText snapshot(Owner owner,boolean rejectComposing){
        if(!current(owner))return null;
        ExtractedTextRequest request=new ExtractedTextRequest();
        // Reserve a whole surrogate pair beyond the accepted length.
        request.hintMaxChars=MAX_SNAPSHOT+2;
        request.hintMaxLines=MAX_SNAPSHOT+1;
        request.flags=InputConnection.GET_TEXT_WITH_STYLES;
        ExtractedText value=owner.connection.getExtractedText(request,0);
        // Only partialStartOffset identifies a delta. For a full snapshot,
        // partialEndOffset is unused; Chromium sets it to text.length().
        if(value==null||value.text==null||value.text.length()>MAX_SNAPSHOT||value.startOffset!=0||value.partialStartOffset!=-1)return null;
        if(rejectComposing&&value.text instanceof Spanned){
            Spanned styled=(Spanned)value.text;
            for(Object span:styled.getSpans(0,styled.length(),Object.class))if((styled.getSpanFlags(span)&Spanned.SPAN_COMPOSING)!=0)return null;
        }
        String text=value.text.toString();int start=value.selectionStart,end=value.selectionEnd;
        if(text.length()>MAX_SNAPSHOT||start<0||end<0||start>text.length()||end>text.length()||!validUtf16(text)||!current(owner))return null;
        // Freeze externally supplied mutable CharSequence/snapshot fields before computing offsets.
        ExtractedText frozen=new ExtractedText();frozen.text=text;frozen.selectionStart=start;frozen.selectionEnd=end;
        return frozen;
    }
    private boolean setSelection(Owner owner,ExtractedText before,int start,int end){
        if(!current(owner))return false;
        long revision=selectionRevision;
        boolean accepted=owner.connection.setSelection(start,end);
        if(!accepted||!sameOwner(owner))return false;
        if(selectionRevision!=revision&&(notifiedStart!=start||notifiedEnd!=end))return false;
        return verifyAfterWrite(owner,before.text.toString(),start,end,false);
    }
    private boolean verifyAfterWrite(Owner owner,String expected,int start,int end,boolean rejectComposing){
        if(!sameOwner(owner))return false;
        Owner readbackOwner=owner.atSelection(selectionRevision);
        ExtractedText observed=snapshot(readbackOwner,rejectComposing);
        return observed!=null&&observed.selectionStart==start&&observed.selectionEnd==end
                &&expected.contentEquals(observed.text)&&current(readbackOwner);
    }
    boolean toggle(){
        Owner owner=begin();if(owner==null)return false;
        try{
            ExtractedText value=snapshot(owner);if(value==null)return false;
            BreakIterator boundary=characterBoundaries(value);
            if(selecting){
                int end=value.selectionEnd;
                if(!boundary.isBoundary(end)||!setSelection(owner,value,end,end))return false;
                selecting=false;
                return true;
            }
            if(!atSelectionBoundaries(value,boundary)||!current(owner))return false;
            selecting=true;return true;
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    private static BreakIterator characterBoundaries(ExtractedText value){
        BreakIterator boundary=BreakIterator.getCharacterInstance(Locale.ROOT);
        boundary.setText(value.text.toString());
        return boundary;
    }
    private static boolean atSelectionBoundaries(ExtractedText value,BreakIterator boundary){
        return boundary.isBoundary(value.selectionStart)&&boundary.isBoundary(value.selectionEnd);
    }
    boolean move(int direction,boolean edge){
        Owner owner=begin();if(owner==null)return false;
        try{
            ExtractedText value=snapshot(owner);if(value==null)return false;
            // A touch or an application edit may replace either endpoint before its notification arrives.
            BreakIterator boundary=selecting||!edge
                    ?characterBoundaries(value):null;
            if(selecting&&!atSelectionBoundaries(value,boundary))return false;
            int current=value.selectionEnd,next;
            if(edge)next=direction<0?0:value.text.length();
            else if(!selecting&&value.selectionStart!=value.selectionEnd){
                next=direction<0?Math.min(value.selectionStart,value.selectionEnd):Math.max(value.selectionStart,value.selectionEnd);
                if(!boundary.isBoundary(next))return false;
            }
            else{next=direction<0?boundary.preceding(current):boundary.following(current);if(next==BreakIterator.DONE)next=current;}
            int from=selecting?value.selectionStart:next;
            return setSelection(owner,value,from,next);
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    boolean vertical(int code){
        Owner owner=begin();if(owner==null)return false;
        try{
            if(!current(owner))return false;
            int meta=selecting?KeyEvent.META_SHIFT_ON:0;long now=android.os.SystemClock.uptimeMillis();
            boolean down=false,up=false;
            try{down=owner.connection.sendKeyEvent(new KeyEvent(now,now,KeyEvent.ACTION_DOWN,code,0,meta));}
            finally{
                // Release only the captured connection, even if the down callback changed owners.
                up=owner.connection.sendKeyEvent(new KeyEvent(now,now,KeyEvent.ACTION_UP,code,0,meta));
            }
            return down&&up&&sameOwner(owner);
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    enum DeleteFailure {
        OWNER("编辑会话或选区已变化"),
        SNAPSHOT("编辑器未提供完整可核对的文字和选区"),
        GRAPHEME("选区未落在完整字符边界"),
        COMPOSING("编辑器未确认结束组合输入"),
        CHANGED("结束组合输入后未能确认文字和选区一致"),
        READBACK("编辑器未读回预期的删除结果"),
        WRITE("编辑器未确认删除结果");

        final String message;
        DeleteFailure(String message){this.message=message;}
    }
    static final class Deletion {
        final boolean accepted,changed,newline;
        final DeleteFailure failure;
        final String textAfter;
        final int caretAfter;

        Deletion(String textAfter, int caretAfter, boolean newline) {
            this.textAfter = textAfter;
            this.caretAfter = caretAfter;
            this.newline = newline;
            accepted = true;
            changed = textAfter != null;
            failure = null;
        }

        Deletion(DeleteFailure failure) {
            accepted = changed = newline = false;
            this.failure = failure;
            textAfter = null;
            caretAfter = -1;
        }
    }
    boolean delete(boolean forward){return deleteDetails(forward).accepted;}
    Deletion deleteDetails(boolean forward) {
        return deleteDetails(forward, null, -1);
    }

    Deletion deleteDetails(boolean forward, String previousText, int previousCaret) {
        Owner owner=begin();if(owner==null)return new Deletion(DeleteFailure.OWNER);
        try{
            // Separate surrounding/selected-text APIs may withhold or truncate data,
            // even below their requested limits. Only a complete bounded snapshot
            // can establish both selection endpoints and Unicode grapheme context.
            ExtractedText value=snapshot(owner);if(value==null)return new Deletion(DeleteFailure.SNAPSHOT);
            String text=value.text.toString();int start=Math.min(value.selectionStart,value.selectionEnd),end=Math.max(value.selectionStart,value.selectionEnd);
            if ((previousCaret >= 0 && (start != previousCaret || end != previousCaret))
                    || (previousText != null && !previousText.equals(text))) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            BreakIterator boundary=BreakIterator.getCharacterInstance(Locale.ROOT);boundary.setText(text);
            if(!boundary.isBoundary(start)||!boundary.isBoundary(end))return new Deletion(DeleteFailure.GRAPHEME);
            int next=start!=end?end:forward?boundary.following(end):boundary.preceding(start);
            if(next==BreakIterator.DONE)return current(owner)?new Deletion(null, -1, false):new Deletion(DeleteFailure.OWNER);
            if(!current(owner))return new Deletion(DeleteFailure.OWNER);
            // Composing markers need not survive cross-process styled-text copies.
            // Acknowledge ending composition, then require unchanged text/selection;
            // a false/throwing finish is never followed by a guessed deletion.
            if(!owner.connection.finishComposingText())return new Deletion(DeleteFailure.COMPOSING);
            if(!sameOwner(owner))return new Deletion(DeleteFailure.OWNER);
            // A cached extraction may lag a synchronous selection callback. Do not apply
            // the old grapheme length or range after the editor reports a new position.
            // A late matching callback must not hide an intervening move.
            if (selectionRevision != owner.selection &&
                    (notifiedStart != value.selectionStart || notifiedEnd != value.selectionEnd ||
                     selectionRevision - owner.selection > matchingSelectionCount)) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            owner=owner.atSelection(selectionRevision);
            ExtractedText after=snapshot(owner,true);
            if(after==null||value.selectionStart!=after.selectionStart||value.selectionEnd!=after.selectionEnd||!text.equals(after.text.toString())||!current(owner))return new Deletion(DeleteFailure.CHANGED);
            boolean selected=start!=end;
            int from=selected?start:Math.min(start,next);
            int to=selected?end:Math.max(start,next);
            int units=to-from;
            if(units==0)return new Deletion(DeleteFailure.GRAPHEME);
            clearSelection();
            boolean accepted=selected?owner.connection.commitText("",1)
                    :owner.connection.deleteSurroundingText(forward?0:units,forward?units:0);
            if(!accepted)return new Deletion(DeleteFailure.WRITE);
            String expected=text.substring(0,from)+text.substring(to);
            if(!verifyAfterWrite(owner,expected,from,from,true))return new Deletion(DeleteFailure.READBACK);
            String removed=text.substring(from,to);
            return new Deletion(expected, from, removed.indexOf('\n') >= 0 || removed.indexOf('\r') >= 0);
        }catch(RuntimeException uncertain){return new Deletion(DeleteFailure.WRITE);}finally{busy=false;}
    }
    boolean menu(int id){
        Owner owner=begin();if(owner==null)return false;
        try{
            if(!current(owner))return false;
            boolean accepted=owner.connection.performContextMenuAction(id);
            if(!sameOwner(owner))return false;
            if(accepted&&id==android.R.id.selectAll)clearSelection();
            return accepted;
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
}
