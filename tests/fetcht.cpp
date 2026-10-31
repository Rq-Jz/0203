// tests/fetcht.cpp — 采集链路诊断：抓取几个源，看响应头部字节 + 解析结果
#include <cstdio>
#include <string>
#include "http_client.h"
#include "feed.h"
#include "util.h"

using namespace qq;

int main() {
    const char* urls[] = {
        "https://www.ithome.com/rss/",
        "https://github.blog/feed/",
        "https://sspai.com/feed",
        "https://www.apple.com/newsroom/rss-feed.rss",
    };
    for (auto u : urls) {
        HttpResponse r = http_get(u, 20, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) QianQie/1.0");
        printf("== %s\n", u);
        printf("   status=%d err=[%s] body=%zu bytes\n", r.status, r.err.c_str(), r.body.size());
        if (!r.body.empty()) {
            printf("   head-hex(前20字节): ");
            for (size_t i = 0; i < 20 && i < r.body.size(); ++i) printf("%02X ", (unsigned char)r.body[i]);
            printf("\n   head-text: %.100s\n", utf8_truncate(r.body, 100).c_str());
            // 数一下 <item 出现次数
            size_t cnt = 0, pos = 0;
            while ((pos = r.body.find("<item", pos)) != std::string::npos) { cnt++; pos += 5; }
            size_t ecnt = 0; pos = 0;
            while ((pos = r.body.find("<entry", pos)) != std::string::npos) { ecnt++; pos += 6; }
            printf("   <item 计数=%zu  <entry 计数=%zu\n", cnt, ecnt);
            auto items = parse_feed(r.body, u);
            printf("   parse_feed -> %zu 条\n", items.size());
            if (!items.empty()) printf("   第一条: %s | %s\n", utf8_truncate(items[0].title, 60).c_str(), utf8_truncate(items[0].link, 70).c_str());
        }
        printf("\n");
    }
    return 0;
}
