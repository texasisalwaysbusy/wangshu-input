package org.wangshu.ime;

import android.os.*;
import android.view.inputmethod.InputConnection;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.BooleanSupplier;

/** Optional local continuations. Saved phrases keep priority; original finite local examples are separately enabled. */
final class PersonalPhraseAssociation implements AutoCloseable {
    static final class PhraseData {final long revision;final List<String> phrases;PhraseData(long revision,List<String> phrases){this.revision=revision;this.phrases=Collections.unmodifiableList(new ArrayList<>(phrases));}}
    static final class Choice {final String suffix,label;final boolean builtin;Choice(String value,String source,boolean local){suffix=value;label=source;builtin=local;}}
    static final class Display {final long generation,revision;final int session;final InputConnection owner;final SplitSelection.Snapshot snapshot;final PersonalPhraseSuggestions.Language language;final String suffix;final List<Choice> choices;final boolean numericPanel,fromMovement,enhanced;
        Display(long g,long r,int s,InputConnection o,SplitSelection.Snapshot snap,PersonalPhraseSuggestions.Language l,List<Choice> values,boolean numeric,boolean movement){this(g,r,s,o,snap,l,values,numeric,movement,false);}
        Display(long g,long r,int s,InputConnection o,SplitSelection.Snapshot snap,PersonalPhraseSuggestions.Language l,List<Choice> values,boolean numeric,boolean movement,boolean enhanced){generation=g;revision=r;session=s;owner=o;snapshot=snap;language=l;choices=Collections.unmodifiableList(new ArrayList<>(values));suffix=choices.get(0).suffix;numericPanel=numeric;fromMovement=movement;this.enhanced=enhanced;}}
    interface Host {
        boolean allowed();
        int session();
        InputConnection connection();
        PersonalPhraseSuggestions.Language language();
        SplitSelection.Snapshot read(InputConnection owner);
        PhraseData phrases()throws Exception;
        long revision();
        void show(Display display);
        boolean insert(InputConnection owner,int session,SplitSelection.Snapshot expected,
                       BooleanSupplier current,String text);
        void unavailable();
        default boolean savedEnabled(){return true;}
        default boolean localEnabled(){return false;}
        default boolean numericPanel(){return false;}
        default boolean cursorEnabled(){return true;}
        default List<Choice> localSuggestions(String before,String after,
                PersonalPhraseSuggestions.Language language,boolean numericPanel){return Collections.emptyList();}
        default boolean enhancementEnabled(){return false;}
        default List<Choice> enhanceLocalSuggestions(String before,String after,List<Choice> choices){
            return Collections.emptyList();
        }
        default List<Choice> enhanceLocalSuggestions(String before,String after,List<Choice> choices,
                EnhancementCancellation cancellation) {
            return enhanceLocalSuggestions(before,after,choices);
        }
        default boolean retract(InputConnection owner,int session,SplitSelection.Snapshot expected,
                                BooleanSupplier current,int utf16){return false;}
    }
    private final Host host;private final Handler handler=new Handler(Looper.getMainLooper());
    private final ThreadPoolExecutor worker=new ThreadPoolExecutor(1,1,0,TimeUnit.MILLISECONDS,new ArrayBlockingQueue<>(1),r->{Thread t=new Thread(r,"personal-phrase-candidate");t.setDaemon(true);return t;},new ThreadPoolExecutor.DiscardOldestPolicy());
    private final ThreadPoolExecutor enhancementWorker=new ThreadPoolExecutor(1,1,0,TimeUnit.MILLISECONDS,
            new ArrayBlockingQueue<>(1),r->{Thread t=new Thread(r,"local-next-word");t.setDaemon(true);return t;},
            new ThreadPoolExecutor.DiscardOldestPolicy());
    private static final long ENHANCEMENT_BUDGET_MS = 350;
    static final class EnhancementCancellation {
        private boolean cancelled;
        private Runnable stop;

        synchronized boolean bind(Runnable cancelRun) {
            if(cancelled)return false;
            stop=cancelRun;
            return true;
        }

        synchronized void unbind() {
            stop=null;
        }

        synchronized void cancel() {
            if(cancelled)return;
            cancelled=true;
            if(stop!=null){
                Runnable cancelRun=stop;
                stop=null;
                cancelRun.run();
            }
        }
    }

