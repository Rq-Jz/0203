# QianQie 本地基础设施（Workstream 1A）

SearXNG、RSSHub、Crawl4AI 共用 `qianqie-infra` 桥接网络，宿主机端口仅绑定 `127.0.0.1`。面向中国大陆直连，不配置海外代理。SearXNG 容器内部监听 `0.0.0.0`，不代表宿主机对外开放。

## 1. 安装和镜像加速

Windows 管理员终端运行 `wsl --install`，按提示重启；安装并启动 [Docker Desktop](https://docs.docker.com/desktop/setup/install/windows-install/)，启用 WSL 2 后端和 Linux 容器。确认 `docker info`、`docker compose version` 成功。也可使用 WSL2 Docker Engine，但运行脚本的 PowerShell 必须能通过 Docker CLI 连接该引擎，并具备 Compose 插件。

在 Docker Desktop → Settings → Docker Engine 中，将以下字段合并到现有 JSON，然后 Apply & Restart。把示例地址换成你所在网络可用、可信的国内镜像加速地址（例如云厂商为账号提供的专属地址）；不要原样复制占位域名。

```json
{
  "registry-mirrors": ["https://YOUR-MIRROR.example.com"]
}
```

`registry-mirrors` 用于 Docker Hub 镜像加速，具体可用性及访问权限由镜像服务商决定，见 [Docker 镜像说明](https://docs.docker.com/docker-hub/image-library/mirror/)。若使用需要镜像前缀的仓库，在 `infra/.env` 写入完整镜像名，替换下面的占位地址；脚本会从 `infra/` 加载它：

```dotenv
SEARXNG_IMAGE=YOUR-REGISTRY.example.com/searxng/searxng:latest
RSSHUB_IMAGE=YOUR-REGISTRY.example.com/diygod/rsshub:latest
CRAWL4AI_IMAGE=YOUR-REGISTRY.example.com/unclecode/crawl4ai:latest
CRAWL4AI_API_TOKEN=
```

无需覆盖时不创建 `.env` 即可。设置 Crawl4AI token 后，应用调用方也需配置相同 token。默认使用 `latest`，更新后应复查兼容性；稳定运行可通过上述变量固定已验证的标签或 digest。

Crawl4AI 0.9.6+ 的 socket 安全保护要求设置非空 `CRAWL4AI_API_TOKEN`，才能绑定容器内的 `0.0.0.0:11235`，供宿主机回环端口转发访问；Compose 显式设置 `GUNICORN_BIND: "0.0.0.0:11235"`，宿主机仍仅开放 `127.0.0.1:11235`。`start.ps1` 优先使用环境变量，其次读取 `infra/.env` 中的 token；均为空时自动生成 64 位小写十六进制 token 并保存到 `infra/.env`。若 `data/config.json` 已存在，且 `crawler.crawl4ai_url` 使用本地 `127.0.0.1:11235` 或 `localhost:11235` 端点（支持 HTTP/HTTPS 和路径），脚本仅在 token 不同时同步 `crawler.crawl4ai_token`，不更改其他设置，也不输出 token。

## 2. 启动和停止

在项目根目录的 Windows PowerShell 5.1 中执行：

```powershell
.\infra\start.ps1
.\infra\stop.ps1
```

若执行策略阻止本地脚本，可仅对本次进程运行 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\infra\start.ps1`。脚本以 Unicode 转义保存中文提示，保证 UTF-8 无 BOM 文件在 PowerShell 5.1 的不同系统代码页下正常显示。

首次启动仅在密钥仍为占位值时生成随机 32 字节（64 位十六进制）SearXNG 密钥。拉取镜像和创建容器完成后，脚本最多检查约 30 秒，输出 `UP` 或 `starting`；后者也可能是启动异常，不代表服务一定会恢复。查看日志：

```powershell
docker compose -f .\infra\docker-compose.yml logs --tail 100
```

| 服务 | 本机地址 | 检查路径 |
| --- | --- | --- |
| SearXNG | http://127.0.0.1:8888/ | `/search?q=test&format=json` |
| RSSHub | http://127.0.0.1:1200/ | `/` |
| Crawl4AI | http://127.0.0.1:11235/ | `/health` |

SearXNG 只启用指定的七个引擎，关闭自动补全、限流和图片代理，开放 JSON 查询；引擎配置遵循 [SearXNG 配置文档](https://docs.searxng.org/admin/settings/settings_engines.html)。HTTP 200 只代表接口响应，不保证每个上游均返回结果；验证码、风控和路由变更仍可能影响直连。

## 3. QianQie 接入状态

应用侧接入完成后的预期行为：QianQie 根据 `data/config.json` 中配置的上述本机端点自动探测可用服务，优先使用 SearXNG 搜索和 Crawl4AI 抓取；容器停止或不可用时自动回退到 Playwright。

**当前工作区尚未实现这些端点配置和自动回退逻辑。** 本工作流仅交付基础设施，不修改 `data/config.json` 或应用代码；后续应用工作流需实现并验证该行为，以其配置字段为准。RSSHub 订阅通过来源 URL 接入，停止 RSSHub 后这些订阅不可访问，不能假定会自动还原为原网页抓取。

## 4. 导入国内 RSSHub 来源

将 `infra/rsshub_sources.cn.json` 中需要的对象合并到 `data/sources.json` 的 JSON 数组，保留已有来源并避免重复；也可在 QianQie UI 中逐条添加名称、URL、分类及官方标记。RSSHub 来源作为普通 RSS 订阅使用，不沿用旧网页源的 `fetch: browser` 或 `extract: ai` 设置。确认新来源正常后，可停用对应的旧浏览器抓取来源。

提供四个米游社公告/资讯来源、36氪快讯、机核新闻，以及默认禁用的 B站动态模板。将 `<UP主UID>` 替换成真实数字 UID 并确认能返回 RSS 后再启用。上游可能需要额外 Cookie 或出现风控，应先打开具体订阅 URL 验证；RSSHub 首页返回 200 不代表全部路由正常。
