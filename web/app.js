/* ============================================================================
   潜窃 · 自主研究台
   原生 JS，无框架、无构建、无外网请求。所有内容来自同源后端 API。
   ========================================================================== */
'use strict';

/* ------------------------------ 基础工具 ------------------------------ */

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

function escapeHtml(value) {
  return String(value == null ? '' : value).replace(/[&<>"']/g, ch => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
  }[ch]));
}

function safeUrl(value) {
  try {
    const u = new URL(String(value || ''), location.href);
    return (u.protocol === 'http:' || u.protocol === 'https:') ? u.href : '';
  } catch (_) {
    return '';
  }
}

function domainOf(value) {
  try {
    const u = new URL(String(value || ''), location.href);
    return u.hostname.replace(/^www\./i, '');
  } catch (_) {
    return '';
  }
}

function parseDate(value) {
  if (!value) return null;
  if (value instanceof Date) return Number.isNaN(value.getTime()) ? null : value;
  const s = String(value).replace(' ', 'T');
  const d = new Date(s);
  return Number.isNaN(d.getTime()) ? null : d;
}

function pad2(n) { return String(n).padStart(2, '0'); }
function pad3(n) { return String(n).padStart(3, '0'); }

function clockOf(value) {
  const d = parseDate(value);
  if (!d) return '';
  return pad2(d.getHours()) + ':' + pad2(d.getMinutes());
}

// 界面里不写「今天 / 昨天」这类相对时间，统一用绝对日期，便于对照证据。
function dateStamp(value) {
  const d = parseDate(value);
  if (!d) return String(value || '').slice(0, 10).replace(/-/g, '.');
  return d.getFullYear() + '.' + pad2(d.getMonth() + 1) + '.' + pad2(d.getDate());
}

function dateTimeStamp(value) {
  const d = parseDate(value);
  if (!d) return dateStamp(value);
  const t = clockOf(d);
  return dateStamp(d) + (t ? ' ' + t : '');
}

function durationText(seconds) {
  const n = Number(seconds) || 0;
  if (n < 60) return Math.round(n) + ' 秒';
  const m = Math.floor(n / 60);
  const s = Math.round(n % 60);
  return m + ' 分 ' + s + ' 秒';
}

// 视频平台给的是完整数字；界面用中文数量级，避免一长串位数字。
function formatCount(value) {
  const n = Number(value) || 0;
  const trim = s => s.replace(/\.0$/, '');
  if (n >= 100000000) return trim((n / 100000000).toFixed(1)) + ' 亿';
  if (n >= 10000) return trim((n / 10000).toFixed(1)) + ' 万';
  return String(Math.round(n));
}

function videoPlatformName(video, url) {
  const platform = String((video && video.platform) || '');
  if (platform === 'bilibili') return 'B站';
  if (platform === 'douyin') return '抖音';
  const domain = domainOf((video && video.url) || url);
  if (/bilibili|b23\.tv/i.test(domain)) return 'B站';
  if (/douyin|iesdouyin/i.test(domain)) return '抖音';
  return '视频';
}

function videoStatusText(status, kind) {
  const transcript = {
    available: '公开字幕', platform_ai: '平台 AI 文稿', login_required: '需登录，未读取',
    none: '未发现公开文稿', not_attempted: '未尝试读取'
  };
  const comments = {
    ok: '已取样本', empty: '没有可读评论', blocked: '平台未返回', not_attempted: '未尝试读取'
  };
  return (kind === 'comments' ? comments : transcript)[status] || '状态未知';
}

// 视频证据只展示平台可公开读到的部分：简介、平台自动文稿/章节、评论样本。
// 评论是观众观点，不参与来源计数；界面上必须把这句话写出来。
function renderVideoEvidence(video) {
  if (!video || typeof video !== 'object') return '';
  const platform = videoPlatformName(video, video.url);
  const author = String(video.author || '');
  const authority = String(video.authority_label || '');
  const metrics = [];
  if (Number(video.followers) > 0) metrics.push('粉丝 ' + formatCount(video.followers));
  if (Number(video.views) > 0) metrics.push('播放 ' + formatCount(video.views));
  if (Number(video.likes) > 0) metrics.push('点赞 ' + formatCount(video.likes));
  if (Number(video.comment_count) > 0) metrics.push('评论 ' + formatCount(video.comment_count));
  if (Number(video.favorites) > 0) metrics.push('收藏 ' + formatCount(video.favorites));
  if (Number(video.coins) > 0) metrics.push('投币 ' + formatCount(video.coins));
  if (Number(video.shares) > 0) metrics.push('分享 ' + formatCount(video.shares));
  if (Number(video.duration_sec) > 0) metrics.push('时长 ' + durationText(video.duration_sec));

  let html = '<div class="ev-video">' +
    '<div class="ev-video-head">' +
      '<span class="ev-video-platform">' + escapeHtml(platform) + '</span>' +
      (author ? '<span class="ev-video-author">' + escapeHtml(author) + '</span>' : '') +
      (authority ? '<span class="ev-video-auth">' + escapeHtml(authority) + '</span>' : '') +
    '</div>';
  if (metrics.length) {
    html += '<div class="ev-video-metrics">' +
      metrics.map(m => '<span>' + escapeHtml(m) + '</span>').join('') + '</div>';
  }
  const trustLabel = String(video.trust_label || '');
  const trustTier = Number(video.trust_tier) || 0;
  if (trustLabel) {
    html += '<div class="ev-video-trust' + (trustTier >= 2 ? ' is-high' : '') +
      (trustTier <= 0 ? ' is-low' : '') + '">' +
      '<span>视频信任档</span><b>' + escapeHtml(trustLabel) + '</b></div>';
  }
  const reasons = Array.isArray(video.weight_reasons) ? video.weight_reasons.filter(Boolean) : [];
  if (Number(video.weight) > 0 || reasons.length) {
    html += '<div class="ev-video-weight">' +
      (Number(video.weight) > 0 ? '<b>权重 ' + Number(video.weight).toFixed(1) + '</b>' : '') +
      (reasons.length ? '<span>' + escapeHtml(reasons.join(' / ')) + '</span>' : '') +
    '</div>';
  }
  if (video.platform_note) {
    html += '<div class="ef-notice" data-flag="平台">' +
      escapeHtml(String(video.platform_note)) + '</div>';
  }
  html += '<div class="ev-video-status">' +
    '<span>文稿：' + escapeHtml(videoStatusText(video.transcript_status, 'transcript')) + '</span>' +
    '<span>评论：' + escapeHtml(videoStatusText(video.comment_status, 'comments')) + '</span>' +
  '</div>';

  if (video.transcript_text) {
    html += '<details class="ev-transcript">' +
      '<summary><span class="ef-eyebrow">// Transcript</span>平台文稿与章节</summary>' +
      (video.transcript_note ? '<p class="ev-video-note">' +
        escapeHtml(String(video.transcript_note)) + '</p>' : '') +
      '<p class="ev-video-transcript">' + escapeHtml(String(video.transcript_text)) + '</p>' +
      '<p class="ev-video-note">平台自动生成，可能有错；只作线索，不当作原文事实。</p>' +
    '</details>';
  } else if (video.transcript_note) {
    html += '<p class="ev-video-note">' + escapeHtml(String(video.transcript_note)) + '</p>';
  }

  const comments = Array.isArray(video.comments) ? video.comments : [];
  const sampled = Number(video.comment_sampled) || comments.length;
  if (comments.length || Number(video.comment_total) > 0 || video.comment_summary) {
    html += '<div class="ev-comments">' +
      '<div class="ev-comments-head"><span>评论摘录（观众说法，单独引用，不计入事实）</span>' +
        '<span>样本 ' + sampled +
        (Number(video.comment_total) > 0 ? ' / 总计 ' + formatCount(video.comment_total) : '') +
        ' · ' + escapeHtml(videoStatusText(video.comment_status, 'comments')) + '</span></div>';
    if (video.comment_summary) {
      html += '<p class="ev-video-note">' + escapeHtml(String(video.comment_summary)) + '</p>';
    }
    if (video.comment_disputed) {
      html += '<div class="ef-notice" data-flag="质疑">评论区出现 ' +
        (Number(video.comment_dispute_count) || 1) + ' 条质疑/纠错说法。只说明观众有分歧，不等于视频内容为假。</div>';
    }
    html += '<p class="ev-video-note">下面每条都是独立评论引用，只代表评论者本人；玩梗和情绪不作事实，质疑也需另行核对。</p>';
    if (comments.length) {
      html += '<ol class="ev-comment-list">' + comments.map(c => {
        const badges = [];
        if (c.pinned) badges.push('置顶');
        if (c.is_up) badges.push('作者');
        const kind = String(c.kind || 'other');
        const kindLabel = String(c.kind_label || '观众说法');
        const truthNote = String(c.truth_note || '观众说法（未核实）');
        const when = Number(c.ctime) > 0 ? dateStamp(new Date(Number(c.ctime) * 1000)) : '';
        return '<li class="ev-comment ev-comment-' + escapeHtml(kind) + '">' +
          '<div class="ev-comment-meta">' +
            '<b>' + escapeHtml(c.author || '匿名') + '</b>' +
            '<span class="ev-comment-kind ev-kind-' + escapeHtml(kind) + '">' + escapeHtml(kindLabel) + '</span>' +
            badges.map(b => '<span class="ev-comment-badge">' + b + '</span>').join('') +
            (Number(c.likes) > 0 ? '<span>赞 ' + formatCount(c.likes) + '</span>' : '') +
            (Number(c.replies) > 0 ? '<span>回复 ' + formatCount(c.replies) + '</span>' : '') +
            (when ? '<span>' + escapeHtml(when) + '</span>' : '') +
          '</div>' +
          '<blockquote class="ev-comment-text">' + escapeHtml(c.text || '') + '</blockquote>' +
          '<p class="ev-comment-truth">' + escapeHtml(truthNote) + '</p>' +
        '</li>';
      }).join('') + '</ol>';
    }
    html += '</div>';
  }
  html += '</div>';
  return html;
}

function truncate(value, max) {
  const s = String(value || '');
  return s.length > max ? s.slice(0, max) + '…' : s;
}

function statusText(status) {
  return ({
    done: '已完成', failed: '失败', running: '进行中', cancelled: '已取消',
    degraded: '降级完成'
  }[status] || status || '未知');
}

function provenanceClass(value) {
  return String(value || '') === '潜窃推断' ? ' model' : '';
}

function toast(message, kind) {
  const root = $('#toastRoot');
  if (!root) return;
  root.innerHTML = '';
  const el = document.createElement('div');
  el.className = 'toast' + (kind ? ' ' + kind : '');
  el.textContent = message;
  root.appendChild(el);
  window.setTimeout(() => {
    el.style.opacity = '0';
    window.setTimeout(() => el.remove(), 180);
  }, kind === 'error' ? 5200 : 3200);
}

class ApiError extends Error {
  constructor(message, status) {
    super(message);
    this.name = 'ApiError';
    this.status = status || 0;
  }
}

async function api(path, options = {}) {
  const opts = Object.assign({}, options);
  opts.headers = Object.assign({ 'Accept': 'application/json' }, opts.headers || {});
  if (opts.body && !opts.headers['Content-Type']) {
    opts.headers['Content-Type'] = 'application/json';
  }

  // fetch 本身没有超时：后端卡住时界面会永远停在读取状态。
  const external = opts.signal;
  const controller = new AbortController();
  let timedOut = false;
  const timer = window.setTimeout(() => {
    timedOut = true;
    controller.abort();
  }, 15000);
  if (external) {
    if (external.aborted) controller.abort();
    else external.addEventListener('abort', () => controller.abort(), { once: true });
  }
  opts.signal = controller.signal;

  let res;
  let raw;
  try {
    res = await fetch(path, opts);
    raw = await res.text();
  } catch (err) {
    if (timedOut) {
      throw new ApiError('本地服务响应超时（15 秒）。确认潜窃后端正在运行。', 0);
    }
    if (err && err.name === 'AbortError') throw err;
    throw new ApiError('本地服务没有响应。确认潜窃后端正在运行。', 0);
  } finally {
    window.clearTimeout(timer);
  }

  let data = null;
  let parseFailed = false;
  if (raw) {
    try { data = JSON.parse(raw); } catch (_) { parseFailed = true; }
  }
  if (!res.ok) {
    throw new ApiError((data && data.error) || ('请求失败（HTTP ' + res.status + '）'), res.status);
  }
  if (parseFailed) {
    // 解析失败说明拿到的不是可用响应，按「后端异常」处理，而不是标记在线。
    throw new ApiError('后端返回的数据无法解析（HTTP ' + res.status + '）。', 0);
  }
  return data == null ? {} : data;
}

async function streamSSE(path, payload, onEvent, signal) {
  let res;
  try {
    res = await fetch(path, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', 'Accept': 'text/event-stream' },
      body: JSON.stringify(payload || {}),
      signal
    });
  } catch (err) {
    if (err && err.name === 'AbortError') throw err;
    throw new ApiError('本地服务没有响应。', 0);
  }
  if (!res.ok) {
    const raw = await res.text();
    let message = '';
    try { message = (JSON.parse(raw) || {}).error || ''; } catch (_) { message = raw; }
    throw new ApiError(message || ('请求失败（HTTP ' + res.status + '）'), res.status);
  }
  if (!res.body) throw new ApiError('浏览器没有收到流式响应。', 0);

  const reader = res.body.getReader();
  const decoder = new TextDecoder();
  let buffer = '';
  const dispatch = chunk => {
    const lines = chunk.replace(/\r/g, '').split('\n');
    for (const line of lines) {
      if (!line.startsWith('data:')) continue;
      const body = line.slice(5).trim();
      if (!body) continue;
      let event;
      try { event = JSON.parse(body); } catch (_) { continue; }
      onEvent(event);
    }
  };
  while (true) {
    const { value, done } = await reader.read();
    if (done) break;
    buffer += decoder.decode(value, { stream: true }).replace(/\r/g, '');
    let index;
    while ((index = buffer.indexOf('\n\n')) >= 0) {
      const chunk = buffer.slice(0, index);
      buffer = buffer.slice(index + 2);
      dispatch(chunk);
    }
  }
  buffer += decoder.decode().replace(/\r/g, '');
  if (buffer.trim()) dispatch(buffer);
}

function storageGet(key) {
  try { return localStorage.getItem(key); } catch (_) { return null; }
}
function storageSet(key, value) {
  try { localStorage.setItem(key, value); } catch (_) { /* 忽略隐私模式限制 */ }
}

/* ------------------------------ 状态 ------------------------------ */

