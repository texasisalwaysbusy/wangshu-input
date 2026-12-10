#pragma once
#include "engine.h"
#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace wangshu::pinyin {
// Fixed independently of the requested page: paging must never change the search.
constexpr size_t kBeamWidth = 128;
// The shipped unigram table tops out at 2,000,000 (curated common words).
// Normalize each lexical item by that maximum on the /100 score scale;
// otherwise adding frequent individual syllables can outscore a whole word.
constexpr int kLexicalNormalizer = 20000;
// A missing letter carries one log-frequency unit on that same scale. This is
// a deterministic spelling heuristic, not contextual or learned prediction.
constexpr size_t kOmittedLetterCost = 1000;
constexpr size_t kMaxWordLetters = 24;
constexpr size_t kMaxAbbreviatedLetters = 32;
constexpr size_t kMaxExpandedStates = 16384;
using Syllables = std::array<std::vector<std::string>,26>;

inline bool syllableShape(const std::string& key) {
    static const std::set<std::string> finals = {
        "a","ai","an","ang","ao","e","ei","en","eng","er","o","ou","ong",
        "i","ia","ian","iang","iao","ie","in","ing","iong","iu",
        "u","ua","ue","uai","uan","uang","ui","un","uo","v","ve"};
    size_t initial=0;
    if(key.size()>=2&&(key.compare(0,2,"zh")==0||key.compare(0,2,"ch")==0||key.compare(0,2,"sh")==0))initial=2;
    else if(!key.empty()&&std::string("bpmfdtnlgkhjqxrzcswy").find(key[0])!=std::string::npos)initial=1;
    return finals.count(key.substr(initial))!=0;
}
// Count Unicode scalar values. A supplementary ideograph occupies two UTF-16 units.
inline bool hasHanCount(const std::u16string& text, size_t expected) {
    size_t count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        uint32_t c = text[i];
        if (c >= 0xd800 && c <= 0xdbff && i + 1 < text.size() &&
            text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff) {
            c = 0x10000 + ((c - 0xd800) << 10) + (text[++i] - 0xdc00);
        }
        // Unicode 17 unified ideographs and assigned CJK compatibility ideographs.
        const bool han = (c >= 0x3400 && c <= 0x4dbf) || (c >= 0x4e00 && c <= 0x9fff) ||
            (c >= 0xf900 && c <= 0xfa6d) || (c >= 0xfa70 && c <= 0xfad9) ||
            (c >= 0x20000 && c <= 0x2a6df) ||
            (c >= 0x2a700 && c <= 0x2b81d) || (c >= 0x2b820 && c <= 0x2cead) ||
            (c >= 0x2ceb0 && c <= 0x2ebe0) || (c >= 0x2ebf0 && c <= 0x2ee5d) ||
            (c >= 0x2f800 && c <= 0x2fa1d) || (c >= 0x30000 && c <= 0x3134a) ||
            (c >= 0x31350 && c <= 0x33479);
        if (!han || ++count > expected) return false;
    }
    return count == expected;
}

inline Syllables syllables(const std::map<std::string,std::vector<Candidate>>& words) {
    Syllables result;
    // Derive readings from this dictionary, not a test phrase or external corpus.
    // Exclude one-character unit names with multi-syllable readings (e.g. baike).
    for(const auto& item:words) {
        const auto& key=item.first;
        if(key.empty()||key.size()>6||!syllableShape(key)||
           !std::all_of(key.begin(),key.end(),[](char c){return c>='a'&&c<='z';}))continue;
        bool singleHan=false;
        for(const auto& word:item.second) {
            auto text=utf16(word.text);
            if(hasHanCount(text, 1)) {singleHan=true;break;}
        }
        if(singleHan)result[static_cast<size_t>(key[0]-'a')].push_back(key);
    }
    return result;
}
// Reviewed everyday phrases missing from sparse exact readings. Corpus
// adjacency alone cannot disambiguate polyphones (e.g. shui vs shuo).
inline void appendCommonReadings(const std::string& key,
                                 const std::vector<Candidate>& exact,
                                 std::vector<Candidate>& extra) {
    struct Reading { const char* key; const char* text; };
    static constexpr Reading readings[] = {
        {"aini", "爱你"}, {"bawo", "把我"}, {"bini", "比你"}, {"budong", "不懂"},
        {"bugan", "不敢"}, {"butai", "不太"}, {"changde", "长得"}, {"chile", "吃了"},
        {"daole", "到了"}, {"doubu", "都不"}, {"douhen", "都很"}, {"doushi", "都是"},
        {"fangdao", "放到"}, {"fangzai", "放在"}, {"hele", "喝了"}, {"huibang", "会帮"},
        {"huilai", "会来"}, {"jianguo", "见过"}, {"jianta", "见他"}, {"jiaota", "叫他"},
        {"jiuba", "就把"}, {"jiudian", "九点"}, {"jiuhui", "就会"}, {"meiyi", "每一"},
        {"quguo", "去过"}, {"santian", "三天"}, {"shige", "是个"}, {"shiwo", "是我"},
        {"shuoguo", "说过"}, {"songdao", "送到"}, {"weini", "为你"}, {"xiangchi", "想吃"},
        {"xianggen", "想跟"}, {"xianghe", "想和"}, {"xianghe", "想喝"}, {"xiangqu", "想去"},
        {"xiangzuo", "想做"}, {"yiban", "一班"}, {"yibei", "一杯"}, {"yiben", "一本"},
        {"yibu", "一步"}, {"yibu", "一部"}, {"yichang", "一场"}, {"yiduan", "一段"},
        {"yifen", "一份"}, {"yijian", "一件"}, {"yiliang", "一辆"}, {"yimen", "一门"},
        {"yiming", "一名"}, {"yiqian", "一千"}, {"yitai", "一台"}, {"yizhang", "一张"},
        {"yizuo", "一座"}, {"youduo", "有多"}, {"youliang", "有两"}, {"yousi", "有四"},
        {"youwu", "有五"}, {"zaizhe", "在这"}, {"zhuoshang", "桌上"}, {"zhuzai", "住在"},
    };
    const auto first = std::lower_bound(std::begin(readings), std::end(readings), key,
        [](const Reading& entry, const std::string& value) { return entry.key < value; });
    for (auto it = first; it != std::end(readings) && key == it->key; ++it) {
        if (std::none_of(exact.begin(), exact.end(), [&](const Candidate& c) { return c.text == it->text; }))
            extra.push_back({it->text, key});
    }
}

