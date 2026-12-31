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

const Engine::CompletionIndex* Engine::completionIndex() const {
    if (!chineseCompletions_) return nullptr;
    auto& index=*chineseCompletions_;
    // Build once in the prediction caller. Ordinary lookup never waits for this index.
    std::call_once(index.initialized,[&]{
        try{
            index.words=completionWords(words_);
        }catch(const std::bad_alloc&){
            // Completion is optional. Preserve the base dictionary for this session.
        }
    });
    return &index;
}

std::vector<Candidate> Engine::completeChinese(
        std::u16string_view line,std::u16string_view after,size_t limit,size_t minimumPrefix) const{
    size_t length=0;
    while(length<line.size()&&length<maxCompletionWordLength-1&&
            local_prediction::han(line[line.size()-length-1]))++length;
    if (length < 2) return {};
    const auto* table = completionIndex();
    if (!table) return {};
    const auto& index = *table;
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
        // With a single spelling there is no cross-product to constrain.
        // Keep the legacy three in place, including any score ties broken
        // by a literal suffix. Append only other exact dictionary entries.
        if (allowCompletion && beam.size() == 3 && (page + 1) * limit > 3 && segments.size() > 1) {
            auto spelling = std::find_if(segments.begin(), segments.end(),
                [](const auto& segment) { return !segment.literal; });
            if (spelling != segments.end() && std::all_of(spelling + 1, segments.end(),
                    [](const auto& segment) { return segment.literal; })) {
                // parse() already restricted this segment to ASCII letters and apostrophes.
                std::string key;
                for (unsigned char c : spelling->text)
                    if (c != '\'') key += static_cast<char>(std::tolower(c));
                const auto exact = words_.find(key);
                if (exact != words_.end() && exact->second.size() > 3) {
                    std::string left, right;
                    for (auto it = segments.begin(); it != spelling; ++it) left += it->text;
                    for (auto it = spelling + 1; it != segments.end(); ++it) right += it->text;
                    const auto stop = std::min<size_t>(9, exact->second.size());
                    for (size_t i = 3; i < stop; ++i) {
                        const auto& word = exact->second[i];
                        if (left.size() + word.text.size() + right.size() <= 512)
                            beam.push_back({left + word.text + right, "中英分段 · 原文保留", word.score});
                    }
                }
            }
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
// A display query may need both the four-row and eight-row context lists.
// Keep the validated input and the example veto for this call only.
namespace {
struct PredictionInput {
    std::u16string left, right;
    std::u16string_view line; // borrows left, which is immutable after validation
    bool valid = false;
    bool matchedExample = false;
    bool wideInitial = false;

    PredictionInput() = default;
    PredictionInput(const PredictionInput&) = delete;
    PredictionInput& operator=(const PredictionInput&) = delete;

    static bool decode(const std::string& bytes, std::u16string& text) {
        // ASCII has a one-to-one UTF-16 representation, including embedded NUL.
        // All other input still needs the exact UTF-8 round trip.
        if (std::all_of(bytes.begin(), bytes.end(), [](unsigned char c) { return c < 128; })) {
            text.assign(bytes.begin(), bytes.end());
            return true;
        }
        text = utf16(bytes);
        return utf8(text) == bytes;
    }

    std::vector<Candidate> base(const std::string& before, const std::string& after,
                                bool english, size_t limit, bool numericPanel, bool display = false) {
        if (before.size() > 131072 || after.size() > 131072 || !limit || limit > 8) return {};
        if (!decode(before, left) || !decode(after, right)) return {};
        valid = true;
        if (numericPanel) {
            const auto suffix = numeric_suffix::suggest(left, right);
            if (!suffix.empty()) return {{utf8(std::u16string(suffix)), "数字续写", 0}};
        }
        line = local_prediction::eligibleLine(left, right, limit);
        if (line.empty()) return {};
        std::vector<Candidate> out;
        for (const auto& value : local_prediction::suggest(left, right, english, limit, &matchedExample))
            out.push_back({utf8(value.suffix), "本地例句 #" + std::to_string(value.row) +
                           (value.sentence ? " · 整句" : " · 下一词"), static_cast<int>(value.matched)});
        if (!out.empty() || matchedExample) return out;
        // For one typed letter, english() only appends in context order.
        // The first four rows of eight are exactly the ordinary four rows.
        // Longer prefixes and next words can reorder, so keep both passes.
        wideInitial = display && english && !numericPanel && right.empty() &&
                      local_prediction::letter(line.back()) &&
                      (line.size() == 1 || line[line.size() - 2] == u' ');
        auto context = english ? context_prediction::english(line, right, wideInitial ? 8 : limit, !numericPanel)
                               : context_prediction::chinese(line, right, limit);
        out.reserve(context.size());
        for (const auto& value : context)
            out.push_back({utf8(value.suffix), value.partial ? "语料补全" : "语料下一词", value.count});
        return out;
    }
};
}  // namespace

std::vector<Candidate> Engine::predict(const std::string& before, const std::string& after,
                                       bool english, size_t limit, bool numericPanel) const {
    PredictionInput query;
    auto out = query.base(before, after, english, limit, numericPanel);
    if (!english && out.empty() && !query.matchedExample && !query.line.empty())
        return completeChinese(query.line, query.right, limit);
    return out;
}

// Exact strings of 2 to 4 BMP Han code units fit in an unsigned 64-bit key.
// The data are sorted; no allocation or disk access on the typing path.
namespace han_evidence {
struct Evidence {
    uint64_t key;
    char16_t token[5];
    uint16_t count;
};

#include "han_evidence.inc"

static uint64_t pack(std::u16string_view text) {
    uint64_t key = 0;
    for (char16_t c : text) key = (key << 16) | static_cast<uint64_t>(c);
    return key;
}

template<size_t N>
static const Evidence* first(const Evidence (&table)[N], uint64_t key) {
    const auto* it = std::lower_bound(std::begin(table), std::end(table), key,
        [](const Evidence& row, uint64_t value) { return row.key < value; });
    return it != std::end(table) && it->key == key ? it : nullptr;
}

static const Evidence* lookupGap(std::u16string_view left, std::u16string_view right) {
    if (left.size() < 2 || right.size() < 2) return nullptr;
    const uint64_t key = (pack(left.substr(left.size()-2)) << 32) | pack(right.substr(0,2));
    return first(gaps, key);
}

static const Evidence* next(std::u16string_view left) {
    for (size_t n = std::min<size_t>(4,left.size()); n >= 2; --n) {
        const auto* entry = first(followers,pack(left.substr(left.size()-n)));
        if (entry) return entry;
    }
    return nullptr;
}
}  // namespace han_evidence

// Query the same immutable index used for completion. This runs only on
// the prediction worker. A literal Han / Han boundary is not by itself
// evidence that the user intended a word between the two sides.
std::vector<Candidate> Engine::chineseAtCaret(
        std::u16string_view left, std::u16string_view right) const {
    namespace lp = local_prediction;
    namespace cp = context_prediction;
    if (left.size() < 2 || right.empty() || right.size() > 256) return {};
    const bool title = right.front() == u'：';
    if (title) right.remove_prefix(1);
    if (right.empty() || !lp::han(right.front())) return {};
    // Don't make ':' or arbitrary Han a separator in the generic matcher.
    // Check the whole original left line, not a cropped last token.
    const auto line = lp::eligibleLine(left, {}, 4);
    if (line.size() < 2 || !lp::han(line.back()) || !lp::han(line[line.size()-2])) return {};
    const auto prose = [](char16_t c) {
        return lp::han(c) || std::u16string_view(u" ，。！？；、…").find(c) != std::u16string_view::npos;
    };
    if (!std::all_of(line.begin(), line.end(), prose) ||
        !std::all_of(right.begin(), right.end(), prose)) return {};
    size_t l = 0, r = 0;
    while (l < line.size() && lp::han(line[line.size()-1-l])) ++l;
    while (r < right.size() && lp::han(right[r])) ++r;
    if (title && r < 2) return {};
    const auto preceding = line.substr(line.size()-l);
    const auto following = right.substr(0,r);
    const auto* index = completionIndex();
    if (!index || index->words.empty()) return {};
    const auto& words = index->words;
    auto first = [&](std::u16string_view key) {
        return std::lower_bound(words.begin(), words.end(), key,
                [](const CompletionWord& item, std::u16string_view value) {
                    return std::u16string_view(item.text) < value;
                });
    };
    auto present = [&](std::u16string_view key) {
        auto it = first(key);
        return it != words.end() && it->text == key;
    };
    auto overlaps = [&](std::u16string_view suffix) {
        if (suffix.empty()) return true;
        if (lp::duplicate(suffix, following)) return true;
        for (size_t n = 1; n <= std::min(suffix.size(), following.size()); ++n)
            if (suffix.substr(suffix.size()-n) == following.substr(0,n)) return true;
        return false;
    };
    // Also check a putative right flank. A short suffix matching
    // the beginning of a longer word does not attest a missing letter.
    auto joined = [&](std::u16string_view a, std::u16string_view b) {
        for (size_t i = 1; i <= std::min(a.size(),maxCompletionWordLength-1); ++i) {
            std::u16string key(a.substr(a.size()-i));
            for (size_t j = 0; j < b.size() && key.size() < maxCompletionWordLength; ++j) {
                key += b[j];
                if (present(key)) return true;
            }
        }
        return false;
    };
    auto intact = [&](size_t n) {
        return n == r || !joined(following.substr(0,n), following.substr(n));
    };
    // Silence the entire list if a known word is already present.
    if (joined(preceding, following)) return {};
    for (size_t i = 2; i <= std::min<size_t>(l,6); ++i) {
        std::vector<cp::Result> options;
        cp::fromContext(cp::chineseContexts, preceding.substr(l-i), {}, {}, false, 12, options);
        for (const auto& row : options)
            if (cp::startsWith(following,row.suffix)) return {};
    }
    if (title) {
        // A Chinese section label can precede a subtitle. Offer actual
        // completions only and never carry over an example or a next word.
        for (size_t n = 2; n <= std::min(l,r); ++n)
            if (preceding.substr(l-n) == following.substr(0,n)) return {};
        std::vector<Candidate> result;
        auto add = [&](const std::u16string& value, const char* origin, int score) {
            if (result.size() == 4 || overlaps(value)) return;
            auto text = utf8(value);
            if (std::none_of(result.begin(), result.end(), [&](const Candidate& candidate) {
                return text == candidate.text;
            })) result.push_back({std::move(text), origin, score});
        };
        for (const auto& candidate : cp::chinese(preceding, {}, 4, cp::ChineseGroup::Completion))
            add(candidate.suffix, "语料补全", candidate.count);
        for (const auto& candidate : completeChinese(preceding, {}, 4, 2))
            add(utf16(candidate.text), "词典补全", candidate.score);
        return result;
    }

    // A single missing Han within one dictionary entry. Require at least
    // three observed characters, both flanks, and a unique insertion.
    // Otherwise require a complete right-hand word attested after the
    // completed left word. Neither route consumes any host characters.
    std::u16string gap;
    size_t support = 0;
    bool ambiguous = false;
    auto propose = [&](std::u16string_view text, size_t strength) {
        if (strength < support || overlaps(text)) return;
        if (strength == support) {
            if (text != gap) ambiguous = true;
        } else {
            gap.assign(text);
            support = strength;
            ambiguous = false;
        }
    };
    for (size_t i = std::min(l,maxCompletionWordLength-1); i > 0; --i) {
        const auto head = preceding.substr(l-i);
        auto it = first(head);
        if (static_cast<size_t>(words.end()-it) > maxCompletionMatches &&
                cp::startsWith(it[maxCompletionMatches].text,head)) return {};
        for (; it != words.end() && cp::startsWith(it->text,head); ++it) {
            const auto tail = std::u16string_view(it->text).substr(i);
            if (tail.empty()) continue;
            if (tail.size() >= 2 && it->text.size() >= 4 &&
                    cp::startsWith(following,tail.substr(1)) && intact(tail.size()-1))
                propose(tail.substr(0,1),it->text.size()-1);
            if (tail.size() != 1 || r < 2) continue;
            for (const auto& neighbor : cp::chinese(it->text, {}, 12, cp::ChineseGroup::NextWord)) {
                if (neighbor.suffix.size() >= 2 && cp::startsWith(following,neighbor.suffix) &&
                        intact(neighbor.suffix.size()))
                    propose(tail,i+neighbor.suffix.size());
            }
        }
    }
    if (ambiguous) return {};
    if (!gap.empty()) return {{utf8(gap), "词典补全", static_cast<int>(support)}};

    // Only fill a vacant lane. Do not reinterpret an existing one-character
    // suggestion, including an uncommon reading between two known words.
    const bool rightWord = r >= 2 && present(following.substr(0,2)) && intact(2);
    bool closedLeft = false;
    if (rightWord) {
        for (size_t n = 2; n <= std::min(l,maxCompletionWordLength); ++n) {
            if (present(preceding.substr(l-n))) {
                closedLeft = true;
                break;
            }
        }
    }
    if (rightWord && !closedLeft) {
        // Complete a long unfinished word before an intact neighbor.
        for (size_t i = std::min(l,maxCompletionWordLength-1); i >= 3; --i) {
            const auto head = preceding.substr(l-i);
            auto it = first(head);
            if (static_cast<size_t>(words.end()-it) > maxCompletionMatches &&
                    cp::startsWith(it[maxCompletionMatches].text,head)) return {};
            for (; it != words.end() && cp::startsWith(it->text,head); ++it) {
                const auto tail = std::u16string_view(it->text).substr(i);
                if (tail.size() == 1 && tail.front() != preceding.back())
                    propose(tail,i+2);
            }
            if (ambiguous) return {};
            if (!gap.empty()) return {{utf8(gap), "词典补全", static_cast<int>(support)}};
        }
    }

    // A two-sided corpus match must be witnessed in the same Han run.
    // Never fabricate a phrase by joining unrelated left/right counts.
    auto repeated = [&](std::u16string_view insertion) {
        return insertion.size() <= l &&
            preceding.substr(l-insertion.size()) == insertion;
    };
    if (r >= 2 && intact(2) && !closedLeft) {
        const auto* row = han_evidence::lookupGap(preceding,following);
        if (row && row->count >= 3) {
            const std::u16string_view token(row->token);
            // A prefix and suffix alone cannot license inserting a
            // free-standing word. Require an actual lexical join.
            if (!overlaps(token) && !repeated(token) &&
                    token.find_first_of(u"不没无别莫未非否勿") == std::u16string_view::npos &&
                    (joined(preceding,token) || joined(token,following)))
                return {{utf8(row->token), "语料补全", row->count}};
        }
    }

    // The missing unit can itself contain several characters. Require
    // two chars on the left, an intact right flank and a unique best fill.
    for (size_t i = std::min(l,maxCompletionWordLength-3); i >= 2; --i) {
        const auto head = preceding.substr(l-i);
        auto it = first(head);
        if (static_cast<size_t>(words.end()-it) > maxCompletionMatches &&
                cp::startsWith(it[maxCompletionMatches].text,head)) return {};
        for (; it != words.end() && cp::startsWith(it->text,head); ++it) {
            const auto tail = std::u16string_view(it->text).substr(i);
            for (size_t width = 2; width <= 3 && width < tail.size(); ++width) {
                const auto flank = tail.substr(width);
                if (!cp::startsWith(following,flank) || !intact(flank.size())) continue;
                // A single leading character of longer prose is too weak.
                if (flank.size() == 1 && r != 1) continue;
                if (!repeated(tail.substr(0,width))) propose(tail.substr(0,width),i+flank.size());
            }
        }
    }
    if (gap.empty() || ambiguous) return {};
    return {{utf8(gap), "词典补全", static_cast<int>(support)}};
}

// Use only unoccupied positions. Keep the original top three unchanged.
// Corpus frequency and the example match length are not comparable.
static std::vector<Candidate> enrichChineseExamples(
        std::u16string_view before, std::vector<Candidate> baseline) {
    namespace lp = local_prediction;
    namespace cp = context_prediction;
    if (baseline.size() >= 4 || before.size() < 2 ||
        !std::all_of(before.begin(),before.end(),lp::han)) return baseline;
    // A mixed-language example or a partially typed unit keeps its exact
    // behavior. Require the end of a complete unit in the matching row.
    const auto matched = lp::suggest(before,{},false,4);
    if (matched.size() != baseline.size() || matched.empty() || matched.front().sentence) return baseline;
    for (const auto& item : matched) {
        if (lp::examples()[item.row-1].language != 0) return baseline;
        const auto& row = lp::exampleIndex().rows[item.row-1];
        const auto typed = before.substr(before.size()-item.matched);
        const auto sentence = std::u16string_view(row.text);
        // Reject ambiguous unit boundaries even if another occurrence
        // of the same characters in this example ends at a boundary.
        bool aligned = false;
        for (size_t start : row.offsets) {
            const size_t end = start+typed.size();
            if (end >= sentence.size() || sentence.substr(start,typed.size()) != typed ||
                    !cp::startsWith(sentence.substr(end),item.suffix)) continue;
            if (!std::binary_search(row.offsets.begin(),row.offsets.end(),end)) return baseline;
            aligned = true;
        }
        if (!aligned) return baseline;
    }
    const auto options = cp::chinese(before,{},12,cp::ChineseGroup::NextWord);
    std::vector<Candidate> extra;
    for (const auto& item : options) {
        if (extra.size() == 2 || baseline.size()+extra.size() == 4) break;
        auto text = utf8(item.suffix);
        if (std::any_of(baseline.begin(),baseline.end(),[&](const Candidate& c) {return c.text==text;}))
            continue;
        extra.push_back({std::move(text),"语料下一词",item.count});
    }
    baseline.insert(baseline.end(),extra.begin(),extra.end());
    return baseline;
}

namespace english_display {
namespace lp = local_prediction;
namespace cp = context_prediction;

// A caret between letters usually means that the word is already there.
// Unknown surface forms can be ordinary compounds or regular inflections.
static bool intact(std::u16string_view word) {
    if (cp::englishWordId(word)) return true;
    for (size_t i = 3; i + 3 <= word.size(); ++i)
        if (cp::englishWordId(word.substr(0, i)) && cp::englishWordId(word.substr(i)))
            return true;
    for (std::u16string_view tail : {u"s", u"es", u"ed", u"ing", u"er", u"est", u"ly",
                                     u"ness", u"less", u"ful", u"ment", u"able"}) {
        if (word.size() < tail.size() + 3 || word.substr(word.size() - tail.size()) != tail)
            continue;
        const auto stem = word.substr(0, word.size() - tail.size());
        if (cp::englishWordId(stem) || cp::englishWordId(std::u16string(stem) + u'e')) return true;
        const auto shorter = stem.substr(0, stem.size() - 1);
        if (stem.back() == u'i' && cp::englishWordId(std::u16string(shorter) + u'y')) return true;
        if (stem.back() == shorter.back() && cp::englishWordId(shorter)) return true;
    }
    return false;
}

static void fillGap(std::u16string_view line, std::u16string_view right,
                    std::vector<Candidate>& output) {
    if (!output.empty() || !lp::safeLine(right)) return;
    size_t start = line.size(), end = 0;
    while (start && lp::letter(line[start - 1])) --start;
    while (end < right.size() && lp::letter(right[end])) ++end;
    const auto left = line.substr(start);
    if (left.size() < 3 || end < 2 || left.size() + end < 6 || left.size() + end >= 24 ||
            (start && !lp::separator(line[start - 1])) ||
            (end < right.size() && !lp::separator(right[end]) && !lp::sentencePeriod(right, end))) return;
    const auto surface = std::u16string(left) + std::u16string(right.substr(0, end));
    const bool upper = cp::allCaps(surface);
    const auto key = cp::englishKey(surface);
    if ((!upper && surface.compare(1, std::u16string::npos, key, 1) != 0) || intact(key)) return;
    const auto prefix = std::u16string_view(key).substr(0, left.size());
    const auto suffix = std::u16string_view(key).substr(left.size());
    auto item = std::lower_bound(std::begin(cp::englishWords), std::end(cp::englishWords), prefix,
        [](const cp::Word& entry, std::u16string_view needle) { return cp::text(entry.text) < needle; });
    std::u16string missing;
    int count = 0;
    for (size_t scanned = 0; item != std::end(cp::englishWords); ++item) {
        const auto word = cp::text(item->text);
        if (!cp::startsWith(word, prefix)) break;
        if (++scanned > 1024) return;
        if (word.size() <= key.size() || word.size() > key.size() + 3 ||
                word.substr(word.size() - end) != suffix) continue;
        const auto part = word.substr(left.size(), word.size() - key.size());
        if (!std::all_of(part.begin(), part.end(), lp::letter)) continue;
        if (!missing.empty()) return;  // Two dictionary words fit the same gap.
        missing = part;
        count = item->count;
    }
    if (missing.empty()) return;
    if (upper) for (auto& c : missing) c -= 32;
    output.push_back({utf8(missing), "语料补全", count});
}

namespace le = cp::long_english;

// Built only from the immutable lexicon. Scan in dictionary order and
// insert before strictly lower counts, preserving the original tie order.
static const std::array<uint16_t, 3>& initialWords(char16_t key) {
    static_assert(std::size(cp::englishWords) <= std::numeric_limits<uint16_t>::max());
    static const auto table = [] {
        std::array<std::array<uint16_t, 3>, 26> best{};
        for (size_t i = 0; i < std::size(cp::englishWords); ++i) {
            const auto& row = cp::englishWords[i];
            const auto word = cp::text(row.text);
            if (word.size() < 2 || word.front() < u'a' || word.front() > u'z') continue;
            auto& ids = best[word.front() - u'a'];
            for (size_t j = 0; j < ids.size(); ++j) {
                if (ids[j] && cp::englishWords[ids[j] - 1].count >= row.count) continue;
                for (size_t k = ids.size() - 1; k > j; --k) ids[k] = ids[k - 1];
                ids[j] = static_cast<uint16_t>(i + 1);
                break;
            }
        }
        return best;
    }();
    return table[key - u'a'];
}

// A lone initial is weak evidence. Only fill a blank row after three
// consecutive dictionary words, with no right-hand text. Earlier words
// from this clause can only nominate entries in the built-in lexicon.
static void fillInitial(std::u16string_view line, std::vector<Candidate>& output) {
    line = lp::trailingEnglishClause(line);
    if (line.size() < 7 || !lp::letter(line.back()) || line[line.size()-2] != u' ' ||
            !lp::letter(line[line.size()-3]) || cp::allCaps(line)) return;
    const auto key = cp::englishKey(line.substr(line.size()-1));
    line.remove_suffix(1);
    if (!le::ordinaryWords(line)) return;

    std::vector<cp::Result> matches;
    for (size_t i = 0; i < 12 && matches.size() < 3; ++i) {
        const auto word = cp::previousWord(line);
        const auto id = cp::englishWordId(word);
        if (!id) {
            if (i < 3) return;
            break;
        }
        if (word.size() < 2 || lp::fold(word.front()) != key.front()) continue;
        const auto& entry = cp::englishWords[id-1];
        const auto value = cp::text(entry.text);
        if (std::all_of(value.begin(), value.end(), lp::letter))
            cp::append(matches, std::u16string(value.substr(1)), entry.count, true, {}, false);
    }
    if (matches.size() < 3) {
        // With p existing rows, at most p of three distinct lexical
        // suffixes collide. No right-hand filter can remove another row.
        for (const auto id : initialWords(key.front())) {
            if (!id || matches.size() == 3) break;
            const auto& entry = cp::englishWords[id - 1];
            cp::append(matches, std::u16string(cp::text(entry.text).substr(1)),
                       entry.count, true, {}, false);
        }
        // Retain the general search if a future lexicon has fewer distinct rows.
        if (matches.size() < 3) cp::completeEnglish(key, {}, false, 3, matches);
    }
    for (const auto& item : matches)
        output.push_back({utf8(item.suffix), "语料补全", item.count});
}

// At an empty word boundary, suggest only words whose first keystroke
// will keep the rest of the same word first in the ordinary four-row list.
static void fillNext(const PredictionInput& query, std::vector<Candidate>& output) {
    if (query.matchedExample || query.left.size() >= 32768) return;
    auto line = lp::trailingEnglishClause(query.line);
    if (!le::ordinaryWords(line) || cp::allCaps(line) ||
            line.find(u"  ") != std::u16string_view::npos) return;
    const auto last = cp::previousWord(line);
    const auto id = cp::englishWordId(last);
    if (!id) return;

    // Reject weak groups before looking up older words or simulating initials.
    // Filtering must not pull any extra row into the original top three.
    constexpr int minimum = 8;
    std::vector<cp::Result> options;
    cp::completeEnglishPrefix(0, id, {}, {}, false, 3, options);
    options.erase(std::remove_if(options.begin(), options.end(), [&](const cp::Result& item) {
        const auto& word = item.suffix;
        return item.count < minimum || word.size() < 2 || lp::equalFold(word, last) ||
               !std::all_of(word.begin(), word.end(), lp::letter);
    }), options.end());
    if (options.empty() || (options.size() == 1 && options.front().count < 2 * minimum)) return;
    if (!cp::englishWordId(cp::previousWord(line)) ||
        !cp::englishWordId(cp::previousWord(line))) return;

    // The validated text ends in a space. Adding an ASCII initial changes
    // neither its sentence boundary nor safety. Keep both original length
    // checks, including any earlier sentences on this physical line.
    const auto at = query.left.find_last_of(u"\r\n");
    const size_t start = at == std::u16string::npos ? 0 : at + 1;
    std::array<char16_t, 256> buffer{};
    if (query.left.size() - start >= buffer.size()) return;
    std::copy(query.line.begin(), query.line.end(), buffer.begin());
    const std::u16string_view typed(buffer.data(), query.line.size() + 1);
    struct Initial { char16_t letter = 0; std::u16string suffix; };
    std::array<Initial, 3> checked{};
    size_t used = 0;
    for (const auto& item : options) {
        const auto& word = item.suffix;
        auto match = std::find_if(checked.begin(), checked.begin() + used,
            [&](const Initial& c) { return c.letter == word.front(); });
        if (match == checked.begin() + used) {
            ++used;
            buffer[query.line.size()] = match->letter = word.front();
            bool veto = false;
            lp::suggest(typed, {}, true, 4, &veto);
            if (veto) continue;
            // Initial matches are append-only. Only their first row is used.
            auto choices = cp::english(typed, {}, 1);
            if (!choices.empty() && choices.front().partial)
                match->suffix = std::move(choices.front().suffix);
        }
        if (std::u16string_view(match->suffix) == std::u16string_view(word).substr(1))
            output.push_back({utf8(word), "语料下一词", item.count});
    }
    if (output.size() == 1 && output.front().score < 2 * minimum) output.clear();
}

// Collect continuations of the last one and two words from existing
// context tables, including the lower-frequency groups split by initial.
static std::map<le::Id, unsigned> continuationCounts(le::Id older, le::Id last) {
    std::map<le::Id, unsigned> counts;
    auto offer = [&](le::Id id, unsigned count) {
        auto& best = counts[id];
        best = std::max(best, count);
    };
    for (const auto& rows : {le::find({1, last}), le::find({2, older, last})})
        for (auto it = rows.first; it != rows.end; ++it)
            offer(le::wordId(*it), le::frequency(*it));

    const auto keys = std::begin(cp::englishPrefixKeys);
    const auto stop = std::end(cp::englishPrefixKeys);
    for (const auto key : {uint32_t(last), (uint32_t(older) << 16) | last}) {
        const auto match = std::lower_bound(keys, stop, key);
        if (match == stop || *match != key) continue;
        const size_t group = match - keys;
        const auto end = cp::englishPrefixOffset(group+1);
        for (auto i = cp::englishPrefixOffset(group); i < end; ++i) {
            const auto row = cp::englishPrefixRows[i];
            offer(static_cast<le::Id>(row), 65535u - (row >> 16));
        }
    }
    return counts;
}

// The caret must sit between two existing spaces. Propose a single word
// without consuming either space or duplicating the following word.
static void fillBetween(std::u16string_view line, std::u16string_view right,
                        std::vector<Candidate>& output) {
    if (right.size() < 2 || right.front() != u' ' || !lp::letter(right[1]) ||
            right.find_first_of(u"\n\r") != std::u16string_view::npos || !lp::safeLine(right)) return;
    line = lp::trailingEnglishClause(line);
    if (line.size() < 4 || !le::ordinaryWords(line) || !lp::letter(line[line.size()-2]) ||
            cp::allCaps(line)) return;
    const auto last = cp::englishWordId(cp::previousWord(line));
    const auto older = cp::englishWordId(cp::previousWord(line));
    if (!older || !last) return;
    size_t end = 1;
    while (end < right.size() && lp::letter(right[end])) ++end;
    if (end < right.size() && !lp::separator(right[end]) && !lp::sentencePeriod(right, end)) return;
    const auto next = cp::englishWordId(right.substr(1, end-1));
    if (!next) return;

    auto support = [&](le::Rows rows) {
        for (auto it = rows.first; it != rows.end; ++it)
            if (le::wordId(*it) == next) return le::frequency(*it);
        return 0u;
    };
    struct Match { le::Id id; unsigned direct, count; double weight; };
    std::vector<Match> matches;
    for (const auto& [id, prior] : continuationCounts(older, last)) {
        if (id == next || id == last) continue;
        const auto direct = support(le::find({2, last, id}));
        const auto followers = le::find({1, id});
        const auto following = support(followers);
        if (!direct && (prior < 2 || following < 2)) continue;
        const auto word = cp::text(cp::englishWords[id-1].text);
        if (!std::all_of(word.begin(), word.end(), lp::letter) || lp::duplicate(word, right)) continue;
        const auto weight = double(prior) * following / std::max(1u, le::mass(followers));
        matches.push_back({id, direct, direct ? direct : std::min(prior, following), weight});
    }
    // Prefer direct three-word evidence, then weight left support by the
    // right word's share among known continuations. Keep word ID ties stable.
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        return a.direct != b.direct ? a.direct > b.direct : a.weight > b.weight;
    });
    for (const auto& item : matches) {
        if (output.size() == 3) break;
        const auto value = le::candidate(item.id, static_cast<int>(item.count), false);
        output.push_back({utf8(value.suffix), "语料下一词", value.count});
    }
}

static void supplement(const PredictionInput& query, const std::string& before,
                       const std::string& after, std::vector<Candidate>& output) {
    if (!query.valid || (query.wideInitial && !output.empty())) return;
    const auto& right = query.right;
    if (output.size() == 4 && (after.empty() || after == "." || after == " ") &&
            (output.front().annotation == "语料下一词" || output.front().annotation == "语料补全")) {
        // The original four prove that corpus context won, not a local example.
        // A wider context can change ranks, so append only the new alternatives.
        for (const auto& extra : cp::english(query.line, right, 8)) {
            if (output.size() == 8) break;
            auto text = utf8(extra.suffix);
            if (std::none_of(output.begin(), output.end(), [&](const Candidate& row) {
                    return row.text == text;
                })) output.push_back({std::move(text), extra.partial ? "语料补全" : "语料下一词", extra.count});
        }
        return;
    }
    if (!output.empty() || before.empty() || after.size() > 1024 || right.size() > 256) return;
    if (right.empty()) {
        if (query.line.empty()) return;
        if (query.line.back() == u' ') fillNext(query, output);
        else if (before.size() >= 7 && before[before.size()-2] == ' ') fillInitial(query.line, output);
    } else if (lp::letter(right.front())) {
        // Only the bounded interior-gap operation permits letters on the right.
        const auto line = lp::eligibleLine(query.left, {}, 4);
        if (!line.empty()) fillGap(line, right, output);
    } else if (right.front() == u' ' && !query.line.empty() && query.line.back() == u' ') {
        if (!query.matchedExample && cp::english(query.line, u" ", 4).empty())
            fillBetween(query.line, right, output);
    }
}
}  // namespace english_display

