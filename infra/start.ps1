#requires -Version 5.1
$ErrorActionPreference = 'Stop'
$infraDir = $PSScriptRoot

# Escaped messages keep this BOM-free script readable by Windows PowerShell 5.1
# regardless of the system ANSI code page.
function Say([string]$Message) {
    Write-Host ([regex]::Unescape($Message))
}

function New-RandomToken {
    $bytes = New-Object byte[] 32
    $rng = New-Object System.Security.Cryptography.RNGCryptoServiceProvider
    try {
        $rng.GetBytes($bytes)
    } finally {
        $rng.Dispose()
    }
    return [System.BitConverter]::ToString($bytes).Replace('-', '').ToLowerInvariant()
}

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    Say '\u672a\u627e\u5230 docker\u3002\u8bf7\u5b89\u88c5 Docker Desktop\uff0c\u542f\u7528 WSL2 \u548c Linux \u5bb9\u5668\u5e76\u542f\u52a8\uff1b\u4e5f\u53ef\u5b89\u88c5 WSL2 Docker Engine \u548c Compose \u63d2\u4ef6\uff0c\u5e76\u786e\u4fdd\u5f53\u524d\u7ec8\u7aef\u53ef\u8fd0\u884c docker\u3002'
    exit 1
}
& docker info *> $null
if ($LASTEXITCODE -ne 0) {
    Say 'Docker \u5f15\u64ce\u4e0d\u53ef\u7528\u3002\u8bf7\u542f\u52a8 Docker Desktop \u5e76\u7b49\u5f85\u5f15\u64ce\u5c31\u7eea\uff1b\u4f7f\u7528 WSL2 Docker Engine \u65f6\u8bf7\u542f\u52a8\u670d\u52a1\u5e76\u68c0\u67e5 Docker context\u3002'
    exit 1
}

