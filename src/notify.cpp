// src/notify.cpp — 飞书群自定义机器人：简讯卡片 + 加签 + 异步队列
#include "notify.h"
#include "http_client.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <exception>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

using nlohmann::json;

namespace qq {

namespace {

constexpr const char* kFeishuPrefix = "https://open.feishu.cn/open-apis/bot/v2/hook/";
constexpr const char* kLarkPrefix = "https://open.larksuite.com/open-apis/bot/v2/hook/";

std::string b64(const unsigned char* data, size_t len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        unsigned v = (unsigned)data[i] << 16;
        if (i + 1 < len) v |= (unsigned)data[i + 1] << 8;
        if (i + 2 < len) v |= (unsigned)data[i + 2];
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? tbl[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? tbl[v & 63] : '=');
    }
    return out;
}

bool is_webhook_url(const std::string& url) {
    std::string low = to_lower(trim(url));
    const char* prefixes[] = { kFeishuPrefix, kLarkPrefix };
    for (const char* p : prefixes) {
        size_t n = strlen(p);
        if (!starts_with(low, p)) continue;
        std::string token = low.substr(n);
        if (token.empty()) return false;
        for (unsigned char ch : token) {
            if (!std::isalnum(ch) && ch != '-' && ch != '_') return false;
        }
        return true;
    }
    return false;
}

std::string mask_webhook(const std::string& url) {
    if (url.empty()) return "";
    std::string tail = url;
    size_t slash = tail.find_last_of('/');
    if (slash != std::string::npos) tail = tail.substr(slash + 1);
    if (tail.size() > 6) tail = tail.substr(tail.size() - 6);
    bool lark = to_lower(url).find("larksuite.com") != std::string::npos;
    return std::string(lark ? "larksuite.com" : "feishu.cn") + "  │  …" + tail;
}

std::string trigger_label(const std::string& trigger) {
    if (trigger == "timer" || trigger == "schedule") return "定时探索";
    if (trigger == "cli") return "命令行探索";
    if (trigger == "test") return "测试";
    if (trigger.empty() || trigger == "manual") return "手动探索";
    return trigger;
}

std::string clean(const std::string& s, size_t max_bytes) {
    return utf8_sanitize(utf8_truncate(s, max_bytes));
}

// 错误信息可能来自 WinHTTP 或飞书；无论哪一层，都不能把 URL 里的 token 带出去。
void scrub_secrets(std::string& msg, const PushConfig& cfg) {
    if (!cfg.webhook_url.empty()) {
        msg = replace_all(msg, cfg.webhook_url, "[Webhook 已隐藏]");
    }
    if (!cfg.sign_secret.empty()) {
        msg = replace_all(msg, cfg.sign_secret, "[密钥已隐藏]");
    }
}

json plain_div(const std::string& text) {
    return json{
        { "tag", "div" },
        { "text", { { "tag", "plain_text" }, { "content", utf8_sanitize(text) } } }
    };
}

json card_payload(const PushDigest& d, bool is_test, const std::string& timestamp,
                  const std::string& sign) {
    json elems = json::array();

    std::string meta = "DIRECTION #" + std::to_string(d.direction_id);
    meta += "  │  " + trigger_label(d.trigger);
    if (!is_test) {
        meta += "  │  " + std::to_string(std::max(0, d.seconds)) + " 秒";
    }
    elems.push_back(plain_div(meta));

    if (is_test) {
        elems.push_back(plain_div("这是一条测试简讯。收到它，说明 Webhook 和加签配置已经可用。"));
        elems.push_back(plain_div("以后每轮方向探索新增线索达到阈值时，简讯会发到这个群。"));
    } else {
        std::string counts = "新增 " + std::to_string(std::max(0, d.new_findings)) + " 条";
        counts += "  │  补强 " + std::to_string(std::max(0, d.reinforced)) + " 条";
        counts += "  │  关系 " + std::to_string(std::max(0, d.relation_count)) + " 条";
        elems.push_back(plain_div(counts));
        if (!trim(d.angle).empty()) {
            elems.push_back(plain_div("角度  " + clean(d.angle, 180)));
        }
    }

    if (!d.findings.empty()) {
        elems.push_back(json{ { "tag", "hr" } });
        size_t shown = 0;
        for (auto& f : d.findings) {
            if (shown >= 3) break;
            std::string line;
            if (f.id > 0) line = "F" + std::to_string(f.id) + "  ";
            line += clean(f.text, 150);
            elems.push_back(plain_div(line));
            ++shown;
        }
        int more = (int)d.findings.size() - (int)shown;
        if (more > 0) elems.push_back(plain_div("另有 " + std::to_string(more) + " 条新线索。"));
    }

    if (!is_test && !d.relations.empty()) {
        std::string rel = "关系  ";
        size_t shown = 0;
        for (auto& r : d.relations) {
            if (shown >= 2) break;
            if (shown) rel += "\n";
            rel += "F" + std::to_string(r.from_id) + " ↔ F" + std::to_string(r.to_id);
            if (!r.type.empty()) rel += "  │  " + clean(r.type, 60);
            ++shown;
        }
        elems.push_back(plain_div(rel));
    }

    std::string note = d.finished_at.empty() ? now_str("%Y-%m-%d %H:%M") : clean(d.finished_at, 40);
    if (is_test) {
        note += "  │  测试消息，不代表真实探索结果";
    } else {
        note += "  │  打开研究台查看原文与证据";
    }
    elems.push_back(json{
        { "tag", "note" },
        { "elements", json::array({ json{ { "tag", "plain_text" }, { "content", utf8_sanitize(note) } } }) }
    });

    std::string title = "潜窃｜";
    title += is_test ? "推送测试" : clean(d.direction_name.empty() ? "方向简讯" : d.direction_name, 72);

    json card;
    card["config"] = { { "wide_screen_mode", true } };
    card["header"] = {
        { "template", is_test ? "grey" : "yellow" },
        { "title", { { "tag", "plain_text" }, { "content", utf8_sanitize(title) } } }
    };
    card["elements"] = elems;

    json body;
    body["msg_type"] = "interactive";
    body["card"] = card;
    if (!sign.empty()) {
        body["timestamp"] = timestamp;
        body["sign"] = sign;
    }
    return body;
}

} // namespace

