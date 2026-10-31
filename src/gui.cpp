// src/gui.cpp — 原生桌面界面：Win32 + OpenGL3 + Dear ImGui
// 结构：窗口/GL/字体/主题初始化 + 主循环 + 数据动作 + 顶栏/状态栏/Toast/汇总模态
#include "gui.h"
#include "util.h"
#include "server.h"
#include "json.hpp"
#include "imgui.h"
#include "imgui_stdlib.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl3.h"
#include "qrcodegen.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdlib>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <GL/gl.h>
// 官方套路：WndProcHandler 的声明在头文件里被 #if 0 屏蔽，需要自行声明
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>

using nlohmann::json;

namespace qq {

static double now_sec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// ---------------- 视觉工具 ----------------
float gui_anim(GuiState& S, unsigned int id, float target, float speed) {
    float* slot = nullptr;
    for (auto& kv : S.anims) if (kv.first == id) { slot = &kv.second; break; }
    if (!slot) {
        if (S.anims.size() > 512) S.anims.clear();
        S.anims.push_back({ id, 0.0f });
        slot = &S.anims.back().second;
    }
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.1f) dt = 0.1f;
    float k = 1.0f - expf(-speed * dt);
    *slot += (target - *slot) * k;
    if (fabsf(*slot - target) < 0.002f) *slot = target;
    return *slot;
}

// 像素级缓动：指数逼近 + 收敛阈值，可中断（每帧从当前值继续）
static float approach_px(float cur, float target, float speed) {
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.1f) dt = 0.1f;
    float k = 1.0f - expf(-speed * dt);
    float v = cur + (target - cur) * k;
    if (fabsf(v - target) < 0.35f) v = target;
    return v;
}

void shadow_round(ImDrawList* dl, float x0, float y0, float x1, float y1, float rounding, float dy, int layers, float alpha) {
    if (alpha <= 0.002f || layers < 1) return;
    for (int i = layers; i >= 1; --i) {
        float grow = (float)i * 1.7f;
        float a = alpha * (1.0f - (float)(i - 1) / (float)layers) * 0.55f;
        dl->AddRectFilled(ImVec2(x0 - grow, y0 - grow + dy), ImVec2(x1 + grow, y1 + grow + dy),
                          IM_COL32(20, 20, 16, (int)(a * 255.0f)), rounding + grow);
    }
}

