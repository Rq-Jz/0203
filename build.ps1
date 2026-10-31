# build.ps1 — 编译「潜窃」（增量式：只重编改过的文件）
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

# 1) 保证 Q: 映射到当前项目根目录（规避中文路径传给 MinGW 工具的编码问题）
# cmd 的输出用系统 OEM 代码页（中文系统是 936），先切过去再读，否则中文路径会变乱码
$prevEnc = [Console]::OutputEncoding
try {
    [Console]::OutputEncoding = [System.Text.Encoding]::GetEncoding(
        [System.Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage)
    $subLines = @(cmd /c subst)
} finally {
    [Console]::OutputEncoding = $prevEnc
}
$qTarget = $null
foreach ($line in $subLines) {
    if ($line -match '^Q:\\?: => (.+)$') { $qTarget = $Matches[1].Trim() }
}
if (-not $qTarget) {
    cmd /c "subst Q: `"$root`"" | Out-Null
} elseif ((Resolve-Path -LiteralPath $qTarget).Path.TrimEnd('\') -ne (Resolve-Path -LiteralPath $root).Path.TrimEnd('\')) {
    throw "Q: 已映射到 $qTarget，但当前项目在 $root。请先执行 subst Q: /D 再重试。"
}

# 2) 定位 g++/gcc 并把目录加入 PATH
$gxxPath = $env:QIANQIE_GXX
if (-not $gxxPath) {
    $gc = Get-Command g++ -ErrorAction SilentlyContinue
    if ($gc) { $gxxPath = $gc.Source }
}
if (-not $gxxPath -or -not (Test-Path -LiteralPath $gxxPath)) {
    throw '找不到 g++。请安装 MinGW-w64，把 g++.exe 加入 PATH，或设置环境变量 QIANQIE_GXX 指向它。'
}
$binDir = Split-Path -Parent $gxxPath
$env:Path = "$binDir;$env:Path"
$gccPath = Join-Path $binDir 'gcc.exe'

function Invoke-Tool([string]$exe, [string[]]$argv) {
    $p = Start-Process -FilePath $exe -ArgumentList $argv -NoNewWindow -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "命令失败（exit $($p.ExitCode)）：$exe" }
}

New-Item -ItemType Directory -Force -Path 'Q:\build' | Out-Null
New-Item -ItemType Directory -Force -Path 'Q:\bin' | Out-Null

# 用 g++ -MMD -MP 生成的 .d 文件判断头文件依赖；比“任一 .h 变就全编”快得多
function Get-DepList([string]$depFile) {
    if (-not (Test-Path -LiteralPath $depFile)) { return @() }
    $text = Get-Content -LiteralPath $depFile -Raw
    $text = $text -replace "\\\r?\n", " "
    $idx = $text.IndexOf(':')
    if ($idx -lt 0) { return @() }
    return @($text.Substring($idx + 1).Trim() -split '\s+' | Where-Object { $_ })
}

function Need-Rebuild([string]$src, [string]$obj) {
    if (-not (Test-Path -LiteralPath $obj)) { return $true }
    if ((Get-Item -LiteralPath $src).LastWriteTime -gt (Get-Item -LiteralPath $obj).LastWriteTime) { return $true }
    $dep = [IO.Path]::ChangeExtension($obj, '.d')
    if (-not (Test-Path -LiteralPath $dep)) { return $true }   # 老对象没有依赖文件，重编一次
    foreach ($d in (Get-DepList $dep)) {
        if ((Test-Path -LiteralPath $d) -and ((Get-Item -LiteralPath $d).LastWriteTime -gt (Get-Item -LiteralPath $obj).LastWriteTime)) {
            return $true
        }
    }
    return $false
}

# 3) 第三方库对象
$sqliteSrc = 'Q:\third_party\sqlite\sqlite3.c'
$sqliteObj = 'Q:\build\sqlite3.o'
if (Need-Rebuild $sqliteSrc $sqliteObj) {
    Write-Host '[cc ] sqlite3.c'
    Invoke-Tool $gccPath @('-std=gnu17','-O2','-w','-MMD','-MP','-c',$sqliteSrc,'-o',$sqliteObj)
}
$pugiSrc = 'Q:\third_party\pugixml.cpp'
$pugiObj = 'Q:\build\pugixml.o'
if (Need-Rebuild $pugiSrc $pugiObj) {
    Write-Host '[c++ ] pugixml.cpp'
    Invoke-Tool $gxxPath @('-std=c++17','-O2','-I','Q:\third_party','-MMD','-MP','-c',$pugiSrc,'-o',$pugiObj)
}
$qrSrc = 'Q:\third_party\qrcodegen\qrcodegen.cpp'
$qrObj = 'Q:\build\qrcodegen.o'
if (Need-Rebuild $qrSrc $qrObj) {
    Write-Host '[c++ ] qrcodegen.cpp'
    Invoke-Tool $gxxPath @('-std=c++17','-O2','-I','Q:\third_party\qrcodegen','-MMD','-MP','-c',$qrSrc,'-o',$qrObj)
}

# 4) 自己的源码（自动收录 src 下全部 .cpp，新增模块不用再改这里）
$srcs = Get-ChildItem 'Q:\src' -Filter *.cpp | Sort-Object Name | ForEach-Object { $_.BaseName }
$objs = @($sqliteObj, $pugiObj, $qrObj)

# 3.5) Dear ImGui 对象
$imguiSrcs = @('imgui.cpp','imgui_draw.cpp','imgui_tables.cpp','imgui_widgets.cpp','imgui_stdlib.cpp','imgui_impl_win32.cpp','imgui_impl_opengl3.cpp')
foreach ($f in $imguiSrcs) {
    $src = "Q:\third_party\imgui\$f"
    $obj = "Q:\build\imgui_$($f -replace '\.cpp$','.o')"
    if (Need-Rebuild $src $obj) {
        Write-Host "[c++ ] imgui\$f"
        Invoke-Tool $gxxPath @('-std=c++17','-O2','-D_WIN32_WINNT=0x0A00','-I','Q:\third_party\imgui','-MMD','-MP','-c',$src,'-o',$obj)
    }
    $objs += $obj
}

foreach ($name in $srcs) {
    $src = "Q:\src\$name.cpp"
    $obj = "Q:\build\$name.o"
    if (Need-Rebuild $src $obj) {
        Write-Host "[c++ ] src\$name.cpp"
        Invoke-Tool $gxxPath @('-std=c++17','-O2','-D_WIN32_WINNT=0x0A00','-I','Q:\third_party','-I','Q:\third_party\sqlite','-I','Q:\third_party\imgui','-I','Q:\third_party\qrcodegen','-MMD','-MP','-c',$src,'-o',$obj)
    }
    $objs += $obj
}

# 5) 链接
Write-Host '[link] qianqie.exe'
$linkArgs = $objs + @('-static','-static-libgcc','-static-libstdc++','-pthread','-lwinhttp','-lws2_32','-lbcrypt','-lopengl32','-lgdi32','-ldwmapi','-limm32','-lole32','-lshell32','-o','Q:\bin\qianqie.exe')
Invoke-Tool $gxxPath $linkArgs

$exe = Get-Item 'Q:\bin\qianqie.exe'
Write-Host ("编译完成 -> {0}  ({1:N1} KB)" -f $exe.FullName, ($exe.Length / 1KB))
