// src/video_source.cpp — 视频平台检索与文字材料整理
#include "video_source.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>
#include <set>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include "browser.h"
#include "http_client.h"
#include "json.hpp"
#include "util.h"

using nlohmann::json;

namespace qq {

namespace {

const char* kBiliReferer = "https://www.bilibili.com/";
const char* kBiliApi = "https://api.bilibili.com";

// WBI 的固定混淆表。B站前端每天轮换 img_key/sub_key，但这张表是固定的。
const int kMixinKeyEncTab[] = {
    46, 47, 18, 2, 53, 8, 23, 32, 15, 50, 10, 31, 58, 3, 45, 35,
    27, 43, 5, 49, 33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13,
    37, 48, 7, 16, 24, 55, 40, 61, 26, 17, 0, 1, 60, 51, 30, 4,
    22, 25, 54, 21, 56, 59, 6, 63, 57, 62, 11, 36, 20, 34, 44, 52
};

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

// encodeURIComponent 的等价物，用于 WBI 签名；比 url_encode 多保留 !'()*。
std::string wbi_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' ||
            c == '!' || c == '\'' || c == '(' || c == ')' || c == '*') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

std::string host_of(const std::string& url) {
    size_t p = url.find("://");
    size_t a = p == std::string::npos ? 0 : p + 3;
    size_t e = url.find_first_of("/?#", a);
    std::string h = url.substr(a, e == std::string::npos ? std::string::npos : e - a);
    size_t at = h.rfind('@');
    if (at != std::string::npos) h = h.substr(at + 1);
    size_t colon = h.rfind(':');
    if (colon != std::string::npos &&
        h.find_first_not_of("0123456789", colon + 1) == std::string::npos)
        h = h.substr(0, colon);
    return to_lower(h);
}

std::string path_of_url(const std::string& url) {
    size_t p = url.find("://");
    size_t a = p == std::string::npos ? 0 : p + 3;
    size_t slash = url.find('/', a);
    if (slash == std::string::npos) return "/";
    size_t e = url.find_first_of("?#", slash);
    return url.substr(slash, e == std::string::npos ? std::string::npos : e - slash);
}

bool host_is(const std::string& host, const char* base) {
    std::string b = base;
    return host == b || ends_with(host, "." + b);
}

std::string clean_html_text(const std::string& raw) {
    std::string out;
    bool in_tag = false;
    for (char c : raw) {
        if (c == '<') in_tag = true;
        else if (c == '>') in_tag = false;
        else if (!in_tag) out += c;
    }
    out = replace_all(out, "&amp;", "&");
    out = replace_all(out, "&quot;", "\"");
    out = replace_all(out, "&#39;", "'");
    out = replace_all(out, "&apos;", "'");
    out = replace_all(out, "&lt;", "<");
    out = replace_all(out, "&gt;", ">");
    out = replace_all(out, "&nbsp;", " ");
    return trim(out);
}

std::string fmt_count(long long n) {
    char b[64];
    if (n >= 100000000) snprintf(b, sizeof(b), "%.1f亿", (double)n / 100000000.0);
    else if (n >= 10000) snprintf(b, sizeof(b), "%.1f万", (double)n / 10000.0);
    else snprintf(b, sizeof(b), "%lld", n);
    std::string s = b;
    s = replace_all(s, ".0万", "万");
    s = replace_all(s, ".0亿", "亿");
    return s;
}

long long json_num(const json& v) {
    if (v.is_number_integer()) return v.get<long long>();
    if (v.is_number_float()) return (long long)v.get<double>();
    if (v.is_string()) return parse_cn_count(v.get<std::string>());
    return 0;
}

std::string json_str(const json& j, const char* key) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_string()) return "";
    return trim(j[key].get<std::string>());
}

std::string json_str_at(const json& j, const char* key1, const char* key2) {
    if (!j.is_object() || !j.contains(key1) || !j[key1].is_object()) return "";
    return json_str(j[key1], key2);
}

std::map<std::string, std::string> bili_headers(const std::string& referer = kBiliReferer,
                                               const std::string& origin = "https://www.bilibili.com") {
    // 搜索接口没有 Cookie 会返回 412；空间接口只认真实的 buvid3/buvid4，
    // 自己随机拼一个会被判成 -352。先向 B站领一对设备标识，领不到再退回随机值。
    static std::string buvid, buvid4;
    static long long buvid_at = 0;
    long long now = now_epoch();
    if (buvid.empty() || now - buvid_at > 6 * 3600) {
        HttpResponse r = http_get("https://api.bilibili.com/x/frontend/finger/spi", 8,
                                  "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                                  "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Safari/537.36",
                                  { {"Accept", "application/json, text/plain, */*"} });
        json j = r.ok() ? json::parse(r.body, nullptr, false) : json();
        if (j.is_object() && j.value("code", -1) == 0 && j.contains("data") &&
            j["data"].is_object()) {
            buvid = trim(j["data"].value("b_3", std::string("")));
            buvid4 = trim(j["data"].value("b_4", std::string("")));
            if (!buvid.empty()) buvid_at = now;
        }
        if (buvid.empty()) {
            std::random_device rd;
            std::mt19937_64 rng(((uint64_t)rd() << 32) ^ rd() ^ (uint64_t)now);
            const char* hex = "0123456789ABCDEF";
            auto block = [&](int n) {
                std::string s;
                for (int i = 0; i < n; ++i) s += hex[rng() % 16];
                return s;
            };
            buvid = block(8) + "-" + block(4) + "-" + block(4) + "-" +
                    block(4) + "-" + block(12) + "infoc";
        }
    }
    std::string org = origin;
    while (!org.empty() && org.back() == '/') org.pop_back();
    std::string cookie = "buvid3=" + buvid + "; b_nut=" + std::to_string(now);
    if (!buvid4.empty()) cookie += "; buvid4=" + buvid4;
    return {
        {"Referer", referer},
        {"Accept", "application/json, text/plain, */*"},
        {"Origin", org},
        {"Cookie", cookie}
    };
}

std::string md5_hex(const std::string& in) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_MD5_ALGORITHM, nullptr, 0) < 0)
        return "";
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return "";
    }
    unsigned char digest[16] = {};
    NTSTATUS st = BCryptHashData(hash, (PUCHAR)in.data(), (ULONG)in.size(), 0);
    if (st >= 0) st = BCryptFinishHash(hash, digest, (ULONG)sizeof(digest), 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (st < 0) return "";
    char out[33] = {};
    for (int i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", digest[i]);
    return std::string(out, 32);
}

std::string key_from_url(const std::string& u) {
    size_t slash = u.rfind('/');
    std::string f = slash == std::string::npos ? u : u.substr(slash + 1);
    size_t dot = f.find('.');
    if (dot != std::string::npos) f = f.substr(0, dot);
    return f;
}

bool bili_wbi_keys(const std::string& ua, std::string& img, std::string& sub) {
    static std::mutex mu;
    static std::string cimg, csub;
    static long long fetched = 0;
    std::lock_guard<std::mutex> lk(mu);
    long long now = now_epoch();
    if (!cimg.empty() && now - fetched < 3600) {
        img = cimg;
        sub = csub;
        return true;
    }
    HttpResponse r = http_get(std::string(kBiliApi) + "/x/web-interface/nav",
                              10, ua, bili_headers());
    if (r.ok()) {
        json j = json::parse(r.body, nullptr, false);
        if (j.is_object() && j.contains("data") && j["data"].is_object() &&
            j["data"].contains("wbi_img") && j["data"]["wbi_img"].is_object()) {
            auto& w = j["data"]["wbi_img"];
            std::string ni = key_from_url(json_str(w, "img_url"));
            std::string ns = key_from_url(json_str(w, "sub_url"));
            if (!ni.empty() && !ns.empty()) {
                cimg = ni;
                csub = ns;
                fetched = now;
                img = cimg;
                sub = csub;
                return true;
            }
        }
    }
    // 接口临时失败时继续用旧 key（同一天内通常仍然有效）。
    if (!cimg.empty()) {
        img = cimg;
        sub = csub;
        return true;
    }
    return false;
}

std::string wbi_sign(std::map<std::string, std::string> params,
                     const std::string& img_key, const std::string& sub_key) {
    std::string raw = img_key + sub_key;
    std::string mixin;
    for (int idx : kMixinKeyEncTab) {
        if (idx >= 0 && idx < (int)raw.size()) mixin += raw[(size_t)idx];
        if (mixin.size() >= 32) break;
    }
    params["wts"] = std::to_string(now_epoch());
    std::string query;
    for (auto& kv : params) {
        if (!query.empty()) query += '&';
        query += wbi_encode(kv.first) + "=" + wbi_encode(kv.second);
    }
    std::string rid = md5_hex(query + mixin);
    if (rid.empty()) return "";
    return query + "&w_rid=" + rid;
}

// 带 WBI 签名的 B站 GET。失败时 err 说明原因，调用方自行决定是否降级。
bool bili_wbi_json(const std::string& path, std::map<std::string, std::string> params,
                   const std::string& ua, int timeout, json& out, std::string& err,
                   const std::string& referer = kBiliReferer) {
    err.clear();
    std::string img, sub;
    if (!bili_wbi_keys(ua, img, sub)) {
        err = "无法获取B站 WBI 签名密钥";
        return false;
    }
    std::string query = wbi_sign(std::move(params), img, sub);
    if (query.empty()) {
        err = "B站 WBI 签名失败";
        return false;
    }
    HttpResponse r = http_get(std::string(kBiliApi) + path + "?" + query,
                              timeout, ua, bili_headers(referer, referer));
    if (!r.ok()) {
        err = r.err.empty() ? ("B站接口 HTTP " + std::to_string(r.status)) : r.err;
        return false;
    }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object()) {
        err = "B站接口返回格式错误";
        return false;
    }
    if (j.value("code", -1) != 0) {
        err = "B站接口返回 " + std::to_string(j.value("code", -1));
        return false;
    }
    out = std::move(j);
    return true;
}

