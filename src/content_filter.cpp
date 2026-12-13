#include "content_filter.h"
#include "source_policy.h"
#include "util.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <regex>
#include <sstream>
namespace qq {
namespace {
static bool ascii_alnum(unsigned char c) { return c < 128 && std::isalnum(c); }
static std::string lower_ascii(std::string s) { return to_lower(s); }
static std::string domain_of(const std::string& s) { return source_domain(s); }
static std::string path_of(const std::string& s) { return source_path(s); }
std::vector<std::string> utf8_chars(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = 1;
        if ((c & 0x80) == 0) n = 1;
        else if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        if (i + n > s.size()) n = 1;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

std::set<std::string> sim_tokens(const std::string& text) {
    std::set<std::string> out;
    std::string word;
    for (unsigned char c : text) {
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (alnum) {
            word += (char)std::tolower(c);
        } else {
            if (word.size() >= 2) out.insert(word);
            word.clear();
        }
    }
    if (word.size() >= 2) out.insert(word);
    auto chars = utf8_chars(text);
    for (size_t i = 0; i < chars.size(); ++i) {
        if ((unsigned char)chars[i][0] < 0xE0) continue;
        out.insert(chars[i]);
        if (i + 1 < chars.size() && (unsigned char)chars[i + 1][0] >= 0xE0)
            out.insert(chars[i] + chars[i + 1]);
    }
    return out;
}

std::set<std::string> number_tokens(const std::string& s) {
    std::set<std::string> out;
    std::string cur;
    for (unsigned char c : s) {
        if (c >= '0' && c <= '9') {
            cur += (char)c;
        } else if (!cur.empty()) {
            out.insert(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) out.insert(cur);
    return out;
}

static std::string compact_keep_cjk(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (ascii_alnum(c)) out += (char)std::tolower(c);
        else if (c >= 0x80) out += (char)c;
    }
    return out;
}

// 模型有时会用“……”截断长引文。逐段核对，任一段能在原文中找到即可。
static std::vector<std::string> quote_fragments(const std::string& quote) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < quote.size();) {
        if (quote.compare(i, 3, "…") == 0 || quote.compare(i, 3, "...") == 0 ||
            quote.compare(i, 3, "⋯") == 0) {
            if (!trim(cur).empty()) out.push_back(trim(cur));
            cur.clear();
            i += 3;
        } else {
            cur += quote[i++];
        }
    }
    if (!trim(cur).empty()) out.push_back(trim(cur));
    return out;
}

static std::vector<std::string> text_sentences(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    auto push = [&]() {
        std::string t = trim(cur);
        if (!t.empty()) out.push_back(t);
        cur.clear();
    };
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '\n') {
            push();
            i++;
        } else if (text.compare(i, 3, "。") == 0 || text.compare(i, 3, "！") == 0 ||
                   text.compare(i, 3, "？") == 0) {
            cur += text.substr(i, 3);
            push();
            i += 3;
        } else if (text[i] == '.' &&
                   (i + 1 == text.size() || text[i + 1] == ' ' || text[i + 1] == '\r' ||
                    text[i + 1] == '\n')) {
            cur += text[i++];
            push();
        } else {
            cur += text[i++];
        }
    }
    push();
    return out;
}

// 这些日期工具定义在文件后面；这里先声明，供英文日期解析和 claim 核对使用。
static bool ascii_digit(char c);
static size_t skip_date_space(const std::string& s, size_t p);
static bool first_date_in(const std::string& s, std::string& raw, std::string& key);

// 英文日期：September 14, 2026 / Sept. 14, 2026 / 14 September 2026
static int english_month_at(const std::string& low, size_t p, size_t& len) {
    static const struct { const char* name; int month; } months[] = {
        { "january", 1 }, { "jan", 1 }, { "february", 2 }, { "feb", 2 },
        { "march", 3 }, { "mar", 3 }, { "april", 4 }, { "apr", 4 },
        { "may", 5 }, { "june", 6 }, { "jun", 6 }, { "july", 7 }, { "jul", 7 },
        { "august", 8 }, { "aug", 8 }, { "september", 9 }, { "sept", 9 }, { "sep", 9 },
        { "october", 10 }, { "oct", 10 }, { "november", 11 }, { "nov", 11 },
        { "december", 12 }, { "dec", 12 }
    };
    for (const auto& m : months) {
        size_t n = strlen(m.name);
        if (p + n > low.size() || low.compare(p, n, m.name) != 0) continue;
        if (p > 0 && std::isalpha((unsigned char)low[p - 1])) continue;
        if (p + n < low.size() && std::isalpha((unsigned char)low[p + n])) continue;
        len = n;
        return m.month;
    }
    return 0;
}

