// Deterministic infrastructure tests: no live services or network required.
#include "../src/infra_client.h"
#include "../src/http_client.h"
#include "json.hpp"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++g_fail;
}
int main() {
    SetConsoleOutputCP(CP_UTF8);
    using namespace qq;
    using nlohmann::json;
    const std::string base = "http://127.0.0.1:1200";
    check(is_allowed_rsshub_url(base + "/mihoyo/bbs/official/2/1", base), "RSSHub route accepted");
    check(is_allowed_rsshub_url(base + "/x", base + "/"), "base trailing slash accepted");
    check(is_allowed_rsshub_url(base, base), "bare origin accepted");
    check(!is_allowed_rsshub_url("http://127.0.0.1:12009/x", base), "port prefix rejected");
    check(!is_allowed_rsshub_url(base + "@evil.com/x", base), "userinfo rejected");
    check(!is_allowed_rsshub_url("http://169.254.169.254/latest", base), "metadata host rejected");
    check(!is_allowed_rsshub_url("http://192.168.1.1:1200/x", base), "other LAN host rejected");
    check(!is_allowed_rsshub_url(base + "/x", ""), "empty configuration rejected");
    check(!is_allowed_rsshub_url("https://127.0.0.1:1200/x", base), "scheme mismatch rejected");
    check(is_allowed_rsshub_url("HTTP://LOCALHOST:80/x", "http://localhost/"), "case and default HTTP port normalized");
    check(is_allowed_rsshub_url("https://localhost:443/x", "HTTPS://LOCALHOST"), "default HTTPS port normalized");
    check(!is_allowed_rsshub_url(base + "?x", base), "query without slash rejected");
    check(!is_allowed_rsshub_url(base + "#x", base), "fragment without slash rejected");
    check(is_allowed_rsshub_url(base + "/?x#y", base), "query and fragment after slash accepted");
    check(!is_allowed_rsshub_url("http://127.0.0.1:1200\\@evil.com/x", base), "backslash rejected");
    check(!is_allowed_rsshub_url("http://127.0.0.1%3A1200/x", base), "encoded authority rejected");
    check(!is_allowed_rsshub_url("http://localhost:65536/x", "http://localhost:65536"), "out of range port rejected");
    check(!is_allowed_rsshub_url("http://localhost:/x", "http://localhost"), "empty port rejected");
    check(!is_allowed_rsshub_url("http://localhost:abc/x", "http://localhost"), "non-numeric port rejected");
    check(!is_allowed_rsshub_url("http://localhost:0/x", "http://localhost:0"), "zero port rejected");
    check(!is_allowed_rsshub_url("ftp://localhost/x", "ftp://localhost"), "non HTTP scheme rejected");
    check(!is_allowed_rsshub_url("http://user@localhost/x", "http://user@localhost"), "userinfo in base rejected");
    check(!is_allowed_rsshub_url("http://localhost\n/x", "http://localhost"), "control character rejected");
    check(is_allowed_rsshub_url("http://[::1]:1200/x", "http://[::1]:1200/"), "bracketed IPv6 accepted");
    check(!is_allowed_rsshub_url("http://[::1]:12009/x", "http://[::1]:1200"), "IPv6 port mismatch rejected");
    check(!is_allowed_rsshub_url("http://[:::]/x", "http://[:::]"), "malformed IPv6 rejected");
    check(http_get_local("http://169.254.169.254/latest", 1, "").err == "拒绝访问内网地址", "no implicit metadata exception");
    check(http_get_local("http://127.0.0.1:12009/x", 1, "", {}, base).err == "拒绝访问内网地址", "local HTTP enforces port boundary");
    check(http_get_local(base + "@127.0.0.1/x", 1, "", {}, base).err == "拒绝访问内网地址", "local HTTP rejects userinfo");
    check(http_get(base + "/x", 1, "").err == "拒绝访问内网地址", "ordinary HTTP still rejects loopback");

    check(url_encode_component(u8"中文 &") == "%E4%B8%AD%E6%96%87%20%26", "UTF-8 percent encoding");
    check(url_encode_component("AZaz09-._~/?#") == "AZaz09-._~%2F%3F%23", "RFC unreserved encoding");
    auto search = build_searxng_search_url(base + "/", u8"中文", "zh", 1, "bing,google");
    check(search == base + "/search?format=json&q=%E4%B8%AD%E6%96%87&language=zh-CN&time_range=day&engines=bing%2Cgoogle", "complete Chinese search URL");
    for (int days : {2, 7, 8, 31, 32, 365}) {
        const char* range = days <= 7 ? "week" : days <= 31 ? "month" : "year";
        auto u = build_searxng_search_url(base, "q", "en", days);
        check(u.find(std::string("time_range=") + range) != std::string::npos, "search time range boundary");
        check(u.find("language=en-US") != std::string::npos && u.find("engines=") == std::string::npos, "English and optional engines");
    }
    for (int days : {0, -1}) {
        auto u = build_searxng_search_url(base, "q", "", days);
        check(u.find("time_range") == std::string::npos && u.find("language=zh-CN") != std::string::npos, "no time restriction and default Chinese");
    }
    std::string err;
    std::vector<SearxngHit> hits;
    const std::string results = R"({"results":[{"title":"Title","url":"https://example.com/a","content":"Snippet","publishedDate":"2026-12-11","engines":["bing"],"score":1.25},{"url":"https://example.com/b","engine":"google"}]})";
    check(parse_searxng_response(results, 1, hits, err) && hits.size() == 1 && err.empty(), "SearXNG max_results");
    check(hits.size() == 1 && hits[0].title == "Title" && hits[0].url == "https://example.com/a" && hits[0].snippet == "Snippet" && hits[0].published == "2026-12-11" && hits[0].engine == "bing" && hits[0].score == 1.25, "SearXNG fields parsed");
    check(parse_searxng_response(results, 2, hits, err) && hits.size() == 2 && hits[1].engine == "google", "singular engine fallback");
    check(parse_searxng_response(results, 0, hits, err) && hits.empty(), "zero result limit");
    check(!parse_searxng_response("{", 5, hits, err) && hits.empty() && !err.empty(), "invalid search JSON fails cleanly");
    check(!parse_searxng_response(R"({"results":{}})", 5, hits, err), "invalid results type rejected");
    check(parse_searxng_response(R"({"results":[null,{}, {"url":"https://example.com","score":"bad","title":5}]})", 5, hits, err) && hits.size() == 1, "malformed optional search fields safe");

    auto request = json::parse(build_crawl4ai_request("https://example.com/\"x"));
    auto params = request["crawler_config"]["params"];
    check(request["urls"][0] == "https://example.com/\"x" && request["crawler_config"]["type"] == "CrawlerRunConfig", "crawl request URL escaped and typed");
    check(params["cache_mode"] == "bypass" && params["word_count_threshold"] == 10 && params["remove_overlay_elements"] == true && params["excluded_tags"] == json::array({"nav", "footer", "aside", "header", "form"}), "crawl extraction settings");
    check(params["markdown_generator"]["type"] == "DefaultMarkdownGenerator" && params["markdown_generator"]["params"]["content_filter"] == json::parse(R"({"type":"PruningContentFilter","params":{"threshold":0.48,"threshold_type":"fixed","min_word_threshold":5}})"), "pruning generator configuration");
    Crawl4aiPage page;
    const std::string fit(200, 'f');
    json row = {{"success", true}, {"url", "https://example.com/final"},
                {"markdown", {{"fit_markdown", fit}, {"raw_markdown", "raw"}}},
                {"metadata", {{"title", "Title"}, {"author", "Author"}, {"article:published_time", "2026-12-11"}, {"og:site_name", "Site"}, {"language", "zh"}}}};
    auto crawl = [&]() { return parse_crawl4ai_response(json{{"results", json::array({row})}}.dump(), "fallback", page, err); };
    check(crawl() && page.text == fit, "200 byte fit Markdown preferred");
    check(page.title == "Title" && page.author == "Author" && page.published == "2026-12-11" && page.site_name == "Site" && page.lang == "zh" && page.url == "https://example.com/final", "crawl metadata extracted");
    row["markdown"]["fit_markdown"] = std::string(199, 'f');
    check(crawl() && page.text == "raw", "short fit falls back to raw");
    row["markdown"]["fit_markdown"] = "";
    check(crawl() && page.text == "raw", "empty fit falls back to raw");
    row["markdown"]["markdown"] = "normal";
    check(crawl() && page.text == "normal", "regular Markdown preferred over raw");
    row["metadata"] = {{"og:title", "OG"}, {"byline", "Byline"}, {"datePublished", "date"}};
    check(crawl() && page.title == "OG" && page.author == "Byline" && page.published == "date", "alternate metadata keys");
    row["metadata"] = {{"pubdate", "pub"}};
    check(crawl() && page.published == "pub", "pubdate fallback");
    row["metadata"] = {{"published_time", "preferred"}, {"article:published_time", "other"}};
    check(crawl() && page.published == "preferred", "published_time priority");
    check(parse_crawl4ai_response(R"({"success":true,"markdown":"flat Markdown"})", "fallback", page, err) && page.text == "flat Markdown" && page.url == "fallback", "flat md response");
    check(!parse_crawl4ai_response(R"({"success":false,"markdown":"ignored"})", "fallback", page, err) && page.text.empty() && !err.empty(), "flat failure resets output");
    row["success"] = false;
    check(!crawl() && !err.empty(), "nested extraction failure");
    check(!parse_crawl4ai_response("invalid", "", page, err), "invalid crawl JSON");
    check(!parse_crawl4ai_response(R"({"results":[]})", "", page, err), "empty crawl results");
    check(!parse_crawl4ai_response(R"({"success":true,"markdown":42})", "", page, err), "invalid Markdown type");
    Config cfg;
    check(cfg.search.searxng_url.empty() && cfg.search.searxng_engines.empty() && cfg.search.searxng_timeout_seconds == 12 && cfg.crawler.crawl4ai_url.empty() && cfg.crawler.crawl4ai_token.empty() && cfg.crawler.crawl4ai_timeout_seconds == 30 && cfg.crawler.rsshub_url.empty(), "infrastructure config defaults");
    bool unreachable = true;
    check(!searxng_search(cfg, "q", "en", 1, 5, hits, unreachable, err) && !unreachable && !err.empty(), "unconfigured search is not network failure");
    unreachable = true;
    check(!crawl4ai_fetch(cfg, "https://example.com", page, unreachable, err) && !unreachable && !err.empty(), "unconfigured crawl is not network failure");
    if (g_fail) { std::printf("%d FAILED\n", g_fail); return 1; }
    std::printf("ALL PASS\n");
    return 0;
}
