package org.wangshu.ime;

import android.os.Looper;
import android.text.Spanned;
import android.view.inputmethod.ExtractedText;
import android.view.inputmethod.ExtractedTextRequest;
import android.view.inputmethod.InputConnection;
import java.util.function.BooleanSupplier;

/**
 * Bounded, ephemeral delete-before-caret transaction. No gesture/UI or service fields.
 * Call edit methods on the main thread; invalidate on lifecycle/input identity changes.
 * InputConnection has no compare-and-swap: an unverified write is UNCERTAIN, never retried.
 */
public final class BeforeCaretEditor {
    public static final int MAX_UTF16 = 32768;
    public interface Provider { InputSession current(); }
    public static final class InputSession {
        public final InputConnection connection;
        public final long id;
        public final boolean privateInput;
        private final BooleanSupplier field;
        private final EditorActions.LocalWrite local;
        private BooleanSupplier completion = () -> true;
        private BooleanSupplier precedingDelete = () -> true;
        private final boolean imeProxy;
        public InputSession(InputConnection connection,long id,boolean privateInput) {
            this(connection,id,privateInput,()->true,false);
        }
        InputSession(InputConnection connection,long id,boolean privateInput,BooleanSupplier field) {
            this(connection, id, privateInput, field, true);
        }
        private InputSession(InputConnection connection, long id, boolean privateInput,
                             BooleanSupplier field, boolean imeProxy) {
            this.imeProxy = imeProxy;
            this.connection=connection;this.id=id;this.privateInput=privateInput;this.field=field;
            this.local = EditorActions.localWrite(field);
        }
    }
    public enum State { APPLIED, NO_OP, REJECTED, UNCERTAIN }
    public enum Reason {
        VERIFIED, AT_START, NO_UNDO, WRONG_THREAD, UNAVAILABLE_OR_PRIVATE,
        UNSAFE_SNAPSHOT, NON_COLLAPSED_SELECTION, STALE_HOST, BATCH_REJECTED,
        SELECTION_REJECTED, COMMIT_REJECTED, HOST_EXCEPTION, WRITE_NOT_VERIFIED
    }
    public static final class Result {
        public final State state;
        public final Reason reason;
        public final boolean undoAvailable;
        private Result(State state,Reason reason,boolean undoAvailable) {
            this.state=state;this.reason=reason;this.undoAvailable=undoAvailable;
        }
    }
    private static final class Snapshot {
        final String text;final int start,end;
        Snapshot(String text,int start,int end){this.text=text;this.start=start;this.end=end;}
        boolean same(Snapshot other){return other!=null&&start==other.start&&end==other.end&&text.equals(other.text);}
    }
    private static final class Undo {
        final UndoTicket ticket=new UndoTicket();
        final InputSession owner;final String prefix,suffix;final long generation;
        Undo(InputSession owner,String prefix,String suffix,long generation){this.owner=owner;this.prefix=prefix;this.suffix=suffix;this.generation=generation;}
    }
    /** Identifies a displayed undo action without retaining the deleted text. */
    public static final class UndoTicket {private UndoTicket(){}}
    /** Ephemeral preview identity; release must still match its exact editor/text/caret. */
    public static final class Preview {
        private final InputSession owner;private final Snapshot before;private final long generation;
        private Preview(InputSession owner,Snapshot before,long generation){this.owner=owner;this.before=before;this.generation=generation;}

        boolean follows(String text, int caret) {
            return before.start == caret && before.end == caret && before.text.equals(text);
        }
        InputConnection externalOwner() { return owner.local == null ? owner.connection : null; }
        int prefixEnd() { return before.start; }
    }
    private final Provider provider;
    private long generation;
    private Undo undo;

    // A callback can arrive inside a host read, even after the gesture went
    // idle or undo consumed its ticket. Track only offsets, never host text.
    private int expectedStart = -1, expectedEnd = -1;
    private int lastStart, lastEnd;
    private long notices, matchingNotices;

    private void expect(int start, int end) {
        expectedStart = start;
        expectedEnd = end;
    }

    synchronized boolean observeSelection(int start, int end, boolean composing) {
        notices++;
        boolean usable = !composing && start >= 0 && end >= 0;
        matchingNotices = !usable ? 0
                : start == lastStart && end == lastEnd ? matchingNotices + 1 : 1;
        lastStart = start;
        lastEnd = end;
        if (undo != null && !undo.owner.completion.getAsBoolean()) {
            invalidate();
            return true;
        }
        if (expectedStart < 0 || (usable && start == expectedStart && end == expectedEnd)) {
            return false;
        }
        invalidate();
        return true;
    }

