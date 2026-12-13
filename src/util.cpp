// src/util.cpp — 通用工具实现
#include "util.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <algorithm>
#include <cstdint>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

namespace qq {

// ================= 字符串 =================
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string to_lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
bool ends_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}
std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}
std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) { if (i) out += sep; out += v[i]; }
    return out;
}

// ================= 编码 =================
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// ================= 哈希 / 时间 =================
std::string fnv1a_hex(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    char buf[24];
    snprintf(buf, sizeof(buf), "%016llx", h);
    return buf;
}

static long long days_from_civil(long long y, unsigned m, unsigned d) {
    y -= (m <= 2);
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097LL + (long long)doe - 719468LL;
}
static long long make_epoch(int Y, int M, int D, int h, int mi, int s, int off_sec) {
    if (M < 1 || M > 12 || D < 1 || D > 31) return 0;
    return days_from_civil(Y, M, D) * 86400LL + h * 3600 + mi * 60 + s - off_sec;
}
static int month_idx3(const std::string& m3) {
    static const char* ms[] = { "jan","feb","mar","apr","may","jun","jul","aug","sep","oct","nov","dec" };
    for (int i = 0; i < 12; ++i) if (m3.rfind(ms[i], 0) == 0) return i + 1;
    return 0;
}
static int tz_offset_sec(const std::string& t) {
    if (t.empty()) return 8 * 3600; // 缺省按北京时间
    std::string u = to_lower(t);
    if (u == "z" || u == "ut" || u == "utc" || u == "gmt") return 0;
    if (u[0] == '+' || u[0] == '-') {
        std::string digits;
        for (size_t i = 1; i < u.size(); ++i) if (isdigit((unsigned char)u[i])) digits += u[i];
        int v = atoi(digits.c_str());
        int hh, mm;
        if (digits.size() <= 2) { hh = v; mm = 0; }
        else { hh = v / 100; mm = v % 100; }
        int off = hh * 3600 + mm * 60;
        return (u[0] == '-') ? -off : off;
    }
    return 8 * 3600;
}
long long parse_feed_date(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty()) return 0;
    size_t comma = s.find(',');
    if (comma != std::string::npos && comma <= 4) s = trim(s.substr(comma + 1));
    // ISO 形式：yyyy-mm-dd[T ]hh:mm[:ss][.ms][Z|+08:00]
    if (s.size() >= 10 && isdigit((unsigned char)s[0]) && s[4] == '-' && s[7] == '-') {
        int Y = atoi(s.substr(0, 4).c_str());
        int M = atoi(s.substr(5, 2).c_str());
        int D = atoi(s.substr(8, 2).c_str());
        int h = 0, mi = 0, sec = 0, off = 8 * 3600;
        if (s.size() > 10 && (s[10] == 'T' || s[10] == ' ')) {
            std::string rest = s.substr(11);
            if (rest.size() >= 5) { h = atoi(rest.substr(0, 2).c_str()); mi = atoi(rest.substr(3, 2).c_str()); }
            if (rest.size() >= 8) sec = atoi(rest.substr(6, 2).c_str());
            size_t p = rest.find_first_of("+-Zz", 8);
            if (p != std::string::npos) {
                std::string tz = rest.substr(p);
                if (!tz.empty() && (tz[0] == 'Z' || tz[0] == 'z')) off = 0;
                else if (tz.size() >= 2 && (tz[0] == '+' || tz[0] == '-')) off = tz_offset_sec(tz.substr(0, 6));
            }
        }
        return make_epoch(Y, M, D, h, mi, sec, off);
    }
    // RFC822 形式：07 Oct 2026 12:03:00 +0800（也已处理过星期前缀）
    std::vector<std::string> tk;
    {
        std::string cur;
        for (char c : s) {
            if (c == ' ' || c == '\t') { if (!cur.empty()) { tk.push_back(cur); cur.clear(); } }
            else cur += c;
        }
        if (!cur.empty()) tk.push_back(cur);
    }
    if (tk.size() >= 3 && isdigit((unsigned char)tk[0][0]) && tk[0].size() <= 2 && !tk[1].empty()) {
        int D = atoi(tk[0].c_str());
        int M = month_idx3(to_lower(tk[1]).substr(0, 3));
        int Y = atoi(tk[2].c_str());
        if (M == 0) return 0;
        int h = 0, mi = 0, sec = 0, off = 8 * 3600;
        if (tk.size() >= 4) {
            auto tp = split(tk[3], ':');
            if (tp.size() >= 2) { h = atoi(tp[0].c_str()); mi = atoi(tp[1].c_str()); }
            if (tp.size() >= 3) sec = atoi(tp[2].c_str());
        }
        if (tk.size() >= 5) off = tz_offset_sec(tk[4]);
        if (Y < 70) Y += 2000; else if (Y < 100) Y += 1900;
        return make_epoch(Y, M, D, h, mi, sec, off);
    }
    return 0;
}

