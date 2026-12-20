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
static void validate(const std::vector<Candidate>& baseline,const std::vector<Candidate>& visible){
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
            validate(baseline,visible);
            alternates+=both(visible)&&!both(baseline);
            if(++scanned==256)break;
        }
        require(scanned==256&&alternates>0,"structural corpus sweep");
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
        const auto oneLetter = engine.predictForDisplay("a lot o", "", true);
        require(!oneLetter.empty() && oneLetter.front().text == "f",
                "two-word context supplies an append-only English completion");
        for (const auto& input : {"o", "lot o", "zzzzz lot o", "lot. o", "http://a lot o"})
            require(engine.predictForDisplay(input, "", true).empty(),
                    "one-letter completion requires safe multiword evidence");
        require(engine.predictForDisplay("a lot o", "f", true).empty(),
                "one-letter completion respects the interior caret");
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
        std::cout<<"TOTAL "<<checks<<" PASS; shared core, generated corpus/dictionary, device NOT_RUN\n";
        return 0;
    }catch(const std::exception& error){
        std::cerr<<"FAIL "<<error.what()<<"\n";return 1;
    }
}
