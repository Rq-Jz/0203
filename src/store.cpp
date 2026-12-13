// src/store.cpp — SQLite 存储层实现
#include "store.h"
#include "util.h"
#include "video_source.h"
#include "json.hpp"
#include <cstdio>
#include <map>
#include <set>
#include <algorithm>

using nlohmann::json;

namespace qq {

// Caller holds Store::mu_ throughout the transaction.
class StoreTransaction {
    sqlite3* db_;
    bool active_;
public:
    explicit StoreTransaction(sqlite3* db) : db_(db),
        active_(sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK) {}
    ~StoreTransaction() { if (active_) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr); }
    bool started() const { return active_; }
    bool commit() {
        if (!active_ || sqlite3_exec(db_, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
        active_ = false;
        return true;
    }
};

#define BIND_TXT(st, i, s) sqlite3_bind_text(st, i, (s).c_str(), (int)(s).size(), SQLITE_TRANSIENT)

static std::string col_txt(sqlite3_stmt* st, int i) {
    const unsigned char* p = sqlite3_column_text(st, i);
    return p ? std::string((const char*)p) : std::string();
}

// 统一的 BriefRow 选择列（保证各查询列序一致）
static const char* kBriefCols =
    "b.id,b.item_id,b.title,b.summary,b.category,b.tags,b.importance,b.read,b.starred,b.created_at,"
    "i.pub_ts,s.name,i.link,s.official,(d.id IS NOT NULL),b.emoji,b.archived";

static BriefRow read_brief(sqlite3_stmt* st) {
    BriefRow r;
    r.id = sqlite3_column_int64(st, 0);
    r.item_id = sqlite3_column_int64(st, 1);
    r.title = col_txt(st, 2);
    r.summary = col_txt(st, 3);
    r.category = col_txt(st, 4);
    r.tags_json = col_txt(st, 5);
    r.importance = sqlite3_column_int(st, 6);
    r.read = sqlite3_column_int(st, 7);
    r.starred = sqlite3_column_int(st, 8);
    r.created_at = col_txt(st, 9);
    r.pub_ts = sqlite3_column_int64(st, 10);
    r.source_name = col_txt(st, 11);
    r.source_url = col_txt(st, 12);
    r.source_official = sqlite3_column_int(st, 13);
    r.has_detail = sqlite3_column_int(st, 14) != 0;
    r.emoji = col_txt(st, 15);
    r.archived = sqlite3_column_int(st, 16);
    if (r.pub_ts > 0) {
        r.published = fmt_time(r.pub_ts, "%Y-%m-%d %H:%M");
        r.day = fmt_time(r.pub_ts, "%Y-%m-%d");
    } else if (r.created_at.size() >= 16) {
        r.published = r.created_at.substr(0, 16);
        r.day = r.created_at.substr(0, 10);
    }
    return r;
}

bool Store::open(const std::string& path, std::string& err) {
    std::lock_guard<std::mutex> lk(mu_);
    int rc = sqlite3_open_v2(path.c_str(), &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        err = db_ ? sqlite3_errmsg(db_) : "sqlite3_open_v2 失败";
        if (db_) { sqlite3_close(db_); db_ = nullptr; }
        return false;
    }
    exec("PRAGMA journal_mode=WAL;");
    exec("PRAGMA synchronous=NORMAL;");
    exec("PRAGMA busy_timeout=5000;");
    init_schema();
    // 旧库升级：补列（列已存在则跳过）
    {
        auto has_col = [this](const char* table, const char* col) {
            sqlite3_stmt* st = nullptr;
            bool found = false;
            std::string sql = std::string("PRAGMA table_info(") + table + ")";
            if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
                while (sqlite3_step(st) == SQLITE_ROW) {
                    const unsigned char* nm = sqlite3_column_text(st, 1);
                    if (nm && col == std::string((const char*)nm)) { found = true; break; }
                }
                sqlite3_finalize(st);
            }
            return found;
        };
        if (!has_col("briefs", "emoji")) exec("ALTER TABLE briefs ADD COLUMN emoji TEXT DEFAULT ''");
        if (!has_col("briefs", "archived")) exec("ALTER TABLE briefs ADD COLUMN archived INTEGER DEFAULT 0");
        if (!has_col("sources", "fetch_mode")) exec("ALTER TABLE sources ADD COLUMN fetch_mode TEXT DEFAULT 'http'");
        if (!has_col("sources", "wait_selector")) exec("ALTER TABLE sources ADD COLUMN wait_selector TEXT DEFAULT ''");
        if (!has_col("sources", "fail_streak")) exec("ALTER TABLE sources ADD COLUMN fail_streak INTEGER DEFAULT 0");
        if (!has_col("sources", "kind")) exec("ALTER TABLE sources ADD COLUMN kind TEXT DEFAULT 'rss'");
        if (!has_col("sources", "lang")) exec("ALTER TABLE sources ADD COLUMN lang TEXT DEFAULT ''");
        if (!has_col("sources", "tier")) exec("ALTER TABLE sources ADD COLUMN tier INTEGER DEFAULT 3");
        if (!has_col("sources", "reputation")) exec("ALTER TABLE sources ADD COLUMN reputation REAL DEFAULT 0");
        if (!has_col("sources", "config_json")) exec("ALTER TABLE sources ADD COLUMN config_json TEXT DEFAULT ''");
        if (!has_col("usage_log", "lane")) exec("ALTER TABLE usage_log ADD COLUMN lane TEXT DEFAULT ''");
        if (!has_col("research_runs", "path")) exec("ALTER TABLE research_runs ADD COLUMN path TEXT DEFAULT ''");
        if (!has_col("pages", "video_json")) exec("ALTER TABLE pages ADD COLUMN video_json TEXT DEFAULT ''");
        // 追问式续查：和定时探索共用 direction_runs，但单独标明模式/问题/父运行。
        if (!has_col("direction_runs", "mode")) exec("ALTER TABLE direction_runs ADD COLUMN mode TEXT DEFAULT 'auto'");
        if (!has_col("direction_runs", "question")) exec("ALTER TABLE direction_runs ADD COLUMN question TEXT DEFAULT ''");
        if (!has_col("direction_runs", "parent_run_id")) exec("ALTER TABLE direction_runs ADD COLUMN parent_run_id INTEGER DEFAULT 0");
        // 深度检索与主轴/旁线：旧方向按 deep 走新配额，旧线索不强行归到某条线。
        if (!has_col("directions", "depth")) exec("ALTER TABLE directions ADD COLUMN depth TEXT DEFAULT 'deep'");
        if (!has_col("findings", "lane")) exec("ALTER TABLE findings ADD COLUMN lane TEXT DEFAULT ''");
    }
    return true;
}

// 服务启动时调用：上个进程退出时还在跑的轮次不可能再继续。留在 running
// 会让界面一直显示“进行中”，也会让“已有探索在运行”的误判跨重启残留。
// 只在单实例的 gui/serve 启动时调用，避免短命令误伤正在服务的进程。
void Store::recover_stale_runs() {
    std::lock_guard<std::mutex> lk(mu_);
    exec("UPDATE direction_runs SET status='cancelled',"
         " finished_at=datetime('now','localtime'),"
         " error='服务重启，上一轮中断' WHERE status='running'");
    exec("UPDATE research_runs SET status='cancelled',"
         " finished_at=datetime('now','localtime'),"
         " error='服务重启，上一轮中断' WHERE status='running'");
}
void Store::close() {
    std::lock_guard<std::mutex> lk(mu_);
    if (db_) { sqlite3_close(db_); db_ = nullptr; }
}
Store::~Store() { close(); }

bool Store::exec(const char* sql) {
    char* e = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &e) != SQLITE_OK) {
        log_line(std::string("SQL 错误: ") + (e ? e : "?"));
        if (e) sqlite3_free(e);
        return false;
    }
    return true;
}