static bool english_date_in(const std::string& s, std::string& key) {
    std::string low = to_lower(s);
    for (size_t i = 0; i < low.size(); ++i) {
        size_t mlen = 0;
        int mon = english_month_at(low, i, mlen);
        if (!mon) continue;
        size_t p = i + mlen;
        if (p < low.size() && low[p] == '.') p++;

        // Month D, YYYY
        size_t q = skip_date_space(low, p);
        size_t ds = q;
        int day = 0;
        while (q < low.size() && ascii_digit(low[q]) && q - ds < 2) {
            day = day * 10 + (low[q] - '0');
            q++;
        }
        if (q > ds && day >= 1 && day <= 31) {
            if (q + 2 <= low.size()) {
                std::string sfx = low.substr(q, 2);
                if (sfx == "st" || sfx == "nd" || sfx == "rd" || sfx == "th") q += 2;
            }
            size_t r = q;
            if (r < low.size() && low[r] == ',') r++;
            r = skip_date_space(low, r);
            size_t ys = r;
            int year = 0;
            while (r < low.size() && ascii_digit(low[r]) && r - ys < 4) {
                year = year * 10 + (low[r] - '0');
                r++;
            }
            if (r - ys == 4 && year >= 1900 && year <= 2100) {
                char buf[16];
                snprintf(buf, sizeof(buf), "%04d%02d%02d", year, mon, day);
                key = buf;
                return true;
            }
        }

        // D Month YYYY
        size_t b = i;
        while (b > 0 && (low[b - 1] == ' ' || low[b - 1] == ',')) b--;
        size_t de = b;
        while (de > 0 && ascii_digit(low[de - 1]) && b - de < 2) de--;
        if (de < b) {
            int day2 = 0;
            for (size_t k = de; k < b; ++k) day2 = day2 * 10 + (low[k] - '0');
            if (day2 >= 1 && day2 <= 31) {
                size_t r = p;
                if (r < low.size() && low[r] == ',') r++;
                r = skip_date_space(low, r);
                size_t ys = r;
                int year = 0;
                while (r < low.size() && ascii_digit(low[r]) && r - ys < 4) {
                    year = year * 10 + (low[r] - '0');
                    r++;
                }
                if (r - ys == 4 && year >= 1900 && year <= 2100) {
                    char buf[16];
                    snprintf(buf, sizeof(buf), "%04d%02d%02d", year, mon, day2);
                    key = buf;
                    return true;
                }
            }
        }
    }
    return false;
}

static bool date_key_of(const std::string& s, std::string& key) {
    std::string raw;
    if (first_date_in(s, raw, key)) return true;
    return english_date_in(s, key);
}

// claim 说有日期，引文也必须出现同一个日期；否则“9月10日定价”会被 9月14日重定向原句错误支撑。
static bool date_consistent(const std::string& claim, const std::string& quote) {
    std::string ck, qk;
    bool cd = date_key_of(claim, ck);
    bool qd = date_key_of(quote, qk);
    if (cd && qd) return ck == qk;
    if (cd && !qd) return false;
    return true;
}

// 英文数量级 → 中文数量级的换算检查。7B 常把 “763.2 billion” 写成 “763.2 亿”
// （正确是 7632 亿）；这种错误数字与引文一致，前面的校验都查不出来。
struct UnitQty {
    double value = -1;
    std::string unit;
};

static double number_before_unit(const std::string& s, size_t unit_pos) {
    size_t p = unit_pos;
    while (p > 0 && (s[p - 1] == ' ' || s[p - 1] == '\t' || s[p - 1] == '\r')) p--;
    size_t end = p;
    while (p > 0 && (ascii_digit(s[p - 1]) || s[p - 1] == '.')) p--;
    if (p == end) return -1;
    try {
        return std::stod(s.substr(p, end - p));
    } catch (...) {
        return -1;
    }
}

static std::vector<UnitQty> english_magnitudes(const std::string& quote) {
    std::string low = to_lower(quote);
    std::vector<UnitQty> out;
    for (const char* u : { "billion", "million", "trillion" }) {
        size_t p = 0, n = std::string(u).size();
        while ((p = low.find(u, p)) != std::string::npos) {
            double v = number_before_unit(low, p);
            if (v >= 0) out.push_back({ v, u });
            p += n;
        }
    }
    return out;
}

static std::vector<UnitQty> chinese_magnitudes(const std::string& claim) {
    std::vector<UnitQty> out;
    // 从长到短匹配，避免“万亿”被当成“万”、“百万”被当成“万”。
    const char* units[] = { "万亿", "十亿", "百万", "亿", "万" };
    size_t i = 0;
    while (i < claim.size()) {
        bool matched = false;
        for (const char* u : units) {
            size_t n = std::string(u).size();
            if (claim.compare(i, n, u) != 0) continue;
            double v = number_before_unit(claim, i);
            if (v >= 0) out.push_back({ v, u });
            i += n;
            matched = true;
            break;
        }
        if (!matched) i++;
    }
    return out;
}

static bool unit_mismatch(const std::string& claim, const std::string& quote) {
    // Also protect Chinese-to-Chinese magnitude substitutions.
    auto scale = [](const std::string& u) {
        if (u == "万亿") return 1e12;
        if (u == "十亿") return 1e9;
        if (u == "百万") return 1e6;
        if (u == "亿") return 1e8;
        return 1e4;
    };
    for (const auto& c : chinese_magnitudes(claim))
        for (const auto& q : chinese_magnitudes(quote))
            if (c.value > 0 && std::fabs(c.value - q.value) / c.value <= .005 &&
                scale(c.unit) != scale(q.unit)) return true;
    auto en = english_magnitudes(quote);
    if (en.empty()) return false;
    auto zh = chinese_magnitudes(claim);
    if (zh.empty()) return false;
    auto factor = [](const std::string& eu, const std::string& zu) -> double {
        if (eu == "billion") {
            if (zu == "十亿") return 1;
            if (zu == "亿") return 10;
            return 0;
        }
        if (eu == "million") {
            if (zu == "百万") return 1;
            if (zu == "万") return 100;
            if (zu == "亿") return 0.01;
            return 0;
        }
        if (eu == "trillion") {
            if (zu == "万亿") return 1;
            if (zu == "亿") return 10000;
            return 0;
        }
        return 0;
    };
    for (auto& q : en) {
        if (q.value <= 0) continue;
        for (auto& c : zh) {
            if (c.value <= 0) continue;
            // 只有 claim 直接照抄了引文里的数字时才检查：说明它漏了单位换算。
            if (std::fabs(c.value - q.value) / q.value > 0.005) continue;
            double f = factor(q.unit, c.unit);
            if (f > 0 && std::fabs(f - 1.0) > 1e-9) return true;
        }
    }
    return false;
}