static std::mutex g_tm_mu;
std::string fmt_time(long long epoch, const char* fmt) {
    if (epoch <= 0) return "";
    time_t t = (time_t)epoch;
    struct tm tmv;
    {
        std::lock_guard<std::mutex> lk(g_tm_mu);
        struct tm* p = localtime(&t);
        if (!p) return "";
        tmv = *p;
    }
    char buf[128];
    if (!strftime(buf, sizeof(buf), fmt, &tmv)) return "";
    return buf;
}
long long now_epoch() { return (long long)time(nullptr); }
std::string now_str(const char* fmt) { return fmt_time(now_epoch(), fmt); }

// ================= 文件 / 路径 =================
bool file_read(const std::string& path, std::string& out) {
    FILE* f = _wfopen(utf8_to_wide(path).c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return false; }
    out.resize((size_t)n);
    size_t rd = fread(&out[0], 1, (size_t)n, f);
    fclose(f);
    out.resize(rd);
    return true;
}
bool file_write(const std::string& path, const std::string& data, bool append) {
    FILE* f = _wfopen(utf8_to_wide(path).c_str(), append ? L"ab" : L"wb");
    if (!f) return false;
    size_t w = fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return w == data.size();
}
static DWORD attrs_of(const std::string& p) {
    return GetFileAttributesW(utf8_to_wide(p).c_str());
}
bool path_exists(const std::string& p) { return attrs_of(p) != INVALID_FILE_ATTRIBUTES; }
bool dir_exists(const std::string& p) {
    DWORD a = attrs_of(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
bool ensure_dir(const std::string& p) {
    if (dir_exists(p)) return true;
    return CreateDirectoryW(utf8_to_wide(p).c_str(), nullptr) != FALSE;
}
std::string exe_dir() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return ".";
    std::wstring w(buf, n);
    size_t p = w.find_last_of(L"\\/");
    if (p != std::wstring::npos) w = w.substr(0, p);
    return wide_to_utf8(w);
}

// ================= HTML -> 文本 =================
static void strip_block(std::string& s, const std::string& tag) {
    std::string open1 = "<" + tag;
    std::string close = "</" + tag;
    std::string low = to_lower(s);
    size_t pos = 0;
    while (true) {
        size_t a = low.find(open1, pos);
        if (a == std::string::npos) break;
        size_t b = low.find(close, a);
        if (b == std::string::npos) { s.erase(a); low.erase(a); break; }
        size_t e = low.find('>', b);
        if (e == std::string::npos) { s.erase(a); low.erase(a); break; }
        s.erase(a, e - a + 1);
        low.erase(a, e - a + 1);
        pos = a;
    }
}
static void strip_comments(std::string& s) {
    size_t pos = 0;
    while (true) {
        size_t a = s.find("<!--", pos);
        if (a == std::string::npos) break;
        size_t b = s.find("-->", a + 4);
        if (b == std::string::npos) { s.erase(a); break; }
        s.erase(a, b + 3 - a);
        pos = a;
    }
}
static void utf8_cp(std::string& out, unsigned cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F));
    }
}
static std::string decode_entity(const std::string& e) {
    if (e.empty()) return "&";
    if (e[0] == '#') {
        unsigned cp = 0;
        if (e.size() > 1 && (e[1] == 'x' || e[1] == 'X')) cp = (unsigned)strtoul(e.c_str() + 2, nullptr, 16);
        else cp = (unsigned)strtoul(e.c_str() + 1, nullptr, 10);
        if (cp == 160) return " ";
        if (cp == 0 || cp > 0x10FFFF) return "";
        std::string o; utf8_cp(o, cp); return o;
    }
    std::string u = to_lower(e);
    if (u == "amp") return "&";
    if (u == "lt") return "<";
    if (u == "gt") return ">";
    if (u == "quot") return "\"";
    if (u == "apos") return "'";
    if (u == "nbsp") return " ";
    if (u == "mdash") return "\xE2\x80\x94"; // —
    if (u == "ndash") return "\xE2\x80\x93"; // –
    if (u == "hellip") return "\xE2\x80\xA6"; // …
    if (u == "ldquo") return "\xE2\x80\x9C";
    if (u == "rdquo") return "\xE2\x80\x9D";
    if (u == "lsquo") return "\xE2\x80\x98";
    if (u == "rsquo") return "\xE2\x80\x99";
    if (u == "middot") return "\xC2\xB7";
    return "&" + e + ";";
}
static bool is_block_tag(const std::string& t) {
    std::string name;
    for (char c : t) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '/') break;
        name += c;
    }
    while (!name.empty() && name[0] == '/') name.erase(0, 1);
    static const char* blocks[] = { "p","br","div","li","ul","ol","tr","table","blockquote","section","article",
        "header","footer","h1","h2","h3","h4","h5","h6","pre","figure","hr","td","center","main","nav","aside","dd","dt" };
    for (auto b : blocks) if (name == b) return true;
    return false;
}
static std::string collapse_text(const std::string& in) {
    std::string stage;
    stage.reserve(in.size());
    bool sp = false;
    for (char c : in) {
        if (c == ' ' || c == '\t') { if (!sp) { stage += ' '; sp = true; } }
        else { sp = false; stage += c; }
    }
    std::vector<std::string> lines;
    std::string cur;
    for (char c : stage) {
        if (c == '\r') continue;
        if (c == '\n') { std::string t = trim(cur); if (!t.empty()) lines.push_back(t); cur.clear(); }
        else cur += c;
    }
    { std::string t = trim(cur); if (!t.empty()) lines.push_back(t); }
    std::string out;
    for (auto& l : lines) { out += l; out += '\n'; }
    return trim(out);
}
// ================= URL / SSRF =================
static std::string url_host(const std::string& url) {
    std::string u = trim(url);
    std::string low = to_lower(u);
    size_t p = 0;
    if (starts_with(low, "http://")) p = 7;
    else if (starts_with(low, "https://")) p = 8;
    else return "";
    size_t e = u.find_first_of("/?#", p);
    std::string auth = u.substr(p, e == std::string::npos ? std::string::npos : e - p);
    size_t at = auth.rfind('@');
    if (at != std::string::npos) auth = auth.substr(at + 1);
    if (auth.empty()) return "";
    if (auth[0] == '[') {
        size_t rb = auth.find(']');
        if (rb == std::string::npos) return "";
        return auth.substr(1, rb - 1);
    }
    size_t c1 = auth.find(':');
    size_t c2 = auth.rfind(':');
    if (c1 != std::string::npos && c1 != c2) return auth;   // 未加方括号的 IPv6
    if (c1 != std::string::npos) auth = auth.substr(0, c1);
    return auth;
}

