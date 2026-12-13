// src/http_client.cpp — WinHTTP 实现（自动走系统代理、gzip 解压、自动重定向）
#include "http_client.h"
#include "util.h"
#include <cstring>
#include <cstdio>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

namespace qq {

struct UrlParts {
    bool https = false;
    std::wstring host;
    int port = 80;
    std::wstring path;
};

static bool crack_url(const std::string& url, UrlParts& up, std::string& err) {
    std::wstring w = utf8_to_wide(url);
    if (w.empty()) { err = "URL 为空"; return false; }
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(w.c_str(), (DWORD)w.size(), 0, &uc)) { err = "URL 解析失败: " + url; return false; }
    up.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    up.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    up.port = (int)uc.nPort;
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (path.empty()) path = L"/";
    up.path = path;
    return true;
}

static std::string win_err(DWORD code) {
    LPWSTR buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&buf, 0, nullptr);
    std::string out;
    if (n && buf) out = trim(wide_to_utf8(std::wstring(buf, n)));
    if (buf) LocalFree(buf);
    if (out.empty()) out = "WinHTTP 错误码 " + std::to_string((int)code);
    return "WinHTTP " + std::to_string(code) + ": " + out;
}

static std::string query_header(HINTERNET req, DWORD query) {
    DWORD len = 0;
    WinHttpQueryHeaders(req, query, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len < sizeof(wchar_t)) return "";
    std::wstring buf(len / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(req, query, WINHTTP_HEADER_NAME_BY_INDEX, &buf[0], &len, WINHTTP_NO_HEADER_INDEX))
        return "";
    buf.resize(len / sizeof(wchar_t));
    return trim(wide_to_utf8(buf));
}

// 只取 scheme://authority，用于把相对 Location 补成绝对地址。
static std::string url_origin(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    size_t e = url.find_first_of("/?#", p + 3);
    return url.substr(0, e == std::string::npos ? url.size() : e);
}

static std::string url_resolve(const std::string& base, const std::string& loc) {
    std::string l = trim(loc);
    if (l.empty()) return "";
    std::string low = to_lower(l);
    if (starts_with(low, "http://") || starts_with(low, "https://")) return l;
    std::string origin = url_origin(base);
    if (origin.empty()) return "";
    if (starts_with(l, "//")) {
        size_t p = base.find("://");
        return p == std::string::npos ? "" : base.substr(0, p) + ":" + l;
    }
    if (l[0] == '/') return origin + l;

    std::string b = base;
    size_t cut = b.find_first_of("?#");
    if (cut != std::string::npos) b.resize(cut);
    size_t scheme_end = b.find("://");
    size_t slash = b.find_last_of('/');
    if (slash == std::string::npos || (scheme_end != std::string::npos && slash < scheme_end + 3))
        return origin + "/" + l;
    return b.substr(0, slash + 1) + l;
}