void Store::init_schema() {
    exec(
        "CREATE TABLE IF NOT EXISTS sources("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT, url TEXT UNIQUE, category_hint TEXT, official INTEGER DEFAULT 0, enabled INTEGER DEFAULT 1,"
        " fetch_mode TEXT DEFAULT 'http', wait_selector TEXT DEFAULT '', fail_streak INTEGER DEFAULT 0,"
        " kind TEXT DEFAULT 'rss', lang TEXT DEFAULT '', tier INTEGER DEFAULT 3, reputation REAL DEFAULT 0,"
        " config_json TEXT DEFAULT '',"
        " last_fetch_at TEXT, last_status TEXT, last_error TEXT);"
        "CREATE TABLE IF NOT EXISTS items("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " source_id INTEGER, title TEXT, link TEXT, link_hash TEXT UNIQUE, guid TEXT, author TEXT,"
        " pub_raw TEXT, pub_ts INTEGER DEFAULT 0, content TEXT, fetched_at TEXT,"
        " summarized INTEGER DEFAULT 0, attempts INTEGER DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS briefs("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " item_id INTEGER UNIQUE, title TEXT, summary TEXT, category TEXT, tags TEXT, importance INTEGER DEFAULT 3,"
        " read INTEGER DEFAULT 0, starred INTEGER DEFAULT 0, created_at TEXT,"
        " emoji TEXT DEFAULT '', archived INTEGER DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS details("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, brief_id INTEGER UNIQUE, body_md TEXT, keypoints TEXT, glossary TEXT,"
        " difficulty TEXT, created_at TEXT);"
        "CREATE TABLE IF NOT EXISTS events("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, ts TEXT, type TEXT, brief_id INTEGER DEFAULT 0, tag TEXT,"
        " value REAL DEFAULT 0, meta TEXT);"
        "CREATE TABLE IF NOT EXISTS chat("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, ts TEXT, role TEXT, content TEXT, brief_id INTEGER DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS digests("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, date TEXT UNIQUE, body_md TEXT, created_at TEXT);"
        "CREATE TABLE IF NOT EXISTS profile("
        " id INTEGER PRIMARY KEY CHECK(id=1), updated_at TEXT, top_tags TEXT, top_cats TEXT, blurb TEXT);"
        "CREATE TABLE IF NOT EXISTS usage_log("
        " id INTEGER PRIMARY KEY AUTOINCREMENT, ts TEXT, purpose TEXT, model TEXT, prompt_tokens INTEGER, completion_tokens INTEGER);"
        "CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY, v TEXT);"
        // ---- 研究车道 ----
        "CREATE TABLE IF NOT EXISTS pages("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " url TEXT UNIQUE, domain TEXT, title TEXT, lang TEXT,"
        " fetched_at TEXT, status TEXT, http_code INTEGER DEFAULT 0,"
        " author TEXT, published TEXT, site_name TEXT,"
        " text TEXT, summary TEXT, video_json TEXT DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS research_runs("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " topic TEXT, started_at TEXT, finished_at TEXT, status TEXT,"
        " queries_json TEXT, stats_json TEXT,"
        " page_count INTEGER DEFAULT 0, claim_count INTEGER DEFAULT 0,"
        " markdown TEXT, error TEXT, path TEXT DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS research_pages("
        " run_id INTEGER, page_id INTEGER, relevance REAL DEFAULT 0,"
        " PRIMARY KEY(run_id, page_id));"
        "CREATE TABLE IF NOT EXISTS claims("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " run_id INTEGER, page_id INTEGER, text TEXT, quote TEXT,"
        " category TEXT, status TEXT DEFAULT 'unverified', created_at TEXT);"
        // ---- 方向 / 线索 ----
        "CREATE TABLE IF NOT EXISTS directions("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT UNIQUE, intent TEXT DEFAULT '', keywords_json TEXT DEFAULT '[]',"
        " cadence_hours INTEGER DEFAULT 24, enabled INTEGER DEFAULT 1,"
        " created_at TEXT, updated_at TEXT, last_run_at TEXT, last_run_id INTEGER DEFAULT 0,"
        " memory_json TEXT DEFAULT '{}', depth TEXT DEFAULT 'deep');"
        "CREATE TABLE IF NOT EXISTS direction_creators("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER, platform TEXT DEFAULT 'bilibili', platform_id TEXT DEFAULT '',"
        " name TEXT, url TEXT DEFAULT '', enabled INTEGER DEFAULT 1, best_effort INTEGER DEFAULT 0,"
        " created_at TEXT, last_scan_at TEXT DEFAULT '', last_error TEXT DEFAULT '',"
        " UNIQUE(direction_id, platform, platform_id));"
        "CREATE TABLE IF NOT EXISTS direction_runs("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER, research_run_id INTEGER DEFAULT 0,"
        " trigger TEXT DEFAULT 'manual', status TEXT DEFAULT 'running',"
        " started_at TEXT, finished_at TEXT, angle TEXT DEFAULT '', plan_json TEXT DEFAULT '{}',"
        " stats_json TEXT DEFAULT '{}', narrative TEXT DEFAULT '', error TEXT DEFAULT '',"
        " mode TEXT DEFAULT 'auto', question TEXT DEFAULT '', parent_run_id INTEGER DEFAULT 0,"
        " finding_count INTEGER DEFAULT 0, new_count INTEGER DEFAULT 0, relation_count INTEGER DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS findings("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER, first_run_id INTEGER DEFAULT 0, last_run_id INTEGER DEFAULT 0,"
        " research_run_id INTEGER DEFAULT 0, claim_id INTEGER DEFAULT 0, page_id INTEGER DEFAULT 0,"
        " text TEXT, quote TEXT, status TEXT DEFAULT 'single_source', provenance TEXT DEFAULT '来源明确',"
        " confidence REAL DEFAULT 0, cluster_key TEXT DEFAULT '', entities_json TEXT DEFAULT '[]',"
        " event_date TEXT DEFAULT '', first_seen_at TEXT, last_seen_at TEXT, created_at TEXT,"
        " lane TEXT DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS finding_evidence("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " finding_id INTEGER, page_id INTEGER DEFAULT 0, claim_id INTEGER DEFAULT 0, run_id INTEGER DEFAULT 0,"
        " quote TEXT, url TEXT, domain TEXT, title TEXT, created_at TEXT,"
        " UNIQUE(finding_id, claim_id));"
        "CREATE TABLE IF NOT EXISTS entities("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT UNIQUE, kind TEXT DEFAULT '', aliases_json TEXT DEFAULT '[]', created_at TEXT);"
        "CREATE TABLE IF NOT EXISTS relations("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER, from_finding_id INTEGER, to_finding_id INTEGER,"
        " type TEXT, provenance TEXT, confidence REAL DEFAULT 0, summary TEXT, run_id INTEGER DEFAULT 0, created_at TEXT,"
        " UNIQUE(direction_id, from_finding_id, to_finding_id, type));"
        "CREATE TABLE IF NOT EXISTS relation_evidence("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " relation_id INTEGER, finding_id INTEGER DEFAULT 0, page_id INTEGER DEFAULT 0,"
        " quote TEXT, note TEXT, url TEXT, created_at TEXT);"
        "CREATE TABLE IF NOT EXISTS traces("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER DEFAULT 0, run_id INTEGER DEFAULT 0,"
        " finding_id INTEGER DEFAULT 0, relation_id INTEGER DEFAULT 0,"
        " step TEXT, detail TEXT, data_json TEXT DEFAULT '{}', created_at TEXT);"
        "CREATE TABLE IF NOT EXISTS explain_messages("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " direction_id INTEGER DEFAULT 0, finding_id INTEGER DEFAULT 0,"
        " role TEXT, content TEXT, ts TEXT);"
        "CREATE INDEX IF NOT EXISTS idx_items_unsum ON items(summarized, attempts, pub_ts);"
        "CREATE INDEX IF NOT EXISTS idx_items_pub ON items(pub_ts);"
        "CREATE INDEX IF NOT EXISTS idx_items_source ON items(source_id);"
        "CREATE INDEX IF NOT EXISTS idx_briefs_created ON briefs(created_at);"
        "CREATE INDEX IF NOT EXISTS idx_briefs_archived ON briefs(archived);"
        "CREATE INDEX IF NOT EXISTS idx_events_ts ON events(ts);"
        "CREATE INDEX IF NOT EXISTS idx_usage_ts ON usage_log(ts);"
        "CREATE INDEX IF NOT EXISTS idx_pages_domain ON pages(domain);"
        "CREATE INDEX IF NOT EXISTS idx_pages_fetched ON pages(fetched_at);"
        "CREATE INDEX IF NOT EXISTS idx_research_runs_time ON research_runs(started_at);"
        "CREATE INDEX IF NOT EXISTS idx_claims_run ON claims(run_id);"
        "CREATE INDEX IF NOT EXISTS idx_research_pages_run ON research_pages(run_id);"
        "CREATE INDEX IF NOT EXISTS idx_direction_runs_dir ON direction_runs(direction_id, id);"
        "CREATE INDEX IF NOT EXISTS idx_findings_dir ON findings(direction_id, last_seen_at);"
        "CREATE INDEX IF NOT EXISTS idx_findings_run ON findings(last_run_id);"
        "CREATE INDEX IF NOT EXISTS idx_finding_evidence_f ON finding_evidence(finding_id);"
        "CREATE INDEX IF NOT EXISTS idx_relations_dir ON relations(direction_id, id);"
        "CREATE INDEX IF NOT EXISTS idx_relations_from ON relations(from_finding_id);"
        "CREATE INDEX IF NOT EXISTS idx_relations_to ON relations(to_finding_id);"
        "CREATE INDEX IF NOT EXISTS idx_relation_evidence_r ON relation_evidence(relation_id);"
        "CREATE INDEX IF NOT EXISTS idx_traces_dir ON traces(direction_id, id);"
        "CREATE INDEX IF NOT EXISTS idx_traces_finding ON traces(finding_id, id);"
        "CREATE INDEX IF NOT EXISTS idx_explain_finding ON explain_messages(finding_id, id);"
    );
}

// ================= sources =================
void Store::sync_sources(const std::vector<SourceDef>& defs) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "INSERT INTO sources(name,url,category_hint,official,enabled,fetch_mode,wait_selector) VALUES(?,?,?,?,?,?,?) "
        "ON CONFLICT(url) DO UPDATE SET name=excluded.name, category_hint=excluded.category_hint, "
        "official=excluded.official, enabled=excluded.enabled, fetch_mode=excluded.fetch_mode, "
        "wait_selector=excluded.wait_selector";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    for (auto& d : defs) {
        sqlite3_reset(st);
        BIND_TXT(st, 1, d.name);
        BIND_TXT(st, 2, d.url);
        BIND_TXT(st, 3, d.category_hint);
        sqlite3_bind_int(st, 4, d.official ? 1 : 0);
        sqlite3_bind_int(st, 5, d.enabled ? 1 : 0);
        BIND_TXT(st, 6, d.fetch_mode.empty() ? std::string("http") : d.fetch_mode);
        BIND_TXT(st, 7, d.wait_selector);
        sqlite3_step(st);
    }
    sqlite3_finalize(st);
}
std::vector<SourceDef> Store::list_sources() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<SourceDef> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,name,url,category_hint,official,enabled,last_fetch_at,last_status,last_error,"
        "fetch_mode,wait_selector,COALESCE(fail_streak,0) FROM sources ORDER BY id",
        -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        SourceDef d;
        d.id = sqlite3_column_int64(st, 0);
        d.name = col_txt(st, 1);
        d.url = col_txt(st, 2);
        d.category_hint = col_txt(st, 3);
        d.official = sqlite3_column_int(st, 4) != 0;
        d.enabled = sqlite3_column_int(st, 5) != 0;
        d.last_fetch_at = col_txt(st, 6);
        d.last_status = col_txt(st, 7);
        d.last_error = col_txt(st, 8);
        d.fetch_mode = col_txt(st, 9);
        d.wait_selector = col_txt(st, 10);
        d.fail_streak = sqlite3_column_int(st, 11);
        if (d.fetch_mode.empty()) d.fetch_mode = "http";
        out.push_back(std::move(d));
    }
    sqlite3_finalize(st);
    return out;
}
std::vector<SourceDef> Store::enabled_sources() {
    std::vector<SourceDef> all = list_sources();
    std::vector<SourceDef> out;
    for (auto& s : all) if (s.enabled) out.push_back(s);
    return out;
}
bool Store::set_source_enabled(long long id, bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE sources SET enabled=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, enabled ? 1 : 0);
    sqlite3_bind_int64(st, 2, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}
