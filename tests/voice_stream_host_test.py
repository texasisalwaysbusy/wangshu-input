#!/usr/bin/env python3
"""Compile actual voice Task with deterministic Android/decoder doubles. No audio or model I/O."""
from pathlib import Path
import hashlib
import argparse
import json
import subprocess

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path)
selection = parser.add_mutually_exclusive_group()
selection.add_argument("--live-stop-only", action="store_true",
                       help="Only the capture/decoder isolation tests, with synthetic inputs.")
selection.add_argument("--format-only", action="store_true",
                       help="Only synthetic recording and feature configuration checks.")
parser.add_argument("--jni-directory", type=Path,
                    help="Existing host build of production voice_tone_jni.cpp")
args = parser.parse_args()
out = args.output.resolve()
jni_directory = args.jni_directory.resolve(strict=True) if args.jni_directory else None
if not out.is_relative_to(root / 'reports') or out.exists():
    raise SystemExit('Expected a new reports/ directory')
out.mkdir(parents=True)
sources = {
    'android/content/Context.java': 'package android.content; public class Context {public Context getApplicationContext(){return this;}}',
    'android/annotation/SuppressLint.java': 'package android.annotation; public @interface SuppressLint {String[] value();}',
    'org/wangshu/ime/BuildConfig.java': 'package org.wangshu.ime; class BuildConfig {static boolean DEV_XASR;}',
    'android/os/Looper.java': '''package android.os; public class Looper {
public static Looper current;private static final Looper main=new Looper();
public static Looper getMainLooper(){return main;}public static Looper myLooper(){return current;}}''',
    'android/os/Handler.java': '''package android.os; import java.util.concurrent.ConcurrentLinkedQueue;
public class Handler { public static final ConcurrentLinkedQueue<Runnable> queue=new ConcurrentLinkedQueue<>();
public Handler(Looper loop){} public boolean post(Runnable action){queue.add(action);return true;}
public static void drain(){Runnable action;while((action=queue.poll())!=null)action.run();}}''',
    'android/os/SystemClock.java': '''package android.os; public class SystemClock {
public static volatile long fixed=-1;
public static long elapsedRealtime(){return fixed>=0?fixed:System.nanoTime()/1000000;}
public static void sleep(long millis){try{Thread.sleep(millis);}catch(InterruptedException e){Thread.currentThread().interrupt();}}}''',
    'android/media/AudioFormat.java': 'package android.media; public class AudioFormat {public static final int CHANNEL_IN_MONO=1,ENCODING_PCM_16BIT=2;}',
    'android/media/MediaRecorder.java': 'package android.media; public class MediaRecorder {public static class AudioSource {public static final int VOICE_RECOGNITION=1;}}',
    'android/media/AudioRecord.java': '''package android.media; public class AudioRecord {
public static final int STATE_INITIALIZED=1,RECORDSTATE_STOPPED=1,RECORDSTATE_RECORDING=3;
// Only the dedicated recorder subprocess can arm this synthetic device.
public static String scenario;
public static int opens, starts, reads, stops, releases;
public static final java.util.concurrent.CountDownLatch inRead=new java.util.concurrent.CountDownLatch(1);
public static final java.util.concurrent.CountDownLatch stopped=new java.util.concurrent.CountDownLatch(1);
public AudioRecord(int a,int b,int c,int d,int e){
 if(scenario==null)throw new AssertionError("No microphone permitted");
 opens++;
}
public static int getMinBufferSize(int a,int b,int c){return 16000;}
public static int validations, startChecks, stopChecks;
public static boolean pauseQuery;
public static final java.util.concurrent.CountDownLatch querying=new java.util.concurrent.CountDownLatch(1);
public static final java.util.concurrent.CountDownLatch resume=new java.util.concurrent.CountDownLatch(1);
private static void queryFault(){
 if(pauseQuery){
  querying.countDown();
  try{
   if(!resume.await(4,java.util.concurrent.TimeUnit.SECONDS))throw new AssertionError("Query not resumed");
  }catch(InterruptedException e){throw new AssertionError(e);}
 }
 throw new IllegalStateException("synthetic status query");
}
public int getState(){
 validations++;
 if(scenario.startsWith("init-query"))queryFault();
 return scenario.startsWith("init-")?0:STATE_INITIALIZED;
}
public int getSampleRate(){
 if(scenario.equals("audio-query"))queryFault();
 if(scenario.equals("audio-8k"))return 8000;
 return scenario.startsWith("audio-48k")?48000:16000;
}
public int getChannelCount(){return scenario.equals("audio-stereo")?2:1;}
public int getAudioFormat(){return scenario.equals("audio-float")?4:AudioFormat.ENCODING_PCM_16BIT;}
public int getRecordingState(){
 if(stops==0){
  startChecks++;
  if(scenario.equals("start-wrong"))return RECORDSTATE_STOPPED;
  if(scenario.startsWith("start-"))queryFault();
  return RECORDSTATE_RECORDING;
 }
 stopChecks++;
 if(scenario.equals("stop-wrong"))return RECORDSTATE_RECORDING;
 if(scenario.startsWith("stop-query"))queryFault();
 if(scenario.equals("start-stop-query"))throw new UnsatisfiedLinkError("synthetic stop status");
 return RECORDSTATE_STOPPED;
}
public void startRecording(){starts++;}
public int read(short[] a,int b,int c){
 if(++reads==1)return c;
 inRead.countDown();
 try{
  if(!stopped.await(5,java.util.concurrent.TimeUnit.SECONDS))throw new AssertionError("Missing driver stop");
 }catch(InterruptedException e){throw new AssertionError(e);}
 return -3;
}
public void stop(){
 stops++;
 stopped.countDown();
 if(scenario.equals("stop-oom"))throw new OutOfMemoryError("synthetic stop");
}
public void release(){
 releases++;
 if(scenario.endsWith("-release"))throw new IllegalStateException("synthetic release");
 if(scenario.equals("close-oom"))throw new OutOfMemoryError("synthetic close");
}
}''',
    'com/k2fsa/sherpa/onnx/OnlineModelConfig.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineModelConfig {String type;public void setTokens(String s){}public void setModelType(String s){type=s;}
public void setNumThreads(int n){}public void setProvider(String s){}public OnlineModelConfig getTransducer(){return this;}
public void setEncoder(String s){}public void setDecoder(String s){}public void setJoiner(String s){}}''',
    'com/k2fsa/sherpa/onnx/FeatureConfig.java': '''package com.k2fsa.sherpa.onnx;
public class FeatureConfig {
    public static String scenario="";
    public int getSampleRate(){return scenario.startsWith("feature-rate")?8000:16000;}
    public int getFeatureDim(){return scenario.equals("feature-bins")?40:80;}
    public float getDither(){return scenario.equals("feature-dither")?0.25f:0;}
}''',
    'com/k2fsa/sherpa/onnx/OnlineRecognizerConfig.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineRecognizerConfig {
    String decoding;
    int paths;
    boolean endpoint=true;
    final FeatureConfig features=new FeatureConfig(); public FeatureConfig getFeatConfig(){return features;}
    final OnlineModelConfig model=new OnlineModelConfig();public OnlineModelConfig getModelConfig(){return model;}
    public void setEnableEndpoint(boolean enabled){endpoint=enabled;}
    public void setDecodingMethod(String method){decoding=method;}
    public void setMaxActivePaths(int limit){paths=limit;}
}''',
    'com/k2fsa/sherpa/onnx/OnlineStream.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineStream {
