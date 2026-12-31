// Executes production TSF editing code against a text-store fixture, not a replacement IME.
// A synthetic key must see its scripted modifiers throughout dispatch.
// Isolated checks use neutral modifier keys outside the scripted scope.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>
#ifdef WANGSHU_ISOLATED_TSF_HOST
#include "tsf_synthetic_host.h"
#endif
namespace tsf_fixture {
static thread_local const BYTE* scriptedKeys=nullptr;
static SHORT keyState(int key) {
#ifdef WANGSHU_ISOLATED_TSF_HOST
    if (!scriptedKeys) return 0;
#else
    if (!scriptedKeys) return ::GetKeyState(key);
#endif
    if (key<0 || key>255) return 0;
    const BYTE value=scriptedKeys[key];
    return static_cast<SHORT>(((value & 0x80u)<<8) | (value & 1u));
}
static BOOL keyboardState(BYTE* values) {
#ifdef WANGSHU_ISOLATED_TSF_HOST
    if (!scriptedKeys) {
        std::memset(values, 0, 256);
        return TRUE;
    }
#else
    if (!scriptedKeys) return ::GetKeyboardState(values);
#endif
    std::memcpy(values,scriptedKeys,256);
    return TRUE;
}
}
#define GetKeyState tsf_fixture::keyState
#define GetKeyboardState tsf_fixture::keyboardState
#include "../windows/text_service.cpp"
#undef GetKeyboardState
#undef GetKeyState
#include "tsf_stubs.h"
#include <iostream>
#include <stdexcept>
#include <functional>
class Range;
struct Document{
    // Optional live-anchor tracking for synthetic host edits.
    std::shared_ptr<std::vector<Range*>> tracked;
    std::function<void(LONG&,LONG&)> afterClone,afterCollapse;
    std::function<void(LONG,LONG,LONG,LONG)> onEndpoint;
    // The answer is already populated when each synthetic callback runs.
    std::function<HRESULT(DWORD, WCHAR*, ULONG, ULONG*)> afterTransfer;
    // An editor can supply plausible outputs with an unconfirmed result.
    // Intercept the reply after filling the out parameter, including clones.
    std::function<HRESULT(const char*)> rangeReply;
    HRESULT acknowledge(const char* operation) const {
        return rangeReply ? rangeReply(operation) : S_OK;
    }
    std::function<void()> afterRangeStart, afterSelectionQuery, afterDocumentEnd;
    std::function<void()> afterHeadMove, afterTailMove, afterDocumentStart, afterCopy;
    int textAttempts=0,selectionAttempts=0;
    std::wstring value=L"beforeafter";LONG cursor=6,selectionEnd=-1;bool noFull=false,noRead=false,noSelection=false,ignoreMove=false,writeThenFail=false;std::function<void()> onRead,afterWrite,afterShiftEnd;std::function<void(LONG,LONG)> onRangeRead;bool denyText=false,denyComposition=false,denySelection=false,nullComposition=false;int textWrites=0;};
