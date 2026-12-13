// src/store.h — SQLite 存储层
#pragma once
#include <string>
#include <vector>
#include <mutex>
#include "sqlite3.h"
#include "config.h"

namespace qq {

struct ItemRow {
    long long id = 0, source_id = 0;
    std::string title, link, guid, author, pub_raw, content;
    long long pub_ts = 0;
    // 联表字段（方向探索用）
    std::string source_name, category_hint;
    int source_official = 0;
};

struct BriefRow {
    long long id = 0, item_id = 0;
    std::string title, summary, category, tags_json;
    int importance = 3;
    int read = 0, starred = 0;
    std::string created_at;
    std::string emoji;               // 简讯表情（LLM 生成，可为空）
    int archived = 0;                // 是否已归档
    // 联表字段
    long long pub_ts = 0;
    std::string source_name, source_url;
    int source_official = 0;
    bool has_detail = false;
    // 输出辅助
    std::string published;   // YYYY-MM-DD HH:MM
    std::string day;         // YYYY-MM-DD
};

struct DetailRow {
    bool exists = false;
    std::string body_md, keypoints_json, glossary_json, difficulty, created_at;
};

struct ChatMsg {
    long long id = 0;
    std::string role, content, ts;
    long long brief_id = 0;
};

// ---- 研究车道 ----
struct PageRow {
    long long id = 0;
    std::string url, domain, title, lang, fetched_at;
    std::string author, published, site_name;
    std::string text, summary;
    // 视频页的结构化元数据（播放/粉丝/评论/文稿状态/评论摘录）。
    // 单独存一列而不是拆成多列：B站与抖音字段差异大，旧库迁移只需要补一列。
    std::string video_json;
};

struct ClaimRow {
    long long id = 0, run_id = 0, page_id = 0;
    std::string text, quote, category, status, created_at;
    // 联表字段
    std::string page_title, page_url, domain;
};

struct ResearchRunRow {
    long long id = 0;
    std::string topic, started_at, finished_at, status;
    std::string queries_json, stats_json, markdown, error, path;
    int page_count = 0, claim_count = 0;
};

// ---- 方向 / 线索 ----
struct DirectionRow {
    long long id = 0;
    std::string name, intent, keywords_json, created_at, updated_at;
    std::string last_run_at, memory_json;
    long long last_run_id = 0;
    int cadence_hours = 24, enabled = 1;
    int finding_count = 0, relation_count = 0, run_count = 0;
    // standard / deep。深度模式扩大查询、页面和视频配额，并让优先播主先入场。
    std::string depth = "deep";
};

// 方向下优先读取的播主/UP 主。只影响检索顺序，不代表其说法自动成为事实。
struct CreatorRow {
    long long id = 0, direction_id = 0;
    std::string platform;      // bilibili / douyin
    std::string platform_id;   // B站 mid；抖音 sec_uid，名称兜底时是 name:<name>
    std::string name, url;
    int enabled = 1;
    // 抖音无法稳定列出完整作品列表，只能按作者名加权检索。
    int best_effort = 0;
    std::string created_at, last_scan_at, last_error;
};

struct DirectionRunRow {
    long long id = 0, direction_id = 0, research_run_id = 0;
    std::string trigger, status, started_at, finished_at;
    std::string angle, plan_json, stats_json, narrative, error;
    // auto = 定时/手动方向探索；followup = 围绕某个问题追问式续查。
    std::string mode = "auto";
    std::string question;
    long long parent_run_id = 0;
    int finding_count = 0, new_count = 0, relation_count = 0;
};

struct FindingRow {
    long long id = 0, direction_id = 0;
    long long first_run_id = 0, last_run_id = 0, research_run_id = 0;
    long long claim_id = 0, page_id = 0;
    std::string text, quote, status, provenance, cluster_key;
    std::string entities_json, event_date, first_seen_at, last_seen_at, created_at;
    // main = 本轮主轴；side = 旁线/补充。未知的旧数据为空。
    std::string lane;
    double confidence = 0;
    int source_count = 0;
    // 不含视频页的独立域名数。视频再多也不能单独构成“多源印证”。
    int text_source_count = 0;
    // 联表字段
    std::string page_title, page_url, domain;
    std::string video_json;   // 来自 pages.video_json；非视频为空
};

struct FindingEvidenceRow {
    long long id = 0, finding_id = 0, page_id = 0, claim_id = 0, run_id = 0;
    std::string quote, url, domain, title, created_at;
    std::string video_json;   // 来自 pages.video_json；非视频为空
};

struct RelationRow {
    long long id = 0, direction_id = 0, from_finding_id = 0, to_finding_id = 0;
    long long run_id = 0;
    std::string type, provenance, summary, created_at;
    double confidence = 0;
    int evidence_count = 0;
};

struct RelationEvidenceRow {
    long long id = 0, relation_id = 0, finding_id = 0, page_id = 0;
    std::string quote, note, url, created_at;
};

struct TraceRow {
    long long id = 0, direction_id = 0, run_id = 0, finding_id = 0, relation_id = 0;
    std::string step, detail, data_json, created_at;
};

struct ExplainMsg {
    long long id = 0, direction_id = 0, finding_id = 0;
    std::string role, content, ts;
};

class Store {
public:
    bool open(const std::string& path, std::string& err);
    void close();
    // 单实例服务启动时调用：把上个进程遗留的 running 轮次标成中断。
    void recover_stale_runs();
    ~Store();

