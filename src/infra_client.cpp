#include "infra_client.h"
#include "http_client.h"
#include "util.h"
#include "json.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>

namespace qq {
using nlohmann::json;
namespace {
struct Origin { std::string scheme, host; int port = 0; };
bool origin(const std::string& url, Origin& out) {
    for (unsigned char c : url)
        if (c <= 32 || c == 127 || c == '\\') return false;
    auto split = url.find("://");
    if (split == std::string::npos) return false;
    out.scheme = to_lower(url.substr(0, split));
    if (out.scheme != "http" && out.scheme != "https") return false;
    auto end = url.find_first_of("/?#", split + 3);
    if (end != std::string::npos && url[end] != '/') return false;
    std::string authority = url.substr(split + 3, end == std::string::npos ? end : end - split - 3);
    if (authority.empty() || authority.find_first_of("@%") != std::string::npos) return false;
    std::string port;
    if (authority[0] == '[') {
        auto close = authority.find(']');
        if (close == std::string::npos || close == 1) return false;
        out.host = to_lower(authority.substr(0, close + 1));
        in6_addr address{};
        if (InetPtonA(AF_INET6, out.host.substr(1, close - 1).c_str(), &address) != 1) return false;
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != ':') return false;
            port = authority.substr(close + 2);
            if (port.empty()) return false;
        }
    } else {
        auto colon = authority.find(':');
        out.host = to_lower(authority.substr(0, colon));
        if (out.host.empty()) return false;
        for (char c : out.host)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return false;
        if (colon != std::string::npos) {
            port = authority.substr(colon + 1);
            if (port.empty()) return false;
        }
    }
    out.port = out.scheme == "https" ? 443 : 80;
    if (!port.empty()) {
        int n = 0;
        for (char c : port) {
            if (c < '0' || c > '9') return false;
            n = n * 10 + c - '0';
            if (n > 65535) return false;
        }
        if (!n) return false;
        out.port = n;
    }
    return true;
}
std::string base(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}
std::string str(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : "";
}
std::string first(const json& j, std::initializer_list<const char*> keys) {
    for (auto k : keys) { auto s = str(j, k); if (!s.empty()) return s; }
    return "";
}
bool failed(const json& j) {
    auto it = j.find("success");
    return it != j.end() && (!it->is_boolean() || !it->get<bool>());
}
bool response_ok(const HttpResponse& r, bool& unreachable, std::string& err) {
    unreachable = r.status == 0 &&
        (r.err.find("WinHTTP 12029:") != std::string::npos ||
         r.err.find("WinHTTP 12002:") != std::string::npos ||
         r.err.find("WinHTTP 12007:") != std::string::npos ||
         r.err.find("WinHTTP 12030:") != std::string::npos ||
         r.err.find("WinHTTP 12031:") != std::string::npos);
    if (r.ok()) return true;
    err = r.err.empty() ? "HTTP " + std::to_string(r.status) : r.err;
    return false;
}
} // namespace

