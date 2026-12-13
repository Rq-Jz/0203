#include "../src/content_filter.h"
#include "../src/util.h"
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
using namespace qq;
namespace {
const std::time_t now = 1796860800; // 2026-12-10 00:00:00 UTC
void require(bool b) { if (!b) throw std::runtime_error("assertion failed"); }
PageRow page(std::string title="报道",std::string text="") {
    PageRow p; p.url="https://example.com/news/12345.html"; p.title=title;
    p.text=text.empty()?std::string(250,'x'):text; p.published="2026-12-09"; return p;
}
FilterContext discovery() {
    FilterContext c; c.direction_name="二游";
    c.subject_anchors={"原神","绝区零","鸣潮","明日方舟","崩坏","碧蓝航线","少女前线"}; return c;
}
FilterContext event() {
    FilterContext c; c.mode=FilterMode::EventTrack; c.subject_anchors={"Cyberpunk 2077"};
    c.event_anchors={"Phantom Liberty"}; c.hard_versions={"2.5"}; return c;
}
}
int main() {
    int passed=0,failed=0;
    auto test=[&](const char* name,const std::function<void()>& fn) {
        try { fn(); ++passed; std::cout<<"PASS "<<name<<'\n'; }
        catch(const std::exception& e) { ++failed; std::cerr<<"FAIL "<<name<<": "<<e.what()<<'\n'; }
    };
    test("multi entity OR",[]{ ItemRow i; i.id=1; i.link=page().url; i.title="绝区零新角色";
        auto r=screen_local_feed(discovery(),{i},{},nullptr); require(r.size()==1 && r[0].score==10 && !r[0].rescued_by_vec); });
    test("short official CN and EN",[]{
        for (const auto& title:{"绝区零更新","ZZZ update"}) {
            auto c=discovery(); c.subject_anchors.push_back("ZZZ"); std::string reason;
            require(check_serp_prefilter("https://hoyoverse.com/news/123",title,"","ZZZ","en","hoyoverse.com",c,nullptr,reason));
            auto p=page(title); require(verify_page_relevance(p,false,false,c,-1,nullptr,reason)==RelevanceTier::Main);
        }
    });
    test("semantic rescue",[]{ ItemRow i; i.id=1; i.link=page().url; i.title="Zenless Zone Zero";
        auto r=screen_local_feed(discovery(),{i},{{1,.65}},nullptr); require(r.size()==1&&r[0].rescued_by_vec);
        require(screen_local_feed(discovery(),{i},{{1,.59}},nullptr).empty()); });
    test("stale URL month",[]{ std::string r; require(!check_freshness("https://example.com/2024/05/news.html","","",14,false,r,now)&&r=="stale_url"); });
    test("stale published",[]{ auto p=page(); p.published="2025-01-10"; std::string r; std::set<std::string> f;
        require(!check_page_hygiene(p,false,14,{},f,nullptr,r,now)&&r=="stale_published"&&f.empty()); });
    test("missing date",[]{ auto p=page(); p.published=""; std::string r; std::set<std::string> f;
        require(!check_page_hygiene(p,false,14,{},f,nullptr,r,now)&&r=="no_date"); });
    test("Verify historical",[]{ auto p=page(); p.url="https://example.com/2023/01/02/story"; p.published="2023-01-02";
        FilterContext c; c.mode=FilterMode::Verify; c.window_days=-1; std::string r; std::set<std::string> f;
        require(check_page_hygiene(p,false,-1,c,f,nullptr,r,now)&&r.empty()); });
    test("evergreen reasons",[]{ for(const auto& url:{"https://metacritic.com/game/grand-theft-auto-vi","https://gamespot.com/games/gta-6/videos","https://hoyoverse.com/store","https://hoyoverse.com/faq"}) {
        std::string r; require(!check_url_hygiene(url,"","","",false,14,{},nullptr,r,now)&&r=="evergreen_page"); }
        require(!is_evergreen_landing_page("https://metacritic.com/game/gta/news/update","Update")); });
    test("long RPS slug",[]{ const std::string u="https://rockpapershotgun.com/paralives-first-major-update-slips-to-next-year-report";
        require(!is_index_like_page(u,"Paralives delayed")&&url_looks_article_clean(u)); });
    test("sidebar hijack",[]{ auto p=page("Unrelated",std::string(1501,'x')+"绝区零"); std::string r;
        require(verify_page_relevance(p,false,false,discovery(),-1,nullptr,r)==RelevanceTier::Reject&&r=="clickbait_body"); });
    test("event Main and Side",[]{ auto c=event(); std::string r;
        require(verify_page_relevance(page("Patch 2.5"),false,false,c,-1,nullptr,r)==RelevanceTier::Main);
        require(verify_page_relevance(page("Cyberpunk 2077 community"),false,false,c,-1,nullptr,r)==RelevanceTier::Side);
        require(verify_page_relevance(page("Unrelated"),false,false,c,.60,nullptr,r)==RelevanceTier::Reject); });
    test("official version lock",[]{ auto c=event(); std::string r; auto p=page("Cyberpunk 2077 patch 1.2"); p.url="https://cyberpunk.net/news/123";
        require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Reject&&r=="version_mismatch");
        p.title="Cyberpunk 2077 patch 2.5"; require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Main);
        p.title="Cyberpunk 2077 patch 12.50"; require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Reject); });
    test("hard versions",[]{ require(extract_hard_versions("赛博朋克2077 2.5 更新 2026","赛博朋克2077")==std::vector<std::string>{"2.5"});
        require(extract_hard_versions("20.5 19.2")==std::vector<std::string>({"20.5","19.2"}));
        require(extract_hard_versions("5090 3.1 1999 2026 7 3.1")==std::vector<std::string>({"5090","3.1"})); });
    test("grounded and repair",[]{ std::string s="开发团队宣布新版本增加全新地图。";
        auto a=verify_claim_grounding(s,s,s,false,"",nullptr); require(a.ok&&!a.repaired&&a.final_quote==s);
        auto b=verify_claim_grounding(s,"",s,false,"",nullptr); require(b.ok&&b.repaired);
        auto h=verify_claim_grounding("火星发现了外星文明。","火星发现了外星文明。","开发团队正在筹备音乐会。",false,"",nullptr);
        require(!h.ok&&h.reason_code=="quote_ungrounded"); });
    test("unit and negation",[]{ auto u=verify_claim_grounding("销量达到100万。","销量达到100亿。","销量达到100亿。",false,"",nullptr);
        require(!u.ok&&u.reason_code=="unit_mismatch");
        auto n=verify_claim_grounding("获奖名单未公布。","获奖名单已公布。","获奖名单已公布。",false,"",nullptr);
        require(!n.ok&&n.reason_code=="negation_conflict"); });
    test("video metadata",[]{ auto a=verify_claim_grounding("该视频播放量达100万","","",true,"",nullptr); require(a.reason_code=="video_meta_claim");
        auto b=verify_claim_grounding("新版本增加地图。","UP主：xxx 播放量","UP主：xxx 播放量",true,"",nullptr); require(b.reason_code=="video_meta_quote"); });
    test("soft rank",[]{ RankInput a,b; a.url="https://cyberpunk.net/news/123"; a.targeted_official=true;
        b.url="https://reddit.com/r/games/123"; b.tier=RelevanceTier::Side;
        require(score_candidate_soft(a,{},now)>score_candidate_soft(b,{},now));
        double base=score_candidate_soft(a,{},now); a.published="2026-12-09"; require(score_candidate_soft(a,{},now)==base+3);
        a.published="2026-12-01"; require(score_candidate_soft(a,{},now)==base+1.5);
        a.published="2020-01-01"; require(score_candidate_soft(a,{},now)==base); });
    test("audit ledger",[]{ FilterAudit a; a.record_pass("gate1_url"); for(int i=0;i<25;++i) a.record_reject("gate1_url","stale_url","url","title","detail");
        require(a.stage_in.at("gate1_url")==26&&a.stage_pass.at("gate1_url")==1&&a.reason_counts.at("stale_url")==25&&a.samples.size()==20);
        auto j=nlohmann::json::parse(a.to_json().dump()); require(j.size()==4&&j["samples"].size()==20&&j["samples"][0]["detail"]=="detail");
        require(a.summary_line().find("拒收 25")!=std::string::npos); });
    test("freshness formats and precedence",[]{ std::string r;
        for(const auto& d:{"2026年12月9日","Wed, 09 Dec 2026 12:00:00 GMT","2026-12-09T12:00:00Z"}) require(check_freshness("","",d,14,true,r,now));
        require(!check_freshness("","2025/01/02","2026-12-09",14,false,r,now)&&r=="stale_snippet");
        require(!check_freshness("","2026-12-09","",14,true,r,now)&&r=="no_date");
        require(check_freshness("","","2026-11-26",14,true,r,now));
        require(!check_freshness("","","2026-02-30",14,true,r,now)&&r=="no_date");
        require(check_freshness("","","",0,true,r,now));
        require(check_freshness("/2020/01/01","2020-01-01","2020-01-01",-1,true,r,now)&&r.empty()); });
    test("URL date precision",[]{ require(extract_url_date("https://example.com/2026/12/09/story")=="2026-12-09");
        require(extract_url_date("https://example.com/2026-12-09-story")=="2026-12-09");
        require(extract_url_date("https://example.com/story?date=2020-01-01").empty());
        require(extract_url_date("https://example.com/2026/02/30/story").empty()); });
    test("hygiene errors and video bypass",[]{ std::string r; FilterContext c; c.seen_urls.insert(page().url);
        require(!check_url_hygiene("file:///abc","","","",false,14,c,nullptr,r,now)&&r=="bad_url");
        require(!check_url_hygiene(page().url,"","","",false,14,c,nullptr,r,now)&&r=="duplicate_url");
        for(const auto& u:{"https://www.so.com/s?q=test","https://news.so.com/a/123","https://images.google.com/search"}) require(is_junk_source_url(u));
        require(!check_url_hygiene("https://example.com/tag/games","","","",false,14,{},nullptr,r,now)&&r=="index_page");
        require(check_url_hygiene("https://example.com/faq","","","2020-01-01",true,14,{},nullptr,r,now)); });
    test("body dedup and length",[]{ auto p=page(); std::set<std::string> f; std::string r;
        require(check_page_hygiene(p,false,14,{},f,nullptr,r,now));
        require(!check_page_hygiene(p,false,14,{},f,nullptr,r,now)&&r=="duplicate_body");
        p.text="short"; require(!check_page_hygiene(p,true,-1,{},f,nullptr,r,now)&&r=="short_body"); });
    test("SERP trust and domain boundaries",[]{ auto c=discovery(); std::string r;
        require(!check_serp_prefilter("https://unknown.example/news/123","绝区零更新","","ZZZ","en","",c,nullptr,r)&&r=="cn_from_en_untrusted");
        require(check_serp_prefilter("https://ign.com/articles/123","绝区零更新","","ZZZ","en","",c,nullptr,r));
        require(!check_serp_prefilter("https://hoyoverse.com.evil.com/news/123","Announcement","","ZZZ","en","hoyoverse.com",c,nullptr,r));
        require(!check_serp_prefilter("https://hoyoverse.com/news/123","Weather","","ZZZ","en","hoyoverse.com",c,nullptr,r)); });
    test("generic feed thresholds and stable order",[]{ FilterContext c; c.direction_name="游戏"; ItemRow a,b;
        a.id=1; a.link=page().url; a.title="游戏资讯"; b=a; b.id=2;
        auto out=screen_local_feed(c,{a,b},{},nullptr); require(out.size()==2&&out[0].item.id==1&&out[1].item.id==2);
        a.title="Unrelated"; require(screen_local_feed(c,{a},{{1,.58}},nullptr).size()==1);
        require(screen_local_feed(c,{a},{{1,.579}},nullptr).empty()); });
    test("body side lead and video relevance",[]{ auto c=event(); std::string r;
        auto p=page("Unrelated",std::string(500,'x')+" Cyberpunk 2077"); require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Reject);
        require(verify_page_relevance(page(),true,false,c,-1,nullptr,r)==RelevanceTier::Reject&&r=="video_off_topic");
        require(verify_page_relevance(page(),true,true,c,-1,nullptr,r)==RelevanceTier::Main);
        c.event_headline="Phantom Liberty 2026-12-09"; p=page("Cyberpunk 2077"); p.published="2020-01-01";
        require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Reject); });
    test("date grounding and safe fallback",[]{
        std::string q="The update was released on September 14, 2026.";
        require(verify_claim_grounding("更新于2026年9月14日发布。",q,q,false,"",nullptr).ok);
        auto bad=verify_claim_grounding("更新于2026年9月10日发布。",q,q,false,"",nullptr); require(!bad.ok&&bad.reason_code=="date_conflict");
        auto meta=verify_claim_grounding("新版本增加全新地图。","","UP主：新版本增加全新地图。",true,"",nullptr); require(!meta.ok);
        require(verify_claim_grounding("短","","",false,"",nullptr).reason_code=="claim_too_short");
        require(verify_claim_grounding("此内容与主题无关","","",false,"",nullptr).reason_code=="off_topic_claim"); });
    test("English magnitude conversion",[]{ const std::string q="Revenue reached 763.2 billion dollars.";
        require(verify_claim_grounding("收入达到763.2亿美元。",q,q,false,"",nullptr).reason_code=="unit_mismatch");
        require(verify_claim_grounding("收入达到7632亿美元。",q,q,false,"",nullptr).ok); });
    test("version punctuation and early lock",[]{ auto c=event(); std::string r;
        require(verify_page_relevance(page("Patch 2.5."),false,false,c,-1,nullptr,r)==RelevanceTier::Main);
        auto p=page("Cyberpunk 2077",std::string(450,'x')+" 2.5"); p.url="https://cyberpunk.net/news/123";
        require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Reject&&r=="version_mismatch");
        p.title="Phantom Liberty announcement"; require(verify_page_relevance(p,false,false,c,-1,nullptr,r)==RelevanceTier::Main); });
    test("gate audit integration and freshness order",[]{ FilterAudit a; std::string r; auto c=discovery();
        require(check_url_hygiene(page().url,"Unrelated","","",false,14,c,&a,r,now));
        require(!check_url_hygiene("https://example.com/2024/05/01/story","","2023-01-01","2022-01-01",false,14,c,&a,r,now)&&r=="stale_url");
        require(a.stage_in.at("gate1_url")==2&&a.stage_pass.at("gate1_url")==1&&a.reason_counts.at("stale_url")==1);
        auto p=page(); require(verify_page_relevance(p,false,true,c,.45,&a,r)==RelevanceTier::Main);
        require(verify_page_relevance(p,false,false,c,.45,&a,r)==RelevanceTier::Reject);
        require(a.stage_in.at("gate2b_body")==2&&a.stage_pass.at("gate2b_body")==1); });
    test("feed head cutoff and exclusions",[]{ ItemRow i; i.id=1; i.link=page().url; i.content=std::string(210,'x')+"绝区零";
        auto c=discovery(); FilterAudit a; require(screen_local_feed(c,{i},{},&a).empty());
        i.title="绝 区 零"; require(screen_local_feed(c,{i},{},nullptr).size()==1);
        c.seen_urls.insert(i.link); require(screen_local_feed(c,{i},{},&a).empty());
        i.link="https://example.com/tag/games"; require(screen_local_feed(c,{i},{{1,.99}},&a).empty());
        require(a.reason_counts.at("duplicate_url")==1&&a.reason_counts.at("non_article_url")==1); });
    std::cout<<passed<<" passed, "<<failed<<" failed\n"; return failed?1:0;
}
