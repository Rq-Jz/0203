#pragma once
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "json.hpp"
#include "store.h"

namespace qq {
enum class FilterMode { Discovery, EventTrack, Verify };
enum class RelevanceTier { Reject = 0, Side = 1, Main = 2 };
struct FilterContext {
    FilterMode mode = FilterMode::Discovery;
    std::string direction_name, direction_intent, topic_hint;
    std::vector<std::string> subject_anchors;
    std::string event_headline;
    std::vector<std::string> event_anchors, hard_versions;
    int window_days = 14;
    std::set<std::string> seen_urls;
};
struct RejectedSample { std::string url, title, stage, reason_code, detail; };
struct FilterAudit {
    static constexpr size_t max_samples = 20;
    std::map<std::string, int> stage_in, stage_pass, reason_counts;
    std::vector<RejectedSample> samples;
    void record_pass(const std::string& stage);
    void record_reject(const std::string& stage, const std::string& reason_code,
                       const std::string& url, const std::string& title = "", const std::string& detail = "");
    std::string summary_line() const;
    nlohmann::json to_json() const;
};
std::vector<std::string> extract_hard_versions(const std::string& text, const std::string& exclude_core = "");
std::string extract_url_date(const std::string& url);
bool url_looks_article_clean(const std::string& url);
bool is_junk_source_url(const std::string& url);
bool is_index_like_page(const std::string& url, const std::string& title);
bool is_evergreen_landing_page(const std::string& url, const std::string& title);
bool check_freshness(const std::string& url, const std::string& snippet, const std::string& published,
                     int window_days, bool require_date, std::string& reason_out, std::time_t now_ts = 0);
bool check_url_hygiene(const std::string& url, const std::string& title, const std::string& snippet,
                       const std::string& published_hint, bool is_video, int effective_window_days,
                       const FilterContext& ctx, FilterAudit* audit, std::string& reason_out, std::time_t now_ts = 0);
bool check_page_hygiene(const PageRow& page, bool is_video, int effective_window_days,
                        const FilterContext& ctx, std::set<std::string>& text_seen_fps,
                        FilterAudit* audit, std::string& reason_out, std::time_t now_ts = 0);
struct FeedScreenItem { ItemRow item; double score = 0.0; bool rescued_by_vec = false; };
std::vector<FeedScreenItem> screen_local_feed(const FilterContext& ctx, const std::vector<ItemRow>& candidates,
                                            const std::map<long long, double>& vec_sim, FilterAudit* audit);
bool check_serp_prefilter(const std::string& url, const std::string& title, const std::string& snippet,
                          const std::string& query, const std::string& lang, const std::string& site_domain,
                          const FilterContext& ctx, FilterAudit* audit, std::string& reason_out);
RelevanceTier verify_page_relevance(const PageRow& page, bool is_video, bool is_local_seed,
                                    const FilterContext& ctx, double vec_sim, FilterAudit* audit, std::string& reason_out);
struct GroundingResult {
    bool ok = false, repaired = false;
    std::string final_quote, reason_code;
};
GroundingResult verify_claim_grounding(const std::string& claim_text, const std::string& raw_quote,
                                       const std::string& claim_basis, bool is_video,
                                       const std::string& url_for_audit, FilterAudit* audit);
struct RankInput {
    std::string url, title, snippet, published;
    RelevanceTier tier = RelevanceTier::Main;
    int llm_rank = -1;
    bool targeted_official = false, is_video = false;
    double video_weight = 0.0;
};
double score_candidate_soft(const RankInput& in, const FilterContext& ctx, std::time_t now_ts = 0);
} // namespace qq
