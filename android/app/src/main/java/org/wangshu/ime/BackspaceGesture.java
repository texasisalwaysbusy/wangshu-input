package org.wangshu.ime;

import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/** Original owner-thread state machine. Host deletes one visible grapheme, never UTF-16 units. */
public final class BackspaceGesture {
    public interface Handle { void cancel(); }
    public interface Scheduler { Handle after(long milliseconds,Runnable action); }
    public interface Host {
        default BooleanSupplier captureTarget() { return () -> true; }
        DeleteResult deleteOne(long session);
        default Supplier<DeleteResult> captureFirstDelete(long session, BooleanSupplier target) {
            return () -> deleteOne(session);
        }
        /** Validate unchanged editor/session and a collapsed, bounded snapshot before deleting. */
        boolean deleteBeforeCaret(long session);
        void preview(boolean armed);
    }
    public static final class DeleteResult {
        public final boolean deleted,newline;
        final String textAfter;
        final java.util.function.Predicate<String> matchesAfter;
        final int caretAfter;
        final long noticeBeforeEdit;
        final BooleanSupplier completion;
        private final Supplier<DeleteResult> continuePending;

        public DeleteResult(boolean changed, boolean line) {
            this(changed, line, null, -1);
        }

        DeleteResult(boolean changed, boolean line, String text, int caret) {
            this(changed, line, text, caret, -1);
        }

        DeleteResult(boolean changed, boolean line, String text, int caret, long notice) {
            this(changed, line, text, caret, notice, () -> true);
        }

        DeleteResult(boolean changed, boolean line, String text, int caret, long notice,
                     BooleanSupplier completion) {
            this(changed, line, text, caret, notice, completion, text == null ? null : text::equals);
        }

        DeleteResult(boolean changed, boolean line, String text, int caret, long notice,
                     BooleanSupplier completion, java.util.function.Predicate<String> check) {
            this(changed, line, text, caret, notice, completion, check, null);
        }

        static DeleteResult pending(Supplier<DeleteResult> next) {
            return new DeleteResult(true, false, null, -1, -1, () -> true, null, next);
        }

        private DeleteResult(boolean changed, boolean line, String text, int caret,
                             long notice, BooleanSupplier completion, java.util.function.Predicate<String> check,
                             Supplier<DeleteResult> next) {
            matchesAfter = check;
            this.completion = completion;
            noticeBeforeEdit = notice;
            continuePending = next;
            deleted = changed;
            newline = line;
            textAfter = text;
            caretAfter = caret;
        }
    }
    public enum Phase { IDLE, ARMED, REPEATING, BULK_PREVIEW }
    private final Host host; private final Scheduler scheduler;
    private final long holdMillis; private final float upwardThreshold,sideSlop,touchSlopSquared;
    private final Thread owner=Thread.currentThread();
    private long session,generation,timerGeneration; private int pointer,steps,slowChars;
    private boolean bound,deleted; private float downX,downY; private Phase phase=Phase.IDLE;
    private boolean previewActive;private long previewOwner=-1;
    private BooleanSupplier pressedTarget;
    private Handle pending;
    // Held only from down to the first tap/repeat, or cancellation.
    private Supplier<DeleteResult> firstDelete;
    // Keep only the last verified result for this press. A new timer or
    // preview must not adopt an editor position it happens to find later.
    private DeleteResult lastRepeat;
    private long deletingToken = -1;

    // Identity only. Consulting the host here could re-enter another field.
    BooleanSupplier targetAtDown() {
        thread();
        return pressedTarget;
    }

