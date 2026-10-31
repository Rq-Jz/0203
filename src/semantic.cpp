// src/semantic.cpp — 文本相似度、数字锚点与本地向量工具
#include "semantic.h"
#include "http_client.h"
#include "util.h"
#include "json.hpp"
#include <cctype>
#include <cmath>
#include <map>

using nlohmann::json;

namespace qq {

std::vector<std::string> utf8_chars(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = 1;
        if ((c & 0x80) == 0) n = 1;
        else if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        if (i + n > s.size()) n = 1;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

std::set<std::string> sim_tokens(const std::string& text) {
    std::set<std::string> out;
    std::string word;
    for (unsigned char c : text) {
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (alnum) {
            word += (char)std::tolower(c);
        } else {
            if (word.size() >= 2) out.insert(word);
            word.clear();
        }
    }
    if (word.size() >= 2) out.insert(word);
    auto chars = utf8_chars(text);
    for (size_t i = 0; i < chars.size(); ++i) {
        if ((unsigned char)chars[i][0] < 0xE0) continue;
        out.insert(chars[i]);
        if (i + 1 < chars.size() && (unsigned char)chars[i + 1][0] >= 0xE0)
            out.insert(chars[i] + chars[i + 1]);
    }
    return out;
}

double jaccard(const std::set<std::string>& a, const std::set<std::string>& b) {
    if (a.empty() || b.empty()) return 0;
    size_t inter = 0;
    for (auto& x : a) if (b.count(x)) inter++;
    size_t uni = a.size() + b.size() - inter;
    return uni ? (double)inter / (double)uni : 0;
}

std::set<std::string> number_tokens(const std::string& s) {
    std::set<std::string> out;
    std::string cur;
    for (unsigned char c : s) {
        if (c >= '0' && c <= '9') {
            cur += (char)c;
        } else if (!cur.empty()) {
            out.insert(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) out.insert(cur);
    return out;
}

std::set<std::string> distinctive_numbers(const std::string& s) {
    std::set<std::string> out;
    for (auto& n : number_tokens(s)) {
        if (n.size() < 3) continue;
        bool year = n.size() == 4 && (starts_with(n, "19") || starts_with(n, "20"));
        if (!year) out.insert(n);
    }
    return out;
}

bool numeric_compatible(const std::string& a, const std::string& b) {
    auto na = number_tokens(a), nb = number_tokens(b);
    bool ya = false, yb = false;
    for (auto& x : na) if (x.size() == 4 && (starts_with(x, "19") || starts_with(x, "20"))) ya = true;
    for (auto& x : nb) if (x.size() == 4 && (starts_with(x, "19") || starts_with(x, "20"))) yb = true;
    if (ya != yb) return false;
    if (na.empty() || nb.empty()) return true;
    for (auto& x : na)
        if (nb.count(x)) return true;
    return false;
}

double containment(const std::set<std::string>& a, const std::set<std::string>& b) {
    if (a.empty() || b.empty()) return 0;
    size_t inter = 0;
    for (auto& x : a) if (b.count(x)) inter++;
    return (double)inter / (double)std::min(a.size(), b.size());
}

bool numbers_anchored(const std::string& a, const std::string& b) {
    auto na = distinctive_numbers(a), nb = distinctive_numbers(b);
    if (na.empty() || nb.empty()) return false;
    bool a_in_b = true, b_in_a = true;
    for (auto& x : na) if (!nb.count(x)) { a_in_b = false; break; }
    for (auto& x : nb) if (!na.count(x)) { b_in_a = false; break; }
    return a_in_b || b_in_a;
}

double cosine_sim(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size() || a.empty()) return 0;
    double dot = 0, na = 0, nb = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        dot += (double)a[i] * b[i];
        na += (double)a[i] * a[i];
        nb += (double)b[i] * b[i];
    }
    if (na <= 0 || nb <= 0) return 0;
    return dot / (std::sqrt(na) * std::sqrt(nb));
}

bool embed_texts(const Config& cfg, const std::vector<std::string>& texts,
                 std::vector<std::vector<float>>& out, std::string& err) {
    out.clear();
    if (!cfg.embedding.enabled) { err = "未启用"; return false; }
    if (texts.empty()) return true;
    json req;
    req["model"] = cfg.embedding.model;
    req["input"] = texts;
    std::map<std::string, std::string> h;
    if (!cfg.embedding.api_key.empty()) h["Authorization"] = "Bearer " + cfg.embedding.api_key;
    std::string base = cfg.embedding.base_url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    HttpResponse r = http_post_json(base + "/embeddings", req.dump(),
                                    cfg.embedding.timeout_seconds, h);
    if (!r.ok()) {
        err = r.err.empty() ? "HTTP " + std::to_string(r.status) : r.err;
        return false;
    }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) {
        err = "响应格式异常";
        return false;
    }
    std::vector<std::vector<float>> got(texts.size());
    int seq = 0;
    for (auto& e : j["data"]) {
        if (!e.is_object() || !e.contains("embedding") || !e["embedding"].is_array()) continue;
        int idx = e.value("index", seq);
        if (idx < 0 || idx >= (int)got.size()) continue;
        std::vector<float> v;
        v.reserve(e["embedding"].size());
        for (auto& x : e["embedding"])
            if (x.is_number()) v.push_back(x.get<float>());
        if (v.empty()) continue;
        got[idx] = std::move(v);
        seq++;
    }
    for (auto& v : got)
        if (v.empty()) { err = "向量数量不匹配"; return false; }
    out = std::move(got);
    return true;
}

bool same_fact_text(const std::string& a, const std::string& b,
                    const std::vector<float>* va, const std::vector<float>* vb) {
    if (!numeric_compatible(a, b)) return false;
    auto ta = sim_tokens(a), tb = sim_tokens(b);
    if (jaccard(ta, tb) >= 0.55) return true;
    bool vectors = va && vb && va->size() == vb->size() && !va->empty();
    double cos = vectors ? cosine_sim(*va, *vb) : 0;
    if (numbers_anchored(a, b) && ((vectors && cos >= 0.80) || containment(ta, tb) >= 0.65))
        return true;
    if (vectors && number_tokens(a).empty() && number_tokens(b).empty() &&
        cos >= 0.92 && containment(ta, tb) >= 0.55)
        return true;
    return false;
}

} // namespace qq