    // Before the first snapshot returns we do not yet know the anchor.
    // Every notification since capture began must agree, including duplicates.
    private boolean agreesSince(long mark, Snapshot value) {
        return mark == notices || (notices - mark <= matchingNotices
                && value.start == lastStart && value.end == lastEnd);
    }

    synchronized void dismiss(Preview preview) {
        if (preview != null && preview.generation == generation && undo == null) {
            invalidate();
        }
    }

    public BeforeCaretEditor(Provider provider) {
        if(provider==null)throw new IllegalArgumentException("Provider required");
        this.provider=provider;
    }
    /** Drops references only: Java immutable String storage cannot promise a zeroized heap. */
    public synchronized void invalidate() {
        generation++;
        undo = null;
        expect(-1, -1);
    }
    public synchronized UndoTicket undoTicket(){return undo!=null&&undo.generation==generation&&undo.owner.completion.getAsBoolean()?undo.ticket:null;}
    public synchronized boolean hasUndo(){return undoTicket()!=null;}
    private Result result(State state,Reason reason){return new Result(state,reason,hasUndo());}
    private InputSession current(){try{return provider.current();}catch(RuntimeException unavailable){return null;}}
    private boolean active(InputSession owner,long epoch){
        if(epoch!=generation||owner==null||owner.connection==null||owner.privateInput)return false;
        InputSession now=current();
        try {
            return now!=null&&!now.privateInput&&now.connection==owner.connection&&now.id==owner.id
                    &&owner.field.getAsBoolean()&&epoch==generation;
        } catch (RuntimeException unavailable) { return false; }
    }
    private static boolean validUtf16(String text){
        for(int i=0;i<text.length();i++){
            char c=text.charAt(i);
            if(Character.isHighSurrogate(c)){if(++i>=text.length()||!Character.isLowSurrogate(text.charAt(i)))return false;}
            else if(Character.isLowSurrogate(c))return false;
        }
        return true;
    }
    private Snapshot read(InputSession owner,long epoch){
        if(!active(owner,epoch))return null;
        try{
            ExtractedTextRequest request=new ExtractedTextRequest();
            // Reserve a whole surrogate pair beyond the accepted length.
            request.hintMaxChars=MAX_UTF16+2;
            request.hintMaxLines=MAX_UTF16+1;
            request.flags=InputConnection.GET_TEXT_WITH_STYLES;
            ExtractedText value=owner.connection.getExtractedText(request,0);
            // Only partialStartOffset identifies a delta. For a full snapshot,
            // partialEndOffset is unused; Chromium sets it to text.length().
            if(value==null||value.text==null||value.text.length()>MAX_UTF16||value.startOffset!=0||value.partialStartOffset!=-1)return null;
            if(value.text instanceof Spanned){
                Spanned styled=(Spanned)value.text;
                for(Object span:styled.getSpans(0,styled.length(),Object.class))if((styled.getSpanFlags(span)&Spanned.SPAN_COMPOSING)!=0)return null;
            }
            String text=value.text.toString();int start=value.selectionStart,end=value.selectionEnd;
            if(text.length()>MAX_UTF16||start<0||end<0||start>text.length()||end>text.length()||!validUtf16(text))return null;
            GraphemeMap boundary = new GraphemeMap(text);
            if(!boundary.isBoundary(start)||!boundary.isBoundary(end)||!active(owner,epoch))return null;
            return new Snapshot(text,start,end);
        }catch(RuntimeException unavailable){return null;}
    }
    public synchronized Preview prepareDelete(){
        return prepareDelete(() -> true);
    }
    synchronized Preview prepareDelete(BooleanSupplier precedingDelete) {
        return prepareDelete(precedingDelete, null);
    }
    synchronized Preview prepareDelete(BooleanSupplier precedingDelete, BooleanSupplier pressedField) {
        if(Looper.myLooper()!=Looper.getMainLooper() || !precedingDelete.getAsBoolean())return null;
        long mark = notices;
        long epoch = generation;
        InputSession owner = current();
        if (owner == null || (pressedField != null && owner.field != pressedField)) return null;
        Snapshot before = read(owner, epoch);
        if (before == null || before.start != before.end || !agreesSince(mark, before)) return null;
        if (!precedingDelete.getAsBoolean()) return null;
        owner.precedingDelete = precedingDelete;
        expect(before.start, before.end);
        return new Preview(owner, before, epoch);
    }
    /** Side-effect-free guard when moving back from a bulk preview to ordinary repeat. */
    public synchronized boolean matchesPreview(Preview expected){
        if(expected==null||Looper.myLooper()!=Looper.getMainLooper()||expected.generation!=generation)return false;
        return expected.before.same(read(expected.owner,expected.generation))
                && expected.owner.precedingDelete.getAsBoolean();
    }
    public synchronized Result deleteBeforeCaret(){return deleteBeforeCaret(null);}
    public synchronized Result deleteBeforeCaret(Preview expected){
        if(Looper.myLooper()!=Looper.getMainLooper())return result(State.REJECTED,Reason.WRONG_THREAD);
        long mark = notices;
        long priorGeneration=generation;
        if(expected!=null&&expected.generation!=priorGeneration)return result(State.REJECTED,Reason.STALE_HOST);
        // Carry the preview's field through release, batch selection, commit and undo.
        InputSession owner=expected==null?current():expected.owner;
        if(!active(owner,priorGeneration))return result(State.REJECTED,
                expected==null?Reason.UNAVAILABLE_OR_PRIVATE:Reason.STALE_HOST);
        Snapshot before=read(owner,priorGeneration);if(before==null)return result(State.REJECTED,Reason.UNSAFE_SNAPSHOT);
        if(!agreesSince(mark,before))return result(State.REJECTED,Reason.STALE_HOST);
        if(expected!=null&&(!expected.before.same(before)||!owner.precedingDelete.getAsBoolean()))
            return result(State.REJECTED,Reason.STALE_HOST);
        if(before.start!=before.end)return result(State.REJECTED,Reason.NON_COLLAPSED_SELECTION);
        if(before.start==0)return result(State.NO_OP,Reason.AT_START);
        String prefix=before.text.substring(0,before.start),suffix=before.text.substring(before.start);
        undo=null;
        long epoch=++generation;
        expect(before.start, before.end);
        Result applied=replace(owner,epoch,before,0,before.start,"",new Snapshot(suffix,0,0));
        if(applied.state==State.APPLIED){
            // The preview write is single use. Bind undo to the version
            // observed after it succeeds, not the pre-deletion revision.
            InputSession undoOwner = new InputSession(owner.connection, owner.id, false, owner.field, owner.imeProxy);
            undoOwner.completion = owner.completion;
            BooleanSupplier written = EditorActions.unchangedField(owner.field);
            if (!active(owner, epoch) || !written.getAsBoolean() || !owner.completion.getAsBoolean())
                return result(State.UNCERTAIN, Reason.WRITE_NOT_VERIFIED);
            undo=new Undo(undoOwner,prefix,suffix,epoch);
            return result(State.APPLIED,Reason.VERIFIED);
        }
        if (epoch == generation) expect(-1, -1);
        return applied;
    }
    public synchronized Result undo(){return undo(undoTicket());}
    public synchronized Result undo(UndoTicket ticket){
        if(Looper.myLooper()!=Looper.getMainLooper())return result(State.REJECTED,Reason.WRONG_THREAD);
        Undo saved=undo;
        if(saved==null||ticket==null)return result(State.REJECTED,Reason.NO_UNDO);
        if(saved.ticket!=ticket||saved.generation!=generation)return result(State.REJECTED,Reason.STALE_HOST);
        undo=null;
        long epoch=++generation;
        expect(0, 0);
        try {
            if (!active(saved.owner, epoch)) return result(State.REJECTED, Reason.UNAVAILABLE_OR_PRIVATE);
            Snapshot expected = new Snapshot(saved.suffix, 0, 0);
            Snapshot actual = read(saved.owner, epoch);
            if (!expected.same(actual) || !saved.owner.completion.getAsBoolean())
                return result(State.REJECTED,Reason.STALE_HOST);
            String restored = saved.prefix + saved.suffix;
            int caret = saved.prefix.length();
            return replace(saved.owner, epoch, actual, 0, 0, saved.prefix, new Snapshot(restored, caret, caret));
        } finally {
            if (epoch == generation) expect(-1, -1);
        }
    }
    private Result replace(InputSession owner,long epoch,Snapshot before,int start,int end,String value,Snapshot after){
        InputConnection connection=owner.connection;
        if (owner.local != null) {
            expect(after.start, after.end);
            try {
                boolean applied = owner.local.replace(before.text, before.start, before.end, start, end,
                        value, after.start, () -> active(owner, epoch) && owner.precedingDelete.getAsBoolean());
                BooleanSupplier written = EditorActions.unchangedField(owner.field);
                if (applied && after.same(read(owner, epoch)) && written.getAsBoolean())
                    return result(State.APPLIED, Reason.VERIFIED);
                return result(State.UNCERTAIN, Reason.WRITE_NOT_VERIFIED);
            } catch (RuntimeException failure) {
                return result(State.UNCERTAIN, Reason.HOST_EXCEPTION);
            }
        }
        boolean beginCalled=false,selectionSent=false,selectionAccepted=false,commitSent=false,commitAccepted=false,endReturned=false;
        Reason reason=Reason.WRITE_NOT_VERIFIED;
        try{
            beginCalled=true;
            if(!connection.beginBatchEdit())reason=Reason.BATCH_REJECTED;
            else if (!before.same(read(owner, epoch))
                    || !EditorActions.matchesReplacement(connection, before.text, before.start, before.end,
                            () -> active(owner, epoch))
                    || ((start != before.start || end != before.end) && !before.same(read(owner, epoch))))
                reason = Reason.STALE_HOST;
            else{
                expect(start, end);
                // Undo inserts at the verified collapsed point. Do not
                // republish it or move the caret back after a concurrent edit.
                selectionSent = start != before.start || end != before.end;
                // Transfer any unreported backspace origin before dispatch.
                if (!owner.precedingDelete.getAsBoolean()) return result(State.REJECTED,Reason.STALE_HOST);
                BooleanSupplier origin = selectionSent
                        ? EditorActions.watchPrefixSelection(owner.field, owner.precedingDelete,
                                before.start, start, end) : () -> true;
                if (!origin.getAsBoolean()) return result(State.REJECTED,Reason.STALE_HOST);
                if (selectionSent) selectionAccepted = connection.setSelection(start, end);
                boolean[] missingPrefix = selectionAccepted && owner.imeProxy && start == 0
                        && before.start == before.end && before.start == end && value.isEmpty()
                        ? new boolean[1] : null;
                Snapshot selected = new Snapshot(before.text, start, end);
                if (selectionSent && !selectionAccepted) reason = Reason.SELECTION_REJECTED;
                else if (!origin.getAsBoolean()
                        || !selected.same(read(owner, epoch))
                        || !EditorActions.checkReplacement(connection, before.text, start, end,
                                () -> active(owner, epoch) && origin.getAsBoolean(), missingPrefix, true)
                        // A change between two relative reads can leave both
                        // replies plausible while selecting extra text.
                        || !selected.same(read(owner, epoch))
                        || !origin.getAsBoolean() || !owner.completion.getAsBoolean()) {
                    reason = Reason.STALE_HOST;
                    // The IME opened a temporary prefix selection. A missing
                    // range receipt must never permit a commit. Collapse it
                    // only if independent relative reads agreed and a second
                    // full snapshot still proves our exact text and range.
                    if (missingPrefix != null && missingPrefix[0] && origin.getAsBoolean()
                            && owner.completion.getAsBoolean() && selected.same(read(owner, epoch))
                            && origin.getAsBoolean() && owner.completion.getAsBoolean()) {
                        expect(before.start, before.end);
                        owner.completion = EditorActions.watchPrefixResult(owner.field, origin,
                                before.start, start, end, before.start);
                        // Still UNCERTAIN, no retry and no undo on any reply.
                        connection.setSelection(before.start, before.end);
                    }
                }
                else{
                    // The immediately preceding read checks text, selection, IC and session.
                    // The platform offers no atomic condition-and-write API between these calls.
                    expect(after.start, after.end);
                    owner.completion = EditorActions.watchPrefixResult(owner.field, origin,
                            before.start, start, end, after.start);
                     commitSent=true;commitAccepted=connection.commitText(value,1);
                    if(!commitAccepted)reason=Reason.COMMIT_REJECTED;
                }
            }
        }catch(RuntimeException failure){reason=Reason.HOST_EXCEPTION;}
        finally{
            if(beginCalled)try{
                // Editor-side false can mean nesting reached zero. For an
                // IME dispatch, false means the request was not delivered.
                boolean delivered = connection.endBatchEdit();
                endReturned = delivered || !owner.imeProxy;
            }catch(RuntimeException failure){reason=Reason.HOST_EXCEPTION;}
        }
        Snapshot actual=read(owner,epoch);
        if(commitSent&&commitAccepted&&endReturned&&after.same(actual)&&owner.completion.getAsBoolean())return result(State.APPLIED,Reason.VERIFIED);
        if(!selectionSent&&!commitSent)return result(State.REJECTED,reason);
        // An accepted/dispatched edit can be delayed or race another host edit.
        // A momentarily unchanged snapshot is not proof that it was rejected.
        if(commitSent||selectionAccepted||reason==Reason.HOST_EXCEPTION)return result(State.UNCERTAIN,reason);
        if(before.same(actual))return result(State.REJECTED,reason);
        return result(State.UNCERTAIN,reason);
    }
}