long long Store::add_source(const SourceDef& s, std::string& err) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO sources(name,url,category_hint,official,enabled,fetch_mode,wait_selector) VALUES(?,?,?,?,1,?,?)",
        -1, &st, nullptr) != SQLITE_OK) { err = "SQL 准备失败"; return -1; }
    BIND_TXT(st, 1, s.name);
    BIND_TXT(st, 2, s.url);
    BIND_TXT(st, 3, s.category_hint);
    sqlite3_bind_int(st, 4, s.official ? 1 : 0);
    BIND_TXT(st, 5, s.fetch_mode.empty() ? std::string("http") : s.fetch_mode);
    BIND_TXT(st, 6, s.wait_selector);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) { err = "该 URL 已存在或写入失败"; return -1; }
    return sqlite3_last_insert_rowid(db_);
}
void Store::update_source_fetch(long long id, const std::string& status, const std::string& err) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "UPDATE sources SET last_fetch_at=?, last_status=?, last_error=?, "
        "fail_streak=CASE WHEN ?='fail' OR ?<>'' THEN COALESCE(fail_streak,0)+1 ELSE 0 END WHERE id=?",
        -1, &st, nullptr) != SQLITE_OK) return;
    std::string t = now_str("%Y-%m-%d %H:%M");
    BIND_TXT(st, 1, t);
    BIND_TXT(st, 2, status);
    BIND_TXT(st, 3, err);
    BIND_TXT(st, 4, status);
    BIND_TXT(st, 5, err);
    sqlite3_bind_int64(st, 6, id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

// ================= items =================
long long Store::insert_item(const ItemRow& it) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT OR IGNORE INTO items(source_id,title,link,link_hash,guid,author,pub_raw,pub_ts,content,fetched_at)"
                      " VALUES(?,?,?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return -1;
    std::string hash = fnv1a_hex(it.link);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, it.source_id);
    BIND_TXT(st, 2, utf8_sanitize(it.title));
    BIND_TXT(st, 3, it.link);
    BIND_TXT(st, 4, hash);
    BIND_TXT(st, 5, it.guid);
    BIND_TXT(st, 6, utf8_sanitize(it.author));
    BIND_TXT(st, 7, utf8_sanitize(it.pub_raw));
    sqlite3_bind_int64(st, 8, it.pub_ts);
    BIND_TXT(st, 9, utf8_sanitize(it.content));
    BIND_TXT(st, 10, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (sqlite3_changes(db_) == 0) return -1; // 已存在
    return sqlite3_last_insert_rowid(db_);
}
int Store::item_count() {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    int n = 0;
    if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM items", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}
std::vector<ItemRow> Store::unsummarized_items(int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ItemRow> out;
    sqlite3_stmt* st = nullptr;
    const char* sql = "SELECT id,source_id,title,link,guid,author,pub_raw,pub_ts,content FROM items"
                      " WHERE summarized=0 AND attempts<3 ORDER BY pub_ts DESC, id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, limit);
    while (sqlite3_step(st) == SQLITE_ROW) {
        ItemRow r;
        r.id = sqlite3_column_int64(st, 0);
        r.source_id = sqlite3_column_int64(st, 1);
        r.title = utf8_sanitize(col_txt(st, 2));
        r.link = col_txt(st, 3);
        r.guid = col_txt(st, 4);
        r.author = utf8_sanitize(col_txt(st, 5));
        r.pub_raw = col_txt(st, 6);
        r.pub_ts = sqlite3_column_int64(st, 7);
        r.content = utf8_sanitize(col_txt(st, 8));
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

static ItemRow read_item_row(sqlite3_stmt* st) {
    ItemRow r;
    r.id = sqlite3_column_int64(st, 0);
    r.source_id = sqlite3_column_int64(st, 1);
    r.title = utf8_sanitize(col_txt(st, 2));
    r.link = col_txt(st, 3);
    r.guid = col_txt(st, 4);
    r.author = utf8_sanitize(col_txt(st, 5));
    r.pub_raw = col_txt(st, 6);
    r.pub_ts = sqlite3_column_int64(st, 7);
    r.content = utf8_sanitize(col_txt(st, 8));
    r.source_name = utf8_sanitize(col_txt(st, 9));
    r.category_hint = utf8_sanitize(col_txt(st, 10));
    r.source_official = sqlite3_column_int(st, 11);
    return r;
}

std::vector<ItemRow> Store::recent_items(int days, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ItemRow> out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT i.id,i.source_id,i.title,i.link,i.guid,i.author,i.pub_raw,i.pub_ts,i.content,"
        "       COALESCE(s.name,''),COALESCE(s.category_hint,''),COALESCE(s.official,0)"
        " FROM items i LEFT JOIN sources s ON s.id=i.source_id"
        " WHERE COALESCE(NULLIF(i.pub_ts,0), CAST(strftime('%s',i.fetched_at) AS INTEGER))"
        "       >= CAST(strftime('%s','now') AS INTEGER) - ?"
        " ORDER BY COALESCE(NULLIF(i.pub_ts,0), CAST(strftime('%s',i.fetched_at) AS INTEGER)) DESC,"
        "          i.id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, std::max(1, days) * 86400);
    sqlite3_bind_int(st, 2, std::max(1, limit));
    while (sqlite3_step(st) == SQLITE_ROW) {
        out.push_back(read_item_row(st));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<ItemRow> Store::recent_items_matching(int days, int limit,
                                                  const std::vector<std::string>& title_terms) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ItemRow> out;
    std::vector<std::string> terms;
    for (auto& raw : title_terms) {
        std::string t = trim(raw);
        if (t.size() < 2) continue;
        bool ascii = true;
        for (unsigned char c : t)
            if (c >= 0x80) { ascii = false; break; }
        // “AI”“RPG”这类短英文用 LIKE 会命中词内子串，交给最近条目通读。
        if (ascii && t.size() < 4) continue;
        terms.push_back(t);
        if (terms.size() >= 12) break;
    }
    if (terms.empty()) return out;

    std::string sql =
        "SELECT i.id,i.source_id,i.title,i.link,i.guid,i.author,i.pub_raw,i.pub_ts,i.content,"
        "       COALESCE(s.name,''),COALESCE(s.category_hint,''),COALESCE(s.official,0)"
        " FROM items i LEFT JOIN sources s ON s.id=i.source_id"
        " WHERE COALESCE(NULLIF(i.pub_ts,0), CAST(strftime('%s',i.fetched_at) AS INTEGER))"
        "       >= CAST(strftime('%s','now') AS INTEGER) - ? AND (";
    for (size_t i = 0; i < terms.size(); ++i) {
        if (i) sql += " OR ";
        sql += "i.title LIKE ? ESCAPE '\\'";
    }
    sql += ") ORDER BY COALESCE(NULLIF(i.pub_ts,0), CAST(strftime('%s',i.fetched_at) AS INTEGER)) DESC,"
           " i.id DESC LIMIT ?";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, std::max(1, days) * 86400);
    int bind = 2;
    for (auto& t : terms) {
        std::string pat = "%";
        for (char c : t) {
            if (c == '\\' || c == '%' || c == '_') pat += '\\';
            pat += c;
        }
        pat += "%";
        BIND_TXT(st, bind++, pat);
    }
    sqlite3_bind_int(st, bind, std::max(1, limit));
    while (sqlite3_step(st) == SQLITE_ROW)
        out.push_back(read_item_row(st));
    sqlite3_finalize(st);
    return out;
}

// ================= briefs =================
long long Store::insert_brief(long long item_id, const std::string& title, const std::string& summary,
                              const std::string& category, const std::string& tags_json, int importance,
                              const std::string& emoji) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT OR IGNORE INTO briefs(item_id,title,summary,category,tags,importance,emoji,created_at)"
                      " VALUES(?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return -1;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, item_id);
    BIND_TXT(st, 2, title);
    BIND_TXT(st, 3, summary);
    BIND_TXT(st, 4, category);
    BIND_TXT(st, 5, tags_json);
    sqlite3_bind_int(st, 6, importance);
    BIND_TXT(st, 7, emoji);
    BIND_TXT(st, 8, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_last_insert_rowid(db_);
}
void Store::mark_item_summarized(long long item_id) {
    std::lock_guard<std::mutex> lk(mu_);
    char sql[128];
    snprintf(sql, sizeof(sql), "UPDATE items SET summarized=1 WHERE id=%lld", item_id);
    exec(sql);
}
void Store::bump_item_attempts(long long item_id) {
    std::lock_guard<std::mutex> lk(mu_);
    char sql[160];
    snprintf(sql, sizeof(sql), "UPDATE items SET attempts=attempts+1 WHERE id=%lld", item_id);
    exec(sql);
}

// ---- 归档 ----
std::vector<BriefRow> Store::unarchived_briefs() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<BriefRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kBriefCols +
        " FROM briefs b JOIN items i ON i.id=b.item_id JOIN sources s ON s.id=i.source_id"
        " LEFT JOIN details d ON d.brief_id=b.id WHERE b.archived=0 ORDER BY i.pub_ts ASC";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_brief(st));
    sqlite3_finalize(st);
    return out;
}
void Store::mark_briefs_archived(const std::vector<long long>& ids) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE briefs SET archived=1 WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return;
    for (long long id : ids) {
        sqlite3_reset(st);
        sqlite3_bind_int64(st, 1, id);
        sqlite3_step(st);
    }
    sqlite3_finalize(st);
}
std::vector<std::pair<std::string,int>> Store::day_counts() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::pair<std::string,int>> out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT CASE WHEN i.pub_ts>0 THEN strftime('%Y-%m-%d', i.pub_ts, 'unixepoch', 'localtime')"
        " ELSE substr(b.created_at,1,10) END AS d, COUNT(*)"
        " FROM briefs b JOIN items i ON i.id=b.item_id GROUP BY d ORDER BY d DESC";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back({ col_txt(st, 0), sqlite3_column_int(st, 1) });
    sqlite3_finalize(st);
    return out;
}

static void build_brief_where(const std::string& category, const std::string& query,
                              const std::string& range, std::vector<std::string>& conds) {
    if (!category.empty()) conds.push_back("b.category = ?");
    if (!query.empty()) conds.push_back("(b.title LIKE ? ESCAPE '\\' OR b.summary LIKE ? ESCAPE '\\' OR b.tags LIKE ? ESCAPE '\\')");
    if (range == "today" || range == "week") conds.push_back("(i.pub_ts >= ? OR (i.pub_ts = 0 AND b.created_at >= ?))");
}

static void bind_brief_params(sqlite3_stmt* st, const std::string& category, const std::string& query,
                              const std::string& range, int& idx) {
    if (!category.empty()) { BIND_TXT(st, idx, category); idx++; }
    if (!query.empty()) {
        std::string esc;
        for (char c : query) { if (c == '%' || c == '_' || c == '\\') esc += '\\'; esc += c; }
        std::string like = "%" + esc + "%";
        BIND_TXT(st, idx, like); idx++;
        BIND_TXT(st, idx, like); idx++;
        BIND_TXT(st, idx, like); idx++;
    }
    if (range == "today" || range == "week") {
        std::string today = now_str("%Y-%m-%d");
        long long today_start = parse_feed_date(today + "T00:00:00+08:00");
        long long start = (range == "week") ? today_start - 6 * 86400LL : today_start;
        sqlite3_bind_int64(st, idx, start); idx++;
        std::string daystr = today + " 00:00";
        BIND_TXT(st, idx, daystr); idx++;
    }
}

std::vector<BriefRow> Store::list_briefs(const std::string& category, const std::string& query,
                                         const std::string& range, const std::string& sort,
                                         int limit, int offset, int& total,
                                         const std::vector<std::pair<std::string,double>>& affinity) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<BriefRow> out;
    total = 0;

    std::vector<std::string> conds;
    build_brief_where(category, query, range, conds);
    std::string where = " WHERE 1=1";
    for (auto& c : conds) where += " AND " + c;

    // 总数
    {
        std::string sql = "SELECT COUNT(*) FROM briefs b JOIN items i ON i.id=b.item_id" + where;
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
            int idx = 1;
            bind_brief_params(st, category, query, range, idx);
            if (sqlite3_step(st) == SQLITE_ROW) total = sqlite3_column_int(st, 0);
            sqlite3_finalize(st);
        }
    }

    bool reco = (sort == "reco");
    int qlimit = reco ? 500 : limit;
    int qoffset = reco ? 0 : offset;

    std::string sql = std::string("SELECT ") + kBriefCols +
        " FROM briefs b JOIN items i ON i.id=b.item_id JOIN sources s ON s.id=i.source_id"
        " LEFT JOIN details d ON d.brief_id=b.id" + where +
        " ORDER BY (CASE WHEN i.pub_ts>0 THEN i.pub_ts ELSE 0 END) DESC, b.id DESC LIMIT ? OFFSET ?";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    int idx = 1;
    bind_brief_params(st, category, query, range, idx);
    sqlite3_bind_int(st, idx, qlimit); idx++;
    sqlite3_bind_int(st, idx, qoffset); idx++;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_brief(st));
    sqlite3_finalize(st);

    if (reco) {
        long long now = now_epoch();
        auto score = [&](const BriefRow& r) {
            double s = r.importance * 1.0;
            long long ts = r.pub_ts > 0 ? r.pub_ts : now;
            double age_days = (double)(now - ts) / 86400.0;
            if (age_days < 0) age_days = 0;
            s += 3.0 * (1.0 - std::min(1.0, age_days / 7.0));
            json tags = json::parse(r.tags_json, nullptr, false);
            double aff = 0;
            if (tags.is_array()) {
                for (auto& t : tags) {
                    if (!t.is_string()) continue;
                    std::string tag = t.get<std::string>();
                    for (auto& kv : affinity) if (kv.first == tag) { aff += kv.second; break; }
                }
            }
            s += std::min(3.0, aff * 0.15);
            return s;
        };
        std::stable_sort(out.begin(), out.end(), [&](const BriefRow& a, const BriefRow& b) {
            return score(a) > score(b);
        });
        if ((int)out.size() > offset + limit) out.resize(offset + limit);
        if ((int)out.size() > offset) out.erase(out.begin(), out.begin() + offset);
        else out.clear();
    }
    return out;
}

BriefRow Store::get_brief(long long id, bool& found) {
    std::lock_guard<std::mutex> lk(mu_);
    found = false;
    BriefRow r;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kBriefCols +
        " FROM briefs b JOIN items i ON i.id=b.item_id JOIN sources s ON s.id=i.source_id"
        " LEFT JOIN details d ON d.brief_id=b.id WHERE b.id=?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return r;
    sqlite3_bind_int64(st, 1, id);
    if (sqlite3_step(st) == SQLITE_ROW) { r = read_brief(st); found = true; }
    sqlite3_finalize(st);
    return r;
}
std::string Store::get_item_content(long long item_id, size_t max_chars) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT content FROM items WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, item_id);
    if (sqlite3_step(st) == SQLITE_ROW) out = col_txt(st, 0);
    sqlite3_finalize(st);
    return utf8_truncate(out, max_chars);
}
void Store::set_brief_read(long long id) {
    std::lock_guard<std::mutex> lk(mu_);
    char sql[128];
    snprintf(sql, sizeof(sql), "UPDATE briefs SET read=1 WHERE id=%lld", id);
    exec(sql);
}
bool Store::set_brief_star(long long id, bool starred) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE briefs SET starred=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, starred ? 1 : 0);
    sqlite3_bind_int64(st, 2, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}
