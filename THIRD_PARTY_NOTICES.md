# 第三方组件与许可

本项目在 `third_party/` 中随源码分发以下组件。各组件版权归原作者所有，使用时遵循各自许可证。

| 组件 | 版本 | 许可证 | 版权 |
|---|---|---|---|
| Dear ImGui | 1.93.0 WIP | MIT | Copyright (c) 2014-2026 Omar Cornut |
| nlohmann/json | 3.11.3 | MIT | Copyright (c) 2013-2023 Niels Lohmann |
| cpp-httplib | 0.60.0 | MIT | Copyright (c) 2026 Yuji Hirose |
| pugixml | 1.14 | MIT | Copyright (c) 2006-2023 Arseny Kapoulkine |
| qrcodegen | — | MIT | Copyright (c) Project Nayuki |
| SQLite | 3.46.0 | Public Domain | SQLite authors |
| Saira（字体） | — | SIL OFL 1.1 | Copyright 2020 The Saira Project Authors |

- Dear ImGui: <https://github.com/ocornut/imgui>
- nlohmann/json: <https://github.com/nlohmann/json>
- cpp-httplib: <https://github.com/yhirose/cpp-httplib>
- pugixml: <https://pugixml.org/>
- qrcodegen: <https://github.com/nayuki/QR-Code-generator>
- SQLite: <https://www.sqlite.org/>
- Saira: <https://github.com/Omnibus-Type/Saira>

Saira 的完整 SIL Open Font License 1.1 文本见 [`web/OFL.txt`](web/OFL.txt)。

`tools/browser/` 通过 npm 安装运行时依赖，不随仓库分发：

| 依赖 | 许可证 |
|---|---|
| `@mozilla/readability` | Apache-2.0 |
| `playwright-core` | Apache-2.0 |

这些依赖的许可证文本会在 `npm install` 后出现在 `tools/browser/node_modules/` 中。

## MIT License（适用于上表中的 MIT 组件）

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
