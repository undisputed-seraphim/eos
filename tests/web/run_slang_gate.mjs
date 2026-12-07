// Headless Chrome test for the Slang gate shader.
import fs from 'node:fs';
import path from 'node:path';
import { findChrome, runImgDiff, skipCode, startServer, watchErrors } from './harness.mjs';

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

async function capturePage(browser, port, relative, query, label) {
  const page = await browser.newPage();
  const errors = watchErrors(page, label);
  try {
    await page.goto(`http://127.0.0.1:${port}/${relative}${query}`);
    await page.waitForFunction(() => window.eosCaptureDone === true, null, {
      timeout: 120000,
    });
    const pageError = await page.evaluate(() => window.eosCaptureError ?? null);
    const base64 = await page.evaluate(() => window.eosCapture ?? null);
    return { pageError, base64, errors };
  } finally {
    await page.close();
  }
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
      const baseline = await capturePage(browser, port, relative, `?variant=${variant}`, `chrome:v${variant}`);
      if (baseline.pageError || !baseline.base64 || baseline.errors.length !== 0) {
        console.error(`variant ${variant} capture failed: ${baseline.pageError ?? 'no data or page errors'}`);
        ++failures;
        continue;
      }

      const out = path.join(args.outDir, `slang_v${variant}_web_256.png`);
      fs.writeFileSync(out, Buffer.from(baseline.base64, 'base64'));
      const golden = path.join(args.goldenDir, `slang_v${variant}_${args.backend}_256.png`);
      if (runImgDiff(args.imgdiff, out, golden, ['--rmse', '0.002', '--max-delta', '2']) !== 0) {
        ++failures;
      }

      const overridden = await capturePage(
        browser,
        port,
        relative,
        `?variant=${variant}&gain=0.5`,
        `chrome:v${variant}:override`,
      );
      if (overridden.pageError || !overridden.base64 || overridden.errors.length !== 0) {
        console.error(
          `variant ${variant} override capture failed: ${overridden.pageError ?? 'no data or page errors'}`,
        );
        ++failures;
        continue;
      }

      const overridePath = path.join(args.outDir, `slang_v${variant}_web_256_override.png`);
      fs.writeFileSync(overridePath, Buffer.from(overridden.base64, 'base64'));
      if (runImgDiff(args.imgdiff, overridePath, out, ['--expect-different']) !== 0) {
        ++failures;
      }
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
