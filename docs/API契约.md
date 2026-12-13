# 潜窃 · 自主研究台 — 后端 API 契约（v2）

> 后端：C++17 + cpp-httplib；默认监听 `0.0.0.0:8788`，本机访问 `http://127.0.0.1:8788`。
> 前端与后端同源，无需 CORS。所有 JSON 响应为 `application/json; charset=utf-8`；时间字符串为本地时间。
> 错误统一为 HTTP 4xx/5xx + `{"error":"描述"}`。
> 局域网内没有鉴权，只应在可信网络使用。新研究台默认只从本机访问。

时间字段有两种精度：方向/线索/关系相关为 `YYYY-MM-DD HH:MM:SS`，旧资讯模块为 `YYYY-MM-DD HH:MM`。

---

## 0. 健康检查

`GET /api/health` →
```json
{"ok":true,"version":"1.0","model":"<当前模型名>"}
```
`model` 来自配置，不要在客户端写死。

---

## 1. 方向

### 1.1 列出方向

`GET /api/directions` →
```json
{
  "directions": [{
    "id": 1,
    "name": "游戏",
    "intent": "关注新作发布、公司动态、技术变化和玩家社区争议",
    "keywords": [],
    "cadence_hours": 24,
    "depth": "deep",
    "enabled": true,
    "created_at": "2026-10-25 00:24:23",
    "updated_at": "2026-10-25 01:43:53",
    "last_run_at": "2026-10-25 01:43:53",
    "last_run_id": 34,
    "finding_count": 21,
    "relation_count": 7,
    "run_count": 7,
    "due": false,
    "latest_run": {
      "id": 34,
      "direction_id": 1,
      "research_run_id": 80,
      "trigger": "manual",
      "status": "done",
      "started_at": "2026-10-25 01:43:07",
      "finished_at": "2026-10-25 01:43:53",
      "angle": "……本轮角度……",
      "plan": {"reason":"……", "queries":[], "seeds":[], "entities":[]},
      "stats": {"new_findings":2,"reinforced":0,"relations":2,"narrative_lane":"local"},
      "narrative": "……叙事全文……",
      "error": "",
      "finding_count": 2,
      "new_count": 2,
      "relation_count": 2
    }
  }],
  "busy": false
}
```
- `latest_run` 在从未探索时省略。
- `depth`：`standard` 或 `deep`。`deep` 会扩大查询、页面和视频配额，并把优先播主的内容排到前面。
- `due` = 已启用，且从未探索或已超过 `cadence_hours`。
- `busy` = 当前有方向探索或独立研究在跑；前端据此禁用「探索一次」。

### 1.2 新建方向

`POST /api/directions`
```json
{
  "name": "游戏",
  "intent": "关注新作、公司动态和玩家争议",
  "keywords": ["新作", "Steam"],
  "cadence_hours": 24,
  "depth": "deep"
}
```
- `name` 必填，最长 120 字节。
- `keywords` 可为字符串数组，也可为逗号分隔字符串。
- `cadence_hours` 省略为 24，夹在 1~720。
- `depth` 省略为 `deep`；只接受 `standard` / `deep`，其他值按 `deep` 处理。
- 创建后默认启用。名称重复返回 409。

→ `{"direction": { ...同 1.1 的单个方向... }}`

### 1.3 修改方向

`POST /api/directions/<id>/update`
```json
{"name":"游戏","intent":"新意图","keywords":["新作"],"cadence_hours":48,"depth":"standard"}
```
省略的字段保持原值；`depth` 同样只接受 `standard` / `deep`。→ `{"ok":true,"direction":{...}}`；方向不存在返回 404。

### 1.4 暂停 / 恢复

`POST /api/directions/<id>/toggle` `{"enabled":false}` → `{"ok":true}`

暂停只停止后台定时探索，手动「探索一次」仍然可用。

### 1.5 删除

`POST /api/directions/<id>/delete` `{}` → `{"ok":true}`

