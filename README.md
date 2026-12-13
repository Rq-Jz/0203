# 潜窃 · 自主研究台

**QianQie Research Console** — 给长期关注的方向建一张会自己往下查、并且每条结论都能回到原文的研究台。

它不是一个“每天把新闻摘要一遍”的机器人。方向、轮次、线索、关系、追问记录都存在本地 SQLite 里；下一轮会在上一轮的基础上补强、去重、找后续，而不是从零开始重新总结。

![研究台与视频证据](docs/screenshots/console-demo.png)

*界面截图使用示例数据；真实方向名、评论者和研究内容已隐去。*

## 它和“给 AI 一句话 + 定时任务”的区别

一句话加定时任务能解决“每天给我一段摘要”。这个项目解决的是另外几件事：

- **有记忆**：同一方向跨轮次积累线索；已经读过的 URL 不重复读，旧线索会被补强，而不是被新摘要覆盖。
- **有证据**：每条事实都绑定原文引文和 URL；没有引文支撑的段落会被删掉或退回重写。
- **有分层**：多源印证 / 单一来源 / 视频说法 / 观点 / 未核实线索分开显示；缺口会明确写出来，不硬凑结论。
- **有信任策略**：官网与一手来源优先；大博主、高播放的非二创视频作为高信任视频材料；普通视频低一档；二创只作线索；评论永远不算事实。
- **有边界**：时间窗口按问题需要决定；视频配额、页面配额、查询配额、云端额度都可控；本地模型优先，云端只在低置信度或追问时升级。
- **可审计**：点开任意一条线索，能看到当时的检索词、读过的页面、抽取和校验轨迹，以及追问历史。

如果只需要“每天扫一眼新闻”，用一句 prompt 加 cron 更省事。这个项目适合那些**要反复看、要能核对、要积累几个月**的方向。

## 功能

- **长期方向**：每个方向有自己的关注意图、检查频率、优先播主和检索深度（标准 / 深度）。
- **自主探索**：本地事件聚类选题 → 生成中英文查询 → 读网页/视频 → 相关性、时效与内容质量门控（`content_filter`） → 抽事实 → 交叉核对 → 找关系 → 写带 `[F编号]` 的叙事。
- **证据台**：原文引文、来源分级、时间链、关系、计算轨迹、追问记录。
- **流程视图**：把一轮探索画成可拖动、可缩放的路径图；点开节点看二级动作、查询、来源和轨迹。编排模式可以改位置、名称、注记、连线和移除项；这些改动目前只存在本机浏览器，不改变运行时检索策略。
- **视频来源**：B站与抖音作为正式材料参与检索；读取标题、简介、作者、播放/点赞/评论、平台文稿或字幕（有公开字幕时）。不下载视频或音频，不做本地语音识别。
- **评论引用**：每条评论单独成引用，标注玩梗 / 情绪 / 提问 / 质疑·纠错 / 事实性说法 / 观众说法；玩梗和情绪明确标“非事实”，其余标“未核实”，评论不计入来源数。
- **追问**：三档方式（智能 / 只查证据 / 必须查新）；查新时先把问题拆成 3–5 个子问题，跳过已读 URL，再检索新页面。默认匿名，登录态只对单次追问临时生效。
- **关系脉络**：同事件、后续进展、因果、说法冲突、同实体、来源引用；置信度只作排序参考。
- **手机简讯**：通过飞书群机器人推送每轮探索摘要；Webhook 只写不读，设置接口只接受本机回环地址。
- **本地优先**：Ollama 承担选题、抽取、关系初判、叙事；DeepSeek 只在追问回答和本地校验不通过时升级调用，带每日 token 上限。
- **本地搜索与抓取基础设施（可选）**：`infra/` 提供 Docker Compose 拉起本机回环版 SearXNG、RSSHub 与 Crawl4AI；开启后优先用于搜索与正文提取，不可用时自动回退本机 Edge/Playwright。