    DeleteResult lastRepeat() {
        thread();
        return lastRepeat;
    }
    public BackspaceGesture(Host host,Scheduler scheduler,long holdMillis,float upwardThreshold,float sideSlop){
        this(host,scheduler,holdMillis,upwardThreshold,sideSlop,Math.min(8,Math.min(upwardThreshold,sideSlop)));
    }
    public BackspaceGesture(Host host,Scheduler scheduler,long holdMillis,float upwardThreshold,float sideSlop,float touchSlop){
        if(host==null||scheduler==null||holdMillis<1||!finite(upwardThreshold)||upwardThreshold<=0||!finite(sideSlop)||sideSlop<=0||!finite(touchSlop)||touchSlop<0)throw new IllegalArgumentException();
        this.host=host;this.scheduler=scheduler;this.holdMillis=holdMillis;this.upwardThreshold=upwardThreshold;this.sideSlop=sideSlop;touchSlopSquared=touchSlop*touchSlop;
    }
    private void thread(){if(Thread.currentThread()!=owner)throw new IllegalStateException("Owner thread required");}
    private static boolean finite(float f){return !Float.isNaN(f)&&!Float.isInfinite(f);}
    // A host read may synchronously start a different gesture in the same phase.
    long currentToken(){thread();return generation;}
    public Phase phase(){thread();return phase;}
    public void bind(long value){thread();if(bound&&session==value)return;session=value;bound=true;cancel();}
    public void unbind(){thread();bound=false;cancel();}
    public long down(int id,float x,float y){
        thread();if(!bound||phase!=Phase.IDLE||!finite(x)||!finite(y))return -1;
        pointer=id;downX=x;downY=y;steps=slowChars=0;deleted=false;phase=Phase.ARMED;long token=++generation;
        BooleanSupplier field;
        try { field=host.captureTarget(); }
        catch (RuntimeException unavailable) { cancel(token);return -1; }
        if (!current(token,id)) return -1;
        Supplier<DeleteResult> first;
        try { first = host.captureFirstDelete(session, field); }
        catch (RuntimeException unavailable) { cancel(token); return -1; }
        if (!current(token,id)) return -1;
        if (first == null) { cancel(token); return -1; }
        pressedTarget=field;
        firstDelete=first;
        schedule(holdMillis,token);return token;
    }
    private boolean current(long token,int id){return bound&&token==generation&&pointer==id&&phase!=Phase.IDLE;}
    private boolean sameTarget(long token) {
        BooleanSupplier field=pressedTarget;
        try {
            if (field!=null && field.getAsBoolean())
                return token==generation && field==pressedTarget && phase!=Phase.IDLE;
        } catch (RuntimeException unavailable) { /* Retire only this gesture. */ }
        cancel(token);
        return false;
    }
    private void stopTimer(){timerGeneration++;if(pending!=null){pending.cancel();pending=null;}}
    private void schedule(long milliseconds,long token){stopTimer();long timer=timerGeneration;pending=scheduler.after(milliseconds,()->repeat(token,timer));}
    private long delay(){return slowChars>0?220:Math.max(45,220-steps*25);}
    private void repeat(long token,long timer){
        thread();if(!bound||token!=generation||timer!=timerGeneration||(phase!=Phase.ARMED&&phase!=Phase.REPEATING))return;
        timerGeneration++;pending=null;phase=Phase.REPEATING;
        // Checking the field may enter preview, then resume with a fresh
        // timer. Neither transition allows the old timer to spend a delete.
        long validation = timerGeneration;
        if (!sameTarget(token) || phase != Phase.REPEATING || timerGeneration != validation) return;
        DeleteResult result;
        deletingToken = token;
        try {
            Supplier<DeleteResult> first = firstDelete;
            firstDelete = null;
            if (first != null) {
                result = first.get();
            } else if (lastRepeat != null && lastRepeat.continuePending != null) {
                result = lastRepeat.continuePending.get();
            } else {
                result = host.deleteOne(session);
            }
        } finally {
            if (deletingToken == token) deletingToken = -1;
        }
        if(!bound||token!=generation||phase!=Phase.REPEATING)return;
        if(result==null||!result.deleted){cancel();return;}deleted=true;
        lastRepeat = result;
        if(result.newline){slowChars=2;steps=0;}else if(slowChars>0){slowChars--;if(slowChars==0)steps=1;}else steps++;
        schedule(delay(),token);
    }
    private boolean target(float x,float y){return finite(x)&&finite(y)&&Math.abs(x-downX)<=sideSlop&&y<=downY-upwardThreshold;}
    private void clearPreview(long owner){if(previewActive&&previewOwner==owner){previewActive=false;previewOwner=-1;host.preview(false);}}
    public void move(long token,int id,float x,float y){
        thread();if(!current(token,id))return;
        if(!finite(x)||!finite(y)){cancel();return;}
        if(phase==Phase.ARMED){float dx=x-downX,dy=y-downY;if(dx*dx+dy*dy>touchSlopSquared)cancel();return;}
        if (deletingToken == token) {
            cancel(token);
            return;
        }
        if(target(x,y)){
            if(phase!=Phase.BULK_PREVIEW){if(!sameTarget(token))return;stopTimer();phase=Phase.BULK_PREVIEW;previewActive=true;previewOwner=token;host.preview(true);}
        }else if(phase==Phase.BULK_PREVIEW){
            phase=Phase.REPEATING;clearPreview(token);if(current(token,id))schedule(220,token);
        }
    }
    public void up(long token,int id,float x,float y){
        thread();if(!current(token,id))return;
        float dx=x-downX,dy=y-downY;Phase finalPhase=phase;boolean bulk=finalPhase==Phase.BULK_PREVIEW&&target(x,y),tap=finalPhase==Phase.ARMED&&finite(x)&&finite(y)&&dx*dx+dy*dy<=touchSlopSquared;
        if ((bulk||tap)&&!sameTarget(token)) return;
        long input=session;
        if(bulk){
            // Preserve the host's preview snapshot until its one release action.
            // Invalidate timers first; only then clear the preview and its text.
            lastRepeat = null;
            firstDelete = null;
            stopTimer();phase=Phase.IDLE;pressedTarget=null;generation++;
            try{if(bound&&session==input)host.deleteBeforeCaret(input);}finally{clearPreview(token);}
            return;
        }
        Supplier<DeleteResult> first = firstDelete;
        cancel();
        if (bound && session == input && tap && !deleted && first != null) first.get();
    }
    public void cancel(long token){thread();if(token==generation)cancel();}
    public void cancel() {
        thread();
        lastRepeat = null;
        stopTimer();
        long owner = previewOwner;
        phase = Phase.IDLE;
        pressedTarget = null;
        firstDelete = null;
        generation++;
        clearPreview(owner);
    }
}
