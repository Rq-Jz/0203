#!/usr/bin/env node
// 潜窃 · 浏览器抓取小工（Playwright-core + 系统 Edge，无需下载 Chromium）
// 用法1（常驻）：node browser_fetch.js
//   stdin 每行一个 JSON 请求：{"id":1,"url":"...","wait":"css","scroll":true,"timeout":25000}
//   stdout 每行一个 JSON 响应：{"id":1,"ok":true,"title":"..","final_url":"..","text":"..","html":".."}
// 用法2（单发）：node browser_fetch.js --url <URL> [--wait <sel>] [--scroll] [--timeout ms]
// 用法3（抖音公开搜索）：node browser_fetch.js --douyin-search <关键词> [--count 10]
const readline = require('readline');
const fs = require('fs');
const path = require('path');

let chromium;
try { ({ chromium } = require('playwright-core')); }
catch (e) {
  console.error('缺少 playwright-core：请在 tools/browser 目录执行 npm install playwright-core');
  process.exit(2);
}

let readabilityPath = null;
try { readabilityPath = require.resolve('@mozilla/readability/Readability.js'); }
catch (e) { readabilityPath = null; }

const EDGE_PATHS = [
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Microsoft/Edge/Application/msedge.exe'
];

// 登录态单独放在 data/browser-profile，和界面用的 data/edge-app 完全分开。
// 只有请求显式带 profile:true 才会碰这个目录；搜索和普通网页始终用匿名上下文。
const ROOT = path.resolve(__dirname, '..', '..');
const PROFILE_DIR = process.env.QIANQIE_BROWSER_PROFILE || path.join(ROOT, 'data', 'browser-profile');
const PROFILE_IDLE_MS = 60000;   // 闲置一分钟后自动关闭，释放目录给登录窗口

let browser = null;
const contexts = {};
let profileContext = null;
let profileIdle = null;

function langKey(lang) {
  return lang === 'en' ? 'en' : 'zh';
}

function browserArgs() {
  return ['--disable-blink-features=AutomationControlled', '--no-first-run', '--mute-audio'];
}

function edgeExecutable() {
  return EDGE_PATHS.find((p) => fs.existsSync(p));
}

function contextOptions(lang, mobile) {
  const en = langKey(lang) === 'en';
  return {
    locale: en ? 'en-US' : 'zh-CN',
    timezoneId: en ? 'America/New_York' : 'Asia/Shanghai',
    viewport: mobile ? { width: 390, height: 844 } : { width: 1366, height: 900 },
    extraHTTPHeaders: {
      'Accept-Language': en ? 'en-US,en;q=0.9' : 'zh-CN,zh;q=0.9,en;q=0.6'
    },
    userAgent: mobile
      ? 'Mozilla/5.0 (Linux; Android 13; Pixel 7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/155.0.0.0 Mobile Safari/537.36'
      : 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/155.0.0.0 Safari/537.36 Edg/155.0.0.0'
  };
}

function clearProfileTimer() {
  if (profileIdle) { clearTimeout(profileIdle); profileIdle = null; }
}

function touchProfile() {
  if (!profileContext) return;
  clearProfileTimer();
  profileIdle = setTimeout(() => { closeProfile().catch(() => {}); }, PROFILE_IDLE_MS);
  // 不要让闲置计时器单独撑住 Node 进程；readline 还在就会正常存活。
  if (profileIdle.unref) profileIdle.unref();
}

async function closeProfile() {
  clearProfileTimer();
  const ctx = profileContext;
  profileContext = null;
  if (ctx) await ctx.close().catch(() => {});
}

// 登录态浏览器：使用独立的 Edge 配置目录，Cookie 只留在这个目录里，
// 不导出、不写日志、不进程序配置。登录窗口打开时目录会被占用，这里会失败。
async function ensureProfile(mobile = false) {
  if (profileContext) { touchProfile(); return profileContext; }
  fs.mkdirSync(PROFILE_DIR, { recursive: true });
  const exe = edgeExecutable();
  const opts = Object.assign(contextOptions('zh', mobile), {
    headless: true,
    args: browserArgs()
  });
  if (exe) opts.executablePath = exe;
  else opts.channel = 'msedge';
  let ctx;
  try {
    ctx = await chromium.launchPersistentContext(PROFILE_DIR, opts);
  } catch (e) {
    throw new Error('登录配置目录暂时不可用（登录窗口可能开着）：' + ((e && e.message) || e));
  }
  profileContext = ctx;
  ctx.on('close', () => {
    if (profileContext !== ctx) return;
    profileContext = null;
    clearProfileTimer();
  });
  touchProfile();
  return ctx;
}

async function ensure(lang, mobile = false) {
  const key = langKey(lang) + (mobile ? '-mobile' : '');
  // Edge 可能被系统更新/用户操作关掉；断线后自动重建，而不是一直返回失败。
  if (browser && !browser.isConnected()) {
    browser = null;
    for (const k of Object.keys(contexts)) delete contexts[k];
  }
  if (!browser) {
    const exe = edgeExecutable();
    const opts = { headless: true, args: browserArgs() };
    if (exe) opts.executablePath = exe;
    else opts.channel = 'msedge';
    const b = await chromium.launch(opts);
    b.on('disconnected', () => {
      if (browser !== b) return;
      browser = null;
      for (const k of Object.keys(contexts)) delete contexts[k];
      console.error('浏览器连接已断开，下次请求将重新启动');
    });
    browser = b;
  }
  if (!contexts[key]) {
    contexts[key] = await browser.newContext(contextOptions(lang, mobile));
  }
  return contexts[key];
}

