#pragma once

#include "voice_position.h"
#include "../core/grapheme.h"

namespace wangshu::grapheme_backspace {

struct Plan {
    voice_position::Snapshot before;
    size_t begin=0;
    bool insideCluster=false;
};

inline voice_position::Range collapsedCaret(ITfContext* context,TfEditCookie cookie) {
    auto caret=voice_position::singleSelection(context,cookie);
    LONG relation=1;
    if (!caret||caret->CompareStart(cookie,caret.get(),TF_ANCHOR_END,&relation)!=S_OK||relation) return {};
    return caret;
}

inline bool sameCaret(ITfContext* context,TfEditCookie cookie,ITfRange* expected) {
    auto fresh=collapsedCaret(context,cookie);
    LONG start=1,end=1;
    return fresh&&SUCCEEDED(fresh->CompareStart(cookie,expected,TF_ANCHOR_START,&start))&&!start&&
        SUCCEEDED(fresh->CompareEnd(cookie,expected,TF_ANCHOR_END,&end))&&!end;
}

template<class Allowed>
inline bool complexNeighbor(TfEditCookie cookie,ITfRange* caret,Allowed allowed) {
    voice_position::Range around;
    if (FAILED(voice_position::clone(caret,around))) return false;
    LONG left=0,right=0;
    if (FAILED(around->ShiftStart(cookie,-2,&left,nullptr))||left>=0||left<-2||
        FAILED(around->ShiftEnd(cookie,2,&right,nullptr))||right<0||right>2) return false;
    WCHAR text[5]{};
    ULONG read=0;
    if (!voice_position::rangeAllowed(allowed, around.get())||FAILED(around->GetText(cookie,0,text,5,&read))||read!=static_cast<ULONG>(right-left)) return false;
    return std::any_of(text,text+read,[](wchar_t unit){
        if (unit<128) return unit==L'\r'||unit==L'\n';
        if (unit>=0xd800&&unit<=0xdfff) return true;
        return grapheme::lookup(grapheme::breakRanges,unit,grapheme::Break::Other)!=grapheme::Break::Other||
            grapheme::lookup(grapheme::indicRanges,unit,grapheme::Indic::None)!=grapheme::Indic::None||
            grapheme::lookup(grapheme::pictographRanges,unit,false);
    });
}

// The caller must first check the input scope. Only complex neighbors need a
// complete, bounded snapshot so combining and flag boundaries are unambiguous.
template<class Allowed>
inline std::optional<Plan> prepare(ITfContext* context,TfEditCookie cookie,ITfRange* caret,Allowed allowed) {
    Plan plan;
    if (FAILED(voice_position::captureChecked(context,cookie,plan.before,true,allowed))||
        !sameCaret(context,cookie,caret)||!plan.before.caret) return {};
    const auto& source=plan.before.text;
    static_assert(sizeof(wchar_t)==sizeof(char16_t),"TSF text must be UTF-16");
    auto offsets=grapheme::boundaries(std::u16string(source.begin(),source.end()));
    if (!offsets) return {};
    auto position=std::lower_bound(offsets->begin(),offsets->end(),plan.before.caret);
    if (position==offsets->end()) return {};
    if (*position!=plan.before.caret) {
        plan.insideCluster=true;
        return plan;
    }
    plan.begin=*std::prev(position);
    if (plan.before.caret-plan.begin<2) return {};
    return plan;
}

// GetText verifies a clone. Independently reconstruct both intended
// offsets so the actual write range cannot drift to an identical neighbour.
inline voice_position::Range plannedRange(ITfContext* context,TfEditCookie cookie,size_t begin,size_t end) {
    if(begin>end||end>voice_position::MaxUnits)return {};
    ITfRange* start=nullptr;
    const HRESULT result=context->GetStart(cookie,&start);
    voice_position::Range target(start);
    if(result!=S_OK||!target)return {};
    const LONG right=static_cast<LONG>(end);
    const LONG left=static_cast<LONG>(begin);
    LONG moved=0;
    if(target->ShiftEnd(cookie,right,&moved,nullptr)!=S_OK||moved!=right)return {};
    moved=0;
    if(left&&(target->ShiftStart(cookie,left,&moved,nullptr)!=S_OK||moved!=left))return {};
    return target;
}

// The last lock, status or scope callback may change the document even if
// the caret and the mutation range stay in place. Construct the expected
// end from the current start; an old live end could move with the document.
// This check needs no additional GetText call. Equal lengths alone do not
// establish content identity, so the guarded snapshot is still required.
inline bool sameDocumentExtent(ITfContext* context, TfEditCookie cookie, size_t units) {
    auto expected = plannedRange(context, cookie, 0, units);
    if (!expected) return false;
    ITfRange* rawEnd = nullptr;
    const HRESULT result = context->GetEnd(cookie, &rawEnd);
    voice_position::Range end(rawEnd);
    LONG relation = 1;
    return result == S_OK && end &&
        end->CompareStart(cookie, expected.get(), TF_ANCHOR_END, &relation) == S_OK &&
        relation == 0;
}

inline bool sameBounds(TfEditCookie cookie,ITfRange* actual,ITfRange* expected) {
    LONG relation=1;
    if(actual->CompareStart(cookie,expected,TF_ANCHOR_START,&relation)!=S_OK||relation)return false;
    relation=1;
    return actual->CompareEnd(cookie,expected,TF_ANCHOR_END,&relation)==S_OK&&!relation;
}

// Two live ranges may follow the very same edit. Matching one another
// does not prove that either still starts and ends at the planned offsets.
// Rebuild from the document start after the final host policy callbacks.
inline bool stillAtOffsets(ITfContext* context, TfEditCookie cookie, ITfRange* target,
                           size_t begin, size_t end) {
    auto current = plannedRange(context, cookie, begin, end);
    return current && sameBounds(cookie, target, current.get());
}

template<class Allowed>
inline bool matchesDocument(ITfContext* context, TfEditCookie cookie,
                            const std::wstring& expected, Allowed allowed) {
    ITfRange *a=nullptr,*b=nullptr;
    const HRESULT first=context->GetStart(cookie,&a);
    voice_position::Range full(a);
    if (FAILED(first)||!full) return false;
    const HRESULT last=context->GetEnd(cookie,&b);
    voice_position::Range end(b);
    std::wstring observed;
    return SUCCEEDED(last)&&end&&SUCCEEDED(full->ShiftEndToRange(cookie,end.get(),TF_ANCHOR_END))&&
        SUCCEEDED(voice_position::readChecked(cookie,full.get(),observed,false,allowed))&&observed==expected;
}

// Validate the prefix before the complete text: a following combining mark
// can extend the deletion cluster without changing the prefix. Recheck scope
// before each text read and after the last callback.
template<class Allowed>
inline bool confirmTarget(ITfContext* context, TfEditCookie cookie, ITfRange* caret,
                          const voice_position::Snapshot& expected, Allowed allowed) {
    ITfRange *a=nullptr,*b=nullptr;
    const HRESULT hr=context->GetStart(cookie,&a);
    voice_position::Range full(a), prefix;
    if (FAILED(hr)||!full||FAILED(voice_position::clone(full.get(),prefix))||
        FAILED(prefix->ShiftEndToRange(cookie,caret,TF_ANCHOR_START))) return false;
    std::wstring text;
    if (FAILED(voice_position::readChecked(cookie,prefix.get(),text,false,allowed))||
        text.size()!=expected.caret||expected.text.compare(0,text.size(),text)!=0) return false;
    const HRESULT endResult=context->GetEnd(cookie,&b);
    voice_position::Range end(b);
    return SUCCEEDED(endResult)&&end&&SUCCEEDED(full->ShiftEndToRange(cookie,end.get(),TF_ANCHOR_END))&&
        SUCCEEDED(voice_position::readChecked(cookie,full.get(),text,false,allowed))&&
        text==expected.text&&allowed()&&sameCaret(context,cookie,caret);
}

// Check the actual mutation range and both sides of the cluster, even when
// a same-length replacement leaves the caret at the original offset.
template<class Allowed>
inline bool matchesBoundary(TfEditCookie cookie, ITfRange* range, const Plan& plan, Allowed allowed) {
    voice_position::Range boundary;
    if (FAILED(voice_position::clone(range,boundary))) return false;
    const auto& text=plan.before.text;
    const auto caret=plan.before.caret;
    auto begin=plan.begin;
    if (begin) {
        --begin;
        if (begin && text[begin]>=0xdc00 && text[begin]<=0xdfff) --begin;
    }
    const auto left=-static_cast<LONG>(plan.begin-begin);
    const auto right=static_cast<LONG>(std::min<size_t>(2,text.size()-caret));
    LONG movedLeft=0,movedRight=0;
    if (FAILED(boundary->ShiftStart(cookie,left,&movedLeft,nullptr)) || movedLeft!=left ||
        FAILED(boundary->ShiftEnd(cookie,2,&movedRight,nullptr)) || movedRight!=right) return false;
    std::wstring observed;
    return SUCCEEDED(voice_position::readChecked(cookie,boundary.get(),observed,true,allowed)) &&
        observed.size()==caret-begin+right && text.compare(begin,observed.size(),observed)==0;
}

template<class Allowed>
inline voice_position::Range deletionRange(TfEditCookie cookie,ITfRange* caret,const Plan& plan,Allowed allowed) {
    voice_position::Range range;
    if (FAILED(voice_position::clone(caret,range))) return {};
    const auto length=plan.before.caret-plan.begin;
    const auto shift=-static_cast<LONG>(length);
    LONG moved=0;
    if (FAILED(range->ShiftStart(cookie,shift,&moved,nullptr))||moved!=shift) return {};
    std::wstring contents;
    if (FAILED(voice_position::readChecked(cookie,range.get(),contents,false,allowed))||
        plan.before.text.compare(plan.begin,length,contents)!=0) return {};
    LONG end=1;
    if (FAILED(range->CompareEnd(cookie,caret,TF_ANCHOR_END,&end))||end) return {};
    return range;
}

}
