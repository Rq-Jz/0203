// src/model_router.cpp — 本地/云端模型路由实现
#include "model_router.h"
#include "util.h"
#include <vector>

using nlohmann::json;

namespace qq {

static bool contains_any(const std::string& s, std::initializer_list<const char*> keys) {
    for (const char* k : keys)
        if (s.find(k) != std::string::npos) return true;
    return false;
}

ModelRouter::ModelRouter(Config& cfg, Store& store) : cfg_(cfg), store_(store) {
    cloud_.configure(cfg_.llm.base_url, cfg_.llm.api_key, cfg_.llm.model,
                     cfg_.llm.timeout_seconds, cfg_.llm.temperature);
    local_.configure(cfg_.local_llm.base_url, cfg_.local_llm.api_key, cfg_.local_llm.model,
                     cfg_.local_llm.timeout_seconds, cfg_.local_llm.temperature,
                     cfg_.local_llm.max_tokens);
}

bool ModelRouter::local_task(const std::string& task) const {
    // 这些任务输入短、输出结构化，7B 模型足够，放本地省钱
    static const char* kLocal[] = {
        "extract", "summarize", "extract_claims", "profile",
        // 方向引擎默认本地优先；置信度不足时由 DirectionEngine 显式升级云端。
        // 追问拆题同样本地优先，校验不过才升级。
        "plan_direction", "plan_followup", "relate", "direction_narrative"
    };
    for (const char* t : kLocal)
        if (task == t) return true;
    return false;
}

bool ModelRouter::local_usable() {
    return cfg_.local_llm.enabled && local_.ready();
}

bool ModelRouter::cloud_usable() {
    if (!cfg_.budget.cloud_enabled || !cloud_.ready()) return false;
    if (now_epoch() < cloud_cool_until_.load()) return false;
    if (cfg_.budget.on_exhausted == "cloud") return true;   // 明确要求超预算也继续
    int p = 0, c = 0;
    store_.tokens_today(p, c, "cloud");
    if (p >= cfg_.budget.daily_prompt_tokens) return false;
    if (c >= cfg_.budget.daily_completion_tokens) return false;
    return true;
}

std::string ModelRouter::choose(const std::string& task) {
    bool prefer_local = local_task(task);
    auto it = cfg_.task_models.find(task);
    if (it != cfg_.task_models.end()) {
        if (it->second == "local") prefer_local = true;
        else if (it->second == "cloud") prefer_local = false;
    }
    bool lu = local_usable();
    bool cu = cloud_usable();
    if (prefer_local) {
        if (lu) return "local";
        if (cu) return "cloud";
    } else {
        if (cu) return "cloud";
        if (lu) return "local";
    }
    return "";
}

std::string ModelRouter::lane(const std::string& task) {
    return choose(task);
}

bool ModelRouter::ready(const std::string& task) {
    if (task.empty()) return local_usable() || cloud_usable();
    return !choose(task).empty();
}

std::string ModelRouter::model(const std::string& task) {
    if (task.empty())
        return cloud_usable() ? cloud_.model() : local_.model();
    std::string l = choose(task);
    if (l == "local") return local_.model();
    if (l == "cloud") return cloud_.model();
    return cloud_.ready() ? cloud_.model() : local_.model();
}

void ModelRouter::cooldown_from_error(const std::string& err) {
    long long now = now_epoch();
    if (contains_any(err, { "HTTP 402", "HTTP 429", "HTTP 401", "HTTP 403", "quota", "insufficient", "余额" }))
        cloud_cool_until_ = now + 600;       // 额度/鉴权问题：10 分钟不再尝试云端
    else if (contains_any(err, { "HTTP 500", "HTTP 502", "HTTP 503", "HTTP 504" }))
        cloud_cool_until_ = now + 120;
    else
        cloud_cool_until_ = now + 30;        // 网络抖动等：短暂避让
}

void ModelRouter::note_cloud_failure(const std::string& err) {
    cooldown_from_error(err);
}

std::string ModelRouter::chat(const std::string& task, const json& messages, bool json_mode,
                              std::string& err, LlmUsage* usage) {
    err.clear();
    std::vector<std::string> lanes;
    std::string first = choose(task);
    if (first.empty()) {
        err = "没有可用模型（本地模型未启用，云端未配置或额度已用尽）";
        return "";
    }
    lanes.push_back(first);
    if (first == "cloud" && local_usable()) lanes.push_back("local");
    else if (first == "local" && cloud_usable()) lanes.push_back("cloud");

    std::string last_err;
    for (const std::string& l : lanes) {
        Llm& m = (l == "local") ? local_ : cloud_;
        std::string e;
        LlmUsage u;
        std::string out = m.chat(messages, json_mode, e, &u);
        if (!out.empty()) {
            if (usage) *usage = u;
            if (u.prompt_tokens > 0 || u.completion_tokens > 0)
                store_.add_usage(task, m.model(), u.prompt_tokens, u.completion_tokens, l);
            return out;
        }
        if (l == "cloud") cooldown_from_error(e);
        if (last_err.empty()) last_err = l + ": " + e;
        else last_err += " / " + l + ": " + e;
    }
    err = last_err.empty() ? "模型调用失败" : last_err;
    return "";
}

std::string ModelRouter::chat_lane(const std::string& lane, const std::string& task,
                                   const json& messages, bool json_mode, std::string& err) {
    err.clear();
    bool usable = (lane == "local") ? local_usable() : cloud_usable();
    if (!usable) {
        err = lane == "local" ? "本地模型不可用" : "云端模型不可用或额度已用尽";
        return "";
    }
    Llm& m = (lane == "local") ? local_ : cloud_;
    LlmUsage u;
    std::string e;
    std::string out = m.chat(messages, json_mode, e, &u);
    if (out.empty()) {
        if (lane == "cloud") cooldown_from_error(e);
        err = e.empty() ? "模型调用失败" : e;
        return "";
    }
    if (u.prompt_tokens > 0 || u.completion_tokens > 0)
        store_.add_usage(task, m.model(), u.prompt_tokens, u.completion_tokens, lane);
    return out;
}

bool ModelRouter::chat_stream(const std::string& task, const json& messages,
                              const std::function<bool(const std::string&)>& on_delta, std::string& err,
                              LlmUsage* usage) {
    err.clear();
    if (usage) *usage = LlmUsage();
    std::string first = choose(task);
    if (first.empty()) {
        err = "没有可用模型（本地模型未启用，云端未配置或额度已用尽）";
        return false;
    }
    bool emitted = false;
    auto wrap = [&](const std::string& piece) -> bool {
        emitted = true;
        return on_delta(piece);
    };

    auto record = [&](Llm& m, const std::string& lane_name, const LlmUsage& u) {
        if (u.prompt_tokens > 0 || u.completion_tokens > 0)
            store_.add_usage(task, m.model(), u.prompt_tokens, u.completion_tokens, lane_name);
        if (usage) {
            usage->prompt_tokens += u.prompt_tokens;
            usage->completion_tokens += u.completion_tokens;
        }
    };

    Llm& m = (first == "local") ? local_ : cloud_;
    std::string e;
    LlmUsage u1;
    bool ok1 = m.chat_stream(messages, wrap, e, &u1);
    record(m, first, u1);
    if (ok1) return true;
    if (first == "cloud") cooldown_from_error(e);
    if (e == "aborted" || emitted) { err = e; return false; }   // 已经输出过内容就不重试，避免重复

    // 还没输出任何内容才允许换一路重试
    std::string second = (first == "local") ? "cloud" : "local";
    bool second_ok = (second == "local") ? local_usable() : cloud_usable();
    if (!second_ok) { err = e; return false; }
    Llm& m2 = (second == "local") ? local_ : cloud_;
    std::string e2;
    LlmUsage u2;
    bool ok2 = m2.chat_stream(messages, wrap, e2, &u2);
    record(m2, second, u2);
    if (ok2) return true;
    if (second == "cloud") cooldown_from_error(e2);
    err = first + ": " + e + " / " + second + ": " + e2;
    return false;
}

} // namespace qq
