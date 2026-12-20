#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

// Finite, original editorial corpus. No history, learning, model, or network I/O.
// Matching is a bounded suffix/n-gram rule, not a semantic prediction claim.
namespace wangshu::local_prediction {
struct Example {int language;std::vector<std::u16string> units;};
struct Result {std::u16string suffix;size_t row=0,matched=0;bool sentence=false;};
inline const std::vector<Example>& examples(){static const std::vector<Example> values={
#include "local_prediction_data.inc"
};return values;}
inline bool letter(char16_t c){return(c>=u'a'&&c<=u'z')||(c>=u'A'&&c<=u'Z');}
inline bool han(char16_t c){return (c>=0x3400&&c<=0x4dbf)||(c>=0x4e00&&c<=0x9fff);}
inline char16_t lower(char16_t c){return c>=u'A'&&c<=u'Z'?c+32:c;}

inline char16_t fold(char16_t c) {
    if (c == u'\u2019') return u'\'';
    return lower(c);
}

inline bool equalFold(std::u16string_view a, std::u16string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (fold(a[i]) != fold(b[i])) return false;
    return true;
}
inline bool separator(char16_t c){return c==u' '||c==u'\t'||c==u'\n'||c==u'\r'||std::u16string_view(u",!?;，。！？；、…").find(c)!=std::u16string_view::npos;}
inline bool valid(std::u16string_view text){for(size_t i=0;i<text.size();++i){auto c=text[i];if(c>=0xd800&&c<=0xdbff){if(++i>=text.size()||text[i]<0xdc00||text[i]>0xdfff)return false;}else if(c>=0xdc00&&c<=0xdfff)return false;}return true;}
inline bool boundary(std::u16string_view text,size_t at){return at==0||separator(text[at-1])||han(text[at-1]);}
inline bool sentencePeriod(std::u16string_view text,size_t at){
 if(text[at]!=u'.')return false;
 if(at+1==text.size())return true;
 const auto next=text[at+1];
 return next==u' '||next==u'\t'||next==u'\r'||next==u'\n';
}
inline bool safeLine(std::u16string_view text){
 for(size_t at=0;at<text.size();++at){
  const auto c=text[at];
  if(letter(c)||han(c)||separator(c)||c==u'\''||c==u'’')continue;
  if(at&&sentencePeriod(text,at)&&(letter(text[at-1])||han(text[at-1])))continue;
  return false;
 }
 return true;
}
inline bool duplicate(std::u16string_view suffix,std::u16string_view after,bool completingWord=false){
 size_t start=0;
 while(start<after.size()&&(separator(after[start])||sentencePeriod(after,start)))++start;
 if(start==after.size())return false;
 const auto count=std::min(suffix.size(),after.size()-start);
 // A separated word can share its start with a different candidate:
 // "to" before "tomorrow", or a completion tail "er" before "error".
 if((completingWord||start!=0)&&count&&count==suffix.size()&&start+count<after.size()&&
    letter(after[start+count])&&std::all_of(suffix.begin(),suffix.end(),letter))return false;
 return count&&equalFold(suffix.substr(0,count),after.substr(start,count));
}
inline bool punctuationAtCaret(std::u16string_view after) {
    const auto start = after.find_first_not_of(u" \t");
    return start != std::u16string_view::npos &&
           std::u16string_view(u".,!?;，。！？；、…").find(after[start]) != std::u16string_view::npos;
}
// A caret may precede the last units of a fixed phrase. Offer only the gap.
// Match at unit boundaries, without consuming any host text or crossing lines.
inline bool matchesFollowingUnits(std::u16string_view tail, std::u16string_view after) {
    size_t pos = 0;
    for (char16_t unit : tail) {
        if (pos == after.size()) return false;
        if (unit == u' ') {
            const auto start = pos;
            while (pos < after.size() && (after[pos] == u' ' || after[pos] == u'\t')) ++pos;
            if (pos == start) return false;
        } else if (fold(unit) != fold(after[pos++])) return false;
    }
    return pos == after.size() || separator(after[pos]) || sentencePeriod(after, pos);
}

inline void keepMissingUnits(std::u16string& insertion, size_t origin,
                             const std::vector<size_t>& offsets, std::u16string_view after) {
    if (after.empty() || insertion.empty()) return;
    const auto start = after.find_first_not_of(u" \t");
    if (start == std::u16string_view::npos) return;
    after.remove_prefix(start);
    if (after.front() == u'\r' || after.front() == u'\n') return;
    auto body = std::u16string_view(insertion);
    if (std::u16string_view(u".!?。！？").find(body.back()) != std::u16string_view::npos)
        body.remove_suffix(1);
    for (const auto boundary : offsets) {
        if (boundary <= origin || boundary - origin >= body.size()) continue;
        const auto split = boundary - origin;
        if (!matchesFollowingUnits(body.substr(split), after)) continue;
        auto prefix = body.substr(0, split);
        while (!prefix.empty() && (prefix.back() == u' ' || prefix.back() == u'，' ||
                                   prefix.back() == u',')) prefix.remove_suffix(1);
        insertion.resize(prefix.size());
        return;
    }
}

// Every accepted match ends with at least two folded UTF-16 units.
// Use that necessary condition only to find rows. Keep all language,
// boundary, partial-word and caret checks in the original matcher.
inline uint32_t endingKey(char16_t first, char16_t second) {
    return (static_cast<uint32_t>(fold(first)) << 16) | fold(second);
}

struct PreparedExample {
    std::u16string text;
    std::vector<size_t> offsets;
};

struct ExampleIndex {
    std::vector<PreparedExample> rows;
    std::vector<std::pair<uint32_t, size_t>> endings;