const state = {
  connected: false,
  model: '',
  directions: [],
  directionsLoading: false,
  directionsLoaded: false,
  busy: false,
  directionId: null,
  thread: null,
  threadToken: 0,
  loadingThread: false,
  runs: [],
  activeRunId: null,
  scope: 'run',
  showAllFindings: false,
  findings: [],
  findingsById: new Map(),
  relations: [],
  traces: [],
  leads: [],
  selectedFindingId: null,
  evidence: null,
  evidenceLoading: false,
  evidenceToken: 0,
  evidenceController: null,
  evidenceError: '',
  evidenceCache: new Map(),
  askMessages: [],
  askOpen: false,
  askStreaming: false,
  askController: null,
  askToken: 0,
  // auto = 智能判断；evidence = 只读已有证据；research = 必须重新检索。
  askMode: 'auto',
  // 默认匿名；只在本次追问里由用户明确勾选后才允许使用视频登录态。
  askAllowLogin: false,
  exploring: false,
  exploreLogs: [],
  taskOpen: false,
  taskDone: false,
  creating: false,
  dialogMode: 'new',
  dialogDirectionId: null,
  dialogDepth: 'deep',
  dialogCreators: [],
  dialogCreatorBusy: false,
  pendingDeleteId: null,
  push: null,
  pushError: '',
  pushToken: 0,
  pushSaving: false,
  pushTesting: false,
  clearPushSecret: false,
  browser: null,
  browserError: '',
  browserToken: 0,
  browserBusy: false,
  browserClearArmed: false
};

/* ------------------------------ 启动 ------------------------------ */

document.addEventListener('DOMContentLoaded', init);

async function init() {
  bindEvents();
  syncTheme();
  updateClock();
  window.setInterval(updateClock, 1000);
  updateConnection('connecting');
  updateDrawer();
  renderDirections();

  const saved = Number(storageGet('qianqie.direction') || 0);
  if (saved > 0) state.directionId = saved;

  // 健康检查先起来，方向接口失败时连接状态也能自己恢复。
  refreshHealth(false);
  await loadDirections();
  loadPushStatus(false);
  loadBrowserStatus(false);
  window.setInterval(() => refreshHealth(true), 30000);
  updateExploreControls();
}

async function refreshHealth(recover) {
  try {
    const data = await api('/api/health');
    if (data && data.model) updateModel(data.model);
    if (!state.connected) {
      updateConnection('ok');
      if (recover && !state.exploring && (!state.directionsLoaded || state.busy)) {
        loadDirections();
      }
    } else if (recover && !state.exploring && state.busy) {
      // 另一个进程跑完后，把「探索一次」重新放开。
      loadDirections();
    }
  } catch (_) {
    state.model = '';
    updateModel('');
    updateConnection('bad');
  }
}

function updateModel(model) {
  state.model = String(model || '');
  const el = $('#systemModel');
  if (!el) return;
  if (!state.model) {
    el.textContent = '—';
    el.title = '';
    return;
  }
  el.textContent = state.model + ' + DS';
  el.title = '本地主模型：' + state.model + '；追问与低置信度升级走 DeepSeek。';
}

function updateClock() {
  const el = $('#systemClock');
  if (!el) return;
  const now = new Date();
  el.textContent = now.getFullYear() + '.' + pad2(now.getMonth() + 1) + '.' + pad2(now.getDate()) +
    ' ' + pad2(now.getHours()) + ':' + pad2(now.getMinutes()) + ':' + pad2(now.getSeconds());
}

function syncTheme() {
  let theme = document.documentElement.dataset.theme === 'dark' ? 'dark' : 'light';
  const saved = storageGet('qianqie.theme');
  if (saved === 'dark' || saved === 'light') theme = saved;
  applyTheme(theme);
}

function applyTheme(theme) {
  const next = theme === 'dark' ? 'dark' : 'light';
  document.documentElement.dataset.theme = next;
  document.documentElement.style.colorScheme = next;
  storageSet('qianqie.theme', next);
  const btn = $('#themeToggle');
  if (btn) {
    const label = btn.querySelector('.theme-label');
    const visible = next === 'dark' ? 'LIGHT' : 'DARK';
    if (label) label.textContent = visible;
    // 按钮显示的是「点了会变成什么」，名字里带上可见文字，不再用 aria-pressed 表示状态。
    btn.removeAttribute('aria-pressed');
    btn.setAttribute('aria-label', visible + '，' + (next === 'dark' ? '切换到浅色主题' : '切换到深色主题'));
    btn.title = next === 'dark' ? '切换到浅色主题' : '切换到深色主题';
  }
  const metas = document.querySelectorAll('meta[name="theme-color"]');
  metas.forEach(meta => meta.setAttribute('content', next === 'dark' ? '#191919' : '#F4F4F2'));
}

async function loadDirections() {
  if (state.directionsLoading) return;
  state.directionsLoading = true;
  try {
    const data = await api('/api/directions');
    if (!Array.isArray(data.directions)) {
      throw new ApiError('后端返回的方向列表格式不正确。', 0);
    }
    updateConnection('ok');
    state.directions = data.directions;
    state.directionsLoaded = true;
    state.busy = !!data.busy;
    if (state.exploring) state.busy = true;

    const exists = state.directions.some(d => Number(d.id) === Number(state.directionId));
    if (!exists) {
      const saved = Number(storageGet('qianqie.direction') || 0);
      const next = state.directions.find(d => Number(d.id) === saved) || state.directions[0];
      state.directionId = next ? Number(next.id) : null;
    }

    renderDirections();
    const threadMatches = state.thread
      && Number(state.thread?.direction?.id) === Number(state.directionId);
    if (state.directionId && !threadMatches) {
      await selectDirection(state.directionId, { openDrawer: false, force: true });
      revealActiveDirection();
    } else if (!state.directionId) {
      renderNoDirection();
    } else {
      renderHeader();
      updateExploreControls();
    }
  } catch (err) {
    updateConnection(err.status ? 'ok' : 'bad');
    if (!state.thread) {
      renderStageError(err.message || '读取方向失败');
    }
    toast(err.message || '读取方向失败', 'error');
  } finally {
    state.directionsLoading = false;
  }
}

/* ------------------------------ 方向 ------------------------------ */

async function selectDirection(id, opts = {}) {
  id = Number(id);
  if (!id) return;
  const changed = id !== state.directionId;
  if (!changed && state.thread && !opts.force) {
    renderHeader();
    updateExploreControls();
    return;
  }
  state.directionId = id;
  storageSet('qianqie.direction', String(id));
  state.scope = 'run';
  state.showAllFindings = false;
  state.activeRunId = null;
  state.selectedFindingId = null;
  state.evidence = null;
  state.evidenceError = '';
  state.askMessages = [];
  state.askOpen = false;
  state.askStreaming = false;
  state.askController?.abort();
  state.askController = null;

  // 先把上一份请求和右侧证据全部作废，切换慢或失败时不会继续显示旧方向的内容。
  state.evidenceToken++;
  state.evidenceLoading = false;
  state.evidenceController?.abort();
  state.evidenceController = null;

  if (changed) {
    closeDrawer(false);
    state.thread = null;
    state.runs = [];
    state.findings = [];
    state.relations = [];
    state.traces = [];
    state.leads = [];
    state.findingsById = new Map();
    renderRunMeta();
    clearEvidence();
    renderRelations();
    renderFindings();
    renderLeads();
  }

  renderDirections();
  renderHeader();
  renderStageLoading();
  updateExploreControls();

  const token = ++state.threadToken;
  state.loadingThread = true;
  try {
    const thread = await api('/api/directions/' + id + '/thread?limit=12');
    if (token !== state.threadToken) return;
    state.thread = thread;
    state.runs = (Array.isArray(thread.runs) ? thread.runs.slice() : [])
      .sort((a, b) => Number(b.id) - Number(a.id));
    state.findings = Array.isArray(thread.findings) ? thread.findings : [];
    state.relations = Array.isArray(thread.relations) ? thread.relations : [];
    state.traces = Array.isArray(thread.traces) ? thread.traces : [];
    state.leads = Array.isArray(thread.leads) ? thread.leads : [];
    state.findingsById = new Map(state.findings.map(f => [Number(f.id), f]));
    state.activeRunId = state.runs.length ? Number(state.runs[0].id) : null;
    state.loadingThread = false;
    state.threadToken = token;

    renderDirections();
    renderAll();

    const preferred = opts.findingId && state.findingsById.has(Number(opts.findingId))
      ? Number(opts.findingId)
      : (firstFindingForRun() || state.findings[0] || null);
    if (preferred) {
      selectFinding(Number(preferred.id), { openDrawer: !!opts.openDrawer, silent: true });
    } else {
      clearEvidence();
    }
  } catch (err) {
    if (token !== state.threadToken) return;
    state.loadingThread = false;
    state.thread = null;
    updateConnection(err.status ? 'ok' : 'bad');
    if (changed) {
      state.evidenceToken++;
      state.evidenceLoading = false;
      state.evidenceController?.abort();
      state.evidenceController = null;
      renderRunMeta();
      clearEvidence();
      renderRelations();
      renderFindings();
      renderLeads();
    }
    renderStageError(err.message || '读取方向失败');
    toast(err.message || '读取方向失败', 'error');
  }
}

function currentDirection() {
  return state.directions.find(d => Number(d.id) === Number(state.directionId))
    || (state.thread && state.thread.direction)
    || null;
}

function currentRun() {
  return state.runs.find(r => Number(r.id) === Number(state.activeRunId)) || null;
}

function firstFindingForRun() {
  const inRun = state.findings
    .filter(f => Number(f.first_run_id) === Number(state.activeRunId)
      || Number(f.last_run_id) === Number(state.activeRunId))
    .sort((a, b) => Number(b.id) - Number(a.id));
  return inRun[0] || null;
}

function findingsForScope() {
  let list = state.findings.slice();
  if (state.scope === 'run') {
    list = list.filter(f => Number(f.first_run_id) === Number(state.activeRunId)
      || Number(f.last_run_id) === Number(state.activeRunId));
  }
  list.sort((a, b) => {
    const ar = Number(a.first_run_id) === Number(state.activeRunId) ? 0 : 1;
    const br = Number(b.first_run_id) === Number(state.activeRunId) ? 0 : 1;
    if (ar !== br) return ar - br;
    const at = parseDate(a.last_seen_at)?.getTime() || 0;
    const bt = parseDate(b.last_seen_at)?.getTime() || 0;
    if (at !== bt) return bt - at;
    return Number(b.id) - Number(a.id);
  });
  return list;
}

function relationsForScope() {
  // 关系是「这一轮」里串出来的；切到全部线索时不要偷偷换成别轮的关系。
  return state.relations.filter(r => Number(r.run_id) === Number(state.activeRunId));
}

/* ------------------------------ 渲染：方向栏 ------------------------------ */

function renderDirections() {
  const list = $('#directionList');
  const count = $('#directionCount');
  if (!list) return;

  const hadFocus = list.contains(document.activeElement);
  const focusId = document.activeElement?.closest?.('[data-select]')?.dataset.select || null;
  const scrollTop = list.scrollTop;
  const scrollLeft = list.scrollLeft;

  const dirs = state.directions;
  const clueTotal = dirs.reduce((n, d) => n + (Number(d.finding_count) || 0), 0);
  const dueTotal = dirs.filter(d => !!d.due || (d.enabled && !d.last_run_at)).length;
  const runTotal = dirs.reduce((n, d) => n + (Number(d.run_count) || 0), 0);

  if (count) count.textContent = String(dirs.length);
  const clueEl = $('#railClueCount');
  const dueEl = $('#railDueCount');
  const runEl = $('#railRunCount');
  if (clueEl) clueEl.textContent = String(clueTotal);
  if (dueEl) {
    dueEl.textContent = String(dueTotal);
    dueEl.closest('.rail-stat')?.classList.toggle('is-alert', dueTotal > 0);
  }
  if (runEl) runEl.textContent = String(runTotal);

  if (!dirs.length) {
    list.innerHTML = '<p class="direction-empty">' +
      (state.directionsLoaded
        ? '还没有方向。在下方输入一个长期关注的主题。'
        : '方向列表还没有读到。确认本地服务在运行，然后刷新页面。') +
      '</p>';
    return;
  }

  list.innerHTML = dirs.map(d => {
    const active = Number(d.id) === Number(state.directionId);
    let stateClass = '';
    let stateText = '';
    if (!d.enabled) {
      stateClass = ' paused';
      stateText = '已暂停';
    } else if (!d.last_run_at) {
      stateClass = ' due';
      stateText = '未探索';
    } else if (d.due) {
      stateClass = ' due';
      stateText = '待检查';
    }

    const meta = [];
    if (Number(d.finding_count) > 0) meta.push(Number(d.finding_count) + ' 条线索');
    if (Number(d.run_count) > 0) meta.push(Number(d.run_count) + ' 轮');
    if (d.last_run_at) meta.push(dateStamp(d.last_run_at));
    if (!meta.length) meta.push('尚未探索');

    return '<div class="dir-row' + (active ? ' active' : '') + '" data-id="' + Number(d.id) + '">' +
      '<button type="button" class="dir-main" data-select="' + Number(d.id) + '"' +
        (active ? ' aria-current="page"' : '') + '>' +
        '<span class="dir-top">' +
          '<span class="dir-no">No.' + pad3(d.id) + '</span>' +
          (stateText ? '<span class="dir-state' + stateClass + '">' + stateText + '</span>' : '') +
        '</span>' +
        '<span class="dir-name" title="' + escapeHtml(d.name) + '">' + escapeHtml(d.name) + '</span>' +
        '<span class="dir-meta">' +
          meta.map(item => '<span>' + escapeHtml(item) + '</span>').join('') +
        '</span>' +
      '</button>' +
      '<button type="button" class="dir-menu" data-menu="' + Number(d.id) + '"' +
        ' aria-label="设置方向 ' + escapeHtml(d.name) + '">⋯</button>' +
    '</div>';
  }).join('');

  // 方向列表每次重绘都会换掉按钮；把键盘焦点放回同一行，避免焦点掉到 body。
  if (hadFocus) {
    const target = list.querySelector('[data-select="' + (focusId || state.directionId) + '"]');
    if (target) target.focus({ preventScroll: true });
    else list.scrollTop = scrollTop;
  }
  if (!hadFocus) {
    list.scrollTop = scrollTop;
    list.scrollLeft = scrollLeft;
  }
}

