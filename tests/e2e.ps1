# tests/e2e.ps1 - smoke test for a RUNNING qianqie server (ASCII only)
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tests\e2e.ps1
$Base = 'http://127.0.0.1:8788'
$fail = 0
$tmpDirection = 0

function Check($name, $cond) {
    if ($cond) { Write-Host "PASS  $name" -ForegroundColor Green }
    else { Write-Host "FAIL  $name" -ForegroundColor Red; $script:fail++ }
}

function Get-Text([string]$path) {
    $tmp = Join-Path $env:TEMP ('qianqie-e2e-' + [guid]::NewGuid().ToString('N') + '.txt')
    try {
        curl.exe -s --max-time 15 -o $tmp ($Base + $path) | Out-Null
        if (-not (Test-Path -LiteralPath $tmp)) { return $null }
        return [IO.File]::ReadAllText($tmp, [Text.Encoding]::UTF8)
    } finally {
        Remove-Item $tmp -Force -ErrorAction SilentlyContinue
    }
}

function Get-Json([string]$path) {
    $raw = Get-Text $path
    if ([string]::IsNullOrWhiteSpace($raw)) { return $null }
    try { return ($raw | ConvertFrom-Json) } catch { return $null }
}

function Post-Json([string]$path, [string]$body) {
    $tmp = Join-Path $env:TEMP ('qianqie-e2e-' + [guid]::NewGuid().ToString('N') + '.json')
    $out = Join-Path $env:TEMP ('qianqie-e2e-' + [guid]::NewGuid().ToString('N') + '.out')
    [IO.File]::WriteAllText($tmp, $body, (New-Object System.Text.UTF8Encoding($false)))
    try {
        curl.exe -s --max-time 20 -X POST -H 'X-QianQie: 1' -H 'Content-Type: application/json' --data-binary "@$tmp" -o $out ($Base + $path) | Out-Null
        if (-not (Test-Path -LiteralPath $out)) { return $null }
        $raw = [IO.File]::ReadAllText($out, [Text.Encoding]::UTF8)
        if ([string]::IsNullOrWhiteSpace($raw)) { return $null }
        try { return ($raw | ConvertFrom-Json) } catch { return $null }
    } finally {
        Remove-Item $tmp, $out -Force -ErrorAction SilentlyContinue
    }
}

function Get-Code([string]$path) {
    $code = curl.exe -s -o NUL -w '%{http_code}' --max-time 10 ($Base + $path)
    return ([string]$code).Trim()
}