long long bilibili_followers(const std::string& mid, const std::string& ua) {
    if (mid.empty() || mid == "0") return 0;
    HttpResponse r = http_get("https://api.bilibili.com/x/relation/stat?vmid=" + url_encode(mid),
                              8, ua, bili_headers());
    if (!r.ok()) return 0;
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || j.value("code", -1) != 0 || !j.contains("data")) return 0;
    return json_num(j["data"].value("follower", json(0)));
}

std::string bvid_from_url(const std::string& url) {
    std::string path = path_of_url(url);
    size_t p = path.find("/video/");
    if (p == std::string::npos) return "";
    std::string id = path.substr(p + 7);
    size_t e = id.find_first_of("/?#");
    if (e != std::string::npos) id = id.substr(0, e);
    if (starts_with(id, "BV") && id.size() >= 10) return id;
    return "";
}

std::string join_lines(const std::vector<std::string>& lines, size_t from, size_t to,
                       const std::string& sep = "\n") {
    std::string out;
    for (size_t i = from; i < to && i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        if (!out.empty()) out += sep;
        out += lines[i];
    }
    return out;
}

bool is_timecode(const std::string& s) {
    // 00:00 / 1:02:03
    int groups = 0, digits = 0;
    bool colon = false;
    for (char c : s) {
        if (c >= '0' && c <= '9') digits++;
        else if (c == ':') { colon = true; groups++; }
        else return false;
    }
    return colon && digits >= 3 && groups <= 2;
}

// 只由数字、千分位和“万/亿”组成的行是计数，不是评论内容。
bool count_like_line(const std::string& s) {
    bool any = false;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        if (std::isdigit(c) || c == '.' || c == ',' || c == ' ') { ++i; any = true; continue; }
        if (s.compare(i, 3, "万") == 0 || s.compare(i, 3, "亿") == 0) { i += 3; any = true; continue; }
        return false;
    }
    return any;
}

bool relative_time_line(const std::string& s) {
    if (s == "刚刚") return true;
    return s.find("秒前") != std::string::npos || s.find("分钟前") != std::string::npos ||
           s.find("小时前") != std::string::npos || s.find("天前") != std::string::npos ||
           s.find("周前") != std::string::npos || s.find("月前") != std::string::npos ||
           s.find("年前") != std::string::npos || s.find("·") != std::string::npos;
}

bool is_comment_noise(const std::string& s) {
    if (s.size() < 4) return true;
    if (s == "..." || s == "…") return true;
    static const char* noise[] = {
        "作者赞过", "分享", "回复", "展开", "收起", "举报", "登录", "立即登录",
        "请先登录", "点击加载", "全部评论", "发表评论", "推荐视频", "广告投放",
        "暂时没有更多评论", "没有更多评论", "大家都在搜", "查看AI文稿"
    };
    for (const char* n : noise)
        if (s.find(n) != std::string::npos) return true;
    if (relative_time_line(s)) return true;
    return count_like_line(s);
}

std::string clean_douyin_title(const std::string& title) {
    std::string t = trim(title);
    for (const char* suffix : { " - 抖音", " - 抖音搜索", "_抖音", "-抖音" }) {
        std::string s = suffix;
        if (ends_with(t, s)) { t = trim(t.substr(0, t.size() - s.size())); break; }
    }
    return t;
}

std::string one_line(std::string s, size_t cap) {
    s = replace_all(s, "\r", " ");
    s = replace_all(s, "\n", " ");
    s = trim(s);
    return utf8_truncate(s, cap);
}

bool comment_is_dispute(const std::string& text, long long likes) {
    static const char* keys[] = {
        "假的", "不实", "谣言", "辟谣", "错误", "不对", "误导", "翻车", "打脸",
        "过时", "别信", "质疑", "已经辟谣", "不是真的", "假消息", "不可能", "存疑",
        "有误", "离谱", "瞎说", "造谣"
    };
    for (const char* k : keys)
        if (text.find(k) != std::string::npos) return true;
    if (likes >= 20 && (text.find('?') != std::string::npos ||
                        text.find("？") != std::string::npos))
        return true;
    return false;
}

void summarize_comments(VideoMeta& m) {
    int disputes = 0, jokes = 0, emotions = 0, questions = 0, facts = 0;
    long long max_dispute_like = 0;
    for (auto& c : m.comment_items) {
        c.kind = comment_kind_of(c.text, c.likes);
        c.kind_label = comment_kind_label(c.kind);
        c.truth_note = comment_truth_note(c.kind, c.is_up);
        if (c.kind == "dispute") {
            disputes++;
            if (c.likes > max_dispute_like) max_dispute_like = c.likes;
        } else if (c.kind == "joke") {
            jokes++;
        } else if (c.kind == "emotion") {
            emotions++;
        } else if (c.kind == "question") {
            questions++;
        } else if (c.kind == "fact") {
            facts++;
        }
    }
    m.comment_dispute_count = disputes;
    m.comment_disputed = disputes >= 2 || (disputes >= 1 && max_dispute_like >= 50);
    if (m.comment_status == "blocked") {
        m.comment_summary = "评论未能读取（需要登录或接口限制）。";
    } else if (m.comment_status == "not_attempted") {
        m.comment_summary = "本轮未读取评论。";
    } else if (m.comment_items.empty()) {
        m.comment_summary = "暂无可读评论。";
    } else {
        std::string tone;
        if (jokes > 0 && jokes >= disputes + facts)
            tone = "以玩梗/调侃为主";
        else if (emotions > 0 && emotions >= disputes + facts)
            tone = "以情绪表达为主";
        else if (disputes > 0)
            tone = "其中有人提出质疑或更正";
        else if (facts > 0)
            tone = "其中包含事实性说法（均未核实）";
        else
            tone = "未见到可核实的集中说法";
        std::string head = m.comment_total > (long long)m.comment_sampled
            ? "评论共 " + fmt_count(m.comment_total) + " 条，读取 " +
                  std::to_string(m.comment_sampled) + " 条；"
            : "读取评论 " + std::to_string(m.comment_sampled) + " 条；";
        m.comment_summary = head + tone + "（质疑/纠错 " + std::to_string(disputes) +
            "，玩梗 " + std::to_string(jokes) + "，情绪 " + std::to_string(emotions) +
            "，提问 " + std::to_string(questions) + "，事实性说法 " +
            std::to_string(facts) + "）";
    }
}

std::string compose_video_text(const VideoMeta& m, const std::string& title,
                               const std::string& desc, bool bilibili) {
    std::string text;
    text += bilibili ? "【哔哩哔哩视频】" : "【抖音视频】";
    text += title + "\n";
    text += bilibili ? "UP主：" : "作者：";
    text += m.author.empty() ? "未知" : m.author;
    text += "（粉丝 " + fmt_count(m.followers) + "，";
    text += m.authority_label.empty() ? video_authority_label(m.authority) : m.authority_label;
    text += "）";
    text += "｜播放 " + fmt_count(m.views) + "｜点赞 " + fmt_count(m.likes) +
            "｜评论 " + fmt_count(m.comments);
    if (m.favorites > 0) text += "｜收藏 " + fmt_count(m.favorites);
    if (m.coins > 0) text += "｜投币 " + fmt_count(m.coins);
    if (m.shares > 0) text += "｜分享 " + fmt_count(m.shares);
    text += "\n";
    if (!m.published.empty()) text += "发布时间：" + m.published + "\n";
    if (m.duration_sec > 0) text += "时长：" + std::to_string(m.duration_sec) + " 秒\n";
    if (!m.platform_note.empty()) text += "平台标注：" + m.platform_note + "\n";
    if (m.comment_sampled > 0 || m.comment_status == "blocked")
        text += "评论采样：" + m.comment_summary + "\n";

    if (!desc.empty()) {
        size_t cap = m.transcript_text.empty() ? 3500 : 1200;
        text += "视频简介：\n" + utf8_truncate(desc, cap) + "\n";
    }
    if (!m.transcript_text.empty()) {
        std::string label = m.transcript_note.empty()
            ? "平台自动文稿（自动生成，可能有误）" : m.transcript_note;
        text += label + "：\n" + utf8_truncate(m.transcript_text, 2400) + "\n";
    }
    if (!m.comment_items.empty()) {
        text += "热门评论（观众说法，未经核实，不计入来源数）：\n";
        int n = 0;
        for (auto& c : m.comment_items) {
            if (n++ >= 12) break;
            text += "- " + (c.author.empty() ? std::string("匿名用户") : c.author);
            text += "（赞 " + fmt_count(c.likes);
            if (c.replies > 0) text += "，回复 " + std::to_string(c.replies);
            text += "）";
            if (c.is_up) text += "[作者本人]";
            if (c.pinned) text += "[置顶]";
            std::string kind = c.kind.empty() ? comment_kind_of(c.text, c.likes) : c.kind;
            text += "[" + comment_kind_label(kind) + "，非事实依据]";
            text += "：" + one_line(c.text, 180) + "\n";
        }
    }
    return utf8_truncate(utf8_sanitize(text), 60000);
}

std::vector<std::string> lines_of(const std::string& raw) {
    std::vector<std::string> lines;
    for (auto& ln : split(raw, '\n')) {
        std::string t = trim(ln);
        if (!t.empty()) lines.push_back(t);
    }
    return lines;
}

