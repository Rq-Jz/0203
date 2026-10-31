// src/feed.h — RSS 2.0 / Atom 解析
#pragma once
#include <string>
#include <vector>

namespace qq {

struct FeedItem {
    std::string title;
    std::string link;
    std::string guid;
    std::string author;
    std::string pub_raw;
    long long pub_ts = 0;      // UTC epoch，解析失败为 0
    std::string content;       // 原始正文/摘要（可能是 HTML）
};

std::vector<FeedItem> parse_feed(const std::string& xml, const std::string& source_url);

} // namespace qq
