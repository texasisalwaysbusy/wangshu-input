package org.wangshu.ime;

import android.os.*;
import android.view.inputmethod.InputConnection;
import java.util.concurrent.*;
import java.util.function.BooleanSupplier;

/** Local bounded provider controller. Reading/evaluation runs away from the keyboard UI thread. */
final class MathAssociation implements AutoCloseable {
    interface Host {
        boolean allowed();
        int session();
        InputConnection connection();
        /** Read only this captured connection; do not access mutable views from the worker. */
        SplitSelection.Snapshot read(InputConnection connection);
        void show(Display display);
        boolean insert(InputConnection owner,int session,SplitSelection.Snapshot expected,
                       BooleanSupplier current,String value);
        void unavailable();
    }
    interface Provider {ContextMathCandidates.Result suggest(String context,String expression);}
    static final class Display {
        final long generation;final int session;final InputConnection connection;
        final SplitSelection.Snapshot before;final ContextMathCandidates.Candidate candidate;
        Display(long generation,int session,InputConnection connection,SplitSelection.Snapshot before,ContextMathCandidates.Candidate candidate){this.generation=generation;this.session=session;this.connection=connection;this.before=before;this.candidate=candidate;}
    }
    private final Host host;private final Provider provider;
    private final Handler handler=new Handler(Looper.getMainLooper());
    private final ThreadPoolExecutor worker=new ThreadPoolExecutor(1,1,0,TimeUnit.MILLISECONDS,new ArrayBlockingQueue<>(1),r->{Thread thread=new Thread(r,"local-math-candidate");thread.setDaemon(true);return thread;},new ThreadPoolExecutor.DiscardOldestPolicy());
    private volatile long generation;private volatile boolean closed;private Runnable debounce,timeout;private Future<?> running;private Display visible;
    // Main-thread anchor for a pending result, visible choice or synchronous insertion.
    private int expectedCaret = -1;
    MathAssociation(Host host){this(host,ContextMathCandidates::suggest);}
    MathAssociation(Host host,Provider provider){this.host=host;this.provider=provider;}
    private void main(){if(Looper.myLooper()!=Looper.getMainLooper())throw new IllegalStateException("Main thread required");}
    private boolean current(long id,int session,InputConnection connection){
        return !closed&&id==generation&&host.allowed()&&host.session()==session&&host.connection()==connection&&
                host.allowed()&&host.session()==session&&!closed&&id==generation;
    }
    // Worker-only cancellation fence. Host eligibility belongs to the main thread;
    // cancellation stops later stages, but cannot interrupt an already-started IPC.
    private boolean workerCancelled(long id){return closed||id!=generation||Thread.currentThread().isInterrupted();}
    void clear() { reset(-1); }

    private void reset(int caret) {
        main();
        generation++;
        if (debounce != null) handler.removeCallbacks(debounce);
        if (timeout != null) handler.removeCallbacks(timeout);
        if (running != null) running.cancel(true);
        debounce = timeout = null;
        running = null;
        visible = null;
        expectedCaret = caret;
        host.show(null);
    }

    void selectionChanged(int start, int end, boolean composing, boolean refresh) {
        main();
        if (composing || start < 0 || start != end) {
            if (refresh || visible != null || debounce != null || expectedCaret >= 0) clear();
            return;
        }
        if (refresh || (expectedCaret >= 0 && start != expectedCaret)) request(start);
        else expectedCaret = start;
    }

    void request() { request(-1); }

