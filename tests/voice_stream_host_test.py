#!/usr/bin/env python3
"""Compile actual voice Task with deterministic Android/decoder doubles. No audio or model I/O."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = Path(sys.argv[1]).resolve()
if not out.is_relative_to(root / 'reports') or out.exists():
    raise SystemExit('Expected a new reports/ directory')
out.mkdir(parents=True)
sources = {
    'android/content/Context.java': 'package android.content; public class Context {public Context getApplicationContext(){return this;}}',
    'android/annotation/SuppressLint.java': 'package android.annotation; public @interface SuppressLint {String[] value();}',
    'android/os/Looper.java': 'package android.os; public class Looper {public static Looper getMainLooper(){return new Looper();}}',
    'android/os/Handler.java': '''package android.os; import java.util.concurrent.ConcurrentLinkedQueue;
public class Handler { public static final ConcurrentLinkedQueue<Runnable> queue=new ConcurrentLinkedQueue<>();
public Handler(Looper loop){} public boolean post(Runnable action){queue.add(action);return true;}
public static void drain(){Runnable action;while((action=queue.poll())!=null)action.run();}}''',
    'android/os/SystemClock.java': '''package android.os; public class SystemClock {
public static long elapsedRealtime(){return System.nanoTime()/1000000;}
public static void sleep(long millis){try{Thread.sleep(millis);}catch(InterruptedException e){Thread.currentThread().interrupt();}}}''',
    'android/media/AudioFormat.java': 'package android.media; public class AudioFormat {public static final int CHANNEL_IN_MONO=1,ENCODING_PCM_16BIT=2;}',
    'android/media/MediaRecorder.java': 'package android.media; public class MediaRecorder {public static class AudioSource {public static final int VOICE_RECOGNITION=1;}}',
    'android/media/AudioRecord.java': '''package android.media; public class AudioRecord {
public static final int STATE_INITIALIZED=1,RECORDSTATE_STOPPED=1,RECORDSTATE_RECORDING=3;
public AudioRecord(int a,int b,int c,int d,int e){throw new AssertionError("No microphone permitted");}
public static int getMinBufferSize(int a,int b,int c){return 16000;}public int getState(){return 1;}
public int getRecordingState(){return RECORDSTATE_STOPPED;}
public void startRecording(){}public int read(short[] a,int b,int c){return -1;}public void stop(){}public void release(){}}''',
    'com/k2fsa/sherpa/onnx/OnlineModelConfig.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineModelConfig {public void setTokens(String s){}public void setModelType(String s){}
public void setNumThreads(int n){}public void setProvider(String s){}public OnlineModelConfig getTransducer(){return this;}
public void setEncoder(String s){}public void setDecoder(String s){}public void setJoiner(String s){}}''',
    'com/k2fsa/sherpa/onnx/OnlineRecognizerConfig.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineRecognizerConfig {
    String decoding;
    int paths;
    boolean endpoint=true;
    public OnlineModelConfig getModelConfig(){return new OnlineModelConfig();}
    public void setEnableEndpoint(boolean enabled){endpoint=enabled;}
    public void setDecodingMethod(String method){decoding=method;}
    public void setMaxActivePaths(int limit){paths=limit;}
}''',
    'com/k2fsa/sherpa/onnx/OnlineStream.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineStream {public static Runnable beforeInputFinished;int pending;public void acceptWaveform(float[] samples,int rate){pending++;}
public void inputFinished(){if(beforeInputFinished!=null)beforeInputFinished.run();}public void release(){}}''',
    'com/k2fsa/sherpa/onnx/OnlineRecognizer.java': '''package com.k2fsa.sherpa.onnx;
public class OnlineRecognizer {
public static Runnable beforeCreateStream;
public OnlineRecognizer(Object assets,OnlineRecognizerConfig config){
    if(!"modified_beam_search".equals(config.decoding)||config.paths!=4||config.endpoint)
        throw new AssertionError("Offline decoder candidate configuration");
}
public OnlineStream createStream(String s){if(beforeCreateStream!=null)beforeCreateStream.run();return new OnlineStream();}
public boolean isReady(OnlineStream stream){return stream.pending>0;}
public void decode(OnlineStream stream){stream.pending--;}public Result getResult(OnlineStream stream){return new Result();}
public void release(){}public static class Result {public String getText(){return "synthetic hypothesis";}}}''',
    'org/wangshu/ime/VoiceModels.java': '''package org.wangshu.ime; import android.content.Context; import java.io.File;
class VoiceModels {static final Object MODEL_FILES_LOCK=new Object();static boolean available(Context c){return true;}
static void verifyForLoad(Context c)throws java.io.IOException{
 if(!Thread.holdsLock(MODEL_FILES_LOCK))throw new AssertionError("Model verification requires the import lock");
}
static File folder(Context c){return new File("unused-model-double");}}''',
    'org/wangshu/ime/VoiceStreamChecks.java': '''package org.wangshu.ime;
import android.content.Context;import android.os.Handler;import android.os.SystemClock;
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
  Source source;int partials,results,failures;
  final java.util.List<String> states=new java.util.ArrayList<>();
  public void state(String s){states.add(s);}
  public void partial(String text){partials++;require(!source.closed,"Preview before cleanup");}
  public void result(String text){results++;require(source.closed&&(source.stopped||source.starts==0),"Final result follows recorder cleanup");
   if(source.starts==0)require(text.isEmpty(),"Early finish returns no text");}
  public void failure(String text){failures++;require(source.closed,"Failure follows recorder cleanup");}
 }
 static void preview(Events events)throws Exception {
  long deadline=SystemClock.elapsedRealtime()+3000;
  while(events.partials==0&&SystemClock.elapsedRealtime()<deadline){Handler.drain();Thread.sleep(5);}
  require(events.partials==1,"Actual Task publishes a partial while capture is active");
  require(events.states.stream().anyMatch(s->s.contains("聆听")),"Active capture still announces listening");
 }
 static void endDuringStreamCreation(Context context,boolean cancel)throws Exception {
  Source source=new Source();Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);
  OnlineRecognizer.beforeCreateStream=cancel?task::cancel:task::finish;
  try {
   task.start();require(task.awaitStopped(3000),"Early end stopped worker");Handler.drain();
   require(source.starts==0&&source.reads==0,"Ending during decoder setup cannot start capture");
   require(source.closed&&source.stops==0&&events.partials==0&&events.failures==0,"Unstarted capture only closes");
   require(events.results==(cancel?0:1),"Only early finish delivers an empty result");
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
 static int checkCleanup(String name,Checked action){
  try{action.run();System.out.println("PASS "+name);return 0;}
  catch(Exception|AssertionError error){System.out.println("FAIL "+name+": "+error);return 1;}
 }
 interface Checked{void run()throws Exception;}
 public static void main(String[] args)throws Exception {
  Context context=new Context();endDuringStreamCreation(context,true);endDuringStreamCreation(context,false);
  Source source=new Source();Events events=new Events();events.source=source;
  OfflineVoice.Task task=new OfflineVoice.Task(context,events,()->source);task.start();preview(events);
  require(events.results==0,"Partial must not finalize");task.finish();require(task.awaitStopped(3000),"Finish stopped worker");Handler.drain();
  require(events.results==1&&events.failures==0&&source.stops==1,"Exactly one stop and final after explicit finish");
  Source cancelled=new Source();Events ce=new Events();ce.source=cancelled;
  OfflineVoice.Task cancellation=new OfflineVoice.Task(context,ce,()->cancelled);cancellation.start();preview(ce);
  cancellation.cancel();require(cancellation.awaitStopped(3000),"Cancel stopped worker");Handler.drain();
  require(cancelled.closed&&cancelled.stops==1&&ce.results==0&&ce.failures==0,"Cancel releases capture once and suppresses terminal result");
  Source broken=new Source();broken.fail=true;Events be=new Events();be.source=broken;
  OfflineVoice.Task bad=new OfflineVoice.Task(context,be,()->broken);bad.start();require(bad.awaitStopped(3000),"Read failure stopped worker");Handler.drain();
  require(be.failures==1&&be.results==0&&broken.closed,"Read failure has one failure and cleanup");
  int failures=checkCleanup("release before next recording",()->releaseOrdersTheNextCapture(context));
  failures+=checkCleanup("stop error during finish",()->stopFailure(context,false));
  failures+=checkCleanup("stop error during cancel",()->stopFailure(context,true));
  failures+=checkCleanup("capture release before decoder finalization",()->releaseBeforeFinalDecode(context));
  failures+=checkCleanup("failed start still stops and closes",()->startsWithError(context));
  failures+=checkCleanup("queued states after finish",()->finishedSilencesQueuedRecordingStates(context,false));
  failures+=checkCleanup("queued states after capture failure",()->finishedSilencesQueuedRecordingStates(context,true));
  failures+=checkCleanup("active finalization remains visible",()->finalizingStateStillAppears(context));
  failures+=checkCleanup("no restart after unconfirmed release",()->unconfirmedReleaseRefusesNextCapture(context));
  require(failures==0,"Capture cleanup boundary failures: "+failures);
  System.out.println("VoiceStreamChecks PASS: streaming, finish, cancellation, early end during stream setup, read failure; synthetic decoder/capture only");
 }
}''',
}
java_sources = []
for name, text in sources.items():
    target = out / name
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding='utf-8')
    java_sources.append(str(target))
production = root / 'android/app/src/main/java/org/wangshu/ime'
inputs = [production / 'OfflineVoice.java', production / 'VoicePreviewDelivery.java',
          root / 'tests/jvm/VoicePreviewDeliveryChecks.java']
classes = out / 'classes'
classes.mkdir()
subprocess.run(['java', '-XX:-UsePerfData', 'com.sun.tools.javac.Main', '-encoding', 'UTF-8',
                '-d', str(classes), *java_sources, *map(str, inputs)], check=True)
for name in ['VoicePreviewDeliveryChecks', 'VoiceStreamChecks']:
    subprocess.run(['java', '-XX:-UsePerfData', '-cp', str(classes), 'org.wangshu.ime.' + name], check=True)
(out / 'RESULT.json').write_text(json.dumps(dict(
    status='PASS', scope='Production Task with synthetic Android/decoder/capture; not voice quality or phone acceptance',
    sources={str(path.relative_to(root)): hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs}
), indent=2), encoding='utf-8')
