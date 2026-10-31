// src/gui_panels.cpp — 三栏面板渲染：左栏 / 主列表 / 右侧抽屉（详情+对话）
#include "gui.h"
#include "util.h"
#include "json.hpp"
#include "imgui.h"
#include "imgui_stdlib.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <unordered_map>
#include <chrono>

using nlohmann::json;

namespace qq {

static double now_s2() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
static ImU32 U32b(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
static ImVec4 V4b(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }

// 像素级缓动（可中断）：每帧从当前值逼近目标
static float ease_px(float cur, float target, float speed) {
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.1f) dt = 0.1f;
    float k = 1.0f - expf(-speed * dt);
    float v = cur + (target - cur) * k;
    if (fabsf(v - target) < 0.3f) v = target;
    return v;
}
#define C_INKb   U32b(17, 17, 16)
#define C_INK2b  U32b(110, 110, 104)
#define C_INK3b  U32b(110, 110, 104)
#define C_ACCb   U32b(255, 77, 0)
#define C_ACCTb  U32b(209, 64, 0)    // 文字用橙（4.73:1 on white）；填充仍用 C_ACCb
#define C_OKTb   U32b(11, 112, 78)   // 官方绿字（5.4:1 on #E7F4EE）
#define C_ACCSb  U32b(255, 240, 233)
#define C_LINEb  U32b(236, 236, 231)
#define C_OKb    U32b(14, 138, 95)
#define C_OKBGb  U32b(231, 244, 238)
#define C_PANELb U32b(255, 255, 255)

struct FontSc {
    FontSc(ImFont* f, float sz) { ImGui::PushFont(f, sz); }
    ~FontSc() { ImGui::PopFont(); }
};

// ============================ 小部件 ============================

static void pill(GuiState& S, const char* text, ImU32 bg, ImU32 fg) {
    float s = S.scale;
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 sz(ts.x + 16 * s, ts.y + 5 * s);
    auto dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), bg, 3 * s);
    dl->AddText(ImVec2(p.x + 8 * s, p.y + 2.5f * s), fg, text);
    ImGui::Dummy(sz);
}

// 分类行
static bool nav_row(GuiState& S, const char* label, int count, bool active) {
    float s = S.scale;
    float h = 30 * s;
    ImGui::PushID(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton("##r", ImVec2(w, h));
    bool hovered = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();
    auto dl = ImGui::GetWindowDrawList();
    if (active) {
        dl->AddRectFilled(p, ImVec2(p.x + 2 * s, p.y + h), C_ACCb, 1 * s);
    } else if (hovered) {
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32b(0, 0, 0, 8), 2 * s);
    }
    float ty = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
    dl->AddText(ImVec2(p.x + 12 * s, ty), active ? C_INKb : U32b(110, 110, 102), label);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", count);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText(ImVec2(p.x + w - 14 * s - ts.x, ty), C_INK3b, buf);
    ImGui::PopID();
    return clicked;
}

// 小开关
static bool toggle_sw(GuiState& S, bool on) {
    float s = S.scale;
    ImVec2 sz(30 * s, 17 * s);
    ImGui::InvisibleButton("##sw", sz);
    bool clicked = ImGui::IsItemClicked();
    auto dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetItemRectMin();
    dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), on ? C_INKb : U32b(203, 201, 193), sz.y * 0.5f);
    float kr = sz.y * 0.5f - 2 * s;
    float kx = on ? (p.x + sz.x - kr - 2 * s) : (p.x + kr + 2 * s);
    dl->AddCircleFilled(ImVec2(kx, p.y + sz.y * 0.5f), kr, U32b(255, 255, 255));
    return clicked;
}

// 小 chip 按钮
static bool chip_btn(GuiState& S, const char* label, bool accent_bg = false) {
    float s = S.scale;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9 * s, 3 * s));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3 * s);
    ImGui::PushStyleColor(ImGuiCol_Button, accent_bg ? V4b(247, 233, 230) : V4b(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4b(0, 0, 0, 9));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4b(0, 0, 0, 14));
    ImGui::PushStyleColor(ImGuiCol_Text, accent_bg ? V4b(138, 43, 33) : V4b(110, 110, 102));
    bool c = ImGui::Button(label);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    return c;
}

// 分类 → 朱印单字
static const char* cat_seal(const std::string& cat) {
    if (cat == "AI·大模型") return "智";
    if (cat == "芯片·硬件") return "芯";
    if (cat == "软件·开发") return "码";
    if (cat == "网络安全") return "安";
    if (cat == "科学前沿") return "科";
    if (cat == "互联网·公司") return "网";
    if (cat == "政策·产业") return "策";
    if (cat == "游戏") return "游";
    return "杂";
}

// 朱印：印泥红方章 + 白字（唯一高彩元素）
static void draw_seal(GuiState& S, ImVec2 pos, const char* ch, float size) {
    float s = S.scale;
    auto dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + size, pos.y + size), C_ACCb, 2.5f * s);
    float fs = size * 0.62f;
    ImFont* f = S.f_serif ? S.f_serif : ImGui::GetFont();
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, ch);
    dl->AddText(f, fs, ImVec2(pos.x + (size - ts.x) * 0.5f, pos.y + (size - ts.y) * 0.5f),
                IM_COL32(255, 255, 255, 245), ch);
}

// 纯文字标签（可点，hover 出现印泥红下划线）
static bool tag_text(GuiState& S, const char* label) {
    float s = S.scale;
    ImVec2 ts = ImGui::CalcTextSize(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, ImVec2(ts.x, ts.y + 2 * s));
    bool hov = ImGui::IsItemHovered();
    bool clk = ImGui::IsItemClicked();
    auto dl = ImGui::GetWindowDrawList();
    dl->AddText(p, hov ? C_INKb : U32b(110, 110, 102), label);
    if (hov) dl->AddLine(ImVec2(p.x, p.y + ts.y + 1 * s), ImVec2(p.x + ts.x, p.y + ts.y + 1 * s), C_ACCb, 1.0f);
    return clk;
}

// ============================ 左栏 ============================