bool is_allowed_rsshub_url(const std::string& url, const std::string& rsshub_base_url) {
    Origin a, b;
    return origin(url, a) && origin(rsshub_base_url, b) &&
        a.scheme == b.scheme && a.host == b.host && a.port == b.port;
}
std::string url_encode_component(const std::string& s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}
std::string build_searxng_search_url(const std::string& base_url, const std::string& query,
                                   const std::string& lang, int window_days, const std::string& engines) {
    std::string url = base(base_url) + "/search?format=json&q=" + url_encode_component(query) +
        "&language=" + (lang == "en" ? "en-US" : "zh-CN");
    if (window_days > 0) url += std::string("&time_range=") +
        (window_days <= 1 ? "day" : window_days <= 7 ? "week" : window_days <= 31 ? "month" : "year");
    if (!engines.empty()) url += "&engines=" + url_encode_component(engines);
    return url;
}
bool parse_searxng_response(const std::string& body, int max_results,
                           std::vector<SearxngHit>& out, std::string& err) {
    out.clear(); err.clear();
    auto j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("results") || !j["results"].is_array()) {
        err = "Invalid SearXNG results"; return false;
    }
    for (const auto& row : j["results"]) {
        if (static_cast<int>(out.size()) >= max_results) break;
        if (!row.is_object()) continue;
        SearxngHit h;
        h.url = str(row, "url");
        if (h.url.empty()) continue;
        h.title = str(row, "title"); h.snippet = str(row, "content");
        h.published = str(row, "publishedDate"); h.engine = str(row, "engine");
        if (h.engine.empty() && row.contains("engines") && row["engines"].is_array())
            for (const auto& e : row["engines"]) if (e.is_string()) { h.engine = e.get<std::string>(); break; }
        if (row.contains("score") && row["score"].is_number()) h.score = row["score"].get<double>();
        out.push_back(std::move(h));
    }
    return true;
}
bool searxng_search(const Config& cfg, const std::string& query, const std::string& lang,
                    int window_days, int max_results, std::vector<SearxngHit>& out,
                    bool& unreachable_out, std::string& err) {
    out.clear(); err.clear(); unreachable_out = false;
    if (cfg.search.searxng_url.empty()) { err = "SearXNG is not configured"; return false; }
    auto r = http_get_local(build_searxng_search_url(cfg.search.searxng_url, query, lang,
        window_days, cfg.search.searxng_engines), cfg.search.searxng_timeout_seconds,
        cfg.crawler.user_agent, {}, cfg.search.searxng_url);
    return response_ok(r, unreachable_out, err) && parse_searxng_response(r.body, max_results, out, err);
}
std::string build_crawl4ai_request(const std::string& url) {
    json j = json::parse(R"({"crawler_config":{"type":"CrawlerRunConfig","params":{"cache_mode":"bypass","word_count_threshold":10,"excluded_tags":["nav","footer","aside","header","form"],"remove_overlay_elements":true,"markdown_generator":{"type":"DefaultMarkdownGenerator","params":{"content_filter":{"type":"PruningContentFilter","params":{"threshold":0.48,"threshold_type":"fixed","min_word_threshold":5}}}}}}})");
    j["urls"] = json::array({url});
    return j.dump();
}
bool parse_crawl4ai_response(const std::string& body, const std::string& fallback_url,
                            Crawl4aiPage& out, std::string& err) {
    out = {}; err.clear();
    auto j = json::parse(body, nullptr, false);
    if (!j.is_object() || failed(j)) { err = "Invalid or unsuccessful Crawl4AI response"; return false; }
    const json* row = &j;
    if (j.contains("results")) {
        if (!j["results"].is_array() || j["results"].empty()) { err = "Empty Crawl4AI results"; return false; }
        row = &j["results"][0];
    }
    if (!row->is_object() || failed(*row)) { err = "Crawl4AI extraction failed"; return false; }
    Crawl4aiPage page;
    page.url = str(*row, "url"); if (page.url.empty()) page.url = fallback_url;
    auto md = row->find("markdown");
    if (md != row->end()) {
        if (md->is_string()) page.text = md->get<std::string>();
        else if (md->is_object()) {
            page.text = str(*md, "fit_markdown");
            if (page.text.size() < 200) page.text = first(*md, {"markdown", "raw_markdown"});
        }
    }
    if (page.text.empty()) { err = "Crawl4AI returned no Markdown"; return false; }
    auto meta = row->find("metadata");
    if (meta != row->end() && meta->is_object()) {
        page.title = first(*meta, {"title", "og:title"});
        page.author = first(*meta, {"author", "byline"});
        page.lang = str(*meta, "language");
        page.site_name = str(*meta, "og:site_name");
        page.published = first(*meta, {"published_time", "article:published_time", "datePublished", "pubdate"});
    }
    out = std::move(page); return true;
}
bool crawl4ai_fetch(const Config& cfg, const std::string& url, Crawl4aiPage& out,
                   bool& unreachable_out, std::string& err) {
    out = {}; err.clear(); unreachable_out = false;
    if (cfg.crawler.crawl4ai_url.empty()) { err = "Crawl4AI is not configured"; return false; }
    std::map<std::string, std::string> headers;
    if (!cfg.crawler.crawl4ai_token.empty()) headers["Authorization"] = "Bearer " + cfg.crawler.crawl4ai_token;
    auto r = http_post_json(base(cfg.crawler.crawl4ai_url) + "/crawl", build_crawl4ai_request(url),
                            cfg.crawler.crawl4ai_timeout_seconds, headers);
    if (r.status == 404 || r.status == 422) {
        json request = {{"url", url}, {"f", "fit"}, {"q", nullptr}, {"c", "0"}};
        r = http_post_json(base(cfg.crawler.crawl4ai_url) + "/md", request.dump(),
                           cfg.crawler.crawl4ai_timeout_seconds, headers);
    }
    return response_ok(r, unreachable_out, err) && parse_crawl4ai_response(r.body, url, out, err);
}
} // namespace qq