会删除该方向下的轮次、线索、关系、证据和追问记录，不可恢复。

### 1.6 探索一次（SSE）

`POST /api/directions/<id>/explore` `{"trigger":"manual"}`

```text
Content-Type: text/event-stream
Cache-Control: no-cache

data: {"log":"本地信息源里有 3 条…"}
data: {"log":"搜索 [1/4] …"}
data: {"delta":"本轮叙事全文"}
data: {"done":true,"direction_run_id":35,"research_run_id":81,
       "angle":"……","findings":[...],"relations":[...],"stats":{...}}
```
- `log` 是过程日志；`delta` 只出现一次，是最终叙事。
- `done` 事件里的 `findings` 是本轮**新建**线索（补强旧线索不在其中），`relations` 是本轮关系，均为完整对象。
- `stats` 至少含 `queries/results/pages/claims/corroborated/single_source/new_findings/reinforced/relations/narrative_lane/direction_seconds` 等字段；研究运行的 `stats.source_mix` 给出 `official/authority/specialist/general/community` 五档来源页数。B站/抖音视频页不算官网或权威来源，按辅助页面计入 `community`；事实底稿与叙事里会标成“视频平台说法”。
- 已有探索/研究在跑 → HTTP 409 `{"error":"已有探索在运行，请等这一轮结束"}`。
- 出错：`data: {"error":"..."}`，随后 `data: {"done":true}`。
- 客户端断开连接后，服务端在下一次写日志失败时尝试取消本轮，并推送 `{"delta":"（已停止本轮探索。）"}` + `{"done":true,"cancelled":true}`。

### 1.7 优先播主

`GET /api/directions/<id>/creators` → `{"creators":[{...}]}`

播主对象：
```json
{
  "id": 3,
  "direction_id": 1,
  "platform": "bilibili",
  "platform_id": "946974",
  "name": "影视飓风",
  "url": "https://space.bilibili.com/946974",
  "enabled": true,
  "best_effort": false,
  "created_at": "2026-10-26 23:20:00",
  "last_scan_at": "2026-10-26 23:40:00",
  "last_error": ""
}
```

`POST /api/directions/<id>/creators`
```json
{"platform":"bilibili","input":"影视飓风"}
```
- `platform`：`bilibili` 或 `douyin`。
- `input`：昵称、UID 或主页链接；也可用 `name` 字段代替。
- B站会解析到 mid；抖音只有昵称时返回 `best_effort=true`，表示只能按作者名加权搜索，无法保证列出完整作品。
- 成功 → `{"ok":true,"best_effort":false,"creator":{...}}`；解析失败 400，重复添加 409。
- 播主只影响检索顺序和视频位，`main` 分层也不等于事实成立；其内容仍按视频材料核验。

`POST /api/directions/<id>/creators/<creator_id>/toggle` `{"enabled":false}` → `{"ok":true}`

`POST /api/directions/<id>/creators/<creator_id>/delete` `{}` → `{"ok":true}`

启停和删除都限定在 URL 里的方向下；方向不存在返回 404。

---

## 2. 方向线程与轮次

### 2.1 读取方向线程

`GET /api/directions/<id>/thread?limit=12`

`limit` 默认 12，范围 1~60。返回：
```json
{
  "direction": { ...方向对象... },
  "runs": [ ...最近 limit 轮，字段同 latest_run... ],
  "findings": [ ...该方向最多 400 条线索... ],
  "relations": [ ...该方向最多 800 条关系... ],
  "traces": [ ...该方向最多 120 条轨迹... ],
  "creators": [ ...该方向的优先播主... ],
  "leads": [{
    "page_id": 512,
    "title": "……页面标题……",
    "url": "https://…",
    "domain": "example.com",
    "lang": "zh",
    "summary": "……页面摘要，最多 280 字……",
    "is_video": false,
    "fetched_at": "2026-10-26 23:42:00"
  }],
  "now": "2026-10-25 02:00:00"
}
```
- 前端用 `runs[0]` 作为默认展示轮次，用 `findings/relations` 过滤本轮的 `run_id`。
- `leads` 是最近一次有研究运行的方向轮次里、读了但没有抽出任何 claim 的页面摘要，最多 30 条。它们只是线索，不是事实，也不会进入 `findings`；模型判为“与主题无关”的页面会被剔除。
- `creators` 包含已停用的播主，前端按 `enabled` 决定是否展示为停用。
- 方向不存在 → 404。

