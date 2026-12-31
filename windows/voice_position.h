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
inline Range singleSelection(ITfContext* context, TfEditCookie cookie, TF_SELECTIONSTYLE* style = nullptr) {
    if(!context)return {};
    TF_SELECTION rows[2]{};
    ULONG count=0;
    const auto result=context->GetSelection(cookie,0,2,rows,&count);
    Range first(rows[0].range), second(rows[1].range);
    if(result!=S_OK||count!=1||!first||second||rows[0].style.fInterimChar)return {};
    if (style) *style = rows[0].style;
    return first;
}
inline HRESULT clone(ITfRange* from, Range& out) {
    ITfRange* raw = nullptr;
    const HRESULT result = from->Clone(&raw);
    out.reset(raw);
    if (result == S_OK && out) return S_OK;
    // Even an unconfirmed reply can carry an owned reference.
    out.reset();
    return FAILED(result) ? result : E_FAIL;
}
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
    Range cursor;
    if (clone(source, cursor) != S_OK) return E_FAIL;
    out.clear();
    for (unsigned call = 0; call < 64; ++call) {
        LONG relation = 0;
        if (cursor->CompareStart(cookie, source, TF_ANCHOR_END, &relation) != S_OK) return E_FAIL;
        if (!relation) {
            std::wstring_view text(out);
            if (prefixMaySplitScalar && !text.empty() && text.back() >= 0xd800 && text.back() <= 0xdbff)
                text.remove_suffix(1);
            return textValid(text) ? S_OK : E_FAIL;
        }
        if (relation > 0) return E_FAIL;
        Range before;
        if (clone(cursor.get(), before) != S_OK) return E_FAIL;
        if (!rangeAllowed(allowed, cursor.get())) return E_ABORT;
        WCHAR chunk[2048];
        ULONG n = 0;
        const HRESULT h = cursor->GetText(cookie, TF_TF_MOVESTART, chunk, 2048, &n);
        // Retain the legacy short-read contract only for a moving read.
        // Both the count in UTF-16 units and the new position must agree.
        if (h != S_OK && h != S_FALSE) return FAILED(h) ? h : E_FAIL;
        if (!n || n > 2048 || out.size() + n > MaxUnits) return E_FAIL;
        LONG progress = 0, overshoot = 0;
        if (cursor->CompareStart(cookie, before.get(), TF_ANCHOR_START, &progress) != S_OK || progress <= 0 ||
            cursor->CompareStart(cookie, source, TF_ANCHOR_END, &overshoot) != S_OK || overshoot > 0)
            return E_FAIL;
        // Independently move a clone by the number of returned UTF-16 units.
        LONG shifted = 0, exact = 1;
        if (before->ShiftStart(cookie, static_cast<LONG>(n), &shifted, nullptr) != S_OK ||
            shifted != static_cast<LONG>(n) ||
            cursor->CompareStart(cookie, before.get(), TF_ANCHOR_START, &exact) != S_OK || exact)
            return E_FAIL;
        out.append(chunk, n);
    }
    return E_FAIL;
}
inline HRESULT read(TfEditCookie cookie,ITfRange* source,std::wstring& out,bool prefixMaySplitScalar=false){
 return readChecked(cookie,source,out,prefixMaySplitScalar,[]{return true;});
}
// Caller must hold a TSF read/write cookie and reject sensitive scopes BEFORE capture.
template<class Allowed>
inline HRESULT captureChecked(ITfContext* context,TfEditCookie cookie,Snapshot& out,bool prefixMaySplitScalar,Allowed allowed){
    if (!context) return E_POINTER;
    auto selection = singleSelection(context, cookie);
    if (!selection) return E_FAIL;
    LONG relation = 1;
    if (selection->CompareStart(cookie, selection.get(), TF_ANCHOR_END, &relation) != S_OK || relation)
        return E_ABORT;
    ITfRange* raw = nullptr;
    const auto begin = context->GetStart(cookie, &raw);
    Range start(raw);
    if (begin != S_OK || !start) return E_FAIL;
    raw = nullptr;
    const auto finish = context->GetEnd(cookie, &raw);
    Range end(raw);
    if (finish != S_OK || !end) return E_FAIL;
    if (start->CompareStart(cookie, selection.get(), TF_ANCHOR_START, &relation) != S_OK || relation > 0 ||
        end->CompareEnd(cookie, selection.get(), TF_ANCHOR_END, &relation) != S_OK || relation < 0)
        return E_FAIL;

    Range full, prefix;
    if (clone(start.get(), full) != S_OK || clone(start.get(), prefix) != S_OK) return E_FAIL;
    if (full->ShiftEndToRange(cookie, end.get(), TF_ANCHOR_END) != S_OK ||
        prefix->ShiftEndToRange(cookie, selection.get(), TF_ANCHOR_START) != S_OK) return E_FAIL;
    Snapshot fresh;
    std::wstring before;
    if (readChecked(cookie, full.get(), fresh.text, false, allowed) != S_OK ||
        readChecked(cookie, prefix.get(), before, prefixMaySplitScalar, allowed) != S_OK) return E_FAIL;
    fresh.caret = before.size();
    if (fresh.caret > fresh.text.size() || fresh.text.compare(0, before.size(), before) != 0)
        return E_FAIL;
    // Reconfirm the sole selection after reading both parts.
    auto again = singleSelection(context, cookie);
    if (!again || again->CompareStart(cookie, selection.get(), TF_ANCHOR_START, &relation) != S_OK ||
        relation || again->CompareEnd(cookie, selection.get(), TF_ANCHOR_END, &relation) != S_OK ||
        relation) return E_FAIL;
    out = std::move(fresh);
    return S_OK;
}
inline HRESULT capture(ITfContext* context,TfEditCookie cookie,Snapshot& out,bool prefixMaySplitScalar=false){
 return captureChecked(context,cookie,out,prefixMaySplitScalar,[]{return true;});
}
}
