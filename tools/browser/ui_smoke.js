// Read-only UI smoke check for the research console.
// Usage: node ui_smoke.js   (run inside tools/browser)
const { chromium } = require('playwright-core');
const fs = require('fs');
const os = require('os');
const path = require('path');

const BASE = process.env.QQ_URL || 'http://127.0.0.1:8788';
const SHOT_DIR = process.env.QQ_SHOT_DIR || os.tmpdir();
let failures = 0;

function check(name, ok) {
  console.log((ok ? 'PASS  ' : 'FAIL  ') + name);
  if (!ok) failures++;
}

async function findVideoFinding() {
  try {
    const dirs = await (await fetch(BASE + '/api/directions')).json();
    for (const dir of dirs.directions || []) {
      const thread = await (await fetch(BASE + '/api/directions/' + dir.id + '/thread?limit=1')).json();
      const video = (thread.findings || []).find(f =>
        f.is_video && f.video && f.video.platform);
      if (video) {
        return {
          dirId: dir.id,
          id: video.id,
          comments: Number(video.video.comment_sampled || 0)
        };
      }
    }
  } catch (err) {
    console.log('video lookup failed:', err.message);
  }
  return null;
}

async function findRunWithNarrative() {
  try {
    const dirs = await (await fetch(BASE + '/api/directions')).json();
    const dir = (dirs.directions || [])[0];
    if (!dir) return 0;
    const thread = await (await fetch(BASE + '/api/directions/' + dir.id + '/thread?limit=12')).json();
    const run = (thread.runs || []).find(r =>
      r.status === 'done' && typeof r.narrative === 'string' && r.narrative.trim().length > 0);
    return run ? run.id : 0;
  } catch {
    return 0;
  }
}

async function checkAskDefaults(page) {
  check('ask mode controls are visible', await page.locator('.ask-mode-btn').count() === 3);
  check('ask defaults to smart mode',
    await page.locator('.ask-mode-btn[data-ask-mode="auto"]').getAttribute('aria-pressed') === 'true');
  check('video login is off by default', !(await page.locator('#askLogin').isChecked()));
  const browserState = await (await fetch(BASE + '/api/browser')).json();
  const loginReady = !!(browserState.browser && browserState.browser.login_profile);
  check('video login follows the global switch',
    (await page.locator('#askLogin').isDisabled()) === !loginReady);
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-ask.png') });
}

async function selectFirstVisibleFinding(page) {
  await page.locator('.scope-btn[data-scope="all"]').click();
  await page.waitForTimeout(250);
  const first = page.locator('#findingList .finding-row').first();
  if (!(await first.count())) return false;
  await first.click();
  await page.waitForTimeout(600);
  return true;
}

