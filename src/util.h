// src/util.h — 通用工具：字符串/编码/时间/文件/HTML/日志
#pragma once
#include <string>
#include <vector>

namespace qq {

// ---- 字符串 ----
std::string trim(const std::string& s);
std::string to_lower(std::string s);
bool starts_with(const std::string& s, const std::string& p);
bool ends_with(const std::string& s, const std::string& p);
std::string replace_all(std::string s, const std::string& from, const std::string& to);
std::vector<std::string> split(const std::string& s, char sep);
std::string join(const std::vector<std::string>& v, const std::string& sep);

// ---- 编码 ----
std::string wide_to_utf8(const std::wstring& w);
std::wstring utf8_to_wide(const std::string& s);
std::string utf8_sanitize(const std::string& s);   // 把非法 UTF-8 字节替换为 '?'（保证 JSON 可序列化）
std::string gbk_to_utf8(const std::string& s);     // GBK/GB2312 → UTF-8

// ---- 哈希 / 时间 ----
std::string fnv1a_hex(const std::string& s);
long long parse_feed_date(const std::string& raw);        // -> epoch 秒(UTC)，失败返回 0
std::string fmt_time(long long epoch, const char* fmt);   // 本地时间格式化
std::string now_str(const char* fmt);
long long now_epoch();

// ---- 文件 / 路径 ----
bool file_read(const std::string& path, std::string& out);
bool file_write(const std::string& path, const std::string& data, bool append = false);
bool path_exists(const std::string& p);
bool dir_exists(const std::string& p);
bool ensure_dir(const std::string& p);   // 不存在则创建（单层）
std::string exe_dir();

// ---- URL / SSRF ----
// 仅允许 http(s)，并拒绝环回、局域网、链路本地、保留地址，以及解析到这些地址的域名。
bool is_private_url(const std::string& url);

// ---- HTML / JSON 辅助 ----
std::string html_to_text(const std::string& html);  // 去标签/解码实体/压缩空白
std::string extract_json_block(const std::string& text);  // 从 LLM 输出里抠出 JSON（支持 ``` 围栏）
std::string utf8_truncate(std::string s, size_t max_bytes); // 字节数截断且不切断 UTF-8 字符
// 删除非法/不完整的 UTF-8 字节。查询词来自模型和标题拼接，偶尔会带半截
// 汉字，写进 JSON 时 nlohmann 会直接抛异常，整轮探索失败。
std::string utf8_scrub(const std::string& s);

// ---- 日志（stdout + 文件 + 内存环形缓冲） ----
void log_init(const std::string& file_path);
void log_line(const std::string& msg);
std::vector<std::string> log_tail(int n);

} // namespace qq
