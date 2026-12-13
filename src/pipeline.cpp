// src/pipeline.cpp — 采集 / 简讯生成 / 详解 / 日报 / 偏好画像
#include "pipeline.h"
#include "browser.h"
#include <map>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include "json_out.h"
#include "util.h"
#include "http_client.h"
#include "infra_client.h"
#include "feed.h"
#include <cstdarg>
#include <cstdio>
#include <map>
#include <chrono>
#include <algorithm>

using nlohmann::json;

namespace qq {

static std::string sf(const char* f, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof(b), f, ap);
    va_end(ap);
    return b;
}

static json sys_user_msgs(const std::string& sys, const std::string& user) {
    json m = json::array();
    m.push_back({ {"role", "system"}, {"content", sys} });
    m.push_back({ {"role", "user"}, {"content", user} });
    return m;
}

static const char* kCats[] = { "AI·大模型","芯片·硬件","软件·开发","网络安全","科学前沿","互联网·公司","政策·产业","游戏","其他" };
static bool valid_cat(const std::string& c) {
    for (auto k : kCats) if (c == k) return true;
    return false;
}

static const char* kSysSummarize =
    "你是科技新闻编辑，把多条科技新闻分别整理成中文简讯。必须输出 JSON 对象："
    "{\"briefs\":[{\"i\":1,\"title_cn\":\"…\",\"summary\":\"…\",\"category\":\"…\",\"tags\":[\"…\"],\"importance\":3,\"emoji\":\"🎮\"}]}，"
    "不要输出 JSON 之外的任何文字。要求："
    "1) title_cn：中文标题；原文是中文就稍作润色，英文译成自然中文；"
    "2) summary：2~3 句，讲清“发生了什么 + 为什么重要”，不要空话套话；"
    "3) category 从以下选唯一最合适的一项：[AI·大模型, 芯片·硬件, 软件·开发, 网络安全, 科学前沿, 互联网·公司, 政策·产业, 游戏, 其他]；"
    "（游戏与二次元相关内容——如原神、绝区零、崩坏：星穹铁道、明日方舟：终末地等游戏动态——归入「游戏」）；"
    "4) tags：5~8 个准确的中文标签，混合“主题 / 公司或机构 / 技术点 / 影响面”四类，要具体（如“开源模型”“端侧推理”“数据安全”），"
    "不写空泛词（如“科技”“新闻”“资讯”）；准确优先于数量；"
    "5) importance：1~5 的整数（5=重大突破/全行业影响，3=值得关注的日常动态，1=一般消息）；"
    "6) emoji：选一个最能代表这条新闻的表情符号，只填一个（如 🚀 🧠 💾 🛡️ 🎮）。";

static const char* kSysDetail =
    "你是科技编辑，负责把一篇科技文章改写成“外行也能读懂”的详细解读。读者是关注科技与游戏的中文读者：懂一点编程、关心科技动态，但不是专业研究者。"
    "输出 JSON：{\"body_md\":\"…\",\"key_points\":[\"3~6 条\"],\"glossary\":[{\"term\":\"术语\",\"explain\":\"一句大白话\"}],"
    "\"difficulty\":\"入门|进阶|专业\"}。"
    "body_md 是 600~900 字的 Markdown：先说“这件事是什么”，再说“为什么重要、影响谁、和我们有什么关系”；"
    "把过于专业的术语替换成日常语言，无法替换的关键术语就地用括号里一句大白话解释；不要编造原文没有的事实与数字；"
    "不确定的地方用“可能/据报道”的措辞；语言自然，不要套话。";

static const char* kSysDigest =
    "你是科技简报主编。根据今日简讯列表写一份中文“今日科技汇总”，必须输出 JSON：{\"body_md\":\"…\"}。"
    "body_md 用 Markdown：开头 1~2 句总述今天最重要的事；然后按分类分小节（## 分类名），每节用列表列要闻，"
    "格式：- **标题**：一句话要点（来源）；结尾一段“趋势观察”。只引用列表里真实存在的标题与来源，不要编造。";

static const char* kSysBlurb =
    "你是用户兴趣分析师。根据统计数据，写一段 2~3 句的中文“用户偏好画像”：概括他关注的方向、偏好与阅读习惯。"
    "直接输出这段文字本身（不要 JSON、不要标题），语气客观，不要用“您”。";

// ================= 生命周期 =================
Pipeline::~Pipeline() {
    stop_auto();
    if (refresh_thread_.joinable()) refresh_thread_.join();
}

