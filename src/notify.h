// src/notify.h — 手机简讯：飞书群自定义机器人推送
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "config.h"
#include "json.hpp"

namespace qq {

struct PushItem {
    long long id = 0;
    std::string text;
};

struct PushRelation {
    long long from_id = 0;
    long long to_id = 0;
    std::string type;
    std::string provenance;
    std::string summary;
};

// 一轮探索结束后，推送所需的全部内容。只包含已经入待确认的线索。
struct PushDigest {
    long long direction_id = 0;
    long long run_id = 0;
    std::string direction_name;
    std::string trigger;
    std::string angle;
    std::string finished_at;
    int new_findings = 0;
    int reinforced = 0;
    int relation_count = 0;
    int seconds = 0;
    std::vector<PushItem> findings;
    std::vector<PushRelation> relations;
};

class Notifier {
public:
    explicit Notifier(Config& cfg);
    ~Notifier();
    Notifier(const Notifier&) = delete;
    Notifier& operator=(const Notifier&) = delete;

    // 只入队；网络请求在工作线程里做，不拖慢探索本身。
    void notify_run(const PushDigest& digest);

    // 给设置界面用：永远不返回完整 webhook 或签名密钥。
    nlohmann::json config_json() const;
    bool update_config(const nlohmann::json& body, std::string& err);
    bool send_test(std::string& err);
    nlohmann::json status_json() const;

    // 飞书加签：key = timestamp + "\n" + secret，data 为空，结果 Base64。
    static std::string feishu_sign(const std::string& secret, const std::string& timestamp);

private:
    struct Job {
        PushConfig cfg;
        PushDigest digest;
        bool test = false;
    };

    void worker_loop();
    bool send(const PushConfig& cfg, const PushDigest& digest, bool is_test, std::string& err);
    bool validate(PushConfig& cfg, std::string& err) const;
    void set_status(bool ok, const std::string& kind, const std::string& error);
    nlohmann::json status_locked() const;

    Config& cfg_;
    mutable std::mutex mu_;
    std::mutex send_mu_;   // 网络发送串行化：测试消息不会和后台推送交叉
    PushConfig push_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::thread worker_;
    std::atomic<bool> stop_{ false };

    std::set<long long> sent_runs_;
    std::string status_day_;
    std::string last_at_, last_kind_, last_error_;
    bool last_ok_ = false;
    int sent_today_ = 0;
};

} // namespace qq
