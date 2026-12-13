# 测试

## 单元测试（不联网、不调用模型）

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tests/run_unit.ps1
```

脚本会自己找 `g++`（也认 `QIANQIE_GXX`），用 `gcc` 编译 SQLite，然后运行三个测试：

| 测试 | 覆盖内容 |
|---|---|
| `followup_intent_test.cpp` | 追问模式识别、匿名/登录策略 |
| `source_policy_test.cpp` | 域名归一化、来源分级、查询构造 |
| `video_source_test.cpp` | B站/抖音解析、评论分类、信任档、文稿与登录态 |

## 端到端测试（需要服务已启动）

```powershell
# 另开一个窗口
bin\qianqie.exe serve

powershell -NoProfile -ExecutionPolicy Bypass -File tests/e2e.ps1
```

针对 `http://127.0.0.1:8788` 检查主要接口和页面；会创建一个临时方向，结束时删除。

## 浏览器冒烟测试（需要先 `npm install` 和服务已启动）

在 `tools/browser/` 下运行：

| 脚本 | 检查内容 | 备注 |
|---|---|---|
| `ui_smoke.js` | 研究台主要交互 | 不调用模型 |
| `ui_layers_smoke.js` | 分层摘要、缺口、视频说法标签 | 依赖已有方向数据 |
| `push_ui_smoke.js` | 推送设置界面 | 不实际发送 |
| `ask_ui_smoke.js` | 追问界面全流程 | **会发起真实追问，可能产生云端费用** |

## 手工诊断工具

- `fetcht.cpp`：抓取几个 RSS 源，打印状态码、响应头字节和解析结果。需要手动编译，依赖 `src/feed.cpp`、`src/http_client.cpp`、`src/util.cpp`。
- `probe_sources.ps1`：批量探测候选新闻源的连通性。

## 逻辑回归测试

`logic_regression_test.cpp` 使用临时 SQLite 数据库与假模型传输，覆盖写接口来源校验、证据写入/方向删除失败回滚、跨连接额度预留、并发额度、空响应记账及缺失 usage。不会联网或调用真实模型。已加入 `run_unit.ps1`；测试程序静态链接运行库。

`llm_usage_test.cpp` 以假 HTTP 传输验证空回答用量、输出上限和流式完整/缺失/非法 usage，不请求任何模型服务。
