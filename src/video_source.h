// src/video_source.h — 视频平台（哔哩哔哩 / 抖音）检索与正文整理
//
// 视频没有可直接读取的语音轨道，这里不依赖视觉模型，只用平台公开的
// 标题、简介、平台自动文稿/章节、UP 主信息和评论区文字做交叉核对材料。
// 评论只作旁证：它不增加“来源数”，也不会把一条视频变成多源印证。
#pragma once
#include <string>
#include <vector>

#include "store.h"

namespace qq {

class BrowserFetcher;

struct VideoComment {
    std::string author, text;
    long long likes = 0;
    int replies = 0;
    bool is_up = false;      // UP 主 / 视频作者本人的回复
    bool pinned = false;     // 置顶
    long long ctime = 0;
    // 评论不是事实，但“玩梗/情绪/提问/质疑/事实性说法”要分开标；
    // 界面把它们作为独立引用展示，不能混进 claim 或事实清单。
    std::string kind;        // joke / emotion / question / dispute / fact / other
    std::string kind_label;  // 玩梗 / 情绪 / 提问 / 质疑纠错 / 事实性说法 / 其他
    std::string truth_note;  // 未核实 / 与视频说法冲突（未核实）等
};

struct VideoItem {
    std::string platform;    // bilibili / douyin
    std::string title, url, snippet;
    std::string author, author_id, published, description;
    long long views = 0, likes = 0, comments = 0, favorites = 0;
    long long followers = 0, pub_ts = 0;
    double weight = 0;       // 0~12：大 V、播放量、互动量、评论热度、时效
    int authority = 1;       // 1 普通账号 / 2 创作者 / 3 头部创作者 / 4 官方/认证
    std::string authority_label;
};

// 用户指定优先读取的播主。仅用于检索顺序，不改变事实核验标准。
struct VideoCreator {
    std::string platform;      // bilibili / douyin
    std::string platform_id;   // B站 mid；抖音 sec_uid；名称兜底时 name:<name>
    std::string name, url;
    long long followers = 0;
    bool best_effort = false;  // 抖音等无法列出完整作品列表的平台
    std::string note;
};

// 视频页的结构化材料，最终序列化进 pages.video_json，供界面和后续核对使用。
struct VideoMeta {
    std::string platform, url, author, author_id, description, published;
    long long followers = 0, views = 0, likes = 0, comments = 0;
    long long favorites = 0, coins = 0, shares = 0, pub_ts = 0, duration_sec = 0;
    double weight = 0;
    int authority = 1;
    std::string authority_label;
    std::vector<std::string> weight_reasons;
    bool verified = false;
    // 信任档位只影响排序和展示，不会把视频变成“已核实事实”。
    // 3 官方/认证；2 高信任（大博主/高播放，非二创）；1 普通视频；0 二创/转载。
    int trust_tier = 1;
    bool derivative = false;          // 二创/剪辑/搬运/切片等衍生内容
    std::string trust_label;          // 人类可读的档位说明
    std::string platform_note;        // 平台自己标注的“含AI生成内容”等

    // transcript_status: available / platform_ai / login_required / none / not_attempted
    std::string transcript_status = "not_attempted";
    std::string transcript_source;    // bilibili_subtitle / douyin_ai_text / douyin_chapters
    std::string transcript_text;
    std::string transcript_note;

