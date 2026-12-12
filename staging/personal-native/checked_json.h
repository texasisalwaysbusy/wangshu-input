#pragma once
#include "../../third_party/nlohmann/json.hpp"
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace wangshu::checked_json {
// Check decoded object names before the DOM discards earlier occurrences.
// A raw NUL may be interpreted as end of input even with a sized string.
inline nlohmann::json parse(const std::string& bytes, int maxDepth) {
    if (bytes.find('\0') != std::string::npos)
        throw std::runtime_error("Unexpected zero byte in JSON");
    using Json = nlohmann::json;
    using Event = Json::parse_event_t;
    std::vector<std::set<std::string>> objects;
    auto check = [&](int depth, Event event, Json& value) {
        if (depth > maxDepth) throw std::runtime_error("JSON exceeds schema depth");
        if (event == Event::object_start) {
            objects.emplace_back();
        } else if (event == Event::key) {
            if (objects.empty() || !objects.back().insert(value.get_ref<const std::string&>()).second)
                throw std::runtime_error("Duplicate JSON object field");
        } else if (event == Event::object_end) {
            if (objects.empty()) throw std::runtime_error("Unexpected end of JSON object");
            objects.pop_back();
        }
        return true;
    };
    return Json::parse(bytes, check);
}
}
