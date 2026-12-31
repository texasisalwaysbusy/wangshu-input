// Native TSF text service. No keyboard hook, SendInput, networking or surrounding-text history.
// Optional local learning retains only explicitly confirmed short candidate selections.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <msctf.h>
#include <inputscope.h>
#include <sapi.h>
#include <string>
#include <vector>
#include <filesystem>
#include <new>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <iterator>
#include <mutex>
#include <functional>
#include "../core/engine.h"
#include "voice_process.h"
#include "voice_capture_lease.h"
#include "voice_position.h"
#include "grapheme_backspace.h"
#include "editor_selection.h"
#include "clipboard_edit.h"
#include "clipboard_source.h"
#include "clipboard_store.h"
#include "numeric_candidates.h"
#include "phrase_associations.h"
#include "../core/mixed_composition.h"
#include "context_candidates.h"
#include "personal_store.h"
#include "learning_queue.h"
#include "tsf_extended.h"
#include "symbol_panel.h"
#include "prediction_task.h"
#ifdef WANGSHU_NEXT_WORD_DEV
#include "next_word_provider.h"
#endif

// Some SDK libraries omit the input-scope property defined by inputscope.h.
#ifdef _MSC_VER
extern "C" __declspec(selectany)
#endif
const GUID GUID_PROP_INPUTSCOPE={0x1713dd5a,0x68e7,0x4a5b,{0x9a,0xf6,0x59,0x2a,0x59,0x5c,0x77,0x8d}};
#ifdef __MINGW32__
const IID IID_ITfInputScope={0xfde1eaee,0x6924,0x4cdf,{0x91,0xe7,0xda,0x38,0xcf,0xf5,0x55,0x9d}};
#endif

static HINSTANCE moduleHandle;
static LONG objectCount=0,serverLocks=0;
static void retainLearningCallback(){InterlockedIncrement(&objectCount);}
static void releaseLearningCallback(){InterlockedDecrement(&objectCount);}
// Project-owned, stable identifiers; not identifiers of another input method.
const CLSID CLSID_Wangshu={0x2158928d,0x82f3,0x4d52,{0x91,0x4e,0xa8,0x3a,0x56,0xf9,0xc1,0x6d}};
const GUID PROFILE_Wangshu={0x297331cb,0x1972,0x4d66,{0xb7,0x3b,0xa7,0x64,0x4f,0x28,0x53,0x9d}};
static constexpr LANGID Chinese=MAKELANGID(LANG_CHINESE,SUBLANG_CHINESE_SIMPLIFIED);
static constexpr UINT VoiceMessage=WM_APP+31;
static constexpr UINT HostEditMessage=WM_APP+32;
static constexpr UINT ScopeRefreshMessage=WM_APP+33;
static constexpr UINT VoiceTimer=32;
static constexpr wchar_t VoiceStopPendingHint[]=L"本地录音停止请求已发出，尚未确认进程退出";
static constexpr UINT LearningTimer=33;
static constexpr UINT PredictionTimer=34;
static constexpr UINT PredictionReady=WM_APP+34;
static constexpr UINT VoiceUndoTimer=35;
static constexpr wchar_t VoiceUndoHint[]=L"语音已插入 · Ctrl+Shift+Z 撤销本次";
static constexpr wchar_t VoiceWriteUnconfirmedHint[]=L"写入结果待核对 · 请检查正文，按 Esc 关闭";
static constexpr wchar_t CursorPanelHint[]=L"← → 移动 · Home/End 首尾 · Enter 选择 · Esc 关闭";
static constexpr wchar_t SelectionPanelHint[]=L"← → 扩展选区 · Home/End 首尾 · Enter/Esc 收拢";
static constexpr UINT BatchDeleteTimer=36;
static constexpr wchar_t BatchConfirmHint[]=L"Ctrl+Shift+Enter 删除光标前全文 · Esc 取消";
static constexpr wchar_t BatchDeleteHint[]=L"松开退格键删除光标前全部文字 · Esc 取消";
static constexpr wchar_t BatchUndoHint[]=L"已批量删除 · Ctrl+Shift+Z 撤销本次";
static constexpr wchar_t UppercaseHint[]=L"下一字母大写 · Ctrl+Shift+U 取消";
static constexpr LPARAM PreviousKeyDown=0x40000000;
static constexpr wchar_t PredictionWindowClass[]=L"WangshuImePredictionDispatch";
static std::mutex predictionWindowGate;
static unsigned predictionWindowCount=0;

// No service, editor, text or candidate is sent to the window by a worker.
// A late worker may outlive the service. Revoke its target before destroying
// the hidden window, and check each numeric job ID on the owning thread.
struct PredictionMailbox {
    explicit PredictionMailbox(HWND target) : window(target) {}
    void notify(WPARAM job) {
        std::lock_guard<std::mutex> lock(gate);
        if (window) PostMessageW(window, PredictionReady, job, 0);
    }
    void revoke() {
        std::lock_guard<std::mutex> lock(gate);
        window = nullptr;
    }
private:
    std::mutex gate;
    HWND window;
};
template<class T> static void drop(T*& value){if(value){value->Release();value=nullptr;}}
template<class T> static auto retain(T* value){
    auto release=[](T* item){if(item)item->Release();};
    if(value)value->AddRef();
    return std::unique_ptr<T,decltype(release)>(value,release);
}
static std::wstring wide(const std::string& s){auto u=wangshu::utf16(s);return std::wstring(u.begin(),u.end());}
static std::string narrow(const std::wstring& s){return wangshu::utf8(std::u16string(s.begin(),s.end()));}
static std::wstring modulePath(){std::vector<wchar_t> p(32768);DWORD n=GetModuleFileNameW(moduleHandle,p.data(),static_cast<DWORD>(p.size()));return n&&n<p.size()?std::wstring(p.data(),n):L"";}
// Share only immutable built-in words inside this process; each service owns its composition and audio session.
static std::shared_ptr<const wangshu::Engine> sharedLexicon(const std::wstring& directory){static std::mutex gate;static std::weak_ptr<const wangshu::Engine> cached;static std::wstring cachedDirectory;std::lock_guard<std::mutex> lock(gate);if(directory==cachedDirectory)if(auto existing=cached.lock())return existing;auto fresh=std::make_shared<wangshu::Engine>();if(!fresh->load(narrow(directory)))return {};cachedDirectory=directory;cached=fresh;return fresh;}
static std::wstring guidString(REFGUID id){wchar_t s[40];StringFromGUID2(id,s,40);return s;}
enum class UnknownScope { Compatible, Reject };
static HRESULT inputScopeAllows(ITfContext* context,TfEditCookie cookie,ITfRange* range,bool personalized=false,bool* privateScope=nullptr,bool prediction=false,bool requireExplicitScope=false,
                               UnknownScope ambiguity=UnknownScope::Compatible){
    if(privateScope)*privateScope=false;
    if(!context||!range)return E_POINTER;
    // Missing legacy metadata is compatible. A failed existing query is not
    // permission for optional context capture or personal ranking/learning.
    // A query denial is unknown, not proof of an explicit PRIVATE scope.
    auto unknown=[&](HRESULT reason=E_FAIL){if(privateScope)*privateScope=true;return (personalized||ambiguity==UnknownScope::Reject)?(FAILED(reason)&&reason!=E_ACCESSDENIED?reason:E_FAIL):S_OK;};
    ITfReadOnlyProperty* property=nullptr;
    HRESULT h=context->GetAppProperty(GUID_PROP_INPUTSCOPE,&property);
    if(h==S_FALSE||h==E_NOTIMPL){drop(property);return requireExplicitScope?E_ACCESSDENIED:S_OK;}
    if(h!=S_OK||!property){drop(property);return unknown(h);}
    VARIANT value;VariantInit(&value);h=property->GetValue(cookie,range,&value);drop(property);
    if(h==S_FALSE&&value.vt==VT_EMPTY){
        // GetValue's empty result also covers mixed/partial ranges. Only the
        // collapsed caret is compatible default; selected text stays ambiguous.
        LONG relation=1;HRESULT collapsed=range->CompareStart(cookie,range,TF_ANCHOR_END,&relation);VariantClear(&value);
        return !requireExplicitScope && collapsed == S_OK && relation == 0
            ? S_OK : unknown(FAILED(collapsed) ? collapsed : E_FAIL);
    }
    if(h!=S_OK||value.vt!=VT_UNKNOWN||!value.punkVal){VariantClear(&value);return unknown(h);}
    ITfInputScope* scope=nullptr;h=value.punkVal->QueryInterface(IID_ITfInputScope,reinterpret_cast<void**>(&scope));VariantClear(&value);
    if(h!=S_OK||!scope){drop(scope);return unknown(h);}
    InputScope* scopes=nullptr;UINT count=0;h=scope->GetInputScopes(&scopes,&count);drop(scope);
    // Bound malformed provider output; do not dereference a successful null list.
    if(h!=S_OK||!scopes||!count||count>64){CoTaskMemFree(scopes);return unknown(h);}
    bool privateValue=false,secret=false,nonProse=false;
    for(UINT i=0;i<count;++i){
        const auto scope=scopes[i];
        bool protectedValue=scope==IS_PASSWORD||scope==IS_NUMERIC_PASSWORD||scope==IS_NUMERIC_PIN||scope==IS_ALPHANUMERIC_PIN||scope==IS_ALPHANUMERIC_PIN_SET;
        secret|=protectedValue;privateValue|=protectedValue||scope==IS_PRIVATE;
        nonProse|=scope==IS_URL||scope==IS_EMAIL_USERNAME||scope==IS_EMAIL_SMTPEMAILADDRESS||
            scope==IS_EMAILNAME_OR_ADDRESS||scope==IS_DIGITS||scope==IS_NUMBER||scope==IS_NUMBER_FULLWIDTH||
            (scope>=IS_TELEPHONE_FULLTELEPHONENUMBER&&scope<=IS_TELEPHONE_LOCALNUMBER);
    }
    CoTaskMemFree(scopes);if(privateScope)*privateScope=privateValue;
    return secret||(personalized&&privateValue)||(prediction&&nonProse)?E_ACCESSDENIED:S_OK;
}
// A public caret can share a document with protected or ambiguous runs.
// Validate each range about to transfer text, even after a partial read.
static HRESULT contextScope(ITfContext* context, TfEditCookie cookie, bool prediction,
                            ITfRange* span, bool requireExplicit = false) {
    auto selection = wangshu::voice_position::singleSelection(context, cookie);
    if (!selection) return E_FAIL;
    auto check = [&](ITfRange* range) {
        return inputScopeAllows(context, cookie, range, true, nullptr, prediction, requireExplicit);
    };
    const auto status = check(selection.get());
    selection.reset();
    if (status != S_OK || !span) return status;
    return check(span);
}

