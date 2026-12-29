package org.wangshu.ime;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.*;
import android.os.*;
import android.view.inputmethod.InputConnection;
import org.wangshu.ime.PersonalPhraseAssociation.*;

// Advance the simulated clock during host validation without dispatching queued callbacks.
public class DeadlineCheck implements PersonalPhraseAssociation.Host {
    final InputConnection owner=new InputConnection(){};
    final CountDownLatch entered=new CountDownLatch(1), release=new CountDownLatch(1);
    int session=1, visibleEnhanced, baseCount;
    long start,checkCost,shownAt=-1;
    boolean visible=true;
    Display last;
    public boolean allowed(){return visible;}
    public int session(){return session;}
    public InputConnection connection(){
        if(checkCost>0){long cost=checkCost;checkCost=0;SystemClock.advance(cost);}
        return owner;
    }
    public PersonalPhraseSuggestions.Language language(){return PersonalPhraseSuggestions.Language.CHINESE;}
    public SplitSelection.Snapshot read(InputConnection c){return new SplitSelection.Snapshot("明天",2,2);}
    public PhraseData phrases(){throw new AssertionError("no private store");}
    public long revision(){return 0;}
    public boolean savedEnabled(){return false;}
    public boolean localEnabled(){return true;}
    public boolean enhancementEnabled(){return true;}
    public List<Choice> localSuggestions(String a,String b,PersonalPhraseSuggestions.Language l,boolean n){
        return List.of(new Choice("见","语料下一词",true));
    }
    public List<Choice> enhanceLocalSuggestions(String a,String b,List<Choice> c,EnhancementCancellation token){
        entered.countDown();
        try{if(!release.await(4,TimeUnit.SECONDS))throw new AssertionError("barrier");}
        catch(InterruptedException ex){return List.of();}
        return List.of(c.get(0),new Choice("出发","模型下一词",true));
    }
    public void show(Display d){
        last=d;
        if(d==null)return;
        if(!d.enhanced){start=SystemClock.elapsedRealtime();baseCount++;}
        else {visibleEnhanced++;shownAt=SystemClock.elapsedRealtime()-start;}
    }
    public boolean insert(InputConnection o,int s,SplitSelection.Snapshot snap,BooleanSupplier ok,String t){throw new AssertionError("no write");}
    public void unavailable(){throw new AssertionError("unexpected insert");}
    static void require(boolean ok,String what){if(!ok)throw new AssertionError(what);}
    boolean trial(int cost, int offset, String state) throws Exception{
        try(PersonalPhraseAssociation controller=new PersonalPhraseAssociation(this)){
            controller.textEdited();
            Handler.advance(48);
            long until=System.nanoTime()+TimeUnit.SECONDS.toNanos(5);
            while(entered.getCount()>0&&System.nanoTime()<until){Handler.pump();Thread.sleep(1);}
            require(entered.getCount()==0&&baseCount==1&&visibleEnhanced==0,"base precedes model");
            Display base=last;
            long posts=Handler.posts();
            release.countDown();
            while(Handler.posts()==posts&&System.nanoTime()<until)Thread.sleep(1);
            require(Handler.posts()>posts,"no worker publication");
            // Posts increments just before enqueue; wait for both timeout and publication.
            while(Handler.pending()<2&&System.nanoTime()<until)Thread.sleep(1);
            require(Handler.pending()>=2,"queue incomplete");
            if(state.equals("cancel"))controller.clear();
            if(state.equals("new"))session++;
            if(state.equals("hidden"))visible=false;
            checkCost=cost;
            Handler.advance(offset);
            boolean want=state.equals("live") && cost+offset<350;
            boolean ok=want?visibleEnhanced==1&&shownAt<350&&last.enhanced&&last.choices.size()==2:
                  visibleEnhanced==0&&(state.equals("cancel")?last==null:last==base);
            System.out.println((ok?"PASS ":"FAIL ")+state+" queued="+offset+" check="+cost+" enhancedAt="+shownAt);
            if(!state.equals("live")||cost+offset<350||offset>=350)require(ok,"regression");
            return ok;
        }
    }
    private static final class Press extends DeadlineCheck {
        String text = "明天";
        Runnable duringCheck;
        int refused, writes;

