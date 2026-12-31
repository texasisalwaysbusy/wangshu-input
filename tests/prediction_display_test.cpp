// Existing production corpus and dictionary; no editor or model installation.
#include "../core/engine.h"
#include "../core/context_predictions.h"
#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using wangshu::Candidate;
static unsigned checks=0;
static void require(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
    ++checks;
}
static bool equal(const Candidate& a,const Candidate& b){
    return a.text==b.text&&a.annotation==b.annotation&&a.score==b.score;
}
static bool same(const std::vector<Candidate>& a,const std::vector<Candidate>& b){
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),equal);
}
static bool completion(const Candidate& item){
    return item.annotation=="语料补全"||item.annotation=="词典补全";
}
static bool next(const Candidate& item){return item.annotation=="语料下一词";}
static bool both(const std::vector<Candidate>& value){
    return std::any_of(value.begin(),value.end(),completion)&&std::any_of(value.begin(),value.end(),next);
}
static void validate(const std::vector<Candidate>& baseline,const std::vector<Candidate>& visible,
                     std::u16string_view left = {}){
    require(visible.size()<=8,"bounded display");
    require(baseline.empty()?visible.empty():!visible.empty()&&equal(baseline.front(),visible.front()),
            "original primary candidate retained");
    std::set<std::string> keys;
    for(const auto& item:visible)require(keys.insert(item.text).second,"unique insertion text");
    for(const auto& item:baseline)require(std::any_of(visible.begin(),visible.end(),[&](const auto& candidate){
        return equal(item,candidate);
    }),"original choice retained unchanged");
    require(std::count_if(visible.begin(),visible.end(),completion)<=4&&
            std::count_if(visible.begin(),visible.end(),next)<=4,"each lane independently bounded");
    if(both(visible)){
        require(visible.size()>=2&&completion(visible[0])!=completion(visible[1]),"alternate lane immediately reachable");
    }else if (!left.empty() && !baseline.empty() && baseline.size() < 4 &&
              visible.size() > baseline.size() &&
              baseline.front().annotation.rfind("本地例句 #",0) == 0) {
        using namespace wangshu;
        require(std::all_of(left.begin(),left.end(),local_prediction::han),"only Chinese examples can expand");
        require(std::all_of(baseline.begin(),baseline.end(),[](const Candidate& c){
            return c.annotation.rfind("本地例句 #",0)==0;
        }),"example provenance");
        require(visible.size() <= 4 && visible.size() <= baseline.size()+2 &&
                std::equal(baseline.begin(),baseline.end(),visible.begin(),equal),
                "use only spare positions after all original choices");
        const auto options=context_prediction::chinese(left,{},12,context_prediction::ChineseGroup::NextWord);
        size_t position=baseline.size();
        for(const auto& row:options) {
            auto text=utf8(row.suffix);
            if (std::any_of(baseline.begin(),baseline.end(),[&](const Candidate& c){return c.text==text;}))
                continue;
            require(position<visible.size() && equal(visible[position],Candidate{text,"语料下一词",row.count}),
                    "added item must be the next distinct attested corpus result");
            if(++position==4 || position==baseline.size()+2)break;
        }
        require(position==visible.size(),"no unverified words");
    }else require(same(baseline,visible),"unavailable alternate lane leaves existing output unchanged");
}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        wangshu::Engine engine;
        require(engine.load(argv[1]),"production dictionary");
        // These cases are the first distinct examples from the baseline table
        // scan, not reference answers used to fit model quality.
        for(const std::string text:{"一下你","一下我","一个小","一个新","一个月","一个美","一个陌生","一些事"}){
            const auto baseline=engine.predict(text,"",false,4);
            const auto visible=engine.predictForDisplay(text,"");
            require(!both(baseline)&&both(visible),"previously monopolized lane now accessible");
            validate(baseline,visible);
            std::cout<<"PASS "<<text<<": ";
            for(const auto& item:visible)std::cout<<item.annotation<<" "<<item.text<<" | ";
            std::cout<<"\n";
        }
        std::set<std::u16string> keys;
        size_t alternates=0,scanned=0;
        for(const auto& item:wangshu::context_prediction::chineseContexts){
            auto key=std::u16string(wangshu::context_prediction::text(item.key));
            if(!keys.insert(key).second)continue;
            auto text=wangshu::utf8(key);
            auto baseline=engine.predict(text,"",false,4);
            auto visible=engine.predictForDisplay(text,"");
            validate(baseline,visible,key);
            alternates+=both(visible)&&!both(baseline);
            if(++scanned==256)break;
        }
        require(scanned==256&&alternates>0,"structural corpus sweep");
        for (auto text : {"我想","这个问题","我们一起"}) {
            const auto base=engine.predict(text,"",false,4);
            const auto visible=engine.predictForDisplay(text,"");
            require(visible.size()>base.size(),"unused example slots filled");
            validate(base,visible,wangshu::utf16(text));
        }
        const auto title=engine.predictForDisplay("人工智","：原理与实践");
        require(!title.empty() && title.front().text=="能","known title suffix");
        const auto inside=engine.predictForDisplay("人工","能");
        require(inside.size()==1 && inside.front().text=="智","one known gap");
        const auto adjacent=engine.predictForDisplay("请打","窗户。");
        require(adjacent.size()==1 && adjacent.front().text=="开","attested neighbor");
        for (auto tail : {"能量","能手","能源危机"})
            require(engine.predictForDisplay("人工",tail).empty(),"right word intact");
        require(engine.predictForDisplay("请比较大理的风和","丽江的风").empty(),"right name intact");
        require(engine.predictForDisplay("世界","：世界和平").empty(),"do not repeat a whole title");
        require(engine.predictForDisplay("年轻","：人学习").empty(),"no alternate at a filled gap");
        require(engine.predictForDisplay("人工智","：原理",false,true).empty(),"numeric unchanged");
        require(engine.predictForDisplay("人工智","：原理",true).empty(),"English unchanged");
        std::cout<<"Corpus contexts "<<scanned<<", newly dual-lane "<<alternates<<"\n";
        for(const auto& text:std::vector<std::string>{"今天","I would ","https://host/Thank you ","文件/太阳能电","今",
                                                      std::string("\xff",1)}){
            const bool english=text=="I would "||text.find("https:")==0;
            auto baseline=engine.predict(text,"",english,4);
            require(same(baseline,engine.predictForDisplay(text,"",english)),"existing example, English or unsafe route");
        }
        for(const auto& text:{"日期：2026","一个小"}){
            require(same(engine.predict(text,"",false,4,true),engine.predictForDisplay(text,"",false,true)),
                    "numeric panel route unchanged");
        }
        unsigned apostropheMismatches = 0;
        for (const std::u16string_view plain : {u"I don't know what ", u"I can't believe you ",
                u"I didn't think it ", u"I don't want to ", u"We don't have any ",
                u"THAT'S THE WAY IT ", u"I don't think that's ", u"I don't know what I'",
                u"She doesn't want to "}) {
            auto smart = std::u16string(plain);
            std::replace(smart.begin(), smart.end(), u'\'', u'\u2019');
            const auto expected = engine.predictForDisplay(wangshu::utf8(std::u16string(plain)), "", true);
            const auto actual = engine.predictForDisplay(wangshu::utf8(smart), "", true);
            require(!expected.empty(), "straight-apostrophe fixture has candidates");
            if (!same(expected, actual)) ++apostropheMismatches;
        }
        const auto contraction = engine.predictForDisplay("didn", "", true);
        require(!contraction.empty() && contraction.front().text == "'t", "contraction suffix fixture");
        const auto straightDuplicate = engine.predictForDisplay("didn", ", 't", true);
        const auto smartDuplicate = engine.predictForDisplay("didn", ", \xe2\x80\x99t", true);
        require(straightDuplicate.empty(), "straight apostrophe already on the right");
        if (!same(straightDuplicate, smartDuplicate)) ++apostropheMismatches;
        require(same(contraction, engine.predictForDisplay("didn", ", \xe2\x80\x99s", true)),
                "a different contraction suffix on the right is not suppressed");
        require(engine.predictForDisplay("didn", "\xe2\x80\x99t", true).empty(),
                "adjacent smart apostrophe remains an interior caret");
        std::cout << "Apostrophe parity mismatches " << apostropheMismatches << '\n';
        require(apostropheMismatches == 0, "smart and straight apostrophe parity and duplicate suppression");
        // Interior English gaps never replace either side or publish an
        // alternate spelling while the original word still fits.
        auto gap = [&](const std::string& left, const std::string& right, const std::string& missing) {
            require(engine.predict(left, right, true).empty(), "old English API remains unchanged");
            const auto values = engine.predictForDisplay(left, right, true);
            require(values.size() == 1 && values[0].text == missing &&
                    values[0].annotation == "语料补全" && values[0].score > 0,
                    "only the missing letters belong in the insertion");
            require(engine.predictForDisplay(left + missing, right, true).empty(),
                    "filled gap has no second insertion");
            require(engine.predictForDisplay(left, right, true, true).empty(),
                    "numeric panel does not repair English words");
        };
        gap("sil", "nce", "e");
        gap("In sil", "nce.", "e");
        gap("Diff", "ent ideas", "er");
        gap("OPER", "ONS", "ATI");
        for (const auto& pair : std::vector<std::pair<std::string, std::string>>{
                {"sil", "ence"}, {"inf", "ation"}, {"sIl", "nce"}, {"SIL", "nce"},
                {"sil", "nCe"}, {"https://site/sil", "nce"}, {"mail@sil", "nce"},
                {"sil", "nce.org"}, {"sil", "nce@host"}, {"sil", "nce_x"},
                {"sil", "nce's"}, {"co-sil", "nce"}, {"sil", "nce-thing"},
                {"id42 sil", "nce"}, {"sil", "nce68"}, {"sil", "nce" + std::string(254, ' ')},
                {"sil", std::string("nce\xff", 4)}, {std::string("\xffsil", 4), "nce"}})
            require(engine.predictForDisplay(pair.first, pair.second, true).empty(),
                    "intact, ambiguous, mixed case, unsafe or malformed context rejected");
        for (const auto& input : {"In a ", "i think i ", "So if yo", "So if YO"}) {
            const auto old = engine.predict(input, "", true, 4);
            const auto all = engine.predict(input, "", true, 8);
            const auto now = engine.predictForDisplay(input, "", true);
            require(old.size() == 4 && now.size() == 8 &&
                    std::equal(old.begin(), old.end(), now.begin(), equal),
                    "English expansion keeps the original four positions and scores");
            std::set<std::string> seen;
            for (const auto& candidate : now) {
                require(seen.insert(candidate.text).second, "a wider list contains no duplicate insertions");
                require(std::any_of(all.begin(), all.end(), [&](const auto& row) {
                        return equal(candidate, row);
                    }) || std::any_of(old.begin(), old.end(), [&](const auto& row) {
                        return equal(candidate, row);
                    }), "all results come from the same production query");
            }
            for (const auto& right : {" more", ". next", ", later"})
                require(same(engine.predict(input, right, true, 4),
                             engine.predictForDisplay(input, right, true)),
                        "wider list cannot bypass right-context filtering");
            require(same(engine.predict(input, "", true, 4, true),
                         engine.predictForDisplay(input, "", true, true)),
                    "numeric English suggestions are not expanded");
        }
        const auto oneLetter = engine.predictForDisplay("a lot o", "", true);
        require(!oneLetter.empty() && oneLetter.front().text == "f",
                "two-word context supplies an append-only English completion");
        for (const auto& input : {"o", "lot o", "zzzzz lot o", "lot. o", "http://a lot o"})
            require(engine.predictForDisplay(input, "", true).empty(),
                    "one-letter completion requires safe multiword evidence");
        require(engine.predictForDisplay("a lot o", "f", true).empty(),
                "one-letter completion respects the interior caret");
        const auto fallback = engine.predictForDisplay("we saw blue u", "", true);
        require(fallback.size() == 2 && fallback[0].text == "nder" &&
                    fallback[1].text == "niforms", "adjacent pair with deterministic ties");
        const auto continuedPair = engine.predictForDisplay("we saw blue uni", "", true);
        require(!continuedPair.empty() && continuedPair.front().text == "forms",
                "adjacent fallback survives additional letters");
        for (const auto& blocked : {"saw blue u", "zzzzzz saw blue u", "http://we saw blue u"})
            require(engine.predictForDisplay(blocked, "", true).empty(),
                    "no fallback for short, unknown or unsafe history");
        require(engine.predictForDisplay("we saw blue u", " ", true).empty(),
                "no additional suggestions with right context");
        for (const auto& mixed : {"we saw blue u", "we saw blue U"})
            require(engine.predictForDisplay(mixed, "", true, true).empty(),
                    "numeric panel does not acquire adjacent English hints");
        const auto numericLong = engine.predictForDisplay("we saw blue UNI", "", true, true);
        require(!numericLong.empty() && numericLong.front().text == "TED",
                "numeric panel retains the original multi-letter order");
        const auto restored = engine.predictForDisplay("we are going n", "", true);
        require(!restored.empty() && restored.front().text == "owhere" &&
                    restored.front().annotation == "语料补全",
                "an initial can reach the continuation beyond the short table");
        const auto more = engine.predictForDisplay("we are going h", "", true);
        require(more.size() >= 2 && more[0].text == "ome" && more[1].text == "iking",
                "additional choices follow the original top suggestion");
        const auto weather = engine.predictForDisplay("it is going to s", "", true);
        require(weather.size() >= 3 && weather[0].text == "tay" &&
                    weather[1].text == "ay" && weather[2].text == "now",
                "a longer context can supply a missing alternative");
        require(same(more, engine.predictForDisplay("We are going H", "", true)),
                "an uppercase initial also receives only the untyped suffix");
        for (const auto& right : {" ", ".", ", later", " and", "owhere"})
            require(engine.predictForDisplay("we are going n", right, true).empty(),
                    "extra initial alternatives require an empty right context");
        for (const auto& shortHistory : {"we. are going n", "we, are going n", "are going n",
                                         "zzzzzz are going n", "http://we are going n"})
            require(engine.predictForDisplay(shortHistory, "", true).empty(),
                    "never infer an older context across a boundary or unknown word");
        for (size_t limit = 1; limit <= 4; ++limit) {
            const auto restricted = engine.predict("we are going h", "", true, limit);
            require(restricted.size() == std::min(limit, more.size()) &&
                        std::equal(restricted.begin(), restricted.end(), more.begin(), equal),
                    "smaller displays keep the same initial order");
        }
        for (const auto& word : {std::string("hiking"), std::string("nowhere")}) {
            for (size_t n = 2; n < word.size(); ++n) {
                const auto list = engine.predictForDisplay("we are going " + word.substr(0, n), "", true);
                require(std::any_of(list.begin(), list.end(), [&](const Candidate& item) {
                            return item.text == word.substr(n) && item.annotation == "语料补全";
                        }), "a matching initial alternative survives the next keystroke");
            }
        }
        const auto afterCaps = engine.predictForDisplay("WE ARE GOING HI", "", true);
        require(std::any_of(afterCaps.begin(), afterCaps.end(), [](const Candidate& item) {
                    return item.text == "KING";
                }), "carryover follows uppercase typing");
        require(engine.predictForDisplay("we are going hi", "king", true).empty(),
                "a continued prefix cannot cross the caret");
        const auto backedOff = engine.predictForDisplay("simple english words a", "", true);
        require(!backedOff.empty() && backedOff[0].text == "re" &&
                    backedOff[0].annotation == "语料补全",
                "only the untyped suffix fills an empty initial lane");
        for (const auto& left : {"words a", "english words a", "simple. english words a",
                                 "simple, english words a", "zzzzzz english words a",
                                 "http://simple english words a"})
            require(engine.predictForDisplay(left, "", true).empty(),
                    "fallback requires three known words in the same safe context");
        for (const auto& right : {"re", " re", " ", ".", ", and", "\tand"})
            require(engine.predictForDisplay("simple english words a", right, true).empty(),
                    "never add a fallback inside existing text");
        const auto continued = engine.predictForDisplay("simple english words ar", "", true);
        require(!continued.empty() && continued[0].text == "e",
                "the next letter keeps the ordinary completion path");
        // Keep matching alternatives across successive prefixes; only the
        // untyped tail belongs in the candidate. Use both local and caret queries.
        const auto shortPrefix = engine.predictForDisplay("in his g", "", true);
        const auto longerPrefix = engine.predictForDisplay("in his ga", "", true);
        require(shortPrefix.size() >= 2 && shortPrefix[0].text == "arden" &&
                shortPrefix[1].text == "arage", "first-letter context remains available");
        require(longerPrefix.size() >= 2 && longerPrefix[0].text == "rden" &&
                longerPrefix[1].text == "rage" && longerPrefix[1].annotation == "语料补全",
                "typing another letter keeps the two compatible words ahead of global frequency");
        require(same(longerPrefix, engine.predictForDisplay("in his ga", " ", true)),
                "moving to a word boundary retains the context order");
        const auto caps = engine.predictForDisplay("IN HIS GA", "", true);
        require(caps.size() >= 2 && caps[0].text == "RDEN" && caps[1].text == "RAGE",
                "context tails retain uppercase mode");
        const auto duplicate = engine.predictForDisplay("in his ga", " rage", true);
        require(!duplicate.empty() && duplicate[0].text == "rden" &&
                std::none_of(duplicate.begin(), duplicate.end(), [](const Candidate& item) {
                    return item.text == "rage";
                }), "filter an existing right word without hiding another choice");
        for (const auto& right : {"rage", ".com"})
            require(engine.predictForDisplay("in his ga", right, true).empty(),
                    "a growing prefix cannot override an interior caret or a domain boundary");
        const auto fromCorpus = engine.predictForDisplay("You can see the p", "", true);
        require(fromCorpus.size() == 2 && fromCorpus[0].text == "oint" &&
                fromCorpus[1].text == "roblem" && fromCorpus[0].annotation == "语料补全",
                "observed two-word context offers only the untyped suffix");
        for (const auto& item : engine.predictForDisplay("You can see the p", ", oint", true))
            require(item.text != "oint", "new prefix candidates respect right-side duplicate suppression");
        for (const auto& input : {"see. the p", "see/the p", "https://x/see the p"})
            require(engine.predictForDisplay(input, "", true).empty(),
                    "the additional index cannot cross a sentence boundary or sensitive prefix");
        // The last clause should retain its own long-history ranking.
        const auto terminal = engine.predictForDisplay("it is going to ", "", true);
        require(!terminal.empty() && terminal.front().text == "rain", "terminal next-word reference");
        require(same(terminal, engine.predictForDisplay("it is going to ", ".", true)),
                "one final period keeps the long English next-word ranking");
        require(same(engine.predictForDisplay("IT IS GOING TO ", "", true),
                     engine.predictForDisplay("IT IS GOING TO ", ".", true)),
                "terminal punctuation retains caps");
        for (const auto& right : {". rain", ". RAIN", ".\train", " rain", ", rain"}) {
            for (const auto& item : engine.predictForDisplay("it is going to ", right, true))
                require(item.text != "rain", "never reintroduce a following word");
        }
        for (const auto& right : {".com", ".25", ".."})
            require(engine.predictForDisplay("it is going to ", right, true).empty(),
                    "joined dot does not act like a terminal period");
        for (const auto& lead : {"   ", "\t", "By the way, ", "Note; ", "中文，", "中文； ", "Then, later, "}) {
            const std::string prefix(lead);
            require(same(terminal, engine.predictForDisplay(prefix + "it is going to ", "", true)),
                    "trailing English clause keeps its next-word ranking");
            require(same(fromCorpus, engine.predictForDisplay(prefix + "You can see the p", "", true)),
                    "clause ranking does not change typed prefixes");
            for (const auto& item : engine.predictForDisplay(prefix + "it is going to ", ", rain", true))
                require(item.text != "rain", "clause ranking cannot restore a right-side duplicate");
        }
        require(same(terminal, engine.predictForDisplay("As noted, IT IS GOING TO ", "", true)),
                "retain the whole line's capitalization rule");
        require(same(engine.predictForDisplay("IT IS GOING TO ", "", true),
                     engine.predictForDisplay("AS NOTED, IT IS GOING TO ", "", true)),
                "all caps remains all caps");
        for (const auto& lead : {"https://example.org, ", "user@domain, ", "3, "})
            require(engine.predictForDisplay(std::string(lead) + "it is going to ", "", true).empty(),
                    "unsafe whole-line prefix is still refused");
        for (const auto& lead : {"Note,", "Note;", "Note,, "})
            require(!same(terminal, engine.predictForDisplay(std::string(lead) + "it is going to ", "", true)),
                    "no new ranking for joined or repeated ASCII punctuation");
        require(same(engine.predictForDisplay("going to ", "", true),
                     engine.predictForDisplay("it is, going to ", "", true)),
                "do not borrow the previous clause to fill the three-word minimum");
        // Cover the whole English editorial inventory, including shared
        // prefixes. A partial, short or right-occupied match stays contextual.
        unsigned clauseExamples = 0;
        for (const auto& row : wangshu::local_prediction::examples()) {
            if (row.language != 1) continue;
            std::u16string prefix;
            for (size_t word = 0; word < row.units.size(); ++word) {
                prefix += row.units[word];
                if (prefix.empty() || prefix.back() != u' ') continue;
                const auto bare = engine.predictForDisplay(wangshu::utf8(prefix), "", true);
                for (std::u16string_view lead : {u"Note, ", u"\t", u"前文；"}) {
                    const auto clause = std::u16string(lead) + prefix;
                    const auto visible = engine.predictForDisplay(wangshu::utf8(clause), "", true);
                    if (word >= 2) {
                        require(same(bare, visible), "a complete English clause keeps example priority");
                        if (!wangshu::local_prediction::suggest(prefix, {}, true).empty()) ++clauseExamples;
                    } else {
                        require(wangshu::local_prediction::suggest(clause, {}, true).empty(),
                                "a short clause cannot take over corpus ranking");
                    }
                    for (auto right : {u" ", u", more"})
                        require(wangshu::local_prediction::suggest(clause, right, true).empty(),
                                "occupied right context keeps whole-line example rule");
                    for (const auto& item : wangshu::local_prediction::suggest(clause, {}, false))
                        require(wangshu::local_prediction::examples().at(item.row - 1).language != 1,
                                "Chinese mode may keep mixed rows but cannot take English examples");
                }
            }
        }
        require(clauseExamples > 0, "the editorial next-word path was reached");
        for (auto input : {u"Note, I would li", u"Note,I would like ", u"Note,, I would like ",
                           u"Note, they say I would like ", u"user@host, I would like ",
                           u"Note, 今天的 meeting ", u"Note, 我们可以用 Python "})
            require(wangshu::local_prediction::suggest(input, {}, true).empty(),
                    "no partial, embedded, unsafe or mixed editorial match");
        require(engine.predictForDisplay("一个小","时").empty(),"interior caret remains refused");
        for(const auto& item:engine.predictForDisplay("一个小","，时"))
            require(item.text!="时","existing adjacent completion not repeated");
        require(engine.predictForDisplay("一个小",std::string("\xff",1)).empty(),"malformed right context rejected");
        // Only the display route fills previously empty English rows. A
        // nearby built-in word may repeat, without carrying editor history.
        const std::string street = "the city streets c";
        const auto initialFill = engine.predictForDisplay(street, "", true);
        require(engine.predict(street, "", true).empty() && initialFill.size() == 3 &&
                initialFill[0].text == "ity" && initialFill[0].annotation == "语料补全" &&
                initialFill[0].score > 0, "empty initial uses a nearby dictionary word");
        const auto nextStroke = engine.predictForDisplay(street + "i", "", true);
        require(!nextStroke.empty() && nextStroke.front().text == "ty",
                "typing another letter preserves a compatible completion tail");
        require(same(initialFill, engine.predictForDisplay("the city streets C", "", true)),
                "a capital initial inserts only its untyped tail");
        require(engine.predictForDisplay(street, "", true, true).empty(),
                "numeric mode never inherits an empty-row initial");
        for (const auto& blocked : {"city streets c", "zzzzzz city streets c",
                                    "https://the city streets c", "the city streets  c",
                                    "the city. streets c", "the city streets\nc"})
            require(engine.predictForDisplay(blocked, "", true).empty(),
                    "initial requires an uninterrupted known context");
        for (const auto& right : {" ", " ity", ".com", "ity", " next"})
            require(engine.predictForDisplay(street, right, true).empty(),
                    "a right context never triggers initial fallback");

        const std::string wheels = "wooden wheels ";
        const std::string cart = " the cart";
        const auto bridge = engine.predictForDisplay(wheels, cart, true);
        require(engine.predict(wheels, cart, true).empty() && !bridge.empty() &&
                bridge.front().text == "of" && bridge.front().annotation == "语料下一词" &&
                bridge.front().score > 0, "one missing word between existing spaces");
        require(engine.predictForDisplay(wheels, cart, true, true).empty(),
                "numeric mode does not fill an interword space");
        for (const auto& item : engine.predictForDisplay(wheels, " of the cart", true))
            require(item.text != "of", "existing following word must not be repeated");
        for (const auto& rhs : {"the cart", "  the cart", " the cart2", " the cart.com",
                                " the cart@home", " the\ncart", " the cart/blue"})
            require(engine.predictForDisplay(wheels, rhs, true).empty(),
                    "gap requires safe right context and exactly one space");
        for (const auto& lhs : {"wooden wheels  ", "zzzzzz wheels ", "wooden\nwheels ",
                                "http://wooden wheels ", "wooden4 wheels "})
            require(engine.predictForDisplay(lhs, cart, true).empty(),
                    "gap never bypasses context boundaries or unsafe text");
        require(engine.predictForDisplay("I would ", " like", true).empty(),
                "gap preserves an editorial duplicate veto");

        // A blank list after a space may use the same adjacent evidence
        // as the next initial. The ordinary core and numeric panel stay fixed.
        const std::string paintings = "those old paintings ";
        const auto adjacentNext = engine.predictForDisplay(paintings, "", true);
        require(engine.predict(paintings, "", true).empty() && adjacentNext.size() == 2 &&
                adjacentNext[0].text == "are" && adjacentNext[0].score == 16 &&
                adjacentNext[1].text == "were" && adjacentNext[1].score == 11,
                "blank next-word list can recover adjacent evidence");
        for (const auto& item : adjacentNext) {
            const auto typed = engine.predictForDisplay(paintings + item.text[0], "", true);
            require(next(item) && !typed.empty() && completion(typed.front()) &&
                    typed.front().text == item.text.substr(1),
                    "every new word remains the first completion of its initial");
        }
        require(same(adjacentNext, engine.predictForDisplay("Earlier, " + paintings, "", true)),
                "only the last complete clause supplies the history");
        const std::string route = "our main route ";
        const auto singleNext = engine.predictForDisplay(route, "", true);
        require(engine.predict(route, "", true).empty() && singleNext.size() == 1 &&
                singleNext.front().text == "to" && singleNext.front().score == 36,
                "one strongly attested continuation can stand alone");
        for (const auto& left : {"paintings ", "old paintings ", "zzzxxx old paintings ",
                                 "those. old paintings ", "those, old paintings ",
                                 "those old paintings  ", "those  old paintings ",
                                 "THOSE OLD PAINTINGS ", "https://those old paintings ",
                                 "7 those old paintings ", "the red pencils ", "the three bells "})
            require(same(engine.predictForDisplay(left, "", true), engine.predict(left, "", true)),
                    "short, unsafe, unknown and weak histories cannot activate adjacent evidence");
        require(engine.predictForDisplay(paintings, "", true, true).empty(),
                "adjacent evidence stays outside the numeric panel");
        for (const auto& after : {" ", ".", " are", ", were", " next", ".com"})
            require(engine.predictForDisplay(paintings, after, true).empty(),
                    "no adjacent fill in a nonempty right context");

        // Reserve space for the simulated ASCII initial in the physical
        // line AND in the whole document. These limits count UTF-16 units.
        auto nextAt = [&](const std::string& prefix, bool allowed) {
            const auto query = prefix + paintings;
            const auto actual = engine.predictForDisplay(query, "", true);
            require(engine.predict(query, "", true).empty() &&
                    (allowed ? same(actual, adjacentNext) : actual.empty()),
                    "next word needs room for its initial, including earlier sentences");
        };
        nextAt(std::string(233, 'x') + ". ", true);
        nextAt(std::string(234, 'x') + ". ", false);
        nextAt(std::string(32746, 'x') + "\n", true);
        nextAt(std::string(32747, 'x') + "\n", false);
        nextAt(std::string(32744, 'x') + "🌙\n", true);
        nextAt(std::string(32745, 'x') + "🌙\n", false);

        std::cout<<"TOTAL "<<checks<<" PASS; shared core, generated corpus/dictionary, device NOT_RUN\n";
        return 0;
    }catch(const std::exception& error){
        std::cerr<<"FAIL "<<error.what()<<"\n";return 1;
    }
}
