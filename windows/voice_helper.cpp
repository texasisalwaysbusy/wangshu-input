// Owned child process: local CPU ASR and microphone only, no file/audio history.
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <bcrypt.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#include <array>
#include <stdexcept>
#include <cstring>
#include <memory>
#include <algorithm>
#include <utility>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include <optional>
#include "../third_party/sherpa/c-api.h"
#include "../core/voice_tone.h"
#include "voice_capture_lease.h"

static std::atomic<bool> finishRecording{false},cancelled{false};
static bool recordingEnded(){return finishRecording||cancelled;}
static std::string utf8(const std::wstring& w){int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),nullptr,0,nullptr,nullptr);if(!n)throw std::runtime_error("path encoding");std::string s(n,0);WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),s.data(),n,nullptr,nullptr);return s;}
static std::wstring executableDirectory(){std::vector<wchar_t> b(32768);DWORD n=GetModuleFileNameW(nullptr,b.data(),static_cast<DWORD>(b.size()));if(!n||n>=b.size())throw std::runtime_error("module path");return std::filesystem::path(std::wstring(b.data(),n)).parent_path().wstring();}
static bool verify(const std::filesystem::path& path,const char* expected){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;DWORD objectSize=0,n=0;std::array<unsigned char,32> digest{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    bool ok=BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&objectSize),sizeof(objectSize),&n,0)>=0;
    std::vector<unsigned char> object(objectSize),buffer(65536);if(ok)ok=BCryptCreateHash(alg,&hash,object.data(),objectSize,nullptr,0,0)>=0;
    std::ifstream in(path,std::ios::binary);if(!in)ok=false;
    while(ok&&in){in.read(reinterpret_cast<char*>(buffer.data()),buffer.size());auto count=in.gcount();if(count>0)ok=BCryptHashData(hash,buffer.data(),static_cast<ULONG>(count),0)>=0;}
    if(ok)ok=BCryptFinishHash(hash,digest.data(),digest.size(),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    const char* hex="0123456789abcdef";std::string actual;for(auto c:digest){actual+=hex[c>>4];actual+=hex[c&15];}return ok&&actual==expected;
}
struct CapturedSpeech {
 wangshu::voice::ToneGuard tone;
 std::vector<float> samples;
 int decodedThrough=0;
};

