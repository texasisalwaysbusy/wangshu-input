package org.wangshu.ime;

import android.text.Spanned;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.inputmethod.*;
import java.util.function.BooleanSupplier;
import java.util.function.Predicate;

/** Bounded ephemeral navigation. Each action is bound to one connection/session; no retries. */
final class EditorActions {
    private static final int MAX_SNAPSHOT=100000;
    private final WangshuIme ime;
    boolean selecting;
    private int generation;
    private FieldTarget target;

    interface FieldGuard extends BooleanSupplier {
        boolean matches(EditorInfo observed);
        default boolean acceptsKey(InputConnection connection) { return true; }
        default boolean passwordField() { return false; }
        default boolean noLearning() { return false; }
        default int deleteKey(boolean forward) { return 0; }
        default LocalWrite captureWrite() { return null; }
        default BooleanSupplier unchanged() { return () -> true; }
    }

    interface LocalWrite {
        boolean replace(String expected, int anchor, int caret, int from, int to,
                        String value, int after, BooleanSupplier current);
    }

    private static FieldGuard policy(BooleanSupplier owner) {
        if (!(owner instanceof FieldTarget)) return null;
        BooleanSupplier field = ((FieldTarget) owner).field;
        return field instanceof FieldGuard ? (FieldGuard) field : null;
    }

    static BooleanSupplier unchangedField(BooleanSupplier owner) {
        FieldGuard guard = policy(owner);
        return guard == null ? () -> true : guard.unchanged();
    }

