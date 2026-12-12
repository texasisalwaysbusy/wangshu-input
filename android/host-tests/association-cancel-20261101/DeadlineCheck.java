package org.wangshu.ime;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.*;
import android.os.*;
import android.view.inputmethod.InputConnection;
import org.wangshu.ime.PersonalPhraseAssociation.*;

// Advance the simulated clock during host validation without dispatching queued callbacks.
public final class DeadlineCheck implements PersonalPhraseAssociation.Host {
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
    public static void main(String[] args)throws Exception{
        int failed=0;
        for(int[] p:new int[][]{{0,0},{349,0},{1,348},{1,349},{2,349},{10,345},{350,0},{0,350},{0,351}}){
            if(!new DeadlineCheck().trial(p[0],p[1],"live"))failed++;
        }
        for(String state:List.of("cancel","new","hidden"))new DeadlineCheck().trial(0,348,state);
        System.out.println("late="+failed);
        require(failed==0,"late count="+failed);
    }
}