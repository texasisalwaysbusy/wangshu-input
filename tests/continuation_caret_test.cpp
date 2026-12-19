#include "../core/engine.h"
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    wangshu::Engine engine;
    if (argc != 2 || !engine.load(argv[1])) return 2;
    unsigned checks = 0;
    unsigned failures = 0;
    auto check = [&](bool ok, const std::string& name) {
        ++checks;
        if (!ok) {
            ++failures;
            std::cout << "FAIL " << name << '\n';
        }
    };
    auto exercise = [&](bool english, const std::string& left, const std::string& right,
                        const std::string& available, const std::string& blocked) {
        const auto label = left + "|" + right;
        for (bool display : {false, true}) {
            const auto values = display ? engine.predictForDisplay(left, right, english)
                                        : engine.predict(left, right, english, 4);
            auto has = [&](const std::string& word) {
                return std::any_of(values.begin(), values.end(), [&](const auto& item) {
                    return item.text == word;
                });
            };
            if (!available.empty()) check(has(available), label + " need " + available);
            if (blocked == "*") check(values.empty(), label + " require empty");
            else if (!blocked.empty()) check(!has(blocked), label + " repeated " + blocked);
            if (display) {
                std::cout << "ROWS " << label;
                for (const auto& x : values) std::cout << " [" << x.text << "]";
                std::cout << '\n';
            }
        }
    };
    // A following whole word differs from another word sharing its start.
    exercise(true, "Thank you ", " forever", "for", "");
    exercise(true, "THANK YOU ", ",\tFORMAT", "FOR", "");
    exercise(true, "I would ", " likely", "like", "");
    exercise(true, "I want ", " tomorrow", "to", "");
    exercise(true, "I WANT ", "\t TOWARDS", "TO", "");
    exercise(true, "Thank you ", " for", "", "*");
    exercise(true, "Thank you ", " FOR!", "", "*");
    exercise(true, "Thank you ", ",\tfor your help.", "", "*");
    exercise(true, "I would ", "\t LIKE \tto do that", "", "*");
    exercise(true, "I would li", " KE!", "", "*");
    exercise(true, "I would li", " keyboard", "ke", "");
    exercise(true, "The weath", " ER.", "", "er");
    exercise(true, "The weath", " error", "er", "");
    exercise(true, "didn", ", ’t", "", "'t");
    exercise(true, "didn", ", ’s", "'t", "");
    exercise(true, "Good mor", " ning!", "", "*");
    exercise(true, "Good mor", " morning", "ning", "");
    exercise(false, "今天", "，天气很好。", "下午", "天气很好，适合散步。");
    exercise(false, "今天", "\t下午见", "天气", "下午我们一起讨论项目。");
    exercise(false, "换上太阳能电", "， 池", "", "池");
    exercise(false, "你想不想", "，一起去", "", "一起");
    exercise(false, "你想不想", "，先休息", "一起", "");
    // Only the left insertion may change. The host retains punctuation on the right.
    for (const auto& right : {".", ". Later", "!", "?", ", later", "。", "，明天", "\t！"}) {
        exercise(true, "Good mor", right, "ning", "ning.");
        exercise(true, "THANK YOU ", right, "FOR YOUR HELP", "FOR YOUR HELP.");
        exercise(true, "Could you ", right, "please check this", "please check this?");
        exercise(false, "今天", right, "天气很好，适合散步", "天气很好，适合散步。");
    }
    exercise(true, "Good mor", "", "ning.", "");
    exercise(true, "Good mor", "  ", "ning.", "");
    exercise(true, "Good mor", "\n!", "ning.", "");
    exercise(true, "Thank you ", "for", "", "*");
    exercise(true, "Thank you ", ".com", "", "*");
    exercise(true, "Thank you ", "...", "", "*");
    exercise(true, "https://example/Thank you ", "", "", "*");
    exercise(false, "今天", "天气", "", "*");
    exercise(false, "一个小", "时", "", "*");
    exercise(false, "今天", std::string("\xff", 1), "", "*");
    std::cout << "TOTAL " << checks << " FAILURES " << failures << '\n';
    return failures ? 1 : 0;
}
