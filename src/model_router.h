// src/model_router.h — 任务 -> 本地/云端模型路由（额度、健康检查、降级）
#pragma once
#include <string>
#include <functional>
#include <atomic>
#include "config.h"
#include "store.h"
#include "llm.h"
#include "json.hpp"

namespace qq {

// 路由规则：
//   task_models[task] 显式指定 local / cloud；
//   未指定时，轻任务（分类/抽取/短摘要/画像）优先本地，重任务（规划/综合/对话/详解）优先云端；
//   目标线路不可用（未启用、额度用尽、冷却中）时自动切到另一条；本地也不可用才报错。
class ModelRouter {
public:
    ModelRouter(Config& cfg, Store& store);

    bool ready(const std::string& task = "");
    std::string model(const std::string& task = "");   // 当前任务会用到的模型名（展示用）
    std::string lane(const std::string& task);         // "local" / "cloud" / ""

    std::string chat(const std::string& task, const nlohmann::json& messages, bool json_mode,
                     std::string& err, LlmUsage* usage = nullptr);
    // 指定车道调用（用于“本地置信度低 -> 升级云端”）；不满足条件时返回空并置 err。
    std::string chat_lane(const std::string& lane, const std::string& task,
                          const nlohmann::json& messages, bool json_mode, std::string& err);

    bool chat_stream(const std::string& task, const nlohmann::json& messages,
                     const std::function<bool(const std::string&)>& on_delta, std::string& err,
                     LlmUsage* usage = nullptr);

    bool cloud_usable();
    void note_cloud_failure(const std::string& err);   // 402/429/鉴权失败时提前熔断
    bool local_usable();

private:
    bool local_task(const std::string& task) const;
    std::string choose(const std::string& task);
    void cooldown_from_error(const std::string& err);

    // Serialize cloud admission, request and settlement; local work is unaffected.
    std::mutex cloud_mu_;
    bool invoke(const std::string& lane, const std::string& task,
                const nlohmann::json& messages, std::string& err, LlmUsage& usage,
                const std::function<bool(Llm&, LlmUsage&)>& call);
    Config& cfg_;
    Store& store_;
    Llm cloud_, local_;
    std::atomic<long long> cloud_cool_until_{ 0 };
};

} // namespace qq