// 模型没给 quote 时，按 claim 里的数字、英文实体和中文词在正文中找最接近的原句。
static std::string find_supporting_sentence(const std::string& claim, const std::string& page_text) {
    auto sentences = text_sentences(page_text);
    if (sentences.empty()) return "";

    std::string claim_date;
    bool claim_has_date = date_key_of(claim, claim_date);

    auto ct = sim_tokens(claim);
    std::set<std::string> nums;
    for (const auto& n : number_tokens(claim))
        if (n.size() >= 2) nums.insert(n);

    std::set<std::string> ents;
    std::string w;
    for (unsigned char c : claim) {
        if (ascii_alnum(c)) {
            w += (char)std::tolower(c);
        } else {
            if (w.size() >= 3) ents.insert(w);
            w.clear();
        }
    }
    if (w.size() >= 3) ents.insert(w);

    double best = 0;
    std::string best_sentence;
    for (const auto& s : sentences) {
        if (s.size() < 15 || s.size() > 600) continue;
        if (claim_has_date) {
            std::string sd;
            if (!date_key_of(s, sd) || sd != claim_date) continue;
        }
        auto st = sim_tokens(s);
        int inter = 0;
        for (const auto& x : ct)
            if (st.count(x)) inter++;
        double overlap = ct.empty() ? 0 : (double)inter / (double)ct.size();

        auto sn = number_tokens(s);
        int num_hit = 0;
        for (const auto& n : nums)
            if (sn.count(n)) num_hit++;
        double num_score = nums.empty() ? 0 : (double)num_hit / (double)nums.size();

        std::string low = to_lower(s);
        int ent_hit = 0;
        for (const auto& e : ents)
            if (low.find(e) != std::string::npos) ent_hit++;
        double ent_score = ents.empty() ? 0 : (double)ent_hit / (double)ents.size();

        double score = overlap * 2.0 + num_score * 3.0 + ent_score * 2.0;
        if (score > best) {
            best = score;
            best_sentence = s;
        }
    }
    if (best < 0.9) return "";
    return utf8_truncate(best_sentence, 260);
}

// claim 和引文对“是否已经发生”的判断必须一致：
// 小模型会把 “laureates have been announced” 译成“获奖者尚未公布”，引文校验查不出来。
static bool has_negation(const std::string& s) {
    static const char* neg[] = {
        "尚未", "还未", "仍未", "未公布", "未揭晓", "未宣布", "未颁发", "未举行",
        "没有公布", "没有揭晓", "没有宣布", "未获奖", "未产生", "空缺",
        "not yet", "has not been", "have not been", "not announced", "not been announced",
        "no winner", "hasn't", "haven't", "without a winner"
    };
    std::string low = to_lower(s);
    for (const char* n : neg)
        if (low.find(n) != std::string::npos) return true;
    return false;
}

static bool negation_conflict(const std::string& claim, const std::string& quote) {
    return has_negation(claim) != has_negation(quote);
}

static bool quote_supported(const std::string& quote, const std::string& page_text) {
    std::string body = compact_keep_cjk(page_text);
    std::string qt_raw = quote;
    qt_raw = replace_all(qt_raw, "“", "");
    qt_raw = replace_all(qt_raw, "”", "");
    qt_raw = replace_all(qt_raw, "\"", "");
    auto parts = quote_fragments(qt_raw);
    if (parts.empty()) parts.push_back(qt_raw);

    for (const auto& part : parts) {
        std::string q = compact_keep_cjk(part);
        if (q.size() < 8) continue;
        if (body.find(q) != std::string::npos) return true;
    }

    auto pt = sim_tokens(page_text);
    for (const auto& part : parts) {
        auto qt = sim_tokens(part);
        if (qt.empty()) continue;
        int inter = 0;
        for (auto& x : qt) if (pt.count(x)) inter++;
        if ((double)inter / (double)qt.size() >= 0.85) return true;
    }
    return false;
}

// ---- 本地模型的“事实/时间线”由程序拼接，避免 7B 把日期安到错误事件上 ----
static bool ascii_digit(char c) { return c >= '0' && c <= '9'; }

static size_t skip_date_space(const std::string& s, size_t p) {
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r')) p++;
    return p;
}

