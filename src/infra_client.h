#pragma once
#include <string>
#include <vector>
#include "config.h"

namespace qq {
struct SearxngHit {
    std::string title, url, snippet, published, engine;
    double score = 0.0;
};
struct Crawl4aiPage {
    std::string url, title, text, lang, author, published, site_name;
};
bool is_allowed_rsshub_url(const std::string& url, const std::string& rsshub_base_url);
std::string url_encode_component(const std::string& s);
std::string build_searxng_search_url(const std::string& base_url, const std::string& query,
                                   const std::string& lang, int window_days,
                                   const std::string& engines = "");
bool parse_searxng_response(const std::string& body, int max_results,
                           std::vector<SearxngHit>& out, std::string& err);
bool searxng_search(const Config& cfg, const std::string& query, const std::string& lang,
                    int window_days, int max_results, std::vector<SearxngHit>& out,
                    bool& unreachable_out, std::string& err);
std::string build_crawl4ai_request(const std::string& url);
bool parse_crawl4ai_response(const std::string& body, const std::string& fallback_url,
                            Crawl4aiPage& out, std::string& err);
bool crawl4ai_fetch(const Config& cfg, const std::string& url, Crawl4aiPage& out,
                   bool& unreachable_out, std::string& err);
} // namespace qq
