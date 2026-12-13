// src/research.h — 自主研究：规划查询 -> 中英文检索 -> 读正文 -> 抽事实 -> 交叉验证 -> 综述
#pragma once
#include <string>
#include <functional>
#include <atomic>
#include <set>
#include "config.h"
#include "content_filter.h"
#include "store.h"
#include "model_router.h"
#include "browser.h"
#include "json.hpp"

namespace qq {

struct ResearchOptions {
    FilterContext filter_ctx;
    bool has_filter_ctx = false;
    // 方向背景（给查询规划器）；为空时按普通主题研究。
    std::string context;
    // 方向引擎已经规划好的查询：[{q,lang}]。非空时跳过模型规划。
    nlohmann::json seed_queries;
    // 信息源最近条目：[{url,title,lang}]。非空时跳过搜索，直接读这些页面。
    nlohmann::json seed_urls;
    // 宽口径探索：用方向名而不是本轮角度做相关性门槛，允许结果只沾到方向本身。
    bool broad_scope = false;
    // 用于相关性门槛/事实抽取的宽口径主题（通常是对方向名+关注词）；为空则用本轮 topic。
    std::string scope_topic;
    // 本轮具体事件（角度+核心实体）。非空时，页面和 claim 必须同时命中它，
    // 避免“方向沾边、事件不沾边”的内容混进报告。
    std::string focus_topic;
    // 事件名/作品名（如“影之刃零”“Phantom Blade Zero”）。深度模式下，
    // 只命中它、没命中整句角度的页面仍可收作旁线，避免相关报道被窄门槛全杀掉。
    std::string focus_core;
    // 中文事件名的英文检索名（深度模式由方向引擎翻译）。英文页面/官网
    // 只保留了英文写法，用它在正文和标题里确认是不是同一件事。
    std::string focus_core_en;
    // 本轮事件专名的英文写法（不含作品名，如 “Edgerunners 2”）。官网
    // 更新公告的标题常写 “Edgerunners 2 Update” 而不写 “2.5”，
    // 版本号核验对不上；用它确认“同一事件 + 更新动作”后放行。
    std::string focus_event_en;
    // 方向引擎自己写叙事，跳过研究报告综合，省一次模型调用。
    bool skip_synthesis = false;
    // 追问/续查：这些页面已经读过，本轮不再占用抓取配额。
    nlohmann::json exclude_urls;
    // 只执行 seed_queries / seed_urls，不把原始 topic 再拼成搜索词。
    // 追问时问题本身不是搜索词，避免“问什么就原样搜什么”。
    bool seed_only = false;
    // 视频检索词。为空时按原逻辑从 topic/查询里挑；追问必须显式给出，
    // 否则可能把整句问题送进视频搜索。
    std::string video_query;
    // 本轮是否允许用登录态读视频详情页：-1 跟随全局配置，0 强制匿名，
    // 1 允许（仍要求全局登录态开关已打开）。
    int video_login = -1;
    // 深度探索：更多查询/页面/视频位，来源结构上限放宽，两个搜索引擎取并集。
    bool deep = false;
    // 时效窗口（天）。0 自动：方向/新闻类探索默认只看近期，普通主题研究不设门槛；
    // -1 不限时间（只在该轮明确用于核实某条具体信息时使用）；>0 显式窗口。
    // seed_queries 里单条查询可写 "window":"any" 或 "window":"recent" 覆盖。
    int freshness_days = 0;
    // 本轮是在核实一条已知信息（不是找“最近发生了什么”）。为真时自动放宽到不限时间，
    // 但仍只在查询/页面命中所要核实的那件事时才收进来。
    bool verify_mode = false;
    // 优先播主已解析出的视频元数据，直接进入视频候选最前面。
    // 字段与 VideoItem 对齐；只影响读取顺序，不改变事实核验。
    nlohmann::json priority_videos;
    // 抖音等无法列出作品列表的平台：按作者名加权搜索。
    nlohmann::json priority_creator_names;
};

class ResearchEngine {
public:
    ResearchEngine(Config& cfg, Store& store, ModelRouter& router);
    ~ResearchEngine();

    // 同步跑一次研究。成功返回 {run_id, title, markdown, path, stats}；失败返回空对象并置 err。
    nlohmann::json run(const std::string& topic, std::string& err,
                       const std::function<void(const std::string&)>& on_log = nullptr,
                       const ResearchOptions* options = nullptr);

    bool busy() const { return busy_.load(); }
    // 请求停止当前研究：在下一个检查点退出（正在进行的网络/模型调用会先返回）。
    void cancel() { stop_.store(true); }
    // 关闭登录态浏览器，释放 data/browser-profile；打开登录窗口前调用。
    bool release_browser_profile(std::string& err);
    // 主研究和小工共用同一个浏览器进程，避免同时开两份 Edge。
    BrowserFetcher& browser() { return browser_; }

private:
    struct SearchHit {
        std::string title, url, snippet, query, lang;
        std::string published;
        int llm_rank = -1;
        int rank = 0;
        double score = 0;
        // 视频平台条目：只作为旁证，不占官网/权威来源的位置。
        bool video = false;
        // 用户指定优先播主的内容：排在普通视频前面，但仍按视频材料处理。
        bool priority = false;
        std::string priority_note;
        std::string video_platform, video_author, video_note;
        long long video_views = 0, video_followers = 0, video_pub_ts = 0;
        double video_weight = 0;
        // 这条结果所属查询的时效窗口：>0 天，-1 不限。抓正文时沿用它，
        // 避免“不限时间”的核实查询在页面阶段又被旧日期挡掉。
        int window_days = 0;
    };