void render_leftcol(GuiState& S) {
    float s = S.scale;
    if (!S.left_modal) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2 * s));

    if (nav_row(S, "全部简讯", S.stat_briefs, S.category.empty())) {
        if (!S.category.empty()) { S.category.clear(); S.list_dirty = true; }
    }
    static const char* kCats[] = { "AI·大模型", "芯片·硬件", "软件·开发", "网络安全", "科学前沿", "互联网·公司", "政策·产业", "游戏", "其他" };
    for (auto name : kCats) {
        int cnt = 0;
        for (auto& kv : S.categories) if (kv.first == name) cnt = kv.second;
        if (nav_row(S, name, cnt, S.category == name)) {
            std::string want = (S.category == name) ? "" : std::string(name);
            S.category = want;
            S.list_dirty = true;
        }
    }
    ImGui::Dummy(ImVec2(0, 4 * s));
    {
        int days = 0;
        std::string today = now_str("%Y-%m-%d");
        for (auto& kv : S.archive_days) if (kv.first < today) days++;
        if (nav_row(S, "历史归档", days, false)) S.show_archive = true;
    }
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, 10 * s));
    }

    // ---------- 偏好画像 ----------
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4b(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 12 * s));
    ImGui::BeginChild("##profile", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
    {
        FontSc f(S.f_bold, 13.5f * s);
        ImGui::TextUnformatted("偏好画像");
        std::string meta;
        if (S.profile_samples > 0) meta = std::to_string(S.profile_samples) + " 条";
        if (!S.profile_blurb_at.empty()) {
            std::string hm = S.profile_blurb_at.substr(11, 5);
            if (!meta.empty()) meta += " · ";
            meta += hm;
        } else if (!S.profile_updated.empty()) {
            std::string hm = S.profile_updated.substr(11, 5);
            if (!meta.empty()) meta += " · ";
            meta += hm;
        }
        if (!meta.empty()) {
            float w = ImGui::CalcTextSize(meta.c_str()).x;
            ImGui::SameLine(ImGui::GetContentRegionMax().x - w - 2 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted(meta.c_str());
            ImGui::PopStyleColor();
        }
    }
    ImGui::Dummy(ImVec2(0, 4 * s));
    if (S.profile_tags.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        ImGui::TextWrapped("多读几篇简讯，这里会画出你的关注方向。");
        ImGui::PopStyleColor();
    } else {
        double mx = 0.0001;
        for (size_t i = 0; i < S.profile_tags.size() && i < 6; ++i) mx = std::max(mx, S.profile_tags[i].second);
        auto dl = ImGui::GetWindowDrawList();
        for (size_t i = 0; i < S.profile_tags.size() && i < 6; ++i) {
            auto& pr = S.profile_tags[i];
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(111, 111, 104));
            ImGui::TextUnformatted(pr.first.c_str());
            char sc[16];
            snprintf(sc, sizeof(sc), "%.1f", pr.second);
            float w = ImGui::CalcTextSize(sc).x;
            ImGui::SameLine(ImGui::GetContentRegionMax().x - w - 2 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted(sc);
            ImGui::PopStyleColor(2);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float full = ImGui::GetContentRegionAvail().x;
            float h = 3 * s;
            dl->AddRectFilled(p, ImVec2(p.x + full, p.y + h), U32b(236, 236, 231), 1.5f * s);
            float fillw = (float)(pr.second / mx) * full;
            if (fillw < 4 * s) fillw = 4 * s;
            dl->AddRectFilled(p, ImVec2(p.x + fillw, p.y + h), C_INKb, 1.5f * s);
            ImGui::Dummy(ImVec2(full, h + 6 * s));
        }
    }
    if (!S.profile_blurb.empty()) {
        ImGui::Dummy(ImVec2(0, 2 * s));
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(111, 111, 104));
        ImGui::PushTextWrapPos(0.0f);
        std::string bl = utf8_truncate(S.profile_blurb, 234);
        if (bl.size() < S.profile_blurb.size()) bl += "…";
        ImGui::TextWrapped("%s", bl.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 8 * s));

    // ---------- 信息源 ----------
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4b(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 12 * s));
    ImGui::BeginChild("##sources", ImVec2(0, (S.left_modal ? 300 : 185) * s), ImGuiChildFlags_Borders);
    {
        FontSc f(S.f_bold, 13.5f * s);
        ImGui::TextUnformatted("信息源");
        char cnt[48];
        snprintf(cnt, sizeof(cnt), "%d/%d 启用", S.stat_sources_on, S.stat_sources);
        float w = ImGui::CalcTextSize(cnt).x;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - w - 2 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        ImGui::TextUnformatted(cnt);
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, 2 * s));
    ImGui::BeginChild("##srclist", ImVec2(0, -30 * s), ImGuiChildFlags_None);
    {
        auto dl = ImGui::GetWindowDrawList();
        for (auto& src : S.sources) {
            ImGui::PushID((int)src.id);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float rowh = 24 * s;
            ImU32 dotc = C_INK3b;
            if (!src.enabled) dotc = U32b(203, 201, 193);
            else if (src.last_status.rfind("ok", 0) == 0) dotc = C_OKb;
            else if (!src.last_status.empty()) dotc = U32b(200, 60, 60);
            dl->AddCircleFilled(ImVec2(p.x + 4 * s, p.y + rowh * 0.5f), 3.5f * s, dotc);
            ImGui::SetCursorScreenPos(ImVec2(p.x + 14 * s, p.y));
            ImGui::PushStyleColor(ImGuiCol_Text, src.enabled ? V4b(60, 60, 56) : V4b(156, 156, 148));
            if (ImGui::Selectable((src.name + "##sel").c_str(), false, ImGuiSelectableFlags_AllowOverlap, ImVec2(ImGui::GetContentRegionAvail().x - 40 * s, rowh))) {
                // 点击名字 = 手动试一次？暂不动作
            }
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                std::string tip = src.last_fetch_at.empty() ? "尚未采集" : ("上次：" + src.last_fetch_at + "  " + src.last_status);
                if (!src.last_error.empty()) tip += "\n" + src.last_error;
                ImGui::SetTooltip("%s", tip.c_str());
            }
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - 36 * s);
            if (toggle_sw(S, src.enabled)) {
                bool want = !src.enabled;
                S.store.set_source_enabled(src.id, want);
                src.enabled = want;
                sources_save(S.cfg.sources_path, S.store.list_sources());
                int on = 0;
                for (auto& x : S.sources) if (x.enabled) on++;
                S.stat_sources_on = on;
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    {
        ImGui::PushStyleColor(ImGuiCol_Button, V4b(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4b(0, 0, 0, 8));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4b(0, 0, 0, 12));
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        if (ImGui::Button(S.show_add_src ? "收起添加" : "＋ 添加信息源", ImVec2(-1, 30 * s))) S.show_add_src = !S.show_add_src;
        ImGui::PopStyleColor(4);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    if (S.show_add_src) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, V4b(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * s, 10 * s));
        ImGui::BeginChild("##addsrc", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##an", "名称", S.as_name, sizeof(S.as_name));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##au", "RSS / 页面 URL", S.as_url, sizeof(S.as_url));
        static const char* kCats2[] = { "AI·大模型", "芯片·硬件", "软件·开发", "网络安全", "科学前沿", "互联网·公司", "政策·产业", "游戏", "其他" };
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##ac", &S.as_cat, kCats2, IM_ARRAYSIZE(kCats2));
        ImGui::PushStyleColor(ImGuiCol_Button, V4b(20, 20, 20));
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(255, 255, 255));
        if (ImGui::Button("添加源", ImVec2(-1, 26 * s))) {
            SourceDef def;
            def.name = trim(S.as_name);
            def.url = trim(S.as_url);
            def.category_hint = kCats2[S.as_cat];
            if (!def.name.empty() && def.url.rfind("http", 0) == 0) {
                std::string err;
                if (S.store.add_source(def, err) > 0) {
                    sources_save(S.cfg.sources_path, S.store.list_sources());
                    gui_reload_sources(S);
                    gui_toast(S, "已添加信息源：" + def.name);
                    S.as_name[0] = 0;
                    S.as_url[0] = 0;
                    S.show_add_src = false;
                } else gui_toast(S, "添加失败：" + err, true);
            } else gui_toast(S, "请填写名称和合法 URL", true);
        }
        ImGui::PopStyleColor(2);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, 6 * s));
    }

    // ---------- 生成今日汇总（资料弹窗里不显示） ----------
    if (!S.left_modal) {
    ImGui::PushStyleColor(ImGuiCol_Button, V4b(255, 255, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4b(252, 249, 243));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4b(248, 244, 236));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    if (S.digest_busy) {
        ImGui::BeginDisabled();
        ImGui::Button("生成中…", ImVec2(-1, 32 * s));
        ImGui::EndDisabled();
    } else {
        if (ImGui::Button("生成今日汇总", ImVec2(-1, 32 * s))) gui_start_digest(S);
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    }
}