void Pipeline::start_refresh(bool model_work) {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) return;
    {
        std::lock_guard<std::mutex> lk(st_mu_);
        phase_ = "准备";
        message_ = "";
    }
    done_ = 0;
    total_ = 0;
    if (refresh_thread_.joinable()) refresh_thread_.join();   // 回收上一轮已结束的线程
    refresh_thread_ = std::thread([this, model_work]() { refresh_worker(model_work); });
}

void Pipeline::run_refresh_blocking() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        add_log("已有采集任务在运行");
        return;
    }
    {
        std::lock_guard<std::mutex> lk(st_mu_);
        phase_ = "准备";
        message_ = "";
    }
    done_ = 0;
    total_ = 0;
    refresh_worker(true);
}

void Pipeline::add_log(const std::string& m) {
    {
        std::lock_guard<std::mutex> lk(st_mu_);
        log_.push_back({ now_str("%H:%M:%S"), m });
        if (log_.size() > 60) log_.pop_front();
    }
    log_line(m);
}

json Pipeline::status_json() {
    std::lock_guard<std::mutex> lk(st_mu_);
    json j;
    j["state"] = running_.load() ? "running" : "idle";
    j["phase"] = phase_;
    j["done"] = done_.load();
    j["total"] = total_.load();
    j["message"] = message_;
    j["last_finished_at"] = last_finished_.empty() ? store_.kv_get("last_refresh_at") : last_finished_;
    json logs = json::array();
    for (auto& l : log_) logs.push_back({ {"ts", l.first}, {"msg", l.second} });
    j["log"] = logs;
    return j;
}