class VoiceGuard final:public ITfEditSession {
    LONG refs=1;ITfContext* context;bool prediction;
public:
    explicit VoiceGuard(ITfContext* c,bool forPrediction=false):context(c),prediction(forPrediction){c->AddRef();}
    ~VoiceGuard(){context->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_ITfEditSession)return E_NOINTERFACE;*out=static_cast<ITfEditSession*>(this);AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT check(TfEditCookie cookie, ITfRange* span) const {
        return contextScope(context, cookie, prediction, span);
    }
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override {
        return check(cookie, nullptr);
    }
};
// The edit cookie is usable only inside the synchronous callback. Disarm a
// retained session before returning to the key handler.
class SynchronousEditSession final:public ITfEditSession {
    LONG refs=1;
    std::function<HRESULT(TfEditCookie)> operation;
public:
    explicit SynchronousEditSession(std::function<HRESULT(TfEditCookie)> action):operation(std::move(action)){}
    void disarm(){operation={};}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown&&id!=IID_ITfEditSession)return E_NOINTERFACE;
        *out=this;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release()override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie)override{
        auto action=std::move(operation);
        disarm();
        if(!action)return E_ABORT;
        try{return action(cookie);}catch(...){return E_FAIL;}
    }
};
// Focus cleanup owns one specific old composition. It never replays raw text,
// changes selection, or consults whichever newer composition the service owns.
class EndCompositionSession final:public ITfEditSession {
    LONG refs=1;ITfComposition* owned;
public:
    explicit EndCompositionSession(ITfComposition* value):owned(value){owned->AddRef();}
    ~EndCompositionSession(){owned->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_ITfEditSession)return E_NOINTERFACE;*out=static_cast<ITfEditSession*>(this);AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override{return owned->EndComposition(cookie);}
};
class TextService;
struct CandidateProof {
    std::string input,voice,calculation,personalRevision,learningRevision,learningWord;size_t page=0;unsigned modes=0;
    wangshu::context_math::Kind calculationKind=wangshu::context_math::Kind::Value;
    bool association=false,builtin=false,personal=false,readable=false,ranking=false,rankingReadable=false,autoLearn=false,fuzzy=false,fuzzyShortcut=false;ITfContext* context=nullptr;unsigned long long epoch=0,voiceGeneration=0,calculationGeneration=0;
    std::uint64_t clipboardGeneration=0,popupGesture=0;
    std::uint16_t learnableRows = 0;
    bool personalBackup = false;
    std::string personalGeneration;
};
// A separately reference-counted snapshot may outlive its service in a host.
// detach() invalidates callbacks and releases editor references before deactivation.
class CandidateElement final:public ITfCandidateListUIElementBehavior {
    friend class TextService;
    LONG refs=1;TextService* owner;ITfContext* target=nullptr;
    std::vector<std::wstring> values;std::vector<UINT> pages{0};UINT selected=0;DWORD changed=0x3f;BOOL shown=FALSE;
    unsigned long long batch=0;
public:
    explicit CandidateElement(TextService* service):owner(service){InterlockedIncrement(&objectCount);}
    ~CandidateElement(){drop(target);InterlockedDecrement(&objectCount);}
    void detach(){owner=nullptr;shown=FALSE;drop(target);values.clear();pages={0};selected=0;changed=0x3f;}
    void snapshot(const std::vector<wangshu::Candidate>& items,ITfContext* context,unsigned long long generation){
        std::vector<std::wstring> fresh;for(const auto& item:items)fresh.push_back(wide(item.text));
        if(fresh!=values){values=std::move(fresh);selected=0;pages={0};changed|=0x3e;}
        if(target!=context){drop(target);target=context;if(target)target->AddRef();changed|=1;}
        batch=generation;
    }
    UINT selection()const{return selected;}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_ITfUIElement||id==IID_ITfCandidateListUIElement||id==IID_ITfCandidateListUIElementBehavior)*out=static_cast<ITfCandidateListUIElementBehavior*>(this);else return E_NOINTERFACE;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release()override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetDescription(BSTR* out)override{if(!out)return E_POINTER;*out=SysAllocString(L"望舒中文与数学候选");return *out?S_OK:E_OUTOFMEMORY;}
    HRESULT STDMETHODCALLTYPE GetGUID(GUID* out)override{if(!out)return E_POINTER;*out={0x3938a9ca,0x225d,0x43d3,{0x92,0x9b,0xa3,0xb2,0x46,0x01,0x5b,0x78}};return S_OK;}
    HRESULT STDMETHODCALLTYPE Show(BOOL value)override;
    HRESULT STDMETHODCALLTYPE IsShown(BOOL* out)override{if(!out)return E_POINTER;*out=shown;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetUpdatedFlags(DWORD* out)override{if(!out)return E_POINTER;*out=changed;changed=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** out)override{if(!out)return E_POINTER;*out=nullptr;return target?target->GetDocumentMgr(out):E_FAIL;}
    HRESULT STDMETHODCALLTYPE GetCount(UINT* out)override{if(!out)return E_POINTER;*out=static_cast<UINT>(values.size());return S_OK;}
    HRESULT STDMETHODCALLTYPE GetSelection(UINT* out)override{if(!out)return E_POINTER;*out=selected;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetString(UINT index,BSTR* out)override{if(!out)return E_POINTER;*out=nullptr;if(index>=values.size())return E_INVALIDARG;*out=SysAllocStringLen(values[index].data(),static_cast<UINT>(values[index].size()));return *out?S_OK:E_OUTOFMEMORY;}
    HRESULT STDMETHODCALLTYPE GetPageIndex(UINT* out,UINT capacity,UINT* count)override{if(!count||(!out&&capacity))return E_POINTER;*count=static_cast<UINT>(pages.size());if(capacity<pages.size())return S_FALSE;std::copy(pages.begin(),pages.end(),out);return S_OK;}
    HRESULT STDMETHODCALLTYPE SetPageIndex(UINT* indices,UINT count)override{if(!indices)return E_POINTER;if(!count||count>values.size()||indices[0]!=0)return E_INVALIDARG;for(UINT i=0;i<count;i++)if(indices[i]>=values.size()||(i&&indices[i]<=indices[i-1]))return E_INVALIDARG;try{pages.assign(indices,indices+count);changed|=0x30;return S_OK;}catch(...){return E_OUTOFMEMORY;}}
    HRESULT STDMETHODCALLTYPE GetCurrentPage(UINT* out)override{if(!out)return E_POINTER;*out=0;for(UINT i=1;i<pages.size();i++)if(pages[i]<=selected)*out=i;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetSelection(UINT index)override;
    HRESULT STDMETHODCALLTYPE Finalize()override;
    HRESULT STDMETHODCALLTYPE Abort()override;
};

struct SelectedPreedit {
    wangshu::voice_position::Range range;
    std::optional<std::wstring> original;
};

// Changes that belong to the edit request, including an asynchronous click.
// Selected text is never overwritten while building a local preedit.
struct KeyEditResult {
    bool dispatched = false;
    bool endSelection = false;
    std::shared_ptr<SelectedPreedit> staged;
    std::string consumed;
};

class EditSession final:public ITfEditSession {
    unsigned long long closingUndo=0;
    // An immediate callback can complete before RequestEditSession returns.
    // Keep its own outcome independent of the two host-supplied HRESULTs.
    bool requestOpen = true;
    HRESULT bodyResult = E_ABORT;
    KeyEditResult key;
    unsigned long long learningEpoch = 0;
    bool learnSelection = false;
    HRESULT finishText(HRESULT result);
    void deliver(HRESULT result);
    HRESULT finishSpeech(HRESULT result);
    LONG refs=1;TextService* service;ITfContext* context;std::wstring text;bool finish,notify,guarded,executed=false;unsigned long long expectedRevision,voiceGeneration=0,voiceEdits=0,statusRevision=0;bool speech=false;CandidateProof proof;
public:
    EditSession(TextService* s,ITfContext* c,std::wstring t,bool f,bool n,unsigned long long revision,const CandidateProof* candidate=nullptr);
    ~EditSession();
    void closeNotificationWindow();
    HRESULT resolveRequest(HRESULT outer, HRESULT reported, bool asynchronous);
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_ITfEditSession){*out=static_cast<ITfEditSession*>(this);AddRef();return S_OK;}return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override;
};

class CalculationSession final:public ITfEditSession {
 LONG refs=1;TextService* service;ITfContext* context;CandidateProof proof;std::string value;unsigned long long revision;bool executed=false;
public:
 CalculationSession(TextService*,ITfContext*,CandidateProof,std::string,unsigned long long);
 ~CalculationSession();
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_ITfEditSession)return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
 ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&refs);}
 ULONG STDMETHODCALLTYPE Release()override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
 HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie)override;
};
enum class LearningCommand {Pin,Unpin,Forget,Pause};
class TextService final:public ITfTextInputProcessorEx,public ITfKeyEventSink,public ITfThreadMgrEventSink,public ITfCompositionSink,public ITfTextEditSink,
        public ITfEditTransactionSink, public ITfStatusSink {
    friend struct TextServiceTestAccess;
    friend struct WindowsPersonalTestAccess;
    friend struct WindowsClipboardTestAccess;
    friend class EditSession;
    friend class CalculationSession;
    friend class CandidateElement;
    DWORD activationFlags=0;unsigned long long revision=0,pendingRevision=0;
    LONG refs=1;ITfThreadMgr* manager=nullptr;TfClientId client=0;DWORD sinkCookie=TF_INVALID_COOKIE;bool keysAdvised=false;
    ITfContext* composingContext=nullptr;ITfComposition* composition=nullptr;RECT caretBounds{};bool caretValid=false;
    HWND popup=nullptr;HFONT font=nullptr;std::shared_ptr<const wangshu::Engine> sharedEngine;bool loaded=false,chinese=true,math=false,listening=false,noLearn=false,learningWriteFailed=false,learningTimerActive=false,privateInput=false;
    VoiceProcess localVoice;std::string voiceReview,voiceRecovery;
    wangshu::VoiceCaptureLease sapiCaptureLease;
    wangshu::voice_format::Mode voiceFormat=wangshu::voice_format::Mode::Raw;
    struct VoiceUndo {
        std::shared_ptr<ITfContext> owner;
        wangshu::voice_position::Snapshot inserted;
        wangshu::clipboard_edit::Edit reverse;
        ULONGLONG expires;
        // A position inside the insertion can move even when a replacement
        // leaves both ends, all visible text and the caret unchanged.
        wangshu::voice_position::Range interior;
        size_t interiorOffset=0;
        // A loading or read-only interval can replace text while leaving
        // the same document, visible bytes and final selection in place.
        unsigned long long statusAtInsert=0;
        bool awaitingOwnEnd=false;
        bool requestConfirmed=false;
    };
    std::unique_ptr<VoiceUndo> voiceUndo;
    unsigned long long voiceUndoGeneration=0;
    struct InputKey {
        ITfContext* owner; // Identity only. Never dereferenced after the inquiry.
        LPARAM message;
        unsigned long long generation,epoch,edit,stamp,order;
        unsigned modifiers;
        bool reviewing,here,preedit,printable,ambiguous;
        bool claimed=false, released=false;
        LPARAM repeatMessage=0;
        unsigned long long repeatOrder=0;
        std::uint64_t clipboardGeneration=0;
    };
    std::optional<InputKey> pendingKeys[256];
    unsigned long long inputOrder=0;

    std::optional<InputKey>* inputSlot(WPARAM key) {
        return key<256?&pendingKeys[key]:nullptr;
    }
    void releaseInput(WPARAM key) {
        if(key==VK_ESCAPE&&batchEscapeClaim)batchEscapeClaim->released=true;
        // A late dispatch must still be consumed. Only a fresh inquiry
        // can give this physical key a new target after release.
        if(auto* slot=inputSlot(key);slot&&*slot){
            (*slot)->ambiguous=true;
            (*slot)->released=true;
        }
    }
    static unsigned keyModifiers() {
        return (shift()?1u:0u)|(ctrl()?2u:0u)|((GetKeyState(VK_MENU)&0x8000)?4u:0u)|
            ((GetKeyState(VK_CAPITAL)&1)?8u:0u);
    }
    InputKey inputAt(ITfContext* context,WPARAM key,LPARAM message) {
        const auto modifiers=keyModifiers();
        const bool printable=!(modifiers&6u)&&key!=VK_RETURN&&key!=VK_SPACE&&key!=VK_ESCAPE&&
            key!=VK_BACK&&key!=VK_PRIOR&&key!=VK_NEXT&&!(key>='0'&&key<='9');
        return {context,message,voiceGeneration,focusEpoch,backspaceEditRevision,revision,
                ++inputOrder,modifiers,!voiceReview.empty(),context&&context==voiceTarget,
                !buffer.empty(),printable,editNotificationDepth!=0};
    }
    bool staleInput(const InputKey& press,ITfContext* context,WPARAM key,LPARAM message,
                    bool dispatched=false) const {
        if(press.ambiguous||editNotificationDepth)return true;
        if((key==VK_RETURN||key==VK_SPACE)&&(press.reviewing||!voiceReview.empty())){
            if(!press.reviewing||voiceReview.empty()||!press.here||context!=voiceTarget||
               press.generation!=voiceGeneration||press.epoch!=focusEpoch||
               press.message!=message||(message&PreviousKeyDown))return true;
            // Another confirmation can be tested for the same review. A
            // preflight alone does not invalidate that speech generation.
            return press.claimed&&(press.modifiers!=keyModifiers()||press.edit!=backspaceEditRevision);
        }
        return press.claimed&&(press.owner!=context||press.message!=message||press.epoch!=focusEpoch||
            press.edit!=backspaceEditRevision||press.stamp+(dispatched?1:0)!=revision||
            press.preedit!=!buffer.empty()||press.modifiers!=keyModifiers()||
            press.generation!=voiceGeneration);
    }

    // A later inquiry alone can invalidate the prediction request without
    // changing the text. Only carry a queued key across an actual edit when
    // the earlier claimed key completed in this same typing sequence.
    void advanceTyping(const InputKey& press,bool edited) {
        if(press.ambiguous||press.reviewing||editNotificationDepth||press.stamp+1!=revision||
           press.epoch!=focusEpoch||press.edit!=backspaceEditRevision||
           press.generation!=voiceGeneration||(edited&&!press.claimed))return;
        for(auto& next:pendingKeys){
            if(!next||!next->claimed||next->ambiguous||next->reviewing||next->clipboardGeneration||
               next->owner!=press.owner||
               next->epoch!=press.epoch||next->edit!=press.edit||next->stamp!=press.stamp||
               next->generation!=press.generation||next->preedit!=press.preedit)continue;
            // Caps Lock may differ between adjacent keys. staleInput still
            // checks all modifiers for each individual inquiry and dispatch.
            if(edited&&(next->order<=press.order||((next->modifiers^press.modifiers)&~8u)||
                       (press.modifiers&6u)||(!press.printable&&!next->printable)))continue;
            next->stamp=revision;
            if(edited)next->preedit=!buffer.empty();
        }
    }
    struct VoiceUndoClaim {
        LPARAM message;
        unsigned long long generation, transaction;
        bool confirmedAtInquiry;
    };
    std::optional<VoiceUndoClaim> voiceUndoClaim;
    bool voiceUndoKeyDown=false;
    struct UppercaseLatch {
        std::shared_ptr<ITfContext> owner;
        unsigned long long epoch;
        bool directEnglish;
    };
    struct UppercaseKey {
        WPARAM key;
        LPARAM message;
        std::shared_ptr<const UppercaseLatch> latch;
        std::optional<wangshu::voice_position::Snapshot> position;
        std::string input;
        wchar_t letter=0;
    };
    std::shared_ptr<const UppercaseLatch> uppercaseLatch;
    std::optional<UppercaseKey> uppercaseClaim;
    std::shared_ptr<const wangshu::voice_position::Snapshot> voicePosition;unsigned long long voiceGeneration=0;bool voiceLastStopPreserved=false;
    bool voicePositionEdited=false;
    bool voiceWriteStarted=false;
    unsigned long long hostEditRevision=0;
    unsigned long long backspaceEditRevision=0;
    unsigned editNotificationDepth=0;
    ITfContext* notifyingEditContext = nullptr; // Borrowed only during OnEndEdit.
    bool voiceStopInProgress=false,voiceSapiStarting=false;
    bool calculationAssociation=false;std::string associationPersonalRevision,associationLearningRevision;
    std::string calculation;wangshu::context_math::Kind calculationKind=wangshu::context_math::Kind::Value;std::shared_ptr<const wangshu::voice_position::Snapshot> calculationPosition;ITfContext* calculationTarget=nullptr;unsigned long long calculationGeneration=0;
    enum class PredictionStage { Base, WaitingForModel, Model };
    struct PredictionRequest {
        std::shared_ptr<ITfContext> target;
        std::shared_ptr<const wangshu::voice_position::Snapshot> position;
        std::string settings;
        unsigned long long generation, revision, epoch;
        std::chrono::steady_clock::time_point due;
        unsigned long long expires;
        unsigned modes;
        bool english, numericPanel;
        std::string before, after;
        PredictionStage stage=PredictionStage::Base;
        // Leave room for a coarse first timer tick. The 48 ms eligibility
        // check below still precedes every editor read and worker launch.
        UINT period=40;
        WPARAM wakeId=0;
    };
    std::shared_ptr<PredictionRequest> predictionRequest;
    std::shared_ptr<wangshu::PredictionTask> predictionWork;
    std::shared_ptr<wangshu::PredictionTask> predictionEnhancement;
    wangshu::PredictionTask::Provider predictionProvider;
    std::shared_ptr<wangshu::PredictionTask> predictionPreparation;
    std::vector<wangshu::Candidate> builtinCandidates;
    unsigned long long paintedPredictionGeneration=0;
    struct PopupPress {
        HWND window;
        size_t row;
        unsigned long long batch,focus,revision,voice,prediction,clipboard;
    };
    std::optional<PopupPress> popupPress;
    unsigned long long paintedBatch=0;
    std::uint64_t popupGesture=0;
    void cancelPopupPress(){
        popupPress.reset();
        ++popupGesture;
    }
    bool currentGesture(std::uint64_t gesture)const{
        // Keyboard and host-owned candidate actions have no mouse gesture.
        return !gesture||gesture==popupGesture;
    }
    HWND predictionWindow=nullptr;
    std::shared_ptr<PredictionMailbox> predictionMailbox;
    bool pollingPrediction=false;
    struct HostEdit {
        unsigned long long revision, focus, generation;
        bool cursorMovement;
        std::shared_ptr<const wangshu::voice_position::Snapshot> expectedAfter;
    };
    std::optional<HostEdit> pendingHostEdit;
    ITfSource* textEditSource=nullptr;
    ITfContext* textEditContext=nullptr;
    DWORD textEditCookie=TF_INVALID_COOKIE;
    DWORD transactionCookie = TF_INVALID_COOKIE;
    DWORD statusCookie = TF_INVALID_COOKIE;
    // A host can start delivering notifications before it returns the
    // subscription cookie. Track that interval separately for each sink.
    std::optional<unsigned long long> advisingTransaction, advisingStatus;
    unsigned long long batchStatusRevision = 0;
    unsigned long long rejectedStatusQueries = 0;
    unsigned long long rejectedKeyEdits = 0;
    // There is no second editable caret while this host is applying SetText.
    // A request can remain queued for a long time, so fence only the actual
    // write through caret placement, never the wait for an edit cookie.
    struct Committing {
        Committing*& active;
        Committing* previous;
        ITfContext* owner;
        unsigned long long epoch;
        Committing(Committing*& slot, ITfContext* source, unsigned long long focus)
            : active(slot), previous(slot), owner(source), epoch(focus) { active = this; }
        ~Committing() { active = previous; }
    };
    Committing* committing = nullptr;
    std::optional<unsigned long long> interruptedKey;
    unsigned long long learningScopeEpoch = 0;
    unsigned learningConfirmations = 0;
    struct LearningWindow {
        unsigned* depth;
        LearningWindow(unsigned& active, bool observe) : depth(observe ? &active : nullptr) {
            if (depth) ++*depth;
        }
        ~LearningWindow() { if (depth) --*depth; }
    };
    unsigned long long transactionRevision = 0;
    bool lastBoundaryStarted = false;

    // RequestEditSession can deliver the enclosing transaction's start
    // before our callback. A complete extra transaction, or an end alone,
    // cannot belong to this entry. Never use this to grant a write lock.
    bool transactionEntryValid(unsigned long long requested) const {
        return transactionRevision == requested ||
            (transactionRevision == requested + 1 && lastBoundaryStarted);
    }

    // A boundary is allowed on return only to close that same start.
    bool transactionReturnValid(unsigned long long requested, unsigned long long entered) const {
        return transactionRevision == entered ||
            (entered == requested + 1 && transactionRevision == entered + 1 && !lastBoundaryStarted);
    }

    unsigned long long textEditBinding=0;
    bool textEditFocus=false;
    struct BackspaceClaim {
        std::shared_ptr<ITfContext> owner;
        wangshu::grapheme_backspace::Plan plan;
        unsigned long long revision, epoch, editRevision;
        LPARAM message;
    };
    std::unique_ptr<BackspaceClaim> backspaceClaim;
    bool expiredBackspaceClaim=false;
    bool releasedBackspace=false;

    // The prepared range is local while TSF is inside either callback. A
    // nested inquiry for that press must not prepare a replacement range.
    struct ActiveBackspace {
        ActiveBackspace*& current;
        ITfContext* owner;
        LPARAM message;
        bool cancelled=false, released=false;
        ActiveBackspace(ActiveBackspace*& slot,ITfContext* context,LPARAM value)
            :current(slot),owner(context),message(value){current=this;}
        ~ActiveBackspace(){current=nullptr;}
        ActiveBackspace(const ActiveBackspace&)=delete;
        ActiveBackspace& operator=(const ActiveBackspace&)=delete;
    };
    ActiveBackspace* activeBackspace=nullptr;
    void releaseBackspace(){
        if(activeBackspace){
            activeBackspace->cancelled=true;
            activeBackspace->released=true;
        }
        expireBackspace();
        releasedBackspace=expiredBackspaceClaim;
    }
    struct EditorPanel {
        std::shared_ptr<ITfContext> owner;
        wangshu::editor_selection::Snapshot expected;
        bool selecting;
    };
    struct EditorKeyClaim {
        ITfContext* owner;
        WPARAM key;
        LPARAM message;
        unsigned long long stamp, epoch;
        bool opening, dispatched=false;
    };
    std::shared_ptr<EditorPanel> editorPanel;
    std::optional<EditorKeyClaim> editorKeyClaim;
    struct BatchDelete {
        std::shared_ptr<ITfContext> owner;
        wangshu::voice_position::Snapshot expected;
        std::optional<wangshu::clipboard_edit::Edit> undo;
        unsigned long long stamp, epoch, expires, observedEdit, notifications, statusRevision, transaction;
        bool prompt=false;
        bool releasedBeforePrompt=false;
        bool confirmSeparately=false;
        bool awaitingWriteEnd=false;
        bool waitForZUp=false;
    };
    std::shared_ptr<BatchDelete> batchDelete;
    unsigned long long batchGeneration=0;
    struct BatchKeyClaim {
        LPARAM message;
        std::weak_ptr<BatchDelete> operation;
        bool released = false;
    };
    std::optional<BatchKeyClaim> batchUndoClaim, batchConfirmClaim, batchEscapeClaim;
    std::weak_ptr<BatchDelete> checkingBatch, writingBatch;
    unsigned pendingBatchReleases=0;
    std::optional<LPARAM> batchBackClaim, releasedBatchBackClaim;
    bool batchBackDown=false, batchUndoDown=false;
    struct ClipboardPanel {
        std::shared_ptr<ITfContext> owner;
        wangshu::voice_position::Snapshot expected;
        wangshu::ClipboardHistory history;
        std::optional<wangshu::ClipboardItem> splitEntry;
        wangshu::clipboard_edit::SplitSelection split;
        std::uint64_t generation=0,epoch=0,observedEdit=0;
        size_t page=0;
    };
    std::shared_ptr<wangshu::ClipboardStore> clipboardStore;
    std::shared_ptr<ClipboardPanel> clipboardPanel;
    std::uint64_t clipboardGeneration=0;
    bool clipboardListening=false;
    DWORD clipboardSequence=0;
    bool clipboardState(ITfContext* context,std::uint64_t epoch) const;
    bool clipboardContext(ITfContext* context,std::uint64_t epoch);
    bool clipboardCurrent(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation);
    HRESULT clipboardScope(ITfContext* context, TfEditCookie cookie, bool requireExplicit=false,
                           ITfRange* span=nullptr);
    bool verifyClipboard(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation);
    void startClipboard(ITfContext* context);
    void clearClipboard() noexcept;
    void publishClipboard(const std::shared_ptr<ClipboardPanel>& panel);
    void clipboardCandidates();
    bool selectClipboard(const CandidateProof& expected,size_t index);
    bool applyClipboard(const std::shared_ptr<ClipboardPanel>& panel,std::uint64_t generation,
                        const wangshu::ClipboardItem& item,const wangshu::clipboard_edit::Edit& edit,bool& attempted,
                        std::uint64_t gesture);
    void syncClipboardListener() noexcept;
    void clipboardChanged() noexcept;
    static bool clipboardKey(WPARAM key);
    void clipboardKeyDown(const std::shared_ptr<ClipboardPanel>& panel,WPARAM key);
    ITfUIElementMgr* uiManager=nullptr;CandidateElement* uiCandidates=nullptr;DWORD uiId=TF_INVALID_COOKIE;bool hostShowsOwnUI=true,notifyingUI=false;
    std::unique_ptr<wangshu::WindowsPersonalStore> personalStore;
    std::shared_ptr<wangshu::ConfirmedLearningQueue> learningQueue;unsigned long long seenLearningFailure=0,seenLearningCancelled=0,seenSourceChange=0;
    CandidateProof displayed;ITfContext* candidateContext=nullptr;unsigned long long focusEpoch=0,candidateBatch=0;
    std::shared_ptr<SelectedPreedit> selectedPreedit;
    struct PreeditOwner {
        ITfContext* context = nullptr;
        unsigned long long epoch = 0, edit = 0;
    };
    PreeditOwner preeditRequest;
    struct PreeditRequest {
        PreeditOwner& active;
        const PreeditOwner previous;
        PreeditRequest(PreeditOwner& slot, ITfContext* target, unsigned long long generation,
                       unsigned long long edit)
            : active(slot), previous(slot) { active = {target, generation, edit}; }
        ~PreeditRequest() { active = previous; }
        PreeditRequest(const PreeditRequest&) = delete;
        PreeditRequest& operator=(const PreeditRequest&) = delete;
    };
    std::wstring compositionText; // Last accepted preedit, scoped to composingContext.
    std::string buffer;size_t page=0;std::vector<wangshu::Candidate> candidates;std::wstring status;
    ISpRecognizer* recognizer=nullptr;ISpRecoContext* recoContext=nullptr;ISpRecoGrammar* grammar=nullptr;ITfContext* voiceTarget=nullptr;
    const wangshu::Engine& dictionary()const{static const wangshu::Engine empty;return sharedEngine?*sharedEngine:empty;}
    static constexpr size_t PinyinPageSize = 9;
    static constexpr size_t QuickFuzzyPage=static_cast<size_t>(-1);
    std::vector<wangshu::Candidate> pinyinPage(const std::string& input,size_t requested,
            const wangshu::PersonalData& personal,const wangshu::LearningData& learning,CandidateProof* proof){
        constexpr size_t PageSize = PinyinPageSize, MaxScanPages = 16;
        const auto now=wangshu::WindowsPersonalStore::learningNow();
        auto exact=[&](size_t index){return learning.lookup(dictionary(),personal,input,index,now);};
        const bool quick=requested==QuickFuzzyPage;
        auto current=quick?std::vector<wangshu::Candidate>{}:exact(requested);
        if (proof && proof->autoLearn && !current.empty()) {
            // Bind each exact row while it is built. A displayed label may
            // change independently of a word's eligibility for learning.
            try {
                const auto key = wangshu::PersonalData::key(input);
                const auto rankKey = wangshu::LearningData::candidateKey(input);
                for (size_t i = 0; i < current.size() && i < PageSize; ++i) {
                    const auto& text = current[i].text;
                    const bool shortcut = std::any_of(personal.phrases.begin(), personal.phrases.end(),
                        [&](const auto& p) { return p.shortcut == key && p.text == text; });
                    if (shortcut) {
                        const bool word = std::any_of(personal.words.begin(), personal.words.end(),
                            [&](const auto& w) { return w.pinyin == key && w.text == text; });
                        const bool ranked = std::any_of(learning.entries.begin(), learning.entries.end(),
                            [&](const auto& e) {
                                return e.key == rankKey && e.text == text &&
                                       (e.pinned || wangshu::LearningData::effective(e, now));
                            });
                        if (!word && !ranked) continue;
                    }
                    proof->learnableRows |= static_cast<std::uint16_t>(1u << i);
                }
            } catch (...) {
                proof->autoLearn = false;
                proof->learnableRows = 0;
            }
        }
        const bool fuzzyEnabled=chinese&&!math&&learning.fuzzyMask!=0;
        if(proof)proof->fuzzyShortcut=fuzzyEnabled;
        if(!fuzzyEnabled||(!quick&&(!current.empty()||requested>MaxScanPages)))return current;
        const auto variants=wangshu::fuzzy_pinyin::variants(input,learning.fuzzyMask);
        if(variants.empty())return current;
        std::set<std::string> seen;
        size_t skip=0;
        if(quick){
            for(const auto& word:exact(0))seen.insert(word.text);
        }else{
            size_t firstFuzzy=0;
            for(size_t i=0;i<requested;++i){
                auto prior=exact(i);
                if(prior.empty())break;
                for(const auto& word:prior)seen.insert(word.text);
                firstFuzzy=i+1;
                if(prior.size()<PageSize)break;
            }
            skip=(requested-firstFuzzy)*PageSize;
        }
        size_t accepted=0;
        for(const auto& key:variants){
            const auto normalized=wangshu::LearningData::candidateKey(key);
            size_t variantCount=0;
            auto append=[&](const std::string& word,int score){
                if(!seen.insert(word).second)return;
                ++variantCount;
                if(accepted++>=skip)current.push_back({word,"模糊 · "+key,score});
            };
            for(const auto& term:personal.words){
                if(term.pinyin==normalized)append(term.text,0);
                if(variantCount>=PageSize||current.size()>=PageSize)break;
            }
            if(variantCount<PageSize&&current.size()<PageSize){
                for(const auto& word:dictionary().lookupFuzzyVariant(key)){
                    append(word.text,word.score);
                    if(variantCount>=PageSize||current.size()>=PageSize)break;
                }
            }
            if(current.size()>=PageSize)break;
        }
        if(proof&&!current.empty()){proof->fuzzy=true;proof->autoLearn=false;}
        return current;
    }
    std::vector<wangshu::Candidate> personalLookup(const std::string& input,size_t candidatePage=0,CandidateProof* proof=nullptr){
        if(input==wangshu::symbol_panel::Favorites){
            if(privateInput||noLearn||(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_CONSOLE)))return {};
            try{
                if(!personalStore)personalStore=std::make_unique<wangshu::WindowsPersonalStore>();
                auto saved=personalStore->read();
                if(saved.fromBackup)return {};
                if(proof){proof->personal=true;proof->readable=true;proof->personalRevision=saved.revision;}
                return wangshu::symbol_panel::favoritePage(saved.data.favorites,candidatePage);
            }catch(const std::exception&){
                if(status.empty())status=L"收藏暂不可读，请打开本地个人数据";
                return {};
            }
        }
        if(wangshu::symbol_panel::active(input))
            return candidatePage==QuickFuzzyPage?std::vector<wangshu::Candidate>{}:wangshu::symbol_panel::lookup(dictionary(),input,candidatePage);
        if(input.empty()||input[0]=='\\'||input.find('`')!=std::string::npos||privateInput||(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_CONSOLE))){
            if(candidatePage==QuickFuzzyPage)return {};
            return dictionary().lookup(input,9,candidatePage);
        }
        if(proof)proof->personal=true;
        wangshu::PersonalSnapshot snapshot;
        try {
            if (!personalStore) personalStore = std::make_unique<wangshu::WindowsPersonalStore>();
            snapshot = personalStore->read();
            if (proof) {
                proof->readable = true;
                proof->personalRevision = snapshot.revision;
                proof->personalGeneration = snapshot.generation;
                proof->personalBackup = snapshot.fromBackup;
            }
            if (snapshot.fromBackup && status.empty())
                status = L"个人词库正在使用有效备份，请在本地管理程序确认恢复";
        } catch (...) {
            if (status.empty()) status = L"个人词库暂不可读，文件保留，内置候选仍可用";
            if (candidatePage == QuickFuzzyPage) return {};
            return dictionary().lookup(input, PinyinPageSize, candidatePage);
        }
        if (proof) proof->ranking = true;
        try {
            auto weights = personalStore->readLearningFresh();
            if (proof) {
                proof->rankingReadable = true;
                proof->learningRevision = weights.revision;
                proof->autoLearn = weights.data.enabled && !noLearn && !weights.fromBackup &&
                    !snapshot.fromBackup && !snapshot.generation.empty();
            }
            if (weights.fromBackup) {
                // An old ranking may still contain a deliberately forgotten word.
                weights.data.entries.clear();
                if (status.empty()) status = L"个人排序待确认恢复，暂不使用备份排序或自动学习";
            }
            return pinyinPage(input, candidatePage, snapshot.data, weights.data, proof);
        } catch (...) {
            if (proof) proof->autoLearn = false;
            if (status.empty()) status = L"个人排序不可读，未重置，原词库仍可用";
            if (candidatePage == QuickFuzzyPage) return {};
            return snapshot.data.lookup(dictionary(), input, candidatePage);
        }
    }
    unsigned candidateModes()const{return activationFlags^(chinese?0x10000000u:0)^(math?0x20000000u:0)^(noLearn?0x40000000u:0)^(privateInput?0x08000000u:0);}
    void captureCandidates(){
        ++candidateBatch;
        if(localVoice.active()){
            candidates.clear();
            displayed=CandidateProof{};
            drop(candidateContext);
            return;
        }
        if(clipboardPanel){clipboardCandidates();return;}
        displayed=CandidateProof{};displayed.input=buffer;displayed.voice=voiceReview;displayed.page=page;displayed.modes=candidateModes();displayed.epoch=focusEpoch;displayed.voiceGeneration=voiceGeneration;displayed.calculation=calculation;displayed.calculationGeneration=calculationGeneration;displayed.calculationKind=calculationKind;
        if(calculationAssociation){displayed.association=true;displayed.personal=true;displayed.readable=true;displayed.ranking=true;displayed.rankingReadable=true;displayed.personalRevision=associationPersonalRevision;displayed.learningRevision=associationLearningRevision;}
        if(!builtinCandidates.empty()){
            displayed.builtin=true;displayed.ranking=true;displayed.rankingReadable=true;displayed.learningRevision=associationLearningRevision;
        }
        if(voiceWriteStarted)candidates.clear();
        else if(!voiceReview.empty())candidates={{voiceReview,"语音待核对"}};
        else if(displayed.builtin)candidates=builtinCandidates;
        else if(!calculation.empty())candidates={{calculation,calculationAssociation?"常用语联想":calculationKind==wangshu::context_math::Kind::Substitution?"计算 · 代入":"计算 · 精确结果"}};
        else{
            candidates=personalLookup(buffer,page,&displayed);
            if(page==QuickFuzzyPage&&candidates.empty()){
                page=0;
                captureCandidates();
                return;
            }
        }
        ITfContext* next=composingContext?composingContext:!voiceReview.empty()?voiceTarget:!calculation.empty()?calculationTarget:nullptr;if(next)next->AddRef();else next=focused();drop(candidateContext);candidateContext=next;displayed.context=next;
    }
    // Read both live sources again after host callbacks. Neither a recovered
    // file nor an unchanged timestamp establishes permission to use a phrase.
    bool phrasesEnabled(const wangshu::PredictionSwitches& flags) const {
        return flags.phrases && (!math || flags.numeric);
    }
    bool phraseSourceCurrent(const std::string& personal, const std::string& learning) const {
        if (!personalStore || noLearn || privateInput || personal.empty() || learning.empty()) return false;
        try {
            const auto phrases = personalStore->readFresh();
            if (phrases.fromBackup || phrases.revision != personal) return false;
            const auto settings = personalStore->readPredictionSettings();
            return phrasesEnabled(settings.flags) && settings.revision == learning;
        } catch (...) { return false; }
    }
    // This final check performs no editor calls. A host is allowed to run
    // callbacks after an earlier settings check and before the write.
    bool predictionSourceCurrent(const CandidateProof& proof) const {
        if (!proof.builtin && !proof.association) return true;
        if (!personalStore || noLearn || privateInput || !proof.rankingReadable) return false;
        if (proof.association)
            return !proof.builtin && proof.readable && calculationAssociation &&
                   phraseSourceCurrent(proof.personalRevision, proof.learningRevision);
        try {
            const auto settings = personalStore->readPredictionSettings();
            return settings.revision == proof.learningRevision && settings.flags.enabled(math);
        } catch (...) { return false; }
    }
    bool validCandidate(ITfContext* context, const CandidateProof& proof, bool strictStatus = false) {
        if(localVoice.active())return false;
        if(proof.clipboardGeneration)
            return clipboardPanel&&context==proof.context&&clipboardCurrent(clipboardPanel,proof.clipboardGeneration);
        if(proof.association&&(noLearn||privateInput||!calculationAssociation))return false;
        if(proof.builtin&&(noLearn||privateInput||builtinCandidates.empty()))return false;
        if(!manager||!loaded||!context||context!=proof.context||focusEpoch!=proof.epoch||buffer!=proof.input||voiceReview!=proof.voice||calculation!=proof.calculation||(!proof.calculation.empty()&&(calculationGeneration!=proof.calculationGeneration||calculationKind!=proof.calculationKind))||(!proof.voice.empty()&&voiceGeneration!=proof.voiceGeneration)||page!=proof.page||candidateModes()!=proof.modes||
                disabled(context, strictStatus ? StatusCheck::RequireSuccess : StatusCheck::Usual))return false;
        ITfContext* current=focused();bool scope=current?current==context:composingContext==context||voiceTarget==context;drop(current);if(!scope)return false;
        if (proof.builtin || proof.association) return predictionSourceCurrent(proof);
        return personalSourcesCurrent(proof);
    }
    // Never call into the editor from the final source check. A missing
    // optional store must not invalidate an unchanged built-in fallback.
    bool personalSourcesCurrent(const CandidateProof& proof) {
        if (proof.personal) {
            if (privateInput || (proof.modes != candidateModes())) return false;
            try {
                if (!personalStore) personalStore = std::make_unique<wangshu::WindowsPersonalStore>();
                const auto now = personalStore->readFresh();
                if (!proof.readable || now.revision != proof.personalRevision ||
                        now.fromBackup != proof.personalBackup ||
                        (!proof.personalGeneration.empty() && now.generation != proof.personalGeneration))
                    return false;
            } catch (...) {
                if (proof.readable) return false;
            }
        }
        if (proof.ranking) {
            try {
                if (!personalStore) return false;
                auto now = personalStore->readLearningFresh();
                if (!proof.rankingReadable || now.revision != proof.learningRevision) return false;
            } catch (...) {
                if (proof.rankingReadable) return false;
            }
        }
        return true;
    }
    bool sameCompositionRange(ITfContext* context,TfEditCookie cookie,ITfRange* range,const std::wstring& expected,size_t maximum=128){
        // An explicit private field permits local composition without learning.
        // A failed query on an existing range cannot prove it is still ours.
        if(!range||maximum>256||expected.size()>maximum||
           inputScopeAllows(context,cookie,range,false,nullptr,false,false,UnknownScope::Reject)!=S_OK)return false;
        WCHAR text[257]{};ULONG count=0;HRESULT h=range->GetText(cookie,0,text,static_cast<ULONG>(expected.size()+1),&count);
        if (h != S_OK || count != expected.size() || !std::equal(expected.begin(), expected.end(), text))
            return false;
        // Context/composition identity does not imply that this remains the user's
        // insertion point. Never overwrite it after a caret/selection or text edit.
        auto selected = wangshu::voice_position::singleSelection(context, cookie);
        LONG start = 1, end = 1;
        return selected && selected->CompareStart(cookie, range, TF_ANCHOR_END, &start) == S_OK &&
            start == 0 && selected->CompareEnd(cookie, range, TF_ANCHOR_END, &end) == S_OK && end == 0;
    }
    static std::string compositionInput(const std::string& input) {
        if(wangshu::symbol_panel::searching(input))return std::string(wangshu::symbol_panel::SearchPrefix);
        return wangshu::mixed::raw(input);
    }
    bool sameCandidateComposition(ITfContext* context,TfEditCookie cookie,const CandidateProof& proof){
        if(proof.input.empty())return true;
        if(composingContext!=context)return false;
        if(auto selected=selectedPreedit)
            return compositionText==wide(compositionInput(proof.input))&&
                selectedPreeditMatches(context,cookie,selected->range.get(),selected);
        if(!composition)return false;
        auto release=[](ITfRange* value){if(value)value->Release();};
        ITfRange* raw=nullptr;HRESULT h=composition->GetRange(&raw);std::unique_ptr<ITfRange,decltype(release)> range(raw,release);
        return h == S_OK && sameCompositionRange(context, cookie, range.get(), wide(compositionInput(proof.input)));
    }
    static bool sameSelectionBounds(TfEditCookie cookie,ITfRange* range,ITfRange* expected){
        LONG start=1,end=1;
        return range->CompareStart(cookie, expected, TF_ANCHOR_START, &start) == S_OK && start == 0 &&
            range->CompareEnd(cookie, expected, TF_ANCHOR_END, &end) == S_OK && end == 0;
    }
    static wangshu::voice_position::Range currentSelection(ITfContext* context,TfEditCookie cookie){
        return wangshu::voice_position::singleSelection(context, cookie);
    }
    static bool currentSelectionMatches(ITfContext* context,TfEditCookie cookie,ITfRange* expected){
        auto current=currentSelection(context,cookie);
        return current&&sameSelectionBounds(cookie,current.get(),expected);
    }
    // A synchronous host callback can replace the top context before forwarding
    // its focus notification. An activated service needs the actual top.
    bool editTargetCurrent(ITfContext* context) {
        if (!manager) return false;
        ITfDocumentMgr* document = nullptr;
        ITfContext* top = nullptr;
        const auto focus = manager->GetFocus(&document);
        const auto result = focus == S_OK && document ? document->GetTop(&top) : E_FAIL;
        const bool current = result == S_OK && top == context;
        drop(top);
        drop(document);
        return current;
    }
    // SetText can leave the original selection in place or advance it to
    // the inserted text's end. Never reset a third, independently chosen range.
    static bool acceptsPlacement(ITfContext* context, TfEditCookie cookie, ITfRange* before,
                                 ITfRange* end, bool wasPrivate) {
        bool nowPrivate = false;
        if (!before || inputScopeAllows(context, cookie, end, false, &nowPrivate, false, false,
                                        UnknownScope::Reject) != S_OK || wasPrivate != nowPrivate)
            return false;
        auto current = currentSelection(context, cookie);
        LONG start = 1, stop = 1;
        if (!current || current->CompareStart(cookie, before, TF_ANCHOR_START, &start) != S_OK ||
                current->CompareEnd(cookie, before, TF_ANCHOR_END, &stop) != S_OK)
            return false;
        return (!start && !stop) || sameSelectionBounds(cookie, current.get(), end);
    }
    template<class Current>
    static bool readSelectedDraft(ITfContext* context,TfEditCookie cookie,ITfRange* range,
                                  std::wstring& actual,const Current& current){
        // The policy of the remaining range can change after any partial transfer.
        auto allowed=[&](ITfRange* span){
            return current()&&inputScopeAllows(context,cookie,span,true)==S_OK&&current();
        };
        return current()&&wangshu::voice_position::readChecked(cookie,range,actual,false,allowed)==S_OK&&current();
    }
    bool selectedPreeditMatches(ITfContext* context,TfEditCookie cookie,ITfRange* target,
                                const std::shared_ptr<SelectedPreedit>& selected){
        const auto stamp=revision,epoch=focusEpoch;
        const auto edit=hostEditRevision,notice=backspaceEditRevision;
        const auto status=batchStatusRevision,transaction=transactionRevision;
        const auto current=[&]{
            return !privateInput&&!editNotificationDepth&&edit==hostEditRevision&&
                notice==backspaceEditRevision&&status==batchStatusRevision&&
                transaction==transactionRevision&&revision==stamp&&focusEpoch==epoch&&
                selectedPreedit==selected&&composingContext==context;
        };
        if(!selected->original||!current()||
                !sameSelectionBounds(cookie,target,selected->range.get())||
                FAILED(inputScopeAllows(context,cookie,target,true))||!current())return false;
        std::wstring actual;
        if(!readSelectedDraft(context,cookie,target,actual,current)||actual!=*selected->original||
                FAILED(inputScopeAllows(context,cookie,target,true))||
                !currentSelectionMatches(context,cookie,target))return false;
        auto* top=focused();
        const bool stillFocused=top==context;
        drop(top);
        // Scope, selection and focus queries can reenter the host after the
        // first text read. Verify the same range again before using it.
        if(!stillFocused||!current()||FAILED(inputScopeAllows(context,cookie,target,true))||
                !currentSelectionMatches(context,cookie,target)||!current())return false;
        return readSelectedDraft(context,cookie,target,actual,current)&&
            actual==*selected->original&&currentSelectionMatches(context,cookie,target)&&current();
    }
    // Selection preedit has not modified the document. Once the original
    // selection is no longer proven, discard only this local operation.
    void retireSelectedPreedit(ITfContext* context, std::shared_ptr<SelectedPreedit> prior){
        if(!prior||prior!=selectedPreedit||composingContext!=context)return;
        auto* owner=std::exchange(composingContext,nullptr);
        auto* candidate=std::exchange(candidateContext,nullptr);
        selectedPreedit.reset();
        compositionText.clear();
        buffer.clear();
        page=0;
        ++revision;
        pendingRevision=0;
        status.clear();
        ++candidateBatch;
        candidates.clear();
        displayed=CandidateProof{};
        // Disconnect the old UI immediately. End its registration after
        // notification delivery, before publishing any subsequent candidate.
        if(uiCandidates)uiCandidates->detach();
        if(textEditAllowed())postScopeRefresh();
        drop(candidate);
        drop(owner);
    }
    void clearSelectedPreedit(){
        if(!selectedPreedit)return;
        auto old = std::move(selectedPreedit);
        auto* owner = std::exchange(composingContext, nullptr);
        compositionText.clear();
        drop(owner);
    }
    bool selectCandidate(ITfContext* context,size_t index,bool async=false,
                         const std::string& suffix="",std::uint64_t gesture=0){
        CandidateProof expected=displayed;
        expected.popupGesture=gesture;
        const auto stamp=revision,batch=candidateBatch;
        if(index>=candidates.size())return false;
        const auto candidate=candidates[index];
        const bool valid=validCandidate(context,expected);
        if(stamp!=revision||batch!=candidateBatch||!currentGesture(gesture))return false;
        if(!valid){status=L"候选或个人词库已变化，请核对刷新后的候选再选择";update();return false;}
        if(expected.clipboardGeneration)return suffix.empty()&&selectClipboard(expected,index);
        if(!expected.calculation.empty())return selectCalculation(context,expected,expected.builtin?candidate.text:expected.calculation,async);
        if(expected.input==wangshu::symbol_panel::Prefix){
            if(!suffix.empty())return false;
            const auto& command=candidate.annotation;
            const auto commandText=wide(command);
            const auto token=revision;
            HRESULT opened=request(context,commandText,false,false,false,&expected);
            if(FAILED(opened)||revision!=token||buffer!=expected.input||
                    focusEpoch!=expected.epoch||composingContext!=context||compositionText!=commandText)
                return false;
            buffer=command;
            page=0;
            status.clear();
            update();
            return true;
        }
        expected.autoLearn = expected.autoLearn && index < PinyinPageSize && (expected.learnableRows & (1u << index));
        if (expected.autoLearn) {
            try {
                wangshu::LearningData::candidateKey(expected.input);
                wangshu::LearningData::candidateText(candidate.text);
                expected.learningWord = candidate.text;
            } catch (...) { expected.autoLearn = false; }
        }
        return commit(context,candidate.text+suffix,async,&expected);
    }
    void updateInputPrivacy(bool value){
        const bool enteredPrivate=value&&!privateInput;
        privateInput=value;
        if(enteredPrivate){cancelLearning();clearClipboard();clearVoiceUndo();clearUppercase();}
    }
    bool personalizationAllowed(ITfContext* context,TfEditCookie cookie){
        auto range = currentSelection(context, cookie);
        if (!range) return false;
        bool privateValue = false;
        const auto status = inputScopeAllows(context, cookie, range.get(), true, &privateValue);
        updateInputPrivacy(privateValue);
        return status == S_OK;
    }
    bool learningScope(ITfContext* context,const CandidateProof& proof){
        return !(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_CONSOLE))&&!proof.fuzzy&&proof.ranking&&proof.rankingReadable&&!proof.input.empty()&&proof.input[0]!='\\'&&validCandidate(context,proof,true);
    }
    void recordConfirmedSelection(ITfContext* context, const CandidateProof& proof,
                                  unsigned long long expectedRevision, unsigned long long expectedScope,
                                  const std::string& committed) noexcept {
        // No file read, write, named-lock wait or worker join inside the edit cookie.
        // The range was confirmed under this cookie; a pure DTO is handed off.
        try{
            auto currentClaim = [&] {
                return proof.autoLearn && !proof.learningWord.empty() && !noLearn &&
                    !proof.personalBackup && proof.personalGeneration.size() == 32 &&
                    !privateInput && personalStore && manager && loaded && !editNotificationDepth &&
                    expectedRevision == revision && proof.epoch == focusEpoch &&
                    expectedScope == learningScopeEpoch && proof.modes == candidateModes() &&
                    buffer.empty() && committed == proof.input &&
                    !(activationFlags & (TF_TMAE_SECUREMODE | TF_TMAE_CONSOLE));
            };
            if (!currentClaim()) return;
            ITfContext* current = focused();
            const bool same = current == context;
            drop(current);
            // GetFocus, GetTop and Release can pause learning, switch fields,
            // or deactivate this service before returning the same context.
            if (!same || !currentClaim()) return;
            if(!learningQueue)learningQueue=std::make_shared<wangshu::ConfirmedLearningQueue>(
                retainLearningCallback,releaseLearningCallback);
            bool accepted = learningQueue->enqueue({personalStore->path(), proof.input,
                proof.learningWord, proof.learningRevision, wangshu::LearningJobAction::Record,
                proof.personalGeneration});
            if(!accepted)learningWriteFailed=true;else if(popup)learningTimerActive=SetTimer(popup,LearningTimer,100,nullptr)!=0;
        }catch(...){learningWriteFailed=true;}
    }
    bool cancelLearning(){return learningQueue?learningQueue->cancel():false;}
    void finishLearningStatus() noexcept{
        try{if(learningWriteFailed)status=L"文字已输入；个人排序未保存，请在管理页检查";
            else if (interruptedKey && *interruptedKey == revision)
                status = L"上一笔已输入，请重新按下刚才的键";
            else if(learningQueue&&learningQueue->stats().pending)status=L"文字已输入；词频正在后台保存";else status.clear();}
        catch(...){status.clear();}learningWriteFailed=false;
    }
    void pollLearningStatus(){
        if(!learningQueue)return;auto result=learningQueue->stats();auto bad=result.failed+result.overflow+result.conflicts;
        if(bad>seenLearningFailure){seenLearningFailure=bad;status=L"个人排序未保存，部分操作冲突或失败，请刷新后重试";}
        else if (result.sourceChanged > seenSourceChange) {
            status = L"词库已变化，已输入的文字保留，本次未记词频";
        }
        else if(result.cancelled>seenLearningCancelled){status=L"输入环境已变化，未认领的个人排序操作已取消";}
        else if(!result.pending&&!result.callbacks&&status==L"个人排序正在后台保存…")status=L"个人排序处理完成，请刷新候选确认";
        seenLearningCancelled=result.cancelled;
        seenSourceChange=result.sourceChanged;
        if(!result.pending&&!result.callbacks){if(popup)KillTimer(popup,LearningTimer);learningTimerActive=false;if(status==L"文字已输入；词频正在后台保存")status.clear();}
    }
    HRESULT applyLearningAction(const CandidateProof& proof, LearningCommand action, const std::string& word) {
        if(action==LearningCommand::Pause){noLearn=!noLearn;bool claimed=cancelLearning();invalidatePending();status=noLearn?L"临时不学习：当前输入服务会话不增加词频":L"已退出临时不学习（自动学习仍以设置为准）";if(claimed)status+=L"；此前已认领的保存仍可能完成";update();return S_OK;}
        try{
            wangshu::LearningData::candidateKey(proof.input);wangshu::LearningData::candidateText(word);
            if(!learningQueue)learningQueue=std::make_shared<wangshu::ConfirmedLearningQueue>(
                retainLearningCallback,releaseLearningCallback);
            auto task=action==LearningCommand::Forget?wangshu::LearningJobAction::Forget:action==LearningCommand::Pin?wangshu::LearningJobAction::Pin:wangshu::LearningJobAction::Unpin;
            if(!learningQueue->enqueue({personalStore->path(),proof.input,word,proof.learningRevision,task}))throw std::runtime_error("Ranking queue unavailable");
            invalidatePending();status=L"个人排序正在后台保存…";if(popup)learningTimerActive=SetTimer(popup,LearningTimer,100,nullptr)!=0;update();return S_OK;
        }
        catch(...){status=L"个人排序未保存；请刷新管理程序核对，未重置文件";update();return E_FAIL;}
    }
    // Personal ranking commands are optional. Bind the selected row and
    // composition before any host query, and never enqueue inside the cookie.
    HRESULT requestLearningAction(ITfContext* context, size_t index, LearningCommand action,
                                  const CandidateProof* expected = nullptr,
                                  const std::string* expectedWord = nullptr) {
        if (!context || index >= candidates.size() || !personalStore) return E_ABORT;
        const CandidateProof proof = expected ? *expected : displayed;
        const std::string word = candidates[index].text;
        if (expectedWord && word != *expectedWord) return E_ABORT;
        const auto stamp = revision, batch = candidateBatch, epoch = focusEpoch;
        const auto edit = hostEditRevision, notice = backspaceEditRevision;
        const auto selected = selectedPreedit;
        const auto heldComposition = retain(composition);
        auto* const composing = heldComposition.get();
        const auto lifetime = retain(this);
        const auto target = retain(context);
        const auto store = personalStore.get();
        auto owned = [&] {
            return manager && loaded && !privateInput && !editNotificationDepth &&
                revision == stamp && candidateBatch == batch && focusEpoch == epoch &&
                hostEditRevision == edit && backspaceEditRevision == notice &&
                proof.context == context && context == candidateContext && context == composingContext &&
                proof.epoch == epoch && proof.modes == candidateModes() && proof.input == buffer &&
                index < candidates.size() && word == candidates[index].text && page == proof.page &&
                selectedPreedit == selected && composition == composing && personalStore.get() == store;
        };
        auto current = [&] {
            if (!owned()) return false;
            auto* top = focused();
            const bool here = top == context;
            drop(top);
            return here && owned() && !disabled(context, StatusCheck::RequireSuccess) && owned();
        };
        if (!current() || !learningScope(context, proof) || !owned()) return E_ABORT;
        const auto expectedText = wide(compositionInput(proof.input));
        if (selected && (!selected->range || !selected->original || compositionText != expectedText)) return E_ABORT;
        if (!selected && (!composing || expectedText.empty() || expectedText.size() > 128)) return E_ABORT;

        auto verify = [&](TfEditCookie cookie) -> bool {
            if (!current()) return false;
            ITfRange* raw = nullptr;
            const HRESULT result = selected ? selected->range->Clone(&raw) : composing->GetRange(&raw);
            wangshu::voice_position::Range range(raw);
            if (result != S_OK || !range || !owned()) return false;
            auto readable = [&] {
                if (!current()) return false;
                auto selection = wangshu::voice_position::singleSelection(context, cookie);
                if (!selection || !owned()) return false;
                LONG first = 1, last = 1;
                const TfAnchor start = selected ? TF_ANCHOR_START : TF_ANCHOR_END;
                if (selection->CompareStart(cookie, range.get(), start, &first) != S_OK || first ||
                    selection->CompareEnd(cookie, range.get(), TF_ANCHOR_END, &last) != S_OK || last ||
                    !current()) return false;
                bool restricted = false;
                const bool permitted =
                    inputScopeAllows(context, cookie, selection.get(), true, &restricted) == S_OK &&
                    current() && inputScopeAllows(context, cookie, range.get(), true, &restricted) == S_OK;
                selection.reset();
                if (!current()) return false;
                if (restricted) updateInputPrivacy(true);
                return permitted && owned();
            };
            if (!readable()) return false;
            if (selected) {
                std::wstring actual;
                if (wangshu::voice_position::readChecked(cookie, range.get(), actual, false, readable) != S_OK ||
                    actual != *selected->original) return false;
            } else {
                WCHAR text[129]{};
                ULONG length = 0;
                if (range->GetText(cookie, 0, text, static_cast<ULONG>(expectedText.size() + 1), &length) != S_OK ||
                    length != expectedText.size() || !std::equal(expectedText.begin(), expectedText.end(), text))
                    return false;
            }
            return readable();
        };
        // A provider can retain the callback, omit it, or report a failure
        // after it ran. Require a completed read and two exact success codes.
        // Repeat under a fresh cookie to catch changes on the first return.
        for (int pass = 0; pass < 2; ++pass) {
            bool verified = false;
            const auto outcome = runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) -> HRESULT {
                verified = verify(cookie);
                return verified ? S_OK : E_ABORT;
            }, true);
            if (outcome != S_OK || !verified || !current()) return E_ABORT;
        }
        if (!learningScope(context, proof) || !current()) return E_ABORT;
        return applyLearningAction(proof, action, word);
    }
    void candidateMenu(HWND window,LPARAM location){
        if(!hostShowsOwnUI||buffer.empty()||candidates.empty()||!voiceReview.empty()||
           !paintedBatch||paintedBatch!=candidateBatch)return;
        const auto batch=candidateBatch;
        POINT screen{GET_X_LPARAM(location),GET_Y_LPARAM(location)};if(screen.x==-1&&screen.y==-1)GetCursorPos(&screen);POINT local=screen;ScreenToClient(window,&local);
        const bool keyboard=GET_X_LPARAM(location)==-1&&GET_Y_LPARAM(location)==-1;
        if(!keyboard&&local.y<44)return;
        const size_t index=keyboard?(uiCandidates?uiCandidates->selection():0):static_cast<size_t>((local.y-44)/30);
        if(index>=candidates.size())return;
        auto release=[](ITfContext* value){if(value)value->Release();};std::unique_ptr<ITfContext,decltype(release)> context(focused(),release);
        if(!context||batch!=candidateBatch||index>=candidates.size())return;
        CandidateProof menuProof=displayed;
        if(!learningScope(context.get(),menuProof)||batch!=candidateBatch||index>=candidates.size())return;
        std::string menuWord=candidates[index].text;
        struct Menu {HMENU value=CreatePopupMenu();~Menu(){if(value)DestroyMenu(value);}} menu;
        if(!menu.value)return;bool valid=false,fixed=false;
        try{wangshu::LearningData::candidateKey(buffer);wangshu::LearningData::candidateText(menuWord);auto fresh=personalStore->readLearningFresh();if(!fresh.fromBackup){fixed=fresh.data.pinned(buffer,menuWord);valid=true;}}catch(...){}
        AppendMenuW(menu.value,MF_STRING|(valid?0:MF_GRAYED),1,fixed?L"取消固定此候选":L"固定此候选");AppendMenuW(menu.value,MF_STRING|(valid?0:MF_GRAYED),2,L"忘记此词的个人权重（保留词库）");AppendMenuW(menu.value,MF_SEPARATOR,0,nullptr);AppendMenuW(menu.value,MF_STRING|(noLearn?MF_CHECKED:0),3,L"临时不学习（本输入服务会话）");
        UINT selected=TrackPopupMenu(menu.value,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,screen.x,screen.y,0,window,nullptr);
        if (selected && batch != candidateBatch) return;
        if(selected){HRESULT result=requestLearningAction(context.get(),index,selected==3?LearningCommand::Pause:selected==2?LearningCommand::Forget:fixed?LearningCommand::Unpin:LearningCommand::Pin,&menuProof,&menuWord);
            if(result==E_ABORT){status=L"候选已变化；未修改个人排序，请重新选择";update();}}
    }
    static LRESULT CALLBACK WindowProc(HWND w,UINT m,WPARAM a,LPARAM b){
        auto self=reinterpret_cast<TextService*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(m==WM_NCCREATE){self=static_cast<TextService*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(!self)return DefWindowProcW(w,m,a,b);
        if(w==self->predictionWindow){
            if(m==ScopeRefreshMessage){
                const auto service=retain(self);
                service->update();
                return 0;
            }
            if(m==HostEditMessage){
                const auto service=retain(self);
                service->refreshHostEdit();
                return 0;
            }
            if (m == PredictionReady) {
                if (!b && self->predictionReady(a)) {
                    self->AddRef();
                    self->pollPrediction();
                    self->Release();
                }
                return 0;
            }
            if(m==WM_TIMER&&a==PredictionTimer){
                self->AddRef();self->pollPrediction();self->Release();return 0;
            }
            return DefWindowProcW(w,m,a,b);
        }
        if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(m==HostEditMessage){
            const auto service=retain(self);
            // A queued refresh can outlive the operation that requested it.
            if (service->batchDelete &&
                !service->batchSnapshotCurrent(*service->batchDelete))
                service->clearBatchDelete();
            // The posted message can outlive its receipt. Drop only a stale
            // one, outside the status callback that invalidated it.
            if (service->voiceUndo && service->voiceUndo->statusAtInsert != service->batchStatusRevision)
                service->clearVoiceUndo();
            service->update();
            return 0;
        }
        if(m==WM_CLIPBOARDUPDATE){self->AddRef();self->clipboardChanged();self->Release();return 0;}
        if((m==WM_SHOWWINDOW&&!a)||m==WM_CANCELMODE||m==WM_CAPTURECHANGED||
           m==WM_CONTEXTMENU||m==WM_LBUTTONDOWN||(m==WM_MOUSELEAVE&&self->popupPress)){
            self->cancelPopupPress();
            if(m==WM_SHOWWINDOW)self->paintedBatch=0;
        }
        if(m==WM_LBUTTONDOWN){
            const int y=GET_Y_LPARAM(b);
            if(y<44)return 0;
            const auto row=static_cast<size_t>((y-44)/30);
            if(row>=self->candidates.size())return 0;
            if(!self->builtinCandidates.empty()){
                if(!self->paintedPredictionGeneration||
                   self->paintedPredictionGeneration!=self->calculationGeneration)return 0;
            }else if(!self->paintedBatch||self->paintedBatch!=self->candidateBatch)return 0;
            if(self->clipboardPanel&&
               self->clipboardPanel->generation!=self->displayed.clipboardGeneration)return 0;
            // Keep the identity of the displayed row, never its text.
            self->popupPress=PopupPress{w,row,self->candidateBatch,self->focusEpoch,self->revision,
                self->voiceGeneration,self->paintedPredictionGeneration,self->displayed.clipboardGeneration};
            if(w==self->popup){
                TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT),TME_LEAVE,w,0};
                TrackMouseEvent(&tracking);
            }
            return 0;
        }
        if(m==WM_CONTEXTMENU){try{self->candidateMenu(w,b);}catch(...){/* Menu failure never inserts text or resets data. */}return 0;}
        if(m==WM_PAINT){self->paint(w);return 0;}
        if(m==WM_LBUTTONUP){
            const auto press=std::exchange(self->popupPress,{});
            const int y=GET_Y_LPARAM(b);
            if(!press||press->window!=w||y<44||press->row!=static_cast<size_t>((y-44)/30))return 0;
            const auto service=retain(self);
            const auto gesture=self->popupGesture;
            auto current=[&]{
                if(gesture!=self->popupGesture||press->row>=self->candidates.size()||
                   press->batch!=self->candidateBatch||press->focus!=self->focusEpoch||
                   press->revision!=self->revision||press->voice!=self->voiceGeneration)return false;
                if(press->prediction)return !self->builtinCandidates.empty()&&
                    press->prediction==self->calculationGeneration&&
                    press->prediction==self->paintedPredictionGeneration;
                if(!self->builtinCandidates.empty()||press->batch!=self->paintedBatch)return false;
                if(press->clipboard)return self->clipboardPanel&&
                    press->clipboard==self->clipboardPanel->generation&&
                    press->clipboard==self->displayed.clipboardGeneration;
                return !self->clipboardPanel;
            };
            if(!current())return 0;
            if(press->clipboard){
                try{
                    auto proof=self->displayed;
                    proof.popupGesture=gesture;
                    self->selectClipboard(proof,press->row);
                }catch(...){}
                return 0;
            }
            // Asking the host for focus can itself cancel or replace the click.
            ITfContext* c=self->focused();
            if(c){
                if(current())self->selectCandidate(c,press->row,true,{},gesture);
                c->Release();
            }
            return 0;
        }
        if(m==WM_TIMER&&a==LearningTimer){
            // A background status tick cannot replace a row being pressed.
            // Selection still checks the actual personal-data revision.
            if(self->learningTimerActive&&!self->popupPress)self->update();
            return 0;
        }
        if(m==WM_TIMER&&a==VoiceTimer){self->pollVoice();return 0;}
        if(m==WM_TIMER&&a==VoiceUndoTimer){
            if(!self->voiceUndo||GetTickCount64()>=self->voiceUndo->expires){self->clearVoiceUndo();self->update();}
            return 0;
        }
        if(m==WM_TIMER&&a==BatchDeleteTimer){
            if(!self->batchDelete||GetTickCount64()>=self->batchDelete->expires ||
               !self->batchSnapshotCurrent(*self->batchDelete)){
                self->clearBatchDelete();
                self->update();
            }
            return 0;
        }
        if(m==VoiceMessage){self->voiceEvents();return 0;}
        return DefWindowProcW(w,m,a,b);
    }
    ITfContext* focused(){ITfDocumentMgr* d=nullptr;ITfContext* c=nullptr;if(manager&&SUCCEEDED(manager->GetFocus(&d))&&d){d->GetTop(&c);d->Release();}return c;}
    void detachTextEditSink(){
        pendingHostEdit.reset();
        ++textEditBinding;
        ++backspaceEditRevision;
        auto* source=std::exchange(textEditSource,nullptr);
        auto* context=std::exchange(textEditContext,nullptr);
        const auto cookie=std::exchange(textEditCookie,TF_INVALID_COOKIE);
        const auto transaction = std::exchange(transactionCookie, TF_INVALID_COOKIE);
        const auto statusAdvice = std::exchange(statusCookie, TF_INVALID_COOKIE);
        ++transactionRevision;
        // A focus refresh can detach this sink inside OnEndEdit, before
        // the pending notification is classified. Even if the same field
        // returns, edits made while detached cannot be attributed to us.
        std::unique_ptr<VoiceUndo> retiredUndo;
        if(context){
            ++hostEditRevision; // Also invalidate a snapshot still being read.
            if(voiceTarget==context)voicePositionEdited=true;
            if(voiceUndo&&voiceUndo->owner.get()==context){
                // Keep the old reference alive across unadvising. A nested
                // callback may already be installing a new undo operation.
                retiredUndo=std::move(voiceUndo);
                clearVoiceUndo();
            }
        }
        if(context)retireSelectedPreedit(context,selectedPreedit);
        if (source && statusAdvice != TF_INVALID_COOKIE) source->UnadviseSink(statusAdvice);
        if (source && transaction != TF_INVALID_COOKIE) source->UnadviseSink(transaction);
        if(source)source->UnadviseSink(cookie);
        drop(source);
        drop(context);
    }
    bool textEditAllowed() const{
        return textEditFocus&&manager&&loaded&&
            !(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_COMLESS|TF_TMAE_CONSOLE));
    }
    void watchEditBoundaries(ITfSource* source, unsigned long long binding) {
        // Either optional subscription can re-enter focus handling. Hold the
        // source through both calls and discard any orphaned subscription.
        source->AddRef();
        auto bound = [&] {
            return textEditBinding == binding && textEditSource == source && textEditAllowed();
        };
        auto advise = [&](REFIID id, IUnknown* sink, DWORD& destination,
                          std::optional<unsigned long long>& pending) {
            if (!bound()) return;
            DWORD cookie = TF_INVALID_COOKIE;
            // Save the outer registration on re-entry. A detach advances
            // textEditBinding, so its old window cannot match a new editor.
            const auto previous = std::exchange(pending, binding);
            const HRESULT result = source->AdviseSink(id, sink, &cookie);
            pending = previous;
            if (result != S_OK || cookie == TF_INVALID_COOKIE) return;
            if (bound()) destination = cookie;
            else source->UnadviseSink(cookie);
        };
        advise(IID_ITfEditTransactionSink, static_cast<ITfEditTransactionSink*>(this),
               transactionCookie, advisingTransaction);
        advise(IID_ITfStatusSink, static_cast<ITfStatusSink*>(this), statusCookie, advisingStatus);
        source->Release();
    }
    void bindTextEditSink(ITfContext* context){
        if(context==textEditContext)return;
        const auto expected=textEditBinding+1;
        const auto target=retain(context);
        detachTextEditSink();
        if(!context||!textEditAllowed()||textEditBinding!=expected)return;
        ITfSource* source=nullptr;
        if(FAILED(context->QueryInterface(IID_ITfSource,reinterpret_cast<void**>(&source)))||!source)return;
        DWORD cookie=TF_INVALID_COOKIE;
        if(textEditAllowed()&&textEditBinding==expected&&
                SUCCEEDED(source->AdviseSink(IID_ITfTextEditSink,static_cast<ITfTextEditSink*>(this),&cookie))&&
                cookie!=TF_INVALID_COOKIE){
            if(textEditAllowed()&&textEditBinding==expected){
                textEditSource=source;
                textEditContext=target.get();
                textEditContext->AddRef();
                textEditCookie=cookie;
                watchEditBoundaries(source, expected);
                return;
            }
            source->UnadviseSink(cookie);
        }
        drop(source);
    }
    void bindFocusedTextEditSink(ITfContext* popped=nullptr){
        if(!textEditAllowed())return;
        const auto binding=textEditBinding;
        auto* context=focused();
        if(popped&&context==popped){
            // Some hosts announce the pop before the new top is visible.
            ITfDocumentMgr* document=nullptr;
            drop(context);
            if(SUCCEEDED(popped->GetDocumentMgr(&document))&&document)document->GetBase(&context);
            drop(document);
            if(context==popped)drop(context);
        }
        if(textEditBinding==binding)bindTextEditSink(context);
        drop(context);
    }
    bool canRefreshHostEdit() const{
        return textEditAllowed()&&!composition&&buffer.empty()&&!editorPanel&&!clipboardPanel&&
            !listening&&!voiceSapiStarting&&voiceReview.empty();
    }
    void queueHostRefresh(bool cursorMovement,
                          std::shared_ptr<const wangshu::voice_position::Snapshot> expectedAfter={}){
        const bool posted=pendingHostEdit.has_value();
        pendingHostEdit=HostEdit{revision,focusEpoch,calculationGeneration,cursorMovement,std::move(expectedAfter)};
        if(!posted&&(!ensurePredictionWindow()||!PostMessageW(predictionWindow,HostEditMessage,0,0)))
            pendingHostEdit.reset();
    }
    void refreshHostEdit() noexcept{
        const auto pending=std::exchange(pendingHostEdit,{});
        if(!pending||!canRefreshHostEdit()||!textEditContext)return;
        auto current=[&]{return pending->focus==focusEpoch&&pending->revision==revision&&
            pending->generation==calculationGeneration&&canRefreshHostEdit();};
        const auto target=retain(textEditContext);
        auto* foreground=focused();
        const bool matches=foreground==target.get();
        drop(foreground);
        if(!matches||target.get()!=textEditContext||!current())return;
        if(pending->expectedAfter){
            // The host may acknowledge a write and still move the caret or alter
            // the text. Recheck its snapshot after the write lock is released.
            const auto fresh=candidatePosition(target.get(), true);
            if(!fresh||!(*fresh==*pending->expectedAfter)||target.get()!=textEditContext||!current())return;
        }
        requestCalculation(target.get(),pending->cursorMovement);
    }
    void captureCaret(ITfContext* c,TfEditCookie cookie,ITfRange* range){
        const auto stamp=revision;
        caretValid=false;
        ITfContextView* view=nullptr;
        if(SUCCEEDED(c->GetActiveView(&view))&&view){
            RECT bounds{};
            BOOL clipped=FALSE;
            const auto result=view->GetTextExt(cookie,range,&bounds,&clipped);
            view->Release();
            if(stamp==revision&&SUCCEEDED(result)&&!clipped&&bounds.bottom>bounds.top&&bounds.right>=bounds.left){
                caretBounds=bounds;
                caretValid=true;
            }
        }
    }
    static bool contextFlagAllows(ITfCompartmentMgr* flags,REFGUID id){
        ITfCompartment* flag=nullptr;
        const HRESULT found=flags->GetCompartment(id,&flag);
        if(found!=S_OK||!flag){drop(flag);return false;}
        VARIANT value;
        VariantInit(&value);
        const HRESULT result=flag->GetValue(&value);
        const bool allowed=(result==S_FALSE&&value.vt==VT_EMPTY)||
                           (result==S_OK&&value.vt==VT_I4&&value.lVal==0);
        VariantClear(&value);
        drop(flag);
        return allowed;
    }
    enum class StatusCheck { Usual, RequireSuccess };
    bool disabled(ITfContext* c, StatusCheck check=StatusCheck::Usual){
        const bool rejected = statusDisallowsInput(c, check);
        if (rejected) ++rejectedStatusQueries;
        return rejected;
    }
    bool statusDisallowsInput(ITfContext* c, StatusCheck check){
        if(!c)return true;
        const auto observed = batchStatusRevision;
        TF_STATUS status{};
        // A failed lookup or a status transition inside the query cannot
        // establish that a first key, queued click or later edit is writable.
        if (c->GetStatus(&status) != S_OK || observed != batchStatusRevision ||
            (status.dwDynamicFlags & (TS_SD_LOADING | TS_SD_READONLY))) return true;
        // Only edits that explicitly enumerate selections may proceed
        // in a host capable of reporting more than one range.
        if (check == StatusCheck::Usual && (status.dwStaticFlags & TS_SS_DISJOINTSEL)) return true;
        // A store without this interface has no context flags. Once it
        // supplies one, a failed or malformed lookup cannot authorize input.
        ITfCompartmentMgr* flags=nullptr;
        const HRESULT queried=c->QueryInterface(IID_ITfCompartmentMgr,reinterpret_cast<void**>(&flags));
        if(queried==E_NOINTERFACE&&!flags)return observed != batchStatusRevision;
        if(queried!=S_OK||!flags){drop(flags);return true;}
        const bool blocked=!contextFlagAllows(flags,GUID_COMPARTMENT_KEYBOARD_DISABLED)||
                           !contextFlagAllows(flags,GUID_COMPARTMENT_EMPTYCONTEXT);
        drop(flags);
        return blocked || observed != batchStatusRevision;
    }
    void makeWindow(){
        if(popup||(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_UIELEMENTENABLEDONLY)))return;
        WNDCLASSW wc{};wc.lpfnWndProc=WindowProc;wc.hInstance=moduleHandle;wc.lpszClassName=L"WangshuImeCandidates";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
        popup=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,wc.lpszClassName,L"望舒输入法",WS_POPUP|WS_BORDER,0,0,460,100,nullptr,nullptr,moduleHandle,this);
        font=CreateFontW(-20,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    }
    const wchar_t* voiceActivity() const noexcept {
        if (!listening) return L"";
        if (recognizer) return L"  系统中文听写";
        switch (localVoice.state) {
            case VoiceProcess::Starting: return L"  准备离线语音";
            case VoiceProcess::Recording: return L"  离线聆听中";
            case VoiceProcess::Finishing:
            case VoiceProcess::WaitingForExit: return L"  语音处理中";
            default: return L"";
        }
    }
    void paint(HWND w){PAINTSTRUCT p;HDC dc=BeginPaint(w,&p);RECT r;GetClientRect(w,&r);HBRUSH bg=CreateSolidBrush(RGB(245,248,253));FillRect(dc,&r,bg);DeleteObject(bg);auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(20,35,60));
        std::wstring title=editorPanel?(editorPanel->selecting?L"望舒 · 选择文字":L"望舒 · 光标编辑"):
            clipboardPanel?(clipboardPanel->splitEntry?L"望舒 · 剪贴板拆词":L"望舒 · 剪贴板历史"):
            L"望舒 · "+wide(buffer)+(math?L"  数学":L"")+voiceActivity()+(noLearn?L"  不学习":L"")+(privateInput?L"  隐私保护":L"");TextOutW(dc,10,8,title.c_str(),static_cast<int>(title.size()));
        const auto& preview=localVoice.preview();
        const bool showSpeech=!preview.empty()||!voiceReview.empty();
        const auto batch=preview.empty()&&!candidates.empty()?candidateBatch:0;
        if(showSpeech){
            RECT box{10,44,540,174};
            auto text=preview.empty()?wide(voiceReview):L"实时预览："+preview;
            DrawTextW(dc,text.c_str(),static_cast<int>(text.size()),&box,DT_WORDBREAK|DT_NOPREFIX);
        }
        else for(size_t i=0;i<candidates.size();i++){
            auto label=wide(candidates[i].text)+L"   "+wide(candidates[i].annotation);
            if(builtinCandidates.empty())label=std::to_wstring(i+1)+L". "+label;
            for(auto& character:label)if(character==L'\n'||character==L'\r'||character==L'\t')character=L' ';
            RECT row{10,44+static_cast<int>(i)*30,540,74+static_cast<int>(i)*30};
            DrawTextW(dc,label.c_str(),static_cast<int>(label.size()),&row,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        }
        std::wstring hint=status;
        if(hint.empty()){
            if(buffer=="\\")hint=L"再按一次 \\ 打开符号分类";
            else if(buffer==wangshu::symbol_panel::Prefix)hint=L"1–9打开分类 · 第三页检索表情 · clip 后按 Enter 打开剪贴板";
            else if(wangshu::symbol_panel::searching(buffer))hint=candidates.empty()?
                L"输入表情名称的拼音（如 weixiao） · Esc 取消":L"1–9或空格插入 · PgUp/PgDn翻页 · Esc取消";
            else if(buffer==wangshu::symbol_panel::Favorites)hint=candidates.empty()?
                L"在本地个人数据管理中添加收藏 · Esc 取消":L"1–9或空格插入收藏 · PgUp/PgDn翻页 · Esc取消";
            else if(wangshu::symbol_panel::active(buffer))hint=L"1–9插入符号 · PgUp/PgDn翻页 · Esc取消";
            else if(page==QuickFuzzyPage)hint=L"模糊候选 · 1–9选词 · PgUp返回首组";
            else if(displayed.fuzzyShortcut)hint=L"1–9选词 · PgUp/PgDn翻页 · Shift+PgDn查看模糊";
            else hint=L"1–9选词 · 空格确认 · PgUp/PgDn翻页 · 右键个人排序";
        }
        TextOutW(dc,10,showSpeech?184:48+static_cast<int>(candidates.size())*30,hint.c_str(),static_cast<int>(hint.size()));SelectObject(dc,old);EndPaint(w,&p);
        paintedPredictionGeneration=showSpeech||builtinCandidates.empty()?0:calculationGeneration;
        paintedBatch=batch;
    }
    void endCandidateUI(bool invalidateBatch=true){
        if(invalidateBatch){drop(candidateContext);displayed.context=nullptr;}
        auto registry=retain(uiManager);
        CandidateElement* old=uiCandidates;uiCandidates=nullptr;DWORD id=uiId;uiId=TF_INVALID_COOKIE;hostShowsOwnUI=true;
        if(old)old->detach();
        if(registry&&id!=TF_INVALID_COOKIE)registry->EndUIElement(id);
        if(old)old->Release();
    }
    void syncCandidateUI(){
        if(notifyingUI)return;
        if(uiCandidates&&!uiCandidates->owner)endCandidateUI(false);
        if(!manager||candidates.empty()||(buffer.empty()&&voiceReview.empty()&&calculation.empty()&&!clipboardPanel)){endCandidateUI();return;}
        if(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_CONSOLE)){endCandidateUI(false);return;}
        struct Notification{
            bool& active;
            explicit Notification(bool& value):active(value){active=true;}
            ~Notification(){active=false;}
        } notification(notifyingUI);
        auto thread=retain(manager);
        const auto stamp=revision,batch=candidateBatch;
        if(!uiManager){
            ITfUIElementMgr* registry=nullptr;
            thread->QueryInterface(IID_ITfUIElementMgr,reinterpret_cast<void**>(&registry));
            if(manager!=thread.get()||stamp!=revision||batch!=candidateBatch){drop(registry);return;}
            uiManager=registry;
        }
        if(!uiManager)return;
        auto registry=retain(uiManager);
        ITfContext* raw=focused();
        auto context=retain(raw);
        drop(raw);
        if(!context||context.get()!=displayed.context||stamp!=revision||batch!=candidateBatch)return;
        const bool starting=!uiCandidates;
        if(starting)uiCandidates=new CandidateElement(this);
        auto element=retain(uiCandidates);
        element->snapshot(candidates,context.get(),batch);
        if(!starting){
            registry->UpdateUIElement(uiId);
            return;
        }
        BOOL show=(activationFlags&TF_TMAE_UIELEMENTENABLEDONLY)?FALSE:TRUE;
        DWORD id=TF_INVALID_COOKIE;
        HRESULT result=registry->BeginUIElement(element.get(),&show,&id);
        // Begin can synchronously retire this candidate before it returns its ID.
        // In that case, finish only the registration that this call created.
        const bool registered=SUCCEEDED(result)&&id!=TF_INVALID_COOKIE;
        if(registered&&uiCandidates==element.get()&&uiManager==registry.get()&&
                stamp==revision&&batch==candidateBatch){
            uiId=id;
            element->Show(show);
            return;
        }
        if(uiCandidates==element.get())endCandidateUI(false);
        if(registered)registry->EndUIElement(id);
    }
    bool showCandidateUI(BOOL show){
        hostShowsOwnUI=show!=FALSE&&!(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_UIELEMENTENABLEDONLY));
        if(!hostShowsOwnUI){
            cancelPopupPress();
            paintedBatch=paintedPredictionGeneration=0;
        }
        if(popup)ShowWindow(popup,hostShowsOwnUI?SW_SHOWNOACTIVATE:SW_HIDE);
        syncClipboardListener();
        return hostShowsOwnUI;
    }
    HRESULT hostCandidateAction(CandidateElement* source,bool abort){
        if(editNotificationDepth&&selectedPreedit)return E_ABORT;
        const DWORD id=uiId;
        const UINT index=source->selected;
        const auto stamp=revision,batch=source->batch;
        if(source!=uiCandidates||id==TF_INVALID_COOKIE||!manager||!loaded)return E_UNEXPECTED;
        auto stillCurrent=[&]{
            return source==uiCandidates&&id==uiId&&stamp==revision&&
                batch==candidateBatch&&batch==source->batch;
        };
        if(!stillCurrent())return E_ABORT;
        auto expected=retain(source->target);
        ITfContext* raw=focused();
        auto current=retain(raw);
        drop(raw);
        if(!stillCurrent())return E_ABORT;
        if(!current||current.get()!=expected.get())return E_ACCESSDENIED;
        const bool blocked=disabled(current.get(),displayed.voice.empty()?StatusCheck::Usual:StatusCheck::RequireSuccess);
        if(!stillCurrent())return E_ABORT;
        if(blocked)return E_ACCESSDENIED;
        if(!abort)return selectCandidate(current.get(),index,true)?S_OK:stillCurrent()?E_FAIL:E_ABORT;

        CandidateProof proof=displayed;
        proof.autoLearn=false;
        const bool valid=validCandidate(current.get(),proof);
        if(!stillCurrent())return E_ABORT;
        if(!valid)return E_ACCESSDENIED;
        if(clipboardPanel)clearClipboard();
        else if(!calculation.empty())clearCalculation();
        else if(!voiceReview.empty()){stopVoice();voiceRecovery.clear();}
        else return commit(current.get(),"",true,&proof)?S_OK:E_FAIL;
        status.clear();
        update();
        return S_OK;
    }
    void updateImpl(){pollLearningStatus();captureCandidates();syncCandidateUI();makeWindow();if(!popup)return;if(!hostShowsOwnUI){ShowWindow(popup,SW_HIDE);syncClipboardListener();return;}if(buffer.empty()&&!listening&&status.empty()&&!clipboardPanel){ShowWindow(popup,SW_HIDE);syncClipboardListener();return;}RECT work{};POINT point{};GetCursorPos(&point);int height=voiceReview.empty()&&localVoice.preview().empty()?86+static_cast<int>(candidates.size())*30:232;int x=point.x,y=point.y+20;if(caretValid){point={caretBounds.left,caretBounds.bottom};x=point.x;y=point.y+4;}else{GUITHREADINFO gi{};gi.cbSize=sizeof(gi);if(GetGUIThreadInfo(0,&gi)&&gi.hwndCaret){point={gi.rcCaret.left,gi.rcCaret.bottom};ClientToScreen(gi.hwndCaret,&point);x=point.x;y=point.y+4;}}MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);if(GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor))work=monitor.rcWork;else SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);x=std::max<int>(work.left,std::min<int>(x,work.right-560));y=std::max<int>(work.top,std::min<int>(y,work.bottom-height));SetWindowPos(popup,HWND_TOPMOST,x,y,560,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);syncClipboardListener();InvalidateRect(popup,nullptr,TRUE);}
    void update() noexcept{try{updateImpl();}catch(...){if(popup)ShowWindow(popup,SW_HIDE);}}
    void expireBackspace(){
        if(backspaceClaim){
            backspaceClaim.reset();
            expiredBackspaceClaim=true;
        }
    }
    void invalidatePending(){clearEditorPanel();clearBatchDelete();expireBackspace();++revision;if(pendingRevision){pendingRevision=0;status.clear();update();}}
    HRESULT releaseCompositionOnFocusLoss(){
        // Detach before RequestEditSession: ASYNCDONTCARE may execute immediately
        // or after new input. Its sink callback must not clear the newer buffer.
        ITfComposition* old=composition;ITfContext* oldContext=composingContext;
        composition=nullptr;composingContext=nullptr;selectedPreedit.reset();compositionText.clear();
        if(!old){drop(oldContext);return S_OK;}
        auto finish=new(std::nothrow)EndCompositionSession(old);old->Release();
        if(!finish){drop(oldContext);return E_OUTOFMEMORY;}
        HRESULT result=E_FAIL,h=oldContext?oldContext->RequestEditSession(client,finish,TF_ES_ASYNCDONTCARE|TF_ES_READWRITE,&result):E_UNEXPECTED;
        finish->Release();drop(oldContext);return FAILED(h)?h:result;
    }
    void focusLost(){
        pendingHostEdit.reset();
        ++focusEpoch;
        clearUppercase();
        clearVoiceUndo();
        clearClipboard();
        clearCalculation();
        learningTimerActive=false;if(popup)KillTimer(popup,LearningTimer);
        cancelLearning();privateInput=false;invalidatePending();caretValid=false;stopVoice(true);buffer.clear();page=0;status.clear();endCandidateUI();
        HRESULT ended=releaseCompositionOnFocusLoss();
        if(FAILED(ended))try{status=L"旧输入文字已保留；编辑器尚未确认结束组合，请检查原输入框";}catch(...){}
        if(popup)ShowWindow(popup,SW_HIDE);
    }
    bool backgroundContext(ITfContext* context){
        if(!manager||!context)return false;
        ITfDocumentMgr* owner=nullptr;
        ITfDocumentMgr* foreground=nullptr;
        const bool background=SUCCEEDED(context->GetDocumentMgr(&owner))&&owner&&
            SUCCEEDED(manager->GetFocus(&foreground))&&foreground&&owner!=foreground;
        drop(foreground);
        drop(owner);
        return background;
    }
    ITfContext* preeditOwner()const{
        if(composingContext)return composingContext;
        return preeditRequest.epoch == focusEpoch ? preeditRequest.context : nullptr;
    }
    bool leaveCompositionFor(ITfContext* next){
        auto* previous=preeditOwner();
        if(!next||!previous||previous==next)return false;
        auto* top=focused();
        const bool current=top==next;
        drop(top);
        if(!current||preeditOwner()!=previous)return false;
        focusLost();
        return true;
    }
    HRESULT request(ITfContext* c,const std::wstring& value,bool finish,bool async=false,bool notify=false,const CandidateProof* proof=nullptr){
        const auto stamp=revision;
        // The first key may be interrupted before TSF returns a composition.
        std::optional<PreeditRequest> dispatch;
        if(!finish)dispatch.emplace(preeditRequest,c,focusEpoch,hostEditRevision);
        const auto generation=voiceGeneration;
        const bool reviewing=!voiceReview.empty();
        const auto notices = backspaceEditRevision;
        if(!c||disabled(c,reviewing?StatusCheck::RequireSuccess:StatusCheck::Usual))return E_FAIL;
        if (!reviewing && (editNotificationDepth || notices != backspaceEditRevision)) {
            ++rejectedKeyEdits;
            return E_ABORT;
        }
        if(stamp!=revision||generation!=voiceGeneration||reviewing!=(!voiceReview.empty()))return E_ABORT;
        auto edit=new(std::nothrow)EditSession(this,c,value,finish,notify,stamp,proof);
        if(!edit)return E_OUTOFMEMORY;
        HRESULT result=E_FAIL;
        LearningWindow watch(learningConfirmations, proof && proof->autoLearn && !reviewing);
        const auto requestResult=c->RequestEditSession(client,edit,
            (async?TF_ES_ASYNCDONTCARE:TF_ES_SYNC)|TF_ES_READWRITE,&result);
        edit->closeNotificationWindow();
        const auto outcome = edit->resolveRequest(requestResult, result, async);
        edit->Release();
        return outcome;
    }
    bool acceptPreeditKey(ITfContext* context){
        const auto stamp=revision;
        const bool protectSelection=static_cast<bool>(selectedPreedit);
        if(SUCCEEDED(request(context,wide(compositionInput(buffer)),false)))return true;
        if(revision!=stamp)return true; // A nested focus change already discarded this key.
        if(!buffer.empty())buffer.pop_back();
        return protectSelection;
    }
    void completeAsync(unsigned long long token,HRESULT result){
        if(token!=revision||token!=pendingRevision)return;
        pendingRevision=0;
        if(SUCCEEDED(result)){
            if(!voiceReview.empty())stopVoice();
            buffer.clear();page=0;finishLearningStatus();
            if(voiceUndo)status=VoiceUndoHint;
        }else if(voiceWriteStarted)status=VoiceWriteUnconfirmedHint;
        else if(!voiceRecovery.empty())status=L"语音位置无法核对；结果暂存，Ctrl+Shift+V 重新定位后再确认";
        else status=L"编辑器拒绝插入，候选和拼音仍保留，可重试";
        update();
    }
    bool acceptsAsync(unsigned long long token)const{return token==revision&&token==pendingRevision&&manager&&loaded;}
    bool commit(ITfContext* c,const std::string& value,bool async=false,const CandidateProof* proof=nullptr){
        if(voiceWriteStarted)return false;
        // A delimiter-only preedit never created a host composition. An empty
        // commit here must clear only local grammar, not the selected document text.
        if(!composition&&!buffer.empty()&&value.empty()&&voiceReview.empty()&&
                (selectedPreedit?composingContext==c:wangshu::mixed::raw(buffer).empty())){
            clearSelectedPreedit();
            buffer.clear();page=0;status.clear();invalidatePending();update();return true;
        }
        learningWriteFailed=false;
        if(async){unsigned long long token=++revision;pendingRevision=token;HRESULT h=request(c,wide(value),true,true,true,proof);if(h==TF_S_ASYNC){if(pendingRevision==token){status=L"正在等待编辑器插入，候选和拼音仍保留";update();}return true;}if(FAILED(h))completeAsync(token,h);return SUCCEEDED(h);}
        const auto stamp=revision, generation=voiceGeneration;
        HRESULT h=request(c,wide(value),true,false,false,proof);
        if(stamp!=revision||generation!=voiceGeneration)return false;
        if(SUCCEEDED(h)){
            if(!voiceReview.empty())stopVoice();
            buffer.clear();page=0;finishLearningStatus();
            if(voiceUndo)status=VoiceUndoHint;
            update();return true;
        }
        if(voiceWriteStarted)status=VoiceWriteUnconfirmedHint;
        else if(!voiceRecovery.empty())status=L"语音位置无法核对；结果暂存，Ctrl+Shift+V 重新定位后再确认";
        else status=L"编辑器暂时不接受输入；请重新聚焦后重试";
        update();return false;
    }
    void clearCalculation(bool endUI=true){
        bool had=!calculation.empty();
        calculation.clear();builtinCandidates.clear();calculationAssociation=false;
        associationPersonalRevision.clear();associationLearningRevision.clear();
        calculationKind=wangshu::context_math::Kind::Value;
        calculationPosition.reset();drop(calculationTarget);++calculationGeneration;
        stopPrediction();
        if(had&&endUI)endCandidateUI();
    }
    void stopPrediction(){
        predictionRequest.reset();
        if(predictionWindow)KillTimer(predictionWindow,PredictionTimer);
        for(auto* slot : {&predictionWork,&predictionEnhancement}){
            if(!*slot)continue;
            (*slot)->cancel();
            if((*slot)->ready())slot->reset();
        }
    }
    void destroyPredictionWindow(){
        if (predictionMailbox) {
            predictionMailbox->revoke();
            predictionMailbox.reset();
        }
        if(!predictionWindow)return;
        std::lock_guard<std::mutex> lock(predictionWindowGate);
        DestroyWindow(predictionWindow);
        predictionWindow=nullptr;
        if(--predictionWindowCount==0)UnregisterClassW(PredictionWindowClass,moduleHandle);
    }
    bool predictionCurrent(const PredictionRequest& request){
        auto current=[&]{
            return manager&&loaded&&predictionRequest.get()==&request&&
                request.generation==calculationGeneration&&request.revision==revision&&
                request.epoch==focusEpoch&&request.modes==candidateModes()&&
                GetTickCount64()<=request.expires&&!composition&&buffer.empty()&&
                !listening&&voiceReview.empty()&&!noLearn&&!privateInput;
        };
        if(!current()||disabled(request.target.get(),StatusCheck::RequireSuccess))return false;
        ITfContext* target=focused();
        bool matches=target==request.target.get();
        drop(target);
        return matches&&current();
    }
    bool predictionSettingsCurrent(const PredictionRequest& request){
        if(!personalStore)return false;
        auto settings = personalStore->readPredictionSettings();
        return settings.flags.enabled(request.numericPanel) && settings.revision == request.settings;
    }
    bool ensurePredictionWindow(){
        if(!predictionWindow){
            std::lock_guard<std::mutex> lock(predictionWindowGate);
            WNDCLASSW window{};
            window.lpfnWndProc=WindowProc;window.hInstance=moduleHandle;
            window.lpszClassName=PredictionWindowClass;
            if(!predictionWindowCount&&!RegisterClassW(&window))return false;
            predictionWindow=CreateWindowExW(0,window.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,
                                             nullptr,moduleHandle,this);
            if(predictionWindow)++predictionWindowCount;
            else if(!predictionWindowCount)UnregisterClassW(PredictionWindowClass,moduleHandle);
        }
        return predictionWindow!=nullptr;
    }
    void requestPrediction(ITfContext* context,std::string settings,unsigned long long generation,
                           unsigned long long requestRevision){
        if(settings.empty()||generation!=calculationGeneration||requestRevision!=revision||
                !manager||!loaded||noLearn||privateInput||!ensurePredictionWindow())return;
        if(generation!=calculationGeneration||requestRevision!=revision)return;
        context->AddRef();
        auto owner=std::shared_ptr<ITfContext>(context,[](ITfContext* value){value->Release();});
        const auto now=GetTickCount64();
        predictionRequest=std::make_shared<PredictionRequest>(PredictionRequest{
            std::move(owner),{},std::move(settings),generation,requestRevision,focusEpoch,
            std::chrono::steady_clock::now() + std::chrono::milliseconds(48),
            now+750,candidateModes(),!chinese,math,{},{},PredictionStage::Base});
        if(!SetTimer(predictionWindow,PredictionTimer,predictionRequest->period,nullptr)){stopPrediction();return;}
        // Only the first eligible request prepares the model. Unlike text queries,
        // this task has no field state and survives typing and focus changes.
        if(chinese&&!math&&predictionProvider.prepare&&!predictionPreparation){
            try{
                predictionPreparation=wangshu::PredictionTask::prepare(predictionProvider.prepare);
            }catch(...){/* An optional preparation failure must not suppress base words. */}
        }
    }
    // Bind each read to the initiating edit and request. A valid field may
    // still belong to a different suggestion after a reentrant host callback.
    std::shared_ptr<const wangshu::voice_position::Snapshot> candidatePosition(
            ITfContext* context, bool builtin, const PredictionRequest* request = nullptr) noexcept {
        if (!context) return {};
        const auto generation = calculationGeneration, epoch = focusEpoch, stamp = revision;
        const auto edits = hostEditRevision, notices = backspaceEditRevision;
        const auto modes = candidateModes();
        const auto depth = editNotificationDepth;
        const auto binding = textEditBinding;
        auto owned = [&] {
            // Only a fresh synchronous request may start during a notification.
            // Existing timers and candidate writes must wait until it returns.
            return manager && loaded && depth == editNotificationDepth && (!depth || !builtin) &&
                binding == textEditBinding && !composition && buffer.empty() &&
                !listening && !voiceSapiStarting && voiceReview.empty() &&
                generation == calculationGeneration && stamp == revision && epoch == focusEpoch &&
                edits == hostEditRevision && notices == backspaceEditRevision && modes == candidateModes() &&
                ((!builtin && math) || (!noLearn && !privateInput)) &&
                (!request || (predictionRequest.get() == request && context == request->target.get() &&
                    request->generation == generation && request->revision == stamp && request->epoch == epoch &&
                    request->modes == modes && GetTickCount64() <= request->expires));
        };
        try {
            auto fresh = std::make_shared<wangshu::voice_position::Snapshot>();
            if (readContextPosition(context, builtin, owned, *fresh) == S_OK) return fresh;
        } catch (...) { /* Optional suggestions may be omitted. */ }
        return {};
    }
    bool predictionModelBusy() const{
        return (predictionPreparation&&!predictionPreparation->ready())||
               (predictionEnhancement&&!predictionEnhancement->ready());
    }
    std::function<void()> predictionWakeup(PredictionRequest& request) noexcept {
        request.wakeId = 0;
        if (!predictionWindow) return {};
        try {
            if (!predictionMailbox)
                predictionMailbox = std::make_shared<PredictionMailbox>(predictionWindow);
            static std::atomic<WPARAM> sequence{0};
            auto id = ++sequence;
            if (!id) id = ++sequence;
            std::function<void()> notify = [mailbox=predictionMailbox,id] { mailbox->notify(id); };
            request.wakeId = id;
            return notify;
        } catch (...) { return {}; }
    }
    bool predictionReady(WPARAM id) const {
        const auto& request = predictionRequest;
        if (!id || !request || id != request->wakeId || !request->position) return false;
        if (request->stage == PredictionStage::Base)
            return predictionWork && predictionWork->ready();
        return request->stage == PredictionStage::Model &&
               predictionEnhancement && predictionEnhancement->ready();
    }
    void pollPrediction() noexcept{
        if (notifyingUI || pollingPrediction) return;
        struct PollGuard {
            bool& busy;
            ~PollGuard() { busy = false; }
        } guard{pollingPrediction};
        pollingPrediction = true;
        auto request=predictionRequest;
        auto stop=[&]{if(predictionRequest==request)stopPrediction();};
        try{
            if (!request) return;
            // Debounce the keystream before calling the editor. A previously
            // queued timer may arrive early even after the request changed.
            const auto now = std::chrono::steady_clock::now();
            const UINT interval = now > request->due + std::chrono::milliseconds(64)
                                  ? 30 : USER_TIMER_MINIMUM;
            if (request->period != interval) {
                if (!predictionWindow || !SetTimer(predictionWindow, PredictionTimer, interval, nullptr)) {
                    stop();
                    return;
                }
                request->period = interval;
            }
            if (now < request->due) return;
            if (!predictionCurrent(*request)) { stop(); return; }
            if(request->stage!=PredictionStage::Base){
                if(predictionModelBusy())return;
            }else if(predictionWork&&!predictionWork->ready())return;
            if(!predictionSettingsCurrent(*request)){stop();return;}
            auto fresh=candidatePosition(request->target.get(), true, request.get());
            if(!fresh||!predictionCurrent(*request)){stop();return;}
            if(!request->position){
                // Capturing the caret and rechecking focus both enter the host.
                // An opt-out there must prevent dispatch, even for the first job.
                if (!predictionSettingsCurrent(*request)) { stop(); return; }
                auto before=std::wstring_view(fresh->text).substr(0,fresh->caret);
                auto lastLine=before.find_last_of(L"\r\n");
                if(lastLine!=std::wstring_view::npos)before.remove_prefix(lastLine+1);
                if(before.empty()||before.size()>256){stop();return;}
                auto after=std::wstring_view(fresh->text).substr(fresh->caret,256);
                if(!after.empty()&&after.back()>=0xd800&&after.back()<=0xdbff)after.remove_suffix(1);
                request->position=std::move(fresh);
                request->before=narrow(std::wstring(before));
                request->after=narrow(std::wstring(after));
                predictionWork=wangshu::PredictionTask::start(sharedEngine,
                    request->before,request->after,request->english,request->numericPanel,predictionWakeup(*request));
                if(!predictionWork)stop();
                return;
            }
            if (!(*fresh == *request->position) || !predictionCurrent(*request) ||
                    !predictionSettingsCurrent(*request)) { stop(); return; }
            if(request->stage==PredictionStage::WaitingForModel){
                if(!beginPredictionEnhancement(*request))stop();
                return;
            }
            if(request->stage==PredictionStage::Model){
                publishPredictionEnhancement(request);
                return;
            }
            if(!predictionWork){stop();return;}
            auto items=predictionWork->take();
            predictionWork.reset();
            if(items.empty()){stop();return;}
            auto ordinary=[](const wangshu::Candidate& item){
                return item.annotation=="语料补全"||item.annotation=="词典补全"||item.annotation=="语料下一词";
            };
            const bool enhance=predictionProvider.enhance&&!request->english&&
                !request->numericPanel&&std::all_of(items.begin(),items.end(),ordinary);
            if(!enhance)stop();
            std::string first=items.front().text;
            std::wstring hint=L"本地补全与下一词 · 点击候选追加";
            calculation=std::move(first);
            builtinCandidates=std::move(items);
            associationLearningRevision=request->settings;
            calculationPosition=std::move(fresh);
            calculationTarget=request->target.get();calculationTarget->AddRef();
            status=std::move(hint);update();
            if(!enhance)return;
            if(!predictionCurrent(*request)){stop();return;}
            request->stage=PredictionStage::WaitingForModel;
            request->expires=std::min(request->expires,GetTickCount64()+350);
            if(!beginPredictionEnhancement(*request))stop();
        }catch(...){stop();}
    }
    bool beginPredictionEnhancement(PredictionRequest& request){
        // An older cancelled invocation can still be returning from a native
        // operation. Keep the current base visible and retry on the next poll.
        if(predictionModelBusy())return true;
        // The host may have changed preferences while showing the base list.
        if (!predictionSettingsCurrent(request)) return false;
        predictionEnhancement=wangshu::PredictionTask::enhance(predictionProvider.enhance,builtinCandidates,
            request.before,request.after,predictionWakeup(request));
        if(!predictionEnhancement)return false;
        request.stage=PredictionStage::Model;
        return true;
    }
    void publishPredictionEnhancement(const std::shared_ptr<PredictionRequest>& request){
        auto stop=[&]{if(predictionRequest==request)stopPrediction();};
        if(!predictionEnhancement||builtinCandidates.empty()||calculationTarget!=request->target.get()){
            stop();return;
        }
        auto items=predictionEnhancement->take();
        if(items.empty()||items.size()>8||items.front().text!=builtinCandidates.front().text){
            stop();return;
        }
        const auto same=[](const auto& a,const auto& b){return a.text==b.text&&a.annotation==b.annotation;};
        if(items.size()==builtinCandidates.size()&&
                std::equal(items.begin(),items.end(),builtinCandidates.begin(),same)){stop();return;}
        for(const auto& original:builtinCandidates){
            if(std::none_of(items.begin(),items.end(),[&](const auto& item){return same(item,original);})){
                stop();return;
            }
        }
        // Retire the host's old object before indexes can refer to a different
        // word. The host's EndUIElement callback can change focus reentrantly.
        endCandidateUI(false);
        if(!predictionCurrent(*request)){stop();return;}
        auto fresh=candidatePosition(request->target.get(), true, request.get());
        if (!fresh || !(*fresh == *request->position) || !predictionCurrent(*request) ||
                !predictionSettingsCurrent(*request)) { stop(); return; }
        stop();
        ++calculationGeneration;
        builtinCandidates=std::move(items);
        update();
    }
    void requestCalculation(ITfContext* c,bool cursorMovement) noexcept{try{
        bool had=!calculation.empty();clearCalculation();if(had)status.clear();
        if(!c||disabled(c,StatusCheck::RequireSuccess)||!buffer.empty()||composition||listening||!voiceReview.empty()||(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_COMLESS|TF_TMAE_CONSOLE))){if(had)update();return;}
        ITfContext* current=focused();bool here=current==c;drop(current);if(!here){if(had)update();return;}
        // Disabled means no optional context read; no-learn also suppresses this
        // explicitly personal feature, without changing deterministic math.
        auto generation=calculationGeneration,requestRevision=revision;
        bool associationsEnabled=false;
        std::string builtinSettings;
        if(!noLearn&&!privateInput){try{
            if(!personalStore)personalStore=std::make_unique<wangshu::WindowsPersonalStore>();
            auto settings = personalStore->readPredictionSettings();
            if (!cursorMovement || settings.flags.cursor) {
                associationsEnabled = phrasesEnabled(settings.flags);
                if (settings.flags.enabled(math)) builtinSettings = std::move(settings.revision);
            }
        }catch(...){}}
        if(!math&&!associationsEnabled){
            requestPrediction(c,std::move(builtinSettings),generation,requestRevision);
            if(had)update();return;
        }
        auto before = candidatePosition(c, false);
        if (!before) { if (had) update(); return; }
        auto answer=math?wangshu::numeric::atCaret(before->text,before->caret):wangshu::numeric::Result{};
        bool association=false;std::string personalRevision,learningRevision;
        auto answerKind=wangshu::context_math::Kind::Value;
        if(math&&!answer.ready&&before->caret>0&&before->caret<=before->text.size()){
            // Full bounded capture is kept intact for stale checks. Never truncate
            // earlier definitions to manufacture an unambiguous context.
            std::wstring_view document(before->text);
            auto split=document.find_last_of(L"\n;；",before->caret-1);
            auto from=split==std::wstring_view::npos?0:split+1;
            auto context=split==std::wstring_view::npos?std::wstring_view{}:document.substr(0,split);
            auto expression=document.substr(from,before->caret-from);
            auto suggested=wangshu::context_math::suggest(context,expression);
            if(suggested.status==wangshu::context_math::Status::Ready&&suggested.candidate){
                answer.ready=true;answer.text=std::move(suggested.candidate->text);answerKind=suggested.candidate->kind;
            }
        }
        if (!answer.ready && associationsEnabled && !noLearn && !privateInput) {
            try{
                if(!personalStore)personalStore=std::make_unique<wangshu::WindowsPersonalStore>();
                auto settings = personalStore->readPredictionSettings();
                if (phrasesEnabled(settings.flags) && (!cursorMovement || settings.flags.cursor)) {
                    auto manual=personalStore->readFresh();
                    if(!manual.fromBackup){std::vector<std::wstring> phrases;for(const auto& value:manual.data.phrases)phrases.push_back(wide(value.text));
                        auto suggestion=wangshu::phrase_association::suggest(before->text,before->caret,phrases);
                        if(suggestion){answer.ready=true;answer.text=*suggestion;association=true;personalRevision=manual.revision;learningRevision=settings.revision;}
                    }
                }
            }catch(...){/* Unreadable settings/data never enable associations. */}
        }
        if(!answer.ready){
            requestPrediction(c,std::move(builtinSettings),generation,requestRevision);
            if(had)update();return;
        }
        // Compute from immutable text, then re-read the same host before publication.
        if(answer.ready){
            auto fresh = candidatePosition(c, false);
            if (!fresh || !(*fresh == *before)) { if (had) update(); return; }
        }
        current=focused();here=current==c;drop(current);
        if(!answer.ready||!here||generation!=calculationGeneration||requestRevision!=revision||!manager||!loaded||(!math&&!association)|| (association&&(noLearn||privateInput))){if(had)update();return;}
        if (association && !phraseSourceCurrent(personalRevision, learningRevision)) {
            if (had) update();
            return;
        }
        calculationAssociation=association;associationPersonalRevision=std::move(personalRevision);associationLearningRevision=std::move(learningRevision);
        calculation=narrow(answer.text);calculationKind=answerKind;calculationPosition=std::move(before);calculationTarget=c;c->AddRef();
        status=association?L"本地常用语联想：点击候选追加；空格/Enter仍交给输入框":answerKind==wangshu::context_math::Kind::Substitution?L"点击代入候选追加表达式；尚未求出数值，Enter/空格仍交给输入框":L"点击计算候选追加精确结果；Enter/空格仍交给输入框";update();
    }catch(...){clearCalculation();update();}}
    bool selectCalculation(ITfContext* c,const CandidateProof& proof,std::string value,bool async){
        // The host can dispatch a candidate action before its edit notice
        // has told us whether the displayed position has expired.
        if(editNotificationDepth||value.empty()||!validCandidate(c,proof)||!currentGesture(proof.popupGesture)||
           proof.calculationGeneration!=calculationGeneration)return false;
        stopPrediction();
        auto token=++revision;pendingRevision=0;auto session=new(std::nothrow)CalculationSession(this,c,proof,std::move(value),token);if(!session)return false;
        HRESULT result=E_FAIL,h=c->RequestEditSession(client,session,(async?TF_ES_ASYNCDONTCARE:TF_ES_SYNC)|TF_ES_READWRITE,&result);session->Release();
        if(FAILED(h)||FAILED(result)){if(token==revision&&proof.calculationGeneration==calculationGeneration){status=L"编辑器未确认计算结果写入；请核对原文，未自动重试";update();}return false;}
        return true;
    }
    HRESULT applyCalculation(ITfContext* c,TfEditCookie cookie,const CandidateProof& proof,
                             const std::string& value,unsigned long long token){
        auto before=calculationPosition;
        auto current=[&]{
            // A previously queued edit can also run inside that notification.
            return !editNotificationDepth&&before&&token==revision&&proof.calculationGeneration==calculationGeneration&&
                before==calculationPosition&&c==calculationTarget&&!composition&&buffer.empty()&&
                !listening&&voiceReview.empty();
        };
        if(!current()||(!math&&!proof.association&&!proof.builtin)||!validCandidate(c,proof)||!current())return E_ABORT;
        const auto edits = hostEditRevision, notices = backspaceEditRevision;
        auto owned = [&] {
            return current() && manager && loaded && proof.epoch == focusEpoch &&
                proof.modes == candidateModes() && currentGesture(proof.popupGesture) &&
                edits == hostEditRevision && notices == backspaceEditRevision;
        };
        auto writable = [&] {
            if (!owned() || !holdsWriteLock(c) || !owned()) return false;
            auto* top = focused();
            const bool here = top == c;
            drop(top);
            return here && owned() && !disabled(c, StatusCheck::RequireSuccess) && owned();
        };
        VoiceGuard privacy(c, proof.builtin);
        auto allowed = [&](ITfRange* span = nullptr) {
            return writable() && privacy.check(cookie, span) == S_OK && writable();
        };
        auto matches = [&] {
            wangshu::voice_position::Snapshot snapshot;
            return allowed() &&
                wangshu::voice_position::captureChecked(c, cookie, snapshot, false, allowed) == S_OK &&
                snapshot == *before && allowed();
        };
        if (!matches()) return E_ABORT;
        ITfInsertAtSelection* insert = nullptr;
        HRESULT h = c->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insert));
        if (h != S_OK || !insert || !owned()) {
            drop(insert);
            return E_ABORT;
        }
        ITfRange* raw = nullptr;
        h = insert->InsertTextAtSelection(cookie, TF_IAS_QUERYONLY, L"", 0, &raw);
        insert->Release();
        wangshu::voice_position::Range range(raw);
        if (h != S_OK || !range || !allowed()) return E_ABORT;
        // The insertion query can move both the live selection and the range.
        // Recheck the original document and bind the actual write to that caret.
        auto sameCaret = [&] {
            return wangshu::grapheme_backspace::sameCaret(c, cookie, range.get());
        };
        const auto text = wide(value);
        if (!sameCaret() || !owned() || !validCandidate(c, proof) || !matches() ||
            !sameCaret() || !allowed() || !predictionSourceCurrent(proof) || !owned()) return E_ABORT;
        h = range->SetText(cookie, 0, text.c_str(), static_cast<LONG>(text.size()));
        // A confirmed applied write is never replayed, even if the host changed
        // focus/session during it. Do not move old carets or clear newer UI.
        if(!current())return h;
        if(SUCCEEDED(h)){
            bool placed = false;
            wangshu::voice_position::Range end;
            if (allowed() && wangshu::voice_position::clone(range.get(), end) == S_OK &&
                    end->Collapse(cookie, TF_ANCHOR_END) == S_OK && allowed()) {
                TF_SELECTION position{end.get(), {TF_AE_NONE, FALSE}};
                placed = c->SetSelection(cookie, 1, &position) == S_OK;
            }
            if(!current())return h;
            std::shared_ptr<const wangshu::voice_position::Snapshot> expectedAfter;
            if(placed&&proof.builtin){
                try{
                    auto expected=std::make_shared<wangshu::voice_position::Snapshot>(*before);
                    expected->text.insert(expected->caret,text);
                    expected->caret+=text.size();
                    expectedAfter=std::move(expected);
                }catch(const std::bad_alloc&){/* Follow-up work is optional after an applied write. */}
            }
            const auto epoch=focusEpoch;
            clearCalculation();
            if(revision!=token||focusEpoch!=epoch||calculationGeneration!=proof.calculationGeneration+1)return h;
            if(expectedAfter&&c==textEditContext&&canRefreshHostEdit())
                queueHostRefresh(false,std::move(expectedAfter));
            status=placed?(proof.builtin?L"已追加本地联想":proof.association?L"已追加本地常用语候选":proof.calculationKind==wangshu::context_math::Kind::Substitution?L"已追加代入表达式；未知变量保持原样":L"已追加精确计算结果"):L"候选已写入；编辑器未确认光标，请检查原文";update();
        }else{status=L"编辑器未确认候选写入；请核对原文，未自动重试";update();}
        return h;
    }
    static bool ctrl(){return (GetKeyState(VK_CONTROL)&0x8000)!=0;}
    static bool shift(){return (GetKeyState(VK_SHIFT)&0x8000)!=0;}
    bool ownsBackspace(unsigned long long stamp, unsigned long long epoch) const {
        return manager && loaded && revision == stamp && focusEpoch == epoch && !composition &&
            buffer.empty() && !listening && voiceReview.empty() && !privateInput &&
            !(activationFlags & (TF_TMAE_SECUREMODE | TF_TMAE_COMLESS | TF_TMAE_CONSOLE));
    }
    bool backspaceCurrent(ITfContext* context,unsigned long long stamp,unsigned long long epoch,
                          StatusCheck check=StatusCheck::Usual) {
        if(!context||!ownsBackspace(stamp,epoch)||disabled(context,check))return false;
        auto* target=focused();
        const bool focusedContext=target==context;
        drop(target);
        return focusedContext&&ownsBackspace(stamp,epoch);
    }
    static bool plainBackspace(){
        return !ctrl()&&!shift()&&!(GetKeyState(VK_MENU)&0x8000);
    }
    HRESULT runSynchronousEdit(ITfContext* context, DWORD access,
                               std::function<HRESULT(TfEditCookie)> action, bool exact = false) {
        auto* session=new(std::nothrow)SynchronousEditSession(std::move(action));
        if(!session)return E_OUTOFMEMORY;
        HRESULT result=E_FAIL;
        auto requested=context->RequestEditSession(client,session,TF_ES_SYNC|access,&result);
        session->disarm();
        session->Release();
        if(FAILED(requested))return requested;
        if (exact && requested != S_OK) return E_ABORT;
        return result==TF_S_ASYNC?E_ABORT:result;
    }
    bool deletionCurrent(ITfContext* context, unsigned long long stamp,
                         unsigned long long epoch, unsigned long long edit) {
        return !editNotificationDepth && edit == backspaceEditRevision &&
            backspaceCurrent(context,stamp,epoch,StatusCheck::RequireSuccess) &&
            edit == backspaceEditRevision;
    }
    bool ownsDeletion(const BackspaceClaim& claim) const {
        return activeBackspace && !activeBackspace->cancelled && !editNotificationDepth &&
            claim.editRevision == backspaceEditRevision && ownsBackspace(claim.revision,claim.epoch);
    }
    std::unique_ptr<BackspaceClaim> prepareBackspace(ITfContext* context,LPARAM message) noexcept {
        try{
            const auto stamp=revision, epoch=focusEpoch, edit=backspaceEditRevision;
            if(!plainBackspace()||!deletionCurrent(context,stamp,epoch,edit))return {};
            context->AddRef();
            auto owner=std::shared_ptr<ITfContext>(context,[](ITfContext* value){value->Release();});
            std::optional<wangshu::grapheme_backspace::Plan> plan;
            auto result=runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie)->HRESULT{
                VoiceGuard guard(context,true);
                auto current=[&]{return deletionCurrent(context,stamp,epoch,edit);};
                if(!current()||FAILED(guard.DoEditSession(cookie))||!current())return E_ABORT;
                // Status and focus queries may change the input scope themselves.
                // Check the scope after those callbacks, before each text read.
                auto allowed=[&](ITfRange* span = nullptr) {
                    return current() && SUCCEEDED(guard.DoEditSession(cookie)) &&
                        current() && SUCCEEDED(guard.check(cookie, span)) &&
                        !editNotificationDepth && backspaceEditRevision==edit && ownsBackspace(stamp,epoch);
                };
                auto caret=wangshu::grapheme_backspace::collapsedCaret(context,cookie);
                if(!caret||!wangshu::grapheme_backspace::complexNeighbor(cookie,caret.get(),allowed)||
                    !allowed())return E_ABORT;
                plan=wangshu::grapheme_backspace::prepare(context,cookie,caret.get(),allowed);
                if(!plan||FAILED(guard.DoEditSession(cookie)))return E_ABORT;
                return S_OK;
            });
            if(FAILED(result)||!plan||!deletionCurrent(context,stamp,epoch,edit))return {};
            return std::make_unique<BackspaceClaim>(BackspaceClaim{
                std::move(owner),std::move(*plan),stamp,epoch,edit,message});
        }catch(...){return {};}
    }
    void applyBackspace(ITfContext* context,LPARAM message,const BackspaceClaim& claim) noexcept {
        try{
            auto current=[&]{
                return ownsDeletion(claim)&&deletionCurrent(context,claim.revision,claim.epoch,claim.editRevision)&&
                    ownsDeletion(claim);
            };
            if(context!=claim.owner.get()||message!=claim.message||!plainBackspace()||!current())return;
            const auto& plan=claim.plan;
            const auto result=runSynchronousEdit(context,TF_ES_READWRITE,[&](TfEditCookie cookie)->HRESULT{
                // Check the actual TSF client lock inside DoEditSession. A successful
                // request alone cannot establish ownership across reentrant calls.
                auto locked=[&] {
                    BOOL own=FALSE;
                    return ownsDeletion(claim) && context->InWriteSession(client,&own)==S_OK &&
                        own && ownsDeletion(claim);
                };
                VoiceGuard guard(context,true);
                if(!locked()||!current()||FAILED(guard.DoEditSession(cookie))||!current())return E_ABORT;
                auto caret=wangshu::grapheme_backspace::collapsedCaret(context,cookie);
                if(!caret||plan.insideCluster)return E_ABORT;
                wangshu::voice_position::Snapshot before;
                // Lock and status queries can change the field. End each chunk's
                // checks with its scope and local ownership, including on readback.
                auto allowed=[&](ITfRange* span = nullptr) {
                    return locked() && current() && SUCCEEDED(guard.DoEditSession(cookie)) &&
                        current() && locked() && SUCCEEDED(guard.check(cookie, span)) && ownsDeletion(claim);
                };
                if(FAILED(wangshu::voice_position::captureChecked(context,cookie,before,false,allowed))||!(before==plan.before)||
                    !current()||FAILED(guard.DoEditSession(cookie))||!current()||
                    !wangshu::grapheme_backspace::sameCaret(context,cookie,caret.get()))return E_ABORT;
                auto range=wangshu::grapheme_backspace::deletionRange(cookie,caret.get(),plan,allowed);
                // Reading the deletion range can reenter the editor. Check the
                // current scope before taking the final text and caret snapshot.
                if(!range||!current()||FAILED(guard.DoEditSession(cookie))||!current()||
                    !wangshu::grapheme_backspace::sameCaret(context,cookie,caret.get()))return E_ABORT;
                if(!wangshu::grapheme_backspace::confirmTarget(context,cookie,caret.get(),before,allowed)||
                    !locked())return E_ABORT;
                // The target can change during the final scope or status callbacks.
                // Check its content and both adjacent scalars against the plan.
                if(!wangshu::grapheme_backspace::matchesBoundary(cookie,range.get(),plan,allowed))return E_ABORT;
                auto target=wangshu::grapheme_backspace::plannedRange(context,cookie,plan.begin,before.caret);
                LONG relation=1;
                if(!target||!allowed(range.get())||
                    !wangshu::grapheme_backspace::sameDocumentExtent(context,cookie,before.text.size())||
                    !wangshu::grapheme_backspace::stillAtOffsets(context,cookie,target.get(),plan.begin,before.caret)||
                    !wangshu::grapheme_backspace::sameCaret(context,cookie,caret.get())||
                    range->CompareEnd(cookie,caret.get(),TF_ANCHOR_END,&relation)!=S_OK||relation||
                    !wangshu::grapheme_backspace::sameBounds(cookie,range.get(),target.get())||
                    !ownsDeletion(claim))return E_ABORT;
                auto expected=before.text;
                expected.erase(plan.begin,before.caret-plan.begin);
                const auto result=range->SetText(cookie,0,L"",0);
                // Once a write was attempted, the key is consumed even if the host rejects or partly applies it.
                if(FAILED(result)||!locked()||!allowed())return E_ABORT;
                if(FAILED(range->Collapse(cookie,TF_ANCHOR_START))||!allowed())return E_ABORT;
                // SetText may leave the caret at either anchor. Bind the one actually
                // observed; a scope or focus query can synchronously move the selection.
                ITfRange* observed=range.get();
                auto anchored=[&](ITfRange* span = nullptr) {
                    return allowed(span) && wangshu::grapheme_backspace::sameCaret(context,cookie,observed) &&
                        ownsDeletion(claim);
                };
                if(!wangshu::grapheme_backspace::sameCaret(context,cookie,observed)){
                    // The old anchor may be beyond the shortened document. Check
                    // the whole text without using that anchor as a prefix limit.
                    observed=caret.get();
                    if(!anchored() ||
                       !wangshu::grapheme_backspace::matchesDocument(context,cookie,expected,anchored))return E_ABORT;
                    // The collapsed repair range can move while reading back the document.
                    auto destination=wangshu::grapheme_backspace::plannedRange(context,cookie,plan.begin,plan.begin);
                    if(!destination||!anchored()||
                       !wangshu::grapheme_backspace::sameBounds(cookie,range.get(),destination.get())||
                       !ownsDeletion(claim))return E_ABORT;
                    TF_SELECTION selection{range.get(),{TF_AE_NONE,FALSE}};
                    if(FAILED(context->SetSelection(cookie,1,&selection)))return E_ABORT;
                    observed=range.get();
                }
                // A host that already placed the caret needs no selection write.
                if(!anchored())return E_ABORT;
                wangshu::voice_position::Snapshot after;
                if(FAILED(wangshu::voice_position::captureChecked(context,cookie,after,false,anchored))||
                    after.text!=expected||after.caret!=plan.begin||!anchored())return E_ABORT;
                return S_OK;
            });
            // A normal own-client OnEndEdit can arrive after DoEditSession returns.
            // It retires the proof, but the same key still owns local UI cleanup.
            if(!backspaceCurrent(context,claim.revision,claim.epoch))return;
            clearCalculation();
            invalidatePending();
            status=SUCCEEDED(result)?L"":plan.insideCluster?L"请将光标移到字符边界后退格":L"无法确认整簇退格，请核对原文";
            update();
        }catch(...){/* The claim was already consumed. */}
    }