// ============================ 主列表 ============================

static ImVec4 g_row_rect_first;  // 上一帧行矩形（hover 判定用）
static std::unordered_map<long long, ImVec4> g_row_rects;  // id -> rect(min.x,min.y,max.x,max.y)
static std::unordered_map<long long, ImVec4> g_row_rects_prev;

static void brief_row(GuiState& S, BriefView& b) {
    float s = S.scale;
    ImGui::PushID((int)b.id);
    auto itp = g_row_rects_prev.find(b.id);
    bool hovered = false;
    if (itp != g_row_rects_prev.end()) {
        ImVec2 mp = ImGui::GetMousePos();
        hovered = (mp.x >= itp->second.x && mp.y >= itp->second.y && mp.x <= itp->second.z && mp.y <= itp->second.w);
    }
    bool selected = (S.drawer_open && S.drawer_id == b.id);

    float gutter = 56 * s;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 10 * s));
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float row_w = ImGui::GetContentRegionAvail().x;
    // 行状态：hover 淡底 / 选中淡橙底 + 左侧橙条（无卡片、无描边）
    {
        auto dlc = ImGui::GetWindowDrawList();
        if (itp != g_row_rects_prev.end() && (hovered || selected)) {
            ImVec2 rmin(itp->second.x, itp->second.y), rmax(itp->second.z, itp->second.w);
            dlc->AddRectFilled(rmin, rmax, selected ? IM_COL32(255, 240, 233, 255) : IM_COL32(250, 250, 247, 255), 4 * s);
            if (selected) dlc->AddRectFilled(ImVec2(rmin.x, rmin.y + 3 * s), ImVec2(rmin.x + 2.5f * s, rmax.y - 3 * s), C_ACCb, 1 * s);
        }
    }
    // 时间槽
    float x0 = ImGui::GetCursorPosX();
    {
        std::string hhmm = b.published.size() >= 16 ? b.published.substr(11, 5) : b.published;
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        ImGui::TextUnformatted(hhmm.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::SameLine(x0 + gutter);
    ImGui::BeginChild("##c", ImVec2(row_w - gutter, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
    {
        auto dl = ImGui::GetWindowDrawList();
        // 标题行（雅黑加粗，现代 sans）
        float avail = ImGui::GetContentRegionAvail().x;
        ImVec2 tp = ImGui::GetCursorScreenPos();
        float title_lh = 24 * s;
        float tx = tp.x + (!b.read ? 12 * s : 0);
        float title_w = avail - (tx - tp.x);
        if (!b.read) {
            dl->AddCircleFilled(ImVec2(tp.x + 3.5f * s, tp.y + title_lh * 0.5f), 3.0f * s, C_ACCb);
        }
        ImGui::SetCursorScreenPos(ImVec2(tx, tp.y));
        ImGui::InvisibleButton("##t", ImVec2(title_w, title_lh));
        bool title_hover = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) gui_open_brief(S, b.id);
        if (title_hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImU32 tcol = b.read ? U32b(90, 90, 84) : C_INKb;
        ImVec2 tpos(tx, tp.y + (title_lh - 18.0f * s * 1.45f) * 0.5f + 1 * s);
        ImFont* tfont = S.f_h2 ? S.f_h2 : S.f_bold;
        dl->AddText(tfont, 18.0f * s, tpos, title_hover ? C_ACCTb : tcol, b.title.c_str(), nullptr, title_w);

        // 摘要
        ImVec2 sp = ImGui::GetCursorScreenPos();
        (void)sp;
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(111, 111, 104));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextWrapped("%s", b.summary.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, 2 * s));

        // 标签（纯文字、顿号分隔；点击仍可筛选）
        {
            float right_screen = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            bool first = true;
            int shown = 0;
            for (auto& tg : b.tags) {
                if (shown >= 7) break;
                float w = ImGui::CalcTextSize(tg.c_str()).x;
                if (!first) {
                    float sep_w = ImGui::CalcTextSize("、").x;
                    if (ImGui::GetItemRectMax().x + sep_w + w > right_screen) {
                        ImGui::NewLine();
                    } else {
                        ImGui::SameLine(0, 0);
                        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                        ImGui::TextUnformatted("、");
                        ImGui::PopStyleColor();
                        ImGui::SameLine(0, 0);
                    }
                }
                if (tag_text(S, tg.c_str())) gui_tag_click(S, tg);
                if (first) first = false;
                shown++;
            }
            if (shown > 0) ImGui::Dummy(ImVec2(0, 2 * s));
        }

        // 元信息行（无分隔点、无彩色胶囊；分类已由朱印表达）
        {
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted(b.src_name.c_str());
            ImGui::PopStyleColor();
            if (b.src_official) {
                ImGui::SameLine(0, 10 * s);
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(47, 107, 79));
                ImGui::TextUnformatted("官方");
                ImGui::PopStyleColor();
            }
            ImGui::SameLine(0, 14 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted(b.day.c_str());
            ImGui::PopStyleColor();
            // 星标与详情：直接绘制在元信息行上（与来源同基线）
            ImGui::SameLine();
            {
                float star_w = 34 * s, det_w = 58 * s, gap = 8 * s;
                ImVec2 mp = ImGui::GetCursorScreenPos();
                float line_h = 26 * s;
                float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
                float x_star = right - det_w - gap - star_w;
                auto dl2 = ImGui::GetWindowDrawList();
                ImGui::SetCursorScreenPos(ImVec2(x_star, mp.y - 4 * s));
                ImGui::InvisibleButton("##star", ImVec2(star_w, line_h));
                bool sh = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) gui_star_toggle(S, b.id);
                if (sh) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                const char* st = b.starred ? "★" : "☆";
                ImVec2 ssz = ImGui::CalcTextSize(st);
                dl2->AddText(ImVec2(x_star + (star_w - ssz.x) * 0.5f, mp.y + 1 * s), b.starred ? C_ACCTb : C_INK3b, st);
                ImGui::SetCursorScreenPos(ImVec2(x_star + star_w + gap, mp.y - 4 * s));
                ImGui::InvisibleButton("##det", ImVec2(det_w, line_h));
                bool dh = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) gui_open_brief(S, b.id);
                if (dh) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                float dw = ImGui::CalcTextSize("详情").x;
                dl2->AddText(ImVec2(right - det_w + (det_w - dw) * 0.5f, mp.y + 1 * s), dh ? C_ACCTb : C_INK2b, "详情");
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, 6 * s));
    ImVec2 rowmax = ImGui::GetItemRectMax();
    g_row_rects[b.id] = ImVec4(p0.x, p0.y, p0.x + row_w, rowmax.y);
    ImGui::PopID();
}