static HttpResponse do_request(const std::string& url, const wchar_t* method,
                               const std::map<std::string, std::string>& headers,
                               const std::string* body, int timeout_sec,
                               const std::function<bool(const char*, size_t)>* sink,
                               bool follow_redirects = true) {
    HttpResponse r;
    UrlParts up;
    std::string e;
    if (!crack_url(url, up, e)) { r.err = e; return r; }

    HINTERNET ses = nullptr, con = nullptr, req = nullptr;
    ses = WinHttpOpen(L"QianQie/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) ses = WinHttpOpen(L"QianQie/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { r.err = "WinHttpOpen: " + win_err(GetLastError()); return r; }
    WinHttpSetTimeouts(ses, 15000, 15000, 30000, timeout_sec > 0 ? timeout_sec * 1000 : 30000);

    do {
        con = WinHttpConnect(ses, up.host.c_str(), (INTERNET_PORT)up.port, 0);
        if (!con) { r.err = "连接失败: " + win_err(GetLastError()); break; }
        req = WinHttpOpenRequest(con, method, up.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, up.https ? WINHTTP_FLAG_SECURE : 0);
        if (!req) { r.err = "创建请求失败: " + win_err(GetLastError()); break; }
        DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(req, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
        DWORD redir = follow_redirects ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
                                       : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        std::wstring hdr;
        for (auto& kv : headers) hdr += utf8_to_wide(kv.first + ": " + kv.second + "\r\n");
        LPCWSTR hptr = hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str();
        DWORD hlen = hdr.empty() ? 0 : (DWORD)-1L;

        BOOL ok;
        if (body) {
            ok = WinHttpSendRequest(req, hptr, hlen, (LPVOID)body->data(),
                                    (DWORD)body->size(), (DWORD)body->size(), 0);
        } else {
            ok = WinHttpSendRequest(req, hptr, hlen, nullptr, 0, 0, 0);
        }
        if (!ok) { r.err = "发送失败: " + win_err(GetLastError()); break; }
        if (!WinHttpReceiveResponse(req, nullptr)) { r.err = "接收响应失败: " + win_err(GetLastError()); break; }

        DWORD status = 0, slen = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
        r.status = (int)status;
        if (!follow_redirects) r.location = query_header(req, WINHTTP_QUERY_LOCATION);

        std::string data;
        char buf[16384];
        bool read_err = false;
        while (true) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { r.err = "读取失败: " + win_err(GetLastError()); read_err = true; break; }
            if (avail == 0) break;
            DWORD want = avail > sizeof(buf) ? (DWORD)sizeof(buf) : avail;
            DWORD got = 0;
            if (!WinHttpReadData(req, buf, want, &got)) { r.err = "读取失败: " + win_err(GetLastError()); read_err = true; break; }
            if (got == 0) break;
            if (sink) {
                bool cont = (*sink)(buf, got);
                if (data.size() < 8192) data.append(buf, got);
                if (!cont) { r.err = "client_aborted"; break; }
            } else {
                data.append(buf, got);
                if (data.size() > 32u * 1024 * 1024) break; // 32MB 上限保护
            }
        }
        if (!sink || !read_err) r.body = std::move(data);
        else r.body = std::move(data);
    } while (false);

    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    return r;
}

HttpResponse http_get(const std::string& url, int timeout_sec, const std::string& user_agent,
                      const std::map<std::string, std::string>& extra_headers) {
    std::map<std::string, std::string> h;
    h["User-Agent"] = user_agent.empty() ? "QianQie/1.0" : user_agent;
    h["Accept"] = "*/*";
    h["Accept-Encoding"] = "gzip, deflate";
    for (auto& kv : extra_headers) h[kv.first] = kv.second;

    // 手动跟随重定向：每一跳都检查目标，避免公网页面 302 到 127.0.0.1 / 169.254.169.254。
    std::string cur = url;
    for (int hop = 0; hop <= 5; ++hop) {
        if (is_private_url(cur)) {
            HttpResponse r;
            r.err = "拒绝访问内网地址";
            return r;
        }
        HttpResponse r = do_request(cur, L"GET", h, nullptr, timeout_sec, nullptr, false);
        if (!r.err.empty()) return r;
        if (r.status < 300 || r.status >= 400 || r.status == 304) return r;
        if (r.location.empty()) return r;
        std::string next = url_resolve(cur, r.location);
        if (next.empty()) { r.err = "重定向地址无法解析"; return r; }
        cur = next;
    }
    HttpResponse r;
    r.err = "重定向次数过多";
    return r;
}

// Validate the authority before granting any private-network exception.
static std::string local_origin(const std::string& url) {
    for (unsigned char c : url)
        if (c <= 32 || c == 127 || c == '\\') return "";
    std::string origin = url_origin(url);
    std::string low = to_lower(origin);
    if (!starts_with(low, "http://") && !starts_with(low, "https://")) return "";
    if (origin.find('@') != std::string::npos || origin.find('%') != std::string::npos) return "";
    UrlParts up; std::string err;
    if (!crack_url(url, up, err) || up.host.empty()) return "";
    return low;
}

HttpResponse http_get_local(const std::string& url, int timeout_sec, const std::string& user_agent,
                      const std::map<std::string, std::string>& extra_headers, const std::string& allow_origin) {
    std::string allowed = local_origin(allow_origin);
    if (allow_origin.empty()) {
        std::string initial = local_origin(url);
        UrlParts up; std::string err;
        if (!initial.empty() && crack_url(url, up, err)) {
            std::string host = to_lower(wide_to_utf8(up.host));
            if (host == "localhost" || host == "127.0.0.1" || host == "::1" || host == "[::1]")
                allowed = initial;
        }
    }
    std::map<std::string, std::string> h;
    h["User-Agent"] = user_agent.empty() ? "QianQie/1.0" : user_agent;
    h["Accept"] = "*/*";
    h["Accept-Encoding"] = "gzip, deflate";
    for (auto& kv : extra_headers) h[kv.first] = kv.second;

    // 手动跟随重定向：每一跳都检查目标，避免公网页面 302 到 127.0.0.1 / 169.254.169.254。
    std::string cur = url;
    for (int hop = 0; hop <= 5; ++hop) {
        if (is_private_url(cur) && (allowed.empty() || local_origin(cur) != allowed)) {
            HttpResponse r;
            r.err = "拒绝访问内网地址";
            return r;
        }
        HttpResponse r = do_request(cur, L"GET", h, nullptr, timeout_sec, nullptr, false);
        if (!r.err.empty()) return r;
        if (r.status < 300 || r.status >= 400 || r.status == 304) return r;
        if (r.location.empty()) return r;
        std::string next = url_resolve(cur, r.location);
        if (next.empty()) { r.err = "重定向地址无法解析"; return r; }
        cur = next;
    }
    HttpResponse r;
    r.err = "重定向次数过多";
    return r;
}

HttpResponse http_post_json(const std::string& url, const std::string& json_body, int timeout_sec,
                            const std::map<std::string, std::string>& headers) {
    std::map<std::string, std::string> h;
    h["User-Agent"] = "QianQie/1.0";
    h["Content-Type"] = "application/json; charset=utf-8";
    h["Accept"] = "*/*";
    h["Accept-Encoding"] = "gzip, deflate";
    for (auto& kv : headers) h[kv.first] = kv.second;
    return do_request(url, L"POST", h, &json_body, timeout_sec, nullptr);
}

bool http_post_json_stream(const std::string& url, const std::string& json_body, int timeout_sec,
                           const std::map<std::string, std::string>& headers,
                           const std::function<bool(const char*, size_t)>& on_data,
                           std::string& err_out, std::string& resp_body_out) {
    std::map<std::string, std::string> h;
    h["User-Agent"] = "QianQie/1.0";
    h["Content-Type"] = "application/json; charset=utf-8";
    h["Accept"] = "text/event-stream";
    h["Accept-Encoding"] = "identity"; // SSE 不压缩，简化流式解析
    for (auto& kv : headers) h[kv.first] = kv.second;
    HttpResponse r = do_request(url, L"POST", h, &json_body, timeout_sec, &on_data);
    resp_body_out = r.body;
    if (r.err == "client_aborted") { err_out = "client_aborted"; return false; }
    if (!r.err.empty()) { err_out = r.err; return false; }
    if (r.status != 200) { err_out = "HTTP " + std::to_string(r.status); return false; }
    return true;
}

} // namespace qq
