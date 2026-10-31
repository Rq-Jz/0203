// 分层/缺口 UI 冒烟检查：方向 32 应显示缺口，方向 35 应显示分层标签。
// 说明：33 的最近一轮曾被服务重启取消、没有线索，分层摘要为空是数据状态，不是渲染问题。
const { chromium } = require('playwright-core');
const fs = require('fs');
const os = require('os');
const path = require('path');

const BASE = process.env.QQ_URL || 'http://127.0.0.1:8788';
const SHOT = path.join(process.env.QQ_SHOT_DIR || os.tmpdir(), 'qq-ui-layers.png');

async function main() {
  const exe = [
    'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Microsoft/Edge/Application/msedge.exe'
  ].find(p => fs.existsSync(p));
  const browser = await chromium.launch({ headless: true, ...(exe ? { executablePath: exe } : {}) });
  const page = await browser.newPage({ viewport: { width: 1440, height: 1000 } });
  const failures = [];
  try {
    await page.goto(BASE + '/', { waitUntil: 'networkidle' });
    await page.waitForTimeout(800);

    const pick = async (id) => {
      const row = page.locator('.dir-row[data-id="' + id + '"]');
      await row.waitFor({ timeout: 10000 });
      await row.click();
      await page.waitForTimeout(1200);
    };

    await pick(32);
    const gapsVisible = await page.locator('#gapsSection').isVisible();
    const gapText = (await page.locator('#gapList').innerText()).trim();
    if (!gapsVisible) failures.push('方向 32 的缺口区没有显示');
    if (!gapText.includes('官网')) failures.push('方向 32 的缺口文案不对：' + gapText);

    await pick(35);
    const layersVisible = await page.locator('#layerSummary').isVisible();
    const layerText = (await page.locator('#layerSummary').innerText()).trim();
    const layerPills = await page.locator('#findingList .f-single, #findingList .f-video-claim').count();
    if (!layersVisible) failures.push('方向 35 的分层摘要没有显示');
    if (!layerText.includes('视频说法')) failures.push('方向 35 的分层摘要缺视频说法：' + layerText);
    if (!layerPills) failures.push('方向 35 的线索行没有分层标签');

    await page.locator('#story').evaluate(el => { el.scrollTop = 0; });
    await page.screenshot({ path: SHOT, fullPage: false });
    console.log(JSON.stringify({ ok: !failures.length, failures, gapsVisible, gapText, layerText, layerPills, shot: SHOT }, null, 1));
  } finally {
    await browser.close();
  }
  if (failures.length) process.exitCode = 1;
}

main().catch(err => { console.error(err); process.exit(1); });
