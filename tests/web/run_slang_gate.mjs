// Headless Chrome test for the M0.9 Slang gate shader.
import fs from 'node:fs';
import path from 'node:path';
import { findChrome, runImgDiff, skipCode, startServer } from './harness.mjs';

function parseArgs() {
  const args = { backend: 'chrome' };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--imgdiff') args.imgdiff = argv[++i];
    else if (argv[i] === '--golden-dir') args.goldenDir = argv[++i];
    else if (argv[i] === '--out-dir') args.outDir = argv[++i];
    else if (argv[i] === '--backend') args.backend = argv[++i];
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root || !args.imgdiff || !args.goldenDir || !args.outDir) {
    throw new Error('usage: run_slang_gate.mjs --app FILE --root DIR --imgdiff FILE --golden-dir DIR --out-dir DIR');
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
  fs.mkdirSync(args.outDir, { recursive: true });
  let browser;
  let failures = 0;
  try {
    browser = await chromium.launch({
      executablePath: chrome,
      headless: true,
      args: ['--no-sandbox', '--disable-gpu-sandbox', '--enable-unsafe-webgpu'],
    });

    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    for (const variant of [0, 1]) {
      const page = await browser.newPage();
      page.on('console', (message) => console.log(`[chrome:v${variant}] ${message.text()}`));
      page.on('pageerror', (error) => console.error(`[chrome:v${variant}] ${error.message}`));
      await page.goto(`http://127.0.0.1:${port}/${relative}?variant=${variant}`);
      await page.waitForFunction(() => window.eosCaptureDone === true, null, {
        timeout: 120000,
      });

      const error = await page.evaluate(() => window.eosCaptureError ?? null);
      if (error) {
        console.error(`variant ${variant} capture failed: ${error}`);
        ++failures;
        await page.close();
        continue;
      }
      const base64 = await page.evaluate(() => window.eosCapture ?? null);
      if (!base64) {
        console.error(`variant ${variant} produced no data`);
        ++failures;
        await page.close();
        continue;
      }
      const out = path.join(args.outDir, `slang_v${variant}_web_256.png`);
      fs.writeFileSync(out, Buffer.from(base64, 'base64'));
      const golden = path.join(args.goldenDir, `slang_v${variant}_${args.backend}_256.png`);
      if (runImgDiff(args.imgdiff, out, golden, ['--rmse', '0.002', '--max-delta', '2']) !== 0) {
        ++failures;
      }
      await page.close();
    }
  } finally {
    if (browser) await browser.close();
    child.kill();
  }
  return failures === 0 ? 0 : 1;
}

main()
  .then((code) => process.exit(code))
  .catch((error) => {
    console.error(error);
    process.exit(1);
  });
