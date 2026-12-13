// src/model_router.cpp — 本地/云端模型路由实现
#include "model_router.h"
#include "util.h"
#include <vector>
#include <algorithm>
#include <limits>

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
        // 追问拆题与搜索结果批量选页同样本地优先，省云端额度。
        "plan_direction", "plan_followup", "relate", "direction_narrative", "select_pages"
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
    if (!store_.tokens_today(p, c, "cloud")) return false;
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

bool ModelRouter::invoke(const std::string& lane, const std::string& task,
                         const json& messages, std::string& err, LlmUsage& usage,
                         const std::function<bool(Llm&, LlmUsage&)>& call) {
    usage = LlmUsage();
    if (lane == "local") {
        bool ok = call(local_, usage);
        if (usage.prompt_tokens > 0 || usage.completion_tokens > 0)
            store_.add_usage(task, local_.model(), usage.prompt_tokens, usage.completion_tokens, lane);
        return ok;
    }
    std::lock_guard<std::mutex> lock(cloud_mu_);
    if (!cloud_usable()) { err = "云端模型不可用或额度已用尽"; return false; }
    // Conservative UTF-8 byte estimate plus framing, not an exact provider tokenizer.
    long long estimate = static_cast<long long>(messages.dump().size()) + 128 + 32 * messages.size();
    if (estimate > std::numeric_limits<int>::max()) { err = "云端请求过长"; return false; }
    int cap = 0;
    // Atomic SQLite reservation also covers another CLI process using the same database.
    long long reservation = store_.reserve_cloud_usage(task, cloud_.model(), static_cast<int>(estimate),
        cfg_.budget.daily_prompt_tokens, cfg_.budget.daily_completion_tokens,
        cfg_.budget.on_exhausted == "cloud", cap);
    if (reservation <= 0) { err = "剩余云端额度不足或无法预记额度，已取消调用"; return false; }
    Llm model = cloud_;
    model.limit_output(cap);
    bool ok = call(model, usage);
    if (usage.reported) {
        if (!store_.settle_usage(reservation, std::max(0, usage.prompt_tokens), std::max(0, usage.completion_tokens)))
            log_line("云端额度结算失败，保留预记额度");
    } else {
        usage.prompt_tokens = static_cast<int>(estimate);
        usage.completion_tokens = cap;
    }
    if (!ok && err != "aborted") cooldown_from_error(err);
    return ok;
}

std::string ModelRouter::chat(const std::string& task, const json& messages, bool json_mode,
                              std::string& err, LlmUsage* usage) {
    err.clear();
    if (usage) *usage = LlmUsage();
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
        std::string e;
        LlmUsage u;
        std::string out;
        invoke(l, task, messages, e, u, [&](Llm& model, LlmUsage& actual) {
            out = model.chat(messages, json_mode, e, &actual);
            return !out.empty();
        });
        if (usage) {
            usage->prompt_tokens += u.prompt_tokens;
            usage->completion_tokens += u.completion_tokens;
        }
        if (!out.empty()) {
            return out;
        }

        if (last_err.empty()) last_err = l + ": " + e;
        else last_err += " / " + l + ": " + e;
    }
    err = last_err.empty() ? "模型调用失败" : last_err;
    return "";
}

std::string ModelRouter::chat_lane(const std::string& lane, const std::string& task,
                                   const json& messages, bool json_mode, std::string& err) {
    err.clear();
    if (lane != "local" && lane != "cloud") { err = "无效模型线路"; return ""; }
    bool usable = (lane == "local") ? local_usable() : cloud_usable();
    if (!usable) {
        err = lane == "local" ? "本地模型不可用" : "云端模型不可用或额度已用尽";
        return "";
    }
    LlmUsage u;
    std::string e;
    std::string out;
    invoke(lane, task, messages, e, u, [&](Llm& model, LlmUsage& actual) {
        out = model.chat(messages, json_mode, e, &actual);
        return !out.empty();
    });
    if (out.empty()) {
        err = e.empty() ? "模型调用失败" : e;
        return "";
    }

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

    auto record = [&](const LlmUsage& u) {
        if (usage) {
            usage->prompt_tokens += u.prompt_tokens;
            usage->completion_tokens += u.completion_tokens;
        }
    };

    std::string e;
    LlmUsage u1;
    bool ok1 = invoke(first, task, messages, e, u1, [&](Llm& model, LlmUsage& actual) {
        return model.chat_stream(messages, wrap, e, &actual);
    });
    record(u1);
    if (ok1) return true;

    if (e == "aborted" || emitted) { err = e; return false; }   // 已经输出过内容就不重试，避免重复

    // 还没输出任何内容才允许换一路重试
    std::string second = (first == "local") ? "cloud" : "local";
    bool second_ok = (second == "local") ? local_usable() : cloud_usable();
    if (!second_ok) { err = e; return false; }
    std::string e2;
    LlmUsage u2;
    bool ok2 = invoke(second, task, messages, e2, u2, [&](Llm& model, LlmUsage& actual) {
        return model.chat_stream(messages, wrap, e2, &actual);
    });
    record(u2);
    if (ok2) return true;

    err = first + ": " + e + " / " + second + ": " + e2;
    return false;
}

} // namespace qq