    private static final class Enhancement {
        final Display base;
        final boolean savedEnabled;
        final EnhancementCancellation cancellation=new EnhancementCancellation();
        final long deadline=SystemClock.elapsedRealtime()+ENHANCEMENT_BUDGET_MS;
        Future<?> future;
        Runnable expire;
        Enhancement(Display base,boolean savedEnabled){this.base=base;this.savedEnabled=savedEnabled;}
    }
    private Enhancement pendingEnhancement;

    // A tap or horizontal drag claims this rendered row. Do not replace
    // its views on pointer-up or while a posted click is waiting. A new
    // editor request gets a new generation and can be enhanced as usual.
    // Only a number crosses threads. No snapshot or editor is retained.
    private volatile long engagedGeneration = -1;

    void beginInteraction(Display display) {
        main();
        if (!closed && display != null && display == visible && display.generation == generation) {
            engagedGeneration = display.generation;
        }
    }

    private boolean enhancementStopped(Enhancement job) {
        return job.base.generation == engagedGeneration || workerCancelled(job.base.generation)
                || SystemClock.elapsedRealtime() >= job.deadline;
    }

    private volatile long generation;private volatile boolean closed;private Runnable debounce,timeout;private Future<?> running;private Display visible;private Undo undo;private boolean editing;
    // Main thread only. A conflicting callback during insert/readback must not
    // be forgotten if a later read happens to find the original caret again.
    private int checkingUndoCaret = -1;
    private int insertingFrom = -1;
    // A callback can arrive before either worker read, or after both.
    // Its old and new offsets may agree with each other but not the result.
    private int requestedCaret = -1;
    // A single in-memory baseline distinguishes a selection notification from a text edit.
    private String observedText;
    private InputConnection observedOwner;
    private int observedSession;
    private boolean selectionPending, selectionUnsettled, acknowledgedEdit;
    private static final class Undo {final Object ticket=new Object();final int session;final InputConnection owner;final PersonalPhraseSuggestions.Language language;final SplitSelection.Snapshot before,after;final int units;Undo(Display display,SplitSelection.Snapshot result,int length){session=display.session;owner=display.owner;language=display.language;before=display.snapshot;after=result;units=length;}}
    PersonalPhraseAssociation(Host host){this.host=host;}
    private void main(){if(Looper.myLooper()!=Looper.getMainLooper())throw new IllegalStateException("Main thread required");}
    private boolean sameEditor(int session,InputConnection owner,PersonalPhraseSuggestions.Language language){
        if(closed||owner==null||!host.allowed()||host.session()!=session||host.language()!=language)return false;
        InputConnection current=host.connection();
        // Acquiring the editor can synchronously invalidate the old session.
        return current==owner&&!closed&&host.allowed()&&host.session()==session&&host.language()==language;
    }
    private boolean current(long id,int session,InputConnection owner,PersonalPhraseSuggestions.Language language){return !closed&&id==generation&&sameEditor(session,owner,language)&&!closed&&id==generation;}
    // Worker-only cancellation fence. Host eligibility belongs to the main thread;
    // cancellation stops later stages, but cannot interrupt an already-started IPC.
    private boolean workerCancelled(long id){return closed||id!=generation||Thread.currentThread().isInterrupted();}
    void clear(){insertingFrom=checkingUndoCaret=-1;observedText=null;observedOwner=null;selectionPending=selectionUnsettled=acknowledgedEdit=false;cancel(true);}
    private void cancel(boolean dropUndo){main();if(dropUndo)undo=null;requestedCaret=-1;generation++;if(debounce!=null)handler.removeCallbacks(debounce);if(timeout!=null)handler.removeCallbacks(timeout);if(running!=null)running.cancel(true);cancelEnhancement();debounce=timeout=null;running=null;visible=null;host.show(null);}
    void selectionChanged(int start,int end,boolean composing,boolean moved){
        main();
        boolean unsettled=start<0||start!=end||composing;
        // A pre-write read may echo the original position. Once an ACK or
        // another notification arrives, the old position is no longer valid.
        // A duplicate can disagree with the rendered suggestion even when
        // moved is false. Keep its source caret through the synchronous hide.
        int source = visible != null ? visible.snapshot.start : insertingFrom;
        if (source < 0) source = requestedCaret;
        boolean staleSource = checkingUndoCaret < 0 && source >= 0 && start != source;
        boolean sourceEcho = !moved && !unsettled && start == insertingFrom;
        if (!sourceEcho) insertingFrom = -1;
        // moved compares successive host reports. Compare the undo anchor too.
        boolean conflict = (undo != null && (unsettled || undo.after.start != start))
                || (!sourceEcho && checkingUndoCaret >= 0 && (unsettled || checkingUndoCaret != start));
        if (conflict) {
            undo = null;
            checkingUndoCaret = -1;
        }
        // A conflict also invalidates an in-flight retract via generation.
        if (!moved && !unsettled && !selectionUnsettled && !conflict && !staleSource) {
            if (visible == null && checkingUndoCaret < 0 && insertingFrom < 0) requestedCaret = start;
            return;
        }
        selectionUnsettled=unsettled;selectionPending=true;
        if(selectionUnsettled){cancel(true);return;}
        request(start,null);
    }
    void textEdited(){main();insertingFrom=-1;selectionPending=selectionUnsettled=false;acknowledgedEdit=true;request();}
    void request(){request(-1,null);}
    private void request(int notifiedCaret,Undo committed){
        main();long id=generation+1;cancel(false);
        if(generation!=id)return;
        if (notifiedCaret >= 0) requestedCaret = notifiedCaret;
        if(closed||!host.allowed()){
            observedText=null;observedOwner=null;acknowledgedEdit=false;
            return;
        }
        if(selectionUnsettled)return;
        boolean savedEnabled=host.savedEnabled(),localEnabled=host.localEnabled(),numericPanel=host.numericPanel();
        boolean selectionRequest=selectionPending,cursorEnabled=host.cursorEnabled(),compare=selectionRequest&&!cursorEnabled;
        int session=host.session();InputConnection owner=host.connection();PersonalPhraseSuggestions.Language language=host.language();
        if(owner==null||language==null||generation!=id)return;
        if(committed!=null&&(!localEnabled||owner!=committed.owner||session!=committed.session||
                language!=committed.language||!current(id,session,owner,language)))return;
        String prior=observedOwner==owner&&observedSession==session?observedText:null;
        boolean editWithoutBaseline=acknowledgedEdit&&prior==null;
        debounce=()->{if(!current(id,session,owner,language)||numericPanel!=host.numericPanel()||
                savedEnabled!=host.savedEnabled()||localEnabled!=host.localEnabled()||
                (selectionRequest&&cursorEnabled!=host.cursorEnabled())||closed||id!=generation)return;long deadline=SystemClock.elapsedRealtime()+1000;timeout=()->{if(id==generation)cancel(false);};handler.postDelayed(timeout,1000);
            running=worker.submit(()->{SplitSelection.Snapshot before=null;PhraseData data=null;String suffix=null;List<Choice> choices=new ArrayList<>();
                try{
                    if(workerCancelled(id))return;
                    before=host.read(owner);
                    if(workerCancelled(id))return;
                    if(before!=null&&(before.start!=before.end||(notifiedCaret>=0&&before.start!=notifiedCaret)))before=null;
                    if(committed!=null&&!WangshuIme.sameVoiceSnapshot(committed.after,before))before=null;
                    if(before!=null&&(!compare||editWithoutBaseline||(prior!=null&&!prior.equals(before.text)))){
                        data=savedEnabled?host.phrases():new PhraseData(0,Collections.emptyList());
                        if(workerCancelled(id))return;
                        if(data!=null&&data.revision>=0){
                            String left=before.text.substring(0,before.start),right=before.text.substring(before.end);
                            suffix=savedEnabled?PersonalPhraseSuggestions.suggest(left,right,language,data.phrases):null;
                            if(suffix!=null)choices.add(new Choice(suffix,"常用语续写",false));
                            if(workerCancelled(id))return;
                            if(localEnabled){
                                int limit=choices.size()+8;
                                List<Choice> local=host.localSuggestions(left,right,language,numericPanel);
                                if(local!=null)for(Choice choice:local){
                                    if(choices.size()>=limit)break;
                                    if(choice!=null&&choice.builtin&&choice.suffix!=null&&!choice.suffix.isEmpty()&&choice.suffix.length()<=128&&choices.stream().noneMatch(old->old.suffix.equals(choice.suffix)))choices.add(choice);
                                }
                            }
                            suffix=choices.isEmpty()?null:choices.get(0).suffix;
                            if(workerCancelled(id))return;
                            if(suffix!=null){
                                SplitSelection.Snapshot after=host.read(owner);
                                if(workerCancelled(id))return;
                                if(!WangshuIme.sameVoiceSnapshot(before,after)){before=null;suffix=null;choices.clear();}
                            }
                        }
                    }
                }catch(Exception refused){before=null;data=null;suffix=null;choices.clear();}
                // Do not clear shared main-thread fields: a replacement request may own them.
                if(workerCancelled(id))return;
                final SplitSelection.Snapshot captured=before;final PhraseData saved=data;final String result=suffix;final List<Choice> results=new ArrayList<>(choices);
                handler.post(()->{if(!current(id,session,owner,language)||savedEnabled!=host.savedEnabled()||localEnabled!=host.localEnabled()||numericPanel!=host.numericPanel()||
                        (selectionRequest&&cursorEnabled!=host.cursorEnabled()) || closed || generation != id) return;
                    if (SystemClock.elapsedRealtime() > deadline) { cancel(false); return; }
                    if (timeout != null) handler.removeCallbacks(timeout);
                    timeout = null;
                    running = null;
                    if (captured != null && !caretMatches(captured)) return;
                    if(captured!=null){
                        observedText=captured.text;observedOwner=owner;observedSession=session;acknowledgedEdit=false;
                        if(!selectionRequest||(compare&&(editWithoutBaseline||(prior!=null&&!prior.equals(captured.text)))))selectionPending=false;
                    }
                    if(result==null||saved==null||saved.revision!=(savedEnabled?host.revision():0)){if(id==generation){visible=null;host.show(null);}return;}
                    if(!current(id,session,owner,language)||(selectionRequest&&cursorEnabled!=host.cursorEnabled()))return;
                    if (closed || id != generation || !caretMatches(captured)) return;
                    Display base=new Display(id,saved.revision,session,owner,captured,language,results,numericPanel,selectionRequest&&cursorEnabled);
                    visible=base;
                    host.show(base);
                    if(localEnabled)requestEnhancement(base,savedEnabled);
                });
            });};
        // Coalesce 40 ms typing bursts while leaving time for the worker and
        // editor readback. Keep passive refreshes and saved-only queries quiet.
        boolean interactive=localEnabled&&(acknowledgedEdit||committed!=null||
                (selectionRequest&&cursorEnabled));
        handler.postDelayed(debounce,interactive?48:120);
    }