## 大致架构

```text
web/ (原生 HTML/CSS/JS：研究台 index.html、流程视图 flow.html、移动端 m.html)
        │  HTTP + SSE
        ▼
src/server.cpp (+ request_policy.h 本机回环写校验) ── SQLite (data/qianqie.db)
        │                                             方向 / 轮次 / 线索 / 关系 / 证据 / 追问
        ├── src/direction.cpp / research.cpp          方向调度、检索、抽取、核对、叙事
        ├── src/content_filter.cpp                    相关性、时效与内容质量门控
        ├── src/source_policy.cpp                     来源分级与查询构造
        ├── src/video_source.cpp                      B站 / 抖音解析、评论分类、信任档
        ├── src/model_router.cpp                      本地 / 云端任务路由与事务额度
        ├── src/infra_client.cpp                      可选对接本机 SearXNG / Crawl4AI / RSSHub
        └── src/notify.cpp                            飞书推送
                    │
                    ├── Ollama (OpenAI 兼容 /v1)
                    ├── DeepSeek (可选)
                    ├── infra/ (SearXNG / Crawl4AI / RSSHub，可选)
                    └── tools/browser/ (Node + playwright-core + 本机 Edge)
```

后端是 C++17 静态程序，前端没有框架、没有构建步骤、不引用 CDN。搜索和页面渲染通过本机 Edge 完成；`playwright-core` 只负责驱动，不额外下载 Chromium。

## 运行要求

