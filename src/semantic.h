// src/semantic.h — 文本相似度、数字锚点与本地向量工具（研究与方向引擎共用）
#pragma once
#include <set>
#include <string>
#include <vector>
#include "config.h"

namespace qq {

std::vector<std::string> utf8_chars(const std::string& s);
std::set<std::string> sim_tokens(const std::string& text);
double jaccard(const std::set<std::string>& a, const std::set<std::string>& b);
std::set<std::string> number_tokens(const std::string& s);
std::set<std::string> distinctive_numbers(const std::string& s);
bool numeric_compatible(const std::string& a, const std::string& b);
double containment(const std::set<std::string>& a, const std::set<std::string>& b);
bool numbers_anchored(const std::string& a, const std::string& b);
double cosine_sim(const std::vector<float>& a, const std::vector<float>& b);

// 调用本机向量模型。失败时返回 false，调用方退回字面匹配。
bool embed_texts(const Config& cfg, const std::vector<std::string>& texts,
                 std::vector<std::vector<float>>& out, std::string& err);

// 两条事实陈述是否在说同一件事（语义 + 数字锚点约束）。
bool same_fact_text(const std::string& a, const std::string& b,
                    const std::vector<float>* va = nullptr,
                    const std::vector<float>* vb = nullptr);

} // namespace qq