try {
    # ---- health and static shell ----
    $h = Get-Json '/api/health'
    Check 'health ok' ($h -and $h.ok -eq $true)
    Check 'health has model' ($h -and -not [string]::IsNullOrEmpty([string]$h.model))

    $html = Get-Text '/'
    Check 'console shell served' ($html -like '*id="directionList"*')
    Check 'console assets served' ($html -like '*app.js*')
    $js = Get-Text '/app.js'
    Check 'app.js served' ($js -like '*function loadDirections*')
    Check 'font served' ((Get-Code '/Saira.ttf') -eq '200')
    Check 'favicon served' ((Get-Code '/favicon.svg') -eq '200')

    # ---- push settings (read-only; never saves or sends) ----
    $push = Get-Json '/api/push'
    Check 'push: status responds' ($push -and $null -ne $push.push)
    Check 'push: full webhook is not exposed' ($push -and -not ($push.push.PSObject.Properties.Name -contains 'webhook_url'))
    $pushDenied = Post-Json '/api/push/config' '{"enabled":false}'
    Check 'push: rejects missing local header' ($pushDenied -and -not [string]::IsNullOrEmpty([string]$pushDenied.error))

    # ---- directions / thread / findings ----
    $dirs = Get-Json '/api/directions'
    Check 'directions: responds' ($dirs -and $null -ne $dirs.directions)
    Check 'directions: busy is boolean' ($dirs -and $dirs.busy -is [bool])
    $dirCount = 0
    if ($dirs -and $dirs.directions) { $dirCount = @($dirs.directions).Count }
    if ($dirCount -gt 0) {
        $d0 = @($dirs.directions)[0]
        Check 'directions: fields complete' (($d0.id -gt 0) -and ($d0.name -ne '') -and ($d0.cadence_hours -ge 1))
        Check 'directions: counts present' ($null -ne $d0.finding_count -and $null -ne $d0.relation_count -and $null -ne $d0.run_count)

        $thread = Get-Json ("/api/directions/" + $d0.id + "/thread?limit=3")
        Check 'thread: responds' ($thread -and $thread.direction.id -eq $d0.id)
        Check 'thread: runs array' ($thread -and $null -ne $thread.runs)
        Check 'thread: findings array' ($thread -and $null -ne $thread.findings)
        Check 'thread: relations array' ($thread -and $null -ne $thread.relations)
        Check 'thread: traces array' ($thread -and $null -ne $thread.traces)
        Check 'thread: now present' ($thread -and -not [string]::IsNullOrEmpty([string]$thread.now))

        $findingCount = 0
        if ($thread -and $thread.findings) { $findingCount = @($thread.findings).Count }
        if ($findingCount -gt 0) {
            $f0 = @($thread.findings)[0]
            $bundle = Get-Json ('/api/findings/' + $f0.id)
            Check 'finding bundle: responds' ($bundle -and $bundle.finding.id -eq $f0.id)
            Check 'finding bundle: evidence array' ($bundle -and $null -ne $bundle.evidence)
            Check 'finding bundle: relations array' ($bundle -and $null -ne $bundle.relations)
            Check 'finding bundle: timeline array' ($bundle -and $null -ne $bundle.timeline)
            Check 'finding bundle: traces array' ($bundle -and $null -ne $bundle.traces)
            Check 'finding bundle: explain history array' ($bundle -and $null -ne $bundle.explain_history)

            $hist = Get-Json ('/api/findings/' + $f0.id + '/explain/history')
            Check 'explain history: responds' ($hist -and $null -ne $hist.messages)
        } else {
            Write-Host 'SKIP  finding checks (no findings on this profile)'
        }
    } else {
        Write-Host 'SKIP  thread/finding checks (no directions on this profile)'
    }

    # ---- direction CRUD on a temporary, disabled direction ----
    $suffix = [guid]::NewGuid().ToString('N').Substring(0, 8)
    $created = Post-Json '/api/directions' ('{"name":"e2e-probe-' + $suffix + '","intent":"smoke test","cadence_hours":24}')
    Check 'directions: create' ($created -and $created.direction.id -gt 0)
    if ($created -and $created.direction.id -gt 0) {
        $tmpDirection = [int]$created.direction.id
        $off = Post-Json ('/api/directions/' + $tmpDirection + '/toggle') '{"enabled":false}'
        Check 'directions: disable temporary direction' ($off -and $off.ok -eq $true)

        $upd = Post-Json ('/api/directions/' + $tmpDirection + '/update') ('{"name":"e2e-probe-' + $suffix + '-b","cadence_hours":48}')
        Check 'directions: update' ($upd -and $upd.ok -eq $true)
        Check 'directions: update applied' ($upd -and $upd.direction.cadence_hours -eq 48 -and $upd.direction.name -like '*-b')

        $emptyThread = Get-Json ('/api/directions/' + $tmpDirection + '/thread?limit=3')
        Check 'directions: new thread is empty' ($emptyThread -and @($emptyThread.findings).Count -eq 0 -and @($emptyThread.relations).Count -eq 0)

        $del = Post-Json ('/api/directions/' + $tmpDirection + '/delete') '{}'
        Check 'directions: delete' ($del -and $del.ok -eq $true)
        $tmpDirection = 0
        Check 'directions: deleted thread returns 404' ((Get-Code ('/api/directions/' + [int]$created.direction.id + '/thread')) -eq '404')
    }

    $bad = Post-Json '/api/directions' '{"name":""}'
    Check 'directions: rejects empty name' ($bad -and -not [string]::IsNullOrEmpty([string]$bad.error))
    Check 'findings: missing id returns 404' ((Get-Code '/api/findings/99999999') -eq '404')
    Check 'directions: missing thread returns 404' ((Get-Code '/api/directions/99999999/thread') -eq '404')

    # ---- legacy data still present ----
    $o = Get-Json '/api/overview'
    Check 'legacy overview: responds' ($o -and $null -ne $o.stats)
    $b = Get-Json '/api/briefs?limit=3'
    Check 'legacy briefs: list responds' ($b -and $null -ne $b.items)
    $src = Get-Json '/api/sources'
    Check 'legacy sources: list responds' ($src -and $null -ne $src.sources)
    $runs = Get-Json '/api/research/runs?limit=3'
    Check 'legacy research runs: list responds' ($runs -and $null -ne $runs.runs)
    $digest = Get-Json '/api/digest/latest'
    Check 'legacy digest: responds' ($digest -and $null -ne $digest)
} catch {
    Write-Host ('FAIL  unexpected error: ' + $_.Exception.Message) -ForegroundColor Red
    $script:fail++
} finally {
    if ($tmpDirection -gt 0) {
        Post-Json ('/api/directions/' + $tmpDirection + '/delete') '{}' | Out-Null
    }
}

Write-Host '----------------------------------------'
if ($fail -eq 0) { Write-Host 'ALL PASS' -ForegroundColor Green; exit 0 }
else { Write-Host "$fail TEST(S) FAILED" -ForegroundColor Red; exit 1 }