#define API(name) decltype(&name) p##name=nullptr
struct Asr {
 HMODULE module=nullptr;const SherpaOnnxOnlineRecognizer* recognizer=nullptr;const SherpaOnnxOnlineStream* stream=nullptr;
 std::unique_ptr<CapturedSpeech> capture;
 API(SherpaOnnxCreateOnlineRecognizer);API(SherpaOnnxDestroyOnlineRecognizer);API(SherpaOnnxCreateOnlineStream);API(SherpaOnnxDestroyOnlineStream);API(SherpaOnnxOnlineStreamAcceptWaveform);API(SherpaOnnxIsOnlineStreamReady);API(SherpaOnnxDecodeOnlineStream);API(SherpaOnnxGetOnlineStreamResult);API(SherpaOnnxDestroyOnlineRecognizerResult);API(SherpaOnnxOnlineStreamInputFinished);API(SherpaOnnxReadWave);API(SherpaOnnxFreeWave);
 ~Asr(){if(stream)pSherpaOnnxDestroyOnlineStream(stream);if(recognizer)pSherpaOnnxDestroyOnlineRecognizer(recognizer);if(module)FreeLibrary(module);}
 void load(const std::filesystem::path& base,const std::filesystem::path& models){
  const char* names[]={"encoder.onnx","decoder.onnx","joiner.onnx","tokens.txt"};const char* hashes[]={"8fa764187a261844f859d7143ebaa563af5d10adfece4c18a8f414c88cba2a9b","2e3b5ec371f8899ee6acd829fd753ba45772df57a91bdf37cde3136354e7db7d","1ed689c5ed19dbaa725d9d191bb4822b5f4855a39e1ffd28cbc1f340d25b2ee0","a8e0e4ec53810e433789b54a5c0134a7eaa2ffca595a6334d54c00da858841d3"};
  std::string paths[4];
  for(int i=0;i<4;i++){
   auto path=models/names[i];
   if(!verify(path,hashes[i]))
       throw std::runtime_error(std::string("voice model SHA-256 mismatch or absent: ")+names[i]);
   paths[i]=utf8(path.wstring());
  }
  auto dll=base/L"sherpa-onnx-c-api.dll";
  module=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if(!module){
   const auto error=GetLastError();
   throw std::runtime_error("CPU runtime load failed (Windows "+std::to_string(error)+")");
  }
#define GET(name) do{FARPROC symbol=GetProcAddress(module,#name);static_assert(sizeof(symbol)==sizeof(p##name));std::memcpy(&p##name,&symbol,sizeof(symbol));}while(false);if(!p##name)throw std::runtime_error("runtime API mismatch")
 GET(SherpaOnnxCreateOnlineRecognizer);GET(SherpaOnnxDestroyOnlineRecognizer);GET(SherpaOnnxCreateOnlineStream);GET(SherpaOnnxDestroyOnlineStream);GET(SherpaOnnxOnlineStreamAcceptWaveform);GET(SherpaOnnxIsOnlineStreamReady);GET(SherpaOnnxDecodeOnlineStream);GET(SherpaOnnxGetOnlineStreamResult);GET(SherpaOnnxDestroyOnlineRecognizerResult);GET(SherpaOnnxOnlineStreamInputFinished);GET(SherpaOnnxReadWave);GET(SherpaOnnxFreeWave);
#undef GET
  SherpaOnnxOnlineRecognizerConfig c{};c.feat_config.sample_rate=16000;c.feat_config.feature_dim=80;c.model_config.transducer.encoder=paths[0].c_str();c.model_config.transducer.decoder=paths[1].c_str();c.model_config.transducer.joiner=paths[2].c_str();c.model_config.tokens=paths[3].c_str();c.model_config.num_threads=2;c.model_config.provider="cpu";c.model_config.model_type="zipformer";
  c.decoding_method="modified_beam_search";
  c.max_active_paths=4;
  recognizer=pSherpaOnnxCreateOnlineRecognizer(&c);if(!recognizer)throw std::runtime_error("recognizer creation failed");stream=pSherpaOnnxCreateOnlineStream(recognizer);if(!stream)throw std::runtime_error("stream creation failed");
 }
 void accept(const float* samples,int n,int rate=16000){pSherpaOnnxOnlineStreamAcceptWaveform(stream,rate,samples,n);while(!cancelled&&pSherpaOnnxIsOnlineStreamReady(recognizer,stream))pSherpaOnnxDecodeOnlineStream(recognizer,stream);}
 void restartCapture(int start){
  if(cancelled)return;
  const auto* next=pSherpaOnnxCreateOnlineStream(recognizer);
  if(!next)throw std::runtime_error("stream creation failed");
  pSherpaOnnxDestroyOnlineStream(stream);
  stream=next;
  capture->decodedThrough=start;
 }
 void decodeCaptureThrough(int end){
  auto& offset=capture->decodedThrough;
  while(offset<end&&!cancelled){
   const int count=(std::min)(1600,end-offset);
   accept(capture->samples.data()+offset,count);
   offset+=count;
  }
 }
 void acceptCapture(const float* samples,int count){
  if(!capture)capture=std::make_unique<CapturedSpeech>();
  auto& current=*capture;
  const int before=static_cast<int>(current.samples.size());
  if(count>wangshu::voice::MaxCaptureSamples-before)
   throw std::runtime_error("capture sample limit exceeded");
  const int previousStart=current.tone.speechStart();
  current.samples.insert(current.samples.end(),samples,samples+count);
  current.tone.accept(samples,count);
  if(current.tone.speechStart()!=previousStart)restartCapture(current.tone.speechStart());
  decodeCaptureThrough(current.tone.decodableEnd());
 }
 std::string capturedPreview()const{
  return capture&&capture->tone.previewBlocked()?std::string{}:snapshot();
 }
 std::string capturedResult(int sampleRate){
  if(capture){
   const int start=capture->tone.speechStart();
   const int end=capture->tone.speechEnd();
   if(capture->tone.blocked()||end<=start)return {};
   if(end<capture->decodedThrough)restartCapture(start);
   decodeCaptureThrough(end);
  }
  return cancelled?std::string{}:result(sampleRate);
 }
 std::string snapshot()const{
  const auto* result=pSherpaOnnxGetOnlineStreamResult(recognizer,stream);
  auto release=[this](const SherpaOnnxOnlineRecognizerResult* value){pSherpaOnnxDestroyOnlineRecognizerResult(value);};
  std::unique_ptr<const SherpaOnnxOnlineRecognizerResult,decltype(release)> owned(result,release);
  return result&&result->text?result->text:"";
 }
 std::string result(int sampleRate){
  std::vector<float> silence(sampleRate/2);
  accept(silence.data(),static_cast<int>(silence.size()),sampleRate);
  pSherpaOnnxOnlineStreamInputFinished(stream);
  while(!cancelled&&pSherpaOnnxIsOnlineStreamReady(recognizer,stream))pSherpaOnnxDecodeOnlineStream(recognizer,stream);
  return snapshot();
 }
};
class PreviewReporter {
 int samplesSinceLast=0;
 bool published=false;
 std::string previous;
 std::ostream& output;
 std::mutex mutex;
 std::condition_variable changed;
 std::optional<std::string> pending;
 bool stopping=false;
 std::thread writer;

