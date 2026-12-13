#include "../src/model_router.h"
#include "../src/request_policy.h"
#include <cstdio>
#include <thread>
#include <atomic>
#include <stdexcept>

static int failures = 0;
static std::atomic<int> calls{0};
static int mode = 0;
static void check(bool value, const char* name) {
    std::printf("%s %s\n", value ? "PASS" : "FAIL", name);
    if (!value) ++failures;
}
// Deterministic model transport: no network, credentials or real model calls.
namespace qq {
void Llm::configure(const std::string& base, const std::string& key, const std::string& model,
                    int timeout, double temperature, int max_tokens) {
    base_ = base; key_ = key; model_ = model; max_tokens_ = max_tokens;
}
std::string Llm::chat(const nlohmann::json&, bool, std::string& err, LlmUsage* usage) {
    ++calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (usage) {
        usage->reported = mode != 2;
        usage->prompt_tokens = 5;
        usage->completion_tokens = mode == 1 ? 3 : max_tokens_;
    }
    if (mode == 1) { err = "empty response"; return ""; }
    return "ok";
}
bool Llm::chat_stream(const nlohmann::json& messages, const std::function<bool(const std::string&)>& on_delta,
                      std::string& err, LlmUsage* usage) {
    auto out = chat(messages, false, err, usage);
    return !out.empty() && on_delta(out);
}
}
int main() {
    using namespace qq;
    httplib::Request req;
    req.target = "/api/directions";
    req.remote_addr = "127.0.0.1";
    req.set_header("Host", "localhost:8788");
    check(!allow_api_write(req), "cross-site form without marker rejected");
    req.set_header("X-QianQie", "1");
    check(allow_api_write(req), "local UI write accepted");
    req.remote_addr = "192.168.1.10";
    check(!allow_api_write(req), "LAN write rejected even with marker");
    req.remote_addr = "127.0.0.1"; req.headers.erase("Host"); req.set_header("Host", "127.evil.com");
    check(!allow_api_write(req), "rebinding Host rejected");
    req.headers.erase("Host"); req.set_header("Host", "[::1]:8788"); req.remote_addr = "::1";
    check(allow_api_write(req), "IPv6 localhost accepted");

    const std::string path = "build/unit-tests/logic-" + std::to_string(GetCurrentProcessId()) + ".db";
    Store store; std::string err;
    check(store.open(path, err), "temporary database opens");
    sqlite3* db = nullptr; sqlite3_open(path.c_str(), &db);
    auto sql = [&](const char* q) { check(sqlite3_exec(db,q,nullptr,nullptr,nullptr)==SQLITE_OK, "failure injection SQL"); };
    auto id = store.create_direction("regression", "test", "[]", 24, err);
    FindingRow f; f.direction_id = id; f.text = "fact";
    FindingEvidenceRow e; e.quote = "quote"; e.claim_id = 1;
    sql("CREATE TRIGGER fail_evidence BEFORE INSERT ON finding_evidence BEGIN SELECT RAISE(ABORT,'injected'); END");
    check(store.add_finding_with_evidence(f,e) < 0, "evidence failure reported");
    check(store.findings_of_direction(id).empty(), "failed evidence rolls back finding");
    sql("DROP TRIGGER fail_evidence");
    auto fid = store.add_finding_with_evidence(f,e);
    check(fid > 0 && store.evidence_of_finding(fid).size()==1, "finding and evidence committed together");
    sql("CREATE TRIGGER fail_delete BEFORE DELETE ON findings BEGIN SELECT RAISE(ABORT,'injected'); END");
    check(!store.delete_direction(id), "delete failure reported");
    DirectionRow d;
    check(store.get_direction(id,d) && store.evidence_of_finding(fid).size()==1, "delete failure restores earlier child deletes");
    sql("DROP TRIGGER fail_delete");
    check(store.delete_direction(id) && !store.get_direction(id,d) && store.evidence_of_finding(fid).empty(), "complete direction delete succeeds");

    Store other; check(other.open(path, err), "second database connection opens");
    int cap1=0,cap2=0; long long booking1=0,booking2=0;
    std::thread reserve1([&]{ booking1=store.reserve_cloud_usage("test","fake",20,1000,10,false,cap1); });
    std::thread reserve2([&]{ booking2=other.reserve_cloud_usage("test","fake",20,1000,10,false,cap2); });
    reserve1.join(); reserve2.join();
    check((booking1>0)!=(booking2>0), "separate connections cannot double reserve budget");
    other.close(); sql("DELETE FROM usage_log");

    Config cfg; cfg.budget.cloud_enabled = true; cfg.llm.api_key = "fake";
    cfg.local_llm.enabled = false; cfg.budget.daily_prompt_tokens = 10000; cfg.budget.daily_completion_tokens = 10;
    const auto messages = nlohmann::json::array({{{"role","user"},{"content","test"}}});
    ModelRouter router(cfg, store);
    std::thread a([&]{std::string er;router.chat_lane("cloud","test",messages,false,er);});
    std::thread b([&]{std::string er;router.chat_lane("cloud","test",messages,false,er);});
    a.join(); b.join();
    int p=0,c=0; store.tokens_today(p,c,"cloud");
    check(calls==1 && c==10, "concurrent calls cannot both spend remaining output budget");
    sql("DELETE FROM usage_log"); mode=1; calls=0;
    ModelRouter emptyRouter(cfg, store);
    check(emptyRouter.chat_lane("cloud","test",messages,false,err).empty(), "empty model response fails");
    store.tokens_today(p,c,"cloud");
    check(p==5 && c==3, "empty response still records reported usage");
    sql("DELETE FROM usage_log"); mode=2; calls=0;
    ModelRouter missingRouter(cfg, store);
    missingRouter.chat_stream("test",messages,[](const std::string&){return true;},err);
    store.tokens_today(p,c,"cloud");
    check(p>5 && c==10 && calls==1, "missing streaming usage retains conservative reservation");
    sql("DELETE FROM usage_log"); mode=0; calls=0;
    cfg.budget.daily_prompt_tokens=1;
    ModelRouter smallRouter(cfg, store);
    check(smallRouter.chat_lane("cloud","test",messages,false,err).empty() && calls==0, "oversized prompt blocked before transport");
    check(smallRouter.chat_lane("invalid","test",messages,false,err).empty(), "unknown lane rejected");
    sqlite3_close(db); store.close();
    std::remove(path.c_str()); std::remove((path+"-wal").c_str()); std::remove((path+"-shm").c_str());
    return failures ? 1 : 0;
}
