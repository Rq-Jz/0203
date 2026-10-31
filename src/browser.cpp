// src/browser.cpp — 常驻 Node + Playwright 抓取小工（stdio JSON 行协议）
// 说明：小工进程用 node.exe 启动，跑 tools/browser/browser_fetch.js；
//       每行一个 JSON 请求/响应；这里负责管道读写与超时。
#include "browser.h"
#include "util.h"
#include "json.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <vector>
#include <thread>
#include <chrono>
#include <cstring>

namespace qq {

BrowserFetcher::BrowserFetcher(std::string script_path) : script_path_(std::move(script_path)) {
    exists_ = path_exists(script_path_);
}

BrowserFetcher::~BrowserFetcher() {
    std::lock_guard<std::mutex> lk(mu_);
    if (hproc_) {
        std::string q = "{\"cmd\":\"quit\"}\n";
        DWORD w = 0;
        if (hin_) WriteFile((HANDLE)hin_, q.data(), (DWORD)q.size(), &w, nullptr);
        WaitForSingleObject((HANDLE)hproc_, 1200);
        stop_locked();
    }
}

void BrowserFetcher::stop_locked() {
    if (hin_) { CloseHandle((HANDLE)hin_); hin_ = nullptr; }
    if (hout_) { CloseHandle((HANDLE)hout_); hout_ = nullptr; }
    // 关掉 Job 会触发 KILL_ON_JOB_CLOSE，把 node 启动的 Edge 进程树一起带走。
    if (hjob_) { CloseHandle((HANDLE)hjob_); hjob_ = nullptr; }
    if (hproc_) {
        DWORD code = 0;
        if (GetExitCodeProcess((HANDLE)hproc_, &code) && code == STILL_ACTIVE)
            TerminateProcess((HANDLE)hproc_, 0);
        CloseHandle((HANDLE)hproc_);
        hproc_ = nullptr;
    }
}

bool BrowserFetcher::ensure_started(std::string& err) {
    if (hproc_) {
        DWORD code = 0;
        if (!GetExitCodeProcess((HANDLE)hproc_, &code) || code != STILL_ACTIVE)
            stop_locked();   // 小工已退出：下次调用重新拉起
        else
            return true;
    }
    if (!exists_) {
        err = "找不到浏览器小工脚本：" + script_path_;
        return false;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE in_r = nullptr, in_w = nullptr, out_r = nullptr, out_w = nullptr;
    if (!CreatePipe(&in_r, &in_w, &sa, 0) || !CreatePipe(&out_r, &out_w, &sa, 0)) {
        err = "创建管道失败";
        return false;
    }
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_r;
    si.hStdOutput = out_w;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};

    std::string cmd = "node.exe \"" + script_path_ + "\"";
    std::wstring wcmd = utf8_to_wide(cmd);
    std::vector<wchar_t> buf(wcmd.begin(), wcmd.end());
    buf.push_back(0);

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li))) {
            CloseHandle(job);
            job = nullptr;
        }
    }

    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!ok) {
        if (job) CloseHandle(job);
        CloseHandle(in_w);
        CloseHandle(out_r);
        err = "启动 node 失败（错误码 " + std::to_string((int)GetLastError()) + "）";
        return false;
    }
    CloseHandle(pi.hThread);
    if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
        CloseHandle(job);   // 加入失败也不影响抓取，只是超时后可能残留 Edge
        job = nullptr;
    }
    hjob_ = job;
    hproc_ = pi.hProcess;
    pid_ = pi.dwProcessId;
    hin_ = in_w;
    hout_ = out_r;
    return true;
}

bool BrowserFetcher::send_line(const std::string& line) {
    if (!hin_) return false;
    std::string data = line + "\n";
    DWORD w = 0;
    return WriteFile((HANDLE)hin_, data.data(), (DWORD)data.size(), &w, nullptr) != FALSE;
}

bool BrowserFetcher::read_line(std::string& out, int timeout_ms) {
    out.clear();
    const size_t kMaxLine = 8u * 1024 * 1024;   // 防止异常页面把内存撑爆
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char buf[8192];
    while (std::chrono::steady_clock::now() < deadline) {
        DWORD avail = 0;
        if (!PeekNamedPipe((HANDLE)hout_, nullptr, 0, nullptr, &avail, nullptr)) return false;
        if (avail > 0) {
            DWORD got = 0;
            if (!ReadFile((HANDLE)hout_, buf, sizeof(buf), &got, nullptr) || got == 0) return false;
            out.append(buf, got);
            if (out.find('\n') != std::string::npos) return true;
            if (out.size() > kMaxLine) return false;
        } else {
            // 管道暂时没数据：先确认小工还活着，避免崩了以后干等到超时。
            DWORD code = 0;
            if (hproc_ && GetExitCodeProcess((HANDLE)hproc_, &code) && code != STILL_ACTIVE)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }
    return false;
}

nlohmann::json BrowserFetcher::call(const nlohmann::json& req_in, int timeout_ms, std::string& err) {
    std::lock_guard<std::mutex> lk(mu_);
    err.clear();
    // 最多重试一次：小工崩了自动重启换新进程
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ensure_started(err)) return nlohmann::json();
        nlohmann::json req = req_in;
        req["id"] = next_id_++;
        if (!send_line(req.dump())) {
            stop_locked();
            err = "写入浏览器小工失败";
            continue;
        }
        std::string line;
        if (!read_line(line, timeout_ms)) {
            stop_locked();
            err = "浏览器小工无响应（页面加载过慢，或 Node/Edge 已退出）";
            // 已经等满超时，重启再来一次只会把耗时翻倍；慢站点直接放弃。
            return nlohmann::json();
        }
        nlohmann::json j = nlohmann::json::parse(line, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            stop_locked();
            err = "浏览器小工返回格式错误";
            continue;
        }
        if (!j.value("ok", false)) {
            err = j.value("error", std::string("页面抓取失败"));
            return nlohmann::json();   // 页面级失败不重试
        }
        return j;
    }
    return nlohmann::json();
}

std::string BrowserFetcher::fetch_text(const std::string& url, const std::string& wait_selector,
                                       std::string& err, std::string* final_url) {
    nlohmann::json req;
    req["url"] = url;
    if (!wait_selector.empty()) req["wait"] = wait_selector;
    req["textOnly"] = true;
    req["timeout"] = 45000;
    req["delay"] = 900;
    nlohmann::json j = call(req, 90000, err);
    if (!j.is_object()) return "";
    if (final_url) *final_url = j.value("final_url", url);
    return j.value("text", std::string(""));
}

} // namespace qq
