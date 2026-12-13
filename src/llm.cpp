// src/llm.cpp — Chat Completions 客户端实现
#include "llm.h"
#include "http_client.h"
#include "util.h"
#include <cstdio>
#include <limits>

using nlohmann::json;

namespace qq {

static void read_reported_usage(const json& j, LlmUsage* usage) {
    if (!usage || !j.contains("usage") || !j["usage"].is_object()) return;
    const auto& u = j["usage"];
    if (!u.contains("prompt_tokens") || !u["prompt_tokens"].is_number_integer() ||
        !u.contains("completion_tokens") || !u["completion_tokens"].is_number_integer()) return;
    auto p = u["prompt_tokens"].get<long long>();
    auto c = u["completion_tokens"].get<long long>();
    if (p < 0 || c < 0 || p > std::numeric_limits<int>::max() || c > std::numeric_limits<int>::max()) return;
    usage->reported = true;
    usage->prompt_tokens = static_cast<int>(p);
    usage->completion_tokens = static_cast<int>(c);
}

// 剥离 Qwen3 / DeepSeek-R1 等推理模型可能输出的 <think>...</think> 思考段，
// 避免污染结构化 JSON 解析与研究叙事。
static std::string strip_think_tags(const std::string& raw) {
    if (raw.find("<think>") == std::string::npos) return raw;
    std::string out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t open = raw.find("<think>", pos);
        if (open == std::string::npos) {
            out.append(raw, pos, std::string::npos);
            break;
        }
        out.append(raw, pos, open - pos);
        size_t close = raw.find("</think>", open + 7);
        if (close == std::string::npos) break;
        pos = close + 8;
    }
    return trim(out);
}

static bool is_local_qwen3_hybrid(const std::string& base, const std::string& model) {
    std::string b = to_lower(base);
    if (b.find("127.0.0.1") == std::string::npos && b.find("localhost") == std::string::npos)
        return false;
    std::string m = to_lower(model);
    if (m.find("qwen3") == std::string::npos) return false;
    if (m.find("thinking") != std::string::npos || m.find("instruct") != std::string::npos)
        return false;
    return true;
}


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
    if (usage) *usage = LlmUsage();
    if (key_.empty()) { err = "未配置 API Key"; return ""; }

    auto build_body = [&](bool jm, bool disable_think) {
        json body;
        body["model"] = model_;
        body["messages"] = messages;
        body["temperature"] = temp_;
        body["stream"] = false;
        if (max_tokens_ > 0) body["max_tokens"] = max_tokens_;
        if (jm) body["response_format"] = { {"type", "json_object"} };
        if (disable_think) body["think"] = false;
        return body.dump();
    };

    std::map<std::string, std::string> headers;
    headers["Authorization"] = "Bearer " + key_;

    bool disable_think = is_local_qwen3_hybrid(base_, model_);
    HttpResponse r = http_post_json(endpoint(), build_body(json_mode, disable_think), timeout_, headers);
    // 有些端点不支持 response_format 或 think 字段：400 时降级重试一次
    if (r.status == 400 && (json_mode || disable_think)) {
        r = http_post_json(endpoint(), build_body(false, false), timeout_, headers);
    }
    if (!r.err.empty()) { err = r.err; return ""; }
    if (r.status != 200) {
        err = "HTTP " + std::to_string(r.status) + ": " + utf8_truncate(r.body, 300);
        return "";
    }
    json j = json::parse(r.body, nullptr, false);
    if (j.is_discarded()) { err = "响应不是合法 JSON"; return ""; }
    read_reported_usage(j, usage);
    if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
        auto& c0 = j["choices"][0];
        if (c0.contains("message") && c0["message"].contains("content") && c0["message"]["content"].is_string()) {
            return strip_think_tags(c0["message"]["content"].get<std::string>());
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
    body["stream_options"] = {{"include_usage", true}};
    if (max_tokens_ > 0) body["max_tokens"] = max_tokens_;

    std::map<std::string, std::string> headers;
    headers["Authorization"] = "Bearer " + key_;

    std::string buf;
    bool aborted = false;
    bool in_think = false;
    std::string think_tail;
    std::string perr;
    size_t out_bytes = 0;
    if (usage) *usage = LlmUsage();

    auto emit_filtered = [&](const std::string& raw_piece) -> bool {
        think_tail += raw_piece;
        while (!think_tail.empty()) {
            if (in_think) {
                size_t close = think_tail.find("</think>");
                if (close == std::string::npos) {
                    if (think_tail.size() > 8) think_tail.erase(0, think_tail.size() - 8);
                    return true;
                }
                think_tail.erase(0, close + 8);
                in_think = false;
                while (!think_tail.empty() && (think_tail[0] == '\n' || think_tail[0] == '\r'))
                    think_tail.erase(0, 1);
            } else {
                size_t open = think_tail.find("<think>");
                if (open != std::string::npos) {
                    if (open > 0) {
                        std::string out = think_tail.substr(0, open);
                        out_bytes += out.size();
                        if (!on_delta(out)) { aborted = true; return false; }
                    }
                    think_tail.erase(0, open + 7);
                    in_think = true;
                } else {
                    size_t hold = 0;
                    for (size_t k = 1; k < 7 && k <= think_tail.size(); ++k) {
                        if (std::string("<think>").compare(0, k, think_tail, think_tail.size() - k, k) == 0)
                            hold = k;
                    }
                    size_t emit_n = think_tail.size() - hold;
                    if (emit_n > 0) {
                        std::string out = think_tail.substr(0, emit_n);
                        think_tail.erase(0, emit_n);
                        out_bytes += out.size();
                        if (!on_delta(out)) { aborted = true; return false; }
                    }
                    return true;
                }
            }
        }
        return true;
    };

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
                read_reported_usage(j, usage);
                if (j.contains("error")) { perr = utf8_truncate(j["error"].dump(), 300); continue; }
                if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
                    auto& c0 = j["choices"][0];
                    if (c0.contains("delta") && c0["delta"].is_object()) {
                        auto& d = c0["delta"];
                        if (d.contains("content") && d["content"].is_string()) {
                            std::string piece = d["content"].get<std::string>();
                            if (!piece.empty() && !emit_filtered(piece)) return false;
                        }
                    }
                }
            }
            return true;
        }, perr, buf);
    if (!aborted && !in_think && !think_tail.empty()) {
        out_bytes += think_tail.size();
        if (!on_delta(think_tail)) aborted = true;
    }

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