static void render_wire(GuiState& S) {
    float s = S.scale;
    // 过滤条
    if (!S.query.empty() || !S.category.empty()) {
        ImGui::Dummy(ImVec2(0, 2 * s));
        if (!S.category.empty()) {
            if (chip_btn(S, ("分类：" + S.category + "  ×").c_str(), true)) { S.category.clear(); S.list_dirty = true; }
            ImGui::SameLine(0, 6 * s);
        }
        if (!S.query.empty()) {
            if (chip_btn(S, ("搜索：" + S.query + "  ×").c_str(), true)) { S.query.clear(); S.applied_query.clear(); S.list_dirty = true; }
            ImGui::SameLine(0, 6 * s);
        }
        ImGui::Dummy(ImVec2(0, 6 * s));
    }
    ImGui::BeginChild("##list", ImVec2(0, 0));
    {
        // 氛围行：你常看的方向今天命中多少条
        if (!S.briefs.empty() && !S.profile_tags.empty()) {
            const std::string& top = S.profile_tags[0].first;
            int hit = 0;
            for (auto& b : S.briefs)
                for (auto& t : b.tags)
                    if (t == top) { hit++; break; }
            if (hit >= 2) {
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                ImGui::Text("你常看的「%s」今天出现 %d 条", top.c_str(), hit);
                ImGui::PopStyleColor();
                ImGui::Dummy(ImVec2(0, 6 * s));
            }
        }
        // 信号带：每条简讯一根竖条（高度=重要度，橙=未读 / 灰=已读）
        if (!S.briefs.empty()) {
            float w = ImGui::GetContentRegionAvail().x;
            float h = 28 * s;
            ImVec2 p = ImGui::GetCursorScreenPos();
            auto dls = ImGui::GetWindowDrawList();
            int n = (int)S.briefs.size();
            float bw = 3 * s, gap = 2 * s;
            int maxn = (int)((w + gap) / (bw + gap));
            if (maxn < 1) maxn = 1;
            int step = (n + maxn - 1) / maxn;
            if (step < 1) step = 1;
            int draw = 0;
            for (int i = 0; i < n && draw < maxn; i += step, ++draw) {
                const auto& bb = S.briefs[i];
                float bh = (5 + bb.importance * 4.5f) * s;
                ImU32 c = bb.read ? U32b(224, 224, 218) : C_ACCb;
                float bx = p.x + draw * (bw + gap);
                dls->AddRectFilled(ImVec2(bx, p.y + h - bh), ImVec2(bx + bw, p.y + h), c, 1 * s);
            }
            ImGui::Dummy(ImVec2(w, h + 12 * s));
        }
        // 计算每天条数
        std::unordered_map<std::string, int> day_count;
        for (auto& b : S.briefs) day_count[b.day]++;

        std::string today = now_str("%Y-%m-%d");
        std::string yest = fmt_time(now_epoch() - 86400, "%Y-%m-%d");
        std::string last_day;
        auto dl = ImGui::GetWindowDrawList();
        for (size_t i = 0; i < S.briefs.size(); ++i) {
            auto& b = S.briefs[i];
            if (b.day != last_day) {
                last_day = b.day;
                if (i > 0) ImGui::Dummy(ImVec2(0, 10 * s));
                std::string label = b.day;
                if (b.day == today) label = "今天";
                else if (b.day == yest) label = "昨天";
                else if (b.day.size() >= 10) label = b.day.substr(5);
                {
                    FontSc f(S.f_h1 ? S.f_h1 : S.f_bold, 26.0f * s);
                    ImGui::TextUnformatted((label + "　" + std::to_string(day_count[b.day]) + " 条").c_str());
                }
                ImGui::Dummy(ImVec2(0, 8 * s));
            }
            brief_row(S, b);
        }
        if (S.briefs.empty()) {
            ImGui::Dummy(ImVec2(0, 50 * s));
            {
                FontSc f(S.f_bold, 16 * s);
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                float w = ImGui::CalcTextSize("今天的简讯还在路上").x;
                ImGui::SetCursorPosX((ImGui::GetContentRegionMax().x - w) * 0.5f);
                ImGui::TextUnformatted("今天的简讯还在路上");
                ImGui::PopStyleColor();
            }
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextWrapped("点右上角「立即采集」去抓一轮；想看以前的，去「历史归档」翻翻。");
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0, 8 * s));
            ImGui::SetCursorPosX((ImGui::GetContentRegionMax().x - 130 * s) * 0.5f);
            if (ImGui::Button("打开历史归档", ImVec2(130 * s, 30 * s))) S.show_archive = true;
        } else if ((int)S.briefs.size() < S.total) {
            ImGui::Dummy(ImVec2(0, 8 * s));
            ImGui::SetCursorPosX((ImGui::GetContentRegionMax().x - 120 * s) * 0.5f);
            if (ImGui::Button("加载更多", ImVec2(120 * s, 30 * s))) gui_load_more(S);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::SetCursorPosX((ImGui::GetContentRegionMax().x - 160 * s) * 0.5f);
            ImGui::Text("已显示 %d / %d", (int)S.briefs.size(), S.total);
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
}

// ============================ 导轨 + 头版 ============================

static const char* kRailCats[] = { "AI·大模型", "芯片·硬件", "软件·开发", "网络安全", "科学前沿", "互联网·公司", "政策·产业", "游戏", "其他" };
static const char* kRibbonNames[] = { "全部", "AI", "芯片", "软件", "网安", "科学", "互联网", "政策", "游戏", "其他" };
static const char* kRibbonCats[] = { "", "AI·大模型", "芯片·硬件", "软件·开发", "网络安全", "科学前沿", "互联网·公司", "政策·产业", "游戏", "其他" };

static bool rail_item(GuiState& S, const char* label, bool active) {
    float s = S.scale;
    float w = ImGui::GetContentRegionAvail().x;
    float h = 56 * s;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, ImVec2(w, h));
    bool hov = ImGui::IsItemHovered(), clk = ImGui::IsItemClicked();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    auto dl = ImGui::GetWindowDrawList();
    float ha = gui_anim(S, (unsigned)(uintptr_t)label, hov ? 1.0f : 0.0f, 22.0f);
    if (ha > 0.01f)
        dl->AddRectFilled(ImVec2(p.x + 6 * s, p.y + 8 * s), ImVec2(p.x + w - 6 * s, p.y + h - 8 * s),
                          IM_COL32(255, 255, 255, (int)(ha * 220)), 6 * s);
    if (active) S.rail_target_y = p.y;
    char c1[4] = { 0 }, c2[4] = { 0 };
    int len = (int)strlen(label);
    if (len >= 3) { memcpy(c1, label, 3); if (len >= 6) memcpy(c2, label + 3, 3); }
    else strcpy(c1, label);
    ImU32 col = (active || hov) ? C_INKb : U32b(104, 104, 98);
    if (c2[0]) {
        ImVec2 a = ImGui::CalcTextSize(c1), b = ImGui::CalcTextSize(c2);
        dl->AddText(ImVec2(p.x + (w - a.x) * 0.5f, p.y + h * 0.5f - 17 * s), col, c1);
        dl->AddText(ImVec2(p.x + (w - b.x) * 0.5f, p.y + h * 0.5f + 1 * s), col, c2);
    } else {
        ImVec2 a = ImGui::CalcTextSize(c1);
        dl->AddText(ImVec2(p.x + (w - a.x) * 0.5f, p.y + h * 0.5f - a.y * 0.5f), col, c1);
    }
    return clk;
}