// 抖音 DOM 兜底：作者行、折叠占位“...”、评论正文、相对时间、点赞数。
std::vector<VideoComment> parse_dom_comments(const std::vector<std::string>& lines,
                                             size_t from, int limit) {
    std::vector<VideoComment> out;
    bool in_comments = false;
    for (size_t i = from; i < lines.size() && (int)out.size() < limit; ++i) {
        if (lines[i].find("全部评论") != std::string::npos) { in_comments = true; continue; }
        if (!in_comments) continue;
        if (lines[i].find("推荐视频") != std::string::npos ||
            lines[i].find("点击加载更多") != std::string::npos ||
            lines[i].find("登录后可看更多") != std::string::npos)
            break;
        bool folded = i + 1 < lines.size() && (lines[i + 1] == "..." || lines[i + 1] == "…");
        if (!folded) continue;
        VideoComment c;
        c.author = trim(lines[i]);
        if (c.author.size() > 60 || is_comment_noise(c.author)) continue;
        size_t k = i + 2;
        std::vector<std::string> parts;
        while (k < lines.size() && parts.size() < 3) {
            if (relative_time_line(lines[k]) || count_like_line(lines[k]) ||
                is_comment_noise(lines[k]))
                break;
            parts.push_back(lines[k]);
            k++;
        }
        c.text = trim(join_lines(parts, 0, parts.size(), " "));
        if (c.text.size() < 2) continue;
        // 跳过相对时间行，后面紧跟点赞数。
        while (k < lines.size() && !relative_time_line(lines[k]) && !count_like_line(lines[k])) k++;
        if (k < lines.size() && relative_time_line(lines[k])) k++;
        if (k < lines.size() && count_like_line(lines[k])) {
            c.likes = parse_cn_count(lines[k]);
            k++;
        }
        for (size_t r = k; r < lines.size() && r < k + 3; ++r) {
            size_t p = lines[r].find("展开");
            if (p != std::string::npos && lines[r].find("回复") != std::string::npos) {
                c.replies = (int)parse_cn_count(lines[r].substr(p + 6));
                break;
            }
        }
        out.push_back(std::move(c));
        i = k > i ? k - 1 : i;
    }
    return out;
}

} // namespace

// 上面匿名命名空间里的 lower_ascii 在这里不可见；标签判断只需要 ASCII 小写。
static std::string video_lower_ascii(std::string s) {
    for (char& c : s) {
        unsigned char u = (unsigned char)c;
        if (u < 0x80) c = (char)std::tolower(u);
    }
    return s;
}

std::string comment_kind_of(const std::string& text, long long likes) {
    std::string t = video_lower_ascii(trim(text));
    if (t.empty()) return "other";
    // 质疑/纠错优先：哪怕带着玩笑口气，也是在反驳视频里的说法，
    // 不能只标成“玩梗”而丢掉这条冲突信号。
    if (comment_is_dispute(t, likes)) return "dispute";

    static const char* jokes[] = {
        "狗头", "doge", "滑稽", "玩梗", "有梗", "梗图", "成梗", "梗王", "老梗",
        "哈哈", "hhh", "233", "笑死", "笑不活", "笑麻", "绷不住", "难绷", "没绷住",
        "乐了", "乐死", "乐子", "开香槟", "半场开香槟", "急了", "急急急", "赢麻",
        "麻了", "蚌埠住", "awsl", "xswl", "yyds", "就这", "不会吧不会吧", "啊这",
        "典中典", "孝死", "孝子", "🤣", "😂", "🐶", "🤡", "¿"
    };
    for (const char* k : jokes)
        if (t.find(k) != std::string::npos) return "joke";
    if (t.find("666") != std::string::npos) return "joke";

    bool question = t.find('?') != std::string::npos || t.find("？") != std::string::npos;
    static const char* qkeys[] = {
        "求问", "请问", "怎么", "为什么", "啥时候", "什么时候", "有没有", "是不是",
        "能不能", "真的吗", "在哪", "多少"
    };
    for (const char* k : qkeys)
        if (t.find(k) != std::string::npos) { question = true; break; }
    if (question) return "question";

    static const char* emotions[] = {
        "期待", "终于", "太棒", "牛逼", "牛啊", "神作", "爱了", "喜欢", "失望",
        "垃圾", "恶心", "无语", "感动", "泪目", "哭了", "支持", "反对", "可惜",
        "担心", "害怕", "兴奋", "卧槽", "我靠", "妈呀", "呜呜", "啊啊", "香",
        "臭", "绝了", "破防", "心碎", "舒服", "难受"
    };
    for (const char* k : emotions)
        if (t.find(k) != std::string::npos) return "emotion";

    // 只有版本号、日期、价格这类可核对的数字锚点才标成“事实性说法”；
    // 单靠“更新 + 4060”这种硬件型号会误伤普通吐槽，所以不按任意数字判断。
    auto digit_before = [&](const std::string& unit) {
        size_t p = 0;
        while ((p = t.find(unit, p)) != std::string::npos) {
            size_t q = p;
            while (q > 0 && (t[q - 1] == ' ' || t[q - 1] == '\t')) q--;
            if (q > 0 && std::isdigit((unsigned char)t[q - 1])) return true;
            p += unit.size();
        }
        return false;
    };
    auto version_like = [&]() {
        for (size_t i = 0; i + 2 < t.size(); ++i)
            if (std::isdigit((unsigned char)t[i]) && t[i + 1] == '.' &&
                std::isdigit((unsigned char)t[i + 2])) return true;
        return false;
    };
    if (version_like() || digit_before("月") || digit_before("日") ||
        digit_before("年") || digit_before("号") || digit_before("元") ||
        digit_before("美元"))
        return "fact";
    if (t.find_first_of("0123456789") != std::string::npos &&
        (t.find("价格") != std::string::npos || t.find("售价") != std::string::npos ||
         t.find("定价") != std::string::npos))
        return "fact";
    return "other";
}

std::string comment_kind_label(const std::string& kind) {
    if (kind == "joke") return "玩梗";
    if (kind == "emotion") return "情绪";
    if (kind == "question") return "提问";
    if (kind == "dispute") return "质疑/纠错";
    if (kind == "fact") return "事实性说法";
    return "观众说法";
}

std::string comment_truth_note(const std::string& kind, bool is_up) {
    if (is_up) {
        if (kind == "joke") return "作者本人玩梗/调侃（非事实）";
        if (kind == "emotion") return "作者本人情绪表达（非事实）";
        return "作者本人说法（未核实）";
    }
    if (kind == "joke") return "玩梗/调侃（非事实）";
    if (kind == "emotion") return "情绪表达（非事实）";
    if (kind == "question") return "提问（未核实）";
    if (kind == "dispute") return "提出质疑/纠错（未核实，评论本身不是证据）";
    if (kind == "fact") return "事实性说法（未核实）";
    return "观众说法（未核实）";
}

bool video_is_derivative(const std::string& title, const std::string& description) {
    std::string t = video_lower_ascii(title);
    static const char* title_keys[] = {
        "二创", "二次创作", "剪辑", "混剪", "燃剪", "踩点", "搬运", "转载", "切片",
        "合集", "鬼畜", "同人", "描改", "手书", "补档", "录播", "名场面", "高燃",
        "mad", "amv", "reaction", "re-upload", "reupload"
    };
    for (const char* k : title_keys)
        if (t.find(k) != std::string::npos) return true;
    // 简介里的“剪辑：某某”是原创视频的常见署名，不能据此判成二创；
    // 这里只认明确表示内容不是本人原创的词。
    std::string d = video_lower_ascii(description);
    static const char* desc_keys[] = {
        "二创", "二次创作", "混剪", "搬运", "转载", "切片", "补档", "录播",
        "非本人", "原作者", "re-upload", "reupload"
    };
    for (const char* k : desc_keys)
        if (d.find(k) != std::string::npos) return true;
    return false;
}

void video_apply_trust(VideoMeta& m, const std::string& title,
                       const std::string& description) {
    m.derivative = video_is_derivative(title, description);
    bool official = m.verified || m.authority >= 4;
    bool big = m.authority >= 3 || m.followers >= 100000 || m.views >= 100000;
    if (official) {
        m.trust_tier = 3;
        m.trust_label = "官方/认证账号（视频说法仍待核）";
    } else if (m.derivative) {
        m.trust_tier = 0;
        m.trust_label = "二创/转载（只作线索）";
    } else if (big) {
        m.trust_tier = 2;
        m.trust_label = "高信任：大博主/高播放，非二创（待核）";
    } else {
        m.trust_tier = 1;
        m.trust_label = "普通视频（待核）";
    }
    if (m.derivative)
        m.weight_reasons.push_back("二创/转载");
    else if (m.trust_tier == 2)
        m.weight_reasons.push_back("非二创高信任");
}

bool is_bilibili_video_url(const std::string& url) {
    std::string host = host_of(url);
    if (!host_is(host, "bilibili.com")) return false;
    return path_of_url(url).find("/video/") != std::string::npos;
}

bool is_douyin_video_url(const std::string& url) {
    std::string host = host_of(url);
    if (!host_is(host, "douyin.com") && !host_is(host, "iesdouyin.com")) return false;
    std::string path = path_of_url(url);
    return starts_with(path, "/video/") || starts_with(path, "/shipin/") ||
           starts_with(path, "/note/");
}