// ---------------- 颜色 ----------------
static ImU32 U32(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
static ImVec4 V4(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }

static const ImU32 kInk = 0;
#define C_INK      U32(17, 17, 16)
#define C_INK2     U32(110, 110, 104)
#define C_INK3     U32(110, 110, 104)
#define C_ACCENT   U32(255, 77, 0)
#define C_ACCENT_S U32(255, 240, 233)
#define C_OK       U32(14, 138, 95)
#define C_OK_BG    U32(231, 244, 238)
#define C_LINE     U32(236, 236, 231)
#define C_BLACK    U32(17, 17, 16)
#define C_PANEL    U32(255, 255, 255)

// 字体作用域小工具（ImGui 1.92+: PushFont(font, size)）
struct FontScope {
    FontScope(ImFont* f, float sz) { ImGui::PushFont(f, sz); }
    ~FontScope() { ImGui::PopFont(); }
};

// ---------------- 数据转换 ----------------
static BriefView to_view(const BriefRow& r) {
    BriefView v;
    v.id = r.id;
    v.title = r.title;
    v.summary = r.summary;
    v.category = r.category;
    v.importance = r.importance;
    v.read = r.read != 0;
    v.starred = r.starred != 0;
    v.has_detail = r.has_detail;
    v.src_name = r.source_name;
    v.src_url = r.source_url;
    v.published = r.published;
    v.day = r.day;
    v.src_official = r.source_official != 0;
    json t = json::parse(r.tags_json, nullptr, false);
    if (t.is_array()) for (auto& x : t) if (x.is_string()) v.tags.push_back(x.get<std::string>());
    return v;
}

std::string fmt_short_time(const std::string& t) {
    if (t.size() >= 16) return t.substr(5, 11);  // "10-07 23:25"
    return t;
}

// ---------------- Toast ----------------
void gui_toast(GuiState& S, const std::string& msg, bool err) {
    S.toasts.push_back({ msg, now_sec() + 3.4, err });
    if (S.toasts.size() > 6) S.toasts.erase(S.toasts.begin());
}

// ---------------- 数据加载 ----------------
void gui_reload_list(GuiState& S) {
    auto tw = S.store.tag_weights();
    std::vector<std::pair<std::string, double>> aff(tw.begin(), tw.begin() + std::min<size_t>(tw.size(), 20));
    int total = 0;
    auto rows = S.store.list_briefs(S.category, S.query, "today", S.sort, S.page_size, 0, total, aff);
    S.total = total;
    S.briefs.clear();
    for (auto& r : rows) S.briefs.push_back(to_view(r));
    S.list_dirty = false;
}

void gui_load_more(GuiState& S) {
    auto tw = S.store.tag_weights();
    std::vector<std::pair<std::string, double>> aff(tw.begin(), tw.begin() + std::min<size_t>(tw.size(), 20));
    int total = 0;
    int off = (int)S.briefs.size();
    auto rows = S.store.list_briefs(S.category, S.query, "today", S.sort, S.page_size, off, total, aff);
    S.total = total;
    for (auto& r : rows) S.briefs.push_back(to_view(r));
}

void gui_reload_overview(GuiState& S) {
    S.stat_briefs = S.store.count_briefs_today();
    S.stat_today = S.store.count_today_new();
    S.stat_unread = S.store.count_unread();
    S.tok_p = S.tok_c = 0;
    S.store.tokens_today(S.tok_p, S.tok_c);
    S.categories = S.store.category_counts(true);
    S.archive_days = S.store.day_counts();
    auto tw = S.store.tag_weights();
    S.top_tags.assign(tw.begin(), tw.end());
    S.last_refresh = S.store.kv_get("last_refresh_at");
    auto srcs = S.store.list_sources();
    S.stat_sources = (int)srcs.size();
    int on = 0;
    for (auto& s : srcs) if (s.enabled) on++;
    S.stat_sources_on = on;
}

void gui_reload_profile(GuiState& S) {
    json p = json::parse(S.store.build_profile_json(), nullptr, false);
    if (!p.is_object()) return;
    S.profile_blurb = p.value("blurb", "");
    S.profile_updated = p.value("updated_at", "");
    S.profile_samples = p.value("samples", 0);
    S.profile_blurb_at = p.value("blurb_at", "");
    S.profile_tags.clear();
    if (p.contains("top_tags") && p["top_tags"].is_array())
        for (auto& t : p["top_tags"]) {
            std::string tag = t.value("tag", "");
            double sc = t.value("score", 0.0);
            if (!tag.empty()) S.profile_tags.push_back({ tag, sc });
        }
}

void gui_reload_sources(GuiState& S) {
    S.sources = S.store.list_sources();
}

void gui_update_job(GuiState& S) {
    json st = S.pipe.status_json();
    S.job_state = st.value("state", "idle");
    S.job_phase = st.value("phase", "");
    S.job_message = st.value("message", "");
    S.job_done = st.value("done", 0);
    S.job_total = st.value("total", 0);
    bool running = (S.job_state == "running");
    if (running) S.was_running = true;
    if (!running && S.was_running) {
        S.was_running = false;
        gui_toast(S, S.job_message.empty() ? "采集完成" : ("采集完成：" + S.job_message));
        S.list_dirty = true;
        gui_reload_overview(S);
        gui_reload_profile(S);
        gui_reload_sources(S);
    }
}

// ---------------- 异步任务 ----------------
void gui_check_async(GuiState& S) {
    if (S.detail_finished.exchange(false)) {
        if (S.detail_thread.joinable()) S.detail_thread.join();
        S.detail_busy = false;
        std::string err;
        { std::lock_guard<std::mutex> lk(S.io_mu); err = S.detail_err; }
        if (!err.empty()) gui_toast(S, "详解生成失败：" + err, true);
        else {
            gui_toast(S, "通俗详解已生成");
            // 重新读缓存填充字段
            DetailRow d = S.store.get_detail(S.drawer_id);
            extern void apply_detail_to_state(GuiState&, const DetailRow&);
            apply_detail_to_state(S, d);
            for (auto& v : S.briefs) if (v.id == S.drawer_id) v.has_detail = d.exists;
        }
    }
    if (S.chat_finished.exchange(false)) {
        if (S.chat_thread.joinable()) S.chat_thread.join();
        S.chat_busy = false;
        long long ctx_id = S.chat_stream_ctx_id;
        S.chat_stream_ctx_id = 0;
        std::string buf, err;
        { std::lock_guard<std::mutex> lk(S.io_mu); buf = S.chat_stream_buf; err = S.chat_err; S.chat_stream_buf.clear(); }
        if (!buf.empty()) {
            // 用发起请求时捕获的上下文，而不是此刻界面上打开的简讯。
            S.chat.push_back({ "assistant", buf, ctx_id });
            S.store.add_chat("assistant", buf, ctx_id);
            if (!err.empty()) gui_toast(S, "对话中断：" + err, true);
        } else {
            std::string m = err.empty() ? "无回复" : err;
            S.chat.push_back({ "assistant", "[出错] " + m, ctx_id });
            gui_toast(S, "对话失败：" + m, true);
        }
        if (S.chat_ctx_id == ctx_id) S.chat_scroll_to_bottom = true;
        S.pipe.recompute_profile();
        gui_reload_profile(S);
    }
    if (S.digest_finished.exchange(false)) {
        if (S.digest_thread.joinable()) S.digest_thread.join();
        S.digest_busy = false;
        std::string err;
        { std::lock_guard<std::mutex> lk(S.io_mu); err = S.digest_err; }
        if (!err.empty()) gui_toast(S, "汇总生成失败：" + err, true);
        else S.show_digest = true;
    }
}

void apply_detail_to_state(GuiState& S, const DetailRow& d) {
    S.has_detail_now = d.exists;
    S.d_body = d.body_md;
    S.d_diff = d.difficulty;
    S.d_points.clear();
    S.d_gloss.clear();
    if (!d.exists) return;
    json kp = json::parse(d.keypoints_json, nullptr, false);
    if (kp.is_array()) for (auto& x : kp) if (x.is_string()) S.d_points.push_back(x.get<std::string>());
    json gl = json::parse(d.glossary_json, nullptr, false);
    if (gl.is_array())
        for (auto& x : gl)
            if (x.is_object()) S.d_gloss.push_back({ x.value("term", ""), x.value("explain", "") });
}

void gui_open_brief(GuiState& S, long long id) {
    if (S.drawer_open && S.drawer_id != id) gui_close_drawer(S);
    bool found = false;
    BriefRow b = S.store.get_brief(id, found);
    if (!found) return;
    S.drawer_open = true;
    S.drawer_id = id;
    S.drawer_tab = 0;
    S.drawer_brief = to_view(b);
    S.drawer_content = utf8_truncate(S.store.get_item_content(b.item_id, 6000), 6000);
    DetailRow d = S.store.get_detail(id);
    apply_detail_to_state(S, d);
    S.dwell_start = now_sec();
    S.store.set_brief_read(id);
    S.store.add_event("open", id, "", 0, "");
    if (S.pipe.recompute_profile()) gui_reload_profile(S);
    for (auto& v : S.briefs) if (v.id == id) v.read = true;
    S.chat_ctx_id = id;
    S.chat_ctx_title = b.title;
}

void gui_open_global_chat(GuiState& S) {
    if (S.drawer_open && S.drawer_id != 0) gui_close_drawer(S);
    S.drawer_open = true;
    S.drawer_id = 0;
    S.drawer_brief = BriefView();
    S.drawer_content.clear();
    S.has_detail_now = false;
    S.d_body.clear();
    S.d_diff.clear();
    S.d_points.clear();
    S.d_gloss.clear();
    S.drawer_tab = 1;
    S.chat_ctx_id = 0;
    S.chat_ctx_title.clear();
    S.chat_scroll_to_bottom = true;
}

void gui_close_drawer(GuiState& S) {
    if (!S.drawer_open) return;
    double dt = now_sec() - S.dwell_start;
    if (S.drawer_id > 0 && dt >= 3.0) {
        S.store.add_event("dwell", S.drawer_id, "", dt, "");
        if (S.pipe.recompute_profile()) gui_reload_profile(S);
    }
    S.drawer_open = false;
}

void gui_star_toggle(GuiState& S, long long id) {
    bool found = false;
    BriefRow b = S.store.get_brief(id, found);
    if (!found) return;
    bool was = b.starred != 0;
    bool want = !was;
    S.store.set_brief_star(id, want);
    if (was != want) {
        S.store.add_event(want ? "star" : "unstar", id, "", 0, "");
        S.pipe.recompute_profile();
        gui_reload_profile(S);
    }
    for (auto& v : S.briefs) if (v.id == id) v.starred = want;
    if (S.drawer_id == id) S.drawer_brief.starred = want;
}

void gui_tag_click(GuiState& S, const std::string& tag) {
    S.store.add_event("tag_click", 0, tag, 0, "");
    if (S.pipe.recompute_profile()) gui_reload_profile(S);
    S.query = tag;
    S.applied_query = tag;
    S.list_dirty = true;
}

void gui_start_detail(GuiState& S) {
    if (S.detail_busy) return;
    if (S.detail_thread.joinable()) S.detail_thread.join();
    S.detail_busy = true;
    S.detail_finished = false;
    { std::lock_guard<std::mutex> lk(S.io_mu); S.detail_err.clear(); }
    long long id = S.drawer_id;
    S.detail_thread = std::thread([&S, id]() {
        std::string err;
        S.pipe.generate_detail(id, err);
        { std::lock_guard<std::mutex> lk(S.io_mu); S.detail_err = err; }
        S.detail_finished = true;
    });
}

void gui_load_chat_history(GuiState& S) {
    if (S.chat_history_ctx == S.chat_ctx_id) return;
    S.chat_history_ctx = S.chat_ctx_id;
    S.chat.clear();
    // 按当前上下文取历史，和模型看到的 10 条用同一个 brief_id 口径。
    auto hs = S.store.chat_history(200, S.chat_ctx_id);
    for (auto& m : hs) S.chat.push_back({ m.role, m.content, m.brief_id });
    S.chat_scroll_to_bottom = true;
}

static const char* kSysChat =
    "你是「潜窃」——一个本地科技简讯软件的助手，名字就叫潜窃。用户是关注科技与游戏的中文读者，熟悉基础编程，但不是专业研究者。"
    "你的任务：帮他读懂简讯里的科技内容。规则："
    "1) 全程中文；2) 先给结论，再展开，能用类比就用类比；3) 遇到专业术语用一句大白话解释；"
    "4) 不确定就说不确定，不要编；5) 不要客套（不要说“好问题”“希望有帮助”这类），直接讲东西；"
    "6) 合适时引用简讯里的具体细节；回答保持紧凑，除非用户要求展开。";

void gui_start_chat(GuiState& S, const std::string& text) {
    if (S.chat_busy) return;
    std::string t = trim(text);
    if (t.empty()) return;
    long long ctx_id = S.chat_ctx_id;
    if (!S.router.ready("chat")) { gui_toast(S, "没有可用模型", true); return; }
    if (S.chat_thread.joinable()) S.chat_thread.join();

    json msgs = json::array();
    msgs.push_back({ {"role", "system"}, {"content", kSysChat} });
    if (ctx_id > 0) {
        bool found = false;
        BriefRow br = S.store.get_brief(ctx_id, found);
        if (found) {
            std::string ctx = "【正在讨论的简讯】\n标题：" + br.title + "\n来源：" + br.source_name +
                "（" + br.source_url + "）\n时间：" + br.published + "\n摘要：" + br.summary +
                "\n标签：" + br.tags_json;
            DetailRow d = S.store.get_detail(ctx_id);
            if (d.exists) ctx += "\n详细解读（节选）：\n" + utf8_truncate(d.body_md, 4000);
            else {
                std::string c = S.store.get_item_content(br.item_id, 2500);
                if (!c.empty()) ctx += "\n原文（节选）：\n" + c;
            }
            msgs.push_back({ {"role", "system"}, {"content", ctx} });
        }
    }
    auto hist = S.store.chat_history(10, ctx_id);
    for (auto& m : hist)
        msgs.push_back({ {"role", m.role == "assistant" ? "assistant" : "user"}, {"content", m.content} });
    msgs.push_back({ {"role", "user"}, {"content", t} });

    S.chat.push_back({ "user", t, ctx_id });
    S.store.add_chat("user", t, ctx_id);
    if (ctx_id > 0) S.store.add_event("chat_ask", ctx_id, "", 0, "");

    // 闲聊以外的实质问题先去网上查资料；研究失败再退回普通对话。
    bool do_research = should_research_chat(t, ctx_id) && !S.research.busy();
    std::string topic = do_research ? research_topic_from_chat(t) : "";
    if (topic.empty()) topic = t;

    S.chat_busy = true;
    S.chat_finished = false;
    S.chat_stream_ctx_id = ctx_id;
    { std::lock_guard<std::mutex> lk(S.io_mu); S.chat_stream_buf.clear(); S.chat_err.clear(); }
    S.chat_scroll_to_bottom = true;

    S.chat_thread = std::thread([&S, msgs, do_research, topic]() {
        if (do_research) {
            std::string rerr;
            json r = S.research.run(topic, rerr, [&S](const std::string& line) {
                std::lock_guard<std::mutex> lk(S.io_mu);
                S.chat_stream_buf += "· " + line + "\n";
            });
            if (r.is_object()) {
                if (r.value("cancelled", false)) {
                    std::lock_guard<std::mutex> lk(S.io_mu);
                    S.chat_stream_buf = "（已停止本次研究。）";
                    S.chat_finished = true;
                    return;
                }
                std::string reply = compact_research_reply(r.value("markdown", std::string("")),
                                                           r.value("path", std::string("")));
                std::lock_guard<std::mutex> lk(S.io_mu);
                S.chat_stream_buf = reply;
                S.chat_finished = true;
                return;
            }
            std::lock_guard<std::mutex> lk(S.io_mu);
            S.chat_stream_buf = "（联网研究没有完成：" + rerr + "。下面按已有知识回答。）\n\n";
        }
        std::string err;
        bool got_piece = false;
        bool ok = S.router.chat_stream("chat", msgs, [&S, &got_piece](const std::string& piece) -> bool {
            got_piece = true;
            std::lock_guard<std::mutex> lk(S.io_mu);
            S.chat_stream_buf += piece;
            return true;
        }, err);
        {
            std::lock_guard<std::mutex> lk(S.io_mu);
            if (!ok) {
                // 回退对话完全没输出时丢掉“下面按已有知识回答”的提示，让错误真正显示出来。
                if (!got_piece) S.chat_stream_buf.clear();
                S.chat_err = err.empty() ? "模型没有返回内容" : err;
            }
        }
        S.chat_finished = true;
    });
}

void gui_start_digest(GuiState& S) {
    if (S.digest_busy) return;
    if (!S.router.ready("digest")) { gui_toast(S, "没有可用模型", true); return; }
    if (S.digest_thread.joinable()) S.digest_thread.join();
    S.digest_busy = true;
    S.digest_finished = false;
    { std::lock_guard<std::mutex> lk(S.io_mu); S.digest_err.clear(); S.digest_body.clear(); }
    S.digest_thread = std::thread([&S]() {
        std::string err;
        json j = S.pipe.generate_digest("today", err);
        std::lock_guard<std::mutex> lk(S.io_mu);
        S.digest_err = err;
        if (err.empty() && j.is_object()) S.digest_body = j.value("body_md", "");
        S.digest_finished = true;
    });
}

// ---------------- Markdown 简化渲染 ----------------
static std::string clean_inline(std::string s) {
    s = replace_all(s, "**", "");
    s = replace_all(s, "`", "");
    size_t p = 0;
    while ((p = s.find("](")) != std::string::npos) {
        size_t close = s.find(')', p);
        size_t open = s.rfind('[', p);
        if (close == std::string::npos || open == std::string::npos) break;
        std::string text = s.substr(open + 1, p - open - 1);
        std::string url = s.substr(p + 2, close - p - 2);
        std::string rep = text;
        s.replace(open, close - open + 1, rep);
        p = open + rep.size();
    }
    return s;
}

void render_md_text(GuiState& S, const std::string& md) {
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char ch : md) {
            if (ch == '\n') { lines.push_back(cur); cur.clear(); }
            else cur += ch;
        }
        lines.push_back(cur);
    }
    bool in_code = false;
    for (auto& raw : lines) {
        std::string ln = trim(raw);
        if (starts_with(ln, "```")) { in_code = !in_code; continue; }
        if (in_code) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4(80, 80, 76));
            ImGui::TextWrapped("%s", raw.c_str());
            ImGui::PopStyleColor();
            continue;
        }
        if (ln.empty()) { ImGui::Dummy(ImVec2(0, 5 * S.scale)); continue; }
        if (starts_with(ln, "### ")) {
            FontScope f(S.f_bold, 15.0f * S.scale);
            ImGui::TextWrapped("%s", clean_inline(ln.substr(4)).c_str());
        } else if (starts_with(ln, "## ")) {
            FontScope f(S.f_h2, 16.5f * S.scale);
            ImGui::TextWrapped("%s", clean_inline(ln.substr(3)).c_str());
        } else if (starts_with(ln, "# ")) {
            FontScope f(S.f_h1, 18.5f * S.scale);
            ImGui::TextWrapped("%s", clean_inline(ln.substr(2)).c_str());
        } else if (starts_with(ln, "- ") || starts_with(ln, "* ")) {
            ImGui::Indent(10 * S.scale);
            ImGui::TextWrapped("• %s", clean_inline(ln.substr(2)).c_str());
            ImGui::Unindent(10 * S.scale);
        } else {
            ImGui::TextWrapped("%s", clean_inline(ln).c_str());
        }
    }
}

