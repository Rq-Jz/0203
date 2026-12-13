// tests/search_quality_test.cpp — W1~W4 检索质量、时效与源健康回归测试（不联网、不调真实模型）
#include "../src/direction.h"
#include "../src/model_router.h"
#include "../src/store.h"
#include "../src/util.h"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++g_fail;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    using namespace qq;
    using nlohmann::json;

    // 1) 多实体方向拆分：并列品牌/作品拆成独立主体，绝不合并成一条
    {
        DirectionRow d;
        d.name = "二游";
        d.intent = "米哈游 库洛 鹰角 原神 绝区零 崩铁 终末地";
        auto subs = split_direction_subjects(d, json::array());
        check(subs.size() == 7, "multi-entity intent splits into 7 individual subjects");
    }
    {
        DirectionRow d;
        d.name = "绝区零 原神 明日方舟终末地 崩坏星穹铁道";
        d.intent = "";
        auto subs = split_direction_subjects(d, json::array());
        check(subs.size() == 4, "multi-entity direction name splits into 4 subjects");
    }
    {
        DirectionRow d;
        d.name = "游戏";
        d.intent = "关注新作发布、公司动态、技术变化和玩家社区争议，优先跟进有后续的事件";
        auto subs = split_direction_subjects(d, json::array());
        check(subs.empty(), "generic direction + descriptive intent yields no fake subjects");
    }

    // 2) 畸形 / 堆砌 / 意图句查询拦截
    check(query_is_malformed_or_stacked("site:mihoyo.com 米"),
          "single-char site query rejected");
    check(!query_is_malformed_or_stacked("site:mihoyo.com 绝区零 更新"),
          "valid CJK site query accepted");
    check(!query_is_malformed_or_stacked("site:rockstargames.com GTA6"),
          "valid ASCII site query accepted");
    check(query_is_malformed_or_stacked("米哈游 库洛 鹰角 原神 绝区零 崩铁 终末地"),
          "stacked 7-entity CJK query rejected");
    check(query_is_malformed_or_stacked("HoYoverse Hypergryph Kuro Games"),
          "stacked 3-brand English query rejected");
    check(query_is_malformed_or_stacked("关注新作发布、公司动态、技术变化和玩家争议"),
          "raw descriptive intent sentence rejected as search query");
    check(!query_is_malformed_or_stacked("绝区零 最新 更新 公告"),
          "atomic CJK event query accepted");
    check(!query_is_malformed_or_stacked("Arknights Endfield news update"),
          "atomic English event query accepted");

    // 3) 信息源 fail_streak 连续失败计数与成功清零
    {
        const std::string db_path = "build/unit-tests/sq-" + std::to_string(GetCurrentProcessId()) + ".db";
        Store store;
        std::string err;
        check(store.open(db_path, err), "temporary store opens for fail_streak test");
        SourceDef s;
        s.name = "测试源";
        s.url = "https://example.com/rss.xml";
        s.category_hint = "科技";
        long long sid = store.add_source(s, err);
        check(sid > 0, "source inserted");

        for (int i = 0; i < 5; ++i)
            store.update_source_fetch(sid, "fail", "WinHTTP 12029");
        auto list1 = store.list_sources();
        check(list1.size() == 1 && list1[0].fail_streak == 5,
              "fail_streak increments to 5 after 5 consecutive failures");

        store.update_source_fetch(sid, "ok:12", "");
        auto list2 = store.list_sources();
        check(list2.size() == 1 && list2[0].fail_streak == 0,
              "fail_streak resets to 0 after successful fetch");

        // 4) select_pages 任务默认路由到本地模型
        Config cfg;
        cfg.local_llm.enabled = true;
        cfg.local_llm.base_url = "http://127.0.0.1:11434/v1";
        cfg.local_llm.model = "qwen2.5:7b-instruct";
        cfg.budget.cloud_enabled = true;
        cfg.llm.api_key = "fake";
        cfg.llm.base_url = "https://api.deepseek.com";
        cfg.llm.model = "deepseek-v4-flash";
        ModelRouter router(cfg, store);
        check(router.lane("select_pages") == "local",
              "select_pages routes to local lane by default");

        store.close();
        std::remove(db_path.c_str());
        std::remove((db_path + "-wal").c_str());
        std::remove((db_path + "-shm").c_str());
    }

    if (g_fail) {
        std::printf("%d FAILED\n", g_fail);
        return 1;
    }
    std::printf("ALL PASS\n");
    return 0;
}