// ================= 一轮采集 =================
void Pipeline::refresh_worker(bool model_work) {
    try {
        add_log("开始一轮采集…");
        auto t0 = std::chrono::steady_clock::now();

        // 1) 同步信息源清单（sources.json 为准）并并发抓取
        auto defs = sources_load(cfg_.sources_path);
        if (!defs.empty()) store_.sync_sources(defs);
        std::unordered_map<std::string, SourceDef> defmap;
        for (auto& d : defs) defmap[d.url] = d;
        auto srcs = store_.enabled_sources();
        int refresh_round = 1;
        try { refresh_round = std::stoi(store_.kv_get("refresh_round")) + 1; } catch (...) {}
        if (refresh_round < 1) refresh_round = 1;
        store_.kv_set("refresh_round", std::to_string(refresh_round));
        total_ = (int)srcs.size();
        done_ = 0;
        {
            std::lock_guard<std::mutex> lk(st_mu_);
            phase_ = "采集";
        }

        std::atomic<int> idx{ 0 }, ok_cnt{ 0 }, fail_cnt{ 0 }, new_cnt{ 0 };
        int nthreads = std::max(1, std::min(cfg_.crawler.threads, (int)srcs.size()));
        std::vector<std::thread> pool;
        for (int t = 0; t < nthreads; ++t) {
            pool.emplace_back([&]() {
                while (true) {
                    int i = idx.fetch_add(1);
                    if (i >= (int)srcs.size()) break;
                    const SourceDef& s = srcs[i];
                    if (s.fail_streak >= 5 && refresh_round % 4 != 0) {
                        add_log("跳过退避源：" + s.name + "（连续失败 " + std::to_string(s.fail_streak) + " 次）");
                        done_++;
                        continue;
                    }
                    // 浏览器源：走常驻 Playwright 小工渲染 + AI 抽取
                    std::string fmode = "http";
                    {
                        auto dit = defmap.find(s.url);
                        if (dit != defmap.end() && !dit->second.fetch_mode.empty()) fmode = dit->second.fetch_mode;
                    }
                    if (fmode == "browser") {
                        std::string berr;
                        int bcnt = ingest_browser_source(s, berr);
                        if (bcnt <= 0 && !berr.empty()) {
                            store_.update_source_fetch(s.id, "fail", berr);
                            fail_cnt++;
                            add_log("采集失败：" + s.name + " — " + utf8_truncate(berr, 60));
                        } else {
                            store_.update_source_fetch(s.id, "ok:browser+" + std::to_string(bcnt), "");
                            new_cnt += bcnt;
                            ok_cnt++;
                        }
                        done_++;
                        continue;
                    }
                    HttpResponse r = is_allowed_rsshub_url(s.url, cfg_.crawler.rsshub_url)
                        ? http_get_local(s.url, cfg_.crawler.timeout_seconds, cfg_.crawler.user_agent, {}, cfg_.crawler.rsshub_url)
                        : http_get(s.url, cfg_.crawler.timeout_seconds, cfg_.crawler.user_agent);
                    if (!r.ok()) {
                        std::string es = r.err.empty() ? ("HTTP " + std::to_string(r.status)) : r.err;
                        store_.update_source_fetch(s.id, "fail", es);
                        fail_cnt++;
                        add_log("采集失败：" + s.name + " — " + utf8_truncate(es, 60));
                        done_++;
                        continue;
                    }
                    auto items = parse_feed(r.body, s.url);
                    int cnt = 0;
                    int cap = cfg_.crawler.max_items_per_feed;
                    for (size_t k = 0; k < items.size() && (int)k < cap; ++k) {
                        if (trim(items[k].title).empty() || trim(items[k].link).empty()) continue;
                        ItemRow it;
                        it.source_id = s.id;
                        it.title = trim(items[k].title);
                        it.link = trim(items[k].link);
                        it.guid = items[k].guid;
                        it.author = items[k].author;
                        it.pub_raw = items[k].pub_raw;
                        it.pub_ts = items[k].pub_ts;
                        it.content = utf8_truncate(items[k].content, 200000);
                        if (store_.insert_item(it) > 0) cnt++;
                    }
                    store_.update_source_fetch(s.id, "ok:" + std::to_string((int)items.size()), "");
                    new_cnt += cnt;
                    ok_cnt++;
                    done_++;
                }
            });
        }
        for (auto& th : pool) th.join();
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        add_log(sf("采集完成：%d 源成功 / %d 失败，新增条目 %d，耗时 %.1f 秒",
                   (int)ok_cnt, (int)fail_cnt, (int)new_cnt, secs));

        // 2) 生成简讯：只跟手动采集走。定时采集只负责给研究台补充条目，
        // 旧资讯界面已隐藏，不能再让本地模型每小时自动总结一轮。
        int made = 0;
        if (!model_work) {
            add_log("定时采集：只更新条目，跳过简讯 / 画像 / 日报生成");
        } else {
            if (router_.ready("summarize")) {
                {
                    std::lock_guard<std::mutex> lk(st_mu_);
                    phase_ = "生成简讯";
                }
                done_ = 0;
                auto un = store_.unsummarized_items(cfg_.llm.max_summarize);
                total_ = (int)un.size();
                if (!un.empty()) {
                    add_log(sf("待生成简讯 %d 条（最多每轮 %d 条）…", (int)un.size(), cfg_.llm.max_summarize));
                    made = summarize_items(un);
                } else {
                    add_log("没有新条目需要生成简讯");
                }
            } else {
                add_log("未配置 LLM api_key，跳过简讯生成");
            }

            // 3) 偏好画像 & 自动日报
            recompute_profile_and_maybe_blurb();
            int hour = 0;
            try { hour = std::stoi(now_str("%H")); } catch (...) {}
            if (cfg_.digest.auto_daily && router_.ready("digest") && hour >= cfg_.digest.auto_hour) {
                std::string today = now_str("%Y-%m-%d");
                std::string b, c;
                if (!store_.get_digest(today, b, c) && store_.count_today_new() >= 3) {
                    std::string err;
                    generate_digest(today, err);
                    add_log(err.empty() ? "已自动生成今日汇总" : ("今日汇总生成失败：" + err));
                }
            }
        }

        {
            std::lock_guard<std::mutex> lk(st_mu_);
            phase_ = "完成";
            message_ = sf("源 %d 成功/%d 失败 · 新增条目 %d · 生成简讯 %d",
                          (int)ok_cnt, (int)fail_cnt, (int)new_cnt, made);
            last_finished_ = now_str("%Y-%m-%d %H:%M:%S");
        }
        store_.kv_set("last_refresh_at", now_str("%Y-%m-%d %H:%M:%S"));
        archive_old_days();   // 把非当天简讯归档为一天一个文件
        add_log("一轮采集结束");
    } catch (std::exception& e) {
        add_log(std::string("采集线程异常：") + e.what());
        std::lock_guard<std::mutex> lk(st_mu_);
        phase_ = "出错";
    } catch (...) {
        add_log("采集线程未知异常");
        std::lock_guard<std::mutex> lk(st_mu_);
        phase_ = "出错";
    }
    running_ = false;
}

// ================= 浏览器源：抓取 + AI 抽取 =================
static const char* kSysExtract =
    "你是网页信息抽取器。用户给出一段网页正文（来自新闻/公告页面），请提取其中的「新闻/公告条目」列表，输出 JSON："
    "{\"items\":[{\"title\":\"条目标题\",\"date\":\"YYYY-MM-DD 或 MM-DD 或空\",\"summary\":\"一句话摘要，不超过 80 字，或空\"}]}。"
    "规则：1) 只要真正的新闻/公告/活动条目，跳过导航、菜单、登录提示、广告、页脚和推荐位；"
    "2) 标题尽量沿用原文，不要编造；3) 最多 20 条，按页面出现顺序；4) 没有条目就输出 {\"items\":[]}；"
    "5) 原文是英文则把标题翻成简体中文。";