    // Retry only the conflicting unanchored result. A request already
    // bound to a notice rejects stale reads on its worker, without polling.
    private boolean caretMatches(SplitSelection.Snapshot captured) {
        if (requestedCaret < 0 || requestedCaret == captured.start) return true;
        selectionPending = true;
        request(requestedCaret, null);
        return false;
    }

    private void cancelEnhancement() {
        Enhancement old=pendingEnhancement;
        pendingEnhancement=null;
        if(old==null)return;
        handler.removeCallbacks(old.expire);
        old.cancellation.cancel();
        if(old.future!=null)old.future.cancel(true);
    }

    private boolean enhancementCurrent(Enhancement job) {
        Display base=job.base;
        return visible == base && engagedGeneration != base.generation &&
                current(base.generation,base.session,base.owner,base.language)&&
                host.localEnabled()&&host.enhancementEnabled()&&host.savedEnabled()==job.savedEnabled&&
                (!job.savedEnabled||host.revision()==base.revision)&&!host.numericPanel()&&
                (!base.fromMovement||host.cursorEnabled())&&visible==base&&
                current(base.generation,base.session,base.owner,base.language) && engagedGeneration != base.generation;
    }

    private void requestEnhancement(Display base,boolean savedEnabled) {
        if(base.numericPanel||base.language!=PersonalPhraseSuggestions.Language.CHINESE||
                !host.enhancementEnabled()||visible!=base||
                !current(base.generation,base.session,base.owner,base.language))return;
        List<Choice> local=new ArrayList<>();
        for(Choice value:base.choices) {
            if(!value.builtin)continue;
            if(!value.label.equals("语料补全")&&!value.label.equals("词典补全")&&
                    !value.label.equals("语料下一词"))return;
            local.add(value);
        }
        if(local.isEmpty())return;
        Enhancement job=new Enhancement(base,savedEnabled);
        if(!enhancementCurrent(job))return;
        cancelEnhancement();
        pendingEnhancement=job;
        job.expire=()->{if(pendingEnhancement==job)cancelEnhancement();};
        handler.postDelayed(job.expire,ENHANCEMENT_BUDGET_MS);
        job.future=enhancementWorker.submit(()->{
            try {
                if (enhancementStopped(job)) return;
                SplitSelection.Snapshot snapshot=base.snapshot;
                List<Choice> enhanced=host.enhanceLocalSuggestions(
                        snapshot.text.substring(0,snapshot.start),snapshot.text.substring(snapshot.end),
                        Collections.unmodifiableList(local),job.cancellation);
                if (enhanced == null || enhanced.isEmpty() || enhancementStopped(job)) return;
                SplitSelection.Snapshot fresh=host.read(base.owner);
                if (enhancementStopped(job) || !WangshuIme.sameVoiceSnapshot(snapshot,fresh)) return;
                List<Choice> values=new ArrayList<>();
                for(Choice value:base.choices)if(!value.builtin)values.add(value);
                Set<String> seen=new HashSet<>();
                Map<String,String> returnedLocal=new HashMap<>();
                for(Choice value:values)seen.add(value.suffix);
                int accepted=0;
                for(Choice value:enhanced) {
                    if(accepted>=8)break;
                    if(value==null||!value.builtin||value.suffix==null||value.suffix.isEmpty()||
                            value.suffix.length()>128||!seen.add(value.suffix))continue;
                    values.add(value);
                    returnedLocal.put(value.suffix,value.label);
                    accepted++;
                }
                if(accepted==0||!values.get(0).suffix.equals(base.suffix))return;
                for(Choice value:local){
                    if(!value.label.equals(returnedLocal.get(value.suffix)))return;
                }
                handler.post(()->publishEnhancement(job,values));
            }catch(RuntimeException unavailable){
                // The base display stays selectable when inference or readback fails.
            }
        });
    }