void render_rail(GuiState& S) {
    float s = S.scale;
    S.rail_target_y = -1.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2(0, 10 * s));
    if (rail_item(S, "最新", S.sort == "time" && S.category.empty() && S.applied_query.empty())) {
        S.sort = "time"; S.category.clear(); S.query.clear(); S.applied_query.clear(); S.list_dirty = true;
    }
    if (rail_item(S, "推荐", S.sort == "reco" && S.category.empty())) {
        S.sort = "reco"; S.category.clear(); S.list_dirty = true;
    }
    if (rail_item(S, "游戏", S.category == "游戏")) {
        S.category = (S.category == "游戏") ? "" : "游戏"; S.list_dirty = true;
    }
    float bottom_y = ImGui::GetWindowHeight() - 180 * s;
    if (ImGui::GetCursorPosY() < bottom_y) ImGui::SetCursorPosY(bottom_y);
    if (rail_item(S, "归档", false)) S.show_archive = true;
    if (rail_item(S, "汇总", false)) S.show_digest = true;
    if (rail_item(S, "资料", false)) S.show_library = true;
    // 选中条：滑动到当前项（可中断缓动）
    if (S.rail_target_y >= 0) {
        if (S.rail_y < 0) S.rail_y = S.rail_target_y;
        S.rail_y = ease_px(S.rail_y, S.rail_target_y, 24.0f);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(ImGui::GetWindowPos().x + 7 * s, S.rail_y + 14 * s),
            ImVec2(ImGui::GetWindowPos().x + 9.5f * s, S.rail_y + 42 * s), C_ACCb, 1 * s);
    } else {
        S.rail_y = -1.0f;
    }
    ImGui::PopStyleVar();
}

static void render_ribbon(GuiState& S) {
    float s = S.scale;
    int n = (int)(sizeof(kRibbonNames) / sizeof(kRibbonNames[0]));
    float ax = -1.0f, aw = 0.0f, ay = 0.0f;
    for (int i = 0; i < n; ++i) {
        if (i > 0) ImGui::SameLine(0, 14 * s);
        bool active = (S.category == kRibbonCats[i]);
        ImVec2 ts = ImGui::CalcTextSize(kRibbonNames[i]);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float hh = 40 * s;   // 命中区 40px，视觉仍是纯文字
        ImGui::PushID(i);
        ImGui::InvisibleButton("##cat", ImVec2(ts.x + 6 * s, hh));
        bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) {
            S.category = active ? std::string() : std::string(kRibbonCats[i]);
            S.list_dirty = true;
        }
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        ImU32 col = active ? C_INKb : (hov ? C_INKb : U32b(104, 104, 98));
        auto dl = ImGui::GetWindowDrawList();
        float ty = p.y + (hh - ts.y) * 0.5f;
        dl->AddText(ImVec2(p.x + 3 * s, ty), col, kRibbonNames[i]);
        if (active) { ax = p.x + 1 * s; aw = ts.x + 4 * s; ay = ty + ts.y + 4 * s; }
    }
    // 下划线：从上一位置滑到当前分类（可中断）
    if (ax >= 0) {
        if (S.rib_x < 0) { S.rib_x = ax; S.rib_w = aw; }
        S.rib_x = ease_px(S.rib_x, ax, 26.0f);
        S.rib_w = ease_px(S.rib_w, aw, 26.0f);
        S.rib_y = ay;
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(S.rib_x, S.rib_y), ImVec2(S.rib_x + S.rib_w, S.rib_y + 2 * s), C_ACCb, 1 * s);
    } else {
        S.rib_x = -1.0f;
    }
}

static std::string clip_text(const std::string& t, size_t n) {
    if (t.size() <= n) return t;
    return utf8_truncate(t, n) + "…";
}

// 按像素宽度截断并补省略号（避免把汉字/词切一半、也避免自动换行撑破行高）
static std::string fit_text(ImFont* font, float size, const std::string& t, float maxw) {
    if (maxw <= 0) return std::string();
    if (font->CalcTextSizeA(size, FLT_MAX, 0, t.c_str()).x <= maxw) return t;
    size_t lo = 0, hi = t.size();
    std::string best = "…";
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        std::string cand = utf8_truncate(t, mid) + "…";
        if (font->CalcTextSizeA(size, FLT_MAX, 0, cand.c_str()).x <= maxw) { best = cand; lo = mid; }
        else hi = mid - 1;
    }
    return best;
}

static bool link_text(GuiState& S, const char* label) {
    float s = S.scale;
    ImVec2 ts = ImGui::CalcTextSize(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, ImVec2(ts.x, ts.y + 3 * s));
    bool hov = ImGui::IsItemHovered(), clk = ImGui::IsItemClicked();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    auto dl = ImGui::GetWindowDrawList();
    dl->AddText(p, hov ? C_INKb : C_ACCTb, label);
    if (hov) dl->AddLine(ImVec2(p.x, p.y + ts.y + 1.5f * s), ImVec2(p.x + ts.x, p.y + ts.y + 1.5f * s), C_ACCb, 1.0f);
    return clk;
}

static std::string brief_hhmm(const BriefView& b) {
    return b.published.size() >= 16 ? b.published.substr(11, 5) : std::string();
}

// 头条：巨大标题 + 摘要 + 操作
static void render_lead(GuiState& S, const BriefView& b) {
    float s = S.scale;
    ImGui::PushID((int)b.id);
    float w = ImGui::GetContentRegionAvail().x;
    {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(209, 64, 0));
        ImGui::TextUnformatted(b.category.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 12 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        std::string meta = b.src_name;
        std::string t = brief_hhmm(b);
        if (!t.empty()) meta += "  " + t;
        ImGui::TextUnformatted(meta.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, 10 * s));
    {
        ImFont* f = S.f_h1 ? S.f_h1 : S.f_bold;
        float fs = 31.0f * s;
        float wrap = w - 4 * s;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, wrap, b.title.c_str());
        ImGui::InvisibleButton("##lead", ImVec2(wrap, ts.y));
        bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) gui_open_brief(S, b.id);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::GetWindowDrawList()->AddText(f, fs, p, hov ? C_ACCTb : C_INKb, b.title.c_str(), nullptr, wrap);
    }
    ImGui::Dummy(ImVec2(0, 10 * s));
    {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(90, 90, 84));
        FontSc f(S.f_body, 15.0f * s);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 20 * s);
        std::string sum = clip_text(b.summary, 150);
        ImGui::TextUnformatted(sum.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor(1);
    }
    ImGui::Dummy(ImVec2(0, 12 * s));
    {
        if (link_text(S, "读全文")) gui_open_brief(S, b.id);
        ImGui::SameLine(0, 20 * s);
        if (link_text(S, b.starred ? "已收藏" : "收藏")) gui_star_toggle(S, b.id);
    }
    ImGui::PopID();
}