### 2.2 轨迹

`GET /api/directions/<id>/traces?limit=200` → `{"traces":[{...}]}`

轨迹对象：
```json
{
  "id": 257,
  "direction_id": 1,
  "run_id": 34,
  "finding_id": 0,
  "relation_id": 0,
  "step": "narrative",
  "detail": "叙事由 local 生成",
  "data": {"chars":735,"relations":2},
  "created_at": "2026-10-25 01:43:53"
}
```
常见 `step`：`plan` / `research` / `gate` / `extract` / `findings` / `relation` / `relations` / `relation_model` / `escalate` / `narrative` / `narrative_repair`。

---

## 3. 线索与证据

### 3.1 证据包

`GET /api/findings/<id>` →
```json
{
  "finding": {
    "id": 188,
    "direction_id": 1,
    "text": "……线索陈述……",
    "quote": "……原文引文……",
    "status": "single_source",
    "provenance": "来源明确",
    "confidence": 0.55,
    "entities": ["Windows","KB5124010"],
    "event_date": "2026-09-22",
    "first_seen_at": "2026-10-25 01:43:47",
    "last_seen_at": "2026-10-25 01:43:47",
    "source_count": 1,
    "lane": "main",
    "page_title": "……",
    "page_url": "https://…",
    "domain": "finance.sina.cn",
    "source_tier": 2,
    "source_label": "一般来源",
    "source_first_party": false,
    "first_run_id": 34,
    "last_run_id": 34,
    "research_run_id": 80,
    "is_video": true,
    "video_only": false,
    "text_source_count": 1,
    "video": {
      "platform": "bilibili",
      "url": "https://www.bilibili.com/video/BV1xx411c7mD",
      "author": "……",
      "authority": 3,
      "authority_label": "头部创作者",
      "weight": 8.5,
      "views": 450000,
      "likes": 23000,
      "comment_count": 345,
      "comment_sampled": 12,
      "comment_total": 345,
      "comment_disputed": false,
      "comment_dispute_count": 0,
      "transcript_status": "available",
      "comment_status": "ok",
      "platform_note": "",
      "derivative": false,
      "trust_tier": 2,
      "trust_label": "高信任：大博主/高播放，非二创（待核）",
      "weight_reasons": ["粉丝 120 万", "播放 45 万", "评论 345"]
    }
  },
  "direction": { ...方向对象... },
  "evidence": [{
    "id": 190,
    "quote": "……",
    "url": "https://…",
    "domain": "finance.sina.cn",
    "title": "……",
    "source_tier": 2,
    "source_label": "一般来源",
    "source_first_party": false,
    "run_id": 80,
    "page_published": "2026-10-04 10:49:14",
    "page_author": "TechWeb",
    "page_excerpt": "……正文节选，最多 1200 字……",
    "is_video": true,
    "video": {
      "platform": "douyin",
      "url": "https://www.douyin.com/video/……",
      "author": "……",
      "authority": 2,
      "authority_label": "创作者",
      "followers": 180000,
      "views": 1200000,
      "likes": 76000,
      "comment_count": 4200,
      "favorites": 8000,
      "coins": 0,
      "shares": 900,
      "pub_ts": 1760000000,
      "duration_sec": 186,
      "weight": 10.5,
      "weight_reasons": ["粉丝 18 万", "播放 120 万", "点赞 7.6 万", "评论 4200"],
      "platform_note": "",
      "transcript_status": "platform_ai",
      "transcript_source": "douyin_ai_text",
      "transcript_text": "……平台 AI 文稿，最多 2400 字进入事实抽取……",
      "transcript_note": "平台AI文稿（抖音自动生成，可能有误）",
      "comment_status": "ok",
      "comment_total": 4200,
      "comment_sampled": 20,
      "comment_disputed": true,
      "comment_dispute_count": 3,
      "comment_summary": "评论区有 3 条质疑/纠错说法，只说明观众存在分歧。",
      "derivative": false,
      "trust_tier": 2,
      "trust_label": "高信任：大博主/高播放，非二创（待核）",
      "comments": [
        {"author": "……", "text": "……", "likes": 123, "replies": 4,
         "is_up": false, "pinned": false, "ctime": 1760000000,
         "kind": "dispute", "kind_label": "质疑/纠错",
         "truth_note": "提出质疑/纠错（未核实，评论本身不是证据）"}
      ]
    }
  }],
  "relations": [{
    "id": 103,
    "from_finding_id": 188,
    "to_finding_id": 187,
    "type": "因果",
    "provenance": "潜窃推断",
    "confidence": 0.6,
    "summary": "……关系说明……",
    "run_id": 34,
    "created_at": "2026-10-25 01:43:49",
    "evidence_count": 2,
    "other": { ...另一端的线索对象... },
    "evidence": [{"quote":"……","note":"……","url":"https://…"}]
  }],
  "timeline": [
    {"date":"2026-09-22","kind":"event","text":"来源提到的事件日期"},
    {"date":"2026-10-25","kind":"first_seen","text":"潜窃第一次记录这条线索"},
    {"date":"2026-10-25","kind":"research","text":"一次探索运行"}
  ],
  "traces": [ ...这条线索相关的计算轨迹，最多 80 条... ],
  "explain_history": [{"role":"user","content":"……","ts":"……"}]
}
```
- `status`：`single_source`（仅一家来源）或 `corroborated`（多源印证）。纯视频线索即使来自多个视频域名，也会在接口层降为 `single_source`。
- `provenance`：`来源明确` / `来源引用` / `潜窃推断` / `用户指定`；视频线索另有 `视频说法（待核）`、`视频说法（多视频，未获文本印证）`、`视频说法（多源印证）`。
- `lane`：`main`（主轴：优先播主视频、本轮事件条目、角度原文、官网/权威来源）或 `side`（旁线补充）。它只影响展示分层，不改变事实状态；旧线索后来被主轴来源印证时会在下一轮升级为 `main`。
- `source_tier` 按当前方向/事件的主题分级，不是全站固定等级：官网只有在本主题点名该品牌时才是 5（一手）；综合媒体、政府/高校站在游戏等单一领域主题里降为 2（辅助），领域专业媒体也只在对应领域里保持 3。
- 视频页按完整 URL 分级，B站 `/video/`、抖音 `/video/` `/shipin/` `/note/`、b23.tv 标为“视频平台”（tier 1，辅助）；B站专栏 `/read/` 仍按社区来源。
- **纯视频不能构成多源印证**：`is_video` 表示主页面是视频；`video_only=true` 表示这条线索的独立证据里没有任何非视频域名。此时接口把 `status` 降为 `single_source`、`confidence` 封顶 0.55，并把 `provenance` 改成“视频说法（待核）”。有文本来源与视频交叉时 `text_source_count>0`，文案才可能出现“多源印证（含视频说法）”。
- `video` 摘要在列表/关系里只含统计与状态；证据包里的 `video` 是完整对象，额外含 `description/transcript_text/comments` 等。**数字指标是 `comment_count`；`comments` 是评论数组**。
- `comment_status`：`ok` / `empty` / `blocked` / `not_attempted`。`transcript_status`：`available`（B站公开字幕）/ `platform_ai`（抖音 AI 文稿或章节）/ `login_required` / `none` / `not_attempted`。
- 评论只作旁证：不增加 `source_count`，不参与多源印证，也不会把评论观点写成结论；`comment_disputed` 只是根据质疑/纠错措辞和点赞数的提醒。
- 视频处理只读公开页面，不下载视频/音频，不做本地语音识别。搜索和普通网页始终匿名，登录态只可能用于视频详情页，而且必须先在本机打开全局开关；B站匿名读不到字幕时才尝试登录态，抖音登录默认关闭。B站字幕经常需要登录，此时如实标 `login_required`；抖音网页搜索同样要求登录，程序改走移动端公开搜索入口（`so.douyin.com`）发现视频，再用系统 Edge 渲染具体页面，读取页面自身返回的详情、评论和 AI 文稿。该入口的索引覆盖有限，搜不到相关视频属正常；抖音服务条款限制自动化收集，默认只取少量页面，使用者需自行判断风险。
- 线索不存在 → 404。

