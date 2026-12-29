package org.wangshu.ime;

import android.content.Context;
import android.media.*;
import android.os.*;
import com.k2fsa.sherpa.onnx.*;
import java.io.File;
import java.util.concurrent.Semaphore;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;


/** Audio stays in RAM and is processed by the CPU-only local model; no history. */
final class OfflineVoice {
    interface Listener {
        void state(String text);
        default void partial(String text) { }
        // A cancelled session may warn about recorder cleanup, never about its transcript.
        default void captureWarning() { }
        void result(String text);
        void failure(String text);
    }
    private static OnlineRecognizer shared;
    private static volatile boolean captureReleaseUnconfirmed;
    private static final java.util.concurrent.atomic.AtomicBoolean trimQueued=new java.util.concurrent.atomic.AtomicBoolean();
    static void trimMemory(){if(!trimQueued.compareAndSet(false,true))return;new Thread(()->{try{synchronized(OfflineVoice.class){if(shared!=null){shared.release();shared=null;}}}finally{trimQueued.set(false);}},"ime-voice-release").start();}
    private static final class ModelLoadFailure extends IllegalStateException {
        ModelLoadFailure(java.io.IOException cause) { super(cause); }
    }

    private static final class CaptureOverflow extends IllegalStateException { }

    static String failureMessage(Throwable failure) {
        if (failure instanceof CaptureOverflow) return "录音处理积压，本次语音未提交，请重试";
        if (failure instanceof ModelLoadFailure) return "离线语音模型无法读取或校验，请重新导入语音包";
        return "本地语音未完成（"+failure.getClass().getSimpleName()+"），未转云";
    }

    private static synchronized OnlineRecognizer recognizer(Context c){
        if(shared==null){
            File folder=VoiceModels.folder(c);
            OnlineRecognizerConfig config=new OnlineRecognizerConfig();
            OnlineModelConfig model=config.getModelConfig();
            model.setTokens(new File(folder,"tokens.txt").getPath());
            model.setModelType(BuildConfig.DEV_XASR ? "zipformer2" : "zipformer");
            model.setNumThreads(2);
            model.setProvider("cpu");
            model.getTransducer().setEncoder(new File(folder,"encoder.onnx").getPath());
            model.getTransducer().setDecoder(new File(folder,"decoder.onnx").getPath());
            model.getTransducer().setJoiner(new File(folder,"joiner.onnx").getPath());
            config.setEnableEndpoint(false);
            config.setDecodingMethod("modified_beam_search");
            config.setMaxActivePaths(4);
            synchronized(VoiceModels.MODEL_FILES_LOCK){
                try {
                    VoiceModels.verifyForLoad(c);
                } catch (java.io.IOException failure) {
                    throw new ModelLoadFailure(failure);
                }
                shared=new OnlineRecognizer(null,config);
            }
        }
        return shared;
    }
    // Only the isolated development import worker may request warm-up. Reserve
    // both admissions without waiting for an active or queued capture. Never
    // construct a stream, recorder or recognition service for this operation.
    static String prepare(Context context) {
        if (!BuildConfig.DEV_XASR) throw new UnsupportedOperationException();
        if (Looper.myLooper() == Looper.getMainLooper()) throw new IllegalStateException("仅后台准备语音");
        final String deferred = "研发语音包已导入，暂未加载。下次使用语音时将重新准备。";
        if (!Task.admissions.tryAcquire(2)) return deferred;
        try {
            synchronized (OfflineVoice.class) {
                if (trimQueued.get() || captureReleaseUnconfirmed || Thread.currentThread().isInterrupted())
                    return deferred;
                boolean cold = shared == null;
                recognizer(context.getApplicationContext());
                if (Thread.currentThread().isInterrupted() || trimQueued.get()) {
                    if (cold) {
                        OnlineRecognizer loaded = shared;
                        shared = null;
                        loaded.release();
                    }
                    return deferred;
                }
                return "X-ASR 研发语音包已导入，模型已加载。";
            }
        } catch (ModelLoadFailure failure) {
            if (failure.getCause() instanceof java.io.InterruptedIOException) return deferred;
            return "研发语音包已导入，读取或校验失败，请重新核对模型。";
        } catch (OutOfMemoryError failure) {
            return "研发语音包已导入，内存不足，模型暂未加载。键盘仍可使用。";
        } catch (RuntimeException | LinkageError failure) {
            return "研发语音包已导入，模型启动失败。键盘仍可使用。";
        } finally {
            Task.admissions.release(2);
        }
    }