function revealActiveDirection() {
  const list = $('#directionList');
  const row = list && list.querySelector('.dir-row.active');
  if (!list || !row) return;
  const lr = list.getBoundingClientRect();
  const ar = row.getBoundingClientRect();
  if (ar.left < lr.left || ar.right > lr.right) {
    list.scrollLeft += ar.left - lr.left - 8;
  }
  if (ar.top < lr.top || ar.bottom > lr.bottom) {
    list.scrollTop += ar.top - lr.top - 4;
  }
}

/* ------------------------------ 渲染：头部 ------------------------------ */

function renderHeader() {
  const d = currentDirection();
  const title = $('#directionTitle');
  const intent = $('#directionIntent');
  const runSelect = $('#runSelect');
  const runWrap = $('#runSelectWrap');
  const no = $('#directionNo');
  const stateEl = $('#directionState');

  if (!d) {
    title.textContent = '尚未选择方向';
    intent.textContent = '';
    runWrap.hidden = true;
    $('#exploreBtn').disabled = true;
    if (no) no.textContent = 'No.---';
    if (stateEl) stateEl.hidden = true;
    document.title = '潜窃 · 自主研究台';
    return;
  }

  title.textContent = d.name;
  title.title = d.name;
  document.title = d.name + ' · 潜窃';
  if (no) no.textContent = 'No.' + pad3(d.id);
  if (stateEl) {
    let label = '';
    let cls = 'ef-state';
    if (!d.enabled) {
      label = '已暂停';
      cls += ' is-hidden';
    } else if (!d.last_run_at) {
      label = '未探索';
      cls += ' is-alert';
    } else if (d.due) {
      label = '待检查';
      cls += ' is-alert';
    }
    stateEl.hidden = !label;
    stateEl.className = cls;
    stateEl.textContent = label;
  }

  if (d.intent) {
    intent.textContent = d.intent;
    intent.title = d.intent;
  } else {
    intent.textContent = '每 ' + Number(d.cadence_hours || 24) + ' 小时自动检查，' +
      (d.enabled ? '已启用' : '已暂停');
    intent.title = '';
  }

  if (state.runs.length) {
    runWrap.hidden = false;
    runSelect.innerHTML = state.runs.map(r => {
      // 下拉宽度有限，只留日期；完整时间在下方 RUN 条里。
      const label = 'RUN ' + pad3(r.id) + ' / ' + dateStamp(r.started_at) +
        (r.mode === 'followup' ? ' / 追问' : '') +
        (r.status && r.status !== 'done' ? ' / ' + statusText(r.status) : '');
      return '<option value="' + Number(r.id) + '">' + escapeHtml(label) + '</option>';
    }).join('');
    if (state.activeRunId) runSelect.value = String(state.activeRunId);
  } else {
    runWrap.hidden = true;
    runSelect.innerHTML = '';
  }
  updateExploreControls();
}

function renderRunMeta() {
  const run = currentRun();
  const meta = $('#runMeta');
  const reason = $('#planReason');
  const stateEl = $('#runState');
  const strip = $('#runStrip');
  if (!run) {
    if (strip) strip.hidden = true;
    meta.innerHTML = '';
    reason.textContent = '';
    stateEl.hidden = true;
    return;
  }
  if (strip) strip.hidden = false;

  const stats = run.stats || {};
  const figures = [
    [Number(run.new_count) || 0, 'NEW', '新线索'],
    [Number(run.relation_count) || 0, 'REL', '关系'],
    [Number(stats.pages) || 0, 'SRC', '来源'],
    [Number(stats.queries) || 0, 'QRS', '查询']
  ];

  meta.innerHTML =
    '<div class="run-id">' +
      '<span class="ef-tag">RUN ' + pad3(run.id) + '</span>' +
      (run.started_at ? '<span class="ef-field">' + escapeHtml(dateTimeStamp(run.started_at)) + '</span>' : '') +
      '<span class="ef-field">' + (run.trigger === 'auto' ? '后台探索' : '手动探索') + '</span>' +
      '<span class="ef-field">' + escapeHtml(durationText(stats.direction_seconds || stats.seconds)) + '</span>' +
    '</div>' +
    '<div class="run-figs">' +
      figures.map(fig =>
        '<div class="run-fig">' +
          '<b class="num">' + fig[0] + '</b>' +
          '<span><i>' + fig[1] + '</i>' + fig[2] + '</span>' +
        '</div>'
      ).join('') +
    '</div>';

  let stateLabel = '';
  if (run.status === 'failed') stateLabel = statusText('failed');
  else if (run.status === 'cancelled') stateLabel = statusText('cancelled');
  else if (run.status === 'running') stateLabel = statusText('running');
  else if (stats.degraded) stateLabel = '降级完成';
  stateEl.hidden = !stateLabel;
  stateEl.className = 'ef-state' + (stateLabel ? ' is-alert' : '');
  stateEl.textContent = stateLabel;

  const plan = run.plan || {};
  const planText = plan.reason || '';
  if (run.error) {
    reason.textContent = '失败原因：' + run.error;
  } else if (planText) {
    reason.textContent = '选题依据：' + planText;
  } else {
    reason.textContent = '';
  }
}

/* ------------------------------ 渲染：叙事 ------------------------------ */

function renderAll() {
  syncScope();
  renderHeader();
  renderRunMeta();
  renderNarrative();
  renderRelations();
  renderGaps();
  renderFindings();
  renderLeads();
  renderEvidence();
}

function syncScope() {
  $$('.scope-btn').forEach(btn => {
    const on = btn.dataset.scope === state.scope;
    btn.classList.toggle('active', on);
    btn.setAttribute('aria-pressed', String(on));
  });
}

function renderNarrative() {
  const content = $('#storyContent');
  const loading = $('#stageLoading');
  const empty = $('#stageEmpty');
  const narrative = $('#narrative');
  const angle = $('#angle');
  const run = currentRun();
  const d = currentDirection();

  if (!d) {
    loading.hidden = true;
    content.hidden = true;
    empty.hidden = false;
    $('#emptyTitle').textContent = '还没有选择方向';
    $('#emptyText').textContent = '在下方命令栏里输入一个长期关注的主题，潜窃会开始第一轮探索。';
    return;
  }

  loading.hidden = true;
  empty.hidden = true;
  content.hidden = false;

  const relationsSection = $('#relationsSection');
  const findingsSection = $('#findingsSection');
  if (!run) {
    angle.textContent = '等待第一轮探索';
    relationsSection.hidden = true;
    findingsSection.hidden = true;
    const gapsSection = $('#gapsSection');
    if (gapsSection) gapsSection.hidden = true;
    const relationCount = $('#relationCount');
    const findingCount = $('#findingCount');
    if (relationCount) relationCount.textContent = '0';
    if (findingCount) findingCount.textContent = '0';
    narrative.innerHTML = '<p class="narrative-empty">这个方向还没有探索记录。按「探索一次」，' +
      '潜窃会从最近的本地信息源开始读，并把这一轮的事实、关系和判断理由留在这里。</p>';
    return;
  }

  relationsSection.hidden = false;
  findingsSection.hidden = false;
  angle.textContent = run.angle || d.name;
  angle.title = run.angle || '';

  const text = String(run.narrative || '').trim();
  if (text) {
    narrative.innerHTML = formatNarrative(text);
  } else if (run.status === 'failed') {
    narrative.innerHTML = '<p class="narrative-empty">这一轮没有留下叙事。' +
      escapeHtml(run.error || '探索失败') + '</p>';
  } else {
    narrative.innerHTML = '<p class="narrative-empty">这一轮没有生成叙事。' +
      '线索和证据仍在下面，可以逐条查看。</p>';
  }
  updateCitationSelection();
}

function formatNarrative(text) {
  const parts = String(text).split(/\n{2,}/).map(s => s.trim()).filter(Boolean);
  return parts.map(part => {
    let html = escapeHtml(part).replace(/\n/g, '<br>');
    html = html.replace(/\[F(\d+)\]/g, (_m, raw) => {
      const id = Number(raw);
      const f = state.findingsById.get(id);
      if (!f) return '<span class="cite-missing">F' + id + '</span>';
      const label = f.domain || domainOf(f.page_url) || '来源';
      return '<button type="button" class="cite" data-fid="' + id + '"' +
        ' aria-label="查看线索 F' + id + '，来源 ' + escapeHtml(label) + '"' +
        ' title="F' + id + ' │ ' + escapeHtml(label) + '">F' + id + '</button>';
    });
    return '<p>' + html + '</p>';
  }).join('');
}

function updateCitationSelection() {
  $$('.cite', $('#narrative')).forEach(btn => {
    btn.classList.toggle('active', Number(btn.dataset.fid) === Number(state.selectedFindingId));
  });
}

/* ------------------------------ 渲染：关系 ------------------------------ */

function renderRelations() {
  const list = relationsForScope();
  const box = $('#relationList');
  const count = $('#relationCount');
  if (count) count.textContent = String(list.length);
  if (!box) return;

  if (!list.length) {
    box.innerHTML = '<p class="relation-empty">' +
      (state.scope === 'run'
        ? '这一轮还没有发现跨来源的关系。单篇来源的线索会保留，等下一轮出现后续时再串起来。'
        : '还没有可展示的关系。') +
      '</p>';
    return;
  }

  box.innerHTML = list.map(r => {
    const from = state.findingsById.get(Number(r.from_finding_id));
    const to = state.findingsById.get(Number(r.to_finding_id));
    if (!from || !to) return '';
    const conflict = r.type === '说法冲突';
    const prov = r.provenance || '潜窃推断';
    const showProv = prov !== String(r.type || '');
    const confidence = Number(r.confidence);
    return '<button type="button" class="rel-row' + (conflict ? ' conflict' : '') +
      '" data-from="' + Number(from.id) + '">' +
      '<span class="rel-top">' +
        '<span class="rel-type">' + escapeHtml(r.type || '关联') + '</span>' +
        (showProv
          ? '<span class="rel-prov' + provenanceClass(prov) + '">' + escapeHtml(prov) + '</span>'
          : '') +
        (Number.isFinite(confidence)
          ? '<span class="rel-conf num">' + confidence.toFixed(2) + '</span>' : '') +
      '</span>' +
      '<span class="rel-summary">' + escapeHtml(r.summary || '两条线索被标记为相关。') + '</span>' +
      '<span class="rel-pair">' +
        '<b>F' + Number(from.id) + '</b><span class="arrow">→</span><b>F' + Number(to.id) + '</b>' +
        '<span class="rel-domains">' + escapeHtml(from.domain || domainOf(from.page_url) || '') +
          ' / ' + escapeHtml(to.domain || domainOf(to.page_url) || '') + '</span>' +
      '</span>' +
    '</button>';
  }).join('');
}

/* ------------------------------ 渲染：缺口 ------------------------------ */

function renderGaps() {
  const section = $('#gapsSection');
  const list = $('#gapList');
  const count = $('#gapCount');
  if (!section || !list) return;
  const run = currentRun();
  const gaps = run && run.stats && Array.isArray(run.stats.gaps) ? run.stats.gaps : [];
  section.hidden = !gaps.length;
  if (count) count.textContent = String(gaps.length);
  list.innerHTML = gaps.map(g => '<li>' + escapeHtml(String(g)) + '</li>').join('');
}

/* ------------------------------ 渲染：线索 ------------------------------ */

function renderFindings() {
  const box = $('#findingList');
  if (!box) return;
  const allForRun = findingsForScope();
  const list = state.showAllFindings ? allForRun : allForRun.slice(0, 40);
  const countEl = $('#findingCount');
  if (countEl) countEl.textContent = String(allForRun.length);

  // 分层先给结论强度，再逐条列证据：多源印证 / 单一来源 / 视频说法 / 观点。
  const layerCounts = { verified: 0, single_source: 0, video_claim: 0, opinion: 0 };
  for (const f of allForRun) {
    if (Object.prototype.hasOwnProperty.call(layerCounts, f.layer)) layerCounts[f.layer]++;
  }
  const layerBox = $('#layerSummary');
  if (layerBox) {
    const parts = [];
    if (layerCounts.verified)
      parts.push('<span class="layer-pill is-verified">多源印证 <b class="num">' +
        layerCounts.verified + '</b></span>');
    if (layerCounts.single_source)
      parts.push('<span class="layer-pill">单一来源 <b class="num">' +
        layerCounts.single_source + '</b></span>');
    if (layerCounts.video_claim)
      parts.push('<span class="layer-pill is-video">视频说法 <b class="num">' +
        layerCounts.video_claim + '</b></span>');
    if (layerCounts.opinion)
      parts.push('<span class="layer-pill is-opinion">观点 <b class="num">' +
        layerCounts.opinion + '</b></span>');
    layerBox.hidden = !parts.length;
    layerBox.innerHTML = parts.join('');
  }

  if (!allForRun.length) {
    if (state.scope === 'run' && state.findings.length) {
      box.innerHTML = '<p class="finding-empty">这一轮没有新线索。' +
        '<button type="button" data-switch-all>看这个方向的全部 ' +
        state.findings.length + ' 条线索</button></p>';
    } else {
      box.innerHTML = '<p class="finding-empty">' +
        (state.exploring ? '正在读取信息源……' : '这个方向还没有可展示的线索。') +
        '</p>';
    }
    return;
  }

  box.innerHTML = list.map(f => {
    const selected = Number(f.id) === Number(state.selectedFindingId);
    const domain = f.domain || domainOf(f.page_url) || '来源';
    const when = dateStamp(f.event_date || f.last_seen_at);
    const video = f.video && typeof f.video === 'object' ? f.video : null;
    const isVideo = Boolean(f.is_video || video || String(f.source_label || '') === '视频平台');
    const videoLabel = isVideo
      ? videoPlatformName(video, f.page_url) +
        (video && video.authority_label ? ' · ' + String(video.authority_label) : '')
      : '';
    // 纯视频不能被当成多来源；评论争议是提醒，不是删除按钮。
    const multi = Number(f.source_count) > 1 && !f.video_only;
    const disputed = Boolean(video && video.comment_disputed);
    const lane = f.lane === 'main' ? 'main' : (f.lane === 'side' ? 'side' : '');
    const layerPill =
      f.layer === 'verified' ? '<span class="f-verified">多源印证</span>' :
      f.layer === 'video_claim' ? '<span class="f-video-claim">视频说法 · 待核</span>' :
      f.layer === 'opinion' ? '<span class="f-opinion">观点 · 未核实</span>' :
      f.layer === 'single_source' ? '<span class="f-single">单一来源</span>' : '';
    return '<button type="button" class="finding-row' + (selected ? ' selected' : '') +
      '" data-fid="' + Number(f.id) + '">' +
      '<span class="f-id">F' + Number(f.id) + '</span>' +
      '<span class="f-main">' +
        '<span class="f-text">' + escapeHtml(f.text || '') + '</span>' +
        '<span class="f-sub">' +
          (lane ? '<span class="f-lane' + (lane === 'side' ? ' side' : '') + '">' +
            (lane === 'main' ? '主轴' : '旁线') + '</span>' : '') +
          (videoLabel ? '<span class="f-video">' + escapeHtml(videoLabel) + '</span>' : '') +
          '<span>' + escapeHtml(domain) + '</span>' +
          (when ? '<span>' + escapeHtml(when) + '</span>' : '') +
          (multi ? '<span class="multi">' + Number(f.source_count) + ' 个来源</span>' : '') +
          layerPill +
          (disputed ? '<span class="f-comment-flag">评论有争议</span>' : '') +
        '</span>' +
      '</span>' +
      (f.provenance ? '<span class="f-prov">' + escapeHtml(f.provenance) + '</span>' : '') +
    '</button>';
  }).join('');

  if (!state.showAllFindings && allForRun.length > 40) {
    box.insertAdjacentHTML('beforeend',
      '<p class="finding-empty">只显示最近 40 条。' +
      '<button type="button" data-show-more>显示全部 ' + allForRun.length + ' 条</button></p>');
  }
}

