#requires -Version 5.1
$ErrorActionPreference = 'Stop'
$infraDir = $PSScriptRoot

function Say([string]$Message) {
    Write-Host ([regex]::Unescape($Message))
}

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    Say '\u672a\u627e\u5230 docker\u3002\u8bf7\u5b89\u88c5\u5e76\u542f\u52a8 Docker Desktop\uff0c\u6216\u914d\u7f6e WSL2 Docker Engine \u548c Compose \u63d2\u4ef6\u3002'
    exit 1
}
try {
    Push-Location -LiteralPath $infraDir
    try {
        & docker compose -f "$infraDir\docker-compose.yml" down
        $composeExit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($composeExit -ne 0) {
        Say '\u505c\u6b62\u5931\u8d25\uff0c\u8bf7\u68c0\u67e5 Docker \u5f15\u64ce\u548c Compose \u63d2\u4ef6\u3002'
        exit 1
    }
    Say 'QianQie \u57fa\u7840\u8bbe\u65bd\u5df2\u505c\u6b62\u5e76\u79fb\u9664\u5bb9\u5668\u53ca\u7f51\u7edc\uff1b\u672c\u5730\u914d\u7f6e\u4fdd\u7559\u3002'
} catch {
    Say '\u505c\u6b62\u5931\u8d25\uff1a'
    Write-Host $_.Exception.Message
    exit 1
}
