# Batch reachability probe for candidate news sources (ASCII only)
$ua = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36'
$tmp = "$env:TEMP\q_probe"
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

$list = @(
  # --- CN tech ---
  @{n='huxiu';        u='https://www.huxiu.com/rss/0.xml'},
  @{n='tmtpost';      u='https://www.tmtpost.com/rss.xml'},
  @{n='geekpark';     u='https://www.geekpark.net/rss'},
  @{n='kr36';         u='https://36kr.com/feed'},
  @{n='mydrivers';    u='https://rss.mydrivers.com/rss.aspx?Tid=1'},
  @{n='sina_tech';    u='https://rss.sina.com.cn/tech/rollnews.xml'},
  @{n='netease_tech'; u='https://tech.163.com/special/00097UHL/tech_datalist.xml'},
  @{n='expreview';    u='https://www.expreview.com/rss.php'},
  # --- CN security ---
  @{n='anquanke';     u='https://api.anquanke.com/data/v1/rss'},
  @{n='sihou';        u='https://www.4hou.com/feed'},
  @{n='pediy';        u='https://bbs.pediy.com/forum.php?mod=rss'},
  @{n='52pojie';      u='https://www.52pojie.cn/forum.php?mod=rss'},
  # --- CN games ---
  @{n='indienova';    u='https://indienova.com/feed'},
  @{n='gamersky';     u='https://www.gamersky.com/rss/'},
  @{n='a9vg';         u='https://www.a9vg.com/rss'},
  @{n='3dm';          u='https://www.3dmgame.com/rss.xml'},
  @{n='youxituoluo';  u='https://www.youxituoluo.com/feed'},
  @{n='17173';        u='https://news.17173.com/rss/'},
  @{n='gouhuo';       u='https://gouhuo.qq.com/rss'},
  @{n='tgbus';        u='https://www.tgbus.com/rss/'},
  @{n='ali213';       u='https://www.ali213.net/rss/'},
  # --- platforms / APIs ---
  @{n='weibo_hot';    u='https://weibo.com/ajax/side/hotSearch'; ref='https://weibo.com/'},
  @{n='bili_rank';    u='https://api.bilibili.com/x/web-interface/ranking/v2?rid=0&type=all'; ref='https://www.bilibili.com/'},
  @{n='zhihu_hot';    u='https://www.zhihu.com/api/v3/feed/topstory/hot-lists/total?limit=50'; ref='https://www.zhihu.com/'},
  @{n='github_trend'; u='https://github.com/trending'},
  @{n='hn_top';       u='https://hacker-news.firebaseio.com/v0/topstories.json'},
  @{n='v2ex';         u='https://www.v2ex.com/index.xml'},
  @{n='cnblogs';      u='https://feed.cnblogs.com/blog/sitehome/rss'},
  @{n='juejin';       u='https://juejin.cn/rss'},
  @{n='csdn';         u='https://blog.csdn.net/rss/home'},
  @{n='miyoushe';     u='https://www.miyoushe.com/ys/'},
  # --- EN tech ---
  @{n='theverge';     u='https://www.theverge.com/rss/index.xml'},
  @{n='arstechnica';  u='https://feeds.arstechnica.com/arstechnica/index'},
  @{n='techcrunch';   u='https://techcrunch.com/feed/'},
  @{n='wired';        u='https://www.wired.com/feed/rss'},
  @{n='engadget';     u='https://www.engadget.com/rss.xml'},
  @{n='techreview';   u='https://www.technologyreview.com/feed/'},
  @{n='venturebeat';  u='https://venturebeat.com/feed/'},
  @{n='9to5mac';      u='https://9to5mac.com/feed/'},
  @{n='androidauth';  u='https://www.androidauthority.com/feed/'},
  @{n='gsmarena';     u='https://www.gsmarena.com/rss-news-reviews.php3'},
  # --- EN games ---
  @{n='eurogamer';    u='https://www.eurogamer.net/feed'},
  @{n='playstation';  u='https://blog.playstation.com/feed/'},
  @{n='xboxwire';     u='https://news.xbox.com/en-us/feed/'},
  @{n='nintendolife'; u='https://www.nintendolife.com/feeds/latest'},
  @{n='rps';          u='https://www.rockpapershotgun.com/feed'},
  @{n='pcgamer';      u='https://www.pcgamer.com/rss/'},
  @{n='ign';          u='https://feeds.ign.com/ign/all'},
  @{n='gamedev';      u='https://www.gamedeveloper.com/rss.xml'},
  @{n='vgc';          u='https://www.videogameschronicle.com/feed/'},
  @{n='kotaku';       u='https://kotaku.com/rss'}
)

$results = @()
$i = 0
foreach ($it in $list) {
  $i++
  $out = Join-Path $tmp ("b" + $i + ".txt")
  $cargs = @('-sS','-L','-m','7','-A',$ua,'-o',$out,'-w','%{http_code}|%{size_download}|%{content_type}')
  if ($it.ref) { $cargs += @('-H', ('Referer: ' + $it.ref)) }
  $cargs += $it.u
  $w = & curl.exe @cargs 2>$null
  $parts = ($w -split '\|')
  $code = $parts[0]; $size = $parts[1]; $ctype = $parts[2]
  $kind = 'noresp'
  if ($code -eq '000') { $kind = 'UNREACH' }
  elseif (Test-Path $out) {
    $txt = [IO.File]::ReadAllText($out, [Text.Encoding]::UTF8)
    $head = $txt.Substring(0, [Math]::Min(500, $txt.Length))
    if ($head -match '<rss|<feed|<\?xml') { $kind = 'feed' }
    elseif ($head -match '^\s*[\[\{]') { $kind = 'json' }
    elseif ($head -match '<html|<!DOCTYPE') { $kind = 'html' }
    else { $kind = 'other' }
    $cnt = ([regex]::Matches($txt, '<item[ >]|<entry[ >]')).Count
    $kind = $kind + '/' + $cnt
  }
  $results += ('{0,-12} {1,3} {2,8}  {3,-10} {4}' -f $it.n, $code, $size, $kind, (($ctype -replace ';.*','') + ''))
  Write-Host -NoNewline '.'
}
''
'====== RESULTS ======'
$results | ForEach-Object { $_ }
