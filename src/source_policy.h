// src/source_policy.h — 来源分级：官网/一手来源优先，专业媒体次之，社区和聚合站只作辅助
#pragma once

#include <string>
#include <vector>

namespace qq {

// tier:
//   5 = 官网 / 一手公告（公司 newsroom、官方博客、发行商官网）
//   4 = 机构与权威来源（政府、学校、论文库、通讯社）
//   3 = 单一领域专业媒体（游戏、硬件、AI、安全等）
//   2 = 一般媒体 / 未知站点
//   1 = 社区、个人博客、自媒体
//   0 = 应用商店、下载站、内容农场等非文章来源
struct SourceProfile {
    int tier = 2;
    bool first_party = false;   // 官网/一手公告
    bool social = false;        // 社区/自媒体
    bool low_quality = false;   // 非文章来源
    std::string label;          // 面向用户的中文标签
};

// 从 URL 提取小写域名（去掉 www.、端口、用户信息）。
std::string source_domain(const std::string& url);
// 从 URL 提取路径（不含 query）。
std::string source_path(const std::string& url);

// topic_hint 是当前事件/方向的文字。它决定“单一领域权威”是否成立：
// 游戏主题里综合媒体与政府站降为一般来源，科技主题里科技专业媒体保持权威；
// 官网只有在本主题点名该品牌时才算一手来源。
SourceProfile classify_source(const std::string& url, const std::string& topic_hint = "");
int source_tier(const std::string& url, const std::string& topic_hint = "");
const char* source_tier_label(int tier);
bool source_is_auxiliary(int tier);

// 如果实体能映射到已知官网（Nintendo → nintendo.com），返回该域名；否则返回空。
std::string first_party_domain_for_entities(const std::vector<std::string>& entities);
// 文本只是品牌/作品名（“原神”“Genshin Impact”“duo 原神”），没有本轮事件
// 指向。这种核心生成“官方/公告/发售时间/价格”查询只会召回首页和旧攻略。
bool text_is_brand_only(const std::string& text);
// 域名是否属于这段文字里提到的某个品牌（用于判断官网是不是“这件事的官网”）。
bool domain_matches_text(const std::string& domain, const std::string& text);
// 品牌/作品名是不是只是分句里的对比对象（“均分超《原神》”）。
// 这种位置上的品牌不能作为“这件事的官网”归属。
bool mention_is_comparison(const std::string& text, size_t pos);
// 文本里最早出现的品牌是否是对比对象。
bool first_brand_is_comparison(const std::string& text);
// 直接从一段自然语言里找品牌/产品名并映射到官网；中文专名（绝区零、明日方舟）
// 无法靠 ASCII 实体抽取拿到时用这个。
std::string first_party_domain_for_text(const std::string& text);
// 从整段文字生成官网定向查询：命中品牌别名后把品牌名从查询词里去掉，
// 只留事件词（site:hypergryph.com 新干员 技能），避免官网搜索只按品牌名
// 返回首页/旧公告。
std::string official_site_query_for_text(const std::string& text);
// 域名是否就是这些实体对应的官网（含子域），用于给“第一方”加分。
bool domain_matches_entities(const std::string& domain, const std::vector<std::string>& entities);

// 构造一条官网定向查询；无法判断官网时返回空。
std::string official_site_query(const std::vector<std::string>& entities, const std::string& terms);

} // namespace qq