static void render_tile(GuiState& S, const BriefView& b, float width) {
    float s = S.scale;
    ImGui::PushID((int)b.id);
    {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        FontSc f(S.f_body, 11.5f * s);
        ImGui::TextUnformatted(b.category.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, 4 * s));
    {
        ImFont* f = S.f_h2 ? S.f_h2 : S.f_bold;
        float fs = 17.5f * s;
        float wrap = width - 8 * s;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, wrap, b.title.c_str());
        ImGui::InvisibleButton("##t", ImVec2(wrap, ts.y));
        bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) gui_open_brief(S, b.id);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::GetWindowDrawList()->AddText(f, fs, p, hov ? C_ACCTb : C_INKb, b.title.c_str(), nullptr, wrap);
    }
    ImGui::Dummy(ImVec2(0, 5 * s));
    {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        FontSc f(S.f_body, 13.0f * s);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 8 * s);
        std::string sum = clip_text(b.summary, 72);
        ImGui::TextUnformatted(sum.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor(1);
    }
    ImGui::Dummy(ImVec2(0, 6 * s));
    {
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        FontSc f(S.f_body, 11.5f * s);
        std::string meta = b.src_name;
        std::string t = brief_hhmm(b);
        if (!t.empty()) meta += "  " + t;
        ImGui::TextUnformatted(meta.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopID();
}

// 紧凑行：时间 + 标题
static void render_compact(GuiState& S, BriefView& b) {
    float s = S.scale;
    ImGui::PushID((int)b.id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float lh = 26 * s;
    ImGui::InvisibleButton("##c", ImVec2(w, lh));
    bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) gui_open_brief(S, b.id);
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    auto dl = ImGui::GetWindowDrawList();
    float ha = gui_anim(S, (unsigned)b.id, hov ? 1.0f : 0.0f, 18.0f);
    if (ha > 0.01f)
        dl->AddRectFilled(ImVec2(p.x - 6 * s, p.y), ImVec2(p.x + w, p.y + lh), IM_COL32(247, 247, 243, (int)(ha * 255)), 3 * s);
    std::string t = brief_hhmm(b);
    {
        FontSc tf(S.f_body, 11.5f * s);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x, p.y + 6 * s), U32b(110, 110, 104), t.c_str());
    }
    float tx = p.x + 50 * s;
    if (!b.read) dl->AddCircleFilled(ImVec2(tx - 10 * s, p.y + lh * 0.5f), 2.8f * s, C_ACCb);
    std::string tt = fit_text(S.f_body, 15.0f * s, b.title, w - (tx - p.x) - 4 * s);
    dl->PushClipRect(p, ImVec2(p.x + w, p.y + lh), true);
    dl->AddText(S.f_body, 15.0f * s, ImVec2(tx, p.y + 4 * s), hov ? C_ACCTb : C_INKb, tt.c_str(), nullptr, 0.0f);
    dl->PopClipRect();
    ImGui::PopID();
}