- Windows 10 / 11
- PowerShell 5.1+
- MinGW-w64 `g++`（支持 C++17，且在 `PATH` 中）
- Node.js 18+
- Microsoft Edge（使用系统已安装的 Edge）
- [Ollama](https://ollama.com/)：默认使用 `qwen2.5:7b-instruct`，向量去重使用 `bge-m3`
- 可选：DeepSeek API Key（云端追问 / 低置信度升级）
- 可选：Docker Desktop / WSL2 Docker Engine（用于 `infra/` 本地搜索与抓取服务）

## 快速开始

```powershell
git clone https://github.com/Rq-Jz/0203.git
cd 0203

# 1. 本地模型
ollama pull qwen2.5:7b-instruct
ollama pull bge-m3

# 2. 浏览器小工依赖
cd tools\browser
npm install
cd ..\..

# 3. 配置（不会提交到 git）
Copy-Item data\config.example.json data\config.json
# 需要云端时再填 llm.api_key；默认 cloud_enabled=false

# 4. 编译
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1

# 5. 启动
bin\qianqie.exe serve
# 打开 http://127.0.0.1:8788/
```

也可以直接双击 **`启动.bat`**：首次运行会自动编译，然后用 Edge 应用窗口打开研究台；关窗时如果服务是它拉起的，会一并收尾。想用默认浏览器打开，则双击 **`启动-网页版.bat`**。

> `build.ps1` 会创建 `Q:` 盘符映射来规避中文路径传给 MinGW 的编码问题。如果 `Q:` 已被占用，先执行 `subst Q: /D` 再运行。如需同时启用本机 Docker 搜索与抓取服务，可在配置完成后运行 `.\infra\start.ps1`（详见 [`infra/README.md`](infra/README.md)）。

## 配置

`data/config.example.json` 是完整示例；复制为 `data/config.json` 后按需修改。几个关键项：

| 配置 | 说明 |
|---|---|
| `llm.api_key` | DeepSeek Key。只写在本地 `data/config.json`，该文件已被 `.gitignore` 排除 |
| `budget.cloud_enabled` | 示例中为 `false`，只用本地模型；需要云端时改为 `true` |
| `server.host` / `server.port` | 默认 `0.0.0.0:8788`，方便局域网手机打开只读页面；改成 `127.0.0.1` 可只允许本机访问 |
| `browser.login_profile` / `browser.douyin_login` | 视频登录态，默认关闭；登录信息只留在 `data/browser-profile/` |
| `video` | 视频配额、评论开关、缓存时间、最大年龄 |
| `push` | 飞书机器人；Webhook 和加签密钥只写不读 |

云端额度在发送请求前通过 SQLite 事务预记，收到完整 usage 后结算。输入按 UTF-8 字节加消息开销保守估算，单次输出不超过 4096 token 且受每日剩余额度约束；未返回完整 usage 或请求中断时保留预记额度。`on_exhausted=cloud` 仍表示主动允许超过每日额度。

## 隐私与安全

- `data/config.json`、数据库、日志、研究完整报告、Edge 配置、浏览器登录态都在 `.gitignore` 中，不会被提交。
- 默认本地优先。使用云端时，相关证据会发给 DeepSeek；不接受这一点就把 `budget.cloud_enabled` 设为 `false`，并把任务路由保持在 `local`。
- 服务可能监听 `0.0.0.0` 供局域网只读访问；修改推送设置、视频登录态等敏感接口只接受回环地址和本机 Host。不要把 8788 端口直接暴露到公网；远程访问建议用 Tailscale 等私有网络。
- 不下载视频或音频，不做本地语音识别。抖音的服务条款限制自动化收集；登录后读取会进一步增加账号风险，默认关闭，是否使用需自行判断。
- 评论只是观众说法，永远不作为事实依据；视频说法在获得文字/官网交叉印证前保持“待核”。

## 测试

- `powershell -NoProfile -ExecutionPolicy Bypass -File tests/run_unit.ps1`：编译并运行 8 组离线单元测试（追问意图、来源策略、视频解析、LLM 用量、逻辑回归、搜索质量、基础设施客户端、内容过滤），不联网、不调用模型。
- `node --check web/app.js`：前端语法检查。
- `powershell -NoProfile -ExecutionPolicy Bypass -File tests/e2e.ps1`：针对已运行的 `127.0.0.1:8788` 服务做接口与页面冒烟测试；会创建一个临时方向并在结束时删除。
- `tools/browser/` 下的 `ui_smoke.js`、`ui_layers_smoke.js`、`push_ui_smoke.js` 需要已安装依赖并运行服务；`ask_ui_smoke.js` 会发起一次真实追问，可能产生云端费用，默认不要跑。

更多测试说明见 [`tests/README.md`](tests/README.md)。

## 目录

```text
src/                 C++ 后端（研究引擎、方向调度、内容过滤、来源策略、视频解析、模型路由、基础设施客户端、HTTP 服务等）
web/                 研究台前端（原生 HTML/CSS/JS，含研究台 index.html、流程视图 flow.html 与移动端 m.html，本地字体 Saira）
infra/               Docker Compose 本地基础设施（SearXNG、RSSHub、Crawl4AI 与启停脚本）
tools/browser/       搜索与页面渲染小工（Node + playwright-core + 系统 Edge）
tests/               端到端测试、单元测试与手工探针
docs/                API 契约与界面截图
third_party/         sqlite / imgui / nlohmann json / cpp-httplib / pugixml / qrcodegen
data/                本地数据（配置、数据库、日志不提交；sources.json 是默认信息源清单）
```

更多使用说明见 [`说明.md`](说明.md)，前端与接口细节见 [`web/README.md`](web/README.md) 和 [`docs/API契约.md`](docs/API契约.md)。

## 许可证

本项目使用 **Apache License 2.0**：可以自由使用、修改和分发（包括商用），需要保留许可证、版权与归属声明；分发修改后的版本时，要在改动过的文件里注明改动。许可证不提供任何担保。全文见 [`LICENSE`](LICENSE)，归属声明见 [`NOTICE`](NOTICE)。

第三方组件的版权与许可证见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)；Saira 字体的 SIL OFL 1.1 全文见 [`web/OFL.txt`](web/OFL.txt)。
