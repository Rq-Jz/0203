// src/feed.cpp — 用 pugixml 解析 RSS2.0 / Atom（含 RDF 兜底）
#include "feed.h"
#include "util.h"
#include "pugixml.hpp"

namespace qq {

static std::string child_text(pugi::xml_node n, const char* name) {
    pugi::xml_node c = n.child(name);
    if (!c) return "";
    return c.text().as_string();
}

static std::string pick_text(pugi::xml_node n, std::initializer_list<const char*> names) {
    for (auto nm : names) {
        std::string t = child_text(n, nm);
        if (!trim(t).empty()) return t;
    }
    return "";
}

static void fill_common(FeedItem& it, pugi::xml_node node) {
    it.title = trim(pick_text(node, { "title" }));
    it.author = trim(pick_text(node, { "dc:creator", "creator", "author" }));
    it.pub_raw = trim(pick_text(node, { "pubDate", "dc:date", "published", "updated", "date" }));
    it.pub_ts = parse_feed_date(it.pub_raw);
    // 正文：优先长的（content:encoded 常比 description 全）
    std::string desc = pick_text(node, { "description", "summary" });
    std::string enc = pick_text(node, { "content:encoded", "encoded", "content" });
    it.content = enc.size() > desc.size() ? enc : desc;
}

static std::string atom_link(pugi::xml_node node) {
    // 优先 rel="alternate"，否则第一个有 href 的 link
    std::string fallback;
    for (pugi::xml_node ln : node.children("link")) {
        std::string href = ln.attribute("href").as_string();
        if (href.empty()) continue;
        std::string rel = ln.attribute("rel").as_string();
        if (rel.empty() || rel == "alternate") return href;
        if (fallback.empty()) fallback = href;
    }
    return fallback;
}

std::vector<FeedItem> parse_feed(const std::string& xml_in, const std::string& source_url) {
    (void)source_url;
    std::vector<FeedItem> out;
    if (xml_in.empty()) return out;

    // 部分中文源（新浪科技等老站）是 GBK/GB2312 编码：按 XML 声明检测并转 UTF-8
    std::string xml = xml_in;
    {
        std::string low;
        size_t n = std::min<size_t>(xml.size(), 400);
        low.reserve(n);
        for (size_t i = 0; i < n; ++i) low.push_back((char)tolower((unsigned char)xml[i]));
        if (low.find("encoding=\"gb") != std::string::npos || low.find("encoding='gb") != std::string::npos) {
            xml = gbk_to_utf8(xml);
        }
    }

    pugi::xml_document doc;
    pugi::xml_parse_result res = doc.load_buffer(xml.data(), xml.size(),
        pugi::parse_default | pugi::parse_trim_pcdata);
    if (!res) {
        // 有些源开头有 BOM/垃圾字符，从第一个 '<' 重试
        size_t p = xml.find('<');
        if (p == std::string::npos || p == 0) return out;
        pugi::xml_parse_result r2 = doc.load_buffer(xml.data() + p, xml.size() - p,
            pugi::parse_default | pugi::parse_trim_pcdata);
        if (!r2) return out;
    }

    // 收集条目节点：RSS/RDF 用 //item（注意 RSS 的 item 在 channel 之下），Atom 用 //entry
    std::vector<pugi::xml_node> nodes;
    for (pugi::xpath_node xn : doc.select_nodes("//item")) nodes.push_back(xn.node());
    if (nodes.empty()) {
        for (pugi::xpath_node xn : doc.select_nodes("//entry")) nodes.push_back(xn.node());
    }

    for (auto& node : nodes) {
        FeedItem it;
        fill_common(it, node);
        // 链接：RSS 为 <link>文本</link>；Atom 为 <link href="..."/>（无文本）
        it.link = trim(pick_text(node, { "link" }));
        if (it.link.empty()) it.link = trim(atom_link(node));
        it.guid = trim(pick_text(node, { "guid", "id" }));
        if (it.link.empty() && !it.guid.empty() && starts_with(it.guid, "http")) it.link = it.guid;
        if (it.title.empty() || it.link.empty()) continue;
        out.push_back(std::move(it));
    }
    return out;
}

} // namespace qq