    void log(const std::string& msg);
    std::vector<SearchHit> plan_and_search(const std::string& topic, nlohmann::json& queries_json,
                                           int& query_count, std::string& err,
                                           const ResearchOptions* options);
    std::vector<SearchHit> search_one(const std::string& query, const std::string& lang, int want);
    // 抖音网页搜索要求登录；走移动端公开搜索入口，只读页面返回的结果。
    std::vector<SearchHit> search_douyin(const std::string& query, int want);
    std::string translate_query(const std::string& topic, const std::string& lang);
    bool fetch_article(const std::string& url, PageRow& page, bool& from_cache, std::string& err);
    bool digest_page(PageRow& page, const std::string& topic, long long run_id, int& claim_count, std::string& err);
    // claim_cluster：与 claims 一一对应的“同一事实”分组编号（由 run() 计算）。
    std::string synthesize(const std::string& topic, const std::vector<PageRow>& pages,
                           const std::vector<ClaimRow>& claims, const std::vector<int>& claim_cluster,
                           std::string& err);
    std::string build_facts_md(const std::string& topic, const std::vector<PageRow>& pages,
                               const std::vector<ClaimRow>& claims,
                               const std::vector<int>& claim_cluster) const;
    std::string build_timeline_md(const std::vector<PageRow>& pages, const std::vector<ClaimRow>& claims) const;
    std::string fallback_markdown(const std::string& topic, const std::vector<PageRow>& pages) const;
    std::string build_sources_md(const std::vector<PageRow>& pages) const;
    std::string save_markdown_file(const std::string& topic, const std::string& markdown) const;

    FilterContext filter_ctx_;
    FilterAudit filter_audit_;
    bool searxng_down_ = false;
    bool crawl4ai_down_ = false;

    Config& cfg_;
    Store& store_;
    ModelRouter& router_;
    BrowserFetcher browser_;
    std::function<void(const std::string&)> on_log_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> stop_{ false };
    bool broad_scope_ = false;
    // 本轮事件焦点；非空时 claim 也必须命中它。
    std::string focus_topic_;
    // 事件核心名；深度模式允许“只命中核心、没命中整句角度”的页面作旁线。
    std::string focus_core_;
    // 事件核心名的英文写法；为空时只按中文核心/版本号匹配。
    std::string focus_core_en_;
    std::string focus_event_en_;
    // 这些页面是按核心名放宽收进来的旁线，claim 不再逐条卡事件角度。
    std::set<std::string> side_page_urls_;
    // 用于来源分级的主题文字：主题 + 范围 + 事件焦点。
    std::string topic_hint_;
    // 本轮页面来自本地信息源（方向引擎已按方向/角度筛过），不再用关键词二次筛 claim。
    bool seeded_ = false;
    // 只有这些 URL 是方向引擎挑过的本地信息源；补搜来的页面仍要过严格主题门槛。
    std::set<std::string> seed_page_urls_;
    // 追问时已读过的页面，不再抓取。
    std::set<std::string> excluded_urls_;
    // 本轮只执行给定查询，不追加原始主题。
    bool seed_only_ = false;
    // 本轮视频检索词（可为空）。
    std::string video_query_;
    // 本轮是否真的允许登录态读视频详情页。
    bool allow_video_login_ = false;
    // 本轮是否实际用了登录态（用于对用户如实说明）。
    bool login_used_ = false;
    // 默认时效窗口（天，-1 不限）与当前查询的窗口（逐条覆盖）。
    int freshness_days_ = 0;
    int query_window_days_ = 0;
    // 深度模式及优先播主视频（与 ResearchOptions 对齐，run 开始时载入）。
    bool deep_ = false;
    nlohmann::json priority_videos_ = nlohmann::json::array();
    nlohmann::json priority_creator_names_ = nlohmann::json::array();
};

// 聊天入口：判断一句话是否该触发自主研究，以及从口语里剥出研究主题。
bool should_research_chat(const std::string& message, long long brief_id);
std::string research_topic_from_chat(const std::string& message);
// 把完整 Markdown 报告压成适合聊天窗口显示的纯文本摘要。
std::string compact_research_reply(const std::string& markdown, const std::string& path);
// 视频页的页头元数据、视频标题和评论段都不能当事实依据。
// 研究层抽取和方向层入库共用这个判据，避免旧 claim 从另一条路径漏进事实清单。
bool video_claim_is_meta_or_comment(const std::string& page_text,
                                    const std::string& claim_text,
                                    const std::string& quote);

} // namespace qq