static bool private_v4(uint32_t h) {
    unsigned a = (h >> 24) & 0xFF, b = (h >> 16) & 0xFF, c = (h >> 8) & 0xFF;
    if (a == 0 || a == 10 || a == 127) return true;                 // 本机 / 私网 / 环回
    if (a == 100 && b >= 64 && b <= 127) return true;               // CGNAT
    if (a == 169 && b == 254) return true;                          // 链路本地 / 云元数据
    if (a == 172 && b >= 16 && b <= 31) return true;
    if (a == 192 && b == 0 && (c == 0 || c == 2)) return true;      // 保留 / 文档
    if (a == 192 && b == 88 && c == 99) return true;                // 6to4 中继
    if (a == 192 && b == 168) return true;
    if (a == 198 && (b == 18 || b == 19)) return true;              // 基准测试
    if (a == 198 && b == 51 && c == 100) return true;               // 文档
    if (a == 203 && b == 0 && c == 113) return true;                // 文档
    if (a >= 224) return true;                                      // 组播 / 保留 / 广播
    return false;
}

static bool private_v6(const unsigned char* p) {
    bool all_zero = true;
    for (int i = 0; i < 16; ++i) if (p[i]) { all_zero = false; break; }
    if (all_zero) return true;
    bool first10 = true;
    for (int i = 0; i < 10; ++i) if (p[i]) { first10 = false; break; }
    if (first10) return true;                                       // ::1 / ::ffff:x / IPv4-compatible
    if (p[0] == 0xfe && (p[1] & 0xC0) == 0x80) return true;         // fe80::/10
    if (p[0] == 0xfe && (p[1] & 0xC0) == 0xC0) return true;         // fec0::/10
    if (p[0] == 0xff) return true;                                  // 组播
    if ((p[0] & 0xFE) == 0xFC) return true;                         // fc00::/7
    if (p[0] == 0x20 && p[1] == 0x02) {                             // 6to4 内嵌 IPv4
        uint32_t v4 = ((uint32_t)p[2] << 24) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 8) | p[5];
        return private_v4(v4);
    }
    if (p[0] == 0x20 && p[1] == 0x01 && p[2] == 0x0D && p[3] == 0xB8) return true;  // 文档
    if (p[0] == 0x20 && p[1] == 0x01 && p[2] == 0x00 && p[3] == 0x00) return true;  // Teredo
    if (p[0] == 0x00 && p[1] == 0x64 && p[2] == 0xFF && p[3] == 0x9B) {             // NAT64
        uint32_t v4 = ((uint32_t)p[12] << 24) | ((uint32_t)p[13] << 16) |
                      ((uint32_t)p[14] << 8) | p[15];
        return private_v4(v4);
    }
    return false;
}