// 登录态请求失败（例如登录窗口正开着）时退回匿名，不让整轮研究断掉。
async function contextFor(req) {
  if (req.profile) {
    try {
      return { ctx: await ensureProfile(false), fallback: false };
    } catch (e) {
      console.error(String((e && e.message) || e));
      return { ctx: await ensure(req.lang), fallback: true };
    }
  }
  return { ctx: await ensure(req.lang), fallback: false };
}

async function extractArticle(page) {
  if (!readabilityPath) return null;
  try {
    await page.addScriptTag({ path: readabilityPath });
    return await page.evaluate(() => {
      try {
        const clone = document.cloneNode(true);
        const art = new Readability(clone, { charThreshold: 200 }).parse();
        if (!art || !art.textContent) return null;
        return {
          title: art.title || '',
          text: art.textContent,
          excerpt: art.excerpt || '',
          byline: art.byline || '',
          siteName: art.siteName || '',
          lang: art.lang || '',
          publishedTime: art.publishedTime || '',
          length: art.length || 0
        };
      } catch (e) { return null; }
    });
  } catch (e) {
    return null;
  }
}

function isDouyinVideoUrl(url) {
  try {
    const u = new URL(url);
    if (!/(^|\.)douyin\.com$/i.test(u.hostname)) return false;
    return /^\/(video|shipin|note)\//i.test(u.pathname);
  } catch (e) {
    return false;
  }
}

function slimDouyinDetail(d) {
  if (!d || typeof d !== 'object') return null;
  const a = d.author && typeof d.author === 'object' ? d.author : {};
  const s = d.statistics && typeof d.statistics === 'object' ? d.statistics : {};
  const v = d.video && typeof d.video === 'object' ? d.video : {};
  const extras = Array.isArray(d.text_extra) ? d.text_extra : [];
  return {
    aweme_id: d.aweme_id || '',
    desc: d.desc || '',
    create_time: d.create_time || 0,
    video: { duration: v.duration || 0 },
    author: {
      nickname: a.nickname || '',
      uid: a.uid || '',
      sec_uid: a.sec_uid || '',
      follower_count: a.follower_count || 0,
      enterprise_verify_reason: a.enterprise_verify_reason || '',
      custom_verify: a.custom_verify || ''
    },
    statistics: {
      play_count: s.play_count || 0,
      digg_count: s.digg_count || 0,
      comment_count: s.comment_count || 0,
      collect_count: s.collect_count || 0,
      share_count: s.share_count || 0
    },
    text_extra: extras.slice(0, 10).map((t) => ({ hashtag_name: (t && t.hashtag_name) || '' }))
  };
}

function slimDouyinComment(c, detail) {
  if (!c || typeof c !== 'object') return null;
  const u = c.user && typeof c.user === 'object' ? c.user : {};
  const authorUid = detail && detail.author ? String(detail.author.uid || '') : '';
  return {
    text: c.text || '',
    digg_count: c.digg_count || 0,
    create_time: c.create_time || 0,
    reply_comment_total: c.reply_comment_total || 0,
    user: { nickname: u.nickname || '', uid: u.uid || '', sec_uid: u.sec_uid || '' },
    is_author: !!(c.is_author || (authorUid && String(u.uid || '') === authorUid)),
    pinned: !!(c.stick_position > 0 || c.is_pinned)
  };
}

// 抖音的评论接口由页面自己签名，不能重放；这里只旁听页面发出的响应。
function watchDouyin(page, req) {
  const cap = { detail: null, comments: [], comment_total: 0, has_more: false,
                seen_comment: false, comment_error: false, tasks: [] };
  page.on('response', (resp) => {
    const u = resp.url();
    const isDetail = /\/aweme\/v1\/web\/aweme\/detail\//.test(u);
    const isComments = /\/aweme\/v1\/web\/comment\/list\//.test(u);
    if (!isDetail && !isComments) return;
    const task = (async () => {
      try {
        const body = await resp.text();
        if (!body || body.length > 4000000) return;
        const j = JSON.parse(body);
        if (isDetail) {
          const d = j.aweme_detail || (Array.isArray(j.aweme_details) ? j.aweme_details[0] : null);
          if (d && !cap.detail) cap.detail = d;
          return;
        }
        cap.seen_comment = true;
        if (j.status_code && j.status_code !== 0) cap.comment_error = true;
        if (Array.isArray(j.comments)) {
          const limit = Math.max(1, Math.min(40, req.commentLimit || 20));
          for (const c of j.comments) {
            if (cap.comments.length >= limit) break;
            cap.comments.push(c);
          }
        }
        if (j.total) cap.comment_total = j.total;
        if (j.has_more != null) cap.has_more = !!j.has_more;
      } catch (e) { /* 单条响应解析失败不影响整页 */ }
    })();
    cap.tasks.push(task);
  });
  return cap;
}