bool is_video_platform_url(const std::string& url) {
    std::string host = host_of(url);
    if (host_is(host, "b23.tv")) return true;
    if (host_is(host, "bilibili.com"))
        return path_of_url(url).find("/video/") != std::string::npos;
    if (host_is(host, "iesdouyin.com")) return true;
    if (host_is(host, "douyin.com")) {
        std::string path = path_of_url(url);
        return starts_with(path, "/video/") || starts_with(path, "/shipin/") ||
               starts_with(path, "/note/");
    }
    return false;
}

// 攻略/全收集/速通不是“发生了什么”，不能当新闻线索。
bool video_looks_like_guide(const std::string& s) {
    static const char* keys[] = {
        "攻略", "全收集", "一条龙", "教程", "实况", "录播", "速通", "开荒",
        "配队", "低配", "通关", "作业", "怎么打", "打法"
    };
    for (const char* k : keys)
        if (s.find(k) != std::string::npos) return true;
    return false;
}

long long parse_cn_count(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && !std::isdigit((unsigned char)s[i])) i++;
    if (i >= s.size()) return 0;
    double val = 0;
    bool dot = false;
    double frac = 0.1;
    for (; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (std::isdigit(c)) {
            if (dot) { val += (c - '0') * frac; frac /= 10; }
            else val = val * 10 + (c - '0');
        } else if (c == '.' && !dot) {
            dot = true;
        } else if (c == ',') {
            continue;
        } else {
            break;
        }
    }
    if (s.find("亿") != std::string::npos) val *= 100000000.0;
    else if (s.find("万") != std::string::npos) val *= 10000.0;
    return (long long)std::llround(val);
}

int video_authority(long long followers, bool verified) {
    if (verified) return 4;
    if (followers >= 1000000) return 3;
    if (followers >= 100000) return 2;
    return 1;
}

std::string video_authority_label(int authority) {
    switch (authority) {
        case 4: return "官方/认证";
        case 3: return "头部创作者";
        case 2: return "创作者";
        default: return "普通账号";
    }
}

double video_weight_score(long long followers, long long views, long long likes,
                          long long comments, long long pub_ts, long long now_ts) {
    double w = 0;
    if (followers >= 1000000) w += 6;
    else if (followers >= 300000) w += 4.5;
    else if (followers >= 100000) w += 3;
    else if (followers >= 10000) w += 1;
    // 非权威账号也可能因为一条视频爆量；播放量单独加权，不要求作者是大 V。
    if (views >= 5000000) w += 6;
    else if (views >= 1000000) w += 4.5;
    else if (views >= 300000) w += 3;
    else if (views >= 100000) w += 1;
    if (likes >= 500000) w += 2;
    else if (likes >= 50000) w += 1.5;
    else if (likes >= 10000) w += 1;
    // 评论热度：评论区是视频信息的一部分，但权重低于播放/点赞。
    if (comments >= 10000) w += 1.5;
    else if (comments >= 1000) w += 1;
    else if (comments >= 100) w += 0.5;
    if (pub_ts > 0 && now_ts > 0) {
        long long days = (now_ts - pub_ts) / 86400;
        if (days >= 0 && days <= 30) w += 2;
        else if (days > 30 && days <= 120) w += 1;
        else if (days > 730) w -= 1;
    }
    if (w < 0) w = 0;
    if (w > 12) w = 12;
    return w;
}

std::vector<std::string> video_weight_reasons(long long followers, long long views,
                                              long long likes, long long comments,
                                              long long pub_ts, long long now_ts) {
    std::vector<std::string> r;
    if (followers > 0) r.push_back("粉丝 " + fmt_count(followers));
    if (views > 0) r.push_back("播放 " + fmt_count(views));
    if (likes > 0) r.push_back("点赞 " + fmt_count(likes));
    if (comments > 0) r.push_back("评论 " + fmt_count(comments));
    if (pub_ts > 0 && now_ts > 0) {
        long long days = (now_ts - pub_ts) / 86400;
        if (days >= 0 && days <= 30) r.push_back("近30天发布");
        else if (days > 730) r.push_back("发布超过两年");
    }
    return r;
}

std::string video_weight_note(const VideoItem& v) {
    char buf[220];
    snprintf(buf, sizeof(buf), "%s · %s · 播放 %s · 粉丝 %s · 权重 %.1f",
             v.platform == "douyin" ? "抖音" : "B站",
             v.authority_label.empty() ? video_authority_label(v.authority).c_str()
                                       : v.authority_label.c_str(),
             fmt_count(v.views).c_str(), fmt_count(v.followers).c_str(), v.weight);
    return buf;
}

std::string video_meta_json(const VideoMeta& m) {
    json j;
    j["platform"] = m.platform;
    j["url"] = m.url;
    j["author"] = m.author;
    j["author_id"] = m.author_id;
    j["description"] = utf8_truncate(utf8_sanitize(m.description), 4000);
    j["published"] = m.published;
    j["followers"] = m.followers;
    j["views"] = m.views;
    j["likes"] = m.likes;
    j["comment_count"] = m.comments;
    j["favorites"] = m.favorites;
    j["coins"] = m.coins;
    j["shares"] = m.shares;
    j["pub_ts"] = m.pub_ts;
    j["duration_sec"] = m.duration_sec;
    j["weight"] = m.weight;
    j["authority"] = m.authority;
    j["authority_label"] = m.authority_label;
    j["weight_reasons"] = m.weight_reasons;
    j["verified"] = m.verified;
    // 评论分类/信任档的规则版本。旧缓存没有这个字段时，抓取层会重抓一次，
    // 免得升级后界面还在显示旧规则打出来的标签。
    j["classify_version"] = 2;
    j["derivative"] = m.derivative;
    j["trust_tier"] = m.trust_tier;
    j["trust_label"] = m.trust_label;
    j["platform_note"] = m.platform_note;
    j["transcript_status"] = m.transcript_status;
    j["transcript_source"] = m.transcript_source;
    j["transcript_text"] = utf8_truncate(utf8_sanitize(m.transcript_text), 6000);
    j["transcript_note"] = m.transcript_note;
    j["comment_status"] = m.comment_status;
    j["comment_total"] = m.comment_total;
    j["comment_sampled"] = m.comment_sampled;
    j["comment_disputed"] = m.comment_disputed;
    j["comment_dispute_count"] = m.comment_dispute_count;
    j["comment_summary"] = m.comment_summary;
    json arr = json::array();
    for (auto& c : m.comment_items) {
        json o;
        o["author"] = utf8_truncate(utf8_sanitize(c.author), 60);
        o["text"] = utf8_truncate(utf8_sanitize(c.text), 400);
        o["likes"] = c.likes;
        o["replies"] = c.replies;
        o["is_up"] = c.is_up;
        o["pinned"] = c.pinned;
        o["ctime"] = c.ctime;
        o["kind"] = c.kind;
        o["kind_label"] = c.kind_label;
        o["truth_note"] = c.truth_note;
        arr.push_back(std::move(o));
    }
    j["comments"] = std::move(arr);
    return j.dump();
}

std::vector<VideoItem> bilibili_search_videos(const std::string& query,
                                              const std::string& user_agent,
                                              int want, std::string& err) {
    err.clear();
    std::vector<VideoItem> out;
    if (query.empty() || want <= 0) return out;
    std::string url = "https://api.bilibili.com/x/web-interface/search/type"
                      "?search_type=video&order=totalrank&page=1&page_size=20&keyword=" +
                      url_encode(query);
    HttpResponse r = http_get(url, 15, user_agent,
                              bili_headers("https://search.bilibili.com/",
                                           "https://search.bilibili.com"));
    if (!r.ok()) {
        err = r.err.empty() ? ("B站搜索 HTTP " + std::to_string(r.status)) : r.err;
        return out;
    }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object()) { err = "B站搜索返回格式错误"; return out; }
    if (j.value("code", -1) != 0) {
        err = "B站搜索返回 " + std::to_string(j.value("code", -1));
        return out;
    }
    if (!j.contains("data") || !j["data"].is_object() ||
        !j["data"].contains("result") || !j["data"]["result"].is_array()) {
        err = "B站搜索没有结果列表";
        return out;
    }
    std::set<std::string> seen;
    for (auto& r0 : j["data"]["result"]) {
        if (!r0.is_object()) continue;
        VideoItem v;
        v.platform = "bilibili";
        v.title = clean_html_text(json_str(r0, "title"));
        std::string bvid = json_str(r0, "bvid");
        if (bvid.empty()) continue;
        v.url = "https://www.bilibili.com/video/" + bvid;
        if (!seen.insert(v.url).second) continue;
        v.author = clean_html_text(json_str(r0, "author"));
        v.author_id = std::to_string(json_num(r0.value("mid", json(0))));
        v.description = clean_html_text(json_str(r0, "description"));
        std::string tag = clean_html_text(json_str(r0, "tag"));
        v.views = json_num(r0.value("play", json(0)));
        v.likes = json_num(r0.value("like", json(0)));
        v.comments = json_num(r0.value("review", json(0)));
        v.favorites = json_num(r0.value("favorites", json(0)));
        v.pub_ts = json_num(r0.value("pubdate", json(0)));
        if (v.pub_ts > 0) v.published = fmt_time(v.pub_ts, "%Y-%m-%d");
        v.snippet = v.description;
        if (!tag.empty()) v.snippet += (v.snippet.empty() ? "" : " ") + tag;
        v.snippet += " UP主：" + v.author + " 播放：" + fmt_count(v.views) +
                     " 点赞：" + fmt_count(v.likes) + " 评论：" + fmt_count(v.comments);
        if (v.title.empty()) continue;
        out.push_back(std::move(v));
        if ((int)out.size() >= want) break;
    }

    if (out.empty()) { err = "B站搜索没有可用视频"; return out; }
    // 粉丝数只查权重最高的几条（按当前可见指标粗排），避免一次搜索打太多次接口。
    std::vector<size_t> by_heat(out.size());
    for (size_t i = 0; i < out.size(); ++i) by_heat[i] = i;
    std::sort(by_heat.begin(), by_heat.end(), [&](size_t a, size_t b) {
        double ha = (double)out[a].views + (double)out[a].likes * 8.0 +
                    (double)out[a].comments * 20.0;
        double hb = (double)out[b].views + (double)out[b].likes * 8.0 +
                    (double)out[b].comments * 20.0;
        return ha > hb;
    });
    for (size_t k = 0; k < by_heat.size() && k < 6; ++k) {
        size_t i = by_heat[k];
        out[i].followers = bilibili_followers(out[i].author_id, user_agent);
        out[i].authority = video_authority(out[i].followers, false);
        out[i].authority_label = video_authority_label(out[i].authority);
    }
    for (auto& v : out) {
        v.authority = video_authority(v.followers, false);
        v.authority_label = video_authority_label(v.authority);
        v.weight = video_weight_score(v.followers, v.views, v.likes, v.comments,
                                      v.pub_ts, now_epoch());
    }
    std::sort(out.begin(), out.end(), [](const VideoItem& a, const VideoItem& b) {
        return a.weight > b.weight;
    });
    return out;
}

