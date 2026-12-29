// Production microphone methods with in-process WinMM doubles. No device calls.
#include <windows.h>
#include <mmsystem.h>
#include <vector>
#include <sstream>
#include <iostream>
#include <stdexcept>
#include <array>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <thread>

enum class Scenario {
    Normal, StopError, ResetError, UnprepareError, CloseError, PrepareError,
    Cancel, CancelDuringClose, InvalidTailLength, FinishDuringDecode, CancelDuringDecode,
    InvalidLiveLength, EmptyLiveBuffer, CancelDuringOpen, FinishDuringPrepare,
    CancelDuringQueue, CancelDuringStart, FinishWithoutAudio, TimedOut,
    FinishStalledDecode, CancelStalledDecode, FinishStalledReady,
    DeadlineStalledDecode, CancelAtStalledClose, StopErrorStalledDecode,
    RequeueError, Numbered, PartialOnStop, BackedUpReady, OverflowReady
};
static Scenario scenario;
static std::vector<LPWAVEHDR> queued;
static std::vector<int> decoded;
static int prepares=0,starts=0,stops=0,resets=0,unprepares=0,closes=0;
static int addCalls=0,liveCompleted=0,liveDecodes=0;
static std::atomic<bool> captureClosed{false};
static bool decodedBeforeClose=false;
static std::atomic<bool> stopObserved{false};
static bool stoppedWhileWaiting=false;
static void waitForIndependentStop(){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!captureClosed && std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    stoppedWhileWaiting=stopObserved.load()&&captureClosed.load();
}
static void cancelDuringClose();
static void requestEnd(bool cancel);
static HWAVEIN syntheticHandle=reinterpret_cast<HWAVEIN>(1);
// The simulated driver presents exactly the numbered PCM in the script.
// A full device queue cannot silently overwrite an unreleased buffer.
static std::atomic<int> presented{0};
static int unusedPackets=0;
static int sampleNumber(int block,int j){
    return block<=12 ? block*2048+j : block;
}
static void presentPacket(LPWAVEHDR h,int n=1600){
    auto pcm=reinterpret_cast<short*>(h->lpData);
    const int id=presented.load()+1;
    for(int j=0;j<n;++j)pcm[j]=static_cast<short>(sampleNumber(id,j));
    h->dwBytesRecorded=n*sizeof(short);
    h->dwFlags=(h->dwFlags&~WHDR_INQUEUE)|WHDR_DONE;
    presented=id;
}
static void presentNext(){
    if(queued.empty()){++unusedPackets;return;}
    auto h=queued.front();
    queued.erase(queued.begin());
    presentPacket(h);
}
// Synchronous callbacks occur only inside a driver call, during startup or
// with the production queue mutex held. No writes race header ownership.
static void autoFill(){
    const int limit=scenario==Scenario::BackedUpReady?6:
                    scenario==Scenario::OverflowReady?68:0;
    if(starts&&presented<limit&&!queued.empty())presentNext();
}
static MMRESULT WINAPI syntheticOpen(LPHWAVEIN handle,UINT,LPCWAVEFORMATEX,DWORD_PTR,DWORD_PTR,DWORD){
    if(scenario==Scenario::CancelDuringOpen)requestEnd(true);
    *handle=syntheticHandle;return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticPrepare(HWAVEIN,LPWAVEHDR header,UINT){
    ++prepares;
    if(scenario==Scenario::PrepareError&&prepares==2)return MMSYSERR_ERROR;
    if(scenario==Scenario::FinishDuringPrepare&&prepares==2)requestEnd(false);
    header->dwFlags|=WHDR_PREPARED;return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticAdd(HWAVEIN,LPWAVEHDR header,UINT){
    ++addCalls;
    if(scenario==Scenario::RequeueError&&addCalls>4)return MMSYSERR_ERROR;
    if(stopObserved)return MMSYSERR_ERROR;
    if(scenario==Scenario::CancelDuringQueue&&addCalls==4)requestEnd(true);
    header->dwFlags=(header->dwFlags&~WHDR_DONE)|WHDR_INQUEUE;
    queued.push_back(header);
    autoFill();
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticStart(HWAVEIN){
    ++starts;
    for(int i=0;i<4;++i)autoFill();
    if(scenario==Scenario::CancelDuringStart)requestEnd(true);
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticStop(HWAVEIN){
    ++stops;
    stopObserved=true;
    return (scenario==Scenario::StopError||scenario==Scenario::StopErrorStalledDecode)
        ?MMSYSERR_ERROR:MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticReset(HWAVEIN){
    ++resets;
    if(scenario==Scenario::ResetError)return MMSYSERR_ERROR;
    int value=liveCompleted;
    const bool numbered=scenario==Scenario::Numbered||scenario==Scenario::PartialOnStop||
                        scenario==Scenario::BackedUpReady||scenario==Scenario::OverflowReady;
    // The earlier copy lets the device reuse both live headers. An unused
    // slot that was returned to the queue is not an additional packet.
    const int limit=scenario==Scenario::EmptyLiveBuffer?5:4;
    bool partial=scenario==Scenario::PartialOnStop;
    for(auto header:queued){
        if(partial){
            presentPacket(header,731);
            partial=false;
            continue;
        }
        bool empty=numbered||scenario==Scenario::FinishWithoutAudio||
                   scenario==Scenario::FinishStalledReady||value>=limit;
        if(!empty)reinterpret_cast<short*>(header->lpData)[0]=static_cast<short>(++value);
        header->dwBytesRecorded=empty?0:2;
        if(scenario==Scenario::InvalidTailLength)header->dwBytesRecorded=header->dwBufferLength+2;
        header->dwFlags=(header->dwFlags&~WHDR_INQUEUE)|WHDR_DONE;
    }
    queued.clear();return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticUnprepare(HWAVEIN,LPWAVEHDR header,UINT){
    ++unprepares;
    if((header->dwFlags&WHDR_INQUEUE)||(scenario==Scenario::UnprepareError&&unprepares==1))return WAVERR_STILLPLAYING;
    header->dwFlags&=~WHDR_PREPARED;return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticClose(HWAVEIN){
    ++closes;
    if(scenario==Scenario::CloseError||!queued.empty())return WAVERR_STILLPLAYING;
    captureClosed=true;
    if(scenario==Scenario::CancelDuringClose||scenario==Scenario::CancelAtStalledClose)cancelDuringClose();
    return MMSYSERR_NOERROR;
}
static unsigned clockReads = 0;
static ULONGLONG WINAPI captureTick() {
    if (scenario == Scenario::TimedOut) return ++clockReads == 1 ? 100 : 30101;
    return GetTickCount64();
}
#define GetTickCount64 captureTick
#define waveInOpen syntheticOpen
#define waveInPrepareHeader syntheticPrepare
#define waveInAddBuffer syntheticAdd
#define waveInStart syntheticStart
#define waveInStop syntheticStop
#define waveInReset syntheticReset
#define waveInUnprepareHeader syntheticUnprepare
#define waveInClose syntheticClose
#define wmain unused_voice_helper_entry
#include "voice_helper.cpp"
#undef wmain
#undef GetTickCount64
#undef waveInOpen
#undef waveInPrepareHeader
#undef waveInAddBuffer
#undef waveInStart
#undef waveInStop
#undef waveInReset
#undef waveInUnprepareHeader
#undef waveInClose

static void cancelDuringClose(){cancelled=true;}
static void requestEnd(bool cancel){
    if(cancel)cancelled=true;
    else finishRecording=true;
}

static void acceptSynthetic(const SherpaOnnxOnlineStream*,int32_t rate,const float* samples,int32_t n){
    if(rate!=16000||n!=1)throw std::runtime_error("unexpected fixture format");
    decodedBeforeClose|=!captureClosed;
    decoded.push_back(static_cast<int>(samples[0]*32768.f));
    if(captureClosed)return;
    ++liveDecodes;
    if(scenario==Scenario::FinishStalledDecode||scenario==Scenario::CancelStalledDecode||
       scenario==Scenario::DeadlineStalledDecode||scenario==Scenario::CancelAtStalledClose||
       scenario==Scenario::StopErrorStalledDecode){
        if(scenario!=Scenario::DeadlineStalledDecode)requestEnd(scenario==Scenario::CancelStalledDecode);
        waitForIndependentStop();
    }
    if(scenario==Scenario::CancelDuringDecode)cancelled=true;
    if(scenario==Scenario::FinishDuringDecode||scenario==Scenario::EmptyLiveBuffer||
       scenario==Scenario::InvalidLiveLength)finishRecording=true;
}
static int32_t notReady(const SherpaOnnxOnlineRecognizer*,const SherpaOnnxOnlineStream*){return 0;}
static void reset(Scenario value){
    scenario=value;queued.clear();decoded.clear();prepares=starts=stops=resets=unprepares=closes=0;
    addCalls=liveCompleted=liveDecodes=0;
    captureClosed=decodedBeforeClose=false;
    stoppedWhileWaiting=false;stopObserved=false;
    finishRecording=false;cancelled=false;
}
static void completeLiveBuffers(){
    for(int index=0;index<2;++index){
        auto* header=queued.front();
        queued.erase(queued.begin());
        reinterpret_cast<short*>(header->lpData)[0]=static_cast<short>(++liveCompleted);
        header->dwBytesRecorded=sizeof(short);
        header->dwFlags=(header->dwFlags&~WHDR_INQUEUE)|WHDR_DONE;
        if(index==0&&scenario==Scenario::InvalidLiveLength)header->dwBytesRecorded=3;
        if(index==0&&scenario==Scenario::EmptyLiveBuffer)header->dwBytesRecorded=0;
    }
}
static bool successfulCapture(bool finishBeforePoll=true){
    try{
        Asr decoder;
        decoder.pSherpaOnnxOnlineStreamAcceptWaveform=acceptSynthetic;
        decoder.pSherpaOnnxIsOnlineStreamReady=notReady;
        std::ostringstream output;PreviewReporter preview(output);
        {
            Microphone mic;
            if(scenario==Scenario::DeadlineStalledDecode){
                if(!mic.start(std::chrono::milliseconds(300)))return false;
            }else mic.start();
            if(finishBeforePoll){
                // Synthetic finish before the first poll; reset returns queued PCM.
                finishRecording=true;
            }else{
                std::lock_guard<std::mutex> lock(mic.queueMutex);
                completeLiveBuffers();
            }
            if(scenario==Scenario::Cancel)cancelled=true;
            mic.record(decoder,preview);
        }
        return true;
    }catch(const std::runtime_error&){return false;}
}
static bool interruptedStartup(int expectedStarts,int expectedPrepares,int expectedQueues){
    try{
        Asr decoder;
        decoder.pSherpaOnnxOnlineStreamAcceptWaveform=acceptSynthetic;
        decoder.pSherpaOnnxIsOnlineStreamReady=notReady;
        std::ostringstream output;
        const bool hasAudio=recordMicrophone(decoder,output);
        return !hasAudio&&starts==expectedStarts&&prepares==expectedPrepares&&addCalls==expectedQueues&&
            closes==1&&unprepares==prepares&&queued.empty()&&decoded.empty()&&output.str().empty();
    }catch(const std::runtime_error&){return false;}
}
static bool finishWithoutAudio(){
    class FinishOnReady : public std::stringbuf {
        int sync() override {
            if(str()=="READY\n"){
                requestEnd(false);
                if(scenario==Scenario::FinishStalledReady)waitForIndependentStop();
            }
            return std::stringbuf::sync();
        }
    } buffer;
    try{
        Asr decoder;
        decoder.pSherpaOnnxOnlineStreamAcceptWaveform=acceptSynthetic;
        decoder.pSherpaOnnxIsOnlineStreamReady=notReady;
        std::ostream output(&buffer);
        const bool hasAudio=recordMicrophone(decoder,output);
        return !hasAudio&&starts==1&&stops==1&&closes==1&&captureClosed&&
            decoded.empty()&&buffer.str()=="READY\n";
    }catch(const std::runtime_error&){return false;}
}
// Keep the first preview write in progress while capture ends. A pending
// second line must expire before the returned driver buffers are processed.
class DelayedPreview : public std::stringbuf {
    std::mutex lock;
    std::condition_variable condition;
    bool waiting = false;
    bool resumed = false;
    std::streamsize xsputn(const char* data, std::streamsize count) override {
        std::unique_lock<std::mutex> guard(lock);
        waiting = true;
        condition.notify_one();
        condition.wait(guard, [this]{return resumed;});
        guard.unlock();
        return std::stringbuf::xsputn(data,count);
    }
public:
    bool waitForFirst() {
        std::unique_lock<std::mutex> guard(lock);
        return condition.wait_for(guard,std::chrono::seconds(3),[this]{return waiting;});
    }
    void resume() {
        std::lock_guard<std::mutex> guard(lock);
        resumed = true;
        condition.notify_one();
    }
};

static SherpaOnnxOnlineRecognizerResult previewResult{};
static bool endWithQueuedPreview(Scenario mode) {
    reset(mode);
    clockReads=0;
    Asr decoder;
    decoder.pSherpaOnnxOnlineStreamAcceptWaveform=acceptSynthetic;
    decoder.pSherpaOnnxIsOnlineStreamReady=notReady;
    decoder.pSherpaOnnxGetOnlineStreamResult=[](const SherpaOnnxOnlineRecognizer*, const SherpaOnnxOnlineStream*)
        -> const SherpaOnnxOnlineRecognizerResult* {return &previewResult;};
    decoder.pSherpaOnnxDestroyOnlineRecognizerResult=[](const SherpaOnnxOnlineRecognizerResult*){};
    DelayedPreview sink;
    std::ostream output(&sink);
    bool failed=false,ready=false;
    {
        PreviewReporter preview(output);
        try {
            Microphone mic;
            mic.start();
            previewResult.text="first";
            preview.afterAudio(decoder,4000,16000);
            ready=sink.waitForFirst();
            previewResult.text="pending";
            preview.afterAudio(decoder,4000,16000);
            if(mode==Scenario::InvalidLiveLength){
                std::lock_guard<std::mutex> lock(mic.queueMutex);
                completeLiveBuffers();
            }
            mic.record(decoder,preview);
        } catch(const std::runtime_error&) {
            failed=true;
        }
        sink.resume();
    }
    const bool timeout=mode==Scenario::TimedOut;
    if (!ready || !captureClosed || closes!=1 || failed==timeout) return false;
    if (timeout && (stops!=1 || decoded!=std::vector<int>{1,2,3,4})) return false;
    if (!timeout && !decoded.empty()) return false;
    std::cout<<"PREVIEW-OBS "<<(timeout?"timeout":"error")<<" queued_sent="
             <<(sink.str().find("PREVIEW pending\n")!=std::string::npos)<<"\n";
    return sink.str()=="PREVIEW first\n";
}
// Reproduce missing packets during decode stalls independently of ASR
// quality. The source supplies no new data after the stop signal.
static std::atomic<int> progress{0};
static std::atomic<bool> suspendDecoder{false},releaseDecoder{false},stalled{false};
static bool ready=false,ended=false;
static int tail=0;
static void guard(bool ok){
    if(!ok)throw std::runtime_error("fixture sequencing or PCM mismatch");
}
template<typename Predicate>
static void until(Predicate p){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!p()){
        guard(std::chrono::steady_clock::now()<deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
static void ingest(const SherpaOnnxOnlineStream*,int32_t rate,const float* pcm,int32_t n){
    guard(!ready&&!ended&&rate==16000);
    if(n==8000){
        for(int j=0;j<n;++j)guard(pcm[j]==0);
        tail+=n;
        return;
    }
    int id=static_cast<int>(pcm[0]*32768.f)/2048;
    guard(id==static_cast<int>(decoded.size())+1);
    guard(n==(scenario==Scenario::PartialOnStop&&id==9?731:1600)&&!tail);
    for(int j=0;j<n;++j)guard(pcm[j]*32768.f==sampleNumber(id,j));
    decoded.push_back(id);
    ready=true;
}
static int32_t canDecode(const SherpaOnnxOnlineRecognizer*,const SherpaOnnxOnlineStream*){
    return ready;
}
static void decodeOne(const SherpaOnnxOnlineRecognizer*,const SherpaOnnxOnlineStream*){
    guard(ready);
    if(decoded.back()==5&&suspendDecoder){
        stalled=true;
        until([]{return releaseDecoder.load();});
    }
    ready=false;
    progress=decoded.back();
}
static void inputDone(const SherpaOnnxOnlineStream*){
    guard(!ended&&tail==8000);
    ended=true;
}
static const SherpaOnnxOnlineRecognizerResult* snapshot(
        const SherpaOnnxOnlineRecognizer*,const SherpaOnnxOnlineStream*){
    static SherpaOnnxOnlineRecognizerResult result{};
    result.text=ended?"synthetic":"";
    return &result;
}
struct BackedUpSink:std::stringbuf{
    bool delayed=false;
    int sync()override{
        if(!delayed&&str()=="READY\n"){
            delayed=true;
            if(scenario==Scenario::BackedUpReady){
                until([]{return presented.load()==6;});
                requestEnd(false);
            }
            waitForIndependentStop();
        }
        return 0;
    }
};
static bool numberedCapture(Scenario mode,int during,bool hold,bool recover=false,bool cancel=false){
    reset(mode);
    presented=0;
    unusedPackets=tail=0;
    ready=ended=false;
    stalled=false;
    releaseDecoder=false;
    progress=0;
    suspendDecoder=hold;
    Asr asr;
    asr.pSherpaOnnxOnlineStreamAcceptWaveform=ingest;
    asr.pSherpaOnnxIsOnlineStreamReady=canDecode;
    asr.pSherpaOnnxDecodeOnlineStream=decodeOne;
    asr.pSherpaOnnxOnlineStreamInputFinished=inputDone;
    asr.pSherpaOnnxGetOnlineStreamResult=snapshot;
    asr.pSherpaOnnxDestroyOnlineRecognizerResult=[](const SherpaOnnxOnlineRecognizerResult*){};
    std::ostringstream output;
    bool audio=false;
    int expected=5+during+(recover?1:0)+(mode==Scenario::PartialOnStop?1:0);
    if(mode==Scenario::BackedUpReady||mode==Scenario::OverflowReady){
        BackedUpSink sink;
        std::ostream channel(&sink);
        try{
            audio=recordMicrophone(asr,channel);
        }catch(const std::runtime_error& failure){
            return mode==Scenario::OverflowReady&&stops==1&&closes==1&&resets==1&&
                decoded.empty()&&!ended&&presented>64&&captureClosed&&
                std::string(failure.what()).find("queue full")!=std::string::npos;
        }
        if(mode==Scenario::OverflowReady||!sink.delayed||sink.str()!="READY\n")return false;
        expected=6;
    }else{
        PreviewReporter preview(output);
        Microphone mic;
        guard(mic.start());
        std::thread source([&]{
            auto push=[&]{
                std::lock_guard<std::mutex> lock(mic.queueMutex);
                guard(!recordingEnded()&&!captureClosed);
                presentNext();
            };
            for(int id=1;id<=5;++id){
                push();
                until([=]{return id==5&&hold?stalled.load():progress.load()==id;});
            }
            for(int i=0;i<during;++i){
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                push();
                if(!hold)until([]{return progress.load()==presented.load();});
            }
            if(recover){
                releaseDecoder=true;
                until([]{return progress.load()==presented.load();});
                push();
                until([]{return progress.load()==presented.load();});
            }
            requestEnd(cancel);
            waitForIndependentStop();
            releaseDecoder=true;
        });
        audio=mic.record(asr,preview);
        source.join();
    }
    const int code=publishFinalResult(asr,audio,16000,output);
    std::cout<<"EDGE presented="<<presented<<" refused="<<unusedPackets<<" accepted="<<decoded.size()
             <<" return="<<code<<" tail="<<tail<<"\n";
    return stoppedWhileWaiting&&captureClosed&&stops==1&&closes==1&&unprepares==4&&
        resets==1&&unusedPackets==0&&presented==expected&&
        (cancel?(code==3&&output.str().empty()&&!ended&&!tail&&decoded.size()==5):
           (code==0&&output.str()=="RESULT synthetic\n"&&ended&&tail==8000&&
            static_cast<int>(decoded.size())==expected));
}
int main(){
    std::cout<<std::unitbuf;
    int passed=0,failed=0;
    auto check=[&](bool ok,const char* label){
        std::cout<<(ok?"PASS ":"FAIL ")<<label<<" start="<<starts<<" stop="<<stops<<" reset="<<resets
                 <<" unprepare="<<unprepares<<" close="<<closes<<" decoded="<<decoded.size()
                 <<" live_decodes="<<liveDecodes<<" add_buffer_calls="<<addCalls<<"\n";
        (ok?passed:failed)++;
    };
    reset(Scenario::Normal);
    check(successfulCapture()&&closes==1&&unprepares==4&&decoded==std::vector<int>({1,2,3,4}),
          "normal ordered tail drained and all four buffers closed");
    check(!decodedBeforeClose,"decoder receives returned tail only after confirmed capture close");
    reset(Scenario::StopError);
    check(!successfulCapture()&&resets>=1&&closes==1,"stop failure cannot report successful capture");
    reset(Scenario::ResetError);
    check(!successfulCapture()&&closes==1&&decoded.empty()&&unprepares==0,
          "reset failure suppresses final data and does not unprepare still-owned buffers");
    reset(Scenario::UnprepareError);
    check(!successfulCapture()&&closes==1&&decoded.empty(),
          "unprepare failure cannot report success or send the tail to the decoder");
    reset(Scenario::CloseError);
    check(!successfulCapture()&&closes==1&&decoded.empty(),
          "device close failure cannot report success or send the tail to the decoder");
    reset(Scenario::PrepareError);
    check(!successfulCapture()&&closes==1&&unprepares==1,"partial startup error releases prepared buffer");
    reset(Scenario::Cancel);
    check(successfulCapture()&&decoded.empty()&&closes==1,"cancel drains no speech and closes capture");
    reset(Scenario::CancelDuringClose);
    check(successfulCapture()&&decoded.empty()&&closes==1,"cancel during device close discards saved tail lengths");
    reset(Scenario::InvalidTailLength);
    check(!successfulCapture()&&decoded.empty()&&captureClosed,
          "invalid recorded length is rejected after device close and before decoding");
    reset(Scenario::FinishDuringDecode);
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==6&&stops==1&&closes==1&&
          decoded==std::vector<int>({1,2,3,4}),
          "finish during decoding drains copied PCM and returned tails after close in order");
    reset(Scenario::CancelDuringDecode);
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==6&&stops==1&&closes==1&&
          decoded==std::vector<int>({1}),
          "cancel during decoding discards copied and remaining PCM");
    reset(Scenario::FinishStalledDecode);
    check(successfulCapture(false)&&stoppedWhileWaiting&&liveDecodes==1&&stops==1&&resets==1&&
          addCalls==6&&closes==1&&decoded==std::vector<int>({1,2,3,4}),
          "finish stops input during stalled decode and drains once in order");
    reset(Scenario::CancelStalledDecode);
    check(successfulCapture(false)&&stoppedWhileWaiting&&liveDecodes==1&&stops==1&&resets==1&&
          addCalls==6&&closes==1&&decoded==std::vector<int>({1}),
          "cancel stops input during stalled decode and drops the tail");
    reset(Scenario::FinishStalledReady);
    check(finishWithoutAudio()&&stoppedWhileWaiting&&resets==1,
          "finish stops input even if the READY write has not returned");
    reset(Scenario::DeadlineStalledDecode);
    check(successfulCapture(false)&&stoppedWhileWaiting&&stops==1&&resets==1&&closes==1&&
          decoded==std::vector<int>({1,2,3,4}),
          "capture deadline closes the device while decoding is stalled");
    reset(Scenario::CancelAtStalledClose);
    check(successfulCapture(false)&&stoppedWhileWaiting&&stops==1&&resets==1&&closes==1&&
          decoded==std::vector<int>({1}),
          "late cancel during independent close cannot leak the saved tail");
    reset(Scenario::StopErrorStalledDecode);
    check(!successfulCapture(false)&&stoppedWhileWaiting&&stops==1&&resets==1&&closes==1&&
          decoded==std::vector<int>({1}),
          "failed stop suppresses tail and success after independent cleanup");
    reset(Scenario::InvalidLiveLength);
    check(!successfulCapture(false)&&decoded.empty()&&addCalls==4&&closes==1,
          "misaligned live length is rejected before decoder or requeue");
    reset(Scenario::EmptyLiveBuffer);
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==6&&stops==1&&closes==1&&
          decoded==std::vector<int>({2,3,4,5}),
          "empty live buffer returns to the queue without sending a zero frame to the decoder");
    reset(Scenario::CancelDuringOpen);
    check(interruptedStartup(0,0,0),"cancel during open skips preparation and readiness");
    reset(Scenario::FinishDuringPrepare);
    check(interruptedStartup(0,2,1),"finish during preparation returns buffers without starting");
    reset(Scenario::CancelDuringQueue);
    check(interruptedStartup(0,4,4),"cancel after the last queue returns buffers before starting");
    reset(Scenario::CancelDuringStart);
    check(interruptedStartup(1,4,4),"cancel during a native start closes before publishing readiness");
    reset(Scenario::FinishWithoutAudio);
    check(finishWithoutAudio(),"finish after readiness without PCM suppresses decoder finalization");
    reset(Scenario::CloseError);
    {
        Microphone mic;mic.start();
        bool first=false,second=false;
        try{mic.closeConfirmed();}catch(const std::runtime_error&){first=true;}
        try{mic.closeConfirmed();}catch(const std::runtime_error&){second=true;}
        check(first&&second&&closes==1,"unconfirmed close cannot become success on repeated confirmation");
    }
    check(endWithQueuedPreview(Scenario::TimedOut),"automatic deadline drops queued preview and preserves final PCM");
    check(endWithQueuedPreview(Scenario::InvalidLiveLength),"driver input failure discards queued preview on close");
    reset(Scenario::RequeueError);
    check(!successfulCapture(false)&&decoded.empty()&&stops==1&&closes==1,
          "requeue failure discards pending audio and prevents success");
    check(numberedCapture(Scenario::Numbered,6,false),"numbered control with no decode stall");
    check(numberedCapture(Scenario::Numbered,3,true),"three packets while decode stalled");
    check(numberedCapture(Scenario::Numbered,4,true),"four packets while decode stalled");
    check(numberedCapture(Scenario::Numbered,6,true),"six packets while decode stalled");
    check(numberedCapture(Scenario::Numbered,4,true,true),"resume without an internal gap");
    check(numberedCapture(Scenario::Numbered,3,true,false,true),"cancel clears copied backlog");
    check(numberedCapture(Scenario::PartialOnStop,3,true),"stop appends exactly one partial packet");
    check(numberedCapture(Scenario::BackedUpReady,0,false),"capture advances while READY is blocked");
    check(numberedCapture(Scenario::OverflowReady,0,false),"full queue rejects the whole capture");
    std::cout<<"TOTAL "<<passed<<" PASS "<<failed<<" FAIL; synthetic WinMM; microphone NOT_RUN\n";
    return failed?1:0;
}
