// src/main.cpp — 潜窃入口
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "config.h"
#include "store.h"
#include "model_router.h"
#include "pipeline.h"
#include "research.h"
#include "direction.h"
#include "server.h"
#include "gui.h"
#include "util.h"

using namespace qq;
using nlohmann::json;

// 同一数据目录只允许一个 GUI/serve 实例；refresh / research 是短命令，不占用锁
static HANDLE acquire_single_instance(const Config& cfg) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char ch : cfg.root) { h ^= ch; h *= 1099511628211ULL; }
    std::wstring name = L"Local\\QianQie_" + std::to_wstring(h);
    HANDLE m = CreateMutexW(nullptr, TRUE, name.c_str());
    if (!m) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(m);
        return nullptr;
    }
    return m;
}

// main 的 char** argv 在中文 Windows 上是 GBK；统一从宽字符命令行转 UTF-8
static std::vector<std::string> args_utf8() {
    std::vector<std::string> out;
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!w) return out;
    for (int i = 0; i < n; ++i) out.push_back(wide_to_utf8(w[i]));
    LocalFree(w);
    return out;
}

int main(int, char**) {
    SetConsoleOutputCP(CP_UTF8);
    auto args = args_utf8();
    std::string cmd = args.size() > 1 ? args[1] : "gui";
    if (cmd == "--help" || cmd == "-h" || cmd == "help") {
        printf("潜窃 qianqie - 自主研究台\n");
        printf("  qianqie           打开旧原生界面（保留）\n");
        printf("  qianqie gui       同默认，打开旧原生界面\n");
        printf("  qianqie serve     启动本地服务，新研究台 http://127.0.0.1:8788\n");
        printf("  qianqie refresh   立即采集一轮并生成简讯，完成后退出\n");
        printf("  qianqie research \"主题\"  自主检索中英文资料，生成带引用的中文研究报告\n");
        printf("  qianqie directions        列出方向\n");
        printf("  qianqie direction-add \"方向\" [意图]  新建方向\n");
        printf("  qianqie direction-run <id>  立即探索一次方向\n");
        return 0;
    }

    Config cfg;
    config_load(cfg);
    if (!dir_exists(cfg.data_dir)) {
        CreateDirectoryW(utf8_to_wide(cfg.data_dir).c_str(), nullptr);
    }
    log_init(cfg.log_path);
    log_line("潜窃 v1.0 启动 (mode=" + cmd + ")");
    log_line("根目录: " + cfg.root);

    bool short_cmd = cmd == "refresh" || cmd == "research" || cmd == "directions" ||
                     cmd == "direction-add" || cmd == "direction-run";
    HANDLE instance = nullptr;
    if (!short_cmd) {
        instance = acquire_single_instance(cfg);
        if (!instance) {
            log_line("已有实例在运行，本次启动取消");
            printf("潜窃已经在运行（同一目录只允许一个实例）。\n");
            if (cmd == "gui") {
                MessageBoxW(nullptr, L"潜窃已经在运行。\n请切换到已打开的窗口，或先关闭它再启动。",
                            L"潜窃", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            return 2;   // 脚本里不要把它当成成功
        }
    }

    Store store;
    std::string err;
    if (!store.open(cfg.db_path, err)) {
        log_line("数据库打开失败：" + err);
        return 1;
    }
    if (!short_cmd) store.recover_stale_runs();
    if (!dir_exists(cfg.web_dir)) {
        log_line("警告：找不到 web 目录（" + cfg.web_dir + "），界面无法访问");
    }
    // sources.json 是信息源清单的源头；启动时同步进库，避免浏览器源参数在迁移后丢失
    {
        auto defs = sources_load(cfg.sources_path);
        if (!defs.empty()) store.sync_sources(defs);
    }

    ModelRouter router(cfg, store);
    if (!router.ready()) {
        log_line("提示：没有可用模型（云端未配置且本地模型未启用），采集与浏览可用，但简讯生成 / 对话不可用");
    } else {
        log_line("云端: " + cfg.llm.model + " @ " + cfg.llm.base_url);
        if (cfg.local_llm.enabled)
            log_line("本地: " + cfg.local_llm.model + " @ " + cfg.local_llm.base_url);
    }

    Pipeline pipe(cfg, store, router);
    pipe.archive_old_days();   // 启动时先把旧简讯归档（很快，几毫秒）
    ResearchEngine research(cfg, store, router);
    DirectionEngine direction(cfg, store, router, research);

    if (cmd == "directions") {
        auto rows = store.list_directions();
        if (rows.empty()) printf("还没有方向。用 direction-add 新建一个。\n");
        for (auto& d : rows) {
            printf("#%lld  %s  [%s]  %d 条线索 / %d 条关系 / %d 轮  上次：%s\n",
                   d.id, d.name.c_str(), d.enabled ? "启用" : "暂停",
                   d.finding_count, d.relation_count, d.run_count,
                   d.last_run_at.empty() ? "从未" : d.last_run_at.c_str());
        }
        return 0;
    }

    if (cmd == "direction-add") {
        std::string name = args.size() > 2 ? trim(args[2]) : "";
        std::string intent;
        for (size_t i = 3; i < args.size(); ++i) {
            if (!intent.empty()) intent += " ";
            intent += args[i];
        }
        if (name.empty()) {
            printf("用法：qianqie direction-add \"游戏\" \"关注新作、公司动态和玩家争议\"\n");
            return 2;
        }
        std::string e;
        long long id = store.create_direction(name, intent, "[]", 24, e);
        if (id < 0) { printf("创建失败：%s\n", e.c_str()); return 1; }
        printf("已创建方向 #%lld：%s\n", id, name.c_str());
        return 0;
    }

    if (cmd == "direction-run") {
        long long id = args.size() > 2 ? std::atoll(args[2].c_str()) : 0;
        if (id <= 0) { printf("用法：qianqie direction-run <id>\n"); return 2; }
        std::string e;
        json r = direction.run(id, "cli", e, [](const std::string& line) {
            printf("  %s\n", line.c_str());
            fflush(stdout);
        });
        if (!r.is_object()) { printf("探索失败：%s\n", e.c_str()); return 1; }
        printf("\n%s\n", r.value("narrative", std::string("")).c_str());
        printf("\n本轮：%s\n", r.value("angle", std::string("")).c_str());
        return 0;
    }

    if (cmd == "refresh") {
        pipe.run_refresh_blocking();
        return 0;
    }

    if (cmd == "research") {
        std::string topic;
        for (size_t i = 2; i < args.size(); ++i) {
            if (!topic.empty()) topic += " ";
            topic += args[i];
        }
        if (trim(topic).empty()) {
            printf("用法：qianqie research \"研究主题\"\n");
            return 2;
        }
        std::string e;
        json r = research.run(topic, e, nullptr);
        if (!r.is_object()) {
            printf("研究失败：%s\n", e.c_str());
            return 1;
        }
        if (r.value("cancelled", false)) {
            printf("已取消研究。\n");
            return 1;
        }
        printf("\n%s\n", r.value("markdown", std::string("")).c_str());
        printf("\n已保存：%s\n", r.value("path", std::string("")).c_str());
        return 0;
    }

    if (cfg.crawler.initial_refresh && store.item_count() == 0 && router.ready()) {
        log_line("数据库为空，自动执行首次采集…");
        pipe.start_refresh();
    }
    pipe.start_auto_thread();

    if (cmd == "serve") {
        direction.start_scheduler();
        int rc = run_server(cfg, store, router, pipe, research, direction);
        direction.stop_scheduler();
        pipe.stop_auto();
        return rc;
    }

    // 默认：原生桌面界面（同时后台起网页服务，手机/平板可局域网访问）
    direction.start_scheduler();
    start_server_bg(cfg, store, router, pipe, research, direction);
    int rc = run_gui(cfg, store, router, pipe, research);
    stop_server_bg();
    direction.stop_scheduler();
    pipe.stop_auto();
    return rc;
}
