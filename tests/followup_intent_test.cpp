// Deterministic follow-up mode/login policy checks (no network, no model).
#include "../src/followup_intent.h"

#include <cstdio>
#include <string>

using namespace qq;

static int failures = 0;

static void check(bool ok, const std::string& name) {
    if (ok) {
        std::printf("PASS  %s\n", name.c_str());
    } else {
        std::printf("FAIL  %s\n", name.c_str());
        failures++;
    }
}

int main() {
    check(resolve_followup_mode("research", "随便问问") == "research",
          "explicit research mode is kept");
    check(resolve_followup_mode("evidence", "最近有什么新消息") == "evidence",
          "explicit evidence mode overrides cues");
    check(resolve_followup_mode("bogus", "随便问问") == "evidence",
          "unknown mode falls back to auto rules");
    check(resolve_followup_mode("auto", "这条线索的依据是什么？") == "evidence",
          "evidence question stays on evidence");
    check(resolve_followup_mode("auto", "最近有没有新的公测消息？") == "research",
          "news cue starts a fresh search");
    check(resolve_followup_mode("auto", "这条线索是怎么来的，最近的进展呢？") == "evidence",
          "evidence cue wins over news cue");
    check(resolve_followup_mode("auto", "我想知道这个版本在海外市场卖得怎么样") == "research",
          "long question starts a fresh search");
    check(resolve_followup_mode("auto", "这个怎么理解") == "evidence",
          "short neutral question stays on evidence");

    check(!followup_login_permitted("查一下最新消息", false),
          "login is anonymous by default");
    check(followup_login_permitted("查一下最新消息", true),
          "checkbox permission is honored");
    check(followup_login_permitted("查一下，可以用登录", false),
          "explicit phrase permits login");
    check(followup_login_permitted("查一下，用我的账号看视频", false),
          "account phrase permits login");
    check(!followup_login_permitted("查一下，不要登录", false),
          "explicit refusal stays anonymous");
    check(!followup_login_permitted("查一下，不要登录", true),
          "refusal beats the checkbox");
    check(!followup_login_permitted("这次匿名查就行", true),
          "anonymous request beats the checkbox");
    check(followup_login_permitted("不用匿名，可以用登录", false),
          "double negative still permits login");
    check(!followup_login_permitted("不要用账号", false),
          "account refusal stays anonymous");
    check(followup_login_permitted("用账号登录，查一下", true),
          "account login is still allowed when checked");
    check(!followup_login_forbidden("查一下最新消息"),
          "ordinary question is not a refusal");

    check(followup_utf8_len("abc") == 3, "ASCII length");
    check(followup_utf8_len("追问") == 2, "CJK length counts characters");
    check(followup_utf8_len("A追B") == 3, "mixed length counts characters");

    if (failures) {
        std::printf("%d CHECK(S) FAILED\n", failures);
        return 1;
    }
    std::printf("ALL PASS\n");
    return 0;
}
