// Deterministic video-source checks (no network, no config).
#include "../src/video_source.h"

#include "json.hpp"

#include <cstdio>
#include <string>

using namespace qq;
using nlohmann::json;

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
    check(parse_cn_count("3.2万") == 32000, "parse 3.2万");
    check(parse_cn_count("1.2亿") == 120000000, "parse 1.2亿");
    check(parse_cn_count("1,234") == 1234, "parse comma number");
    check(parse_cn_count("10万+") == 100000, "parse 10万+");
    check(parse_cn_count("粉丝") == 0, "parse text without number");

    check(video_authority(1000000, false) == 3, "1M followers is top creator");
    check(video_authority(100000, false) == 2, "100k followers is creator");
    check(video_authority(99999, false) == 1, "below 100k is ordinary");
    check(video_authority(0, true) == 4, "verified account is official");
    check(video_authority_label(3) == "头部创作者", "top creator label");
    check(video_authority_label(1) == "普通账号", "ordinary label");

    // 评论不是事实：玩梗、情绪、提问、质疑、事实性说法要分开标。
    check(comment_kind_of("哈哈这波操作太典了", 10) == "joke", "joke comment");
    check(comment_kind_of("这是假的，别信", 60) == "dispute", "dispute comment");
    check(comment_kind_of("请问什么时候上线？", 1) == "question", "question comment");
    check(comment_kind_of("期待已久，太棒了", 1) == "emotion", "emotion comment");
    check(comment_kind_of("2.5 版本 10 月 20 日上线，价格 98 元", 3) == "fact",
          "factual-looking comment");
    check(comment_kind_of("我还以为是我的4060带不动更新之后的2077了", 69) == "other",
          "hardware model alone is not a factual claim");
    check(comment_kind_of("预购价 298 元，10 月 22 日解锁", 12) == "fact",
          "price and date are factual anchors");
    check(comment_kind_label("dispute") == "质疑/纠错", "dispute label");
    check(comment_kind_label("fact") == "事实性说法", "fact label");
    check(comment_truth_note("joke", false).find("非事实") != std::string::npos,
          "joke truth note says not a fact");
    check(comment_truth_note("fact", true).find("作者") != std::string::npos,
          "author comment marked as author claim");
    check(comment_truth_note("joke", true).find("非事实") != std::string::npos,
          "author joke marked non-fact");
    check(!video_is_derivative("2.5 版本更新说明", "剪辑：某某"), "credits in description not derivative");

    // 信任档位：官方 > 非二创大博主/高播放 > 普通视频 > 二创转载。
    check(video_is_derivative("【二创】某游戏混剪", ""), "derivative detected");
    check(!video_is_derivative("2.5 版本更新说明", "官方发布"), "original video not derivative");
    VideoMeta vm;
    vm.authority = 3;
    vm.views = 500000;
    video_apply_trust(vm, "2.5 更新内容", "官方说明");
    check(vm.trust_tier == 2 && !vm.derivative, "big original video is trust tier 2");
    VideoMeta vd;
    vd.authority = 4;
    video_apply_trust(vd, "二创 高燃混剪", "");
    check(vd.trust_tier == 3, "official account outranks derivative");
    VideoMeta v0;
    v0.authority = 1;
    v0.followers = 1000;
    video_apply_trust(v0, "混剪", "");
    check(v0.trust_tier == 0, "derivative falls to tier 0");
    VideoMeta v1;
    v1.authority = 1;
    v1.followers = 1000;
    video_apply_trust(v1, "2.5 更新说明", "");
    check(v1.trust_tier == 1, "ordinary original video is tier 1");

    const long long now = 1700000000;
    check(video_weight_score(1200000, 5000000, 600000, 12000,
                             now - 10 * 86400, now) == 12,
          "high heat is clamped to 12");
    check(video_weight_score(120000, 350000, 12000, 150,
                             now - 60 * 86400, now) == 8.5,
          "mid-size creator weight");
    check(video_weight_score(0, 0, 0, 0, now - 800 * 86400, now) == 0,
          "old cold video never goes negative");
    check(video_weight_score(50000, 0, 0, 0, 0, now) == 1,
          "10k-100k followers adds one point");

    check(is_video_platform_url("https://www.bilibili.com/video/BV1xx411c7mD"),
          "bilibili video URL");
    check(!is_video_platform_url("https://www.bilibili.com/read/cv1"),
          "bilibili article is not a video");
    check(is_video_platform_url("https://b23.tv/abc123"), "b23 short URL");
    check(is_video_platform_url("https://www.douyin.com/video/712345"), "douyin video URL");
    check(is_video_platform_url("https://www.douyin.com/shipin/712345"), "douyin shipin URL");
    check(is_video_platform_url("https://www.douyin.com/note/712345"), "douyin note URL");
    check(is_video_platform_url("https://www.iesdouyin.com/share/video/712345"),
          "iesdouyin share URL");
    check(!is_video_platform_url("https://www.douyin.com/user/abc"),
          "douyin user page is not a video");
    check(!is_video_platform_url("https://www.youtube.com/watch?v=1"),
          "other video sites are not handled");

    const std::string browser_json = R"JSON({
      "detail": {
        "aweme_id": "712345",
        "desc": "新版本上线说明。",
        "create_time": 1700000000,
        "video": {"duration": 186000},
        "author": {
          "nickname": "测试作者",
          "sec_uid": "sec-test",
          "follower_count": 1200000
        },
        "statistics": {
          "play_count": 5000000,
          "digg_count": 600000,
          "comment_count": 12000,
          "collect_count": 30000,
          "share_count": 1000
        },
        "text_extra": [{"hashtag_name": "测试话题"}]
      },
      "comments": [
        {"text": "这是假的，别信", "user": {"nickname": "甲"},
         "digg_count": 60, "create_time": 1700000100,
         "reply_comment_total": 2, "pinned": true},
        {"text": "这个说法不实，已经辟谣", "user": {"nickname": "乙"},
         "digg_count": 10, "create_time": 1700000200},
        {"text": "等官方后续说明", "user": {"nickname": "丙"},
         "digg_count": 1, "create_time": 1700000300}
      ],
      "comment_total": 4200,
      "ai_text": "第一段：新版本已经上线。第二段：官方还没有发布公告。"
    })JSON";

    PageRow page;
    std::string err;
    bool ok = douyin_parse_page(
        "https://www.douyin.com/video/712345", "测试视频",
        "测试视频\n新版本上线说明。\n", browser_json,
        20, true, true, page, err);
    check(ok, "douyin parser accepts browser payload");
    if (ok) {
        check(page.domain == "douyin.com", "douyin page domain");
        check(page.author == "测试作者", "douyin author");
        check(page.url == "https://www.douyin.com/video/712345", "douyin canonical URL");
        check(page.text.find("热门评论") != std::string::npos, "comments enter page text");
        check(page.video_json.find("douyin_ai_text") != std::string::npos,
              "AI transcript source stored");

        json v = json::parse(page.video_json, nullptr, false);
        check(v.is_object(), "video_json is valid JSON");
        check(v.value("platform", std::string()) == "douyin", "video platform");
        check(v.value("followers", 0LL) == 1200000, "follower count");
        check(v.value("views", 0LL) == 5000000, "view count");
        check(v.value("comment_count", 0LL) == 12000, "numeric comment_count");
        check(v.contains("comments") && v["comments"].is_array() &&
                  v["comments"].size() == 3,
              "comments are a separate array");
        check(v.value("comment_sampled", 0) == 3, "sampled comment count");
        check(v.value("comment_total", 0LL) == 4200, "total comment count");
        check(v.value("comment_disputed", false), "dispute heuristic");
        check(v.value("comment_dispute_count", 0) >= 2, "dispute count");
        check(v.value("transcript_status", std::string()) == "platform_ai",
              "transcript status");
        check(v.value("authority", 0) == 3, "1.2M follower authority");
        check(v.value("authority_label", std::string()) == "头部创作者",
              "authority label");
        check(v.value("weight", 0.0) > 0, "weight is calculated");
    }

    // 不读取文稿/评论时也必须如实标注，而不是假装没有这个入口。
    PageRow page2;
    std::string err2;
    bool ok2 = douyin_parse_page(
        "https://www.douyin.com/video/712345", "测试视频",
        "测试视频\n新版本上线说明。\n", browser_json,
        0, false, false, page2, err2);
    check(ok2, "douyin parser works without transcript/comments");
    if (ok2) {
        json v2 = json::parse(page2.video_json, nullptr, false);
        check(v2.value("comment_status", std::string()) == "not_attempted",
              "comments marked not_attempted");
        check(v2.value("transcript_status", std::string()) == "none",
              "transcript marked none when disabled");
        check(v2.value("transcript_note", std::string()).find("已关闭") != std::string::npos,
              "transcript disabled note");
    }

    // 登录态字幕只补进已抓取的 B站页面，不能凭空改匿名结论。
    PageRow bp;
    bp.text = "【哔哩哔哩视频】测试\n";
    bp.video_json = R"JSON({"transcript_status":"login_required","transcript_text":""})JSON";
    std::string berr;
    bool bok = bilibili_apply_login_transcript(bp, "第一句字幕 第二句字幕",
                                               "B站登录态字幕", berr);
    check(bok, "login transcript applied");
    if (bok) {
        json bv = json::parse(bp.video_json, nullptr, false);
        check(bv.value("transcript_status", std::string()) == "available",
              "login transcript status");
        check(bv.value("transcript_source", std::string()) == "bilibili_subtitle_login",
              "login transcript source");
        check(bv.value("transcript_text", std::string()).find("第一句") != std::string::npos,
              "login transcript stored");
        check(bp.text.find("第一句字幕") != std::string::npos,
              "login transcript appended to page text");
    }
    PageRow ep;
    std::string eerr;
    check(!bilibili_apply_login_transcript(ep, "  ", "", eerr),
          "empty login transcript rejected");

    if (failures == 0) {
        std::printf("ALL PASS\n");
        return 0;
    }
    std::printf("%d FAILED\n", failures);
    return 1;
}