// 只识别 2026年9月14日 / 2026-09-14 / 2026/9/14 这类带年份的写法。
// raw 保留原写法（用于展示和原文核对），key 是 YYYYMMDD（用于排序）。
static bool first_date_in(const std::string& s, std::string& raw, std::string& key) {
    for (size_t i = 0; i + 4 <= s.size(); ++i) {
        if (!ascii_digit(s[i]) || !ascii_digit(s[i + 1]) ||
            !ascii_digit(s[i + 2]) || !ascii_digit(s[i + 3])) continue;
        if (i > 0 && ascii_digit(s[i - 1])) continue;   // 不把长数字中的四位当年份
        int y = (s[i] - '0') * 1000 + (s[i + 1] - '0') * 100 +
                (s[i + 2] - '0') * 10 + (s[i + 3] - '0');
        if (y < 1900 || y > 2100) continue;

        size_t p = skip_date_space(s, i + 4);
        bool cn = false;
        if (p + 3 <= s.size() && s.compare(p, 3, "年") == 0) {
            cn = true;
            p += 3;
        } else if (p < s.size() && (s[p] == '-' || s[p] == '/' || s[p] == '.')) {
            p++;
        } else {
            continue;
        }
        p = skip_date_space(s, p);

        size_t ms = p;
        int m = 0;
        while (p < s.size() && ascii_digit(s[p]) && p - ms < 2) {
            m = m * 10 + (s[p] - '0');
            p++;
        }
        if (p == ms || m < 1 || m > 12) continue;
        p = skip_date_space(s, p);
        if (cn) {
            if (p + 3 <= s.size() && s.compare(p, 3, "月") == 0) p += 3;
            else continue;
        } else {
            if (p < s.size() && (s[p] == '-' || s[p] == '/' || s[p] == '.')) p++;
            else continue;
        }
        p = skip_date_space(s, p);

        size_t ds = p;
        int d = 0;
        while (p < s.size() && ascii_digit(s[p]) && p - ds < 2) {
            d = d * 10 + (s[p] - '0');
            p++;
        }
        if (p == ds || d < 1 || d > 31) continue;
        if (cn) {
            size_t q = skip_date_space(s, p);
            if (q + 3 <= s.size() && s.compare(q, 3, "日") == 0) p = q + 3;
        }

        raw = trim(s.substr(i, p - i));
        char buf[16];
        snprintf(buf, sizeof(buf), "%04d%02d%02d", y, m, d);
        key = buf;
        return true;
    }
    return false;
}

static bool video_meta_claim(const std::string& text) {
    static const char* keys[] = {
        "视频时长", "视频作者", "播放量", "点赞数", "评论数", "收藏数", "转发数", "分享数",
        // “视频介绍了…”“UP 主发布了…”只是在描述这条视频本身，不是视频里的信息。
        "视频介绍", "视频提到", "视频提供", "视频中", "视频展示", "视频演示",
        "UP主", "up主", "本期视频", "作者分享", "发布了一条",
        "录制了视频", "发布了视频", "上传了视频",
        // “该视频为全10话动画”“本视频是录播”同样是在介绍这条视频，
        // 不是视频里的事件；它会把整季动画上传页当成本轮事实。
        "该视频为", "本视频为", "该视频是", "本视频是", "视频标题", "这条视频"
    };
    for (const char* k : keys)
        if (text.find(k) != std::string::npos) return true;
    if (text.find("粉丝") != std::string::npos &&
        (text.find("作者") != std::string::npos || text.find("拥有") != std::string::npos))
        return true;
    return false;
}

// 视频页正文把“热门评论”拼在最后。评论是观众说法，只能当线索，不能作为
// claim 的原文依据；抽取阶段用去掉评论段的正文核对引文，评论仍留给摘要和证据台。
static bool video_meta_quote(const std::string& q) {
    static const char* keys[] = {
        "UP主：", "作者：", "粉丝 ", "播放 ", "点赞 ", "评论 ", "收藏 ", "投币 ",
        "分享 ", "发布时间：", "时长：", "评论采样：",
        // compose_video_text 会把视频标题放在最前面；引文落在标题上
        // 只是复述“这是哪条视频”，不是视频里说的事实。
        "【哔哩哔哩视频】", "【抖音视频】", "【B站视频】", "视频标题："
    };
    for (const char* k : keys)
        if (q.find(k) != std::string::npos) return true;
    return false;
}

// 旧数据或未经过新过滤的 claim，引文落在评论段时同样不能进事实清单。

} // namespace
bool is_junk_source_url(const std::string& url) {
    std::string d = domain_of(url);
    std::string path = to_lower(path_of(url));
    static const char* host_pre[] = {
        "image.", "images.", "img.", "pic.", "photo.", "video.", "v.", "map.", "maps."
    };
    for (const char* p : host_pre)
        if (starts_with(d, p)) return true;
    static const char* hosts[] = {
        "image.baidu.com", "image.so.com", "pic.sogou.com", "images.google.com",
        "video.baidu.com", "v.qq.com", "v.youku.com", "map.baidu.com", "ditu.amap.com",
        // 360 的站内搜索/相关消息/短视频聚合页不是文章来源。
        "so.com", "www.so.com", "news.so.com", "ai.so.com", "tv.360kan.com"
    };
    for (const char* h : hosts)
        if (d == h) return true;
    if (d == "baidu.com" && path.find("/img") != std::string::npos) return true;
    return false;
}