void render_library_modal(GuiState& S) {
    float s = S.scale;
    if (S.show_library) { ImGui::OpenPopup("##library"); S.show_library = false; }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(460 * s, 600 * s), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    bool open = ImGui::BeginPopupModal("##library", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
    if (open) {
        S.modal_now = true;
        // 标题行 + 关闭 ×
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 12 * s));
        ImGui::BeginChild("##libhead", ImVec2(0, 52 * s), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
        {
            FontScope f(S.f_h2, 17.0f * s);
            ImGui::TextUnformatted("资料与信息源");
            ImGui::SameLine(0, 10 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
            FontScope f2(S.f_body, 11.5f * s);
            ImGui::TextUnformatted("偏好画像 · 信息源");
            ImGui::PopStyleColor();
        }
        {
            ImGui::SameLine(ImGui::GetWindowWidth() - 46 * s);
            ImGui::PushStyleColor(ImGuiCol_Button, V4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(0, 0, 0, 10));
            ImGui::PushStyleColor(ImGuiCol_Text, V4(90, 90, 84));
            if (ImGui::Button("×", ImVec2(30 * s, 30 * s))) ImGui::CloseCurrentPopup();
            ImGui::PopStyleColor(3);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        // 可滚动内容
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 6 * s));
        ImGui::BeginChild("##libbody", ImVec2(0, -58 * s), ImGuiChildFlags_AlwaysUseWindowPadding);
        S.left_modal = true;
        render_leftcol(S);
        S.left_modal = false;
        ImGui::EndChild();
        ImGui::PopStyleVar();
        // 底部：关闭（直接放在弹窗里，避免子窗口命中问题）
        ImGui::Dummy(ImVec2(0, 4 * s));
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 20 * s - 96 * s);
        ImGui::PushStyleColor(ImGuiCol_Button, V4(17, 17, 16));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(45, 45, 42));
        ImGui::PushStyleColor(ImGuiCol_Text, V4(255, 255, 255));
        if (ImGui::Button("关闭", ImVec2(96 * s, 30 * s))) ImGui::CloseCurrentPopup();
        ImGui::PopStyleColor(4);
        ImGui::Dummy(ImVec2(0, 8 * s));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        S.library_open = true;
    } else {
        S.library_open = false;
    }
    ImGui::PopStyleVar();
}

