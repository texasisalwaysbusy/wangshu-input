#include "../core/engine.h"
#include "../core/local_predictions.h"
#include "../core/numeric_suffix.h"
#include <iostream>
#include <vector>
#include <string>
#include <algorithm>

int main(int argc, char** argv) {
#ifndef WANGSHU_UNIT_ONLY
    wangshu::Engine engine;
    if (argc != 2 || !engine.load(argv[1])) return 2;
#else
    (void)argc;
    (void)argv;
#endif
    unsigned count = 0, failures = 0;
    auto probe = [&](bool english, const std::u16string& left, const std::u16string& right,
                     const std::u16string& need, const std::u16string& ban, bool numeric = false) {
        std::vector<std::u16string> visible;
        if (numeric) {
            const auto word = wangshu::numeric_suffix::suggest(left, right);
            if (!word.empty()) visible.emplace_back(word);
        } else {
            for (const auto& row : wangshu::local_prediction::suggest(left, right, english, 4))
                visible.push_back(row.suffix);
        }
        const auto id = ++count;
        auto check = [&](const char* path, const auto& list) {
            auto has = [&](const auto& text) {
                return std::find(list.begin(), list.end(), text) != list.end();
            };
            const bool ok = (need.empty() || has(need)) &&
                            (ban.empty() || (ban == u"*" ? list.empty() : !has(ban)));
            if (!ok) ++failures;
            std::cout << path << ' ' << id << ' ' << (ok ? "PASS" : "FAIL");
            for (const auto& row : list) {
                std::cout << " [";
                for (const auto unit : row) std::cout << std::hex << unsigned(unit) << ',';
                std::cout << std::dec << ']';
            }
            std::cout << '\n';
        };
        check("unit", visible);
#ifndef WANGSHU_UNIT_ONLY
        visible.clear();
        for (auto& row : engine.predictForDisplay(wangshu::utf8(left), wangshu::utf8(right), english, numeric))
            visible.push_back(wangshu::utf16(row.text));
        check("engine", visible);
#endif
    };
    probe(true,u"Thanks ",u" me know.",u"for letting",u"for letting me know.");
    probe(true,u"THANKS ",u"\t Me  KNOW!",u"FOR LETTING",u"FOR LETTING ME KNOW.");
    probe(true,u"Thanks ",u" know",u"for letting me",u"for letting me know.");
    probe(true,u"Thanks ",u" letting me know.",u"for",u"for letting me know.");
    probe(true,u"Thank you ",u" your help.",u"for",u"for your help.");
    probe(true,u"Thank you ",u" HELP!",u"for your",u"for your help.");
    probe(true,u"I would ",u" the project.",u"like to discuss",u"like to discuss the project.");
    probe(true,u"I would li",u" the project!",u"ke to discuss",u"ke to discuss the project.");
    probe(true,u"Could you ",u" this.",u"please check",u"please check this?");
    probe(true,u"Please check ",u" file.",u"the attached",u"the attached file.");
    probe(false,u"今天",u"，适合散步。",u"天气很好",u"天气很好，适合散步");
    probe(false,u"今天",u" 适合散步。",u"天气很好",u"天气很好，适合散步。");
    probe(false,u"今天",u" 一起讨论项目。",u"下午我们",u"下午我们一起讨论项目。");
    probe(false,u"明天",u" 我们开会。",u"上午",u"上午我们开会。");
    probe(false,u"今天的 ",u" 在下午。",u"meeting 安排",u"meeting 安排在下午。");
    probe(true,u"Thanks ",u" knowledge.",u"for letting me know.",u"for letting me");
    probe(true,u"Thanks ",u" know-how",u"for letting me know.",u"for letting me");
    probe(true,u"Thanks ",u"\nme know.",u"for letting me know.",u"for letting");
    probe(true,u"Thank you ",u" helpful",u"for your help.",u"for your");
    probe(true,u"Thank you ",u" forever",u"for",u"");
    probe(true,u"Thank you ",u"\tFOR!",u"",u"*");
    probe(true,u"Good mor",u".",u"ning",u"ning.");
    probe(true,u"Thank you ",u"your help.",u"",u"*");
    probe(true,u"Thank you ",u".com",u"",u"*");
    probe(false,u"今天",u"天气很好。",u"",u"*");
    probe(false,u"今天",u"，天气很好",u"下午",u"天气很好，适合散步");
    probe(false,u"今天",u"\n适合散步。",u"天气很好，适合散步。",u"天气很好");
    probe(false,u"日期：2026",u"，年",u"",u"*",true);
    probe(false,u"日期：2026年12",u"，开会",u"月",u"",true);
    probe(true,u"Time: 15",u" :",u"",u"*",true);
    probe(true,u"Time: 15",u" ready",u":",u"",true);
    probe(true,u"ISO date: 2026",u" -12",u"",u"*",true);
    probe(true,u"ISO date: 2026",u" ",u"-",u"",true);
    probe(false,u"日期：2024",u"2月29日",u"年",u"",true);
    probe(false,u"日期：2028年6",u"30日",u"月",u"",true);
    probe(true,u"ISO date: 2026",u"11-07",u"-",u"",true);
    probe(true,u"ISO date: 2026-03",u"19",u"-",u"",true);
    probe(false,u"时间：7",u"2分",u"时",u"",true);
    probe(false,u"时间：08时55",u"04秒",u"分",u"",true);
    probe(true,u"Time: 22",u"09",u":",u"",true);
    probe(true,u"Time: 01:09",u"43",u":",u"",true);
    probe(false,u"日期：2023",u"2月29日",u"",u"*",true);
    probe(true,u"ISO date: 2040-04",u"31",u"",u"*",true);
    probe(false,u"时间：24",u"09分",u"",u"*",true);
    probe(true,u"Time: 15",u"60",u"",u"*",true);
    // Horizontal padding and one sentence terminator may follow a labelled
    // value. Do not treat a longer line as a completed date or time.
    probe(false,u"日期：2024",u"2月29日。",u"年",u"",true);
    probe(false,u"日期：2028年6",u"30日\t ",u"月",u"",true);
    probe(true,u"ISO date: 2026",u"11-07. \r\nnext",u"-",u"",true);
    probe(true,u"ISO date: 2026-03",u"19! ",u"-",u"",true);
    probe(false,u"时间：7",u"02分05秒？ ",u"时",u"",true);
    probe(false,u"时间：08时55",u"04秒！",u"分",u"",true);
    probe(true,u"Time: 22",u"09?",u":",u"",true);
    probe(true,u"Time: 01:09",u"43.\t",u":",u"",true);
    probe(true,u"Time: 07",u"09."+std::u16string(13,u' ')+u"\nnext",u":",u"",true);
    probe(true,u"Time: 07",u"09."+std::u16string(14,u' ')+u"\nnext",u"",u"*",true);
    probe(false,u"日期：2023",u"2月29日。",u"",u"*",true);
    probe(true,u"Time: 01",u"60.",u"",u"*",true);
    for (const auto& right : {u"09.5", u"09...", u"09. note", u"09 6", u"09 .", u"09Z",
                              u"09.             x", u"09.             \t\n"}) {
        probe(true,u"Time: 01",right,u"",u"*",true);
    }
    probe(true,u"Time: 01",u"09. ",u"",u"*");
    probe(false,u"日期：2024",u"2月29日。",u"",u"*");
    // A Chinese date may already have a numeric separator. Fill the
    // missing mark only, and keep the explicit ISO label strict.
    probe(false,u"日期：2026-11",u"",u"-",u"",true);
    probe(false,u"日期：2026/11",u"，备注",u"/",u"",true);
    probe(true,u"Date: 2026",u"",u"-",u"",true);
    probe(true,u"DATE: 2026/11",u"",u"/",u"",true);
    probe(false,u"日期：2024",u"02-29",u"-",u"",true);
    probe(false,u"日期：2000/02",u"29。",u"/",u"",true);
    probe(true,u"date: 2028",u"06/30.",u"/",u"",true);
    probe(true,u"Date: 2028-06",u"30!\r\nrest",u"-",u"",true);
    probe(true,u"日期：2024-03",u"01",u"-",u"",true);
    for (const auto& bad : {u"02-29",u"02/29",u"2/28",u"01-0",u"06-31",u"12-31Z",u"11/02/03"})
        probe(false,u"日期：1900",bad,u"",u"*",true);
    for (const auto& bad : {u"Date: 2028/13",u"Date: 01/02",u"日期：2026-0",u"日期：2026-1",
                            u"日期：2025-02-28",u"ISO date: 2025/02",u"URL: http://Date: 2026",
                            u"Date: 0000",u"Date: 2025-01-",u"Date: 2025/01/01"})
        probe(true,bad,u"",u"",u"*",true);
    probe(false,u"日期：2026",u" -03",u"",u"*",true);
    probe(false,u"日期：2026年12",u" /01",u"",u"*",true);
    probe(false,u"日期：2024",u"02-29",u"",u"*");
    probe(true,u"Date: 2026/01",u"",u"",u"*");
    // Colon-delimited clocks after a Chinese time label. No arbitrary
    // one-digit minute, mixed separators or inference from bare numbers.
    probe(false,u"时间：14",u"30",u":",u"",true);
    probe(false,u"时间：9",u"02:04",u":",u"",true);
    probe(false,u"时间：08:30",u"57",u":",u"",true);
    probe(false,u"时间：23：59",u"58。",u"：",u"",true);
    probe(true,u"时间：00",u"00：00",u"：",u"",true);
    probe(true,u"Time: 07：03",u"49",u"：",u"",true);
    probe(false,u"时间：14",u"7",u"",u"*",true);
    probe(false,u"时间：14",u" :30",u"",u"*",true);
    probe(false,u"时间：14",u" 30",u"",u"*",true);
    probe(false,u"时间：14",u"：30",u"",u"*",true);
    probe(false,u"时间：14",u"60:11",u"",u"*",true);
    probe(false,u"时间：14",u"32：60",u"",u"*",true);
    probe(false,u"时间：24",u"00",u"",u"*",true);
    probe(false,u"时间：08:30",u"99",u"",u"*",true);
    probe(false,u"时间：08:30",u"14秒",u"",u"*",true);
    probe(false,u"时间：08",u"30:08秒",u"",u"*",true);
    probe(false,u"时间：14",u"30",u"",u"*");
    probe(false,u"08:30",u"14",u"",u"*",true);
    // A percent sign is an explicit suffix, not an arithmetic operation.
    probe(false,u"百分比：78",u"",u"%",u"",true);
    probe(false,u"百分比： 0.0625",u"，备注",u"%",u"",true);
    probe(true,u"Percentage: 100.00",u" ready",u"%",u"",true);
    probe(true,u"Percentage: 0",u"\nnext",u"%",u"",true);
    probe(true,u"  PERCENTAGE:\t37.5",u"",u"%",u"",true);
    for (const auto& bad : {u"百分比：100.01",u"百分比：123",u"百分比：09",u"百分比：1.",
                            u"百分比：.9",u"百分比：1.00000",u"百分比：3/4",u"Percentage: -1",
                            u"Percentage: 2+3",u"Percentage: 12%",u"Percentage: 2 3",
                            u"2+2=",u"20",u"PIN: 88",u"Amount: 23",u"http://percentage: 99"})
        probe(true,bad,u"",u"",u"*",true);
    for (const auto& right : {u"%",u"％",u" %",u" ％",u"0",u".05",u" 09",u"，50",u"\t/6"})
        probe(false,u"百分比：12",right,u"",u"*",true);
    probe(true,u"Percentage: 20",u"",u"",u"*");
    std::cout << "contexts " << count << " failures " << failures << '\n';
    return failures ? 1 : 0;
}