(async () => {
  const browser = await chromium.launch({
    headless: true,
    executablePath: 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe'
  });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', err => errors.push('pageerror: ' + err.message));
  page.on('console', msg => { if (msg.type() === 'error') errors.push('console: ' + msg.text()); });
  page.on('response', res => {
    if (res.url().startsWith(BASE) && res.status() >= 400) {
      errors.push('http ' + res.status() + ': ' + res.url());
    }
  });

  await page.goto(BASE + '/', { waitUntil: 'networkidle' });
  await page.waitForTimeout(800);

  const dirCount = await page.locator('#directionList .dir-row').count();
  check('direction rail has an active direction', dirCount > 0);

  let citeCount = await page.locator('#narrative .cite').count();
  if (!citeCount) {
    // A failed latest run legitimately has no narrative. Check the newest
    // successful run instead of silently skipping the citation assertions.
    const prior = await findRunWithNarrative();
    if (prior) {
      await page.selectOption('#runSelect', String(prior));
      await page.waitForTimeout(600);
      citeCount = await page.locator('#narrative .cite').count();
      console.log('INFO  latest run has no narrative; checked RUN ' + prior);
    }
  }
  check('narrative contains citation chips', citeCount > 0);

  if (citeCount) {
    const before = await page.locator('#story').evaluate(el => el.scrollTop);
    await page.locator('#narrative .cite').first().click();
    await page.waitForTimeout(500);
    const after = await page.locator('#story').evaluate(el => el.scrollTop);
    check('citation click keeps narrative scroll position', Math.abs(after - before) < 4);
    check('citation click fills the evidence panel', await page.locator('#evidenceBody .ev-claim').count() > 0);
  }

  // Find a finding with saved explain history so the collapsed ask log can be
  // exercised without making a new cloud call.
  let historyFinding = 0;
  try {
    const dirs = await (await fetch(BASE + '/api/directions')).json();
    const active = (dirs.directions || []).find(d => d.id);
    if (active) {
      const thread = await (await fetch(BASE + '/api/directions/' + active.id + '/thread?limit=12')).json();
      for (const f of thread.findings || []) {
        const hist = await (await fetch(BASE + '/api/findings/' + f.id + '/explain/history')).json();
        if ((hist.messages || []).length) { historyFinding = f.id; break; }
      }
    }
  } catch (err) {
    console.log('history lookup failed:', err.message);
  }

  await page.locator('#story').evaluate(el => { el.scrollTop = 0; });
  await page.waitForTimeout(200);
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-1440.png') });

  if (historyFinding) {
    await page.locator('.scope-btn[data-scope="all"]').click();
    await page.waitForTimeout(250);
    const row = page.locator('.finding-row[data-fid="' + historyFinding + '"]');
    if (await row.count()) {
      await row.click();
      await page.waitForTimeout(600);
      check('saved explain history exposes the log toggle', !(await page.locator('#askToggle').isHidden()));
      check('ask log is collapsed by default', await page.locator('#askLog').isHidden());
      await page.locator('#askToggle').click();
      await page.waitForTimeout(250);
      check('ask toggle expands the saved history', !(await page.locator('#askLog').isHidden()));
      check('ask mode controls are visible', await page.locator('.ask-mode-btn').count() === 3);
      check('ask defaults to smart mode',
        await page.locator('.ask-mode-btn[data-ask-mode="auto"]').getAttribute('aria-pressed') === 'true');
      check('video login is off by default', !(await page.locator('#askLogin').isChecked()));
      const browserState = await (await fetch(BASE + '/api/browser')).json();
      const loginReady = !!(browserState.browser && browserState.browser.login_profile);
      check('video login follows the global switch',
        (await page.locator('#askLogin').isDisabled()) === !loginReady);
      await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-ask.png') });
      await page.locator('#askToggle').click();
    } else if (await selectFirstVisibleFinding(page)) {
      console.log('INFO  history finding is not in the rendered list; checked ask defaults');
      await checkAskDefaults(page);
    }
  } else if (await selectFirstVisibleFinding(page)) {
    // No saved history: still verify the controls are present and default to
    // anonymous. This does not send a follow-up.
    await checkAskDefaults(page);
  } else {
    console.log('skip ask checks: no findings on this profile');
  }

  const video = await findVideoFinding();
  if (video) {
    await page.locator('.dir-row[data-id="' + video.dirId + '"] .dir-main').click();
    await page.waitForTimeout(700);
    await page.locator('.scope-btn[data-scope="all"]').click();
    await page.waitForTimeout(250);
    const vrow = page.locator('.finding-row[data-fid="' + video.id + '"]');
    check('video finding is rendered', await vrow.count() > 0);
    if (await vrow.count()) {
      check('video finding shows a platform badge', await vrow.locator('.f-video').count() > 0);
      await vrow.click();
      await page.waitForTimeout(600);
      check('video evidence section is visible', await page.locator('#evidenceBody .ev-video').count() > 0);
      check('video-only warning pill is shown', await page.locator('#evidenceBody .ev-pill.warn').count() > 0);
      if (video.comments > 0) {
        check('video evidence lists sampled comments', await page.locator('#evidenceBody .ev-comment').count() > 0);
        check('video evidence says comments are not proof',
          (await page.locator('#evidenceBody').innerText()).includes('评论只是观众观点'));
      } else {
        console.log('skip comment checks: this video has no sampled comments');
      }
      await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-video.png') });
      check('no horizontal overflow with video evidence',
        await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth + 1));
    }
  } else {
    console.log('skip video checks: no video finding on this profile');
  }

  const dialogWasOpen = await page.locator('#directionDialog').evaluate(el => el.open);
  if (!dialogWasOpen) {
    await page.locator('.dir-menu').first().click();
    await page.waitForTimeout(250);
    check('direction dialog opens', await page.locator('#directionDialog').evaluate(el => el.open));
    await page.locator('#directionDialog [data-close-dialog]').first().click();
    await page.waitForTimeout(200);
  }

  await page.keyboard.press('Control+K');
  await page.waitForTimeout(150);
  check('Ctrl+K focuses the command bar', await page.evaluate(() => document.activeElement && document.activeElement.id === 'commandInput'));

  await page.setViewportSize({ width: 1280, height: 860 });
  await page.locator('#story').evaluate(el => { el.scrollTop = 0; });
  await page.waitForTimeout(400);
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-1280.png') });
  check('no horizontal overflow at 1280', await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth + 1));

  await page.setViewportSize({ width: 1024, height: 800 });
  await page.waitForTimeout(400);
  await page.locator('#findingList .finding-row').first().click();
  await page.waitForTimeout(500);
  check('narrow layout opens the evidence drawer', await page.locator('#evidence').evaluate(el => el.classList.contains('open')));
  check('no horizontal overflow at 1024', await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth + 1));
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ui-1024.png') });

  check('no page or request errors', errors.length === 0);
  if (errors.length) console.log(errors.join('\n'));

  await browser.close();
  console.log(failures ? failures + ' CHECK(S) FAILED' : 'ALL PASS');
  process.exit(failures ? 1 : 0);
})().catch(err => { console.error(err); process.exit(1); });