// ---------------- 顶栏 ----------------
void render_topbar(GuiState& S) {
    float s = S.scale;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * s, 9 * s));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(255, 255, 255, 242));
    ImGui::BeginChild("##topbar", ImVec2(0, 52 * s), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::AlignTextToFramePadding();

    // 报头：印章 + 报名 + 日期
    ImVec2 p = ImGui::GetCursorScreenPos();
    float mh = 30 * s;
    auto dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + mh, p.y + mh), U32(17, 17, 16), 7 * s);
    {
        float fsz = 16 * s;
        ImVec2 ts = S.f_bold->CalcTextSizeA(fsz, FLT_MAX, 0, "潜");
        dl->AddText(S.f_bold, fsz, ImVec2(p.x + (mh - ts.x) * 0.5f, p.y + (mh - ts.y) * 0.5f), IM_COL32(255, 255, 255, 255), "潜");
    }
    ImGui::Dummy(ImVec2(mh, mh));
    ImGui::SameLine(0, 10 * s);
    { FontScope f(S.f_h2, 18 * s); ImGui::TextUnformatted("潜窃"); }
    ImGui::SameLine(0, 12 * s);
    {
        int wd = atoi(fmt_time(now_epoch(), "%w").c_str());
        static const char* kWd[] = { "周日", "周一", "周二", "周三", "周四", "周五", "周六" };
        std::string date_line = std::to_string(atoi(fmt_time(now_epoch(), "%m").c_str())) + "月" +
                                std::to_string(atoi(fmt_time(now_epoch(), "%d").c_str())) + "日  " + kWd[wd % 7];
        ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
        FontScope f(S.f_body, 11.5f * s);
        ImGui::TextUnformatted(date_line.c_str());
        ImGui::PopStyleColor();
    }

    // 搜索（居中偏左）
    {
        float search_w = 360 * s;
        float base_x = ImGui::GetWindowWidth() * 0.5f - search_w * 0.5f;
        if (base_x < 320 * s) base_x = 320 * s;
        ImGui::SameLine(base_x);
        ImGui::SetNextItemWidth(search_w);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, V4(247, 247, 244));
        ImGui::PushStyleColor(ImGuiCol_Border, V4(231, 230, 225));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
        if (ImGui::InputTextWithHint("##search", "搜索标题、摘要或标签，回车确认…", &S.query)) {
            if (S.query.size() >= 2) S.search_pending_at = now_sec();
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        bool apply = ImGui::IsItemDeactivatedAfterEdit();
        if (!apply && S.search_pending_at > 0 && now_sec() - S.search_pending_at > 1.0) apply = true;
        if (apply) {
            S.search_pending_at = 0;
            if (S.applied_query != S.query) {
                S.applied_query = S.query;
                S.list_dirty = true;
                if (S.query.size() >= 2) S.store.add_event("search", 0, "", 0, json{ {"q", S.query} }.dump());
            }
        }
    }

    // 右侧：问潜窃 + 手机阅读 + 立即采集
    {
        float btn_w = 118 * s;
        float phone_w = 86 * s;
        float chat_w = 86 * s;
        float right_x = ImGui::GetWindowWidth() - 16 * s - btn_w;
        float phone_x = right_x - phone_w - 10 * s;
        ImGui::SameLine(phone_x - chat_w - 6 * s);
        ImGui::PushStyleColor(ImGuiCol_Button, V4(255, 241, 230));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(255, 232, 214));
        ImGui::PushStyleColor(ImGuiCol_Text, V4(190, 82, 8));
        if (ImGui::Button("问潜窃", ImVec2(chat_w, 30 * s))) gui_open_global_chat(S);
        ImGui::PopStyleColor(3);

        ImGui::SameLine(phone_x);
        ImGui::PushStyleColor(ImGuiCol_Button, V4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(0, 0, 0, 9));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(0, 0, 0, 14));
        ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
        if (ImGui::Button("手机阅读", ImVec2(phone_w, 30 * s))) S.show_qr = true;
        ImGui::PopStyleColor(4);

        ImGui::SameLine(right_x);
        bool running = (S.job_state == "running");
        char label[64];
        if (running && S.job_phase == "生成简讯") snprintf(label, sizeof(label), "生成简讯 %d/%d", S.job_done, S.job_total);
        else if (running) snprintf(label, sizeof(label), "采集中…");
        else snprintf(label, sizeof(label), "立即采集");
        if (running) {
            // 禁用态：浅灰底 + 深灰字（不再用 BeginDisabled 压暗整颗按钮）
            ImGui::PushStyleColor(ImGuiCol_Button, V4(236, 236, 231));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(236, 236, 231));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(236, 236, 231));
            ImGui::PushStyleColor(ImGuiCol_Text, V4(90, 90, 84));
            ImGui::Button(label, ImVec2(btn_w, 30 * s));
            ImGui::PopStyleColor(4);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, V4(20, 20, 20));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(45, 45, 45));
            ImGui::PushStyleColor(ImGuiCol_Text, V4(255, 255, 255));
            if (ImGui::Button(label, ImVec2(btn_w, 30 * s))) {
                if (S.pipe.running()) gui_toast(S, "已在采集中");
                else { S.pipe.start_refresh(); gui_toast(S, "已开始采集"); }
            }
            ImGui::PopStyleColor(4);
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// ---------------- 状态栏 ----------------
void render_statusbar(GuiState& S) {
    float s = S.scale;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * s, 4 * s));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(243, 243, 239));
    ImGui::BeginChild("##statusbar", ImVec2(0, 28 * s), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    auto dl = ImGui::GetWindowDrawList();
    bool running = (S.job_state == "running");
    ImU32 dot = running ? C_ACCENT : C_OK;
    float cy = ImGui::GetCursorScreenPos().y + ImGui::GetTextLineHeight() * 0.5f;
    float cx = ImGui::GetCursorScreenPos().x + 4 * s;
    dl->AddCircleFilled(ImVec2(cx, cy), 3.5f * s, dot);
    ImGui::Dummy(ImVec2(10 * s, 0));
    ImGui::SameLine(0, 2 * s);
    ImGui::PushStyleColor(ImGuiCol_Text, V4(111, 111, 104));
    if (running) {
        std::string mid = S.job_phase + (S.job_total > 0 ? (" " + std::to_string(S.job_done) + "/" + std::to_string(S.job_total)) : "");
        ImGui::TextUnformatted(("工作中：" + mid).c_str());
    } else {
        std::string mid = "上次采集：" + (S.last_refresh.empty() ? std::string("—") : fmt_short_time(S.last_refresh));
        if (!S.job_message.empty()) mid += " · " + S.job_message;
        ImGui::TextUnformatted(mid.c_str());
    }
    ImGui::PopStyleColor();

    char right[220];
    snprintf(right, sizeof(right), "今日新增 %d · tokens %.1fk · %s",
             S.stat_today, (S.tok_p + S.tok_c) / 1000.0, S.router.model("chat").c_str());
    {
        float w = ImGui::CalcTextSize(right).x;
        ImGui::SameLine(ImGui::GetWindowWidth() - w - 16 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
        ImGui::TextUnformatted(right);
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// ---------------- Toast 渲染 ----------------
void render_toasts(GuiState& S) {
    double t = now_sec();
    for (auto it = S.toasts.begin(); it != S.toasts.end();) {
        if (t > it->until) it = S.toasts.erase(it);
        else ++it;
    }
    if (S.toasts.empty()) return;
    float s = S.scale;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 360 * s, vp->WorkPos.y + 62 * s));
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::Begin("##toasts", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    auto dl = ImGui::GetWindowDrawList();
    for (auto& to : S.toasts) {
        float alpha = 1.0f;
        if (to.until - t < 0.6) alpha = (float)((to.until - t) / 0.6);
        ImU32 bg = to.err ? U32(178, 42, 42, (int)(245 * alpha)) : U32(26, 26, 26, (int)(235 * alpha));
        ImVec2 ts = ImGui::CalcTextSize(to.msg.c_str(), nullptr, false, 300 * s);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 pad(12 * s, 8 * s);
        ImVec2 sz(ts.x + pad.x * 2, ts.y + pad.y * 2);
        dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), bg, 10 * s);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + pad.x, p.y + pad.y), U32(255, 255, 255, (int)(255 * alpha)), to.msg.c_str(), nullptr, 300 * s);
        ImGui::Dummy(ImVec2(sz.x, sz.y + 6 * s));
    }
    ImGui::End();
}

