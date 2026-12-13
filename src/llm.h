// src/llm.h — OpenAI 兼容 Chat Completions 客户端（非流式 + SSE 流式）
#pragma once
#include <string>
#include <functional>
#include "json.hpp"

namespace qq {

struct LlmUsage {
    bool reported = false; // true only when the server supplied usage
    int prompt_tokens = 0;
    int completion_tokens = 0;
};

class Llm {
public:
    void configure(const std::string& base_url, const std::string& api_key, const std::string& model,
                   int timeout_sec, double temperature, int max_tokens = -1);
    void limit_output(int tokens) { max_tokens_ = tokens; }
    bool ready() const { return !key_.empty(); }
    const std::string& model() const { return model_; }

    // 非流式。messages 为 OpenAI 格式 JSON 数组。成功返回内容文本；失败返回空串并置 err。
    std::string chat(const nlohmann::json& messages, bool json_mode, std::string& err, LlmUsage* usage = nullptr);

    // 流式（SSE）。on_delta 返回 false 表示中止。返回 true 表示正常完成。
    // usage：服务端在流里返回 usage 时用真实值，否则按字符数估算（用于每日额度）。
    bool chat_stream(const nlohmann::json& messages,
                     const std::function<bool(const std::string&)>& on_delta,
                     std::string& err, LlmUsage* usage = nullptr);

private:
    std::string base_, key_, model_;
    int timeout_ = 120;
    double temp_ = 0.3;
    int max_tokens_ = -1;      // <=0 时不发送，交给服务端默认
    std::string endpoint() const;
};

} // namespace qq