    private static int tailSamples(int rate) {
        if (!BuildConfig.DEV_XASR) return rate / 2;
        if (rate < 1 || rate > 192000) throw new IllegalArgumentException("Unsupported sample rate");
        return (int) ((long) rate * 1920 / 1000);
    }

    static String transcribe(Context c,float[] samples,int sampleRate){
        synchronized(OfflineVoice.class){OnlineRecognizer r=recognizer(c);OnlineStream s=r.createStream("");try{s.acceptWaveform(samples,sampleRate);s.acceptWaveform(new float[tailSamples(sampleRate)],sampleRate);s.inputFinished();while(r.isReady(s))r.decode(s);return r.getResult(s).getText().trim();}finally{s.release();}}
    }
    interface Capture extends AutoCloseable {
        default void validate() { }
        void start();
        int read(short[] samples);
        void stop();
        void close();
    }
    interface CaptureFactory {Capture create()throws Exception;}
    private static final class Microphone implements Capture {
        private final AudioRecord audio;
        @android.annotation.SuppressLint("MissingPermission")
        Microphone(){
            int min=AudioRecord.getMinBufferSize(16000,AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT);
            if(min<=0)throw new IllegalStateException("audio format");
            audio=new AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION,16000,
                    AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT,Math.max(min*2,16000));
        }
        public void validate(){
            if(audio.getState()!=AudioRecord.STATE_INITIALIZED)
                throw new IllegalStateException("microphone unavailable");
        }
        public void start(){
            audio.startRecording();
            if(audio.getRecordingState()!=AudioRecord.RECORDSTATE_RECORDING)
                throw new IllegalStateException("capture did not start");
        }
        public int read(short[] samples){return audio.read(samples,0,samples.length);}
        public void stop(){
            audio.stop();
            if(audio.getRecordingState()!=AudioRecord.RECORDSTATE_STOPPED)
                throw new IllegalStateException("capture did not stop");
        }
        public void close(){audio.release();}
    }
    static final class Task {
        private static final long CAPTURE_LIMIT_MS = 30_000;
        private static final long HANDOFF_MS = 1200, RESOURCE_WATCH_MS = 2000;
        private static final Semaphore admissions = new Semaphore(2);
        private static final Semaphore owner = new Semaphore(1);
        private static final ScheduledThreadPoolExecutor captureClock = makeCaptureClock("ime-voice-deadline");
        // The deadline thread may itself be blocked inside AudioRecord.stop().
        private static final ScheduledThreadPoolExecutor resourceClock = makeCaptureClock("ime-voice-resource");
        private ScheduledFuture<?> resourceWatch;
        private long resourceEpoch;
        private long handoffDeadline = Long.MAX_VALUE;
        private static final String BUSY = "上次录音结束未确认，请核对麦克风指示后重试";
        private final Context context;private final Listener listener;private final CaptureFactory factory;private final Handler ui=new Handler(Looper.getMainLooper());
        private volatile boolean cancelled=false,finish=false;private Thread thread;
        private volatile String currentStatus;
        private final Object captureLock = new Object();
        private Capture recording;
        private volatile ScheduledFuture<?> captureDeadline;
        private boolean captureStarted;
        // Held only while a read may still be using the native recorder.
        private boolean readPending;
        private volatile String captureFailure;
        private boolean captureFaultReported; // Main thread only.
        private static final String RELEASE_NOT_CONFIRMED="本地录音释放未确认，请核对系统麦克风指示";
        private final VoicePreviewDelivery preview;
        private final PcmQueue pendingAudio=new PcmQueue();
        private final long captureLimitMs;
        Task(Context c,Listener l){this(c,l,Microphone::new);}
        // Package-private source injection tests the production session with synthetic PCM, not a physical microphone.
        Task(Context c,Listener l,CaptureFactory f){this(c,l,f,CAPTURE_LIMIT_MS);}
        Task(Context c,Listener l,CaptureFactory f,long captureLimitMs){
            context=c.getApplicationContext();listener=l;factory=f;
            this.captureLimitMs=captureLimitMs;
            preview=new VoicePreviewDelivery(action->ui.post(action),text->{
                if(!cancelled&&!finish)listener.partial(text);
            });
        }
        private static ScheduledThreadPoolExecutor makeCaptureClock(String name) {
            ScheduledThreadPoolExecutor executor = new ScheduledThreadPoolExecutor(1, action -> {
                Thread timer = new Thread(action, name);
                timer.setDaemon(true);
                return timer;
            });
            executor.setRemoveOnCancelPolicy(true);
            return executor;
        }
        // Reserve before spawning. Only one short handoff can wait for the previous owner.
        void start(){
            if(!admissions.tryAcquire()){
                if (BuildConfig.DEV_XASR) ui.post(() -> {
                    if (!cancelled) listener.failure("X-ASR 正在准备或使用中，请稍后再试");
                });
                else busy();
                return;
            }
            boolean reserved=owner.tryAcquire();
            try{
                if(!reserved)handoffDeadline=SystemClock.elapsedRealtime()+HANDOFF_MS;
                thread=new Thread(()->runAdmitted(reserved),"ime-offline-voice");
                thread.start();
            }catch(RuntimeException|Error failed){
                if(reserved)owner.release();
                admissions.release();
                throw failed;
            }
        }
        private void busy(){ui.post(()->{if(!cancelled)listener.failure(BUSY);});}
        private void runAdmitted(boolean reserved){
            try{
                if(!reserved){
                    long left=handoffDeadline-SystemClock.elapsedRealtime();
                    reserved=left>0&&owner.tryAcquire(left,TimeUnit.MILLISECONDS);
                    if(!reserved||SystemClock.elapsedRealtime()>=handoffDeadline){
                        busy();
                        return;
                    }
                }
                run();
            }catch(InterruptedException interrupted){
                Thread.currentThread().interrupt();
                busy();
            }finally{
                if(reserved)owner.release();
                admissions.release();
            }
        }
        // This lock protects timer identity only. Never acquire the driver lock here.
        private synchronized void watchResource(){
            if(resourceWatch!=null)return;
            long epoch=++resourceEpoch;
            resourceWatch=resourceClock.schedule(()->resourceExpired(epoch),RESOURCE_WATCH_MS,TimeUnit.MILLISECONDS);
        }
        private synchronized void clearResourceWatch(){
            if(resourceWatch!=null)resourceWatch.cancel(false);
            resourceWatch=null;
        }
        private synchronized void resourceExpired(long epoch){
            if(resourceWatch==null||epoch!=resourceEpoch)return;
            // Quarantine the task, not the driver. The owner alone completes normal cleanup.
            finish=true;
            cancelled=true;
            pendingAudio.discard();
            ui.post(this::warnCancelledCapture);
        }
        boolean awaitStopped(long milliseconds)throws InterruptedException{Thread t=thread;if(t==null)return true;t.join(milliseconds);return !t.isAlive();}
        void finish(){
            requestStop();
            preview.close();
        }
        // UI callers must not wait for a driver holding captureLock during start, stop or release.
        private synchronized void requestStop(){
            if(finish)return;
            finish=true;
            // The worker publishes the deadline before its last finish check preceding read.
            // Only an armed capture can need an independent stop to unblock that read.
            if(captureDeadline!=null){
                watchResource();
                captureClock.execute(this::stopRecording);
            }
        }
        private void stopRecording(){
            finish=true;
            synchronized(captureLock){
                if(captureStarted)watchResource();
                // A busy decoder does not own the recorder. A blocking read
                // still does, except that a failed stop needs emergency release.
                if(!stopCaptureLocked()||!readPending)releaseStoppedCaptureLocked();
            }
        }
        void cancel(){
            if(cancelled)return;
            cancelled=true;
            finish();
            pendingAudio.discard();
            // Cancellation may arrive after stop failed but before close returns.
            if(captureFailure!=null)ui.post(this::warnCancelledCapture);
        }
        private void captureFault(String message){
            captureFailure=message;
            if(cancelled)ui.post(this::warnCancelledCapture);
        }
        private void warnCancelledCapture(){
            if(captureFaultReported)return;
            captureFaultReported=true;
            listener.captureWarning();
        }
        private boolean startCapture(){
            synchronized(captureLock){
                if(cancelled||finish)return false;
                if(SystemClock.elapsedRealtime()>=handoffDeadline){
                    captureFailure=BUSY;
                    return false;
                }
                // A failed start can still leave native state requiring cleanup.
                captureStarted=true;
                recording.start();
                synchronized(this){
                    if(cancelled||finish)return false;
                    clearResourceWatch();
                    captureDeadline=captureClock.schedule(this::stopRecording,captureLimitMs,TimeUnit.MILLISECONDS);
                    return true;
                }
            }
        }
        private boolean stopCaptureLocked(){
            if(!captureStarted)return true;
            if (captureDeadline != null) {
                captureDeadline.cancel(false);
                captureDeadline = null;
            }
            captureStarted=false;
            try{
                recording.stop();
                return true;
            }catch(RuntimeException|LinkageError|OutOfMemoryError unconfirmed){
                captureFault("本地录音停止未确认，请核对系统麦克风指示");
                return false;
            }
        }
        private void closeCaptureLocked(){
            if(recording==null)return;
            Capture audio=recording;
            recording=null;
            try{audio.close();}
            catch(RuntimeException|LinkageError|OutOfMemoryError unconfirmed){
                captureReleaseUnconfirmed=true;
                captureFault(RELEASE_NOT_CONFIRMED);
            }
        }
        private void releaseStoppedCaptureLocked(){
            closeCaptureLocked();
            if(!readPending&&captureFailure==null)clearResourceWatch();
        }

        private int readSamples(Capture audio,short[] samples){
            synchronized(captureLock){
                if(cancelled||finish||!captureStarted||audio!=recording)return -1;
                readPending=true;
            }
            // Never hold captureLock across the blocking platform read. Stop
            // must be able to interrupt it. Its last PCM still belongs to this
            // session and will only be decoded if the session was not cancelled.
            try{
                return audio.read(samples);
            }finally{
                synchronized(captureLock){
                    readPending=false;
                    if(!captureStarted)releaseStoppedCaptureLocked();
                }
            }
        }

        private void releaseCapture(){
            synchronized(captureLock){
                if(recording!=null)watchResource();
                stopCaptureLocked();
                closeCaptureLocked();
                clearResourceWatch();
            }
        }
        private String captureFailure(){
            synchronized(captureLock){return captureFailure;}
        }
        private void state(String text, boolean whileRecording){
            currentStatus=text;
            ui.post(()->{
                if(!cancelled&&text.equals(currentStatus)&&(!whileRecording||!finish))
                    listener.state(text);
            });
        }
        private void result(String text){ui.post(()->{if(!cancelled)listener.result(text);});}
        private void run(){
            String transcript=null;
            String failure=null;
            try{
                transcript=recognize();
            }catch(Exception|LinkageError|OutOfMemoryError e){
                failure=failureMessage(e);
            }finally{
                currentStatus=null;
                preview.close();
            }
            String unconfirmed=captureFailure();
            if(unconfirmed!=null)failure=unconfirmed;
            // A final UI callback is enqueued only after capture cleanup completes.
            if(failure!=null){
                String message=failure;
                ui.post(()->{
                    if(cancelled)return;
                    // The failure callback can synchronously detach and cancel this task.
                    if(unconfirmed!=null)captureFaultReported=true;
                    listener.failure(message);
                });
            }
            else if(transcript!=null)result(transcript);
        }

        private String recognize() throws Exception {
            if(cancelled||finish)return "";
            state("正在准备本地语音…",true);
            synchronized(OfflineVoice.class){
                if(cancelled||finish)return "";
                if(captureReleaseUnconfirmed){
                    synchronized(captureLock){captureFailure=RELEASE_NOT_CONFIRMED;}
                    return "";
                }
                try{
                    return recognizeWithCapture();
                }finally{
                    preview.close();
                    // The next session may acquire the recognizer as soon as
                    // this monitor exits, so release belongs inside it.
                    releaseCapture();
                }
            }
        }

        private String recognizeWithCapture() throws Exception {
            OnlineRecognizer recognizer=recognizer(context);
            if(cancelled||finish)return "";
            if(SystemClock.elapsedRealtime()>=handoffDeadline){
                captureFailure=BUSY;
                return "";
            }
            watchResource();
            Capture audio=factory.create();
            synchronized(captureLock){recording=audio;}
            if(cancelled||finish)return "";
            // The task must own cleanup before validation can fail.
            audio.validate();
            if(cancelled||finish)return "";
            try(CaptureDecoder decoder=new CaptureDecoder(recognizer)){
                try{
                    readCapture(audio,decoder);
                }finally{
                    // A queued recording prompt must expire before we stop and release.
                    currentStatus=null;
                    preview.close();
                    releaseCapture();
                }
                if(cancelled||captureFailure()!=null||decoder.blocked)return "";
                int end=NativeBridge.endTone(decoder.guard);
                if(end-decoder.start<1600)return "";
                state("本地识别中…",false);
                return decoder.finish(end);
            }
        }

        private final class CaptureDecoder implements AutoCloseable {
            private final OnlineRecognizer recognizer;
            // The 30-second capture plus margin for a read already in progress.
            private final short[] audio=new short[32*16000];
            private final long guard;
            private OnlineStream stream;
            private int frames;
            private int decodedThrough;
            private int start;
            private boolean blocked;
            private boolean previewBlocked;
            private boolean newDecode;

            CaptureDecoder(OnlineRecognizer recognizer){
                this.recognizer=recognizer;
                guard=NativeBridge.createToneGuard();
                if(guard==0)throw new OutOfMemoryError("voice tone guard");
                try{
                    stream=recognizer.createStream("");
                }catch(RuntimeException|Error failure){
                    NativeBridge.destroyToneGuard(guard);
                    throw failure;
                }
            }

            void accept(short[] samples,int count){
                if(count>audio.length-frames)throw new IllegalStateException("capture sample limit exceeded");
                System.arraycopy(samples,0,audio,frames,count);
                frames+=count;
                int decision=NativeBridge.observeTone(guard,samples,count);
                blocked=decision==-1;
                previewBlocked=decision<0;
                if(decision>0){
                    start=decision;
                    restart();
                }
                decodeThrough(NativeBridge.decodableToneEnd(guard));
            }

            private void decodeThrough(int end){
                while(decodedThrough<end&&!cancelled){
                    int count=Math.min(1600,end-decodedThrough);
                    float[] samples=new float[count];
                    for(int i=0;i<count;i++)samples[i]=audio[decodedThrough+i]/32768f;
                    stream.acceptWaveform(samples,16000);
                    decodedThrough+=count;
                    while(!cancelled&&recognizer.isReady(stream)){
                        recognizer.decode(stream);
                        newDecode=true;
                    }
                }
            }

            private void restart(){
                if(cancelled)return;
                OnlineStream previous=stream;
                stream=recognizer.createStream("");
                decodedThrough=start;
                newDecode=false;
                previous.release();
            }

            String previewText(){
                if(previewBlocked)return "";
                newDecode=false;
                return recognizer.getResult(stream).getText().trim();
            }

            String finish(int end){
                if(end<decodedThrough)restart();
                decodeThrough(end);
                if(cancelled)return "";
                stream.acceptWaveform(new float[tailSamples(16000)],16000);
                stream.inputFinished();
                while(!cancelled&&recognizer.isReady(stream))recognizer.decode(stream);
                return cancelled?"":recognizer.getResult(stream).getText().trim();
            }

            @Override public void close(){
                try{
                    stream.release();
                }finally{
                    NativeBridge.destroyToneGuard(guard);
                }
            }
        }

        // Capture publishes copies of completed reads. The decoder may block
        // inside JNI, so the producer never waits for free queue space.
        private static final class PcmQueue {
            private static final int MAX_BLOCKS=64; // 200 KiB of full 100 ms reads
            private final java.util.ArrayDeque<short[]> blocks=new java.util.ArrayDeque<>(MAX_BLOCKS);
            private boolean done;
            private boolean discarded;
            private Throwable failure;
            private int total;

            synchronized void publish(short[] data,int count){
                if(discarded)return;
                if(blocks.size()==MAX_BLOCKS||count>32*16000-total)throw new CaptureOverflow();
                blocks.addLast(java.util.Arrays.copyOf(data,count));
                total+=count;
                notifyAll();
            }

            synchronized short[] take()throws InterruptedException{
                while(blocks.isEmpty()&&!done&&!discarded)wait();
                if(failure instanceof RuntimeException runtime)throw runtime;
                if(failure instanceof Error error)throw error;
                return blocks.pollFirst();
            }

            synchronized void discard(){
                discarded=true;
                blocks.clear();
                notifyAll();
            }

            synchronized void complete(Throwable error){
                failure=error;
                done=true;
                if(error!=null)discard();
                notifyAll();
            }
        }

        private void produce(Capture audio,long deadline){
            Throwable error=null;
            try{
                try{
                    short[] pcm=new short[1600];
                    while(!cancelled&&!finish&&SystemClock.elapsedRealtime()<deadline){
                        int size=readSamples(audio,pcm);
                        if(cancelled)break;
                        // stop() can interrupt a blocking read. Never mask an
                        // invalid size or a dead recorder as a clean ending.
                        if(finish&&(size==-1||size==-3))break;
                        if(size<0||size>pcm.length)throw new IllegalStateException("audio read");
                        if(size==0){SystemClock.sleep(10);continue;}
                        pendingAudio.publish(pcm,size);
                    }
                }finally{
                    finish=true;
                    currentStatus=null;
                    preview.close();
                    releaseCapture();
                }
            }catch(RuntimeException|Error failure){
                error=failure;
            }finally{
                // EOF is visible only after the driver has been closed. A
                // failed capture must never publish a successful prefix.
                pendingAudio.complete(error);
            }
        }

        private void readCapture(Capture audio,CaptureDecoder decoder)throws InterruptedException{
            if(!startCapture()||cancelled||finish)return;
            state("本地聆听 · 点击“完成”后核对文字",true);
            long deadline=SystemClock.elapsedRealtime()+captureLimitMs;
            Thread producer=new Thread(()->produce(audio,deadline),"ime-voice-input");
            producer.start();
            try{
                consume(decoder);
            }finally{
                // Even decoder errors and interrupted waits must stop capture.
                // Never release ownership or publish a result before the
                // producer has stopped using the recorder.
                requestStop();
                pendingAudio.discard();
                boolean interrupted=false;
                while(producer.isAlive()){
                    try{producer.join();}
                    catch(InterruptedException ignored){interrupted=true;}
                }
                if(interrupted){
                    Thread.currentThread().interrupt();
                    throw new InterruptedException("capture shutdown interrupted");
                }
            }
        }

        private void consume(CaptureDecoder decoder)throws InterruptedException{
            long nextPreview=0;
            boolean published=false;
            String lastPreview="";
            while(!cancelled){
                short[] pcm=pendingAudio.take();
                if(pcm==null||cancelled||captureFailure!=null)break;
                decoder.accept(pcm,pcm.length);
                long now=SystemClock.elapsedRealtime();
                // A blank result must not delay the first real hypothesis.
                // After publication keep the existing 200 ms polling clock.
                boolean due=now>=nextPreview;
                if(!cancelled&&!finish&&(due||(!published&&decoder.newDecode&&!decoder.previewBlocked))){
                    String hypothesis=decoder.previewText();
                    if(!hypothesis.equals(lastPreview)){
                        preview.offer(hypothesis);
                        lastPreview=hypothesis;
                        published=true;
                    }
                    if(due)nextPreview=now+200;
                }
            }
        }
    }
}