public static Runnable beforeInputFinished;
public static int lastFinishedFrames;
int pending,frames;
public static java.util.function.Consumer<float[]> observe;
public void acceptWaveform(float[] samples,int rate){
 if(observe!=null)observe.accept(samples);
 pending++;frames+=samples.length;
}
public void inputFinished(){lastFinishedFrames=frames;if(beforeInputFinished!=null)beforeInputFinished.run();}public void release(){}}''',
    'com/k2fsa/sherpa/onnx/OnlineRecognizer.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineRecognizer {
public static Runnable beforeCreateStream,beforeLoad;
public static String kind;
public static int streams;
public OnlineRecognizer(Object assets,OnlineRecognizerConfig config){
    if(beforeLoad!=null)beforeLoad.run();
    kind=config.model.type;
    if(!"modified_beam_search".equals(config.decoding)||config.paths!=4||config.endpoint)
        throw new AssertionError("Offline decoder candidate configuration");
}
public OnlineStream createStream(String s){streams++;if(beforeCreateStream!=null)beforeCreateStream.run();return new OnlineStream();}
public boolean isReady(OnlineStream stream){return stream.pending>0;}
 public static volatile Runnable duringDecode;
 public void decode(OnlineStream stream){
   Runnable action=duringDecode;
   if(action!=null)action.run();
   stream.pending--;
 }
 public static int blankUntil;
public Result getResult(OnlineStream stream){return new Result(stream.frames>=blankUntil);}
public void release(){}public static class Result {
 private final boolean visible;
 Result(boolean visible){this.visible=visible;}
 public String getText(){return visible?"synthetic hypothesis":"";}}}''',
    'org/wangshu/ime/VoiceModels.java': '''package org.wangshu.ime; import android.content.Context; import java.io.File;
class VoiceModels {static final Object MODEL_FILES_LOCK=new Object();static boolean available(Context c){return true;}
static boolean invalid;
static void verifyForLoad(Context c)throws java.io.IOException{
 if(invalid)throw new java.io.IOException("synthetic missing model");
 if(!Thread.holdsLock(MODEL_FILES_LOCK))throw new AssertionError("Model verification requires the import lock");
}
static File folder(Context c){return new File("unused-model-double");}}''',
    'org/wangshu/ime/VoiceStartChecks.java': r'''package org.wangshu.ime;

import android.content.Context;
import android.media.AudioRecord;
import android.os.Handler;
import android.os.SystemClock;
import com.k2fsa.sherpa.onnx.OnlineRecognizer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import static org.wangshu.ime.VoiceHoldController.*;
import static org.wangshu.ime.VoiceStreamChecks.require;

/** Real Task and hold controller with a synthetic recorder and a commit observer, never an editor. */
public final class VoiceStartChecks implements Host, OfflineVoice.Listener {
    private final String mode;
    private final Context context = new Context();
    private final CountDownLatch entered = new CountDownLatch(1);
    private final CountDownLatch resume = new CountDownLatch(1);
    private final VoiceStreamChecks.Source source = new VoiceStreamChecks.Source() {
        @Override public void start() {
            if (mode.startsWith("starting-")) stall();
            super.start();
        }
    };
    private Runnable alarm;
    private final VoiceHoldController hold = new VoiceHoldController(this,
            (delay, action) -> { alarm = action; return () -> {}; }, 200, 5);
    private Token token;
    private OfflineVoice.Task task;
    private int results, failed, proposed, opened, warnings, deliveredStates;
    private String message = "", value;

    private VoiceStartChecks(String name) {
        mode = name;
    }

    private void stall() {
        entered.countDown();
        try {
            require(resume.await(6, TimeUnit.SECONDS), "release synthetic preparation");
        } catch (InterruptedException ex) {
            throw new AssertionError(ex);
        }
    }

    @Override public boolean beginVoice(Token t) {
        task = new OfflineVoice.Task(context, this, () -> { opened++; return source; });
        task.start();
        return true;
    }
    @Override public void finishVoice(Token t) { task.finish(); }
    @Override public void cancelVoice(Token t, CancelReason reason) { task.cancel(); }
    @Override public void tapSpace(long session) { throw new AssertionError("unexpected space"); }
    @Override public void commitPreview(Token t, String text, Completion completion) {
        // Observe exactly what the service would propose before checking the input connection.
        proposed++;
        value = text + (completion.appendNewline() ? "\n" : "");
        task.cancel();
    }
    @Override public void discardPreview(Token t, CancelReason reason) {}
    @Override public void update(State state) {}
    @Override public void failed(Token t, String detail) { failed++; message = detail; }
    @Override public void state(String text) {
        deliveredStates++;
        if (mode.equals("live-focus")) hold.engineState(token, text);
    }
    @Override public void partial(String text) {}
    @Override public void captureWarning() { warnings++; }
    @Override public void result(String text) {
        results++;
        if (!mode.equals("cold-toolbar")) hold.result(token, text);
    }
    @Override public void failure(String text) {
        if (mode.equals("cold-toolbar")) failed(null, text);
        else hold.failure(token, text);
    }

    private void down() {
        if (mode.equals("cold-toolbar")) {
            beginVoice(null);
            return;
        }
        hold.bindInputSession(1);
        if (mode.equals("cold-keep")) hold.rightAction(RightAction.KEEP_TEXT, "keep", null);
        token = hold.down(0, 50, 10, 0);
        alarm.run();
        require(hold.targets(token, new Region(0, 0, 20, 20), new Region(80, 0, 100, 20)), "targets");
    }

    private void exercise() throws Exception {
        if (mode.equals("live-focus")) {
            OnlineRecognizer.duringDecode = this::stall;
            try {
                down();
                require(entered.await(4, TimeUnit.SECONDS), "live decoder entered");
                Handler.drain();
                require(hold.state().status.contains("聆听"), "listening before focus change");
                int shown = deliveredStates;
                hold.up(token, 0, 90, 10, 400);
                long until = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
                while ((!source.closed || Handler.queue.isEmpty()) && System.nanoTime() < until) Thread.sleep(2);
                require(source.closed && source.stopped && !Handler.queue.isEmpty(), "finalizing status queued");
                hold.clearInputSession();
                hold.bindInputSession(2);
                Handler.drain();
                require(deliveredStates == shown, "no stale status on the next field");
            } finally {
                resume.countDown();
            }
            require(task.awaitStopped(4500), "retired voice worker ended");
            Handler.drain();
            require(!hold.busy() && warnings == 0 && results == 0 && proposed == 0 && failed == 0,
                    "new session receives no retired draft or action");
            require(source.closes == 1 && source.stops == 1, "focus release once");
            System.out.println("PASS live-focus retired status and proposal");
            return;
        }
        boolean queued = mode.equals("queued-right") || mode.equals("expired");
        boolean live = mode.equals("silence") || mode.equals("spoken");
        OfflineVoice.Task first = null;
        if (live) {
            if (mode.equals("silence")) OnlineRecognizer.blankUntil = Integer.MAX_VALUE;
            OnlineRecognizer.duringDecode = entered::countDown;
        } else if (mode.startsWith("stream-")) {
            OnlineRecognizer.beforeCreateStream = this::stall;
            source.failClose = mode.equals("stream-close");
        } else if (mode.startsWith("starting-")) {
            source.failStart = mode.equals("starting-error");
        } else {
            OnlineRecognizer.beforeLoad = () -> {
                stall();
                if (mode.equals("cold-oom")) throw new OutOfMemoryError("synthetic load failure");
            };
        }
        if (queued) {
            SystemClock.fixed = 100;
            first = new OfflineVoice.Task(context, this, () -> { throw new AssertionError("old capture"); });
            first.start();
            require(entered.await(4, TimeUnit.SECONDS), "old owner");
        }
        try {
            down();
            require(entered.await(4, TimeUnit.SECONDS), "requested stage");
            if (mode.equals("cold-toolbar")) task.finish();
            else hold.up(token, 0, mode.equals("cold-center") ? 50 : mode.equals("cold-left") ? 10 : 90, 10, 400);
            if (mode.equals("cold-focus")) hold.clearInputSession();
            if (mode.equals("expired")) SystemClock.fixed = 5000;
            if (first != null) first.cancel();
        } finally {
            resume.countDown();
        }
        if (first != null) require(first.awaitStopped(4500), "old stop");
        require(task.awaitStopped(4500), "task stop");
        if (mode.equals("cold-late")) hold.clearInputSession();
        Handler.drain();
        System.out.println(mode + " opens=" + opened + " starts=" + source.starts + " reads=" + source.reads
                + " results=" + results + " errors=" + failed + " proposals=" + proposed
                + " newline=" + "\n".equals(value) + " early=" + message.contains("进入聆听")
                + " warnings=" + warnings);
        require(!hold.busy() && warnings == 0 && AudioRecord.opens == 0, "closed synthetic session");
        require(source.closes == opened, "release before final callback");
        if (live) {
            String expected = mode.equals("silence") ? "\n" : "synthetic hypothesis\n";
            require(proposed == 1 && failed == 0 && results == 1 && expected.equals(value), "started behavior");
            require(source.starts == 1 && source.stops == 1 && source.reads >= 1, "started cleanup");
            return;
        }
        require(source.reads == 0 && source.stops == source.starts, "no new read after early release");
        if (!mode.startsWith("starting-")) require(source.starts == 0, "no start");
        require(proposed == 0 && results == 0, "unfinished preparation must not deliver text or newline");
        if (mode.equals("cold-left") || mode.equals("cold-focus") || mode.equals("cold-late")) {
            require(failed == 0, "discard and focus change never prompt");
            return;
        }
        require(failed == 1, "one failure notification");
        if (mode.equals("stream-close")) require(message.contains("释放未确认"), "release error wins");
        else if (mode.equals("expired")) require(message.contains("上次录音"), "owner timeout wins");
        else if (mode.equals("cold-oom") || mode.equals("starting-error")) {
            require(!message.isEmpty() && !message.contains("进入聆听"), "resource error wins");
        } else require(message.contains("进入聆听") && message.contains("本地聆听"), "prepare guidance");
    }

    public static void main(String[] args) throws Exception {
        BuildConfig.DEV_XASR = args[0].equals("X");
        new VoiceStartChecks(args[1]).exercise();
    }
}
''',
    'org/wangshu/ime/VoiceStreamChecks.java': '''package org.wangshu.ime;
import android.content.Context;import android.os.Handler;import android.os.SystemClock;
import android.media.AudioRecord;
import com.k2fsa.sherpa.onnx.OnlineRecognizer;
import com.k2fsa.sherpa.onnx.OnlineStream;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
public class VoiceStreamChecks {
 static void require(boolean value,String message){if(!value)throw new AssertionError(message);}
 static class Source implements OfflineVoice.Capture {
  volatile boolean closed,stopped;int starts,reads,stops,closes;boolean fail,failStart,failStop,failClose;
  final CountDownLatch started=new CountDownLatch(1), reading=new CountDownLatch(1);
  CountDownLatch closeEntered, allowClose;
  public void start(){starts++;started.countDown();if(failStart)throw new IllegalStateException("synthetic start failure");}
  public int read(short[] samples){reads++;reading.countDown();if(fail)return -3;if(reads==1)return samples.length;SystemClock.sleep(2);return 0;}
  public void stop(){stops++;if(failStop){failStop=false;throw new IllegalStateException("synthetic stop failure");}stopped=true;}
  public void close(){
   closes++;
   if(closeEntered!=null){
    closeEntered.countDown();
    try{require(allowClose.await(5,TimeUnit.SECONDS),"Timed out waiting for synthetic release");}
    catch(InterruptedException e){throw new AssertionError(e);}
   }
   closed=true;
   if(failClose)throw new IllegalStateException("synthetic close failure");
  }
 }
 static class Events implements OfflineVoice.Listener {
  Source source;int partials,results,failures,warnings;
  public void captureWarning(){warnings++;}
  String transcript,failureText;
  final java.util.List<String> states=new java.util.ArrayList<>();
  public void state(String s){states.add(s);}
  public void partial(String text){partials++;require(!source.closed,"Preview before cleanup");}
  public void result(String text){transcript=text;results++;require(source.closed&&(source.stopped||source.starts==0),"Final result follows recorder cleanup");
   if(source.starts==0)require(text.isEmpty(),"Early finish returns no text");}
  public void failure(String text){failureText=text;failures++;require(source.closed,"Failure follows recorder cleanup");}
 }
 static void preview(Events events)throws Exception {
  long deadline=SystemClock.elapsedRealtime()+3000;
  while(events.partials==0&&SystemClock.elapsedRealtime()<deadline){Handler.drain();Thread.sleep(5);}
  require(events.partials==1,"Actual Task publishes a partial while capture is active");
  require(events.states.stream().anyMatch(s->s.contains("聆听")),"Active capture still announces listening");
 }
 static void captureDeadlineWhileReadIsBlocked(Context context)throws Exception {
  final CountDownLatch insideRead=new CountDownLatch(1), releaseRead=new CountDownLatch(1);
  Source source=new Source(){
   @Override public int read(short[] samples){
    if(reads++==0)return samples.length;
    insideRead.countDown();
    try{require(releaseRead.await(5,TimeUnit.SECONDS),"Synthetic read was never released");}
    catch(InterruptedException e){throw new AssertionError(e);}
    return -3;
   }
   @Override public void stop(){
    super.stop();
    releaseRead.countDown();
   }
  };
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source,1_000);
  boolean autoStopped;
  task.start();
  try{
   require(insideRead.await(2,TimeUnit.SECONDS),"Capture reached a stalled second read");
   autoStopped=task.awaitStopped(2500);
  }finally{
   if(!source.closed)task.cancel();
   releaseRead.countDown();
   require(task.awaitStopped(3000),"Stalled read cleanup finished");
   Handler.drain();
  }
  require(autoStopped,"Capture deadline must stop recording while the worker is still inside read");
  require(source.starts==1&&source.stops==1&&source.closes==1,
          "The deadline stops and releases capture exactly once");
  require(events.results==1&&events.failures==0&&events.partials==0,
          "Deadline clears queued preview and delivers one final callback after cleanup");
 }
 enum DriverStall { START, STOP, CLOSE }
 static void watchCase(Context context,DriverStall phase,boolean cancel,boolean natural)throws Exception {
  CountDownLatch blocked=new CountDownLatch(1),resume=new CountDownLatch(1);
  CountDownLatch inRead=new CountDownLatch(1),stopDone=new CountDownLatch(1);
  Source source=new Source(){
   void gate(CountDownLatch latch){
    try{require(latch.await(12,TimeUnit.SECONDS),"watch case driver deadline");}
    catch(InterruptedException e){throw new AssertionError(e);}
   }
   void stall(DriverStall here){if(phase==here){blocked.countDown();gate(resume);}}
   public void start(){super.start();stall(DriverStall.START);}
   public int read(short[] samples){
    inRead.countDown();gate(stopDone);return -3;
   }
   public void stop(){stall(DriverStall.STOP);super.stop();stopDone.countDown();}
   public void close(){stall(DriverStall.CLOSE);super.close();}
  };
  Events owner=new Events();owner.source=source;
  OfflineVoice.Task old=new OfflineVoice.Task(context,owner,()->source,natural?180:30000);
  Source later=new Source();
  Events refused=new Events(){
   public void failure(String message){
    require(message.contains("录音")&&message.contains("未确认"),"Explicit pending-resource failure");
    failures++;
   }
  };
  refused.source=later;
  java.util.ArrayList<OfflineVoice.Task> attempts=new java.util.ArrayList<>();
  boolean warning=false,expired=false;
  long workers=0;
  old.start();
  try {
   if(phase!=DriverStall.START){
    require(inRead.await(2,TimeUnit.SECONDS),"Capture did not start");
    if(!natural){if(cancel)old.cancel();else old.finish();}
   }
   require(blocked.await(2,TimeUnit.SECONDS),"Driver did not stall");
   if(phase==DriverStall.START&&cancel)old.cancel();
   if(phase==DriverStall.STOP&&cancel){
    for(int i=0;i<8;i++){
     OfflineVoice.Task request=new OfflineVoice.Task(context,refused,()->later);
     attempts.add(request);request.start();
    }
   }
   workers=Thread.getAllStackTraces().keySet().stream()
       .filter(t->t.getName().equals("ime-offline-voice")&&t.isAlive()).count();
   long limit=System.nanoTime()+TimeUnit.MILLISECONDS.toNanos(3600);
   do {
    Handler.drain();
    warning=owner.warnings==1;
    expired=refused.failures==attempts.size();
    if(warning&&expired)break;
    Thread.sleep(5);
   }while(System.nanoTime()<limit);
   System.out.println("WATCH phase="+phase+" cancel="+cancel+" natural="+natural+
       " warnings="+owner.warnings+" rejected="+refused.failures+" workers="+workers);
   require(owner.partials==0&&owner.results==0&&owner.failures==0,"No active delivery before cleanup");
   require(later.starts==0,"No overlap before cleanup");
  }finally{
   if(!warning)old.cancel(); // Always disarm an unfixed startup before releasing its latch.
   for(OfflineVoice.Task request:attempts)request.cancel();
   resume.countDown();
   require(old.awaitStopped(3000),"Owner did not release");
   for(OfflineVoice.Task request:attempts)require(request.awaitStopped(3000),"Queued request stuck");
   Handler.drain();
  }
  require(workers<=2,"Unbounded capture waiters");
  require(expired&&warning,"Stall did not warn or reject pending work in time");
  require(source.stops==1&&source.closes==1&&later.starts==0,"No driver retries or delayed launches");
  require(owner.results==0&&owner.failures==0&&owner.warnings==1,"No stale result after a watchdog warning");
  OfflineVoice.Task recovery=new OfflineVoice.Task(context,refused,()->later);
  recovery.start();
  try{require(later.started.await(2,TimeUnit.SECONDS),"Recovery after confirmed release");}
  finally{recovery.cancel();require(recovery.awaitStopped(3000),"Recovery did not close");}
  Handler.drain();
  require(later.starts==1&&later.closes==1&&refused.warnings==0,"Fresh capture recovered cleanly");
 }
 static void queuedEnd(Context context,boolean cancel)throws Exception {
  Source old=new Source(),next=new Source();
  old.closeEntered=new CountDownLatch(1);old.allowClose=new CountDownLatch(1);
  Events owner=new Events();owner.source=old;
  Events waiting=new Events(){
   public void failure(String text){failures++;failureText=text;}
  };
  waiting.source=next;
  OfflineVoice.Task active=new OfflineVoice.Task(context,owner,()->old);
  OfflineVoice.Task queued=new OfflineVoice.Task(context,waiting,()->next);
  active.start();preview(owner);active.cancel();
  try{
   require(old.closeEntered.await(3,TimeUnit.SECONDS),"Handoff owner waiting in close");
   queued.start();
   if(cancel)queued.cancel();else queued.finish();
  }finally{old.allowClose.countDown();}
  require(active.awaitStopped(3000)&&queued.awaitStopped(3000),"Queued requests retired");
  Handler.drain();
  require(next.starts==0&&next.reads==0&&next.closes==0,"No deferred audio after queued end");
  require(waiting.results==0&&waiting.failures==(cancel?0:1)&&waiting.warnings==0
          &&(cancel||waiting.failureText.contains("进入聆听")),"No queued empty action");
 }
 static void uninterruptedCapture(Context context)throws Exception {
  Source source=new Source();
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  task.start();
  try {
   preview(events);Thread.sleep(2400);Handler.drain();
   require(events.warnings==0&&events.results==0&&events.failures==0&&!source.stopped,
           "The resource timer must not limit ordinary speech");
  } finally {task.finish();require(task.awaitStopped(3000),"Normal recording should terminate");}
  Handler.drain();
  require(events.results==1&&events.warnings==0&&source.stops==1&&source.closes==1,
          "Delivery after ordinary recording");
 }
 static void expiredHandoff(Context context)throws Exception {
  Source old=new Source(),next=new Source();
  old.closeEntered=new CountDownLatch(1);old.allowClose=new CountDownLatch(1);
  Events owner=new Events();owner.source=old;
  Events refused=new Events(){
   public void failure(String text){require(text.contains("未确认"),"Pending request failed explicitly");failures++;}
  };
  refused.source=next;
  OfflineVoice.Task active=new OfflineVoice.Task(context,owner,()->old);
  OfflineVoice.Task waiting=new OfflineVoice.Task(context,refused,()->next);
  active.start();preview(owner);active.cancel();
  try{
   require(old.closeEntered.await(2,TimeUnit.SECONDS),"First owner releasing");
   waiting.start();
   require(waiting.awaitStopped(3000),"Waiting request expired without a new driver");
   Handler.drain();
   require(refused.failures==1&&refused.results==0,"One refusal while previous owner is held");
  }finally{
   old.allowClose.countDown();require(active.awaitStopped(3000),"Owner release succeeds");
  }
  Handler.drain();
  require(next.starts==0&&next.reads==0&&next.closes==0,"Expired request never opens a microphone");
 }
 enum LiveEnd { FINISH, CANCEL, DEADLINE, STOP_ERROR, REVERSED_STATUS, RETIRED_STATUS }
 static void endInsideLiveDecode(Context context,LiveEnd request)throws Exception {
  CountDownLatch decoding=new CountDownLatch(1),resume=new CountDownLatch(1),closedSignal=new CountDownLatch(1);
  Source source=new Source(){
   public void close(){super.close();closedSignal.countDown();}
   public int read(short[] samples){
    // Hold input at one block while the decoder is stalled. An instant,
    // endless source would exercise queue overflow instead of the deadline.
    if(reads>0)return 0;
    // Exercise the live decoder, not the final silence or stream cleanup.
    for(int i=0;i<samples.length;i++)samples[i]=(short)((i*2131+reads*4177)%15581-7700);
    reads++;
    return samples.length;
   }
  };
  source.failStop=request==LiveEnd.STOP_ERROR;
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source,request==LiveEnd.DEADLINE?500:30000);
  OnlineRecognizer.duringDecode=()->{
   decoding.countDown();
   try{require(resume.await(8,TimeUnit.SECONDS),"Test did not resume live decoder");}
   catch(InterruptedException e){throw new AssertionError(e);}
  };
  boolean released,stopConfirmed,processing,pending;
  boolean delayed=request==LiveEnd.REVERSED_STATUS||request==LiveEnd.RETIRED_STATUS;
  boolean normal=request==LiveEnd.FINISH||request==LiveEnd.DEADLINE||request==LiveEnd.REVERSED_STATUS;
  int warnings,callbacks;
  try{
   task.start();
   require(decoding.await(2,TimeUnit.SECONDS)&&!source.closed,"Expected active capture inside decoder");
   java.util.List<Runnable> late=new java.util.ArrayList<>();
   if(delayed){
    for(Runnable action;(action=Handler.queue.poll())!=null;)late.add(action);
    require(!late.isEmpty(),"Expected pending recording status");
   }else{
    Handler.drain();
    require(events.states.stream().anyMatch(s->s.contains("聆听")),"Listening state shown during recording");
   }
   if(request==LiveEnd.CANCEL)task.cancel();
   else if(request!=LiveEnd.DEADLINE)task.finish();
   released=closedSignal.await(3,TimeUnit.SECONDS);
   stopConfirmed=source.stopped;
   // An independent recorder cleanup must disarm the two-second watchdog.
   if(released&&request==LiveEnd.FINISH)Thread.sleep(2250);
   // The recorder may have signalled close just before the input thread
   // queues its status. The decoding thread is still held by the latch.
   if(normal||request==LiveEnd.RETIRED_STATUS){
    long until=System.nanoTime()+TimeUnit.MILLISECONDS.toNanos(600);
    while(Handler.queue.isEmpty()&&System.nanoTime()<until)Thread.sleep(2);
   }
   pending=!Handler.queue.isEmpty();
   if(request==LiveEnd.RETIRED_STATUS)task.cancel();
   Handler.drain();
   // Simulate previously queued status messages delivered out of order.
   for(Runnable old:late)old.run();
   processing=!events.states.isEmpty()&&"本地识别中…".equals(events.states.get(events.states.size()-1));
   warnings=events.warnings;
   callbacks=events.partials+events.results+events.failures;
  }finally{
   resume.countDown();
   require(task.awaitStopped(3000),"Live decoder did not finish");
   OnlineRecognizer.duringDecode=null;
   Handler.drain();
  }
  System.out.println("LIVE-END "+request+" released="+released+" stopped="+stopConfirmed+" warnings="+warnings+
      " callbacksBeforeResume="+callbacks+" final="+events.results+" failures="+events.failures+
      " queued="+pending+" processingBeforeResume="+processing);
  require(released&&warnings==0&&callbacks==0,"Recorder must close while decoder is blocked without early callbacks");
  require(stopConfirmed==(request!=LiveEnd.STOP_ERROR),"Stop and release are distinct observations");
  require(source.stops==1&&source.closes==1&&events.warnings==0&&events.partials==0,
      "Stop, release and suppress the preview exactly once");
  int ok=normal?1:0;
  require(events.results==ok&&events.failures==(request==LiveEnd.STOP_ERROR?1:0),
      "Only a confirmed stop can deliver the result after decoding");
  require(processing==normal,"Status after capture cleanup must match decoder activity");
  if(delayed)require(pending&&events.states.size()==ok,"Discard obsolete or cancelled recording statuses");
  require(events.states.stream().filter("本地识别中…"::equals).count()==ok,"Processing status at most once");
 }
 static void lastReadAfterStop(Context context)throws Exception {
  CountDownLatch readingSignal=new CountDownLatch(1),stoppedSignal=new CountDownLatch(1),resume=new CountDownLatch(1);
  Source source=new Source(){
   @Override public int read(short[] samples){
    if(reads++==0)return samples.length;
    // The final read still owns the capture, even after stop has returned.
    readingSignal.countDown();
    try{require(resume.await(4,TimeUnit.SECONDS),"Read did not resume");}
    catch(InterruptedException e){throw new AssertionError(e);}
    return samples.length;
   }
   @Override public void stop(){super.stop();stoppedSignal.countDown();}
  };
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  try{
   task.start();
   require(readingSignal.await(2,TimeUnit.SECONDS),"Expected second read");
   task.finish();
   require(stoppedSignal.await(2,TimeUnit.SECONDS),"Stop must unblock the recorder");
   require(!source.closed,"A successful stop must not release during an outstanding read");
  }finally{
   resume.countDown();
   require(task.awaitStopped(3000),"Last read did not finish");
   Handler.drain();
  }
  require(source.closes==1&&source.stops==1&&events.results==1&&events.failures==0&&
      events.warnings==0&&OnlineStream.lastFinishedFrames==11200,"Last read must be retained once before the half-second tail");
 }
 static void captureBacklog(Context context,String mode,int count)throws Exception {
  CountDownLatch stalled=new CountDownLatch(1),resume=new CountDownLatch(1),
      supplied=new CountDownLatch(1),stopSignal=new CountDownLatch(1),closedSignal=new CountDownLatch(1);
  boolean cancel=mode.equals("cancel");
  boolean overflow=mode.equals("overflow");
  boolean readError=mode.equals("read-error")||mode.equals("stop-read-error");
  Source source=new Source(){
   void gate(CountDownLatch latch){
    try{require(latch.await(5,TimeUnit.SECONDS),"Backlog test synchronization");}
    catch(InterruptedException e){throw new AssertionError(e);}
   }
   @Override public int read(short[] samples){
    require(!stopped&&!closed,"No read after stop");
    int block=++reads;
    if(block==2)gate(stalled);
    if(block<=count){
     int size=block==count?731:samples.length;
     for(int i=0;i<size;i++)samples[i]=(short)(block*271+i);
     return size;
    }
    supplied.countDown();
    if(!mode.equals("read-error"))gate(stopSignal);
    return readError?-6:-3;
   }
   @Override public void stop(){super.stop();stopSignal.countDown();}
   @Override public void close(){super.close();closedSignal.countDown();}
  };
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  int[] received={0,0};
  OnlineStream.lastFinishedFrames=0;
  OnlineStream.observe=samples->{
   if(samples.length==8000){
    for(float sample:samples)require(sample==0,"Expected a silence tail");
    received[1]++;
    return;
   }
   int n=++received[0];
   require(samples.length==(n==count?731:1600),"Read size changed");
   for(int i=0;i<samples.length;i++)
    require(samples[i]*32768f==n*271+i,"Queued PCM was lost, reordered, duplicated or overwritten");
  };
  OnlineRecognizer.duringDecode=()->{
   stalled.countDown();
   try{require(resume.await(8,TimeUnit.SECONDS),"Backlog decoder did not resume");}
   catch(InterruptedException e){throw new AssertionError(e);}
  };
  try{
   task.start();
   require(stalled.await(2,TimeUnit.SECONDS),"Live decoder did not stall");
   if(!overflow&&!mode.equals("read-error")){
    require(supplied.await(2,TimeUnit.SECONDS),"Recorder stopped reading while decoder stalled");
    if(cancel)task.cancel();else task.finish();
   }
   require(closedSignal.await(2,TimeUnit.SECONDS),"Capture must close independently of decoder");
   Handler.drain();
   require(events.results+events.failures+events.warnings+events.partials==0,
       "No result, error or preview before the stalled decoder finishes");
  }finally{
   if(!source.closed)task.cancel();
   resume.countDown();
   boolean joined=task.awaitStopped(3000);
   OnlineRecognizer.duringDecode=null;OnlineStream.observe=null;
   require(joined,"Backlog worker did not stop");Handler.drain();
  }
  require(source.stops==1&&source.closes==1&&events.warnings==0&&events.partials==0,"Backlog cleanup");
  if(cancel||overflow||readError){
   require(events.results==0&&events.failures==(cancel?0:1)&&received[1]==0&&OnlineStream.lastFinishedFrames==0,
       "Interrupted input cannot deliver a successful prefix");
   if(cancel)require(received[0]==1,"Discard queued input on cancellation");
   if(overflow)require(events.failureText.contains("积压")&&source.reads==66,"Reject at the bounded queue limit");
  }else{
   require(events.results==1&&events.failures==0&&received[0]==count&&received[1]==1
       &&OnlineStream.lastFinishedFrames==(count-1)*1600+731+8000,
       "Finish must include all supplied PCM and one silence tail");
  }
 }
 static void awaitUi(CountDownLatch latch){
  try{require(latch.await(6,TimeUnit.SECONDS),"Synthetic UI did not resume");}
  catch(InterruptedException e){throw new AssertionError(e);}
 }
 static void stalledPreview(Context context,boolean failRead)throws Exception {
  CountDownLatch listenerEntered=new CountDownLatch(1),resume=new CountDownLatch(1),closedSignal=new CountDownLatch(1);
  CountDownLatch readError=new CountDownLatch(1);
  Source source=new Source(){
   @Override public int read(short[] samples){
    if(reads++==0){
     for(int i=0;i<samples.length;i++)samples[i]=(short)((i*2131)%15581-7700);
     return samples.length;
    }
    if(failRead){awaitUi(listenerEntered);readError.countDown();return -6;}
    SystemClock.sleep(2);return 0;
   }
   @Override public void close(){super.close();closedSignal.countDown();}
  };
  Events events=new Events(){
   @Override public void partial(String text){
    super.partial(text);
    listenerEntered.countDown();
    awaitUi(resume);
   }
  };
  events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  java.util.concurrent.atomic.AtomicReference<Throwable> error=new java.util.concurrent.atomic.AtomicReference<>();
  Thread ui=new Thread(()->{
   try{
    while(listenerEntered.getCount()>0&&resume.getCount()>0){Handler.drain();Thread.sleep(2);}
   }catch(Throwable t){error.set(t);}
  });
  Thread cancel=new Thread(task::cancel);
  boolean released;
  try{
   task.start();ui.start();
   require(listenerEntered.await(3,TimeUnit.SECONDS),"Synthetic UI entered a partial callback");
   if(failRead)require(readError.await(2,TimeUnit.SECONDS),"Synthetic capture read failed");
   else cancel.start();
   released=closedSignal.await(800,TimeUnit.MILLISECONDS);
  }finally{
   resume.countDown();
   ui.join(3000);cancel.join(3000);
   require(task.awaitStopped(3000),"Stalled preview capture ended");
   Handler.drain();
  }
  System.out.println("STALL-PREVIEW readError="+failRead+" releasedBeforeResume="+released);
  require(!ui.isAlive()&&!cancel.isAlive()&&error.get()==null,"Synthetic UI completed");
  require(events.partials==1&&events.results==0&&events.warnings==0&&events.failures==(failRead?1:0),
      "No extra partial or final result");
  require(released&&source.stops==1&&source.closes==1,"Recorder cleanup must not wait on UI rendering");
 }
 static void offerDuringDelivery(boolean close)throws Exception {
  java.util.Queue<Runnable> ui=new java.util.concurrent.ConcurrentLinkedQueue<>();
  CountDownLatch started=new CountDownLatch(1),resume=new CountDownLatch(1),offered=new CountDownLatch(1);
  CountDownLatch closing=new CountDownLatch(1),closed=new CountDownLatch(1);
  java.util.List<String> words=new java.util.ArrayList<>();
  VoicePreviewDelivery delivery=new VoicePreviewDelivery(ui::add,text->{
   words.add(text);
   started.countDown();
   awaitUi(resume);
  });
  delivery.offer("first");
  Thread showing=new Thread(ui.remove());
  Thread producer=new Thread(()->{
   for(int i=1;i<=1000;++i)delivery.offer("next "+i);
   offered.countDown();
  });
  Thread closer=new Thread(()->{closing.countDown();delivery.close();closed.countDown();});
  boolean updated,early=false;
  try{
   showing.start();
   require(started.await(3,TimeUnit.SECONDS),"First callback entered");
   producer.start();
   updated=offered.await(800,TimeUnit.MILLISECONDS);
   if(close){
    closer.start();
    require(closing.await(2,TimeUnit.SECONDS),"Close requested");
    early=closed.await(100,TimeUnit.MILLISECONDS);
   }
  }finally{
   resume.countDown();
   showing.join(3000);producer.join(3000);closer.join(3000);
  }
  require(!showing.isAlive()&&!producer.isAlive()&&!closer.isAlive(),"All preview callers retired");
  require(ui.size()<=1,"At most one later delivery");
  while(!ui.isEmpty())ui.remove().run();
  delivery.close();delivery.offer("retired");
  System.out.println("STALL-OFFER close="+close+" producerFree="+updated+" closeReturnedEarly="+early);
  require(!early&&updated&&ui.isEmpty(),"Producer must remain free while close awaits in-flight delivery");
  require(words.equals(close?java.util.List.of("first"):java.util.List.of("first","next 1000")),
      "Latest preview only, never after close");
 }
 static void liveStopCases(Context context){
  int failures=0;
  for(LiveEnd request:LiveEnd.values()){
   failures+=checkCleanup("independent release during "+request,()->endInsideLiveDecode(context,request));
  }
  failures+=checkCleanup("successful stop with an outstanding read",()->lastReadAfterStop(context));
  failures+=checkCleanup("one pending short read",()->captureBacklog(context,"finish",2));
  failures+=checkCleanup("three pending reads with a short tail",()->captureBacklog(context,"finish",4));
  failures+=checkCleanup("cancel discards pending input",()->captureBacklog(context,"cancel",4));
  failures+=checkCleanup("read failure invalidates queued input",()->captureBacklog(context,"read-error",4));
  failures+=checkCleanup("dead recorder at stop rejects result",()->captureBacklog(context,"stop-read-error",4));
  failures+=checkCleanup("bounded queue refuses incomplete prefix",()->captureBacklog(context,"overflow",66));
  failures+=checkCleanup("release on read error during preview",()->stalledPreview(context,true));
  failures+=checkCleanup("cancel during preview",()->stalledPreview(context,false));
  failures+=checkCleanup("producer while preview blocked",()->offerDuringDelivery(false));
  failures+=checkCleanup("close barrier for running preview",()->offerDuringDelivery(true));
  require(failures==0,"Live decoder stop failures: "+failures);
 }
 static void slowPostReleaseDecode(Context context)throws Exception {
  Source source=new Source();
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  CountDownLatch reached=new CountDownLatch(1),resume=new CountDownLatch(1);
  OnlineStream.beforeInputFinished=()->{
   reached.countDown();
   try{require(resume.await(5,TimeUnit.SECONDS),"Decode timeout");}
   catch(InterruptedException e){throw new AssertionError(e);}
  };
  try {
   task.start();preview(events);task.finish();
   require(reached.await(2,TimeUnit.SECONDS),"Final decoding after microphone cleanup");
   Thread.sleep(2350);Handler.drain();
   require(source.closed&&events.warnings==0&&events.results==0,"No resource warning after release");
  } finally {
   resume.countDown();require(task.awaitStopped(3000),"Final decode resumed");
   OnlineStream.beforeInputFinished=null;
  }
  Handler.drain();
  require(events.results==1&&events.warnings==0&&events.failures==0,"Final result remains available");
 }

 static void watchCases(Context context)throws Exception {
  int bad=0;
  bad+=checkCleanup("stalled stop and blocked queue",()->watchCase(context,DriverStall.STOP,true,false));
  bad+=checkCleanup("startup never acknowledged",()->watchCase(context,DriverStall.START,false,false));
  bad+=checkCleanup("cancelled startup blocked",()->watchCase(context,DriverStall.START,true,false));
  bad+=checkCleanup("finish stalled in close",()->watchCase(context,DriverStall.CLOSE,false,false));
  bad+=checkCleanup("deadline stop blocked",()->watchCase(context,DriverStall.STOP,false,true));
  bad+=checkCleanup("queued cancellation",()->queuedEnd(context,true));
  bad+=checkCleanup("queued finish",()->queuedEnd(context,false));
  bad+=checkCleanup("expired request cannot record later",()->expiredHandoff(context));
  bad+=checkCleanup("normal capture longer than resource timer",()->uninterruptedCapture(context));
  bad+=checkCleanup("slow final decode after release",()->slowPostReleaseDecode(context));
  require(bad==0,"Watchdog failures: "+bad);
 }


 static void endWithStalledDriver(Context context,DriverStall stall,boolean cancel)throws Exception {
  CountDownLatch blocked=new CountDownLatch(1),resume=new CountDownLatch(1);
  CountDownLatch inRead=new CountDownLatch(1),readStopped=new CountDownLatch(1);
  Source source=new Source(){
   void waitFor(CountDownLatch gate){
    try{require(gate.await(5,TimeUnit.SECONDS),"Stalled driver test timed out");}
    catch(InterruptedException e){throw new AssertionError(e);}
   }
   void stallAt(DriverStall stage){
    if(stall==stage){blocked.countDown();waitFor(resume);}
   }
   @Override public void start(){super.start();stallAt(DriverStall.START);}
   @Override public int read(short[] samples){
    if(reads++==0)return samples.length;
    inRead.countDown();
    if(stall!=DriverStall.CLOSE)waitFor(readStopped);
    return -3;
   }
   @Override public void stop(){stallAt(DriverStall.STOP);super.stop();readStopped.countDown();}
   @Override public void close(){stallAt(DriverStall.CLOSE);super.close();}
  };
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  java.util.concurrent.FutureTask<Void> request=new java.util.concurrent.FutureTask<>(()->{
   if(cancel)task.cancel();else task.finish();
   task.finish();
   return null;
  });
  task.start();
  boolean returned;
  try{
   CountDownLatch ready=stall==DriverStall.STOP?inRead:blocked;
   require(ready.await(2,TimeUnit.SECONDS),"Driver did not reach "+stall);
   new Thread(request,"synthetic-ui").start();
   require(blocked.await(2,TimeUnit.SECONDS),"Stop must interrupt a blocked read");
   try{request.get(500,TimeUnit.MILLISECONDS);returned=true;}
   catch(java.util.concurrent.TimeoutException timeout){returned=false;}
   Handler.drain();
   require(events.partials==0&&events.results==0&&events.failures==0,
           "No pending preview or terminal callback while the recorder is still held");
  }finally{
   resume.countDown();
   require(task.awaitStopped(3000),"Worker did not exit after releasing "+stall);
   Handler.drain();
  }
  request.get(2,TimeUnit.SECONDS);
  require(source.starts==1&&source.stops==1&&source.closes==1&&source.closed,
          "Exactly one stop and close after "+stall);
  require(source.reads==(stall==DriverStall.START?0:2),"No extra read after end request");
  boolean early=stall==DriverStall.START;
  require(events.results==(cancel||early?0:1)&&events.partials==0&&events.failures==(!cancel&&early?1:0)
          &&(cancel||!early||events.failureText.contains("进入聆听")),"Release distinguishes a pending start");
  require(returned,"UI end request waited for stalled "+stall);
 }
 static void endDuringStreamCreation(Context context,boolean cancel)throws Exception {
  Source source=new Source();Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  OnlineRecognizer.beforeCreateStream=cancel?task::cancel:task::finish;
  try {
   task.start();require(task.awaitStopped(3000),"Early end stopped worker");Handler.drain();
   require(source.starts==0&&source.reads==0,"Ending during decoder setup cannot start capture");
   require(source.closed&&source.stops==0&&events.partials==0,"Unstarted capture only closes");
   require(events.results==0&&events.failures==(cancel?0:1)&&(cancel||events.failureText.contains("进入聆听")),
           "Early finish gives guidance, cancellation stays silent");
  } finally {OnlineRecognizer.beforeCreateStream=null;}
 }
 static void stopFailure(Context context,boolean cancel)throws Exception {
  Source source=new Source();source.failStop=true;
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  task.start();preview(events);
  RuntimeException leaked=null;
  try{if(cancel)task.cancel();else task.finish();}catch(RuntimeException error){leaked=error;}
  require(task.awaitStopped(3000),"Worker stopped after capture stop error");Handler.drain();
  require(leaked==null,"Capture stop error escaped onto the UI caller");
  require(source.closed&&source.closes==1&&source.stops==1,"One close attempt after the stop error");
  require(events.results==0&&events.failures==(cancel?0:1),"Stop error must suppress final transcript");
  task.cancel();Handler.drain();
  require(events.warnings==(cancel?1:0),"Cancelled stop fault needs one resource warning, active failure needs no duplicate");
 }
 static void cancelledCleanup(Context context,boolean failClose)throws Exception {
  Source source=new Source();source.failStop=!failClose;source.failClose=failClose;
  source.closeEntered=new CountDownLatch(1);source.allowClose=new CountDownLatch(1);
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  task.start();preview(events);
  task.finish();
  try{
   require(source.closeEntered.await(3,TimeUnit.SECONDS),"Driver entered release");
   task.cancel();task.cancel();Handler.drain();
   require(events.warnings==(failClose?0:1),"A known stop fault must be reported even during a blocked release");
  }finally{
   source.allowClose.countDown();
   require(task.awaitStopped(3000),"Release completed");
   Handler.drain();
  }
  task.cancel();Handler.drain();
  require(events.warnings==1&&events.results==0&&events.failures==0,
          "Cancelled cleanup needs a resource warning only, exactly once");
  require(source.stops==1&&source.closes==1,"Cancellation cannot retry the driver");
  System.out.println("PASS cancelled cleanup warning once: "+(failClose?"release":"stop"));
 }
 static void finishedSilencesQueuedRecordingStates(Context context,boolean failRead)throws Exception {
  Source source=new Source();source.fail=failRead;
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  task.start();
  try{
   require(source.reading.await(2,TimeUnit.SECONDS),"Capture entered its first read");
  }finally{
   if(!failRead)task.finish();
  }
  require(task.awaitStopped(3000),"Capture worker ended before UI delivery");
  Handler.drain();
  require(events.states.stream().noneMatch(s->s.contains("准备")||s.contains("聆听")),
      "Closed capture delivered expired recording states: "+events.states);
  require(events.results==(failRead?0:1)&&events.failures==(failRead?1:0),
      "Exactly one terminal callback survives the stale statuses");
 }
 static void finalizingStateStillAppears(Context context)throws Exception {
  Source source=new Source();
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  CountDownLatch finalizing=new CountDownLatch(1), allowResult=new CountDownLatch(1);
  OnlineStream.beforeInputFinished=()->{
   finalizing.countDown();
   try{require(allowResult.await(3,TimeUnit.SECONDS),"Timed out waiting for finalizer");}
   catch(InterruptedException e){throw new AssertionError(e);}
  };
  try{
   task.start();preview(events);
   task.finish();
   require(finalizing.await(2,TimeUnit.SECONDS),"Closed recording is finalizing");
   Handler.drain();
   require(events.states.get(events.states.size()-1).equals("本地识别中…")&&events.results==0,
       "The live finalization message is still shown after finish");
  }finally{
   allowResult.countDown();
   OnlineStream.beforeInputFinished=null;
  }
  require(task.awaitStopped(3000),"Finalization completed");
  Handler.drain();
  require(events.results==1&&events.failures==0,"Finalization emits one result");
 }
 static void releaseOrdersTheNextCapture(Context context)throws Exception {
  Source first=new Source(),second=new Source();
  first.closeEntered=new CountDownLatch(1);first.allowClose=new CountDownLatch(1);
  Events events=new Events();events.source=first;
  Events following=new Events();following.source=second;
  OfflineVoice.Task old=new OfflineVoice.Task(context,events,()->first);
  OfflineVoice.Task next=new OfflineVoice.Task(context,following,()->second);
  old.start();preview(events);old.cancel();
  boolean startedBeforeClose;
  try{
   require(first.closeEntered.await(2,TimeUnit.SECONDS),"First capture reached a deliberately blocked release");
   next.start();
   startedBeforeClose=second.started.await(300,TimeUnit.MILLISECONDS);
  }finally{first.allowClose.countDown();}
  require(old.awaitStopped(3000),"Retired recording completed release");
  require(second.started.await(2,TimeUnit.SECONDS),"Second recording starts after release");
  next.cancel();require(next.awaitStopped(3000),"Second recording cleaned up");Handler.drain();
  require(!startedBeforeClose,"Another recording started before the first capture released");
 }
 static void unconfirmedReleaseRefusesNextCapture(Context context)throws Exception {
  Source first=new Source();first.failClose=true;
  Events events=new Events();events.source=first;
  OfflineVoice.Task old=new OfflineVoice.Task(context,events,()->first);
  old.start();preview(events);old.finish();
  require(old.awaitStopped(3000),"Worker exited after release error");Handler.drain();
  require(events.failures==1&&events.results==0&&first.closes==1,"Close error suppresses the result");
  Source next=new Source();
  Events following=new Events(){
   @Override public void failure(String message){failures++;}
  };
  following.source=next;
  OfflineVoice.Task refused=new OfflineVoice.Task(context,following,()->next);
  refused.start();
  boolean exited=refused.awaitStopped(300);
  if(!exited)refused.cancel();
  require(refused.awaitStopped(3000),"Following request terminated");Handler.drain();
  require(exited&&next.starts==0&&next.closes==0&&following.failures==1&&following.results==0,
      "Following request must refuse capture after unconfirmed close");
 }
 static void releaseBeforeFinalDecode(Context context)throws Exception {
  Source source=new Source();Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  try{
   OnlineStream.beforeInputFinished=()->require(source.closed,"Capture closed before decoder finalization");
   task.start();preview(events);task.finish();
   require(task.awaitStopped(3000),"Worker finished");Handler.drain();
   require(events.results==1&&events.failures==0&&source.closes==1,"Closed capture still yields normal result");
  }finally{OnlineStream.beforeInputFinished=null;}
 }
 static void startsWithError(Context context)throws Exception {
  Source source=new Source();source.failStart=true;Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  task.start();require(task.awaitStopped(3000),"Failed start completes");Handler.drain();
  require(source.starts==1&&source.stops==1&&source.closes==1&&source.reads==0&&events.results==0&&events.failures==1,
      "Failed start still runs bounded cleanup");
 }
 static class ToneSource extends Source {
  final int toneFrom,toneTo,total;
  final CountDownLatch firstReadFed=new CountDownLatch(1);
  final CountDownLatch allowReads=new CountDownLatch(1);
  final CountDownLatch fed=new CountDownLatch(1);
  final java.util.Random noise=new java.util.Random(902);
  ToneSource(int toneFrom,int toneTo){this(toneFrom,toneTo,8);}
  ToneSource(int toneFrom,int toneTo,int total){this.toneFrom=toneFrom;this.toneTo=toneTo;this.total=total;}
  @Override public int read(short[] samples){
   int index=reads++;
   if(index==1){
    firstReadFed.countDown();
    try{require(allowReads.await(3,TimeUnit.SECONDS),"Timed out waiting for first preview check");}
    catch(InterruptedException e){throw new AssertionError(e);}
   }
   if(index>=total){fed.countDown();SystemClock.sleep(2);return 0;}
   int amplitude=toneFrom==0?700:7500;
   for(int i=0;i<samples.length;i++){
    int frame=index*samples.length+i;
    samples[i]=(short)(index>=toneFrom&&index<toneTo?
        Math.round(10000*Math.sin(2*Math.PI*3000*frame/16000)):
        noise.nextInt(2*amplitude+1)-amplitude);
   }
   return samples.length;
  }
 }
 static void toneCapture(Context context,int toneFrom,int toneTo,boolean cancel)throws Exception {
  ToneSource source=new ToneSource(toneFrom,toneTo);
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  int[] streams={0};
  OnlineRecognizer.beforeCreateStream=()->{
   if(++streams[0]==2&&cancel){
    require(source.closed,"Trailing replay starts after closing capture");
    task.cancel();
   }
  };
  OnlineStream.lastFinishedFrames=0;
  try{
   task.start();
   require(source.firstReadFed.await(3,TimeUnit.SECONDS),"First PCM block decoded");
   Handler.drain();
   if(toneFrom==0)require(events.partials==0,"Unconfirmed initial tone must not publish a decoder hypothesis");
   source.allowReads.countDown();
   require(source.fed.await(3,TimeUnit.SECONDS),"All fixtures delivered");
   task.finish();
   require(task.awaitStopped(3000),"Guarded worker completed");
   Handler.drain();
   require(source.closes==1&&events.failures==0,"Guarded recording cleaned up once");
   if(cancel){
    require(streams[0]==2&&events.results==0&&OnlineStream.lastFinishedFrames==0,
        "Cancellation during tail replay suppresses final decoder and UI result");
   }else if(toneTo==8&&toneFrom==0){
    require(streams[0]==1&&events.results==1&&events.transcript.isEmpty()&&events.partials==0&&
        OnlineStream.lastFinishedFrames==0,"A tone-only recording has no preview or transcript");
   }else{
    require(streams[0]==2&&events.results==1&&"synthetic hypothesis".equals(events.transcript)&&
        OnlineStream.lastFinishedFrames==14400,"Restart decodes exactly 6400 speech frames plus 8000 silence");
   }
  }finally{
   source.allowReads.countDown();
   task.cancel();
   task.awaitStopped(3000);
   OnlineRecognizer.beforeCreateStream=null;
  }
 }
 static void bufferedTail(Context context,boolean endsInTone,boolean cancel)throws Exception {
  int toneStart=42,total=51;
  ToneSource source=new ToneSource(toneStart,endsInTone?total:46,total);
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  int[] streams={0};
  OnlineRecognizer.beforeCreateStream=()->streams[0]++;
  OnlineStream.lastFinishedFrames=0;
  OnlineStream.beforeInputFinished=()->{
   require(source.closed,"Buffered finalization follows recorder closure");
   if(cancel)task.cancel();
  };
  try{
   task.start();
   source.allowReads.countDown();
   require(source.fed.await(3,TimeUnit.SECONDS),"All buffered PCM delivered");
   task.finish();
   require(task.awaitStopped(3000),"Buffered task completes");
   Handler.drain();
   int expectedFrames=(endsInTone?toneStart:total)*1600+8000;
   require(source.closes==1&&events.failures==0,"One cleanup and no failure");
   require(streams[0]==1&&OnlineStream.lastFinishedFrames==expectedFrames,
       "One decoder with exact PCM count: "+streams[0]+" streams, "+OnlineStream.lastFinishedFrames+" frames");
   require(events.results==(cancel?0:1),"Cancellation after recorder closure suppresses text delivery");
  }finally{
   task.cancel();
   task.awaitStopped(3000);
   OnlineRecognizer.beforeCreateStream=null;
   OnlineStream.beforeInputFinished=null;
  }
 }
 static int checkCleanup(String name,Checked action){
  try{action.run();System.out.println("PASS "+name);return 0;}
  catch(Exception|AssertionError error){System.out.println("FAIL "+name+": "+error);return 1;}
 }
 interface Checked{void run()throws Exception;}
 static void firstNonempty(Context context)throws Exception {
  CountDownLatch consumed=new CountDownLatch(1);
  Source source=new Source(){
   public int read(short[] samples){
    if(++reads<=2)return samples.length;
    consumed.countDown();SystemClock.sleep(2);return 0;
   }
  };
  Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  SystemClock.fixed=0;OnlineRecognizer.blankUntil=3200;
  OnlineRecognizer.duringDecode=()->SystemClock.fixed+=100;
  try{
   task.start();
   require(consumed.await(3,TimeUnit.SECONDS),"Two capture blocks consumed");
   long waitUntil=System.nanoTime()+TimeUnit.SECONDS.toNanos(2);
   while(events.partials==0&&System.nanoTime()<waitUntil){Handler.drain();Thread.sleep(3);}
   require(SystemClock.fixed==200,"Two decoded frames on the preview clock");
   require(events.partials==1&&events.results==0,"First nonempty decode must preview at 200 ms, before the next periodic poll");
  }finally{
   task.cancel();
   require(task.awaitStopped(3000),"Timed preview worker stopped");
   OnlineRecognizer.duringDecode=null;OnlineRecognizer.blankUntil=0;SystemClock.fixed=-1;Handler.drain();
  }
  require(events.results==0&&events.failures==0&&source.closed,"Cancellation after early preview cannot commit");
  System.out.println("PASS first nonempty capture block and cancellation");
 }
 static class TerminalEvents extends Events {
  String error="";
  @Override public void partial(String text){partials++;}
  @Override public void result(String text){results++;transcript=text;}
  @Override public void failure(String text){failures++;error=text;}
 }
 static void formatCase(Context context,String profile,String scenario)throws Exception {
  BuildConfig.DEV_XASR=profile.equals("X");
  boolean healthy=scenario.equals("healthy");
  boolean feature=scenario.startsWith("feature-");
  boolean during=scenario.equals("audio-query");
  boolean cancel=during||scenario.endsWith("-cancel");
  boolean release=scenario.endsWith("-release");
  AudioRecord.pauseQuery=during;
  AudioRecord.scenario=scenario;
  com.k2fsa.sherpa.onnx.FeatureConfig.scenario=scenario;
  TerminalEvents events=new TerminalEvents();
  OfflineVoice.Task task=new OfflineVoice.Task(context,events);
  task.start();
  // A valid capture blocks in its second read. A format rejection never starts it.
  long end=System.nanoTime()+TimeUnit.SECONDS.toNanos(3);
  boolean cancelledDuringQuery=false;
  try {
   while(!task.awaitStopped(10)&&System.nanoTime()<end){
    if(during&&AudioRecord.querying.getCount()==0){
     task.cancel();cancelledDuringQuery=true;
     require(AudioRecord.releases==0,"No release under format query");
     AudioRecord.resume.countDown();break;
    }
    if(AudioRecord.inRead.getCount()==0){task.finish();break;}
   }
   require(task.awaitStopped(3000),"Bounded recording format validation");
  } finally {
   AudioRecord.resume.countDown();
   AudioRecord.stopped.countDown();
  }
  if(cancel&&!during)task.cancel();
  Handler.drain();
  System.out.println("FORMAT "+profile+" "+scenario+" opened="+AudioRecord.opens+
      " starts="+AudioRecord.starts+" reads="+AudioRecord.reads+" stops="+AudioRecord.stops+
      " releases="+AudioRecord.releases+" streams="+OnlineRecognizer.streams+
      " results="+events.results+" failures="+events.failures+" warnings="+events.warnings);
  require(cancelledDuringQuery==during,"Cancellation while checking capture format");
  require(AudioRecord.opens==(feature?0:1)&&AudioRecord.releases==AudioRecord.opens,
      "Only create the recorder after matching features and release it once");
  require(AudioRecord.starts==(healthy?1:0)&&AudioRecord.stops==AudioRecord.starts
      &&AudioRecord.reads==(healthy?2:0),"No recording with a mismatched profile");
  require(OnlineRecognizer.streams==(healthy?1:0)&&(!feature||OnlineRecognizer.kind==null),
      "Reject invalid features before model load and invalid input before stream creation");
  require(events.results==(healthy?1:0)&&events.failures==(cancel||healthy?0:1)
      &&events.warnings==0&&events.partials==0&&events.states.isEmpty(),"One terminal decision");
  if(healthy){
   require("synthetic hypothesis".equals(events.transcript)
       &&OnlineStream.lastFinishedFrames==1600+(BuildConfig.DEV_XASR?30720:8000),"Profile tail preserved");
  }else{
   require(OnlineStream.lastFinishedFrames==0,"No decoding of a malformed input");
   if(!cancel)require(events.error.contains(release?"释放未确认":"不匹配"),"Relevant failure message");
  }
 }
 static void recorderCase(Context context,String scenario,String timing)throws Exception {
  boolean during=timing.equals("during");
  boolean cancel=during||Boolean.parseBoolean(timing);
  boolean badInit=scenario.startsWith("init-");
  boolean badStart=scenario.startsWith("start-");
  boolean badStop=scenario.startsWith("stop-")||scenario.equals("start-stop-query");
  boolean badRelease=scenario.endsWith("-release")||scenario.equals("close-oom");
  AudioRecord.pauseQuery=during;
  boolean healthy=scenario.equals("healthy");
  AudioRecord.scenario=scenario;
  TerminalEvents first=new TerminalEvents();
  OfflineVoice.Task task=new OfflineVoice.Task(context,first); // Actual Microphone wrapper.
  task.start();
  try {
   if(!badInit&&!badStart){
    require(AudioRecord.inRead.await(3,TimeUnit.SECONDS),"Second read entered");
    task.finish(); // Only the independent stop can release this read.
   }
   if(during){
    require(AudioRecord.querying.await(3,TimeUnit.SECONDS),"Driver entered status query");
    task.cancel();
    require(AudioRecord.releases==0,"Never release under a pending query");
    AudioRecord.resume.countDown();
   }
   require(task.awaitStopped(3000),"Recorder worker retired");
  } finally {
   AudioRecord.resume.countDown();
   AudioRecord.stopped.countDown();
  }
  // Cancel after the terminal callback has been posted but before the UI dispatches it.
  if(cancel&&!during){task.cancel();task.cancel();}
  Source next=new Source();next.fail=true;
  int[] factories={0};
  TerminalEvents following=new TerminalEvents();
  OfflineVoice.Task probe=new OfflineVoice.Task(context,following,()->{factories[0]++;return next;});
  probe.start();
  require(probe.awaitStopped(3000),"Next request terminated");
  Handler.drain();
  task.cancel();Handler.drain();
  System.out.println("RECORDER "+scenario+" cancel="+timing+" results="+first.results+
      " failures="+first.failures+" warnings="+first.warnings+" stops="+AudioRecord.stops+
      " releases="+AudioRecord.releases+" nextFactories="+factories[0]);
  require(AudioRecord.opens==1&&AudioRecord.releases==1&&AudioRecord.starts==(badInit?0:1)
      &&AudioRecord.reads==(badInit||badStart?0:2)&&AudioRecord.stops==(badInit?0:1),"Single owner cleanup");
  require(AudioRecord.validations==1&&AudioRecord.startChecks==AudioRecord.starts
      &&AudioRecord.stopChecks==(scenario.equals("stop-oom")?0:AudioRecord.stops),"Status checks run exactly once");
  require(healthy||OnlineStream.lastFinishedFrames==0,"No final decoding after a driver failure");
  require(first.partials==0&&first.states.isEmpty(),"Retired recording callbacks expired");
  require(first.results==(!cancel&&healthy?1:0)&&first.failures==(!cancel&&!healthy?1:0)
      &&first.warnings==(cancel&&(badStop||badRelease)?1:0),"Wrong terminal event or cleanup warning");
  if(!cancel&&healthy)require("synthetic hypothesis".equals(first.transcript),"Healthy final result");
  if(!cancel&&badStop&&!badRelease)require(first.error.contains("停止未确认"),"Explicit stop failure");
  if(!cancel&&badRelease)require(first.error.contains("释放未确认"),"Explicit release failure");
  require(factories[0]==(badRelease?0:1)&&next.starts==factories[0]&&next.closes==factories[0],
      "Only an unconfirmed release must block reopening");
  require(following.failures==1&&following.results==0&&following.warnings==0
      &&following.error.contains("释放未确认")==badRelease,"Independent next request");
 }
 static void loadError(Context context,Runnable fault)throws Exception {
  OnlineRecognizer.beforeLoad=fault;
  Events e=new Events();e.source=new Source();e.source.closed=true;
  OfflineVoice.Task task=new OfflineVoice.Task(context,e,()->{throw new AssertionError("No failed-load capture");});
  task.start();require(task.awaitStopped(3000),"Failed load stopped");Handler.drain();
  require(e.failures==1&&e.results==0&&e.warnings==0&&!e.failureText.contains("进入聆听"),"Load error retained");
  OnlineRecognizer.beforeLoad=null;
 }
 static void lab(Context context)throws Exception {
  BuildConfig.DEV_XASR=true;
  VoiceModels.invalid=true;
  loadError(context,null);
  VoiceModels.invalid=false;
  loadError(context,()->{throw new OutOfMemoryError("synthetic allocation");});
  loadError(context,()->{throw new UnsatisfiedLinkError("synthetic runtime");});
  require(AudioRecord.opens==0&&OnlineRecognizer.streams==0,"Failed loads opened no streams");
  OfflineVoice.transcribe(context,new float[800],8000);
  require(OnlineStream.lastFinishedFrames==800+15360,"X file tail follows sample rate");
  require("zipformer2".equals(OnlineRecognizer.kind),"Pinned X model family");
  OnlineRecognizer.beforeLoad=()->{throw new AssertionError("Reuse active model");};
  Source source=new Source();Events live=new Events();live.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,live,()->source);
  task.start();preview(live);
  task.finish();require(task.awaitStopped(3000),"Finish X recording");Handler.drain();
  require(OnlineStream.lastFinishedFrames==1600+30720&&live.results==1&&live.failures==0,
      "X live path adds only the prescribed tail");
  require(source.closes==1&&source.stops==1&&AudioRecord.opens==0,"No device or second capture");
  System.out.println("PASS isolated X on-demand load, errors, file and live tails");
 }
 public static void main(String[] args)throws Exception {
  Context context=new Context();
  if(args.length==3&&args[0].equals("format")){
   formatCase(context,args[1],args[2]);return;
  }
  if(args.length==1&&args[0].equals("lab")){lab(context);return;}
  if(args.length==3&&args[0].equals("recorder")){
   recorderCase(context,args[1],args[2]);return;
  }
  if(args.length==1&&args[0].equals("live-stop")){liveStopCases(context);return;}
  if(args.length==1&&args[0].equals("watch")){watchCases(context);return;}
  if(args.length==1&&args[0].equals("cancel-close")){cancelledCleanup(context,true);return;}
  if(args.length==0)firstNonempty(context);endDuringStreamCreation(context,true);endDuringStreamCreation(context,false);
  Source source=new Source();Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);task.start();preview(events);
  require(events.results==0,"Partial must not finalize");task.finish();require(task.awaitStopped(3000),"Finish stopped worker");Handler.drain();
  require(events.results==1&&events.failures==0&&source.stops==1,"Exactly one stop and final after explicit finish");
  Source cancelled=new Source();Events ce=new Events();ce.source=cancelled;
  OfflineVoice.Task cancellation=new OfflineVoice.Task(context,ce,()->cancelled);cancellation.start();preview(ce);
  cancellation.cancel();require(cancellation.awaitStopped(3000),"Cancel stopped worker");Handler.drain();
  require(cancelled.closed&&cancelled.stops==1&&ce.results==0&&ce.failures==0,"Cancel releases capture once and suppresses terminal result");
  require(ce.warnings==0,"Successful cancellation stays quiet");
  Source broken=new Source();broken.fail=true;Events be=new Events();be.source=broken;
  OfflineVoice.Task bad=new OfflineVoice.Task(context,be,()->broken);bad.start();require(bad.awaitStopped(3000),"Read failure stopped worker");Handler.drain();
  require(be.failures==1&&be.results==0&&broken.closed,"Read failure has one failure and cleanup");
  int failures=checkCleanup("release before next recording",()->releaseOrdersTheNextCapture(context));
  failures+=checkCleanup("stop error during finish",()->stopFailure(context,false));
  failures+=checkCleanup("stop error during cancel",()->stopFailure(context,true));
  failures+=checkCleanup("cancel after stop fault while release is pending",()->cancelledCleanup(context,false));
  failures+=checkCleanup("capture release before decoder finalization",()->releaseBeforeFinalDecode(context));
  failures+=checkCleanup("failed start still stops and closes",()->startsWithError(context));
  failures+=checkCleanup("queued states after finish",()->finishedSilencesQueuedRecordingStates(context,false));
  failures+=checkCleanup("queued states after capture failure",()->finishedSilencesQueuedRecordingStates(context,true));
  failures+=checkCleanup("active finalization remains visible",()->finalizingStateStillAppears(context));
  failures+=checkCleanup("recording deadline while the capture read is stalled",()->captureDeadlineWhileReadIsBlocked(context));
  failures+=checkCleanup("cancel during stalled start",()->endWithStalledDriver(context,DriverStall.START,true));
  failures+=checkCleanup("finish during stalled start",()->endWithStalledDriver(context,DriverStall.START,false));
  failures+=checkCleanup("cancel during stalled stop",()->endWithStalledDriver(context,DriverStall.STOP,true));
  failures+=checkCleanup("finish during stalled stop",()->endWithStalledDriver(context,DriverStall.STOP,false));
  failures+=checkCleanup("cancel during stalled close",()->endWithStalledDriver(context,DriverStall.CLOSE,true));
  if(args.length>0){
   failures+=checkCleanup("pure tone never emits tentative or final hypothesis",()->toneCapture(context,0,8,false));
   failures+=checkCleanup("bounded leading-tone restart",()->toneCapture(context,0,4,false));
   failures+=checkCleanup("tail is excluded after microphone close",()->toneCapture(context,4,8,false));
   failures+=checkCleanup("cancel during tail replay",()->toneCapture(context,4,8,true));
   failures+=checkCleanup("buffered terminal tone keeps one decoder",()->bufferedTail(context,true,false));
   failures+=checkCleanup("interrupted tone drains pending PCM",()->bufferedTail(context,false,false));
   failures+=checkCleanup("cancel suppresses buffered final text",()->bufferedTail(context,true,true));
  }
  failures+=checkCleanup("no restart after unconfirmed release",()->unconfirmedReleaseRefusesNextCapture(context));
  require(failures==0,"Capture cleanup boundary failures: "+failures);
  System.out.println("VoiceStreamChecks PASS: streaming, finish, cancellation, early end during stream setup, read failure; synthetic decoder/capture only");
 }
}''',
}
if jni_directory is None:
    sources["org/wangshu/ime/NativeBridge.java"] = """package org.wangshu.ime;
final class NativeBridge {
    private static int frames;
    static long createToneGuard(){frames=0;return 1;}
    static int observeTone(long guard,short[] audio,int count){frames+=count;return 0;}
    static int decodableToneEnd(long guard){return frames;}
    static int endTone(long guard){return frames;}
    static void destroyToneGuard(long guard){}
}"""
else:
    sources["android/content/res/AssetManager.java"] = "package android.content.res; public class AssetManager {}"