async function douyinVideoPayload(page, cap, req) {
  const bodyText = await page.evaluate(() => (document.body ? document.body.innerText : ''));
  const aiText = await page.evaluate(() => {
    const nodes = Array.from(document.querySelectorAll(
      '[data-e2e="shipin-info-wrapper"] p[data-e2e="ai-text"], p[data-e2e="ai-text"]'
    ));
    return nodes.map((n) => (n.textContent || '').trim()).filter(Boolean).join('\n');
  }).catch(() => '');
  let chapters = '';
  const idx = bodyText.indexOf('章节要点');
  if (idx >= 0) {
    const seg = bodyText.slice(idx, idx + 5000);
    const m = seg.search(/内容由AI生成|全部评论|推荐视频/);
    chapters = (m > 0 ? seg.slice(0, m) : seg).trim();
  }
  const detail = slimDouyinDetail(cap.detail);
  const comments = cap.comments
    .map((c) => slimDouyinComment(c, cap.detail))
    .filter((c) => c && c.text && c.text.trim().length >= 2);
  let commentStatus = 'not_attempted';
  if (comments.length) commentStatus = 'ok';
  else if (cap.comment_error) commentStatus = 'blocked';
  else if (cap.seen_comment) commentStatus = 'empty';
  else if (bodyText.includes('请先登录') || bodyText.includes('登录后可看更多')) commentStatus = 'blocked';
  return {
    platform: 'douyin',
    detail,
    comments,
    comment_total: cap.comment_total || (detail && detail.statistics.comment_count) || 0,
    comment_status: commentStatus,
    has_more: cap.has_more,
    ai_text: aiText.slice(0, 12000),
    chapters: chapters.slice(0, 5000)
  };
}

async function grab(req) {
  const acquired = await contextFor(req);
  const ctx = acquired.ctx;
  const page = await ctx.newPage();
  const timeout = req.timeout || 25000;
  const dyCap = req.video && isDouyinVideoUrl(req.url) ? watchDouyin(page, req) : null;
  try {
    await page.goto(req.url, { waitUntil: 'domcontentloaded', timeout });
    if (req.wait) {
      try { await page.waitForSelector(req.wait, { timeout: Math.min(timeout, 10000) }); } catch (e) { /* 选择器等不到也继续 */ }
    }
    if (req.scroll) {
      const times = req.scrollTimes || 2;
      for (let i = 0; i < times; i++) {
        await page.mouse.wheel(0, 1400);
        await page.waitForTimeout(500);
      }
    }
    await page.waitForTimeout(req.delay || 800);
    const html = await page.content();
    let text = await page.evaluate(() => (document.body ? document.body.innerText : ''));
    if (text.length > 1500000) text = text.slice(0, 1500000);   // 上限保护，避免撑爆 stdio
    let article = null;
    if (req.article) {
      article = await extractArticle(page);
      if (article && article.text && article.text.length > 200) text = article.text;
      if (text.length > 1500000) text = text.slice(0, 1500000);
    }
    const out = {
      ok: true,
      title: await page.title(),
      final_url: page.url(),
      text,
      html
    };
    if (article) {
      if (article.text && article.text.length > 1500000) article.text = article.text.slice(0, 1500000);
      out.article = article;
    }
    if (dyCap) {
      await Promise.allSettled(dyCap.tasks);
      out.video = await douyinVideoPayload(page, dyCap, req);
    }
    if (acquired.fallback) out.profile_fallback = true;
    if (req.article) delete out.html;
    return out;
  } finally {
    await page.close().catch(() => {});
    if (req.profile) touchProfile();
  }
}

// 国际版 Bing 会把结果链接包成 bing.com/ck/a?...&u=a1<base64>，必须还原成真实地址，
// 否则上层会把 bing.com 域名当成搜索引擎自身链接过滤掉。
function unwrapBing(url) {
  try {
    const u = new URL(url);
    if (!/(^|\.)bing\.com$/i.test(u.hostname)) return url;
    let p = u.searchParams.get('u');
    if (!p) return url;
    if (p.startsWith('a1')) p = p.slice(2);
    p = p.replace(/-/g, '+').replace(/_/g, '/');
    while (p.length % 4) p += '=';
    const real = Buffer.from(p, 'base64').toString('utf8');
    if (/^https?:/i.test(real)) return real;
  } catch (e) { /* 不是重定向链接 */ }
  return url;
}

function engineUrl(engine, query, count, lang, windowDays) {
  const q = encodeURIComponent(query);
  const days = Number.isInteger(windowDays) && windowDays > 0 ? windowDays : 0;
  if (engine === 'baidu') return `https://www.baidu.com/s?wd=${q}&rn=${count}`;
  if (engine === 'sogou' || engine === 'sogou-news') {
    const base = engine === 'sogou' ? `https://www.sogou.com/web?query=${q}`
      : `https://news.sogou.com/news?query=${q}`;
    const filter = days > 0 && days <= 7 ? '&tsn=2' : days > 0 && days <= 31 ? '&tsn=3' : days > 0 && days <= 365 ? '&tsn=4' : '';
    return `${base}${filter}`;
  }
  if (engine === 'so') {
    const filter = days > 0 && days <= 7 ? '&adv_t=w' : days > 0 && days <= 31 ? '&adv_t=m' : '';
    return `https://www.so.com/s?q=${q}${filter}`;
  }
  if (engine === 'bing-global' || (engine === 'bing' && lang === 'en')) {
    // ensearch=1 强制英文结果页；国内 IP 不加这个参数时 Bing 会把英文查询也解析成中文结果。
    const filter = days > 0 && days <= 7 ? '&filters=ex1%3a%22ez2%22' : days > 0 && days <= 31 ? '&filters=ex1%3a%22ez3%22' : '';
    return `https://www.bing.com/search?q=${q}&count=${count}&mkt=en-US&setlang=en-US&cc=US&ensearch=1${filter}`;
  }
  const filter = days > 0 && days <= 7 ? '&filters=ex1%3a%22ez2%22' : days > 0 && days <= 31 ? '&filters=ex1%3a%22ez3%22' : '';
  return `https://cn.bing.com/search?q=${q}&count=${count}&setlang=zh-Hans&cc=cn${filter}`;
}