### 3.2 追问历史

`GET /api/findings/<id>/explain/history` →
`{"messages":[{"role":"user|assistant","content":"...","ts":"..."}]}`（最多 60 条）

### 3.3 追问（SSE）

`POST /api/findings/<id>/explain`
```json
{
  "question": "这个说法只有一家来源吗？最近有没有新消息？",
  "mode": "auto",
  "allow_video_login": false
}
```
- `question` 省略时使用默认问题，最长截到 2000 字节。
- `mode`：`auto`（默认）/ `evidence` / `research`，未知值按 `auto`。
  - `auto` 按措辞判断：出现“证据 / 依据 / 原文 / 怎么来的 / 可信吗”等，走 `evidence`；出现“最新 / 新消息 / 进展 / 公测 / 价格 / 发售 / 后续”等，或问题较长，走 `research`。证据类措辞优先。
  - `evidence`：只读已有证据包，不发起检索。
  - `research`：重新拉起一轮追问式探索。
- `allow_video_login`：本轮是否允许使用视频登录态，默认 `false`。只有全局登录开关已打开时才可能生效；问题里明确说“可以用登录 / 用我的账号”也会被视为许可；出现“不要登录 / 匿名 / 不要用账号”等否定说法时一律关闭。登录只用于视频详情页，搜索本身始终匿名。