static std::string fnv_hex(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[24];
    snprintf(buf, sizeof(buf), "%016llx", h);
    return buf;
}

static long long loose_date_ts(const std::string& raw) {
    std::string t;
    for (char c : raw) {
        if ((c >= '0' && c <= '9') || c == '-') t.push_back(c);
        else if (!t.empty()) break;
    }
    int y = 0, m = 0, d = 0;
    if (sscanf(t.c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
    } else if (sscanf(t.c_str(), "%d-%d", &m, &d) == 2) {
        y = atoi(now_str("%Y").c_str());
        int curm = atoi(now_str("%m").c_str());
        if (m > curm) y -= 1;
    } else {
        return 0;
    }
    if (y < 2000 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT12:00:00+08:00", y, m, d);
    return parse_feed_date(buf);
}

int Pipeline::ingest_browser_source(const SourceDef& src, std::string& err) {
    err.clear();
    if (!browser_.script_exists()) {
        err = "浏览器小工脚本缺失（tools/browser/browser_fetch.js）";
        return 0;
    }
    if (is_private_url(src.url) && !is_allowed_rsshub_url(src.url, cfg_.crawler.rsshub_url)) {
        err = "信息源地址指向内网，已拒绝";
        return 0;
    }
    std::string final_url;
    std::string text = browser_.fetch_text(src.url, src.wait_selector, err, &final_url);
    if (!final_url.empty() && is_private_url(final_url) && !is_allowed_rsshub_url(final_url, cfg_.crawler.rsshub_url)) {
        err = "页面重定向到内网地址，已拒绝";
        return 0;
    }
    if (text.empty()) {
        if (err.empty()) err = "页面没有正文";
        return 0;
    }
    if (text.size() < 80) {
        err = "页面正文过短（可能需要登录或页面改版）";
        return 0;
    }

    std::string user = "来源：" + src.name + "\n页面：" + src.url + "\n\n网页正文：\n" + utf8_truncate(text, 12000);
    json msgs = sys_user_msgs(kSysExtract, user);
    LlmUsage usg;
    std::string out = router_.chat("extract", msgs, true, err, &usg);
    if (out.empty()) return 0;

    json j = json::parse(extract_json_block(out), nullptr, false);
    if (!j.is_object() || !j.contains("items") || !j["items"].is_array()) {
        err = "抽取结果 JSON 解析失败";
        return 0;
    }
    int made = 0;
    int cap = cfg_.crawler.max_items_per_feed;
    int k = 0;
    for (auto& e : j["items"]) {
        if (k >= cap) break;
        if (!e.is_object()) continue;
        std::string title = trim(e.value("title", std::string("")));
        if (title.empty()) continue;
        std::string summary = trim(e.value("summary", std::string("")));
        std::string dstr = trim(e.value("date", std::string("")));
        ItemRow it;
        it.source_id = src.id;
        it.title = utf8_truncate(title, 300);
        it.link = src.url + "#" + fnv_hex(it.title);   // 页内条目无独立链接：标题哈希做去重键
        it.guid = it.link;
        it.pub_raw = dstr;
        it.pub_ts = loose_date_ts(dstr);
        it.content = summary;
        if (store_.insert_item(it) > 0) {
            made++;
            k++;
        }
    }
    return made;
}

// ================= 批量生成简讯 =================
int Pipeline::summarize_items(const std::vector<ItemRow>& items) {
    int made = 0;
    int B = std::max(1, cfg_.llm.batch_size);
    std::map<long long, std::string> snames;
    for (auto& s : store_.list_sources()) snames[s.id] = s.name;

    for (size_t off = 0; off < items.size(); off += B) {
        size_t end = std::min(items.size(), off + (size_t)B);
        json arr = json::array();
        for (size_t k = off; k < end; ++k) {
            const ItemRow& it = items[k];
            std::string text = html_to_text(it.content);
            text = utf8_truncate(text, 600);
            json e;
            e["i"] = (int)(k - off) + 1;
            e["source"] = snames.count(it.source_id) ? snames[it.source_id] : "";
            e["title"] = utf8_truncate(it.title, 200);
            e["content"] = text;
            arr.push_back(e);
        }
        json msgs = sys_user_msgs(kSysSummarize, arr.dump());
        std::string err;
        LlmUsage usg;
        std::string out = router_.chat("summarize", msgs, true, err, &usg);
        if (out.empty()) {
            add_log("简讯生成失败（" + utf8_truncate(err, 80) + "），这批稍后重试");
            for (size_t k = off; k < end; ++k) store_.bump_item_attempts(items[k].id);
            done_ += (int)(end - off);
            continue;
        }

        json j = json::parse(extract_json_block(out), nullptr, false);
        json briefs = json::array();
        if (j.is_object() && j.contains("briefs") && j["briefs"].is_array()) briefs = j["briefs"];
        else if (j.is_array()) briefs = j;

        std::map<int, json> by_i;
        for (auto& b : briefs) {
            if (b.is_object() && b.contains("i")) {
                try { by_i[b["i"].get<int>()] = b; } catch (...) {}
            }
        }

        for (size_t k = off; k < end; ++k) {
            const ItemRow& it = items[k];
            int key = (int)(k - off) + 1;
            auto f = by_i.find(key);
            if (f == by_i.end()) { store_.bump_item_attempts(it.id); continue; }
            const json& b = f->second;

            std::string title = b.value("title_cn", "");
            if (trim(title).empty()) title = it.title;
            std::string summary = b.value("summary", "");
            std::string cat = b.value("category", "其他");
            if (!valid_cat(cat)) cat = "其他";
            json tags = json::array();
            if (b.contains("tags") && b["tags"].is_array()) {
                std::vector<std::string> seen;
                for (auto& t : b["tags"]) {
                    if (!t.is_string()) continue;
                    std::string tag = trim(t.get<std::string>());
                    if (tag.empty() || tag.size() > 20) continue;
                    if (std::find(seen.begin(), seen.end(), tag) != seen.end()) continue;
                    seen.push_back(tag);
                    if (tags.size() < 10) tags.push_back(tag);
                }
            }
            int imp = b.value("importance", 3);
            if (imp < 1) imp = 1;
            if (imp > 5) imp = 5;
            std::string emoji;
            if (b.contains("emoji") && b["emoji"].is_string()) emoji = trim(b["emoji"].get<std::string>());
            emoji = utf8_truncate(emoji, 16);
            if (store_.insert_brief(it.id, utf8_truncate(title, 300), utf8_truncate(summary, 1200),
                                    cat, tags.dump(), imp, emoji) > 0) {
                store_.mark_item_summarized(it.id);
                made++;
            } else {
                store_.bump_item_attempts(it.id);
            }
        }
        done_ += (int)(end - off);
    }
    return made;
}

// ================= 详解 =================
json Pipeline::generate_detail(long long brief_id, std::string& err) {
    err.clear();
    bool found = false;
    BriefRow b = store_.get_brief(brief_id, found);
    if (!found) { err = "简讯不存在"; return json(); }
    DetailRow d = store_.get_detail(brief_id);
    if (d.exists) return detail_json(d);
    if (!router_.ready("detail")) { err = "没有可用模型"; return json(); }

    // 正文来源：feed 自带内容优先；太短再抓原文页
    std::string content = utf8_sanitize(html_to_text(store_.get_item_content(b.item_id, 60000)));
    if (content.size() < 200 && !b.source_url.empty()) {
        HttpResponse r = http_get(b.source_url, 25, cfg_.crawler.user_agent);
        if (r.ok()) {
            std::string t = html_to_text(r.body);
            if (t.size() > content.size()) content = t;
        }
    }
    content = utf8_truncate(content, 7000);
    if (content.size() < 50) content = b.summary; // 兜底

    std::string user = "标题：" + b.title + "\n来源：" + b.source_name + "\n发布时间：" + b.published +
        "\n标签：" + b.tags_json + "\n原文内容（可能被截断）：\n" + content;
    json msgs = sys_user_msgs(kSysDetail, user);
    LlmUsage usg;
    std::string out = router_.chat("detail", msgs, true, err, &usg);
    if (out.empty()) return json();

    json j = json::parse(extract_json_block(out), nullptr, false);
    std::string body, diff = "进阶";
    std::string kp = "[]", gl = "[]";
    if (j.is_object()) {
        body = j.value("body_md", "");
        if (j.contains("key_points") && j["key_points"].is_array()) kp = j["key_points"].dump();
        if (j.contains("glossary") && j["glossary"].is_array()) gl = j["glossary"].dump();
        diff = j.value("difficulty", diff);
    }
    if (trim(body).empty()) body = out; // 解析失败用原始输出兜底
    store_.upsert_detail(brief_id, body, kp, gl, diff);
    add_log("已生成详解：" + utf8_truncate(b.title, 40));
    DetailRow d2 = store_.get_detail(brief_id);
    return detail_json(d2);
}

// ================= 每日汇总 =================
json Pipeline::generate_digest(const std::string& date_in, std::string& err) {
    err.clear();
    std::string date = date_in;
    if (date.empty() || date == "today") date = now_str("%Y-%m-%d");
    auto rows = store_.briefs_of_day(date, 40);
    if (rows.empty()) { err = "当天还没有简讯"; return json(); }
    if (!router_.ready("digest")) { err = "没有可用模型"; return json(); }

    json arr = json::array();
    for (auto& r : rows) {
        json e;
        e["title"] = r.title;
        e["summary"] = r.summary;
        e["category"] = r.category;
        e["source"] = r.source_name;
        e["importance"] = r.importance;
        json tags = json::parse(r.tags_json, nullptr, false);
        e["tags"] = tags.is_array() ? tags : json::array();
        arr.push_back(e);
    }
    std::string blurb = store_.get_profile_blurb();
    std::string sys = std::string(kSysDigest) + (blurb.empty() ? "" : ("\n（用户偏好画像，供参考：" + blurb + "）"));
    json msgs = sys_user_msgs(sys, arr.dump());
    LlmUsage usg;
    std::string out = router_.chat("digest", msgs, true, err, &usg);
    if (out.empty()) return json();

    json j = json::parse(extract_json_block(out), nullptr, false);
    std::string body = j.is_object() ? j.value("body_md", "") : "";
    if (trim(body).empty()) body = out;
    store_.save_digest(date, body);

    json res;
    res["date"] = date;
    res["body_md"] = body;
    return res;
}

// ================= 偏好画像 =================
// 攒够样本再更新：标签权重每新增 10 条交互才重算一次
static const long long kProfileMinSamples = 10;
// AI 文案：距上次生成 ≥24 小时，且期间新增 ≥20 条样本，才重新生成
static const long long kBlurbMinSamples = 20;

static long long meta_ll(Store& s, const char* k) {
    std::string v = s.kv_get(k);
    return v.empty() ? 0 : std::atoll(v.c_str());
}

bool Pipeline::recompute_profile(bool force) {
    long long last = meta_ll(store_, "profile_event_id");
    long long fresh = store_.count_events_after(last);
    std::string blurb = store_.get_profile_blurb();
    if (!force && !blurb.empty() && fresh < kProfileMinSamples) return false;   // 样本不够，先攒着

    auto tags = store_.tag_weights();
    auto cats = store_.cat_weights();
    json tj = json::array(), cj = json::array();
    for (auto& kv : tags) tj.push_back({ {"tag", kv.first}, {"score", kv.second} });
    for (auto& kv : cats) cj.push_back({ {"name", kv.first}, {"score", kv.second} });
    store_.save_profile(tj.dump(), cj.dump(), blurb);
    store_.kv_set("profile_event_id", std::to_string(store_.max_event_id()));
    store_.kv_set("profile_samples", std::to_string(store_.profile_sample_count()));
    return true;
}

void Pipeline::recompute_profile_and_maybe_blurb() {
    long long last = meta_ll(store_, "profile_event_id");
    long long fresh = store_.count_events_after(last);
    std::string old = store_.get_profile_blurb();
    bool tags_due = old.empty() || fresh >= kProfileMinSamples;

    auto tags = store_.tag_weights();
    auto cats = store_.cat_weights();
    json tj = json::array(), cj = json::array();
    for (auto& kv : tags) tj.push_back({ {"tag", kv.first}, {"score", kv.second} });
    for (auto& kv : cats) cj.push_back({ {"name", kv.first}, {"score", kv.second} });

    std::string blurb_at = store_.kv_get("profile_blurb_at");
    std::string blurb_ev = store_.kv_get("profile_blurb_event_id");
    bool due = old.empty();
    if (!due && blurb_at.empty()) {
        due = true;                                   // 老库没有文案时间戳：本次升级后重写一次
    } else if (!due) {
        long long t = parse_feed_date(blurb_at);
        bool old_enough = (t > 0 && now_epoch() - t > 24 * 3600LL);
        long long blurb_last = blurb_ev.empty() ? 0 : std::atoll(blurb_ev.c_str());
        due = old_enough && (store_.count_events_after(blurb_last) >= kBlurbMinSamples);
    }

    std::string blurb = old;
    bool blurb_changed = false;
    if (due && router_.ready("profile") && (!tags.empty() || !cats.empty())) {
        auto starred = store_.starred_titles(12);
        std::string u = "高频标签（含权重）：";
        for (size_t i = 0; i < tags.size() && i < 15; ++i) u += tags[i].first + "(" + sf("%.1f", tags[i].second) + ") ";
        u += "\n关注分类：";
        for (size_t i = 0; i < cats.size() && i < 6; ++i) u += cats[i].first + "(" + sf("%.0f", cats[i].second) + ") ";
        if (!starred.empty()) {
            u += "\n他特别收藏过：";
            for (auto& t : starred) u += "《" + t + "》 ";
        }
        json msgs = sys_user_msgs(kSysBlurb, u);
        std::string err;
        LlmUsage usg;
        std::string out = router_.chat("profile", msgs, false, err, &usg);
        if (!trim(out).empty()) {
            blurb = utf8_truncate(trim(out), 600);
            store_.kv_set("profile_blurb_at", now_str("%Y-%m-%d %H:%M:%S"));
            store_.kv_set("profile_blurb_event_id", std::to_string(store_.max_event_id()));
            add_log("已更新偏好画像（攒够 " + std::to_string(kBlurbMinSamples) + " 条新样本）");
            blurb_changed = true;
        }
    }

    if (tags_due || blurb_changed) {
        store_.save_profile(tj.dump(), cj.dump(), blurb);
        if (tags_due) {
            store_.kv_set("profile_event_id", std::to_string(store_.max_event_id()));
            store_.kv_set("profile_samples", std::to_string(store_.profile_sample_count()));
        }
    }
}

// ================= 按天归档 =================
static std::string day_label(const std::string& iso) {
    if (iso.size() < 10) return iso;
    int y = atoi(iso.substr(0, 4).c_str());
    int m = atoi(iso.substr(5, 2).c_str());
    int d = atoi(iso.substr(8, 2).c_str());
    char buf[32];
    snprintf(buf, sizeof(buf), "%d年%d月%d日", y, m, d);
    return buf;
}

static bool build_day_archive(Store& store, const std::string& day, std::vector<BriefRow>& rows,
                              std::string& md, std::string& js) {
    std::stable_sort(rows.begin(), rows.end(), [](const BriefRow& a, const BriefRow& b) {
        if (a.importance != b.importance) return a.importance > b.importance;
        return a.pub_ts > b.pub_ts;
    });
    std::string dg_body, dg_created;
    bool has_dg = store.get_digest(day, dg_body, dg_created);

    json out;
    out["app"] = "潜窃";
    out["date"] = day;
    out["generated_at"] = now_str("%Y-%m-%d %H:%M:%S");
    out["count"] = (int)rows.size();
    if (has_dg) out["digest"] = dg_body;

    md.clear();
    md += "# 潜窃日报 · " + day_label(day) + "\n\n";
    md += "> 共 " + std::to_string(rows.size()) + " 条简讯 · 归档于 " + now_str("%Y-%m-%d %H:%M") + "\n\n";
    if (has_dg && !dg_body.empty()) md += "## 当日汇总\n\n" + dg_body + "\n\n---\n\n";

    static const char* kOrder[] = { "AI·大模型","芯片·硬件","软件·开发","网络安全","科学前沿","互联网·公司","政策·产业","游戏","其他" };
    std::map<std::string, std::vector<const BriefRow*>> bycat;
    for (auto& r : rows) bycat[r.category.empty() ? "其他" : r.category].push_back(&r);
    std::vector<std::string> cats;
    for (auto k : kOrder) if (bycat.count(k)) cats.push_back(k);
    for (auto& kv : bycat) if (std::find(cats.begin(), cats.end(), kv.first) == cats.end()) cats.push_back(kv.first);

    json jitems = json::array();
    for (auto& cat : cats) {
        auto& list = bycat[cat];
        md += "## " + cat + "（" + std::to_string(list.size()) + " 条）\n\n";
        for (auto* pr : list) {
            const BriefRow& r = *pr;
            md += "### " + (r.emoji.empty() ? std::string() : (r.emoji + " ")) + r.title + "\n";
            md += "- 来源：[" + r.source_name + "](" + r.source_url + ") · " + r.published +
                  " · 重要度 " + std::to_string(r.importance) + "/5";
            if (r.starred) md += " · ⭐收藏";
            md += "\n";
            json tags = json::parse(r.tags_json, nullptr, false);
            if (tags.is_array() && !tags.empty()) {
                md += "- 标签：";
                for (auto& t : tags) if (t.is_string()) md += "`" + t.get<std::string>() + "` ";
                md += "\n";
            }
            md += "- 摘要：" + r.summary + "\n";
            DetailRow d = store.get_detail(r.id);
            if (d.exists) {
                md += "\n#### 通俗详解\n\n" + d.body_md + "\n\n";
                json kp = json::parse(d.keypoints_json, nullptr, false);
                if (kp.is_array() && !kp.empty()) {
                    md += "**要点**\n\n";
                    for (auto& p : kp) if (p.is_string()) md += "- " + p.get<std::string>() + "\n";
                    md += "\n";
                }
                json gl = json::parse(d.glossary_json, nullptr, false);
                if (gl.is_array() && !gl.empty()) {
                    md += "**术语表**\n\n";
                    for (auto& g : gl)
                        if (g.is_object()) md += "- **" + g.value("term", "") + "** —— " + g.value("explain", "") + "\n";
                    md += "\n";
                }
            }
            md += "\n---\n\n";

            json ji;
            ji["id"] = r.id;
            ji["title"] = r.title;
            ji["emoji"] = r.emoji;
            ji["category"] = r.category;
            ji["tags"] = tags.is_array() ? tags : json::array();
            ji["importance"] = r.importance;
            ji["read"] = r.read != 0;
            ji["starred"] = r.starred != 0;
            ji["source"] = { {"name", r.source_name}, {"official", r.source_official != 0}, {"url", r.source_url} };
            ji["published"] = r.published;
            ji["created_at"] = r.created_at;
            ji["summary"] = r.summary;
            if (d.exists) {
                json kp = json::parse(d.keypoints_json, nullptr, false);
                json gl = json::parse(d.glossary_json, nullptr, false);
                ji["detail"] = {
                    {"body_md", d.body_md},
                    {"key_points", kp.is_array() ? kp : json::array()},
                    {"glossary", gl.is_array() ? gl : json::array()},
                    {"difficulty", d.difficulty}
                };
            } else {
                ji["detail"] = nullptr;
            }
            ji["content"] = utf8_sanitize(store.get_item_content(r.item_id, 8000));
            jitems.push_back(ji);
        }
    }
    out["items"] = jitems;
    js = out.dump(2, ' ', false) + "\n";
    return true;
}

void Pipeline::archive_old_days() {
    if (archiving_.exchange(true)) return;   // 防重入
    struct Guard { std::atomic<bool>& a; ~Guard() { a = false; } } g{ archiving_ };
    std::string today = now_str("%Y-%m-%d");
    auto rows = store_.unarchived_briefs();
    std::map<std::string, std::vector<BriefRow>> by_day;
    for (auto& r : rows) {
        std::string d = r.day;
        if (d.empty() || d >= today) continue;   // 只归档早于今天的
        by_day[d].push_back(std::move(r));
    }
    if (by_day.empty()) return;
    if (!ensure_dir(cfg_.archive_dir)) { add_log("归档目录创建失败：" + cfg_.archive_dir); return; }
    int days = 0, total = 0;
    for (auto& kv : by_day) {
        std::string md, js;
        if (!build_day_archive(store_, kv.first, kv.second, md, js)) continue;
        std::string base = cfg_.archive_dir + "/" + kv.first;
        if (!file_write(base + ".md", md)) { add_log("归档写入失败：" + base + ".md"); continue; }
        file_write(base + ".json", js);
        std::vector<long long> ids;
        for (auto& b : kv.second) ids.push_back(b.id);
        store_.mark_briefs_archived(ids);
        days++;
        total += (int)kv.second.size();
    }
    if (days > 0) add_log(sf("已归档 %d 天 · %d 条 → 归档/ 目录", days, total));
}

// ================= 自动刷新线程 =================
void Pipeline::start_auto_thread() {
    auto_stop_ = false;
    auto_thread_ = std::thread([this]() {
        long long last_run = now_epoch();
        while (!auto_stop_.load()) {
            for (int i = 0; i < 5 && !auto_stop_.load(); ++i)
                std::this_thread::sleep_for(std::chrono::seconds(1));
            if (auto_stop_.load()) break;
            int mins = cfg_.crawler.auto_refresh_minutes;
            if (mins <= 0) continue;
            long long now = now_epoch();
            if (now - last_run >= (long long)mins * 60 && !running_.load()) {
                add_log(sf("自动采集触发（间隔 %d 分钟）", mins));
                start_refresh(false);   // 定时采集不跑模型
                last_run = now;
            }
        }
    });
}
void Pipeline::stop_auto() {
    auto_stop_ = true;
    if (auto_thread_.joinable()) auto_thread_.join();
}

} // namespace qq