    // ---- sources ----
    void sync_sources(const std::vector<SourceDef>& defs);      // 按 url upsert（enabled 一并同步）
    std::vector<SourceDef> list_sources();
    std::vector<SourceDef> enabled_sources();
    bool set_source_enabled(long long id, bool enabled);
    long long add_source(const SourceDef& s, std::string& err);
    void update_source_fetch(long long id, const std::string& status, const std::string& err);

    // ---- items ----
    long long insert_item(const ItemRow& it);                    // 重复/失败返回 -1
    int item_count();
    std::vector<ItemRow> unsummarized_items(int limit);
    // 最近 N 天抓到的条目（带来源名/分类），方向探索用它代替盲搜。
    std::vector<ItemRow> recent_items(int days, int limit);
    // 最近 N 天里标题点名了给定主题词的条目。只看最新 200 条会让小众方向
    // 永远看不到自己的条目：高频资讯站一天就能把名额占满。
    std::vector<ItemRow> recent_items_matching(int days, int limit,
                                               const std::vector<std::string>& title_terms);

    // ---- briefs ----
    long long insert_brief(long long item_id, const std::string& title, const std::string& summary,
                           const std::string& category, const std::string& tags_json, int importance,
                           const std::string& emoji);
    void mark_item_summarized(long long item_id);
    void bump_item_attempts(long long item_id);
    std::vector<BriefRow> list_briefs(const std::string& category, const std::string& query,
                                      const std::string& range, const std::string& sort,
                                      int limit, int offset, int& total,
                                      const std::vector<std::pair<std::string,double>>& affinity);
    BriefRow get_brief(long long id, bool& found);
    std::string get_item_content(long long item_id, size_t max_chars);
    void set_brief_read(long long id);
    bool set_brief_star(long long id, bool starred);
    std::vector<BriefRow> briefs_of_day(const std::string& day, int limit);
    std::vector<std::string> starred_titles(int limit);

    // ---- 归档 ----
    std::vector<BriefRow> unarchived_briefs();                    // 全部未归档简讯（调用方按天分组）
    void mark_briefs_archived(const std::vector<long long>& ids);
    std::vector<std::pair<std::string,int>> day_counts();         // 每天简讯数（倒序）

    // ---- details ----
    DetailRow get_detail(long long brief_id);
    void upsert_detail(long long brief_id, const std::string& body_md, const std::string& kp_json,
                       const std::string& gl_json, const std::string& difficulty);

    // ---- events / profile ----
    void add_event(const std::string& type, long long brief_id, const std::string& tag, double value, const std::string& meta);
    std::vector<std::pair<std::string,double>> tag_weights();
    std::vector<std::pair<std::string,double>> cat_weights();
    long long max_event_id();
    long long count_events_after(long long id);     // 只统计会进画像的事件类型
    long long profile_sample_count();               // 累计样本数（同类事件按条目去重前的原始条数）
    void save_profile(const std::string& tags_json, const std::string& cats_json, const std::string& blurb);
    std::string get_profile_blurb();
    std::string get_profile_updated_at();
    std::string build_profile_json();

    // ---- chat ----
    void add_chat(const std::string& role, const std::string& content, long long brief_id);
    // brief_id < 0 表示不过滤；0 表示全局聊天；>0 表示某条简讯下的聊天
    std::vector<ChatMsg> chat_history(int limit, long long brief_id = -1);

    // ---- research ----
    bool get_page(const std::string& url, PageRow& out, long long max_age_sec = 0);
    bool get_page_by_id(long long page_id, PageRow& out);
    long long upsert_page(const PageRow& p);
    long long create_research_run(const std::string& topic, const std::string& queries_json);
    void finish_research_run(long long run_id, const std::string& status,
                             const std::string& stats_json, const std::string& markdown,
                             const std::string& error);
    void set_research_run_path(long long run_id, const std::string& path);
    void link_research_page(long long run_id, long long page_id, double relevance);
    long long insert_claim(long long run_id, long long page_id, const std::string& text,
                           const std::string& quote, const std::string& category);
    void set_claim_status(long long claim_id, const std::string& status);
    std::vector<PageRow> pages_of_run(long long run_id);
    std::vector<ClaimRow> claims_of_run(long long run_id);
    std::string get_research_markdown(long long run_id);
    std::vector<ResearchRunRow> list_research_runs(int limit = 30);   // 不含 markdown
    bool get_research_run(long long id, ResearchRunRow& out, bool with_markdown = true);
    bool get_research_run_by_path(const std::string& path, ResearchRunRow& out);

    // ---- directions ----
    long long create_direction(const std::string& name, const std::string& intent,
                               const std::string& keywords_json, int cadence_hours,
                               std::string& err, const std::string& depth = "deep");
    std::vector<DirectionRow> list_directions();
    bool get_direction(long long id, DirectionRow& out);
    bool update_direction(long long id, const std::string& name, const std::string& intent,
                          const std::string& keywords_json, int cadence_hours,
                          const std::string& depth = "deep");

