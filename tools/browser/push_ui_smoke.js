// Read-only UI check for the push settings dialog. Never saves or sends.
// Usage: node push_ui_smoke.js   (server must already be running)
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
  await page.waitForTimeout(500);

  check('push button is visible', await page.locator('#pushToggle').isVisible());
  await page.locator('#pushToggle').click();
  await page.waitForSelector('#pushDialog[open]');
  await page.waitForFunction(() => {
    const el = document.querySelector('#pushStateDelivery');
    return el && el.textContent !== '读取中';
  });
  await page.waitForTimeout(250);

  check('push dialog opens', await page.locator('#pushDialog').evaluate(el => el.open));
  check('webhook field stays empty after load', (await page.locator('#pushWebhook').inputValue()) === '');
  check('sign secret stays empty after load', (await page.locator('#pushSecret').inputValue()) === '');
  check('sign secret is masked', await page.locator('#pushSecret').getAttribute('type') === 'password');
  check('delivery state is readable', (await page.locator('#pushStateDelivery').textContent()).length > 3);
  check('save is available on loopback', !(await page.locator('#savePushBtn').isDisabled()));
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-push-1440.png') });

  await page.setViewportSize({ width: 375, height: 812 });
  await page.waitForTimeout(400);
  check('no horizontal overflow at 375', await page.evaluate(
    () => document.documentElement.scrollWidth <= window.innerWidth + 1));
  check('dialog fits the phone viewport', await page.locator('#pushDialog').evaluate(
    el => el.getBoundingClientRect().right <= window.innerWidth + 1));
  check('dialog footer stays reachable at 375', await page.locator('#pushDialog .modal-foot').evaluate(el => {
    const r = el.getBoundingClientRect();
    return r.top >= 0 && r.bottom <= window.innerHeight + 1;
  }));
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-push-375.png') });

  await page.setViewportSize({ width: 1024, height: 800 });
  await page.waitForTimeout(300);
  await page.screenshot({ path: path.join(SHOT_DIR, 'qq-push-1024.png') });

  await page.locator('#pushDialog [data-close-dialog]').first().click();
  await page.waitForTimeout(200);
  check('dialog closes', !(await page.locator('#pushDialog').evaluate(el => el.open)));
  check('no page or request errors', errors.length === 0);
  if (errors.length) console.log(errors.join('\n'));

  await browser.close();
  console.log(failures ? failures + ' CHECK(S) FAILED' : 'ALL PASS');
  process.exit(failures ? 1 : 0);
})().catch(err => { console.error(err); process.exit(1); });