std::vector<BriefRow> Store::briefs_of_day(const std::string& day, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<BriefRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kBriefCols +
        " FROM briefs b JOIN items i ON i.id=b.item_id JOIN sources s ON s.id=i.source_id"
        " LEFT JOIN details d ON d.brief_id=b.id"
        " WHERE (i.pub_ts >= ? AND i.pub_ts < ?) OR b.created_at LIKE ?"
        " ORDER BY b.importance DESC, i.pub_ts DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    long long day_start = parse_feed_date(day + "T00:00:00+08:00");
    sqlite3_bind_int64(st, 1, day_start);
    sqlite3_bind_int64(st, 2, day_start + 86400);
    std::string like = day + "%";
    BIND_TXT(st, 3, like);
    sqlite3_bind_int(st, 4, limit);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_brief(st));
    sqlite3_finalize(st);
    return out;
}
std::vector<std::string> Store::starred_titles(int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT title FROM briefs WHERE starred=1 ORDER BY id DESC LIMIT ?", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, limit);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(col_txt(st, 0));
    sqlite3_finalize(st);
    return out;
}

// ================= details =================
DetailRow Store::get_detail(long long brief_id) {
    std::lock_guard<std::mutex> lk(mu_);
    DetailRow d;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT body_md,keypoints,glossary,difficulty,created_at FROM details WHERE brief_id=?",
        -1, &st, nullptr) != SQLITE_OK) return d;
    sqlite3_bind_int64(st, 1, brief_id);
    if (sqlite3_step(st) == SQLITE_ROW) {
        d.exists = true;
        d.body_md = col_txt(st, 0);
        d.keypoints_json = col_txt(st, 1);
        d.glossary_json = col_txt(st, 2);
        d.difficulty = col_txt(st, 3);
        d.created_at = col_txt(st, 4);
    }
    sqlite3_finalize(st);
    return d;
}
void Store::upsert_detail(long long brief_id, const std::string& body_md, const std::string& kp_json,
                          const std::string& gl_json, const std::string& difficulty) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT INTO details(brief_id,body_md,keypoints,glossary,difficulty,created_at) VALUES(?,?,?,?,?,?)"
                      " ON CONFLICT(brief_id) DO UPDATE SET body_md=excluded.body_md, keypoints=excluded.keypoints,"
                      " glossary=excluded.glossary, difficulty=excluded.difficulty, created_at=excluded.created_at";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, brief_id);
    BIND_TXT(st, 2, body_md);
    BIND_TXT(st, 3, kp_json);
    BIND_TXT(st, 4, gl_json);
    BIND_TXT(st, 5, difficulty);
    BIND_TXT(st, 6, now);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

// ================= events / profile =================
void Store::add_event(const std::string& type, long long brief_id, const std::string& tag, double value, const std::string& meta) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO events(ts,type,brief_id,tag,value,meta) VALUES(?,?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, type);
    sqlite3_bind_int64(st, 3, brief_id);
    BIND_TXT(st, 4, tag);
    sqlite3_bind_double(st, 5, value);
    BIND_TXT(st, 6, meta);
    sqlite3_step(st);
    sqlite3_finalize(st);
}
std::vector<std::pair<std::string,double>> Store::tag_weights() {
    std::lock_guard<std::mutex> lk(mu_);
    std::map<std::string,double> m;
    sqlite3_stmt* st = nullptr;
    // 同一篇简讯的同类事件只算一次（防止反复点开同一篇刷权重）；unstar 扣分；45 天半衰
    const char* sql =
        "SELECT b.tags, e.type,"
        " CASE e.type WHEN 'open' THEN 0.3 WHEN 'dwell' THEN 0.2*MIN(SUM(e.value)/30.0,3.0)"
        " WHEN 'star' THEN 3.0 WHEN 'unstar' THEN -3.0 WHEN 'chat_ask' THEN 2.0 ELSE 0 END AS base_w,"
        " MAX(0.0, julianday('now') - julianday(MAX(e.ts))) AS days"
        " FROM events e JOIN briefs b ON b.id=e.brief_id"
        " WHERE e.type IN ('open','dwell','star','unstar','chat_ask')"
        " GROUP BY b.id, e.type";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            std::string tags = col_txt(st, 0);
            double base = sqlite3_column_double(st, 2);
            double days = sqlite3_column_double(st, 3);
            double w = base / (1.0 + days / 45.0);
            if (w <= 0.001) continue;
            json arr = json::parse(tags, nullptr, false);
            if (arr.is_array())
                for (auto& t : arr)
                    if (t.is_string()) m[t.get<std::string>()] += w;
        }
        sqlite3_finalize(st);
    }
    const char* sql2 =
        "SELECT tag, SUM(1.5 / (1.0 + MAX(0.0, julianday('now') - julianday(ts)) / 45.0))"
        " FROM events WHERE type='tag_click' AND tag<>'' GROUP BY tag";
    if (sqlite3_prepare_v2(db_, sql2, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) m[col_txt(st, 0)] += sqlite3_column_double(st, 1);
        sqlite3_finalize(st);
    }
    std::vector<std::pair<std::string,double>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    if (v.size() > 30) v.resize(30);
    return v;
}
std::vector<std::pair<std::string,double>> Store::cat_weights() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::pair<std::string,double>> out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT category, SUM(w) FROM ("
        " SELECT b.category AS category,"
        "  (CASE e.type WHEN 'open' THEN 0.3 WHEN 'dwell' THEN 0.2*MIN(SUM(e.value)/30.0,3.0)"
        "   WHEN 'star' THEN 3.0 WHEN 'unstar' THEN -3.0 WHEN 'chat_ask' THEN 2.0 ELSE 0 END)"
        "  / (1.0 + MAX(0.0, julianday('now') - julianday(MAX(e.ts))) / 45.0) AS w"
        "  FROM events e JOIN briefs b ON b.id=e.brief_id"
        "  WHERE e.type IN ('open','dwell','star','unstar','chat_ask')"
        "  GROUP BY b.id, e.type)"
        " GROUP BY category HAVING SUM(w) > 0 ORDER BY 2 DESC";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) out.push_back({ col_txt(st, 0), sqlite3_column_double(st, 1) });
        sqlite3_finalize(st);
    }
    return out;
}
long long Store::max_event_id() {
    std::lock_guard<std::mutex> lk(mu_);
    long long v = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT COALESCE(MAX(id),0) FROM events", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return v;
}
long long Store::count_events_after(long long id) {
    std::lock_guard<std::mutex> lk(mu_);
    long long v = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT COUNT(*) FROM events WHERE id>? AND type IN ('open','dwell','star','unstar','chat_ask','tag_click')",
        -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, id);
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return v;
}
long long Store::profile_sample_count() {
    std::lock_guard<std::mutex> lk(mu_);
    long long v = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT COUNT(*) FROM events WHERE type IN ('open','dwell','star','unstar','chat_ask','tag_click')",
        -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return v;
}
void Store::save_profile(const std::string& tags_json, const std::string& cats_json, const std::string& blurb) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT INTO profile(id,updated_at,top_tags,top_cats,blurb) VALUES(1,?,?,?,?)"
                      " ON CONFLICT(id) DO UPDATE SET updated_at=excluded.updated_at, top_tags=excluded.top_tags,"
                      " top_cats=excluded.top_cats, blurb=excluded.blurb";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, tags_json);
    BIND_TXT(st, 3, cats_json);
    BIND_TXT(st, 4, blurb);
    sqlite3_step(st);
    sqlite3_finalize(st);
}
std::string Store::get_profile_blurb() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT blurb FROM profile WHERE id=1", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) out = col_txt(st, 0);
        sqlite3_finalize(st);
    }
    return out;
}
std::string Store::get_profile_updated_at() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT updated_at FROM profile WHERE id=1", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) out = col_txt(st, 0);
        sqlite3_finalize(st);
    }
    return out;
}
std::string Store::build_profile_json() {
    std::lock_guard<std::mutex> lk(mu_);
    json j;
    j["top_tags"] = json::array();
    j["top_cats"] = json::array();
    j["blurb"] = "";
    j["updated_at"] = "";
    j["samples"] = 0;
    j["blurb_at"] = "";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT top_tags,top_cats,blurb,updated_at FROM profile WHERE id=1", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            json t = json::parse(col_txt(st, 0), nullptr, false);
            if (t.is_array()) j["top_tags"] = t;
            json c = json::parse(col_txt(st, 1), nullptr, false);
            if (c.is_array()) j["top_cats"] = c;
            j["blurb"] = col_txt(st, 2);
            j["updated_at"] = col_txt(st, 3);
        }
        sqlite3_finalize(st);
    }
    // 样本数与上次 AI 文案时间（存在 meta 里，避免改表结构）
    sqlite3_stmt* st2 = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT k,v FROM meta WHERE k IN ('profile_samples','profile_blurb_at')",
        -1, &st2, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st2) == SQLITE_ROW) {
            std::string k = col_txt(st2, 0);
            if (k == "profile_samples") j["samples"] = std::atoll(col_txt(st2, 1).c_str());
            else if (k == "profile_blurb_at") j["blurb_at"] = col_txt(st2, 1);
        }
        sqlite3_finalize(st2);
    }
    return j.dump();
}

// ================= chat =================
void Store::add_chat(const std::string& role, const std::string& content, long long brief_id) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO chat(ts,role,content,brief_id) VALUES(?,?,?,?)", -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, role);
    BIND_TXT(st, 3, content);
    sqlite3_bind_int64(st, 4, brief_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}
std::vector<ChatMsg> Store::chat_history(int limit, long long brief_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ChatMsg> out;
    sqlite3_stmt* st = nullptr;
    const char* sql = brief_id < 0
        ? "SELECT id,ts,role,content,brief_id FROM chat WHERE brief_id<=0 ORDER BY id DESC LIMIT ?"
        : "SELECT id,ts,role,content,brief_id FROM chat WHERE brief_id=? ORDER BY id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    int idx = 1;
    if (brief_id >= 0) sqlite3_bind_int64(st, idx++, brief_id);
    sqlite3_bind_int(st, idx, limit);
    while (sqlite3_step(st) == SQLITE_ROW) {
        ChatMsg m;
        m.id = sqlite3_column_int64(st, 0);
        m.ts = col_txt(st, 1);
        m.role = col_txt(st, 2);
        m.content = col_txt(st, 3);
        m.brief_id = sqlite3_column_int64(st, 4);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(st);
    std::reverse(out.begin(), out.end());
    return out;
}

// ================= research =================
bool Store::get_page(const std::string& url, PageRow& out, long long max_age_sec) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string sql =
        "SELECT id,url,domain,title,lang,fetched_at,author,published,site_name,text,summary,video_json FROM pages WHERE url=?";
    if (max_age_sec > 0)
        sql += " AND (strftime('%s','now','localtime') - strftime('%s',fetched_at)) <= ?";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return false;
    BIND_TXT(st, 1, url);
    if (max_age_sec > 0) sqlite3_bind_int64(st, 2, max_age_sec);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        found = true;
        out.id = sqlite3_column_int64(st, 0);
        out.url = col_txt(st, 1);
        out.domain = col_txt(st, 2);
        out.title = col_txt(st, 3);
        out.lang = col_txt(st, 4);
        out.fetched_at = col_txt(st, 5);
        out.author = col_txt(st, 6);
        out.published = col_txt(st, 7);
        out.site_name = col_txt(st, 8);
        out.text = col_txt(st, 9);
        out.summary = col_txt(st, 10);
        out.video_json = col_txt(st, 11);
    }
    sqlite3_finalize(st);
    return found;
}

