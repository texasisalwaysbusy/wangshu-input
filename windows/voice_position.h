#pragma once
#include <msctf.h>
#include <string>
#include <string_view>
#include <memory>
#include <type_traits>
// Only in-memory, short-lived confirmation state. Never serialize or diagnose text.
namespace wangshu::voice_position {
constexpr size_t MaxUnits=32768;
struct Snapshot {std::wstring text;size_t caret=0;bool operator==(const Snapshot& rhs)const{return caret==rhs.caret&&text==rhs.text;}};
struct ReleaseRange {void operator()(ITfRange* p)const{if(p)p->Release();}};
using Range=std::unique_ptr<ITfRange,ReleaseRange>;
// TF_DEFAULT_SELECTION hides other active ranges. A single query from
// index zero is enough to distinguish one range from two or more.
inline Range singleSelection(ITfContext* context,TfEditCookie cookie){
    if(!context)return {};
    TF_SELECTION rows[2]{};
    ULONG count=0;
    const auto result=context->GetSelection(cookie,0,2,rows,&count);
    Range first(rows[0].range), second(rows[1].range);
    if(result!=S_OK||count!=1||!first||second||rows[0].style.fInterimChar)return {};
    return first;
}
inline HRESULT clone(ITfRange* from,Range& out){ITfRange* p=nullptr;HRESULT h=from->Clone(&p);out.reset(p);return FAILED(h)?h:p?S_OK:E_FAIL;}
inline bool textValid(std::wstring_view text){
 for(size_t i=0;i<text.size();++i){unsigned c=text[i];if(!c||c==0xfffc)return false;if(c>=0xd800&&c<=0xdbff){if(++i==text.size()||text[i]<0xdc00||text[i]>0xdfff)return false;}else if(c>=0xdc00&&c<=0xdfff)return false;}return true;
}
// Callers guarding a host snapshot can inspect the span that will actually
// be transferred. Pure range utilities may have only a local lifetime guard.
template<class Allowed>
inline bool rangeAllowed(Allowed& allowed, ITfRange* span) {
    if constexpr (std::is_invocable_r_v<bool, Allowed&, ITfRange*>) return allowed(span);
    else return allowed();
}

// TSF moving reads must prove progress and reach the exact known end. No IGNOREEND.
template<class Allowed>
inline HRESULT readChecked(TfEditCookie cookie,ITfRange* source,std::wstring& out,bool prefixMaySplitScalar,Allowed allowed){
 Range cursor;if(FAILED(clone(source,cursor)))return E_FAIL;out.clear();
 for(unsigned call=0;call<64;++call){LONG relation=0;if(FAILED(cursor->CompareStart(cookie,source,TF_ANCHOR_END,&relation)))return E_FAIL;if(relation==0){
  std::wstring_view text(out);
  if(prefixMaySplitScalar&&!text.empty()&&text.back()>=0xd800&&text.back()<=0xdbff)text.remove_suffix(1);
  return textValid(text)?S_OK:E_FAIL;
 }if(relation>0)return E_FAIL;
  Range before;if(FAILED(clone(cursor.get(),before)))return E_FAIL;
  if(!rangeAllowed(allowed,cursor.get()))return E_ABORT;
  WCHAR chunk[2048];ULONG n=0;HRESULT h=cursor->GetText(cookie,TF_TF_MOVESTART,chunk,2048,&n);if(FAILED(h))return h;
  if(!n||n>2048||out.size()+n>MaxUnits)return E_FAIL;
  LONG progress=0,overshoot=0;if(FAILED(cursor->CompareStart(cookie,before.get(),TF_ANCHOR_START,&progress))||progress<=0||FAILED(cursor->CompareStart(cookie,source,TF_ANCHOR_END,&overshoot))||overshoot>0)return E_FAIL;
  // Independently move a clone by the returned UTF-16 unit count. A moving
  // GetText that silently skips units must not create a trustworthy snapshot.
  LONG shifted=0,exact=1;
  if(FAILED(before->ShiftStart(cookie,static_cast<LONG>(n),&shifted,nullptr))||shifted!=static_cast<LONG>(n)||FAILED(cursor->CompareStart(cookie,before.get(),TF_ANCHOR_START,&exact))||exact)return E_FAIL;
  out.append(chunk,n);
 }return E_FAIL;
}
inline HRESULT read(TfEditCookie cookie,ITfRange* source,std::wstring& out,bool prefixMaySplitScalar=false){
 return readChecked(cookie,source,out,prefixMaySplitScalar,[]{return true;});
}
// Caller must hold a TSF read/write cookie and reject sensitive scopes BEFORE capture.
template<class Allowed>
inline HRESULT captureChecked(ITfContext* context,TfEditCookie cookie,Snapshot& out,bool prefixMaySplitScalar,Allowed allowed){
 if(!context)return E_POINTER;
 auto selection=singleSelection(context,cookie);
 if(!selection)return E_FAIL;
 HRESULT h=S_OK;
 LONG relation=1;if(FAILED(selection->CompareStart(cookie,selection.get(),TF_ANCHOR_END,&relation))||relation)return E_ABORT;
 ITfRange *a=nullptr,*b=nullptr;h=context->GetStart(cookie,&a);Range start(a);if(FAILED(h)||!start)return E_FAIL;
 h=context->GetEnd(cookie,&b);Range end(b);if(FAILED(h)||!end)return E_FAIL;
 if(FAILED(start->CompareStart(cookie,selection.get(),TF_ANCHOR_START,&relation))||relation>0||FAILED(end->CompareEnd(cookie,selection.get(),TF_ANCHOR_END,&relation))||relation<0)return E_FAIL;
 Range full,prefix;if(FAILED(clone(start.get(),full))||FAILED(clone(start.get(),prefix)))return E_FAIL;
 if(FAILED(full->ShiftEndToRange(cookie,end.get(),TF_ANCHOR_END))||FAILED(prefix->ShiftEndToRange(cookie,selection.get(),TF_ANCHOR_START)))return E_FAIL;
 Snapshot fresh;std::wstring before;if(FAILED(readChecked(cookie,full.get(),fresh.text,false,allowed))||FAILED(readChecked(cookie,prefix.get(),before,prefixMaySplitScalar,allowed)))return E_FAIL;
 fresh.caret=before.size();if(fresh.caret>fresh.text.size()||fresh.text.compare(0,before.size(),before)!=0)return E_FAIL;
 // The cookie is the host's consistency lock; still reject inconsistent selection providers.
 auto again=singleSelection(context,cookie);
 if(!again||FAILED(again->CompareStart(cookie,selection.get(),TF_ANCHOR_START,&relation))||relation||FAILED(again->CompareEnd(cookie,selection.get(),TF_ANCHOR_END,&relation))||relation)return E_FAIL;
 out=std::move(fresh);return S_OK;
}
inline HRESULT capture(ITfContext* context,TfEditCookie cookie,Snapshot& out,bool prefixMaySplitScalar=false){
 return captureChecked(context,cookie,out,prefixMaySplitScalar,[]{return true;});
}
}
