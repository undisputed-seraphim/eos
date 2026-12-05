// Headless Chrome golden test for samples/00_triangle.
import fs from 'node:fs';
import path from 'node:path';
import { findChrome, runImgDiff, skipCode, startServer } from './harness.mjs';

function parseArgs() {
  const args = { out: null };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--imgdiff') args.imgdiff = argv[++i];
    else if (argv[i] === '--golden') args.golden = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root || !args.imgdiff || !args.golden) {
    throw new Error('usage: run_triangle.mjs --app FILE --root DIR --imgdiff FILE --golden FILE');
  }
  return args;
}

async function main() {
  const args = parseArgs();
  if (!fs.existsSync(args.app) || !fs.existsSync(args.root)) {
    console.error(`missing wasm build: ${args.app}`);
    return skipCode;
  }
  const chrome = findChrome();
  if (!chrome) {
    console.error('no Chrome for Testing build found; set EOS_CHROME_EXECUTABLE');
    return skipCode;
  }

  let chromium;
  try {
    ({ chromium } = await import('playwright-core'));
  } catch (error) {
    console.error(`playwright-core is not installed (${error.message})`);
    return skipCode;
  }

  const { child, port } = await startServer(args.root);
  let browser;
  try {
    browser = await chromium.launch({
      executablePath: chrome,
      headless: true,
      args: ['--no-sandbox', '--disable-gpu-sandbox', '--enable-unsafe-webgpu'],
    });
    const page = await browser.newPage();
    page.on('console', (message) => console.log(`[chrome] ${message.text()}`));
    page.on('pageerror', (error) => console.error(`[chrome] ${error.message}`));

    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    await page.goto(`http://127.0.0.1:${port}/${relative}?capture=1`);
    await page.waitForFunction(() => window.eosCaptureDone === true, null, {
      timeout: 120000,
    });

    const error = await page.evaluate(() => window.eosCaptureError ?? null);
    if (error) {
      console.error(`capture failed: ${error}`);
      return 1;
    }
    const base64 = await page.evaluate(() => window.eosCapture ?? null);
    if (!base64) {
      console.error('capture produced no data');
      return 1;
    }

    const out = args.out ?? path.join(path.dirname(args.app), 'triangle_web.png');
    fs.writeFileSync(out, Buffer.from(base64, 'base64'));
    console.log(`wrote ${out}`);
    const diff = runImgDiff(args.imgdiff, out, args.golden, [
      '--rmse',
      '0.002',
      '--max-delta',
      '2',
    ]);

    // Also exercise the real canvas path: configure, acquire, render, present.
    const canvasPage = await browser.newPage();
    canvasPage.on('console', (message) => console.log(`[canvas] ${message.text()}`));
    canvasPage.on('pageerror', (error) => console.error(`[canvas] ${error.message}`));
    await canvasPage.goto(`http://127.0.0.1:${port}/${relative}`);
    await canvasPage.waitForFunction(() => window.eosReady === true, null, {
      timeout: 60000,
    });
    await canvasPage.close();
    return diff;
  } finally {
    if (browser) await browser.close();
    child.kill();
  }
}

main()
  .then((code) => process.exit(code))
  .catch((error) => {
    console.error(error);
    process.exit(1);
  });
