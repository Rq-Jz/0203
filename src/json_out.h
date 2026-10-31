// src/json_out.h — BriefRow / DetailRow 的 JSON 输出（管线和 HTTP 层共用）
#pragma once
#include "json.hpp"
#include "store.h"

namespace qq {

inline nlohmann::json brief_json(const BriefRow& r) {
    nlohmann::json j;
    j["id"] = r.id;
    j["title"] = r.title;
    j["summary"] = r.summary;
    j["category"] = r.category;
    nlohmann::json tags = nlohmann::json::parse(r.tags_json, nullptr, false);
    j["tags"] = tags.is_array() ? tags : nlohmann::json::array();
    j["importance"] = r.importance;
    j["emoji"] = r.emoji;
    j["source"] = { {"name", r.source_name}, {"official", r.source_official != 0}, {"url", r.source_url} };
    j["published"] = r.published;
    j["day"] = r.day;
    j["created_at"] = r.created_at;
    j["has_detail"] = r.has_detail;
    j["read"] = r.read != 0;
    j["starred"] = r.starred != 0;
    return j;
}

inline nlohmann::json detail_json(const DetailRow& d) {
    nlohmann::json j;
    j["body_md"] = d.body_md;
    nlohmann::json kp = nlohmann::json::parse(d.keypoints_json, nullptr, false);
    j["key_points"] = kp.is_array() ? kp : nlohmann::json::array();
    nlohmann::json gl = nlohmann::json::parse(d.glossary_json, nullptr, false);
    j["glossary"] = gl.is_array() ? gl : nlohmann::json::array();
    j["difficulty"] = d.difficulty;
    j["created_at"] = d.created_at;
    return j;
}

} // namespace qq