    ExampleIndex() {
        rows.reserve(examples().size());
        for (const auto& example : examples()) {
            auto& row = rows.emplace_back();
            row.offsets.reserve(example.units.size() + 1);
            row.offsets.push_back(0);
            for (const auto& unit : example.units) {
                row.text += unit;
                row.offsets.push_back(row.text.size());
            }
            for (size_t end = 2; end < row.text.size(); ++end) {
                const auto key = endingKey(row.text[end - 2], row.text[end - 1]);
                endings.emplace_back(key, rows.size() - 1);
            }
        }
        // Preserve corpus order and visit each row once, even for repeated pairs.
        std::sort(endings.begin(), endings.end());
        endings.erase(std::unique(endings.begin(), endings.end()), endings.end());
    }
};

inline const ExampleIndex& exampleIndex() {
    static const ExampleIndex index;
    return index;
}

inline std::u16string_view eligibleLine(std::u16string_view before,std::u16string_view after,size_t limit){
 if(before.empty()||before.size()>32768||after.size()>32768||!limit||limit>8||!valid(before)||!valid(after))return {};
 auto lineStart=before.find_last_of(u"\r\n");auto line=before.substr(lineStart==std::u16string_view::npos?0:lineStart+1);
 // Never truncate an unsafe code/URL prefix into apparently safe prose.
 if(line.size()>256||!safeLine(line)||
    (!after.empty()&&!separator(after.front())&&!sentencePeriod(after,0)))return {};
 const auto sentenceEnd = line.find_last_of(u".!?。！？");
 if(sentenceEnd != std::u16string_view::npos){
  line.remove_prefix(sentenceEnd + 1);
  while(!line.empty()&&(line.front()==u' '||line.front()==u'\t'))line.remove_prefix(1);
 }
 return line;
}
// Call only after eligibleLine has checked the entire input. Keep both
// English next-word paths inside the same final clause.
inline std::u16string_view trailingEnglishClause(std::u16string_view line) {
    const auto cut = line.find_last_of(u",;，；");
    if (cut != std::u16string_view::npos) {
        if (cut == 0 || (!letter(line[cut - 1]) &&
                         !han(line[cut - 1]))) return {};
        const bool ascii = line[cut] == u',' || line[cut] == u';';
        line.remove_prefix(cut + 1);
        if (ascii && (line.empty() || line.front() != u' ')) return {};
    }
    const auto start = line.find_first_not_of(u" \t");
    return start == std::u16string_view::npos ? std::u16string_view{} : line.substr(start);
}

inline std::vector<Result> suggest(std::u16string_view before,std::u16string_view after,bool english,size_t limit=4,bool* matched=nullptr){
    const auto line = eligibleLine(before, after, limit);
    if (line.size() < 2) return {};
    const auto key = endingKey(line[line.size() - 2], line.back());
    const auto& index = exampleIndex();
    const auto& endings = index.endings;
    auto it = std::lower_bound(endings.begin(), endings.end(), key,
        [](const auto& item, uint32_t value) { return item.first < value; });
    std::vector<Result> out;
    size_t bestMatched = 0;
    for (; it != endings.end() && it->first == key; ++it) {
        const auto id = it->second;
        const auto& example = examples()[id];
        if (example.language != 2 && example.language != (english ? 1 : 0)) continue;
        const auto row = id + 1;
        const auto& sentence = index.rows[id].text;
        const auto& offsets = index.rows[id].offsets;
  for(size_t token=0;token<example.units.size();++token){
   // Use no more than three preceding units plus a partial current unit.
   for(size_t startToken=token>3?token-3:0;startToken<=token;++startToken){
    size_t start=offsets[startToken];
    for(size_t end=offsets[token]+1;end<=offsets[token+1]&&end<sentence.size();++end){
     size_t count=end-start;if(count>line.size()||count<2)continue;
     auto typed=line.substr(line.size()-count);if(!boundary(line,line.size()-count)||!equalFold(typed,std::u16string_view(sentence).substr(start,count)))continue;
     // A generic suffix must not preempt corpus context. At the end of a
     // new clause, accept only a complete prefix of an English example
     // with at least three finished word units. Keep short and partial
     // matches, mixed examples and interior carets on the whole-line rule.
     if (english) {
         if (startToken != 0) continue;
         if (count != line.size() &&
             (example.language != 1 || !after.empty() || token < 2 ||
              end != offsets[token + 1] || typed.back() != u' ' ||
              count != trailingEnglishClause(line).size())) continue;
     }
     // A completed English word without a typed separating space is not a
     // next-word trigger. Punctuation-only continuation is also suppressed.
     char16_t next=sentence[end];if(next==u' '||separator(next)||(!letter(next)&&!han(next)))continue;
     bool partial=letter(sentence[end-1])&&letter(next);
     size_t partialStart=end;while(partialStart>start&&letter(sentence[partialStart-1]))--partialStart;
     if(partial&&end-partialStart<2)continue;
     // Require at least two Han characters for Chinese context; one ambiguous
     // character is not enough to manufacture a continuation.
     size_t hans=0;for(auto c:typed)hans+=han(c);if(!english&&example.language==0&&hans<2)continue;
     bestMatched=std::max(bestMatched,count);
     if(matched)*matched=true;
     std::u16string full=sentence.substr(end),word=sentence.substr(end,offsets[token+1]-end);
     if(word.empty()&&token+1<example.units.size())word=example.units[token+1];
     // At a unit boundary the next unit, not an empty prior-unit tail, is the word.
     if(end==offsets[token+1]&&token+1<example.units.size())word=example.units[token+1];
     while(!word.empty()&&word.back()==u' ')word.pop_back();
     bool upper=true;size_t letters=0;auto caseTyped=typed;while(!caseTyped.empty()&&caseTyped.back()==u' ')caseTyped.remove_suffix(1);
     size_t at=caseTyped.size();while(at&&letter(caseTyped[at-1]))--at;for(auto c:caseTyped.substr(at)){if(c>=u'a'&&c<=u'z')upper=false;letters+=letter(c);}
     if(upper&&letters>=2){for(auto& c:word)if(c>=u'a'&&c<=u'z')c-=32;for(auto& c:full)if(c>=u'a'&&c<=u'z')c-=32;}
     // A longer choice must not reintroduce a first unit already on the right.
     if (!word.empty() && duplicate(word, after, english && partial)) continue;
     if (!word.empty() && word.size() <= 64) out.push_back({word, row, count, false});
     keepMissingUnits(full, end, offsets, after);
     // Keep the host's punctuation untouched. Adjust only the proposed insertion.
     if (!full.empty() && std::u16string_view(u".!?。！？").find(full.back()) != std::u16string_view::npos &&
         punctuationAtCaret(after)) full.pop_back();
     if (!full.empty() && full != word && full.size() <= 128 && !duplicate(full, after))
         out.push_back({full, row, count, true});
    }
   }
  }
 }
 std::stable_sort(out.begin(),out.end(),[](const Result& a,const Result& b){if(a.matched!=b.matched)return a.matched>b.matched;if(a.row!=b.row)return a.row<b.row;return a.sentence<b.sentence;});
 std::vector<Result> unique;for(auto& value:out){if(value.matched<bestMatched)continue;if(std::none_of(unique.begin(),unique.end(),[&](const Result& old){return equalFold(old.suffix,value.suffix);}))unique.push_back(std::move(value));if(unique.size()==limit)break;}return unique;
}
}
