// src/llm.cpp — Chat Completions 客户端实现
#include "llm.h"
#include "http_client.h"
#include "util.h"
#include <cstdio>

using nlohmann::json;

namespace qq {

void Llm::configure(const std::string& base_url, const std::string& api_key, const std::string& model,
                    int timeout_sec, double temperature, int max_tokens) {
    base_ = base_url;
    key_ = trim(api_key);
    model_ = model.empty() ? "deepseek-v4-flash" : model;
    timeout_ = timeout_sec > 0 ? timeout_sec : 120;
    temp_ = temperature;
    max_tokens_ = max_tokens;
}

std::string Llm::endpoint() const {
    std::string b = base_;
    while (!b.empty() && b.back() == '/') b.pop_back();
    return b + "/chat/completions";
}

std::string Llm::chat(const json& messages, bool json_mode, std::string& err, LlmUsage* usage) {
    err.clear();
    if (key_.empty()) { err = "未配置 API Key"; return ""; }

    auto build_body = [&](bool jm) {
        json body;
        body["model"] = model_;
        body["messages"] = messages;
        body["temperature"] = temp_;
        body["stream"] = false;
        if (max_tokens_ > 0) body["max_tokens"] = max_tokens_;
        if (jm) body["response_format"] = { {"type", "json_object"} };
        return body.dump();
    };

    std::map<std::string, std::string> headers;
    headers["Authorization"] = "Bearer " + key_;

    HttpResponse r = http_post_json(endpoint(), build_body(json_mode), timeout_, headers);
    // 有些端点不支持 response_format：400 时降级重试一次
    if (r.status == 400 && json_mode) {
        r = http_post_json(endpoint(), build_body(false), timeout_, headers);
    }
    if (!r.err.empty()) { err = r.err; return ""; }
    if (r.status != 200) {
        err = "HTTP " + std::to_string(r.status) + ": " + utf8_truncate(r.body, 300);
        return "";
    }
    json j = json::parse(r.body, nullptr, false);
    if (j.is_discarded()) { err = "响应不是合法 JSON"; return ""; }
    if (usage && j.contains("usage") && j["usage"].is_object()) {
        usage->prompt_tokens = j["usage"].value("prompt_tokens", 0);
        usage->completion_tokens = j["usage"].value("completion_tokens", 0);
    }
    if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
        auto& c0 = j["choices"][0];
        if (c0.contains("message") && c0["message"].contains("content") && c0["message"]["content"].is_string()) {
            return c0["message"]["content"].get<std::string>();
        }
    }
    err = "响应中缺少 choices/message";
    return "";
}

bool Llm::chat_stream(const json& messages, const std::function<bool(const std::string&)>& on_delta,
                      std::string& err, LlmUsage* usage) {
    err.clear();
    if (key_.empty()) { err = "未配置 API Key"; return false; }

    json body;
    body["model"] = model_;
    body["messages"] = messages;
    body["temperature"] = temp_;
    body["stream"] = true;
    if (max_tokens_ > 0) body["max_tokens"] = max_tokens_;

    std::map<std::string, std::string> headers;
    headers["Authorization"] = "Bearer " + key_;

    std::string buf;
    bool aborted = false;
    std::string perr;
    size_t out_bytes = 0;
    if (usage) *usage = LlmUsage();

    bool ok = http_post_json_stream(endpoint(), body.dump(), timeout_, headers,
        [&](const char* data, size_t n) -> bool {
            buf.append(data, n);
            size_t pos;
            while ((pos = buf.find('\n')) != std::string::npos) {
                std::string line = buf.substr(0, pos);
                buf.erase(0, pos + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("data:", 0) != 0) continue;
                std::string payload = trim(line.substr(5));
                if (payload.empty()) continue;
                if (payload == "[DONE]") continue;
                json j = json::parse(payload, nullptr, false);
                if (j.is_discarded()) continue;
                if (usage && j.contains("usage") && j["usage"].is_object()) {
                    usage->prompt_tokens = j["usage"].value("prompt_tokens", usage->prompt_tokens);
                    usage->completion_tokens = j["usage"].value("completion_tokens", usage->completion_tokens);
                }
                if (j.contains("error")) { perr = utf8_truncate(j["error"].dump(), 300); continue; }
                if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
                    auto& c0 = j["choices"][0];
                    if (c0.contains("delta") && c0["delta"].is_object()) {
                        auto& d = c0["delta"];
                        if (d.contains("content") && d["content"].is_string()) {
                            std::string piece = d["content"].get<std::string>();
                            out_bytes += piece.size();
                            if (!piece.empty() && !on_delta(piece)) { aborted = true; return false; }
                        }
                    }
                }
            }
            return true;
        }, perr, buf);

    // 大多数兼容端点不会在流里给 usage；按 4 字节 ≈ 1 token 估算，至少让每日额度能生效。
    if (usage && usage->prompt_tokens == 0 && usage->completion_tokens == 0) {
        usage->prompt_tokens = (int)(body["messages"].dump().size() / 4) + 1;
        usage->completion_tokens = (int)(out_bytes / 4) + 1;
    }

    if (aborted) { err = "aborted"; return false; }
    if (!ok) { err = perr.empty() ? "请求失败" : perr; return false; }
    if (!perr.empty()) { err = perr; return false; }
    return true;
}

} // namespace qq
