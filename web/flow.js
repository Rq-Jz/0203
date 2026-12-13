/* ==========================================================================
   潜窃 · 研究流程
   一轮探索的可视化：节点、条件分支、运行轨迹。数据全部来自只读 API。
   画布可以平移、缩放、拖动节点；布局、注记、连线和移除项只存在浏览器里。
   ========================================================================== */
(() => {
  'use strict';

  const NS = 'http://www.w3.org/2000/svg';
  const NODE_W = 196;
  const NODE_H = 88;
  const BR_W = 172;
  const BR_H = 80;
  const CUT = 12;
  const POLL_MS = 15000;

  const KEYS = {
    layout: 'qianqie.flow.layout.v1',
    custom: 'qianqie.flow.custom.v1',
    edges: 'qianqie.flow.edges.v1',
    hidden: 'qianqie.flow.hidden.v1',
    direction: 'qianqie.flow.direction',
    follow: 'qianqie.flow.follow',
  };

  const STATUS_TEXT = {
    done: '完成',
    running: '进行中',
    failed: '失败',
    cancelled: '已取消',
    queued: '排队',
  };
  const TRIGGER_TEXT = {
    timer: '定时',
    manual: '手动',
    followup: '追问',
    catchup: '补跑',
  };
  const LANE_TEXT = {
    local: '本地',
    cloud: '云端',
    none: '未生成',
  };
  const MIX_ORDER = ['official', 'authority', 'specialist', 'general', 'community'];
  const MIX_TEXT = {
    official: '官方',
    authority: '权威',
    specialist: '专业',
    general: '综合',
    community: '社区',
  };
  const STEP_TEXT = {
    plan: '规划',
    creators: '优先播主',
    research: '检索',
    'research-fallback': '回退检索',
    findings: '线索入库',
    relations: '关系发现',
    relation: '单条关系',
    escalate: '升级复核',
    relation_model: '关系模型',
    narrative: '叙事',
    narrative_raw: '叙事初稿',
    narrative_repair: '叙事修复',
    'followup-plan': '追问规划',
    'followup-answer': '追问回答',
    'followup-empty': '追问无结果',
  };

  const MAIN_NODES = [
    { id: 'plan', no: '01', eyebrow: '研究规划', title: '定题', x: 36, y: 24 },
    { id: 'search', no: '02', eyebrow: '信息检索', title: '检索', x: 36, y: 148 },
    { id: 'fetch', no: '03', eyebrow: '来源阅读', title: '读取', x: 36, y: 272 },
    { id: 'extract', no: '04', eyebrow: '事实提取', title: '抽取', x: 36, y: 396 },
    { id: 'verify', no: '05', eyebrow: '事实核验', title: '交叉核验', x: 560, y: 148 },
    { id: 'persist', no: '06', eyebrow: '档案记录', title: '线索入库', x: 560, y: 272 },
    { id: 'relations', no: '07', eyebrow: '关系发现', title: '关系', x: 832, y: 148 },
    { id: 'narrative', no: '08', eyebrow: '研究写作', title: '叙事', x: 832, y: 272 },
    { id: 'notify', no: '09', eyebrow: '简讯投递', title: '推送', x: 832, y: 396 },
  ];

  const BRANCH_NODES = [
    { id: 'creators', no: 'C', eyebrow: '优先播主', title: '优先播主', x: 306, y: 32, branch: true },
    { id: 'video', no: 'V', eyebrow: '视频材料', title: '视频通道', x: 306, y: 156, branch: true },
    { id: 'fallback', no: 'F', eyebrow: '补充检索', title: '回退检索', x: 306, y: 400, branch: true },
    { id: 'gaps', no: 'G', eyebrow: '研究缺口', title: '缺口', x: 572, y: 400, branch: true },
  ];

  const NODE_DESC = {
    plan: '先把方向记忆、上一轮角度和本地条目放在一起，定出本轮只追哪一件事。查询围绕这件事生成，不直接复述方向名。',
    creators: '用户点名的播主先入场：只取最近、且命中本方向关键词的视频，作为本轮优先信源。',
    search: '中英文查询并行发出，同时开视频通道。结果先按主题相关性筛一遍，再进入读取队列。',
    video: 'B站 / 抖音单列一条通道：优先播主，其次高播放的非二创视频。只读平台文稿与评论，不下载音视频。',
    fetch: '读取候选页正文；缓存命中就不重复请求。视频读取平台提供的文稿。失败页面记下来，不阻塞整轮。',
    extract: '本地模型从正文里抽可核验的事实句，并丢掉与主题无关的内容。抽不出事实时，才回退到网页搜索补一轮。',
    fallback: '只在本地种子没有抽出任何事实时触发：清空种子，用同一组查询再走一次网页搜索。',
    verify: '按来源层级和独立域名交叉核验。两个以上独立来源才算坐实；单源事实保留，但明确标注，不混进已坐实结论。',
    persist: '把新事实写进线索库，同时和旧线索比对：同一件事补强旧线索，新事件才新增。每条都保留原文引用和来源。',
    gaps: '本轮结束后检查缺什么：没有官网 / 一手来源、单源过多、时间线断裂等。缺口会写进叙事末尾，不假装已经解决。',
    relations: '先由本地规则找同事件、后续进展、对比等关系；本地找不到隐含关系时升级云端复核。低置信度关系只标注，不下结论。',
    narrative: '把本轮新线索和关系写成一段可读叙事，缺口单独列出。优先本地模型，失败或置信度低时切云端。',
    notify: '一轮完成后，把摘要推送到手机。推送配置在研究台里；这个页面不读取也不显示任何密钥。',
  };

  const EDGE_DEFS = [
    { from: 'plan', to: 'search', label: 'queries' },
    { from: 'search', to: 'fetch', label: 'results' },
    { from: 'fetch', to: 'extract', label: 'pages' },
    { from: 'extract', to: 'verify', label: 'claims' },
    { from: 'verify', to: 'persist', label: 'new' },
    { from: 'persist', to: 'relations', label: 'relations' },
    { from: 'relations', to: 'narrative', label: '叙事' },
    { from: 'narrative', to: 'notify', label: '推送' },
    { from: 'creators', to: 'video', dashed: true, label: '优先' },
    { from: 'video', to: 'fetch', dashed: true, label: '视频' },
    { from: 'extract', to: 'fallback', dashed: true, label: '无事实' },
    { from: 'fallback', to: 'persist', dashed: true, label: '补一轮' },
    { from: 'persist', to: 'gaps', dashed: true, label: '缺口' },
  ];

  const TRACE_STEPS = {
    plan: ['plan'],
    creators: ['creators'],
    search: ['research'],
    video: ['creators'],
    fetch: ['research'],
    extract: ['research'],
    fallback: ['research-fallback'],
    verify: ['research'],
    persist: ['findings'],
    gaps: [],
    relations: ['relations', 'escalate', 'relation_model'],
    narrative: ['narrative', 'narrative_raw', 'narrative_repair'],
    notify: [],
  };

  const PLAY_ORDER = [
    'plan', 'creators', 'search', 'video', 'fetch', 'extract',
    'fallback', 'verify', 'persist', 'gaps', 'relations', 'narrative', 'notify',
  ];

  const METRIC_LABELS = {
    plan: ['查询', '实体'],
    creators: ['视频', '播主'],
    search: ['查询', '结果'],
    video: ['视频', '登录态'],
    fetch: ['页面', '缓存'],
    extract: ['事实', '无关'],
    fallback: ['页面', '方式'],
    verify: ['坐实', '单源'],
    persist: ['新线索', '补强'],
    gaps: ['缺口', '状态'],
    relations: ['关系', '升级'],
    narrative: ['字数', '通道'],
    notify: ['摘要', '终端'],
  };

  const state = {
    directions: [],
    directionId: null,
    thread: null,
    runId: null,
    selected: null,
    follow: loadBool(KEYS.follow, true),
    layout: loadObj(KEYS.layout),
    custom: loadCustom(),
    edges: loadEdges(),
    hidden: new Set(loadHidden()),
    view: { x: 0, y: 0, k: 1 },
    fitted: false,
    viewTouched: false,
    edit: false,
    playing: false,
    playTimer: 0,
    playIndex: 0,
    research: new Map(),
    seq: 0,
    poll: 0,
    dragging: null,
    panning: null,
    loading: false,
    error: '',
    toastTimer: 0,
  };

  const $ = (id) => document.getElementById(id);
  const stage = $('flowStage');
  const svg = $('flowCanvas');
  const viewport = $('flowViewport');
  const edgesG = $('flowEdges');
  const nodesG = $('flowNodes');
  const emptyBox = $('flowEmpty');
  const toastBox = $('flowToast');
  const drawer = $('flowDrawer');
  const drawerBody = $('drawerBody');
  const drawerTitle = $('drawerTitle');
  const drawerEyebrow = $('drawerEyebrow');
  const drawerClose = $('drawerClose');
  const stateBox = $('flowState');
  const runStrip = $('flowRunStrip');
  const directionSelect = $('flowDirection');
  const runSelect = $('flowRun');
  const liveBtn = $('flowLive');
  const playBtn = $('flowPlay');
  const editBtn = $('flowEdit');
  const addBtn = $('flowAdd');

  // ========================================================================
  // 小工具
  // ========================================================================

  function el(tag, cls, text) {
    const n = document.createElement(tag);
    if (cls) n.className = cls;
    if (text !== undefined && text !== null) n.textContent = String(text);
    return n;
  }

  function svgEl(tag, attrs) {
    const n = document.createElementNS(NS, tag);
    if (attrs) {
      for (const k of Object.keys(attrs)) {
        if (attrs[k] === null || attrs[k] === undefined) continue;
        n.setAttribute(k, String(attrs[k]));
      }
    }
    return n;
  }

  function num(v) {
    const n = Number(v);
    return Number.isFinite(n) ? n : 0;
  }

  function pct(v, total) {
    if (!total) return 0;
    return Math.max(0, Math.min(100, Math.round((num(v) / total) * 100)));
  }

  function loadObj(key) {
    try {
      const raw = localStorage.getItem(key);
      if (!raw) return {};
      const v = JSON.parse(raw);
      return v && typeof v === 'object' && !Array.isArray(v) ? v : {};
    } catch (e) {
      return {};
    }
  }

  function loadCustom() {
    try {
      const raw = localStorage.getItem(KEYS.custom);
      if (!raw) return [];
      const v = JSON.parse(raw);
      if (!Array.isArray(v)) return [];
      return v.filter((n) => n && typeof n.id === 'string' && n.id.indexOf('custom-') === 0)
        .slice(0, 40)
        .map((n) => ({
          id: n.id,
          title: typeof n.title === 'string' ? n.title.slice(0, 40) : '新动作',
          note: typeof n.note === 'string' ? n.note.slice(0, 800) : '',
          x: Number.isFinite(Number(n.x)) ? Number(n.x) : 300,
          y: Number.isFinite(Number(n.y)) ? Number(n.y) : 600,
          no: '＋',
          eyebrow: 'NOTE',
          branch: true,
          custom: true,
        }));
    } catch (e) {
      return [];
    }
  }

  function loadEdges() {
    try {
      const raw = localStorage.getItem(KEYS.edges);
      if (!raw) return EDGE_DEFS.map((e) => ({ ...e }));
      const v = JSON.parse(raw);
      if (!Array.isArray(v)) return EDGE_DEFS.map((e) => ({ ...e }));
      const seen = new Set();
      return v.filter((e) => e && typeof e.from === 'string' && typeof e.to === 'string'
        && e.from !== e.to)
        .slice(0, 80)
        .map((e) => ({
          from: e.from,
          to: e.to,
          label: typeof e.label === 'string' ? e.label.slice(0, 16) : '',
          dashed: e.dashed === true,
          custom: e.custom === true,
        }))
        .filter((e) => {
          const key = `${e.from}>${e.to}`;
          if (seen.has(key)) return false;
          seen.add(key);
          return true;
        });
    } catch (e) {
      return EDGE_DEFS.map((edge) => ({ ...edge }));
    }
  }

  function loadHidden() {
    try {
      const v = JSON.parse(localStorage.getItem(KEYS.hidden) || '[]');
      if (!Array.isArray(v)) return [];
      return v.filter((id) => typeof id === 'string').slice(0, 60);
    } catch (e) {
      return [];
    }
  }

  function loadBool(key, fallback) {
    try {
      const v = localStorage.getItem(key);
      if (v === '1' || v === 'true') return true;
      if (v === '0' || v === 'false') return false;
      return fallback;
    } catch (e) {
      return fallback;
    }
  }

  function save(key, value) {
    try {
      localStorage.setItem(key, typeof value === 'string' ? value : JSON.stringify(value));
    } catch (e) { /* 本地存储不可用时，页面仍然能看 */ }
  }

  function saveLayout() {
    save(KEYS.layout, state.layout);
  }

  function saveCustom() {
    save(KEYS.custom, state.custom);
  }

  function saveEdges() {
    save(KEYS.edges, state.edges);
  }

  function saveHidden() {
    save(KEYS.hidden, [...state.hidden]);
  }

  function clamp(n, lo, hi) {
    return Math.max(lo, Math.min(hi, n));
  }

  function shortTime(s) {
    const m = String(s || '').match(/(\d{4})-(\d{2})-(\d{2})[ T](\d{2}):(\d{2})/);
    if (!m) return '—';
    return `${m[2]}-${m[3]} ${m[4]}:${m[5]}`;
  }

  function clockTime(s) {
    const m = String(s || '').match(/(\d{2}):(\d{2}):(\d{2})/);
    return m ? m[0] : '—';
  }

  function parseLocal(s) {
    const m = String(s || '').match(/(\d{4})-(\d{2})-(\d{2})[ T](\d{2}):(\d{2}):(\d{2})/);
    if (!m) return 0;
    return new Date(+m[1], +m[2] - 1, +m[3], +m[4], +m[5], +m[6]).getTime();
  }

  function fmtSeconds(v, running) {
    let s = num(v);
    if (running) {
      const started = parseLocal(state.thread && currentRun() ? currentRun().started_at : '');
      if (started) s = Math.max(0, (Date.now() - started) / 1000);
    }
    if (!s) return '—';
    if (s < 60) return `${s.toFixed(s < 10 ? 1 : 0)} s`;
    const m = Math.floor(s / 60);
    const rest = Math.round(s % 60);
    return `${m}m ${String(rest).padStart(2, '0')}s`;
  }

  function statusLabel(s) {
    return STATUS_TEXT[s] || (s ? String(s) : '—');
  }

  function triggerLabel(s) {
    return TRIGGER_TEXT[s] || (s ? String(s) : '—');
  }

  function laneLabel(s) {
    return LANE_TEXT[s] || (s ? String(s) : '—');
  }

  function hostOf(url) {
    try {
      return new URL(String(url)).hostname.replace(/^www\./, '');
    } catch (e) {
      return '';
    }
  }

  function safeUrl(url) {
    const s = String(url || '');
    return /^https?:\/\//i.test(s) ? s : '';
  }

  function truncate(s, n) {
    const t = String(s || '').replace(/\s+/g, ' ').trim();
    if (!t) return '';
    return t.length > n ? t.slice(0, n - 1) + '…' : t;
  }

  // ========================================================================
  // 取数
  // ========================================================================

  async function fetchJSON(url) {
    const ctrl = new AbortController();
    const timer = setTimeout(() => ctrl.abort(), 15000);
    try {
      const r = await fetch(url, { cache: 'no-store', signal: ctrl.signal });
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      return await r.json();
    } finally {
      clearTimeout(timer);
    }
  }

  function currentRun() {
    if (!state.thread || !Array.isArray(state.thread.runs)) return null;
    return state.thread.runs.find((r) => r.id === state.runId) || null;
  }

  function currentDirection() {
    return state.directions.find((d) => d.id === state.directionId) || null;
  }

  function allNodeDefs() {
    const custom = state.custom.map((n) => ({
      id: n.id,
      no: n.no || '＋',
      eyebrow: n.eyebrow || 'NOTE',
      title: n.title || '新动作',
      x: num(n.x),
      y: num(n.y),
      branch: true,
      custom: true,
      note: n.note || '',
    }));
    return MAIN_NODES.concat(BRANCH_NODES, custom);
  }

  function visibleNodeDefs() {
    return allNodeDefs().filter((def) => !state.hidden.has(def.id));
  }

  function nodeDef(id) {
    return allNodeDefs().find((n) => n.id === id) || null;
  }

  function nodeSize(def) {
    return def && def.branch ? { w: BR_W, h: BR_H } : { w: NODE_W, h: NODE_H };
  }

  function nodeLabel(def) {
    if (!def) return '';
    const saved = state.layout[def.id];
    if (saved && typeof saved.label === 'string' && saved.label.trim()) return saved.label.trim();
    return def.title || def.id;
  }

  function nodePos(def) {
    const saved = state.layout[def.id];
    if (saved && Number.isFinite(Number(saved.x)) && Number.isFinite(Number(saved.y))) {
      return { x: Number(saved.x), y: Number(saved.y) };
    }
    return { x: num(def.x), y: num(def.y) };
  }

  function setNodePos(id, x, y) {
    const prev = state.layout[id] && typeof state.layout[id] === 'object' ? state.layout[id] : {};
    state.layout[id] = { ...prev, x: Math.round(x), y: Math.round(y) };
  }

  function setNodeLabel(id, label) {
    const prev = state.layout[id] && typeof state.layout[id] === 'object' ? state.layout[id] : {};
    if (label) state.layout[id] = { ...prev, label };
    else if (prev.label) {
      const next = { ...prev };
      delete next.label;
      state.layout[id] = next;
    }
  }

  // ========================================================================
  // 本轮上下文
  // ========================================================================

  function buildContext(run) {
    const thread = state.thread || {};
    const traces = (thread.traces || [])
      .filter((t) => t.run_id === run.id)
      .sort((a, b) => a.id - b.id);
    const trace = (step) => traces.find((t) => t.step === step) || null;
    const stats = run.stats && typeof run.stats === 'object' ? run.stats : {};
    const plan = run.plan && typeof run.plan === 'object' ? run.plan : {};
    const queries = Array.isArray(plan.queries) ? plan.queries : [];
    const entities = Array.isArray(plan.entities) ? plan.entities : [];
    const seeds = Array.isArray(plan.seeds) ? plan.seeds : [];
    const gaps = Array.isArray(stats.gaps) ? stats.gaps.filter((g) => typeof g === 'string') : [];
    const findingsAll = Array.isArray(thread.findings) ? thread.findings : [];
    const findingsNew = findingsAll.filter((f) => f.first_run_id === run.id);
    const findingsTouched = findingsAll.filter((f) => f.last_run_id === run.id);
    const findingsReinforced = findingsTouched.filter((f) => f.first_run_id !== run.id);
    const relations = (Array.isArray(thread.relations) ? thread.relations : [])
      .filter((r) => r.run_id === run.id);
    const latest = thread.runs && thread.runs[0];
    const leads = latest && latest.id === run.id && Array.isArray(thread.leads) ? thread.leads : [];
    const videoLeads = leads.filter((l) => l && l.is_video);
    const creatorsTrace = trace('creators');
    const creatorData = creatorsTrace && creatorsTrace.data && typeof creatorsTrace.data === 'object'
      ? creatorsTrace.data : {};
    const fallbackTrace = trace('research-fallback');
    const escalations = traces.filter((t) => t.step === 'escalate' || t.step === 'relation_model').length;
    const narrative = typeof run.narrative === 'string' ? run.narrative : '';

    return {
      run,
      traces,
      trace,
      stats,
      plan,
      queries,
      entities,
      seeds,
      gaps,
      findingsNew,
      findingsTouched,
      findingsReinforced,
      relations,
      leads,
      videoLeads,
      creatorsTrace,
      creatorData,
      fallbackTrace,
      escalations,
      narrative,
      videoCount: num(creatorData.videos),
      videoLogin: stats.video_login_used === true,
      videoLoginAllowed: stats.video_login_allowed === true,
      queriesCount: num(stats.queries) || queries.length,
      resultsCount: num(stats.results),
      pagesCount: num(stats.pages),
      fetchedCount: num(stats.fetched),
      cachedCount: num(stats.cached),
      failedCount: num(stats.failed),
      claimsCount: num(stats.claims),
      irrelevantCount: num(stats.irrelevant),
      corroboratedCount: num(stats.corroborated),
      singleSourceCount: num(stats.single_source),
      newCount: num(run.new_count) || num(stats.new_findings),
      reinforcedCount: num(stats.reinforced),
      relationCount: num(run.relation_count) || num(stats.relations),
      chars: narrative.length,
      hasPlan: !!trace('plan') || queries.length > 0,
      hasResearch: !!trace('research') || num(stats.queries) > 0,
      hasFindings: !!trace('findings') || num(run.new_count) > 0 || num(stats.new_findings) > 0,
      hasRelations: !!trace('relations') || num(run.relation_count) > 0 || num(stats.relations) > 0,
      hasNarrative: !!trace('narrative') || narrative.trim().length > 0,
    };
  }

  function nodeStatus(id, run, ctx) {
    if (!run || !ctx) return 'pending';

    const done = {
      plan: ctx.hasPlan,
      creators: !!ctx.creatorsTrace,
      search: ctx.hasResearch,
      video: ctx.videoCount > 0 || ctx.videoLeads.length > 0,
      fetch: ctx.hasResearch,
      extract: ctx.hasResearch,
      fallback: !!ctx.fallbackTrace,
      verify: ctx.hasResearch,
      persist: ctx.hasFindings,
      gaps: ctx.gaps.length > 0,
      relations: ctx.hasRelations,
      narrative: ctx.hasNarrative,
    };
    if (done[id]) return 'done';

    const skipped = {
      creators: (state.thread && Array.isArray(state.thread.creators) && state.thread.creators.length === 0)
        || (ctx.hasResearch && !ctx.creatorsTrace),
      video: ctx.hasResearch && ctx.videoCount === 0 && ctx.videoLeads.length === 0
        && run.status === 'done',
      fallback: ctx.hasResearch && !ctx.fallbackTrace
        && (ctx.claimsCount > 0 || run.status === 'done'),
      gaps: ctx.hasFindings && ctx.gaps.length === 0,
      notify: run.status === 'failed' || run.status === 'cancelled',
    };

    if (run.status === 'running') {
      if (id === 'plan') return 'active';
      if (['creators', 'search', 'video', 'fetch', 'extract'].includes(id)
        && ctx.hasPlan && !ctx.hasResearch) return 'active';
      if (id === 'fallback' && ctx.hasResearch && ctx.claimsCount === 0 && !ctx.fallbackTrace) return 'active';
      if (id === 'persist' && ctx.hasResearch && !ctx.hasFindings
        && (ctx.claimsCount > 0 || !!ctx.fallbackTrace)) return 'active';
      if (id === 'relations' && ctx.hasFindings && !ctx.hasRelations) return 'active';
      if (id === 'narrative' && ctx.hasRelations && !ctx.hasNarrative) return 'active';
      if (id === 'notify' && ctx.hasNarrative) return 'active';
    }

    if (run.status === 'failed') {
      let next = 'plan';
      if (ctx.hasPlan) next = 'search';
      if (ctx.hasResearch) next = 'persist';
      if (ctx.hasFindings) next = 'relations';
      if (ctx.hasRelations) next = 'narrative';
      if (ctx.hasNarrative) next = 'notify';
      if (id === next) return 'failed';
    }

    if (id === 'notify' && run.status === 'done') return 'conditional';
    if (skipped[id]) return 'skipped';
    return 'pending';
  }

  function statusText(s) {
    if (s === 'done') return '完成';
    if (s === 'active') return '进行中';
    if (s === 'conditional') return '按配置';
    if (s === 'skipped') return '未触发';
    if (s === 'failed') return '失败';
    return '待命';
  }

  function nodeMetrics(id, ctx) {
    if (!ctx) return ['等待', '一轮探索'];
    switch (id) {
      case 'plan':
        return [`${ctx.queries.length} 查询`, `${ctx.entities.length} 实体`];
      case 'creators':
        return [`${num(ctx.creatorData.videos)} 视频`, `${num(ctx.creatorData.creators)} 播主`];
      case 'search':
        return [`${ctx.queriesCount} 查询`, `${ctx.resultsCount} 结果`];
      case 'video':
        return [`${ctx.videoCount} 视频`, ctx.videoLogin ? '登录态' : '匿名'];
      case 'fetch':
        return [`${ctx.pagesCount} 页面`, `${ctx.cachedCount} 缓存`];
      case 'extract':
        return [`${ctx.claimsCount} 事实`, `${ctx.irrelevantCount} 无关`];
      case 'fallback':
        return [`${ctx.fallbackTrace ? num(ctx.fallbackTrace.data && ctx.fallbackTrace.data.pages) : 0} 页`, '回退'];
      case 'verify':
        return [`${ctx.corroboratedCount} 坐实`, `${ctx.singleSourceCount} 单源`];
      case 'persist':
        return [`+${ctx.newCount} 新线索`, `${ctx.reinforcedCount} 补强`];
      case 'gaps':
        return [`${ctx.gaps.length} 缺口`, ctx.gaps.length ? '待确认' : '无'];
      case 'relations':
        return [`${ctx.relationCount} 关系`, `${ctx.escalations} 升级`];
      case 'narrative':
        return [`${ctx.chars} 字`, laneLabel(ctx.stats.narrative_lane)];
      case 'notify':
        return ['摘要', '手机'];
      default:
        return ['注记', '本地'];
    }
  }

  // ========================================================================
  // 画布
  // ========================================================================

  function nodePath(w, h, cut) {
    return `M${cut} 0 H${w - cut} Q${w} 0 ${w} ${cut} V${h - cut} Q${w} ${h} ${w - cut} ${h} H${cut} Q0 ${h} 0 ${h - cut} V${cut} Q0 0 ${cut} 0 Z`;
  }

  function centerOf(p) {
    return { x: p.x + p.w / 2, y: p.y + p.h / 2 };
  }

  function edgeAnchors(a, b) {
    const ac = centerOf(a);
    const bc = centerOf(b);
    const dx = bc.x - ac.x;
    const dy = bc.y - ac.y;
    if (Math.abs(dx) > Math.abs(dy) * 1.25) {
      return dx >= 0
        ? { x1: a.x + a.w, y1: ac.y, s1: 'right', x2: b.x, y2: bc.y, s2: 'left' }
        : { x1: a.x, y1: ac.y, s1: 'left', x2: b.x + b.w, y2: bc.y, s2: 'right' };
    }
    return dy >= 0
      ? { x1: ac.x, y1: a.y + a.h, s1: 'bottom', x2: bc.x, y2: b.y, s2: 'top' }
      : { x1: ac.x, y1: a.y, s1: 'top', x2: bc.x, y2: b.y + b.h, s2: 'bottom' };
  }

  function edgePath(a, b) {
    const p = edgeAnchors(a, b);
    const dist = Math.hypot(p.x2 - p.x1, p.y2 - p.y1);
    const cd = clamp(dist * 0.42, 26, 110);
    let c1x = p.x1, c1y = p.y1, c2x = p.x2, c2y = p.y2;
    if (p.s1 === 'bottom') c1y += cd;
    if (p.s1 === 'top') c1y -= cd;
    if (p.s1 === 'right') c1x += cd;
    if (p.s1 === 'left') c1x -= cd;
    if (p.s2 === 'top') c2y -= cd;
    if (p.s2 === 'bottom') c2y += cd;
    if (p.s2 === 'left') c2x -= cd;
    if (p.s2 === 'right') c2x += cd;
    return `M${p.x1} ${p.y1} C${c1x} ${c1y} ${c2x} ${c2y} ${p.x2} ${p.y2}`;
  }

  function edgeLabelText(edge, ctx) {
    if (!ctx) return '';
    switch (edge.label) {
      case 'queries': return `${ctx.queriesCount} 查询`;
      case 'results': return `${ctx.resultsCount} 结果`;
      case 'pages': return `${ctx.pagesCount} 页`;
      case 'claims': return `${ctx.claimsCount} 事实`;
      case 'new': return `${ctx.newCount} 新线索`;
      case 'relations': return `${ctx.relationCount} 关系`;
      default: return edge.label || '';
    }
  }

  function drawEdges(positions, ctx, run) {
    edgesG.replaceChildren();
    for (const edge of state.edges) {
      const a = positions.get(edge.from);
      const b = positions.get(edge.to);
      if (!a || !b) continue;
      const sa = run ? nodeStatus(edge.from, run, ctx) : 'pending';
      const sb = run ? nodeStatus(edge.to, run, ctx) : 'pending';
      const active = sa === 'active' || sb === 'active';
      const muted = sa === 'skipped' || sb === 'skipped';
      const classes = ['flow-edge'];
      if (edge.dashed) classes.push('is-dashed');
      if (edge.custom) classes.push('is-custom');
      if (active) classes.push('is-active');
      if (muted && !active) classes.push('is-muted');

      // 先挂到 DOM，label 才能用 getPointAtLength 找到曲线中点。
      const path = svgEl('path', { class: classes.join(' '), d: edgePath(a, b) });
      edgesG.appendChild(path);

      const text = edgeLabelText(edge, ctx);
      if (text) {
        let mx = 0;
        let my = 0;
        try {
          const pt = path.getPointAtLength(path.getTotalLength() / 2);
          mx = pt.x;
          my = pt.y;
        } catch (e) {
          mx = (a.x + b.x + a.w + b.w) / 4;
          my = (a.y + b.y + a.h + b.h) / 4;
        }
        const w = Math.max(20, text.length * 5.2 + 8);
        const g = svgEl('g', { class: 'edge-label-group' });
        g.appendChild(svgEl('rect', {
          class: 'edge-label-bg', x: mx - w / 2, y: my - 6, width: w, height: 12,
        }));
        const t = svgEl('text', { class: 'edge-label', x: mx, y: my + 3 });
        t.textContent = text;
        g.appendChild(t);
        edgesG.appendChild(g);
      }
    }
  }

  function drawNode(def, run, ctx) {
    const size = nodeSize(def);
    const pos = nodePos(def);
    const w = size.w;
    const h = size.h;
    const status = nodeStatus(def.id, run, ctx);
    const classes = ['flow-node'];
    if (def.branch) classes.push('is-branch');
    if (status === 'done') classes.push('is-done');
    if (status === 'active') classes.push('is-current');
    if (status === 'skipped') classes.push('is-skipped');
    if (status === 'conditional') classes.push('is-conditional');
    if (state.selected === def.id) classes.push('is-selected');
    if (status === 'failed') classes.push('is-alert');
    if (def.id === 'gaps' && ctx && ctx.gaps.length > 0) classes.push('is-alert');

    const g = svgEl('g', {
      class: classes.join(' '),
      transform: `translate(${pos.x},${pos.y})`,
      tabindex: '0',
      role: 'button',
      'aria-label': `${nodeLabel(def)}，${statusText(status)}`,
      'aria-expanded': state.selected === def.id ? 'true' : 'false',
      'aria-controls': 'flowDrawer',
    });
    g.dataset.id = def.id;

    const tip = svgEl('title');
    tip.textContent = `${def.no} ${nodeLabel(def)} · ${statusText(status)}`;
    g.appendChild(tip);

    g.appendChild(svgEl('path', { class: 'node-shape', d: nodePath(w, h, CUT) }));
    g.appendChild(svgEl('rect', {
      class: 'node-accent', x: 1, y: 12, width: 3.5, height: h - 24, rx: 1.75,
    }));
    g.appendChild(svgEl('path', {
      class: 'node-cut',
      d: '',
    }));

    const tagW = def.branch ? 28 : 34;
    const tagH = def.branch ? 18 : 19;
    g.appendChild(svgEl('rect', {
      class: 'node-tag', x: 14, y: 10, width: tagW, height: tagH, rx: 5, ry: 5,
    }));
    const tag = svgEl('text', {
      class: 'node-tag-text', x: 14 + tagW / 2, y: 10 + tagH / 2,
    });
    tag.textContent = def.no;
    g.appendChild(tag);

    const statusEl = svgEl('text', {
      class: 'node-status' + (status === 'failed' ? ' is-bad' : ''),
      x: w - 14, y: def.branch ? 20 : 21,
    });
    statusEl.textContent = statusText(status);
    g.appendChild(statusEl);

    if (!def.branch) {
      const eyebrow = svgEl('text', { class: 'node-eyebrow', x: 14, y: 42 });
      eyebrow.textContent = def.eyebrow;
      g.appendChild(eyebrow);
    }

    const title = svgEl('text', {
      class: 'node-title',
      x: 14,
      y: def.branch ? 51 : 61,
      'font-size': def.branch ? 13 : (nodeLabel(def).length > 8 ? 12.5 : 14),
    });
    title.textContent = truncate(nodeLabel(def), def.branch ? 10 : 12);
    g.appendChild(title);

    const metrics = nodeMetrics(def.id, ctx);
    const metric = svgEl('text', {
      class: 'node-metric',
      x: 14,
      y: def.branch ? 69 : 78,
    });
    metric.textContent = `${metrics[0]} / ${metrics[1]}`;
    g.appendChild(metric);

    g.addEventListener('pointerdown', onNodePointerDown);
    g.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        stopPlayback();
        selectNode(def.id);
      }
    });
    return g;
  }

  function renderGraph() {
    const run = currentRun();
    const ctx = run ? buildContext(run) : null;
    const defs = visibleNodeDefs();
    const positions = new Map();
    const frag = document.createDocumentFragment();

    for (const def of defs) {
      const size = nodeSize(def);
      const pos = nodePos(def);
      positions.set(def.id, { x: pos.x, y: pos.y, w: size.w, h: size.h });
      frag.appendChild(drawNode(def, run, ctx));
    }

    drawEdges(positions, ctx, run);
    nodesG.replaceChildren(frag);

    emptyBox.hidden = !!run;
    if (!run) {
      const p = emptyBox.querySelector('p');
      if (p) {
        if (state.error) p.textContent = `连不上本机服务：${state.error}。确认研究台正在运行，再刷新这一页。`;
        else if (!state.directions.length) p.textContent = '还没有探索方向。回到研究台创建一个方向，跑完一轮后这里会出现路径。';
        else p.textContent = '这个方向还没有跑过。回研究台点一次探索，路径会在这里展开。';
      }
    }
  }

  // ========================================================================
  // 平移 / 缩放 / 拖动
  // ========================================================================

  function applyView() {
    viewport.setAttribute('transform',
      `translate(${state.view.x} ${state.view.y}) scale(${state.view.k})`);
  }

  function setViewBox() {
    const rect = stage.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    svg.setAttribute('viewBox', `0 0 ${rect.width} ${rect.height}`);
  }

  function fitView() {
    const rect = stage.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    const defs = visibleNodeDefs();
    if (!defs.length) return;
    let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
    for (const def of defs) {
      const size = nodeSize(def);
      const pos = nodePos(def);
      minX = Math.min(minX, pos.x);
      minY = Math.min(minY, pos.y);
      maxX = Math.max(maxX, pos.x + size.w);
      maxY = Math.max(maxY, pos.y + size.h);
    }
    const pad = 34;
    const bw = Math.max(1, maxX - minX);
    const bh = Math.max(1, maxY - minY);
    const k = clamp(Math.min((rect.width - pad * 2) / bw, (rect.height - pad * 2) / bh), 0.35, 1.3);
    state.view.k = k;
    state.view.x = (rect.width - bw * k) / 2 - minX * k;
    state.view.y = (rect.height - bh * k) / 2 - minY * k;
    applyView();
    state.fitted = true;
    state.viewTouched = false;
    return k;
  }

  // 手机上整张图缩到一屏时字会小到读不出来；先落在可读的起始节点上，
  // “适应”仍可随时退回全图。
  function focusFlowStart() {
    const rect = stage.getBoundingClientRect();
    const defs = visibleNodeDefs();
    const def = defs.find((d) => !d.branch) || defs[0];
    if (!rect.width || !rect.height || !def) return;
    const size = nodeSize(def);
    const pos = nodePos(def);
    const k = 0.84;
    state.view.k = k;
    state.view.x = (rect.width - size.w * k) / 2 - pos.x * k;
    state.view.y = 32 - pos.y * k;
    applyView();
    state.fitted = true;
    state.viewTouched = true;
  }

  function resetView() {
    const rect = stage.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    const k = fitView();
    if (rect.width < 980 && k && k < 0.68) focusFlowStart();
  }

  function zoomAt(cx, cy, factor) {
    state.viewTouched = true;
    const rect = stage.getBoundingClientRect();
    const px = cx - rect.left;
    const py = cy - rect.top;
    const before = {
      x: (px - state.view.x) / state.view.k,
      y: (py - state.view.y) / state.view.k,
    };
    state.view.k = clamp(state.view.k * factor, 0.32, 2.4);
    state.view.x = px - before.x * state.view.k;
    state.view.y = py - before.y * state.view.k;
    applyView();
  }

  function zoomCenter(factor) {
    const rect = stage.getBoundingClientRect();
    zoomAt(rect.left + rect.width / 2, rect.top + rect.height / 2, factor);
  }

  function onNodePointerDown(e) {
    if (e.button !== 0) return;
    e.stopPropagation();
    const g = e.currentTarget;
    const id = g.dataset.id;
    const def = nodeDef(id);
    if (!def) return;
    const pos = nodePos(def);
    state.dragging = {
      id,
      g,
      startX: e.clientX,
      startY: e.clientY,
      origX: pos.x,
      origY: pos.y,
      moved: false,
    };
    g.classList.add('is-dragging');
    g.setPointerCapture(e.pointerId);
    g.addEventListener('pointermove', onNodePointerMove);
    g.addEventListener('pointerup', onNodePointerUp);
    g.addEventListener('pointercancel', onNodePointerUp);
    e.preventDefault();
  }

  function onNodePointerMove(e) {
    const d = state.dragging;
    if (!d) return;
    const dx = (e.clientX - d.startX) / state.view.k;
    const dy = (e.clientY - d.startY) / state.view.k;
    if (!d.moved && Math.hypot(dx, dy) < 3) return;
    d.moved = true;
    const x = d.origX + dx;
    const y = d.origY + dy;
    d.g.setAttribute('transform', `translate(${x},${y})`);
    setNodePos(d.id, x, y);

    // 拖动时只重画连线，保持节点本身的手感。
    const run = currentRun();
    const ctx = run ? buildContext(run) : null;
    const positions = new Map();
    for (const def of visibleNodeDefs()) {
      const size = nodeSize(def);
      const pos = nodePos(def);
      positions.set(def.id, { x: pos.x, y: pos.y, w: size.w, h: size.h });
    }
    drawEdges(positions, ctx, run);
  }

  function onNodePointerUp(e) {
    const d = state.dragging;
    if (!d) return;
    const g = d.g;
    g.classList.remove('is-dragging');
    g.removeEventListener('pointermove', onNodePointerMove);
    g.removeEventListener('pointerup', onNodePointerUp);
    g.removeEventListener('pointercancel', onNodePointerUp);
    try { g.releasePointerCapture(e.pointerId); } catch (err) { /* ignore */ }
    state.dragging = null;
    if (d.moved) {
      saveLayout();
      renderGraph();
    } else {
      stopPlayback();
      selectNode(d.id);
    }
  }

  function onPointerDown(e) {
    if (e.button !== 0) return;
    if (e.target.closest && e.target.closest('.flow-node')) return;
    state.panning = {
      startX: e.clientX,
      startY: e.clientY,
      x: state.view.x,
      y: state.view.y,
      moved: false,
    };
    svg.classList.add('is-panning');
    try { svg.setPointerCapture(e.pointerId); } catch (err) { /* ignore */ }
  }

  function onPointerMove(e) {
    const p = state.panning;
    if (!p) return;
    const dx = e.clientX - p.startX;
    const dy = e.clientY - p.startY;
    if (Math.hypot(dx, dy) > 2) p.moved = true;
    state.view.x = p.x + dx;
    state.view.y = p.y + dy;
    applyView();
  }

  function onPointerUp(e) {
    if (!state.panning) return;
    if (state.panning.moved) state.viewTouched = true;
    state.panning = null;
    svg.classList.remove('is-panning');
    try { svg.releasePointerCapture(e.pointerId); } catch (err) { /* ignore */ }
  }

  function onWheel(e) {
    e.preventDefault();
    const factor = e.deltaY < 0 ? 1.12 : 1 / 1.12;
    zoomAt(e.clientX, e.clientY, factor);
  }

  // ========================================================================
  // 选择 / 详情
  // ========================================================================

  function selectNode(id) {
    if (!id) return;
    if (state.selected === id) {
      state.selected = null;
    } else {
      state.selected = id;
    }
    renderGraph();
    renderDrawer();
    if (window.innerWidth <= 980) {
      drawer.classList.toggle('is-open', !!state.selected);
    }
  }

  function closeDrawer() {
    state.selected = null;
    drawer.classList.remove('is-open');
    renderGraph();
    renderDrawer();
  }

  function section(title, ...children) {
    const box = el('section', 'drawer-section');
    const head = el('div', 'drawer-section-head');
    head.appendChild(el('h3', null, title));
    box.appendChild(head);
    for (const child of children) {
      if (child !== null && child !== undefined) box.appendChild(child);
    }
    return box;
  }

  function muted(text) {
    return el('p', 'drawer-muted', text);
  }

  function metricGrid(items) {
    const grid = el('div', 'drawer-metrics');
    for (const item of items) {
      const cell = el('div', 'drawer-metric');
      cell.appendChild(el('b', null, item[0]));
      cell.appendChild(el('span', null, item[1]));
      grid.appendChild(cell);
    }
    return grid;
  }

  function kvList(rows) {
    const dl = el('dl', 'drawer-kv');
    for (const row of rows) {
      if (!row) continue;
      dl.appendChild(el('dt', null, row[0]));
      dl.appendChild(el('dd', null, row[1]));
    }
    return dl;
  }

  function linkNode(text, url) {
    const href = safeUrl(url);
    if (!href) return el('span', null, text);
    const a = el('a', 'drawer-link', text);
    a.href = href;
    a.target = '_blank';
    a.rel = 'noopener noreferrer';
    return a;
  }

  function queryList(queries) {
    if (!queries.length) return muted('本轮没有记录查询。');
    const box = el('div', 'drawer-queries');
    queries.slice(0, 24).forEach((q) => {
      const item = el('div', 'drawer-query');
      const text = q && typeof q === 'object' ? (q.q || '') : String(q);
      const lang = q && typeof q === 'object' ? (q.lang || '') : '';
      if (lang) item.appendChild(el('span', 'q-lang', lang));
      item.appendChild(el('span', 'q-text', text));
      box.appendChild(item);
    });
    if (queries.length > 24) box.appendChild(muted(`还有 ${queries.length - 24} 条查询未列出。`));
    return box;
  }

  function seedList(seeds) {
    if (!seeds.length) return muted('本轮没有本地种子，直接用查询检索。');
    const ul = el('ul', 'drawer-list');
    seeds.slice(0, 12).forEach((s) => {
      if (!s || typeof s !== 'object') return;
      const li = el('li', 'drawer-source-line');
      li.appendChild(linkNode(s.title || s.url || '(无标题)', s.url));
      const domain = hostOf(s.url);
      if (domain) li.appendChild(el('span', 'drawer-source-meta', domain));
      ul.appendChild(li);
    });
    return ul;
  }

  function sourceMix(mix) {
    const box = el('div', 'drawer-mix');
    const values = MIX_ORDER.map((k) => num(mix && mix[k]));
    const total = values.reduce((a, b) => a + b, 0);
    if (!total) return muted('本轮没有可归类的来源。');
    MIX_ORDER.forEach((k, i) => {
      const row = el('div', 'mix-row');
      row.appendChild(el('span', null, MIX_TEXT[k]));
      const bar = el('span', 'mix-bar');
      const fill = el('i');
      fill.style.width = `${pct(values[i], total)}%`;
      bar.appendChild(fill);
      row.appendChild(bar);
      row.appendChild(el('b', null, values[i]));
      box.appendChild(row);
    });
    return box;
  }

  function creatorList(creators) {
    if (!creators.length) return muted('这个方向没有配置优先播主。');
    const ul = el('ul', 'drawer-list');
    creators.forEach((c) => {
      const li = el('li');
      const line = el('div', 'drawer-list-head');
      line.appendChild(el('b', null, c.name || '未命名播主'));
      line.appendChild(el('span', 'q-lang', c.platform || 'video'));
      if (c.enabled === false) line.appendChild(el('span', 'drawer-flag', '停用'));
      li.appendChild(line);
      const meta = [];
      if (c.last_scan_at) meta.push(`上次扫描 ${shortTime(c.last_scan_at)}`);
      if (c.last_error) meta.push(c.last_error);
      if (meta.length) li.appendChild(el('span', 'drawer-sub', meta.join(' / ')));
      ul.appendChild(li);
    });
    return ul;
  }

  function findingsList(items, emptyText) {
    if (!items.length) return muted(emptyText);
    const box = el('div', 'drawer-findings');
    items.slice(0, 16).forEach((f) => {
      const row = el('div', 'drawer-finding');
      row.appendChild(el('p', null, truncate(f.text, 180)));
      const meta = el('div', 'drawer-source');
      const domain = f.domain || hostOf(f.page_url);
      if (domain) meta.appendChild(el('span', null, domain));
      if (f.layer) meta.appendChild(el('span', 'drawer-flag', f.layer === 'corroborated' ? '多源坐实' : (f.layer === 'single_source' ? '单一来源' : f.layer)));
      if (Number.isFinite(Number(f.confidence))) meta.appendChild(el('span', null, `置信 ${Number(f.confidence).toFixed(2)}`));
      const link = safeUrl(f.page_url);
      if (link) {
        const a = linkNode('原文', link);
        a.classList.add('drawer-source-link');
        meta.appendChild(a);
      }
      row.appendChild(meta);
      box.appendChild(row);
    });
    if (items.length > 16) box.appendChild(muted(`还有 ${items.length - 16} 条未列出。`));
    return box;
  }

  function relationsList(items) {
    if (!items.length) return muted('本轮没有发现关系。');
    const box = el('div');
    items.slice(0, 20).forEach((r) => {
      const row = el('div', 'drawer-relation');
      const head = el('div', 'drawer-list-head');
      head.appendChild(el('span', 'q-lang', r.type || '关系'));
      if (Number.isFinite(Number(r.confidence))) head.appendChild(el('b', 'drawer-conf', `置信 ${Number(r.confidence).toFixed(2)}`));
      row.appendChild(head);
      row.appendChild(el('p', null, r.summary || ''));
      const meta = [];
      if (r.provenance) meta.push(r.provenance);
      if (Number(r.evidence_count)) meta.push(`${r.evidence_count} 条证据`);
      if (meta.length) row.appendChild(el('span', 'drawer-sub', meta.join(' / ')));
      box.appendChild(row);
    });
    if (items.length > 20) box.appendChild(muted(`还有 ${items.length - 20} 条未列出。`));
    return box;
  }

  function leadsList(leads, onlyVideo) {
    const items = onlyVideo ? leads.filter((l) => l && l.is_video) : leads;
    if (!items.length) {
      return muted(onlyVideo ? '本轮没有读到视频页。' : '本轮没有额外的未抽取页面。');
    }
    const ul = el('ul', 'drawer-list');
    items.slice(0, 12).forEach((l) => {
      const li = el('li');
      const line = el('div', 'drawer-source-line');
      line.appendChild(linkNode(l.title || l.url || '(无标题)', l.url));
      if (l.is_video) line.appendChild(el('span', 'q-lang', '视频'));
      li.appendChild(line);
      const meta = [];
      if (l.domain) meta.push(l.domain);
      if (l.summary) meta.push(truncate(l.summary, 100));
      if (meta.length) li.appendChild(el('span', 'drawer-sub', meta.join(' / ')));
      ul.appendChild(li);
    });
    if (items.length > 12) ul.appendChild(muted(`还有 ${items.length - 12} 条未列出。`));
    return ul;
  }

  function traceList(ctx, steps) {
    if (!steps || !steps.length) return muted('这一步没有单独的执行轨迹。');
    const items = ctx.traces.filter((t) => steps.includes(t.step));
    if (!items.length) {
      return muted('本轮没有留下这个步骤的轨迹。旧轮次的轨迹可能已经滚出最近 120 条窗口。');
    }
    const box = el('div', 'drawer-traces');
    items.slice(0, 18).forEach((t) => {
      const row = el('div', 'drawer-trace');
      row.appendChild(el('time', null, clockTime(t.created_at)));
      const body = el('div');
      body.appendChild(el('span', 'tr-step', STEP_TEXT[t.step] || t.step));
      body.appendChild(document.createTextNode(t.detail || ''));
      row.appendChild(body);
      box.appendChild(row);
    });
    if (items.length > 18) box.appendChild(muted(`还有 ${items.length - 18} 条轨迹未列出。`));
    return box;
  }

  function parseResearch(run) {
    const md = String((run && run.markdown) || '');
    const claims = [];
    const sources = [];
    let sectionName = '';
    for (const line of md.split(/\r?\n/)) {
      if (/^##\s+关键事实/.test(line)) { sectionName = 'claims'; continue; }
      if (/^##\s+参考来源/.test(line)) { sectionName = 'sources'; continue; }
      if (/^##\s+/.test(line)) { sectionName = ''; continue; }
      if (sectionName === 'claims' && /^[-*]\s+/.test(line)) {
        claims.push(line.replace(/^[-*]\s+/, '').trim());
      } else if (sectionName === 'sources') {
        const m = line.match(/^\[(\d+)\]\s+\[([^\]]+)\]\((https?:\/\/[^)]+)\)\s*(?:—\s*(.*))?$/);
        if (m) sources.push({ n: m[1], title: m[2], url: m[3], meta: m[4] || '' });
      }
    }
    return { claims, sources };
  }

  function researchBlock(run) {
    const rid = num(run.research_run_id);
    if (!rid) return muted('本轮没有关联研究稿。');
    const cached = state.research.get(rid);
    if (!cached) {
      state.research.set(rid, { status: 'loading' });
      fetchJSON(`/api/research/run?id=${rid}`)
        .then((res) => {
          state.research.set(rid, { status: 'ok', run: res.run });
          if (state.runId === run.id) renderDrawer();
        })
        .catch((err) => {
          state.research.set(rid, { status: 'error', error: err.message || '读取失败' });
          if (state.runId === run.id) renderDrawer();
        });
      return muted('读取本轮研究稿…');
    }
    if (cached.status === 'loading') return muted('读取本轮研究稿…');
    if (cached.status === 'error') return muted(`研究稿读取失败：${cached.error}。可以稍后重试。`);
    const parsed = parseResearch(cached.run);
    const box = el('div');
    if (parsed.claims.length) {
      const ul = el('ul', 'drawer-list drawer-claims');
      parsed.claims.forEach((c) => ul.appendChild(el('li', null, c)));
      box.appendChild(section('事实句', ul));
    } else {
      box.appendChild(muted('研究稿里没有抽出事实句。'));
    }
    if (parsed.sources.length) {
      const ul = el('ul', 'drawer-list');
      parsed.sources.forEach((s) => {
        const li = el('li', 'drawer-source-line');
        li.appendChild(linkNode(s.title || s.url, s.url));
        if (s.meta) li.appendChild(el('span', 'drawer-source-meta', s.meta));
        ul.appendChild(li);
      });
      box.appendChild(section('参考来源', ul));
    }
    return box;
  }

  function editSection(def) {
    if (!state.edit) return null;
    const box = el('div', 'drawer-edit');
    box.appendChild(el('p', 'drawer-edit-note', '编排只改这张图的本地结构：位置、名称、连线和移除项。运行时检索策略还没有接上。'));
    const label = el('label');
    label.appendChild(el('span', null, '显示名称'));
    const input = el('input');
    input.type = 'text';
    input.maxLength = 24;
    input.value = nodeLabel(def);
    input.addEventListener('change', () => {
      setNodeLabel(def.id, input.value.trim());
      saveLayout();
      renderGraph();
      drawerTitle.textContent = nodeLabel(def);
      toast('名称已更新。');
    });
    label.appendChild(input);
    box.appendChild(label);

    if (def.custom) {
      const noteLabel = el('label');
      noteLabel.appendChild(el('span', null, '说明'));
      const ta = el('textarea');
      ta.rows = 3;
      ta.maxLength = 800;
      ta.value = def.note || '';
      ta.addEventListener('input', () => {
        const target = state.custom.find((n) => n.id === def.id);
        if (target) {
          target.note = ta.value;
          saveCustom();
        }
      });
      noteLabel.appendChild(ta);
      box.appendChild(noteLabel);
    }

    box.appendChild(connectionSection(def));

    if (def.custom) {
      const actions = el('div', 'drawer-actions');
      const del = el('button', 'danger', '删除这个注记');
      del.type = 'button';
      del.addEventListener('click', () => {
        if (!window.confirm('删除这个自定义注记？')) return;
        state.custom = state.custom.filter((n) => n.id !== def.id);
        state.edges = state.edges.filter((e) => e.from !== def.id && e.to !== def.id);
        saveCustom();
        saveEdges();
        state.selected = null;
        drawer.classList.remove('is-open');
        renderGraph();
        renderDrawer();
        toast('注记已删除。');
      });
      actions.appendChild(del);
      box.appendChild(actions);
    } else {
      const actions = el('div', 'drawer-actions');
      const remove = el('button', 'danger', '从图中移除');
      remove.type = 'button';
      remove.addEventListener('click', () => hideNode(def.id));
      actions.appendChild(remove);
      box.appendChild(actions);
    }

    const hidden = allNodeDefs().filter((d) => state.hidden.has(d.id));
    if (hidden.length) {
      const head = el('div', 'drawer-removed-head');
      head.appendChild(el('span', 'drawer-edit-sub', '已移除'));
      const all = el('button', 'drawer-restore', '全部恢复');
      all.type = 'button';
      all.addEventListener('click', restoreAllNodes);
      head.appendChild(all);
      box.appendChild(head);
      const ul = el('ul', 'drawer-list drawer-removed');
      hidden.forEach((d) => {
        const li = el('li');
        li.appendChild(el('span', null, d.title));
        const restore = el('button', 'drawer-restore', '恢复');
        restore.type = 'button';
        restore.addEventListener('click', () => restoreNode(d.id));
        li.appendChild(restore);
        ul.appendChild(li);
      });
      box.appendChild(ul);
    }

    if (edgesDiffer()) {
      const reset = el('button', 'drawer-reset-edges', '恢复标准连线');
      reset.type = 'button';
      reset.addEventListener('click', resetEdges);
      box.appendChild(reset);
    }
    return box;
  }

  function connectionSection(def) {
    const wrap = el('div', 'drawer-connections');
    wrap.appendChild(el('p', 'drawer-edit-sub', '流出连线'));
    const outgoing = state.edges.filter((e) => e.from === def.id);
    if (!outgoing.length) {
      wrap.appendChild(el('p', 'drawer-muted', '这个节点现在没有接出的线。'));
    } else {
      const ul = el('ul', 'drawer-list drawer-edge-list');
      outgoing.forEach((edge) => {
        const target = nodeDef(edge.to);
        const li = el('li');
        li.appendChild(el('span', null, target ? nodeLabel(target) : edge.to));
        if (edge.custom) li.appendChild(el('em', 'drawer-flag', '自定'));
        const remove = el('button', 'drawer-edge-remove', '×');
        remove.type = 'button';
        remove.title = '删除这条连线';
        remove.setAttribute('aria-label', `删除到${target ? nodeLabel(target) : edge.to}的连线`);
        remove.addEventListener('click', () => {
          state.edges = state.edges.filter((e) => !(e.from === edge.from && e.to === edge.to));
          saveEdges();
          renderGraph();
          renderDrawer();
          toast('连线已移除。');
        });
        li.appendChild(remove);
        ul.appendChild(li);
      });
      wrap.appendChild(ul);
    }

    const visible = visibleNodeDefs().filter((d) => d.id !== def.id);
    if (!visible.length) return wrap;
    const add = el('div', 'drawer-edge-add');
    const select = el('select');
    select.setAttribute('aria-label', '选择要连接的节点');
    visible.forEach((d) => {
      const opt = el('option', null, nodeLabel(d));
      opt.value = d.id;
      select.appendChild(opt);
    });
    const connect = el('button', null, '连接');
    connect.type = 'button';
    connect.addEventListener('click', () => {
      const to = select.value;
      if (!to || to === def.id) return;
      if (state.edges.some((e) => e.from === def.id && e.to === to)) {
        toast('这两个节点已经连过了。', true);
        return;
      }
      state.edges.push({ from: def.id, to, label: '自定', dashed: true, custom: true });
      saveEdges();
      renderGraph();
      if (!state.viewTouched) fitView();
      renderDrawer();
      toast('已加一条虚线。运行时顺序没有改变。');
    });
    add.appendChild(select);
    add.appendChild(connect);
    wrap.appendChild(add);
    return wrap;
  }

  function hideNode(id) {
    if (visibleNodeDefs().length <= 1) {
      toast('至少留一个节点。', true);
      return;
    }
    state.hidden.add(id);
    saveHidden();
    if (state.selected === id) state.selected = null;
    drawer.classList.remove('is-open');
    renderGraph();
    renderDrawer();
    if (!state.viewTouched) fitView();
    toast('已从这张图里移除。编排面板可以恢复。');
  }

  function restoreNode(id) {
    state.hidden.delete(id);
    saveHidden();
    renderGraph();
    renderDrawer();
    toast('节点已恢复。');
  }

  function restoreAllNodes() {
    if (!state.hidden.size) return;
    state.hidden.clear();
    saveHidden();
    renderGraph();
    if (!state.viewTouched) fitView();
    renderDrawer();
    toast('已恢复全部移除项。');
  }

  function edgesDiffer() {
    if (state.edges.length !== EDGE_DEFS.length) return true;
    return EDGE_DEFS.some((d) => !state.edges.some((e) => e.from === d.from && e.to === d.to));
  }

  function resetEdges() {
    if (!window.confirm('恢复标准连线？自定义连线会被删除，节点和注记保留。')) return;
    state.edges = EDGE_DEFS.map((e) => ({ ...e }));
    saveEdges();
    renderGraph();
    if (!state.viewTouched) fitView();
    renderDrawer();
    toast('已恢复标准连线。');
  }

  function renderDrawer() {
    const def = state.selected ? nodeDef(state.selected) : null;
    drawerBody.replaceChildren();
    if (!def) {
      drawerTitle.textContent = '选择一个节点';
      drawerEyebrow.textContent = '节点详情';
      drawerClose.hidden = true;
      const box = el('div', 'flow-drawer-empty');
      box.appendChild(el('span', 'ef-eyebrow', '详情'));
      box.appendChild(el('p', null, '点开左侧任意节点，这里会显示它做什么、本轮读到了什么，以及留下的轨迹。'));
      drawerBody.appendChild(box);
      return;
    }

    const run = currentRun();
    const ctx = run ? buildContext(run) : null;
    const status = nodeStatus(def.id, run, ctx);
    drawerClose.hidden = false;
    drawerEyebrow.textContent = `步骤 ${def.no} · ${def.eyebrow}`;
    drawerTitle.textContent = nodeLabel(def);

    drawerBody.appendChild(kvList([
      ['状态', statusText(status)],
      ['本轮', run ? `#${run.id}` : '还没有轮次'],
      ['耗时', run ? fmtSeconds(run.status === 'running' ? 0 : ctx.stats.seconds, run.status === 'running') : '—'],
      ['触发', run ? triggerLabel(run.trigger) : '—'],
    ]));
    drawerBody.appendChild(el('p', 'drawer-desc', NODE_DESC[def.id] || '本地注记。'));
    if (def.custom && def.note) drawerBody.appendChild(el('p', 'drawer-desc', def.note));

    if (run && ctx) {
      const metrics = nodeMetrics(def.id, ctx);
      const labels = METRIC_LABELS[def.id] || ['主计数', '副计数'];
      drawerBody.appendChild(section('本轮数字', metricGrid([
        [metrics[0], labels[0]],
        [metrics[1], labels[1]],
        [fmtSeconds(run.status === 'running' ? 0 : ctx.stats.seconds, run.status === 'running'), '耗时'],
        [statusText(status), '状态'],
      ])));
    }

    if (run && ctx) {
      if (def.id === 'plan') {
        drawerBody.appendChild(section('本轮角度',
          el('p', 'drawer-angle', run.angle || '未命名角度'),
          el('p', 'drawer-desc', ctx.plan.reason || '规划器没有留下理由。')));
        drawerBody.appendChild(section('查询队列', queryList(ctx.queries)));
        drawerBody.appendChild(section('本地种子', seedList(ctx.seeds)));
      } else if (def.id === 'creators') {
        drawerBody.appendChild(section('优先播主', creatorList((state.thread && state.thread.creators) || [])));
        if (ctx.creatorData.errors && ctx.creatorData.errors.length) {
          const ul = el('ul', 'drawer-list');
          ctx.creatorData.errors.forEach((e) => ul.appendChild(el('li', null, e)));
          drawerBody.appendChild(section('本轮没取到的', ul));
        }
        drawerBody.appendChild(section('说明', el('p', 'drawer-note', '优先播主先入场，但不豁免交叉核验：播主视频仍然要和官网或其他来源对得上。')));
      } else if (def.id === 'search') {
        drawerBody.appendChild(section('查询队列', queryList(ctx.queries)));
        drawerBody.appendChild(section('来源层级', sourceMix(ctx.stats.source_mix)));
        drawerBody.appendChild(section('视频通道', kvList([
          ['允许登录', ctx.videoLoginAllowed ? '是（本机）' : '否'],
          ['本轮使用', ctx.videoLogin ? '是' : '否，匿名'],
          ['视频命中', `${ctx.videoCount} 条`],
        ])));
      } else if (def.id === 'video') {
        drawerBody.appendChild(section('视频线索', leadsList(run.id === (state.thread.runs[0] || {}).id ? (state.thread.leads || []) : [], true)));
        drawerBody.appendChild(section('登录态', kvList([
          ['本轮允许', ctx.videoLoginAllowed ? '是' : '否'],
          ['实际使用', ctx.videoLogin ? '是，仅本机' : '否，匿名'],
        ])));
        drawerBody.appendChild(section('说明', el('p', 'drawer-note', '评论只作为旁证，不进入事实层。播放量高但属于二创、切片或纯反应的内容，不按高信任来源处理。')));
      } else if (def.id === 'fetch') {
        drawerBody.appendChild(section('读取概况', kvList([
          ['页面', `${ctx.pagesCount} 页`],
          ['实际请求', `${ctx.fetchedCount} 次`],
          ['缓存命中', `${ctx.cachedCount} 次`],
          ['失败', `${ctx.failedCount} 次`],
        ])));
        drawerBody.appendChild(section('未抽取的页面', leadsList(state.thread.leads || [], false)));
        if (ctx.failedCount) drawerBody.appendChild(el('p', 'drawer-note', '失败页面没有计入事实，也不会被当成“没有发生”。本轮结论会因此更保守。'));
      } else if (def.id === 'extract') {
        drawerBody.appendChild(researchBlock(run));
        drawerBody.appendChild(section('回退条件', ctx.fallbackTrace
          ? el('p', 'drawer-note', ctx.fallbackTrace.detail || '本轮触发了回退检索。')
          : el('p', 'drawer-desc', ctx.claimsCount > 0 ? '本轮直接抽到了事实，没有触发回退。' : '本轮没有抽到事实；若使用本地种子，会回退到网页搜索。')));
      } else if (def.id === 'verify') {
        drawerBody.appendChild(section('来源层级', sourceMix(ctx.stats.source_mix)));
        drawerBody.appendChild(section('本轮线索', findingsList(
          ctx.findingsTouched,
          '本轮没有线索进入核验。',
        )));
        drawerBody.appendChild(el('p', 'drawer-note', '至少两个独立域名相互印证，才会标成“多源坐实”。单源线索保留原文，但不冒充已确认事实。'));
      } else if (def.id === 'persist') {
        drawerBody.appendChild(section('新线索', findingsList(ctx.findingsNew, '本轮没有新增线索。')));
        drawerBody.appendChild(section('补强旧线索', findingsList(ctx.findingsReinforced, '本轮没有补强旧线索。')));
      } else if (def.id === 'gaps') {
        if (ctx.gaps.length) {
          const ul = el('ul', 'drawer-list');
          ctx.gaps.forEach((g) => ul.appendChild(el('li', null, g)));
          drawerBody.appendChild(section('本轮缺口', ul));
        } else {
          drawerBody.appendChild(section('本轮缺口', muted('没有记录到缺口。')));
        }
        drawerBody.appendChild(el('p', 'drawer-note', '缺口会被写进叙事末尾。它不是错误，而是这一轮仍然不知道的部分。'));
      } else if (def.id === 'relations') {
        drawerBody.appendChild(section('本轮关系', relationsList(ctx.relations)));
        drawerBody.appendChild(section('模型复核', kvList([
          ['升级次数', String(ctx.escalations)],
          ['叙事通道', laneLabel(ctx.stats.narrative_lane)],
        ])));
      } else if (def.id === 'narrative') {
        drawerBody.appendChild(section('本轮叙事',
          el('div', 'drawer-narrative', ctx.narrative || '本轮没有生成叙事。')));
        if (ctx.gaps.length) {
          const ul = el('ul', 'drawer-list');
          ctx.gaps.forEach((g) => ul.appendChild(el('li', null, g)));
          drawerBody.appendChild(section('写进末尾的缺口', ul));
        }
      } else if (def.id === 'notify') {
        drawerBody.appendChild(section('推送', el('p', 'drawer-desc', '若手机简讯已经配置，这一轮完成后会发出摘要。这里只显示流程位置，不读取任何推送地址或签名密钥。')));
        drawerBody.appendChild(section('本轮状态', kvList([
          ['流程', run.status === 'done' ? '已到达推送位' : statusText(run.status)],
          ['摘要长度', `${ctx.chars} 字`],
          ['角度', run.angle || '—'],
        ])));
      } else if (def.id === 'fallback') {
        drawerBody.appendChild(section('回退记录', ctx.fallbackTrace
          ? kvList([
            ['结果', ctx.fallbackTrace.detail || '已回退'],
            ['页面', String(num(ctx.fallbackTrace.data && ctx.fallbackTrace.data.pages))],
            ['事实', String(num(ctx.fallbackTrace.data && ctx.fallbackTrace.data.claims))],
          ])
          : muted('本轮没有触发回退检索。')));
        drawerBody.appendChild(el('p', 'drawer-note', '只有本地种子抽不出任何事实时才走这一步，避免每一轮都多打一次网页搜索。'));
      }

      const steps = TRACE_STEPS[def.id];
      if (steps && steps.length) {
        drawerBody.appendChild(section('本轮轨迹', traceList(ctx, steps)));
      }
      if (run.error) {
        drawerBody.appendChild(el('p', 'drawer-error', `本轮错误：${run.error}`));
      }
    } else {
      drawerBody.appendChild(section('等待数据', muted('选一个有探索轮次的方向，这里会显示实际发生的动作和数字。')));
    }

    const edit = editSection(def);
    if (edit) drawerBody.appendChild(edit);
  }

  // ========================================================================
  // 顶栏 / 轮次条
  // ========================================================================

  function fillDirectionSelect() {
    const sig = state.directions.map((d) => `${d.id}:${d.name}:${d.enabled ? 1 : 0}`).join('|');
    if (directionSelect.dataset.sig === sig) {
      if (state.directionId) directionSelect.value = String(state.directionId);
      return;
    }
    directionSelect.replaceChildren();
    if (!state.directions.length) {
      const o = el('option', null, '没有方向');
      o.value = '';
      directionSelect.appendChild(o);
      directionSelect.disabled = true;
    } else {
      directionSelect.disabled = false;
      for (const d of state.directions) {
        const o = el('option', null, `${d.name}${d.enabled === false ? ' · 已停用' : ''}`);
        o.value = String(d.id);
        directionSelect.appendChild(o);
      }
      if (state.directionId) directionSelect.value = String(state.directionId);
    }
    directionSelect.dataset.sig = sig;
  }

  function fillRunSelect() {
    const runs = (state.thread && state.thread.runs) || [];
    const sig = runs.map((r) => `${r.id}:${r.status}:${r.new_count}`).join('|');
    if (runSelect.dataset.sig === sig && document.activeElement !== runSelect) {
      if (state.runId) runSelect.value = String(state.runId);
      return;
    }
    if (document.activeElement === runSelect) return;
    runSelect.replaceChildren();
    if (!runs.length) {
      const o = el('option', null, '还没有轮次');
      o.value = '';
      runSelect.appendChild(o);
      runSelect.disabled = true;
    } else {
      runSelect.disabled = false;
      for (const r of runs) {
        const extra = num(r.new_count) ? ` · +${num(r.new_count)}` : '';
        const o = el('option', null,
          `#${r.id} · ${shortTime(r.started_at)} · ${statusLabel(r.status)}${extra}`);
        o.value = String(r.id);
        runSelect.appendChild(o);
      }
      if (state.runId) runSelect.value = String(state.runId);
    }
    runSelect.dataset.sig = sig;
  }

  function stripField(label, value, bad) {
    const span = el('span', 'run-field' + (bad ? ' is-bad' : ''));
    span.appendChild(document.createTextNode(label));
    span.appendChild(el('b', null, value));
    return span;
  }

  function renderRunStrip() {
    const run = currentRun();
    if (!run) {
      runStrip.hidden = true;
      runStrip.replaceChildren();
      return;
    }
    const ctx = buildContext(run);
    runStrip.hidden = false;
    runStrip.replaceChildren(
      stripField('状态', statusLabel(run.status), run.status === 'failed' || run.status === 'cancelled'),
      stripField('触发', triggerLabel(run.trigger)),
      stripField('开始', shortTime(run.started_at)),
      stripField('耗时', fmtSeconds(run.status === 'running' ? 0 : ctx.stats.seconds, run.status === 'running')),
      stripField('角度', truncate(run.angle || '—', 30)),
      stripField('检索', `${ctx.queriesCount} 查询 / ${ctx.pagesCount} 页`),
      stripField('事实', `${ctx.claimsCount} 条 / ${ctx.corroboratedCount} 坐实`),
      stripField('线索', `+${ctx.newCount} / 补强 ${ctx.reinforcedCount}`),
      stripField('关系', String(ctx.relationCount)),
      stripField('缺口', String(ctx.gaps.length), ctx.gaps.length > 0),
      stripField('叙事', laneLabel(ctx.stats.narrative_lane)),
    );
    if (run.error) runStrip.appendChild(stripField('错误', truncate(run.error, 36), true));
  }

  function renderState() {
    const run = currentRun();
    stateBox.classList.remove('is-live', 'is-bad');
    if (state.loading) {
      stateBox.textContent = '读取中';
      return;
    }
    if (state.error) {
      stateBox.textContent = '连接失败';
      stateBox.classList.add('is-bad');
      return;
    }
    if (!state.directionId) {
      stateBox.textContent = '没有方向';
      return;
    }
    if (!run) {
      stateBox.textContent = '还没有探索';
      return;
    }
    if (run.status === 'running') {
      stateBox.textContent = `#${run.id} · 进行中`;
      stateBox.classList.add('is-live');
    } else if (run.status === 'failed') {
      stateBox.textContent = `#${run.id} · 失败`;
      stateBox.classList.add('is-bad');
    } else if (run.status === 'cancelled') {
      stateBox.textContent = `#${run.id} · 已取消`;
      stateBox.classList.add('is-bad');
    } else {
      stateBox.textContent = `#${run.id} · 完成 · +${num(run.new_count)}`;
    }
  }

  function renderSubtitle() {
    const sub = $('flowSubtitle');
    const dir = currentDirection();
    const run = currentRun();
    if (!sub) return;
    if (dir && run) {
      sub.textContent = `方向「${dir.name}」· 第 ${run.id} 轮 · 角度「${truncate(run.angle || '未命名', 42)}」。点击节点看二级动作。`;
    } else if (dir) {
      sub.textContent = `方向「${dir.name}」还没有探索轮次。回研究台点一次探索，这里会出现完整路径。`;
    } else {
      sub.textContent = '选择一个方向与轮次。点击任意节点，查看这一步的动作、参数和本轮轨迹。';
    }
  }

  function renderAll(fit) {
    fillDirectionSelect();
    fillRunSelect();
    renderState();
    renderSubtitle();
    renderRunStrip();
    renderGraph();
    renderDrawer();
    if (fit) fitView();
  }

  function applyFollow() {
    liveBtn.classList.toggle('is-on', state.follow);
    liveBtn.setAttribute('aria-pressed', state.follow ? 'true' : 'false');
    liveBtn.title = state.follow ? '有新轮次时自动跟随' : '已暂停跟随，点一下回到最新一轮';
  }

  function toast(msg, bad) {
    if (state.toastTimer) clearTimeout(state.toastTimer);
    toastBox.textContent = msg;
    toastBox.classList.toggle('is-bad', !!bad);
    toastBox.hidden = false;
    state.toastTimer = setTimeout(() => {
      toastBox.hidden = true;
      state.toastTimer = 0;
    }, 2800);
  }

  function updateUrl() {
    try {
      const params = new URLSearchParams();
      if (state.directionId) params.set('direction', String(state.directionId));
      if (state.runId) params.set('run', String(state.runId));
      const q = params.toString();
      history.replaceState(null, '', q ? `?${q}` : location.pathname);
    } catch (e) { /* file:// 或权限受限时忽略 */ }
  }

  function drawerEditing() {
    const active = document.activeElement;
    return !!(active && drawer.contains(active) && /^(INPUT|TEXTAREA)$/.test(active.tagName));
  }

  // ========================================================================
  // 加载 / 轮询
  // ========================================================================

  async function applyThread(thread, opts) {
    state.thread = thread;
    const runs = Array.isArray(thread.runs) ? thread.runs : [];
    const latest = runs[0] || null;
    let next = state.runId;
    if (state.follow && latest) next = latest.id;
    else if (!next || !runs.some((r) => r.id === next)) next = latest ? latest.id : null;
    const changed = next !== state.runId;
    state.runId = next;
    state.error = '';
    fillRunSelect();
    renderState();
    renderSubtitle();
    renderRunStrip();
    renderGraph();
    if (!drawerEditing()) renderDrawer();
    updateUrl();
    if (changed && opts && opts.silent && state.follow && next) {
      toast(`已跟随新一轮 #${next}。`);
    }
    if (opts && opts.fit) resetView();
  }

  async function loadThread(opts) {
    if (!state.directionId) {
      state.thread = null;
      state.runId = null;
      renderAll(false);
      return;
    }
    state.loading = !(opts && opts.silent);
    renderState();
    try {
      const thread = await fetchJSON(`/api/directions/${state.directionId}/thread?limit=60`);
      state.loading = false;
      if (opts && opts.runId && Array.isArray(thread.runs)
        && thread.runs.some((r) => r.id === opts.runId)) {
        state.runId = opts.runId;
        state.follow = false;
        applyFollow();
      }
      await applyThread(thread, { silent: !!(opts && opts.silent), fit: !!(opts && opts.fit) });
    } catch (err) {
      state.loading = false;
      state.error = err.message || '读取失败';
      renderState();
      renderGraph();
      toast(`读取失败：${state.error}`, true);
    }
  }

  async function pollOnce() {
    if (document.hidden || state.loading) return;
    const seq = ++state.seq;
    try {
      const dirs = await fetchJSON('/api/directions');
      if (seq !== state.seq) return;
      const nextDirs = Array.isArray(dirs.directions) ? dirs.directions : [];
      const sigOld = state.directions.map((d) => `${d.id}:${d.name}:${d.enabled ? 1 : 0}`).join('|');
      const sigNew = nextDirs.map((d) => `${d.id}:${d.name}:${d.enabled ? 1 : 0}`).join('|');
      state.directions = nextDirs;
      if (sigOld !== sigNew) fillDirectionSelect();

      if (!state.directions.some((d) => d.id === state.directionId)) {
        state.directionId = state.directions[0] ? state.directions[0].id : null;
        state.runId = null;
        fillDirectionSelect();
        if (!state.directionId) {
          state.thread = null;
          renderAll(false);
          return;
        }
      }

      if (!state.directionId) return;
      const thread = await fetchJSON(`/api/directions/${state.directionId}/thread?limit=60`);
      if (seq !== state.seq) return;
      state.error = '';
      await applyThread(thread, { silent: true });
    } catch (err) {
      if (seq !== state.seq) return;
      state.error = err.message || '读取失败';
      renderState();
      renderGraph();
    }
  }

  // ========================================================================
  // 回放
  // ========================================================================

  function stopPlayback() {
    if (!state.playing) return;
    state.playing = false;
    if (state.playTimer) {
      clearTimeout(state.playTimer);
      state.playTimer = 0;
    }
    playBtn.classList.remove('is-on');
    playBtn.textContent = '回放';
    playBtn.setAttribute('aria-pressed', 'false');
  }

  function startPlayback() {
    if (!currentRun()) {
      toast('这个方向还没有可回放的轮次。', true);
      return;
    }
    stopPlayback();
    state.playing = true;
    state.playIndex = 0;
    playBtn.classList.add('is-on');
    playBtn.textContent = '停止';
    playBtn.setAttribute('aria-pressed', 'true');
    const step = () => {
      if (!state.playing) return;
      if (state.playIndex >= PLAY_ORDER.length) {
        stopPlayback();
        return;
      }
      const id = PLAY_ORDER[state.playIndex++];
      state.selected = id;
      renderGraph();
      renderDrawer();
      state.playTimer = setTimeout(step, 1050);
    };
    step();
  }

  // ========================================================================
  // 编排
  // ========================================================================

  function addCustomNode() {
    if (!state.edit) return;
    const rect = stage.getBoundingClientRect();
    const wx = (rect.width / 2 - state.view.x) / state.view.k;
    const wy = (rect.height / 2 - state.view.y) / state.view.k;
    const n = {
      id: `custom-${Date.now().toString(36)}`,
      title: '新动作',
      note: '',
      x: Math.round(wx - BR_W / 2),
      y: Math.round(wy - BR_H / 2),
      no: '＋',
      eyebrow: 'NOTE',
      branch: true,
      custom: true,
    };
    if (state.custom.length >= 40) {
      toast('本地注记最多 40 个。先删掉不用的，再加新的。', true);
      return;
    }
    state.custom.push(n);
    saveCustom();
    state.selected = n.id;
    renderGraph();
    renderDrawer();
    drawer.classList.add('is-open');
    toast('已添加注记。右侧可以改名称和说明。');
  }

  // ========================================================================
  // 主题
  // ========================================================================

  function applyThemeLabel() {
    const btn = $('flowTheme');
    if (!btn) return;
    const dark = document.documentElement.dataset.theme === 'dark';
    btn.textContent = dark ? '浅色' : '深色';
    btn.setAttribute('aria-label', dark ? '浅色，切换到浅色主题' : '深色，切换到深色主题');
    btn.title = dark ? '切换到浅色主题' : '切换到深色主题';
  }

  function toggleTheme() {
    const dark = document.documentElement.dataset.theme === 'dark';
    const next = dark ? 'light' : 'dark';
    document.documentElement.dataset.theme = next;
    save('qianqie.theme', next);
    applyThemeLabel();
  }

  // ========================================================================
  // 事件绑定 / 启动
  // ========================================================================

  function bind() {
    directionSelect.addEventListener('change', () => {
      stopPlayback();
      state.directionId = Number(directionSelect.value) || null;
      state.runId = null;
      state.selected = null;
      state.research.clear();
      drawer.classList.remove('is-open');
      if (state.directionId) save(KEYS.direction, String(state.directionId));
      updateUrl();
      loadThread({ fit: true });
    });

    runSelect.addEventListener('change', () => {
      stopPlayback();
      state.runId = Number(runSelect.value) || null;
      state.follow = false;
      applyFollow();
      save(KEYS.follow, '0');
      renderState();
      renderSubtitle();
      renderRunStrip();
      renderGraph();
      renderDrawer();
      updateUrl();
    });

    liveBtn.addEventListener('click', () => {
      state.follow = !state.follow;
      save(KEYS.follow, state.follow ? '1' : '0');
      applyFollow();
      if (state.follow && state.thread && state.thread.runs && state.thread.runs[0]) {
        state.runId = state.thread.runs[0].id;
        fillRunSelect();
        renderState();
        renderSubtitle();
        renderRunStrip();
        renderGraph();
        renderDrawer();
        updateUrl();
        toast('已回到最新一轮。');
      }
    });

    playBtn.addEventListener('click', () => {
      if (state.playing) stopPlayback();
      else startPlayback();
    });

    editBtn.addEventListener('click', () => {
      state.edit = !state.edit;
      editBtn.classList.toggle('is-on', state.edit);
      editBtn.setAttribute('aria-pressed', state.edit ? 'true' : 'false');
      addBtn.hidden = !state.edit;
      $('flowHint').textContent = state.edit
        ? '编排：拖动节点 · 连出新线 · 移除节点 / 添加注记。改动只存在本机。'
        : '拖动空白处平移 · 滚轮缩放 · 拖动节点调整位置';
      renderDrawer();
      toast(state.edit ? '编排已开启。改动只存在这个浏览器里。' : '编排已关闭。');
    });

    addBtn.addEventListener('click', addCustomNode);

    $('flowFit').addEventListener('click', fitView);
    $('flowZoomIn').addEventListener('click', () => zoomCenter(1.18));
    $('flowZoomOut').addEventListener('click', () => zoomCenter(1 / 1.18));
    $('flowResetLayout').addEventListener('click', () => {
      const labels = {};
      Object.keys(state.layout).forEach((id) => {
        const item = state.layout[id];
        if (item && typeof item.label === 'string' && item.label.trim()) labels[id] = { label: item.label };
      });
      state.layout = labels;
      saveLayout();
      state.fitted = false;
      renderGraph();
      resetView();
      toast('已恢复标准布局。名称、自定义注记、连线和移除项保留。');
    });

    $('flowTheme').addEventListener('click', toggleTheme);
    drawerClose.addEventListener('click', closeDrawer);
    drawer.querySelector('.flow-drawer-head').addEventListener('click', (e) => {
      if (window.innerWidth <= 980 && e.target === e.currentTarget) {
        drawer.classList.toggle('is-open');
      }
    });

    svg.addEventListener('pointerdown', onPointerDown);
    svg.addEventListener('pointermove', onPointerMove);
    svg.addEventListener('pointerup', onPointerUp);
    svg.addEventListener('pointercancel', onPointerUp);
    svg.addEventListener('wheel', onWheel, { passive: false });

    window.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') {
        if (state.playing) stopPlayback();
        else if (state.selected) closeDrawer();
      }
      if ((e.key === '+' || e.key === '=') && !/input|textarea|select/i.test(document.activeElement.tagName)) {
        e.preventDefault();
        zoomCenter(1.18);
      }
      if (e.key === '-' && !/input|textarea|select/i.test(document.activeElement.tagName)) {
        e.preventDefault();
        zoomCenter(1 / 1.18);
      }
    });

    let resizeTimer = 0;
    const onResize = () => {
      setViewBox();
      if (resizeTimer) clearTimeout(resizeTimer);
      resizeTimer = setTimeout(() => {
        resizeTimer = 0;
        if (!state.viewTouched) fitView();
      }, 160);
    };
    if (window.ResizeObserver) {
      const ro = new ResizeObserver(onResize);
      ro.observe(stage);
    } else {
      window.addEventListener('resize', onResize);
    }
    window.addEventListener('resize', onResize);

    document.addEventListener('visibilitychange', () => {
      if (!document.hidden && state.follow) pollOnce();
    });

    if (window.matchMedia('(pointer:coarse)').matches) {
      const hint = $('flowHint');
      if (hint) hint.textContent = '拖动空白处平移 · 点按节点看详情 · 用 ＋ / － 缩放';
    }
  }

  async function boot() {
    const params = new URLSearchParams(location.search);
    const dirParam = Number(params.get('direction')) || 0;
    const runParam = Number(params.get('run')) || 0;
    state.follow = loadBool(KEYS.follow, true);

    bind();
    applyFollow();
    applyThemeLabel();
    playBtn.setAttribute('aria-pressed', 'false');
    editBtn.setAttribute('aria-pressed', 'false');
    setViewBox();

    state.loading = true;
    renderState();
    try {
      const dirs = await fetchJSON('/api/directions');
      state.directions = Array.isArray(dirs.directions) ? dirs.directions : [];
      const saved = Number(localStorage.getItem(KEYS.direction) || 0);
      let id = dirParam || saved;
      if (!state.directions.some((d) => d.id === id)) id = state.directions[0] ? state.directions[0].id : null;
      state.directionId = id;
      if (id) save(KEYS.direction, String(id));
      fillDirectionSelect();

      if (!id) {
        state.loading = false;
        renderAll(false);
        toast('还没有探索方向。先回研究台创建一个。', true);
      } else {
        const thread = await fetchJSON(`/api/directions/${id}/thread?limit=60`);
        state.loading = false;
        if (runParam && Array.isArray(thread.runs) && thread.runs.some((r) => r.id === runParam)) {
          state.runId = runParam;
          state.follow = false;
          applyFollow();
        }
        await applyThread(thread, { fit: true });
      }
    } catch (err) {
      state.loading = false;
      state.error = err.message || '读取失败';
      renderAll(false);
      toast(`连接失败：${state.error}`, true);
    }

    state.poll = setInterval(pollOnce, POLL_MS);
    setTimeout(() => { if (!state.fitted) resetView(); }, 60);
    // 入场动效只在首次渲染播放，轮询与选中重绘时不再重播。
    setTimeout(() => document.documentElement.classList.remove('flow-intro'), 1400);
  }

  document.documentElement.classList.add('flow-intro');
  boot();
})();