static void render_front(GuiState& S) {
    float s = S.scale;
    float grow = 1.0f - powf(1.0f - S.view_fade, 3.0f);   // 信号带随视图淡入长高
    std::string today = now_str("%Y-%m-%d");
    std::vector<int> todayIdx, olderIdx;
    for (int i = 0; i < (int)S.briefs.size(); ++i) {
        if (S.briefs[i].day == today) todayIdx.push_back(i);
        else olderIdx.push_back(i);
    }
    // 信号带
    if (!S.briefs.empty()) {
        float w = ImGui::GetContentRegionAvail().x;
        float h = 12 * s;
        ImVec2 p = ImGui::GetCursorScreenPos();
        auto dls = ImGui::GetWindowDrawList();
        int n = (int)S.briefs.size();
        float bw = 3 * s, gap = 3 * s;
        // 条宽自适应铺满整行（3–24px），每条简讯一根
        float fit = (w - (n > 0 ? (n - 1) * gap : 0)) / (float)(n > 0 ? n : 1);
        if (fit > bw) bw = std::min(24 * s, fit);
        int maxn = (int)((w + gap) / (bw + gap));
        if (maxn < 1) maxn = 1;
        int step = (n + maxn - 1) / maxn;
        if (step < 1) step = 1;
        int draw = 0;
        for (int i = 0; i < n && draw < maxn; i += step, ++draw) {
            const auto& bb = S.briefs[i];
            float bh = (4 + bb.importance * 2.0f) * s * grow;
            ImU32 c = bb.read ? U32b(228, 228, 222) : U32b(255, 77, 0, 225);
            float bx = p.x + draw * (bw + gap);
            dls->AddRectFilled(ImVec2(bx, p.y + h - bh), ImVec2(bx + bw, p.y + h), c, 1.5f * s);
        }
        ImGui::Dummy(ImVec2(w, h + 18 * s));
    }
    if (S.briefs.empty()) {
        ImGui::Dummy(ImVec2(0, 50 * s));
        {
            FontSc f(S.f_bold, 16 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            float w = ImGui::CalcTextSize("今天的简讯还在路上").x;
            ImGui::SetCursorPosX((ImGui::GetContentRegionMax().x - w) * 0.5f);
            ImGui::TextUnformatted("今天的简讯还在路上");
            ImGui::PopStyleColor();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        ImGui::TextWrapped("点右上角「立即采集」去抓一轮；想看以前的，去「归档」翻翻。");
        ImGui::PopStyleColor();
        return;
    }
    // 大标题：今天
    {
        FontSc f(S.f_h1 ? S.f_h1 : S.f_bold, 30.0f * s);
        ImGui::TextUnformatted("今天");
        ImGui::SameLine(0, 14 * s);
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
        FontSc f2(S.f_body, 12.5f * s);
        ImGui::Text("%d 条", (int)todayIdx.size());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, 14 * s));

    if (!todayIdx.empty()) {
        int lead = todayIdx[0];
        for (int idx : todayIdx) if (S.briefs[idx].importance > S.briefs[lead].importance) lead = idx;
        render_lead(S, S.briefs[lead]);
        ImGui::Dummy(ImVec2(0, 26 * s));
        std::vector<int> rest;
        for (int idx : todayIdx) if (idx != lead) rest.push_back(idx);
        float avail = ImGui::GetContentRegionAvail().x;
        float gap = 30 * s;
        float col_w = (avail - gap - 10 * s) * 0.5f;
        int tiles = std::min<int>(6, (int)rest.size());
        for (int i = 0; i < tiles; i += 2) {
            char id1[32]; snprintf(id1, sizeof(id1), "##t%d", rest[i]);
            ImGui::BeginChild(id1, ImVec2(col_w, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
            render_tile(S, S.briefs[rest[i]], col_w);
            ImGui::EndChild();
            if (i + 1 < tiles) {
                ImGui::SameLine(0, gap);
                char id2[32]; snprintf(id2, sizeof(id2), "##t%d", rest[i + 1]);
                ImGui::BeginChild(id2, ImVec2(col_w, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);
                render_tile(S, S.briefs[rest[i + 1]], col_w);
                ImGui::EndChild();
            }
            ImGui::Dummy(ImVec2(0, 20 * s));
        }
        if ((int)rest.size() > tiles) {
            ImGui::Dummy(ImVec2(0, 8 * s));
            for (int i = tiles; i < (int)rest.size(); ++i) render_compact(S, S.briefs[rest[i]]);
        }
    }
    if (!olderIdx.empty()) {
        ImGui::Dummy(ImVec2(0, 26 * s));
        {
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            FontSc f(S.f_bold, 12.5f * s);
            ImGui::TextUnformatted("更早");
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0, 8 * s));
        for (int idx : olderIdx) render_compact(S, S.briefs[idx]);
    }
    if ((int)S.briefs.size() < S.total) {
        ImGui::Dummy(ImVec2(0, 10 * s));
        if (link_text(S, "加载更多")) gui_load_more(S);
    }
}

void render_center(GuiState& S) {
    float s = S.scale;
    // 前帧行矩形（wire 行 hover 用）
    g_row_rects_prev.swap(g_row_rects);
    g_row_rects.clear();
    render_ribbon(S);
    ImGui::Dummy(ImVec2(0, 8 * s));
    // 视图切换淡入：切分类/排序/搜索或首条变化都算一次切换
    std::string vk = S.sort + "|" + S.category + "|" + S.applied_query;
    std::string vb = vk;
    if (!S.briefs.empty()) vk += "|" + std::to_string(S.briefs.front().id);
    // 换分类/排序/搜索时收起阅读栏（它会跟着新列表滑动关闭）
    if (!S.view_base.empty() && vb != S.view_base && S.drawer_open) gui_close_drawer(S);
    S.view_base = vb;
    if (vk != S.view_key) { S.view_key = vk; S.view_fade = 0.0f; }
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.1f) dt = 0.1f;
    S.view_fade = std::min(1.0f, S.view_fade + dt / 0.20f);
    float fa = 1.0f - powf(1.0f - S.view_fade, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.06f + 0.94f * fa));
    if (!S.applied_query.empty() || !S.category.empty()) render_wire(S);
    else render_front(S);
    ImGui::PopStyleVar();
}

// ============================ 抽屉 ============================

static void chat_bubble(GuiState& S, bool user, const std::string& text, long long ctx_id) {
    float s = S.scale;
    float win_w = ImGui::GetContentRegionAvail().x;
    float maxw = win_w * 0.88f;
    // 助手消息末尾的“完整报告：<路径>”单独渲染成链接，避免长路径撑宽气泡。
    std::string shown = text;
    std::string report_path;
    if (!user) {
        static const std::string kMark = "完整报告：";
        size_t p = text.rfind(kMark);
        if (p != std::string::npos) {
            report_path = trim(text.substr(p + kMark.size()));
            size_t nl = report_path.find('\n');
            if (nl != std::string::npos) report_path = trim(report_path.substr(0, nl));
            shown = trim(text.substr(0, p));
        }
    }
    ImVec2 tsz = ImGui::CalcTextSize(shown.c_str(), nullptr, false, maxw - 22 * s);
    float bw = std::min(maxw, tsz.x + 22 * s);
    float bh = tsz.y + 18 * s;
    if (user) {
        float x = ImGui::GetCursorPosX() + win_w - bw;
        ImGui::SetCursorPosX(x);
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    auto dl = ImGui::GetWindowDrawList();
    if (user) dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), U32b(20, 20, 20), 10 * s);
    else {
        dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), U32b(255, 255, 255), 10 * s);
        dl->AddRect(p, ImVec2(p.x + bw, p.y + bh), C_LINEb, 10 * s);
    }
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + 11 * s, p.y + 9 * s),
        user ? U32b(255, 255, 255) : C_INKb, shown.c_str(), nullptr, maxw - 22 * s);
    ImGui::Dummy(ImVec2(win_w, bh + (report_path.empty() ? 8 * s : 2 * s)));
    if (!report_path.empty()) {
        ImGui::PushStyleColor(ImGuiCol_TextLink, V4b(209, 64, 0));
        if (ImGui::TextLink("打开完整报告 ↗")) {
            ShellExecuteW(nullptr, L"open", utf8_to_wide(report_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", report_path.c_str());
        ImGui::Dummy(ImVec2(win_w, 6 * s));
    }
}

void render_drawer(GuiState& S) {
    float s = S.scale;
    if (S.drawer_id == 0) S.drawer_tab = 1;   // 全局对话没有“详情”页
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * s, 10 * s));
    // 头部：tabs + 关闭
    {
        auto tab = [&](const char* label, int idx) {
            ImGui::PushStyleColor(ImGuiCol_Button, V4b(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4b(0, 0, 0, 8));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4b(0, 0, 0, 12));
            ImGui::PushStyleColor(ImGuiCol_Text, S.drawer_tab == idx ? V4b(20, 20, 20) : V4b(104, 104, 98));
            if (S.drawer_tab == idx) ImGui::PushFont(S.f_bold, 15.5f * s);
            bool c = ImGui::Button(label, ImVec2(56 * s, 28 * s));
            if (S.drawer_tab == idx) ImGui::PopFont();
            ImGui::PopStyleColor(4);
            if (S.drawer_tab == idx) {
                ImVec2 a = ImGui::GetItemRectMin();
                ImVec2 b2 = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x + 12 * s, b2.y - 2 * s), ImVec2(b2.x - 12 * s, b2.y), C_ACCb, 1 * s);
            }
            return c;
        };
        if (S.drawer_id > 0) {
            if (tab("详情", 0)) S.drawer_tab = 0;
            ImGui::SameLine(0, 4 * s);
        }
        if (tab("对话", 1)) S.drawer_tab = 1;
        if (S.drawer_id == 0) {
            ImGui::SameLine(0, 10 * s);
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted("全局对话 · 会自动联网查资料");
            ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        float w = 30 * s;
        ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - w);
        ImGui::PushStyleColor(ImGuiCol_Button, V4b(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4b(0, 0, 0, 10));
        ImGui::PushStyleColor(ImGuiCol_Text, V4b(104, 104, 98));
        if (ImGui::Button("×", ImVec2(w, 28 * s))) gui_close_drawer(S);
        ImGui::PopStyleColor(3);
    }
    ImGui::Dummy(ImVec2(0, 2 * s));
    auto& b = S.drawer_brief;

    if (S.drawer_tab == 0) {
        // ---------- 详情 ----------
        ImGui::BeginChild("##dbody", ImVec2(0, 0));
        {
            FontSc f(S.f_h2, 17 * s);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextWrapped("%s", b.title.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::Dummy(ImVec2(0, 4 * s));
        {
            // 元信息 + 原文链接
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 102));
            ImGui::TextUnformatted(b.src_name.c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 10 * s);
            if (b.src_official) {
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(47, 107, 79));
                ImGui::TextUnformatted("官方");
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 10 * s);
            }
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
            ImGui::TextUnformatted(b.published.c_str());
            ImGui::PopStyleColor();
            if (!b.src_url.empty()) {
                ImGui::SameLine(0, 10 * s);
                if (ImGui::TextLink("查看原文 ↗")) {
                    ShellExecuteW(nullptr, L"open", utf8_to_wide(b.src_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", b.src_url.c_str());
            }
        }
        ImGui::Dummy(ImVec2(0, 4 * s));
        {
            float right_screen = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            bool first = true;
            int shown = 0;
            for (auto& tg : b.tags) {
                float chip_w = ImGui::CalcTextSize(tg.c_str()).x + 20 * s;
                if (!first) {
                    if (ImGui::GetItemRectMax().x + 6 * s + chip_w > right_screen) ImGui::NewLine();
                    else ImGui::SameLine(0, 6 * s);
                }
                if (chip_btn(S, tg.c_str())) gui_tag_click(S, tg);
                if (first) first = false;
                shown++;
            }
            if (shown > 0) ImGui::Dummy(ImVec2(0, 4 * s));
        }
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 4 * s));
        if (!S.has_detail_now) {
            if (S.detail_busy) {
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                ImGui::TextWrapped("正在生成通俗详解…（约半分钟，马上就好）");
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, V4b(20, 20, 20));
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(255, 255, 255));
                if (ImGui::Button("生成通俗详解（约半分钟）", ImVec2(-1, 36 * s))) gui_start_detail(S);
                ImGui::PopStyleColor(2);
                ImGui::Dummy(ImVec2(0, 10 * s));
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                ImGui::TextUnformatted("原文摘录");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(111, 111, 104));
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextWrapped("%s", utf8_truncate(html_to_text(S.drawer_content), 700).c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
        } else {
            // 难度胶囊 + 生成时间
            {
                std::string diff = "难度：" + (S.d_diff.empty() ? std::string("进阶") : S.d_diff);
                pill(S, diff.c_str(), C_ACCSb, U32b(163, 71, 8));
                ImGui::SameLine(0, 8 * s);
                ImGui::PushStyleColor(ImGuiCol_Text, V4b(110, 110, 104));
                ImGui::TextUnformatted("通俗版 · 由 AI 生成");
                ImGui::PopStyleColor();
            }
            ImGui::Dummy(ImVec2(0, 6 * s));
            render_md_text(S, S.d_body);
            if (!S.d_points.empty()) {
                ImGui::Dummy(ImVec2(0, 8 * s));
                FontSc f(S.f_bold, 15 * s);
                ImGui::TextUnformatted("要点");
                for (auto& pt : S.d_points) {
                    ImGui::PushStyleColor(ImGuiCol_Text, V4b(60, 60, 56));
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextWrapped("• %s", pt.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                }
            }
            if (!S.d_gloss.empty()) {
                ImGui::Dummy(ImVec2(0, 8 * s));
                FontSc f(S.f_bold, 15 * s);
                ImGui::TextUnformatted("术语表");
                for (auto& gl : S.d_gloss) {
                    ImGui::PushStyleColor(ImGuiCol_Text, V4b(28, 28, 26));
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextWrapped("%s —— %s", gl.first.c_str(), gl.second.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                    ImGui::Dummy(ImVec2(0, 2 * s));
                }
            }
        }
        ImGui::EndChild();
    } else {
        // ---------- 对话 ----------
        gui_load_chat_history(S);
        if (S.chat_ctx_id > 0) {
            float h = 34 * s;
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x;
            auto dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), C_ACCSb, 8 * s);
            std::string t = "正在讨论：《" + utf8_truncate(S.chat_ctx_title, 18) + "》";
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + 10 * s, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f), U32b(200, 88, 10), t.c_str(), nullptr, w - 90 * s);
            ImGui::SetCursorScreenPos(ImVec2(p.x + w - 76 * s, p.y + 4 * s));
            ImGui::PushStyleColor(ImGuiCol_Button, V4b(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(200, 88, 10));
            if (ImGui::Button("取消上下文", ImVec2(70 * s, 26 * s))) { S.chat_ctx_id = 0; S.chat_ctx_title.clear(); }
            ImGui::PopStyleColor(2);
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 6 * s));
        }
        if (S.chat_busy && S.research.busy()) {
            ImGui::PushStyleColor(ImGuiCol_Button, V4b(200, 88, 10));
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(255, 255, 255));
            if (ImGui::Button("停止研究", ImVec2(88 * s, 26 * s))) S.research.cancel();
            ImGui::PopStyleColor(2);
            ImGui::SameLine();
            ImGui::TextDisabled("研究进行中，可随时停止");
            ImGui::Dummy(ImVec2(0, 4 * s));
        }
        ImGui::BeginChild("##msgs", ImVec2(0, -74 * s));
        bool near_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f;
        bool any_msg = false;
        for (auto& m : S.chat) {
            if (m.brief_id != S.chat_ctx_id) continue;   // 只显示当前上下文的对话
            any_msg = true;
            if (m.role == "user") chat_bubble(S, true, m.content, m.brief_id);
            else chat_bubble(S, false, m.content, m.brief_id);
        }
        if (!any_msg && !S.chat_busy) {
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(120, 120, 112));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextWrapped("%s", S.chat_ctx_id > 0
                ? "就这篇简讯问点什么，比如“影响是什么”。"
                : "问任何话题，比如“2026年诺贝尔文学奖得主是谁”。我会自己上网查中英文资料，再给出带来源的中文报告。");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        if (S.chat_busy) {
            if (S.chat_stream_ctx_id == S.chat_ctx_id) {
                std::string live;
                { std::lock_guard<std::mutex> lk(S.io_mu); live = S.chat_stream_buf; }
                if (live.empty()) live = "…";
                chat_bubble(S, false, live + " ▍", S.chat_ctx_id);
            } else {
                ImGui::TextDisabled("另一条对话正在生成…（切回原简讯查看进度）");
            }
        }
        // 研究进度持续追加时跟随到底部；用户手动往上翻时不要抢滚动条。
        if (S.chat_scroll_to_bottom || (S.chat_busy && near_bottom)) {
            ImGui::SetScrollHereY(1.0f);
            S.chat_scroll_to_bottom = false;
        }
        ImGui::EndChild();
        // 预设问题只对当前简讯有意义，没有上下文时不显示，避免被当成新研究主题。
        if (S.chat_ctx_id > 0) {
            static const char* presets[] = { "用小白能懂的话解释", "影响是什么", "相关方还有谁" };
            bool first = true;
            for (auto p : presets) {
                if (!first) ImGui::SameLine(0, 6 * s);
                first = false;
                if (chip_btn(S, p)) gui_start_chat(S, p);
            }
            ImGui::Dummy(ImVec2(0, 4 * s));
        }
        // 输入行
        {
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 84 * s);
            bool enter = ImGui::InputTextMultiline("##cin", &S.chat_input, ImVec2(ImGui::GetContentRegionAvail().x - 84 * s, 40 * s), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine(0, 6 * s);
            ImGui::PushStyleColor(ImGuiCol_Button, V4b(20, 20, 20));
            ImGui::PushStyleColor(ImGuiCol_Text, V4b(255, 255, 255));
            if (S.chat_busy) ImGui::BeginDisabled();
            bool send = ImGui::Button(S.chat_busy ? "处理中" : "发送", ImVec2(76 * s, 40 * s));
            if (S.chat_busy) ImGui::EndDisabled();
            ImGui::PopStyleColor(2);
            if ((enter || send) && !S.chat_busy && !trim(S.chat_input).empty()) {
                std::string t = S.chat_input;
                S.chat_input.clear();
                gui_start_chat(S, t);
            }
        }
    }
    ImGui::PopStyleVar();
}

} // namespace qq