bool Store::get_page_by_id(long long page_id, PageRow& out) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,url,domain,title,lang,fetched_at,author,published,site_name,text,summary,video_json"
        " FROM pages WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, page_id);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        found = true;
        out.id = sqlite3_column_int64(st, 0);
        out.url = col_txt(st, 1);
        out.domain = col_txt(st, 2);
        out.title = col_txt(st, 3);
        out.lang = col_txt(st, 4);
        out.fetched_at = col_txt(st, 5);
        out.author = col_txt(st, 6);
        out.published = col_txt(st, 7);
        out.site_name = col_txt(st, 8);
        out.text = col_txt(st, 9);
        out.summary = col_txt(st, 10);
        out.video_json = col_txt(st, 11);
    }
    sqlite3_finalize(st);
    return found;
}

long long Store::upsert_page(const PageRow& p) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "INSERT INTO pages(url,domain,title,lang,fetched_at,status,http_code,author,published,site_name,text,summary,video_json)"
        " VALUES(?,?,?,?,?,'ok',200,?,?,?,?,?,?)"
        " ON CONFLICT(url) DO UPDATE SET domain=excluded.domain, title=excluded.title, lang=excluded.lang,"
        " fetched_at=excluded.fetched_at, author=excluded.author, published=excluded.published,"
        " site_name=excluded.site_name, text=excluded.text,"
        " summary=CASE WHEN excluded.summary<>'' THEN excluded.summary ELSE pages.summary END,"
        " video_json=CASE WHEN excluded.video_json<>'' THEN excluded.video_json ELSE pages.video_json END";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return -1;
    BIND_TXT(st, 1, p.url);
    BIND_TXT(st, 2, p.domain);
    BIND_TXT(st, 3, p.title);
    BIND_TXT(st, 4, p.lang);
    std::string fetched = p.fetched_at.empty() ? now_str("%Y-%m-%d %H:%M:%S") : p.fetched_at;
    BIND_TXT(st, 5, fetched);
    BIND_TXT(st, 6, p.author);
    BIND_TXT(st, 7, p.published);
    BIND_TXT(st, 8, p.site_name);
    BIND_TXT(st, 9, p.text);
    BIND_TXT(st, 10, p.summary);
    BIND_TXT(st, 11, p.video_json);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;

    long long id = -1;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM pages WHERE url=?", -1, &st, nullptr) != SQLITE_OK) return -1;
    BIND_TXT(st, 1, p.url);
    if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return id;
}

long long Store::create_research_run(const std::string& topic, const std::string& queries_json) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO research_runs(topic,started_at,status,queries_json) VALUES(?,?,'running',?)",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    BIND_TXT(st, 1, topic);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 2, now);
    BIND_TXT(st, 3, queries_json);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(db_) : -1;
}

void Store::finish_research_run(long long run_id, const std::string& status,
                                const std::string& stats_json, const std::string& markdown,
                                const std::string& error) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "UPDATE research_runs SET finished_at=?, status=?, stats_json=?, markdown=?, error=?,"
        " page_count=(SELECT COUNT(*) FROM research_pages WHERE run_id=?),"
        " claim_count=(SELECT COUNT(*) FROM claims WHERE run_id=?) WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, status);
    BIND_TXT(st, 3, stats_json);
    BIND_TXT(st, 4, markdown);
    BIND_TXT(st, 5, error);
    sqlite3_bind_int64(st, 6, run_id);
    sqlite3_bind_int64(st, 7, run_id);
    sqlite3_bind_int64(st, 8, run_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void Store::set_research_run_path(long long run_id, const std::string& path) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE research_runs SET path=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return;
    BIND_TXT(st, 1, path);
    sqlite3_bind_int64(st, 2, run_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void Store::link_research_page(long long run_id, long long page_id, double relevance) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO research_pages(run_id,page_id,relevance) VALUES(?,?,?)"
        " ON CONFLICT(run_id,page_id) DO UPDATE SET relevance=excluded.relevance",
        -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, run_id);
    sqlite3_bind_int64(st, 2, page_id);
    sqlite3_bind_double(st, 3, relevance);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

long long Store::insert_claim(long long run_id, long long page_id, const std::string& text,
                              const std::string& quote, const std::string& category) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO claims(run_id,page_id,text,quote,category,status,created_at) VALUES(?,?,?,?,?,'unverified',?)",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, run_id);
    sqlite3_bind_int64(st, 2, page_id);
    BIND_TXT(st, 3, text);
    BIND_TXT(st, 4, quote);
    BIND_TXT(st, 5, category);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 6, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(db_) : -1;
}

void Store::set_claim_status(long long claim_id, const std::string& status) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE claims SET status=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return;
    BIND_TXT(st, 1, status);
    sqlite3_bind_int64(st, 2, claim_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

std::vector<PageRow> Store::pages_of_run(long long run_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<PageRow> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT p.id,p.url,p.domain,p.title,p.lang,p.fetched_at,p.author,p.published,p.site_name,p.text,p.summary,p.video_json"
        " FROM research_pages rp JOIN pages p ON p.id=rp.page_id"
        " WHERE rp.run_id=? ORDER BY rp.relevance DESC, p.id",
        -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, run_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        PageRow p;
        p.id = sqlite3_column_int64(st, 0);
        p.url = col_txt(st, 1);
        p.domain = col_txt(st, 2);
        p.title = col_txt(st, 3);
        p.lang = col_txt(st, 4);
        p.fetched_at = col_txt(st, 5);
        p.author = col_txt(st, 6);
        p.published = col_txt(st, 7);
        p.site_name = col_txt(st, 8);
        p.text = col_txt(st, 9);
        p.summary = col_txt(st, 10);
        p.video_json = col_txt(st, 11);
        out.push_back(std::move(p));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<ClaimRow> Store::claims_of_run(long long run_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ClaimRow> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT c.id,c.run_id,c.page_id,c.text,c.quote,c.category,c.status,c.created_at,"
        " p.title,p.url,p.domain FROM claims c LEFT JOIN pages p ON p.id=c.page_id"
        " WHERE c.run_id=? ORDER BY c.id",
        -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, run_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        ClaimRow c;
        c.id = sqlite3_column_int64(st, 0);
        c.run_id = sqlite3_column_int64(st, 1);
        c.page_id = sqlite3_column_int64(st, 2);
        c.text = col_txt(st, 3);
        c.quote = col_txt(st, 4);
        c.category = col_txt(st, 5);
        c.status = col_txt(st, 6);
        c.created_at = col_txt(st, 7);
        c.page_title = col_txt(st, 8);
        c.page_url = col_txt(st, 9);
        c.domain = col_txt(st, 10);
        out.push_back(std::move(c));
    }
    sqlite3_finalize(st);
    return out;
}

static void fill_research_run(sqlite3_stmt* st, ResearchRunRow& r) {
    r.id = sqlite3_column_int64(st, 0);
    r.topic = col_txt(st, 1);
    r.started_at = col_txt(st, 2);
    r.finished_at = col_txt(st, 3);
    r.status = col_txt(st, 4);
    r.stats_json = col_txt(st, 5);
    r.page_count = sqlite3_column_int(st, 6);
    r.claim_count = sqlite3_column_int(st, 7);
    r.error = col_txt(st, 8);
    r.path = col_txt(st, 9);
}

std::vector<ResearchRunRow> Store::list_research_runs(int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ResearchRunRow> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,topic,started_at,finished_at,status,stats_json,page_count,claim_count,error,path "
        "FROM research_runs ORDER BY id DESC LIMIT ?", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, limit > 0 ? limit : 30);
    while (sqlite3_step(st) == SQLITE_ROW) {
        ResearchRunRow r;
        fill_research_run(st, r);
        out.push_back(r);
    }
    sqlite3_finalize(st);
    return out;
}

bool Store::get_research_run(long long id, ResearchRunRow& out, bool with_markdown) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = with_markdown
        ? "SELECT id,topic,started_at,finished_at,status,stats_json,page_count,claim_count,error,path,queries_json,markdown "
          "FROM research_runs WHERE id=?"
        : "SELECT id,topic,started_at,finished_at,status,stats_json,page_count,claim_count,error,path "
          "FROM research_runs WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        fill_research_run(st, out);
        if (with_markdown) {
            out.queries_json = col_txt(st, 10);
            out.markdown = col_txt(st, 11);
        }
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

bool Store::get_research_run_by_path(const std::string& path, ResearchRunRow& out) {
    if (trim(path).empty()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,topic,started_at,finished_at,status,stats_json,page_count,claim_count,error,path,queries_json,markdown "
        "FROM research_runs WHERE path=? ORDER BY id DESC LIMIT 1", -1, &st, nullptr) != SQLITE_OK) return false;
    BIND_TXT(st, 1, path);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        fill_research_run(st, out);
        out.queries_json = col_txt(st, 10);
        out.markdown = col_txt(st, 11);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

std::string Store::get_research_markdown(long long run_id) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT markdown FROM research_runs WHERE id=?", -1, &st, nullptr) != SQLITE_OK)
        return "";
    sqlite3_bind_int64(st, 1, run_id);
    std::string md;
    if (sqlite3_step(st) == SQLITE_ROW) md = col_txt(st, 0);
    sqlite3_finalize(st);
    return md;
}

// ================= directions / findings / relations =================
long long Store::create_direction(const std::string& name, const std::string& intent,
                                  const std::string& keywords_json, int cadence_hours,
                                  std::string& err, const std::string& depth) {
    std::lock_guard<std::mutex> lk(mu_);
    err.clear();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO directions(name,intent,keywords_json,cadence_hours,enabled,created_at,updated_at,memory_json,depth)"
        " VALUES(?,?,?,?,1,?,?,'{}',?)", -1, &st, nullptr) != SQLITE_OK) {
        err = "SQL 准备失败";
        return -1;
    }
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, name);
    BIND_TXT(st, 2, intent);
    BIND_TXT(st, 3, keywords_json);
    sqlite3_bind_int(st, 4, cadence_hours > 0 ? cadence_hours : 24);
    BIND_TXT(st, 5, now);
    BIND_TXT(st, 6, now);
    BIND_TXT(st, 7, depth == "standard" ? depth : std::string("deep"));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        err = rc == SQLITE_CONSTRAINT ? "方向名称已存在" : "创建方向失败";
        return -1;
    }
    return sqlite3_last_insert_rowid(db_);
}

static void fill_direction(sqlite3_stmt* st, DirectionRow& d) {
    d.id = sqlite3_column_int64(st, 0);
    d.name = col_txt(st, 1);
    d.intent = col_txt(st, 2);
    d.keywords_json = col_txt(st, 3);
    d.cadence_hours = sqlite3_column_int(st, 4);
    d.enabled = sqlite3_column_int(st, 5);
    d.created_at = col_txt(st, 6);
    d.updated_at = col_txt(st, 7);
    d.last_run_at = col_txt(st, 8);
    d.last_run_id = sqlite3_column_int64(st, 9);
    d.memory_json = col_txt(st, 10);
    d.finding_count = sqlite3_column_int(st, 11);
    d.relation_count = sqlite3_column_int(st, 12);
    d.run_count = sqlite3_column_int(st, 13);
    d.depth = col_txt(st, 14);
    if (d.depth.empty()) d.depth = "deep";
}

std::vector<DirectionRow> Store::list_directions() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<DirectionRow> out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT d.id,d.name,d.intent,d.keywords_json,d.cadence_hours,d.enabled,d.created_at,d.updated_at,"
        " d.last_run_at,d.last_run_id,d.memory_json,"
        " (SELECT COUNT(*) FROM findings f WHERE f.direction_id=d.id),"
        " (SELECT COUNT(*) FROM relations r WHERE r.direction_id=d.id),"
        " (SELECT COUNT(*) FROM direction_runs dr WHERE dr.direction_id=d.id),d.depth"
        " FROM directions d ORDER BY d.enabled DESC, d.id";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        DirectionRow d;
        fill_direction(st, d);
        out.push_back(std::move(d));
    }
    sqlite3_finalize(st);
    return out;
}