// 只由数字/十六进制字符组成的单标签或怪格式，可能是 127.1、2130706433、0x7f000001。
static bool numeric_ambiguous(const std::string& h) {
    bool digit = false;
    for (unsigned char c : h) {
        if (c >= '0' && c <= '9') { digit = true; continue; }
        if (c == '.' || c == 'x' || c == 'X') continue;
        if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) continue;
        return false;
    }
    return digit;
}

static bool resolves_private(const std::string& host) {
    static std::mutex mu;
    static std::map<std::string, bool> cache;
    {
        std::lock_guard<std::mutex> lk(mu);
        auto it = cache.find(host);
        if (it != cache.end()) return it->second;
    }
    static std::once_flag once;
    std::call_once(once, []() { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); });

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    bool priv = true;   // 解析失败按不安全处理
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) == 0) {
        priv = false;
        for (addrinfo* p = res; p; p = p->ai_next) {
            if (p->ai_family == AF_INET) {
                auto* sa = reinterpret_cast<sockaddr_in*>(p->ai_addr);
                if (private_v4((uint32_t)ntohl(sa->sin_addr.s_addr))) { priv = true; break; }
            } else if (p->ai_family == AF_INET6) {
                auto* sa = reinterpret_cast<sockaddr_in6*>(p->ai_addr);
                if (private_v6(sa->sin6_addr.u.Byte)) { priv = true; break; }
            }
        }
        freeaddrinfo(res);
    }
    {
        std::lock_guard<std::mutex> lk(mu);
        cache[host] = priv;
    }
    return priv;
}

bool is_private_url(const std::string& url) {
    std::string host = url_host(url);
    if (host.empty()) return true;
    host = to_lower(trim(host));
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty()) return true;
    for (unsigned char c : host) {
        if (c <= 0x20 || c == 0x7F || c == '\\' || c == '/' || c == '%' ||
            c == '[' || c == ']') return true;
    }
    if (host == "localhost") return true;
    static const char* bad_suffix[] = {
        ".localhost", ".local", ".internal", ".lan", ".home.arpa", ".corp", ".intranet"
    };
    for (const char* s : bad_suffix)
        if (ends_with(host, s)) return true;

    if (host.find(':') != std::string::npos) {
        in6_addr a;
        if (InetPtonA(AF_INET6, host.c_str(), &a) != 1) return true;
        return private_v6(a.u.Byte);
    }
    in_addr a4;
    if (InetPtonA(AF_INET, host.c_str(), &a4) == 1)
        return private_v4((uint32_t)ntohl(a4.s_addr));

    if (numeric_ambiguous(host)) return true;
    if (host.find('.') == std::string::npos) return true;   // 单标签主机名可能是内网机器名
    return resolves_private(host);
}

