// src/config.cpp — 配置加载 / 信息源读写
#include "config.h"
#include "util.h"
#include "json.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using nlohmann::json;

namespace qq {

static std::string infra_base(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool config_load(Config& c) {
    c.root = exe_dir();
    // exe 可能在 bin/ 下：优先向上找 web/ 所在目录
    std::string base = c.root;
    if (!dir_exists(base + "/web") && dir_exists(base + "/../web")) base = base + "/..";
    c.root = base;
    c.data_dir = base + "/data";
    c.web_dir = base + "/web";
    c.db_path = c.data_dir + "/qianqie.db";
    c.log_path = c.data_dir + "/qianqie.log";
    c.config_path = c.data_dir + "/config.json";
    c.sources_path = c.data_dir + "/sources.json";
    c.archive_dir = base + "/归档";

    std::string txt;
    if (!file_read(c.config_path, txt)) return true; // 无配置文件用默认值
    json j = json::parse(txt, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return true;
    try {
        if (j.contains("server") && j["server"].is_object()) {
            auto& s = j["server"];
            c.server.host = s.value("host", c.server.host);
            c.server.port = s.value("port", c.server.port);
        }
        if (j.contains("llm") && j["llm"].is_object()) {
            auto& l = j["llm"];
            c.llm.base_url = l.value("base_url", c.llm.base_url);
            c.llm.api_key = l.value("api_key", c.llm.api_key);
            c.llm.model = l.value("model", c.llm.model);
            c.llm.timeout_seconds = l.value("timeout_seconds", c.llm.timeout_seconds);
            c.llm.max_summarize = l.value("max_summarize_per_refresh", c.llm.max_summarize);
            c.llm.batch_size = l.value("batch_size", c.llm.batch_size);
            c.llm.temperature = l.value("temperature", c.llm.temperature);
        }
        if (j.contains("local_llm") && j["local_llm"].is_object()) {
            auto& l = j["local_llm"];
            c.local_llm.enabled = l.value("enabled", c.local_llm.enabled);
            c.local_llm.base_url = l.value("base_url", c.local_llm.base_url);
            c.local_llm.api_key = l.value("api_key", c.local_llm.api_key);
            c.local_llm.model = l.value("model", c.local_llm.model);
            c.local_llm.timeout_seconds = l.value("timeout_seconds", c.local_llm.timeout_seconds);
            c.local_llm.temperature = l.value("temperature", c.local_llm.temperature);
            c.local_llm.max_tokens = l.value("max_tokens", c.local_llm.max_tokens);
        }
        if (j.contains("embedding") && j["embedding"].is_object()) {
            auto& e = j["embedding"];
            c.embedding.enabled = e.value("enabled", c.embedding.enabled);
            c.embedding.base_url = e.value("base_url", c.embedding.base_url);
            c.embedding.api_key = e.value("api_key", c.embedding.api_key);
            c.embedding.model = e.value("model", c.embedding.model);
            c.embedding.timeout_seconds = e.value("timeout_seconds", c.embedding.timeout_seconds);
        }
        if (j.contains("budget") && j["budget"].is_object()) {
            auto& b = j["budget"];
            c.budget.cloud_enabled = b.value("cloud_enabled", c.budget.cloud_enabled);
            c.budget.daily_prompt_tokens = b.value("daily_prompt_tokens", c.budget.daily_prompt_tokens);
            c.budget.daily_completion_tokens = b.value("daily_completion_tokens", c.budget.daily_completion_tokens);
            c.budget.on_exhausted = b.value("on_exhausted", c.budget.on_exhausted);
        }
        if (j.contains("task_models") && j["task_models"].is_object()) {
            for (auto it = j["task_models"].begin(); it != j["task_models"].end(); ++it) {
                if (it.value().is_string()) c.task_models[it.key()] = it.value().get<std::string>();
            }
        }
        if (j.contains("search") && j["search"].is_object()) {
            auto& s = j["search"];
            c.search.searxng_url = infra_base(s.value("searxng_url", c.search.searxng_url));
            c.search.searxng_engines = s.value("searxng_engines", c.search.searxng_engines);
            int timeout = s.value("searxng_timeout_seconds", c.search.searxng_timeout_seconds);
            c.search.searxng_timeout_seconds = timeout < 2 ? 2 : timeout > 60 ? 60 : timeout;
            c.search.browser_engine = s.value("browser_engine", c.search.browser_engine);
            c.search.browser_fallback = s.value("browser_fallback", c.search.browser_fallback);
            c.search.max_results_per_query = s.value("max_results_per_query", c.search.max_results_per_query);
            c.search.min_interval_ms = s.value("min_interval_ms", c.search.min_interval_ms);
        }
        if (j.contains("research") && j["research"].is_object()) {
            auto& r = j["research"];
            c.research.max_queries_per_run = r.value("max_queries_per_run", c.research.max_queries_per_run);
            c.research.max_pages_per_run = r.value("max_pages_per_run", c.research.max_pages_per_run);
            c.research.max_claims_per_story = r.value("max_claims_per_story", c.research.max_claims_per_story);
            c.research.min_independent_domains = r.value("min_independent_domains", c.research.min_independent_domains);
        }
        if (j.contains("video") && j["video"].is_object()) {
            auto& v = j["video"];
            c.video.enabled = v.value("enabled", c.video.enabled);
            c.video.base_slots = v.value("base_slots", c.video.base_slots);
            c.video.max_slots = v.value("max_slots", c.video.max_slots);
            c.video.min_weight = v.value("min_weight", c.video.min_weight);
            c.video.max_age_days = v.value("max_age_days", c.video.max_age_days);
            c.video.cache_hours = v.value("cache_hours", c.video.cache_hours);
            c.video.comments = v.value("comments", c.video.comments);
            c.video.comment_limit = v.value("comment_limit", c.video.comment_limit);
            c.video.douyin_ai_text = v.value("douyin_ai_text", c.video.douyin_ai_text);
            if (c.video.base_slots < 0) c.video.base_slots = 0;
            if (c.video.max_slots < c.video.base_slots) c.video.max_slots = c.video.base_slots;
            if (c.video.max_slots > 6) c.video.max_slots = 6;
            if (c.video.comment_limit < 0) c.video.comment_limit = 0;
            if (c.video.comment_limit > 50) c.video.comment_limit = 50;
            if (c.video.cache_hours < 1) c.video.cache_hours = 1;
            if (c.video.max_age_days < 1) c.video.max_age_days = 1;
        }
        if (j.contains("crawler") && j["crawler"].is_object()) {
            auto& k = j["crawler"];
            c.crawler.crawl4ai_url = infra_base(k.value("crawl4ai_url", c.crawler.crawl4ai_url));
            c.crawler.crawl4ai_token = k.value("crawl4ai_token", c.crawler.crawl4ai_token);
            c.crawler.rsshub_url = infra_base(k.value("rsshub_url", c.crawler.rsshub_url));
            int timeout = k.value("crawl4ai_timeout_seconds", c.crawler.crawl4ai_timeout_seconds);
            c.crawler.crawl4ai_timeout_seconds = timeout < 5 ? 5 : timeout > 120 ? 120 : timeout;
            c.crawler.threads = k.value("threads", c.crawler.threads);
            c.crawler.timeout_seconds = k.value("timeout_seconds", c.crawler.timeout_seconds);
            c.crawler.user_agent = k.value("user_agent", c.crawler.user_agent);
            c.crawler.auto_refresh_minutes = k.value("auto_refresh_minutes", c.crawler.auto_refresh_minutes);
            c.crawler.max_items_per_feed = k.value("max_items_per_feed", c.crawler.max_items_per_feed);
            c.crawler.initial_refresh = k.value("initial_refresh_on_empty_db", c.crawler.initial_refresh);
        }
        if (j.contains("digest") && j["digest"].is_object()) {
            c.digest.auto_daily = j["digest"].value("auto_daily", c.digest.auto_daily);
            c.digest.auto_hour = j["digest"].value("auto_hour", c.digest.auto_hour);
        }
        if (j.contains("push") && j["push"].is_object()) {
            auto& p = j["push"];
            c.push.enabled = p.value("enabled", c.push.enabled);
            c.push.webhook_url = p.value("webhook_url", c.push.webhook_url);
            c.push.sign_secret = p.value("sign_secret", c.push.sign_secret);
            c.push.min_new_findings = p.value("min_new_findings", c.push.min_new_findings);
            c.push.max_per_day = p.value("max_per_day", c.push.max_per_day);
            c.push.timeout_seconds = p.value("timeout_seconds", c.push.timeout_seconds);
        }
        if (j.contains("browser") && j["browser"].is_object()) {
            auto& b = j["browser"];
            c.browser.login_profile = b.value("login_profile", c.browser.login_profile);
            c.browser.douyin_login = b.value("douyin_login", c.browser.douyin_login);
        }
    } catch (...) {
        // 配置读出错就保持默认，不崩
    }
    return true;
}

std::vector<SourceDef> sources_load(const std::string& path) {
    std::vector<SourceDef> out;
    std::string txt;
    if (!file_read(path, txt)) return out;
    json j = json::parse(txt, nullptr, false);
    if (j.is_discarded()) return out;
    // 允许根为数组或 {"sources":[...]}
    json arr = j;
    if (j.is_object() && j.contains("sources")) arr = j["sources"];
    if (!arr.is_array()) return out;
    for (auto& e : arr) {
        if (!e.is_object()) continue;
        SourceDef s;
        s.name = e.value("name", "");
        s.url = e.value("url", "");
        s.category_hint = e.value("category_hint", "");
        s.official = e.value("official", false);
        s.enabled = e.value("enabled", true);
        s.fetch_mode = e.value("fetch", std::string("http"));
        s.wait_selector = e.value("wait", std::string(""));
        if (!s.name.empty() && !s.url.empty()) out.push_back(s);
    }
    return out;
}

bool config_save_push(Config& c, const PushConfig& push, std::string& err) {
    err.clear();
    json j = json::object();
    std::string txt;
    if (file_read(c.config_path, txt) && !trim(txt).empty()) {
        json old = json::parse(txt, nullptr, false);
        if (old.is_discarded() || !old.is_object()) {
            err = "config.json 不是合法 JSON，未写入";
            return false;
        }
        j = std::move(old);
    }
    j["push"] = {
        {"enabled", push.enabled},
        {"webhook_url", push.webhook_url},
        {"sign_secret", push.sign_secret},
        {"min_new_findings", push.min_new_findings},
        {"max_per_day", push.max_per_day},
        {"timeout_seconds", push.timeout_seconds}
    };

    std::string tmp = c.config_path + ".tmp";
    if (!file_write(tmp, j.dump(2, ' ', false) + "\n")) {
        err = "无法写入 config.json";
        return false;
    }
    std::wstring wtmp = utf8_to_wide(tmp);
    std::wstring wdst = utf8_to_wide(c.config_path);
    if (!MoveFileExW(wtmp.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(wtmp.c_str());
        err = "替换 config.json 失败";
        return false;
    }
    c.push = push;
    return true;
}

bool config_save_browser(Config& c, bool login_profile, bool douyin_login, std::string& err) {
    err.clear();
    json j = json::object();
    std::string txt;
    if (file_read(c.config_path, txt) && !trim(txt).empty()) {
        json old = json::parse(txt, nullptr, false);
        if (old.is_discarded() || !old.is_object()) {
            err = "config.json 不是合法 JSON，未写入";
            return false;
        }
        j = std::move(old);
    }
    j["browser"] = {
        {"login_profile", login_profile},
        {"douyin_login", douyin_login}
    };

    std::string tmp = c.config_path + ".tmp";
    if (!file_write(tmp, j.dump(2, ' ', false) + "\n")) {
        err = "无法写入 config.json";
        return false;
    }
    std::wstring wtmp = utf8_to_wide(tmp);
    std::wstring wdst = utf8_to_wide(c.config_path);
    if (!MoveFileExW(wtmp.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(wtmp.c_str());
        err = "替换 config.json 失败";
        return false;
    }
    c.browser.login_profile = login_profile;
    c.browser.douyin_login = douyin_login;
    return true;
}

bool sources_save(const std::string& path, const std::vector<SourceDef>& list) {
    json arr = json::array();
    for (auto& s : list) {
        json e;
        e["name"] = s.name;
        e["url"] = s.url;
        e["category_hint"] = s.category_hint;
        if (!s.fetch_mode.empty() && s.fetch_mode != "http") e["fetch"] = s.fetch_mode;
        if (!s.wait_selector.empty()) e["wait"] = s.wait_selector;
        e["official"] = s.official;
        e["enabled"] = s.enabled;
        arr.push_back(e);
    }
    return file_write(path, arr.dump(2, ' ', false) + "\n");
}

} // namespace qq