bool Store::get_direction(long long id, DirectionRow& out) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT d.id,d.name,d.intent,d.keywords_json,d.cadence_hours,d.enabled,d.created_at,d.updated_at,"
        " d.last_run_at,d.last_run_id,d.memory_json,"
        " (SELECT COUNT(*) FROM findings f WHERE f.direction_id=d.id),"
        " (SELECT COUNT(*) FROM relations r WHERE r.direction_id=d.id),"
        " (SELECT COUNT(*) FROM direction_runs dr WHERE dr.direction_id=d.id),d.depth"
        " FROM directions d WHERE d.id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        fill_direction(st, out);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

bool Store::update_direction(long long id, const std::string& name, const std::string& intent,
                             const std::string& keywords_json, int cadence_hours,
                             const std::string& depth) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "UPDATE directions SET name=?,intent=?,keywords_json=?,cadence_hours=?,depth=?,updated_at=? WHERE id=?",
        -1, &st, nullptr) != SQLITE_OK) return false;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, name);
    BIND_TXT(st, 2, intent);
    BIND_TXT(st, 3, keywords_json);
    sqlite3_bind_int(st, 4, cadence_hours > 0 ? cadence_hours : 24);
    BIND_TXT(st, 5, depth == "standard" ? depth : std::string("deep"));
    BIND_TXT(st, 6, now);
    sqlite3_bind_int64(st, 7, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}

std::vector<CreatorRow> Store::creators_of_direction(long long direction_id, bool enabled_only) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<CreatorRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql =
        "SELECT id,direction_id,platform,platform_id,name,url,enabled,best_effort,"
        " created_at,last_scan_at,last_error FROM direction_creators WHERE direction_id=?";
    if (enabled_only) sql += " AND enabled=1";
    sql += " ORDER BY id";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        CreatorRow c;
        c.id = sqlite3_column_int64(st, 0);
        c.direction_id = sqlite3_column_int64(st, 1);
        c.platform = col_txt(st, 2);
        c.platform_id = col_txt(st, 3);
        c.name = col_txt(st, 4);
        c.url = col_txt(st, 5);
        c.enabled = sqlite3_column_int(st, 6);
        c.best_effort = sqlite3_column_int(st, 7);
        c.created_at = col_txt(st, 8);
        c.last_scan_at = col_txt(st, 9);
        c.last_error = col_txt(st, 10);
        out.push_back(std::move(c));
    }
    sqlite3_finalize(st);
    return out;
}

long long Store::add_creator(const CreatorRow& c, std::string& err) {
    std::lock_guard<std::mutex> lk(mu_);
    err.clear();
    if (c.direction_id <= 0 || c.platform_id.empty() || c.name.empty()) {
        err = "播主信息不完整";
        return -1;
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO direction_creators(direction_id,platform,platform_id,name,url,enabled,best_effort,created_at)"
        " VALUES(?,?,?,?,?,1,?,?)"
        " ON CONFLICT(direction_id,platform,platform_id) DO UPDATE SET"
        " name=excluded.name,url=excluded.url,enabled=1,best_effort=excluded.best_effort,last_error=''",
        -1, &st, nullptr) != SQLITE_OK) {
        err = "SQL 准备失败";
        return -1;
    }
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, c.direction_id);
    BIND_TXT(st, 2, c.platform.empty() ? std::string("bilibili") : c.platform);
    BIND_TXT(st, 3, c.platform_id);
    BIND_TXT(st, 4, c.name);
    BIND_TXT(st, 5, c.url);
    sqlite3_bind_int(st, 6, c.best_effort ? 1 : 0);
    BIND_TXT(st, 7, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        err = "保存优先播主失败";
        return -1;
    }
    long long id = -1;
    if (sqlite3_prepare_v2(db_,
        "SELECT id FROM direction_creators WHERE direction_id=? AND platform=? AND platform_id=?",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, c.direction_id);
    BIND_TXT(st, 2, c.platform.empty() ? std::string("bilibili") : c.platform);
    BIND_TXT(st, 3, c.platform_id);
    if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return id;
}

bool Store::set_creator_enabled(long long direction_id, long long id, bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "UPDATE direction_creators SET enabled=? WHERE id=? AND direction_id=?",
        -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, enabled ? 1 : 0);
    sqlite3_bind_int64(st, 2, id);
    sqlite3_bind_int64(st, 3, direction_id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}

bool Store::delete_creator(long long direction_id, long long id) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "DELETE FROM direction_creators WHERE id=? AND direction_id=?",
        -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_int64(st, 2, direction_id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}

void Store::mark_creator_scanned(long long id, const std::string& error) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "UPDATE direction_creators SET last_scan_at=?,last_error=? WHERE id=?",
        -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, utf8_truncate(error, 300));
    sqlite3_bind_int64(st, 3, id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

bool Store::set_direction_enabled(long long id, bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE directions SET enabled=?,updated_at=? WHERE id=?",
                           -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, enabled ? 1 : 0);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 2, now);
    sqlite3_bind_int64(st, 3, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}

bool Store::delete_direction(long long id) {
    std::lock_guard<std::mutex> lk(mu_);
    StoreTransaction tx(db_);
    if (!tx.started()) return false;
    static const char* tables[] = {
        "relation_evidence", "relations", "finding_evidence", "findings",
        "traces", "explain_messages", "direction_runs", "direction_creators"
    };
    for (const char* table : tables) {
        std::string sql = std::string("DELETE FROM ") + table;
        if (std::string(table) == "relation_evidence") {
            sql += " WHERE relation_id IN (SELECT id FROM relations WHERE direction_id=?)";
        } else if (std::string(table) == "finding_evidence") {
            sql += " WHERE finding_id IN (SELECT id FROM findings WHERE direction_id=?)";
        } else {
            sql += " WHERE direction_id=?";
        }
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return false;
        sqlite3_bind_int64(st, 1, id);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) return false;
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM directions WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok && tx.commit();
}