java_sources = []
for name, text in sources.items():
    target = out / name
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding='utf-8')
    java_sources.append(str(target))
production = root / 'android/app/src/main/java/org/wangshu/ime'
inputs = [production / 'OfflineVoice.java', production / 'VoicePreviewDelivery.java',
          root / 'tests/jvm/VoicePreviewDeliveryChecks.java', production / 'VoiceHoldController.java']
if jni_directory is not None:
    inputs.append(production / 'NativeBridge.java')
classes = out / 'classes'
classes.mkdir()
subprocess.run(['java', '-XX:-UsePerfData', 'com.sun.tools.javac.Main', '-encoding', 'UTF-8',
                '-d', str(classes), *java_sources, *map(str, inputs)], check=True)
jni_options = ["-Xcheck:jni", f"-Djava.library.path={jni_directory}"] if jni_directory is not None else []
# An unconfirmed release permanently blocks the next capture in this process.
checks = [('VoiceStreamChecks', ['watch']), ('VoicePreviewDeliveryChecks', []), ('VoiceStreamChecks', ['cancel-close']),
          ('VoiceStreamChecks', ['jni'] if jni_directory is not None else [])]
checks += [('VoiceStreamChecks', ['recorder', scenario, cancel])
           for scenario in ('healthy', 'init-clean', 'init-release', 'stop-oom', 'close-oom',
                            'start-query', 'start-wrong', 'start-query-release', 'start-stop-query',
                            'stop-query', 'stop-wrong', 'stop-query-release')
           for cancel in ('false', 'true')]