        @Override public InputConnection connection() {
            Runnable event = duringCheck;
            duringCheck = null;
            if (event != null) event.run();
            return super.connection();
        }

        @Override public SplitSelection.Snapshot read(InputConnection ignored) {
            return new SplitSelection.Snapshot(text, text.length(), text.length());
        }

        @Override public boolean insert(InputConnection target, int id, SplitSelection.Snapshot before,
                                        BooleanSupplier current, String value) {
            require(current.getAsBoolean() && target == owner && id == session
                    && before.text.equals(text) && value.equals("见"), "wrong write");
            writes++;
            text += value;
            return true;
        }

        @Override public void unavailable() {
            refused++;
        }

        void gesture(String event) throws Exception {
            try (PersonalPhraseAssociation controller = new PersonalPhraseAssociation(this)) {
                controller.textEdited();
                Handler.advance(48);
                long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
                while (entered.getCount() > 0 && System.nanoTime() < end) {
                    Handler.pump();
                    Thread.sleep(1);
                }
                require(entered.getCount() == 0 && baseCount == 1, "missing basic choice");
                Display base = last;
                long posts = Handler.posts();
                release.countDown();
                while ((Handler.posts() == posts || Handler.pending() < 2) && System.nanoTime() < end) {
                    Thread.sleep(1);
                }
                require(Handler.pending() >= 2, "missing pending enhancement");

                if (event.equals("other")) {
                    Display other = new Display(base.generation, base.revision, base.session, base.owner,
                            base.snapshot, base.language, base.choices, false, false);
                    controller.beginInteraction(other);
                } else if (event.equals("duringCheck")) {
                    duringCheck = () -> controller.beginInteraction(base);
                } else {
                    controller.beginInteraction(base);
                }
                Handler.advance(1);
                if (event.equals("other")) {
                    require(last != base && last.enhanced, "unrelated display blocked a new menu");
                    controller.accept(base);
                    require(refused == 1 && writes == 0, "stale click wrote");
                } else {
                    require(last == base && visibleEnhanced == 0, "menu replaced under the finger");
                    if (event.equals("moved")) text = "别处";
                    if (event.equals("newSession")) session++;
                    if (event.equals("drag")) {
                        controller.textEdited();
                        Handler.advance(48);
                        while (visibleEnhanced == 0 && System.nanoTime() < end) {
                            Handler.pump();
                            Thread.sleep(1);
                        }
                        require(visibleEnhanced == 1 && last != base, "new menu could not refresh");
                    }
                    controller.accept(base);
                    boolean valid = event.equals("tap") || event.equals("duringCheck");
                    require(writes == (valid ? 1 : 0) && refused == (valid ? 0 : 1), "gesture ownership");
                    if (valid) {
                        require(text.equals("明天见") && controller.hasUndo(), "wrong insert or missing undo");
                        controller.accept(base);
                        require(writes == 1 && refused == 1, "repeated click");
                    }
                }
                System.out.println("PASS association press " + event);
            } finally {
                release.countDown();
            }
        }
    }

    public static void main(String[] args)throws Exception{
        int failed=0;
        for(int[] p:new int[][]{{0,0},{349,0},{1,348},{1,349},{2,349},{10,345},{350,0},{0,350},{0,351}}){
            if(!new DeadlineCheck().trial(p[0],p[1],"live"))failed++;
        }
        for(String state:List.of("cancel","new","hidden"))new DeadlineCheck().trial(0,348,state);
        System.out.println("late="+failed);
        require(failed==0,"late count="+failed);
        for (String test : List.of("tap", "drag", "moved", "newSession", "other", "duringCheck")) {
            new Press().gesture(test);
        }
    }
}