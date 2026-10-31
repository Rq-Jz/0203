// src/followup_intent.h — 追问方式与登录许可的纯规则判断（无网络、无模型）。
#pragma once
#include <initializer_list>
#include <string>

namespace qq {

bool followup_has_phrase(const std::string& text, std::initializer_list<const char*> keys);
int followup_utf8_len(const std::string& text);

// auto 时按问题措辞判断；其余合法值原样返回；未知值当作 auto。
std::string resolve_followup_mode(const std::string& requested, const std::string& question);

// 本轮是否允许使用视频登录态。默认否；只有 UI 明确允许或问题里明确说
// “可以用登录”才为真；任何否定说法（“不要登录/匿名”）都优先关闭。
bool followup_login_permitted(const std::string& question, bool allow_video_login);

// 问题里是否包含明确的匿名/拒绝登录要求。
bool followup_login_forbidden(const std::string& question);

} // namespace qq