    private void publishEnhancement(Enhancement job,List<Choice> values) {
        if(pendingEnhancement!=job)return;
        cancelEnhancement();
        if(SystemClock.elapsedRealtime()>=job.deadline||!enhancementCurrent(job))return;
        Display base=job.base;
        if(base.choices.size()==values.size()){
            boolean same=true;
            for(int i=0;i<values.size();i++){
                Choice old=base.choices.get(i),value=values.get(i);
                if(!old.suffix.equals(value.suffix)||!old.label.equals(value.label)){same=false;break;}
            }
            if(same)return;
        }
        Display next=new Display(base.generation,base.revision,base.session,base.owner,base.snapshot,
                base.language,values,base.numericPanel,base.fromMovement,true);
        // Eligibility checks can cross the budget after the main callback starts.
        if (engagedGeneration == base.generation || SystemClock.elapsedRealtime() >= job.deadline) return;
        visible=next;
        host.show(next);
    }
    boolean hasUndo(){return undo!=null&&!closed;}
    Runnable undoAction(){
        if(!hasUndo())return null;
        Object ticket=undo.ticket;
        return ()->undo(ticket);
    }
    private boolean revision(Display selected,Choice choice){return choice.builtin?host.localEnabled():host.savedEnabled()&&host.revision()==selected.revision;}
    private boolean selectionCurrent(Display selected,Choice choice,long id){
        return current(id,selected.session,selected.owner,selected.language)&&revision(selected,choice)&&
                current(id,selected.session,selected.owner,selected.language)&&selected.numericPanel==host.numericPanel()&&
                (!selected.fromMovement||host.cursorEnabled())&&(!selected.enhanced||
                !"模型下一词".equals(choice.label)||host.enhancementEnabled()) && !closed && id == generation;
    }
    void accept(Display selected){accept(selected,selected==null?null:selected.choices.get(0));}
    void accept(Display selected,Choice choice){
        main();if(editing||selected==null||choice==null||selected!=visible||!selected.choices.contains(choice)||!selectionCurrent(selected,choice,selected.generation)){host.unavailable();return;}
        editing=true;try{
            SplitSelection.Snapshot now;try{now=host.read(selected.owner);}catch(RuntimeException refused){now=null;}
            if (!selectionCurrent(selected, choice, selected.generation)
                    || !WangshuIme.sameVoiceSnapshot(selected.snapshot, now)) {
                if (generation == selected.generation && visible == selected) cancel(false);
                host.unavailable();
                return;
            }
            insertingFrom = selected.snapshot.start;
            long next=generation+1;undo=null;cancel(false);
            // Hiding the old UI can synchronously change the editor/session.
            if(!selectionCurrent(selected,choice,next)){host.unavailable();return;}
            try{now=host.read(selected.owner);}catch(RuntimeException refused){now=null;}
            if(!selectionCurrent(selected,choice,next)||!WangshuIme.sameVoiceSnapshot(selected.snapshot,now)){host.unavailable();return;}
            boolean accepted;
            // A successful insert can issue a synchronous selection ACK and
            // textEdited() can refresh generation before the insert returns.
            if (insertingFrom != selected.snapshot.start) {
                host.unavailable();
                return;
            }
            checkingUndoCaret = insertingFrom + choice.suffix.length();
            try{accepted=host.insert(selected.owner,selected.session,selected.snapshot,
                    ()->selectionCurrent(selected,choice,next),choice.suffix);}
            catch(RuntimeException uncertain){accepted=false;}
            insertingFrom = -1;
            if(!accepted){host.unavailable();return;}
            // An acknowledged insert is not enough for Undo. Retain a token only
            // after exact text/caret readback in the same editor and input session.
            if(!sameEditor(selected.session,selected.owner,selected.language))return;
            SplitSelection.Snapshot after;try{after=host.read(selected.owner);}catch(RuntimeException refused){after=null;}
            if(sameEditor(selected.session,selected.owner,selected.language)&&
                    checkingUndoCaret >= 0 && inserted(selected.snapshot,after,choice.suffix)){
                Undo committed=new Undo(selected,after,choice.suffix.length());
                undo=committed;
                if(choice.builtin&&selectionCurrent(selected,choice,next)){
                    selectionPending=selectionUnsettled=false;
                    acknowledgedEdit=true;
                    request(-1,committed);
                    return;
                }
            }
            if(generation==next)host.show(null);
        } finally {
            insertingFrom = -1;
            checkingUndoCaret = -1;
            editing = false;
        }
    }
    private static boolean inserted(SplitSelection.Snapshot before,SplitSelection.Snapshot after,String suffix){
        if(before==null||after==null||before.start!=before.end||after.start!=before.start+suffix.length()||after.end!=after.start)return false;
        return after.text.equals(before.text.substring(0,before.start)+suffix+before.text.substring(before.end));
    }
    private void undo(Object ticket){
        main();
        if(editing)return;
        Undo saved=undo;
        if(saved==null||saved.ticket!=ticket){host.unavailable();return;}
        undo=null;
        checkingUndoCaret = saved.after.start;
        editing=true;try{
            long id=generation;
            if(!current(id,saved.session,saved.owner,saved.language)){host.unavailable();host.show(null);return;}
            SplitSelection.Snapshot now;try{now=host.read(saved.owner);}catch(RuntimeException refused){now=null;}
            if(!current(id,saved.session,saved.owner,saved.language)||!WangshuIme.sameVoiceSnapshot(saved.after,now)){host.unavailable();host.show(null);return;}
            cancel(false);
            long retractGeneration=id+1;
            if(!current(retractGeneration,saved.session,saved.owner,saved.language)){host.unavailable();return;}
            // Single targeted delete, never replace all matching text, poll, retry,
            // or roll back after an uncertain editor response.
            boolean accepted;
            try{accepted=host.retract(saved.owner,saved.session,saved.after,
                    ()->current(retractGeneration,saved.session,saved.owner,saved.language),saved.units);}
            catch(RuntimeException uncertain){accepted=false;}
            if(!sameEditor(saved.session,saved.owner,saved.language)){host.unavailable();host.show(null);return;}
            try{now=host.read(saved.owner);}catch(RuntimeException refused){now=null;}
            if(!accepted||!sameEditor(saved.session,saved.owner,saved.language)||!WangshuIme.sameVoiceSnapshot(saved.before,now))host.unavailable();
            host.show(null);
        } finally {
            checkingUndoCaret = -1;
            editing = false;
        }
    }
    public void close(){main();clear();closed=true;worker.shutdownNow();enhancementWorker.shutdownNow();}
}