**evidence 模式**
```text
data: {"delta":"先给结论……"}
data: {"delta":"……"}
data: {"done":true}
```
服务端把证据包（最多 26000 字节）和最近 12 条历史消息交给模型，回答流式返回。

**research 模式**
```text
data: {"log":"追问：「……」"}
data: {"log":"本地近 14 天：相关条目 120，未读且与问题对得上 4 条"}
data: {"log":"拆题（local）：4 个子问题"}
data: {"delta":"## 直接回答……"}
data: {"done":true,"mode":"research","result":{...}}
```
`result` 主要字段：
```json
{
  "direction_run_id": 113,
  "research_run_id": 146,
  "new_count": 2,
  "reinforced_count": 1,
  "new_findings": [{"id":301,"text":"……","provenance":"来源明确","domain":"……","page_url":"……"}],
  "reinforced": [ ... ],
  "login_allowed": false,
  "login_used": false,
  "stats": { "planner":"local", "subquestions":[...], "no_new":false, "seconds":42.3 },
  "plan": { "planner":"local", "subquestions":[{"q":"检索词","kind":"official","why":"…"}], "queries":[...] }
}
```
- 拆题：本地模型优先；校验不过重试一次，再升级云端，最后退回规则模板。校验会拒绝原问题复述、问句、`site:`、编造的数字/实体，以及和问题完全无关的检索词。
- 检索：只执行子问题，不把原始问题原样送进搜索；跳过本方向已经读过的 URL；先扫本地近 14 天未读信息源，再走公开搜索。检索/抓取/抽事实仍由研究层完成。
- 回答：区分“本轮新增”和“旧线索变化”，视频说法 / 评论观点会单独标注；新增线索和关系会写入该方向。
- 没有读到新页面或没有新增线索不是错误：仍返回正常回答和 `new_count=0`，并明确写“没查到”。
- 本轮有其它方向探索在跑时，`research` 会在流里返回 `{"error":"已有方向探索在运行"}`。
- 规则兜底回答没有流式增量时，服务端会把完整回答作为一条 `delta` 补发。