/* 未核验摘要：只展示标题、域名和页面摘要；没有事实标签，也不能点进证据台。 */
function renderLeads() {
  const section = $('#leadsSection');
  const box = $('#leadList');
  if (!section || !box) return;
  const leads = Array.isArray(state.leads) ? state.leads : [];
  const count = $('#leadCount');
  if (count) count.textContent = String(leads.length);
  section.hidden = !leads.length;
  if (!leads.length) { box.innerHTML = ''; return; }

  box.innerHTML = leads.slice(0, 30).map(l => {
    const domain = l.domain || domainOf(l.url) || '来源';
    const when = dateStamp(l.fetched_at);
    const url = String(l.url || '');
    const href = /^https?:\/\//i.test(url) ? url : '';
    const inner =
      '<span class="lead-main">' +
        '<span class="lead-title">' + escapeHtml(l.title || url || '未命名页面') + '</span>' +
        (l.summary ? '<span class="lead-summary">' + escapeHtml(l.summary) + '</span>' : '') +
        '<span class="lead-meta">' +
          (l.is_video ? '<span class="lead-video">视频 / 待核</span>' : '') +
          '<span>' + escapeHtml(domain) + '</span>' +
          (when ? '<span>' + escapeHtml(when) + '</span>' : '') +
        '</span>' +
      '</span>';
    return href
      ? '<a class="lead-row" href="' + escapeHtml(href) + '" target="_blank" rel="noopener noreferrer">' +
          inner + '</a>'
      : '<div class="lead-row">' + inner + '</div>';
  }).join('');
  if (leads.length > 30) {
    box.insertAdjacentHTML('beforeend',
      '<p class="lead-empty">只显示 30 条未核验摘要，其余留在本轮检索记录里。</p>');
  }
}

/* ------------------------------ 选择线索与证据 ------------------------------ */

function selectFinding(id, opts = {}) {
  id = Number(id);
  const finding = state.findingsById.get(id);
  if (!finding) return;
  const same = id === Number(state.selectedFindingId);
  if (!same) {
    state.askController?.abort();
    state.askController = null;
    state.askStreaming = false;
    state.askOpen = false;
    state.askToken++;
    state.askAllowLogin = false;
  }
  state.selectedFindingId = id;
  updateCitationSelection();
  $$('.finding-row').forEach(row => {
    row.classList.toggle('selected', Number(row.dataset.fid) === id);
  });

  if (same && state.evidence) {
    if (opts.openDrawer) openDrawer();
    return;
  }
  loadEvidence(id);
  if (opts.openDrawer) openDrawer();
}

function clearEvidence() {
  // 先让在途请求作废，再清界面；否则慢响应回来会把旧证据重新填上。
  state.evidenceToken++;
  state.evidenceLoading = false;
  state.evidenceController?.abort();
  state.evidenceController = null;
  state.askController?.abort();
  state.askController = null;
  state.askToken++;
  state.selectedFindingId = null;
  state.evidence = null;
  state.evidenceError = '';
  state.askMessages = [];
  state.askOpen = false;
  state.askStreaming = false;
  state.askAllowLogin = false;
  renderEvidence();
  renderAsk();
  updateCitationSelection();
  $$('.finding-row').forEach(row => row.classList.remove('selected'));
}

async function loadEvidence(id) {
  id = Number(id);
  const token = ++state.evidenceToken;
  state.evidenceController?.abort();
  state.evidenceController = null;

  if (state.evidenceCache.has(id)) {
    state.evidence = state.evidenceCache.get(id);
    state.evidenceLoading = false;
    state.evidenceError = '';
    state.askMessages = (state.evidence.explain_history || []).slice();
    state.askOpen = false;
    renderEvidence();
    renderAsk();
    return;
  }

  const controller = new AbortController();
  state.evidenceController = controller;
  state.evidence = null;
  state.evidenceLoading = true;
  state.evidenceError = '';
  state.askMessages = [];
  state.askOpen = false;
  renderEvidence();
  renderAsk();

  try {
    const bundle = await api('/api/findings/' + id, { signal: controller.signal });
    if (token !== state.evidenceToken) return;
    state.evidenceCache.set(id, bundle);
    state.evidence = bundle;
    state.evidenceLoading = false;
    state.askMessages = (bundle.explain_history || []).slice();
    state.askOpen = false;
    renderEvidence();
    renderAsk();
  } catch (err) {
    if (token !== state.evidenceToken) return;
    if (err && err.name === 'AbortError') return;
    state.evidenceLoading = false;
    state.evidenceError = err.message || '读取证据失败';
    renderEvidence();
    renderAsk();
  } finally {
    if (state.evidenceController === controller) state.evidenceController = null;
  }
}

function renderStageLoading() {
  $('#stageLoading').hidden = false;
  $('#stageEmpty').hidden = true;
  $('#storyContent').hidden = true;
}

function renderStageError(message) {
  $('#stageLoading').hidden = true;
  $('#storyContent').hidden = true;
  const empty = $('#stageEmpty');
  empty.hidden = false;
  $('#emptyTitle').textContent = '读取失败';
  $('#emptyText').textContent = message + ' 确认 backend 正在运行，然后刷新页面。';
}

function renderNoDirection() {
  state.thread = null;
  state.runs = [];
  state.findings = [];
  state.findingsById = new Map();
  state.relations = [];
  state.activeRunId = null;
  state.selectedFindingId = null;
  $('#stageLoading').hidden = true;
  const content = $('#storyContent');
  const empty = $('#stageEmpty');
  content.hidden = true;
  empty.hidden = false;
  $('#emptyTitle').textContent = '还没有方向';
  $('#emptyText').textContent = '在下方命令栏输入一个长期关注的主题，例如「游戏」「AI 工具」「芯片供应链」。';
  $('#directionTitle').textContent = '尚未选择方向';
  $('#directionIntent').textContent = '';
  $('#runSelectWrap').hidden = true;
  $('#runStrip').hidden = true;
  $('#exploreBtn').disabled = true;
  $('#directionNo').textContent = 'No.---';
  $('#directionState').hidden = true;
  $('#relationCount').textContent = '0';
  $('#findingCount').textContent = '0';
  document.title = '潜窃 · 自主研究台';
  clearEvidence();
}

/* ------------------------------ 渲染：证据台 ------------------------------ */

function renderEvidence() {
  const body = $('#evidenceBody');
  if (!body) return;

  if (state.evidenceLoading) {
    body.innerHTML = '<div class="evidence-empty">' +
      '<div class="ef-progress is-unknown" aria-hidden="true"><i></i></div>' +
      '<p><span class="ef-eyebrow">// Reading</span><br>正在读取原文依据…</p></div>';
    return;
  }
  if (state.evidenceError) {
    body.innerHTML = '<div class="evidence-empty">' +
      '<span class="ef-eyebrow">// Error</span>' +
      '<p>' + escapeHtml(state.evidenceError) + '</p>' +
      '<button type="button" class="ef-btn small" data-retry-evidence>重试</button></div>';
    return;
  }
  if (!state.evidence) {
    body.innerHTML = '<div class="evidence-empty">' +
      '<span class="ef-eyebrow">// Standby</span>' +
      '<p>选中一条线索，查看它的原文依据、关系时间链和潜窃当时的判断过程。</p></div>';
    return;
  }

  const bundle = state.evidence;
  const f = bundle.finding || {};
  const evs = Array.isArray(bundle.evidence) ? bundle.evidence : [];
  const rels = Array.isArray(bundle.relations) ? bundle.relations : [];
  const timeline = Array.isArray(bundle.timeline) ? bundle.timeline : [];
  const traces = Array.isArray(bundle.traces) ? bundle.traces : [];

  const pills = [
    '<span class="ev-pill accent">' + escapeHtml(f.provenance || '来源待核') + '</span>'
  ];
  if (Number.isFinite(Number(f.confidence))) {
    pills.push('<span class="ev-pill num">置信 ' + Number(f.confidence).toFixed(2) + '</span>');
  }
  if (f.source_label) {
    pills.push('<span class="ev-pill src-t' + Number(f.source_tier || 2) + '">' +
      escapeHtml(f.source_label) + '</span>');
  }
  if (Number(f.source_count) > 1 && !f.video_only) {
    pills.push('<span class="ev-pill">' + Number(f.source_count) + ' 个来源</span>');
  }
  if (f.video_only) {
    pills.push('<span class="ev-pill warn">仅视频 · 未获文本印证</span>');
  }
  if (f.video && f.video.comment_disputed) {
    pills.push('<span class="ev-pill warn">评论有争议</span>');
  }
  if (f.provenance === '潜窃推断') pills[0] = '<span class="ev-pill model">潜窃推断</span>';

  let html = '<div class="ev-top">' +
    '<span class="ef-eyebrow">// Finding</span>' +
    '<span class="ev-id">F' + Number(f.id || state.selectedFindingId) + '</span>' +
    pills.join('') +
  '</div>' +
  '<h2 class="ev-claim">' + escapeHtml(f.text || '') + '</h2>' +
  '<div class="ev-sub">' +
    (f.event_date ? '<span>事件日期 ' + escapeHtml(dateStamp(f.event_date)) + '</span>' : '') +
    (f.first_seen_at ? '<span>首次记录 ' + escapeHtml(dateTimeStamp(f.first_seen_at)) + '</span>' : '') +
  '</div>';

  html += '<div class="ev-block"><h3><span class="ef-eyebrow">// Evidence</span>原文依据</h3>';
  if (!evs.length) {
    html += '<p class="evidence-empty">没有留下原文引文。这条线索可能来自旧版本数据。</p>';
  } else {
    evs.slice(0, 3).forEach(ev => {
      const href = safeUrl(ev.url);
      const domain = ev.domain || domainOf(ev.url) || '来源';
      const srcTier = Number(ev.source_tier);
      const srcLabel = ev.source_label
        ? '<span class="ev-tier src-t' + (Number.isFinite(srcTier) ? srcTier : 2) + '">' +
            escapeHtml(ev.source_label) + '</span>'
        : '';
      html += '<div class="ev-evidence">' +
        '<div class="ev-source">' +
          '<span class="ev-source-main">' +
            (href ? '<a href="' + escapeHtml(href) + '" target="_blank" rel="noopener noreferrer">' +
              escapeHtml(domain) + '<svg class="icon" aria-hidden="true"><use href="#i-external"></use></svg></a>'
              : '<span>' + escapeHtml(domain) + '</span>') +
            srcLabel +
          '</span>' +
          (ev.page_published ? '<span>' + escapeHtml(dateStamp(ev.page_published)) + '</span>' : '') +
        '</div>' +
        (ev.title ? '<p class="ev-source-title">' +
          (href ? '<a href="' + escapeHtml(href) + '" target="_blank" rel="noopener noreferrer">' +
            escapeHtml(ev.title) + '</a>' : escapeHtml(ev.title)) + '</p>' : '') +
        '<blockquote class="ev-quote">“' + escapeHtml(ev.quote || '') + '”' +
          '<footer>' + escapeHtml(ev.page_author || '') +
            (ev.run_id ? (ev.page_author ? ' │ ' : '') + 'RUN ' + pad3(ev.run_id) : '') + '</footer>' +
        '</blockquote>' +
        (ev.video ? renderVideoEvidence(ev.video) : '') +
      '</div>';
    });
    if (evs.length > 3) {
      html += '<p class="evidence-empty">还有 ' + (evs.length - 3) + ' 条来源，追问时可以继续核对。</p>';
    }
  }
  html += '</div>';

  if (rels.length) {
    html += '<div class="ev-block"><h3><span class="ef-eyebrow">// Relations</span>和谁有关</h3><div class="ev-relations">';
    rels.forEach(rel => {
      const other = rel.other || {};
      const quotes = Array.isArray(rel.evidence) ? rel.evidence : [];
      const quote = quotes.find(q => q && q.quote);
      const prov = rel.provenance || '';
      const showProv = prov && prov !== String(rel.type || '');
      html += '<button type="button" class="ev-rel" data-evidence-id="' + Number(other.id || 0) + '">' +
        '<span class="rel-top">' +
          '<span class="rel-type">' + escapeHtml(rel.type || '关联') + '</span>' +
          (showProv
            ? '<span class="rel-prov' + provenanceClass(prov) + '">' + escapeHtml(prov) + '</span>'
            : '') +
          (quotes.length ? '<span class="ev-rel-count">' + quotes.length + ' 条对照</span>' : '') +
        '</span>' +
        '<p>' + escapeHtml(rel.summary || other.text || '') + '</p>' +
        (quote ? '<span class="ev-rel-quote">“' + escapeHtml(truncate(quote.quote, 150)) + '”</span>' : '') +
      '</button>';
    });
    html += '</div></div>';
  }

  if (timeline.length) {
    html += '<div class="ev-block"><h3><span class="ef-eyebrow">// Timeline</span>时间链</h3><div class="timeline">';
    timeline.slice().sort((a, b) => String(a.date || '').localeCompare(String(b.date || '')))
      .forEach(item => {
        html += '<div class="tl-item">' +
          '<span class="tl-date">' + escapeHtml(dateStamp(item.date)) + '</span>' +
          '<span class="tl-text">' + escapeHtml(item.text || '') + '</span>' +
        '</div>';
      });
    html += '</div></div>';
  }

  if (traces.length) {
    html += '<div class="ev-block"><details class="trace-details">' +
      '<summary><span><span class="ef-eyebrow">// Trace</span> 计算轨迹（' +
        traces.length + ' 步）</span></summary><div class="trace-list">';
    traces.slice(0, 14).forEach(t => {
      const stepLabels = {
        plan: '选题', research: '检索', search: '检索', fetch: '读页面',
        extract: '抽事实', verify: '核对', relation: '找关系', relations: '关系汇总',
        narrative: '写叙事', run: '运行', gate: '相关性'
      };
      html += '<div class="trace-item">' +
        '<span class="trace-step">' + escapeHtml(stepLabels[t.step] || t.step || '步骤') + '</span>' +
        '<span class="trace-detail">' + escapeHtml(t.detail || '') +
          (t.created_at ? '<span class="trace-time">' + escapeHtml(clockOf(t.created_at)) + '</span>' : '') +
        '</span>' +
      '</div>';
    });
    html += '</div></details></div>';
  }

  body.innerHTML = html;
  const scroll = $('#evidenceScroll');
  if (scroll) scroll.scrollTop = 0;
  renderAsk();
}