Notifier::Notifier(Config& cfg) : cfg_(cfg) {
    push_ = cfg.push;
    // 配置文件可能被手工改坏：只停用，不改写用户文件。
    std::string cfg_err;
    if (!validate(push_, cfg_err)) {
        push_.enabled = false;
        last_error_ = cfg_err;
        log_line("[推送] 配置无效，已跳过：" + cfg_err);
    }
    worker_ = std::thread([this] { worker_loop(); });
}

Notifier::~Notifier() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    // 队列里最后一条也要发完：CLI 跑完立刻退出时不能悄悄丢掉简讯。
    if (worker_.joinable()) worker_.join();
}

std::string Notifier::feishu_sign(const std::string& secret, const std::string& timestamp) {
    if (secret.empty()) return "";
    std::string key = timestamp + "\n" + secret;

    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                   BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) {
        return "";
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    NTSTATUS st = BCryptCreateHash(alg, &hash, nullptr, 0,
                                   (PUCHAR)key.data(), (ULONG)key.size(), 0);
    if (st < 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return "";
    }
    unsigned char digest[32] = {};
    unsigned char empty = 0;
    st = BCryptHashData(hash, &empty, 0, 0);
    if (st >= 0) st = BCryptFinishHash(hash, digest, (ULONG)sizeof(digest), 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (st < 0) return "";
    return b64(digest, sizeof(digest));
}

bool Notifier::validate(PushConfig& cfg, std::string& err) const {
    cfg.webhook_url = trim(cfg.webhook_url);
    cfg.sign_secret = trim(cfg.sign_secret);
    if (cfg.min_new_findings < 0) cfg.min_new_findings = 0;
    if (cfg.min_new_findings > 50) cfg.min_new_findings = 50;
    if (cfg.max_per_day < 0) cfg.max_per_day = 0;
    if (cfg.max_per_day > 200) cfg.max_per_day = 200;
    if (cfg.timeout_seconds < 5) cfg.timeout_seconds = 5;
    if (cfg.timeout_seconds > 60) cfg.timeout_seconds = 60;

    if (cfg.webhook_url.empty()) {
        if (cfg.enabled) {
            err = "启用推送前需要填写飞书 Webhook";
            return false;
        }
        return true;
    }
    if (!is_webhook_url(cfg.webhook_url)) {
        err = "Webhook 格式不对，应为 https://open.feishu.cn/open-apis/bot/v2/hook/…";
        return false;
    }
    return true;
}

void Notifier::notify_run(const PushDigest& digest) {
    std::string today = now_str("%Y-%m-%d");
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!push_.enabled || push_.webhook_url.empty()) return;
        if (digest.new_findings < push_.min_new_findings) return;
        if (digest.run_id > 0 && sent_runs_.count(digest.run_id)) return;
        if (status_day_ != today) {
            status_day_ = today;
            sent_today_ = 0;
        }
        if (push_.max_per_day > 0 && sent_today_ >= push_.max_per_day) {
            log_line("[推送] 今日已达上限，本轮不推送");
            return;
        }
        if (digest.run_id > 0) {
            if (sent_runs_.size() > 2000) sent_runs_.clear();
            sent_runs_.insert(digest.run_id);
        }
        Job job;
        job.cfg = push_;
        job.digest = digest;
        job.test = false;
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
}

