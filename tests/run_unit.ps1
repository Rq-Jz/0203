# run_unit.ps1 — 编译并运行不依赖网络、模型和服务的单元测试
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root

function Find-Tool([string]$name, [string]$envName) {
    if ($envName) {
        $value = [Environment]::GetEnvironmentVariable($envName)
        if ($value) { return $value }
    }
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

$gxx = Find-Tool 'g++' 'QIANQIE_GXX'
if (-not $gxx -or -not (Test-Path -LiteralPath $gxx)) {
    throw '找不到 g++。请安装 MinGW-w64，把 g++.exe 加入 PATH，或设置环境变量 QIANQIE_GXX 指向它。'
}
$gcc = Join-Path (Split-Path -Parent $gxx) 'gcc.exe'
if (-not (Test-Path -LiteralPath $gcc)) { $gcc = Find-Tool 'gcc' $null }
if (-not $gcc) {
    throw '找不到 gcc。它通常和 g++ 在同一个 MinGW-w64 目录里。'
}

New-Item -ItemType Directory -Force -Path 'build/unit-tests' | Out-Null

# sqlite 是 C 文件，必须用 gcc 编译；用 g++ 会按 C++ 解析并报错。
$sqliteObj = 'build/unit-tests/sqlite3.o'
if (-not (Test-Path -LiteralPath $sqliteObj) -or
    (Get-Item 'third_party/sqlite/sqlite3.c').LastWriteTime -gt (Get-Item $sqliteObj).LastWriteTime) {
    Write-Host '[cc ] sqlite3.c'
    & $gcc -std=gnu17 -O2 -w -c third_party/sqlite/sqlite3.c -o $sqliteObj
    if ($LASTEXITCODE -ne 0) { throw 'sqlite3.c 编译失败' }
}

function Invoke-Test([string]$name, [string[]]$sources, [string[]]$libs = @()) {
    Write-Host "[c++ ] $name"
    $exe = "build/unit-tests/$name.exe"
    & $gxx -std=c++17 -O2 -static -D_WIN32_WINNT=0x0A00 -I third_party -I third_party/sqlite @sources -o $exe @libs
    if ($LASTEXITCODE -ne 0) { throw "$name 编译失败" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "$name 有失败用例" }
}

Invoke-Test 'followup_intent_test' @(
    'tests/followup_intent_test.cpp',
    'src/followup_intent.cpp'
)

Invoke-Test 'source_policy_test' @(
    'tests/source_policy_test.cpp',
    'src/source_policy.cpp',
    'src/util.cpp'
) @('-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'video_source_test' @(
    'tests/video_source_test.cpp',
    'src/video_source.cpp',
    'src/util.cpp',
    'src/http_client.cpp',
    'src/browser.cpp',
    'src/store.cpp',
    'src/source_policy.cpp',
    'src/semantic.cpp',
    $sqliteObj
) @('-lwinhttp', '-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'llm_usage_test' @(
    'tests/llm_usage_test.cpp',
    'src/llm.cpp',
    'src/util.cpp'
) @('-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'logic_regression_test' @(
    'tests/logic_regression_test.cpp',
    'src/model_router.cpp',
    'src/video_source.cpp',
    'src/util.cpp',
    'src/http_client.cpp',
    'src/browser.cpp',
    'src/store.cpp',
    'src/source_policy.cpp',
    'src/semantic.cpp',
    $sqliteObj
) @('-lwinhttp', '-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'search_quality_test' @(
    'tests/search_quality_test.cpp',
    'src/direction.cpp',
    'src/research.cpp',
    'src/infra_client.cpp',
    'src/content_filter.cpp',
    'src/notify.cpp',
    'src/config.cpp',
    'src/model_router.cpp',
    'src/llm.cpp',
    'src/video_source.cpp',
    'src/util.cpp',
    'src/http_client.cpp',
    'src/browser.cpp',
    'src/store.cpp',
    'src/source_policy.cpp',
    'src/semantic.cpp',
    $sqliteObj
) @('-lwinhttp', '-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'infra_client_test' @(
    'tests/infra_client_test.cpp',
    'src/infra_client.cpp',
    'src/http_client.cpp',
    'src/config.cpp',
    'src/util.cpp'
) @('-lwinhttp', '-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Invoke-Test 'content_filter_test' @(
    'tests/content_filter_test.cpp',
    'src/content_filter.cpp',
    'src/source_policy.cpp',
    'src/util.cpp'
) @('-lws2_32', '-lbcrypt', '-lole32', '-lshell32')

Write-Host '全部单元测试通过'