// 从空间链接里取 mid。用户经常直接粘贴 space.bilibili.com/123456 或 UID。
static std::string bili_mid_from_input(const std::string& input) {
    std::string s = trim(input);
    size_t p = s.find("space.bilibili.com/");
    if (p != std::string::npos) {
        size_t b = p + std::string("space.bilibili.com/").size();
        size_t e = b;
        while (e < s.size() && std::isdigit((unsigned char)s[e])) e++;
        if (e > b) return s.substr(b, e - b);
    }
    p = s.find("mid=");
    if (p != std::string::npos) {
        size_t b = p + 4, e = b;
        while (e < s.size() && std::isdigit((unsigned char)s[e])) e++;
        if (e > b) return s.substr(b, e - b);
    }
    bool all_digit = !s.empty();
    for (unsigned char c : s)
        if (!std::isdigit(c)) { all_digit = false; break; }
    return all_digit ? s : std::string();
}

struct BiliUserHit {
    std::string mid, name, sign;
    long long fans = 0;
};

static std::vector<BiliUserHit> bili_search_users(const std::string& keyword,
                                                  const std::string& ua, std::string& err) {
    std::vector<BiliUserHit> out;
    std::string url = "https://api.bilibili.com/x/web-interface/search/type"
                      "?search_type=bili_user&page=1&page_size=10&keyword=" + url_encode(keyword);
    HttpResponse r = http_get(url, 12, ua,
                              bili_headers("https://search.bilibili.com/",
                                           "https://search.bilibili.com"));
    if (!r.ok()) {
        err = r.err.empty() ? ("B站用户搜索 HTTP " + std::to_string(r.status)) : r.err;
        return out;
    }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || j.value("code", -1) != 0) {
        err = "B站用户搜索返回异常";
        return out;
    }
    if (!j.contains("data") || !j["data"].is_object() ||
        !j["data"].contains("result") || !j["data"]["result"].is_array()) {
        err = "B站用户搜索没有结果";
        return out;
    }
    for (auto& it : j["data"]["result"]) {
        if (!it.is_object()) continue;
        BiliUserHit h;
        h.mid = std::to_string(json_num(it.value("mid", json(0))));
        h.name = clean_html_text(json_str(it, "uname"));
        h.sign = clean_html_text(json_str(it, "usign"));
        h.fans = json_num(it.value("fans", json(0)));
        if (h.mid == "0" || h.name.empty()) continue;
        out.push_back(std::move(h));
        if (out.size() >= 10) break;
    }
    if (out.empty()) err = "没有找到这个 B站用户";
    return out;
}

static bool bili_space_info(const std::string& mid, const std::string& ua,
                            std::string& name, long long& followers, std::string& err) {
    json j;
    bool wbi_ok = bili_wbi_json("/x/space/wbi/acc/info", { {"mid", mid} }, ua, 12, j, err,
                                "https://space.bilibili.com/");
    if (wbi_ok && j.contains("data") && j["data"].is_object()) {
        name = trim(j["data"].value("name", std::string("")));
        if (!name.empty()) {
            followers = bilibili_followers(mid, ua);
            return true;
        }
    }
    // WBI 接口经常被风控，但公开名片接口仍可用；只取昵称和粉丝数。
    std::string url = std::string(kBiliApi) + "/x/web-interface/card?mid=" + url_encode(mid);
    HttpResponse r = http_get(url, 12, ua,
                              bili_headers("https://space.bilibili.com/" + mid + "/",
                                           "https://space.bilibili.com"));
    if (!r.ok()) return false;
    json cj = json::parse(r.body, nullptr, false);
    if (!cj.is_object() || cj.value("code", -1) != 0 || !cj.contains("data") ||
        !cj["data"].is_object() || !cj["data"].contains("card") ||
        !cj["data"]["card"].is_object())
        return false;
    const json& card = cj["data"]["card"];
    name = clean_html_text(json_str(card, "name"));
    followers = json_num(card.value("fans", json(0)));
    if (followers <= 0) followers = bilibili_followers(mid, ua);
    return !name.empty();
}

bool video_resolve_creator(const std::string& platform, const std::string& input,
                           const std::string& user_agent, VideoCreator& out, std::string& err) {
    err.clear();
    out = VideoCreator{};
    std::string p = to_lower(trim(platform));
    std::string raw = trim(input);
    if (raw.empty()) { err = "请输入播主昵称或主页链接"; return false; }

    if (p == "bilibili" || p == "b站" || p == "bili") {
        out.platform = "bilibili";
        std::string mid = bili_mid_from_input(raw);
        if (!mid.empty()) {
            out.platform_id = mid;
            out.url = "https://space.bilibili.com/" + mid;
            std::string name;
            long long fans = 0;
            std::string e;
            if (!bili_space_info(mid, user_agent, name, fans, e)) {
                // 空间资料被风控挡住时仍然保存 UID：之后检索作品用的是
                // 另一个空间接口，可能已经恢复；不该因为拿不到昵称就拒绝用户。
                out.name = "UP " + mid;
                out.note = "空间资料暂时读不到" +
                           (e.empty() ? std::string() : "（" + utf8_truncate(e, 80) + "）") +
                           "，已按 UID 保存";
                return true;
            }
            out.name = name;
            out.followers = fans;
            return true;
        }
        if (raw.find("bilibili.com") != std::string::npos) {
            err = "没有从链接里识别出 UID，请用空间链接（space.bilibili.com/数字）或直接输入 UID";
            return false;
        }
        std::string e;
        auto users = bili_search_users(raw, user_agent, e);
        if (users.empty()) { err = e.empty() ? "没有找到这个 B站用户" : e; return false; }
        const BiliUserHit* pick = nullptr;
        std::string low = to_lower(raw);
        for (auto& u : users)
            if (to_lower(u.name) == low) { pick = &u; break; }
        if (!pick) pick = &users[0];
        out.platform_id = pick->mid;
        out.name = pick->name;
        out.followers = pick->fans > 0 ? pick->fans : bilibili_followers(pick->mid, user_agent);
        out.url = "https://space.bilibili.com/" + pick->mid;
        if (to_lower(pick->name) != low)
            out.note = "未找到完全同名用户，使用搜索结果第一位：" + pick->name;
        return true;
    }

    if (p == "douyin" || p == "抖音") {
        out.platform = "douyin";
        out.best_effort = true;
        out.note = "抖音只能按作者名加权检索，无法保证列出完整作品列表";
        size_t up = raw.find("douyin.com/user/");
        if (up != std::string::npos) {
            size_t b = up + std::string("douyin.com/user/").size();
            size_t e = raw.find_first_of("?#/", b);
            std::string sec = raw.substr(b, e == std::string::npos ? std::string::npos : e - b);
            if (sec.empty()) { err = "抖音主页链接里没有用户 ID"; return false; }
            out.platform_id = sec;
            out.name = raw;
            out.url = "https://www.douyin.com/user/" + sec;
            out.note = "已保存抖音主页链接；如需按名称检索，请重新添加时直接输入作者昵称";
            return true;
        }
        if (raw.find("douyin.com") != std::string::npos) {
            err = "请粘贴抖音用户主页链接（douyin.com/user/…）或直接输入作者昵称";
            return false;
        }
        out.name = raw;
        out.platform_id = "name:" + to_lower(raw);
        out.url = "";
        return true;
    }

    err = "暂不支持这个平台";
    return false;
}