    private void request(int caret) {
        main();
        long id = generation + 1;
        reset(caret);
        if (id != generation || closed || !host.allowed()) return;
        final int session = host.session();
        final InputConnection connection = host.connection();
        if (connection == null || closed || generation != id) return;
        debounce=()->{
            if(!current(id,session,connection))return;
            final long deadline=SystemClock.elapsedRealtime()+1000;timeout=()->{if(id==generation){clear();}};handler.postDelayed(timeout,1000);
            running=worker.submit(()->{
                SplitSelection.Snapshot before=null;ContextMathCandidates.Result result=null;
                try{
                    if(workerCancelled(id))return;
                    before=host.read(connection);
                    if(workerCancelled(id))return;
                    String[] query=query(before);
                    if(query!=null){
                        if(workerCancelled(id))return;
                        result=provider.suggest("",query[1]);
                        if(workerCancelled(id))return;
                        if(result.status!=ContextMathCandidates.Status.READY){
                            result=provider.suggest(query[0],query[1]);
                            if(workerCancelled(id))return;
                        }
                    }
                    if(result!=null&&result.status==ContextMathCandidates.Status.READY){
                        if(workerCancelled(id))return;
                        SplitSelection.Snapshot after=host.read(connection);
                        if(workerCancelled(id))return;
                        if(!WangshuIme.sameVoiceSnapshot(before,after))result=null;
                    }
                }catch(RuntimeException refused){before=null;result=null;/* No input logging or retry. Typing remains available. */}
                // Do not clear shared main-thread fields: a replacement request may own them.
                if(workerCancelled(id))return;
                final SplitSelection.Snapshot captured=before;final ContextMathCandidates.Result answer=result;
                handler.post(()->{
                    if(!current(id,session,connection))return;if(SystemClock.elapsedRealtime()>deadline){clear();return;}
                    if(timeout!=null)handler.removeCallbacks(timeout);timeout=null;running=null;
                    if(answer==null||answer.status!=ContextMathCandidates.Status.READY||answer.candidate.text.length()>256){visible=null;host.show(null);return;}
                    if (expectedCaret >= 0 && captured.start != expectedCaret) {
                        if (caret < 0) request(expectedCaret);
                        return;
                    }
                    expectedCaret = captured.start;
                    visible=new Display(id,session,connection,captured,answer.candidate);host.show(visible);
                });
            });
        };handler.postDelayed(debounce,120);
    }
    /** Each line/semicolon ends a context statement; the active final expression must end in '='. */
    static String[] query(SplitSelection.Snapshot before){
        if(before==null||before.text==null||before.start!=before.end||before.start<1||before.start>before.text.length())return null;
        int split=Math.max(before.text.lastIndexOf('\n',before.start-1),Math.max(before.text.lastIndexOf(';',before.start-1),before.text.lastIndexOf('；',before.start-1)));
        int from=split+1;if(before.start-from>ContextMathCandidates.MAX_EXPRESSION_UTF16)return null;
        String expression=before.text.substring(from,before.start).trim();if(!expression.endsWith("=")||expression.length()<2)return null;
        int contextEnd=Math.max(0,split),contextStart=Math.max(0,contextEnd-ContextMathCandidates.MAX_CONTEXT_UTF16);
        if(contextStart>0){int boundary=before.text.indexOf('\n',contextStart);if(boundary<0||boundary>=contextEnd)return null;contextStart=boundary+1;}
        return new String[]{before.text.substring(contextStart,contextEnd).replace('；',';'),expression};
    }
    void accept(Display selected){
        main();
        if (selected == null || selected != visible || !current(selected.generation, selected.session, selected.connection)) {
            host.unavailable();
            return;
        }
        SplitSelection.Snapshot now;
        try { now = host.read(selected.connection); } catch (RuntimeException unreadable) { now = null; }
        if (!current(selected.generation, selected.session, selected.connection)
                || !WangshuIme.sameVoiceSnapshot(selected.before, now)) {
            if (selected == visible && generation == selected.generation) clear();
            host.unavailable();
            return;
        }
        long acceptedEpoch = generation + 1;
        reset(selected.before.start);
        BooleanSupplier owned = () -> current(acceptedEpoch, selected.session, selected.connection);
        if (!owned.getAsBoolean()) { host.unavailable(); return; }
        SplitSelection.Snapshot afterHide;
        try { afterHide = host.read(selected.connection); } catch (RuntimeException unreadable) { afterHide = null; }
        if (!owned.getAsBoolean() || !WangshuIme.sameVoiceSnapshot(selected.before, afterHide)) {
            host.unavailable();
            return;
        }
        boolean accepted;
        try{accepted=host.insert(selected.connection,selected.session,selected.before,owned,selected.candidate.text);}
        catch(RuntimeException uncertain){accepted=false;}
        if(!accepted)host.unavailable();
    }
    @Override public void close(){main();clear();closed=true;worker.shutdownNow();}
}