// 栏目页/标签页/排行榜/商店首页：标题和正文都沾主题，但没有一件具体的事。
// 方向探索是宽口径，必须把这些页面挡在抓取之前，否则线索会变成“某站有 200 个分类”。
bool is_index_like_page(const std::string& url, const std::string& title) {
    if (is_evergreen_landing_page(url, title)) return false;
    std::string path = to_lower(path_of(url));
    if (path.empty() || path == "/" || starts_with(path, "/?")) return true;

    static const char* path_keys[] = {
        "/tag/", "/topic/", "/special/", "/channel/", "/category/", "/class/",
        "/cate/", "/zt/", "/more/", "/list", "list_", "_all_", "/games/pc_all",
        "/search", "/download", "/rank", "/top"
    };
    for (const char* k : path_keys)
        if (path.find(k) != std::string::npos) return true;

    std::string t = to_lower(title);
    static const char* title_keys[] = {
        "频道", "栏目", "最新资讯", "新闻中心", "所有分类", "小游戏大全", "游戏专区",
        "游戏库", "排行榜", "免费在线玩", "无需下载", "unblocked", "free games",
        "play online", "首页", "更多", "专题", "标签", "合辑", "大全", "门户"
    };
    for (const char* k : title_keys)
        if (t.find(k) != std::string::npos) return true;

    // 只有一段路径、没有文章 ID/日期/扩展名的，基本是栏目或产品首页。
    int segs = 0;
    for (char ch : path) if (ch == '/') segs++;
    if (!path.empty() && path != "/") segs = std::max(0, segs - 1);
    bool has_digit = false;
    for (char ch : path) if (ch >= '0' && ch <= '9') { has_digit = true; break; }
    bool article_ext = ends_with(path, ".html") || ends_with(path, ".htm") ||
                       ends_with(path, ".shtml") || ends_with(path, ".php");
    if (segs <= 0 && !has_digit && !article_ext) {
        // RPS 这类站点的文章 URL 就是一段长 slug
        //（/paralives-first-major-update-slips-to-next-year-...），
        // 不能因为“只有一段、没有日期/扩展名”就当成栏目页。
        int hyphens = 0;
        for (char ch : path) if (ch == '-') hyphens++;
        size_t last = path.rfind('/');
        size_t slug_len = (last == std::string::npos) ? path.size() : path.size() - last - 1;
        if (hyphens < 3 || slug_len < 30) return true;
    }
    return false;
}

// 从搜索摘要里取第一个日期；没有日期就不判老（很多文章页摘要不带日期）。
bool is_evergreen_landing_page(const std::string& url, const std::string& title) {
    std::string t = lower_ascii(title);
    static const char* keys[] = {
        "official site", "official website", "official home", "official store",
        "| store", "store |", "pre-order", "preorder", "faq", "support page",
        "download page", "home page",
        // 下载站、攻略站、破解/修改器页面不是事件报道。
        "下载", "攻略", "修改器", "破解版", "辅助工具", "官网首页"
    };
    for (const char* k : keys)
        if (t.find(k) != std::string::npos) return true;
    std::string path = to_lower(path_of(url));
    while (!path.empty() && path.back() == '/') path.pop_back();
    std::string domain = domain_of(url);
    bool has_article_path = path.find("/news/") != std::string::npos ||
                            path.find("/article/") != std::string::npos ||
                            path.find("/articles/") != std::string::npos;
    if (!has_article_path && domain == "metacritic.com" &&
        starts_with(path, "/game/") && path.find('/', 6) == std::string::npos)
        return true;
    if (!has_article_path && domain == "gamespot.com" && starts_with(path, "/games/")) {
        std::string rest = path.substr(7);
        size_t next = rest.find('/');
        if (next == std::string::npos || rest.substr(next) == "/videos") return true;
    }
    if (path.find("/xiazai/") != std::string::npos ||
        path.find("/download/") != std::string::npos ||
        path.find("/soft/") != std::string::npos)
        return true;
    size_t slash = path.rfind('/');
    std::string last = slash == std::string::npos ? path : path.substr(slash + 1);
    static const std::set<std::string> exact = {
        "beta", "faq", "store", "shop", "support", "download", "home", "index",
        "products", "product", "buy", "preorder", "pre-order", "guide", "guides"
    };
    if (exact.count(last)) return true;
    static const char* suffixes[] = { "-faq", "-store", "-shop", "-support", "-download" };
    for (const char* s : suffixes)
        if (ends_with(last, s)) return true;
    return false;
}

