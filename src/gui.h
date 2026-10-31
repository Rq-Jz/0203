// src/gui.h — 原生桌面界面（Dear ImGui + Win32 + OpenGL3）共享状态与接口
#pragma once
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include "config.h"
#include "store.h"
#include "model_router.h"
#include "pipeline.h"
#include "research.h"
#include "imgui.h"

namespace qq {

struct BriefView {
    long long id = 0;
    std::string title, summary, category;
    std::vector<std::string> tags;
    int importance = 3;
    bool read = false, starred = false, has_detail = false;
    std::string src_name, src_url, published, day;
    bool src_official = false;
};

struct GuiState {
    Config& cfg;
    Store& store;
    ModelRouter& router;
    Pipeline& pipe;
    ResearchEngine& research;
    GuiState(Config& c, Store& s, ModelRouter& r, Pipeline& p, ResearchEngine& rs)
        : cfg(c), store(s), router(r), pipe(p), research(rs) {}

    // ---------- 字体（gui.cpp 初始化时填充） ----------
    ImFont* f_body = nullptr;
    ImFont* f_bold = nullptr;
    ImFont* f_h2 = nullptr;
    ImFont* f_h1 = nullptr;
    ImFont* f_serif = nullptr;       // 简讯标题（华文中宋）
    ImFont* f_serif_big = nullptr;   // 日期分节（华文中宋大字）
    float scale = 1.0f;

    // ---------- 列表数据 ----------
    std::vector<BriefView> briefs;
    int total = 0;
    bool list_dirty = true;
    int page_size = 60;
    std::string category;      // 空 = 全部
    std::string query;
    std::string sort = "time"; // time | reco
    double search_no_hit_at = 0; // 搜索上报去抖

    // ---------- 总览 ----------
    int stat_briefs = 0, stat_today = 0, stat_unread = 0, stat_sources = 0, stat_sources_on = 0;
    int tok_p = 0, tok_c = 0;
    std::vector<std::pair<std::string, int>> categories;
    std::vector<std::pair<std::string, double>> top_tags;
    std::string last_refresh;
    std::string job_state = "idle", job_phase, job_message;
    int job_done = 0, job_total = 0;
    bool was_running = false;

    // ---------- 画像 ----------
    std::string profile_blurb, profile_updated, profile_blurb_at;
    int profile_samples = 0;
    std::vector<std::pair<std::string, double>> profile_tags;

    // ---------- 信息源 ----------
    std::vector<SourceDef> sources;
    bool show_add_src = false;
    char as_name[80] = { 0 };
    char as_url[420] = { 0 };
    int as_cat = 0;

    // ---------- 抽屉 ----------
    bool drawer_open = false;
    int drawer_tab = 0;          // 0=详情 1=对话
    long long drawer_id = 0;
    BriefView drawer_brief;
    std::string drawer_content;  // 原文摘录（纯文本）
    bool has_detail_now = false;
    std::string d_body, d_diff;
    std::vector<std::string> d_points;
    std::vector<std::pair<std::string, std::string>> d_gloss;
    double dwell_start = 0;

    // ---------- 异步任务 ----------
    std::thread detail_thread, chat_thread, digest_thread;
    std::atomic<bool> detail_busy{ false }, chat_busy{ false }, digest_busy{ false };
    std::atomic<bool> detail_finished{ false }, chat_finished{ false }, digest_finished{ false };
    std::mutex io_mu;                        // 保护下面跨线程字符串
    std::string detail_err, chat_err, chat_stream_buf, digest_body, digest_err;
    long long chat_ctx_id = 0;
    long long chat_stream_ctx_id = 0;   // 正在生成的那一轮所属的简讯上下文
    long long chat_history_ctx = -2;    // 已加载历史对应的上下文（-2 = 还没加载）
    std::string chat_ctx_title;
    bool show_digest = false;

    // ---------- 对话 ----------
    struct ChatLine { std::string role, content; long long brief_id = 0; };
    std::vector<ChatLine> chat;
    std::string chat_input;
    bool chat_scroll_to_bottom = false;