// 搜狗/360 的结果链接大多经过自家跳转；跳转页是一小段 HTML/JS。
// 用 context.request 跟随并解出真实地址，避免上层把 sogou.com 当成搜索引擎自身链接丢掉。
async function resolveSearchLink(ctx, url) {
  if (!/^https?:\/\/([^/]+\.)?(sogou|so)\.com\/link\b/i.test(url)) return url;
  try {
    const resp = await ctx.request.get(url, { timeout: 8000, maxRedirects: 6 });
    const finalUrl = resp.url();
    if (finalUrl && !/^https?:\/\/([^/]+\.)?(sogou|so)\.com\//i.test(finalUrl)) return finalUrl;
    const body = await resp.text();
    const m = body.match(/window\.location\.replace\(["']([^"']+)["']\)/i) ||
              body.match(/URL=['"]([^'"]+)['"]/i) ||
              body.match(/location\.href\s*=\s*["']([^"']+)["']/i);
    if (m && /^https?:/i.test(m[1])) return m[1];
  } catch (e) { /* 解不出来就保留原链接，上层会过滤 */ }
  return url;
}

async function search(req) {
  const ctx = await ensure(req.lang);
  const engine = req.engine || 'bing';
  const count = Math.max(1, Math.min(30, req.count || 10));
  const page = await ctx.newPage();
  const timeout = req.timeout || 30000;
  try {
    const requestedWindow = Number.isInteger(req.window_days) ? req.window_days : 0;
    let activeWindow = requestedWindow > 0 ? requestedWindow : 0;
    let timeRelaxed = false;
    const url = engineUrl(engine, req.query || '', count, req.lang, activeWindow);
    await page.goto(url, { waitUntil: 'domcontentloaded', timeout });
    const waitSel = engine === 'baidu' ? '#content_left'
                  : (engine === 'sogou' || engine === 'sogou-news' || engine === 'so') ? '#main'
                  : '#b_results';
    try { await page.waitForSelector(waitSel, { timeout: Math.min(timeout, 12000) }); } catch (e) {}
    await page.waitForTimeout(req.delay || 700);
    const extractResults = async () => page.evaluate((eng) => {
      const out = [];
      const seen = new Set();
      const push = (title, url, snippet) => {
        title = (title || '').replace(/\s+/g, ' ').trim();
        url = (url || '').trim();
        snippet = (snippet || '').replace(/\s+/g, ' ').trim();
        if (!title || !url || !/^https?:/i.test(url) || seen.has(url)) return;
        seen.add(url);
        out.push({ title, url, snippet });
      };
      if (eng === 'baidu') {
        for (const el of document.querySelectorAll('#content_left .result, #content_left .c-container')) {
          const a = el.querySelector('h3 a');
          if (!a) continue;
          const sn = el.querySelector('.c-abstract, .content-right_8Zs40, .c-span-last');
          push(a.innerText, a.href, sn ? sn.innerText : el.innerText);
        }
      } else if (eng === 'sogou' || eng === 'sogou-news') {
        for (const el of document.querySelectorAll('#main .results > div.vrwrap, #main .results > div.rb')) {
          const a = el.querySelector('h3 a');
          if (!a) continue;
          const sn = el.querySelector('.fz-mid, .space-txt, .str-text-info, .text-layout');
          push(a.innerText, a.href, sn ? sn.innerText : el.innerText);
        }
      } else if (eng === 'so') {
        for (const el of document.querySelectorAll('#main li.res-list')) {
          const a = el.querySelector('h3 a');
          if (!a) continue;
          const sn = el.querySelector('.res-desc, .res-comm-con, .summary');
          push(a.innerText, a.href, sn ? sn.innerText : el.innerText);
        }
      } else {
        for (const el of document.querySelectorAll('#b_results > li.b_algo')) {
          const a = el.querySelector('h2 a');
          if (!a) continue;
          const sn = el.querySelector('.b_caption p, .b_snippet, .b_lineclamp2, .b_lineclamp3');
          push(a.innerText, a.href, sn ? sn.innerText : el.innerText);
        }
      }
      return out;
    }, engine);
    let results = await extractResults();
    if (results.length === 0 && requestedWindow > 0 && requestedWindow <= 14) {
      activeWindow = 30;
      timeRelaxed = true;
      await page.goto(engineUrl(engine, req.query || '', count, req.lang, activeWindow), {
        waitUntil: 'domcontentloaded', timeout
      });
      try { await page.waitForSelector(waitSel, { timeout: Math.min(timeout, 12000) }); } catch (e) {}
      await page.waitForTimeout(req.delay || 700);
      results = await extractResults();
    }
    for (const r of results) r.url = unwrapBing(r.url);
    if (engine === 'sogou' || engine === 'sogou-news' || engine === 'so') {
      // 并发解析跳转链接，最多 10 个一组，避免把搜索拖得太慢。
      for (let i = 0; i < results.length; i += 10) {
        const chunk = results.slice(i, i + 10);
        await Promise.all(chunk.map(async (r) => { r.url = await resolveSearchLink(ctx, r.url); }));
      }
    }
    return { ok: true, engine, query: req.query, results, ...(timeRelaxed ? { time_relaxed: true } : {}) };
  } finally {
    await page.close().catch(() => {});
  }
}

// 抖音网页搜索要求登录，但移动端 SEO 入口 so.douyin.com 仍会返回公开结果。
// 只旁听页面自己发出的搜索响应，不重放签名、不带登录 cookie。
async function douyinSearch(req) {
  const query = (req.query || '').trim();
  if (!query) return { ok: false, error: '缺少搜索词' };
  const limit = Math.max(1, Math.min(20, req.count || 10));
  const ctx = await ensure('zh', true);
  const page = await ctx.newPage();
  let payload = null;
  let wake = null;
  const gotPayload = new Promise((resolve) => { wake = resolve; });
  const capture = async (resp) => {
    const u = resp.url();
    if (!/search\/msite\/general\/search\/single/.test(u)) return;
    try {
      const body = await resp.text();
      if (body.length < 500) return;
      const j = JSON.parse(body);
      if (!payload && Array.isArray(j.business_data) && j.business_data.length) {
        payload = j;
        if (wake) wake(j);
      }
    } catch (e) { /* 单条响应解析失败不影响整页 */ }
  };
  page.on('response', capture);
  try {
    // iesdouyin 的 SEO 入口会带齐 douyin_web_id 等参数再跳到 so.douyin.com；
    // 直接打开 so.douyin.com/s 有时只拿到空白壳。
    await page.goto('https://www.iesdouyin.com/search/' + encodeURIComponent(query), {
      waitUntil: 'domcontentloaded',
      timeout: req.timeout || 40000
    });
    // 首屏有时直接返回结果，有时要滚动一下才发搜索请求。
    const first = await Promise.race([
      gotPayload,
      new Promise((resolve) => setTimeout(() => resolve(null), 8000))
    ]);
    if (!first) {
      // 抖音 SEO 页的结果区有时不在鼠标滚轮的目标上，直接滚到文档底部更可靠。
      for (let i = 0; i < 8 && !payload; i++) {
        await page.evaluate(() => window.scrollTo(0, document.body.scrollHeight));
        await page.waitForTimeout(1200);
      }
      await page.waitForTimeout(1500);
    }
    if (!payload) {
      const body = await page.evaluate(() => (document.body ? document.body.innerText : ''))
        .catch(() => '');
      return { ok: true, engine: 'douyin', query, results: [],
               note: '抖音搜索没有返回结果',
               final_url: page.url(),
               body_head: body.slice(0, 200) };
    }

    const out = [];
    const seen = new Set();
    for (const block of payload.business_data || []) {
      const aw = block && block.data ? block.data.aweme_info : null;
      if (!aw || !aw.aweme_id || seen.has(String(aw.aweme_id))) continue;
      seen.add(String(aw.aweme_id));
      const share = aw.share_url || (aw.share_info && aw.share_info.share_url) || '';
      const kind = /\/share\/note\//.test(share) ? 'note' : 'video';
      const desc = (aw.desc || '').replace(/\s+/g, ' ').trim();
      const a = aw.author && typeof aw.author === 'object' ? aw.author : {};
      const s = aw.statistics && typeof aw.statistics === 'object' ? aw.statistics : {};
      const v = aw.video && typeof aw.video === 'object' ? aw.video : {};
      const title = desc.split(/[#\n]/)[0].trim().slice(0, 90) || ('抖音视频 ' + aw.aweme_id);
      out.push({
        aweme_id: String(aw.aweme_id),
        kind,
        title,
        url: 'https://www.douyin.com/' + kind + '/' + aw.aweme_id,
        snippet: desc.slice(0, 300),
        author: a.nickname || '',
        followers: a.follower_count || 0,
        views: s.play_count || 0,
        likes: s.digg_count || 0,
        comments: s.comment_count || 0,
        duration: v.duration || 0,
        create_time: aw.create_time || 0
      });
      if (out.length >= limit) break;
    }
    return { ok: true, engine: 'douyin', query, results: out };
  } finally {
    await page.close().catch(() => {});
  }
}

// B站字幕经常只在登录后可见。这里用登录态打开视频页，旁听播放器自己发出的
// player/wbi/v2 响应，再在同一个浏览器上下文里取字幕文件；Cookie 不离开 Edge 配置目录。
async function bilibiliSubtitle(req) {
  const acquired = await contextFor(req);
  const ctx = acquired.ctx;
  const page = await ctx.newPage();
  let player = null;
  page.on('response', (resp) => {
    if (player || !/\/x\/player\/wbi\/v2/.test(resp.url())) return;
    resp.json().then((j) => { if (!player) player = j; }).catch(() => {});
  });
  try {
    const waited = page.waitForResponse(
      (resp) => /\/x\/player\/wbi\/v2/.test(resp.url()),
      { timeout: 20000 }
    ).catch(() => null);
    await page.goto(req.url, { waitUntil: 'domcontentloaded', timeout: req.timeout || 45000 });
    if (req.profile) {
      // 登录窗口没登录成功时，尽早返回，不让每个视频都白等播放器接口。
      await page.waitForTimeout(1200);
      const loggedIn = await page.evaluate(() => {
        try {
          return !!(window.__INITIAL_STATE__ && window.__INITIAL_STATE__.isLogin);
        } catch (e) { return null; }
      }).catch(() => null);
      if (loggedIn === false) {
        return {
          ok: true,
          title: await page.title().catch(() => ''),
          final_url: page.url(),
          logged_in: false,
          need_login: true,
          transcript: '',
          transcript_status: 'login_required',
          transcript_note: '登录窗口没有检测到 B站登录；请先登录再试。'
        };
      }
    }
    const resp = await waited;
    if (resp) {
      try { if (!player) player = await resp.json(); } catch (e) { /* 交给下面的空结果 */ }
    }
    if (!player) await page.waitForTimeout(2500);
    const title = await page.title().catch(() => '');
    const data = player && player.data && typeof player.data === 'object' ? player.data : null;
    const st = data && data.subtitle && typeof data.subtitle === 'object' ? data.subtitle : null;
    const needLogin = !!(st && st.need_login_subtitle);
    const subs = st && Array.isArray(st.subtitles)
      ? st.subtitles.filter((s) => s && typeof s.subtitle_url === 'string' && s.subtitle_url)
      : [];
    let transcript = '';
    if (subs.length) {
      const picked = subs.find((s) => /zh/i.test(String(s.lan || '') + ' ' + String(s.lan_doc || ''))) || subs[0];
      let su = picked.subtitle_url;
      if (su.startsWith('//')) su = 'https:' + su;
      try {
        const r = await ctx.request.get(su, {
          timeout: 15000,
          failOnStatusCode: false,
          headers: {
            Referer: 'https://www.bilibili.com/',
            'User-Agent': contextOptions('zh', false).userAgent
          }
        });
        if (r.ok()) {
          const j = await r.json();
          if (j && Array.isArray(j.body)) {
            for (const b of j.body) {
              const c = b && typeof b.content === 'string' ? b.content.trim() : '';
              if (!c) continue;
              if (transcript) transcript += ' ';
              transcript += c;
            }
          }
        }
      } catch (e) { /* 字幕文件取不到就按空处理 */ }
    }
    let status = transcript ? 'available' : (needLogin ? 'login_required' : 'none');
    let note = transcript
      ? 'B站登录态字幕（平台/UP主提供，可能有误）'
      : (needLogin ? 'B站仍要求登录：登录窗口可能没登录成功，或该视频没有字幕。'
                   : '该视频没有平台字幕。');
    if (!player) {
      status = 'none';
      note = 'B站播放器接口没有返回字幕信息。';
    }
    const out = {
      ok: true,
      title,
      final_url: page.url(),
      need_login: needLogin,
      transcript: transcript.slice(0, 12000),
      transcript_status: status,
      transcript_note: note
    };
    if (acquired.fallback) out.profile_fallback = true;
    return out;
  } finally {
    await page.close().catch(() => {});
    if (req.profile) touchProfile();
  }
}

// B站空间稿件接口经常被风控（-352/-799）。搜索页的用户卡片本身会带该 UP 主
// 最近的几条投稿，这里从渲染后的页面取标题、播放量和日期，作为匿名兜底。
function biliDateToTs(text) {
  const s = String(text || '').trim();
  const now = new Date();
  let m;
  if (!s) return 0;
  if (s.includes('刚刚')) return Math.floor(now.getTime() / 1000);
  if ((m = s.match(/(\d+)\s*秒前/))) return Math.floor(now.getTime() / 1000) - (+m[1]);
  if ((m = s.match(/(\d+)\s*分钟前/))) return Math.floor(now.getTime() / 1000) - (+m[1]) * 60;
  if ((m = s.match(/(\d+)\s*小时前/))) return Math.floor(now.getTime() / 1000) - (+m[1]) * 3600;
  if ((m = s.match(/(\d+)\s*天前/))) return Math.floor(now.getTime() / 1000) - (+m[1]) * 86400;
  if (s.includes('昨天')) {
    const d = new Date(now.getTime() - 86400000);
    d.setHours(12, 0, 0, 0);
    return Math.floor(d.getTime() / 1000);
  }
  if ((m = s.match(/(\d{4})\s*[年-]\s*(\d{1,2})\s*[月-]\s*(\d{1,2})/))) {
    return Math.floor(new Date(+m[1], +m[2] - 1, +m[3], 12).getTime() / 1000);
  }
  if ((m = s.match(/(\d{1,2})\s*月\s*(\d{1,2})\s*日/)) ||
      (m = s.match(/^(\d{1,2})-(\d{1,2})$/))) {
    let d = new Date(now.getFullYear(), +m[1] - 1, +m[2], 12);
    if (d.getTime() > now.getTime() + 86400000)
      d = new Date(now.getFullYear() - 1, +m[1] - 1, +m[2], 12);
    return Math.floor(d.getTime() / 1000);
  }
  return 0;
}

async function bilibiliCreatorVideos(req) {
  const name = String(req.name || '').trim();
  const mid = String(req.mid || '').trim();
  const query = String(req.query || '').trim();
  const count = Math.max(1, Math.min(30, parseInt(req.count, 10) || 10));
  if (!name && !mid) return { ok: false, error: '缺少 UP 主名称或 UID' };

  const acquired = await contextFor(req);
  const page = await acquired.ctx.newPage();
  const videos = [];
  const seen = new Set();
  const errors = [];

  const collect = async (url, fromUserCard) => {
    await page.goto(url, { waitUntil: 'domcontentloaded', timeout: req.timeout || 30000 });
    try { await page.waitForSelector('.bili-video-card', { timeout: 12000 }); } catch (e) { /* 没有卡片也继续看页面 */ }
    await page.waitForTimeout(1200);
    if (!fromUserCard) {
      await page.mouse.wheel(0, 1200);
      await page.waitForTimeout(600);
    }
    const rows = await page.evaluate(({ mid, name, fromUserCard }) => {
      const out = [];
      const seen = new Set();
      const clean = (s) => String(s || '').replace(/\s+/g, ' ').trim();

      function pushCard(card, fallbackAuthor, fallbackMid) {
        const anchors = Array.from(card.querySelectorAll('a[href*="/video/"]'));
        const anchor = anchors.find((a) => {
          const t = clean(a.textContent);
          return t && !t.startsWith('稍后再看');
        }) || anchors[0];
        if (!anchor) return;
        const m = String(anchor.href || '').match(/\/video\/(BV[0-9A-Za-z]+)/);
        if (!m || seen.has(m[1])) return;
        seen.add(m[1]);
        const titEl = card.querySelector('.bili-video-card__info--tit');
        const title = clean(titEl ? (titEl.getAttribute('title') || titEl.textContent) : anchor.textContent);
        if (!title) return;
        const authorEl = card.querySelector('.bili-video-card__info--author');
        const dateEl = card.querySelector('.bili-video-card__info--date');
        const statEl = card.querySelector('.bili-video-card__stats--item');
        let author = clean(authorEl ? authorEl.textContent : '') || fallbackAuthor;
        let authorId = fallbackMid;
        const upA = card.querySelector('a[href*="space.bilibili.com/"]');
        const um = upA ? String(upA.href || '').match(/space\.bilibili\.com\/(\d+)/) : null;
        if (um) authorId = um[1];
        if (authorEl && authorEl.textContent) author = clean(authorEl.textContent);
        out.push({
          bvid: m[1],
          url: 'https://www.bilibili.com/video/' + m[1],
          title,
          author,
          author_id: authorId || '',
          views_text: clean(statEl ? statEl.textContent : ''),
          date_text: clean(dateEl ? dateEl.textContent : '')
        });
      }

      if (fromUserCard) {
        const cards = Array.from(document.querySelectorAll('.user-list .b-user-video-card'));
        for (const uc of cards) {
          const ua = uc.querySelector('a.user-name, h2 a[href*="space.bilibili.com/"]') ||
                     uc.querySelector('a[href*="space.bilibili.com/"]');
          const href = ua ? String(ua.href || '') : '';
          const um = href.match(/space\.bilibili\.com\/(\d+)/);
          const uname = clean(ua ? ua.textContent : '');
          const matched = mid
            ? (um && um[1] === mid)
            : (uname && (uname === name || uname.includes(name) || name.includes(uname)));
          if (!matched) continue;
          for (const card of uc.querySelectorAll('.bili-video-card'))
            pushCard(card, uname, um ? um[1] : '');
        }
      } else {
        for (const card of document.querySelectorAll('.bili-video-card')) {
          const authorEl = card.querySelector('.bili-video-card__info--author');
          const author = clean(authorEl ? authorEl.textContent : '');
          const upA = card.querySelector('a[href*="space.bilibili.com/"]');
          const um = upA ? String(upA.href || '').match(/space\.bilibili\.com\/(\d+)/) : null;
          const authorId = um ? um[1] : '';
          const matched = mid ? authorId === mid
                              : (author && (author === name || author.includes(name) || name.includes(author)));
          if (matched) pushCard(card, author, authorId);
        }
      }
      return out;
    }, { mid, name, fromUserCard });

    for (const r of rows) {
      if (seen.has(r.bvid)) continue;
      seen.add(r.bvid);
      const ts = biliDateToTs(r.date_text);
      videos.push({ ...r, pub_ts: ts });
      if (videos.length >= count) break;
    }
  };

  try {
    // 1) 综合搜索：用户卡片里有 TA 最近的投稿。
    await collect('https://search.bilibili.com/all?keyword=' + encodeURIComponent(name || mid), true);
    // 2) 还有额度且给了主题词：按“作者 + 主题”再搜一遍，仍只留该作者。
    if (videos.length < count && query && name) {
      await collect('https://search.bilibili.com/video?keyword=' +
                    encodeURIComponent(name + ' ' + query), false);
    }
  } catch (e) {
    errors.push(String((e && e.message) || e));
  } finally {
    await page.close().catch(() => {});
  }
  const out = { ok: true, videos: videos.slice(0, count) };
  if (errors.length) out.error = errors.join('；');
  if (acquired.fallback) out.profile_fallback = true;
  return out;
}

async function main() {
  const argv = process.argv.slice(2);
  if (argv.length && argv[0] === '--search') {
    const req = { cmd: 'search', query: argv[1], engine: 'bing', count: 10 };
    for (let i = 2; i < argv.length; i++) {
      if (argv[i] === '--engine') req.engine = argv[++i];
      else if (argv[i] === '--count') req.count = parseInt(argv[++i], 10);
      else if (argv[i] === '--timeout') req.timeout = parseInt(argv[++i], 10);
      else if (argv[i] === '--lang') req.lang = argv[++i];
    }
    try {
      const r = await search(req);
      process.stdout.write(JSON.stringify(r) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ ok: false, error: String((e && e.message) || e) }) + '\n');
      process.exitCode = 1;
    }
    if (browser) await browser.close().catch(() => {});
    return;
  }
  if (argv.length && argv[0] === '--bilibili-creator') {
    const req = { name: argv[1] || '', mid: '', query: '', count: 10, timeout: 35000 };
    for (let i = 2; i < argv.length; i++) {
      if (argv[i] === '--mid') req.mid = argv[++i];
      else if (argv[i] === '--query') req.query = argv[++i];
      else if (argv[i] === '--count') req.count = parseInt(argv[++i], 10);
    }
    try {
      const r = await bilibiliCreatorVideos(req);
      process.stdout.write(JSON.stringify(r) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ ok: false, error: String((e && e.message) || e) }) + '\n');
      process.exitCode = 1;
    }
    if (browser) await browser.close().catch(() => {});
    return;
  }
  if (argv.length && argv[0] === '--douyin-search') {
    const req = { query: argv[1] || '', count: 10, timeout: 45000 };
    for (let i = 2; i < argv.length; i++) {
      if (argv[i] === '--count') req.count = parseInt(argv[++i], 10);
      else if (argv[i] === '--timeout') req.timeout = parseInt(argv[++i], 10);
    }
    try {
      const r = await douyinSearch(req);
      process.stdout.write(JSON.stringify(r) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ ok: false, error: String((e && e.message) || e) }) + '\n');
      process.exitCode = 1;
    }
    if (browser) await browser.close().catch(() => {});
    return;
  }
  if (argv.length && argv[0] === '--article') {
    const req = { url: argv[1], article: true, textOnly: true, timeout: 45000, delay: 600 };
    try {
      const r = await grab(req);
      delete r.html;
      process.stdout.write(JSON.stringify(r) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ ok: false, error: String((e && e.message) || e) }) + '\n');
      process.exitCode = 1;
    }
    if (browser) await browser.close().catch(() => {});
    return;
  }
  if (argv.length && argv[0] === '--url') {
    const req = { url: argv[1] };
    for (let i = 2; i < argv.length; i++) {
      if (argv[i] === '--wait') req.wait = argv[++i];
      else if (argv[i] === '--scroll') req.scroll = true;
      else if (argv[i] === '--timeout') req.timeout = parseInt(argv[++i], 10);
      else if (argv[i] === '--lang') req.lang = argv[++i];
    }
    try {
      const r = await grab(req);
      const out = {
        ok: true,
        title: r.title,
        final_url: r.final_url,
        text_len: r.text.length,
        html_len: r.html.length,
        text: r.text.slice(0, 3000)
      };
      process.stdout.write(JSON.stringify(out) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ ok: false, error: String((e && e.message) || e) }) + '\n');
      process.exitCode = 1;
    }
    if (browser) await browser.close().catch(() => {});
    return;
  }

  const rl = readline.createInterface({ input: process.stdin, crlfDelay: Infinity });
  rl.on('close', async () => {
    await closeProfile().catch(() => {});
    if (browser) await browser.close().catch(() => {});
    process.exit(0);
  });
  rl.on('line', async (line) => {
    if (!line.trim()) return;
    let req;
    try { req = JSON.parse(line); }
    catch { process.stdout.write(JSON.stringify({ ok: false, error: 'bad json' }) + '\n'); return; }
    if (req.cmd === 'quit') {
      await closeProfile().catch(() => {});
      if (browser) await browser.close().catch(() => {});
      process.exit(0);
    }
    // 打开登录窗口前先释放配置目录；不启动新请求时这里什么也不会做。
    if (req.cmd === 'profile-close') {
      await closeProfile().catch(() => {});
      process.stdout.write(JSON.stringify({ id: req.id, ok: true, profile_open: false }) + '\n');
      return;
    }
    try {
      const r = req.cmd === 'search' ? await search(req)
              : req.cmd === 'douyin-search' ? await douyinSearch(req)
              : req.cmd === 'bilibili-subtitle' ? await bilibiliSubtitle(req)
              : req.cmd === 'bilibili-creator' ? await bilibiliCreatorVideos(req)
              : await grab(req);
      r.id = req.id;
      if (req.textOnly) delete r.html;
      process.stdout.write(JSON.stringify(r) + '\n');
    } catch (e) {
      process.stdout.write(JSON.stringify({ id: req.id, ok: false, error: String((e && e.message) || e) }) + '\n');
    }
  });
}

main().catch((e) => { console.error(e); process.exit(1); });