/* ------------------------------ 追问 ------------------------------ */

function renderAsk() {
  const input = $('#askInput');
  const send = $('#askSend');
  const stop = $('#askStop');
  const log = $('#askLog');
  const toggle = $('#askToggle');
  const has = !!state.selectedFindingId;
  const hasMessages = state.askMessages.length > 0;
  const loginReady = !!(state.browser && state.browser.login_profile);
  if (!loginReady) state.askAllowLogin = false;
  input.disabled = !has || state.askStreaming;
  send.disabled = !has || state.askStreaming || !input.value.trim();
  if (stop) stop.hidden = !state.askStreaming;

  const note = $('#askNote');
  if (note) {
    note.textContent = state.askMode === 'evidence'
      ? '只读已有证据 / 不发起检索'
      : (state.askMode === 'research'
          ? '重新检索 / 跳过已读页面'
          : '默认匿名 / 自动判断是否查新');
  }
  $$('.ask-mode-btn').forEach(btn => {
    const on = (btn.dataset.askMode || 'auto') === state.askMode;
    btn.classList.toggle('is-on', on);
    btn.setAttribute('aria-pressed', String(on));
    btn.disabled = !has || state.askStreaming;
  });
  const login = $('#askLogin');
  const loginWrap = $('#askLoginWrap');
  if (login) {
    login.checked = loginReady && state.askAllowLogin;
    login.disabled = !has || state.askStreaming || !loginReady;
  }
  if (loginWrap) {
    loginWrap.classList.toggle('is-off', !loginReady);
    loginWrap.title = loginReady
      ? '只影响本轮追问；搜索本身仍然匿名。'
      : '先在右上角视频登录态设置里打开总开关。';
  }

  if (toggle) {
    const visible = hasMessages || state.askOpen;
    const count = state.askMessages.filter(m => m.role === 'user').length;
    toggle.hidden = !visible;
    toggle.textContent = state.askOpen ? '收起' : (count ? '记录 ' + count : '记录');
    toggle.setAttribute('aria-expanded', String(state.askOpen));
  }

  if (!has) {
    log.hidden = false;
    log.innerHTML = '<p class="ask-hint">选中一条线索后，可以在这里追问它的依据、时间链和关系。</p>';
    return;
  }

  if (!state.askOpen && !state.askStreaming) {
    log.hidden = true;
    return;
  }
  log.hidden = false;

  if (!state.askMessages.length) {
    log.innerHTML = '<p class="ask-hint">可追问：这条线索的依据是什么？它和另一条为什么有关？现在有没有新消息？</p>';
    return;
  }

  log.innerHTML = state.askMessages.map(m => {
    const role = m.role === 'user' ? 'user' : (m.role === 'error' ? 'error' : 'assistant');
    const who = role === 'user' ? '你' : (role === 'error' ? '错误' : '潜窃');
    const streaming = m.streaming ? ' streaming' : '';
    const content = role === 'assistant'
      ? renderAskTrace(m) + formatExplain(m.content || '') + renderAskResult(m.meta)
      : escapeHtml(m.content || '');
    return '<div class="ask-msg ' + role + streaming + '">' +
      '<span class="who">' + escapeHtml(who) + '</span>' +
      content +
    '</div>';
  }).join('');
  log.scrollTop = log.scrollHeight;
}

function renderAskTrace(m) {
  const logs = Array.isArray(m.logs) ? m.logs : [];
  if (!logs.length) return '';
  const lines = logs.slice(-40).map(line =>
    '<span class="ask-trace-line">' + escapeHtml(line) + '</span>').join('');
  const body = '<div class="ask-trace">' + lines + '</div>';
  if (m.streaming) return body;
  return '<details class="ask-trace-wrap"><summary>检索过程 ' + logs.length + ' 步</summary>' +
    body + '</details>';
}

function renderAskResult(meta) {
  if (!meta || !(meta.direction_run_id || meta.research_run_id)) return '';
  const newCount = Number(meta.new_count || 0);
  const reinforced = Number(meta.reinforced_count || 0);
  const login = meta.login_allowed
    ? (meta.login_used ? '已用登录态' : '允许登录 / 未用到')
    : '匿名检索';
  let html = '<div class="ask-result">' +
    '<span class="ask-badge">查新</span>' +
    '<span class="ask-stat">新增 ' + newCount + '</span>' +
    '<span class="ask-stat">补强 ' + reinforced + '</span>' +
    '<span class="ask-stat">' + escapeHtml(login) + '</span>' +
    '</div>';
  const plan = meta.plan && typeof meta.plan === 'object' ? meta.plan : {};
  const subs = Array.isArray(plan.subquestions) ? plan.subquestions : [];
  if (subs.length) {
    const planner = plan.planner === 'local' ? '本地拆题'
      : (plan.planner === 'cloud' ? '云端拆题' : '规则拆题');
    html += '<details class="ask-plan"><summary>' + escapeHtml(planner) + ' / ' +
      subs.length + ' 个子问题</summary><div class="ask-plan-list">';
    subs.slice(0, 6).forEach(sq => {
      if (!sq || typeof sq !== 'object') return;
      const kind = String(sq.kind || '');
      const q = String(sq.q || '');
      html += '<span class="ask-plan-item">' +
        (kind ? '<b class="ask-kind">' + escapeHtml(kind) + '</b>' : '') +
        escapeHtml(q) + '</span>';
    });
    html += '</div></details>';
  }
  return html;
}

// 追问回答里模型常用 Markdown。这里只认标题、列表、粗体和行内代码，
// 先转义再解析，避免把证据文本当 HTML 执行。
function formatExplain(text) {
  const escaped = escapeHtml(text);
  const lines = escaped.split('\n');
  let html = '';
  let inList = false;
  const closeList = () => { if (inList) { html += '</div>'; inList = false; } };

  for (const raw of lines) {
    const line = raw.trim();
    if (!line) { closeList(); html += '<span class="md-gap"></span>'; continue; }
    const heading = line.match(/^#{1,4}\s+(.+)$/);
    if (heading) {
      closeList();
      html += '<span class="md-head">' + inlineExplain(heading[1]) + '</span>';
      continue;
    }
    const bullet = line.match(/^(?:[-*])\s+(.+)$/);
    if (bullet) {
      if (!inList) { html += '<div class="md-list">'; inList = true; }
      html += '<span class="md-item">' + inlineExplain(bullet[1]) + '</span>';
      continue;
    }
    const numbered = line.match(/^(\d+)[.)]\s+(.+)$/);
    if (numbered) {
      if (!inList) { html += '<div class="md-list">'; inList = true; }
      html += '<span class="md-item"><b class="md-num">' + numbered[1] + '.</b> ' +
        inlineExplain(numbered[2]) + '</span>';
      continue;
    }
    closeList();
    html += '<span class="md-line">' + inlineExplain(line) + '</span>';
  }
  closeList();
  return html;
}