// 非文章型页面：应用商店、下载页、模型目录、控制台。它们可以查到，但不该占用研究页配额。
// 来源等级本身由 source_policy 判定，这里只补“页面类型”这一层。
namespace {
bool http_url(const std::string& url) {
    static const std::regex re(R"(^https?://[^/\s?#]+(?:[/?#].*)?$)", std::regex::icase);
    return std::regex_match(url, re);
}
bool finish(FilterAudit* a, const std::string& stage, const std::string& url,
            const std::string& title, std::string& reason, const std::string& failure = "") {
    reason = failure;
    if (a) {
        if (failure.empty()) a->record_pass(stage);
        else a->record_reject(stage, failure, url, title);
    }
    return failure.empty();
}
std::string compact(const std::string& s) {
    std::string out;
    for (unsigned char c : s) if (!std::isspace(c)) out += static_cast<char>(c < 128 ? std::tolower(c) : c);
    return out;
}
bool hit(const std::string& text, const std::string& term) {
    auto t = compact(term), s = compact(text);
    if (t.empty()) return false;
    for (size_t p = s.find(t); p != std::string::npos; p = s.find(t, p + 1)) {
        // Numeric anchors must not match a different model/version (2.5 vs 12.50).
        if (std::isdigit(static_cast<unsigned char>(t[0]))) {
            auto digit = [](char c) { return c >= '0' && c <= '9'; };
            size_t end = p + t.size();
            if ((p && digit(s[p-1])) || (p>1 && s[p-1]=='.' && digit(s[p-2])) ||
                (end<s.size() && digit(s[end])) ||
                (end+1<s.size() && s[end]=='.' && digit(s[end+1]))) continue;
        }
        return true;
    }
    return false;
}
bool any(const std::string& s, const std::vector<std::string>& terms) {
    for (const auto& t : terms) if (hit(s, t)) return true;
    return false;
}
std::vector<std::string> tokens(std::string s) {
    static const std::set<std::string> stop = {"the","and","for","with","from","this","that","of","to","in","on","a","an","is","are","new","latest","news","official","site","关注","相关","最新","消息","资讯","以及","的"};
    for (const char* mark : {"，","。","、","：","《","》","（","）"}) s = replace_all(s, mark, " ");
    for (char& c : s) if (static_cast<unsigned char>(c) < 128 && !std::isalnum(static_cast<unsigned char>(c)) && c != '.') c = ' ';
    std::istringstream in(to_lower(s));
    std::vector<std::string> out;
    std::string t;
    while (in >> t) if (t.size() >= 2 && !stop.count(t)) out.push_back(t);
    return out;
}
bool direction_hit(const std::string& s, const FilterContext& ctx) {
    return hit(s, ctx.direction_name) || any(s, tokens(ctx.direction_intent));
}
bool cjk(const std::string& s) {
    for (const auto& ch : utf8_chars(s)) {
        if (ch.size() != 3) continue;
        unsigned cp = ((static_cast<unsigned char>(ch[0]) & 15) << 12) |
                      ((static_cast<unsigned char>(ch[1]) & 63) << 6) | (static_cast<unsigned char>(ch[2]) & 63);
        if (cp >= 0x3400 && cp <= 0x9fff) return true;
    }
    return false;
}
bool cue(const std::string& s) {
    return any(s, {"update","patch","release","announcement","更新","版本","公告","补丁","上线","发布"});
}
std::string canonical_date(int y, int m, int d) {
    static const int days[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (y < 1900 || y > 2100 || m < 1 || m > 12 || d < 1) return "";
    int max = days[m] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    if (d > max) return "";
    char buf[16]; std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y,m,d); return buf;
}
std::string text_date(const std::string& s) {
    static const std::regex re(R"((?:^|[^0-9])((?:19|20)[0-9]{2})\s*(?:-|/|年)\s*([0-9]{1,2})\s*(?:-|/|月)\s*([0-9]{1,2})(?:日|[^0-9]|$))");
    std::smatch m;
    if (!std::regex_search(s, m, re)) return "";
    return canonical_date(std::stoi(m[1]),std::stoi(m[2]),std::stoi(m[3]));
}
std::time_t date_ts(const std::string& s) {
    auto d = text_date(s);
    if (!d.empty()) {
        if (s.size() > 10 && (s[10] == 'T' || s[10] == ' ') && s.substr(0,10) == d)
            return static_cast<std::time_t>(parse_feed_date(s));
        return static_cast<std::time_t>(parse_feed_date(d + "T00:00:00Z"));
    }
    // Do not let the permissive feed parser normalize an invalid ISO date.
    if (s.size() >= 5 && std::isdigit(static_cast<unsigned char>(s[0])) && s[4] == '-') return 0;
    return static_cast<std::time_t>(parse_feed_date(s));
}
} // namespace