// ---------------- 每日汇总模态 ----------------
void render_digest_modal(GuiState& S) {
    float s = S.scale;
    if (S.show_digest) {
        ImGui::OpenPopup("每日汇总");
        S.show_digest = false;
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(780 * s, 640 * s), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 16 * s));
    if (ImGui::BeginPopupModal("每日汇总", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        S.modal_now = true;
        {
            FontScope f(S.f_h1, 20 * s);
            ImGui::TextUnformatted("今日科技汇总");
        }
        ImGui::SameLine();
        if (S.digest_busy) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
            ImGui::TextUnformatted("  生成中…");
            ImGui::PopStyleColor();
        } else {
            ImGui::SameLine(0, 12 * s);
            if (ImGui::Button("重新生成")) gui_start_digest(S);
        }
        {
            float w = 70 * s;
            ImGui::SameLine(ImGui::GetWindowWidth() - w - 24 * s);
            if (ImGui::Button("关闭", ImVec2(w, 0))) ImGui::CloseCurrentPopup();
        }
        ImGui::Separator();
        ImGui::BeginChild("##digestbody", ImVec2(0, 0));
        std::string body;
        { std::lock_guard<std::mutex> lk(S.io_mu); body = S.digest_body; }
        if (body.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
            ImGui::TextWrapped("还没有汇总。点「重新生成」或先在主界面点「立即采集」。");
            ImGui::PopStyleColor();
        } else {
            render_md_text(S, body);
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// ---------------- 分类配色 ----------------
bool cat_style(const std::string& cat, ImU32& bg, ImU32& fg) {
    if (cat == "AI·大模型") { bg = U32(243, 239, 254); fg = U32(124, 58, 237); }
    else if (cat == "芯片·硬件") { bg = U32(238, 244, 255); fg = U32(37, 99, 235); }
    else if (cat == "软件·开发") { bg = U32(232, 247, 245); fg = U32(13, 148, 136); }
    else if (cat == "网络安全") { bg = U32(253, 237, 237); fg = U32(220, 38, 38); }
    else if (cat == "科学前沿") { bg = U32(233, 246, 250); fg = U32(8, 145, 178); }
    else if (cat == "互联网·公司") { bg = U32(255, 241, 230); fg = U32(234, 88, 12); }
    else if (cat == "政策·产业") { bg = U32(247, 242, 232); fg = U32(161, 98, 7); }
    else if (cat == "游戏") { bg = U32(253, 238, 244); fg = U32(219, 39, 119); }
    else { bg = U32(243, 243, 241); fg = U32(107, 114, 128); }
    return true;
}

static std::string friendly_date(const std::string& iso) {
    if (iso.size() < 10) return iso;
    int m = atoi(iso.substr(5, 2).c_str());
    int d = atoi(iso.substr(8, 2).c_str());
    char buf[32];
    snprintf(buf, sizeof(buf), "%d月%d日", m, d);
    return buf;
}

static std::string lan_ip() {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char host[256] = { 0 };
    if (gethostname(host, sizeof(host)) != 0) return "127.0.0.1";
    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    if (getaddrinfo(host, nullptr, &hints, &res) != 0) return "127.0.0.1";
    std::string out = "127.0.0.1";
    for (auto p = res; p; p = p->ai_next) {
        auto* a = (struct sockaddr_in*)p->ai_addr;
        std::string ip = inet_ntoa(a->sin_addr);
        if (ip.rfind("127.", 0) != 0 && ip != "0.0.0.0") { out = ip; break; }
    }
    freeaddrinfo(res);
    return out;
}

// ---------------- 手机阅读（二维码） ----------------
void render_qr_modal(GuiState& S) {
    float s = S.scale;
    if (S.show_qr) {
        ImGui::OpenPopup("手机阅读");
        S.show_qr = false;
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(26 * s, 20 * s));
    if (ImGui::BeginPopupModal("手机阅读", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        S.modal_now = true;
        {
            FontScope f(S.f_h1, 20 * s);
            ImGui::TextUnformatted("躺着刷也方便");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, V4(111, 111, 104));
        ImGui::TextUnformatted("手机连上同一个 WiFi，扫码打开（读的是「今天」，旧报在归档里）：");
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, 6 * s));

        std::string url = "http://" + lan_ip() + ":" + std::to_string(S.cfg.server.port) + "/m.html";
        try {
            qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int n = qr.getSize();
            float px = 6.0f * s;
            float quiet = 4 * px;
            ImVec2 p = ImGui::GetCursorScreenPos();
            auto dl = ImGui::GetWindowDrawList();
            float total = n * px + quiet * 2;
            dl->AddRectFilled(p, ImVec2(p.x + total, p.y + total), IM_COL32(255, 255, 255, 255), 8 * s);
            dl->AddRect(p, ImVec2(p.x + total, p.y + total), C_LINE, 8 * s);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    if (qr.getModule(x, y))
                        dl->AddRectFilled(ImVec2(p.x + quiet + x * px, p.y + quiet + y * px),
                                          ImVec2(p.x + quiet + (x + 1) * px, p.y + quiet + (y + 1) * px), C_BLACK);
            ImGui::Dummy(ImVec2(total, total));
        } catch (...) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4(178, 42, 42));
            ImGui::TextUnformatted("二维码生成失败，请手动输入下面的网址");
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0, 8 * s));
        {
            FontScope f(S.f_bold, 15 * s);
            ImGui::TextUnformatted(url.c_str());
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("复制链接")) ImGui::SetClipboardText(url.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
        ImGui::PushTextWrapPos(420 * s);
        ImGui::TextWrapped("打不开的话：① 首次运行请在防火墙提示里点「允许访问」；② 确认手机和电脑连的是同一个 WiFi。");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        if (!server_bg_running()) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4(178, 42, 42));
            ImGui::TextWrapped("注意：网页服务当前没起来（端口可能被占用），手机暂时连不上。");
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0, 6 * s));
        if (ImGui::Button("关闭", ImVec2(90 * s, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// ---------------- 历史归档 ----------------
void render_archive_modal(GuiState& S) {
    float s = S.scale;
    if (S.show_archive) {
        ImGui::OpenPopup("历史归档");
        S.show_archive = false;
        S.archive_days = S.store.day_counts();
        S.archive_sel.clear();
        S.archive_md.clear();
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(820 * s, 640 * s), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 16 * s));
    if (ImGui::BeginPopupModal("历史归档", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        S.modal_now = true;
        if (S.archive_sel.empty()) {
            {
                FontScope f(S.f_h1, 20 * s);
                ImGui::TextUnformatted("历史归档");
            }
            ImGui::SameLine(0, 12 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
            ImGui::TextUnformatted("一天一个文件，全文存在「归档」文件夹里");
            ImGui::PopStyleColor();
            {
                float w = 70 * s;
                ImGui::SameLine(ImGui::GetContentRegionMax().x - w);
                ImGui::PushStyleColor(ImGuiCol_Text, V4(255, 255, 255));
                if (ImGui::Button("关闭", ImVec2(w, 30 * s))) ImGui::CloseCurrentPopup();
                ImGui::PopStyleColor();
            }
            ImGui::Separator();
            ImGui::BeginChild("##days");
            std::string today = now_str("%Y-%m-%d");
            int shown = 0;
            for (auto& kv : S.archive_days) {
                if (kv.first >= today) continue;
                shown++;
                ImGui::PushID(kv.first.c_str());
                std::string label = friendly_date(kv.first) + "    ·    " + std::to_string(kv.second) + " 条";
                if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0, 36 * s))) {
                    S.archive_sel = kv.first;
                    S.archive_md.clear();
                    file_read(S.cfg.archive_dir + "/" + kv.first + ".md", S.archive_md);
                }
                ImGui::PopID();
            }
            if (shown == 0) {
                ImGui::Dummy(ImVec2(0, 20 * s));
                ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
                ImGui::TextWrapped("还没有历史归档——等新的一天开始，今天的简讯就会自动存进来。");
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
        } else {
            if (ImGui::Button("< 返回", ImVec2(76 * s, 26 * s))) S.archive_sel.clear();
            ImGui::SameLine(0, 12 * s);
            {
                FontScope f(S.f_bold, 16.5f * s);
                ImGui::TextUnformatted(friendly_date(S.archive_sel).c_str());
            }
            ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
            ImGui::SameLine(0, 10 * s);
            ImGui::TextUnformatted("（完整文字版，含通俗详解）");
            ImGui::PopStyleColor();
            {
                float w = 70 * s;
                ImGui::SameLine(ImGui::GetContentRegionMax().x - w);
                ImGui::PushStyleColor(ImGuiCol_Text, V4(255, 255, 255));
                if (ImGui::Button("关闭", ImVec2(w, 30 * s))) ImGui::CloseCurrentPopup();
                ImGui::PopStyleColor();
            }
            ImGui::Separator();
            ImGui::BeginChild("##amd");
            if (S.archive_md.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, V4(110, 110, 104));
                ImGui::TextWrapped("这一天的归档文件还没生成。点下面按钮立即生成（会把该日简讯统一存成 归档\\%s.md / .json）。", S.archive_sel.c_str());
                ImGui::PopStyleColor();
                ImGui::Dummy(ImVec2(0, 6 * s));
                if (ImGui::Button("立即生成归档", ImVec2(140 * s, 30 * s))) {
                    S.pipe.archive_old_days();
                    file_read(S.cfg.archive_dir + "/" + S.archive_sel + ".md", S.archive_md);
                }
            } else {
                render_md_text(S, S.archive_md);
            }
            ImGui::EndChild();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// ---------------- Win32 / GL ----------------
static bool g_running = true;
static HDC g_dc = nullptr;
static HGLRC g_gl = nullptr;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return true;
    switch (m) {
    case WM_CLOSE: g_running = false; return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_KEYMENU) return 0;  // 禁用 Alt 菜单
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool create_gl(HWND hwnd) {
    g_dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    int pf = ChoosePixelFormat(g_dc, &pfd);
    if (!pf) return false;
    if (!SetPixelFormat(g_dc, pf, &pfd)) return false;
    g_gl = wglCreateContext(g_dc);
    if (!g_gl) return false;
    return wglMakeCurrent(g_dc, g_gl) != FALSE;
}

static void setup_style(float s) {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 0; st.ChildRounding = 4; st.FrameRounding = 8; st.PopupRounding = 12;
    st.ScrollbarRounding = 8; st.GrabRounding = 4; st.TabRounding = 4;
    st.WindowBorderSize = 0; st.ChildBorderSize = 0; st.FrameBorderSize = 0; st.PopupBorderSize = 1;
    st.WindowPadding = ImVec2(0, 0); st.FramePadding = ImVec2(12, 7); st.ItemSpacing = ImVec2(8, 7);
    st.ItemInnerSpacing = ImVec2(6, 4); st.ScrollbarSize = 10; st.GrabMinSize = 8;
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = V4(17, 17, 16);
    c[ImGuiCol_TextDisabled] = V4(163, 163, 156);
    c[ImGuiCol_WindowBg] = V4(255, 255, 255);
    c[ImGuiCol_ChildBg] = V4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = V4(255, 255, 255);
    c[ImGuiCol_Border] = V4(236, 236, 231);
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = V4(244, 244, 241);
    c[ImGuiCol_FrameBgHovered] = V4(239, 239, 234);
    c[ImGuiCol_FrameBgActive] = V4(255, 240, 233);
    c[ImGuiCol_TitleBg] = V4(255, 255, 255);
    c[ImGuiCol_TitleBgActive] = V4(255, 255, 255);
    c[ImGuiCol_Button] = V4(17, 17, 16);
    c[ImGuiCol_ButtonHovered] = V4(0, 0, 0);
    c[ImGuiCol_ButtonActive] = V4(45, 45, 42);
    c[ImGuiCol_Header] = V4(255, 240, 233);
    c[ImGuiCol_HeaderHovered] = V4(252, 236, 228);
    c[ImGuiCol_HeaderActive] = V4(255, 240, 233);
    c[ImGuiCol_Separator] = V4(236, 236, 231);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = V4(224, 224, 218);
    c[ImGuiCol_ScrollbarGrabHovered] = V4(206, 206, 200);
    c[ImGuiCol_ScrollbarGrabActive] = V4(188, 188, 182);
    c[ImGuiCol_CheckMark] = V4(255, 77, 0);
    c[ImGuiCol_SliderGrab] = V4(255, 77, 0);
    c[ImGuiCol_SliderGrabActive] = V4(230, 69, 0);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(17, 17, 16, 0.32f);
    c[ImGuiCol_NavCursor] = V4(255, 77, 0);
    c[ImGuiCol_TextLink] = V4(209, 64, 0);
    st.ScaleAllSizes(s);
}

// ---------------- 入口 ----------------
int run_gui(Config& cfg, Store& store, ModelRouter& router, Pipeline& pipe, ResearchEngine& research) {
    log_line("桌面界面：创建窗口…");
    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"QianQieNative";
    RegisterClassExW(&wc);

    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    int w = (int)(sw * 0.7f), h = (int)(sh * 0.78f);
    if (w < 1100) w = 1100;
    if (w > 1600) w = 1600;
    if (h < 720) h = 720;
    RECT rc{ 0, 0, w, h };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"潜窃 · 科技简讯", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { log_line("桌面界面：创建窗口失败"); return 1; }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    if (!create_gl(hwnd)) { log_line("桌面界面：OpenGL 初始化失败"); DestroyWindow(hwnd); return 1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplOpenGL3_Init("#version 130");

    float s = (float)GetDpiForWindow(hwnd) / 96.0f;
    if (s < 1.0f) s = 1.0f;
    if (s > 2.5f) s = 2.5f;

    // 字体（微软雅黑；失败回退黑体/默认）
    ImFont* f_body = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyh.ttc", 14.5f * s);
    if (!f_body) f_body = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\simhei.ttf", 14.5f * s);
    if (!f_body) f_body = io.Fonts->AddFontDefault();
    ImFont* f_bold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyhbd.ttc", 14.5f * s);
    ImFont* f_h2 = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyhbd.ttc", 16.5f * s);
    ImFont* f_h1 = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyhbd.ttc", 20.0f * s);
    ImFont* f_serif = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\STZHONGS.TTF", 17.5f * s);
    if (!f_serif) f_serif = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\simsun.ttc", 17.5f * s);
    ImFont* f_serif_big = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\STZHONGS.TTF", 22.0f * s);
    if (!f_serif_big) f_serif_big = f_serif;
    if (!f_bold) f_bold = f_body;
    if (!f_h2) f_h2 = f_bold;
    if (!f_h1) f_h1 = f_h2;
    io.FontDefault = f_body;

    setup_style(s);

    GuiState S(cfg, store, router, pipe, research);
    S.f_body = f_body; S.f_bold = f_bold; S.f_h2 = f_h2; S.f_h1 = f_h1;
    S.f_serif = f_serif; S.f_serif_big = f_serif_big; S.scale = s;

    gui_reload_overview(S);
    gui_reload_profile(S);
    gui_reload_sources(S);
    S.list_dirty = true;

    double last_job_poll = 0, last_ov = 0, last_prof = 0, last_src = 0;
    MSG msg;
    log_line("桌面界面已就绪");
    while (g_running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;
        double t = now_sec();
        gui_check_async(S);
        if (t - last_job_poll > 0.8) { gui_update_job(S); last_job_poll = t; }
        if (t - last_ov > 8.0) { gui_reload_overview(S); last_ov = t; }
        if (t - last_prof > 12.0) { gui_reload_profile(S); last_prof = t; }
        if (t - last_src > 25.0) { gui_reload_sources(S); last_src = t; }
        if (S.list_dirty) gui_reload_list(S);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##root", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);

        // 背景：纯纸质色（去掉网格纹——表面靠色调差分离，不靠细线）

        float body_h = vp->WorkSize.y - (52 + 28) * s;
        render_topbar(S);
        // 导轨（细窄导航，取代左栏）
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(247, 247, 243));
        ImGui::BeginChild("##rail", ImVec2(58 * s, body_h), ImGuiChildFlags_AlwaysUseWindowPadding);
        render_rail(S);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::SameLine(0, 0);
        // 阅读栏：宽度缓动（可中断，约 180–220ms 收敛）
        float drawer_target = S.drawer_open ? 430 * s : 0.0f;
        S.drawer_w_anim = approach_px(S.drawer_w_anim, drawer_target, 18.0f);
        float drawer_w = S.drawer_w_anim;
        bool drawer_vis = drawer_w > 2.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * s, 10 * s));
        ImGui::BeginChild("##center", ImVec2(vp->WorkSize.x - 58 * s - (drawer_vis ? drawer_w : 0), body_h), ImGuiChildFlags_AlwaysUseWindowPadding);
        render_center(S);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        if (drawer_vis) {
            ImGui::SameLine(0, 0);
            // 内容淡入：换条目 / 切 tab 时触发
            std::string dk = std::to_string(S.drawer_id) + ":" + std::to_string(S.drawer_tab);
            if (dk != S.drawer_key) { S.drawer_key = dk; S.drawer_fade = 0.0f; }
            float ddt = ImGui::GetIO().DeltaTime;
            if (ddt > 0.1f) ddt = 0.1f;
            S.drawer_fade = std::min(1.0f, S.drawer_fade + ddt / 0.16f);
            float da = 1.0f - powf(1.0f - S.drawer_fade, 3.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(247, 247, 243));
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.10f + 0.90f * da));
            ImGui::BeginChild("##drawer", ImVec2(drawer_w, body_h), ImGuiChildFlags_Borders);
            if (drawer_w > 180 * s) render_drawer(S);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
        render_statusbar(S);
        // 弹窗遮罩（弹窗本身画在最上层；用上一帧的弹窗状态，避免调用时序问题）
        if (S.modal_visible) {
            ImGui::GetWindowDrawList()->AddRectFilled(
                vp->WorkPos, ImVec2(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y),
                IM_COL32(17, 17, 16, 80));
        }
        ImGui::End();

        // 重置本帧弹窗标记，渲染完弹窗后写入下一帧遮罩状态
        S.modal_now = false;
        render_toasts(S);
        render_digest_modal(S);
        render_library_modal(S);
        render_qr_modal(S);
        render_archive_modal(S);
        S.modal_visible = S.modal_now;

        ImGui::Render();
        RECT crc;
        GetClientRect(hwnd, &crc);
        glViewport(0, 0, crc.right, crc.bottom);
        glClearColor(0.969f, 0.969f, 0.957f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SwapBuffers(g_dc);

        double frame_target = t + 1.0 / 61.0;
        double now2 = now_sec();
        if (now2 < frame_target) Sleep((DWORD)((frame_target - now2) * 1000));
    }

    // 收尾：先请求停止研究，再等线程结束；最后把已完成的回复写进历史。
    S.research.cancel();
    if (S.detail_thread.joinable()) S.detail_thread.join();
    if (S.chat_thread.joinable()) S.chat_thread.join();
    if (S.digest_thread.joinable()) S.digest_thread.join();
    gui_check_async(S);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_gl) { wglMakeCurrent(nullptr, nullptr); wglDeleteContext(g_gl); g_gl = nullptr; }
    if (g_dc) { ReleaseDC(hwnd, g_dc); g_dc = nullptr; }
    DestroyWindow(hwnd);
    log_line("桌面界面已退出");
    return 0;
}

} // namespace qq
