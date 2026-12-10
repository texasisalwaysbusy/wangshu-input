#include "engine.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

static int checks=0;
static void check(bool value,const std::string& label) {
    if(!value)throw std::runtime_error(label);
    ++checks;std::cout<<"PASS "<<label<<'\n';
}
static std::vector<std::string> collect(const wangshu::Engine& e,const std::string& key,size_t limit=9) {
    std::vector<std::string> result;
    for(size_t page=0;page<=100;++page) {
        auto values=e.lookup(key,limit,page);
        for(const auto& value:values)result.push_back(value.text);
        if(values.size()<limit)break;
    }
    return result;
}
static size_t rank(const std::vector<std::string>& values,const std::string& expected) {
    auto at=std::find(values.begin(),values.end(),expected);
    return at==values.end()?0:static_cast<size_t>(at-values.begin())+1;
}
int main(int argc,char**argv) {
 try {
    wangshu::Engine e;check(argc==3&&e.load(argv[1]),"load frozen real dictionary");
    const auto originalCount=e.entries();
    auto cesh=collect(e,"cesh"),shortened=collect(e,"ceshy"),full=collect(e,"ceshiye");
    check(!cesh.empty()&&cesh.front()=="测试","existing cesh prefix stays usable");
    check(!shortened.empty(),"appending y no longer empties candidates");
    check(rank(shortened,"测试页")>0,"abbreviated phrase includes 测试页 without adding a dictionary entry");
    check(rank(full,"测试页")>0&&rank(full,"测试页")<=9,"full spelling offers 测试页 on first native page");
    std::cout<<"METRIC ceshy 测试页 rank="<<rank(shortened,"测试页")<<"; ceshiye rank="<<rank(full,"测试页")<<"; not a general language-quality score\n";
    check(collect(e,"cesh")==cesh,"backspace to cesh restores identical stateless candidates");
    check(collect(e,"CESHIYE")==full&&collect(e,"ce'shi'ye")==full,"case and established separator normalization");
    check(collect(e,"ceshy",50)==shortened&&collect(e,"ceshiye",50)==full,"page-size-independent composed ranking");
    check(std::set<std::string>(shortened.begin(),shortened.end()).size()==shortened.size(),"no duplicate candidates across abbreviation pages");
    check(collect(e,"ceshy")==shortened,"repeat query deterministic");
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"nh","你好"},{"shrf","输入法"},{"zhongwensrf","中文输入法"},{"nihaowoshishrf","你好我是输入法"},{"bjdx","北京大学"}}) {
        auto values=e.lookup(item.first);check(!values.empty()&&values.front().text==item.second,"independent mixed/initial spelling "+item.first);
    }
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{
            {"zsh","早上好"},{"mtj","明天见"},{"csh","城市化"},{"ggqc","公共汽车"}}) {
        auto firstPage=e.lookup(item.first);
        check(std::any_of(firstPage.begin(),firstPage.end(),
            [&](const auto& value){return value.text==item.second;}),
            "dictionary word survives pure-initial ranking "+item.first);
        check(collect(e,item.first)==collect(e,item.first,50),"pure-initial paging agrees "+item.first);
    }
    for (const auto& item : std::vector<std::pair<std::string, std::string>>{
            {"zshh", "早上好"}, {"shjsh", "设计师"}, {"chzhsh", "初中生"}}) {
        const auto values = collect(e, item.first);
        const auto place = rank(values, item.second);
        check(place > 0 && place <= 9, "whole word matches digraph initials " + item.first);
        check(values == collect(e, item.first, 50), "digraph initial paging agrees " + item.first);
    }
    const auto shortInitials = collect(e, "wsh");
    check(rank(shortInitials, "晚上好") > 0 && rank(shortInitials, "晚上好") <= 9,
          "three single-letter initials retain priority over two-syllable readings");
    check(e.lookup("nihao").front().text=="你好"&&e.lookup("shi").front().text=="是","exact common-word priorities unchanged");
    const auto partial = collect(e, "zhaoda");
    check(rank(partial, "招打") == 1 && rank(partial, "找到") == 2,
          "exact spelling retains first place while the next letter is pending");
    check(collect(e, "ZHAO'DA", 1) == partial && collect(e, "zhaoda", 50) == partial,
          "last-letter completion respects normalization and paging");
    check(rank(collect(e, "yijin"), "已经") == 2, "another last-letter completion");
    check(collect(e, "zhaoda`AI`") == std::vector<std::string>{"招打AI"},
          "explicit mixed segments keep their original alternatives");
    const auto variant = e.lookupFuzzyVariant("zhaoda");
    check(variant.size() == 1 && variant.front().text == "招打",
          "fuzzy variants do not add the final-letter tier");
    const auto common = e.lookupFuzzyVariant("jiuhui");
    check(common.size() >= 2 && common[1].text == "就会",
          "fuzzy variants retain attested common readings");
    check(e.lookupFuzzyVariant("").empty(), "empty fuzzy variant is ignored");
    const auto hui = collect(e, "jiuhui");
    const auto ba = collect(e, "jiuba");
    check(hui.front() == "酒会" && rank(hui, "就会") == 2,
          "attested two-syllable phrase follows the exact dictionary word");
    check(ba.size() >= 3 && ba[0] == "酒吧" && ba[1] == "九巴" && rank(ba, "就把") > 2,
          "preserve both exact entries before a contextual alternative");
    check(!rank(hui, "九挥") && !rank(ba, "酒八"), "unsupported pairs stay out");
    check(collect(e, "jiuhui", 1) == hui && collect(e, "jiuba", 2) == ba &&
          collect(e, "jiuba", 50) == ba, "exact and pair tiers have stable paging");
    check(!rank(collect(e, "shuihua"), "说话") && !rank(collect(e, "yinxing"), "银行"),
          "polyphonic characters do not create unsupported readings");
    const auto alternatives = collect(e, "yibu");
    check(rank(alternatives, "一部") && rank(alternatives, "一步") &&
          alternatives == collect(e, "yibu", 1), "multiple readings remain visible across pages");
    const auto glassOfWater = collect(e,"niyaohebeishui");
    check(rank(glassOfWater,"你要喝杯水")==1,"full spelling ranks an independently composed phrase first");
    check(collect(e,"niyaohebeishui",50)==glassOfWater,"contextual composition is independent of page size");
    auto mixed=e.lookup("ceshiye`test`shrf");
    check(!mixed.empty()&&mixed.front().text.find("test")!=std::string::npos,"explicit mixed literal segment remains exact");
    check(e.lookup("\\alpha").front().text=="α"&&e.lookup("\\X").front().text=="𝕏","symbol and non-BMP aliases unchanged");
    check(e.lookup("").empty()&&e.lookup("''").empty()&&e.lookup("ce shi").empty()&&e.lookup("ceshi1").empty()&&e.lookup("中").empty(),"invalid and empty input still rejected");
    check(e.lookup(std::string(129,'a')).empty()&&e.lookup("nihao",0).empty()&&e.lookup("nihao",51).empty()&&e.lookup("nihao",9,101).empty(),"public input/page bounds unchanged");
    check(e.lookup(std::string(33,'q')).empty(),"overlength abbreviation does not enter bounded fallback");
    check(!e.load(std::string(argv[2])+"/absent")&&e.entries()==originalCount&&collect(e,"ceshy")==shortened,"failed reload preserves all existing index state");
    std::mt19937 random(0x61ce5);
    auto start=std::chrono::steady_clock::now();
    for(int i=0;i<96;++i) {
        std::string key;const int size=1+static_cast<int>(random()%32);
        for(int k=0;k<size;++k)key+=static_cast<char>('a'+random()%26);
        auto values=e.lookup(key,50);
        std::set<std::string> seen;
        for(const auto& value:values) {
            if(value.text.size()>512||!seen.insert(value.text).second||wangshu::utf8(wangshu::utf16(value.text))!=value.text)
                throw std::runtime_error("bounded deterministic random probe failed");
        }
    }
    check(true,"96 fixed-seed random queries obey output bounds, Unicode and uniqueness");
    std::cout<<"METRIC random96_ms="<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<<"; Linux host only\n";
    const auto fixture=std::filesystem::u8path(argv[2]);
    check(!std::filesystem::exists(fixture),"synthetic fixture destination is new");
    std::filesystem::create_directories(fixture);
    std::ofstream dictionary(fixture/"pinyin.tsv");
    dictionary<<"ce\t测\t1000000\nshi\t试\t1100000\nye\t页\t900000\nceshi\t测试\t2000000\n"
              <<"ni\t你\t1200000\nhao\t好\t1200000\nnihao\t你好\t2000000\n"
              <<"shu\t输\t1200000\nru\t入\t1200000\nfa\t法\t1200000\nshurufa\t输入法\t2000000\n";
    dictionary.close();std::ofstream symbols(fixture/"symbols.tsv");symbols<<"alpha\tα\tgreek\t阿尔法\n";symbols.close();
    wangshu::Engine simple;check(simple.load(fixture.string()),"independent synthetic dictionary loads");
    check(simple.lookup("ceshy").front().text=="测试页"&&simple.lookup("ceshiye").front().text=="测试页","same generic parser works with independent fixture frequencies");
    check(simple.lookup("shrf").front().text=="输入法","synthetic fixture exercises unrelated mixed shorthand");
    std::ofstream extra(fixture/"pinyin.tsv", std::ios::app);
    // Nine literal rows collapse to three values. Scores saturate after the
    // prefix penalty; new words must still follow all three original positions.
    for (const auto& tail : {"a", "b", "c"})
        for (const auto& word : {"甲", "甲乙", "甲丙"})
            extra << "shurf" << tail << "\t" << word << "\t-2147483648\n";
    extra << "shurufa\t𠀀入法\t2147483647\nshurufa\t😀入法\t2147483647\n";
    extra.close();
    check(simple.load(fixture.string()), "sparse synthetic dictionary loads");
    const auto sparse = collect(simple, "shurf");
    const std::vector<std::string> expectedSparse = {"甲", "甲丙", "甲乙", "𠀀入法", "输入法"};
    check(sparse == expectedSparse, "distinct literal tier preserves saturated order and admits only three Han scalars");
    check(collect(simple, "shurf", 1) == sparse && collect(simple, "shurf", 2) == sparse &&
          collect(simple, "shurf", 50) == sparse, "sparse literal and mixed-word tiers agree across page boundaries");
    const auto longFixture=fixture/"long-candidates";
    std::filesystem::create_directories(longFixture);
    std::filesystem::copy_file(fixture/"pinyin.tsv",longFixture/"pinyin.tsv");
    std::filesystem::copy_file(fixture/"symbols.tsv",longFixture/"symbols.tsv");
    std::string longPrefix,longSuffix;
    for(int i=0;i<100;++i){longPrefix+="甲";longSuffix+="乙";}
    std::ofstream longWords(longFixture/"pinyin.tsv",std::ios::app);
    longWords<<"nihao\t"<<longPrefix<<"\t2200000\nhao\t"<<longSuffix<<"\t2100000\n";
    longWords.close();wangshu::Engine longEngine;
    check(longEngine.load(longFixture.string()),"long-candidate fixture loads independently");
    check(rank(collect(longEngine,"nihh"),longPrefix+"好")>0,"oversized best suffix does not hide a later short valid combination");
    check(rank(collect(longEngine,"nihaohao"),longPrefix+"好")>0,"full-spelling composition enforces length without dropping shorter alternatives");
    check(e.load(argv[1])&&collect(e,"ceshy")==shortened,"successful dictionary reload rebuilds consistent index");
    std::cout<<"TOTAL "<<checks<<" PASS; portable C++ only; no Android/device/Windows acceptance\n";return 0;
 }catch(const std::exception& failure){std::cerr<<"FAIL "<<failure.what()<<'\n';return 1;}
}
