// Deterministic source-policy checks (no network, no config).
#include "../src/source_policy.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace qq;

static int failures = 0;

static void check(bool ok, const std::string& name) {
    if (ok) {
        std::printf("PASS  %s\n", name.c_str());
    } else {
        std::printf("FAIL  %s\n", name.c_str());
        failures++;
    }
}

int main() {
    check(source_domain("https://www.nintendo.com/switch-2/news/?x=1") == "nintendo.com", "domain strips www");
    check(source_domain("https://user:pass@EXAMPLE.com:8443/a") == "example.com", "domain strips userinfo/port");
    check(source_tier("https://www.nintendo.com/") == 5, "official brand tier");
    check(classify_source("https://www.nintendo.com/").first_party, "official first party");
    check(source_tier("https://www.reuters.com/technology/") == 4, "major wire tier");
    check(source_tier("https://www.pcgamer.com/") == 3, "specialist tier");
    check(source_tier("https://example.invalid/post") == 2, "unknown tier");
    check(source_tier("https://www.zhihu.com/question/1") == 1, "social tier");
    check(source_tier("https://apps.apple.com/app/id1") == 0, "app store tier");
    check(source_tier("https://arxiv.org/abs/2601.00001") == 4, "institutional tier");
    check(source_tier("https://download.cnet.com/foo") == 0, "download subdomain tier");
    check(source_tier("https://www.cnet.com/news/foo") == 2, "cnet news stays general");
    check(source_tier("https://huggingface.co/blog/foo") == 5, "huggingface blog is primary");
    check(source_tier("https://huggingface.co/models") == 0, "huggingface model list is non-article");
    check(source_tier("https://store.steampowered.com/app/123/Game/") == 0,
          "steam store page is non-article");
    check(source_tier("https://store.steampowered.com/news/app/123") == 5,
          "steam news is first-party");
    check(source_tier("https://www.cnbeta.com.tw/articles/tech/1.htm", "AI 大模型") == 2,
          "aggregator is auxiliary");

    std::vector<std::string> ents = { "Nintendo", "Switch 2" };
    check(first_party_domain_for_entities(ents) == "nintendo.com", "entity alias -> official domain");
    check(domain_matches_entities("www.nintendo.com", ents), "official subdomain matches entity");
    check(!domain_matches_entities("notnintendo.com", ents), "substring domain does not match");
    check(official_site_query(ents, "Switch 2 update").find("site:nintendo.com") == 0, "official site query");

    std::vector<std::string> cn = { "微软", "Windows 11" };
    check(first_party_domain_for_entities(cn) == "microsoft.com", "Chinese alias -> official domain");

    std::vector<std::string> unknown = { "SomeUnlistedProduct" };
    check(first_party_domain_for_entities(unknown).empty(), "unknown entity has no official domain");

    check(first_party_domain_for_text("绝区零新角色登场背景故事") == "mihoyo.com",
          "Chinese text -> official domain");
    check(first_party_domain_for_text("二游 新版本今天上线").empty(),
          "generic Chinese text has no official domain");
    std::string site_q = official_site_query_for_text("明日方舟新干员技能分析");
    check(site_q == "site:hypergryph.com 新干员技能分析", "official site query drops brand name");
    check(official_site_query_for_text("绝区零 新角色 背景故事") ==
              "site:mihoyo.com 新角色 背景故事",
          "Chinese alias site query keeps event terms");
    check(official_site_query_for_text("Call of Duty: Modern Warfare on Switch") ==
              "site:callofduty.com Modern Warfare on Switch",
          "longest alias wins over platform alias");
    check(official_site_query_for_text("来看看《赛博朋克 2077》到底值不值") ==
              "site:cyberpunk.net 赛博朋克 2077",
          "quoted title becomes official site query");
    check(official_site_query_for_text("《赛博朋克 2077》2.5 更新说明").find("site:cyberpunk.net 赛博朋克 2077") == 0,
          "quoted title survives surrounding terms");
    check(official_site_query_for_text("赛博朋克 2077 “这游戏真离谱”") !=
              "site:cyberpunk.net 这游戏真离谱",
          "unrelated quote does not replace subject");
    check(official_site_query_for_text("赛博朋克2077") ==
              "site:cyberpunk.net 赛博朋克2077",
          "short Chinese title keeps full subject");
    check(official_site_query_for_text("赛博朋克 2077") ==
              "site:cyberpunk.net 赛博朋克 2077",
          "spaced short title keeps brand after strip");
    check(official_site_query_for_text("《赛博朋克 2077》2.5 更新说明") ==
              "site:cyberpunk.net 赛博朋克 2077 2.5",
          "quoted title gets version number");
    check(official_site_query_for_text("Windows 11 更新") ==
              "site:microsoft.com Windows 11 更新",
          "short event word falls back to full title");
    {
        std::string q = official_site_query_for_text("明日方舟：终末地 新活动：  ： 公布");
        check(q.find("： ：") == std::string::npos && q.find("：  ：") == std::string::npos,
              "official site query collapses repeated punctuation");
    }

    check(source_tier("https://www.nintendo.com/store/products/switch-2/") == 0,
          "official store product page is non-article");
    check(source_tier("https://www.gcores.com/articles/1", "游戏 新作发售") == 3,
          "Chinese game specialist tier");
    check(source_tier("https://www.gcores.com/articles/1", "AI 大模型发布") == 2,
          "game specialist is general outside its field");
    check(source_tier("https://www.bilibili.com/video/BV1xx411c7mD") == 1,
          "video platform is auxiliary");
    check(classify_source("https://www.bilibili.com/video/BV1xx411c7mD").label == "视频平台",
          "video platform has its own label");
    check(source_tier("https://www.bilibili.com/read/cv1") == 1,
          "bilibili article remains community source");
    check(classify_source("https://www.bilibili.com/read/cv1").label != "视频平台",
          "bilibili article is not a video page");
    check(classify_source("https://b23.tv/abc123").label == "视频平台",
          "b23 short link is a video page");
    check(classify_source("https://www.douyin.com/video/712345").label == "视频平台",
          "douyin video page has video label");
    check(classify_source("https://www.douyin.com/shipin/712345").label == "视频平台",
          "douyin shipin page has video label");
    check(classify_source("https://www.douyin.com/note/712345").label == "视频平台",
          "douyin note page has video label");
    check(classify_source("https://www.iesdouyin.com/share/video/712345").label == "视频平台",
          "iesdouyin share page has video label");
    check(classify_source("https://www.douyin.com/user/abc").label != "视频平台",
          "douyin user page is not a video page");

    check(domain_matches_text("zzz.mihoyo.com", "绝区零 新角色"), "subdomain matches topic brand");
    check(!domain_matches_text("nintendo.com", "索尼 PS5 新作"), "other brand does not match");

    check(source_tier("https://www.reuters.com/", "游戏 新作发售") == 2,
          "general wire is auxiliary for game topic");
    check(source_tier("https://www.pcgamer.com/", "游戏 新作发售") == 3,
          "game specialist stays specialist for game topic");
    check(source_tier("https://www.pcgamer.com/", "AI 大模型发布") == 2,
          "game specialist is general outside its field");
    check(source_tier("https://www.reuters.com/", "AI 大模型发布") == 4,
          "wire stays authority for AI topic");
    check(source_tier("https://www.nintendo.com/", "任天堂 新作") == 5,
          "official gets tier 5 when topic names the brand");
    check(source_tier("https://www.nintendo.com/", "索尼 PS5 新作") == 4,
          "official of another brand is not first-party");
    check(!classify_source("https://www.nintendo.com/", "索尼 PS5 新作").first_party,
          "unrelated official is not flagged first-party");

    if (failures == 0) {
        std::printf("ALL PASS\n");
        return 0;
    }
    std::printf("%d FAILED\n", failures);
    return 1;
}