std::vector<Candidate> Engine::predictForDisplay(const std::string& before,const std::string& after,
                                                bool english,bool numericPanel) const{
    constexpr size_t laneLimit=4;
    if (english && !numericPanel) {
        PredictionInput query;
        auto output = query.base(before, after, true, laneLimit, false, true);
        english_display::supplement(query, before, after, output);
        return output;
    }
    auto baseline=predict(before,after,english,laneLimit,numericPanel);
    if (numericPanel) return baseline;
    if (baseline.empty()) {
        // Only the two bounded Chinese caret cases may supply a gap. A
        // previous refusal in any other route remains a refusal.
        if (after.empty() || before.size() > 131072 || after.size() > 1024) return {};
        const auto beforeText = utf16(before), afterText = utf16(after);
        if (utf8(beforeText) != before || utf8(afterText) != after ||
                beforeText.size() > 32768 || afterText.empty() ||
                (afterText.front() != u'：' && !local_prediction::han(afterText.front()))) return {};
        return chineseAtCaret(beforeText,afterText);
    }
    if (after.empty() && baseline.size() < laneLimit &&
            baseline.front().annotation.rfind("本地例句 #",0) == 0)
        return enrichChineseExamples(utf16(before),std::move(baseline));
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
    // Preserve all existing choices. A supplemental association can
    // populate the second lane. Once four positions are in use, leave
    // the remaining capacity for the existing asynchronous model.
    if (after.empty() && !completions.empty() && line.size() >= 2 &&
            completions.size()+nextWords.size() < laneLimit &&
            std::all_of(line.begin(), line.end(), local_prediction::han)) {
        const auto* evidence = han_evidence::next(line);
        if (evidence) {
            const uint64_t key = evidence->key;
            for (const auto* row = evidence;
                    row != std::end(han_evidence::followers) && row->key == key; ++row) {
                if (completions.size()+nextWords.size() >= laneLimit) break;
                const std::u16string_view value(row->token);
                if (line.size() >= value.size() && line.substr(line.size()-value.size()) == value)
                    continue;
                if (nextWords.empty() && completions.size() >= 3 && row->count < 4) continue;
                add(nextWords, {utf8(row->token), "语料下一词", row->count});
            }
        }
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
