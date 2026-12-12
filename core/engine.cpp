#include "engine.h"
#include "pinyin_composition.h"
#include "pinyin_context.h"
#include "mixed_composition.h"
#include "local_predictions.h"
#include "context_predictions.h"
#include "numeric_suffix.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <set>
#include <cctype>
#include <limits>
#include <filesystem>
#include <stdexcept>
#include <queue>
#include <iterator>
#include <unordered_set>

namespace wangshu {
static std::vector<std::string> fields(const std::string& line){std::vector<std::string> f;size_t start=0;while(start<line.size()){size_t end=line.find('\t',start);if(end==std::string::npos){f.push_back(line.substr(start));break;}f.push_back(line.substr(start,end-start));start=end+1;}return f;}
static bool better(const Candidate& a,const Candidate& b){if(a.score!=b.score)return a.score>b.score;return a.text<b.text;}
static int clampScore(int64_t score){return static_cast<int>(std::clamp(score,static_cast<int64_t>(std::numeric_limits<int>::min()),static_cast<int64_t>(std::numeric_limits<int>::max())));}
static void trim(std::vector<Candidate>& out,size_t n){if(out.size()<2){if(out.size()>n)out.resize(n);return;}std::sort(out.begin(),out.end(),better);std::set<std::string> seen;out.erase(std::remove_if(out.begin(),out.end(),[&](const Candidate& c){return !seen.insert(c.text).second;}),out.end());if(out.size()>n)out.resize(n);}
static constexpr size_t maxCompletionWordLength=6;
static constexpr size_t maxCompletionMatches=1024;

std::vector<Engine::CompletionWord> Engine::completionWords(
        const std::map<std::string,std::vector<Candidate>>& dictionary){
    std::vector<CompletionWord> words;
    for(const auto& entry:dictionary){
        for(const auto& candidate:entry.second){
            auto text=utf16(candidate.text);
            if(text.size()>=2&&text.size()<=maxCompletionWordLength&&
                    std::all_of(text.begin(),text.end(),local_prediction::han)){
                words.push_back({std::move(text),candidate.score});
            }
        }
    }
    std::sort(words.begin(),words.end(),[](const CompletionWord& a,const CompletionWord& b){
        if(a.text!=b.text)return a.text<b.text;
        return a.score>b.score;
    });
    words.erase(std::unique(words.begin(),words.end(),[](const CompletionWord& a,const CompletionWord& b){
        return a.text==b.text;
    }),words.end());
    return words;
}

std::vector<Candidate> Engine::completeChinese(
        std::u16string_view line,std::u16string_view after,size_t limit,size_t minimumPrefix) const{
    size_t length=0;
    while(length<line.size()&&length<maxCompletionWordLength-1&&
            local_prediction::han(line[line.size()-length-1]))++length;
    if(length<2||!chineseCompletions_)return {};
    auto& index=*chineseCompletions_;
    // Build once in the prediction caller. Ordinary lookup never waits for this index.
    std::call_once(index.initialized,[&]{
        try{
            index.words=completionWords(words_);
        }catch(const std::bad_alloc&){
            // Completion is optional. Preserve the base dictionary for this session.
        }
    });
    while(!after.empty()&&local_prediction::separator(after.front()))after.remove_prefix(1);
    for(;length>=minimumPrefix;--length){
        const auto prefix=line.substr(line.size()-length);
        auto word=std::lower_bound(index.words.begin(),index.words.end(),prefix,
                [](const CompletionWord& entry,std::u16string_view key){return std::u16string_view(entry.text)<key;});
        std::vector<Candidate> candidates;
        size_t matches=0;
        for(;word!=index.words.end()&&std::u16string_view(word->text).substr(0,length)==prefix;++word){
            if(word->text.size()==length)continue;
            // Avoid returning a lexicographically truncated ranking for a dense prefix.
            if(++matches>maxCompletionMatches)return {};
            const auto suffix=std::u16string_view(word->text).substr(length);
            if(!local_prediction::duplicate(suffix,after))
                candidates.push_back({utf8(std::u16string(suffix)),"词典补全",word->score});
        }
        if(matches>0){
            trim(candidates,limit);
            return candidates;
        }
    }
    return {};
}
// Merge the best Cartesian products without materializing beam^2 candidates.
// Both inputs are sorted by trim(); each fixed-prefix row stays sorted.
static void composeBest(const std::vector<Candidate>& prefixes,const std::vector<Candidate>& suffixes,
                        std::vector<Candidate>& destination,const std::string& annotation){
    struct Pair {size_t prefix,suffix;Candidate value;};
    auto compare=[](const Pair& a,const Pair& b){return better(b.value,a.value);};
    std::priority_queue<Pair,std::vector<Pair>,decltype(compare)> queue(compare);
    auto push=[&](size_t a,size_t b){
        while(b<suffixes.size()&&prefixes[a].text.size()+suffixes[b].text.size()>512)++b;
        if(b<suffixes.size())queue.push({a,b,{prefixes[a].text+suffixes[b].text,annotation,
            clampScore(static_cast<int64_t>(prefixes[a].score)+suffixes[b].score)}});
    };
    if(suffixes.empty())return;
    for(size_t a=0;a<prefixes.size();++a)push(a,0);
    std::set<std::string> seen;
    while(!queue.empty()&&seen.size()<pinyin::kBeamWidth){
        auto pair=queue.top();queue.pop();
        if(seen.insert(pair.value.text).second)destination.push_back(std::move(pair.value));
        if(pair.suffix+1<suffixes.size())push(pair.prefix,pair.suffix+1);
    }
    trim(destination,pinyin::kBeamWidth);
}
// Every full-spelling path to a given offset has the same annotation.
// Rank lightweight references first. Once the beam is full, lower scores
// cannot enter it, but equal scores must still compete in byte order.
struct FullSpellingPath {
    const std::string* prefix;
    const std::string* suffix;
    int score;
};

static void selectFullSpellings(std::vector<FullSpellingPath>& paths,
                                std::vector<Candidate>& destination,
                                const std::string& key, bool finalOffset) {
    for (const auto& old : destination)
        paths.push_back({&old.text, nullptr, old.score});
    std::sort(paths.begin(), paths.end(), [](const auto& a, const auto& b) {
        return a.score > b.score;
    });
    std::vector<Candidate> selected;
    // Keep references to selected texts stable throughout deduplication.
    selected.reserve(paths.size());
    {
        std::unordered_set<std::string_view> seen;
        seen.reserve(std::min(paths.size(), pinyin::kBeamWidth));
        for (const auto& path : paths) {
            if (selected.size() >= pinyin::kBeamWidth && path.score < selected.back().score)
                break;
            std::string text;
            text.reserve(path.prefix->size() + (path.suffix ? path.suffix->size() : 0));
            text += *path.prefix;
            if (path.suffix) text += *path.suffix;
            selected.push_back({std::move(text), {}, path.score});
            if (!seen.insert(selected.back().text).second) selected.pop_back();
        }
    }
    std::sort(selected.begin(), selected.end(), better);
    if (selected.size() > pinyin::kBeamWidth) selected.resize(pinyin::kBeamWidth);
    if (finalOffset)
        for (auto& candidate : selected) candidate.annotation = key;
    destination.assign(std::make_move_iterator(selected.begin()),
                       std::make_move_iterator(selected.end()));
}

bool Engine::load(const std::string& directory){
    auto path=std::filesystem::u8path(directory);
    std::ifstream dictionary(path/"pinyin.tsv"),symbols(path/"symbols.tsv");if(!dictionary||!symbols)return false;
    std::map<std::string,std::vector<Candidate>> loaded;std::vector<Symbol> signs;size_t count=0;std::string line;
    auto previous=loaded.end();
    while(std::getline(dictionary,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back(); // Accept Windows CRLF without treating CR as part of a score.
        if(line.empty()||line[0]=='#')continue;
        auto f=fields(line);if(f.size()<3||f[0].size()>80||f[1].size()>300)continue;
        const std::string& value=f[2];size_t digit=(value.size()>0&&(value[0]=='+'||value[0]=='-'))?1:0;
        if(digit==value.size()||!std::all_of(value.begin()+static_cast<std::ptrdiff_t>(digit),value.end(),[](char c){return c>='0'&&c<='9';}))continue;
        int score=0;try{size_t parsed=0;score=std::stoi(value,&parsed);if(parsed!=value.size())continue;}catch(const std::invalid_argument&){continue;}catch(const std::out_of_range&){continue;}
        // Generated files are sorted. Hint insertion avoids a tree search for every word;
        // an edited/unsorted file still follows std::map's correct fallback path.
        if(previous==loaded.end()||previous->first!=f[0])previous=loaded.emplace_hint(loaded.end(),f[0],std::vector<Candidate>{});
        previous->second.push_back({f[1],f[0],score});count++;
    }
    while(std::getline(symbols,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();if(line.empty()||line[0]=='#')continue;auto f=fields(line);if(f.size()>=3)signs.push_back({f[0],f[1],f[2],f.size()>3?f[3]:""});}
    if(count<10||signs.empty())return false;
    for(auto& item:loaded)trim(item.second,2000);
    auto syllables=pinyin::syllables(loaded);
    auto completions=std::make_shared<CompletionIndex>();
    words_=std::move(loaded);
    symbols_=std::move(signs);
    pinyinSyllables_=std::move(syllables);
    chineseCompletions_=std::move(completions);
    entryCount_=count;
    return true;
}
std::vector<Candidate> Engine::lookup(const std::string& raw,size_t limit,size_t page) const{
    return lookupImpl(raw, limit, page, true);
}

// A concatenated key may hide a shifted syllable boundary: ban/ge/ren
// and bang/e/ren spell the same letters. Keep ambiguous paths until we
// know whether at least one matches both the typed keys and the word.
enum class ReadingMatch { Unknown, Conflict, Aligned };

static ReadingMatch mixedReading(const Candidate& word, size_t start, size_t stop,
        const std::vector<std::vector<pinyin::Spelling>>& choices,
        const std::map<std::string, std::vector<Candidate>>& dictionary) {
    // An unmatched path can still prove the word has a complete known
    // reading. Missing single-character evidence must not veto a word.
    using Position = std::pair<size_t, size_t>; // dictionary and input byte offsets
    const auto& key = word.annotation;
    if (word.text.size() <= 4 && pinyin::hasHanCount(utf16(word.text), 1) &&
        pinyin::syllableShape(key)) {
        const auto& options = choices[start];
        return std::any_of(options.begin(), options.end(), [&](const auto& option) {
            return option.consumed == stop - start && option.text == key;
        }) ? ReadingMatch::Aligned : ReadingMatch::Conflict;
    }
    std::set<Position> active{{0, start}}, next;
    for (size_t begin = 0; begin < word.text.size();) {
        size_t end = begin + 1;
        while (end < word.text.size() && (word.text[end] & 0xc0) == 0x80) ++end;
        const auto character = std::string_view(word.text).substr(begin, end - begin);
        next.clear();
        for (auto [expanded, typed] : active) {
            if (expanded == key.size()) continue;
            // The last character must consume all remaining dictionary letters.
            const size_t first = end == word.text.size() ? key.size() - expanded : 1;
            const size_t limit = key.size() - expanded - (end != word.text.size());
            for (size_t n = first; n <= 6 && n <= limit; ++n) {
                const auto syllable = key.substr(expanded, n);
                if (!pinyin::syllableShape(syllable)) continue;
                const auto it = dictionary.find(syllable);
                if (it == dictionary.end() ||
                    std::none_of(it->second.begin(), it->second.end(),
                        [&](const Candidate& entry) { return entry.text == character; }))
                    continue;
                bool matched = false;
                if (typed < stop) {
                    for (const auto& reading : choices[typed]) {
                        if (reading.consumed <= stop - typed && reading.text == syllable) {
                            next.emplace(expanded + n, typed + reading.consumed);
                            matched = true;
                        }
                    }
                }
                if (!matched) next.emplace(expanded + n, std::string::npos);
            }
        }
        if (next.empty()) return ReadingMatch::Unknown;
        active.swap(next);
        begin = end;
    }
    if (active.count({key.size(), stop})) return ReadingMatch::Aligned;
    for (const auto& pos : active)
        if (pos.first == key.size()) return ReadingMatch::Conflict;
    return ReadingMatch::Unknown;
}

std::vector<Candidate> Engine::lookupImpl(const std::string& raw, size_t limit, size_t page,
                                          bool allowCompletion) const {
    if(raw.empty()||raw.size()>128||limit==0||limit>50||page>100)return {};
    if(raw.find('`')!=std::string::npos){
        std::vector<mixed::Segment> segments;if(!mixed::parse(raw,segments))return {};
        std::vector<Candidate> beam{{"","中英分段",0}};
        for(const auto& segment:segments){
            std::vector<Candidate> part;
            if (segment.literal) part.push_back({segment.text, "原文英段", 0});
            else part = lookupImpl(segment.text, 3, 0, false);
            if(part.empty())return {};
            std::vector<Candidate> next;for(const auto& prefix:beam)for(const auto& suffix:part){
                if(prefix.text.size()+suffix.text.size()>512)continue;
                next.push_back({prefix.text+suffix.text,"中英分段 · 原文保留",clampScore(static_cast<int64_t>(prefix.score)+suffix.score)});
            }
            trim(next,36);beam=std::move(next);if(beam.empty())return {};
        }
        size_t begin=page*limit;if(begin>=beam.size())return {};size_t end=std::min(beam.size(),begin+limit);
        return {beam.begin()+static_cast<std::ptrdiff_t>(begin),beam.begin()+static_cast<std::ptrdiff_t>(end)};
    }
    std::vector<Candidate> out, mixedWords;size_t needed=(page+1)*limit;
    if(raw[0]=='\\'){
        std::string alias=raw.substr(1);
        for(const auto& s:symbols_)if(s.alias==alias)out.push_back({s.text,"\\"+s.alias,2000000});else if(s.alias.compare(0,alias.size(),alias)==0)out.push_back({s.text,"\\"+s.alias,1000000-static_cast<int>(s.alias.size())});
    }else{
        std::string key;for(unsigned char c:raw){if(c=='\'')continue;if(c<'A'||(c>'Z'&&c<'a')||c>'z')return {};key+=static_cast<char>(std::tolower(c));}
        // A separator without letters is not a query and must not match every prefix.
        if(key.empty())return {};
        auto exact=words_.find(key);
        if (exact != words_.end()) {
            out = exact->second;
            if (out.size() < 9) pinyin::appendCommonReadings(key, out, mixedWords);
            // A complete spelling can also be one letter short of another word.
            // Keep exact and common readings ahead of completions. Never expand
            // explicit mixed segments, whose scores are combined across words.
            const size_t occupied = out.size() + mixedWords.size();
            if (allowCompletion && key.size() >= 4 && occupied < 9 && needed > occupied) {
                std::vector<Candidate> extra;
                std::string longer = key + 'a';
                for (char last = 'a'; last <= 'z'; ++last) {
                    longer.back() = last;
                    const auto found = words_.find(longer);
                    if (found == words_.end() || found->second.empty()) continue;
                    const auto& word = found->second.front();
                    const auto text = utf16(word.text);
                    if (!pinyin::hasHanCount(text, 2) && !pinyin::hasHanCount(text, 3) &&
                        !pinyin::hasHanCount(text, 4)) continue;
                    const auto same = [&](const Candidate& c) { return c.text == word.text; };
                    if (std::none_of(out.begin(), out.end(), same) &&
                        std::none_of(mixedWords.begin(), mixedWords.end(), same))
                        extra.push_back(word);
                }
                trim(extra, std::min<size_t>(3, 9 - occupied));
                mixedWords.insert(mixedWords.end(), extra.begin(), extra.end());
            }
        }
        else {
            // Offer prefix completions before enough letters exist for a whole syllable.
            size_t scanned=0;
            for(auto it=words_.lower_bound(key);it!=words_.end()&&it->first.compare(0,key.size(),key)==0&&scanned<5000;++it,++scanned)
                for(size_t i=0;i<std::min<size_t>(3,it->second.size());i++){auto c=it->second[i];c.score=clampScore(static_cast<int64_t>(c.score)-static_cast<int64_t>(it->first.size()-key.size())*40);out.push_back(c);}
            // Beam segmentation handles full phrases without requiring a pre-existing exact entry.
            if(key.size()>=2){
                constexpr size_t maxFullSpellingWords = 6;
                struct FullSpellingWord {
                    char16_t first = 0;
                    int internalBonus = 0;
                };
                std::vector<FullSpellingPath> paths;
                size_t abbreviatedTail = 0;
                bool ordinaryEnding = false;
                std::vector<std::vector<Candidate>> dp(key.size()+1);dp[0].push_back({"","",0});
                for(size_t i=0;i<key.size();i++)if(!dp[i].empty())for(size_t len=1;len<=24&&i+len<=key.size();len++){
                    auto it=words_.find(key.substr(i,len));if(it==words_.end())continue;
                    if (i + len == key.size() && allowCompletion &&
                        key.size() <= pinyin::kMaxAbbreviatedLetters) {
                        // Some syllabic interjections and unknown readings are also
                        // valid initials. An ordinary ending or erhua takes priority.
                        if (len <= 3 && it->first != "r" &&
                            it->first.find_first_not_of("bpmfdtnlgkhjqxrzcswy") == std::string::npos)
                            abbreviatedTail = std::max(abbreviatedTail, len);
                        else
                            ordinaryEnding = true;
                    }
                    const auto count = std::min(maxFullSpellingWords, it->second.size());
                    std::array<FullSpellingWord,maxFullSpellingWords> context{};
                    for (size_t k = 0; k < count; ++k) {
                        const auto text = utf16(it->second[k].text);
                        if (text.empty()) continue;
                        context[k].first = text.front();
                        for (size_t j = 1; j < text.size(); ++j)
                            context[k].internalBonus += pinyin::adjacentCharacterBonus(text[j-1], text[j]);
                    }
                    paths.clear();
                    paths.reserve(dp[i+len].size() + dp[i].size() * count);
                    for (const auto& prefix : dp[i]) {
                        const auto text = utf16(prefix.text);
                        for (size_t k = 0; k < count; ++k) {
                            const auto& word = it->second[k];
                            if (prefix.text.size() + word.text.size() > 512) continue;
                            const int boundary = text.empty() || context[k].first == 0 ? 0 :
                                pinyin::adjacentCharacterBonus(text.back(), context[k].first);
                            const int score = clampScore(static_cast<int64_t>(prefix.score) +
                                word.score/100 - pinyin::kLexicalNormalizer +
                                static_cast<int64_t>(len*len*20) + boundary + context[k].internalBonus);
                            paths.push_back({&prefix.text, &word.text, score});
                        }
                    }
                    selectFullSpellings(paths, dp[i+len], key, i + len == key.size());
                }
                // A vowel-less reading such as m or hm would otherwise prevent
                // the abbreviation pass altogether. Reuse the best full prefix
                // and search only the final initials for a single dictionary word.
                if (abbreviatedTail && !ordinaryEnding && !dp.back().empty() &&
                    key.find_first_of("aeiouv") != std::string::npos) {
                    const size_t split = key.size() - abbreviatedTail;
                    const auto& prefix = dp[split].front();
                    std::vector<std::vector<pinyin::Spelling>> choices(key.size());
                    for (size_t i = split; i < key.size(); ++i)
                        choices[i] = pinyin::spellings(key, i, pinyinSyllables_);
                    size_t budget = pinyin::kMaxExpandedStates;
                    const auto matches = pinyin::abbreviatedWords(key, split, words_, choices, budget, true);
                    const auto left = utf16(prefix.text);
                    std::vector<Candidate> alternatives;
                    for (const auto& match : matches) {
                        if (match.end != key.size() || !match.omitted) continue;
                        const auto& words = *match.words;
                        for (size_t i = 0; i < std::min<size_t>(3, words.size()); ++i) {
                            const auto& word = words[i];
                            if (prefix.text.size() + word.text.size() > 512) continue;
                            const auto right = utf16(word.text);
                            if (!pinyin::hasHanCount(right, match.initialCount)) continue;
                            if (mixedReading(word, split, key.size(), choices, words_) == ReadingMatch::Conflict)
                                continue;
                            const int boundary = left.empty() || right.empty() ? 0 :
                                pinyin::adjacentCharacterBonus(left.back(), right.front());
                            const int score = clampScore(static_cast<int64_t>(prefix.score) +
                                word.score / 100 - pinyin::kLexicalNormalizer + boundary +
                                static_cast<int64_t>(abbreviatedTail * abbreviatedTail * 20));
                            alternatives.push_back({prefix.text + word.text, key + " · 简拼", score});
                        }
                    }
                    // Limit additions independently of the requested page width.
                    trim(alternatives, 9);
                    dp.back().insert(dp.back().end(), alternatives.begin(), alternatives.end());
                    trim(dp.back(), pinyin::kBeamWidth);
                }
                // Literal completions keep their original positions. Only fill a sparse
                // list when full spelling cannot already explain the entire input.
                if (dp.back().empty() && !out.empty() && key.size() >= 4 &&
                    key.size() <= pinyin::kMaxAbbreviatedLetters) {
                    std::set<std::string_view> literal;
                    for (const auto& word : out) {
                        literal.insert(word.text);
                        if (literal.size() >= 9) break;
                    }
                    if (literal.size() < 9) {
                        std::vector<std::vector<pinyin::Spelling>> choices(key.size());
                        for (size_t i = 0; i < key.size(); ++i)
                            choices[i] = pinyin::spellings(key, i, pinyinSyllables_);
                        size_t budget = pinyin::kMaxExpandedStates;
                        auto matches = pinyin::abbreviatedWords(key, 0, words_, choices, budget, true);
                        for (const auto& match : matches) {
                            if (match.end != key.size() || match.initialCount < 3 || !match.omitted) continue;
                            for (const auto& word : *match.words) {
                                if (!literal.count(word.text) && pinyin::hasHanCount(utf16(word.text), match.initialCount) &&
                                    (!allowCompletion || mixedReading(word, 0, key.size(), choices, words_) != ReadingMatch::Conflict))
                                    mixedWords.push_back({word.text, key + " · 简拼", word.score});
                            }
                        }
                        trim(mixedWords, pinyin::kBeamWidth);
                    }
                }
                // Only fall back to initial/full-spelling composition if the full
                // spelling has neither prefix completions nor a complete segmentation.
                // Preserve existing prefix ordering and avoid extra search while the
                // user is still typing a normal word. Exact lookups stay on their fast path.
                if(dp.back().empty()&&out.empty()&&key.size()<=pinyin::kMaxAbbreviatedLetters) {
                    const bool pureInitials=key.size()>=3&&
                        key.find_first_not_of("bpmfdtnlgkhjqxrzcswy")==std::string::npos;
                    std::vector<std::vector<pinyin::Spelling>> choices(key.size());
                    for(size_t i=0;i<key.size();++i)choices[i]=pinyin::spellings(key,i,pinyinSyllables_);
                    std::vector<std::vector<Candidate>> abbreviated(key.size()+1);
                    abbreviated[0].push_back({"","",0});
                    const bool rankMixed = allowCompletion && !pureInitials && key.size() >= 4;
                    std::set<std::string_view> completeWords;
                    size_t budget=pinyin::kMaxExpandedStates;
                    for(size_t i=0;i<key.size()&&budget;++i)if(!abbreviated[i].empty()) {
                        // Count syllables for a mixed full / abbreviated word too.
                        // Keep fuzzy variants and explicit language segments unchanged.
                        const bool trackWord = i == 0 && (pureInitials || rankMixed);
                        auto matches=pinyin::abbreviatedWords(key,i,words_,choices,budget,trackWord);
                        std::vector<std::vector<Candidate>> parts(key.size()+1);
                        for(const auto& match:matches) {
                            for(size_t k=0;k<std::min<size_t>(3,match.words->size());++k) {
                                const auto& word=(*match.words)[k];
                                int score=clampScore(static_cast<int64_t>(word.score)/100-pinyin::kLexicalNormalizer+
                                    static_cast<int64_t>(match.letters*match.letters*20)-static_cast<int64_t>(match.omitted*pinyin::kOmittedLetterCost));
                                ReadingMatch reading = ReadingMatch::Unknown;
                                if (allowCompletion && !pureInitials && match.omitted) {
                                    reading = mixedReading(word, i, match.end, choices, words_);
                                    if (reading == ReadingMatch::Conflict) continue;
                                }
                                if(match.initialCount >= 3 && match.end == key.size()) {
                                    const auto text=utf16(word.text);
                                    // Only a verified mixed reading earns the full word score.
                                    // Conventional all-initial queries keep their original ranking.
                                    if (pinyin::hasHanCount(text, match.initialCount)) {
                                        if (!rankMixed || reading == ReadingMatch::Aligned)
                                            score = word.score / 100;
                                        // A dictionary word with uncertain boundaries should
                                        // not collect a composition bonus instead.
                                        if (rankMixed) completeWords.insert(word.text);
                                    }
                                }
                                parts[match.end].push_back({word.text,"",score});
                            }
                        }
                        for(size_t end=i+1;end<=key.size();++end)if(!parts[end].empty()) {
                            trim(parts[end],pinyin::kBeamWidth);
                            composeBest(abbreviated[i],parts[end],abbreviated[end],key+" · 简拼");
                        }
                    }
                    // Rank only the final bounded beam, so inter-word context never
                    // alters the monotonic scores used by composeBest. Averaging the
                    // adjacent pairs avoids rewarding a longer, less likely split.
                    if (rankMixed) {
                        for (auto& candidate : abbreviated.back()) {
                            // A pair's frequency is weaker evidence than an entire
                            // word. Keep direct word scores on their lexical scale.
                            if (completeWords.count(candidate.text)) continue;
                            const auto text = utf16(candidate.text);
                            if (text.size() < 2 || !pinyin::hasHanCount(text, text.size())) continue;
                            int64_t bonus = 0;
                            for (size_t j = 1; j < text.size(); ++j)
                                bonus += pinyin::adjacentCharacterBonus(text[j - 1], text[j]);
                            const int64_t pairs = static_cast<int64_t>(text.size() - 1);
                            candidate.score = clampScore(static_cast<int64_t>(candidate.score) + bonus / pairs);
                        }
                        std::sort(abbreviated.back().begin(), abbreviated.back().end(), better);
                    }
                    dp.back()=std::move(abbreviated.back());
                }
                for(auto c:dp.back()){c.score=clampScore(static_cast<int64_t>(c.score)+1500000);out.push_back(c);}
            }
        }
    }
    trim(out,needed);
    // Separate tiers preserve literal order even when scores saturate at INT_MIN.
    if (!mixedWords.empty() && out.size() < needed) {
        int score = out.back().score;
        for (auto& word : mixedWords) {
            score = clampScore(static_cast<int64_t>(score) - 1);
            word.score = score;
            out.push_back(std::move(word));
            if (out.size() == needed) break;
        }
    }
    size_t begin=page*limit;if(begin>=out.size())return {};return {out.begin()+static_cast<std::ptrdiff_t>(begin),out.end()};
}
std::vector<Candidate> Engine::predict(const std::string& before,const std::string& after,bool english,
                                       size_t limit,bool numericPanel) const{
    if(before.size()>131072||after.size()>131072||!limit||limit>8)return {};
    auto left=utf16(before),right=utf16(after);
    // Reject malformed input instead of predicting from replacement characters.
    if(utf8(left)!=before||utf8(right)!=after)return {};
    if(numericPanel){
        auto suffix=numeric_suffix::suggest(left,right);
        if(!suffix.empty())return {{utf8(std::u16string(suffix)),"数字续写",0}};
    }
    const auto line=local_prediction::eligibleLine(left,right,limit);
    if(line.empty())return {};
    bool matchedExample=false;
    std::vector<Candidate> out;for(const auto& value:local_prediction::suggest(left,right,english,limit,&matchedExample))
        out.push_back({utf8(value.suffix),"本地例句 #"+std::to_string(value.row)+(value.sentence?" · 整句":" · 下一词"),static_cast<int>(value.matched)});
    if(!out.empty()||matchedExample)return out;
    auto context=english?context_prediction::english(line,right,limit):context_prediction::chinese(line,right,limit);
    for(const auto& value:context)
        out.push_back({utf8(value.suffix),value.partial?"语料补全":"语料下一词",value.count});
    if(out.empty()&&!english)return completeChinese(line,right,limit);
    return out;
}

std::vector<Candidate> Engine::predictForDisplay(const std::string& before,const std::string& after,
                                                bool english,bool numericPanel) const{
    constexpr size_t laneLimit=4;
    auto baseline=predict(before,after,english,laneLimit,numericPanel);
    // Preserve the existing example, English, numeric and suppressed-result
    // routes. They must not silently acquire a different interpretation.
    if(english||numericPanel||baseline.empty())return baseline;
    auto isCompletion=[](const Candidate& c){
        return c.annotation=="语料补全"||c.annotation=="词典补全";
    };
    if(!std::all_of(baseline.begin(),baseline.end(),[&](const Candidate& c){
        return isCompletion(c)||c.annotation=="语料下一词";
    }))return baseline;

    const auto left=utf16(before), right=utf16(after);
    const auto line=local_prediction::eligibleLine(left,right,laneLimit);
    if(line.empty())return baseline;
    std::vector<Candidate> completions,nextWords;
    std::set<std::string> seen;
    auto add=[&](std::vector<Candidate>& lane,Candidate value){
        if(lane.size()<laneLimit&&seen.insert(value.text).second)
            lane.push_back(std::move(value));
    };
    // Preserve every original choice and its origin before adding alternatives.
    for(const auto& value:baseline)add(isCompletion(value)?completions:nextWords,value);
    using Group=context_prediction::ChineseGroup;
    for(auto group:{Group::Completion,Group::NextWord}){
        auto& lane=group==Group::Completion?completions:nextWords;
        if(lane.size()==laneLimit)continue;
        for(const auto& value:context_prediction::chinese(line,right,laneLimit,group))
            add(lane,{utf8(value.suffix),value.partial?"语料补全":"语料下一词",value.count});
    }
    if(completions.empty()){
        // A new completion lane needs more than an ambiguous final Han
        // character. Keep the existing dictionary-only fallback unchanged
        // for legacy queries, but do not inject weak one-character matches
        // into an already meaningful next-word list.
        for(auto& value:completeChinese(line,right,laneLimit,2))add(completions,std::move(value));
    }
    if(completions.empty()||nextWords.empty())return baseline;
    // Both types are visible in one candidate flow without sacrificing the
    // original first item or removing any of the original completion choices.
    auto& first=isCompletion(baseline.front())?completions:nextWords;
    auto& second=isCompletion(baseline.front())?nextWords:completions;
    std::vector<Candidate> display;
    display.reserve(first.size()+second.size());
    for(size_t i=0;i<laneLimit;++i){
        if(i<first.size())display.push_back(std::move(first[i]));
        if(i<second.size())display.push_back(std::move(second[i]));
    }
    return display;
}
std::vector<Symbol> Engine::symbols(const std::string& category) const{std::vector<Symbol> out;for(const auto& s:symbols_)if(category.empty()||s.category==category)out.push_back(s);return out;}
std::string Engine::punctuation(char c,bool chinese)const{if(!chinese)return std::string(1,c);const std::map<char,std::string> names={{',',"comma"},{'.',"period"},{'?',"question"},{'!',"exclamation"},{';',"semicolon"},{':',"colon"}};auto it=names.find(c);if(it!=names.end())for(const auto& s:symbols_)if(s.alias==it->second)return s.text;return std::string(1,c);}
// A short fraction may be embedded in a longer numerator or denominator.
// Match complete UTF-8 tokens at the boundary without decoding the whole transcript.
static bool numeralEdge(std::string_view text, bool atEnd) {
    static constexpr std::string_view tokens[] = {
        "0","1","2","3","4","5","6","7","8","9","０","１","２","３","４","５","６","７","８","９",
        "零","〇","一","二","两","兩","三","四","五","六","七","八","九","十","百","千","万","萬","亿","億","兆","分之"
    };
    for (auto token : tokens) {
        if (text.size() < token.size()) continue;
        const auto start = atEnd ? text.size() - token.size() : 0;
        if (text.substr(start, token.size()) == token) return true;
    }
    return false;
}

static bool extendsFraction(std::string_view before, std::string_view after) {
    if (numeralEdge(before, true) || numeralEdge(after, false)) return true;
    for (std::string_view point : {"点", "點", ".", "．"}) {
        if (after.substr(0, point.size()) == point && numeralEdge(after.substr(point.size()), false)) return true;
        if (before.size() >= point.size() && before.substr(before.size()-point.size()) == point &&
            numeralEdge(before.substr(0, before.size()-point.size()), true)) return true;
    }
    return false;
}

std::string Engine::voiceMath(const std::string& input) const{
    if(input.size()>100000)return input;
    std::vector<std::pair<std::string,std::string>> substitutions;
    for(const auto& s:symbols_)if(!s.spoken.empty()){std::istringstream in(s.spoken);std::string phrase;while(std::getline(in,phrase,'|'))if(!phrase.empty())substitutions.push_back({phrase,s.text});}
    std::sort(substitutions.begin(),substitutions.end(),[](const auto& a,const auto& b){return a.first.size()>b.first.size();});std::string out=input;
    for (const auto& [phrase, symbol] : substitutions) {
        const bool fraction = phrase.find("分之") != std::string::npos;
        size_t at = 0;
        while ((at = out.find(phrase, at)) != std::string::npos) {
            if (fraction) {
                std::string_view text(out);
                if (extendsFraction(text.substr(0, at), text.substr(at + phrase.size()))) {
                    at += phrase.size();
                    continue;
                }
            }
            out.replace(at, phrase.size(), symbol);
            at += symbol.size();
        }
    }
    return out;
}
std::u16string utf16(const std::string& text){
    std::u16string out;for(size_t i=0;i<text.size();){unsigned char b=text[i++];uint32_t c=0;int n=0;if(b<128)c=b;else if((b&0xe0)==0xc0){c=b&31;n=1;}else if((b&0xf0)==0xe0){c=b&15;n=2;}else if((b&0xf8)==0xf0){c=b&7;n=3;}else{out+=u'\ufffd';continue;}bool valid=true;for(int j=0;j<n;j++){if(i>=text.size()||(static_cast<unsigned char>(text[i])&0xc0)!=0x80){valid=false;break;}c=(c<<6)|(static_cast<unsigned char>(text[i++])&63);}if(!valid||c>0x10ffff||(c>=0xd800&&c<=0xdfff)||(n==1&&c<128)||(n==2&&c<2048)||(n==3&&c<65536)){out+=u'\ufffd';continue;}if(c<65536)out+=static_cast<char16_t>(c);else{c-=65536;out+=static_cast<char16_t>(0xd800+(c>>10));out+=static_cast<char16_t>(0xdc00+(c&1023));}}
    return out;
}
std::string utf8(const std::u16string& text){std::string out;for(size_t i=0;i<text.size();i++){uint32_t c=text[i];if(c>=0xd800&&c<=0xdbff&&i+1<text.size()&&text[i+1]>=0xdc00&&text[i+1]<=0xdfff){c=0x10000+((c-0xd800)<<10)+(text[++i]-0xdc00);}else if(c>=0xd800&&c<=0xdfff)c=0xfffd;if(c<128)out+=static_cast<char>(c);else if(c<2048){out+=static_cast<char>(0xc0|(c>>6));out+=static_cast<char>(0x80|(c&63));}else if(c<65536){out+=static_cast<char>(0xe0|(c>>12));out+=static_cast<char>(0x80|((c>>6)&63));out+=static_cast<char>(0x80|(c&63));}else{out+=static_cast<char>(0xf0|(c>>18));out+=static_cast<char>(0x80|((c>>12)&63));out+=static_cast<char>(0x80|((c>>6)&63));out+=static_cast<char>(0x80|(c&63));}}return out;}
}