void FilterAudit::record_pass(const std::string& stage) { ++stage_in[stage]; ++stage_pass[stage]; }
void FilterAudit::record_reject(const std::string& stage, const std::string& reason,
                               const std::string& url, const std::string& title, const std::string& detail) {
    ++stage_in[stage]; ++reason_counts[reason];
    if (samples.size() < max_samples) samples.push_back({url,title,stage,reason,detail});
}
std::string FilterAudit::summary_line() const {
    int pass = 0, rejected = 0;
    for (const auto& p : stage_pass) pass += p.second;
    std::string reasons;
    for (const auto& p : reason_counts) { rejected += p.second; if (!reasons.empty()) reasons += ", "; reasons += p.first + ":" + std::to_string(p.second); }
    return "筛查账本：通过 " + std::to_string(pass) + "，拒收 " + std::to_string(rejected) + (reasons.empty() ? "" : "（" + reasons + "）");
}
nlohmann::json FilterAudit::to_json() const {
    auto rows = nlohmann::json::array();
    for (const auto& s : samples) rows.push_back({{"url",s.url},{"title",s.title},{"stage",s.stage},{"reason_code",s.reason_code},{"detail",s.detail}});
    return {{"stage_in",stage_in},{"stage_pass",stage_pass},{"reason_counts",reason_counts},{"samples",rows}};
}
std::vector<std::string> extract_hard_versions(const std::string& text, const std::string& exclude_core) {
    static const std::regex re(R"([0-9]+(?:\.[0-9]+)?)");
    std::vector<std::string> out;
    for (std::sregex_iterator i(text.begin(),text.end(),re), e; i != e; ++i) {
        auto n = i->str();
        if (n.size()<2 || (n.size()==4 && n.find('.')==std::string::npos &&
            (starts_with(n,"19") || starts_with(n,"20"))) || exclude_core.find(n)!=std::string::npos) continue;
        if (std::find(out.begin(),out.end(),n)==out.end()) out.push_back(n);
    }
    return out;
}
std::string extract_url_date(const std::string& url) {
    auto path = source_path(url);
    static const std::regex full(R"(/((?:19|20)[0-9]{2})([-/])([0-9]{1,2})\2([0-9]{1,2})(?:[^0-9]|$))");
    std::smatch m;
    if (std::regex_search(path,m,full)) return canonical_date(std::stoi(m[1]),std::stoi(m[3]),std::stoi(m[4]));
    static const std::regex month(R"(/((?:19|20)[0-9]{2})/([0-9]{1,2})/(?:[^0-9]|$))");
    if (std::regex_search(path,m,month)) return canonical_date(std::stoi(m[1]),std::stoi(m[2]),1);
    return "";
}
bool url_looks_article_clean(const std::string& url) {
    if (!http_url(url) || is_junk_source_url(url) || is_index_like_page(url, "") || is_evergreen_landing_page(url,"")) return false;
    auto parts = split(to_lower(source_path(url)), '/');
    while (!parts.empty() && parts.back().empty()) parts.pop_back();
    static const std::set<std::string> generic = {"news","index","home","latest","articles","article","topics","topic","games","game","ys","zh","en","cn","feed","rss","list","channel"};
    return !parts.empty() && !generic.count(parts.back());
}
bool check_freshness(const std::string& url, const std::string& snippet, const std::string& published,
                     int days, bool require_date, std::string& reason, std::time_t now) {
    reason.clear(); if (days < 0) return true;
    if (!now) now = std::time(nullptr);
    auto ud = extract_url_date(url); auto pt = date_ts(published);
    auto cutoff = now - static_cast<std::time_t>(days) * 86400;
    const std::pair<std::time_t, const char*> dates[] = {
        {date_ts(ud), "stale_url"}, {pt, "stale_published"},
        {date_ts(text_date(snippet)), "stale_snippet"}
    };
    for (const auto& p : dates)
        if (p.first && p.first < cutoff) { reason = p.second; return false; }
    if (require_date && days > 0 && !pt && ud.empty()) { reason = "no_date"; return false; }
    return true;
}
bool check_url_hygiene(const std::string& url, const std::string& title, const std::string& snippet,
                       const std::string& published, bool video, int days, const FilterContext& ctx,
                       FilterAudit* audit, std::string& reason, std::time_t now) {
    std::string fail;
    if (!http_url(url)) fail="bad_url";
    else if (ctx.seen_urls.count(url)) fail="duplicate_url";
    else if (is_junk_source_url(url)) fail="junk_host";
    else if (!video && is_index_like_page(url,title)) fail="index_page";
    else if (!video && is_evergreen_landing_page(url,title)) fail="evergreen_page";
    else if (!video && classify_source(url,ctx.topic_hint).low_quality) fail="low_quality_source";
    else if (!video) check_freshness(url,snippet,published,days,false,fail,now);
    return finish(audit,"gate1_url",url,title,reason,fail);
}
bool check_page_hygiene(const PageRow& p, bool video, int days, const FilterContext& ctx,
                        std::set<std::string>& fps, FilterAudit* audit, std::string& reason, std::time_t now) {
    std::string fail, fp=fnv1a_hex(utf8_truncate(p.text,1200));
    if (p.text.size()<200) fail="short_body";
    else if (!video && is_index_like_page(p.url,p.title)) fail="index_page";
    else if (!video && is_evergreen_landing_page(p.url,p.title)) fail="evergreen_page";
    else if (!video && classify_source(p.url,ctx.topic_hint).low_quality) fail="low_quality_source";
    else if (!video) check_freshness(p.url,"",p.published,days,days>0,fail,now);
    if (fail.empty() && fps.count(fp)) fail="duplicate_body";
    if (fail.empty()) fps.insert(fp);
    return finish(audit,"gate1_page",p.url,p.title,reason,fail);
}
std::vector<FeedScreenItem> screen_local_feed(const FilterContext& ctx, const std::vector<ItemRow>& items,
                                            const std::map<long long,double>& sims, FilterAudit* audit) {
    std::vector<FeedScreenItem> out;
    for (const auto& it : items) {
        std::string fail, reason, head=it.title+" "+utf8_truncate(it.content,200);
        bool subject=any(head,ctx.subject_anchors), intent=direction_hit(head,ctx);
        auto i=sims.find(it.id); double sim=i==sims.end() ? -1 : i->second;
        bool lexical=ctx.subject_anchors.empty()?intent:subject;
        double threshold=ctx.subject_anchors.empty()?.58:.60;
        if (!url_looks_article_clean(it.link)) fail="non_article_url";
        else if (ctx.seen_urls.count(it.link)) fail="duplicate_url";
        else if (!lexical && !(sim>=threshold)) fail="no_anchor_overlap";
        if (finish(audit,"gate2a_feed",it.link,it.title,reason,fail))
            out.push_back({it,(subject?10.:0.)+(intent?4.:0.)+(sim>0?sim*12.:0.),!lexical && sim>=threshold});
    }
    std::stable_sort(out.begin(),out.end(),[](const FeedScreenItem& a,const FeedScreenItem& b){ return a.score>b.score; });
    return out;
}
bool check_serp_prefilter(const std::string& url,const std::string& title,const std::string& snippet,
                          const std::string& query,const std::string& lang,const std::string& site,
                          const FilterContext& ctx,FilterAudit* audit,std::string& reason) {
    std::string head=title+" "+snippet, domain=source_domain(url), target=source_domain(site.find("://")==std::string::npos?"https://"+site:site);
    bool overlap=any(head,ctx.event_anchors)||any(head,ctx.subject_anchors)||any(head,ctx.hard_versions)||any(head,tokens(query));
    bool targeted=!site.empty() && !target.empty() && (domain==target || ends_with(domain,"."+target));
    std::string fail;
    if (targeted && (overlap || cue(title))) return finish(audit,"gate2a_serp",url,title,reason);
    if (lang=="en" && cjk(head) && (classify_source(url,ctx.topic_hint).tier<3 || !overlap)) fail="cn_from_en_untrusted";
    else if (!overlap) fail="no_anchor_overlap";
    return finish(audit,"gate2a_serp",url,title,reason,fail);
}
RelevanceTier verify_page_relevance(const PageRow& p,bool video,bool local,const FilterContext& ctx,
                                    double sim,FilterAudit* audit,std::string& reason) {
    const auto lead=p.title+" "+utf8_truncate(p.text,1200), early=p.title+" "+utf8_truncate(p.text,400);
    bool event=any(lead,ctx.event_anchors), subject=any(lead,ctx.subject_anchors);
    bool version=any(lead,ctx.hard_versions), early_version=any(early,ctx.hard_versions);
    bool official=classify_source(p.url,ctx.topic_hint).tier>=5, locked=!ctx.hard_versions.empty();
    RelevanceTier tier=RelevanceTier::Reject; std::string fail;
    bool specific_title=false;
    for (const auto& a:ctx.event_anchors) if (!text_is_brand_only(a) && hit(p.title,a)) specific_title=true;
    if (ctx.mode==FilterMode::EventTrack && official && locked && !early_version && !(cue(p.title)&&specific_title)) fail="version_mismatch";
    else if (video) { if (event||subject||version||local) tier=RelevanceTier::Main; else fail="video_off_topic"; }
    else if (ctx.mode==FilterMode::EventTrack) {
        if (event||version||(sim>=.55 && !locked)) tier=RelevanceTier::Main;
        else if (subject||sim>=.48) {
            // Date contradictions are relative to the tracked headline, never wall-clock time.
            std::string ed=text_date(ctx.event_headline), pd=text_date(p.published);
            if (pd.empty()) pd=extract_url_date(p.url);
            if (pd.empty()) pd=text_date(early);
            bool old=!ed.empty() && !pd.empty() && date_ts(pd)<date_ts(ed)-static_cast<std::time_t>(std::max(0,ctx.window_days))*86400;
            if ((!locked||official||any(early,ctx.subject_anchors)) && !old) tier=RelevanceTier::Side;
        }
    } else if ((local&&(subject||direction_hit(lead,ctx)||event||sim>=.45)) || event||subject||version||
               (ctx.subject_anchors.empty()&&direction_hit(lead,ctx))||sim>=.48) tier=RelevanceTier::Main;
    if (tier==RelevanceTier::Reject && fail.empty()) fail="clickbait_body";
    finish(audit,"gate2b_body",p.url,p.title,reason,fail); return tier;
}
GroundingResult verify_claim_grounding(const std::string& claim,const std::string& quote,
                                       const std::string& basis,bool video,const std::string& url,FilterAudit* audit) {
    GroundingResult out;
    auto failure=[&](const std::string& q) {
        if (unit_mismatch(claim,q)) return std::string("unit_mismatch");
        if (negation_conflict(claim,q)) return std::string("negation_conflict");
        if (!date_consistent(claim,q)) return std::string("date_conflict");
        if (q.empty()||!quote_supported(q,basis)) return std::string("quote_ungrounded");
        return std::string();
    };
    if (trim(claim).size()<6) out.reason_code="claim_too_short";
    else if (claim.find("与主题无关")!=std::string::npos) out.reason_code="off_topic_claim";
    else if (video&&video_meta_claim(claim)) out.reason_code="video_meta_claim";
    else if (video&&video_meta_quote(quote)) out.reason_code="video_meta_quote";
    else {
        out.reason_code=failure(quote);
        if (out.reason_code.empty()) { out.ok=true; out.final_quote=quote; }
        else {
            auto alt=find_supporting_sentence(claim,basis);
            if (!alt.empty() && !(video&&video_meta_quote(alt)) && failure(alt).empty()) {
                out.ok=true; out.repaired=true; out.final_quote=alt; out.reason_code.clear();
            }
        }
    }
    std::string ignored; finish(audit,"gate3_claim",url,"",ignored,out.reason_code); return out;
}
double score_candidate_soft(const RankInput& in,const FilterContext& ctx,std::time_t now) {
    if (!now) now=std::time(nullptr);
    auto source=classify_source(in.url,ctx.topic_hint);
    double score=(in.tier==RelevanceTier::Main?10.:0.)+source.tier*4.+(in.targeted_official?8.:0.)+
                 (in.llm_rank>=0?std::max(1.,10.-in.llm_rank*.4):0.);
    auto ts=date_ts(in.published); if (!ts) ts=date_ts(extract_url_date(in.url));
    if (!ts) ts=date_ts(text_date(in.snippet));
    if (ts && ts<=now) { auto age=now-ts; if (age<=3*86400) score+=3.; else if (age<=14*86400) score+=1.5; }
    if (any(in.title+" "+in.snippet,{"tutorial","攻略","教程"}) || source.label.find("聚合")!=std::string::npos) score-=3.;
    return score;
}
} // namespace qq
