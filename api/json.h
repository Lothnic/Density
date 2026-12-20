#pragma once
// JSON from files a user can hand us (.lumen, .lrecipe, .lstock, library.json). nlohmann parses any
// nesting iteratively, but copying or walking the value recurses, so a document nested thousands deep
// overflows the stack. Deeper than jsonMaxDepth is a parse error (1.0 raises RecursionError).
#include <nlohmann/json.hpp>
#include <utility>

inline constexpr int jsonMaxDepth = 64;

template <class Json = nlohmann::json, class Input>
Json parseJson(Input&& in) {
    return Json::parse(std::forward<Input>(in), [](int depth, typename Json::parse_event_t, Json&) {
        if (depth > jsonMaxDepth) throw Json::parse_error::create(101, 0, "JSON nested too deeply", nullptr);
        return true;
    });
}