try {
    $settingsPath = Join-Path $infraDir 'searxng\settings.yml'
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    $settings = [System.IO.File]::ReadAllText($settingsPath, $utf8)
    $pattern = '(?m)^(\s*secret_key\s*:\s*)(["'']?)qianqie-local-change-me-32bytes-secret-key\2([ \t]*(?:#.*)?\r?)$'
    if ([regex]::IsMatch($settings, $pattern)) {
        $secret = New-RandomToken
        $settings = [regex]::Replace($settings, $pattern, ('${1}"' + $secret + '"${3}'))
        [System.IO.File]::WriteAllText($settingsPath, $settings, $utf8)
        Say '\u5df2\u751f\u6210\u672c\u673a SearXNG \u968f\u673a\u5bc6\u94a5\u3002'
    }

    $envPath = Join-Path $infraDir '.env'
    $envText = ''
    if (Test-Path -LiteralPath $envPath) {
        $envText = [System.IO.File]::ReadAllText($envPath, $utf8)
    }
    $tokenPattern = '(?m)^[ \t]*CRAWL4AI_API_TOKEN[ \t]*=([^\r\n]*)'
    $crawlToken = $env:CRAWL4AI_API_TOKEN
    if ([string]::IsNullOrEmpty($crawlToken)) {
        foreach ($tokenMatch in [regex]::Matches($envText, $tokenPattern)) {
            $value = $tokenMatch.Groups[1].Value.Trim()
            if ($value.Length -ge 2 -and
                (($value.StartsWith('"') -and $value.EndsWith('"')) -or
                 ($value.StartsWith("'") -and $value.EndsWith("'")))) {
                $value = $value.Substring(1, $value.Length - 2)
            }
            if (-not [string]::IsNullOrEmpty($value)) {
                $crawlToken = $value
            }
        }
    }
    if ([string]::IsNullOrEmpty($crawlToken)) {
        $crawlToken = New-RandomToken
        $tokenLine = 'CRAWL4AI_API_TOKEN=' + $crawlToken
        if ([regex]::IsMatch($envText, $tokenPattern)) {
            $envText = [regex]::Replace($envText, $tokenPattern, $tokenLine)
        } else {
            $newline = "`r`n"
            if ($envText.Contains("`n") -and -not $envText.Contains("`r`n")) { $newline = "`n" }
            if ($envText.Length -gt 0 -and -not $envText.EndsWith("`n")) { $envText += $newline }
            $envText += $tokenLine + $newline
        }
        [System.IO.File]::WriteAllText($envPath, $envText, $utf8)
        Say '\u5df2\u751f\u6210 Crawl4AI token \u5e76\u4fdd\u5b58\u5230 infra/.env\u3002'
    }
    $env:CRAWL4AI_API_TOKEN = $crawlToken

    $configPath = Join-Path $infraDir '..\data\config.json'
    if (Test-Path -LiteralPath $configPath) {
        try {
            $cfg = [System.IO.File]::ReadAllText($configPath, $utf8) | ConvertFrom-Json
            if ($cfg.crawler -and
                $cfg.crawler.crawl4ai_url -match '^https?://(127\.0\.0\.1|localhost):11235(/.*)?$' -and
                $cfg.crawler.crawl4ai_token -ne $crawlToken) {
                if ($cfg.crawler.PSObject.Properties['crawl4ai_token']) {
                    $cfg.crawler.crawl4ai_token = $crawlToken
                } else {
                    $cfg.crawler | Add-Member -MemberType NoteProperty -Name crawl4ai_token -Value $crawlToken
                }
                $configJson = $cfg | ConvertTo-Json -Depth 10
                [System.IO.File]::WriteAllText($configPath, $configJson, $utf8)
                Say '\u5df2\u540c\u6b65 crawler.crawl4ai_token\u3002'
            }
        } catch {
            # JSON parser errors can include config contents; never echo them.
            throw 'Unable to sync crawler.crawl4ai_token in data/config.json.'
        }
    }

    # Fix .env discovery to infra even when launched from another directory.
    Push-Location -LiteralPath $infraDir
    try {
        & docker compose -f "$infraDir\docker-compose.yml" up -d
        $composeExit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($composeExit -ne 0) {
        Say '\u5bb9\u5668\u542f\u52a8\u5931\u8d25\u3002\u8bf7\u68c0\u67e5 Compose \u63d2\u4ef6\u3001\u955c\u50cf\u52a0\u901f\u914d\u7f6e\u548c\u7aef\u53e3\u5360\u7528\uff1b\u53c2\u89c1 infra/README.md\u3002'
        exit 1
    }
} catch {
    Say '\u542f\u52a8\u5931\u8d25\uff1a'
    Write-Host $_.Exception.Message
    exit 1
}

$services = @(
    [pscustomobject]@{ Name = 'SearXNG'; Url = 'http://127.0.0.1:8888/search?q=test&format=json'; Up = $false },
    [pscustomobject]@{ Name = 'RSSHub'; Url = 'http://127.0.0.1:1200/'; Up = $false },
    [pscustomobject]@{ Name = 'Crawl4AI'; Url = 'http://127.0.0.1:11235/health'; Up = $false }
)
$watch = [System.Diagnostics.Stopwatch]::StartNew()
while ($watch.Elapsed.TotalSeconds -lt 30) {
    foreach ($service in $services) {
        if ($service.Up) { continue }
        # Reserve a full request timeout within the shared 30-second budget.
        if ($watch.Elapsed.TotalSeconds -ge 27) { break }
        try {
            $response = Invoke-WebRequest -Uri $service.Url -UseBasicParsing -TimeoutSec 3
            $service.Up = ($response.StatusCode -eq 200)
        } catch {
            $service.Up = $false
        }
    }
    if (@($services | Where-Object { -not $_.Up }).Count -eq 0) { break }
    if ($watch.Elapsed.TotalSeconds -ge 27) { break }
    Start-Sleep -Milliseconds 500
}
$watch.Stop()

Say '\u672c\u5730\u57fa\u7840\u8bbe\u65bd\u72b6\u6001\uff08HTTP 200 \u68c0\u67e5\uff09\uff1a'
foreach ($service in $services) {
    $status = 'starting'
    if ($service.Up) { $status = 'UP' }
    Write-Host ('  {0,-9} {1,-8} {2}' -f $service.Name, $status, $service.Url)
}
Say 'starting \u8868\u793a\u5c1a\u672a\u5c31\u7eea\u6216\u68c0\u67e5\u672a\u901a\u8fc7\uff1b\u53ef\u7528 docker compose -f infra/docker-compose.yml logs \u67e5\u770b\u539f\u56e0\u3002'
Say '\u8bf7\u6838\u5bf9 data/config.json \u7684\u670d\u52a1\u7aef\u70b9\uff1aSearXNG http://127.0.0.1:8888/\uff1bRSSHub http://127.0.0.1:1200/\uff1bCrawl4AI http://127.0.0.1:11235/\u3002'
Say '\u81ea\u52a8\u63a2\u6d4b\u548c Playwright \u56de\u9000\u4f9d\u8d56\u5e94\u7528\u4fa7\u63a5\u5165\uff1bstart.ps1 \u4ec5\u5728\u9700\u8981\u65f6\u540c\u6b65\u672c\u5730\u7aef\u70b9\u7684 crawler.crawl4ai_token\uff0c\u4e0d\u4fee\u6539 data/config.json \u7684\u5176\u4ed6\u8bbe\u7f6e\uff1b\u8be6\u60c5\u89c1 infra/README.md\u3002'