void Store::set_direction_memory(long long id, const std::string& memory_json) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE directions SET memory_json=?,updated_at=? WHERE id=?",
                           -1, &st, nullptr) != SQLITE_OK) return;
    BIND_TXT(st, 1, memory_json);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 2, now);
    sqlite3_bind_int64(st, 3, id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void Store::mark_direction_ran(long long id, long long run_id, const std::string& when) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE directions SET last_run_id=?,last_run_at=?,updated_at=? WHERE id=?",
                           -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, run_id);
    BIND_TXT(st, 2, when);
    BIND_TXT(st, 3, when);
    sqlite3_bind_int64(st, 4, id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

long long Store::create_direction_run(long long direction_id, const std::string& trigger,
                                      const std::string& angle, const std::string& plan_json,
                                      const std::string& mode, const std::string& question,
                                      long long parent_run_id) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO direction_runs(direction_id,trigger,status,started_at,angle,plan_json,"
        " mode,question,parent_run_id) VALUES(?,?,'running',?,?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, direction_id);
    BIND_TXT(st, 2, trigger);
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 3, now);
    BIND_TXT(st, 4, angle);
    BIND_TXT(st, 5, plan_json);
    BIND_TXT(st, 6, mode.empty() ? "auto" : mode);
    BIND_TXT(st, 7, question);
    sqlite3_bind_int64(st, 8, parent_run_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(db_) : -1;
}

void Store::set_direction_run_research(long long run_id, long long research_run_id) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE direction_runs SET research_run_id=? WHERE id=?",
                           -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, research_run_id);
    sqlite3_bind_int64(st, 2, run_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void Store::finish_direction_run(long long run_id, const std::string& status,
                                 const std::string& stats_json, const std::string& narrative,
                                 const std::string& error) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "UPDATE direction_runs SET finished_at=?,status=?,stats_json=?,narrative=?,error=?,"
        " finding_count=(SELECT COUNT(*) FROM findings WHERE last_run_id=direction_runs.id),"
        " new_count=(SELECT COUNT(*) FROM findings WHERE first_run_id=direction_runs.id),"
        " relation_count=(SELECT COUNT(*) FROM relations WHERE run_id=direction_runs.id) WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, status);
    BIND_TXT(st, 3, stats_json);
    BIND_TXT(st, 4, narrative);
    BIND_TXT(st, 5, error);
    sqlite3_bind_int64(st, 6, run_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

static void fill_direction_run(sqlite3_stmt* st, DirectionRunRow& r) {
    r.id = sqlite3_column_int64(st, 0);
    r.direction_id = sqlite3_column_int64(st, 1);
    r.research_run_id = sqlite3_column_int64(st, 2);
    r.trigger = col_txt(st, 3);
    r.status = col_txt(st, 4);
    r.started_at = col_txt(st, 5);
    r.finished_at = col_txt(st, 6);
    r.angle = col_txt(st, 7);
    r.plan_json = col_txt(st, 8);
    r.stats_json = col_txt(st, 9);
    r.narrative = col_txt(st, 10);
    r.error = col_txt(st, 11);
    r.mode = col_txt(st, 12);
    if (r.mode.empty()) r.mode = "auto";
    r.question = col_txt(st, 13);
    r.parent_run_id = sqlite3_column_int64(st, 14);
    r.finding_count = sqlite3_column_int(st, 15);
    r.new_count = sqlite3_column_int(st, 16);
    r.relation_count = sqlite3_column_int(st, 17);
}

static const char* kDirectionRunCols =
    "id,direction_id,research_run_id,trigger,status,started_at,finished_at,angle,plan_json,"
    "stats_json,narrative,error,mode,question,parent_run_id,finding_count,new_count,relation_count";

std::vector<DirectionRunRow> Store::list_direction_runs(long long direction_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<DirectionRunRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kDirectionRunCols +
        " FROM direction_runs WHERE direction_id=? ORDER BY id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 30);
    while (sqlite3_step(st) == SQLITE_ROW) {
        DirectionRunRow r;
        fill_direction_run(st, r);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<std::string> Store::direction_known_urls(long long direction_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "SELECT url FROM ("
        " SELECT p.url AS url FROM pages p"
        "  JOIN research_pages rp ON rp.page_id=p.id"
        "  JOIN direction_runs dr ON dr.research_run_id=rp.run_id"
        "  WHERE dr.direction_id=? AND p.url<>''"
        " UNION"
        " SELECT fe.url AS url FROM finding_evidence fe"
        "  JOIN findings f ON f.id=fe.finding_id"
        "  WHERE f.direction_id=? AND fe.url<>''"
        ") ORDER BY url LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int64(st, 2, direction_id);
    sqlite3_bind_int(st, 3, limit > 0 ? limit : 500);
    while (sqlite3_step(st) == SQLITE_ROW) {
        std::string u = col_txt(st, 0);
        if (!u.empty()) out.push_back(std::move(u));
    }
    sqlite3_finalize(st);
    return out;
}

bool Store::get_direction_run(long long id, DirectionRunRow& out) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kDirectionRunCols + " FROM direction_runs WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        fill_direction_run(st, out);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

long long Store::add_finding(const FindingRow& f) {
    std::lock_guard<std::mutex> lk(mu_);
    return add_finding_locked(f);
}

long long Store::add_finding_with_evidence(const FindingRow& f, FindingEvidenceRow e) {
    std::lock_guard<std::mutex> lk(mu_);
    StoreTransaction tx(db_);
    if (!tx.started()) return -1;
    long long id = add_finding_locked(f);
    if (id <= 0) return -1;
    e.finding_id = id;
    if (!add_finding_evidence_locked(e) || !tx.commit()) return -1;
    return id;
}

long long Store::add_finding_locked(const FindingRow& f) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO findings(direction_id,first_run_id,last_run_id,research_run_id,claim_id,page_id,"
        " text,quote,status,provenance,confidence,cluster_key,entities_json,event_date,"
        " first_seen_at,last_seen_at,created_at,lane) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, f.direction_id);
    sqlite3_bind_int64(st, 2, f.first_run_id);
    sqlite3_bind_int64(st, 3, f.last_run_id);
    sqlite3_bind_int64(st, 4, f.research_run_id);
    sqlite3_bind_int64(st, 5, f.claim_id);
    sqlite3_bind_int64(st, 6, f.page_id);
    BIND_TXT(st, 7, f.text);
    BIND_TXT(st, 8, f.quote);
    BIND_TXT(st, 9, f.status);
    BIND_TXT(st, 10, f.provenance);
    sqlite3_bind_double(st, 11, f.confidence);
    BIND_TXT(st, 12, f.cluster_key);
    BIND_TXT(st, 13, f.entities_json);
    BIND_TXT(st, 14, f.event_date);
    BIND_TXT(st, 15, f.first_seen_at.empty() ? now : f.first_seen_at);
    BIND_TXT(st, 16, f.last_seen_at.empty() ? now : f.last_seen_at);
    BIND_TXT(st, 17, now);
    BIND_TXT(st, 18, f.lane);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(db_) : -1;
}

void Store::reinforce_finding(long long id, long long run_id, const std::string& status,
                              double confidence, const std::string& event_date) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql =
        "UPDATE findings SET last_run_id=?,last_seen_at=?,"
        " status=CASE WHEN status='corroborated' THEN status ELSE ? END,"
        " confidence=MAX(confidence,?),"
        " event_date=CASE WHEN ?='' THEN event_date ELSE ? END WHERE id=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    sqlite3_bind_int64(st, 1, run_id);
    BIND_TXT(st, 2, now);
    BIND_TXT(st, 3, status);
    sqlite3_bind_double(st, 4, confidence);
    BIND_TXT(st, 5, event_date);
    BIND_TXT(st, 6, event_date);
    sqlite3_bind_int64(st, 7, id);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

bool Store::set_finding_lane(long long id, const std::string& lane) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE findings SET lane=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK)
        return false;
    BIND_TXT(st, 1, lane);
    sqlite3_bind_int64(st, 2, id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

static const char* kFindingCols =
    "f.id,f.direction_id,f.first_run_id,f.last_run_id,f.research_run_id,f.claim_id,f.page_id,"
    "f.text,f.quote,f.status,f.provenance,f.confidence,f.cluster_key,f.entities_json,f.event_date,"
    "f.first_seen_at,f.last_seen_at,f.created_at,p.title,p.url,p.domain,p.video_json,"
    "(SELECT COUNT(DISTINCT fe.domain) FROM finding_evidence fe WHERE fe.finding_id=f.id),"
    // 旧数据还没有 pages.video_json，因此同时按 URL 排除视频页。
    "(SELECT COUNT(DISTINCT fe2.domain) FROM finding_evidence fe2"
    " LEFT JOIN pages p2 ON p2.id=fe2.page_id WHERE fe2.finding_id=f.id"
    " AND COALESCE(p2.video_json,'')=''"
    " AND fe2.url NOT LIKE '%bilibili.com/video/%'"
    " AND fe2.url NOT LIKE '%b23.tv/%'"
    " AND fe2.url NOT LIKE '%douyin.com/video/%'"
    " AND fe2.url NOT LIKE '%douyin.com/shipin/%'"
    " AND fe2.url NOT LIKE '%douyin.com/note/%'"
    " AND fe2.url NOT LIKE '%iesdouyin.com/%'),"
    "f.lane";

static FindingRow read_finding(sqlite3_stmt* st) {
    FindingRow f;
    f.id = sqlite3_column_int64(st, 0);
    f.direction_id = sqlite3_column_int64(st, 1);
    f.first_run_id = sqlite3_column_int64(st, 2);
    f.last_run_id = sqlite3_column_int64(st, 3);
    f.research_run_id = sqlite3_column_int64(st, 4);
    f.claim_id = sqlite3_column_int64(st, 5);
    f.page_id = sqlite3_column_int64(st, 6);
    f.text = col_txt(st, 7);
    f.quote = col_txt(st, 8);
    f.status = col_txt(st, 9);
    f.provenance = col_txt(st, 10);
    f.confidence = sqlite3_column_double(st, 11);
    f.cluster_key = col_txt(st, 12);
    f.entities_json = col_txt(st, 13);
    f.event_date = col_txt(st, 14);
    f.first_seen_at = col_txt(st, 15);
    f.last_seen_at = col_txt(st, 16);
    f.created_at = col_txt(st, 17);
    f.page_title = col_txt(st, 18);
    f.page_url = col_txt(st, 19);
    f.domain = col_txt(st, 20);
    f.video_json = col_txt(st, 21);
    f.source_count = sqlite3_column_int(st, 22);
    f.text_source_count = sqlite3_column_int(st, 23);
    f.lane = col_txt(st, 24);
    return f;
}

std::vector<FindingRow> Store::findings_of_direction(long long direction_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<FindingRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kFindingCols +
        " FROM findings f LEFT JOIN pages p ON p.id=f.page_id"
        " WHERE f.direction_id=? ORDER BY f.id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 200);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_finding(st));
    sqlite3_finalize(st);
    return out;
}

std::vector<FindingRow> Store::findings_of_run(long long direction_run_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<FindingRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kFindingCols +
        " FROM findings f LEFT JOIN pages p ON p.id=f.page_id"
        " WHERE f.last_run_id=? ORDER BY f.id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_run_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 200);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_finding(st));
    sqlite3_finalize(st);
    return out;
}

bool Store::get_finding(long long id, FindingRow& out) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kFindingCols +
        " FROM findings f LEFT JOIN pages p ON p.id=f.page_id WHERE f.id=?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, id);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out = read_finding(st);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

void Store::add_finding_evidence(const FindingEvidenceRow& e) {
    std::lock_guard<std::mutex> lk(mu_);
    add_finding_evidence_locked(e);
}

bool Store::add_finding_evidence_locked(const FindingEvidenceRow& e) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT OR IGNORE INTO finding_evidence(finding_id,page_id,claim_id,run_id,quote,url,domain,title,created_at)"
        " VALUES(?,?,?,?,?,?,?,?,?)", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, e.finding_id);
    sqlite3_bind_int64(st, 2, e.page_id);
    sqlite3_bind_int64(st, 3, e.claim_id);
    sqlite3_bind_int64(st, 4, e.run_id);
    BIND_TXT(st, 5, e.quote);
    BIND_TXT(st, 6, e.url);
    BIND_TXT(st, 7, e.domain);
    BIND_TXT(st, 8, e.title);
    BIND_TXT(st, 9, now_str("%Y-%m-%d %H:%M:%S"));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && sqlite3_changes(db_) > 0;
}

std::vector<FindingEvidenceRow> Store::evidence_of_finding(long long finding_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<FindingEvidenceRow> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT fe.id,fe.finding_id,fe.page_id,fe.claim_id,fe.run_id,fe.quote,fe.url,fe.domain,fe.title,fe.created_at,"
        " p.video_json FROM finding_evidence fe LEFT JOIN pages p ON p.id=fe.page_id"
        " WHERE fe.finding_id=? ORDER BY fe.id", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, finding_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        FindingEvidenceRow e;
        e.id = sqlite3_column_int64(st, 0);
        e.finding_id = sqlite3_column_int64(st, 1);
        e.page_id = sqlite3_column_int64(st, 2);
        e.claim_id = sqlite3_column_int64(st, 3);
        e.run_id = sqlite3_column_int64(st, 4);
        e.quote = col_txt(st, 5);
        e.url = col_txt(st, 6);
        e.domain = col_txt(st, 7);
        e.title = col_txt(st, 8);
        e.created_at = col_txt(st, 9);
        e.video_json = col_txt(st, 10);
        out.push_back(std::move(e));
    }
    sqlite3_finalize(st);
    return out;
}

int Store::finding_source_count(long long finding_id) {
    auto ev = evidence_of_finding(finding_id);
    std::set<std::string> domains;
    for (auto& e : ev) if (!e.domain.empty()) domains.insert(e.domain);
    return (int)domains.size();
}

int Store::finding_text_source_count(long long finding_id) {
    auto ev = evidence_of_finding(finding_id);
    std::set<std::string> domains;
    for (auto& e : ev) {
        if (e.domain.empty()) continue;
        if (!e.video_json.empty() || is_video_platform_url(e.url)) continue;
        domains.insert(e.domain);
    }
    return (int)domains.size();
}

static const char* kRelationCols =
    "r.id,r.direction_id,r.from_finding_id,r.to_finding_id,r.type,r.provenance,r.confidence,"
    "r.summary,r.run_id,r.created_at,"
    "(SELECT COUNT(*) FROM relation_evidence re WHERE re.relation_id=r.id)";

static RelationRow read_relation(sqlite3_stmt* st) {
    RelationRow r;
    r.id = sqlite3_column_int64(st, 0);
    r.direction_id = sqlite3_column_int64(st, 1);
    r.from_finding_id = sqlite3_column_int64(st, 2);
    r.to_finding_id = sqlite3_column_int64(st, 3);
    r.type = col_txt(st, 4);
    r.provenance = col_txt(st, 5);
    r.confidence = sqlite3_column_double(st, 6);
    r.summary = col_txt(st, 7);
    r.run_id = sqlite3_column_int64(st, 8);
    r.created_at = col_txt(st, 9);
    r.evidence_count = sqlite3_column_int(st, 10);
    return r;
}

long long Store::add_relation(const RelationRow& r) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT OR IGNORE INTO relations(direction_id,from_finding_id,to_finding_id,type,provenance,"
        " confidence,summary,run_id,created_at) VALUES(?,?,?,?,?,?,?,?,?)", -1, &st, nullptr) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, r.direction_id);
    sqlite3_bind_int64(st, 2, r.from_finding_id);
    sqlite3_bind_int64(st, 3, r.to_finding_id);
    BIND_TXT(st, 4, r.type);
    BIND_TXT(st, 5, r.provenance);
    sqlite3_bind_double(st, 6, r.confidence);
    BIND_TXT(st, 7, r.summary);
    sqlite3_bind_int64(st, 8, r.run_id);
    BIND_TXT(st, 9, now_str("%Y-%m-%d %H:%M:%S"));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (sqlite3_changes(db_) > 0) return sqlite3_last_insert_rowid(db_);
    // 已存在：返回旧 id，便于补证据/更新时间。
    if (sqlite3_prepare_v2(db_,
        "SELECT id FROM relations WHERE direction_id=? AND from_finding_id=? AND to_finding_id=? AND type=?",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, r.direction_id);
    sqlite3_bind_int64(st, 2, r.from_finding_id);
    sqlite3_bind_int64(st, 3, r.to_finding_id);
    BIND_TXT(st, 4, r.type);
    long long id = -1;
    if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return id;
}

std::vector<RelationRow> Store::relations_of_direction(long long direction_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<RelationRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kRelationCols +
        " FROM relations r WHERE r.direction_id=? ORDER BY r.id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 500);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_relation(st));
    sqlite3_finalize(st);
    return out;
}

std::vector<RelationRow> Store::relations_of_run(long long direction_run_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<RelationRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kRelationCols +
        " FROM relations r WHERE r.run_id=? ORDER BY r.id DESC LIMIT ?";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, direction_run_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 200);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_relation(st));
    sqlite3_finalize(st);
    return out;
}

std::vector<RelationRow> Store::relations_of_finding(long long finding_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<RelationRow> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string("SELECT ") + kRelationCols +
        " FROM relations r WHERE r.from_finding_id=? OR r.to_finding_id=? ORDER BY r.id DESC LIMIT 100";
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, finding_id);
    sqlite3_bind_int64(st, 2, finding_id);
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(read_relation(st));
    sqlite3_finalize(st);
    return out;
}