std::vector<VideoItem> bilibili_creator_videos(const std::string& mid, const std::string& name,
                                               const std::string& query, int want,
                                               const std::string& user_agent, std::string& err,
                                               BrowserFetcher* browser) {
    err.clear();
    std::vector<VideoItem> out;
    if (mid.empty() || want <= 0) return out;
    long long followers = bilibili_followers(mid, user_agent);

    auto parse_vlist = [&](const json& j) {
        if (!j.contains("data") || !j["data"].is_object()) return;
        const json& d = j["data"];
        if (!d.contains("list") || !d["list"].is_object()) return;
        const json& list = d["list"];
        if (!list.contains("vlist") || !list["vlist"].is_array()) return;
        std::set<std::string> seen;
        for (auto& r : list["vlist"]) {
            if (!r.is_object()) continue;
            std::string bvid = json_str(r, "bvid");
            if (bvid.empty()) continue;
            std::string url = "https://www.bilibili.com/video/" + bvid;
            if (!seen.insert(url).second) continue;
            VideoItem v;
            v.platform = "bilibili";
            v.title = clean_html_text(json_str(r, "title"));
            if (v.title.empty()) continue;
            v.url = url;
            v.author = clean_html_text(json_str(r, "author"));
            if (v.author.empty()) v.author = name;
            v.author_id = std::to_string(json_num(r.value("mid", json(0))));
            if (v.author_id == "0") v.author_id = mid;
            v.description = clean_html_text(json_str(r, "description"));
            v.views = json_num(r.value("play", json(0)));
            v.comments = json_num(r.value("video_review", r.value("review", json(0))));
            v.pub_ts = json_num(r.value("created", json(0)));
            if (v.pub_ts > 0) v.published = fmt_time(v.pub_ts, "%Y-%m-%d");
            v.followers = followers;
            v.snippet = v.description;
            v.snippet += (v.snippet.empty() ? "" : " ") + std::string("UP主：") + v.author +
                         " 播放：" + fmt_count(v.views) + " 评论：" + fmt_count(v.comments);
            v.authority = video_authority(followers, false);
            v.authority_label = video_authority_label(v.authority);
            v.weight = video_weight_score(followers, v.views, 0, v.comments, v.pub_ts, now_epoch());
            out.push_back(std::move(v));
            if ((int)out.size() >= want) break;
        }
    };

    std::string arc_err;
    if (!query.empty()) {
        json j;
        std::string e;
        std::map<std::string, std::string> params = {
            {"mid", mid}, {"ps", std::to_string(std::min(30, std::max(10, want)))},
            {"pn", "1"}, {"order", "pubdate"}, {"tid", "0"}, {"keyword", query}
        };
        if (bili_wbi_json("/x/space/wbi/arc/search", params, user_agent, 15, j, e,
                          "https://space.bilibili.com/")) {
            parse_vlist(j);
        } else {
            arc_err = e;
        }
    }
    if (out.empty()) {
        json j;
        std::string e;
        std::map<std::string, std::string> params = {
            {"mid", mid}, {"ps", std::to_string(std::min(30, std::max(10, want)))},
            {"pn", "1"}, {"order", "pubdate"}, {"tid", "0"}
        };
        if (bili_wbi_json("/x/space/wbi/arc/search", params, user_agent, 15, j, e,
                          "https://space.bilibili.com/")) {
            parse_vlist(j);
        } else if (arc_err.empty()) {
            arc_err = e;
        }
    }

    // 空间接口被风控时，退回公开搜索，再按 mid/作者名过滤。
    if (out.empty()) {
        std::string e;
        std::string q = name;
        if (!query.empty()) q += " " + query;
        auto hits = bilibili_search_videos(q, user_agent, std::max(10, want * 2), e);
        for (auto& v : hits) {
            bool mine = (!v.author_id.empty() && v.author_id != "0" && v.author_id == mid) ||
                        (!name.empty() && to_lower(v.author) == to_lower(name));
            if (!mine) continue;
            v.followers = followers;
            v.weight = video_weight_score(v.followers, v.views, v.likes, v.comments,
                                          v.pub_ts, now_epoch());
            v.authority = video_authority(v.followers, false);
            v.authority_label = video_authority_label(v.authority);
            out.push_back(std::move(v));
            if ((int)out.size() >= want) break;
        }
        if (out.empty() && !e.empty()) arc_err = e;
    }

    // 最后一个兜底：用 Edge 打开 B站搜索页，从用户卡片和作者过滤后的
    // 视频结果里取最近投稿。空间接口被风控时，这条路径仍然能读到内容。
    if (out.empty() && browser != nullptr && browser->script_exists()) {
        json req;
        req["cmd"] = "bilibili-creator";
        req["mid"] = mid;
        req["name"] = name;
        req["query"] = query;
        req["count"] = std::min(30, std::max(10, want));
        req["timeout"] = 35000;
        std::string berr;
        bool browser_ok = false;
        json j = browser->call(req, 90000, berr);
        if (j.is_object() && j.value("ok", false) && j.contains("videos") &&
            j["videos"].is_array()) {
            browser_ok = true;
            for (auto& r : j["videos"]) {
                if (!r.is_object()) continue;
                std::string url = json_str(r, "url");
                std::string title = clean_html_text(json_str(r, "title"));
                if (!is_bilibili_video_url(url) || title.empty()) continue;
                VideoItem v;
                v.platform = "bilibili";
                v.url = url;
                v.title = title;
                v.author = clean_html_text(json_str(r, "author"));
                if (v.author.empty()) v.author = name;
                v.author_id = json_str(r, "author_id");
                if (v.author_id.empty()) v.author_id = mid;
                v.views = parse_cn_count(json_str(r, "views_text"));
                v.pub_ts = json_num(r.value("pub_ts", json(0)));
                if (v.pub_ts > 0) v.published = fmt_time(v.pub_ts, "%Y-%m-%d");
                v.followers = followers;
                v.snippet = std::string("UP主：") + v.author + " 播放：" + fmt_count(v.views);
                if (!v.published.empty()) v.snippet += " 发布：" + v.published;
                v.weight = video_weight_score(v.followers, v.views, v.likes, v.comments,
                                              v.pub_ts, now_epoch());
                v.authority = video_authority(v.followers, false);
                v.authority_label = video_authority_label(v.authority);
                out.push_back(std::move(v));
                if ((int)out.size() >= want) break;
            }
        }
        if (out.empty() && !query.empty() && browser_ok) {
            req["query"] = "";
            std::string retry_err;
            json retry = browser->call(req, 90000, retry_err);
            if (retry.is_object() && retry.value("ok", false) && retry.contains("videos") &&
                retry["videos"].is_array()) {
                j = std::move(retry);
                berr.clear();
                for (auto& r : j["videos"]) {
                    if (!r.is_object()) continue;
                    std::string url = json_str(r, "url");
                    std::string title = clean_html_text(json_str(r, "title"));
                    if (!is_bilibili_video_url(url) || title.empty()) continue;
                    VideoItem v;
                    v.platform = "bilibili";
                    v.url = url;
                    v.title = title;
                    v.author = clean_html_text(json_str(r, "author"));
                    if (v.author.empty()) v.author = name;
                    v.author_id = json_str(r, "author_id");
                    if (v.author_id.empty()) v.author_id = mid;
                    v.views = parse_cn_count(json_str(r, "views_text"));
                    v.pub_ts = json_num(r.value("pub_ts", json(0)));
                    if (v.pub_ts > 0) v.published = fmt_time(v.pub_ts, "%Y-%m-%d");
                    v.followers = followers;
                    v.snippet = std::string("UP主：") + v.author + " 播放：" + fmt_count(v.views);
                    if (!v.published.empty()) v.snippet += " 发布：" + v.published;
                    v.weight = video_weight_score(v.followers, v.views, v.likes, v.comments,
                                                  v.pub_ts, now_epoch());
                    v.authority = video_authority(v.followers, false);
                    v.authority_label = video_authority_label(v.authority);
                    out.push_back(std::move(v));
                    if ((int)out.size() >= want) break;
                }
            } else if (!retry_err.empty()) {
                browser_ok = false;
                berr = retry_err;
            } else {
                browser_ok = false;
            }
        }
        if (out.empty()) {
            if (browser_ok) {
                arc_err = "已走浏览器兜底，该 UP 主近期无匹配投稿";
            } else {
                if (arc_err.empty()) arc_err = "B站空间与搜索接口都没有取到视频";
                if (!berr.empty()) arc_err += "；浏览器兜底：" + berr;
                else if (j.is_object() && j.contains("error") && j["error"].is_string())
                    arc_err += "；浏览器兜底：" + j["error"].get<std::string>();
            }
        }
    }

    if (out.empty()) {
        err = arc_err.empty() ? "该 UP 主近期没有可读视频" : arc_err;
        return out;
    }
    std::sort(out.begin(), out.end(), [](const VideoItem& a, const VideoItem& b) {
        if (a.pub_ts != b.pub_ts) return a.pub_ts > b.pub_ts;
        return a.weight > b.weight;
    });
    return out;
}

