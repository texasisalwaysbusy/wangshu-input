// Shared engine display checks only. No host input, clipboard or settings.
#include "../core/engine.h"
#include "../core/context_predictions.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <tuple>

namespace table {
struct Evidence { uint64_t key; char16_t token[5]; uint16_t count; };
#include "han_evidence.inc"
std::u16string unpack(uint64_t key) {
    std::u16string out;
    while (key) {
        out.insert(out.begin(),static_cast<char16_t>(key&65535));
        key >>= 16;
    }
    return out;
}
}

using namespace wangshu;
static size_t checks,errors;
static void require(bool yes,const char* msg) {
    ++checks;
    if (!yes && ++errors <= 6) std::cerr<<"FAIL "<<msg<<'\n';
}

int main(int argc,char**argv) {
    Engine e;
    if(argc!=2 || !e.load(argv[1])) return 2;
    std::ifstream lex(std::string(argv[1])+"/pinyin.tsv");
    if (!lex) return 3;
    size_t occupied=0;
    std::set<std::u16string> words;
    std::string line;
    while(std::getline(lex,line)) {
        const auto first=line.find('\t'),second=line.find('\t',first+1);
        if (first==std::string::npos || second==std::string::npos) continue;
        auto word=utf16(line.substr(first+1,second-first-1));
        if(word.size()>=3 && word.size()<=6 &&
                std::all_of(word.begin(),word.end(),local_prediction::han))
            words.insert(std::move(word));
    }
    for (const auto& word:words) for (size_t i=2;i<word.size();++i) {
        const auto a=utf8(word.substr(0,i)),b=utf8(word.substr(i));
        require(e.predictForDisplay(a,b).empty(),"never insert inside a complete entry");
        ++occupied;
    }
    require(occupied>65000 && lex.eof(),"production lexicon");
    uint64_t last=0;
    unsigned observed=0,muted=0,others=0;
    for(const auto& v:table::gaps) {
        const auto key=table::unpack(v.key);
        require(key.size()==4 && v.key>last && v.count>=2,"distinct gap key and support");
        last=v.key;
        const auto a=utf8(key.substr(0,2)),b=utf8(key.substr(2));
        const auto value=utf8(v.token);
        auto candidates=e.predictForDisplay(a,b);
        require(candidates.size()<=1,"no ambiguous gap");
        if(candidates.empty()) ++muted;
        else if(candidates.front().annotation=="语料补全") {
            require(candidates.front().text==value && candidates.front().score==v.count,"exact source");
            ++observed;
        } else ++others;
        for (const auto& x:std::vector<std::pair<std::string,std::string>>{
            {a,b+"@site"}, {"http://site/"+a,b}, {a,b+"1"}, {a,b+"/file"}, {a,b+"🚇"},
            {a,b+"́"}, {"#"+a,b},{a,b+std::string("\xff",1)}, {a,b+"\n"+a}}) {
            require(e.predictForDisplay(x.first,x.second).empty(),"unsafe context rejected");
        }
        require(e.predictForDisplay(a,b,true).empty(),"English isolation");
        require(e.predictForDisplay(a,b,false,true).empty(),"numeric isolation");
    }
    require(observed>0,"new two-sided context path reachable");
    last=0;
    unsigned tested=0;
    for(const auto& row:table::followers) {
        require(row.key>=last && row.count>=2,"ordered next evidence");
        if(last==row.key)continue;
        last=row.key;
        const auto a=utf8(table::unpack(row.key));
        const auto baseline=e.predict(a,"",false,4);
        const auto display=e.predictForDisplay(a,"");
        require(display.size()<=8,"visible count");
        if(!baseline.empty()) require(!display.empty() && display.front().text==baseline.front().text &&
                display.front().annotation==baseline.front().annotation &&
                display.front().score==baseline.front().score,"primary candidate preserved");
        std::set<std::string> unique;
        for(const auto& x:display) {
            require(unique.insert(x.text).second,"one row per offered text");
            require(!x.text.empty() && utf8(utf16(x.text))==x.text,"valid text");
        }
        for (const auto& expected:baseline) require(std::any_of(display.begin(),display.end(),
            [&](const Candidate& got){return got.text==expected.text &&
                got.annotation==expected.annotation && got.score==expected.score;}),"base choice preserved");
        ++tested;
    }
    std::cout<<"occupied="<<occupied<<" corpusGaps="<<observed<<" other="<<others
             <<" suppressed="<<muted<<" nextContexts="<<tested<<" checks="<<checks
             <<" errors="<<errors<<'\n';
    return errors ? 1 : 0;
}