checks += [('VoiceStreamChecks', ['recorder', scenario, 'during'])
           for scenario in ('init-query', 'init-query-release', 'start-query', 'start-query-release',
                            'stop-query', 'stop-query-release')]
checks.append(('VoiceStreamChecks', ['lab']))
checks += [('VoiceStartChecks', [profile, case])
           for profile in ('P', 'X')
           for case in ('cold-right', 'cold-center', 'cold-keep', 'cold-toolbar', 'stream-right',
                        'queued-right', 'starting-right', 'cold-left', 'cold-focus', 'cold-late',
                        'cold-oom', 'stream-close', 'expired', 'silence', 'spoken', 'starting-error', 'live-focus')]
targeted = [('VoiceStreamChecks', ['live-stop'])]
formats = [('VoiceStreamChecks', ['format', profile, scenario])
           for profile in ('P', 'X')
           for scenario in ('healthy', 'feature-rate', 'feature-bins', 'feature-dither',
                            'audio-8k', 'audio-48k', 'audio-stereo', 'audio-float', 'feature-rate-cancel',
                            'audio-48k-cancel', 'audio-query', 'audio-48k-release')]
checks = targeted if args.live_stop_only else formats if args.format_only else targeted + checks + formats
failed = []
for name, extra in checks:
    run = subprocess.run(['java', '-XX:-UsePerfData', *jni_options, '-cp', str(classes), 'org.wangshu.ime.' + name, *extra])
    if run.returncode:
        failed.append((name, extra, run.returncode))
if failed:
    raise SystemExit(f"Voice checks failed: {failed}")
(out / 'RESULT.json').write_text(json.dumps(dict(
    status='PASS', scope='Production Task with synthetic Android/decoder/capture; not voice quality or phone acceptance',
    selection='live-stop' if args.live_stop_only else 'format' if args.format_only else 'complete',
    tone_guard='real JNI' if jni_directory is not None else 'double',
    sources={str(path.relative_to(root)): hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs}
), indent=2), encoding='utf-8')