 void writePending(){
  for(;;){
   std::unique_lock<std::mutex> lock(mutex);
   changed.wait(lock,[this]{return stopping||pending.has_value();});
   if(!pending)return;
   auto text=std::move(*pending);
   pending.reset();
   lock.unlock();
   // An earlier write can block while release or cancel invalidates the queue.
   if(recordingEnded())return;
   output<<"PREVIEW "<<text<<"\n"<<std::flush;
  }
 }
public:
 explicit PreviewReporter(std::ostream& stream=std::cout):output(stream),writer(&PreviewReporter::writePending,this){}
 ~PreviewReporter(){
  {
   std::lock_guard<std::mutex> lock(mutex);
   stopping=true;
  }
  changed.notify_one();
  writer.join();
 }

 void afterAudio(const Asr& asr,int count,int sampleRate){
  samplesSinceLast+=count;
  if(finishRecording||cancelled)return;
  // Poll the first visible result on each capture block. Keep subsequent
  // updates on the original clock even if the first one arrived early.
  if(samplesSinceLast>=sampleRate/4)samplesSinceLast=0;
  else if(published||samplesSinceLast<sampleRate/10)return;
  auto text=asr.capturedPreview();
  for(char& character:text)
   if(character=='\r'||character=='\n'||character=='\t')character=' ';
  if(text.size()>2048)text.clear();
  if(finishRecording||cancelled||text==previous)return;
  published=true;
  previous=std::move(text);
  {
   std::lock_guard<std::mutex> lock(mutex);
   pending=previous;
  }
  changed.notify_one();
 }
};
struct Microphone {
 struct Buffers {
  std::array<WAVEHDR,4> headers{};
  std::array<std::array<short,1600>,4> data{};
 };
 // Slots own PCM copies. They are never passed to WinMM and are not part
 // of the driver allocation retained after an unconfirmed close.
 struct Block {
  std::array<short,1600> pcm{};
  size_t count=0;
 };
 struct Backlog {
  std::array<Block,64> slots{};
  size_t head=0,used=0;
  bool push(const short* samples,size_t count){
   if(used==slots.size())return false;
   auto& slot=slots[(head+used)%slots.size()];
   slot.count=count;
   std::copy_n(samples,count,slot.pcm.begin());
   ++used;
   return true;
  }
  bool pop(Block& block){
   if(!used)return false;
   block=slots[head];
   head=(head+1)%slots.size();
   --used;
   return true;
  }
 };
 std::unique_ptr<Backlog> backlog=std::make_unique<Backlog>();
 const char* captureError=nullptr;
 size_t next=0;
 std::condition_variable available;
 HWAVEIN handle=nullptr;
 std::unique_ptr<Buffers> storage=std::make_unique<Buffers>();
 std::array<WAVEHDR,4>& headers=storage->headers;
 std::array<std::array<short,1600>,4>& data=storage->data;
 bool resetConfirmed=false,releaseFailed=false;
 std::array<size_t,4> tailBytes{};
 std::mutex queueMutex;
 std::thread stopWorker;
 bool shutdownConfirmed=true;
 bool closeInput() noexcept{
  if(!handle)return !releaseFailed;
  // A failed read may unwind directly to close without reaching the normal stop.
  finishRecording=true;
  if(!resetConfirmed)resetConfirmed=waveInReset(handle)==MMSYSERR_NOERROR;
  bool returned=resetConfirmed;
  if(resetConfirmed){
   for(auto& h:headers)if(h.dwFlags&WHDR_PREPARED){
    if(waveInUnprepareHeader(handle,&h,sizeof(h))!=MMSYSERR_NOERROR)returned=false;
   }
  }
  const bool closed=waveInClose(handle)==MMSYSERR_NOERROR;
  handle=nullptr;
  if(!returned||!closed){
   // The driver may still hold a buffer. Retain this bounded allocation until
   // the owned helper exits rather than freeing memory the driver may access.
   storage.release();
   releaseFailed=true;
   return false;
  }
  return true;
 }
 // Called with queueMutex held. Requeue a copied header immediately;
 // neither model inference nor output pipe writes run on this worker.
 void collect(std::chrono::steady_clock::time_point deadline){
  for(size_t i=0;i<headers.size()&&!recordingEnded();++i){
   if(std::chrono::steady_clock::now()>=deadline)break;
   auto& h=headers[next];
   if(!(h.dwFlags&WHDR_DONE))break;
   const auto& pcm=data[next];
   const size_t bytes=h.dwBytesRecorded;
   if(bytes%sizeof(short)||bytes>pcm.size()*sizeof(short)){
    captureError="invalid live microphone buffer length";
    break;
   }
   if(bytes&&!backlog->push(pcm.data(),bytes/sizeof(short))){
    captureError="microphone queue full; incomplete input discarded";
    break;
   }
   // A simultaneous stop must not copy this packet a second time.
   h.dwBytesRecorded=0;
   next=(next+1)%headers.size();
   if(recordingEnded()||std::chrono::steady_clock::now()>=deadline)break;
   if(waveInAddBuffer(handle,&h,sizeof(h))!=MMSYSERR_NOERROR){
    captureError="microphone requeue failed";
    break;
   }
  }
  if(captureError)finishRecording=true;
  if(backlog->used||captureError)available.notify_one();
 }
 // Do not leave input running behind a blocked decoder or output pipe.
 // Only WinMM queue operations and copies share this lock, never inference.
 void stopAt(std::chrono::steady_clock::time_point deadline){
  while(!recordingEnded()&&std::chrono::steady_clock::now()<deadline){
   {
    std::lock_guard<std::mutex> lock(queueMutex);
    collect(deadline);
   }
   if(!recordingEnded())std::this_thread::sleep_for(std::chrono::milliseconds(8));
  }
  finishRecording=true;
  std::lock_guard<std::mutex> lock(queueMutex);
  const bool stopped=waveInStop(handle)==MMSYSERR_NOERROR;
  resetConfirmed=waveInReset(handle)==MMSYSERR_NOERROR;
  shutdownConfirmed=stopped&&resetConfirmed;
  // Snapshot returned lengths before unprepare can clear the headers.
  // The sample arrays remain owned by this object until the worker joins.
  if(shutdownConfirmed&&!cancelled){
   for(size_t i=0;i<headers.size();++i){
    const auto& header=headers[i];
    if(header.dwFlags&WHDR_DONE)tailBytes[i]=header.dwBytesRecorded;
   }
  }
  if(!closeInput())shutdownConfirmed=false;
  available.notify_one();
 }
 void joinStop(){
  if(!stopWorker.joinable())return;
  finishRecording=true;
  stopWorker.join();
 }
 ~Microphone(){joinStop();closeInput();}
 void closeConfirmed(){
  joinStop();
  if(!closeInput()||!shutdownConfirmed)
   throw std::runtime_error("microphone stop or release not confirmed");
  if(captureError)throw std::runtime_error(captureError);
 }
 bool start(std::chrono::milliseconds limit=std::chrono::seconds(30)){
  if(recordingEnded())return false;
  WAVEFORMATEX format{};
  format.wFormatTag=WAVE_FORMAT_PCM;
  format.nChannels=1;
  format.nSamplesPerSec=16000;
  format.wBitsPerSample=16;
  format.nBlockAlign=2;
  format.nAvgBytesPerSec=32000;
  if(waveInOpen(&handle,WAVE_MAPPER,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)
   throw std::runtime_error("microphone unavailable; check Windows permission");
  for(size_t i=0;i<headers.size();++i){
   if(recordingEnded())return false;
   auto& header=headers[i];
   header.lpData=reinterpret_cast<char*>(data[i].data());
   header.dwBufferLength=data[i].size()*sizeof(short);
   if(waveInPrepareHeader(handle,&header,sizeof(header))!=MMSYSERR_NOERROR)
    throw std::runtime_error("microphone buffer failed");
   if(recordingEnded())return false;
   if(waveInAddBuffer(handle,&header,sizeof(header))!=MMSYSERR_NOERROR)
    throw std::runtime_error("microphone buffer failed");
  }
  if(recordingEnded())return false;
  if(waveInStart(handle)!=MMSYSERR_NOERROR)throw std::runtime_error("microphone start failed");
  // Arm before READY. If creating the worker fails, the owning destructor
  // still resets and closes the device on the calling thread.
  stopWorker=std::thread(&Microphone::stopAt,this,std::chrono::steady_clock::now()+limit);
  return !recordingEnded();
 }
 bool record(Asr& asr,PreviewReporter& preview){
  bool hasAudio=false;
  const ULONGLONG deadline=GetTickCount64()+30000;
  auto decode=[&](const short* pcm,size_t count,bool live){
   if(cancelled||!count)return;
   std::array<float,1600> samples;
   if(count>samples.size())throw std::runtime_error("invalid microphone packet length");
   for(size_t j=0;j<count;++j)samples[j]=pcm[j]/32768.f;
   asr.acceptCapture(samples.data(),static_cast<int>(count));
   hasAudio=true;
   if(live)preview.afterAudio(asr,static_cast<int>(count),16000);
  };
  Block block;
  while(!recordingEnded()&&GetTickCount64()<deadline){
   {
    std::unique_lock<std::mutex> lock(queueMutex);
    available.wait_for(lock,std::chrono::milliseconds(16),[this]{
     return recordingEnded()||backlog->used;
    });
    if(recordingEnded())break;
    if(!backlog->pop(block))continue;
   }
   decode(block.pcm.data(),block.count,true);
  }
  finishRecording=true;
  // Join the producer and close the device before draining. The copied
  // backlog precedes the driver's final short buffers in capture order.
  closeConfirmed();
  while(!cancelled&&backlog->pop(block))decode(block.pcm.data(),block.count,false);
  for(size_t i=0;i<headers.size()&&!cancelled;++i){
   const size_t index=(next+i)%headers.size();
   const size_t bytes=tailBytes[index];
   if(!bytes)continue;
   const auto& pcm=data[index];
   if(bytes%sizeof(short)||bytes>pcm.size()*sizeof(short))
    throw std::runtime_error("invalid returned microphone buffer length");
   decode(pcm.data(),bytes/sizeof(short),false);
  }
  return hasAudio;
 }
};
static bool recordMicrophone(Asr& asr,std::ostream& output=std::cout){
 // The pipe writer may wait for the IME. Release the capture device before joining it.
 PreviewReporter preview(output);
 Microphone mic;
 if(!mic.start()||recordingEnded()){
  mic.closeConfirmed();
  return false;
 }
 output<<"READY\n"<<std::flush;
 return mic.record(asr,preview);
}
static int publishFinalResult(Asr& asr, bool hasAudio, int sampleRate, std::ostream& output) {
 if (cancelled) return 3;
 auto text = hasAudio ? asr.capturedResult(sampleRate) : std::string{};
 if (text.size() > 16384) throw std::runtime_error("result too large");
 for (char& c : text) if (c == '\r' || c == '\n') c = ' ';
 // Final decoding may outlive a cancellation from the control pipe.
 if (cancelled) return 3;
 output << "RESULT " << text << "\n" << std::flush;
 return cancelled ? 3 : 0;
}

int wmain(int argc,wchar_t** argv){
 try{
  auto base=std::filesystem::path(executableDirectory());
  const std::wstring option=argc>1?argv[1]:L"";
  const bool recording=argc==1;
  const bool checkModel=option==L"--check-model"&&argc==2;
  const bool previewFixture=option==L"--wav-preview";
  const bool explicitModel=argc==5&&std::wstring(argv[3])==L"--models";
  const bool fixture=(previewFixture||option==L"--wav")&&(argc==3||explicitModel);
  if(!recording&&!checkModel&&!fixture){
   std::cerr<<"usage: voice-helper [--check-model | (--wav|--wav-preview) public.wav [--models folder]]\n";
   return 2;
  }
  if(recording){std::thread([]{char c=0;DWORD n=0;HANDLE input=GetStdHandle(STD_INPUT_HANDLE);while(ReadFile(input,&c,1,&n,nullptr)&&n){if(c=='F'){finishRecording=true;return;}if(c=='C'){cancelled=true;return;}}cancelled=true;}).detach();}
  Asr asr;
  asr.load(base,explicitModel?std::filesystem::path(argv[4]):base/L"models");
  if(checkModel){
   std::cout<<"MODEL READY\n"<<std::flush;
   return 0;
  }
  int sampleRate=16000;
  bool hasAudio=fixture;
  if(fixture){
   auto path=utf8(argv[2]);
   std::unique_ptr<const SherpaOnnxWave,decltype(asr.pSherpaOnnxFreeWave)>
       wave(asr.pSherpaOnnxReadWave(path.c_str()),asr.pSherpaOnnxFreeWave);
   if(!wave||!wave->samples||wave->num_samples<=0||wave->sample_rate<=0||wave->sample_rate>192000)
       throw std::runtime_error("fixture WAV unreadable or unsupported sample rate");
   sampleRate=wave->sample_rate;
   if(previewFixture){
    PreviewReporter preview;
    std::cout<<"READY\n"<<std::flush;
    for(int offset=0;offset<wave->num_samples;){
     const int count=(std::min)(sampleRate/10,wave->num_samples-offset);
     if(count<=0)throw std::runtime_error("preview fixture sample rate too low");
     if(sampleRate==wangshu::voice::SampleRate&&wave->num_samples<=wangshu::voice::MaxCaptureSamples)
      asr.acceptCapture(wave->samples+offset,count);
     else asr.accept(wave->samples+offset,count,sampleRate);
     preview.afterAudio(asr,count,sampleRate);
     offset+=count;
    }
   }else asr.accept(wave->samples,wave->num_samples,sampleRate);
  }else if(!recordingEnded()){
   wangshu::VoiceCaptureLease capture;
   const auto reserved=capture.tryAcquire();
   if(reserved==wangshu::VoiceCaptureLease::Result::Busy)
    throw std::runtime_error(wangshu::VoiceCaptureBusyMessage);
   if(reserved!=wangshu::VoiceCaptureLease::Result::Acquired)
    throw std::runtime_error("Unable to reserve the microphone for Wangshu");
   capture.holdUntilProcessExit();
   if(!recordingEnded())hasAudio=recordMicrophone(asr);
  }
  return publishFinalResult(asr,hasAudio,sampleRate,std::cout);
 }catch(const std::exception& e){std::cout<<"ERROR "<<e.what()<<"\n"<<std::flush;return 1;}catch(...){std::cout<<"ERROR local recognition failed\n"<<std::flush;return 1;}
}
