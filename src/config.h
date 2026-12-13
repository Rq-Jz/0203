// src/config.h — 配置与信息源定义
#pragma once
#include <string>
#include <vector>
#include <map>

namespace qq {

struct SourceDef {
    long long id = 0;
    std::string name;
    std::string url;
    std::string category_hint;
    bool official = false;
    bool enabled = true;
    // 浏览器源（可选）：fetch=http（默认）/browser；browser 源用 Playwright 小工渲染 + AI 抽取
    std::string fetch_mode = "http";
    std::string wait_selector;
    // 仅由 list_sources() 填充
    std::string last_fetch_at, last_status, last_error;
    int fail_streak = 0;
};

// 手机简讯推送。当前只支持飞书群自定义机器人。
struct PushConfig {
    bool enabled = false;
    std::string webhook_url;      // https://open.feishu.cn/open-apis/bot/v2/hook/<token>
    std::string sign_secret;      // 飞书「加签」密钥；留空表示使用关键词安全设置
    int min_new_findings = 1;     // 新增线索达到这个数才推送；0 = 每轮都推
    int max_per_day = 20;         // 每天最多成功推送几轮；0 = 不限制
    int timeout_seconds = 12;
};

struct Config {
    struct { std::string host = "0.0.0.0"; int port = 8788; } server;   // 默认绑定全部网卡：手机/平板可局域网访问
    struct {
        std::string base_url = "https://api.deepseek.com";
        std::string api_key;
        std::string model = "deepseek-v4-flash";
        int timeout_seconds = 120;
        int max_summarize = 24;
        int batch_size = 6;
        double temperature = 0.3;
    } llm;
    // 本地小模型（Ollama 的 OpenAI 兼容端点）。enabled=false 时仍可手动路由到 local。
    struct {
        bool enabled = false;
        std::string base_url = "http://127.0.0.1:11434/v1";
        std::string api_key = "ollama";
        std::string model = "qwen2.5:7b-instruct";
        int timeout_seconds = 90;
        double temperature = 0.1;
        int max_tokens = 768;
    } local_llm;
    // 向量模型（Ollama 的 OpenAI 兼容 /v1/embeddings）。用于判断两条事实是否在说同一件事。
    struct {
        bool enabled = true;
        std::string base_url = "http://127.0.0.1:11434/v1";
        std::string api_key = "ollama";
        std::string model = "bge-m3";
        int timeout_seconds = 60;
    } embedding;
    struct {
        bool cloud_enabled = false;   // 默认本地优先；需要云端时在 config.json 显式打开
        long long daily_prompt_tokens = 300000;
        long long daily_completion_tokens = 100000;
        std::string on_exhausted = "local";
    } budget;
    // 任务 -> local / cloud；未配置的任务在代码里用默认值
    std::map<std::string, std::string> task_models;
    PushConfig push;
    // 视频平台登录态（可选，默认关闭）。登录信息只留在 data/browser-profile，
    // 只用于视频详情页；搜索和普通网页始终匿名，可随时关闭并清除。
    struct {
        bool login_profile = false;   // B站字幕：匿名读不到时才用登录态
        bool douyin_login = false;    // 抖音视频页也用登录态（风险更高，默认关闭）
    } browser;
    struct {
        std::string browser_engine = "sogou";
        std::string browser_fallback = "so";
        int max_results_per_query = 10;
        int min_interval_ms = 1200;
        std::string searxng_url;
        std::string searxng_engines;
        int searxng_timeout_seconds = 12;
    } search;
    struct {
        int max_queries_per_run = 10;
        int max_pages_per_run = 10;
        int max_claims_per_story = 8;
        int min_independent_domains = 2;
    } research;
    // 视频平台（B站/抖音）：中文互联网大量信息只以视频形式存在，
    // 这里控制它们进入候选池的配额、权重下限和评论读取。
    struct {
        bool enabled = true;
        int base_slots = 4;          // 常规预留视频位；正文太少时可再追加
        int max_slots = 5;           // 单轮最多几条视频
        double min_weight = 1.5;     // 低于此权重的视频不进候选
        int max_age_days = 30;       // 宽口径探索时的时效上限
        int cache_hours = 12;        // 视频页缓存；评论/文稿需要比普通网页更新更快
        bool comments = true;        // 读评论区（只作旁证，不计来源数）
        int comment_limit = 20;      // 每页最多保留多少条主评论
        bool douyin_ai_text = true;  // 读取抖音页面里的平台自动文稿
    } video;
    struct {
        int threads = 8;
        int timeout_seconds = 20;
        std::string user_agent = "QianQie/1.0 (local tech news reader)";
        int auto_refresh_minutes = 60;
        int max_items_per_feed = 25;
        bool initial_refresh = true;
        std::string crawl4ai_url;
        std::string crawl4ai_token;
        int crawl4ai_timeout_seconds = 30;
        std::string rsshub_url;
    } crawler;
    struct { bool auto_daily = true; int auto_hour = 22; } digest;

    std::string root;          // 程序根目录（数据/网页所在）
    std::string data_dir;      // <root>/data
    std::string web_dir;       // <root>/web
    std::string db_path;       // <root>/data/qianqie.db
    std::string log_path;      // <root>/data/qianqie.log
    std::string config_path;   // <root>/data/config.json
    std::string sources_path;  // <root>/data/sources.json
    std::string archive_dir;   // <root>/归档
};

bool config_load(Config& c);
// 只改 config.json 里的 push 段，保留其他配置和未知字段；失败时不覆盖原文件。
bool config_save_push(Config& c, const PushConfig& push, std::string& err);
// 只改 config.json 里的 browser 段；不写入任何 Cookie 或账号信息。
bool config_save_browser(Config& c, bool login_profile, bool douyin_login, std::string& err);
std::vector<SourceDef> sources_load(const std::string& path);
bool sources_save(const std::string& path, const std::vector<SourceDef>& list);

} // namespace qq