    // comment_status: ok / empty / blocked / not_attempted
    std::string comment_status = "not_attempted";
    long long comment_total = 0;
    int comment_sampled = 0;
    bool comment_disputed = false;
    int comment_dispute_count = 0;
    std::string comment_summary;
    std::vector<VideoComment> comment_items;
};

bool is_bilibili_video_url(const std::string& url);
bool is_douyin_video_url(const std::string& url);
// 只把真正的视频详情页算作视频；B站专栏 /read/、动态等仍按普通网页处理。
bool is_video_platform_url(const std::string& url);
// 攻略/全收集/速通类视频：适合做玩法参考，不适合当“最近发生了什么”的线索。
bool video_looks_like_guide(const std::string& text);

// 哔哩哔哩公开搜索接口（无需登录）。失败时返回空并填 err。
std::vector<VideoItem> bilibili_search_videos(const std::string& query,
                                              const std::string& user_agent,
                                              int want, std::string& err);

// 解析用户输入的播主：B站空间链接/UID/昵称，抖音主页链接/昵称。
// B站会尽量解析到 mid；抖音优先从主页链接取 sec_uid，只有昵称时标记 best_effort。
bool video_resolve_creator(const std::string& platform, const std::string& input,
                           const std::string& user_agent, VideoCreator& out, std::string& err);

// 列出某个 B 站 UP 主最近的视频；query 非空时优先按该关键词在该 UP 主空间内检索。
// 失败时返回空并填 err，调用方应回退到普通搜索，不要让整轮探索失败。
std::vector<VideoItem> bilibili_creator_videos(const std::string& mid, const std::string& name,
                                               const std::string& query, int want,
                                               const std::string& user_agent, std::string& err,
                                               BrowserFetcher* browser = nullptr);

// 用哔哩哔哩公开接口取视频简介、UP 主粉丝数、评论和（若公开的）字幕，
// 拼成可供事实抽取的正文，并写入 page.video_json。
bool bilibili_fill_page(const std::string& url, const std::string& user_agent,
                        int comment_limit, bool want_comments,
                        PageRow& page, std::string& err);

// 匿名接口标记“字幕需登录”后，用浏览器登录态读到的字幕补进已抓取的页面。
// 只更新 video_json 的字幕字段和正文里的字幕段，不写任何 Cookie。
bool bilibili_apply_login_transcript(PageRow& page, const std::string& transcript,
                                     const std::string& note, std::string& err);

// 解析浏览器渲染后的抖音视频页。browser_video_json 是浏览器小工捕获的
// 页面自有接口数据（详情 / 评论 / 隐藏 AI 文稿），可为空；为空时退回 DOM 文本。
bool douyin_parse_page(const std::string& url, const std::string& page_title,
                       const std::string& rendered_text, const std::string& browser_video_json,
                       int comment_limit, bool want_comments, bool want_ai_text,
                       PageRow& page, std::string& err);

// “3.2万” / “1.2亿” / “1,234” → 数字。
long long parse_cn_count(const std::string& s);

// 评论区只作观众反应材料：把玩梗、情绪、提问、质疑纠错和事实性说法分开。
// 返回值是稳定的英文标签，界面再翻成中文。
std::string comment_kind_of(const std::string& text, long long likes);
std::string comment_kind_label(const std::string& kind);
// 评论的“真伪”无法只靠评论本判断；这里只给出诚实的核实状态，
// 例如“玩梗/调侃（非事实）”“提出质疑/纠错（未核实）”。
std::string comment_truth_note(const std::string& kind, bool is_up);
// 二创/剪辑/搬运/切片/合集等衍生视频。非二创 + 大博主/高播放才进高信任档。
bool video_is_derivative(const std::string& title, const std::string& description);
// 根据作者、播放量和是否二创写入 VideoMeta 的 trust_tier/trust_label。
void video_apply_trust(VideoMeta& m, const std::string& title,
                       const std::string& description);

// 0~12 的可测试权重；now_ts 由调用方传入，便于固定时间做测试。
double video_weight_score(long long followers, long long views, long long likes,
                          long long comments, long long pub_ts, long long now_ts);
std::vector<std::string> video_weight_reasons(long long followers, long long views,
                                              long long likes, long long comments,
                                              long long pub_ts, long long now_ts);
int video_authority(long long followers, bool verified);
std::string video_authority_label(int authority);

std::string video_weight_note(const VideoItem& v);
std::string video_meta_json(const VideoMeta& v);

} // namespace qq
