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
    DeadlineStalledDecode, CancelAtStalledClose, StopErrorStalledDecode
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
    if(scenario==Scenario::FinishDuringDecode&&addCalls>4)return MMSYSERR_ERROR;
    if(scenario==Scenario::CancelDuringQueue&&addCalls==4)requestEnd(true);
    header->dwFlags=(header->dwFlags&~WHDR_DONE)|WHDR_INQUEUE;
    queued.push_back(header);return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI syntheticStart(HWAVEIN){
    ++starts;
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
    for(auto header:queued){
        auto samples=reinterpret_cast<short*>(header->lpData);
        samples[0]=static_cast<short>(++value);
        header->dwBytesRecorded=(scenario==Scenario::FinishWithoutAudio||scenario==Scenario::FinishStalledReady)?0:2;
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
            if(mode==Scenario::InvalidLiveLength)completeLiveBuffers();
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
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==4&&stops==1&&closes==1&&
          decoded==std::vector<int>({1,2,3,4}),
          "finish during decoding stops before requeue and drains remaining PCM after close in order");
    reset(Scenario::CancelDuringDecode);
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==4&&stops==1&&closes==1&&
          decoded==std::vector<int>({1}),
          "cancel during decoding stops before requeue and discards remaining PCM");
    reset(Scenario::FinishStalledDecode);
    check(successfulCapture(false)&&stoppedWhileWaiting&&liveDecodes==1&&stops==1&&resets==1&&
          addCalls==4&&closes==1&&decoded==std::vector<int>({1,2,3,4}),
          "finish stops input during stalled decode and drains once in order");
    reset(Scenario::CancelStalledDecode);
    check(successfulCapture(false)&&stoppedWhileWaiting&&liveDecodes==1&&stops==1&&resets==1&&
          addCalls==4&&closes==1&&decoded==std::vector<int>({1}),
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
    check(successfulCapture(false)&&liveDecodes==1&&addCalls==5&&stops==1&&closes==1&&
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
    std::cout<<"TOTAL "<<passed<<" PASS "<<failed<<" FAIL; synthetic WinMM; microphone NOT_RUN\n";
    return failed?1:0;
}