    // ---- 方向优先播主 ----
    std::vector<CreatorRow> creators_of_direction(long long direction_id, bool enabled_only = false);
    long long add_creator(const CreatorRow& c, std::string& err);
    bool set_creator_enabled(long long direction_id, long long id, bool enabled);
    bool delete_creator(long long direction_id, long long id);
    void mark_creator_scanned(long long id, const std::string& error = "");
    bool set_direction_enabled(long long id, bool enabled);
    bool delete_direction(long long id);
    void set_direction_memory(long long id, const std::string& memory_json);
    void mark_direction_ran(long long id, long long run_id, const std::string& when);

    long long create_direction_run(long long direction_id, const std::string& trigger,
                                   const std::string& angle, const std::string& plan_json,
                                   const std::string& mode = "auto",
                                   const std::string& question = "",
                                   long long parent_run_id = 0);
    void set_direction_run_research(long long run_id, long long research_run_id);
    void finish_direction_run(long long run_id, const std::string& status,
                              const std::string& stats_json, const std::string& narrative,
                              const std::string& error);
    std::vector<DirectionRunRow> list_direction_runs(long long direction_id, int limit = 30);
    bool get_direction_run(long long id, DirectionRunRow& out);
    // 方向历史里已经读过的页面（研究页 + 事实证据页），用于追问时跳过旧材料。
    std::vector<std::string> direction_known_urls(long long direction_id, int limit = 500);

    // ---- findings ----
    long long add_finding(const FindingRow& f);
    long long add_finding_with_evidence(const FindingRow& f, FindingEvidenceRow e);
    // 旧线索被本轮主轴页面再次印证时，把它从旁线升级为主轴。
    bool set_finding_lane(long long id, const std::string& lane);
    void reinforce_finding(long long id, long long run_id, const std::string& status,
                           double confidence, const std::string& event_date);
    std::vector<FindingRow> findings_of_direction(long long direction_id, int limit = 200);
    std::vector<FindingRow> findings_of_run(long long direction_run_id, int limit = 200);
    bool get_finding(long long id, FindingRow& out);
    void add_finding_evidence(const FindingEvidenceRow& e);
    std::vector<FindingEvidenceRow> evidence_of_finding(long long finding_id);
    int finding_source_count(long long finding_id);
    int finding_text_source_count(long long finding_id);

    // ---- relations ----
    long long add_relation(const RelationRow& r);           // 已存在则返回已有 id
    std::vector<RelationRow> relations_of_direction(long long direction_id, int limit = 500);
    std::vector<RelationRow> relations_of_run(long long direction_run_id, int limit = 200);
    std::vector<RelationRow> relations_of_finding(long long finding_id);
    void add_relation_evidence(const RelationEvidenceRow& e);
    std::vector<RelationEvidenceRow> evidence_of_relation(long long relation_id);

    // ---- traces / explanation ----
    void add_trace(long long direction_id, long long run_id, long long finding_id,
                   long long relation_id, const std::string& step, const std::string& detail,
                   const std::string& data_json);
    std::vector<TraceRow> traces_of_direction(long long direction_id, int limit = 200);
    std::vector<TraceRow> traces_of_finding(long long finding_id, int limit = 100);
    void add_explain_message(long long direction_id, long long finding_id,
                             const std::string& role, const std::string& content);
    std::vector<ExplainMsg> explain_history(long long finding_id, int limit = 30);

    // ---- digest ----
    bool get_digest(const std::string& date, std::string& body, std::string& created_at);
    bool latest_digest(std::string& date, std::string& body, std::string& created_at);
    void save_digest(const std::string& date, const std::string& body);

    // ---- usage ----
    // lane: "local" / "cloud"；每日云端额度只统计 cloud，避免本地用量挤掉云端。
    long long add_usage(const std::string& purpose, const std::string& model, int p, int c,
                   const std::string& lane = "");
    bool tokens_today(int& p, int& c, const std::string& lane = "");

    long long reserve_cloud_usage(const std::string& task, const std::string& model, int prompt,
                                  long long prompt_limit, long long completion_limit, bool unlimited, int& completion);
    bool settle_usage(long long id, int p, int c);

    // ---- stats ----
    int count_briefs_all();
    int count_briefs_today();        // 发布于今天的简讯数（pub 空则按创建日）
    int count_today_new();
    int count_unread();
    std::vector<std::pair<std::string,int>> category_counts(bool today_only = false);

    std::string kv_get(const std::string& k);
    void kv_set(const std::string& k, const std::string& v);

private:
    sqlite3* db_ = nullptr;
    std::mutex mu_;
    long long add_usage_locked(const std::string& purpose, const std::string& model, int p, int c, const std::string& lane);
    bool tokens_today_locked(int& p, int& c, const std::string& lane);
    long long add_finding_locked(const FindingRow& f);
    bool add_finding_evidence_locked(const FindingEvidenceRow& e);
    bool exec(const char* sql);
    void init_schema();
};

} // namespace qq