nlohmann::json Notifier::status_locked() const {
    std::string today = now_str("%Y-%m-%d");
    int sent = status_day_ == today ? sent_today_ : 0;
    json j;
    j["enabled"] = push_.enabled;
    j["configured"] = !push_.webhook_url.empty();
    j["webhook_hint"] = mask_webhook(push_.webhook_url);
    j["sign_secret_set"] = !push_.sign_secret.empty();
    j["min_new_findings"] = push_.min_new_findings;
    j["max_per_day"] = push_.max_per_day;
    j["last_ok"] = last_ok_;
    j["last_at"] = last_at_;
    j["last_kind"] = last_kind_;
    j["last_error"] = last_error_;
    j["sent_today"] = sent;
    j["queued"] = (int)jobs_.size();
    return j;
}

nlohmann::json Notifier::config_json() const {
    std::lock_guard<std::mutex> lk(mu_);
    return status_locked();
}

nlohmann::json Notifier::status_json() const {
    std::lock_guard<std::mutex> lk(mu_);
    return status_locked();
}

bool Notifier::update_config(const nlohmann::json& body, std::string& err) {
    err.clear();
    if (!body.is_object()) {
        err = "请求内容不是 JSON 对象";
        return false;
    }
    std::lock_guard<std::mutex> lk(mu_);
    PushConfig next = push_;

    if (body.contains("enabled")) {
        if (!body["enabled"].is_boolean()) { err = "enabled 必须是布尔值"; return false; }
        next.enabled = body["enabled"].get<bool>();
    }
    if (body.contains("clear_webhook") && body["clear_webhook"].is_boolean() &&
        body["clear_webhook"].get<bool>()) {
        next.webhook_url.clear();
        next.enabled = false;
    }
    if (body.contains("webhook_url")) {
        if (!body["webhook_url"].is_string()) { err = "webhook_url 必须是字符串"; return false; }
        std::string v = trim(body["webhook_url"].get<std::string>());
        if (!v.empty()) {
            if (v.find("…") != std::string::npos || v.find("***") != std::string::npos) {
                err = "请填写完整的 Webhook，不能使用掩码占位";
                return false;
            }
            next.webhook_url = v;
        }
    }
    if (body.contains("clear_secret") && body["clear_secret"].is_boolean() &&
        body["clear_secret"].get<bool>()) {
        next.sign_secret.clear();
    }
    if (body.contains("sign_secret")) {
        if (!body["sign_secret"].is_string()) { err = "sign_secret 必须是字符串"; return false; }
        std::string v = trim(body["sign_secret"].get<std::string>());
        if (!v.empty()) {
            if (v.find("…") != std::string::npos || v.find("***") != std::string::npos) {
                err = "请填写完整的加签密钥，不能使用掩码占位";
                return false;
            }
            next.sign_secret = v;
        }
    }
    if (body.contains("min_new_findings")) {
        if (!body["min_new_findings"].is_number_integer()) {
            err = "min_new_findings 必须是整数";
            return false;
        }
        next.min_new_findings = body["min_new_findings"].get<int>();
    }
    if (body.contains("max_per_day")) {
        if (!body["max_per_day"].is_number_integer()) {
            err = "max_per_day 必须是整数";
            return false;
        }
        next.max_per_day = body["max_per_day"].get<int>();
    }
    if (body.contains("timeout_seconds")) {
        if (!body["timeout_seconds"].is_number_integer()) {
            err = "timeout_seconds 必须是整数";
            return false;
        }
        next.timeout_seconds = body["timeout_seconds"].get<int>();
    }

    if (!validate(next, err)) return false;
    if (!config_save_push(cfg_, next, err)) return false;

    push_ = next;
    if (!push_.enabled) jobs_.clear();
    log_line(std::string("[推送] 设置已保存：") + (push_.enabled ? "启用" : "停用") +
             (push_.webhook_url.empty() ? "，未配置 Webhook" : "，Webhook 已配置"));
    return true;
}