function inlineExplain(text) {
  return text
    .replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>')
    .replace(/`([^`]+)`/g, '<code>$1</code>');
}

async function sendAsk(event) {
  event.preventDefault();
  const input = $('#askInput');
  const question = input.value.trim();
  const id = Number(state.selectedFindingId);
  if (!question || !id || state.askStreaming) return;

  state.askController?.abort();
  const controller = new AbortController();
  state.askController = controller;
  const token = ++state.askToken;
  const loginReady = !!(state.browser && state.browser.login_profile);
  const allowLogin = loginReady && state.askAllowLogin;

  state.askMessages.push({ role: 'user', content: question });
  const assistant = { role: 'assistant', content: '', streaming: true, logs: [] };
  state.askMessages.push(assistant);
  state.askStreaming = true;
  state.askOpen = true;
  // 登录许可只对这一次追问有效，发完立即回到匿名默认。
  state.askAllowLogin = false;
  input.value = '';
  renderAsk();

  let streamError = '';
  try {
    await streamSSE('/api/findings/' + id + '/explain', {
      question,
      mode: state.askMode,
      allow_video_login: allowLogin
    }, ev => {
      if (token !== state.askToken) return;
      if (typeof ev.log === 'string' && ev.log) {
        assistant.logs.push(ev.log);
        renderAsk();
      }
      if (typeof ev.delta === 'string' && ev.delta) {
        assistant.content += ev.delta;
        renderAsk();
      }
      if (ev.error) streamError = String(ev.error);
      if (ev.done) {
        assistant.streaming = false;
        if (ev.result && typeof ev.result === 'object') assistant.meta = ev.result;
      }
    }, controller.signal);
    if (token !== state.askToken) return;
    assistant.streaming = false;
    if (streamError) throw new ApiError(streamError, 0);
    if (!assistant.content.trim()) {
      state.askMessages.pop();
      state.askMessages.push({ role: 'error', content: '模型没有返回内容。' });
    }
    syncAskCache();
    if (assistant.meta && assistant.meta.direction_run_id) {
      const n = Number(assistant.meta.new_count || 0);
      const r = Number(assistant.meta.reinforced_count || 0);
      toast(n || r
        ? '追问完成：新增 ' + n + ' 条，补强 ' + r + ' 条'
        : '追问完成：本轮没有新增线索');
      refreshAfterFollowup(Number(state.directionId),
        Number(assistant.meta.direction_run_id)).catch(() => {});
    }
  } catch (err) {
    if (err && err.name === 'AbortError') return;
    if (token !== state.askToken) return;
    assistant.streaming = false;
    if (!assistant.content.trim() && !assistant.logs.length) state.askMessages.pop();
    state.askMessages.push({ role: 'error', content: err.message || '追问失败' });
  } finally {
    if (token === state.askToken) {
      state.askStreaming = false;
      state.askController = null;
      renderAsk();
    }
  }
}

async function refreshAfterFollowup(directionId, followupRunId) {
  if (!directionId) return;
  const thread = await api('/api/directions/' + directionId + '/thread?limit=12');
  if (Number(state.directionId) !== Number(directionId)) return;
  // 用户原本就在看最新一轮时，跟着追问切到新轮次，好让新增/补强线索直接出现在「本轮」；
  // 如果用户正回看旧轮次，就留在原处，只刷新数据。
  const wasLatest = !state.activeRunId
    || (state.runs.length && Number(state.activeRunId) === Number(state.runs[0].id));
  state.thread = thread;
  state.runs = (Array.isArray(thread.runs) ? thread.runs.slice() : [])
    .sort((a, b) => Number(b.id) - Number(a.id));
  state.findings = Array.isArray(thread.findings) ? thread.findings : [];
  state.relations = Array.isArray(thread.relations) ? thread.relations : [];
  state.traces = Array.isArray(thread.traces) ? thread.traces : [];
  state.leads = Array.isArray(thread.leads) ? thread.leads : [];
  state.findingsById = new Map(state.findings.map(f => [Number(f.id), f]));
  const has = id => state.runs.some(r => Number(r.id) === Number(id));
  const followup = Number(followupRunId) || 0;
  if (followup && has(followup) && (wasLatest || !has(state.activeRunId))) {
    state.activeRunId = followup;
  } else if (!has(state.activeRunId)) {
    state.activeRunId = state.runs.length ? Number(state.runs[0].id) : null;
  }
  await loadDirections();
  if (Number(state.directionId) !== Number(directionId)) return;
  renderAll();
}

function stopAsk() {
  if (!state.askStreaming) return;
  state.askToken++;
  state.askController?.abort();
  state.askController = null;
  state.askStreaming = false;
  const last = state.askMessages[state.askMessages.length - 1];
  if (last && last.role === 'assistant') {
    last.streaming = false;
    if (!last.content.trim() && !(last.logs || []).length) state.askMessages.pop();
  }
  renderAsk();
}

function syncAskCache() {
  if (!state.evidence) return;
  state.evidence.explain_history = state.askMessages
    .filter(m => m.role === 'user' || m.role === 'assistant')
    .map(m => ({ role: m.role, content: m.content }));
  const id = Number(state.selectedFindingId);
  if (state.evidenceCache.has(id)) {
    state.evidenceCache.get(id).explain_history = state.evidence.explain_history;
  }
}

/* ------------------------------ 探索 ------------------------------ */

async function exploreDirection() {
  const id = Number(state.directionId);
  if (!id || state.exploring) return false;
  if (!state.connected) {
    toast('本地服务没有连接，先确认后端在运行。', 'error');
    return false;
  }
  if (state.busy) {
    toast('已有一轮探索正在进行，先等它结束。', 'error');
    return false;
  }

  state.exploring = true;
  state.taskDone = false;
  state.exploreLogs = [];
  state.taskOpen = false;
  state.busy = true;
  let stillBusy = false;
  const strip = $('#taskStrip');
  strip.hidden = false;
  strip.classList.remove('done', 'error');
  $('#taskLog').hidden = true;
  $('#taskToggle').setAttribute('aria-expanded', 'false');
  updateTaskStrip('正在准备这一轮探索…');
  announceRun('开始探索：' + (currentDirection()?.name || '当前方向'));
  updateExploreControls();
  renderTaskLog();

  let doneMeta = null;
  let streamError = '';
  try {
    await streamSSE('/api/directions/' + id + '/explore', { trigger: 'manual' }, ev => {
      if (ev.log) {
        state.exploreLogs.push(String(ev.log));
        renderTaskLog();
        updateTaskStrip(String(ev.log));
      }
      if (ev.error) streamError = String(ev.error);
      if (ev.done) {
        doneMeta = ev;
        if (ev.cancelled) streamError = '这一轮被停止了。';
      }
    });

    if (streamError) throw new ApiError(streamError, 0);

    const stats = (doneMeta && doneMeta.stats) || {};
    const count = Number(stats.new_findings) || 0;
    state.taskDone = true;
    strip.classList.add('done');
    const relCount = Number(doneMeta?.relations?.length) || 0;
    updateTaskStrip('探索完成：' + count + ' 条新线索，' + relCount + ' 条关系。');
    announceRun('探索完成：' + count + ' 条新线索，' + relCount + ' 条关系');
    toast('这一轮完成：' + count + ' 条新线索');

    await loadDirections();
    if (Number(state.directionId) === id) {
      state.thread = null;
      state.evidenceCache.clear();
      await selectDirection(id, { openDrawer: false });
    }
  } catch (err) {
    if (err && err.name === 'AbortError') {
      state.taskDone = true;
      strip.classList.add('done');
      updateTaskStrip('探索已中断。');
      announceRun('探索已中断');
    } else {
      streamError = err.message || '探索失败';
      state.taskDone = true;
      strip.classList.add('error');
      updateTaskStrip('探索没有完成：' + streamError);
      announceRun('探索没有完成：' + streamError);
      const serverBusy = Number(err.status) === 409;
      stillBusy = serverBusy;
      if (serverBusy) {
        toast('已有一轮探索正在进行，先等它结束。', 'error');
      } else {
        toast(streamError, 'error');
      }
      // 409 表示另一轮还在跑，当前线程和证据没有失效，不要清空。
      if (!serverBusy && Number(state.directionId) === id) {
        state.thread = null;
        state.evidenceCache.clear();
        await selectDirection(id, { openDrawer: false });
      }
    }
  } finally {
    state.exploring = false;
    state.busy = stillBusy;
    renderNarrative();
    renderRelations();
    renderFindings();
    renderLeads();
    updateExploreControls();
    if (state.taskDone && !state.taskOpen) {
      window.setTimeout(() => {
        if (!state.exploring && !state.taskOpen) $('#taskStrip').hidden = true;
      }, 4200);
    }
  }
}

function announceRun(text) {
  const el = $('#runAnnounce');
  if (el) el.textContent = String(text || '');
}

function updateTaskStrip(text) {
  const el = $('#taskText');
  if (el) el.textContent = text || '正在探索';
  const step = $('#taskStep');
  if (step) step.textContent = 'LOG ' + pad2(state.exploreLogs.length);
}

function renderTaskLog() {
  const log = $('#taskLog');
  if (!log) return;
  log.textContent = state.exploreLogs.join('\n');
  log.scrollTop = log.scrollHeight;
}

function updateExploreControls() {
  const d = currentDirection();
  const btn = $('#exploreBtn');
  const label = $('#exploreLabel');
  const submit = $('#commandSubmit');
  const status = $('#commandStatus');
  const disabled = !d || state.exploring || state.busy || !state.connected;

  if (btn) {
    btn.disabled = disabled;
    btn.title = !state.connected ? '本地服务未连接' :
      (state.busy && !state.exploring ? '已有一轮探索正在进行' : '从最近的本地信息源开始一轮探索');
  }
  if (label) {
    label.textContent = state.exploring ? '探索中…' : '探索一次';
    if (btn) {
      btn.dataset.label = label.textContent;
      btn.setAttribute('aria-label', label.textContent);
    }
  }
  if (submit) submit.disabled = !state.connected || state.creating || state.exploring;

  const save = $('#saveDirectionBtn');
  if (save && state.dialogMode === 'new') {
    save.disabled = state.exploring || state.creating;
    save.title = state.exploring ? '正在探索，完成后再建立新方向' : '';
  }
  if (status) {
    status.className = 'command-status';
    if (!state.connected) status.textContent = '后端未连接';
    else if (state.exploring) { status.textContent = '正在探索'; status.className = 'command-status busy'; }
    else if (state.busy) { status.textContent = '已有一轮在进行'; status.className = 'command-status busy'; }
    else if (state.creating) { status.textContent = '正在建立方向'; status.className = 'command-status busy'; }
    else status.textContent = '本地优先';
  }
}

/* ------------------------------ 新建方向 ------------------------------ */

async function createDirectionFromCommand(event) {
  event.preventDefault();
  const input = $('#commandInput');
  const name = input.value.trim();
  if (!name) { input.focus(); return; }
  if (!state.connected) { toast('本地服务没有连接。', 'error'); return; }
  if (state.exploring) { toast('正在探索，完成后再建立新方向。', 'error'); return; }
  if (state.creating) return;

  state.creating = true;
  updateExploreControls();
  try {
    const data = await api('/api/directions', {
      method: 'POST',
      body: JSON.stringify({ name, intent: '', cadence_hours: 24 })
    });
    const id = Number(data?.direction?.id || 0);
    if (!id) throw new ApiError('后端没有返回新方向。', 0);
    input.value = '';
    toast('方向已建立');
    await loadDirections();
    await selectDirection(id, { openDrawer: false });
    await exploreDirection();
  } catch (err) {
    toast(err.message || '建立方向失败', 'error');
  } finally {
    state.creating = false;
    updateExploreControls();
  }
}

/* ------------------------------ 方向设置 ------------------------------ */

function syncDepthButtons() {
  $$('.depth-btn').forEach(btn => {
    const on = btn.dataset.depth === state.dialogDepth;
    btn.classList.toggle('active', on);
    btn.setAttribute('aria-pressed', String(on));
  });
}

function creatorPlatformName(platform) {
  return platform === 'douyin' ? '抖音' : 'B站';
}

function renderDialogCreators() {
  const box = $('#creatorList');
  if (!box) return;
  const list = Array.isArray(state.dialogCreators) ? state.dialogCreators : [];
  if (!list.length) {
    box.innerHTML = '<p class="creator-empty">还没有优先播主。添加后，下一轮会先读这些人的相关视频，再补旁线。</p>';
    return;
  }
  box.innerHTML = list.map((c, i) => {
    const platform = creatorPlatformName(c.platform);
    const pending = !!c.pending;
    const off = c.enabled === 0 || c.enabled === false;
    const meta = [];
    if (pending) meta.push('建立方向后解析');
    else if (c.best_effort) meta.push('按作者名检索，不保证完整');
    else if (c.platform_id) meta.push('ID ' + String(c.platform_id));
    if (c.last_scan_at) meta.push('上次读取 ' + dateStamp(c.last_scan_at));
    if (c.last_error) meta.push(String(c.last_error));
    return '<div class="creator-row">' +
      '<div class="creator-main">' +
        '<div class="creator-name">' + escapeHtml(c.name || c.input || '未命名') +
          '<span class="creator-tag' + (platform === 'B站' ? ' primary' : '') + '">' +
            platform + '</span>' +
          (off ? '<span class="creator-tag">已停用</span>' : '') +
        '</div>' +
        '<div class="creator-meta' + (c.last_error ? ' error' : '') + '">' +
          meta.map(escapeHtml).join(' · ') + '</div>' +
      '</div>' +
      '<div class="creator-actions">' +
        (pending ? '' : '<button type="button" class="mini-btn" data-creator-toggle="' + i + '">' +
          (off ? '启用' : '停用') + '</button>') +
        '<button type="button" class="mini-btn danger" data-creator-remove="' + i + '">移除</button>' +
      '</div>' +
    '</div>';
  }).join('');
}

async function loadDialogCreators(id) {
  id = Number(id);
  if (!id) return;
  if (state.thread && Number(state.thread.direction?.id) === id &&
      Array.isArray(state.thread.creators)) {
    if (Number(state.dialogDirectionId) !== id) return;
    state.dialogCreators = state.thread.creators.slice();
    renderDialogCreators();
    return;
  }
  try {
    const data = await api('/api/directions/' + id + '/creators');
    if (Number(state.dialogDirectionId) !== id) return;
    state.dialogCreators = Array.isArray(data.creators) ? data.creators : [];
    renderDialogCreators();
  } catch (err) {
    if (Number(state.dialogDirectionId) !== id) return;
    state.dialogCreators = [];
    renderDialogCreators();
    toast(err.message || '读取优先播主失败', 'error');
  }
}

async function addDialogCreator() {
  if (state.dialogCreatorBusy) return;
  const platform = $('#dCreatorPlatform').value === 'douyin' ? 'douyin' : 'bilibili';
  const input = $('#dCreatorInput').value.trim();
  if (!input) { $('#dCreatorInput').focus(); return; }
  const isEdit = state.dialogMode === 'edit' && Number(state.dialogDirectionId) > 0;
  if (!isEdit) {
    state.dialogCreators.push({
      platform, input, name: input, pending: true, enabled: 1,
      best_effort: platform === 'douyin'
    });
    $('#dCreatorInput').value = '';
    renderDialogCreators();
    return;
  }

  state.dialogCreatorBusy = true;
  const btn = $('#addCreatorBtn');
  if (btn) btn.disabled = true;
  try {
    const id = Number(state.dialogDirectionId);
    const data = await api('/api/directions/' + id + '/creators', {
      method: 'POST',
      body: JSON.stringify({ platform, input })
    });
    if (!data || !data.creator) throw new ApiError('后端没有返回播主信息。', 0);
    const idx = state.dialogCreators.findIndex(c => Number(c.id) === Number(data.creator.id));
    if (idx >= 0) state.dialogCreators[idx] = data.creator;
    else state.dialogCreators.push(data.creator);
    $('#dCreatorInput').value = '';
    renderDialogCreators();
    if (state.thread && Number(state.thread.direction?.id) === id) {
      state.thread.creators = state.dialogCreators.slice();
    }
    toast(data.best_effort
      ? '已添加。抖音只能按作者名检索，不保证读到完整作品。'
      : '已添加优先播主');
  } catch (err) {
    toast(err.message || '添加播主失败', 'error');
  } finally {
    state.dialogCreatorBusy = false;
    if (btn) btn.disabled = false;
  }
}

async function toggleDialogCreator(index) {
  const c = state.dialogCreators[index];
  if (!c || state.dialogCreatorBusy) return;
  const next = !(c.enabled === 0 || c.enabled === false);
  if (c.pending) {
    c.enabled = next ? 1 : 0;
    renderDialogCreators();
    return;
  }
  state.dialogCreatorBusy = true;
  try {
    const id = Number(state.dialogDirectionId);
    await api('/api/directions/' + id + '/creators/' + Number(c.id) + '/toggle', {
      method: 'POST',
      body: JSON.stringify({ enabled: next })
    });
    c.enabled = next ? 1 : 0;
    renderDialogCreators();
  } catch (err) {
    toast(err.message || '更新播主失败', 'error');
  } finally {
    state.dialogCreatorBusy = false;
  }
}

async function removeDialogCreator(index) {
  const c = state.dialogCreators[index];
  if (!c || state.dialogCreatorBusy) return;
  if (c.pending) {
    state.dialogCreators.splice(index, 1);
    renderDialogCreators();
    return;
  }
  state.dialogCreatorBusy = true;
  try {
    const id = Number(state.dialogDirectionId);
    await api('/api/directions/' + id + '/creators/' + Number(c.id) + '/delete', {
      method: 'POST', body: '{}'
    });
    state.dialogCreators.splice(index, 1);
    renderDialogCreators();
    if (state.thread && Number(state.thread.direction?.id) === id) {
      state.thread.creators = state.dialogCreators.slice();
    }
    toast('已移除优先播主');
  } catch (err) {
    toast(err.message || '移除播主失败', 'error');
  } finally {
    state.dialogCreatorBusy = false;
  }
}

function openDirectionDialog(direction) {
  const dialog = $('#directionDialog');
  const isEdit = !!direction;
  state.dialogMode = isEdit ? 'edit' : 'new';
  state.dialogDirectionId = isEdit ? Number(direction.id) : null;

  $('#dialogTitle').textContent = isEdit ? '方向设置' : '新方向';
  $('#dName').value = isEdit ? direction.name : ($('#commandInput').value.trim() || '');
  $('#dIntent').value = isEdit ? (direction.intent || '') : '';
  $('#dCadence').value = String(isEdit ? (direction.cadence_hours || 24) : 24);
  $('#dEnabled').checked = isEdit ? !!direction.enabled : true;
  $('#enabledRow').hidden = !isEdit;
  $('#deleteDirectionBtn').hidden = !isEdit;
  state.dialogDepth = isEdit && direction.depth === 'standard' ? 'standard' : 'deep';
  syncDepthButtons();
  state.dialogCreators = [];
  state.dialogCreatorBusy = false;
  $('#dCreatorInput').value = '';
  $('#addCreatorBtn').disabled = false;
  renderDialogCreators();
  if (isEdit) loadDialogCreators(Number(direction.id));
  const saveLabel = isEdit ? '保存' : '建立并探索';
  $('#saveDirectionBtn').textContent = saveLabel;
  $('#saveDirectionBtn').dataset.label = saveLabel;
  $('#saveDirectionBtn').setAttribute('aria-label', saveLabel);
  $('#saveDirectionBtn').disabled = !isEdit && state.exploring;
  $('#saveDirectionBtn').title = !isEdit && state.exploring ? '正在探索，完成后再建立新方向' : '';

  dialog.showModal();
  window.setTimeout(() => $('#dName').focus(), 10);
}

async function saveDirection(event) {
  event.preventDefault();
  const name = $('#dName').value.trim();
  const intent = $('#dIntent').value.trim();
  let cadence = Number($('#dCadence').value) || 24;
  cadence = Math.max(1, Math.min(720, Math.round(cadence)));
  if (!name) { $('#dName').focus(); return; }

  const isEdit = state.dialogMode === 'edit';
  const id = state.dialogDirectionId;
  if (!isEdit && state.exploring) {
    toast('正在探索，完成后再建立新方向。', 'error');
    return;
  }
  if (!isEdit) state.creating = true;
  $('#saveDirectionBtn').disabled = true;
  try {
    if (!isEdit) {
      const data = await api('/api/directions', {
        method: 'POST',
        body: JSON.stringify({ name, intent, cadence_hours: cadence, depth: state.dialogDepth })
      });
      const newId = Number(data?.direction?.id || 0);
      if (!newId) throw new ApiError('后端没有返回新方向。', 0);
      $('#directionDialog').close();
      // 新方向先落库，再把弹窗里暂存的播主逐个解析进去，最后才开始探索。
      const staged = state.dialogCreators.filter(c => c.pending);
      const failed = [];
      for (const c of staged) {
        try {
          await api('/api/directions/' + newId + '/creators', {
            method: 'POST',
            body: JSON.stringify({ platform: c.platform, input: c.input || c.name })
          });
        } catch (err) {
          failed.push((c.name || c.input || '未命名') + '：' + (err.message || '解析失败'));
        }
      }
      state.dialogCreators = [];
      await loadDirections();
      await selectDirection(newId, { openDrawer: false });
      if (failed.length) {
        toast('方向已建立，但 ' + failed.length + ' 位播主没加上：' + failed[0], 'error');
      } else {
        toast(staged.length ? '方向已建立，优先播主已加入' : '方向已建立');
      }
      await exploreDirection();
    } else {
      const old = state.directions.find(d => Number(d.id) === Number(id));
      await api('/api/directions/' + id + '/update', {
        method: 'POST',
        body: JSON.stringify({ name, intent, cadence_hours: cadence, depth: state.dialogDepth })
      });
      if (old && !!old.enabled !== $('#dEnabled').checked) {
        await api('/api/directions/' + id + '/toggle', {
          method: 'POST',
          body: JSON.stringify({ enabled: $('#dEnabled').checked })
        });
      }
      $('#directionDialog').close();
      toast('方向设置已保存');
      await loadDirections();
      if (Number(state.directionId) === Number(id)) {
        state.thread = null;
        await selectDirection(id, { openDrawer: false });
      }
    }
  } catch (err) {
    toast(err.message || '保存失败', 'error');
  } finally {
    if (!isEdit) state.creating = false;
    $('#saveDirectionBtn').disabled = false;
    updateExploreControls();
  }
}

function askDeleteDirection() {
  const id = Number(state.dialogDirectionId);
  const d = state.directions.find(x => Number(x.id) === id);
  if (!id || !d) return;
  state.pendingDeleteId = id;
  $('#confirmCopy').textContent = '「' + d.name + '」下的 ' + Number(d.finding_count || 0) +
    ' 条线索、关系和追问记录都会一起删除，无法恢复。';
  $('#directionDialog').close();
  $('#confirmDialog').showModal();
}

async function confirmDeleteDirection() {
  const id = Number(state.pendingDeleteId);
  if (!id) return;
  const btn = $('#confirmDeleteBtn');
  btn.disabled = true;
  let deleted = false;
  try {
    const result = await api('/api/directions/' + id + '/delete', { method: 'POST', body: '{}' });
    if (result && result.ok === false) throw new ApiError('删除失败', 0);
    deleted = true;
    $('#confirmDialog').close();
    toast('方向已删除');
    const deletedActive = Number(state.directionId) === id;
    if (deletedActive) {
      state.askController?.abort();
      state.askController = null;
      state.askToken++;
      state.directionId = null;
      state.thread = null;
      state.runs = [];
      state.findings = [];
      state.findingsById = new Map();
      state.relations = [];
      state.leads = [];
      state.evidence = null;
      state.evidenceCache.clear();
      state.selectedFindingId = null;
      state.activeRunId = null;
    }
    await loadDirections();
  } catch (err) {
    toast(err.message || '删除失败', 'error');
  } finally {
    btn.disabled = false;
    // 删除失败时保留 pendingDeleteId，用户可以原地再点一次。
    if (deleted) state.pendingDeleteId = null;
  }
}

/* ------------------------------ 手机简讯 ------------------------------ */

function pushApi(path, options = {}) {
  const opts = Object.assign({}, options);
  opts.headers = Object.assign({ 'X-QianQie': '1' }, opts.headers || {});
  return api(path, opts);
}

function renderPushButton() {
  const btn = $('#pushToggle');
  if (!btn) return;
  const p = state.push;
  let label = '未读取';
  if (p) {
    if (!p.enabled) label = '已停用';
    else if (!p.configured) label = '已启用，缺少 Webhook';
    else label = '已启用';
  } else if (state.pushError) {
    label = '仅本机可设置';
  }
  btn.title = '手机简讯：' + label;
  btn.setAttribute('aria-label', '手机简讯：' + label + '，点击设置');
  const dot = $('#pushDot');
  if (dot) {
    dot.hidden = !(p && ((p.enabled && !p.configured) || (p.last_at && p.last_ok === false)));
  }
}

function renderPushDialog() {
  const p = state.push;
  const saveBtn = $('#savePushBtn');
  const testBtn = $('#pushTestBtn');
  const busy = state.pushSaving || state.pushTesting;
  if (saveBtn) saveBtn.disabled = busy || !p;
  if (testBtn) testBtn.disabled = busy || !p;

  const delivery = $('#pushStateDelivery');
  const last = $('#pushStateLast');
  if (!p) {
    if (delivery) {
      delivery.textContent = state.pushError || '无法读取推送设置';
      delivery.classList.add('is-bad');
    }
    if (last) { last.textContent = '—'; last.classList.remove('is-bad'); }
    const errBox = $('#pushStateError');
    if (errBox) errBox.hidden = true;
    return;
  }

  if (document.activeElement !== $('#pushEnabled')) $('#pushEnabled').checked = !!p.enabled;
  if (document.activeElement !== $('#pushMin')) $('#pushMin').value = Number(p.min_new_findings) || 0;
  if (document.activeElement !== $('#pushMax')) $('#pushMax').value = Number(p.max_per_day) || 0;

  const webhook = $('#pushWebhook');
  if (webhook) {
    webhook.placeholder = p.configured ? '已保存，留空表示不修改' : 'https://open.feishu.cn/open-apis/bot/v2/hook/…';
  }
  const webhookHint = $('#pushWebhookHint');
  if (webhookHint) {
    webhookHint.textContent = p.configured
      ? '已保存：' + (p.webhook_hint || 'Webhook')
      : '还没有配置 Webhook。';
  }

  const secretHint = $('#pushSecretHint');
  if (secretHint) {
    secretHint.textContent = state.clearPushSecret
      ? '保存后会清除加签密钥。'
      : (p.sign_secret_set ? '已保存加签密钥；留空表示不修改。' : '没有加签密钥。');
  }
  const clearSecret = $('#clearPushSecretBtn');
  if (clearSecret) clearSecret.hidden = !p.sign_secret_set || state.clearPushSecret;

  const sent = Number(p.sent_today) || 0;
  const cap = Number(p.max_per_day) || 0;
  if (delivery) {
    delivery.classList.toggle('is-bad', !!p.enabled && !p.configured);
    delivery.textContent = (p.enabled ? '已启用' : '已停用')
      + '  │  ' + (p.configured ? 'Webhook 已配置' : '未配置 Webhook')
      + '  │  今日 ' + sent + (cap > 0 ? ' / ' + cap : '') + ' 轮';
  }
  if (last) {
    if (p.last_at) {
      const kind = p.last_kind === 'test' ? '测试' : (p.last_kind === 'run' ? '探索' : '发送');
      last.textContent = dateTimeStamp(p.last_at) + '  │  ' + kind + '  │  ' + (p.last_ok ? '成功' : '失败');
    } else {
      last.textContent = '还没有发送记录';
    }
    last.classList.toggle('is-bad', !!(p.last_at && p.last_ok === false));
  }
  const queueRow = $('#pushStateQueueRow');
  const queued = Number(p.queued) || 0;
  if (queueRow) queueRow.hidden = queued <= 0;
  if (queued > 0) $('#pushStateQueue').textContent = queued + ' 条等待发送';

  const errBox = $('#pushStateError');
  if (errBox) {
    errBox.hidden = !p.last_error;
    errBox.textContent = p.last_error ? '上次失败：' + p.last_error : '';
  }
}

async function loadPushStatus(showError) {
  const token = ++state.pushToken;
  try {
    const data = await pushApi('/api/push');
    if (token !== state.pushToken) return state.push;
    state.push = data && data.push ? data.push : null;
    state.pushError = state.push ? '' : '后端没有返回推送设置。';
  } catch (err) {
    if (token !== state.pushToken) return state.push;
    state.push = null;
    state.pushError = err && err.message ? err.message : '无法读取推送设置。';
    if (showError) toast(state.pushError, 'error');
  }
  renderPushButton();
  if ($('#pushDialog').open) renderPushDialog();
  return state.push;
}

function resetPushForm() {
  $('#pushWebhook').value = '';
  $('#pushSecret').value = '';
  state.clearPushSecret = false;
}

function openPushDialog() {
  const dialog = $('#pushDialog');
  if (!dialog || dialog.open) return;
  resetPushForm();
  renderPushDialog();
  dialog.showModal();
  $('#pushWebhook').focus();
  loadPushStatus(true);
}

function intField(selector, fallback) {
  const raw = parseInt($(selector).value, 10);
  return Number.isFinite(raw) ? raw : fallback;
}

async function savePushConfig() {
  const p = state.push || {};
  const body = {
    enabled: $('#pushEnabled').checked,
    min_new_findings: Math.max(0, Math.min(50, intField('#pushMin', Number(p.min_new_findings) || 0))),
    max_per_day: Math.max(0, Math.min(200, intField('#pushMax', Number(p.max_per_day) || 0)))
  };
  const webhook = $('#pushWebhook').value.trim();
  if (webhook) body.webhook_url = webhook;
  const secret = $('#pushSecret').value.trim();
  if (secret) body.sign_secret = secret;
  if (state.clearPushSecret) body.clear_secret = true;

  const data = await pushApi('/api/push/config', {
    method: 'POST',
    body: JSON.stringify(body)
  });
  state.pushToken += 1;
  state.push = data && data.push ? data.push : state.push;
  state.pushError = '';
  state.clearPushSecret = false;
  $('#pushWebhook').value = '';
  $('#pushSecret').value = '';
  renderPushButton();
  renderPushDialog();
  return data;
}

async function submitPushForm(event) {
  event.preventDefault();
  if (state.pushSaving || state.pushTesting) return;
  state.pushSaving = true;
  const btn = $('#savePushBtn');
  if (btn) {
    btn.disabled = true;
    btn.textContent = '保存中…';
    btn.dataset.label = '保存中…';
  }
  try {
    await savePushConfig();
    $('#pushDialog').close();
    toast('简讯设置已保存');
  } catch (err) {
    toast(err.message || '简讯设置保存失败', 'error');
  } finally {
    state.pushSaving = false;
    if (btn) {
      btn.disabled = false;
      btn.textContent = '保存';
      btn.dataset.label = '保存';
    }
    renderPushDialog();
  }
}

async function testPush() {
  if (state.pushSaving || state.pushTesting) return;
  if (!state.connected) { toast('本地服务没有连接。', 'error'); return; }
  state.pushTesting = true;
  const btn = $('#pushTestBtn');
  if (btn) {
    btn.disabled = true;
    btn.textContent = '发送中…';
  }
  try {
    await savePushConfig();
    state.pushSaving = true; // 测试期间不再接受第二次保存
    const data = await pushApi('/api/push/test', { method: 'POST', body: '{}' });
    state.push = data && data.push ? data.push : state.push;
    renderPushButton();
    renderPushDialog();
    toast('测试消息已发送，看看飞书群');
  } catch (err) {
    toast(err.message || '测试推送失败', 'error');
    await loadPushStatus(false);
  } finally {
    state.pushSaving = false;
    state.pushTesting = false;
    if (btn) {
      btn.disabled = false;
      btn.textContent = '测试推送';
    }
    renderPushDialog();
  }
}

function clearSavedPushSecret() {
  state.clearPushSecret = true;
  $('#pushSecret').value = '';
  renderPushDialog();
  $('#pushSecret').focus();
}

/* ------------------------------ 视频登录态 ------------------------------ */

function browserApi(path, options = {}) {
  const opts = Object.assign({}, options);
  opts.headers = Object.assign({ 'X-QianQie': '1' }, opts.headers || {});
  return api(path, opts);
}

function browserModeText(b) {
  if (!b) return '未读取';
  if (!b.login_profile) return '全部匿名';
  return b.douyin_login ? 'B站字幕 + 抖音视频页' : '仅 B站字幕';
}

function renderBrowserButton() {
  const btn = $('#browserToggle');
  if (!btn) return;
  const b = state.browser;
  let label = '未读取';
  if (b) label = browserModeText(b);
  else if (state.browserError) label = '仅本机可设置';
  btn.title = '视频登录态：' + label;
  btn.setAttribute('aria-label', '视频登录态：' + label + '，点击设置');
  const dot = $('#browserDot');
  if (dot) dot.hidden = !(b && b.login_profile);
}

function renderBrowserDialog() {
  const b = state.browser;
  const busy = state.browserBusy;
  const saveBtn = $('#saveBrowserBtn');
  const loginBtn = $('#browserLoginBtn');
  const clearBtn = $('#browserClearBtn');
  if (saveBtn) saveBtn.disabled = busy || !b;
  if (loginBtn) loginBtn.disabled = busy || !b;
  if (clearBtn) {
    clearBtn.disabled = busy || !b || !b.profile_exists;
    clearBtn.textContent = state.browserClearArmed ? '再点一次清除' : '清除登录信息';
  }

  const mode = $('#browserStateMode');
  const profile = $('#browserStateProfile');
  const errBox = $('#browserStateError');
  if (!b) {
    if (mode) mode.textContent = '—';
    if (profile) profile.textContent = '—';
    if (errBox) {
      errBox.hidden = false;
      errBox.textContent = state.browserError || '无法读取视频登录态设置';
    }
    return;
  }

  if (document.activeElement !== $('#browserLogin')) $('#browserLogin').checked = !!b.login_profile;
  if (document.activeElement !== $('#browserDouyin')) $('#browserDouyin').checked = !!b.douyin_login;

  if (mode) mode.textContent = browserModeText(b);
  if (profile) {
    profile.textContent = b.profile_exists ? '本地配置已建立' : '还没有登录配置';
  }
  if (errBox) {
    errBox.hidden = !state.browserError;
    errBox.textContent = state.browserError || '';
  }
}

async function loadBrowserStatus(showError) {
  const token = ++state.browserToken;
  try {
    const data = await browserApi('/api/browser');
    if (token !== state.browserToken) return state.browser;
    state.browser = data && data.browser ? data.browser : null;
    state.browserError = state.browser ? '' : '后端没有返回视频登录态设置。';
  } catch (err) {
    if (token !== state.browserToken) return state.browser;
    state.browser = null;
    state.browserError = err && err.message ? err.message : '无法读取视频登录态设置。';
    if (showError) toast(state.browserError, 'error');
  }
  renderBrowserButton();
  renderAsk();
  if ($('#browserDialog').open) renderBrowserDialog();
  return state.browser;
}

function openBrowserDialog() {
  const dialog = $('#browserDialog');
  if (!dialog || dialog.open) return;
  state.browserClearArmed = false;
  renderBrowserDialog();
  dialog.showModal();
  loadBrowserStatus(true);
}

async function saveBrowserConfig() {
  const body = {
    login_profile: $('#browserLogin').checked,
    douyin_login: $('#browserDouyin').checked
  };
  const data = await browserApi('/api/browser/config', {
    method: 'POST',
    body: JSON.stringify(body)
  });
  state.browserToken += 1;
  state.browser = data && data.browser ? data.browser : state.browser;
  state.browserError = '';
  renderBrowserButton();
  renderBrowserDialog();
  return data;
}

async function submitBrowserForm(event) {
  event.preventDefault();
  if (state.browserBusy) return;
  state.browserBusy = true;
  const btn = $('#saveBrowserBtn');
  if (btn) { btn.disabled = true; btn.textContent = '保存中…'; }
  try {
    await saveBrowserConfig();
    $('#browserDialog').close();
    toast('登录态设置已保存，下一轮探索生效');
  } catch (err) {
    toast(err.message || '登录态设置保存失败', 'error');
  } finally {
    state.browserBusy = false;
    if (btn) { btn.disabled = false; btn.textContent = '保存'; }
    renderBrowserDialog();
  }
}

async function openBrowserLogin() {
  if (state.browserBusy) return;
  if (!state.connected) { toast('本地服务没有连接。', 'error'); return; }
  state.browserBusy = true;
  const btn = $('#browserLoginBtn');
  if (btn) { btn.disabled = true; btn.textContent = '正在打开…'; }
  try {
    await saveBrowserConfig();
    const data = await browserApi('/api/browser/login', { method: 'POST', body: '{}' });
    toast(data.message || '登录窗口已打开。登录完成后关闭它，再回来保存。');
    await loadBrowserStatus(false);
  } catch (err) {
    toast(err.message || '登录窗口打开失败', 'error');
  } finally {
    state.browserBusy = false;
    if (btn) { btn.disabled = false; btn.textContent = '打开登录窗口'; }
    renderBrowserDialog();
  }
}

async function clearBrowserProfile() {
  if (state.browserBusy) return;
  if (!state.browserClearArmed) {
    state.browserClearArmed = true;
    renderBrowserDialog();
    toast('再点一次「清除登录信息」确认删除本地登录信息');
    window.setTimeout(() => {
      if (!state.browserClearArmed) return;
      state.browserClearArmed = false;
      renderBrowserDialog();
    }, 5000);
    return;
  }
  state.browserClearArmed = false;
  state.browserBusy = true;
  const btn = $('#browserClearBtn');
  if (btn) { btn.disabled = true; btn.textContent = '清除中…'; }
  try {
    await browserApi('/api/browser/clear', { method: 'POST', body: '{}' });
    toast('本地登录信息已清除');
    await loadBrowserStatus(false);
  } catch (err) {
    toast(err.message || '清除失败', 'error');
  } finally {
    state.browserBusy = false;
    renderBrowserDialog();
  }
}

/* ------------------------------ 事件绑定 ------------------------------ */

function bindEvents() {
  $('#directionList').addEventListener('click', event => {
    const menu = event.target.closest('[data-menu]');
    if (menu) {
      event.stopPropagation();
      const d = state.directions.find(x => Number(x.id) === Number(menu.dataset.menu));
      if (d) openDirectionDialog(d);
      return;
    }
    const select = event.target.closest('[data-select]');
    if (select) selectDirection(Number(select.dataset.select), { openDrawer: false });
  });

  $('#newDirectionBtn').addEventListener('click', () => openDirectionDialog(null));
  $('#exploreBtn').addEventListener('click', exploreDirection);
  $('#themeToggle').addEventListener('click', () => {
    applyTheme(document.documentElement.dataset.theme === 'dark' ? 'light' : 'dark');
  });
  $('#runSelect').addEventListener('change', event => {
    state.activeRunId = Number(event.target.value) || null;
    state.scope = 'run';
    state.showAllFindings = false;
    syncScope();
    renderRunMeta();
    renderNarrative();
    renderRelations();
    renderFindings();
    const f = firstFindingForRun();
    if (f) selectFinding(Number(f.id), { silent: true });
    else clearEvidence();
  });

  $('#narrative').addEventListener('click', event => {
    const cite = event.target.closest('.cite');
    if (cite) selectFinding(Number(cite.dataset.fid), { openDrawer: true });
  });

  $('#relationList').addEventListener('click', event => {
    const row = event.target.closest('[data-from]');
    if (row) selectFinding(Number(row.dataset.from), { openDrawer: true });
  });

  $('#findingList').addEventListener('click', event => {
    const more = event.target.closest('[data-show-more]');
    if (more) { state.showAllFindings = true; renderFindings(); return; }
    const all = event.target.closest('[data-switch-all]');
    if (all) {
      state.scope = 'all';
      syncScope();
      renderRelations();
      renderFindings();
      return;
    }
    const row = event.target.closest('[data-fid]');
    if (row) selectFinding(Number(row.dataset.fid), { openDrawer: true });
  });

  $$('.scope-btn').forEach(btn => btn.addEventListener('click', () => {
    state.scope = btn.dataset.scope === 'all' ? 'all' : 'run';
    state.showAllFindings = false;
    syncScope();
    renderRelations();
    renderFindings();
  }));

  $('#evidenceBody').addEventListener('click', event => {
    const retry = event.target.closest('[data-retry-evidence]');
    if (retry && state.selectedFindingId) {
      state.evidenceCache.delete(Number(state.selectedFindingId));
      loadEvidence(state.selectedFindingId);
      return;
    }
    const rel = event.target.closest('[data-evidence-id]');
    if (rel && Number(rel.dataset.evidenceId) > 0) {
      selectFinding(Number(rel.dataset.evidenceId), { openDrawer: true });
    }
  });

  $('#evidenceClose').addEventListener('click', () => closeDrawer());
  $('#drawerScrim').addEventListener('click', () => closeDrawer());
  $('#askForm').addEventListener('submit', sendAsk);
  $('#askStop').addEventListener('click', stopAsk);
  $$('.ask-mode-btn').forEach(btn => btn.addEventListener('click', () => {
    if (state.askStreaming) return;
    state.askMode = btn.dataset.askMode || 'auto';
    renderAsk();
  }));
  $('#askLogin').addEventListener('change', event => {
    state.askAllowLogin = !!event.target.checked &&
      !!(state.browser && state.browser.login_profile);
  });
  $('#askInput').addEventListener('input', () => {
    $('#askSend').disabled = !state.selectedFindingId || state.askStreaming || !$('#askInput').value.trim();
  });
  $('#askInput').addEventListener('focus', () => {
    if (state.selectedFindingId && !state.askOpen) {
      state.askOpen = true;
      renderAsk();
    }
  });
  $('#askToggle').addEventListener('click', () => {
    state.askOpen = !state.askOpen;
    renderAsk();
  });

  $('#commandForm').addEventListener('submit', createDirectionFromCommand);
  $('#commandInput').addEventListener('focus', () => { $('#commandStatus').classList.remove('busy'); });

  $('#taskToggle').addEventListener('click', () => {
    state.taskOpen = !state.taskOpen;
    $('#taskLog').hidden = !state.taskOpen;
    $('#taskToggle').setAttribute('aria-expanded', String(state.taskOpen));
    if (state.taskOpen) renderTaskLog();
  });

  $('#directionForm').addEventListener('submit', saveDirection);
  $('#deleteDirectionBtn').addEventListener('click', askDeleteDirection);
  $('#confirmDeleteBtn').addEventListener('click', confirmDeleteDirection);
  $$('.depth-btn').forEach(btn => btn.addEventListener('click', () => {
    state.dialogDepth = btn.dataset.depth === 'standard' ? 'standard' : 'deep';
    syncDepthButtons();
  }));
  $('#addCreatorBtn').addEventListener('click', addDialogCreator);
  $('#dCreatorInput').addEventListener('keydown', event => {
    if (event.key !== 'Enter') return;
    event.preventDefault();
    addDialogCreator();
  });
  $('#creatorList').addEventListener('click', event => {
    const toggle = event.target.closest('[data-creator-toggle]');
    if (toggle) { toggleDialogCreator(Number(toggle.dataset.creatorToggle)); return; }
    const remove = event.target.closest('[data-creator-remove]');
    if (remove) removeDialogCreator(Number(remove.dataset.creatorRemove));
  });

  $('#pushToggle').addEventListener('click', openPushDialog);
  $('#pushForm').addEventListener('submit', submitPushForm);
  $('#pushTestBtn').addEventListener('click', testPush);
  $('#clearPushSecretBtn').addEventListener('click', clearSavedPushSecret);
  $('#pushSecret').addEventListener('input', () => {
    if (state.clearPushSecret && $('#pushSecret').value.trim()) {
      state.clearPushSecret = false;
      renderPushDialog();
    }
  });
  $('#pushDialog').addEventListener('close', () => {
    resetPushForm();
    renderPushDialog();
  });

  $('#browserToggle').addEventListener('click', openBrowserDialog);
  $('#browserForm').addEventListener('submit', submitBrowserForm);
  $('#browserLoginBtn').addEventListener('click', openBrowserLogin);
  $('#browserClearBtn').addEventListener('click', clearBrowserProfile);
  $('#browserDialog').addEventListener('close', () => {
    state.browserClearArmed = false;
    renderBrowserDialog();
  });

  $$('[data-close-dialog]').forEach(btn => btn.addEventListener('click', () => {
    const dialog = btn.closest('dialog');
    if (dialog) dialog.close();
  }));
  $$('dialog.modal').forEach(dialog => {
    dialog.addEventListener('click', event => {
      if (event.target === dialog) dialog.close();
    });
  });
  $('#confirmDialog').addEventListener('close', () => { state.pendingDeleteId = null; });

  window.addEventListener('resize', updateDrawer);
  window.addEventListener('keydown', event => {
    const dialogOpen = $('#directionDialog').open || $('#confirmDialog').open ||
      $('#pushDialog').open || $('#browserDialog').open;
    if (!dialogOpen && trapDrawerFocus(event)) return;
    if (event.key === 'Escape' && isNarrow()
        && $('#evidence').classList.contains('open')
        && !dialogOpen) {
      event.preventDefault();
      closeDrawer();
      return;
    }
    if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
      event.preventDefault();
      if (!dialogOpen) {
        $('#commandInput').focus();
        $('#commandInput').select();
      }
    }
  });
}

/* ------------------------------ 抽屉 ------------------------------ */

function isNarrow() {
  return window.matchMedia('(max-width: 1180px)').matches;
}

let drawerReturnFocus = null;

function setDrawerInert(on) {
  ['#systemBar', '#rail', '#stage', '#commandBar', '.skip-link'].forEach(sel => {
    const el = $(sel);
    if (el) el.inert = on;
  });
}

function openDrawer() {
  if (!isNarrow()) return;
  const evidence = $('#evidence');
  const wasOpen = evidence.classList.contains('open');
  if (!wasOpen) {
    drawerReturnFocus = document.activeElement;
    setDrawerInert(true);
  }
  evidence.classList.add('open');
  updateDrawer();
  if (!wasOpen) {
    const close = $('#evidenceClose');
    if (close) close.focus({ preventScroll: true });
  }
}

function closeDrawer(restoreFocus = true) {
  const evidence = $('#evidence');
  const wasOpen = evidence.classList.contains('open');
  evidence.classList.remove('open');
  updateDrawer();
  setDrawerInert(false);
  const target = drawerReturnFocus;
  drawerReturnFocus = null;
  if (wasOpen && restoreFocus) {
    const fallback = $('.finding-row.selected') || $('#story');
    const next = (target && target !== document.body && typeof target.focus === 'function'
      && document.contains(target)) ? target : fallback;
    if (next && typeof next.focus === 'function') next.focus({ preventScroll: true });
  }
}

function updateDrawer() {
  const evidence = $('#evidence');
  if (!evidence) return;
  const open = evidence.classList.contains('open');
  if (!isNarrow()) {
    evidence.inert = false;
    evidence.removeAttribute('aria-hidden');
    evidence.removeAttribute('role');
    evidence.removeAttribute('aria-modal');
    if (open) closeDrawer(false);
    else $('#drawerScrim').hidden = true;
    return;
  }

  // 关闭的抽屉要从焦点顺序和无障碍树里彻底消失；打开时按模态对话框处理。
  evidence.inert = !open;
  $('#drawerScrim').hidden = !open;
  if (open) {
    evidence.removeAttribute('aria-hidden');
    evidence.setAttribute('role', 'dialog');
    evidence.setAttribute('aria-modal', 'true');
  } else {
    evidence.setAttribute('aria-hidden', 'true');
    evidence.removeAttribute('role');
    evidence.removeAttribute('aria-modal');
  }
}

function drawerFocusable() {
  const drawer = $('#evidence');
  if (!drawer) return [];
  return $$('a[href], button:not([disabled]), input:not([disabled]), select:not([disabled]),' +
    ' textarea:not([disabled]), summary, [tabindex]:not([tabindex="-1"])', drawer)
    .filter(el => el.offsetWidth > 0 || el.offsetHeight > 0);
}

function trapDrawerFocus(event) {
  if (event.key !== 'Tab' || !isNarrow()) return false;
  const drawer = $('#evidence');
  if (!drawer || !drawer.classList.contains('open')) return false;
  const items = drawerFocusable();
  if (!items.length) {
    event.preventDefault();
    drawer.focus({ preventScroll: true });
    return true;
  }
  const first = items[0];
  const last = items[items.length - 1];
  const active = document.activeElement;
  if (!drawer.contains(active)) {
    event.preventDefault();
    first.focus({ preventScroll: true });
    return true;
  }
  if (event.shiftKey && (active === first || active === drawer)) {
    event.preventDefault();
    last.focus({ preventScroll: true });
    return true;
  }
  if (!event.shiftKey && active === last) {
    event.preventDefault();
    first.focus({ preventScroll: true });
    return true;
  }
  return false;
}

function updateConnection(kind) {
  const wrap = $('#connState');
  const text = $('#connText');
  const link = $('#systemLink');
  wrap.classList.remove('ok', 'bad');
  if (link) {
    link.classList.remove('is-bad');
    link.removeAttribute('title');
  }
  if (kind === 'ok') {
    state.connected = true;
    wrap.classList.add('ok');
    text.textContent = '本地服务已连接';
    if (link) link.textContent = 'ONLINE';
  } else if (kind === 'bad') {
    state.connected = false;
    wrap.classList.add('bad');
    text.textContent = '本地服务未连接';
    if (link) {
      link.textContent = 'OFFLINE';
      link.classList.add('is-bad');
      link.title = '本地服务没有响应';
    }
  } else {
    state.connected = false;
    text.textContent = '正在连接本地服务';
    if (link) link.textContent = 'LINKING';
  }
  updateExploreControls();
}
