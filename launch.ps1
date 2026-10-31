$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $root 'bin\qianqie.exe'
$url = 'http://127.0.0.1:8788/'
$health = 'http://127.0.0.1:8788/api/health'
$edgeProfile = Join-Path $root 'data\edge-app'
$stdout = Join-Path $root 'data\server.log'
$stderr = Join-Path $root 'data\server.err.log'

function Show-Failure([string]$message) {
    try {
        Add-Type -AssemblyName PresentationFramework
        [System.Windows.MessageBox]::Show($message, 'QianQie') | Out-Null
    } catch {
        Write-Host $message
    }
}

function Test-Backend {
    try {
        $r = Invoke-WebRequest -UseBasicParsing -Uri $health -TimeoutSec 2
        return $r.StatusCode -eq 200
    } catch {
        return $false
    }
}

function Find-Edge {
    $candidates = @(
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft\Edge\Application\msedge.exe'),
        (Join-Path $env:ProgramFiles 'Microsoft\Edge\Application\msedge.exe')
    )
    foreach ($p in $candidates) {
        if ($p -and (Test-Path -LiteralPath $p)) { return $p }
    }
    return $null
}

$server = $null
try {
    New-Item -ItemType Directory -Force -Path (Join-Path $root 'data') | Out-Null

    if (-not (Test-Path -LiteralPath $exe)) {
        $build = Join-Path $root 'build.ps1'
        if (-not (Test-Path -LiteralPath $build)) {
            Show-Failure 'bin\qianqie.exe was not found and build.ps1 is missing.'
            exit 1
        }
        Start-Process -FilePath 'powershell.exe' `
            -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $build) `
            -WorkingDirectory $root -WindowStyle Normal -Wait | Out-Null
        if (-not (Test-Path -LiteralPath $exe)) {
            Show-Failure ('The first build did not produce bin\qianqie.exe.' + [Environment]::NewLine +
                'Run build.ps1 from a PowerShell window to see the error.')
            exit 1
        }
    }

    if (-not (Test-Backend)) {
        $server = Start-Process -FilePath $exe -ArgumentList 'serve' `
            -WorkingDirectory $root -WindowStyle Hidden -PassThru `
            -RedirectStandardOutput $stdout -RedirectStandardError $stderr

        $ready = $false
        for ($i = 0; $i -lt 60; $i++) {
            Start-Sleep -Milliseconds 500
            if (Test-Backend) { $ready = $true; break }
            if ($server.HasExited) { break }
        }
        if (-not $ready) {
            Show-Failure ('The local service did not start.' + [Environment]::NewLine +
                'See data\server.err.log for details.')
            exit 1
        }
    }

    $edge = Find-Edge
    if (-not $edge) {
        Show-Failure 'Microsoft Edge was not found, so the app window could not open.'
        exit 1
    }

    New-Item -ItemType Directory -Force -Path $edgeProfile | Out-Null
    $edgeArgs = @(
        ('--app=' + $url),
        '--window-size=1440,900',
        ('--user-data-dir=' + $edgeProfile),
        '--no-first-run',
        '--no-default-browser-check',
        '--disable-background-mode',
        '--disable-features=StartupBoost,BackgroundMode'
    )
    $edgeProc = Start-Process -FilePath $edge -ArgumentList $edgeArgs -PassThru
    $edgeProc.WaitForExit()
} catch {
    Show-Failure $_.Exception.Message
} finally {
    if ($server -and -not $server.HasExited) {
        Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue
    }
}