bool bilibili_fill_page(const std::string& url, const std::string& user_agent,
                        int comment_limit, bool want_comments,
                        PageRow& page, std::string& err) {
    err.clear();
    std::string bvid = bvid_from_url(url);
    if (bvid.empty()) { err = "无法从链接识别 B 站视频号"; return false; }

    HttpResponse r = http_get("https://api.bilibili.com/x/web-interface/view?bvid=" + bvid,
                              15, user_agent, bili_headers());
    if (!r.ok()) {
        err = r.err.empty() ? ("B站视频接口 HTTP " + std::to_string(r.status)) : r.err;
        return false;
    }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || j.value("code", -1) != 0 || !j.contains("data") || !j["data"].is_object()) {
        err = "B站视频接口没有返回详情";
        return false;
    }
    json d = j["data"];
    VideoMeta m;
    m.platform = "bilibili";
    m.url = "https://www.bilibili.com/video/" + bvid;
    std::string title = trim(d.value("title", std::string("")));
    std::string desc = trim(d.value("desc", std::string("")));
    std::string owner, mid;
    bool verified = false;
    if (d.contains("owner") && d["owner"].is_object()) {
        owner = trim(d["owner"].value("name", std::string("")));
        mid = std::to_string(json_num(d["owner"].value("mid", json(0))));
        if (d["owner"].contains("official_verify") && d["owner"]["official_verify"].is_object()) {
            verified = json_num(d["owner"]["official_verify"].value("type", json(0))) > 0;
        }
    }
    if (d.contains("stat") && d["stat"].is_object()) {
        auto& st = d["stat"];
        m.views = json_num(st.value("view", json(0)));
        m.likes = json_num(st.value("like", json(0)));
        m.comments = json_num(st.value("reply", json(0)));
        m.favorites = json_num(st.value("favorite", json(0)));
        m.coins = json_num(st.value("coin", json(0)));
        m.shares = json_num(st.value("share", json(0)));
    }
    m.pub_ts = json_num(d.value("pubdate", json(0)));
    m.published = m.pub_ts > 0 ? fmt_time(m.pub_ts, "%Y-%m-%d %H:%M:%S") : "";
    m.duration_sec = json_num(d.value("duration", json(0)));
    long long aid = json_num(d.value("aid", json(0)));
    long long cid = json_num(d.value("cid", json(0)));
    m.followers = bilibili_followers(mid, user_agent);
    m.author = owner;
    m.author_id = mid;
    m.description = desc;
    m.verified = verified;
    m.authority = video_authority(m.followers, verified);
    m.authority_label = video_authority_label(m.authority);
    m.weight = video_weight_score(m.followers, m.views, m.likes, m.comments,
                                  m.pub_ts, now_epoch());
    m.weight_reasons = video_weight_reasons(m.followers, m.views, m.likes, m.comments,
                                            m.pub_ts, now_epoch());
    if (d.contains("argue_info") && d["argue_info"].is_object())
        m.platform_note = json_str(d["argue_info"], "argue_msg");

    // ---- 评论：热门 + 置顶 ----
    if (want_comments && comment_limit > 0 && aid > 0) {
        json rj;
        std::string rerr;
        std::map<std::string, std::string> params = {
            {"oid", std::to_string(aid)},
            {"type", "1"},
            {"mode", "3"},
            {"pagination_str", "{\"offset\":\"\"}"},
            {"plat", "1"},
            {"web_location", "1315875"}
        };
        if (!bili_wbi_json("/x/v2/reply/wbi/main", params, user_agent, 12, rj, rerr)) {
            m.comment_status = "blocked";
        } else {
            std::set<std::string> seen;
            auto add_reply = [&](const json& c, bool pinned, bool nested) {
                if (!c.is_object() || (int)m.comment_items.size() >= comment_limit + 4) return;
                VideoComment vc;
                std::string rpid = std::to_string(json_num(c.value("rpid", json(0))));
                if (!rpid.empty() && rpid != "0" && !seen.insert(rpid).second) return;
                if (c.contains("member") && c["member"].is_object()) {
                    vc.author = trim(c["member"].value("uname", std::string("")));
                    std::string cmid = std::to_string(json_num(c["member"].value("mid", json(0))));
                    vc.is_up = !mid.empty() && cmid == mid;
                }
                if (c.contains("content") && c["content"].is_object())
                    vc.text = trim(c["content"].value("message", std::string("")));
                vc.text = one_line(vc.text, 320);
                if (vc.text.size() < 2) return;
                vc.likes = json_num(c.value("like", json(0)));
                vc.ctime = json_num(c.value("ctime", json(0)));
                vc.replies = (int)json_num(c.value("rcount", json(0)));
                vc.pinned = pinned;
                if (nested) vc.text = "回复：" + vc.text;
                m.comment_items.push_back(std::move(vc));
            };
            if (rj.contains("data") && rj["data"].is_object()) {
                auto& rd = rj["data"];
                if (rd.contains("top_replies") && rd["top_replies"].is_array()) {
                    for (auto& c : rd["top_replies"]) add_reply(c, true, false);
                }
                if (rd.contains("replies") && rd["replies"].is_array()) {
                    for (auto& c : rd["replies"]) {
                        if ((int)m.comment_items.size() >= comment_limit) break;
                        add_reply(c, false, false);
                        if (c.is_object() && c.contains("replies") && c["replies"].is_array()) {
                            for (auto& sub : c["replies"])
                                add_reply(sub, false, true);
                        }
                    }
                }
                if (rd.contains("cursor") && rd["cursor"].is_object())
                    m.comment_total = json_num(rd["cursor"].value("all_count", json(0)));
                if (m.comment_total <= 0)
                    m.comment_total = json_num(rd.value("all_count", json(0)));
                if (m.comment_total <= 0) m.comment_total = m.comments;
            }
            if (m.comment_items.empty()) m.comment_status = "empty";
            else m.comment_status = "ok";
        }
    }
    m.comment_sampled = (int)m.comment_items.size();
    summarize_comments(m);

    // ---- 字幕：匿名可读就收；需要登录时如实标记，不添加登录 Cookie ----
    if (cid > 0) {
        json pj;
        std::string perr;
        std::map<std::string, std::string> params = {
            {"aid", std::to_string(aid)},
            {"cid", std::to_string(cid)}
        };
        if (bili_wbi_json("/x/player/wbi/v2", params, user_agent, 12, pj, perr) &&
            pj.contains("data") && pj["data"].is_object()) {
            auto& pd = pj["data"];
            bool need_login = false;
            if (pd.contains("subtitle") && pd["subtitle"].is_object()) {
                auto& st = pd["subtitle"];
                need_login = st.value("need_login_subtitle", false);
                if (st.contains("subtitles") && st["subtitles"].is_array()) {
                    for (auto& s : st["subtitles"]) {
                        if (!s.is_object()) continue;
                        std::string su = json_str(s, "subtitle_url");
                        if (su.empty()) continue;
                        if (starts_with(su, "//")) su = "https:" + su;
                        HttpResponse sr = http_get(su, 10, user_agent, bili_headers());
                        if (!sr.ok()) continue;
                        json sj = json::parse(sr.body, nullptr, false);
                        if (!sj.is_object() || !sj.contains("body") || !sj["body"].is_array())
                            continue;
                        std::string text;
                        for (auto& b : sj["body"]) {
                            if (!b.is_object()) continue;
                            std::string c = json_str(b, "content");
                            if (c.empty()) continue;
                            if (!text.empty()) text += " ";
                            text += c;
                        }
                        if (!text.empty()) {
                            m.transcript_status = "available";
                            m.transcript_source = "bilibili_subtitle";
                            m.transcript_text = utf8_truncate(text, 8000);
                            m.transcript_note = "B站公开字幕（平台/UP主提供，可能有误）";
                            break;
                        }
                    }
                }
            }
            if (m.transcript_text.empty()) {
                m.transcript_status = need_login ? "login_required" : "none";
                if (need_login)
                    m.transcript_note = "B站字幕需要登录后才能读取（本程序不保存登录信息）。";
            }
        } else if (!perr.empty()) {
            m.transcript_status = "none";
            m.transcript_note = "字幕接口未返回：" + one_line(perr, 80);
        }
    }

    video_apply_trust(m, title, desc);
    std::string text = compose_video_text(m, title, desc, true);
    if (text.size() < 120) { err = "B站视频简介和评论过短"; return false; }

    page = PageRow();
    page.url = m.url;
    page.domain = "bilibili.com";
    page.title = title;
    page.lang = "zh";
    page.fetched_at = now_str("%Y-%m-%d %H:%M:%S");
    page.author = owner;
    page.published = m.published;
    page.site_name = "哔哩哔哩";
    page.text = text;
    page.video_json = video_meta_json(m);
    return true;
}

bool bilibili_apply_login_transcript(PageRow& page, const std::string& transcript,
                                     const std::string& note, std::string& err) {
    err.clear();
    std::string tr = trim(utf8_sanitize(transcript));
    if (tr.empty()) { err = "登录态没有读到字幕"; return false; }
    json v = json::parse(page.video_json, nullptr, false);
    if (!v.is_object()) v = json::object();
    std::string label = note.empty()
        ? std::string("B站登录态字幕（平台/UP主提供，可能有误）") : note;
    v["transcript_status"] = "available";
    v["transcript_source"] = "bilibili_subtitle_login";
    v["transcript_text"] = utf8_truncate(tr, 6000);
    v["transcript_note"] = label;
    page.video_json = v.dump();
    // 页面正文已经生成过，这里只追加字幕段；字幕仍然只是平台/UP主提供的材料，
    // 后续抽取事实时会照常被当作待核内容。
    page.text += "\n" + label + "：\n" + utf8_truncate(tr, 2400) + "\n";
    return true;
}

