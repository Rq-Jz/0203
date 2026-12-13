// src/http_client.h — WinHTTP 封装（同步 GET/POST + 流式 POST）
#pragma once
#include <string>
#include <map>
#include <functional>

namespace qq {

struct HttpResponse {
    int status = 0;
    std::string body;
    std::string err;        // 非空 = 网络层失败（status 可能为 0）
    std::string location;   // 3xx 的 Location（http_get 手动跟随，每跳做 SSRF 检查）
    bool ok() const { return err.empty() && status >= 200 && status < 300; }
};

// http_get 会拒绝内网/环回地址，并在每次重定向时重新检查。
HttpResponse http_get(const std::string& url, int timeout_sec, const std::string& user_agent,
                      const std::map<std::string, std::string>& extra_headers = {});

HttpResponse http_get_local(const std::string& url, int timeout_sec, const std::string& user_agent,
                            const std::map<std::string, std::string>& extra_headers = {},
                            const std::string& allow_origin = "");

HttpResponse http_post_json(const std::string& url, const std::string& json_body, int timeout_sec,
                            const std::map<std::string, std::string>& headers = {});

// 流式 POST：每收到一块数据调用 on_data（返回 false 中止）。返回 true = HTTP 200 且正常收完。
// 失败时 err_out 带原因；非 200 时 err_out = "HTTP <code>"，响应体前 8KB 存于 resp_body_out。
bool http_post_json_stream(const std::string& url, const std::string& json_body, int timeout_sec,
                           const std::map<std::string, std::string>& headers,
                           const std::function<bool(const char*, size_t)>& on_data,
                           std::string& err_out, std::string& resp_body_out);

} // namespace qq