void Store::add_relation_evidence(const RelationEvidenceRow& e) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO relation_evidence(relation_id,finding_id,page_id,quote,note,url,created_at) VALUES(?,?,?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, e.relation_id);
    sqlite3_bind_int64(st, 2, e.finding_id);
    sqlite3_bind_int64(st, 3, e.page_id);
    BIND_TXT(st, 4, e.quote);
    BIND_TXT(st, 5, e.note);
    BIND_TXT(st, 6, e.url);
    BIND_TXT(st, 7, now_str("%Y-%m-%d %H:%M:%S"));
    sqlite3_step(st);
    sqlite3_finalize(st);
}

std::vector<RelationEvidenceRow> Store::evidence_of_relation(long long relation_id) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<RelationEvidenceRow> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,relation_id,finding_id,page_id,quote,note,url,created_at"
        " FROM relation_evidence WHERE relation_id=? ORDER BY id", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, relation_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        RelationEvidenceRow e;
        e.id = sqlite3_column_int64(st, 0);
        e.relation_id = sqlite3_column_int64(st, 1);
        e.finding_id = sqlite3_column_int64(st, 2);
        e.page_id = sqlite3_column_int64(st, 3);
        e.quote = col_txt(st, 4);
        e.note = col_txt(st, 5);
        e.url = col_txt(st, 6);
        e.created_at = col_txt(st, 7);
        out.push_back(std::move(e));
    }
    sqlite3_finalize(st);
    return out;
}

void Store::add_trace(long long direction_id, long long run_id, long long finding_id,
                      long long relation_id, const std::string& step, const std::string& detail,
                      const std::string& data_json) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO traces(direction_id,run_id,finding_id,relation_id,step,detail,data_json,created_at)"
        " VALUES(?,?,?,?,?,?,?,?)", -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int64(st, 2, run_id);
    sqlite3_bind_int64(st, 3, finding_id);
    sqlite3_bind_int64(st, 4, relation_id);
    BIND_TXT(st, 5, step);
    BIND_TXT(st, 6, detail);
    BIND_TXT(st, 7, data_json.empty() ? std::string("{}") : data_json);
    BIND_TXT(st, 8, now_str("%Y-%m-%d %H:%M:%S"));
    sqlite3_step(st);
    sqlite3_finalize(st);
}

static std::vector<TraceRow> read_traces(sqlite3_stmt* st) {
    std::vector<TraceRow> out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        TraceRow t;
        t.id = sqlite3_column_int64(st, 0);
        t.direction_id = sqlite3_column_int64(st, 1);
        t.run_id = sqlite3_column_int64(st, 2);
        t.finding_id = sqlite3_column_int64(st, 3);
        t.relation_id = sqlite3_column_int64(st, 4);
        t.step = col_txt(st, 5);
        t.detail = col_txt(st, 6);
        t.data_json = col_txt(st, 7);
        t.created_at = col_txt(st, 8);
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<TraceRow> Store::traces_of_direction(long long direction_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,direction_id,run_id,finding_id,relation_id,step,detail,data_json,created_at"
        " FROM traces WHERE direction_id=? ORDER BY id DESC LIMIT ?", -1, &st, nullptr) != SQLITE_OK)
        return {};
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 200);
    auto out = read_traces(st);
    sqlite3_finalize(st);
    return out;
}

std::vector<TraceRow> Store::traces_of_finding(long long finding_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,direction_id,run_id,finding_id,relation_id,step,detail,data_json,created_at"
        " FROM traces WHERE finding_id=? OR run_id IN (SELECT last_run_id FROM findings WHERE id=?)"
        " ORDER BY id DESC LIMIT ?", -1, &st, nullptr) != SQLITE_OK) return {};
    sqlite3_bind_int64(st, 1, finding_id);
    sqlite3_bind_int64(st, 2, finding_id);
    sqlite3_bind_int(st, 3, limit > 0 ? limit : 100);
    auto out = read_traces(st);
    sqlite3_finalize(st);
    return out;
}

void Store::add_explain_message(long long direction_id, long long finding_id,
                                const std::string& role, const std::string& content) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "INSERT INTO explain_messages(direction_id,finding_id,role,content,ts) VALUES(?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(st, 1, direction_id);
    sqlite3_bind_int64(st, 2, finding_id);
    BIND_TXT(st, 3, role);
    BIND_TXT(st, 4, content);
    BIND_TXT(st, 5, now_str("%Y-%m-%d %H:%M:%S"));
    sqlite3_step(st);
    sqlite3_finalize(st);
}

std::vector<ExplainMsg> Store::explain_history(long long finding_id, int limit) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ExplainMsg> out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_,
        "SELECT id,direction_id,finding_id,role,content,ts FROM explain_messages"
        " WHERE finding_id=? ORDER BY id DESC LIMIT ?", -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, finding_id);
    sqlite3_bind_int(st, 2, limit > 0 ? limit : 30);
    while (sqlite3_step(st) == SQLITE_ROW) {
        ExplainMsg m;
        m.id = sqlite3_column_int64(st, 0);
        m.direction_id = sqlite3_column_int64(st, 1);
        m.finding_id = sqlite3_column_int64(st, 2);
        m.role = col_txt(st, 3);
        m.content = col_txt(st, 4);
        m.ts = col_txt(st, 5);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(st);
    std::reverse(out.begin(), out.end());
    return out;
}

// ================= digest =================
bool Store::get_digest(const std::string& date, std::string& body, std::string& created_at) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db_, "SELECT body_md,created_at FROM digests WHERE date=?", -1, &st, nullptr) != SQLITE_OK) return false;
    BIND_TXT(st, 1, date);
    if (sqlite3_step(st) == SQLITE_ROW) {
        body = col_txt(st, 0);
        created_at = col_txt(st, 1);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}
bool Store::latest_digest(std::string& date, std::string& body, std::string& created_at) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db_, "SELECT date,body_md,created_at FROM digests ORDER BY date DESC LIMIT 1", -1, &st, nullptr) != SQLITE_OK) return false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        date = col_txt(st, 0);
        body = col_txt(st, 1);
        created_at = col_txt(st, 2);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}
void Store::save_digest(const std::string& date, const std::string& body) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT INTO digests(date,body_md,created_at) VALUES(?,?,?)"
                      " ON CONFLICT(date) DO UPDATE SET body_md=excluded.body_md, created_at=excluded.created_at";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, date);
    BIND_TXT(st, 2, body);
    BIND_TXT(st, 3, now);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

// ================= usage / stats / meta =================
long long Store::add_usage(const std::string& purpose, const std::string& model, int p, int c,
                      const std::string& lane) {
    std::lock_guard<std::mutex> lk(mu_);
    return add_usage_locked(purpose, model, p, c, lane);
}
long long Store::add_usage_locked(const std::string& purpose, const std::string& model, int p, int c, const std::string& lane) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO usage_log(ts,purpose,model,prompt_tokens,completion_tokens,lane) VALUES(?,?,?,?,?,?)",
        -1, &st, nullptr) != SQLITE_OK) return -1;
    std::string now = now_str("%Y-%m-%d %H:%M:%S");
    BIND_TXT(st, 1, now);
    BIND_TXT(st, 2, purpose);
    BIND_TXT(st, 3, model);
    sqlite3_bind_int(st, 4, p);
    sqlite3_bind_int(st, 5, c);
    BIND_TXT(st, 6, lane);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(db_) : -1;
}
bool Store::tokens_today(int& p, int& c, const std::string& lane) {
    std::lock_guard<std::mutex> lk(mu_);
    return tokens_today_locked(p, c, lane);
}
bool Store::tokens_today_locked(int& p, int& c, const std::string& lane) {
    p = c = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT COALESCE(SUM(prompt_tokens),0),COALESCE(SUM(completion_tokens),0) "
        "FROM usage_log WHERE ts>=? AND (?='' OR lane=?)",
        -1, &st, nullptr) != SQLITE_OK) return false;
    std::string start = now_str("%Y-%m-%d") + " 00:00:00";
    BIND_TXT(st, 1, start);
    BIND_TXT(st, 2, lane);
    BIND_TXT(st, 3, lane);
    bool ok = sqlite3_step(st) == SQLITE_ROW;
    if (ok) { p = sqlite3_column_int(st, 0); c = sqlite3_column_int(st, 1); }
    sqlite3_finalize(st);
    return ok;
}
long long Store::reserve_cloud_usage(const std::string& task, const std::string& model, int prompt,
                                    long long prompt_limit, long long completion_limit, bool unlimited, int& completion) {
    std::lock_guard<std::mutex> lk(mu_);
    StoreTransaction tx(db_);
    if (!tx.started()) return -1;
    int p = 0, c = 0;
    if (!tokens_today_locked(p, c, "cloud")) return -1;
    long long remaining = completion_limit - c;
    if (!unlimited && (prompt > prompt_limit - p || remaining <= 0)) return -1;
    completion = unlimited ? 4096 : static_cast<int>(std::min(4096LL, remaining));
    long long id = add_usage_locked(task, model, prompt, completion, "cloud");
    return id > 0 && tx.commit() ? id : -1;
}
bool Store::settle_usage(long long id, int p, int c) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE usage_log SET prompt_tokens=?,completion_tokens=? WHERE id=?", -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, p);
    sqlite3_bind_int(st, 2, c);
    sqlite3_bind_int64(st, 3, id);
    bool ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db_) > 0;
    sqlite3_finalize(st);
    return ok;
}
int Store::count_briefs_all() {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    int n = 0;
    if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM briefs", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}
int Store::count_today_new() {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    int n = 0;
    if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM briefs WHERE created_at>=?", -1, &st, nullptr) == SQLITE_OK) {
        std::string start = now_str("%Y-%m-%d") + " 00:00:00";
        BIND_TXT(st, 1, start);
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}
int Store::count_unread() {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    int n = 0;
    if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM briefs WHERE read=0", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}
int Store::count_briefs_today() {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    int n = 0;
    const char* sql = "SELECT COUNT(*) FROM briefs b JOIN items i ON i.id=b.item_id"
                      " WHERE (i.pub_ts>=? OR (i.pub_ts=0 AND b.created_at>=?))";
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) == SQLITE_OK) {
        std::string today = now_str("%Y-%m-%d");
        long long start = parse_feed_date(today + "T00:00:00+08:00");
        sqlite3_bind_int64(st, 1, start);
        std::string daystr = today + " 00:00";
        BIND_TXT(st, 2, daystr);
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}
std::vector<std::pair<std::string,int>> Store::category_counts(bool today_only) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::pair<std::string,int>> out;
    sqlite3_stmt* st = nullptr;
    const char* sql_all = "SELECT category,COUNT(*) FROM briefs GROUP BY category ORDER BY 2 DESC";
    const char* sql_today = "SELECT b.category,COUNT(*) FROM briefs b JOIN items i ON i.id=b.item_id"
                            " WHERE (i.pub_ts>=? OR (i.pub_ts=0 AND b.created_at>=?)) GROUP BY b.category ORDER BY 2 DESC";
    const char* sql = today_only ? sql_today : sql_all;
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    if (today_only) {
        std::string today = now_str("%Y-%m-%d");
        long long start = parse_feed_date(today + "T00:00:00+08:00");
        sqlite3_bind_int64(st, 1, start);
        std::string daystr = today + " 00:00";
        BIND_TXT(st, 2, daystr);
    }
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back({ col_txt(st, 0), sqlite3_column_int(st, 1) });
    sqlite3_finalize(st);
    return out;
}
std::string Store::kv_get(const std::string& k) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT v FROM meta WHERE k=?", -1, &st, nullptr) != SQLITE_OK) return out;
    BIND_TXT(st, 1, k);
    if (sqlite3_step(st) == SQLITE_ROW) out = col_txt(st, 0);
    sqlite3_finalize(st);
    return out;
}
void Store::kv_set(const std::string& k, const std::string& v) {
    std::lock_guard<std::mutex> lk(mu_);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO meta(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v",
        -1, &st, nullptr) != SQLITE_OK) return;
    BIND_TXT(st, 1, k);
    BIND_TXT(st, 2, v);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

} // namespace qq