bool douyin_parse_page(const std::string& url, const std::string& page_title,
                       const std::string& rendered_text, const std::string& browser_video_json,
                       int comment_limit, bool want_comments, bool want_ai_text,
                       PageRow& page, std::string& err) {
    err.clear();
    std::string title = clean_douyin_title(page_title);
    std::string raw = utf8_sanitize(rendered_text);
    if (raw.find("视频数据加载中") != std::string::npos && raw.size() < 1500) {
        err = "抖音页面没有加载出视频内容（可能需要登录）";
        return false;
    }

    std::vector<std::string> lines = lines_of(raw);
    size_t title_idx = 0;
    std::string title_key = utf8_truncate(title, 36);
    if (title_key.size() >= 6) {
        for (size_t i = 0; i < lines.size(); ++i) {
            if (lines[i].find(title_key) != std::string::npos) { title_idx = i; break; }
        }
    }

    VideoMeta m;
    m.platform = "douyin";
    m.url = url;
    json bv;
    if (!browser_video_json.empty()) {
        bv = json::parse(browser_video_json, nullptr, false);
        if (!bv.is_object()) bv = json();
    }
    json detail = bv.contains("detail") && bv["detail"].is_object() ? bv["detail"] : json();
    std::string desc;
    if (!detail.empty()) {
        desc = trim(detail.value("desc", std::string("")));
        m.pub_ts = json_num(detail.value("create_time", json(0)));
        if (m.pub_ts > 0) m.published = fmt_time(m.pub_ts, "%Y-%m-%d %H:%M:%S");
        if (detail.contains("video") && detail["video"].is_object()) {
            long long ms = json_num(detail["video"].value("duration", json(0)));
            if (ms > 0) m.duration_sec = ms / 1000;
        }
        if (detail.contains("author") && detail["author"].is_object()) {
            auto& a = detail["author"];
            m.author = trim(a.value("nickname", std::string("")));
            m.author_id = trim(a.value("sec_uid", std::string("")));
            if (m.author_id.empty())
                m.author_id = std::to_string(json_num(a.value("uid", json(0))));
            m.followers = json_num(a.value("follower_count", json(0)));
            std::string v1 = trim(a.value("enterprise_verify_reason", std::string("")));
            std::string v2 = trim(a.value("custom_verify", std::string("")));
            if (!v1.empty() || !v2.empty()) {
                m.verified = true;
                m.platform_note = v1.empty() ? v2 : v1;
            }
        }
        if (detail.contains("statistics") && detail["statistics"].is_object()) {
            auto& st = detail["statistics"];
            m.views = json_num(st.value("play_count", json(0)));
            m.likes = json_num(st.value("digg_count", json(0)));
            m.comments = json_num(st.value("comment_count", json(0)));
            m.favorites = json_num(st.value("collect_count", json(0)));
            m.shares = json_num(st.value("share_count", json(0)));
        }
        if (detail.contains("text_extra") && detail["text_extra"].is_array()) {
            for (auto& t : detail["text_extra"]) {
                if (!t.is_object()) continue;
                std::string tag = trim(t.value("hashtag_name", std::string("")));
                if (!tag.empty()) desc += " #" + tag;
            }
        }
        std::string aid = trim(detail.value("aweme_id", std::string("")));
        if (!aid.empty()) m.url = "https://www.douyin.com/video/" + aid;
    }
    m.description = desc;
    m.authority = video_authority(m.followers, m.verified);
    m.authority_label = video_authority_label(m.authority);

    // ---- 评论：优先页面接口，退回 DOM ----
    if (want_comments && comment_limit > 0) {
        if (bv.contains("comments") && bv["comments"].is_array()) {
            for (auto& c : bv["comments"]) {
                if (!c.is_object() || (int)m.comment_items.size() >= comment_limit) break;
                VideoComment vc;
                vc.text = one_line(c.value("text", std::string("")), 320);
                if (vc.text.size() < 2) continue;
                if (c.contains("user") && c["user"].is_object())
                    vc.author = trim(c["user"].value("nickname", std::string("")));
                vc.likes = json_num(c.value("digg_count", json(0)));
                vc.ctime = json_num(c.value("create_time", json(0)));
                vc.replies = (int)json_num(c.value("reply_comment_total", json(0)));
                vc.is_up = c.value("is_author", false);
                vc.pinned = c.value("pinned", false) ||
                            json_num(c.value("stick_position", json(0))) > 0;
                m.comment_items.push_back(std::move(vc));
            }
            m.comment_status = m.comment_items.empty() ? "empty" : "ok";
        } else {
            m.comment_items = parse_dom_comments(lines, title_idx, comment_limit);
            if (!m.comment_items.empty()) m.comment_status = "ok";
            else if (raw.find("请先登录") != std::string::npos ||
                     raw.find("登录后可看更多") != std::string::npos)
                m.comment_status = "blocked";
            else if (raw.find("全部评论") != std::string::npos)
                m.comment_status = "empty";
        }
        if (bv.contains("comment_total"))
            m.comment_total = json_num(bv["comment_total"]);
        if (m.comment_total <= 0) m.comment_total = m.comments;
        if (m.comment_total <= 0 && m.comments > 0) m.comment_total = m.comments;
    } else {
        m.comment_status = "not_attempted";
    }

    // ---- 平台文稿：优先隐藏 AI 文稿，其次可见“章节要点” ----
    std::string ai_text;
    if (want_ai_text && bv.contains("ai_text") && bv["ai_text"].is_string())
        ai_text = trim(bv["ai_text"].get<std::string>());
    if (want_ai_text && !ai_text.empty()) {
        m.transcript_status = "platform_ai";
        m.transcript_source = "douyin_ai_text";
        m.transcript_text = utf8_truncate(ai_text, 8000);
        m.transcript_note = "平台AI文稿（抖音自动生成，可能有误）";
    } else if (want_ai_text) {
        std::string chapters;
        if (bv.contains("chapters") && bv["chapters"].is_string())
            chapters = trim(bv["chapters"].get<std::string>());
        if (chapters.empty()) {
            for (size_t i = title_idx; i < lines.size(); ++i) {
                if (lines[i].find("章节要点") == std::string::npos) continue;
                std::vector<std::string> part;
                for (size_t k = i; k < lines.size() && k < i + 80; ++k) {
                    if (k > i && (lines[k].find("内容由AI生成") != std::string::npos ||
                                  lines[k].find("全部评论") != std::string::npos ||
                                  lines[k].find("推荐视频") != std::string::npos))
                        break;
                    part.push_back(lines[k]);
                }
                chapters = join_lines(part, 1, part.size(), "\n");
                break;
            }
        }
        if (!chapters.empty()) {
            m.transcript_status = "platform_ai";
            m.transcript_source = "douyin_chapters";
            m.transcript_text = utf8_truncate(chapters, 8000);
            m.transcript_note = "AI 章节要点（抖音自动生成，可能有误）";
        } else if (raw.find("查看AI文稿") != std::string::npos) {
            m.transcript_status = "login_required";
            m.transcript_note = "页面有 AI 文稿入口，但本轮未能读取全文。";
        } else {
            m.transcript_status = "none";
        }
    } else {
        m.transcript_status = "none";
        m.transcript_note = "已关闭平台文稿读取。";
    }

    // ---- DOM 兜底：作者、粉丝、发布时间、互动数 ----
    std::string dom_author, dom_published;
    long long fans = 0, total_likes = 0, dom_likes = 0, dom_comments = 0;
    for (size_t i = title_idx; i < lines.size(); ++i) {
        if (lines[i].find("粉丝") != std::string::npos &&
            lines[i].find("获赞") != std::string::npos) {
            size_t f = lines[i].find("粉丝");
            size_t l = lines[i].find("获赞");
            if (l > f) fans = parse_cn_count(lines[i].substr(f + 6, l - f - 6));
            total_likes = parse_cn_count(lines[i].substr(l + 6));
            if (i > title_idx) {
                std::string prev = lines[i - 1];
                if (prev.size() <= 60 && prev.find("粉丝") == std::string::npos &&
                    prev.find(title_key) == std::string::npos)
                    dom_author = prev;
            }
            break;
        }
    }
    for (size_t i = title_idx; i < lines.size(); ++i) {
        if (starts_with(lines[i], "发布时间：")) {
            dom_published = trim(lines[i].substr(std::string("发布时间：").size()));
            break;
        }
    }
    if (title_idx < lines.size()) {
        std::vector<long long> nums;
        for (size_t k = title_idx + 1; k < lines.size() && k < title_idx + 16; ++k) {
            if (!count_like_line(lines[k])) {
                if (!nums.empty()) break;
                continue;
            }
            nums.push_back(parse_cn_count(lines[k]));
            if (nums.size() >= 4) break;
        }
        if (nums.size() >= 1) dom_likes = nums[0];
        if (nums.size() >= 2) dom_comments = nums[1];
    }
    if (m.author.empty() && !dom_author.empty()) m.author = dom_author;
    if (m.followers <= 0) m.followers = fans;
    if (m.likes <= 0) m.likes = dom_likes;
    if (m.comments <= 0) m.comments = dom_comments;
    if (m.published.empty()) m.published = dom_published;
    (void)total_likes;
    if (m.authority == 1 && (m.followers >= 100000 || m.verified)) {
        m.authority = video_authority(m.followers, m.verified);
        m.authority_label = video_authority_label(m.authority);
    }
    m.weight = video_weight_score(m.followers, m.views, m.likes, m.comments,
                                  m.pub_ts, now_epoch());
    m.weight_reasons = video_weight_reasons(m.followers, m.views, m.likes, m.comments,
                                            m.pub_ts, now_epoch());
    m.comment_sampled = (int)m.comment_items.size();
    summarize_comments(m);

    if (title.empty() || title == "抖音") {
        title = !desc.empty() ? utf8_truncate(one_line(desc, 80), 60) : "抖音视频";
    }
    if (m.description.empty() && !title.empty()) m.description = title;

    if (m.transcript_text.empty() && m.comment_items.empty() && m.description.empty()) {
        err = "抖音页面没有可读的简介、文稿或评论";
        return false;
    }

    video_apply_trust(m, title, m.description);
    std::string text = compose_video_text(m, title, m.description, false);
    if (text.size() < 120) { err = "抖音页面可读内容过短"; return false; }

    page = PageRow();
    page.url = m.url;
    page.domain = "douyin.com";
    page.title = title;
    page.lang = "zh";
    page.fetched_at = now_str("%Y-%m-%d %H:%M:%S");
    page.author = m.author;
    page.published = m.published;
    page.site_name = "抖音";
    page.text = text;
    page.video_json = video_meta_json(m);
    return true;
}

} // namespace qq
