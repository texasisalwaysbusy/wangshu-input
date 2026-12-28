#pragma once

#include <functional>

// Shared synthetic TSF edit records. Include after tsf_edit_test.cpp.
namespace {
class TextUpdates final : public IEnumTfRanges {
    ULONG references=1;
    Document& document;
    bool pending=true;
public:
    std::function<HRESULT(ITfRange**, ULONG*)> onNext;
    explicit TextUpdates(Document& value):document(value){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown&&id!=IID_IEnumTfRanges)return E_NOINTERFACE;
        *out=static_cast<IEnumTfRanges*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override{
        const auto count=--references;
        if(!count)delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumTfRanges**) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Next(ULONG count,ITfRange** out,ULONG* fetched) override{
        if(count!=1||!out||!fetched)return E_INVALIDARG;
        *out=nullptr;
        *fetched=0;
        if(onNext)return onNext(out,fetched);
        if(!std::exchange(pending,false))return S_FALSE;
        *out=new Range(document,0,static_cast<LONG>(document.value.size()));
        *fetched=1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Reset() override{pending=true;return S_OK;}
    HRESULT STDMETHODCALLTYPE Skip(ULONG) override{return E_NOTIMPL;}
};

class SelectionEditRecord final : public ITfEditRecord {
    ULONG references=1;
    BOOL changed;
    Document* updated;
    Document* changedScope;
public:
    std::function<void()> onSelection;
    std::function<HRESULT(ITfRange**, ULONG*)> onTextNext;
    bool failUpdates=false;
    SelectionEditRecord(bool selected,Document* edited,Document* scope)
        :changed(selected),updated(edited),changedScope(scope){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown&&id!=IID_ITfEditRecord)return E_NOINTERFACE;
        *out=static_cast<ITfEditRecord*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override{
        const auto count=--references;
        if(!count)delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE GetSelectionStatus(BOOL* out) override{
        if(!out)return E_POINTER;
        if(onSelection)onSelection();
        *out=changed;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextAndPropertyUpdates(DWORD flags,const GUID** kinds,ULONG properties,IEnumTfRanges** out) override{
        if(failUpdates){
            if(out)*out=nullptr;
            return E_FAIL;
        }
        if(out&&flags==0&&properties==1&&kinds&&kinds[0]&&*kinds[0]==GUID_PROP_INPUTSCOPE){
            *out=changedScope?new TextUpdates(*changedScope):nullptr;
            return S_OK;
        }
        if(!out||flags!=TF_GTP_INCL_TEXT||properties)return E_INVALIDARG;
        auto* updates=updated?new TextUpdates(*updated):nullptr;
        if(updates)updates->onNext=onTextNext;
        *out=updates;
        return S_OK;
    }
};
} // namespace