**通用**
- 追问记录（只含问题与回答正文）会入库；进度日志、拆题计划和 meta 不写入历史。
- 出错：`data: {"error":"..."}`，流随后结束（不保证有 `done`）。
- 没有可用模型 → HTTP 500 `{"error":"没有可用模型（本地模型未启用，云端未配置或额度已用尽）"}`。
- 线索不存在 → 404。
- 前端可以随时断开；断开会取消本轮检索或回答。

---

## 4. 手机简讯（飞书）

这些接口只用于本机控制台。服务虽然可能监听 `0.0.0.0:8788`，但推送设置只接受：

- `remote_addr` 是 `127.0.0.1` / `::1` / IPv4-mapped 回环；
- `Host` 头是 `127.0.0.1`、`localhost` 或 `[::1]`（带端口也行）；
- 修改类请求还必须带 `X-QianQie: 1`。

否则返回 403。这样局域网设备、跨站表单和 DNS rebinding 页面都不能改 Webhook。完整 Webhook 和加签密钥**永远不会**出现在响应、日志或错误信息里。

### 4.1 读取设置与状态

`GET /api/push` →
```json
{
  "push": {
    "enabled": false,
    "configured": false,
    "webhook_hint": "",
    "sign_secret_set": false,
    "min_new_findings": 1,
    "max_per_day": 20,
    "last_ok": false,
    "last_at": "",
    "last_kind": "",
    "last_error": "",
    "sent_today": 0,
    "queued": 0
  }
}
```
- `webhook_hint` 只含服务商和末尾 6 位；未配置时为空。
- `last_kind`：`run`（一轮探索）或 `test`（测试推送）。
- `sent_today` 是当天成功推送轮数；`queued` 是后台等待发送的条数。
- 非本机访问 → 403。

### 4.2 保存设置

`POST /api/push/config`，请求头加 `X-QianQie: 1`：
```json
{
  "enabled": true,
  "webhook_url": "https://open.feishu.cn/open-apis/bot/v2/hook/<token>",
  "sign_secret": "<可选>",
  "min_new_findings": 1,
  "max_per_day": 20,
  "clear_secret": false,
  "clear_webhook": false
}
```
字段都可省略：

- 省略或传空字符串 `webhook_url` / `sign_secret` 表示**保持原值**；要清除加签密钥传 `clear_secret:true`；要清除 Webhook 传 `clear_webhook:true`（同时停用）。
- `min_new_findings` 限幅 0~50，`max_per_day` 限幅 0~200；0 分别表示每轮都推、不限制。
- Webhook 只接受 `https://open.feishu.cn/open-apis/bot/v2/hook/<token>` 或 `https://open.larksuite.com/...`，token 只允许字母、数字、`-`、`_`。
- 保存时读取现有 `data/config.json`，只替换 `push` 段，其他段和未知字段保持原值；先写临时文件，再用 `MoveFileExW` 原子替换。文件不是合法 JSON 时拒绝写入，不覆盖原文件。
- → `{"ok":true,"push":{...同 4.1...}}`；校验失败或写入失败 → 400 `{"error":"..."}`。
- 设置保存后立即生效，不需要重启；后台推送使用独立线程和配置快照。

### 4.3 发送测试

`POST /api/push/test`，请求头加 `X-QianQie: 1`，请求体可为 `{}`。

- 同步发送一条测试卡片，不占每日上限，也不写入方向数据。
- 成功 → `{"ok":true,"push":{...}}`。
- 未配置 Webhook、飞书拒绝或网络失败 → 502 `{"error":"...","push":{...}}`；错误信息会隐藏 Webhook 和密钥。