std::string html_to_text(const std::string& html) {
    std::string s = html;
    strip_block(s, "script");
    strip_block(s, "style");
    strip_block(s, "noscript");
    strip_comments(s);
    std::string out;
    out.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size();) {
        char c = s[i];
        if (c == '<') {
            size_t j = s.find('>', i + 1);
            if (j == std::string::npos) break;
            std::string t = to_lower(trim(s.substr(i + 1, j - i - 1)));
            if (!t.empty() && t[0] != '!') {
                std::string name;
                for (char ch : t) {
                    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') break;
                    name += ch;
                }
                if (name != "image" && name != "img" && is_block_tag(t)) out += '\n';
            }
            i = j + 1;
            continue;
        }
        if (c == '&') {
            size_t j = s.find(';', i + 1);
            if (j != std::string::npos && j - i <= 10) { out += decode_entity(s.substr(i + 1, j - i - 1)); i = j + 1; continue; }
            out += '&';
            i++;
            continue;
        }
        out += c;
        i++;
    }
    return collapse_text(out);
}

// ================= JSON 抠取 / UTF-8 截断 =================
std::string extract_json_block(const std::string& text) {
    std::string s = text;
    // 去掉 ```json ... ``` 围栏（若有）
    size_t f = s.find("```");
    if (f != std::string::npos) {
        size_t e = s.find("```", f + 3);
        if (e != std::string::npos) s = s.substr(f + 3, e - f - 3);
    }
    size_t start = s.find_first_of("{[");
    if (start == std::string::npos) return "";
    int depth = 0;
    bool instr = false, esc = false;
    for (size_t i = start; i < s.size(); ++i) {
        char c = s[i];
        if (instr) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') instr = false;
            continue;
        }
        if (c == '"') { instr = true; continue; }
        if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') {
            depth--;
            if (depth == 0) return s.substr(start, i - start + 1);
        }
    }
    return s.substr(start);
}
std::string gbk_to_utf8(const std::string& s) {
    if (s.empty()) return s;
    int wlen = MultiByteToWideChar(936, 0, s.data(), (int)s.size(), nullptr, 0);
    if (wlen <= 0) return s;
    std::wstring w((size_t)wlen, 0);
    MultiByteToWideChar(936, 0, s.data(), (int)s.size(), &w[0], wlen);
    return wide_to_utf8(w);
}

std::string utf8_sanitize(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            out.push_back((char)c);
            ++i;
            continue;
        }
        int need = 0;
        unsigned int cp = 0;
        if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; }
        else { out.push_back('?'); ++i; continue; }
        if (i + (size_t)need >= n) { out.push_back('?'); ++i; continue; }
        bool ok = true;
        for (int k = 1; k <= need; ++k) {
            unsigned char cc = (unsigned char)s[i + (size_t)k];
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok || (need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
            (need == 3 && cp < 0x10000) || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
            out.push_back('?');
            ++i;
            continue;
        }
        out.append(s, i, (size_t)need + 1);
        i += (size_t)need + 1;
    }
    return out;
}

std::string utf8_truncate(std::string s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    s.resize(max_bytes);
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty() && (((unsigned char)s.back() & 0x80) != 0)) s.pop_back();
    return s;
}

std::string utf8_scrub(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        size_t n = 0;
        if (c < 0x80) n = 1;
        else if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        if (n == 0 || i + n > s.size()) { i++; continue; }
        bool ok = true;
        for (size_t k = 1; k < n; ++k)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) { ok = false; break; }
        if (!ok) { i++; continue; }
        out.append(s, i, n);
        i += n;
    }
    return out;
}

// ================= 日志 =================
static std::mutex g_log_mu;
static std::deque<std::string> g_log_ring;
static std::string g_log_file;

void log_init(const std::string& file_path) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    g_log_file = file_path;
}
void log_line(const std::string& msg) {
    std::string line = "[" + now_str("%Y-%m-%d %H:%M:%S") + "] " + msg;
    {
        std::lock_guard<std::mutex> lk(g_log_mu);
        g_log_ring.push_back(line);
        if (g_log_ring.size() > 400) g_log_ring.pop_front();
        if (!g_log_file.empty()) file_write(g_log_file, line + "\n", true);
    }
    printf("%s\n", line.c_str());
}
std::vector<std::string> log_tail(int n) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    std::vector<std::string> out;
    int start = (int)g_log_ring.size() - n;
    if (start < 0) start = 0;
    for (size_t i = (size_t)start; i < g_log_ring.size(); ++i) out.push_back(g_log_ring[i]);
    return out;
}

} // namespace qq
