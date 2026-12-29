package org.wangshu.ime;

import java.util.LinkedHashMap;

/** Bounded Android press ownership. Text releases need no stored character key code. */
final class EnterSequenceTracker {
    private static final int MAX_SEQUENCES=32;
    private final LinkedHashMap<Long,Long> active=new LinkedHashMap<>();
    boolean isEmpty(){return active.isEmpty();}
    private static long key(int device,int code){return ((long)device<<32)|(code&0xffffffffL);}
    boolean owns(int device,int code,long downTime){Long current=active.get(key(device,code));return current!=null&&current.longValue()==downTime;}
    void own(int device,int code,long downTime){
        long k=key(device,code);active.remove(k);
        if(active.size()>=MAX_SEQUENCES)active.remove(active.keySet().iterator().next());
        active.put(k,downTime);
    }
    void abandon(int device,int code){active.remove(key(device,code));}
    boolean release(int device,int code,long downTime){if(!owns(device,code,downTime))return false;abandon(device,code);return true;}

    // Keep one anonymous slot per pending release, including simultaneous
    // presses from the same device. Android key codes are nonnegative.
    private int slot;
    void reserve(int device,long downTime){
        // One more slot than the maximum number of outstanding presses.
        do { slot=slot<=-MAX_SEQUENCES-1?-1:slot-1; }
        while(active.containsKey(key(device,slot)));
        own(device,slot,downTime);
    }
    private int pendingSlot(int device,long downTime){
        for(java.util.Map.Entry<Long,Long> entry:active.entrySet()){
            long k=entry.getKey();
            if((int)k<0&&(int)(k>>32)==device&&entry.getValue()==downTime)return (int)k;
        }
        return 0;
    }
    boolean pending(int device,long downTime){return pendingSlot(device,downTime)!=0;}
    boolean release(int device,long downTime){
        int found=pendingSlot(device,downTime);
        if(found==0)return false;
        abandon(device,found);
        return true;
    }
}
