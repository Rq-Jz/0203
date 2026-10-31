// Follow-up UI smoke check. Starts one research follow-up, verifies the
// progress stream and cancel control, then stops it. Server must be running.
// Usage: node ask_ui_smoke.js
const { chromium } = require('playwright-core');
const os = require('os');
const path = require('path');

const BASE = process.env.QQ_URL || 'http://127.0.0.1:8788';
const SHOT_DIR = process.env.QQ_SHOT_DIR || os.tmpdir();
let failures = 0;

function check(name, ok) {
  console.log((ok ? 'PASS  ' : 'FAIL  ') + name);
  if (!ok) failures++;
}

async function firstFinding() {
  const dirs = await (await fetch(BASE + '/api/directions')).json();
  for (const dir of dirs.directions || []) {
    const thread = await (await fetch(BASE + '/api/directions/' + dir.id + '/thread?limit=20')).json();
    const finding = (thread.findings || [])[0];
    if (finding) return { dirId: dir.id, id: finding.id };
  }
  return null;
}

(async () => {
  const target = await firstFinding();
  if (!target) {
    console.log('SKIP  no findings on this profile');
    return;
  }
  const browser = await chromium.launch({
    headless: true,
    executablePath: 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe'
  });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', err => errors.push('pageerror: ' + err.message));
  page.on('console', msg => { if (msg.type() === 'error') errors.push('console: ' + msg.text()); });

  await page.goto(BASE + '/', { waitUntil: 'networkidle' });
  await page.waitForTimeout(800);
  await page.locator('.dir-row[data-id="' + target.dirId + '"] .dir-main').click();
  await page.waitForTimeout(600);
  await page.locator('.scope-btn[data-scope="all"]').click();
  await page.waitForTimeout(250);
  const row = page.locator('.finding-row[data-fid="' + target.id + '"]');
  check('finding is rendered for ask test', await row.count() > 0);
  if (!(await row.count())) { await browser.close(); process.exit(1); }
  await row.click();
  await page.waitForTimeout(700);

  check('ask modes are present', await page.locator('.ask-mode-btn').count() === 3);
  check('ask defaults to smart mode',
    await page.locator('.ask-mode-btn[data-ask-mode="auto"]').getAttribute('aria-pressed') === 'true');
  check('ask login is off by default', !(await page.locator('#askLogin').isChecked()));

  await page.locator('.ask-mode-btn[data-ask-mode="research"]').click();
  check('research mode can be selected',
    await page.locator('.ask-mode-btn[data-ask-mode="research"]').getAttribute('aria-pressed') === 'true');
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ask-controls.png') });

  await page.locator('#askInput').fill('latest Funtap news update');
  await page.locator('#askSend').click();
  await page.waitForTimeout(400);
  check('stop control appears while streaming', !(await page.locator('#askStop').isHidden()));

  let sawTrace = false;
  try {
    await page.waitForSelector('.ask-trace-line', { timeout: 45000 });
    sawTrace = true;
  } catch {}
  check('follow-up streams retrieval progress', sawTrace);
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-ask-streaming.png') });

  if (await page.locator('#askStop').isVisible()) {
    await page.locator('#askStop').click();
    await page.waitForTimeout(350);
    check('stop hides after cancelling', await page.locator('#askStop').isHidden());
  } else {
    console.log('INFO  follow-up finished before cancel');
  }

  check('no page errors', errors.length === 0);
  if (errors.length) console.log(errors.join('\n'));
  await browser.close();
  console.log(failures ? failures + ' CHECK(S) FAILED' : 'ALL PASS');
  process.exit(failures ? 1 : 0);
})().catch(err => { console.error(err); process.exit(1); });