### 4.4 什么时候会自动推送

只在一轮方向探索**成功结束**后触发，手动、定时、命令行都算；失败或取消的轮次不推。以下条件同时满足才入队：

- `push.enabled=true` 且已配置 Webhook；
- 本轮 `new_findings >= min_new_findings`；
- 当天成功推送轮数未达到 `max_per_day`（0 = 不限）；
- 同一个方向轮次 id 没有推送过（进程内去重）。

推送是异步的，网络请求不阻塞探索；失败重试一次，仍失败只记状态和日志。卡片只放摘要，不含完整叙事。

### 4.5 config.json 中的 push 段

```json
"push": {
  "enabled": false,
  "webhook_url": "",
  "sign_secret": "",
  "min_new_findings": 1,
  "max_per_day": 20,
  "timeout_seconds": 12
}
```
`timeout_seconds` 限幅 5~60。推荐用界面保存，不要手工改包含真实凭据的文件；`data/config.json` 已在 `.gitignore` 中。

---

## 5. 旧资讯/研究接口（保留，不在新研究台界面展示）

这些接口仍保留给旧原生界面、命令行和兼容脚本。新前端不调用。

| 方法 | 路径 | 作用 |
|---|---|---|
| GET | `/api/overview` | 旧资讯总览、统计、任务状态、偏好标签 |
| GET | `/api/briefs?category=&query=&sort=time\|reco&range=all\|today\|week&limit=50&offset=0` | 简讯列表 |
| GET | `/api/briefs/<id>` | 简讯详情 |
| POST | `/api/briefs/<id>/detail` | 生成/读取通俗详解 |
| POST | `/api/briefs/<id>/read` | 标记已读 |
| POST | `/api/briefs/<id>/star` | 收藏/取消收藏 |
| POST | `/api/events` | 阅读/点击/搜索等行为事件 |
| GET | `/api/profile` | 偏好画像 |
| POST | `/api/refresh` | 启动一轮旧资讯采集 |
| GET | `/api/status` | 采集任务状态 |
| GET | `/api/digest/latest` | 最新每日汇总 |
| POST | `/api/digest/generate` | 生成每日汇总 |
| GET | `/api/archive/days` | 归档日期列表 |
| GET | `/api/archive/day?date=` | 某天归档 |
| POST | `/api/archive/run` | 立即归档旧内容 |
| POST | `/api/chat` | 旧对话/自主研究（SSE） |
| GET | `/api/chat/history?limit=40&brief_id=` | 旧对话历史；`brief_id` 省略/-1 为全局线程 |
| GET | `/api/research/runs?limit=30` | 独立研究运行列表 |
| GET | `/api/research/run?id=` 或 `?path=` | 读取独立研究 Markdown |
| GET | `/api/sources` | 旧信息源列表 |
| POST | `/api/sources` | 新增信息源（拒绝回环地址） |
| POST | `/api/sources/<id>/toggle` | 启用/停用信息源 |

旧对话 SSE 的 `log`/`delta`/`error`/`done` 形状与 v1 相同；`POST /api/chat` 的 `brief_id` 可省略。旧资讯分类枚举仍为：
`AI·大模型` / `芯片·硬件` / `软件·开发` / `网络安全` / `科学前沿` / `互联网·公司` / `政策·产业` / `其他`。

---

## 6. 静态资源

`GET /` → `web/index.html`
`GET /<单段文件名>` → `web/<文件名>`（例如 `/app.js`、`/style.css`、`/Saira.ttf`、`/favicon.svg`）

静态路由只接受单段文件名，不接受子目录。字体 `Saira.ttf` 因此放在 `web/` 根目录；字体许可证见 `web/OFL.txt`。

## 写接口访问边界

所有 `/api/` 下非 GET/HEAD 请求均要求回环来源、本机 Host 和 `X-QianQie: 1`，不满足时返回 403。局域网访问仅可读取；普通 POST 与 SSE POST 使用相同规则。