#include "batch_delete.inc"
#include "editor_panel.inc"
    static char character(WPARAM key){if(key>='A'&&key<='Z')return static_cast<char>((shift()!=((GetKeyState(VK_CAPITAL)&1)!=0))?key:key+('a'-'A'));BYTE state[256];GetKeyboardState(state);wchar_t out[4]{};int n=ToUnicode(static_cast<UINT>(key),MapVirtualKeyW(static_cast<UINT>(key),MAPVK_VK_TO_VSC),state,out,4,4);return n==1&&out[0]>=32&&out[0]<127?static_cast<char>(out[0]):0;}
    static bool uppercaseShortcut(WPARAM key){
        return key=='U'&&ctrl()&&shift()&&!(GetKeyState(VK_MENU)&0x8000);
    }
    static wchar_t uppercaseLetter(WPARAM key){
        if(key<'A'||key>'Z')return 0;
        BYTE state[256]{};
        wchar_t result[4]{};
        if(!GetKeyboardState(state)||ToUnicode(static_cast<UINT>(key),MapVirtualKeyW(static_cast<UINT>(key),MAPVK_VK_TO_VSC),
                                             state,result,4,4)!=1)return 0;
        const auto letter=result[0];
        if(letter>=L'a'&&letter<=L'z')return static_cast<wchar_t>(letter-(L'a'-L'A'));
        return letter>=L'A'&&letter<=L'Z'?letter:0;
    }
    void clearUppercase(){
        uppercaseLatch.reset();
        // A claimed keyboard event must still be consumed after a focus change.
        // Discard the old document and context while retaining only its key identity.
        if(uppercaseClaim){uppercaseClaim->latch.reset();uppercaseClaim->position.reset();uppercaseClaim->input.clear();}
        if(status==UppercaseHint)status.clear();
    }
    bool uppercaseEligible(ITfContext* context){
        if(!context||!loaded||math||privateInput||clipboardPanel||listening||!voiceReview.empty()||
           (activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_COMLESS|TF_TMAE_CONSOLE)))return false;
        if(chinese?(!wangshu::mixed::active(buffer)||buffer.size()>=128):(!buffer.empty()||composition))return false;
        return !disabled(context);
    }
    bool uppercaseCurrent(ITfContext* context,const UppercaseLatch& latch){
        if(context!=latch.owner.get()||latch.epoch!=focusEpoch||latch.directEnglish==chinese||
           !uppercaseEligible(context))return false;
        auto* top=focused();
        const bool same=top==context;
        drop(top);
        return same&&latch.epoch==focusEpoch&&latch.directEnglish!=chinese;
    }
    HRESULT uppercasePosition(ITfContext* context,TfEditCookie cookie,wangshu::voice_position::Snapshot& value){
        VoiceGuard scope(context,true);
        const auto initial = scope.DoEditSession(cookie);
        if (FAILED(initial)) return initial;
        auto readable = [&](ITfRange* span) { return scope.check(cookie, span) == S_OK; };
        auto snapshot = wangshu::voice_position::captureChecked(context, cookie, value, false, readable);
        return FAILED(snapshot) ? snapshot : scope.DoEditSession(cookie);
    }
    bool canArmUppercase(ITfContext* context){
        return runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie)->HRESULT{
            VoiceGuard guard(context,true);
            if(FAILED(guard.DoEditSession(cookie)))return E_ACCESSDENIED;
            return wangshu::grapheme_backspace::collapsedCaret(context,cookie)?S_OK:E_ABORT;
        })==S_OK;
    }
    bool claimUppercase(ITfContext* context,WPARAM key,LPARAM message) noexcept {
        try{
            if(uppercaseClaim&&uppercaseClaim->key==key&&uppercaseClaim->message==message)return true;
            uppercaseClaim.reset();
            const auto stamp=revision;
            if(uppercaseShortcut(key)){
                if(!uppercaseEligible(context))return false;
                if(auto armed=uppercaseLatch){
                    if(uppercaseCurrent(context,*armed)&&revision==stamp){
                        uppercaseClaim=UppercaseKey{key,message,std::move(armed),{},buffer};
                        return true;
                    }
                    clearUppercase();
                }
                context->AddRef();
                std::shared_ptr<ITfContext> owner(context,[](ITfContext* value){value->Release();});
                auto latch=std::make_shared<UppercaseLatch>(UppercaseLatch{std::move(owner),focusEpoch,!chinese});
                if(!uppercaseCurrent(context,*latch)||revision!=stamp)return false;
                if(!canArmUppercase(context)||!uppercaseCurrent(context,*latch)||revision!=stamp)return false;
                uppercaseClaim=UppercaseKey{key,message,std::move(latch),{},buffer};
                return true;
            }
            auto latch=uppercaseLatch;
            if(!latch)return false;
            if(!uppercaseCurrent(context,*latch)||key==VK_ESCAPE||key==VK_CAPITAL||key==VK_TAB||
               key==VK_RETURN||key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN||
               key==VK_HOME||key==VK_END||key==VK_PRIOR||key==VK_NEXT||
               (!voiceModifier(key)&&(ctrl()||(GetKeyState(VK_MENU)&0x8000)||(key==VK_SPACE&&shift())))){
                clearUppercase();update();return false;
            }
            const auto letter=uppercaseLetter(key);
            if(!letter)return false;
            wangshu::voice_position::Snapshot position;
            const auto input=buffer;
            const auto read=runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie){
                return uppercasePosition(context,cookie,position);
            });
            if(read!=S_OK||position.text.size()>=wangshu::voice_position::MaxUnits||
               uppercaseLatch!=latch||revision!=stamp||buffer!=input||!uppercaseCurrent(context,*latch)){
                if(uppercaseLatch==latch){clearUppercase();update();}
                return false;
            }
            uppercaseClaim=UppercaseKey{key,message,std::move(latch),std::move(position),input,letter};
            return true;
        }catch(...){clearUppercase();return false;}
    }
    void applyUppercase(ITfContext* context,const UppercaseKey& claimed) noexcept {
        try{
            const auto& latch=claimed.latch;
            if(!latch||!uppercaseCurrent(context,*latch)||buffer!=claimed.input)return;
            if(!claimed.position){
                if(!uppercaseShortcut(claimed.key)||(claimed.message&PreviousKeyDown))return;
                if(uppercaseLatch==latch)clearUppercase();
                else{
                    const auto stamp=revision;
                    if(!canArmUppercase(context)||!uppercaseCurrent(context,*latch)||revision!=stamp)return;
                    uppercaseLatch=latch;
                    status=UppercaseHint;
                }
                update();return;
            }
            if(uppercaseLatch!=latch||ctrl()||(GetKeyState(VK_MENU)&0x8000))return;
            clearUppercase();clearCalculation();invalidatePending();
            const auto stamp=revision;
            const char letter=static_cast<char>(claimed.letter);
            const auto next=buffer+letter;
            const auto value=latch->directEnglish?std::wstring(1,static_cast<wchar_t>(letter)):wide(wangshu::mixed::raw(next));
            auto expected=*claimed.position;
            expected.text.insert(expected.caret,1,static_cast<wchar_t>(letter));
            ++expected.caret;
            auto current=[&]{return revision==stamp&&buffer==claimed.input&&uppercaseCurrent(context,*latch)&&revision==stamp;};
            const auto applied=runSynchronousEdit(context,TF_ES_READWRITE,[&](TfEditCookie cookie)->HRESULT{
                if(!current())return E_ABORT;
                const auto result=edit(context,cookie,value,latch->directEnglish,nullptr,nullptr,&claimed,&stamp);
                if(FAILED(result)||!current())return E_ABORT;
                wangshu::voice_position::Snapshot actual;
                if(FAILED(uppercasePosition(context,cookie,actual))||!(actual==expected)||!current())return E_ABORT;
                return S_OK;
            });
            if(!current())return;
            if(applied==S_OK&&!latch->directEnglish){buffer=next;page=0;}
            status=applied==S_OK?L"":L"未能确认单次大写写入，请核对原文";
            update();
        }catch(...){/* A claimed key never falls back after an uncertain write. */}
    }
    static bool voiceModifier(WPARAM key){
        return key==VK_CONTROL||key==VK_LCONTROL||key==VK_RCONTROL||
               key==VK_SHIFT||key==VK_LSHIFT||key==VK_RSHIFT;
    }
    static bool voiceUndoShortcut(WPARAM key){
        return key=='Z'&&ctrl()&&shift()&&!(GetKeyState(VK_MENU)&0x8000);
    }
    void clearVoiceUndo(){
        ++voiceUndoGeneration;
        auto retired=std::move(voiceUndo);
        if(popup)KillTimer(popup,VoiceUndoTimer);
        if(status==VoiceUndoHint)status.clear();
    }
    bool holdsWriteLock(ITfContext* context) const {
        BOOL active=FALSE;
        return context&&context->InWriteSession(client,&active)==S_OK&&active;
    }

    bool placeVoiceCaret(ITfContext* context,TfEditCookie cookie,ITfRange* written,
                         const std::wstring& inserted,unsigned long long generation,
                         unsigned long long stamp,unsigned long long epoch) {
        const auto bound=voicePosition;
        const auto edits=backspaceEditRevision;
        const auto transaction = transactionRevision;
        auto current=[&]{
            return transaction == transactionRevision &&
                bound&&bound==voicePosition&&voiceWriteStarted&&!voicePositionEdited&&
                context==voiceTarget&&generation==voiceGeneration&&stamp==revision&&
                epoch==focusEpoch&&!composition&&!editNotificationDepth&&edits==backspaceEditRevision;
        };
        if(!current())return false;
        auto edit=wangshu::clipboard_edit::insert(*bound,inserted);
        if(!edit)return false;
        VoiceGuard guard(context);
        auto allowed=[&](ITfRange* span = nullptr) {
            if(!current()||!holdsWriteLock(context)||!current()||
               disabled(context,StatusCheck::RequireSuccess)||!current())return false;
            auto* target=focused();
            const bool here=target==context;
            drop(target);
            return here&&current()&&guard.check(cookie, span)==S_OK&&current();
        };
        return wangshu::clipboard_edit::finishPlacement(context,cookie,written,edit->after,allowed,current);
    }

    bool confirmVoiceWrite(ITfContext* context,TfEditCookie cookie,const std::wstring& inserted,
                           unsigned long long generation,unsigned long long stamp,bool accepted) noexcept {
        bool confirmed=false;
        try{
            auto bound=voicePosition;
            if(!bound||voicePositionEdited||composition||generation!=voiceGeneration||stamp!=revision||context!=voiceTarget)return false;
            const auto epoch=focusEpoch,edits=backspaceEditRevision;
            const auto transaction = transactionRevision;
            auto current=[&]{return transaction == transactionRevision &&
                                    !editNotificationDepth&&edits==backspaceEditRevision&&
                                    !voicePositionEdited&&epoch==focusEpoch&&stamp==revision&&generation==voiceGeneration&&
                                    context==voiceTarget&&bound==voicePosition;};
            VoiceGuard guard(context);
            auto readable=[&](ITfRange* span = nullptr) {
                if(!current()||!holdsWriteLock(context)||!current()||
                   disabled(context,StatusCheck::RequireSuccess)||!current())return false;
                const auto allowed=guard.check(cookie, span);
                if(!current())return false;
                if(allowed==E_ACCESSDENIED){
                    updateInputPrivacy(true);
                    voiceRecovery.clear();
                    stopVoice();
                }
                return SUCCEEDED(allowed);
            };
            if(!readable()||!accepted)return false;
            auto edit=wangshu::clipboard_edit::insert(*bound,inserted);
            if(!edit)return false;
            wangshu::voice_position::Snapshot actual;
            if(FAILED(wangshu::voice_position::captureChecked(context,cookie,actual,false,readable))||!(actual==edit->after)||
               !current()||!readable())return false;
            auto* focusedContext=focused();
            const bool same=focusedContext==context;
            drop(focusedContext);
            if(!same||!current())return false;
            confirmed=true;
            // Use an existing grapheme boundary strictly inside the speech.
            // A single cluster has no such point. Never split a surrogate
            // pair or attach this proof to neighboring text.
            wangshu::voice_position::Range interior;
            size_t offset=0;
            auto boundaries=wangshu::grapheme::boundaries(
                std::u16string(actual.text.begin(),actual.text.end()));
            if(!boundaries)return true;
            const auto point=std::upper_bound(boundaries->begin(),boundaries->end(),bound->caret);
            if(point!=boundaries->end()&&*point<actual.caret){
                offset=*point;
                interior=wangshu::grapheme_backspace::plannedRange(context,cookie,offset,offset);
                if(!interior||!readable())return true;
            }
            makeWindow();
            const auto expires=GetTickCount64()+20000;
            if(!popup||!SetTimer(popup,VoiceUndoTimer,20000,nullptr)||!current())return true;
            context->AddRef();
            std::shared_ptr<ITfContext> owner(context,[](ITfContext* value){value->Release();});
            if(!current())return true;
            wangshu::clipboard_edit::Edit reverse{bound->caret,actual.caret,L"",*bound};
            voiceUndo=std::make_unique<VoiceUndo>(VoiceUndo{
                std::move(owner),std::move(actual),std::move(reverse),expires,
                std::move(interior),offset,batchStatusRevision});
            ++voiceUndoGeneration;
        }catch(...){}
        return confirmed;
    }
    void undoVoiceWrite(ITfContext* context) noexcept {
        try{
            const auto requested = transactionRevision;
            auto undo=std::move(voiceUndo);
            clearVoiceUndo();
            if (!undo || context != undo->owner.get() || GetTickCount64() >= undo->expires ||
                undo->statusAtInsert != batchStatusRevision) return;
            const auto stamp=revision, epoch=focusEpoch, edit=hostEditRevision;
            const auto notifications=backspaceEditRevision;
            const auto generation=voiceGeneration, ticket=voiceUndoGeneration;
            auto undoTransaction = requested;
            auto owned=[&]{
                return epoch==focusEpoch&&stamp==revision&&edit==hostEditRevision&&
                    notifications==backspaceEditRevision&&!editNotificationDepth&&
                    undoTransaction == transactionRevision &&
                    ticket==voiceUndoGeneration&&generation==voiceGeneration&&GetTickCount64()<undo->expires&&
                    loaded&&!listening&&!composition&&buffer.empty()&&!privateInput;
            };
            auto current=[&]{
                if(!owned())return false;
                auto* top=focused();
                const bool same=top==context;
                drop(top);
                return same&&owned()&&!disabled(context,StatusCheck::RequireSuccess)&&owned();
            };
            if(!current())return;
            bool attempted=false, verified=false;
            const auto result=runSynchronousEdit(context,TF_ES_READWRITE,[&](TfEditCookie cookie)->HRESULT{
                // Only the enclosing start may intervene between this request
                // and the cookie. A replacement transaction cannot adopt an undo.
                if (!transactionEntryValid(requested)) return E_ABORT;
                undoTransaction = transactionRevision;
                VoiceGuard guard(context);
                auto locked=[&]{
                    return owned()&&holdsWriteLock(context)&&owned();
                };
                // Host callbacks can change scope, ownership or writability between chunks.
                auto allowed=[&](ITfRange* span = nullptr) {
                    return locked()&&current()&&guard.DoEditSession(cookie)==S_OK&&
                        locked()&&current()&&guard.check(cookie, span)==S_OK&&owned();
                };
                if(!allowed())return E_ABORT;
                auto caret=wangshu::grapheme_backspace::collapsedCaret(context,cookie);
                if(!caret)return E_ABORT;
                // Check permission after comparing the selection. Never let
                // a callback during that comparison authorize the next read.
                auto beforeWrite=[&](ITfRange* span = nullptr) {
                    return locked()&&wangshu::grapheme_backspace::sameCaret(context,cookie,caret.get())&&allowed(span);
                };
                auto unchangedInterior=[&]{
                    return !undo->interior||
                        (wangshu::grapheme_backspace::stillAtOffsets(context,cookie,undo->interior.get(),
                            undo->interiorOffset,undo->interiorOffset)&&owned());
                };
                if(!unchangedInterior())return E_ABORT;
                wangshu::voice_position::Snapshot before;
                if(FAILED(wangshu::voice_position::captureChecked(context,cookie,before,false,beforeWrite))||
                   !(before==undo->inserted)||!beforeWrite())return E_ABORT;
                auto range=wangshu::clipboard_edit::editRangeChecked(caret.get(),cookie,before,undo->reverse,beforeWrite);
                if(!range||!beforeWrite())return E_ABORT;
                auto checked=wangshu::clipboard_edit::editRangeChecked(caret.get(),cookie,before,undo->reverse,beforeWrite);
                auto target=wangshu::grapheme_backspace::plannedRange(
                    context,cookie,undo->reverse.begin,undo->reverse.end);
                if(!checked||!target||!beforeWrite()||GetTickCount64()>undo->expires||
                   !wangshu::grapheme_backspace::sameBounds(cookie,range.get(),checked.get())||
                   !wangshu::grapheme_backspace::sameBounds(cookie,range.get(),target.get())||!owned())
                    return E_ABORT;

                // CompareEnd can dispatch an editor callback before returning.
                // Obtain the left boundary independently of the live deletion
                // ranges. Do all range movement before the last guarded reads.
                auto left = wangshu::grapheme_backspace::plannedRange(
                    context, cookie, undo->reverse.begin, undo->reverse.begin);
                if (!left || !beforeWrite() || !unchangedInterior()) return E_ABORT;

                // The editor can redirect an insertion even if its enumerated
                // selection did not move. Consult the same query-only interface
                // as the original commit. Never use its range as a write target.
                ITfInsertAtSelection* request = nullptr;
                const HRESULT available = context->QueryInterface(
                    IID_ITfInsertAtSelection, reinterpret_cast<void**>(&request));
                if (available != S_OK || !request || !owned()) {
                    drop(request);
                    return E_ABORT;
                }
                ITfRange* point = nullptr;
                const HRESULT queried = request->InsertTextAtSelection(
                    cookie, TF_IAS_QUERYONLY, L"", 0, &point);
                request->Release();
                wangshu::voice_position::Range proposed(point);
                if (queried != S_OK || !proposed || !beforeWrite() ||
                    !wangshu::grapheme_backspace::sameBounds(cookie, proposed.get(), caret.get()) ||
                    !owned()) return E_ABORT;

                // Verify the actual SetText receiver, not just its clones.
                // A short provider must agree on the returned prefix AND
                // complete a checked traversal without moving the receiver.
                const size_t begin = undo->reverse.begin;
                const size_t length = undo->reverse.end - begin;
                if (!length || length > wangshu::voice_position::MaxUnits) return E_ABORT;
                std::wstring removed(length + 1, L'\0');
                ULONG count = 0;
                if (!beforeWrite(range.get()) ||
                    range->GetText(cookie, 0, removed.data(), static_cast<ULONG>(removed.size()), &count) != S_OK ||
                    !count || count > length || before.text.compare(begin, count, removed, 0, count) != 0 ||
                    !beforeWrite()) return E_ABORT;
                if (count < length &&
                    (wangshu::voice_position::readChecked(cookie, range.get(), removed, false, beforeWrite) != S_OK ||
                     before.text.compare(begin, length, removed) != 0)) return E_ABORT;

                // Recheck the prefix against the original caret. Finish moving
                // ranges and comparing the caret before sampling the complete
                // document: either callback may dispatch a same-offset edit.
                ITfRange* raw = nullptr;
                const HRESULT first = context->GetStart(cookie, &raw);
                wangshu::voice_position::Range prefix(raw);
                std::wstring text;
                if (first != S_OK || !prefix ||
                    prefix->ShiftEndToRange(cookie, caret.get(), TF_ANCHOR_START) != S_OK ||
                    wangshu::voice_position::readChecked(cookie, prefix.get(), text, false, beforeWrite) != S_OK ||
                    text.size() != before.caret || before.text.compare(0, text.size(), text) != 0 ||
                    !beforeWrite() ||
                    !wangshu::grapheme_backspace::sameDocumentExtent(context, cookie, before.text.size()) ||
                    !expectedDocumentMatches(context, cookie, before.text, allowed) ||
                    !allowed()) return E_ABORT;

                // Rebind the actual span to a fresh selection. No more text
                // reads or movement between this check and SetText.
                auto selection = wangshu::grapheme_backspace::collapsedCaret(context, cookie);
                if (!selection || !owned()) return E_ABORT;
                auto startsAt = [&](ITfRange* point, ITfRange* reference, TfAnchor anchor) {
                    LONG relation = 1;
                    return point->CompareStart(cookie, reference, anchor, &relation) == S_OK &&
                           relation == 0 && owned();
                };
                if (!startsAt(range.get(), left.get(), TF_ANCHOR_START) ||
                    !startsAt(selection.get(), caret.get(), TF_ANCHOR_START) ||
                    !startsAt(selection.get(), range.get(), TF_ANCHOR_END)) return E_ABORT;

                // Selection enumeration and CompareStart can each dispatch
                // another edit. Recheck access, then bind BOTH endpoints of
                // the host's proposed insertion to the actual removal end.
                // Query the insertion only before validating the text. An
                // isolated lock query after the scope check can invalidate
                // permission again without an accompanying notification.
                if (!allowed(range.get())) return E_ABORT;
                auto finalSelection = wangshu::voice_position::singleSelection(context, cookie);
                if (!finalSelection || !owned()) return E_ABORT;
                auto endsAt = [&](ITfRange* point, ITfRange* reference, TfAnchor anchor) {
                    LONG relation = 1;
                    return point->CompareEnd(cookie, reference, anchor, &relation) == S_OK &&
                           relation == 0 && owned();
                };
                if (!endsAt(range.get(), finalSelection.get(), TF_ANCHOR_START) ||
                    !endsAt(range.get(), finalSelection.get(), TF_ANCHOR_END) ||
                    !endsAt(range.get(), proposed.get(), TF_ANCHOR_START) ||
                    !endsAt(range.get(), proposed.get(), TF_ANCHOR_END) ||
                    !endsAt(left.get(), range.get(), TF_ANCHOR_START)) return E_ABORT;

                attempted=true;
                if(range->SetText(cookie,0,L"",0)!=S_OK)return E_FAIL;
                const auto& expected=undo->reverse.after;
                if(!wangshu::clipboard_edit::finishPlacement(
                        context,cookie,caret.get(),expected,allowed,owned))return E_FAIL;
                wangshu::voice_position::Snapshot after;
                verified = allowed() && wangshu::voice_position::captureChecked(
                    context, cookie, after, false, allowed) == S_OK && after == expected && allowed();
                return verified ? S_OK : E_FAIL;
            }, true);
            const bool returned = transactionReturnValid(requested, undoTransaction);
            undoTransaction = transactionRevision;
            if (!current()) return;
            status=returned && verified && result==S_OK?L"已撤销本次语音":attempted?
                L"编辑器未确认撤销结果，请核对正文":L"正文或位置已变化，本次语音未撤销";
            update();
        }catch(...){}
    }
    bool eats(ITfContext* c,WPARAM k){
        const bool confirm=!voiceReview.empty()&&(k==VK_RETURN||k==VK_SPACE||k==VK_ESCAPE);
        if(!loaded||disabled(c,confirm?StatusCheck::RequireSuccess:StatusCheck::Usual))return false;
        if((listening||voiceSapiStarting)&&k==VK_ESCAPE)return true;
        if(!voiceReview.empty()&&(k==VK_RETURN||k==VK_SPACE||k==VK_ESCAPE))return true;
        if(ctrl()&&shift()&&(k=='M'||k=='V'))return true;
        if(ctrl()||(GetKeyState(VK_MENU)&0x8000))return false;
        if(k==VK_SPACE&&shift())return true;
        if(!chinese)return false;
        if(!buffer.empty()&&(k==VK_SPACE||k==VK_RETURN||k==VK_BACK||k==VK_ESCAPE||k==VK_NEXT||k==VK_PRIOR||(k>='1'&&k<='9')))return true;
        if(!buffer.empty()&&buffer[0]=='\\'&&k>='0'&&k<='9'&&!dictionary().lookup(buffer+static_cast<char>(k)).empty())return true;
        char a=character(k);
        if((buffer.empty()||buffer[0]!='\\')&&(a=='`'||(wangshu::mixed::active(buffer)&&a>=32&&a<=126)))return true;
        return (a>='a'&&a<='z')||(a>='A'&&a<='Z')||a=='\\'||(!buffer.empty()&&a=='\'')||(a&&std::strchr(",.?!;:",a));
    }
    // Keep the document and the session attached to every bounded read.
    // Both the binding and the later review must expire on an intervening edit.
    HRESULT readVoicePosition(ITfContext* context, bool binding,
                              wangshu::voice_position::Snapshot& fresh) {
        if (!context) return E_ABORT;
        const auto generation = voiceGeneration, stamp = revision, epoch = focusEpoch;
        const auto edits = hostEditRevision, notices = backspaceEditRevision;
        const auto bound = voicePosition;
        const auto bindingId = textEditBinding;
        auto owned = [&] {
            // An old editor can report its final scope change while a new
            // focused editor starts a separate review. Same-field and nested
            // notifications still block reads. This never authorizes a write.
            const bool separate = editNotificationDepth == 1 && notifyingEditContext &&
                notifyingEditContext != context && textEditContext == context &&
                bindingId == textEditBinding;
            return manager && loaded && !composition && (!editNotificationDepth || separate) &&
                generation == voiceGeneration && stamp == revision && epoch == focusEpoch &&
                edits == hostEditRevision && notices == backspaceEditRevision &&
                bound == voicePosition && (binding ||
                    (bound && voiceTarget == context && !voicePositionEdited));
        };
        return readContextPosition(context, false, owned, fresh);
    }

    template<class Owned>
    HRESULT readContextPosition(ITfContext* context, bool builtin, const Owned& owned,
                                wangshu::voice_position::Snapshot& fresh) {
        auto current = [&] {
            if (!owned()) return false;
            auto* top = focused();
            const bool here = top == context;
            drop(top);
            return here && owned() && !disabled(context, StatusCheck::RequireSuccess) && owned();
        };
        if (!current()) return E_ABORT;
        auto permission = [&](TfEditCookie cookie, ITfRange* span = nullptr) -> HRESULT {
            if (!owned()) return E_ABORT;
            auto selection = wangshu::voice_position::singleSelection(context, cookie);
            if (!selection || !current()) return E_ABORT;
            const HRESULT scope = inputScopeAllows(context, cookie, selection.get(), true, nullptr, builtin);
            selection.reset();
            if (scope == E_ACCESSDENIED) return scope;
            if (scope != S_OK || !current()) return E_ABORT;
            if (!span) return S_OK;
            const auto access = inputScopeAllows(context, cookie, span, true, nullptr, builtin);
            if (access == E_ACCESSDENIED) return access;
            return access == S_OK && owned() ? S_OK : E_ABORT;
        };
        // A provider may retain even a synchronous request. The wrapper
        // disarms it before these references go out of scope.
        bool collected = false;
        const HRESULT read = runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) -> HRESULT {
            HRESULT status = S_OK;
            auto readable = [&](ITfRange* span = nullptr) {
                status = permission(cookie, span);
                return status == S_OK;
            };
            if (!readable()) return status;
            const HRESULT result = wangshu::voice_position::captureChecked(
                context, cookie, fresh, false, readable);
            if (status != S_OK) return status;
            if (result != S_OK) return E_ABORT;
            status = permission(cookie);
            collected = status == S_OK;
            return status;
        }, true);
        if (read != S_OK || !collected) return FAILED(read) ? read : E_ABORT;
        // RequestEditSession can notify the service after the last read.
        // Check the field once more without acquiring a second text snapshot.
        if (!current()) return E_ABORT;
        bool verified = false;
        const HRESULT checked = runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) {
            const HRESULT result = permission(cookie);
            verified = result == S_OK;
            return result;
        }, true);
        if (checked != S_OK || !verified) return FAILED(checked) ? checked : E_ABORT;
        return current() ? S_OK : E_ABORT;
    }

    HRESULT bindVoice(ITfContext* context) {
        const auto generation = voiceGeneration;
        std::shared_ptr<wangshu::voice_position::Snapshot> snapshot;
        try {
            snapshot = std::make_shared<wangshu::voice_position::Snapshot>();
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
        const HRESULT result = readVoicePosition(context, true, *snapshot);
        if (result != S_OK) {
            if (result == E_ACCESSDENIED && generation == voiceGeneration) {
                stopVoice();
                voiceRecovery.clear();
            }
            return result;
        }
        voicePosition = std::move(snapshot);
        voicePositionEdited = false;
        context->AddRef();
        drop(voiceTarget);
        voiceTarget = context;
        ++voiceGeneration;
        return S_OK;
    }
    HRESULT checkVoiceWrite(ITfContext* c,TfEditCookie cookie,unsigned long long generation,
                            ITfRange* writeRange){
        const auto bound=voicePosition;
        const auto stamp=revision,epoch=focusEpoch,edits=backspaceEditRevision;
        const auto transaction = transactionRevision;
        auto current=[&]{
            return transaction == transactionRevision &&
                !editNotificationDepth&&edits==backspaceEditRevision&&
                !voiceWriteStarted&&!voicePositionEdited&&generation==voiceGeneration&&bound==voicePosition&&c==voiceTarget&&
                stamp==revision&&epoch==focusEpoch;
        };
        if(!bound||!current())return E_ABORT;
        ITfContext* top=focused();
        const bool same=top==c;
        drop(top);
        if(!same||!current())return E_ABORT;
        VoiceGuard guard(c);
        HRESULT scope=S_OK;
        auto readable=[&](ITfRange* span = nullptr) {
            if(!current()||!holdsWriteLock(c)||!current()||
               disabled(c,StatusCheck::RequireSuccess)||!current()){scope=E_ABORT;return false;}
            const auto allowed=guard.check(cookie, span);
            scope=current()?allowed:E_ABORT;
            return SUCCEEDED(scope);
        };
        auto verify=[&]{
            if(!readable())return scope;
            if(!wangshu::grapheme_backspace::sameCaret(c,cookie,writeRange)||!current())return E_ABORT;
            if(!wangshu::grapheme_backspace::confirmTarget(c,cookie,writeRange,*bound,readable)||!current())
                return FAILED(scope)?scope:E_ABORT;
            return S_OK;
        };
        // Both scope lookup and the snapshot can invoke the host. Recheck
        // scope, text and the actual write range under the same edit cookie.
        const HRESULT first=verify();
        return SUCCEEDED(first)?verify():first;
    }
    HRESULT checkVoiceRead() {
        const auto bound = voicePosition;
        if (!bound || !voiceTarget) return E_ABORT;
        wangshu::voice_position::Snapshot fresh;
        const HRESULT result = readVoicePosition(voiceTarget, false, fresh);
        if (result != S_OK) return result;
        return fresh == *bound ? S_OK : E_ABORT;
    }
    void recognizeVoice(std::string text){
        if(voiceFormat==wangshu::voice_format::Mode::Math)text=dictionary().voiceMath(text);
        else if(voiceFormat==wangshu::voice_format::Mode::Numbers)text=narrow(wangshu::voice_format::numbers(wide(text)));
        reviewVoice(std::move(text));
    }
    void loadVoiceFormat(){
        voiceFormat=wangshu::voice_format::Mode::Raw;
        try{
            if(!personalStore)personalStore=std::make_unique<wangshu::WindowsPersonalStore>();
            voiceFormat=personalStore->readLearningFresh().data.speechFormat;
        }catch(...){/* The original text remains available when settings cannot be read. */}
    }
    void reviewVoice(std::string text){
        // Recognition completion never silently chooses a new insertion position.
        auto value=wide(text);if(text.empty()||value.size()>wangshu::voice_position::MaxUnits||!wangshu::voice_position::textValid(value)){stopVoice();status=L"没有可安全核对的有界语音文字";update();return;}
        const auto generation=voiceGeneration;auto bound=voicePosition;ITfContext* target=voiceTarget;if(target)target->AddRef();
        if(!target||!bound){drop(target);return;}
        const auto observedEdit=hostEditRevision;
        HRESULT position=checkVoiceRead();
        if(generation!=voiceGeneration||target!=voiceTarget||bound!=voicePosition){
            // Only a single preserving stop may retain this result; a replacement
            // session or a later explicit cancellation owns the current state.
            bool retain=position!=E_ACCESSDENIED&&voiceGeneration==generation+1&&voiceLastStopPreserved&&!voiceTarget&&!voicePosition&&!listening&&voiceReview.empty()&&voiceRecovery.empty();
            drop(target);if(retain){voiceRecovery=std::move(text);status=L"语音位置已变化，结果暂存内存；Ctrl+Shift+V 重新定位后再确认";update();}return;
        }
        stopVoice();
        if(voiceGeneration!=generation+1){
            drop(target);
            return;
        }
        if(position==E_ACCESSDENIED){voiceRecovery.clear();status=L"隐私输入框已取消语音";}
        else if(FAILED(position)||observedEdit!=hostEditRevision){voiceRecovery=std::move(text);status=L"语音位置已变化，结果暂存内存；Ctrl+Shift+V 重新定位后再确认";}
        else{voiceTarget=target;target=nullptr;voicePosition=std::move(bound);voicePositionEdited=false;voiceReview=std::move(text);status=L"请核对：Enter/空格插入 · Esc取消";SetTimer(popup,VoiceTimer,250,nullptr);}
        drop(target);update();
    }
    void retainVoice(){
        const bool canRebind=!voiceWriteStarted;
        stopVoice(canRebind);
        status=canRebind?L"语音位置已变化，结果暂存内存；Ctrl+Shift+V 重新定位后再确认":L"";
    }
    bool stopVoice(bool preserve=false){
        voiceLastStopPreserved=preserve&&!voiceWriteStarted;
        if(voiceLastStopPreserved&&!voiceReview.empty())voiceRecovery=std::move(voiceReview);
        voiceWriteStarted=false;
        voiceReview.clear();voicePosition.reset();++voiceGeneration;
        struct StopInProgress {
            bool& flag;
            bool previous;
            explicit StopInProgress(bool& value):flag(value),previous(std::exchange(value,true)){}
            ~StopInProgress(){flag=previous;}
        } inProgress(voiceStopInProgress);
        // COM calls can reenter focus and shutdown handlers. Detach the whole
        // session before the first call; the local references own its teardown.
        auto oldCaptureLease=std::move(sapiCaptureLease);
        auto* oldGrammar=std::exchange(grammar,nullptr);
        auto* oldContext=std::exchange(recoContext,nullptr);
        auto* oldRecognizer=std::exchange(recognizer,nullptr);
        auto* oldTarget=std::exchange(voiceTarget,nullptr);
        const bool localStopped=localVoice.cancel();
        if(popup){
            KillTimer(popup,VoiceTimer);
            if(!localStopped)SetTimer(popup,VoiceTimer,100,nullptr);
        }
        listening=false;
        if(oldGrammar)oldGrammar->SetDictationState(SPRS_INACTIVE);
        if(oldRecognizer)oldRecognizer->SetRecoState(SPRST_INACTIVE_WITH_PURGE);
        drop(oldGrammar);drop(oldContext);drop(oldRecognizer);drop(oldTarget);
        return localStopped;
    }
    void startSapiVoice(){
        if(!voiceTarget||!voicePosition||!popup)return;
        struct Starting {
            bool& flag;
            explicit Starting(bool& value):flag(value){flag=true;}
            ~Starting(){flag=false;}
        } starting(voiceSapiStarting);
        const auto generation=voiceGeneration, epoch=focusEpoch;
        const auto position=voicePosition;
        auto* const target=voiceTarget;
        const HWND window=popup;
        auto ownsBinding=[&]{
            return generation==voiceGeneration&&target==voiceTarget&&position==voicePosition;
        };
        auto current=[&]{return ownsBinding()&&epoch==focusEpoch&&popup==window;};
        auto releaseTarget=[](ITfContext* value){value->Release();};
        target->AddRef();
        std::unique_ptr<ITfContext,decltype(releaseTarget)> heldTarget(target,releaseTarget);
        struct Setup {
            ISpObjectTokenCategory* category=nullptr;
            ISpObjectTokenCategory* audioCategory=nullptr;
            IEnumSpObjectTokens* tokens=nullptr;
            ISpObjectToken* language=nullptr;
            ISpObjectToken* audio=nullptr;
            wchar_t* audioId=nullptr;
            ISpRecognizer* engine=nullptr;
            ISpRecoContext* context=nullptr;
            ISpRecoGrammar* rules=nullptr;
            bool inputAttempted=false, dictationAttempted=false;

            void releaseTokens(){
                drop(audio);drop(language);drop(tokens);drop(audioCategory);drop(category);
                CoTaskMemFree(std::exchange(audioId,nullptr));
            }
            ~Setup(){
                if(rules&&dictationAttempted)rules->SetDictationState(SPRS_INACTIVE);
                if(engine&&inputAttempted)engine->SetRecoState(SPRST_INACTIVE_WITH_PURGE);
                drop(rules);drop(context);drop(engine);
                releaseTokens();
            }
        };
        HRESULT h=S_OK;
        bool timerArmed=false, captureBusy=false;
        wangshu::VoiceCaptureLease captureLease;
        {
            Setup setup;
            // Run one external call at a time. Setup owns the references even
            // when that call synchronously cancels the service's binding.
            auto step=[&](auto call){
                if(SUCCEEDED(h))h=current()?call():E_ABORT;
            };
            step([&]{return CoCreateInstance(CLSID_SpObjectTokenCategory,nullptr,CLSCTX_INPROC_SERVER,
                         IID_ISpObjectTokenCategory,reinterpret_cast<void**>(&setup.category));});
            step([&]{return setup.category->SetId(SPCAT_RECOGNIZERS,FALSE);});
            step([&]{return setup.category->EnumTokens(L"Language=804;Vendor=Microsoft",nullptr,&setup.tokens);});
            step([&]{
                ULONG count=0;
                const HRESULT result=setup.tokens->Next(1,&setup.language,&count);
                return FAILED(result)?result:count==1&&setup.language?S_OK:E_FAIL;
            });
            step([&]{return CoCreateInstance(CLSID_SpObjectTokenCategory,nullptr,CLSCTX_INPROC_SERVER,
                IID_ISpObjectTokenCategory,reinterpret_cast<void**>(&setup.audioCategory));});
            step([&]{return setup.audioCategory->SetId(SPCAT_AUDIOIN,FALSE);});
            step([&]{return setup.audioCategory->GetDefaultTokenId(&setup.audioId);});
            step([&]{return setup.audioId&&*setup.audioId
                ?CoCreateInstance(CLSID_SpObjectToken,nullptr,CLSCTX_INPROC_SERVER,
                                  IID_ISpObjectToken,reinterpret_cast<void**>(&setup.audio))
                :E_FAIL;});
            step([&]{return setup.audio->SetId(nullptr,setup.audioId,FALSE);});
            step([&]{return CoCreateInstance(CLSID_SpInprocRecognizer,nullptr,CLSCTX_INPROC_SERVER,
                         IID_ISpRecognizer,reinterpret_cast<void**>(&setup.engine));});
            step([&]{return setup.engine->SetRecognizer(setup.language);});
            step([&]{return checkVoiceRead();});
            step([&]{
                const auto reserved=captureLease.tryAcquire();
                captureBusy=reserved==wangshu::VoiceCaptureLease::Result::Busy;
                return reserved==wangshu::VoiceCaptureLease::Result::Acquired?S_OK:E_FAIL;
            });
            step([&]{
                setup.inputAttempted=true;
                return setup.engine->SetInput(setup.audio,TRUE);
            });
            step([&]{return setup.engine->CreateRecoContext(&setup.context);});
            step([&]{return setup.context->SetNotifyWindowMessage(window,VoiceMessage,0,0);});
            step([&]{return setup.context->SetInterest(SPFEI(SPEI_RECOGNITION),SPFEI(SPEI_RECOGNITION));});
            step([&]{return setup.context->CreateGrammar(1,&setup.rules);});
            step([&]{return setup.rules->LoadDictation(nullptr,SPLO_STATIC);});
            // Release temporary token references before the final ownership check.
            setup.releaseTokens();
            step([&]{return checkVoiceRead();});
            step([&]{timerArmed=SetTimer(window,VoiceTimer,250,nullptr)!=0;return timerArmed?S_OK:E_FAIL;});
            step([&]{
                setup.dictationAttempted=true;
                return setup.rules->SetDictationState(SPRS_ACTIVE);
            });
            step([&]{return setup.engine->SetRecoState(SPRST_ACTIVE_ALWAYS);});
            step([&]{return checkVoiceRead();});
            if(SUCCEEDED(h)&&current()){
                status=L"系统中文听写 · Ctrl+Shift+V 停止，切换输入框取消";
                sapiCaptureLease=std::move(captureLease);
                recognizer=std::exchange(setup.engine,nullptr);
                recoContext=std::exchange(setup.context,nullptr);
                grammar=std::exchange(setup.rules,nullptr);
                listening=true;
                // An event sent during setup may have been observed before publication.
                PostMessageW(window,VoiceMessage,0,0);
                update();
                return;
            }
        }
        if(timerArmed&&popup==window)KillTimer(window,VoiceTimer);
        if(!ownsBinding())return;
        const bool editorChanged=!current();
        stopVoice();
        if(h==E_ACCESSDENIED)voiceRecovery.clear();
        if(editorChanged)return;
        if(h==E_ACCESSDENIED)status=L"隐私输入框已取消语音";
        else if(captureBusy)status=wangshu::VoiceCaptureBusyHint;
        else status=L"系统中文听写不可用，请检查中文识别器和麦克风";
        update();
    }
    void startVoice(ITfContext* c){
        if(voiceStopInProgress||voiceWriteStarted)return;
        if(voiceSapiStarting){
            stopVoice();
            status.clear();
            update();
            return;
        }
        clearVoiceUndo();
        if(activationFlags&(TF_TMAE_SECUREMODE|TF_TMAE_COMLESS|TF_TMAE_CONSOLE|TF_TMAE_UIELEMENTENABLEDONLY)){stopVoice();status=L"当前 Windows 输入上下文仅启用键盘文字，未启动麦克风";update();return;}
        if(localVoice.active()){
            localVoice.finish();
            if(localVoice.state==VoiceProcess::WaitingForExit)status=L"正在确认本地语音进程退出";
            else if(localVoice.active())status=L"本地识别中，完成后请核对文字";
            else{const bool stopped=stopVoice();status=stopped?L"未取得本地语音最终结果":VoiceStopPendingHint;}
            update();return;
        }
        if(listening){const bool stopped=stopVoice();status=stopped?L"":VoiceStopPendingHint;update();return;}if(disabled(c,StatusCheck::RequireSuccess))return;makeWindow();
        if(!stopVoice(true)){status=VoiceStopPendingHint;update();return;}
        HRESULT allowed=bindVoice(c);
        if(FAILED(allowed)){status=L"无法完整核对输入位置或当前框不允许语音；未启动麦克风";update();return;}
        if(!voiceRecovery.empty()){voiceReview=std::move(voiceRecovery);voiceRecovery.clear();status=L"已重新定位；请核对文字，再按 Enter/空格插入，Esc取消";SetTimer(popup,VoiceTimer,250,nullptr);update();return;}
        const auto generation = voiceGeneration, epoch = focusEpoch;
        const auto window = popup;
        auto current = [&] {
            return generation == voiceGeneration && epoch == focusEpoch && window == popup && voiceTarget == c;
        };
        auto reject = [&](const wchar_t* message) {
            const bool stopped = stopVoice();
            status = stopped ? message : VoiceStopPendingHint;
            update();
        };
        if (!window) {
            reject(L"无法显示语音状态，未启动麦克风");
            return;
        }
        loadVoiceFormat();
        if (!current()) return;
        std::filesystem::path base;
        try {
            base = std::filesystem::path(modulePath()).parent_path() / L"voice";
        } catch (...) {
            reject(L"无法核对离线语音目录，未启动麦克风");
            return;
        }
        const auto pack = VoiceProcess::inspectPack(base);
        if (!current()) return;
        switch (pack) {
            case VoiceProcess::Pack::Absent:
                startSapiVoice();
                return;
            case VoiceProcess::Pack::Incomplete:
                reject(L"离线语音包不完整，请检查 voice 目录。未启动麦克风");
                return;
            case VoiceProcess::Pack::Unavailable:
                reject(L"无法核对离线语音文件，未启动麦克风");
                return;
            case VoiceProcess::Pack::Unsupported:
                reject(L"当前系统架构不支持离线语音，未启动麦克风");
                return;
            case VoiceProcess::Pack::Present:
                break;
        }
        if (!SetTimer(window, VoiceTimer, 100, nullptr) || !localVoice.start(base)) {
            reject(L"离线语音助手未启动，请检查语音包");
            return;
        }
        listening = true;
        status = L"正在准备离线语音，切换输入框取消";
        update();
    }
    void pollVoice() noexcept{const auto generation=voiceGeneration;try{
        if(localVoice.stopPending()){
            if(localVoice.confirmStopped()){
                if(popup)KillTimer(popup,VoiceTimer);
                if(status==VoiceStopPendingHint){status.clear();update();}
            }
            return;
        }
        if(!listening&&!localVoice.active()&&voiceReview.empty())return;
        bool sensitive = false;
        bool valid = false;
        {
            const auto release = [](ITfContext* item) { item->Release(); };
            std::unique_ptr<ITfContext, decltype(release)> context(focused(), release);
            auto* c = context.get();
            const auto owns = [&] { return generation == voiceGeneration && c && c == voiceTarget; };
            if (owns() && !disabled(c, StatusCheck::RequireSuccess) && owns()) {
                // Keep all three answers. Neither the request nor its reported
                // result can substitute for the scope check actually running.
                HRESULT observed = E_ABORT, reported = E_ABORT;
                const auto dismiss = [](SynchronousEditSession* session) {
                    session->disarm();
                    session->Release();
                };
                std::unique_ptr<SynchronousEditSession, decltype(dismiss)> session(
                    new SynchronousEditSession([&](TfEditCookie cookie) -> HRESULT {
                        if (!owns()) return E_ABORT;
                        VoiceGuard check(c);
                        if (!owns()) return E_ABORT;
                        observed = check.DoEditSession(cookie);
                        return observed;
                    }), dismiss);
                const HRESULT requested = c->RequestEditSession(
                    client, session.get(), TF_ES_SYNC | TF_ES_READ, &reported);
                session.reset();
                sensitive = observed == E_ACCESSDENIED || reported == E_ACCESSDENIED ||
                            requested == E_ACCESSDENIED;
                if (observed == S_OK && reported == S_OK && requested == S_OK && owns()) {
                    std::unique_ptr<ITfContext, decltype(release)> top(focused(), release);
                    valid = owns() && top.get() == c && !disabled(c, StatusCheck::RequireSuccess);
                }
            }
        }
        if (generation != voiceGeneration) return;
        if (!valid) {
            if (sensitive) {
                voiceRecovery.clear();
                status.clear();
                if (!stopVoice() && voiceGeneration == generation + 1) status = VoiceStopPendingHint;
            } else {
                retainVoice();
            }
            update();
            return;
        }
        if(!localVoice.active())return;
        const auto previousState=localVoice.state;
        const auto previousPreview=localVoice.preview();
        localVoice.poll();if(generation!=voiceGeneration)return;
        if(localVoice.state==VoiceProcess::Recording&&(previousState!=VoiceProcess::Recording||previousPreview!=localVoice.preview())){
            status=L"离线聆听 · Ctrl+Shift+V 完成（最长30秒）";update();
        }
        else if(localVoice.state==VoiceProcess::WaitingForExit&&previousState!=VoiceProcess::WaitingForExit){status=L"正在确认本地语音进程退出";update();}
        else if(localVoice.state==VoiceProcess::Complete)recognizeVoice(localVoice.text);
        else if(localVoice.state==VoiceProcess::Failed){
            const bool captureBusy=localVoice.error==wangshu::VoiceCaptureBusyMessage;
            const bool stopped=stopVoice();
            if(!stopped)status=VoiceStopPendingHint;
            else if(captureBusy)status=wangshu::VoiceCaptureBusyHint;
            else status=L"本地语音未完成，请检查语音包和麦克风；未转云";
            update();
        }
    }catch(...){if(generation==voiceGeneration){const bool stopped=stopVoice();status=stopped?L"本地语音未完成；键盘仍可用":VoiceStopPendingHint;update();}}}
    void voiceEvents(){
        if(!recoContext||!listening)return;
        const auto generation=voiceGeneration;auto source=recoContext;source->AddRef();
        struct SourceHold{ISpRecoContext* p;~SourceHold(){p->Release();}} sourceHold{source};
        auto currentSession=[&]{return generation==voiceGeneration&&source==recoContext&&listening;};
        struct EventHold{SPEVENT event{};~EventHold(){if(event.elParamType==SPET_LPARAM_IS_OBJECT&&event.lParam)reinterpret_cast<IUnknown*>(event.lParam)->Release();else if((event.elParamType==SPET_LPARAM_IS_POINTER||event.elParamType==SPET_LPARAM_IS_STRING)&&event.lParam)CoTaskMemFree(reinterpret_cast<void*>(event.lParam));}};
        while(currentSession()){
            EventHold owned;auto& event=owned.event;ULONG n=0;
            HRESULT h=source->GetEvents(1,&event,&n);if(FAILED(h)||!n)break;
            if(!currentSession())break;
            if(event.eEventId==SPEI_RECOGNITION&&event.elParamType==SPET_LPARAM_IS_OBJECT&&event.lParam){
                auto result=reinterpret_cast<ISpRecoResult*>(event.lParam);wchar_t* value=nullptr;
                h=result->GetText(SP_GETWHOLEPHRASE,SP_GETWHOLEPHRASE,TRUE,&value,nullptr);
                std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> textValue(value,&CoTaskMemFree);
                if(SUCCEEDED(h)&&value&&currentSession()){
                    ITfContext* current=focused();bool valid=current&&current==voiceTarget&&!disabled(current,StatusCheck::RequireSuccess);drop(current);
                    if(valid&&currentSession())recognizeVoice(narrow(value));
                }
            }
        }
    }
public:
    TextService(){InterlockedIncrement(&objectCount);}
    ~TextService(){Deactivate();InterlockedDecrement(&objectCount);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_ITfTextInputProcessor)*out=static_cast<ITfTextInputProcessor*>(this);else if(id==IID_ITfTextInputProcessorEx)*out=static_cast<ITfTextInputProcessorEx*>(this);else if(id==IID_ITfKeyEventSink)*out=static_cast<ITfKeyEventSink*>(this);else if(id==IID_ITfThreadMgrEventSink)*out=static_cast<ITfThreadMgrEventSink*>(this);else if(id==IID_ITfCompositionSink)*out=static_cast<ITfCompositionSink*>(this);else if(id==IID_ITfTextEditSink)*out=static_cast<ITfTextEditSink*>(this);
        else if (id == IID_ITfEditTransactionSink) *out = static_cast<ITfEditTransactionSink*>(this);
        else if (id == IID_ITfStatusSink) *out = static_cast<ITfStatusSink*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT activateImpl(ITfThreadMgr* tm,TfClientId id){if(!tm)return E_POINTER;if(manager)return E_UNEXPECTED;manager=tm;tm->AddRef();client=id;auto directory=std::filesystem::path(modulePath()).parent_path()/L"data";sharedEngine=sharedLexicon(directory.wstring());loaded=static_cast<bool>(sharedEngine);if(!loaded){Deactivate();return E_FAIL;}ITfKeystrokeMgr* keys=nullptr;HRESULT h=tm->QueryInterface(IID_ITfKeystrokeMgr,reinterpret_cast<void**>(&keys));if(SUCCEEDED(h)){h=keys->AdviseKeyEventSink(id,this,TRUE);if(SUCCEEDED(h))keysAdvised=true;keys->Release();}if(SUCCEEDED(h)){ITfSource* source=nullptr;h=tm->QueryInterface(IID_ITfSource,reinterpret_cast<void**>(&source));if(SUCCEEDED(h)){h=source->AdviseSink(IID_ITfThreadMgrEventSink,static_cast<ITfThreadMgrEventSink*>(this),&sinkCookie);source->Release();}}if(FAILED(h))Deactivate();return h;}
    HRESULT STDMETHODCALLTYPE ActivateEx(ITfThreadMgr* tm,TfClientId id,DWORD flags) override{
        if(manager)return E_UNEXPECTED;
        if(!tm)return E_POINTER;
        activationFlags=flags;
        return Activate(tm,id);
    }
    HRESULT STDMETHODCALLTYPE Activate(ITfThreadMgr* tm,TfClientId id) override{
        try{
            auto result=activateImpl(tm,id);
            if(SUCCEEDED(result)){
                textEditFocus=true;
                bindFocusedTextEditSink();
            }
#ifdef WANGSHU_NEXT_WORD_DEV
            if(SUCCEEDED(result)){
                try{
                    const auto path=std::filesystem::path(modulePath());
                    if(path.is_absolute())predictionProvider=wangshu::makeBundledNextWord(path.parent_path()/L"prediction");
                }catch(...){/* A development model failure leaves the base engine active. */}
            }
#endif
            return result;
        }catch(const std::bad_alloc&){Deactivate();return E_OUTOFMEMORY;}
        catch(...){Deactivate();return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE Deactivate() override{
        textEditFocus=false;
        detachTextEditSink();
        if(predictionPreparation)predictionPreparation->cancel();
        predictionPreparation.reset();
        predictionProvider={};
        paintedPredictionGeneration=0;
        paintedBatch=0;
        cancelPopupPress();
        clearSelectedPreedit();
        clearEditorPanel();editorKeyClaim.reset();
        clearBatchDelete();batchBackClaim.reset();batchUndoClaim.reset();batchEscapeClaim.reset();
        releasedBatchBackClaim.reset();
        batchBackDown=batchUndoDown=false;
        batchConfirmClaim.reset();
        pendingBatchReleases=0;
        for(auto& key:pendingKeys)key.reset();
        clearUppercase();uppercaseClaim.reset();clearVoiceUndo();voiceUndoClaim.reset();voiceUndoKeyDown=false;clearClipboard();clipboardStore.reset();if(learningQueue){learningQueue->close();learningQueue.reset();}seenLearningFailure=seenLearningCancelled=seenSourceChange=0;backspaceClaim.reset();expiredBackspaceClaim=false;releasedBackspace=false;++revision;pendingRevision=0;caretValid=false;clearCalculation();destroyPredictionWindow();stopVoice();voiceRecovery.clear();bool removeKeys=keysAdvised;keysAdvised=false;if(manager){ITfKeystrokeMgr* keys=nullptr;if(removeKeys&&SUCCEEDED(manager->QueryInterface(IID_ITfKeystrokeMgr,reinterpret_cast<void**>(&keys)))){keys->UnadviseKeyEventSink(client);keys->Release();}if(sinkCookie!=TF_INVALID_COOKIE){ITfSource* source=nullptr;if(SUCCEEDED(manager->QueryInterface(IID_ITfSource,reinterpret_cast<void**>(&source)))){source->UnadviseSink(sinkCookie);source->Release();}}}sinkCookie=TF_INVALID_COOKIE;endCandidateUI();drop(uiManager);activationFlags=0;drop(composition);drop(composingContext);compositionText.clear();drop(manager);client=0;if(popup){DestroyWindow(popup);popup=nullptr;}if(font){DeleteObject(font);font=nullptr;}buffer.clear();personalStore.reset();sharedEngine.reset();noLearn=false;learningWriteFailed=false;learningTimerActive=false;privateInput=false;loaded=false;return S_OK;
    }
    HRESULT edit(ITfContext* c,TfEditCookie cookie,const std::wstring& text,bool finish,bool* confirmed=nullptr,
                 const unsigned long long* expectedVoice=nullptr,const UppercaseKey* uppercase=nullptr,
                 const unsigned long long* uppercaseRevision=nullptr,CandidateProof* action=nullptr,
                 KeyEditResult* textAttempt=nullptr){
        if(confirmed)*confirmed=false;bool selectionPlaced=false,endAccepted=true;
        if(composingContext&&composingContext!=c)return E_UNEXPECTED;
        const auto local=selectedPreedit;
        const auto stamp=revision,epoch=focusEpoch,voiceEdits=backspaceEditRevision;
        const auto voiceTransaction = transactionRevision;
        const auto statusAtEntry = batchStatusRevision;
        bool dispatched = false;
        // TSF host calls can synchronously deliver a focus or composition callback.
        // Never use the service's newer composition to finish an older edit.
        auto* editComposition=composition;
        auto* editContext=composingContext;
        auto sameEdit=[&]{
            // Even an event inside this client's write lock can replace the
            // selection or change its scope. Do not place a caret across it.
            return (!textAttempt || (!editNotificationDepth && voiceEdits == backspaceEditRevision &&
                    voiceTransaction == transactionRevision && statusAtEntry == batchStatusRevision)) &&
                (dispatched || statusAtEntry == batchStatusRevision) &&
                (!action||currentGesture(action->popupGesture))&&revision==stamp&&
                focusEpoch==epoch&&selectedPreedit==local&&
                composingContext==editContext&&composition==editComposition&&
                (!expectedVoice||(!editNotificationDepth&&voiceEdits==backspaceEditRevision&&
                    voiceTransaction == transactionRevision &&
                    *expectedVoice==voiceGeneration&&c==voiceTarget&&voicePosition));
        };
        if(local&&finish&&text.empty()){
            if (textAttempt) textAttempt->endSelection = true;
            else clearSelectedPreedit();
            return S_OK;
        }
        auto currentUppercase=[&]{
            return !uppercase||(revision==*uppercaseRevision&&uppercaseCurrent(c,*uppercase->latch)&&
                                buffer==uppercase->input&&revision==*uppercaseRevision);
        };
        if(!currentUppercase()||!sameEdit())return E_ABORT;
        // Allocate before acquiring COM ranges or mutating the host: a failed
        // allocation must not leak references or turn an applied key into retry.
        if(!finish&&text.size()>128)return E_INVALIDARG;
        std::wstring nextCompositionText;if(!finish)nextCompositionText=text;
        ITfRange* range=nullptr;HRESULT h=S_OK;bool started=false;
        auto hasFocus = [&] {
            return (!textAttempt && !manager) || editTargetCurrent(c);
        };
        // Bind direct punctuation as well as preedit to the actual selection.
        // An active composition owns its text range separately from its caret.
        wangshu::voice_position::Range initialSelection;
        const bool initial = !editComposition && !local && !expectedVoice;
        if (!expectedVoice && (finish || !local)) {
            if (!hasFocus() || !sameEdit()) return E_ABORT;
            initialSelection = currentSelection(c, cookie);
            if (!initialSelection || !sameEdit()) return E_ABORT;
        }
        if (initial) {
            auto& selection = initialSelection;
            LONG relation = 0;
            // A failed comparison cannot be a reason to switch to QUERYONLY.
            // The insertion range might omit an active or second selection.
            if (!selection || selection->CompareStart(cookie, selection.get(), TF_ANCHOR_END,
                                                      &relation) != S_OK || relation > 0)
                return E_ABORT;
            if (!finish && relation < 0) range = selection.release();
        }
        if(!sameEdit()){
            drop(range);
            return E_ABORT;
        }
        if(editComposition){
            editComposition->AddRef();
            h=editComposition->GetRange(&range);
            editComposition->Release();
        }else if(!range){
            ITfInsertAtSelection* insert=nullptr;
            h = c->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&insert));
            if (h != S_OK || !insert) {
                drop(insert);
                return FAILED(h) ? h : E_FAIL;
            }
            h = sameEdit() ? insert->InsertTextAtSelection(cookie, TF_IAS_QUERYONLY, L"", 0, &range) : E_ABORT;
            insert->Release();
        }
        wangshu::voice_position::Range rangeOwner(range);
        if(!sameEdit())return E_ABORT;
        if (h != S_OK || !range) return FAILED(h) ? h : E_FAIL;
        // A password input scope may be exposed even when keyboard-disabled is unset.
        bool privateValue=false;
        h=inputScopeAllows(c,cookie,range,expectedVoice!=nullptr,&privateValue);
        if(!sameEdit())return E_ABORT;
        updateInputPrivacy(privateValue);
        if(!sameEdit())return E_ABORT;
        if(FAILED(h))return h;
        if (initial && initialSelection &&
                (!sameSelectionBounds(cookie, range, initialSelection.get()) ||
                 !currentSelectionMatches(c, cookie, initialSelection.get()) || !sameEdit()))
            return E_ABORT;
        // Snapshot the text too, since a newer composition can reuse this member.
        const auto originalText=compositionText;
        if(editComposition&&!sameCompositionRange(c,cookie,range,originalText))return E_ABORT;
        auto matchesUppercase=[&]{
            if(!uppercase)return true;
            wangshu::voice_position::Snapshot actual;
            return currentUppercase()&&SUCCEEDED(uppercasePosition(c,cookie,actual))&&actual==*uppercase->position&&
                   (editComposition?sameCompositionRange(c,cookie,range,originalText):
                    wangshu::grapheme_backspace::sameCaret(c,cookie,range))&&currentUppercase();
        };
        if(!sameEdit()||!matchesUppercase()||!sameEdit())return E_ABORT;
        if(local){
            if(!finish){
                if (textAttempt) textAttempt->staged = local;
                else compositionText.swap(nextCompositionText);
                return S_OK;
            }
            if(!selectedPreeditMatches(c,cookie,range,local)||!sameEdit())return E_ABORT;
        }
        // Establish ownership before changing any text. A refused composition must be inert.
        if(!finish&&!composition&&!local){
            LONG relation=0;
            h = range->CompareStart(cookie, range, TF_ANCHOR_END, &relation);
            if (!sameEdit()) return E_ABORT;
            if (h != S_OK || relation > 0) return FAILED(h) ? h : E_FAIL;
            if (relation < 0) {
                // Leave the original selected text in the document while the user
                // edits the candidate buffer. Only an explicit confirmation writes.
                auto pending=std::make_shared<SelectedPreedit>();
                std::wstring original;
                const auto initialEdit=hostEditRevision;
                const auto canRead=[&]{
                    return sameEdit()&&initialEdit==hostEditRevision&&!privateInput&&!editNotificationDepth&&
                        (preeditRequest.context!=c||preeditRequest.edit==hostEditRevision);
                };
                if(SUCCEEDED(wangshu::voice_position::clone(range,pending->range))&&
                        !privateValue&&!(activationFlags&TF_TMAE_SECUREMODE)&&
                        currentSelectionMatches(c,cookie,range)&&
                        SUCCEEDED(inputScopeAllows(c,cookie,range,true))&&
                        readSelectedDraft(c,cookie,range,original,canRead))
                    pending->original=std::move(original);
                auto* top=focused();
                const bool elsewhere=top&&top!=c;
                drop(top);
                if(!sameEdit())return E_ABORT;
                // An edit or lost observation during the first range read
                // predates selectedPreedit. Do not publish a stale proof or
                // pass the original keystroke through to the new selection.
                if(preeditRequest.context==c&&preeditRequest.edit!=hostEditRevision){
                    buffer.clear();
                    page=0;
                    ++revision;
                    return E_ABORT;
                }
                if(elsewhere)return E_ABORT;
                if (textAttempt) {
                    textAttempt->staged = std::move(pending);
                    return S_OK;
                }
                selectedPreedit=std::move(pending);
                composingContext=c;c->AddRef();
                compositionText.swap(nextCompositionText);
                return S_OK;
            }
            ITfContextComposition* cc=nullptr;
            ITfComposition* owned=nullptr;
            h = c->QueryInterface(IID_ITfContextComposition, reinterpret_cast<void**>(&cc));
            if (h != S_OK || !cc) {
                drop(cc);
                return FAILED(h) ? h : E_FAIL;
            }
            h = sameEdit() ? cc->StartComposition(cookie, range, this, &owned) : E_ABORT;
            cc->Release();
            if (h != S_OK && SUCCEEDED(h)) h = E_FAIL;
            // StartComposition can call the editor before it returns the
            // owned object. Recheck the scope and the actual first caret.
            if (textAttempt && owned && SUCCEEDED(h) && sameEdit()) {
                bool nowPrivate = false;
                h = inputScopeAllows(c, cookie, range, false, &nowPrivate);
                if (SUCCEEDED(h) && (nowPrivate != privateValue || !sameEdit() || !hasFocus() ||
                        !currentSelectionMatches(c, cookie, range))) {
                    h = E_ABORT;
                }
            }
            if(FAILED(h)||!owned||!sameEdit()||!matchesUppercase()||!sameEdit()){
                const auto rejected=FAILED(h)?h:owned?E_ABORT:E_ACCESSDENIED;
                if(owned){owned->EndComposition(cookie);owned->Release();}
                return rejected;
            }
            composition=editComposition=owned;
            composingContext=editContext=c;
            c->AddRef();
            started=true;
        }
        if(expectedVoice){
            const HRESULT position=checkVoiceWrite(c,cookie,*expectedVoice,range);
            if(!sameEdit()||voiceWriteStarted)return E_ABORT;
            if(FAILED(position)){
                if(position==E_ACCESSDENIED)updateInputPrivacy(true);
                else retainVoice();
                return position;
            }
            // The host may reenter, defer visibility or report failure after
            // accepting SetText. This review must never dispatch a second write.
            voiceWriteStarted=true;
        }
        // Range, selection and scope callbacks may edit the dictionary since
        // validCandidate(). A changed source retires this click before dispatch.
        if (action && action->personal &&
                (!sameEdit() || !personalSourcesCurrent(*action) || !sameEdit())) return E_ABORT;
        if (!expectedVoice && !started &&
                (!hasFocus() || !sameEdit() || !currentSelectionMatches(c, cookie, initialSelection.get()) ||
                 !sameEdit())) return E_ABORT;
        // Once dispatched, finish checking the write even if a new click arrives.
        if(action)action->popupGesture=0;
        // A synchronous commit can nest inside a deletion or its undo. It can
        // replace equal-length text and restore the caret before OnEndEdit.
        // Retire the in-flight edit before SetText, even if the host writes
        // and then returns an error. Do not call the host again here.
        if(activeBackspace)activeBackspace->cancelled=true;
        // An identical replacement also ends ownership of any pending
        // deletion and previous speech. Keep retired references alive here:
        // a final COM Release between validation and SetText could reenter.
        auto retiredBackspace=std::move(backspaceClaim);
        if(retiredBackspace)expiredBackspaceClaim=true;
        const auto retiredBatch=batchDelete;
        clearBatchDelete();
        auto retiredSpeech=std::move(voiceUndo);
        if(retiredSpeech)clearVoiceUndo();
        else ++voiceUndoGeneration; // Undo may already hold the moved record.
        std::optional<Committing> applying;
        if (textAttempt && finish && !buffer.empty()) applying.emplace(committing, c, focusEpoch);
        dispatched = true;
        if (textAttempt) {
            textAttempt->dispatched = true;
            // A host may ask for a new key inside SetText or while unlocking.
            // Detach the submitted buffer before it can become raw input again.
            if (finish) textAttempt->consumed.swap(buffer);
        }
        h=range->SetText(cookie,0,text.c_str(),static_cast<LONG>(text.size()));
        if (textAttempt && h != S_OK && SUCCEEDED(h)) h = E_FAIL;
        if(!sameEdit()||!currentUppercase()||!sameEdit())return E_ABORT;
        if(SUCCEEDED(h)){
            if(!finish&&editComposition)compositionText.swap(nextCompositionText);
            if(expectedVoice){
                if(h!=S_OK||!placeVoiceCaret(c,cookie,range,text,*expectedVoice,stamp,epoch))return E_FAIL;
                if(!sameEdit())return E_ABORT;
                selectionPlaced=true;
            }else if(statusAtEntry == batchStatusRevision){
                ITfRange* end=nullptr;
                const auto cloned=range->Clone(&end);
                wangshu::voice_position::Range endpoint(end);
                if(!sameEdit())return E_ABORT;
                if (cloned == S_OK && end) {
                    const auto collapsed = end->Collapse(cookie, TF_ANCHOR_END);
                    TF_SELECTION selection{end, {TF_AE_NONE, FALSE}};
                    if (collapsed == S_OK && sameEdit() && currentUppercase() && sameEdit()) {
                        const bool place = hasFocus() && sameEdit() &&
                            acceptsPlacement(c, cookie, initialSelection.get(), end, privateValue) &&
                            sameEdit() && statusAtEntry == batchStatusRevision;
                        // Text has already been sent. Retire the attempted key,
                        // including any pending draft, without a second write.
                        if (!place && textAttempt) return E_ABORT;
                        selectionPlaced = place && c->SetSelection(cookie, 1, &selection) == S_OK;
                    }
                    if (!sameEdit()) return E_ABORT;
                }
                // Text was applied. Never retry it merely because the host
                // did not confirm the new caret, or learn from that placement.
                if (!selectionPlaced) {
                    try { status = L"文字已写入，光标位置未确认，请核对"; } catch (...) {}
                }
            }
        }
        if(!sameEdit())return E_ABORT;
        if(SUCCEEDED(h)&&statusAtEntry==batchStatusRevision)captureCaret(c,cookie,range);
        if(!sameEdit())return E_ABORT;
        applying.reset();
        if(local&&SUCCEEDED(h))clearSelectedPreedit();
        if(editComposition&&((finish&&SUCCEEDED(h))||(started&&FAILED(h)))){
            // Detach all state before calling EndComposition. The callback is
            // allowed to start another composition, including in the same field.
            auto* old=std::exchange(composition,nullptr);
            auto* target=std::exchange(composingContext,nullptr);
            compositionText.clear();
            endAccepted = old->EndComposition(cookie) == S_OK;
            old->Release();
            drop(target);
        }
        if(revision!=stamp)return E_ABORT;
        if(confirmed&&SUCCEEDED(h)&&selectionPlaced&&endAccepted&&personalizationAllowed(c,cookie)&&revision==stamp)
            *confirmed=sameCompositionRange(c,cookie,range,text,256)&&revision==stamp;
        return h;
    }
    HRESULT STDMETHODCALLTYPE OnSetFocus(BOOL foreground) override{
        textEditFocus=foreground!=FALSE;
        if(textEditFocus)bindFocusedTextEditSink();
        else{detachTextEditSink();focusLost();}
        return S_OK;
    }
    bool repeatedConfirmation(ITfContext* context,WPARAM key) const{
        if(key==VK_RETURN||key==VK_ESCAPE){
            // SetText has started. Reentrant confirmation or cancellation
            // must not interrupt placement and the matching readback.
            const auto writing=writingBatch.lock();
            if(writing&&writing->owner.get()==context&&(key==VK_ESCAPE||writing->confirmSeparately))return true;
            const auto checking=checkingBatch.lock();
            if(key==VK_RETURN&&checking&&checking->confirmSeparately&&checking->owner.get()==context)return true;
        }
        return voiceWriteStarted&&context==voiceTarget&&
            (key==VK_RETURN||key==VK_SPACE||(key=='V'&&ctrl()&&shift()));
    }
    bool insideCommit(ITfContext* context, WPARAM key, LPARAM message, BOOL* eat, bool inquiry) {
        if (!committing || context != committing->owner || focusEpoch != committing->epoch) return false;
        // A nested navigation inquiry alone must not invalidate the in-flight
        // commit. An already claimed editing key cannot fall through as raw
        // application input or target a different composition after unlocking.
        auto* slot = inputSlot(key);
        const bool editing = (slot && *slot) || (chinese && !(keyModifiers() & 6u) &&
            ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') ||
             key == VK_SPACE || key == VK_RETURN || key == VK_ESCAPE || key == VK_BACK ||
             (key >= VK_OEM_1 && key <= VK_OEM_3) || (key >= VK_OEM_4 && key <= VK_OEM_7)));
        *eat = editing ? TRUE : FALSE;
        if (editing && slot) {
            if (inquiry) {
                if (!*slot) *slot = inputAt(context, key, message);
                (*slot)->claimed = true;
                (*slot)->ambiguous = true;
            } else {
                slot->reset();
                interruptedKey = revision;
            }
        }
        return true;
    }
    HRESULT STDMETHODCALLTYPE OnTestKeyDown(ITfContext* c,WPARAM k,LPARAM message,BOOL* eat) override{
        if(!eat)return E_POINTER;
        if (insideCommit(c,k,message,eat,true)) return S_OK;
        if(voiceUndo)voiceUndo->awaitingOwnEnd=false;
        if(k==VK_BACK){
            // The host can omit a claimed down after dispatching its up.
            // A new inquiry, even with the same LPARAM, starts fresh.
            releasedBatchBackClaim.reset();
            if(activeBackspace){
                if(activeBackspace->owner!=c||activeBackspace->message!=message)
                    activeBackspace->cancelled=true;
                *eat=TRUE;
                return S_OK;
            }
            if(releasedBackspace){
                releasedBackspace=false;
                expiredBackspaceClaim=false;
            }
            if(backspaceClaim||expiredBackspaceClaim){
                if(backspaceClaim&&(backspaceClaim->owner.get()!=c||backspaceClaim->message!=message))
                    expireBackspace();
                *eat=TRUE;
                return S_OK;
            }
        }
        auto* slot=inputSlot(k);
        if(slot&&*slot&&(*slot)->released)slot->reset();
        if(slot&&*slot){
            // A second inquiry cannot bind this press to a replacement result.
            auto& original=**slot;
            if(original.message!=message){
                // An autorepeat can be queried before the initial key is
                // delivered. Keep it bound to the same editor and sequence.
                if(!(original.message&PreviousKeyDown)&&(message&PreviousKeyDown)&&
                   (!original.repeatOrder||original.repeatMessage==message)){
                    if(!original.repeatOrder){
                        original.repeatMessage=message;
                        original.repeatOrder=++inputOrder;
                    }
                    if(staleInput(original,c,k,original.message))original.ambiguous=true;
                }else original.ambiguous=true;
            }
            *eat=TRUE;
            return S_OK;
        }
        auto press=inputAt(c,k,message);
        if(repeatedConfirmation(c,k)){
            // A nested inquiry can arrive after another review or preview opens.
            if(slot){press.ambiguous=true;*slot=press;}
            *eat=TRUE;
            return S_OK;
        }
        if(claimEditorKey(c,k,message)){*eat=TRUE;return S_OK;}
        if(editorPanel&&voiceModifier(k)){*eat=FALSE;return S_OK;}
        if(claimBatchKey(c,k,message)){*eat=TRUE;return S_OK;}
        if(keepBatchUndoOnModifier(c,k)){*eat=FALSE;return S_OK;}
        if(k=='Z'){
            // A repeated preflight call for the same dispatch retains its
            // original ownership even if focus or the undo slot has changed.
            if(voiceUndoClaim&&voiceUndoClaim->message==message){*eat=TRUE;return S_OK;}
            voiceUndoClaim.reset();
            if(!(message&PreviousKeyDown))voiceUndoKeyDown=false;
            if(voiceUndoShortcut(k)&&((voiceUndo&&voiceUndo->owner.get()==c)||voiceUndoKeyDown)){
                // Consume a nested press without allowing its delayed down
                // to undo a write acknowledged only after the inquiry.
                voiceUndoClaim = VoiceUndoClaim{message, voiceUndoGeneration, transactionRevision,
                                                voiceUndo && voiceUndo->requestConfirmed};
                voiceUndoKeyDown=true;
                *eat=TRUE;
                return S_OK;
            }
        }
        if(voiceUndo&&!voiceModifier(k)){clearVoiceUndo();update();}
        if(auto panel=clipboardPanel){
            const auto generation=panel->generation;
            if(c==panel->owner.get()&&clipboardCurrent(panel,generation)){
                if(clipboardKey(k)&&slot){
                    // Another inquiry must not transfer this press to a new
                    // document, panel or voice review. Reuse the per-key guard.
                    if(*slot){
                        (*slot)->ambiguous=true;
                    }else{
                        press.claimed=true;
                        press.printable=false;
                        press.clipboardGeneration=generation;
                        *slot=press;
                    }
                    *eat=TRUE;
                    return S_OK;
                }
                if(ctrl()&&!shift()&&!(GetKeyState(VK_MENU)&0x8000)&&(k=='C'||k==VK_INSERT)){
                    *eat=FALSE;
                    return S_OK;
                }
            }
            // A visible menu still owns this press when its target expires.
            // Never reinterpret Return, a row number or Back as a document edit.
            const bool menuPress = c == panel->owner.get() && slot && clipboardKey(k);
            if (menuPress) {
                if (*slot) {
                    (*slot)->ambiguous = true;
                } else {
                    press.claimed = true;
                    press.ambiguous = true;
                    press.printable = false;
                    press.clipboardGeneration = generation;
                    *slot = press;
                }
            }
            if (clipboardPanel == panel && panel->generation == generation) {
                clearClipboard();
                status.clear();
                update();
            }
            if (menuPress) {
                *eat = TRUE;
                return S_OK;
            }
        }
        expireBackspace();
        bool hadCalculation=!calculation.empty();clearCalculation();
        if(hadCalculation){status.clear();update();}
        invalidatePending();
        if((listening||!voiceReview.empty())&&!voiceModifier(k)&&k!=VK_ESCAPE&&!(ctrl()&&shift()&&k=='V')&&
            (voiceReview.empty()||(k!=VK_RETURN&&k!=VK_SPACE))){
            stopVoice(true);
            if(voiceGeneration==press.generation+1&&voiceReview.empty()){
                press.generation=voiceGeneration;
                press.reviewing=false;
            }
            status.clear();
            update();
        }
        if(claimUppercase(c,k,message)){*eat=TRUE;return S_OK;}
        *eat=eats(c,k);
        advanceTyping(press,false);
        if(*eat&&slot){
            if(*slot)(*slot)->ambiguous=true;
            else {
                ++press.stamp; // invalidatePending above
                press.claimed=true;
                *slot=press;
            }
        }
        if(!*eat&&k==VK_BACK){
            ActiveBackspace active(activeBackspace,c,message);
            auto plan=prepareBackspace(c,message);
            if(active.cancelled){
                // Plain text is handled by the host even if a key-up arrived
                // during the probe. Never fall through after a nested dispatch.
                expiredBackspaceClaim=plan||!active.released;
                releasedBackspace=expiredBackspaceClaim&&active.released;
                *eat=expiredBackspaceClaim;
            }else{
                backspaceClaim=std::move(plan);
                *eat=backspaceClaim?TRUE:FALSE;
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnTestKeyUp(ITfContext* c,WPARAM key,LPARAM,BOOL* eat) override{
        if(!eat)return E_POINTER;
        releaseInput(key);
        if(editorKeyClaim&&editorKeyClaim->key==key)editorKeyClaim.reset();
        if(key==VK_BACK&&(batchBackDown||batchBackClaim)){
            // An inquiry during key-down cannot authorize a later prompt.
            if(batchDelete&&!batchDelete->undo&&!batchDelete->prompt)
                batchDelete->releasedBeforePrompt=true;
            *eat=TRUE;
            return S_OK;
        }
        if(key==VK_RETURN&&batchConfirmClaim)batchConfirmClaim->operation.reset();
        if(key=='Z')releaseBatchUndoKey(c);
        if(voiceModifier(key))releaseBatchModifier();
        if(uppercaseClaim&&uppercaseClaim->key==key)uppercaseClaim.reset();
        if(key=='Z'){voiceUndoClaim.reset();voiceUndoKeyDown=false;}
        if(key==VK_BACK)releaseBackspace();
        *eat=FALSE;
        if(clipboardPanel||editorPanel)return S_OK;
        const bool movement=key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN||key==VK_HOME||key==VK_END;
        if(!ctrl()&&!(GetKeyState(VK_MENU)&0x8000)&&
                (movement||character(key)||key==VK_SPACE||key==VK_RETURN||key==VK_BACK||key==VK_DELETE))
            requestCalculation(c,movement);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyUp(ITfContext* c,WPARAM key,LPARAM,BOOL* eat) override{
        if(!eat)return E_POINTER;
        releaseInput(key);
        if(key==VK_BACK)releaseBackspace();
        if(key==VK_BACK&&(batchBackDown||batchBackClaim)){
            const bool wasDown=batchBackDown;
            if(wasDown&&pendingBatchReleases&&pendingBatchReleases!=~0u)--pendingBatchReleases;
            // A new inquiry may already have disarmed the preceding press.
            // Leave its unresolved releases consumable, never authorizing.
            batchBackDown=pendingBatchReleases!=0;
            if(batchBackClaim)
                releasedBatchBackClaim=std::exchange(batchBackClaim,std::nullopt);
            // A release cannot identify its press once two presses overlap.
            // Keep this prompt tied to a separate confirmation, even after
            // both releases arrive. Only a new press may resume normal mode.
            if(batchDelete&&batchDelete->confirmSeparately){
                *eat=TRUE;
                return S_OK;
            }
            if(wasDown&&batchShortcut()&&batchDelete&&batchDelete->prompt&&status==BatchDeleteHint&&popup&&IsWindowVisible(popup))
                applyBatchDelete(c,false);
            else if(batchDelete&&!batchDelete->undo){clearBatchDelete();update();}
            *eat=TRUE;
            return S_OK;
        }
        if(key==VK_RETURN&&batchConfirmClaim)batchConfirmClaim->operation.reset();
        if(key=='Z')releaseBatchUndoKey(c);
        if(voiceModifier(key))releaseBatchModifier();
        if(uppercaseClaim&&uppercaseClaim->key==key)uppercaseClaim.reset();
        if(key=='Z'){voiceUndoClaim.reset();voiceUndoKeyDown=false;}
        *eat=FALSE;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPreservedKey(ITfContext*,REFGUID,BOOL* eat) override{if(!eat)return E_POINTER;*eat=FALSE;return S_OK;}
    HRESULT keyDownImpl(ITfContext* c,WPARAM k,LPARAM message,BOOL* eat,const InputKey& press){
        if(!eat)return E_POINTER;
        const bool hadCalculation=!calculation.empty();
        if(hadCalculation||predictionRequest)clearCalculation();
        if(hadCalculation){status.clear();update();}
        invalidatePending();
        *eat=eats(c,k);
        if(staleInput(press,c,k,message,true)||(!*eat&&press.claimed)){*eat=TRUE;return S_OK;}
        if(!*eat)return S_OK;
        const auto editStamp=revision;
        const bool emojiSearch=wangshu::symbol_panel::searching(buffer);
        const bool emojiFavorites=buffer==wangshu::symbol_panel::Favorites;
        const bool emojiPicker=emojiSearch||emojiFavorites;
        if((k==VK_RETURN||k==VK_SPACE)&&buffer==wangshu::clipboard_edit::Command&&!ctrl()&&!shift()){
            auto proof=displayed;
            // This command has no preedit candidate row. Bind the existing
            // composition proof to the dispatch context before it is cleared.
            proof.context=c;
            const auto epoch=focusEpoch;
            if(commit(c,"",false,&proof)&&focusEpoch==epoch)startClipboard(c);
            *eat=TRUE;
            return S_OK;
        }
        if(ctrl()&&shift()&&k=='V'){
            if(message&PreviousKeyDown)return S_OK;
            if(emojiPicker){if(!commit(c,""))return S_OK;}
            else if(!buffer.empty()&&!(candidates.empty()?commit(c,wangshu::mixed::raw(buffer)):selectCandidate(c,0)))return S_OK;
            startVoice(c);return S_OK;
        }
        if((listening||voiceSapiStarting)&&k==VK_ESCAPE){const bool stopped=stopVoice();voiceRecovery.clear();status=stopped?L"":VoiceStopPendingHint;update();return S_OK;}
        if(!voiceReview.empty()){if(k==VK_RETURN||k==VK_SPACE){std::string value=voiceReview;commit(c,value);*eat=TRUE;return S_OK;}if(k==VK_ESCAPE){stopVoice();voiceRecovery.clear();status.clear();update();return S_OK;}stopVoice(true);}
        if(listening||voiceSapiStarting)stopVoice();
        if(ctrl()&&shift()&&k=='M'){math=!math;status=math?L"数学模式 · \\alpha 符号 · 算式 = 后点选精确结果":L"";update();return S_OK;}
        if(k==VK_SPACE&&shift()){if(!buffer.empty()&&!commit(c,emojiPicker?"":wangshu::mixed::raw(buffer)))return S_OK;chinese=!chinese;status=chinese?L"中文输入":L"English";update();return S_OK;}
        if(k==VK_NEXT||k==VK_PRIOR){
            if(page==QuickFuzzyPage)page=0;
            else if(k==VK_NEXT&&shift()&&displayed.fuzzyShortcut)page=QuickFuzzyPage;
            else if(k==VK_PRIOR&&page)page--;
            else if(k==VK_NEXT&&!personalLookup(buffer,page+1).empty())page++;
            update();
            return S_OK;
        }
        char mixedKey=character(k);
        if((buffer.empty()||buffer[0]!='\\')&&(mixedKey=='`'||(wangshu::mixed::active(buffer)&&mixedKey>=32&&mixedKey<=126))){
            if(buffer.size()>=128){*eat=TRUE;return S_OK;}
            buffer.push_back(mixedKey);page=0;status=L"中英分段：反引号切换原文英段；关闭英段后空格确认，Enter原文";
            const auto length=buffer.size();
            if(mixedKey!='`')*eat=acceptPreeditKey(c);
            if(*eat&&buffer.size()==length&&buffer.back()==mixedKey)advanceTyping(press,true);
            update();return S_OK;
        }
        if(!buffer.empty()&&buffer[0]=='\\'&&k>='0'&&k<='9'&&!dictionary().lookup(buffer+static_cast<char>(k)).empty()){
            buffer.push_back(static_cast<char>(k));page=0;*eat=acceptPreeditKey(c);update();return S_OK;
        }
        if(!buffer.empty()&&k>='1'&&k<='9'){
            const bool protectSelection=static_cast<bool>(selectedPreedit);
            size_t n=static_cast<size_t>(k-'1');
            bool openingCategory=buffer==wangshu::symbol_panel::Prefix;
            if(n<candidates.size()){
                const bool confirmed=selectCandidate(c,n);
                *eat=confirmed||openingCategory||protectSelection||emojiPicker||editStamp!=revision;
                if(confirmed&&buffer.empty())advanceTyping(press,true);
            }
            return S_OK;
        }
        if(k==VK_SPACE||k==VK_RETURN){
            if(emojiPicker){
                if(!candidates.empty())selectCandidate(c,uiCandidates?uiCandidates->selection():0);
                return S_OK;
            }
            const bool protectSelection=static_cast<bool>(selectedPreedit);
            bool openingCategory=k==VK_SPACE&&buffer==wangshu::symbol_panel::Prefix&&!candidates.empty();
            const bool confirmed=k==VK_RETURN||candidates.empty()?commit(c,wangshu::mixed::raw(buffer)):
                selectCandidate(c,uiCandidates?uiCandidates->selection():0)||openingCategory;
            *eat=confirmed||protectSelection||editStamp!=revision;
            if(confirmed&&buffer.empty())advanceTyping(press,true);
            return S_OK;
        }
        if(k==VK_ESCAPE){
            const bool cleared=commit(c,"");
            *eat=cleared||editStamp!=revision;
            if(cleared&&buffer.empty())advanceTyping(press,true);
            return S_OK;
        }
        if(k==VK_BACK){
            std::string previous=buffer;
            const auto previousPage=page;
            if(!buffer.empty())buffer.pop_back();
            page=0;
            const auto input=compositionInput(buffer);
            *eat=TRUE;
            if(compositionInput(previous)!=input){
                const auto result=request(c,wide(input),buffer.empty());
                if(editStamp!=revision)return S_OK;
                if(FAILED(result)){
                    buffer=std::move(previous);
                    page=previousPage;
                    status=L"编辑器暂时拒绝删除，拼音仍保留，可重试";
                }else advanceTyping(press,true);
            }
            update();
            return S_OK;
        }
        char a=character(k);std::string punctuation=dictionary().punctuation(a,true);
        if(emojiPicker){
            if(a&&std::strchr(",.?!;:",a)){commit(c,punctuation);return S_OK;}
            if(emojiSearch&&((a>='a'&&a<='z')||(a>='A'&&a<='Z'))&&
                    buffer.size()<wangshu::symbol_panel::SearchPrefix.size()+wangshu::symbol_panel::SearchLimit){
                // The query stays in the palette. Only the owned command is
                // shown as composing text until a candidate is confirmed.
                buffer.push_back(a);
                page=0;
                status.clear();
                update();
            }
            return S_OK;
        }
        if(a&&std::strchr(",.?!;:",a)){
            const bool protectSelection=static_cast<bool>(selectedPreedit);
            const bool confirmed=!buffer.empty()&&!candidates.empty()&&buffer!=wangshu::symbol_panel::Prefix
                ?selectCandidate(c,0,false,punctuation)
                :commit(c,wangshu::mixed::raw(buffer)+punctuation);
            *eat=confirmed||protectSelection||editStamp!=revision;
            if(confirmed&&buffer.empty())advanceTyping(press,true);
            return S_OK;
        }
        if(buffer.size()>=128){*eat=TRUE;return S_OK;}
        const auto length=buffer.size();
        buffer.push_back(a);
        page=0;
        status.clear();
        *eat=acceptPreeditKey(c);
        if(*eat&&buffer.size()==length+1&&buffer.back()==a)advanceTyping(press,true);
        update();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyDown(ITfContext* c,WPARAM k,LPARAM l,BOOL* eat) override{
        if(!eat)return E_POINTER;
        if (insideCommit(c,k,l,eat,false)) return S_OK;
        if(voiceUndo)voiceUndo->awaitingOwnEnd=false;
        if(k==VK_BACK&&releasedBatchBackClaim&&*releasedBatchBackClaim==l){
            // Its up already cancelled the unseen preview (or finished the
            // original key before a repeat). Never delegate this stale down.
            releasedBatchBackClaim.reset();
            *eat=TRUE;
            return S_OK;
        }
        if(k==VK_BACK&&activeBackspace){
            activeBackspace->cancelled=true;
            *eat=TRUE;
            return S_OK;
        }
        if(k==VK_BACK&&(backspaceClaim||expiredBackspaceClaim)){
            *eat=TRUE;
            ActiveBackspace active(activeBackspace,c,l);
            auto claim=std::move(backspaceClaim);
            expiredBackspaceClaim=false;
            releasedBackspace=false;
            if(claim)applyBackspace(c,l,*claim);
            return S_OK;
        }
        // Direct dispatch is permitted, but callbacks during key routing
        // must not change the result we are about to confirm.
        auto press=inputAt(c,k,l);
        bool claimedReview=false;
        if(auto* slot=inputSlot(k)){
            if(*slot){
                press=**slot;
                claimedReview=press.reviewing&&(k==VK_RETURN||k==VK_SPACE);
                if(press.repeatOrder){
                    auto& repeat=**slot;
                    repeat.message=press.repeatMessage;
                    repeat.order=press.repeatOrder;
                    repeat.repeatOrder=0;
                    if(staleInput(press,c,k,l))repeat.ambiguous=true;
                } else if (press.clipboardGeneration) {
                    // Preserve the consumed key even if this down closes the menu.
                    // A new test inquiry retires this entry before binding its own.
                    (*slot)->released = true;
                    (*slot)->ambiguous = true;
                } else slot->reset();
            }
            if(!press.clipboardGeneration&&staleInput(press,c,k,l)){*eat=TRUE;return S_OK;}
        }
        if(press.clipboardGeneration){
            *eat=TRUE;
            if (press.released && press.ambiguous) return S_OK;
            try{
                auto panel=clipboardPanel;
                const auto generation=press.clipboardGeneration;
                if(panel&&panel->generation==generation){
                    if(c==panel->owner.get()&&clipboardCurrent(panel,generation)){
                        if(!staleInput(press,c,k,l))clipboardKeyDown(panel,k);
                    }else if(clipboardPanel==panel&&panel->generation==generation){
                        clearClipboard();status.clear();update();
                    }
                }
            }catch(...){clearClipboard();status=L"剪贴板操作已停止，请核对正文";update();}
            return S_OK;
        }
        // Only the inquiry for this physical press can bind a clipboard row.
        // A duplicate or unpaired down must neither toggle the current row
        // nor become a document key after the original inquiry was consumed.
        if (clipboardPanel && c == clipboardPanel->owner.get() && clipboardKey(k)) {
            *eat = TRUE;
            return S_OK;
        }
        if (!press.claimed && clipboardPanel && c == clipboardPanel->owner.get()
                && k >= 'A' && k <= 'Z' && !(press.modifiers & 6u)) {
            const auto menu = clipboardGeneration;
            const auto edits = hostEditRevision;
            clearClipboard();
            status.clear();
            update();
            // EndUIElement may replace the panel, document or selection.
            if (clipboardPanel || clipboardGeneration != menu || edits != hostEditRevision
                    || press.epoch != focusEpoch || press.edit != backspaceEditRevision
                    || press.stamp != revision || press.generation != voiceGeneration
                    || press.order != inputOrder || !buffer.empty()) {
                *eat = TRUE;
                return S_OK;
            }
        }
        if(repeatedConfirmation(c,k)){*eat=TRUE;return S_OK;}
        if(dispatchEditorKey(c,k,l)){*eat=TRUE;return S_OK;}
        if(editorPanel&&voiceModifier(k)){*eat=FALSE;return S_OK;}
        if(dispatchBatchKey(c,k,l)){*eat=TRUE;return S_OK;}
        if(keepBatchUndoOnModifier(c,k)){*eat=FALSE;return S_OK;}
        if(k=='Z'){
            const auto undoClaim=std::exchange(voiceUndoClaim,std::nullopt);
            if(undoClaim&&undoClaim->message==l){
                *eat=TRUE;
                if (!(l & PreviousKeyDown) && voiceUndoShortcut(k) && undoClaim->confirmedAtInquiry &&
                    undoClaim->generation == voiceUndoGeneration && voiceUndo && voiceUndo->requestConfirmed) {
                    if (undoClaim->transaction == transactionRevision) {
                        undoVoiceWrite(c);
                    } else {
                        // Consume the key already claimed by this generation.
                        // Do not pass it to the host as a general Undo.
                        clearVoiceUndo();
                        update();
                    }
                }
                return S_OK;
            }
        }
        if(voiceUndo&&!voiceModifier(k)){clearVoiceUndo();update();}
        if(uppercaseClaim&&uppercaseClaim->key==k&&uppercaseClaim->message==l){
            auto claim=std::exchange(uppercaseClaim,std::nullopt);
            *eat=TRUE;
            applyUppercase(c,*claim);
            return S_OK;
        }
        if(k!=VK_BACK)expireBackspace();
        // A push callback may precede publication of the new top. Only the
        // current context can start a fresh composition after that transition.
        leaveCompositionFor(c);
        try{
            const auto beforeStatus = batchStatusRevision;
            const auto rejections = rejectedStatusQueries;
            const auto editRejections = rejectedKeyEdits;
            const auto result=keyDownImpl(c,k,l,eat,press);
            // Returning an already claimed letter or space after a rejected
            // write lock would let it fall through as native application input.
            if (claimedReview || (press.claimed && (beforeStatus != batchStatusRevision ||
                                                    rejections != rejectedStatusQueries ||
                                                    editRejections != rejectedKeyEdits))) *eat = TRUE;
            return result;
        }
        catch(const std::bad_alloc&){*eat=press.claimed;return E_OUTOFMEMORY;}
        catch(...){*eat=press.claimed;return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr*) override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr*) override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* document,ITfDocumentMgr*) override{
        textEditFocus=false;
        detachTextEditSink();
        const auto binding=textEditBinding;
        focusLost();
        if(!document||!manager||textEditBinding!=binding)return S_OK;
        textEditFocus=true;
        bindFocusedTextEditSink();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext* c) override{
        if(backgroundContext(c))return S_OK;
        if(textEditAllowed()&&c)bindTextEditSink(c);
        if(leaveCompositionFor(c))return S_OK;
        clearUppercase();
        clearVoiceUndo();
        if(clipboardPanel){clearClipboard();status.clear();if(popup)ShowWindow(popup,SW_HIDE);}
        if(c!=voiceTarget&&(listening||voiceSapiStarting||!voiceReview.empty())){stopVoice(true);status.clear();if(popup)ShowWindow(popup,SW_HIDE);}
        clearCalculation();
        cancelLearning();
        ++focusEpoch;
        invalidatePending();
        endCandidateUI();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* c) override{
        if(c&&c==textEditContext)bindFocusedTextEditSink(c);
        if(c&&c==preeditOwner()){focusLost();return S_OK;}
        if(backgroundContext(c))return S_OK;
        clearUppercase();
        clearVoiceUndo();
        if(clipboardPanel){clearClipboard();status.clear();endCandidateUI();if(popup)ShowWindow(popup,SW_HIDE);}
        clearCalculation();
        cancelLearning();
        invalidatePending();
        if(c==voiceTarget){stopVoice(true);status.clear();if(popup)ShowWindow(popup,SW_HIDE);}
        if(uiCandidates&&uiCandidates->target==c)endCandidateUI();
        return S_OK;
    }
    struct SpeechInterval {size_t begin,end;};

    // A closing notification can describe only one update. Compare positions
    // without fetching text, and stop at the second range.
    static bool singleWriteUpdate(ITfContext* context,TfEditCookie cookie,
                                  IEnumTfRanges* updates,ITfRange* first,
                                  const SpeechInterval* speech){
        if(speech){
            auto target=wangshu::grapheme_backspace::plannedRange(
                context,cookie,speech->begin,speech->end);
            if(!target||!wangshu::grapheme_backspace::sameBounds(cookie,first,target.get()))
                return false;
        }else{
            ITfRange* raw=nullptr;
            const auto result=context->GetStart(cookie,&raw);
            wangshu::voice_position::Range start(raw);
            LONG order=1;
            if(result!=S_OK||!start||
               first->CompareStart(cookie,start.get(),TF_ANCHOR_START,&order)!=S_OK||order!=0)
                return false;
        }
        ITfRange* extra=nullptr;
        ULONG fetched=1;
        const auto next=updates->Next(1,&extra,&fetched);
        const bool finished=next==S_FALSE&&fetched==0&&!extra;
        drop(extra);
        return finished;
    }

    static bool editHasUpdates(ITfEditRecord* record,DWORD flags,const GUID** properties,
                               ULONG size,bool& known,ITfContext* writingContext=nullptr,
                               TfEditCookie cookie=TF_INVALID_COOKIE,const SpeechInterval* speech=nullptr){
        IEnumTfRanges* updates=nullptr;
        ITfRange* range=nullptr;
        ULONG count=0;
        const auto result=record->GetTextAndPropertyUpdates(flags,properties,size,&updates);
        if(result!=S_OK)known=false;
        bool any=false;
        if(SUCCEEDED(result)&&updates){
            const auto next=updates->Next(1,&range,&count);
            any=next==S_OK&&count==1&&range;
            if(!any && !(next==S_FALSE&&count==0&&!range))known=false;
            if(any&&known&&writingContext&&!singleWriteUpdate(writingContext,cookie,updates,range,speech))
                known=false;
        }
        drop(range);
        drop(updates);
        return any;
    }

    // Return true only for a confirmed ordinary scope. A short loss of
    // focus during the scope read must not leave an old voice session live.
    bool observeScopeEdit(ITfContext* context,TfEditCookie cookie,unsigned long long binding,
                          bool focusedHere,unsigned long long voice,unsigned long long undo){
        const auto stamp=revision, epoch=focusEpoch, observedEdit=hostEditRevision;
        auto current=[&]{
            return textEditBinding==binding&&textEditContext==context&&textEditAllowed()&&focusEpoch==epoch;
        };
        bool restricted=true;
        if(focusedHere){
            restricted=[&]{
                auto selection=currentSelection(context,cookie);
                return !selection||FAILED(inputScopeAllows(context,cookie,selection.get(),true));
            }();
            auto* foreground=focused();
            if(foreground!=context)restricted=true;
            drop(foreground);
        }
        if(!current()||revision!=stamp||hostEditRevision!=observedEdit||
           voiceGeneration!=voice||voiceUndoGeneration!=undo)return false;

        const auto affectedVoice=voiceGeneration;
        const bool speech=voiceTarget||listening||voiceSapiStarting||!voiceReview.empty();
        if(privateInput==restricted&&!(restricted&&(speech||!voiceRecovery.empty())))return !restricted;
        pendingHostEdit.reset();
        expireBackspace();
        pendingRevision=0;
        const auto transition=++revision;
        auto stillChanging=[&]{return current()&&revision==transition;};
        updateInputPrivacy(restricted);
        if(!stillChanging())return false;
        // Retire the old proofs now. Publish the refreshed candidate UI after
        // TSF releases the notification lock.
        clearCalculation(false);
        if(!stillChanging())return false;
        if(restricted){
            clearEditorPanel();
            clearBatchDelete();
            if(voiceGeneration==affectedVoice)voiceRecovery.clear();
            const auto generation=voiceGeneration;
            if(speech&&generation==affectedVoice){
                const bool stopped=stopVoice();
                if(!stillChanging()||voiceGeneration!=generation+1)return false;
                status=stopped?L"隐私输入框已取消语音":VoiceStopPendingHint;
            }
        }
        postScopeRefresh();
        return !restricted&&stillChanging();
    }

    void postScopeRefresh(){
        if(!popup||!PostMessageW(popup,HostEditMessage,0,0)){
            if(ensurePredictionWindow())PostMessageW(predictionWindow,ScopeRefreshMessage,0,0);
        }
    }

    bool suggestionOwnedBy(ITfContext* context,unsigned long long generation) const{
        return generation==calculationGeneration&&(calculationTarget==context||
            (predictionRequest&&predictionRequest->target.get()==context));
    }

    // A foreground refresh can replace the edit sink while a scope
    // notification is being classified. Retry once for the same field.
    bool interruptedScope(ITfContext* context,TfEditCookie cookie,unsigned long long voice,
                          unsigned long long undo,unsigned long long generation){
        auto speech=[&]{
            return voiceGeneration==voice&&
                (voiceTarget==context||(!voiceTarget&&!voiceRecovery.empty()));
        };
        auto affected=[&]{return speech()||suggestionOwnedBy(context,generation);};
        if(!affected())return false;
        const auto retry=textEditBinding;
        auto attached=[&]{
            return textEditBinding==retry&&textEditContext==context&&textEditAllowed();
        };
        if(editNotificationDepth==1&&attached()){
            auto* foreground=focused();
            const bool same=foreground==context;
            drop(foreground);
            if(same&&attached()&&affected()&&voiceGeneration==voice&&voiceUndoGeneration==undo){
                try{
                    if(observeScopeEdit(context,cookie,retry,true,voice,undo))return true;
                }catch(...){/* Treat an unverified scope as restricted for this session. */}
            }
        }
        // The field or the foreground may have changed again. Do not
        // apply the old field's privacy settings to a different editor.
        if(!speech())return false;
        voiceRecovery.clear();
        if(voiceTarget==context){
            const bool stopped=stopVoice();
            if(voiceGeneration!=voice+1)return false;
            status=stopped?L"无法确认输入范围，已取消语音":VoiceStopPendingHint;
        }
        if(popup)PostMessageW(popup,HostEditMessage,0,0);
        return false;
    }

    HRESULT STDMETHODCALLTYPE OnStatusChange(ITfContext* context, DWORD) override {
        if (!context || context != textEditContext ||
            (statusCookie == TF_INVALID_COOKIE && advisingStatus != textEditBinding)) return S_OK;
        // Notification is evidence of a transition, never a grant. Do not
        // query the host or release the snapshot during a reentrant callback.
        ++batchStatusRevision;
        // Invalidate outstanding key claims even when the host switches
        // back to writable before dispatch. A new physical key can retry.
        ++backspaceEditRevision;
        if ((batchDelete || voiceUndo) && popup) PostMessageW(popup, HostEditMessage, 0, 0);
        return S_OK;
    }

    void noteTransactionBoundary(ITfContext* context, bool started) noexcept {
        if (!context || context != textEditContext ||
            (transactionCookie == TF_INVALID_COOKIE && advisingTransaction != textEditBinding)) return;
        ++transactionRevision;
        lastBoundaryStarted = started;
        if (batchDelete && popup) PostMessageW(popup, HostEditMessage, 0, 0);
        // A transaction may contain several locks. A boundary can only
        // revoke attribution. It cannot identify an edit as our own.
        if (voiceUndo && voiceUndo->owner.get() == context) voiceUndo->awaitingOwnEnd = false;
        if (auto batch = writingBatch.lock(); batch && batch->owner.get() == context)
            batch->awaitingWriteEnd = false;
    }
    HRESULT STDMETHODCALLTYPE OnStartEditTransaction(ITfContext* context) override {
        noteTransactionBoundary(context, true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEndEditTransaction(ITfContext* context) override {
        noteTransactionBoundary(context, false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEndEdit(ITfContext* context,TfEditCookie cookie,ITfEditRecord* record) override{
        if(!context||context!=textEditContext||!textEditAllowed())return S_OK;
        // Host calls used to classify this notification can dispatch a pending key.
        struct NotificationGuard {
            unsigned& depth;
            ITfContext*& source;
            ITfContext* previous;
            NotificationGuard(unsigned& value, ITfContext*& active, ITfContext* incoming)
                : depth(value), source(active), previous(std::exchange(active, incoming)) { ++depth; }
            ~NotificationGuard() { source = previous; --depth; }
        } guard(editNotificationDepth, notifyingEditContext, context);
        const auto binding=textEditBinding;
        const auto voice=voiceGeneration,undo=voiceUndoGeneration;
        const auto generation=calculationGeneration;
        const auto priorSelection=selectedPreedit;
        auto retireSuggestion=[&]{
            // A reentrant request may have published another candidate with
            // the very same text. Only the previous proof has expired.
            if(!suggestionOwnedBy(context,generation))return;
            clearCalculation(false);
            postScopeRefresh();
        };
        auto stillBound=[&]{
            return textEditBinding==binding&&textEditContext==context&&textEditAllowed();
        };
        // An unreadable notification cannot establish an unchanged document.
        // A read in bindVoice may still be in progress without a voiceTarget.
        auto invalidateVoicePosition=[&]{
            if(!stillBound())return;
            ++hostEditRevision;
            if(voiceGeneration==voice&&voiceTarget==context)voicePositionEdited=true;
            if(voiceUndoGeneration==undo&&voiceUndo&&voiceUndo->owner.get()==context){
                clearVoiceUndo();
                if(popup)PostMessageW(popup,HostEditMessage,0,0);
            }
        };
        // Take the one closing slot before any host call, including the lock
        // query. No pointer into voiceUndo survives a reentrant notification.
        const auto speechEdit=backspaceEditRevision;
        const auto notificationTransaction = transactionRevision;
        const bool watchingSpeech=voiceUndo&&voiceUndo->owner.get()==context;
        std::optional<SpeechInterval> closingSpeech;
        if(watchingSpeech&&std::exchange(voiceUndo->awaitingOwnEnd,false))
            closingSpeech=SpeechInterval{voiceUndo->reverse.begin,voiceUndo->reverse.end};
        BOOL own=FALSE,selectionChanged=FALSE;
        const bool classified=record&&context->InWriteSession(client,&own)==S_OK;
        if(!classified)own=FALSE;
        const auto previousEdit=backspaceEditRevision;
        std::shared_ptr<BatchDelete> closingBatch;
        if(own){
            ++backspaceEditRevision;
            // Our completed deletion may report its own end before the
            // synchronous request returns. Never adopt a second notification.
            if(auto operation=writingBatch.lock();operation&&operation->awaitingWriteEnd&&
               operation->owner.get()==context&&operation->notifications==previousEdit&&
               editNotificationDepth==1&&stillBound()){
                // Consume the one end notification before asking the host
                // about its contents. Classification itself may re-enter.
                operation->awaitingWriteEnd=false;
                closingBatch=std::move(operation);
            }
            bool awaitingLetter=false;
            for(const auto& key:pendingKeys){
                if(key&&key->printable&&!key->ambiguous&&key->owner==context&&key->edit==previousEdit){
                    awaitingLetter=true;
                    break;
                }
            }
            if(!awaitingLetter&&!closingBatch&&!watchingSpeech&&!learningConfirmations)return S_OK;
        }
        bool known=classified&&record->GetSelectionStatus(&selectionChanged)==S_OK;
        const bool selection=known&&selectionChanged;
        const auto* speechRange=own&&closingSpeech?&*closingSpeech:nullptr;
        const bool text=classified&&editHasUpdates(record,TF_GTP_INCL_TEXT,nullptr,0,known,
            (closingBatch||speechRange)?context:nullptr,cookie,speechRange);
        const GUID* scopeProperties[]={&GUID_PROP_INPUTSCOPE};
        bool scopeKnown=classified;
        const bool scope=classified&&editHasUpdates(record,0,scopeProperties,1,scopeKnown);
        known=known&&scopeKnown;
        // Scope changes during the host's closing notification invalidate
        // learning even when our own write has already been acknowledged.
        if (learningConfirmations && (!known || scope || !stillBound() || editNotificationDepth != 1 ||
                (!own && (selection || text)))) ++learningScopeEpoch;
        if(own){
            // The client id alone cannot identify a later same-text rewrite.
            // Keep a genuinely empty record, or the one matching end above.
            std::unique_ptr<VoiceUndo> retired;
            if(watchingSpeech&&voiceUndoGeneration==undo&&voiceUndo&&
               (!known||scope||!stillBound()||editNotificationDepth!=1||
                backspaceEditRevision!=speechEdit+1||closingBatch||
                ((selection || text) && (!closingSpeech || notificationTransaction != transactionRevision)))) {
                retired=std::move(voiceUndo);
                clearVoiceUndo();
                if(popup)PostMessageW(popup,HostEditMessage,0,0);
            }
            // Our deletion may move the selection and change text, but it
            // does not set an input scope. Never carry undo across a scope
            // change, an unreadable record or a nested edit notification.
            if(closingBatch&&known&&!scope&&notificationTransaction==transactionRevision&&
               backspaceEditRevision==previousEdit+1&&
               editNotificationDepth==1&&stillBound()&&writingBatch.lock()==closingBatch)
                closingBatch->notifications=backspaceEditRevision;
            // A known empty notification in our own session cannot retarget
            // text. Keep confirmation, undo and deletion guards independent.
            if(known&&!selection&&!text&&!scope&&backspaceEditRevision==previousEdit+1&&
               textEditBinding==binding&&textEditContext==context&&editNotificationDepth==1){
                for(auto& key:pendingKeys){
                    if(key&&key->printable&&!key->ambiguous&&key->owner==context&&key->edit==previousEdit)
                        key->edit=backspaceEditRevision;
                }
            }
            return S_OK;
        }
        if(!known||selection||text||scope)++backspaceEditRevision;
        if(!known||selection||text)retireSelectedPreedit(context,priorSelection);
        // Losing the old caret is not enough when a field may have become
        // private. Check only its current scope, never the surrounding text.
        const bool speech=voiceGeneration==voice&&
            (voiceTarget==context||(!voiceTarget&&!voiceRecovery.empty()));
        const bool verifyScope=scope||(!scopeKnown&&(speech||suggestionOwnedBy(context,generation)));
        if(!selection&&!text&&!verifyScope){
            if(!known){
                invalidateVoicePosition();
                retireSuggestion();
            }
            return S_OK;
        }
        // Do not recurse into a second host query during classification.
        auto* foreground=verifyScope&&!scopeKnown&&editNotificationDepth>1?nullptr:focused();
        const bool focusedHere=foreground==context;
        drop(foreground);
        auto interrupted=[&]{
            const bool ordinary=verifyScope&&interruptedScope(context,cookie,voice,undo,generation);
            if(!ordinary||!known||selection||text)retireSuggestion();
            return S_OK;
        };
        if(!stillBound())return interrupted();
        bool ordinary=focusedHere;
        if(verifyScope){
            try{ordinary=observeScopeEdit(context,cookie,binding,focusedHere,voice,undo);}
            catch(...){
                if(!stillBound())return interrupted();
                retireSelectedPreedit(context,priorSelection);
                invalidateVoicePosition();
                retireSuggestion();
                return S_OK;
            }
            if(!stillBound())return interrupted();
        }
        if(ordinary&&known&&!selection&&!text){
            // Only the input scope changed. A confirmed ordinary scope
            // preserves queued typing for the very same local selection.
            if(scope&&priorSelection&&priorSelection==selectedPreedit&&composingContext==context&&
               editNotificationDepth==1&&backspaceEditRevision==previousEdit+1){
                for(unsigned key=0;key<256;++key){
                    auto& press=pendingKeys[key];
                    if(!press||!press->claimed||press->ambiguous||press->reviewing||!press->preedit||
                       press->owner!=context||press->edit!=previousEdit||press->stamp!=revision)continue;
                    if(press->printable||key==VK_SPACE||key==VK_RETURN||(key>='1'&&key<='9'))
                        press->edit=backspaceEditRevision;
                }
            }
            return S_OK;
        }
        if(!ordinary)retireSelectedPreedit(context,priorSelection);

        invalidateVoicePosition();
        if(!focusedHere||(!selection&&!text)||!stillBound()){
            retireSuggestion();
            return S_OK;
        }
        if(priorSelection||!canRefreshHostEdit())return S_OK;
        if(generation!=calculationGeneration&&suggestionOwnedBy(context,calculationGeneration))return S_OK;
        // Invalidate the current candidate proof immediately. The existing
        // read path runs after TSF releases the edit notification lock.
        const auto previousGeneration=calculationGeneration;
        ++calculationGeneration;
        calculationPosition.reset();
        const bool priorText=pendingHostEdit&&pendingHostEdit->generation==previousGeneration&&
            pendingHostEdit->revision==revision&&!pendingHostEdit->cursorMovement;
        queueHostRefresh(!text&&!priorText);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie,ITfComposition* c) override{if(c==composition){clearUppercase();invalidatePending();drop(composition);drop(composingContext);compositionText.clear();buffer.clear();page=0;update();}return S_OK;}
};
#include "clipboard_panel.inc"

HRESULT CandidateElement::Show(BOOL value){
    auto service=retain(owner);
    if(!service)return E_UNEXPECTED;
    const BOOL visible=service->showCandidateUI(value);
    if(!owner)return E_ABORT;
    shown=visible;
    return S_OK;
}
HRESULT CandidateElement::SetSelection(UINT index){if(!owner)return E_UNEXPECTED;if(index>=values.size())return E_INVALIDARG;selected=index;changed|=0x24;if(owner->popup)InvalidateRect(owner->popup,nullptr,TRUE);return S_OK;}
HRESULT CandidateElement::Finalize(){
    auto service=retain(owner);
    auto element=retain(this);
    if(!service)return E_UNEXPECTED;
    try{return service->hostCandidateAction(this,false);}catch(const std::bad_alloc&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
}
HRESULT CandidateElement::Abort(){
    auto service=retain(owner);
    auto element=retain(this);
    if(!service)return E_UNEXPECTED;
    try{return service->hostCandidateAction(this,true);}catch(const std::bad_alloc&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
}

EditSession::EditSession(TextService* s,ITfContext* c,std::wstring t,bool f,bool n,unsigned long long revision,const CandidateProof* candidate):service(s),context(c),text(std::move(t)),finish(f),notify(n),guarded(candidate!=nullptr),expectedRevision(revision),proof(candidate?*candidate:CandidateProof{}){speech=!s->voiceReview.empty()||(guarded&&!proof.voice.empty());voiceGeneration=s->voiceGeneration;voiceEdits=s->backspaceEditRevision;statusRevision=s->batchStatusRevision;learningEpoch=s->learningScopeEpoch;s->AddRef();c->AddRef();}
EditSession::~EditSession(){
    // The host can also release a legitimately queued click without calling
    // it. Drop only our waiting marker; never dispatch a write on release.
    if (notify && !requestOpen && !executed && service->pendingRevision == expectedRevision) {
        service->pendingRevision = 0;
        if ((!speech || service->voiceGeneration == voiceGeneration) &&
            service->status == L"正在等待编辑器插入，候选和拼音仍保留") {
            service->status.clear();
            if (service->popup) InvalidateRect(service->popup, nullptr, FALSE);
        }
    }
    // Deferred dispatch can finish after RequestEditSession returned.
    // Never keep its closing allowance once the callback is released.
    closeNotificationWindow();
    context->Release();
    service->Release();
}
void EditSession::closeNotificationWindow(){
    if(closingUndo&&service->voiceUndoGeneration==closingUndo&&service->voiceUndo)
        service->voiceUndo->awaitingOwnEnd=false;
}
HRESULT EditSession::resolveRequest(HRESULT outer, HRESULT reported, bool asynchronous) {
    requestOpen = false;
    // Only an explicitly deferred click may outlive this call. The caller
    // still owns one reference. Without another, no callback is possible.
    if (asynchronous && notify && !executed && outer == S_OK && reported == TF_S_ASYNC &&
        InterlockedCompareExchange(&refs, 0, 0) > 1)
        return TF_S_ASYNC;

    const bool accepted = executed && bodyResult == S_OK && outer == S_OK && reported == S_OK;
    executed = true; // Disarm retained callbacks even for an apparent success.
    const HRESULT result = accepted ? S_OK : FAILED(bodyResult) ? bodyResult : E_FAIL;
    return speech ? finishSpeech(result) : finishText(result);
}

HRESULT EditSession::finishText(HRESULT result) {
    // Wait for both host replies before publishing a local-only change.
    // A failed first key leaves no owner. A failed extension leaves the old
    // proof intact so the caller can restore the matching input bytes.
    if (result == S_OK && (key.staged || key.endSelection)) {
        const bool acquire = key.staged && !service->selectedPreedit;
        if (acquire) context->AddRef();
        if (expectedRevision != service->revision || statusRevision != service->batchStatusRevision ||
                voiceEdits != service->backspaceEditRevision || service->editNotificationDepth ||
                service->composition || (acquire ? service->composingContext != nullptr :
                (service->composingContext != context || !service->selectedPreedit ||
                 (key.staged && service->selectedPreedit != key.staged)))) {
            if (acquire) context->Release();
            result = E_ABORT;
        } else if (key.endSelection) {
            service->clearSelectedPreedit();
        } else {
            service->selectedPreedit = std::move(key.staged);
            if (acquire) service->composingContext = context;
            service->compositionText.swap(text);
        }
    }
    // Never forward a claimed key to the host after a possible write.
    // An explicit refusal preserves a still-owned composition. An ambiguous
    // outcome must not leave an automatically selectable retry or train it.
    if (result != S_OK) {
        ++service->rejectedKeyEdits;
        const bool denied = bodyResult == E_ACCESSDENIED &&
                voiceEdits == service->backspaceEditRevision &&
                statusRevision == service->batchStatusRevision;
        if (denied && expectedRevision == service->revision && !key.consumed.empty() &&
                service->buffer.empty()) service->buffer.swap(key.consumed);
        if (key.dispatched && !denied && expectedRevision == service->revision) {
            const auto retired = ++service->revision;
            service->pendingRevision = 0;
            service->buffer.clear();
            service->page = 0;
            service->caretValid = false;
            service->releaseCompositionOnFocusLoss();
            if (retired == service->revision) {
                try {
                    service->status = L"编辑器未确认写入，请核对正文";
                    service->update();
                } catch (...) { /* The old action is already retired. */ }
            }
        }
    } else if (learnSelection && service->revision == expectedRevision &&
               service->batchStatusRevision == statusRevision) {
        service->recordConfirmedSelection(context, proof, expectedRevision, learningEpoch, key.consumed);
    }
    deliver(result);
    return result;
}

HRESULT EditSession::finishSpeech(HRESULT result) {
    const bool current = service->voiceGeneration == voiceGeneration &&
                         service->revision == expectedRevision;
    if (SUCCEEDED(result) && (result != S_OK || !current || !service->voiceWriteStarted))
        result = E_ABORT;
    if (closingUndo && service->voiceUndoGeneration == closingUndo && service->voiceUndo) {
        if (result == S_OK) service->voiceUndo->requestConfirmed = true;
        else service->clearVoiceUndo();
    }
    deliver(result);
    return result;
}

void EditSession::deliver(HRESULT result) {
    if (!notify) return;
    // A stale click cannot consume a later preview, even when re-staging
    // the new voice did not advance the text composition revision.
    if (speech && service->voiceGeneration != voiceGeneration) {
        if (service->pendingRevision == expectedRevision) service->pendingRevision = 0;
        return;
    }
    if(notify&&result==E_ABORT&&service->acceptsAsync(expectedRevision)&&
       !service->currentGesture(proof.popupGesture)&&!service->voiceWriteStarted){
        // A cancelled click did not change the list. Keep it usable immediately.
        service->pendingRevision=0;
        if(service->status==L"正在等待编辑器插入，候选和拼音仍保留"){
            service->status.clear();
            if(service->popup)InvalidateRect(service->popup,nullptr,FALSE);
        }
    }else if(notify)try{service->completeAsync(expectedRevision,result);}catch(...){/* Do not propagate exceptions across COM. */}
}
HRESULT EditSession::DoEditSession(TfEditCookie cookie){
    if(executed)return E_ABORT;executed=true;
    if(expectedRevision!=service->revision||(notify&&!service->acceptsAsync(expectedRevision)))return E_ABORT;
    TextService::LearningWindow watch(service->learningConfirmations, !speech && guarded && proof.autoLearn);
    const auto transaction = service->transactionRevision;
    auto currentVoice=[&]{
        return transaction == service->transactionRevision &&
            !service->editNotificationDepth&&voiceEdits==service->backspaceEditRevision&&
            voiceGeneration==service->voiceGeneration&&context==service->voiceTarget&&
            service->voicePosition&&expectedRevision==service->revision;
    };
    HRESULT result=E_FAIL;bool confirmed=false;
    try{
        // Use the epoch captured before RequestEditSession. A callback
        // may run after the application went read-only and back.
        const bool staleStatus = statusRevision != service->batchStatusRevision ||
            service->disabled(context, speech ? TextService::StatusCheck::RequireSuccess :
                                               TextService::StatusCheck::Usual);
        HRESULT voiceAllowed=S_OK;
        if(!staleStatus&&speech&&currentVoice()&&!service->voiceWriteStarted){
            VoiceGuard guard(context);
            voiceAllowed=guard.DoEditSession(cookie);
        }
        // Do not let a queued choice run before the source notification
        // has established whether its local selection is still current.
        const bool personalScope=!staleStatus&&!(service->editNotificationDepth&&service->selectedPreedit)&&
            (speech||!guarded||!proof.ranking||service->personalizationAllowed(context,cookie));
        if(staleStatus||statusRevision!=service->batchStatusRevision)result=E_ABORT;
        else if(speech&&(!currentVoice()||service->voiceWriteStarted))result=E_ABORT;
        else if(speech&&FAILED(voiceAllowed)){
            if(voiceAllowed==E_ACCESSDENIED)service->updateInputPrivacy(true);
            else service->retainVoice();
            result=voiceAllowed;
        }
        else if(!personalScope)result=E_ABORT;
        else if (!speech && (service->editNotificationDepth ||
                 voiceEdits != service->backspaceEditRevision)) result = E_ABORT;
        else if(guarded&&(!service->validCandidate(context,proof)||
                !service->sameCandidateComposition(context,cookie,proof)))result=E_ABORT;
        else if(statusRevision!=service->batchStatusRevision||
                (!speech && (service->editNotificationDepth || voiceEdits != service->backspaceEditRevision)) ||
                expectedRevision!=service->revision||!service->currentGesture(proof.popupGesture)||
                (speech && !currentVoice()))result=E_ABORT;
        else result=service->edit(context,cookie,text,finish,guarded&&proof.autoLearn?&confirmed:nullptr,
                                  speech?&voiceGeneration:nullptr,nullptr,nullptr,guarded?&proof:nullptr,
                                  speech ? nullptr : &key);
        if(speech&&result==E_ACCESSDENIED&&service->privateInput&&currentVoice()){
            service->voiceRecovery.clear();
            service->stopVoice();
        }
        if (speech) {
            if (service->voiceWriteStarted && currentVoice()) {
                const bool verified = service->confirmVoiceWrite(
                    context, cookie, text, voiceGeneration, expectedRevision, result == S_OK);
                if (SUCCEEDED(result) && !verified) result = E_FAIL;
                if (verified && service->voiceUndo && currentVoice())
                    closingUndo = service->voiceUndoGeneration;
            } else if (SUCCEEDED(result)) {
                result = E_ABORT;
            }
        }
        learnSelection = !speech && result == S_OK && confirmed;
    }catch(const std::bad_alloc&){result=E_OUTOFMEMORY;}catch(...){result=E_FAIL;}
    bodyResult = result;
    if (!requestOpen) result = speech ? finishSpeech(result) : finishText(result);
    // Immediate completion is bounded by RequestEditSession. For a queued
    // callback the owner must still hold the edit and no key can intervene.
    if (closingUndo && service->voiceUndoGeneration == closingUndo && service->voiceUndo) {
        if (transaction == service->transactionRevision) service->voiceUndo->awaitingOwnEnd = true;
        else service->clearVoiceUndo();
    }
    return result;
}
CalculationSession::CalculationSession(TextService* owner,ITfContext* target,CandidateProof captured,std::string selected,unsigned long long token):service(owner),context(target),proof(std::move(captured)),value(std::move(selected)),revision(token){service->AddRef();context->AddRef();}
CalculationSession::~CalculationSession(){context->Release();service->Release();}
HRESULT CalculationSession::DoEditSession(TfEditCookie cookie){if(executed)return E_ABORT;executed=true;try{HRESULT result=service->applyCalculation(context,cookie,proof,value,revision);if(FAILED(result)&&revision==service->revision&&proof.calculationGeneration==service->calculationGeneration){service->clearCalculation();service->status=L"候选已失效或编辑器未确认写入；未自动重试";service->update();}return result;}catch(...){return E_FAIL;}}


class Factory final:public IClassFactory {
    LONG refs=1;
public:
    Factory(){InterlockedIncrement(&objectCount);}~Factory(){InterlockedDecrement(&objectCount);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override{if(!p)return E_POINTER;*p=nullptr;if(id!=IID_IUnknown&&id!=IID_IClassFactory)return E_NOINTERFACE;*p=static_cast<IClassFactory*>(this);AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** p) override{if(outer)return CLASS_E_NOAGGREGATION;auto s=new(std::nothrow)TextService;if(!s)return E_OUTOFMEMORY;HRESULT h=s->QueryInterface(id,p);s->Release();return h;}
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override{if(lock)InterlockedIncrement(&serverLocks);else InterlockedDecrement(&serverLocks);return S_OK;}
};
extern "C" BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID){if(reason==DLL_PROCESS_ATTACH){moduleHandle=instance;DisableThreadLibraryCalls(instance);}return TRUE;}
#ifdef _MSC_VER
// Match the Windows SDK declarations. MSVC exports these names via the linker.
#define WANGSHU_COM_ENTRY STDAPI
#else
#define WANGSHU_COM_ENTRY extern "C" __declspec(dllexport) HRESULT __stdcall
#endif
WANGSHU_COM_ENTRY DllCanUnloadNow(){return objectCount==0&&serverLocks==0?S_OK:S_FALSE;}
WANGSHU_COM_ENTRY DllGetClassObject(REFCLSID id,REFIID iid,void** p){if(id!=CLSID_Wangshu)return CLASS_E_CLASSNOTAVAILABLE;auto f=new(std::nothrow)Factory;if(!f)return E_OUTOFMEMORY;HRESULT h=f->QueryInterface(iid,p);f->Release();return h;}
#undef WANGSHU_COM_ENTRY
static HRESULT registryValue(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY handle = nullptr;
    LSTATUS result = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                                    nullptr, &handle, nullptr);
    if (result != ERROR_SUCCESS) return HRESULT_FROM_WIN32(result);
    result = RegSetValueExW(handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(handle);
    return HRESULT_FROM_WIN32(result);
}

static HRESULT verifyRegisteredServer(const std::wstring& inproc, const std::wstring& module) {
    std::vector<wchar_t> registered(module.size() + 1);
    const auto expectedBytes = static_cast<DWORD>(registered.size() * sizeof(wchar_t));
    DWORD bytes = expectedBytes;
    const LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, inproc.c_str(), nullptr,
        RRF_RT_REG_SZ | RRF_NOEXPAND, nullptr, registered.data(), &bytes);
    if (result == ERROR_MORE_DATA) return HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH);
    if (result != ERROR_SUCCESS) return HRESULT_FROM_WIN32(result);
    if (bytes != expectedBytes || registered.back() != L'\0' ||
        !std::equal(module.begin(), module.end(), registered.begin())) {
        return HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH);
    }
    return S_OK;
}

class RegistrationManagers {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
public:
    ITfInputProcessorProfiles* profiles = nullptr;
    ITfCategoryMgr* categories = nullptr;

    RegistrationManagers() = default;
    RegistrationManagers(const RegistrationManagers&) = delete;
    RegistrationManagers& operator=(const RegistrationManagers&) = delete;

    HRESULT open() {
        // COM is already usable on an existing apartment of a different kind.
        if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return apartment;
        const HRESULT result = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfInputProcessorProfiles, reinterpret_cast<void**>(&profiles));
        if (FAILED(result)) return result;
        return CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITfCategoryMgr, reinterpret_cast<void**>(&categories));
    }

    ~RegistrationManagers() {
        drop(categories);
        drop(profiles);
        if (SUCCEEDED(apartment)) CoUninitialize();
    }
};

extern "C" __declspec(dllexport) HRESULT __stdcall DllRegisterServer() {
    try {
        const auto path = modulePath();
        if (path.empty()) return E_FAIL;
        const auto key = L"Software\\Classes\\CLSID\\" + guidString(CLSID_Wangshu);
        const auto inproc = key + L"\\InprocServer32";
        RegistrationManagers managers;
        HRESULT result = managers.open();
        if (FAILED(result)) return result;

        result = registryValue(key, nullptr, L"望舒中文与数学输入法");
        if (SUCCEEDED(result)) result = registryValue(inproc, nullptr, path);
        if (SUCCEEDED(result)) result = registryValue(inproc, L"ThreadingModel", L"Apartment");
        if (SUCCEEDED(result)) result = managers.profiles->Register(CLSID_Wangshu);
        constexpr wchar_t name[] = L"望舒拼音 · 数学与本地语音";
        if (SUCCEEDED(result)) {
            result = managers.profiles->AddLanguageProfile(CLSID_Wangshu, Chinese, PROFILE_Wangshu, name,
                static_cast<ULONG>(std::size(name) - 1), path.c_str(), static_cast<ULONG>(path.size()), 0);
        }
        if (SUCCEEDED(result))
            result = managers.categories->RegisterCategory(CLSID_Wangshu, GUID_TFCAT_TIP_KEYBOARD, CLSID_Wangshu);
        if (SUCCEEDED(result))
            result = managers.profiles->EnableLanguageProfile(CLSID_Wangshu, Chinese, PROFILE_Wangshu, TRUE);
        return result;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}

extern "C" __declspec(dllexport) HRESULT __stdcall DllUnregisterServer() {
    try {
        const auto module = modulePath();
        if (module.empty()) return E_FAIL;
        const auto key = L"Software\\Classes\\CLSID\\" + guidString(CLSID_Wangshu);
        const auto inproc = key + L"\\InprocServer32";
        // Check the same HKCU registry view that registration wrote. A retained
        // package with the same CLSID must not tear down a different server.
        HRESULT result = verifyRegisteredServer(inproc, module);
        if (FAILED(result)) return result;

        RegistrationManagers managers;
        result = managers.open();
        if (FAILED(result)) return result;

        result = verifyRegisteredServer(inproc, module);
        if (FAILED(result)) return result;
        result = managers.categories->UnregisterCategory(CLSID_Wangshu, GUID_TFCAT_TIP_KEYBOARD, CLSID_Wangshu);
        if (FAILED(result)) return result;

        result = verifyRegisteredServer(inproc, module);
        if (FAILED(result)) return result;
        result = managers.profiles->Unregister(CLSID_Wangshu);
        if (FAILED(result)) return result;

        result = verifyRegisteredServer(inproc, module);
        if (FAILED(result)) return result;

        // Preserve the DLL registration as long as TSF may still reference it.
        const LSTATUS removed = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
        return removed == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(removed);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}