class Range final:public RangeStub {
public:
    Document& doc;LONG start,end;
    const std::shared_ptr<std::vector<Range*>> tracked;
    Range(Document& d,LONG a,LONG b):doc(d),start(a),end(b),tracked(d.tracked){
        if (tracked) tracked->push_back(this);
    }
    ~Range() override {
        if (tracked) tracked->erase(std::remove(tracked->begin(), tracked->end(), this), tracked->end());
    }
    HRESULT STDMETHODCALLTYPE SetText(TfEditCookie,DWORD,const WCHAR* text,LONG n) override{
        ++doc.textAttempts;
        if(doc.denyText)return E_ACCESSDENIED;if(n<0)return E_INVALIDARG;doc.value.replace(start,end-start,text,n);doc.textWrites++;end=start+n;if(doc.afterWrite){auto fn=std::move(doc.afterWrite);doc.afterWrite={};fn();}return doc.writeThenFail?E_FAIL:S_OK;}
    // Bounded plain-text fixture movement used by exact snapshot verification.
    HRESULT STDMETHODCALLTYPE ShiftStart(TfEditCookie,LONG requested,LONG* actual,const TF_HALTCOND* halt)override{
        if(!actual)return E_POINTER;
        if(halt)return E_NOTIMPL;
        LONG next=static_cast<LONG>(std::max<long long>(0,std::min<long long>(end,static_cast<long long>(start)+requested)));
        *actual=next-start;
        start=next;
        if (doc.afterHeadMove) doc.afterHeadMove();
        return doc.acknowledge("ShiftStart");
    }
    HRESULT STDMETHODCALLTYPE ShiftEnd(TfEditCookie,LONG requested,LONG* actual,const TF_HALTCOND* halt)override{
        if(!actual)return E_POINTER;
        if(halt)return E_NOTIMPL;
        LONG next=static_cast<LONG>(std::max<long long>(start,std::min<long long>(doc.value.size(),static_cast<long long>(end)+requested)));
        *actual=next-end;
        end=next;
        if (doc.afterTailMove) doc.afterTailMove();
        if(doc.afterShiftEnd){
            auto callback=std::exchange(doc.afterShiftEnd,{});
            callback();
        }
        return doc.acknowledge("ShiftEnd");
    }
    HRESULT STDMETHODCALLTYPE GetText(TfEditCookie, DWORD flags, WCHAR* out, ULONG max, ULONG* count) override {
        if (doc.onRead) std::exchange(doc.onRead, {})();
        if (doc.onRangeRead) doc.onRangeRead(start, end);
        if (doc.noRead) return E_ACCESSDENIED;
        const auto s = doc.value.substr(start, end - start);
        *count = std::min<ULONG>(max, s.size());
        std::copy_n(s.data(), *count, out);
        if (doc.afterTransfer) {
            const HRESULT result = doc.afterTransfer(flags, out, max, count);
            if (result != S_OK) {
                if (result == S_FALSE && (flags & TF_TF_MOVESTART) && !doc.ignoreMove)
                    start += *count;
                return result;
            }
        }
        if ((flags & TF_TF_MOVESTART) && !doc.ignoreMove) start += *count;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ShiftEndToRange(TfEditCookie, ITfRange* value, TfAnchor anchor) override {
        auto* other = dynamic_cast<Range*>(value);
        if (!other || &other->doc != &doc) return E_INVALIDARG;
        end = anchor == TF_ANCHOR_END ? other->end : other->start;
        if (start > end) start = end;
        return doc.acknowledge("ShiftEndToRange");
    }
    HRESULT STDMETHODCALLTYPE Clone(ITfRange** out) override{
        *out=new Range(doc,start,end);
        if(doc.afterClone)doc.afterClone(start,end);
        if (doc.afterCopy) doc.afterCopy();
        return doc.acknowledge("Clone");
    }
    HRESULT STDMETHODCALLTYPE Collapse(TfEditCookie,TfAnchor anchor) override{
        if(anchor==TF_ANCHOR_END)start=end;else end=start;
        if(doc.afterCollapse)doc.afterCollapse(start,end);
        return doc.acknowledge("Collapse");
    }
    HRESULT STDMETHODCALLTYPE CompareStart(TfEditCookie,ITfRange* value,TfAnchor anchor,LONG* result) override{
        if(!result)return E_POINTER;auto other=dynamic_cast<Range*>(value);if(!other||&other->doc!=&doc||(anchor!=TF_ANCHOR_START&&anchor!=TF_ANCHOR_END))return E_INVALIDARG;
        LONG point=anchor==TF_ANCHOR_END?other->end:other->start;*result=start<point?-1:start>point?1:0;
        if (doc.afterRangeStart) doc.afterRangeStart();
        return doc.acknowledge("CompareStart");
    }
    HRESULT STDMETHODCALLTYPE CompareEnd(TfEditCookie,ITfRange* value,TfAnchor anchor,LONG* result) override{
        if(!result)return E_POINTER;auto other=dynamic_cast<Range*>(value);if(!other||&other->doc!=&doc||(anchor!=TF_ANCHOR_START&&anchor!=TF_ANCHOR_END))return E_INVALIDARG;
        LONG point=anchor==TF_ANCHOR_END?other->end:other->start;*result=end<point?-1:end>point?1:0;
        if(doc.onEndpoint)doc.onEndpoint(start,end,other->start,other->end);
        return doc.acknowledge("CompareEnd");
    }
};
class Composition final:public CompositionStub {
    ITfRange* range;ITfCompositionSink* sink;
public:
    Composition(ITfRange* r,ITfCompositionSink* s):range(r),sink(s){r->AddRef();s->AddRef();}
    ~Composition(){range->Release();sink->Release();}
    HRESULT STDMETHODCALLTYPE GetRange(ITfRange** out) override{*out=range;range->AddRef();return S_OK;}
    HRESULT STDMETHODCALLTYPE EndComposition(TfEditCookie cookie) override{return sink->OnCompositionTerminated(cookie,this);}
};
class ScopeProperty final:public ITfReadOnlyProperty,public ITfInputScope {
    LONG refs=1;InputScope scope;
public:
    using RangeScope = std::function<HRESULT(LONG,LONG,InputScope&)>;
    explicit ScopeProperty(InputScope value, RangeScope rule = {}):scope(value), resolve(std::move(rule)){}
    RangeScope resolve;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_ITfReadOnlyProperty)*out=static_cast<ITfReadOnlyProperty*>(this);else if(id==IID_ITfInputScope)*out=static_cast<ITfInputScope*>(this);else return E_NOINTERFACE;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetType(GUID* out) override{*out=GUID_PROP_INPUTSCOPE;return S_OK;}
    HRESULT STDMETHODCALLTYPE EnumRanges(TfEditCookie,IEnumTfRanges**,ITfRange*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetValue(TfEditCookie,ITfRange* range,VARIANT* value) override{
        VariantInit(value);
        if (resolve) {
            auto part = dynamic_cast<Range*>(range);
            if (!part) return E_INVALIDARG;
            const auto result = resolve(part->start, part->end, scope);
            if (result != S_OK) return result;
        }
        value->vt=VT_UNKNOWN;value->punkVal=static_cast<ITfInputScope*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetContext(ITfContext**) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetInputScopes(InputScope** out,UINT* count) override{*out=static_cast<InputScope*>(CoTaskMemAlloc(sizeof(InputScope)));if(!*out)return E_OUTOFMEMORY;**out=scope;*count=1;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetPhrase(BSTR**,UINT*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetRegularExpression(BSTR*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetSRGS(BSTR*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetXML(BSTR*) override{return E_NOTIMPL;}
};
class ContextView final:public ITfContextView {
    LONG refs=1;RECT box;BOOL clipped;HRESULT outcome;
public:
    ContextView(RECT r,BOOL clip,HRESULT result):box(r),clipped(clip),outcome(result){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_ITfContextView)return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}ULONG STDMETHODCALLTYPE Release() override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetRangeFromPoint(TfEditCookie,const POINT*,DWORD,ITfRange**) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetTextExt(TfEditCookie,ITfRange*,RECT* out,BOOL* clip) override{*out=box;*clip=clipped;return outcome;}
    HRESULT STDMETHODCALLTYPE GetScreenExt(RECT*) override{return E_NOTIMPL;}HRESULT STDMETHODCALLTYPE GetWnd(HWND*) override{return E_NOTIMPL;}
};
class DocumentManager final:public ITfDocumentMgr {
    LONG refs=1;ITfContext* context;
public:
    explicit DocumentManager(ITfContext* c):context(c){c->AddRef();}
    ~DocumentManager(){context->Release();}
    void setTop(ITfContext* next){
        next->AddRef();
        context->Release();
        context=next;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_ITfDocumentMgr)return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}ULONG STDMETHODCALLTYPE Release()override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateContext(TfClientId,DWORD,IUnknown*,ITfContext**,TfEditCookie*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Push(ITfContext*)override{return E_NOTIMPL;}HRESULT STDMETHODCALLTYPE Pop(DWORD)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetTop(ITfContext** out)override{if(!out)return E_POINTER;*out=context;context->AddRef();return S_OK;}
    HRESULT STDMETHODCALLTYPE GetBase(ITfContext** out)override{return GetTop(out);}
    HRESULT STDMETHODCALLTYPE EnumContexts(IEnumTfContexts**)override{return E_NOTIMPL;}
};

class Context final:public ContextStub, public ITfSource {
public:
    std::function<HRESULT(DWORD, HRESULT*)> sessionReply;
    std::function<HRESULT(void**)> queryFlags;
    bool supportsEditSink=false, ownWriteSession=false;
    ITfTextEditSink* editSink=nullptr;
    bool supportsStatus = false, rejectStatus = false;
    ITfStatusSink* statusSink = nullptr;
    int statusDetached = 0, statusDeliveries = 0;
    std::function<void()> duringStatusAdvice;
    void signalStatus(ITfContext* other = nullptr) {
        auto* sink = statusSink;
        if (!sink) return;
        sink->AddRef();
        ++statusDeliveries;
        const auto hr = sink->OnStatusChange(other ? other : static_cast<ITfContext*>(this),
                                             documentStatus.dwDynamicFlags);
        sink->Release();
        if (hr != S_OK) throw std::runtime_error("status notification");
    }
    bool supportsTransactions = false;
    ITfEditTransactionSink* transactions = nullptr;
    int unadvised = 0;
    std::function<void()> duringTransactionAdvice;
    void boundary(bool start, ITfContext* other = nullptr) {
        auto* sink = transactions;
        if (!sink) return;
        sink->AddRef();
        auto* target = other ? other : static_cast<ITfContext*>(this);
        if (start) sink->OnStartEditTransaction(target);
        else sink->OnEndEditTransaction(target);
        sink->Release();
    }
    ~Context(){drop(statusSink);drop(transactions);drop(editSink);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        if(id==IID_ITfCompartmentMgr && queryFlags)return queryFlags(out);
        if(id!=IID_ITfSource||!supportsEditSink)return ContextStub::QueryInterface(id,out);
        if(!out)return E_POINTER;
        *out=static_cast<ITfSource*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ContextStub::AddRef();}
    ULONG STDMETHODCALLTYPE Release() override{return ContextStub::Release();}
    HRESULT STDMETHODCALLTYPE AdviseSink(REFIID id,IUnknown* sink,DWORD* cookie) override{
        if (id == IID_ITfStatusSink && supportsStatus && sink && cookie && !statusSink) {
            if (rejectStatus) return E_FAIL;
            const auto result = sink->QueryInterface(id, reinterpret_cast<void**>(&statusSink));
            if (result == S_OK) {
                *cookie = 73;
                if (duringStatusAdvice) std::exchange(duringStatusAdvice, {})();
            }
            return result;
        }
        if (id == IID_ITfEditTransactionSink && supportsTransactions && sink && cookie && !transactions) {
            const auto result = sink->QueryInterface(id, reinterpret_cast<void**>(&transactions));
            if (result == S_OK) {
                *cookie = 72;
                if (duringTransactionAdvice) std::exchange(duringTransactionAdvice, {})();
            }
            return result;
        }
        if(!cookie||!sink||editSink||id!=IID_ITfTextEditSink)return E_INVALIDARG;
        auto result=sink->QueryInterface(id,reinterpret_cast<void**>(&editSink));
        if(SUCCEEDED(result))*cookie=71;
        return result;
    }
    HRESULT STDMETHODCALLTYPE UnadviseSink(DWORD cookie) override{
        if (cookie == 73 && statusSink) {
            ++statusDetached;
            drop(statusSink);
            return S_OK;
        }
        if (cookie == 72 && transactions) {
            ++unadvised;
            drop(transactions);
            return S_OK;
        }
        if(cookie!=71||!editSink)return E_INVALIDARG;
        drop(editSink);
        return S_OK;
    }
    std::optional<TfClientId> writeClient;
    std::function<void()> beforeWriteSession, beforeWriteUnlock, afterWriteUnlock;
    HRESULT lockResult=S_OK;
    std::function<void()> onLockQuery;
    HRESULT STDMETHODCALLTYPE InWriteSession(TfClientId id, BOOL* own) override {
        if(!own)return E_POINTER;
        if(onLockQuery)onLockQuery();
        *own=ownWriteSession || (writeClient && *writeClient==id);
        return lockResult;
    }
    ITfDocumentMgr* documentManager=nullptr; // weak, owned by the manager fixture
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** out)override{if(!out)return E_POINTER;*out=documentManager;if(*out)(*out)->AddRef();return *out?S_OK:E_FAIL;}
    Document doc;int starts=0,selections=0,fullReads=0;InputScope scope=IS_DEFAULT;RECT layout{100,200,140,225};BOOL clipped=FALSE;HRESULT layoutResult=S_OK;bool layoutAvailable=false;bool deferred=false,deferSynchronous=false;std::function<void()> afterRead,beforeCompositionReturn,afterSelection;std::vector<ITfEditSession*> queued;
    std::vector<HRESULT> flush(){auto copy=queued;queued.clear();std::vector<HRESULT> results;for(auto* edit:copy){results.push_back(edit->DoEditSession(99));edit->Release();}return results;}
    HRESULT STDMETHODCALLTYPE GetStart(TfEditCookie,ITfRange** out) override{fullReads++;*out=nullptr;if(doc.noFull)return E_NOTIMPL;*out=new Range(doc,0,0);
        if (doc.afterDocumentStart) doc.afterDocumentStart();
        return doc.acknowledge("GetStart");
    }
    HRESULT STDMETHODCALLTYPE GetEnd(TfEditCookie,ITfRange** out) override{*out=nullptr;if(doc.noFull)return E_NOTIMPL;*out=new Range(doc,doc.value.size(),doc.value.size());
        if (doc.afterDocumentEnd) doc.afterDocumentEnd();
        return doc.acknowledge("GetEnd");
    }
    HRESULT STDMETHODCALLTYPE GetActiveView(ITfContextView** out) override{if(!layoutAvailable){*out=nullptr;return E_NOTIMPL;}*out=new ContextView(layout,clipped,layoutResult);return S_OK;}
    std::function<void()> onInputScope;
    ScopeProperty::RangeScope scopeForRange;
    HRESULT appPropertyResult = S_OK;
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID id,ITfReadOnlyProperty** out) override {
        if(id!=GUID_PROP_INPUTSCOPE)return E_NOTIMPL;
        if (appPropertyResult != S_OK) {
            *out = nullptr;
            return appPropertyResult;
        }
        if(onInputScope)onInputScope();
        *out=new ScopeProperty(scope,scopeForRange);
        return S_OK;
    }
    bool preserveSelectionRange=false, overrideSelectionStyle=false, queryCollapsed=false;
    std::optional<LONG> proposedInsertionCaret;
    std::function<void()> beforeInsertionQuery;
    TF_SELECTIONSTYLE selectionStyle{TF_AE_NONE,FALSE};
    // A default-selection query cannot reveal a second active range.
    bool extraRange=false, refuseEnumeration=false, partialEnumeration=false, emptyEnumeration=false;
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie,ULONG index,ULONG limit,
                                            TF_SELECTION* out,ULONG* count) override {
        const bool scan=index==0&&limit==2;
        *count=0;
        if(doc.noSelection)return E_FAIL;
        if(scan&&refuseEnumeration)return E_INVALIDARG;
        if(scan&&emptyEnumeration)return S_OK;
        const LONG end=doc.selectionEnd<0?doc.cursor:doc.selectionEnd;
        out[0].range=new Range(doc,std::min(doc.cursor,end),std::max(doc.cursor,end));
        out[0].style=selectionStyle;
        *count=1;
        if(scan&&extraRange){
            out[1].range=new Range(doc,0,1);
            out[1].style=selectionStyle;
            *count=2;
        }
        if (doc.afterSelectionQuery) doc.afterSelectionQuery();
        return scan && partialEnumeration ? S_FALSE : doc.acknowledge("GetSelection");
    }
    HRESULT STDMETHODCALLTYPE RequestEditSession(TfClientId id, ITfEditSession* edit,
                                                  DWORD flags, HRESULT* result) override {
        if(deferSynchronous || (deferred && !(flags&TF_ES_SYNC))){
            edit->AddRef();
            queued.push_back(edit);
            *result=TF_S_ASYNC;
        }else{
            const auto previous=writeClient;
            if((flags&TF_ES_READWRITE)==TF_ES_READWRITE)writeClient=id;
            const bool writing = (flags & TF_ES_READWRITE) == TF_ES_READWRITE;
            if (writing && supportsTransactions) boundary(true);
            if (writing && beforeWriteSession) std::exchange(beforeWriteSession, {})();
            *result=edit->DoEditSession(99);
            if (writing && beforeWriteUnlock) std::exchange(beforeWriteUnlock, {})();
            if (writing && supportsTransactions) boundary(false);
            writeClient=previous;
            if (writing && afterWriteUnlock) std::exchange(afterWriteUnlock, {})();
        }
        if((flags&TF_ES_READWRITE)==TF_ES_READ && afterRead){
            auto fn=std::move(afterRead);
            afterRead={};
            fn();
        }
        return sessionReply ? sessionReply(flags, result) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE InsertTextAtSelection(TfEditCookie,DWORD flags,const WCHAR*,LONG,ITfRange** out) override{
        if(!(flags&TF_IAS_QUERYONLY))return E_INVALIDARG;
        if(beforeInsertionQuery){auto callback=std::exchange(beforeInsertionQuery,{});callback();}
        if(proposedInsertionCaret){
            *out=new Range(doc,*proposedInsertionCaret,*proposedInsertionCaret);
            return S_OK;
        }
        const LONG endpoint=queryCollapsed||doc.selectionEnd<0?doc.cursor:doc.selectionEnd;
        *out=new Range(doc,std::min(doc.cursor,endpoint),std::max(doc.cursor,endpoint));
        return doc.acknowledge("QueryInsertion");
    }
    HRESULT STDMETHODCALLTYPE SetSelection(TfEditCookie,ULONG count,const TF_SELECTION* selected) override{
        ++doc.selectionAttempts;
        if(doc.denySelection)return E_ACCESSDENIED;
        if(count!=1)return E_INVALIDARG;
        auto r=static_cast<Range*>(selected->range);
        const bool range=preserveSelectionRange&&r->start!=r->end;
        doc.cursor=range?r->start:r->end;
        doc.selectionEnd=range?r->end:-1;
        if(preserveSelectionRange&&!overrideSelectionStyle)selectionStyle=selected->style;
        selections++;
        if(afterSelection){auto fn=std::exchange(afterSelection,{});fn();}
        return doc.acknowledge("SetSelection");
    }
    HRESULT STDMETHODCALLTYPE StartComposition(TfEditCookie,ITfRange* range,ITfCompositionSink* sink,ITfComposition** out) override{if(doc.denyComposition)return E_ACCESSDENIED;if(doc.nullComposition){*out=nullptr;return S_OK;}starts++;if(beforeCompositionReturn){auto fn=std::exchange(beforeCompositionReturn,{});fn();}*out=new Composition(range,sink);return S_OK;}
    HRESULT statusResult=S_OK;
    TF_STATUS documentStatus{};
    std::function<void()> onStatus;
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS* status) override{
        *status=documentStatus;
        if(onStatus){auto callback=std::exchange(onStatus,{});callback();}
        return statusResult;
    }
};
class Manager final:public ManagerStub,public ITfUIElementMgr {
    IUnknown* events=nullptr;ITfKeyEventSink* keys=nullptr;
public:
    bool supportsUI=false,allowOwnUI=false,failUIBegin=false;int begins=0,updates=0,ends=0;ITfUIElement* element=nullptr;ITfDocumentMgr* document=nullptr;
    std::function<void()> onBegin;
    ~Manager(){drop(element);drop(document);}
    // Positive edit fixtures model an actual front document. GetFocus
    // still fails until a field is explicitly attached.
    void attachField(Context* field) {
        if (document || field->documentManager) throw std::logic_error("field already attached");
        document = new DocumentManager(field);
        field->documentManager = document;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{if(id==IID_ITfUIElementMgr&&supportsUI){if(!out)return E_POINTER;*out=static_cast<ITfUIElementMgr*>(this);AddRef();return S_OK;}return ManagerStub::QueryInterface(id,out);}
    ULONG STDMETHODCALLTYPE AddRef()override{return ManagerStub::AddRef();}ULONG STDMETHODCALLTYPE Release()override{return ManagerStub::Release();}
    HRESULT STDMETHODCALLTYPE GetFocus(ITfDocumentMgr** out)override{if(!out)return E_POINTER;*out=document;if(document)document->AddRef();return document?S_OK:E_FAIL;}
    HRESULT STDMETHODCALLTYPE BeginUIElement(ITfUIElement* e,BOOL* show,DWORD* id)override{
        begins++;
        if(failUIBegin)return E_FAIL;
        element=e;element->AddRef();*show=allowOwnUI;*id=42;
        if(onBegin){auto callback=std::exchange(onBegin,{});callback();}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateUIElement(DWORD id)override{if(id!=42)return E_INVALIDARG;updates++;return S_OK;}
    HRESULT STDMETHODCALLTYPE EndUIElement(DWORD id)override{if(id!=42)return E_INVALIDARG;ends++;drop(element);return S_OK;}
    HRESULT STDMETHODCALLTYPE GetUIElement(DWORD id,ITfUIElement** out)override{if(!out)return E_POINTER;*out=nullptr;if(id!=42||!element)return E_INVALIDARG;*out=element;element->AddRef();return S_OK;}
    HRESULT STDMETHODCALLTYPE EnumUIElements(IEnumTfUIElements**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE AdviseSink(REFIID,IUnknown* sink,DWORD* cookie) override{events=sink;sink->AddRef();*cookie=1;return S_OK;}
    HRESULT STDMETHODCALLTYPE UnadviseSink(DWORD) override{drop(events);return S_OK;}
    HRESULT STDMETHODCALLTYPE AdviseKeyEventSink(TfClientId,ITfKeyEventSink* sink,BOOL) override{keys=sink;sink->AddRef();return S_OK;}
    HRESULT STDMETHODCALLTYPE UnadviseKeyEventSink(TfClientId) override{drop(keys);return S_OK;}
};
struct TextServiceTestAccess {
#ifdef WANGSHU_ISOLATED_TSF_HOST
    static bool capturePrediction(TextService* service, ITfContext* context) {
        return bool(service->candidatePosition(context, true));
    }
    static bool captureCapital(TextService* service, ITfContext* context) {
        return service->runSynchronousEdit(context, TF_ES_READ, [&](TfEditCookie cookie) -> HRESULT {
            wangshu::voice_position::Snapshot position;
            return service->uppercasePosition(context, cookie, position);
        }) == S_OK;
    }
    static bool editorOpen(TextService* service) { return bool(service->editorPanel); }
    static bool verifyClipboardPosition(TextService* service, Context* context) {
        // Verify only the editor binding. Never open the desktop clipboard.
        auto panel = std::make_shared<TextService::ClipboardPanel>();
        context->AddRef();
        panel->owner = std::shared_ptr<ITfContext>(context, [](ITfContext* c){ c->Release(); });
        panel->epoch = service->focusEpoch;
        panel->observedEdit = service->hostEditRevision;
        panel->expected = {context->doc.value, static_cast<size_t>(context->doc.cursor)};
        service->clipboardPanel = panel;
        const bool accepted = service->verifyClipboard(panel, panel->generation);
        service->clipboardPanel.reset();
        return accepted;
    }
#endif
    static void usePersonalStore(TextService* service,const std::wstring& path){
        service->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(path);
    }
    static bool stageVoice(TextService* service,ITfContext* c,const std::string& text){service->stopVoice();service->voiceRecovery.clear();auto manager=dynamic_cast<Manager*>(service->manager);if(manager&&!manager->document)manager->document=new DocumentManager(c);if(FAILED(service->bindVoice(c)))return false;service->reviewVoice(text);return !service->voiceReview.empty();}
    static bool beginVoice(TextService* service,ITfContext* c){service->stopVoice();service->voiceRecovery.clear();return SUCCEEDED(service->bindVoice(c));}
    static bool beginVoicePreviewFixture(TextService* service,ITfContext* c,const std::filesystem::path& folder,const wchar_t* mode=L"--preview"){
        if(!beginVoice(service,c)||!service->localVoice.start(folder,mode))return false;
        service->listening=true;
        return true;
    }
    static void voiceTick(TextService* service){service->pollVoice();}
    static std::wstring voicePreview(TextService* service){return service->localVoice.preview();}
    static VoiceProcess::State voiceProcessState(TextService* service){return service->localVoice.state;}
    static void loadSpeechFormat(TextService* service,const std::wstring& storePath){
        service->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(storePath);
        service->loadVoiceFormat();
    }
    static void mathPanel(TextService* service,bool math){service->math=math;}
    static void recognizeSpeech(TextService* service,std::string text){service->recognizeVoice(std::move(text));}
    static bool speechPending(TextService* s) { return s->pendingRevision != 0; }
    static bool speechUnconfirmed(TextService* s) {
        return s->voiceWriteStarted && s->status == VoiceWriteUnconfirmedHint;
    }
    static bool speechUndoConfirmed(TextService* s) { return s->status == L"已撤销本次语音"; }
    static bool canUndoSpeech(TextService* service){return static_cast<bool>(service->voiceUndo);}
    static void resultVoice(TextService* service,const std::string& text){service->reviewVoice(text);}
    static void resumeVoice(TextService* service,ITfContext* c){service->startVoice(c);}
    static bool recovery(TextService* service){return !service->voiceRecovery.empty();}
    static bool rebind(TextService* service,ITfContext* c){service->startVoice(c);return !service->voiceReview.empty();}
    static bool restrictedVoice(TextService* service,ITfContext* c){service->startVoice(c);return !service->localVoice.active()&&!service->recognizer&&!service->recoContext;}
    static bool commitNow(TextService* service, ITfContext* context, const std::string& text) {
        return service->commit(context, text);
    }
    static bool click(TextService* service,ITfContext* c,const std::string& value){return service->commit(c,value,true);}
    static std::string pendingText(TextService* service){return service->buffer;}
    static bool caret(TextService* service,RECT expected){return service->caretValid&&EqualRect(&service->caretBounds,&expected);}
    static bool noCaret(TextService* service){return !service->caretValid;}
    static bool sameBuiltInDictionary(TextService* a,TextService* b){return a->sharedEngine&&a->sharedEngine==b->sharedEngine;}
    static bool chineseMode(TextService* service){return service->chinese;}
    static void terminateComposition(TextService* service){if(service->composition)service->OnCompositionTerminated(99,service->composition);}
    static bool ownCandidateUI(TextService* service){return service->hostShowsOwnUI;}
    static void expireBatch(TextService* service){if(service->batchDelete)service->batchDelete->expires=0;}
    static bool batchUndoOffered(TextService* service) {
        return service->batchDelete && service->batchDelete->undo.has_value();
    }
    static bool batchUndoConfirmed(TextService* service) {
        return service->status == L"已撤销本次批量删除";
    }
    static bool batchPreview(TextService* service){return service->batchDelete&&service->batchDelete->prompt;}
    static bool hasVoice(TextService* service){return !service->voiceReview.empty();}
};
static int checks=0;
static void check(bool ok,const char* label){if(!ok)throw std::runtime_error(label);checks++;std::cout<<"PASS "<<label<<std::endl;}
class ScriptedKeyboardState {
#ifndef WANGSHU_ISOLATED_TSF_HOST
    BYTE previous[256]{};
#endif
    BYTE keys[256]{};
    const BYTE* outer=tsf_fixture::scriptedKeys;
public:
    explicit ScriptedKeyboardState(bool shift=false,bool ctrl=false,bool caps=false) {
        if (shift) keys[VK_SHIFT]=0x80;
        if (ctrl) keys[VK_CONTROL]=0x80;
        if (caps) keys[VK_CAPITAL]=1;
#ifndef WANGSHU_ISOLATED_TSF_HOST
        if (!GetKeyboardState(previous)||!SetKeyboardState(keys))
            throw std::runtime_error("fixture cannot initialize its thread key state");
#endif
        tsf_fixture::scriptedKeys=keys;
    }
    ~ScriptedKeyboardState(){
        tsf_fixture::scriptedKeys=outer;
#ifndef WANGSHU_ISOLATED_TSF_HOST
        SetKeyboardState(previous);
#endif
    }
    ScriptedKeyboardState(const ScriptedKeyboardState&)=delete;
    ScriptedKeyboardState& operator=(const ScriptedKeyboardState&)=delete;
};
static HRESULT scriptedKeyDown(TextService* service,ITfContext* context,WPARAM key,
                               BOOL* eaten,bool shift=false){
    ScriptedKeyboardState state(shift);
    return service->OnKeyDown(context,key,0,eaten);
}
static HRESULT scriptedTestKeyDown(TextService* service,ITfContext* context,WPARAM key,BOOL* eaten){
    ScriptedKeyboardState state;
    return service->OnTestKeyDown(context,key,0,eaten);
}
static void candidateUIReentry(const std::string& operation){
    auto service=new TextService;
    auto manager=new Manager;
    auto context=new Context;
    manager->supportsUI=true;
    manager->document=new DocumentManager(context);
    context->documentManager=manager->document;
    check(SUCCEEDED(service->ActivateEx(manager,22,TF_TMAE_UIELEMENTENABLEDONLY)),
          "reentrant UI fixture uses production host-owned candidates");
    BOOL eaten=FALSE;
    if(operation=="begin")manager->onBegin=[&]{service->OnSetFocus(FALSE);};
    scriptedKeyDown(service,context,'N',&eaten);
    if(operation=="begin"){
        check(manager->begins==1&&manager->ends==1&&!manager->element,
              "focus lost in BeginUIElement retires the returned registration exactly once");
        scriptedKeyDown(service,context,'N',&eaten);
        check(manager->begins==2&&manager->element,"next input can register a fresh UIElement");
    }else{
        ITfCandidateListUIElementBehavior* original=nullptr;
        check(manager->element&&SUCCEEDED(manager->element->QueryInterface(
                  IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&original))),
              "host retains a candidate action from the original batch");
        context->onStatus=[&]{scriptedKeyDown(service,context,'I',&eaten);};
        HRESULT result=operation=="abort"?original->Abort():original->Finalize();
        check(result==E_ABORT&&context->doc.value==L"beforeniafter"&&
                  TextServiceTestAccess::pendingText(service)=="ni",
              "stale host action cannot change newly typed preedit during a TSF callback");
        check(SUCCEEDED(original->Abort())&&context->doc.value==L"beforeafter",
              "fresh host cancellation still removes its own composition");
        original->Release();
    }
    service->Deactivate();
    service->Release();
    context->Release();
    manager->Release();
    check(objectCount==0,"reentrant UI fixture releases all COM objects");
}

int main(int argc,char** argv){try{
    if(argc==2){
        // Keep an isolated diagnostic for failures that crash the old binary.
        SetErrorMode(SEM_NOGPFAULTERRORBOX);
        candidateUIReentry(argv[1]);
        return 0;
    }
    auto service=new TextService;auto context=new Context;
    check(SUCCEEDED(service->edit(context,7,L"n",false))&&context->doc.value==L"beforenafter","start composition preserves surrounding text");
    check(SUCCEEDED(service->edit(context,7,L"nihao",false))&&context->doc.value==L"beforenihaoafter"&&context->starts==1,"updates replace only the owned composition");
    check(SUCCEEDED(service->edit(context,7,L"你好",true))&&context->doc.value==L"before你好after"&&context->doc.cursor==8,"Chinese candidate commit and cursor position");
    check(SUCCEEDED(service->edit(context,7,L"𝕏",true))&&context->doc.value==L"before你好𝕏after"&&context->doc.cursor==10,"UTF16 surrogate pair committed without disturbing suffix");
    check(SUCCEEDED(service->edit(context,7,L"alpha",false))&&SUCCEEDED(service->edit(context,7,L"",true))&&context->doc.value==L"before你好𝕏after","cancel removes only active composition");
    context->doc.denyComposition=true;auto original=context->doc.value;
    check(FAILED(service->edit(context,7,L"x",false))&&context->doc.value==original,"composition refusal must not insert duplicate raw text");context->doc.denyComposition=false;
    context->doc.nullComposition=true;check(FAILED(service->edit(context,7,L"x",false))&&context->doc.value==original,"S_OK with null composition is an owner rejection, not approval");context->doc.nullComposition=false;
    check(SUCCEEDED(service->edit(context,7,L"shi",false)),"composition can restart after refusal");
    context->doc.denyText=true;original=context->doc.value;check(FAILED(service->edit(context,7,L"是",true))&&context->doc.value==original,"write refusal preserves original and composing text");context->doc.denyText=false;
    check(SUCCEEDED(service->edit(context,7,L"是",true))&&context->doc.value==L"before你好𝕏是after","retry after write refusal replaces original composition");
    context->doc.denySelection=true;check(SUCCEEDED(service->edit(context,7,L"好",true))&&context->doc.value==L"before你好𝕏是好after","caret refusal after insertion does not forward an already applied key");context->doc.denySelection=false;
    original=context->doc.value;context->scope=IS_PASSWORD;check(FAILED(service->edit(context,7,L"private",false))&&context->doc.value==original,"password input scope rejects Chinese composition without reading text");
    auto guard=new VoiceGuard(context);check(FAILED(guard->DoEditSession(7)),"password input scope rejects voice before microphone startup");guard->Release();
    context->scope=IS_NUMERIC_PASSWORD;guard=new VoiceGuard(context);check(FAILED(guard->DoEditSession(7)),"numeric password scope also rejects voice");guard->Release();context->scope=IS_DEFAULT;
    guard=new VoiceGuard(context);check(SUCCEEDED(guard->DoEditSession(7)),"ordinary text scope permits local voice preflight");guard->Release();
    context->layoutAvailable=true;check(SUCCEEDED(service->edit(context,7,L"位置",false))&&TextServiceTestAccess::caret(service,context->layout),"production edit caches TSF text bounds for candidate placement without an HWND caret");
    context->clipped=TRUE;service->edit(context,7,L"位置",false);check(TextServiceTestAccess::noCaret(service),"clipped text geometry is not reused as a visible candidate anchor");context->clipped=FALSE;context->layout={};service->edit(context,7,L"位置",false);check(TextServiceTestAccess::noCaret(service),"zero rectangle from minimized or invisible document is rejected");context->layout={100,200,140,225};context->layoutResult=TS_E_NOLAYOUT;service->edit(context,7,L"位置",false);check(TextServiceTestAccess::noCaret(service),"missing TSF layout retains ordinary platform caret fallback");service->edit(context,7,L"",true);
    service->Deactivate();service->Release();context->Release();check(objectCount==0,"composition and service references released");
    moduleHandle=GetModuleHandleW(nullptr);service=new TextService;auto manager=new Manager;context=new Context;
    manager->attachField(context);
    check(SUCCEEDED(service->Activate(manager,17)),"TSF activation registers sinks and loads full shared data");
    BOOL eat=FALSE;bool digitsStayWithHost=true;auto beforeDigits=context->doc.value;
    for(WPARAM key:{'2','3','2','0','9','1'}){scriptedTestKeyDown(service,context,key,&eat);digitsStayWithHost&=!eat;scriptedKeyDown(service,context,key,&eat);digitsStayWithHost&=!eat;}
    check(digitsStayWithHost,"uncomposed Windows hardware digits remain with the host application");
    check(context->doc.value==beforeDigits&&TextServiceTestAccess::pendingText(service).empty(),"Windows TSF adds no phantom space or composition for direct digits");
    for(WPARAM key:{'N','I','H','A','O'}){scriptedKeyDown(service,context,key,&eat);check(eat,"production key sink consumes a composing letter");}
    scriptedKeyDown(service,context,VK_SPACE,&eat);check(eat&&context->doc.value==L"before你好after","production TSF key routing commits Chinese through edit sessions");
    for(WPARAM key:std::initializer_list<WPARAM>{VK_OEM_5,'S','U','B','9'})scriptedKeyDown(service,context,key,&eat);
    scriptedKeyDown(service,context,VK_SPACE,&eat);check(eat&&context->doc.value==L"before你好₉after","TSF mathematical alias digits are composed before candidate selection");
    auto beforeVoice=context->doc.value;TextServiceTestAccess::stageVoice(service,context,"语音核对");
    check(context->doc.value==beforeVoice,"speech transcript remains staged without automatic insertion");
    scriptedTestKeyDown(service,context,VK_RETURN,&eat);check(eat,"Enter is routed to the staged speech review");scriptedKeyDown(service,context,VK_RETURN,&eat);
    check(eat&&context->doc.value==L"before你好₉语音核对after"&&!TextServiceTestAccess::hasVoice(service),"reviewed voice commits through production TSF transaction and clears pending text");
    beforeVoice=context->doc.value;TextServiceTestAccess::stageVoice(service,context,"不可插入");scriptedKeyDown(service,context,VK_ESCAPE,&eat);check(eat&&context->doc.value==beforeVoice&&!TextServiceTestAccess::hasVoice(service),"Escape discards only pending speech without altering document");
    TextServiceTestAccess::stageVoice(service,context,"旧语音");scriptedKeyDown(service,context,'N',&eat);check(!TextServiceTestAccess::hasVoice(service)&&context->doc.value==L"before你好₉语音核对nafter","manual input cancels speech review before new composition");scriptedKeyDown(service,context,VK_ESCAPE,&eat);
    TextServiceTestAccess::stageVoice(service,context,"保密");context->scope=IS_PASSWORD;scriptedKeyDown(service,context,VK_RETURN,&eat);check(context->doc.value==beforeVoice,"password scope change rejects pending voice insertion");context->scope=IS_DEFAULT;service->OnSetFocus(FALSE);check(!TextServiceTestAccess::hasVoice(service),"focus loss clears pending speech and child process state");
    TextServiceTestAccess::stageVoice(service,context,"待取消语音");scriptedTestKeyDown(service,context,VK_LEFT,&eat);check(!eat&&!TextServiceTestAccess::hasVoice(service),"unhandled navigation cancels pending speech before caret movement while remaining with host");
    scriptedTestKeyDown(service,context,VK_LEFT,&eat);check(!eat,"unhandled navigation key remains with host application");
    service->Deactivate();service->Release();context->Release();manager->Release();check(objectCount==0,"activated sinks and edit sessions release all server objects");
    service=new TextService;manager=new Manager;context=new Context;manager->attachField(context);ITfTextInputProcessorEx* extended=nullptr;
    check(SUCCEEDED(service->QueryInterface(IID_ITfTextInputProcessorEx,reinterpret_cast<void**>(&extended))),"Windows extended TSF activation interface available");
    check(SUCCEEDED(extended->ActivateEx(manager,18,TF_TMAE_SECUREMODE|TF_TMAE_COMLESS)),"extended secure/COM-less activation delegates normal sink ownership");
    check(TextServiceTestAccess::restrictedVoice(service,context),"restricted Windows activation cannot launch microphone or ASR child");
    extended->Release();service->Deactivate();service->Release();context->Release();manager->Release();check(objectCount==0,"extended activation retains no COM references after deactivation");
    service=new TextService;manager=new Manager;context=new Context;manager->attachField(context);check(SUCCEEDED(service->Activate(manager,19)),"async edit fixture activates production service");context->deferred=true;
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);auto composed=context->doc.value;
    check(TextServiceTestAccess::click(service,context,"你")&&context->doc.value==composed&&TextServiceTestAccess::pendingText(service)=="ni","TF_S_ASYNC retains composition until actual callback rather than treating queueing as success");
    context->doc.denyText=true;auto deferred=context->flush();check(deferred.size()==1&&FAILED(deferred[0])&&context->doc.value==composed&&TextServiceTestAccess::pendingText(service)=="ni","later editor refusal preserves pending candidate and original composition");context->doc.denyText=false;
    check(TextServiceTestAccess::click(service,context,"你"),"mouse candidate retry can be queued");deferred=context->flush();check(SUCCEEDED(deferred[0])&&context->doc.value==L"before你after"&&TextServiceTestAccess::pendingText(service).empty(),"actual successful async callback commits exactly once and clears pending state");
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);TextServiceTestAccess::click(service,context,"你");scriptedKeyDown(service,context,'H',&eat);composed=context->doc.value;deferred=context->flush();check(deferred[0]==E_ABORT&&context->doc.value==composed&&TextServiceTestAccess::pendingText(service)=="nih","new typing invalidates an old queued candidate without deleting newly typed letters");scriptedKeyDown(service,context,VK_ESCAPE,&eat);
    auto beforeDeferredVoice=context->doc.value;TextServiceTestAccess::stageVoice(service,context,"旧语音");TextServiceTestAccess::click(service,context,"旧语音");service->OnSetFocus(FALSE);deferred=context->flush();check(deferred[0]==E_ABORT&&context->doc.value==beforeDeferredVoice,"focus loss prevents queued speech insertion into an obsolete target");
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);TextServiceTestAccess::click(service,context,"你");composed=context->doc.value;service->Deactivate();deferred=context->flush();check(deferred[0]==E_ABORT&&context->doc.value==composed,"deactivation cancels outstanding async callbacks before any document mutation");service->Release();context->Release();manager->Release();check(objectCount==0,"queued edit sessions release all service and context references");
    auto first=new TextService;auto second=new TextService;auto firstManager=new Manager;auto secondManager=new Manager;auto firstContext=new Context;auto secondContext=new Context;
    firstManager->attachField(firstContext);
    secondManager->attachField(secondContext);
    ULONGLONG firstStart=GetTickCount64();
    check(SUCCEEDED(first->Activate(firstManager,20)),"first independent service loads shared immutable word data");ULONGLONG firstTime=GetTickCount64()-firstStart,secondStart=GetTickCount64();check(SUCCEEDED(second->Activate(secondManager,21))&&TextServiceTestAccess::sameBuiltInDictionary(first,second),"second service reuses the same read-only built-in dictionary");ULONGLONG secondTime=GetTickCount64()-secondStart;
    for(WPARAM k:{'N','I'})scriptedKeyDown(first,firstContext,k,&eat);for(WPARAM k:{'H','A','O'})scriptedKeyDown(second,secondContext,k,&eat);check(firstContext->doc.value==L"beforeniafter"&&secondContext->doc.value==L"beforehaoafter","shared lexicon does not share composition buffers across editor contexts");scriptedKeyDown(first,firstContext,VK_SPACE,&eat);check(firstContext->doc.value==L"before你after"&&secondContext->doc.value==L"beforehaoafter","committing one editor leaves another editor's active composition intact");
    first->Deactivate();first->Release();firstContext->Release();firstManager->Release();scriptedKeyDown(second,secondContext,VK_SPACE,&eat);check(secondContext->doc.value==L"before好after","deactivating one service leaves the remaining shared dictionary valid");second->Deactivate();second->Release();secondContext->Release();secondManager->Release();check(objectCount==0,"both isolated services release COM ownership after shared-word reuse");std::cout<<"METRIC in-process cloud Wine dictionary first/reuse activation ms="<<firstTime<<"/"<<secondTime<<"; not real Windows performance"<<std::endl;

    service=new TextService;manager=new Manager;context=new Context;manager->supportsUI=true;manager->document=new DocumentManager(context);context->documentManager=manager->document;
    check(SUCCEEDED(service->ActivateEx(manager,22,TF_TMAE_UIELEMENTENABLEDONLY)),"host candidate fixture activates UI-element-only mode");
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);
    ITfCandidateListUIElementBehavior* candidateUI=nullptr;check(manager->begins==1&&manager->element&&SUCCEEDED(manager->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&candidateUI))),"TSF host receives real candidate UIElement and behavior interfaces");
    UINT count=0,selected=99;BOOL shown=TRUE;candidateUI->GetCount(&count);candidateUI->IsShown(&shown);check(count>2&&!shown&&!TextServiceTestAccess::ownCandidateUI(service),"host-owned presentation receives candidates while independent popup stays hidden");
    BSTR candidateText=nullptr;check(SUCCEEDED(candidateUI->GetString(1,&candidateText))&&candidateText&&SysStringLen(candidateText)>0,"host retrieves UTF16 Chinese candidate strings");std::wstring chosen(candidateText,SysStringLen(candidateText));SysFreeString(candidateText);
    ITfDocumentMgr* ownerDocument=nullptr;check(SUCCEEDED(candidateUI->GetDocumentMgr(&ownerDocument))&&ownerDocument==manager->document,"candidate snapshot identifies its actual target document");drop(ownerDocument);
    DWORD flags=0;candidateUI->GetUpdatedFlags(&flags);check((flags&0x3f)==0x3f,"first host query reports complete candidate update flags");candidateUI->GetUpdatedFlags(&flags);check(flags==0,"unchanged candidate query clears consumed update flags");
    check(candidateUI->GetString(count,&candidateText)==E_INVALIDARG&&candidateText==nullptr&&candidateUI->GetCount(nullptr)==E_POINTER,"candidate COM methods validate indices and null outputs");
    UINT starts[]={0,2},pages=0,currentPage=99;check(SUCCEEDED(candidateUI->SetPageIndex(starts,2))&&candidateUI->GetPageIndex(nullptr,0,&pages)==S_FALSE&&pages==2,"host can paginate current candidate batch and query required capacity");
    check(SUCCEEDED(candidateUI->SetSelection(2))&&SUCCEEDED(candidateUI->GetCurrentPage(&currentPage))&&currentPage==1,"host candidate selection updates current page without committing text");
    UINT invalidPages[]={1};check(candidateUI->SetPageIndex(invalidPages,1)==E_INVALIDARG&&candidateUI->SetSelection(count)==E_INVALIDARG,"malformed host page layout and selection are rejected");
    candidateUI->SetSelection(1);candidateUI->GetSelection(&selected);check(selected==1&&context->doc.value==L"beforeniafter","host selection alone leaves the editor composition unchanged");
    context->deferred=true;check(SUCCEEDED(candidateUI->Finalize())&&TextServiceTestAccess::pendingText(service)=="ni","host finalization uses the production asynchronous TSF edit transaction");deferred=context->flush();check(deferred.size()==1&&SUCCEEDED(deferred[0])&&context->doc.value==L"before"+chosen+L"after"&&manager->ends==1,"successful host finalization inserts its chosen candidate and ends UIElement");
    check(candidateUI->Finalize()==E_UNEXPECTED&&candidateUI->Show(TRUE)==E_UNEXPECTED,"retained obsolete candidate interface cannot act on another editor");candidateUI->Release();candidateUI=nullptr;
    context->deferred=false;scriptedKeyDown(service,context,VK_OEM_5,&eat);scriptedKeyDown(service,context,'X',&eat,true);check(manager->element!=nullptr,"uppercase mathematical alias produces a hosted candidate list");manager->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&candidateUI));candidateUI->GetString(0,&candidateText);check(std::wstring(candidateText,SysStringLen(candidateText))==L"𝕏"&&SysStringLen(candidateText)==2,"host candidate API preserves non-BMP mathematical symbols as UTF16 pairs");SysFreeString(candidateText);auto beforeAbort=L"before"+chosen+L"after";check(SUCCEEDED(candidateUI->Abort())&&context->doc.value==beforeAbort,"host abort removes only its owned active composition");candidateUI->Release();candidateUI=nullptr;
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);manager->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&candidateUI));service->OnSetFocus(FALSE);check(!manager->element&&candidateUI->Finalize()==E_UNEXPECTED,"focus loss ends host candidate UI and invalidates stale callbacks");candidateUI->Release();
    service->Deactivate();service->Release();context->Release();manager->Release();check(objectCount==0,"host-retained candidate objects release all service and editor ownership");

    service=new TextService;manager=new Manager;context=new Context;manager->attachField(context);check(SUCCEEDED(service->Activate(manager,23)),"editor rejection fixture activates production keyboard");
    for(WPARAM k:{'N','I'})scriptedKeyDown(service,context,k,&eat);auto refusedComposition=context->doc.value;context->doc.denyText=true;scriptedKeyDown(service,context,VK_BACK,&eat);check(eat&&TextServiceTestAccess::pendingText(service)=="ni"&&context->doc.value==refusedComposition,"failed backspace preserves IME buffer and owned composition instead of forwarding a second edit");
    scriptedKeyDown(service,context,VK_SPACE,&eat,true);check(TextServiceTestAccess::chineseMode(service)&&TextServiceTestAccess::pendingText(service)=="ni","failed mode-switch commit keeps Chinese mode and recoverable composition");
    context->doc.denyText=false;scriptedKeyDown(service,context,VK_BACK,&eat);check(TextServiceTestAccess::pendingText(service)=="n"&&context->doc.value==L"beforenafter","retry backspace edits the same original composition exactly once");
    context->deferred=true;TextServiceTestAccess::click(service,context,"你");refusedComposition=context->doc.value;TextServiceTestAccess::terminateComposition(service);deferred=context->flush();check(deferred.size()==1&&deferred[0]==E_ABORT&&context->doc.value==refusedComposition,"external composition termination invalidates a queued candidate before stale insertion");
    service->Deactivate();service->Release();context->Release();manager->Release();check(objectCount==0,"rejected edits and externally terminated composition release all COM state");
    for(const auto* operation:{"begin","abort","finalize"})candidateUIReentry(operation);
    std::cout<<"TOTAL "<<checks<<" PASS; native Windows TSF editing with mock text store; real OS integration separate"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;return 1;}}
