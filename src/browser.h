// src/browser.h — 常驻 Node + Playwright 抓取小工（tools/browser/browser_fetch.js）
#pragma once
#include <string>
#include <mutex>
#include "json.hpp"

namespace qq {

class BrowserFetcher {
public:
    explicit BrowserFetcher(std::string script_path);
    ~BrowserFetcher();

    // 打开页面、等 JS 渲染、返回正文文字（失败返回空串并填 err）
    // final_url 非空时回填浏览器实际落地的地址（重定向后），供调用方做内网检查。
    std::string fetch_text(const std::string& url, const std::string& wait_selector, std::string& err,
                           std::string* final_url = nullptr);

    // 通用请求：req 里带 cmd（search/article/空=抓正文）、url/query 等；返回小工 JSON（失败为空对象）
    nlohmann::json call(const nlohmann::json& req, int timeout_ms, std::string& err);

    bool script_exists() const { return exists_; }

private:
    bool ensure_started(std::string& err);
    void stop_locked();
    bool send_line(const std::string& line);
    bool read_line(std::string& out, int timeout_ms);

    std::string script_path_;
    bool exists_ = false;
    void* hproc_ = nullptr;
    void* hjob_ = nullptr;    // Job 对象：超时/退出时连同 Edge 子进程一起结束
    unsigned long pid_ = 0;
    void* hin_ = nullptr;
    void* hout_ = nullptr;
    std::mutex mu_;
    int next_id_ = 1;
};

} // namespace qq
