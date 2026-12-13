// src/pipeline.h — 采集 / 简讯生成 / 详解 / 日报 / 偏好 任务管线
#pragma once
#include <string>
#include <vector>
#include <mutex>
#include <deque>
#include <atomic>
#include <thread>
#include "config.h"
#include "store.h"
#include "model_router.h"
#include "browser.h"
#include "json.hpp"

namespace qq {

class Pipeline {
public:
    Pipeline(Config& cfg, Store& store, ModelRouter& router)
        : cfg_(cfg), store_(store), router_(router), browser_(cfg.root + "/tools/browser/browser_fetch.js") {}
    ~Pipeline();

    void start_refresh(bool model_work = true);   // 后台线程跑一轮（若已在跑则忽略）
    void run_refresh_blocking();                  // 同步跑一轮（CLI 用）
    bool running() const { return running_.load(); }
    nlohmann::json status_json();

    nlohmann::json generate_detail(long long brief_id, std::string& err);   // 同步（30~90 秒）
    nlohmann::json generate_digest(const std::string& date, std::string& err);

    void recompute_profile_and_maybe_blurb();
    bool recompute_profile(bool force = false);   // 只重算权重；样本不够会自动跳过，返回是否真的更新
    void archive_old_days();              // 把早于今天的简讯归档为「一天一个文件」

    void start_auto_thread();             // 每 auto_refresh_minutes 分钟自动跑
    void stop_auto();

private:
    void refresh_worker(bool model_work);
    int summarize_items(const std::vector<ItemRow>& items);
    int ingest_browser_source(const SourceDef& src, std::string& err);   // 浏览器渲染 + AI 抽取条目
    void add_log(const std::string& m);

    Config& cfg_;
    Store& store_;
    ModelRouter& router_;
    BrowserFetcher browser_;

    std::mutex st_mu_;
    std::atomic<bool> running_{ false };
    std::string phase_ = "idle";
    std::string message_;
    std::string last_finished_;
    std::atomic<int> done_{ 0 };
    std::atomic<int> total_{ 0 };
    std::deque<std::pair<std::string, std::string>> log_;   // (ts, msg)

    std::thread refresh_thread_;          // start_refresh 的后台线程（析构时 join）
    std::thread auto_thread_;
    std::atomic<bool> auto_stop_{ false };
    std::atomic<bool> archiving_{ false };
};

} // namespace qq