    // ---------- Toast ----------
    struct Toast { std::string msg; double until = 0; bool err = false; };
    std::vector<Toast> toasts;

    // ---------- 手机阅读 / 归档 ----------
    bool show_qr = false;
    bool show_archive = false;
    bool show_library = false;   // 资料与信息源（弹窗）
    bool library_open = false;   // 弹窗当前是否显示（画遮罩用）
    bool modal_now = false;      // 本帧是否有弹窗
    bool modal_visible = false;  // 上一帧是否有弹窗（画遮罩）
    bool left_modal = false;     // 左栏内容渲染在弹窗里时隐藏导航
    std::vector<std::pair<std::string, int>> archive_days;
    std::string archive_sel;
    std::string archive_md;

    // ---------- 其他 ----------
    double search_pending_at = 0;   // 搜索防抖
    std::string applied_query;      // 已应用的搜索词
    std::vector<std::pair<unsigned int, float>> anims;   // 逐控件缓动值（hover 阴影等）

    // ---------- 过渡动画 ----------
    float drawer_w_anim = 0.0f;     // 阅读栏宽度（px，含 scale）
    float drawer_fade = 0.0f;       // 阅读栏内容淡入
    std::string drawer_key;         // 条目 id + tab，用于触发淡入
    float view_fade = 0.0f;         // 列表淡入 0→1
    std::string view_key;           // 视图标识（排序/分类/搜索/首条）
    std::string view_base;          // 不含首条的视图标识（用于收起阅读栏）
    float rib_x = -1.0f, rib_w = 0.0f, rib_y = 0.0f;   // 分类带下划线动画
    float rail_y = -1.0f, rail_target_y = -1.0f;       // 导轨选中条动画
};

// 数据加载与动作
void gui_toast(GuiState& S, const std::string& msg, bool err = false);
void gui_reload_list(GuiState& S);
void gui_reload_overview(GuiState& S);
void gui_reload_profile(GuiState& S);
void gui_reload_sources(GuiState& S);
void gui_update_job(GuiState& S);
void gui_check_async(GuiState& S);
void gui_open_brief(GuiState& S, long long id);
void gui_open_global_chat(GuiState& S);
void gui_close_drawer(GuiState& S);
void gui_start_detail(GuiState& S);
void gui_start_chat(GuiState& S, const std::string& text);
void gui_load_chat_history(GuiState& S);
void gui_load_more(GuiState& S);
void gui_start_digest(GuiState& S);
void gui_star_toggle(GuiState& S, long long id);
void gui_tag_click(GuiState& S, const std::string& tag);
void apply_detail_to_state(GuiState& S, const DetailRow& d);

// 视觉工具：逐控件缓动 / 多层柔和阴影
float gui_anim(GuiState& S, unsigned int id, float target, float speed = 14.0f);
void shadow_round(ImDrawList* dl, float x0, float y0, float x1, float y1, float rounding, float dy, int layers, float alpha);

// 渲染（gui.cpp / gui_panels.cpp）
void render_topbar(GuiState& S);
void render_rail(GuiState& S);
void render_leftcol(GuiState& S);
void render_center(GuiState& S);
void render_drawer(GuiState& S);
void render_statusbar(GuiState& S);
void render_toasts(GuiState& S);
void render_digest_modal(GuiState& S);
void render_library_modal(GuiState& S);
void render_md_text(GuiState& S, const std::string& md);
void render_qr_modal(GuiState& S);
void render_archive_modal(GuiState& S);
bool cat_style(const std::string& cat, ImU32& bg, ImU32& fg);

int run_gui(Config& cfg, Store& store, ModelRouter& router, Pipeline& pipe, ResearchEngine& research);

// 共用小工具（定义在 gui.cpp）
std::string fmt_short_time(const std::string& t);
std::string md_to_plain(const std::string& md);

} // namespace qq