bool Notifier::send_test(std::string& err) {
    err.clear();
    PushConfig cfg;
    {
        std::lock_guard<std::mutex> lk(mu_);
        cfg = push_;
    }
    if (cfg.webhook_url.empty()) {
        err = "先填写并保存飞书 Webhook";
        return false;
    }
    if (!is_webhook_url(cfg.webhook_url)) {
        err = "Webhook 格式不对";
        return false;
    }

    PushDigest d;
    d.direction_name = "推送测试";
    d.trigger = "test";
    d.finished_at = now_str("%Y-%m-%d %H:%M");
    d.new_findings = 1;
    d.seconds = 0;
    d.findings.push_back(PushItem{ 0, "测试线索：飞书机器人已经接通。" });

    bool ok = false;
    {
        std::lock_guard<std::mutex> sl(send_mu_);
        ok = send(cfg, d, true, err);
    }
    set_status(ok, "test", ok ? "" : err);
    if (ok) log_line("[推送] 测试消息已发送");
    else log_line("[推送] 测试消息发送失败：" + err);
    return ok;
}

bool Notifier::send(const PushConfig& cfg, const PushDigest& d, bool is_test, std::string& err) {
    err.clear();
    try {
        std::string ts = std::to_string(now_epoch());
        std::string sign = cfg.sign_secret.empty() ? "" : feishu_sign(cfg.sign_secret, ts);
        if (!cfg.sign_secret.empty() && sign.empty()) {
            err = "加签失败：无法初始化 Windows 加密组件";
            return false;
        }
        json body = card_payload(d, is_test, ts, sign);
        HttpResponse r = http_post_json(cfg.webhook_url, body.dump(), cfg.timeout_seconds);
        if (!r.err.empty()) {
            err = "网络失败：" + r.err;
            scrub_secrets(err, cfg);
            return false;
        }
        if (r.status < 200 || r.status >= 300) {
            err = "飞书返回 HTTP " + std::to_string(r.status);
            return false;
        }
        json j = json::parse(r.body, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            err = "飞书返回内容无法解析";
            return false;
        }
        int code = 0;
        if (j.contains("code") && j["code"].is_number()) code = j["code"].get<int>();
        else if (j.contains("StatusCode") && j["StatusCode"].is_number()) code = j["StatusCode"].get<int>();
        if (code != 0) {
            std::string msg;
            if (j.contains("msg") && j["msg"].is_string()) msg = j["msg"].get<std::string>();
            else if (j.contains("StatusMessage") && j["StatusMessage"].is_string())
                msg = j["StatusMessage"].get<std::string>();
            if (code == 19021) err = "飞书签名校验失败，请检查加签密钥";
            else if (code == 19024) err = "飞书关键词校验未通过，请把机器人关键词设为「潜窃」";
            else if (code == 19022) err = "飞书 IP 白名单拒绝了这台电脑，请调整机器人安全设置";
            else if (code == 11232) err = "飞书提示请求过于频繁，稍后再试";
            else {
                err = "飞书返回错误 " + std::to_string(code);
                if (!msg.empty()) err += "：" + utf8_truncate(utf8_sanitize(msg), 120);
            }
            scrub_secrets(err, cfg);
            return false;
        }
        return true;
    } catch (std::exception& ex) {
        err = std::string("发送异常：") + ex.what();
        scrub_secrets(err, cfg);
        return false;
    } catch (...) {
        err = "发送异常";
        return false;
    }
}

void Notifier::worker_loop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [this] { return stop_ || !jobs_.empty(); });
            if (jobs_.empty()) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }

        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> sl(send_mu_);
            ok = send(job.cfg, job.digest, false, err);
            if (!ok && !stop_.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1500));
                if (!stop_.load()) ok = send(job.cfg, job.digest, false, err);
            }
        }
        set_status(ok, "run", ok ? "" : err);
        if (ok) {
            log_line("[推送] 已发送：" + job.digest.direction_name + "（新增 " +
                     std::to_string(job.digest.new_findings) + " 条）");
        } else {
            log_line("[推送] 发送失败：" + err);
        }
    }
}

void Notifier::set_status(bool ok, const std::string& kind, const std::string& error) {
    std::lock_guard<std::mutex> lk(mu_);
    last_at_ = now_str("%Y-%m-%d %H:%M:%S");
    last_ok_ = ok;
    last_kind_ = kind;
    last_error_ = error;
    if (ok && kind == "run") {
        std::string today = now_str("%Y-%m-%d");
        if (status_day_ != today) {
            status_day_ = today;
            sent_today_ = 0;
        }
        ++sent_today_;
    }
}

} // namespace qq
