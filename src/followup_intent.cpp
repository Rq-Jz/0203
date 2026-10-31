// src/followup_intent.cpp — 追问方式与登录许可的纯规则判断。
#include "followup_intent.h"

namespace qq {

bool followup_has_phrase(const std::string& text, std::initializer_list<const char*> keys) {
    for (const char* k : keys)
        if (text.find(k) != std::string::npos) return true;
    return false;
}

int followup_utf8_len(const std::string& text) {
    int n = 0;
    for (unsigned char c : text)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

std::string resolve_followup_mode(const std::string& requested, const std::string& question) {
    std::string mode = requested;
    if (mode != "auto" && mode != "evidence" && mode != "research") mode = "auto";
    if (mode != "auto") return mode;

    // 问“这条线索本身可不可信”时只读证据；问外部世界的新情况才去检索。
    bool evidence_cue = followup_has_phrase(question, {
        "证据", "依据", "怎么来的", "来源是哪", "这条线索", "原文", "引文",
        "怎么判断", "可信吗", "可靠吗", "时间链", "证据包", "推断"
    });
    bool research_cue = followup_has_phrase(question, {
        "查一下", "查查", "搜一下", "搜索", "最新", "新消息", "新进展",
        "进展", "后续", "现在", "目前", "确认一下", "别的", "其他",
        "更多", "补充", "更新", "发生了什么", "公布", "宣布", "公测",
        "内测", "上线", "发售", "发布", "开服", "版本", "联动", "卡池",
        "价格", "销量", "财报", "收购", "裁员", "诉讼", "下架", "道歉",
        "回应", "延期", "跳票", "涨价", "降价", "泄露", "爆料", "辟谣"
    });
    int chars = followup_utf8_len(question);
    return (!evidence_cue && (research_cue || chars >= 18)) ? "research" : "evidence";
}

bool followup_login_forbidden(const std::string& question) {
    if (followup_has_phrase(question, {
        "不用登录", "不要登录", "别用登录", "别登录", "不要用登录",
        "不需要登录", "不要用账号", "别用账号"
    })) return true;
    // “匿名”通常是拒绝登录；但“不用匿名，可以登录”是明确许可。
    bool reject_anonymous = followup_has_phrase(question, {
        "不用匿名", "不要匿名", "别匿名", "无需匿名"
    });
    return !reject_anonymous && question.find("匿名") != std::string::npos;
}

bool followup_login_permitted(const std::string& question, bool allow_video_login) {
    if (followup_login_forbidden(question)) return false;
    if (allow_video_login) return true;
    return followup_has_phrase(question, {
        "可以用登录", "允许登录", "用登录态", "可以登录", "带上登录",
        "用我的账号", "用账号登录", "开启登录", "打开登录", "调用登录"
    });
}

} // namespace qq
