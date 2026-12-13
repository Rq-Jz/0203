// src/direction.h — 方向探索：规划 -> 检索 -> 线索去重 -> 关系发现 -> 叙事
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "config.h"
#include "model_router.h"
#include "notify.h"
#include "research.h"
#include "store.h"
#include "json.hpp"

namespace qq {

class DirectionEngine {
public:
    DirectionEngine(Config& cfg, Store& store, ModelRouter& router, ResearchEngine& research);
    ~DirectionEngine();

    // 同步跑一轮方向探索。成功返回本轮 direction_run / findings / relations / narrative。
    nlohmann::json run(long long direction_id, const std::string& trigger, std::string& err,
                       const std::function<void(const std::string&)>& on_log = nullptr);

    // 追问式续查：围绕一个具体问题重新规划子问题、检索新页面、把新增/补强线索
    // 组织成回答。默认匿名检索；allow_video_login 只在用户当次明确允许时为 true。
    nlohmann::json followup_run(long long direction_id, const std::string& question,
                                long long finding_id, bool allow_video_login,
                                const std::function<void(const std::string&)>& on_log,
                                const std::function<bool(const std::string&)>& on_delta,
                                std::string& err);

    bool busy() const { return busy_.load(); }
    void cancel();

    // 手机简讯推送设置与状态（供本地设置界面调用）。
    Notifier& notifier() { return notifier_; }

    // 后台每 24 小时（可按方向覆盖）检查一次；同一时刻只跑一个研究/方向任务。
    void start_scheduler();
    void stop_scheduler();

    // 追问用的完整证据包：事实、原文引文、来源页、关系、时间链、程序轨迹。
    nlohmann::json evidence_bundle(long long finding_id, std::string& err);

private:
    struct Plan {
        std::string angle;
        std::string angle_url;
        std::string reason;
        nlohmann::json queries = nlohmann::json::array();
        nlohmann::json entities = nlohmann::json::array();
        // 本轮主轴页面（归一化 URL）：优先播主视频、本地事件条目、角度原文。
        // 其余页面算旁线补充；这只影响展示分层，不影响事实核验。
        std::set<std::string> main_urls;
        // 追问：用户原问题、拆出的子问题、规划来源（local/cloud/fallback）。
        std::string question;
        nlohmann::json subquestions = nlohmann::json::array();
        std::string planner;
    };

    Plan make_plan(const DirectionRow& d, const std::vector<FindingRow>& prior,
                   const std::vector<DirectionRunRow>& runs,
                   const std::vector<ItemRow>& feed, std::string& err);
    Plan make_followup_plan(const DirectionRow& d, const std::string& question,
                            const FindingRow* anchor, const std::vector<FindingRow>& prior,
                            std::string& err);
    std::string write_followup_answer(const DirectionRow& d, const std::string& question,
                                      const Plan& plan, const FindingRow* anchor,
                                      const std::vector<FindingRow>& created,
                                      const std::vector<FindingRow>& reinforced,
                                      const std::vector<RelationRow>& relations,
                                      const std::vector<PageRow>& pages,
                                      const nlohmann::json& stats, std::string& err,
                                      const std::function<bool(const std::string&)>& on_delta);
    std::string fallback_followup_answer(const std::string& question, const Plan& plan,
                                        const FindingRow* anchor,
                                        const std::vector<FindingRow>& created,
                                        const std::vector<FindingRow>& reinforced,
                                        const nlohmann::json& stats);
    void build_findings(long long direction_id, long long direction_run_id, long long research_run_id,
                        const DirectionRow& d, const Plan& plan, const std::vector<ClaimRow>& claims,
                        std::vector<FindingRow>& created, std::vector<FindingRow>& reinforced);
    // 读取本方向优先播主的最新视频，填入研究层的优先视频/作者名列表。
    // 只影响读取顺序；失败时返回报告里的 errors，不让整轮探索失败。
    nlohmann::json scan_creator_videos(const DirectionRow& d, const Plan& plan,
                                       nlohmann::json& priority_videos,
                                       nlohmann::json& priority_creator_names);
    void build_relations(long long direction_id, long long direction_run_id, long long research_run_id,
                         const std::vector<FindingRow>& created,
                         const std::vector<FindingRow>& reinforced,
                         const std::vector<PageRow>& pages, std::vector<RelationRow>& out);
    std::string write_narrative(const DirectionRow& d, const DirectionRunRow& run, const Plan& plan,
                                const std::vector<FindingRow>& created,
                                const std::vector<FindingRow>& reinforced,
                                const std::vector<RelationRow>& relations, std::string& err);
    std::string fallback_narrative(const DirectionRunRow& run, const Plan& plan,
                                   const std::vector<FindingRow>& created,
                                   const std::vector<FindingRow>& reinforced,
                                   const std::vector<RelationRow>& relations);
    void update_memory(const DirectionRow& d, const DirectionRunRow& run, const Plan& plan,
                       const std::vector<FindingRow>& created, const std::vector<RelationRow>& relations);

    void log(const std::string& msg);
    void scheduler_loop();

    Config& cfg_;
    Store& store_;
    ModelRouter& router_;
    ResearchEngine& research_;
    Notifier notifier_;
    // 只持有当前这一轮的日志回调；run/followup_run 结束时清空。
    // HTTP SSE 传入的回调引用了请求内的 sink，留着旧回调会在下一轮
    // 的调度日志里被调用，造成悬空引用崩溃。
    std::function<void(const std::string&)> on_log_;
    std::thread::id log_thread_;
    std::mutex log_mu_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> stop_{ false };
    std::atomic<bool> sched_stop_{ false };
    std::thread sched_;
};

// 从一句事实文本里提取可用于关联的实体（英文名词、带数字的型号、中文引号词）。
nlohmann::json extract_entities(const std::string& text);
// 从事实文本里提取一个事件日期（YYYY-MM-DD）；找不到返回空。
std::string extract_event_date(const std::string& text);
// 将并列多实体方向拆分为独立主体列表（剔除泛词、去重），用于轮询检索而非 AND 拼成一条。
std::vector<std::string> split_direction_subjects(const DirectionRow& d, const nlohmann::json& keywords);
// 拦截畸形或堆砌型查询（如 site:mihoyo.com 米、7 个品牌并列、整句关注意图）。
bool query_is_malformed_or_stacked(const std::string& q);

nlohmann::json direction_json(const DirectionRow& d);
nlohmann::json creator_json(const CreatorRow& c);
nlohmann::json direction_run_json(const DirectionRunRow& r);
nlohmann::json finding_json(const FindingRow& f, const std::string& topic_hint = "");
nlohmann::json relation_json(const RelationRow& r);
nlohmann::json trace_json(const TraceRow& t);

} // namespace qq
