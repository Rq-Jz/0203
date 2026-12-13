// src/source_policy.cpp — 来源分级的唯一实现
#include "source_policy.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace qq {

namespace {

std::string lower_ascii(std::string s) {
    for (char& c : s) {
        unsigned char u = (unsigned char)c;
        if (u < 0x80) c = (char)std::tolower(u);
    }
    return s;
}

// starts_with / ends_with 直接用 util.h 的实现，避免和匿名命名空间里的
// 同名函数产生重载歧义。

std::string trim_ascii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> split_nonempty(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool domain_is(const std::string& d, const std::string& base) {
    if (d == base) return true;
    return ends_with(d, "." + base);
}

template <size_t N>
bool in_set(const std::string& d, const char* const (&arr)[N]) {
    for (size_t i = 0; i < N; ++i)
        if (domain_is(d, arr[i])) return true;
    return false;
}

struct LabeledDomain {
    const char* domain;
    const char* label;
};

bool in_labeled(const std::string& d, const LabeledDomain* arr, size_t n, std::string& label) {
    for (size_t i = 0; i < n; ++i) {
        if (domain_is(d, arr[i].domain)) {
            label = arr[i].label;
            return true;
        }
    }
    return false;
}

const char* const kOfficial[] = {
    "openai.com", "anthropic.com", "deepseek.com", "nvidia.com", "amd.com", "intel.com",
    "qualcomm.com", "arm.com", "ibm.com", "oracle.com", "salesforce.com",
    "microsoft.com", "apple.com", "google.com", "meta.com", "github.blog",
    "aws.amazon.com", "aboutamazon.com", "netflix.com", "adobe.com", "figma.com",
    "playstation.com", "xbox.com", "nintendo.com", "steampowered.com",
    "ea.com", "ubisoft.com", "blizzard.com", "bethesda.net", "callofduty.com",
    "activision.com", "riotgames.com", "epicgames.com", "minecraft.net", "roblox.com",
    "valvesoftware.com", "capcom.com", "square-enix.com", "sega.com", "konami.com",
    "bandainamcoent.com", "fromsoftware.jp", "cdprojekt.com", "cyberpunk.net",
    "rockstargames.com",
    "take2games.com", "larian.com", "paradoxinteractive.com", "supergiantgames.com",
    "mihoyo.com", "hoyoverse.com", "hypergryph.com", "kurogame.com",
    "tencent.com", "netease.com", "samsung.com", "sony.com", "canon.com", "nikon.com",
    "siemens.com", "bosch.com", "tesla.com", "byd.com", "xiaomi.com", "huawei.com",
    "oppo.com", "vivo.com", "honor.com", "lenovo.com", "asus.com", "acer.com", "dell.com",
    "hp.com", "logitech.com", "corsair.com", "razer.com", "garmin.com",
    "blog.google", "deepmind.google", "ai.meta.com", "about.fb.com",
    "miyoushe.com"
};

const char* const kInstitutional[] = {
    "arxiv.org", "nature.com", "science.org", "ieee.org", "acm.org",
    "pubmed.ncbi.nlm.nih.gov", "ncbi.nlm.nih.gov", "nih.gov", "who.int", "un.org",
    "europa.eu", "nasa.gov", "noaa.gov", "usgs.gov", "cdc.gov",
    "developer.mozilla.org", "docs.python.org", "kubernetes.io", "w3.org", "ietf.org"
};

const char* const kMajorGeneral[] = {
    "reuters.com", "apnews.com", "bbc.com", "bbc.co.uk", "nytimes.com", "wsj.com",
    "ft.com", "bloomberg.com", "economist.com", "xinhuanet.com", "news.cn",
    "people.com.cn", "cctv.com", "chinanews.com.cn", "thepaper.cn", "caixin.com",
    "yicai.com", "nikkei.com", "asahi.com", "dw.com", "aljazeera.com",
    "theguardian.com", "washingtonpost.com", "cnn.com"
};

const char* const kSocial[] = {
    "zhihu.com", "weibo.com", "x.com", "twitter.com", "reddit.com", "bilibili.com",
    "douyin.com", "toutiao.com", "baijiahao.baidu.com", "medium.com", "substack.com",
    "csdn.net", "juejin.cn", "cnblogs.com", "tieba.baidu.com", "52pojie.cn",
    "v2ex.com", "ngabbs.com", "nga.cn", "news.ycombinator.com", "facebook.com",
    "instagram.com", "youtube.com", "tiktok.com", "threads.net", "linkedin.com",
    "quora.com", "pinterest.com", "mp.weixin.qq.com", "weixin.qq.com",
    "zhuanlan.zhihu.com", "xiaohongshu.com", "douban.com", "jianshu.com"
};

const char* const kLowQuality[] = {
    "apps.apple.com", "play.google.com", "appgallery.huawei.com", "app.mi.com",
    "apkpure.com", "apkmirror.com", "softonic.com", "filehippo.com", "download.cnet.com",
    "pc6.com", "cr173.com", "downza.cn", "xiazai.zol.com.cn", "news.google.com",
    "baike.sogou.com", "baike.so.com", "zhidao.baidu.com", "wenku.baidu.com",
    "jingyan.baidu.com", "huggingface.co", "openrouter.ai", "deepseekmodel.com",
    "datalearner.com", "apxml.com",
    // 小游戏站/盗版下载站/小说百科/影视聚合页不是资讯来源。游戏方向
    // 搜“坏蛋冰淇淋”时，7k7k、4399 的在线玩页面会挤掉真正的报道。
    "7k7k.com", "4399.com", "4399.cn", "doyo.cn", "xxsy.net", "xigua36.com"
};

const LabeledDomain kSpecialists[] = {
    // 游戏
    {"pcgamer.com", "游戏专业媒体"}, {"ign.com", "游戏专业媒体"},
    {"gamespot.com", "游戏专业媒体"}, {"eurogamer.net", "游戏专业媒体"},
    {"rockpapershotgun.com", "游戏专业媒体"}, {"nintendolife.com", "游戏专业媒体"},
    {"videogameschronicle.com", "游戏专业媒体"}, {"polygon.com", "游戏专业媒体"},
    {"gcores.com", "游戏专业媒体"}, {"yystv.cn", "游戏专业媒体"},
    {"chuapp.com", "游戏专业媒体"}, {"gamelook.com.cn", "游戏产业媒体"},
    {"youxituoluo.com", "游戏产业媒体"}, {"youxiputao.com", "游戏产业媒体"},
    {"famitsu.com", "游戏专业媒体"},
    {"4gamer.net", "游戏专业媒体"}, {"gamewatch.impress.co.jp", "游戏专业媒体"},
    // 中文游戏媒体：在游戏主题里保持 3；换到其他主题时自动降为 2。
    {"17173.com", "游戏专业媒体"}, {"gamersky.com", "游戏专业媒体"},
    {"3dmgame.com", "游戏专业媒体"}, {"ali213.net", "游戏专业媒体"},
    {"vgtime.com", "游戏专业媒体"}, {"gameres.com", "游戏产业媒体"},
    {"game.163.com", "游戏专业媒体"}, {"games.qq.com", "游戏专业媒体"},
    {"game.sina.com.cn", "游戏专业媒体"},
    {"gameranx.com", "游戏媒体"}, {"thegamer.com", "游戏媒体"},
    {"screenrant.com", "影视游戏媒体"}, {"dexerto.com", "游戏媒体"},
    // 科技 / 开发
    {"arstechnica.com", "科技专业媒体"}, {"theverge.com", "科技专业媒体"},
    {"wired.com", "科技专业媒体"}, {"technologyreview.com", "科技专业媒体"},
    {"ithome.com", "科技专业媒体"}, {"jiqizhixin.com", "AI 专业媒体"},
    {"qbitai.com", "AI 专业媒体"}, {"infoq.cn", "开发专业媒体"},
    {"solidot.org", "科技专业媒体"}, {"sspai.com", "数字生活媒体"},
    {"ifanr.com", "科技专业媒体"}, {"36kr.com", "商业科技媒体"},
    {"tmtpost.com", "商业科技媒体"}, {"geekpark.net", "科技专业媒体"},
    {"leiphone.com", "科技专业媒体"}, {"pingwest.com", "科技专业媒体"},
    {"oschina.net", "开发专业媒体"}, {"9to5mac.com", "苹果专业媒体"},
    {"androidauthority.com", "安卓专业媒体"}, {"gsmarena.com", "硬件专业媒体"},
    {"macrumors.com", "苹果专业媒体"}, {"appleinsider.com", "苹果专业媒体"},
    {"techcrunch.com", "创投科技媒体"}, {"theinformation.com", "科技专业媒体"},
    {"venturebeat.com", "科技专业媒体"}, {"engadget.com", "科技专业媒体"},
    {"cnbeta.com.tw", "科技资讯聚合"}, {"mydrivers.com", "硬件资讯媒体"},
    // 硬件
    {"anandtech.com", "硬件专业媒体"}, {"tomshardware.com", "硬件专业媒体"},
    {"techpowerup.com", "硬件专业媒体"}, {"expreview.com", "硬件专业媒体"},
    {"notebookcheck.net", "硬件专业媒体"},
    // 安全
    {"krebsonsecurity.com", "安全专业媒体"}, {"bleepingcomputer.com", "安全专业媒体"},
    {"thehackernews.com", "安全专业媒体"}, {"freebuf.com", "安全专业媒体"},
    {"anquanke.com", "安全专业媒体"},
    // 科学
    {"scientificamerican.com", "科学专业媒体"}, {"newscientist.com", "科学专业媒体"},
    {"quantamagazine.org", "科学专业媒体"}, {"phys.org", "科学资讯媒体"},
    {"sciencealert.com", "科学资讯媒体"}
};

struct AliasRule {
    const char* aliases;   // 用 | 分隔
    const char* domain;
};

const AliasRule kAliases[] = {
    {"deepseek|深度求索", "deepseek.com"},
    {"openai|chatgpt|gpt-4|gpt-5|sora", "openai.com"},
    {"anthropic|claude", "anthropic.com"},
    {"nvidia|geforce|cuda|英伟达", "nvidia.com"},
    {"amd|radeon|超威", "amd.com"},
    {"intel|英特尔", "intel.com"},
    {"qualcomm|snapdragon|骁龙|高通", "qualcomm.com"},
    {"microsoft|windows|surface|azure|xbox|微软", "microsoft.com"},
    {"apple|iphone|ipad|mac|macos|ios|vision pro|苹果", "apple.com"},
    {"google|android|pixel|chrome|gemini|谷歌", "google.com"},
    {"meta|facebook|instagram|oculus|quest|脸书", "meta.com"},
    {"github", "github.blog"},
    {"hugging face|huggingface", "huggingface.co"},
    {"nintendo|switch|mario|zelda|pokemon|任天堂|塞尔达|宝可梦", "nintendo.com"},
    {"playstation|ps5|ps4|索尼互动娱乐", "playstation.com"},
    {"steam|valve|蒸汽平台", "steampowered.com"},
    {"call of duty|modern warfare|warzone|activision|使命召唤|动视", "callofduty.com"},
    {"ea|electronic arts|battlefield|fifa|艺电", "ea.com"},
    {"ubisoft|assassin's creed|刺客信条|育碧", "ubisoft.com"},
    {"blizzard|overwatch|warcraft|diablo|暴雪|守望先锋|魔兽|暗黑破坏神", "blizzard.com"},
    {"bethesda|starfield|skyrim|fallout|b社", "bethesda.net"},
    {"riot games|league of legends|valorant|拳头游戏|英雄联盟", "riotgames.com"},
    {"epic games|fortnite|unreal|epic|堡垒之夜", "epicgames.com"},
    {"minecraft|mojang|我的世界", "minecraft.net"},
    {"roblox|罗布乐思", "roblox.com"},
    {"capcom|resident evil|monster hunter|卡普空|生化危机|怪物猎人", "capcom.com"},
    {"square enix|final fantasy|史克威尔|最终幻想", "square-enix.com"},
    {"sega|sonic|世嘉|索尼克", "sega.com"},
    {"konami|科乐美|实况足球", "konami.com"},
    {"bandai namco|tekken|dark souls|elden ring|万代南梦宫|艾尔登法环|铁拳", "bandainamcoent.com"},
    {"fromsoftware|宫崎英高", "fromsoftware.jp"},
    // 《赛博朋克 2077》的公告/更新日志在游戏官网 cyberpunk.net，
    // 公司官网 cdprojekt.com 主要是投资者和发行信息（且多为波兰语）。
    {"cyberpunk 2077|cyberpunk|赛博朋克2077|赛博朋克", "cyberpunk.net"},
    {"cd projekt|cdpr|witcher|巫师", "cdprojekt.com"},
    {"rockstar|gta|red dead|r星|侠盗猎车手", "rockstargames.com"},
    {"take-two", "take2games.com"},
    {"larian|baldur's gate|拉瑞安|博德之门", "larian.com"},
    {"paradox", "paradoxinteractive.com"},
    {"supergiant|hades|超级巨人|哈迪斯", "supergiantgames.com"},
    {"mihoyo|hoyoverse|genshin|honkai|zenless|原神|崩坏|绝区零|米哈游", "mihoyo.com"},
    {"hypergryph|arknights|endfield|明日方舟|终末地|鹰角", "hypergryph.com"},
    {"kuro games|wuthering waves|鸣潮|库洛", "kurogame.com"},
    {"silver palace|silverpalace|白银之城", "silverpalace.cn"},
    {"tencent|腾讯", "tencent.com"},
    {"netease|网易", "netease.com"},
    {"samsung|galaxy|三星", "samsung.com"},
    {"sony|索尼", "sony.com"},
    {"tesla|特斯拉", "tesla.com"},
    {"byd|比亚迪", "byd.com"},
    {"xiaomi|小米", "xiaomi.com"},
    {"huawei|华为", "huawei.com"},
    {"lenovo|联想", "lenovo.com"},
    {"asus|华硕", "asus.com"},
    {"dell|戴尔", "dell.com"},
    {"hp|惠普", "hp.com"},
    {"logitech|罗技", "logitech.com"},
    {"razer|雷蛇", "razer.com"}
};

std::string normalize_phrase(const std::string& s) {
    std::string out;
    bool space = true;
    for (unsigned char c : s) {
        if (c >= 0x80) {
            out += (char)c;
            space = false;
        } else if (std::isalnum(c)) {
            out += (char)std::tolower(c);
            space = false;
        } else if (c == '-' || c == '_' || c == '.' || c == '/' || c == ':' ||
                   c == '\'' || c == ' ' || c == '\t' || c == '|') {
            if (!space && c != '|') {
                out += ' ';
                space = true;
            }
        } else {
            if (!space) {
                out += ' ';
                space = true;
            }
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

static bool has_non_ascii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return true;
    return false;
}

bool phrase_contains(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return false;
    if (needle.size() >= 4 && (unsigned char)needle[0] >= 0x80)
        return hay.find(needle) != std::string::npos;
    std::string h = " " + hay + " ";
    std::string n = " " + needle + " ";
    return h.find(n) != std::string::npos;
}

bool has_digit(const std::string& s) {
    for (unsigned char c : s)
        if (c >= '0' && c <= '9') return true;
    return false;
}

// 从原文中删除命中的品牌别名（ASCII 大小写不敏感，中文按字节精确匹配）。
std::string strip_alias(const std::string& text, const std::string& alias) {
    std::string low_text = lower_ascii(text);
    std::string low_alias = lower_ascii(alias);
    if (low_alias.empty()) return text;
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t p = low_text.find(low_alias, pos);
        if (p == std::string::npos) {
            out += text.substr(pos);
            break;
        }
        size_t end = p + alias.size();
        // 品牌名和型号/版本粘在一起时不能剥：“赛博朋克2077”“Windows11”
        // 剥完只剩“2077”“11”，官网查询会失去主体。只有后面跟分隔符
        // （空格/标点/汉字）才认为品牌名是独立的一段。
        bool glued = end < text.size() && (unsigned char)text[end] < 0x80 &&
                     (std::isalnum((unsigned char)text[end]) || text[end] == '_');
        out += text.substr(pos, p - pos);
        if (glued) {
            out += text.substr(p, alias.size());
        }
        pos = end;
    }
    return out;
}

// 去掉查询词两端的空白和标点；不改变中间的事件词。
std::string trim_query_edges(std::string s) {
    static const char* marks[] = {
        " ", "\t", "\r", "\n", "：", ":", "，", ",", "。", "、", "|", "/", "\\",
        "-", "—", "_", "《", "》", "“", "”", "\"", "'", "(", ")", "[", "]",
        "【", "】", "?", "？", "!", "！", "·"
    };
    bool changed = true;
    while (changed && !s.empty()) {
        changed = false;
        for (const char* m : marks) {
            std::string mark = m;
            if (!mark.empty() && s.compare(0, mark.size(), mark) == 0) {
                s.erase(0, mark.size());
                changed = true;
            }
            if (!mark.empty() && s.size() >= mark.size() &&
                s.compare(s.size() - mark.size(), mark.size(), mark) == 0) {
                s.erase(s.size() - mark.size());
                changed = true;
            }
        }
    }
    return s;
}

std::vector<std::string> domain_labels(const std::string& d) {
    std::vector<std::string> out;
    for (auto& p : split_nonempty(d, '.'))
        if (!p.empty() && p != "www") out.push_back(p);
    return out;
}

// 实体与域名标签的精确匹配，不使用子串（避免 “art” 命中 walmart）。
bool label_matches_entities(const std::string& d, const std::vector<std::string>& entities) {
    auto labels = domain_labels(d);
    std::set<std::string> label_set(labels.begin(), labels.end());
    for (auto& raw : entities) {
        std::string e = normalize_phrase(raw);
        if (e.size() < 4) continue;
        std::string compact;
        for (unsigned char c : e)
            if (std::isalnum(c)) compact += (char)c;
        if (compact.size() >= 4 && label_set.count(compact)) return true;
        // 多词实体只取最后一个词做品牌名：nintendo switch -> switch
        auto words = split_nonempty(e, ' ');
        if (!words.empty() && words.back().size() >= 4 && label_set.count(words.back()))
            return true;
    }
    return false;
}

std::vector<std::string> alias_domains_for(const std::vector<std::string>& entities) {
    std::set<std::string> out;
    for (auto& raw : entities) {
        std::string e = normalize_phrase(raw);
        if (e.empty()) continue;
        for (auto& rule : kAliases) {
            for (auto& alias_raw : split_nonempty(rule.aliases, '|')) {
                std::string alias = normalize_phrase(alias_raw);
                if (alias.empty()) continue;
                if (phrase_contains(e, alias)) {
                    out.insert(rule.domain);
                    break;
                }
            }
        }
    }
    return std::vector<std::string>(out.begin(), out.end());
}

} // namespace

std::string source_domain(const std::string& url) {
    size_t p = url.find("://");
    size_t start = p == std::string::npos ? 0 : p + 3;
    size_t end = url.find_first_of("/?#", start);
    std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    if (!host.empty() && host.front() == '[') {
        size_t close = host.find(']');
        if (close != std::string::npos) host = host.substr(0, close + 1);
    } else {
        size_t colon = host.find(':');
        if (colon != std::string::npos) host = host.substr(0, colon);
    }
    host = lower_ascii(host);
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (starts_with(host, "www.")) host = host.substr(4);
    return host;
}

std::string source_path(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    size_t slash = url.find('/', p + 3);
    if (slash == std::string::npos) return "/";
    size_t q = url.find_first_of("?#", slash);
    return q == std::string::npos ? url.substr(slash) : url.substr(slash, q - slash);
}

namespace {

// 主题领域。单一领域权威只在对应领域里算权威：
// 游戏主题里的综合媒体/政府站/开发文档不能和游戏专业媒体同权。
enum TopicSector {
    SEC_GAME = 1 << 0,
    SEC_AI = 1 << 1,
    SEC_HARDWARE = 1 << 2,
    SEC_SECURITY = 1 << 3,
    SEC_SCIENCE = 1 << 4,
    SEC_POLICY = 1 << 5,
    SEC_BUSINESS = 1 << 6,
    SEC_SOFTWARE = 1 << 7
};

// 按词边界匹配：英文短词（ai）不能命中 air/said，中文仍按子串。
bool has_term(const std::string& norm, const std::string& term) {
    if (term.empty()) return false;
    bool ascii = true;
    for (unsigned char c : term)
        if (c >= 0x80) { ascii = false; break; }
    if (!ascii) return norm.find(term) != std::string::npos;
    size_t pos = 0;
    while ((pos = norm.find(term, pos)) != std::string::npos) {
        bool left = pos == 0 || !std::isalnum((unsigned char)norm[pos - 1]);
        size_t end = pos + term.size();
        bool right = end >= norm.size() || !std::isalnum((unsigned char)norm[end]);
        if (left && right) return true;
        pos++;
    }
    return false;
}

int topic_sectors(const std::string& text) {
    if (trim_ascii(text).empty()) return 0;
    std::string norm = normalize_phrase(text);
    struct Keyword { const char* word; int sector; };
    static const Keyword map[] = {
        {"游戏", SEC_GAME}, {"二游", SEC_GAME}, {"手游", SEC_GAME}, {"端游", SEC_GAME},
        {"主机", SEC_GAME}, {"电竞", SEC_GAME}, {"玩家", SEC_GAME}, {"game", SEC_GAME},
        {"gaming", SEC_GAME}, {"rpg", SEC_GAME}, {"dlc", SEC_GAME}, {"steam", SEC_GAME},
        {"新作", SEC_GAME}, {"发售", SEC_GAME}, {"公测", SEC_GAME}, {"内测", SEC_GAME},
        {"干员", SEC_GAME}, {"联动活动", SEC_GAME}, {"版本更新", SEC_GAME},
        {"nintendo", SEC_GAME}, {"switch", SEC_GAME}, {"playstation", SEC_GAME},
        {"ps5", SEC_GAME}, {"ps4", SEC_GAME}, {"xbox", SEC_GAME},
        {"任天堂", SEC_GAME}, {"米哈游", SEC_GAME}, {"明日方舟", SEC_GAME},
        {"绝区零", SEC_GAME}, {"原神", SEC_GAME}, {"崩坏", SEC_GAME}, {"鸣潮", SEC_GAME},
        {"终末地", SEC_GAME}, {"星穹铁道", SEC_GAME},
        {"ai", SEC_AI}, {"人工智能", SEC_AI}, {"大模型", SEC_AI}, {"大语言模型", SEC_AI},
        {"生成式", SEC_AI}, {"llm", SEC_AI}, {"深度学习", SEC_AI}, {"神经网络", SEC_AI},
        {"openai", SEC_AI}, {"chatgpt", SEC_AI}, {"claude", SEC_AI}, {"gemini", SEC_AI},
        {"deepseek", SEC_AI}, {"通义", SEC_AI}, {"文心", SEC_AI}, {"豆包", SEC_AI},
        {"芯片", SEC_HARDWARE}, {"硬件", SEC_HARDWARE}, {"显卡", SEC_HARDWARE},
        {"半导体", SEC_HARDWARE}, {"处理器", SEC_HARDWARE}, {"内存", SEC_HARDWARE},
        {"主板", SEC_HARDWARE}, {"服务器", SEC_HARDWARE}, {"gpu", SEC_HARDWARE},
        {"cpu", SEC_HARDWARE}, {"nvidia", SEC_HARDWARE}, {"英伟达", SEC_HARDWARE},
        {"amd", SEC_HARDWARE}, {"intel", SEC_HARDWARE}, {"英特尔", SEC_HARDWARE},
        {"高通", SEC_HARDWARE}, {"骁龙", SEC_HARDWARE}, {"iphone", SEC_HARDWARE},
        {"华为", SEC_HARDWARE}, {"小米", SEC_HARDWARE}, {"三星", SEC_HARDWARE},
        {"台积电", SEC_HARDWARE},
        {"安全", SEC_SECURITY}, {"漏洞", SEC_SECURITY}, {"攻击", SEC_SECURITY},
        {"勒索", SEC_SECURITY}, {"黑客", SEC_SECURITY}, {"隐私", SEC_SECURITY},
        {"加密", SEC_SECURITY}, {"malware", SEC_SECURITY}, {"ransomware", SEC_SECURITY},
        {"cve", SEC_SECURITY}, {"security", SEC_SECURITY}, {"exploit", SEC_SECURITY},
        {"科学", SEC_SCIENCE}, {"研究", SEC_SCIENCE}, {"论文", SEC_SCIENCE},
        {"诺贝尔", SEC_SCIENCE}, {"物理", SEC_SCIENCE}, {"化学", SEC_SCIENCE},
        {"生物", SEC_SCIENCE}, {"医学", SEC_SCIENCE}, {"天文", SEC_SCIENCE},
        {"气候", SEC_SCIENCE}, {"science", SEC_SCIENCE}, {"research", SEC_SCIENCE},
        {"paper", SEC_SCIENCE}, {"nature", SEC_SCIENCE}, {"arxiv", SEC_SCIENCE},
        {"政策", SEC_POLICY}, {"监管", SEC_POLICY}, {"政府", SEC_POLICY},
        {"国务院", SEC_POLICY}, {"部委", SEC_POLICY}, {"法规", SEC_POLICY},
        {"法律", SEC_POLICY}, {"央行", SEC_POLICY}, {"关税", SEC_POLICY},
        {"补贴", SEC_POLICY}, {"选举", SEC_POLICY}, {"policy", SEC_POLICY},
        {"regulation", SEC_POLICY}, {"government", SEC_POLICY}, {"sanction", SEC_POLICY},
        {"财报", SEC_BUSINESS}, {"收购", SEC_BUSINESS}, {"融资", SEC_BUSINESS},
        {"营收", SEC_BUSINESS}, {"利润", SEC_BUSINESS}, {"股价", SEC_BUSINESS},
        {"公司", SEC_BUSINESS}, {"商业", SEC_BUSINESS}, {"市场", SEC_BUSINESS},
        {"ipo", SEC_BUSINESS}, {"earnings", SEC_BUSINESS}, {"acquisition", SEC_BUSINESS},
        {"revenue", SEC_BUSINESS}, {"merger", SEC_BUSINESS},
        {"软件", SEC_SOFTWARE}, {"开发", SEC_SOFTWARE}, {"编程", SEC_SOFTWARE},
        {"代码", SEC_SOFTWARE}, {"开源", SEC_SOFTWARE}, {"框架", SEC_SOFTWARE},
        {"数据库", SEC_SOFTWARE}, {"操作系统", SEC_SOFTWARE}, {"程序员", SEC_SOFTWARE},
        {"software", SEC_SOFTWARE}, {"developer", SEC_SOFTWARE}, {"api", SEC_SOFTWARE},
        {"sdk", SEC_SOFTWARE}, {"github", SEC_SOFTWARE}, {"linux", SEC_SOFTWARE},
        {"windows", SEC_SOFTWARE}
    };
    int tags = 0;
    for (auto& k : map)
        if (has_term(norm, k.word)) tags |= k.sector;
    return tags;
}

// 主领域只取一个：方向简介里出现“公司/市场”不应把游戏方向变成商业方向。
int primary_sector(int tags) {
    static const int order[] = { SEC_GAME, SEC_AI, SEC_SECURITY, SEC_SCIENCE,
                                 SEC_HARDWARE, SEC_SOFTWARE, SEC_POLICY, SEC_BUSINESS };
    for (int s : order)
        if (tags & s) return s;
    return 0;
}

int specialist_sectors(const std::string& label) {
    int tags = 0;
    if (label.find("游戏") != std::string::npos) tags |= SEC_GAME;
    if (label.find("AI") != std::string::npos) tags |= SEC_AI;
    if (label.find("硬件") != std::string::npos) tags |= SEC_HARDWARE;
    if (label.find("安全") != std::string::npos) tags |= SEC_SECURITY;
    if (label.find("科学") != std::string::npos) tags |= SEC_SCIENCE;
    if (label.find("开发") != std::string::npos) tags |= SEC_SOFTWARE;
    if (label.find("苹果") != std::string::npos || label.find("安卓") != std::string::npos)
        tags |= SEC_HARDWARE | SEC_SOFTWARE;
    if (label.find("科技") != std::string::npos || label.find("数字") != std::string::npos)
        tags |= SEC_AI | SEC_HARDWARE | SEC_SOFTWARE;
    if (label.find("商业") != std::string::npos) tags |= SEC_BUSINESS;
    return tags;
}

bool text_mentions_alias(const std::string& norm) {
    for (auto& rule : kAliases) {
        for (auto& alias_raw : split_nonempty(rule.aliases, '|')) {
            std::string alias = normalize_phrase(alias_raw);
            if (!alias.empty() && phrase_contains(norm, alias)) return true;
        }
    }
    return false;
}

bool domain_mentions_alias(const std::string& d, const std::string& norm) {
    for (auto& rule : kAliases) {
        if (!domain_is(d, rule.domain)) continue;
        for (auto& alias_raw : split_nonempty(rule.aliases, '|')) {
            std::string alias = normalize_phrase(alias_raw);
            if (!alias.empty() && phrase_contains(norm, alias)) return true;
        }
    }
    return false;
}

} // namespace

bool domain_matches_text(const std::string& domain, const std::string& text) {
    std::string d = lower_ascii(domain);
    if (starts_with(d, "www.")) d = d.substr(4);
    return domain_mentions_alias(d, normalize_phrase(text));
}

SourceProfile classify_source(const std::string& url, const std::string& topic_hint) {
    SourceProfile p;
    std::string d = source_domain(url);
    std::string path = lower_ascii(source_path(url));
    if (d.empty()) {
        p.label = "未知来源";
        return p;
    }

    // 视频平台单独标注：它仍然是辅助来源，但报告需要明确写出“视频说法”。
    if ((domain_is(d, "bilibili.com") && path.find("/video/") != std::string::npos) ||
        (domain_is(d, "douyin.com") &&
         (starts_with(path, "/video/") || starts_with(path, "/shipin/") ||
          starts_with(path, "/note/"))) ||
        domain_is(d, "iesdouyin.com") || d == "b23.tv") {
        p.tier = 1;
        p.social = true;
        p.label = "视频平台";
        return p;
    }

    // 社区、自媒体：可以收，但只作为辅助，不能单独撑起“多源印证”。
    if (in_set(d, kSocial)) {
        p.tier = 1;
        p.social = true;
        p.label = "社区/自媒体";
        return p;
    }

    // 应用商店、下载站、百科、模型目录不是“文章来源”。
    if (in_set(d, kLowQuality)) {
        if (domain_is(d, "huggingface.co") &&
            (starts_with(path, "/blog") || starts_with(path, "/papers"))) {
            p.tier = 5;
            p.first_party = true;
            p.label = "官方/一手";
            return p;
        }
        if (domain_is(d, "openrouter.ai") && path.find("/models") == std::string::npos) {
            p.tier = 2;
            p.label = "平台页面";
            return p;
        }
        p.tier = 0;
        p.low_quality = true;
        p.label = "非文章来源";
        return p;
    }

    // 主题领域决定“单一领域权威”是否成立：综合媒体、政府/高校在游戏主题里
    // 不是权威来源，只能算一般来源；在科技/政策主题里仍按权威处理。
    int sectors = topic_sectors(topic_hint);
    int primary = primary_sector(sectors);

    if (ends_with(d, ".gov") || ends_with(d, ".gov.cn") ||
        ends_with(d, ".edu") || ends_with(d, ".edu.cn") || in_set(d, kInstitutional)) {
        p.tier = primary == SEC_GAME ? 2 : 4;
        p.label = primary == SEC_GAME ? "综合机构" : "机构/权威";
        return p;
    }

    if (in_set(d, kMajorGeneral)) {
        p.tier = primary == SEC_GAME ? 2 : 4;
        p.label = primary == SEC_GAME ? "综合媒体" : "权威媒体";
        return p;
    }

    // 游戏平台商店的新闻页算官方；商品页/商店页不是文章来源。
    if (domain_is(d, "steampowered.com")) {
        if (path.find("/news") != std::string::npos) {
            p.tier = 5;
            p.first_party = true;
            p.label = "官方/一手";
            return p;
        }
        if (path.find("/app/") != std::string::npos || starts_with(path, "/store") ||
            path.find("/sub/") != std::string::npos) {
            p.tier = 0;
            p.low_quality = true;
            p.label = "商店页面";
            return p;
        }
        p.tier = 2;
        p.label = "平台页面";
        return p;
    }
    if (domain_is(d, "epicgames.com") && path.find("/news") == std::string::npos) {
        p.tier = 2;
        p.label = "平台页面";
        return p;
    }

    // 官网里的商品/商店/产品详情页不是公告或报道：Nintendo 的 store 页面
    // 和 Steam 商品页一样，不能因为域名是官网就被当成本事件的一手来源。
    bool store_path =
        starts_with(path, "/store") || path.find("/store/") != std::string::npos ||
        starts_with(path, "/shop") || path.find("/shop/") != std::string::npos ||
        starts_with(path, "/products/") || path.find("/products/") != std::string::npos ||
        starts_with(path, "/product/") || path.find("/product/") != std::string::npos;
    if (store_path) {
        p.tier = 0;
        p.low_quality = true;
        p.label = "商店页面";
        return p;
    }

    if (in_set(d, kOfficial)) {
        bool official_community = domain_is(d, "miyoushe.com");
        std::string norm_topic = normalize_phrase(topic_hint);
        bool named_brand = text_mentions_alias(norm_topic);
        if (sectors == 0 || domain_mentions_alias(d, norm_topic)) {
            // 主题信息不足时仍按官网处理；主题点名了这家品牌时就是“这件事的官网”。
            p.tier = 5;
            p.first_party = true;
            p.label = official_community ? "官方社区" : "官方/一手";
        } else if (named_brand) {
            // 主题点名的是别家品牌：仍是官方材料，但不是“这件事的官方”。
            p.tier = 4;
            p.label = official_community ? "官方社区（非本主题）" : "官方（非本主题）";
        } else {
            p.tier = 3;
            p.label = "官方（其他领域）";
        }
        return p;
    }

    std::string spec_label;
    if (in_labeled(d, kSpecialists, sizeof(kSpecialists) / sizeof(kSpecialists[0]), spec_label)) {
        // 聚合站没有自己的采编，不能和单一领域专业媒体同权。
        bool aggregator = spec_label.find("聚合") != std::string::npos;
        int spec = specialist_sectors(spec_label);
        if (!aggregator && (primary == 0 || (spec & primary))) {
            p.tier = 3;
            p.label = spec_label;
        } else {
            p.tier = 2;
            p.label = aggregator ? "资讯聚合" : "综合媒体";
        }
        return p;
    }

    if (d == "wikipedia.org" || ends_with(d, ".wikipedia.org") || d == "baike.baidu.com") {
        p.tier = 2;
        p.label = "百科";
        return p;
    }

    p.tier = 2;
    p.label = "一般来源";
    return p;
}

int source_tier(const std::string& url, const std::string& topic_hint) {
    return classify_source(url, topic_hint).tier;
}

const char* source_tier_label(int tier) {
    switch (tier) {
        case 5: return "官方/一手";
        case 4: return "机构/权威";
        case 3: return "专业媒体";
        case 2: return "一般来源";
        case 1: return "社区/自媒体";
        default: return "非文章来源";
    }
}

bool source_is_auxiliary(int tier) {
    return tier <= 2;
}

namespace {

// 剥掉品牌名后，原位置常留下连续标点：“PSA: Call of Duty: Modern Warfare”
// 会变成“PSA:  : Modern Warfare”。搜索词里保留这些符号既占长度又干扰分词，
// 这里合并连续标点并去掉标点之间的空格。
std::string tidy_query_fragment(const std::string& s) {
    static const char* marks[] = {
        "：", ":", "，", ",", "。", "、", "|", "/", "\\", "-", "—", "_",
        "《", "》", "“", "”", "\"", "'", "(", ")", "[", "]", "【", "】",
        "?", "？", "!", "！", "·"
    };
    std::string out;
    bool pending_space = false;
    for (size_t i = 0; i < s.size(); ) {
        unsigned char c = (unsigned char)s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            pending_space = !out.empty();
            ++i;
            continue;
        }
        const char* hit = nullptr;
        for (const char* m : marks) {
            std::string mark = m;
            if (s.compare(i, mark.size(), mark) == 0) { hit = m; break; }
        }
        if (hit) {
            std::string mark = hit;
            // 只合并同一个符号的重复；“《…》”这类成对标点要保留。
            bool repeated = out.size() >= mark.size() &&
                out.compare(out.size() - mark.size(), mark.size(), mark) == 0;
            if (!repeated) out += mark;
            pending_space = false;
            i += mark.size();
            continue;
        }
        if (pending_space && !out.empty()) out += ' ';
        pending_space = false;
        out += s[i];
        ++i;
    }
    return out;
}

// 同一段文字可能同时命中多个品牌（例如“Call of Duty on Switch”同时命中动视和任天堂）。
// 主语是句子里最先点名、且不是对比对象的那个品牌。“Xbox：目标2030年超越索尼和
// 任天堂”里最长别名是 Nintendo，但 Xbox 才是这件事的主体；只按长度会拼出
// site:nintendo.com Xbox。对比对象（“超越任天堂”）排到最后。
bool best_alias_in_text(const std::string& text, const AliasRule*& out_rule, std::string& out_alias) {
    std::string norm = normalize_phrase(text);
    if (norm.empty()) return false;
    std::string low = lower_ascii(text);
    bool found = false;
    size_t best_rank = std::string::npos;
    size_t best_len = 0;
    for (auto& rule : kAliases) {
        for (auto& alias_raw : split_nonempty(rule.aliases, '|')) {
            std::string alias = normalize_phrase(alias_raw);
            if (alias.empty() || !phrase_contains(norm, alias)) continue;
            size_t p = low.find(lower_ascii(alias_raw));
            if (p == std::string::npos) p = low.find(lower_ascii(alias));
            size_t rank = p == std::string::npos ? low.size() : p;
            if (p != std::string::npos && mention_is_comparison(text, p))
                rank += low.size() + 1000;
            if (!found || rank < best_rank ||
                (rank == best_rank && alias.size() > best_len)) {
                found = true;
                best_rank = rank;
                best_len = alias.size();
                out_rule = &rule;
                out_alias = alias_raw;
            }
        }
    }
    return found;
}

} // namespace

bool mention_is_comparison(const std::string& text, size_t pos) {
    if (pos == 0 || pos > text.size()) return false;
    std::string low = lower_ascii(text);
    // 跳过品牌名前面紧贴的书名号/引号/括号，只回看同一分句里的文字。
    size_t b = pos;
    for (;;) {
        while (b > 0 && (unsigned char)low[b - 1] == ' ') b--;
        bool moved = false;
        for (const char* ch : { "《", "“", "「", "（", "(", "\"" }) {
            std::string s = ch;
            if (b >= s.size() && low.compare(b - s.size(), s.size(), s) == 0) {
                b -= s.size();
                moved = true;
                break;
            }
        }
        if (!moved) break;
    }
    size_t from = b > 32 ? b - 32 : 0;
    std::string pre = low.substr(from, b - from);
    size_t cut = 0;
    for (const char* mark : { "，", "。", "；", "！", "？", "：", "、",
                              ",", ".", "!", "?", ";", ":" }) {
        size_t p = pre.rfind(mark);
        if (p != std::string::npos) cut = std::max(cut, p + std::strlen(mark));
    }
    pre = pre.substr(cut);
    static const char* cmp[] = { "超", "比", "不如", "媲美", "看齐", "碾压",
                                 "仅次于", "超越", "vs", "than", "beat", "like" };
    for (const char* m : cmp)
        if (pre.find(m) != std::string::npos) return true;
    return false;
}

bool first_brand_is_comparison(const std::string& text) {
    std::string low = lower_ascii(text);
    size_t best = std::string::npos;
    for (auto& rule : kAliases) {
        for (auto& alias_raw : split_nonempty(rule.aliases, '|')) {
            std::string a = lower_ascii(alias_raw);
            if (a.size() < 2) continue;
            size_t p = low.find(a);
            if (p != std::string::npos && p < best) best = p;
        }
    }
    if (best == std::string::npos) return false;
    return mention_is_comparison(text, best);
}

std::string first_party_domain_for_text(const std::string& text) {
    // “均分超《原神》：《影之刃零》…”里原神只是对比对象，不能拿
    // mihoyo.com 当本轮事件的官网。
    if (first_brand_is_comparison(text)) return "";
    const AliasRule* rule = nullptr;
    std::string alias;
    return best_alias_in_text(text, rule, alias) ? rule->domain : "";
}

std::string official_site_query_for_text(const std::string& text) {
    if (first_brand_is_comparison(text)) return "";
    const AliasRule* rule = nullptr;
    std::string alias;
    if (!best_alias_in_text(text, rule, alias)) return "";
    // 去掉的是网站品牌名（规则里的第一个命中别名），保留作品名/事件词。
    // 例如 “Call of Duty: Modern Warfare on Switch” 只去掉 Call of Duty，
    // 官网才能按 Modern Warfare 搜到这一作的公告。
    std::string norm = normalize_phrase(text);
    std::string strip = alias;
    for (auto& alias_raw : split_nonempty(rule->aliases, '|')) {
        std::string a = normalize_phrase(alias_raw);
        if (!a.empty() && phrase_contains(norm, a)) { strip = alias_raw; break; }
    }
    std::string rest = tidy_query_fragment(trim_query_edges(strip_alias(text, strip)));
    // “来看看《赛博朋克 2077》”这类标题：书名号里的作品名才是官网检索词，
    // 标题前缀（来看看/盘点/关于）和残余标点会把 site: 查询稀释成 0 结果。
    auto quoted_inner = [&](const char* open, const char* close) -> std::string {
        size_t a = text.find(open);
        if (a == std::string::npos) return "";
        size_t b = text.find(close, a + strlen(open));
        if (b == std::string::npos || b <= a + strlen(open)) return "";
        return trim_query_edges(text.substr(a + strlen(open), b - a - strlen(open)));
    };
    std::string quoted = quoted_inner("《", "》");
    if (quoted.empty()) quoted = quoted_inner("“", "”");
    if (quoted.empty()) quoted = quoted_inner("「", "」");
    // 只收“书名号里就是品牌/作品名”的情况；标题里其他引号（“太离谱了”）
    // 不能顶掉真正的检索主体。
    if (!quoted.empty() &&
        phrase_contains(normalize_phrase(quoted), normalize_phrase(alias))) {
        // 官网检索词用书名号里的完整作品名，再加一个版本号（如 2.5）。
        // 整句角度（“2.5版本更新内容与玩家反馈”）塞进 site: 会被稀释成 0 结果。
        std::string subject = tidy_query_fragment(trim_query_edges(quoted));
        std::string extra;
        int added = 0;
        for (size_t i = 0; i < rest.size() && added < 2;) {
            if (!std::isdigit((unsigned char)rest[i])) { i++; continue; }
            size_t j = i;
            int dots = 0;
            while (j < rest.size()) {
                unsigned char d = (unsigned char)rest[j];
                if (std::isdigit(d)) { j++; continue; }
                if (d == '.' && dots == 0 && j + 1 < rest.size() &&
                    std::isdigit((unsigned char)rest[j + 1])) {
                    dots++;
                    j++;
                    continue;
                }
                break;
            }
            std::string num = rest.substr(i, j - i);
            bool year_like = num.size() == 4 && dots == 0;
            if (num.size() >= 2 && !year_like &&
                subject.find(num) == std::string::npos) {
                extra += " " + num;
                added++;
            }
            i = std::max(j, i + 1);
        }
        rest = subject + extra;
    } else if (has_non_ascii(text) && !has_non_ascii(rest)) {
        // 剥掉品牌名后中文全没了，说明品牌是唯一的中文主体（“赛博朋克 2077”
        // 会只剩“2077”）；这种查询必须保留原词。
        rest = tidy_query_fragment(trim_query_edges(text));
    }
    // 剥掉品牌名后只剩一两个字符/单个短词时，查询会失去意义，宁可保留原词。
    int cjk = 0, word = 0, best_word = 0;
    for (unsigned char c : rest) {
        // 只数 UTF-8 首字节，一个汉字算一个字；按字节数会把“更新”
        // 当成 6 个字符，短查询的兜底判断永远不触发。
        if (c >= 0xC0) cjk++;
        else if (c < 0x80) {
            if (std::isalnum(c)) word++;
            else { best_word = std::max(best_word, word); word = 0; }
        }
    }
    best_word = std::max(best_word, word);
    if (cjk < 6 && best_word < 3) rest = tidy_query_fragment(trim_query_edges(text));
    // 观点/分析的尾巴不是官网会写的词：“库洛投资AI公司的影响” 在
    // site:kurogame.com 上只会拼出 0 条。只去掉结尾的评论性短语，
    // 前面仍需保留具体事件词。
    static const char* opinion_tails[] = {
        "的影响", "影响", "的分析", "分析", "的解读", "解读", "的前景", "前景",
        "的展望", "展望", "的观察", "观察", "意味着什么", "怎么看"
    };
    for (const char* tail : opinion_tails) {
        std::string t(tail);
        if (rest.size() > t.size() + 6 &&
            rest.compare(rest.size() - t.size(), t.size(), t) == 0) {
            rest = tidy_query_fragment(trim_query_edges(rest.substr(0, rest.size() - t.size())));
            break;
        }
    }
    for (const char* lead : { "如何看待", "怎么看待", "聊聊", "谈谈", "浅谈" }) {
        std::string l(lead);
        if (rest.size() > l.size() + 4 && rest.compare(0, l.size(), l) == 0)
            rest = tidy_query_fragment(trim_query_edges(rest.substr(l.size())));
    }
    std::string q = std::string("site:") + rule->domain;
    if (!rest.empty()) q += " " + rest;
    return utf8_scrub(q);
}

bool text_is_brand_only(const std::string& text) {
    std::string c = trim_ascii(text);
    if (c.empty()) return false;
    // “均分超原神”里的品牌只是对比对象，不是这件事的主语。
    if (first_brand_is_comparison(c)) return false;
    // “崩坏 3”“原神 5.0”里的数字是作品名的一部分，不是事件。不能因为
    // 见到数字就当成有事件约束，否则“崩坏 3 官方公告/发售日期”会照发，
    // 召回官网首页、旧攻略和账号交易页。
    std::istringstream iss(c);
    std::string tok;
    std::vector<std::string> tokens;
    while (iss >> tok) {
        bool number = true;
        for (unsigned char ch : tok)
            if (!std::isdigit(ch) && ch != '.') { number = false; break; }
        if (number) continue;
        tokens.push_back(tok);
    }
    if (tokens.empty() || tokens.size() > 3) return false;
    // 整个短语直接对应一个官网域名：原神 / 米哈游 / Genshin Impact。
    if (!first_party_domain_for_entities({ c }).empty()) return true;
    // 单个词自带版本号（“崩坏3”“Genshin5.0”）：去掉尾部的数字/点再对官网。
    auto trim_version = [](const std::string& s) {
        size_t b = s.size();
        while (b > 0 && (std::isdigit((unsigned char)s[b - 1]) || s[b - 1] == '.')) b--;
        return s.substr(0, b);
    };
    // 多个词硬拼的核心（“duo 原神”）：每个词都得是短专名，且至少一个
    // 能对上官网，才算“只有品牌”。带事件动词的长词（“均分超原神”）不算。
    bool any_domain = false;
    for (auto& t : tokens) {
        if (!first_party_domain_for_entities({ t }).empty()) {
            any_domain = true;
            continue;
        }
        std::string base = trim_version(t);
        if (base.size() >= 3 && base != t &&
            !first_party_domain_for_entities({ base }).empty()) {
            any_domain = true;
            continue;
        }
        // 一个汉字 3 字节；超过 12 字节通常是“新版本上线”这类事件短语。
        if (t.size() > 12) return false;
    }
    return any_domain;
}

std::string first_party_domain_for_entities(const std::vector<std::string>& entities) {
    auto domains = alias_domains_for(entities);
    if (!domains.empty()) return domains.front();
    // 实体本身就是品牌名时，允许“品牌名.com”作为官网候选。
    for (auto& raw : entities) {
        std::string e = normalize_phrase(raw);
        std::string compact;
        for (unsigned char c : e)
            if (std::isalnum(c)) compact += (char)c;
        if (compact.size() < 4 || compact.size() > 24) continue;
        static const std::set<std::string> skip = {
            "game", "games", "news", "update", "review", "window", "windows",
            "switch", "steam", "apple", "meta", "sony", "intel", "nvidia"
        };
        if (skip.count(compact)) continue;
        std::string candidate = compact + ".com";
        if (in_set(candidate, kOfficial)) return candidate;
    }
    return "";
}

bool domain_matches_entities(const std::string& domain, const std::vector<std::string>& entities) {
    std::string d = lower_ascii(domain);
    if (starts_with(d, "www.")) d = d.substr(4);
    if (label_matches_entities(d, entities)) return true;
    for (auto& base : alias_domains_for(entities)) {
        if (domain_is(d, base)) return true;
    }
    return false;
}

std::string official_site_query(const std::vector<std::string>& entities, const std::string& terms) {
    std::string domain = first_party_domain_for_entities(entities);
    if (domain.empty()) return "";
    std::string q = "site:" + domain;
    std::string t = trim_ascii(terms);
    if (!t.empty()) q += " " + t;
    return q;
}

} // namespace qq