    static LocalWrite localWrite(BooleanSupplier owner) {
        FieldGuard guard = policy(owner);
        return guard == null || guard.passwordField() ? null : guard.captureWrite();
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
            retire(active);
        }
    }

    private void retire(FieldTarget previous) {
        if (previous == null || target != previous) return;
        if (previous.completion != null) previous.completion.valid = false;
        target = null;
        clearSelection();
    }

    // The voice observer must see the first connection lookup. Its cancellation
    // can be the only evidence of a temporary switch for another pending edit.
    void verifyTarget(BooleanSupplier previous, boolean retired) {
        if (previous == null || previous != target) return;
        if (retired) {
            retire(target);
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

        private Completion completion;

        BooleanSupplier watch(int initial, int from, int to, int previous, int expected) {
            // Keep only the newest operation. The prior observer stays invalid
            // even if another operation later reports the same offsets.
            if (completion != null) completion.valid = false;
            completion = new Completion(initial, from, to, previous, expected);
            return completion;
        }

        BooleanSupplier originGuard(int caret) {
            long mark = rangeMoves;
            return () -> target == this && (mark == rangeMoves
                    || (rangeMoves - mark <= sameOrigin && originStart == caret && originEnd == caret));
        }

        @Override public boolean getAsBoolean() {
            if (target != this) return false;
            try {
                if (session == ime.editorSession() && connection != null
                        && connection == ime.getCurrentInputConnection() && field.getAsBoolean()
                        && session == ime.editorSession() && target == this) return true;
            } catch (RuntimeException unavailable) { /* Fail closed for this binding only. */ }
            retire(this);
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
        if (target != null && target.session != ime.editorSession()) retire(target);
    }
    // Length of the most recent run of identical selection callbacks.
    private long matchingSelectionCount;

    // Record delivered evidence before any editor, framework or UI callback
    // can reenter. A later matching notice cannot erase a prior conflict.
    // This path is local only. It stores neither document nor connection.
    private long deletionNotice, matchingDeletionNotices;
    private int deletionStart = -1, deletionEnd = -1;


    // A callback can echo the requested range even when the preceding
    // caret moved. Keep a run of identical origins across nontrivial
    // transitions only. Duplicate reports must not erase a conflict.
    private long rangeMoves, sameOrigin;

    // Main-thread selection evidence, scoped to one field. No editor content
    // or connection is retained by the result. A notification can be absent,
    // coalesced from the initial caret, or repeat the expected endpoint.
    private static final class Completion implements BooleanSupplier {
        final int initial, from, to, previous, expected;
        boolean valid = true;
        private boolean observed;
        private int pendingOrigin = -1;
        private int pendingEnd = -1;
        private int expectedEnd;

        Completion(int initial, int from, int to, int previous, int expected) {
            this.initial = initial;
            this.from = from;
            this.to = to;
            this.previous = previous;
            this.expected = this.expectedEnd = expected;
        }

        void observeOrigin(int a, int b) {
            boolean combined = !observed && pendingOrigin >= 0 && a == pendingOrigin && b == pendingEnd;
            boolean compatible = combined || (a == from && b == to)
                    || (a == expected && b == expectedEnd)
                    || (expected == expectedEnd && a == b && (a == initial || a == previous));
            if (!compatible) valid = false;
        }

        void observePoint(int start, int end, boolean composing) {
            observed = true;
            if (composing || start != expected || end != expectedEnd) valid = false;
        }

        @Override public boolean getAsBoolean() { return valid; }
    }

    // A delayed notification can describe the previous insertion while its
    // token is still being observed. Never treat a withdrawal, local stub or
    // already superseded receipt as evidence for a new insertion.
    static boolean confirmsInsertion(BooleanSupplier receipt, int caret) {
        if (!(receipt instanceof Completion)) return false;
        Completion result = (Completion) receipt;
        return result.valid && result.initial == result.from && result.from == result.to
                && result.previous == result.initial && result.expected > result.initial
                && result.expected == caret;
    }

    // The editor can coalesce two consecutive insertions into one update.
    // Carry just the previous starting point, never text or a chain of observers.
    // A prior selection or cursor report already acknowledged that insertion.
    static BooleanSupplier watchInsertion(BooleanSupplier owner, BooleanSupplier prior,
                                          int caret, int after) {
        if (!(owner instanceof FieldTarget)) return () -> true;
        FieldTarget field = (FieldTarget) owner;
        int origin = -1;
        if (prior == field.completion && confirmsInsertion(prior, caret) && after > caret) {
            Completion previous = field.completion;
            if (!previous.observed) origin = previous.initial;
        }
        BooleanSupplier result = field.watch(caret, caret, caret, caret, after);
        field.completion.pendingOrigin = field.completion.pendingEnd = origin;
        return result;
    }

    // Plain edits have no intermediate selection. A callback can start
    // at the ordered input range or echo the resulting caret. For held
    // backspace only, allow the unreported start of this same sequence.
    static BooleanSupplier watchEdit(BooleanSupplier owner, BooleanSupplier prior,
                                     int anchor, int focus, int after) {
        if (!(owner instanceof FieldTarget)) return () -> true;
        FieldTarget field = (FieldTarget) owner;
        Completion previous = field.completion;
        int a = -1, b = -1;
        if (prior == previous && previous != null && previous.valid && !previous.observed
                && previous.expected == anchor && anchor == focus && after < focus) {
            a = previous.pendingOrigin >= 0 ? previous.pendingOrigin : previous.from;
            b = previous.pendingOrigin >= 0 ? previous.pendingEnd : previous.to;
        }
        BooleanSupplier receipt = field.watch(after, anchor, focus, after, after);
        field.completion.pendingOrigin = a;
        field.completion.pendingEnd = b;
        return receipt;
    }

    // The host can combine outstanding backspaces with the temporary
    // selection, or report just the final deletion. Consume the old origin
    // on the first acknowledgement. Never link two observer objects.
    static BooleanSupplier watchPrefixSelection(BooleanSupplier owner, BooleanSupplier prior,
                                               int caret, int from, int to) {
        if (!(owner instanceof FieldTarget) || !(prior instanceof Completion))
            return selectionOrigin(owner, caret);
        FieldTarget field = (FieldTarget) owner;
        Completion previous = (Completion) prior;
        if (previous != field.completion || !previous.valid || previous.expected != caret)
            return () -> false;
        int a = -1, b = -1;
        if (!previous.observed) {
            a = previous.pendingOrigin >= 0 ? previous.pendingOrigin : previous.from;
            b = previous.pendingOrigin >= 0 ? previous.pendingEnd : previous.to;
        }
        field.watch(caret, caret, caret, caret, from);
        Completion result = field.completion;
        result.expectedEnd = to;
        result.pendingOrigin = a;
        result.pendingEnd = b;
        return result;
    }

    static BooleanSupplier watchPrefixResult(BooleanSupplier owner, BooleanSupplier selection,
                                            int caret, int from, int to, int after) {
        int a = -1, b = -1;
        if (owner instanceof FieldTarget && selection instanceof Completion) {
            Completion range = (Completion) selection;
            if (range == ((FieldTarget) owner).completion && range.valid && !range.observed) {
                a = range.pendingOrigin;
                b = range.pendingEnd;
            }
        }
        BooleanSupplier result = watchResult(owner, caret, from, to, caret, after);
        if (result instanceof Completion) {
            ((Completion) result).pendingOrigin = a;
            ((Completion) result).pendingEnd = b;
        }
        return result;
    }

    static BooleanSupplier watchResult(BooleanSupplier owner, int initial, int from, int to,
                                       int previous, int expected) {
        if (!(owner instanceof FieldTarget)) return () -> true;
        return ((FieldTarget) owner).watch(initial, from, to, previous, expected);
    }
    private int originStart, originEnd;
    private long lastTransition, priorTransition;
    private int lastOriginStart, lastOriginEnd;

    // A notification can end at the expected point after departing from
    // a different range. Do not forget its origin at the next snapshot.
    long readMark() { return deletionNotice; }

    boolean unchangedSinceRead(long mark, int start, int end) {
        return mark >= lastTransition && unchangedForDeletion(mark, start, end);
    }

    void observeDeletion(int oldStart, int oldEnd, int start, int end, boolean composing) {
        if (oldStart != start || oldEnd != end) {
            priorTransition = lastTransition;
            lastTransition = deletionNotice + 1;
            lastOriginStart = oldStart;
            lastOriginEnd = oldEnd;
        }
        if (target != null && target.completion != null) {
            target.completion.observeOrigin(oldStart, oldEnd);
        }
        if (start != end && (oldStart != start || oldEnd != end)) {
            rangeMoves++;
            sameOrigin = oldStart == originStart && oldEnd == originEnd ? sameOrigin + 1 : 1;
            originStart = oldStart;
            originEnd = oldEnd;
        }
        observeDeletion(start, end, composing);
    }

    static BooleanSupplier selectionOrigin(BooleanSupplier field, int expectedCaret) {
        if (!(field instanceof FieldTarget)) return () -> true;
        return ((FieldTarget) field).originGuard(expectedCaret);
    }

    void observeDeletion(int start, int end, boolean composing) {
        // Cursor anchors have no prior range. They still carry independent
        // evidence of a move, even when a later callback restores the point.
        if (target != null && target.completion != null) {
            target.completion.observePoint(start, end, composing);
        }
        deletionNotice++;
        if (composing || start < 0 || end < 0) {
            matchingDeletionNotices = 0;
        } else if (start == deletionStart && end == deletionEnd) {
            matchingDeletionNotices++;
        } else {
            matchingDeletionNotices = 1;
        }
        deletionStart = start;
        deletionEnd = end;
    }

    boolean unchangedForDeletion(long since, int start, int end) {
        return since == deletionNotice || (since >= 0 && since < deletionNotice
                && deletionNotice - since <= matchingDeletionNotices
                && start == deletionStart && end == deletionEnd);
    }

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
            // Looking up the live field can rebind to another connection.
            // A panel action must still belong to the key that dispatched it.
            FieldGuard guard = policy(field);
            if ((guard != null && !guard.acceptsKey(owner.connection)) || !current(owner)) {
                busy = false;
                return null;
            }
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
    private ExtractedText snapshot(Owner owner, boolean rejectComposing) {
        return snapshot(owner, rejectComposing, () -> true);
    }

    private ExtractedText snapshot(Owner owner, boolean rejectComposing, BooleanSupplier mayRead) {
        return snapshot(owner, rejectComposing, mayRead, null);
    }

    // Only a dispatched external deletion has a receipt that can account
    // for a selection transition during its own synchronous readback.
    private boolean readable(Owner owner, Completion deletion) {
        if (deletion == null) return current(owner);
        if (!sameOwner(owner) || !deletion.valid || target == null || target.completion != deletion)
            return false;
        return owner.selection == selectionRevision || (deletion.observed
                && selectionRevision - owner.selection <= matchingSelectionCount
                && notifiedStart == deletion.expected && notifiedEnd == deletion.expected);
    }

    private ExtractedText snapshot(Owner owner, boolean rejectComposing, BooleanSupplier mayRead,
                                   Completion deletion) {
        return snapshot(owner, rejectComposing, mayRead, deletion, null);
    }

    private ExtractedText snapshot(Owner owner, boolean rejectComposing, BooleanSupplier mayRead,
                                   Completion deletion, Press press) {
        // current() can reenter the editor. Check local eligibility after
        // the last callback and before asking for any document text.
        FieldGuard guard = policy(owner.field);
        if ((guard != null && guard.passwordField())
                || !readable(owner, deletion) || !mayRead.getAsBoolean()) return null;
        ExtractedTextRequest request=new ExtractedTextRequest();
        // Reserve a whole surrogate pair beyond the accepted length.
        request.hintMaxChars=MAX_SNAPSHOT+2;
        request.hintMaxLines=MAX_SNAPSHOT+1;
        request.flags=InputConnection.GET_TEXT_WITH_STYLES;
        ExtractedText value=owner.connection.getExtractedText(request,0);
        // Only partialStartOffset identifies a delta. For a full snapshot,
        // partialEndOffset is unused; Chromium sets it to text.length().
        if(value==null||value.text==null||value.text.length()>MAX_SNAPSHOT||value.startOffset!=0||value.partialStartOffset!=-1)return null;
        if (rejectComposing && hasComposition(value.text)) return null;
        String text=value.text.toString();int start=value.selectionStart,end=value.selectionEnd;
        if(text.length()>MAX_SNAPSHOT||start<0||end<0||start>text.length()||end>text.length()||!validUtf16(text))return null;
        if (press != null && press.before != null) {
            // Only a fully captured press can distinguish a duplicate during
            // extraction. matchesPress checks both ordered endpoints, the
            // original text and every notice before rebinding the revision.
            if (!sameOwner(owner)) return null;
        } else if (!readable(owner, deletion)) return null;
        // Freeze externally supplied mutable CharSequence/snapshot fields before computing offsets.
        ExtractedText frozen=new ExtractedText();frozen.text=text;frozen.selectionStart=start;frozen.selectionEnd=end;
        return frozen;
    }
    // A host can silently change text or reverse a selection while returning
    // the first snapshot. Never collapse or extend its old active endpoint.
    private boolean stillAt(Owner owner, ExtractedText before, long mark) {
        ExtractedText now = snapshot(owner);
        return now != null && now.selectionStart == before.selectionStart
                && now.selectionEnd == before.selectionEnd && before.text.equals(now.text)
                && current(owner) && unchangedSinceRead(mark, before.selectionStart, before.selectionEnd);
    }
    private boolean setSelection(Owner owner, ExtractedText before, long mark, int start, int end) {
        if (!stillAt(owner, before, mark)) return false;
        long written = readMark();
        long revision = selectionRevision;
        if (!owner.connection.setSelection(start, end) || !sameOwner(owner)) return false;
        if (selectionRevision != revision && (notifiedStart != start || notifiedEnd != end)) return false;
        // Accept our own transition. A conflicting anchor, including one during
        // readback, cannot be erased by a later notification at the expected point.
        return verifyAfterWrite(owner, before.text.toString(), start, end, false,
                () -> unchangedForDeletion(written, start, end));
    }
    private boolean verifyAfterWrite(Owner owner, String expected, int start, int end, boolean rejectComposing) {
        return verifyAfterWrite(owner, expected, start, end, rejectComposing, () -> true);
    }

    private boolean verifyAfterWrite(Owner owner, String expected, int start, int end,
                                     boolean rejectComposing, BooleanSupplier active) {
        return verifyAfterWrite(owner, expected, start, end, rejectComposing, active, null);
    }

    private boolean verifyAfterWrite(Owner owner, String expected, int start, int end,
                                     boolean rejectComposing, BooleanSupplier active, Completion deletion) {
        if (!active.getAsBoolean() || !sameOwner(owner)) return false;
        Owner readbackOwner = owner.atSelection(selectionRevision);
        ExtractedText observed = snapshot(readbackOwner, rejectComposing, active, deletion);
        return observed != null && observed.selectionStart == start && observed.selectionEnd == end
                && expected.contentEquals(observed.text) && readable(readbackOwner, deletion) && active.getAsBoolean();
    }
    boolean toggle(){
        long mark = readMark();
        Owner owner=begin();if(owner==null)return false;
        try{
            ExtractedText value=snapshot(owner);if(value==null)return false;
            GraphemeMap boundary=characterBoundaries(value);
            if(selecting){
                int end=value.selectionEnd;
                if(!boundary.isBoundary(end)||!setSelection(owner,value,mark,end,end))return false;
                selecting=false;
                return true;
            }
            if (!atSelectionBoundaries(value,boundary) || !stillAt(owner, value, mark)) return false;
            selecting=true;return true;
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    private static GraphemeMap characterBoundaries(ExtractedText value) {
        return new GraphemeMap(value.text.toString());
    }
    private static boolean atSelectionBoundaries(ExtractedText value, GraphemeMap boundary) {
        return boundary.isBoundary(value.selectionStart)&&boundary.isBoundary(value.selectionEnd);
    }
    boolean move(int direction,boolean edge){
        long mark = readMark();
        Owner owner=begin();if(owner==null)return false;
        try{
            ExtractedText value=snapshot(owner);if(value==null)return false;
            // A touch or an application edit may replace either endpoint before its notification arrives.
            GraphemeMap boundary = selecting || !edge ? characterBoundaries(value) : null;
            if (boundary != null && !boundary.available()) return false;
            if(selecting&&!atSelectionBoundaries(value,boundary))return false;
            int current=value.selectionEnd,next;
            if(edge)next=direction<0?0:value.text.length();
            else if(!selecting&&value.selectionStart!=value.selectionEnd){
                next=direction<0?Math.min(value.selectionStart,value.selectionEnd):Math.max(value.selectionStart,value.selectionEnd);
                if(!boundary.isBoundary(next))return false;
            }
            else{next=direction<0?boundary.preceding(current):boundary.following(current);if(next==GraphemeMap.DONE)next=current;}
            int from=selecting?value.selectionStart:next;
            return setSelection(owner,value,mark,from,next);
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    boolean vertical(int code){
        Owner owner=begin();if(owner==null)return false;
        try{
            if(!current(owner))return false;
            return sendKey(owner, code, selecting ? KeyEvent.META_SHIFT_ON : 0);
        }catch(RuntimeException uncertain){return false;}finally{busy=false;}
    }
    private boolean sendKey(Owner owner, int code, int meta) {
        long now = android.os.SystemClock.uptimeMillis();
        boolean down, up;
        try {
            down = owner.connection.sendKeyEvent(new KeyEvent(now, now, KeyEvent.ACTION_DOWN, code, 0, meta));
        } finally {
            // Always release on the captured connection, never a newly focused one.
            up = owner.connection.sendKeyEvent(new KeyEvent(now, now, KeyEvent.ACTION_UP, code, 0, meta));
        }
        return down && up && sameOwner(owner);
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
    // A no-learning editor still needs equality checks for an explicit
    // backspace. Keep only a comparison value until release or cancellation.
    // snapshot() rejects malformed UTF-16 before either string reaches here.
    private static byte[] deleteTag(String value) {
        try {
            java.security.MessageDigest digest = java.security.MessageDigest.getInstance("SHA-256");
            byte[] bytes = value.getBytes(java.nio.charset.StandardCharsets.UTF_8);
            try {
                return digest.digest(bytes);
            } finally {
                java.util.Arrays.fill(bytes, (byte) 0);
            }
        } catch (java.security.NoSuchAlgorithmException unavailable) {
            return null;
        }
    }

    private static Predicate<String> matchText(String value, boolean noLearning) {
        if (!noLearning) return value::equals;
        byte[] tag = deleteTag(value);
        return candidate -> {
            if (tag == null) return false;
            byte[] actual = deleteTag(candidate);
            return actual != null && java.security.MessageDigest.isEqual(tag, actual);
        };
    }

    static final class Deletion {
        final boolean accepted,changed,newline;
        final DeleteFailure failure;
        final String textAfter;
        final Predicate<String> matchesAfter;
        final int caretAfter;
        final long noticeBeforeEdit;
        final BooleanSupplier completion;

        Deletion(String textAfter, int caretAfter, boolean newline, long notice, BooleanSupplier receipt,
                 boolean noLearning) {
            noticeBeforeEdit = notice;
            completion = receipt;
            matchesAfter = textAfter == null ? null : matchText(textAfter, noLearning);
            this.textAfter = noLearning ? null : textAfter;
            this.caretAfter = caretAfter;
            this.newline = newline;
            accepted = true;
            changed = textAfter != null;
            failure = null;
        }

        Deletion(DeleteFailure failure) {
            noticeBeforeEdit = -1;
            completion = () -> false;
            accepted = changed = newline = false;
            this.failure = failure;
            textAfter = null;
            matchesAfter = null;
            caretAfter = -1;
        }
    }
    // One touch can outlive the selection that it was meant to edit. Keep
    // both endpoints in order, including reversed selections. Opaque fields
    // and pending composition must not be read on down.
    static final class Press {
        private final Owner owner;
        private final Predicate<String> before;
        private final int start, end;

        private final long noticed;

        private final LocalWrite local;

        private final java.util.function.BiPredicate<Integer, Integer> insertionOrigins;

        Press(Owner owner, ExtractedText before, long noticed, LocalWrite local,
              java.util.function.BiPredicate<Integer, Integer> insertionOrigins) {
            this.insertionOrigins = insertionOrigins;
            this.local = local;
            this.noticed = noticed;
            this.owner = owner;
            start = before == null ? -1 : before.selectionStart;
            end = before == null ? -1 : before.selectionEnd;
            FieldGuard guard = policy(owner.field);
            this.before = before == null ? null
                    : matchText(before.text.toString(), guard != null && guard.noLearning());
        }

        // Carry the preedit's original host range across the last pending
        // character. Do not read the current field to invent a new anchor.
        Press withDocument(InputConnection connection, String text, int start, int end) {
            if (owner.connection != connection || text == null || start < 0 || end < 0
                    || start > text.length() || end > text.length()) return null;
            ExtractedText expected = new ExtractedText();
            expected.text = text;
            expected.selectionStart = start;
            expected.selectionEnd = end;
            return new Press(owner, expected, noticed, local, null);
        }
    }

    // Hardware DEL and a button click already have an editor owner. A
    // fresh lookup can see another connection even after the key preflight.
    // Bind without reading either document; deleteDetails rechecks this
    // exact press before any snapshot, finish or password key dispatch.
    Press captureKeyPress(Object connection, int session, BooleanSupplier sameField) {
        long noticed = deletionNotice;
        Owner owner = begin();
        if (owner == null) return null;
        try {
            if (owner.connection != connection || owner.session != session
                    || !sameField.getAsBoolean() || !current(owner)) return null;
            return new Press(owner, null, noticed, localWrite(owner.field), null);
        } catch (RuntimeException unavailable) {
            return null;
        } finally {
            busy = false;
        }
    }

    Press capturePress(BooleanSupplier targetAtDown, boolean readDocument, BooleanSupplier mayRead) {
        return capturePress(targetAtDown, readDocument, mayRead, null);
    }

    Press capturePress(BooleanSupplier targetAtDown, boolean readDocument, BooleanSupplier mayRead,
            java.util.function.IntFunction<java.util.function.BiPredicate<Integer, Integer>> origins) {
        long noticed = deletionNotice;
        Owner owner = begin();
        if (owner == null) return null;
        try {
            // begin() may rebind after a synchronous change of focus.
            // Do not inspect the text in that newly focused editor.
            if (owner.field != targetAtDown) return null;
            LocalWrite local = localWrite(owner.field);
            ExtractedText before = readDocument ? snapshot(owner, false, mayRead) : null;
            if (readDocument && (before == null || !mayRead.getAsBoolean())) return null;
            return new Press(owner, before, noticed, local,
                    origins != null && before != null && before.selectionStart == before.selectionEnd
                            ? origins.apply(before.selectionStart) : null);
        } finally {
            busy = false;
        }
    }

    // One late acknowledgement of a known insertion can arrive after
    // DOWN. Validate all reported destinations separately, even duplicates.
    private boolean knownOrigin(Press press, long mark) {
        if (mark >= lastTransition) return true;
        return press != null && press.insertionOrigins != null && press.noticed >= priorTransition
                && press.insertionOrigins.test(lastOriginStart, lastOriginEnd);
    }

    private static boolean samePressOwner(Press press, Owner owner) {
        Owner original = press.owner;
        return original.field == owner.field && original.generation == owner.generation
                && original.session == owner.session && original.connection == owner.connection;
    }

    private boolean matchesPress(Press press, Owner owner, ExtractedText value) {
        if (press == null) return true;
        if (!knownOrigin(press, press.noticed)
                || !unchangedForDeletion(press.noticed, value.selectionStart, value.selectionEnd)) return false;
        if (!samePressOwner(press, owner)) return false;
        Owner original = press.owner;
        if (selectionRevision != original.selection &&
                (selectionRevision - original.selection > matchingSelectionCount ||
                 notifiedStart != value.selectionStart || notifiedEnd != value.selectionEnd)) return false;
        return press.before == null || (press.start == value.selectionStart
                && press.end == value.selectionEnd && press.before.test(value.text.toString()));
    }

    // A full extraction can lag a silent move during finishComposingText.
    // A local observation can veto a write. It never supplies a deletion range.
    private boolean windowAgrees(Owner owner, String expected, int start, int end,
                                 int from, int to, boolean complexEdge, BooleanSupplier active) {
        // Opaque password targets never reach this method. A no-learning
        // flag still permits ephemeral checks of an explicit deletion.
        boolean privateField = ime.privateInput();
        // A host may acknowledge finish before its local composing span
        // disappears. Use the existing reads as vetoes, never as a new range.
        final int flags = InputConnection.GET_TEXT_WITH_STYLES;
        final int radius = 32;
        boolean clipped = false;
        if (!privateField && android.os.Build.VERSION.SDK_INT >= 31) {
            if (!current(owner) || !active.getAsBoolean()) return false;
            SurroundingText window = owner.connection.getSurroundingText(radius, radius, flags);
            if (!current(owner) || !active.getAsBoolean()) return false;
            if (window != null) {
                int left = Math.min(window.getSelectionStart(), window.getSelectionEnd());
                int right = Math.max(window.getSelectionStart(), window.getSelectionEnd());
                int offset = window.getOffset();
                if (left < 0 || left > start || right - left != end - start
                        || offset < -1 || (offset >= 0 && offset != start - left)) return false;
                CharSequence observed = window.getText();
                if (observed == null || observed.length() > MAX_SNAPSHOT
                        || hasComposition(observed)) return false;
                String actual = observed.toString();
                if (actual.length() < right || actual.length() - right > expected.length() - end
                        || !expected.regionMatches(start - left, actual, 0, actual.length())) {
                    return false;
                }
                clipped = left < Math.min(radius, start - from)
                        || actual.length() - right < Math.min(radius, to - end);
                if (!clipped && !complexEdge && (offset >= 0 || start == end)) return true;
            }
        }
        // A cached full extraction can disagree with the live selection
        // even after finish. Never spend commitText("") on an unconfirmed
        // range. Reuse the independent text and unique-context checks.
        if (start != end) {
            return checkReplacement(owner.connection, expected, start, end,
                    () -> current(owner) && active.getAsBoolean(), null, false);
        }
        // Check the deletion side near a multi-unit cluster or when a
        // window is missing or short. Never retry a conflict or a write.
        if (!current(owner) || !active.getAsBoolean()) return false;
        boolean backward = from < start;
        CharSequence side = backward ? owner.connection.getTextBeforeCursor(radius, flags)
                : owner.connection.getTextAfterCursor(radius, flags);
        if (!current(owner) || !active.getAsBoolean()) return false;
        // Legacy editors may implement neither API. They still need both
        // complete extractions; a known short window needs corroboration.
        if (side == null) return !clipped;
        if (side.length() > radius || hasComposition(side)) return false;
        String actual = side.toString();
        int count = actual.length();
        if (count < Math.min(radius, to - from) || count > radius) return false;
        if (!expected.regionMatches(backward ? start - count : end, actual, 0, count)) return false;
        // The deletion side alone can still match when a collapsed caret
        // expanded into a range on the other side of the same point.
        if (!current(owner) || !active.getAsBoolean()) return false;
        CharSequence opposite = backward ? owner.connection.getTextAfterCursor(radius, flags)
                : owner.connection.getTextBeforeCursor(radius, flags);
        if (!current(owner) || !active.getAsBoolean()) return false;
        if (opposite == null) return !clipped;
        if (opposite.length() > radius || hasComposition(opposite)) return false;
        String far = opposite.toString();
        int available = backward ? expected.length() - end : start;
        return far.length() == Math.min(radius, available)
                && expected.regionMatches(backward ? end : start - far.length(), far, 0, far.length());
    }

    boolean delete(boolean forward){return deleteDetails(forward).accepted;}
    Deletion deleteDetails(boolean forward) {
        return deleteDetails(forward, null, -1);
    }

    Deletion deleteDetails(boolean forward, String previousText, int previousCaret) {
        return deleteDetails(forward, previousText, previousCaret, null, () -> true);
    }

    Deletion deleteDetails(boolean forward, String previousText, int previousCaret,
                           Press press, BooleanSupplier active) {
        return deleteDetails(forward, previousText == null ? null : previousText::equals,
                previousCaret, press, active, null, null);
    }

    Deletion deleteDetails(boolean forward, Predicate<String> previousText, int previousCaret,
                           Press press, BooleanSupplier active, BooleanSupplier previous,
                           BooleanSupplier repeatTarget) {
        long noticed = deletionNotice;
        Owner owner=begin();if(owner==null)return new Deletion(DeleteFailure.OWNER);
        try{
            // Lookup may return the old connection while publishing a new one.
            // A matching caret or even identical text cannot transfer a press.
            if ((press != null && !samePressOwner(press, owner))
                    || (repeatTarget != null && owner.field != repeatTarget)
                    || (previous != null && !previous.getAsBoolean())) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            FieldGuard guard = policy(owner.field);
            if (guard != null && guard.passwordField()) {
                // Password selection and character boundaries belong to the
                // host. Send just one bound press. A dispatched pair is never
                // proof of a document change and cannot arm repeat or undo.
                int code = guard.deleteKey(forward);
                if (code <= 0 || previous != null || previousText != null || previousCaret >= 0
                        || !current(owner) || !active.getAsBoolean() || deletionNotice != noticed
                        || (press != null && (press.before != null || press.noticed != noticed || press.owner.selection != owner.selection))) {
                    return new Deletion(DeleteFailure.CHANGED);
                }
                clearSelection();
                return sendKey(owner, code, 0) ? new Deletion(null, -1, false, -1, () -> false, false)
                        : new Deletion(DeleteFailure.WRITE);
            }
            LocalWrite local = press == null ? localWrite(owner.field) : press.local;
            // Separate surrounding/selected-text APIs may withhold or truncate data,
            // even below their requested limits. Only a complete bounded snapshot
            // can establish both selection endpoints and Unicode grapheme context.
            ExtractedText value = snapshot(owner, false, active, null, press);
            if (value == null) return new Deletion(DeleteFailure.SNAPSHOT);
            String text=value.text.toString();int start=Math.min(value.selectionStart,value.selectionEnd),end=Math.max(value.selectionStart,value.selectionEnd);
            if (!active.getAsBoolean() || !matchesPress(press, owner, value)
                    || !unchangedForDeletion(noticed, value.selectionStart, value.selectionEnd)
                    || (previousCaret >= 0 && (start != previousCaret || end != previousCaret))
                    || (previousText != null && !previousText.test(text))) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            if (press != null && press.before != null) owner = owner.atSelection(selectionRevision);
            GraphemeMap boundary = new GraphemeMap(text);
            if(!boundary.isBoundary(start)||!boundary.isBoundary(end))return new Deletion(DeleteFailure.GRAPHEME);
            int next=start!=end?end:forward?boundary.following(end):boundary.preceding(start);
            if(next==GraphemeMap.DONE)return current(owner)?new Deletion(null, -1, false, -1, () -> false, false):new Deletion(DeleteFailure.OWNER);
            if(!current(owner))return new Deletion(DeleteFailure.OWNER);
            // Composing markers need not survive cross-process styled-text copies.
            // Acknowledge ending composition, then require unchanged text/selection;
            // a false/throwing finish is never followed by a guessed deletion.
            if (!active.getAsBoolean()) return new Deletion(DeleteFailure.CHANGED);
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
            // A repeat has its own completion receipt. A first press can
            // accept only an insertion echo already bound at DOWN.
            if (!unchangedForDeletion(noticed, value.selectionStart, value.selectionEnd)
                    || (previous == null && !knownOrigin(press, noticed))) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            owner=owner.atSelection(selectionRevision);
            boolean selected=start!=end;
            int from=selected?start:Math.min(start,next);
            int to=selected?end:Math.max(start,next);
            int units=to-from;
            if(units==0)return new Deletion(DeleteFailure.GRAPHEME);
            // A stale one-unit delete at either side of a longer cluster
            // can split it. Check both sides, including the non-deleted one.
            boolean complexEdge = !selected && ((start > 0 && !boundary.isBoundary(start - 1))
                    || (end < text.length() && !boundary.isBoundary(end + 1)));
            if (!active.getAsBoolean()
                    || !windowAgrees(owner, text, start, end, from, to, complexEdge, active)) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            ExtractedText after = snapshot(owner, true, active);
            if(after==null||value.selectionStart!=after.selectionStart||value.selectionEnd!=after.selectionEnd||!text.equals(after.text.toString())||!current(owner))return new Deletion(DeleteFailure.CHANGED);
            // A read or finish callback may have stopped the held key.
            // Check the local token after all host calls and before writing.
            if (!active.getAsBoolean()
                    || !unchangedForDeletion(noticed, value.selectionStart, value.selectionEnd)
                    || (previous == null && !knownOrigin(press, noticed))) {
                return new Deletion(DeleteFailure.CHANGED);
            }
            // A late acknowledgement can arrive inside any of the reads above.
            if (previous != null && !previous.getAsBoolean()) return new Deletion(DeleteFailure.CHANGED);
            clearSelection();
            // An echo during finish belongs to the previous position.
            // From dispatch onward, only the resulting caret is compatible.
            long beforeEdit = deletionNotice;
            BooleanSupplier receipt = local == null
                    ? watchEdit(owner.field, previous, value.selectionStart, value.selectionEnd, from)
                    : () -> true;
            // The shared core chooses a whole cluster in UTF-16. Only the transport
            // count is in code points. Never retry a rejected edit in units.
            boolean accepted;
            if (local != null) {
                Owner bound = owner;
                accepted = local.replace(text, value.selectionStart, value.selectionEnd, from, to, "", from,
                        () -> active.getAsBoolean() && current(bound)
                                && unchangedForDeletion(noticed, value.selectionStart, value.selectionEnd)
                                && (previous != null || knownOrigin(press, noticed)));
            } else if (selected) {
                accepted = owner.connection.commitText("", 1);
            } else {
                int count = text.codePointCount(from, to);
                try {
                    accepted = owner.connection.deleteSurroundingTextInCodePoints(
                            forward ? 0 : count, forward ? count : 0);
                } catch (AbstractMethodError unsupported) {
                    return new Deletion(DeleteFailure.WRITE);
                }
            }
            if(!accepted)return new Deletion(DeleteFailure.WRITE);
            String expected=text.substring(0,from)+text.substring(to);
            BooleanSupplier written = unchangedField(owner.field);
            Completion confirmation = receipt instanceof Completion ? (Completion) receipt : null;
            if (!verifyAfterWrite(owner, expected, from, from, true, active, confirmation)
                    || !written.getAsBoolean() || !receipt.getAsBoolean()) {
                return new Deletion(DeleteFailure.READBACK);
            }
            String removed=text.substring(from,to);
            return new Deletion(expected, from, removed.indexOf('\n') >= 0 || removed.indexOf('\r') >= 0,
                    beforeEdit, receipt, guard != null && guard.noLearning());
        }catch(RuntimeException uncertain){return new Deletion(DeleteFailure.WRITE);}finally{busy=false;}
    }
    static boolean hasComposition(CharSequence value) {
        if (!(value instanceof Spanned)) return false;
        Spanned styled = (Spanned) value;
        for (Object span : styled.getSpans(0, styled.length(), Object.class)) {
            if ((styled.getSpanFlags(span) & Spanned.SPAN_COMPOSING) != 0) return true;
        }
        return false;
    }

    // Check a range against the live editor. Never take a replacement
    // destination from a local reply or retry the write.
    static boolean matchesReplacement(InputConnection connection, String text,
                                      int anchor, int focus, BooleanSupplier active) {
        return checkReplacement(connection, text, anchor, focus, active, null, true);
    }

    // The optional output distinguishes an unavailable prefix range receipt
    // from a contradictory reply. Neither permits replacing any text.
    static boolean checkReplacement(InputConnection connection, String text,
                                    int anchor, int focus, BooleanSupplier active,
                                    boolean[] missingPrefix, boolean inspectWindow) {
        if (missingPrefix != null) missingPrefix[0] = false;
        int start = Math.min(anchor, focus), end = Math.max(anchor, focus);
        if (start < 0 || end > text.length() || !active.getAsBoolean()) return false;
        final int radius = 16;
        final int flags = InputConnection.GET_TEXT_WITH_STYLES;
        boolean positioned = false;
        boolean rangeSeen = false;
        int leftSeen = 0, rightSeen = 0;
        boolean readLeft = false, readRight = false;
        if (inspectWindow && android.os.Build.VERSION.SDK_INT >= 31) {
            SurroundingText window = connection.getSurroundingText(radius, radius, flags);
            if (!active.getAsBoolean()) return false;
            if (window != null) {
                int left = Math.min(window.getSelectionStart(), window.getSelectionEnd());
                int right = Math.max(window.getSelectionStart(), window.getSelectionEnd());
                int offset = window.getOffset();
                if (left < 0 || left > start || right - left != end - start
                        || offset < -1 || (offset >= 0 && offset != start - left)) return false;
                CharSequence data = window.getText();
                if (data == null || data.length() > text.length() || hasComposition(data)) return false;
                String actual = data.toString();
                if (actual.length() < right || actual.length() - right > text.length() - end
                        || !text.regionMatches(start - left, actual, 0, actual.length())) return false;
                positioned = offset >= 0;
                rangeSeen = true;
                leftSeen = left;
                rightSeen = actual.length() - right;
            }
        }
        // A window can already be stale on return. A second channel must
        // still be allowed to veto the selection even for an unclipped reply.
        if (!active.getAsBoolean()) return false;
        CharSequence selected = connection.getSelectedText(flags);
        if (!active.getAsBoolean()) return false;
        // An older editor may answer only the plain-text variant. This is
        // specific to our temporary prefix, after a successful setSelection
        // and a full styled read. Never replace a conflicting answer or an
        // exception. Missing, ambiguous or changing ranges remain unwritable.
        boolean plainPrefix = selected == null && !rangeSeen && missingPrefix != null
                && anchor == 0 && focus == end && end > 0;
        if (plainPrefix) {
            selected = connection.getSelectedText(0);
            if (!active.getAsBoolean()) return false;
        }
        if (selected != null) {
            if (selected.length() != end - start) return false;
            String actual = selected.toString();
            if (actual.length() != end - start || hasComposition(selected)
                    || !text.regionMatches(start, actual, 0, actual.length())) return false;
            rangeSeen = true;
        }
        boolean missingRange = start != end && !rangeSeen;
        if (missingRange && (missingPrefix == null || anchor != 0 || focus != end)) return false;

        // Identical tokens can occur at different offsets. Text equality alone
        // is insufficient after the editor has acknowledged a selection.
        if (android.os.Build.VERSION.SDK_INT >= 31 && positioned && start != end) {
            if (!active.getAsBoolean()) return false;
            SurroundingText target = connection.getSurroundingText(0, 0, flags);
            if (!active.getAsBoolean() || target == null || target.getOffset() < 0) return false;
            int lo = Math.min(target.getSelectionStart(), target.getSelectionEnd());
            int hi = Math.max(target.getSelectionStart(), target.getSelectionEnd());
            if (lo < 0 || lo > start || target.getOffset() != start - lo
                    || hi - lo != end - start) return false;
            CharSequence body = target.getText();
            if (body == null || body.length() < hi || body.length() > text.length()
                    || hasComposition(body)) return false;
            String actual = body.toString();
            if (actual.length() < hi || !text.regionMatches(start - lo, actual, 0, actual.length()))
                return false;
            if (leftSeen >= Math.min(radius, start)
                    && rightSeen >= Math.min(radius, text.length() - end)) return active.getAsBoolean();
        }

        // Confirm the caret on the side with the most context. If the window
        // was clipped or missing, collect both sides and reject contradictions.
        boolean preferLeft = start > text.length() - end;
        for (int pass = 0; pass < 2; pass++) {
            boolean before = (pass == 0) == preferLeft;
            if (!active.getAsBoolean()) return false;
            CharSequence data = before ? connection.getTextBeforeCursor(radius, flags)
                    : connection.getTextAfterCursor(radius, flags);
            if (!active.getAsBoolean()) return false;
            if (data == null) continue;
            int available = before ? start : text.length() - end;
            if (data.length() > Math.min(radius, available)) return false;
            String actual = data.toString();
            int length = actual.length();
            if (length > radius || length > available || hasComposition(data)
                    || !text.regionMatches(before ? start - length : end, actual, 0, length)) return false;
            if (length == 0 && available > 0) return false;
            if (before) {
                leftSeen = Math.max(leftSeen, length);
                readLeft = true;
            } else {
                rightSeen = Math.max(rightSeen, length);
                readRight = true;
            }
            if (positioned && leftSeen >= Math.min(radius, start)
                    && rightSeen >= Math.min(radius, text.length() - end)) break;
        }
        if (!active.getAsBoolean()) return false;
        if (positioned) {
            if (start != end) return true; // the range was reconfirmed above
            // A repeated prefix or suffix can still match after a silent
            // cursor move. Require a current absolute point for insertions.
            if (android.os.Build.VERSION.SDK_INT < 31) return false;
            SurroundingText point = connection.getSurroundingText(radius, radius, flags);
            if (point == null || !active.getAsBoolean()) return false;
            int at = point.getSelectionStart();
            if (at < 0 || at > start || point.getSelectionEnd() != at
                    || point.getOffset() != start - at) return false;
            CharSequence context = point.getText();
            if (context == null || context.length() < at || context.length() > text.length()
                    || hasComposition(context)) return false;
            String slice = context.toString();
            return slice.length() == context.length() && slice.length() >= at
                    && text.regionMatches(start - at, slice, 0, slice.length()) && active.getAsBoolean();
        }
        // No absolute offset. An empty relative slice is insufficient.
        // Require the requested context on both sides and a unique location.
        if (leftSeen < Math.min(start, radius) || rightSeen < Math.min(text.length() - end, radius))
            return false;
        if (text.isEmpty()) return readLeft && readRight;
        // Bound matching work even for long identical selected strings.
        int sampleStart = Math.max(0, start - radius);
        String left = text.substring(sampleStart, Math.min(end, start + radius));
        int sampleEnd = Math.min(text.length(), end + radius);
        String right = text.substring(Math.max(start, end - radius), sampleEnd);
        int lastStart = text.length() - (sampleEnd - sampleStart);
        for (int pos = 0; pos <= lastStart; pos++) {
            if (pos == sampleStart) continue;
            if (text.startsWith(left, pos)
                    && text.startsWith(right, pos + sampleEnd - sampleStart - right.length())) return false;
        }
        if (plainPrefix && (!readLeft || !readRight)) return false;
        if (missingRange) {
            // Both relative endpoints must be observed, even the empty side
            // at the beginning. This can justify only a guarded collapse.
            if (readLeft && readRight && active.getAsBoolean()) missingPrefix[0] = true;
            return false;
        }
        return true;
    }

    BooleanSupplier trackReplacement(int start, int end) {
        long mark = deletionNotice;
        return () -> unchangedForDeletion(mark, start, end);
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