struct Spelling {std::string text;size_t consumed;size_t omitted;};
inline std::vector<Spelling> spellings(const std::string& key,size_t start,const Syllables& syllables) {
    std::vector<Spelling> result;
    for(const auto& syllable:syllables[static_cast<size_t>(key[start]-'a')]) {
        const size_t remaining=key.size()-start;
        std::set<size_t> lengths;
        if(remaining>=syllable.size()&&key.compare(start,syllable.size(),syllable)==0)lengths.insert(syllable.size());
        // Both s and sh (and c/ch, z/zh) are accepted initials. Vowel-leading
        // syllables are not abbreviated internally; their full spelling works.
        if(std::string("bpmfdtnlgkhjqxrzcswy").find(syllable[0])!=std::string::npos) {
            lengths.insert(1);
            if(syllable.size()>2&&syllable[1]=='h'&&remaining>=2&&key[start+1]=='h')lengths.insert(2);
        }
        // An unfinished final syllable is a normal live-composition prefix.
        if(remaining<syllable.size()&&syllable.compare(0,remaining,key,start,remaining)==0)lengths.insert(remaining);
        for(size_t consumed:lengths)result.push_back({syllable,consumed,syllable.size()-consumed});
    }
    // Complete syllables first so a bounded search does not prefer abbreviations.
    std::sort(result.begin(),result.end(),[](const Spelling& a,const Spelling& b){
        if(a.omitted!=b.omitted)return a.omitted<b.omitted;
        if(a.consumed!=b.consumed)return a.consumed>b.consumed;
        return a.text<b.text;
    });
    return result;
}
struct WordMatch {size_t end;const std::vector<Candidate>* words;size_t letters;size_t omitted;size_t initialCount;};
inline std::vector<WordMatch> abbreviatedWords(const std::string& key,size_t start,
        const std::map<std::string,std::vector<Candidate>>& dictionary,
        const std::vector<std::vector<Spelling>>& choices,size_t& budget,bool trackInitials) {
    struct State {std::string prefix;size_t at;size_t omitted;size_t initialCount;};
    std::deque<State> queue{{"",start,0,0}};
    // The same expanded letters can have different syllable divisions.
    // Preserve both when deciding which whole words match the typed initials.
    using MatchKey = std::tuple<std::string,size_t,size_t>;
    std::map<MatchKey,size_t> visited;
    std::map<MatchKey,WordMatch> found;
    while(!queue.empty()&&budget) {
        State state=std::move(queue.front());queue.pop_front();
        if(state.at==key.size())continue;
        for(const auto& spelling:choices[state.at]) {
            if(!budget)break;
            if(state.prefix.size()+spelling.text.size()>kMaxWordLetters)continue;
            auto prefix=state.prefix+spelling.text;
            auto it=dictionary.lower_bound(prefix);
            if(it==dictionary.end()||it->first.compare(0,prefix.size(),prefix)!=0)continue;
            const size_t at=state.at+spelling.consumed,omitted=state.omitted+spelling.omitted;
            const size_t initialCount = trackInitials ? state.initialCount + 1 : 0;
            MatchKey identity{prefix,at,initialCount};
            auto prior=visited.find(identity);
            if(prior!=visited.end()&&prior->second<=omitted)continue;
            visited[identity]=omitted;--budget;
            if(it->first==prefix)found[identity]={at,&it->second,prefix.size(),omitted,initialCount};
            if(at<key.size())queue.push_back({std::move(prefix),at,omitted,initialCount});
        }
    }
    std::vector<WordMatch> result;
    for(const auto& item:found)result.push_back(item.second);
    return result;
}
}
