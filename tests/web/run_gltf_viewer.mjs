// Headless Chrome golden test for samples/01_gltf_viewer.
import fs from 'node:fs';
import path from 'node:path';
import {
  findChrome,
  missingPrerequisite,
  runImgDiff,
  startServer,
  trackDepthFormat,
  watchErrors,
} from './harness.mjs';

function parseArgs() {
  const args = { out: null, updateGolden: false, alpha: false };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--imgdiff') args.imgdiff = argv[++i];
    else if (argv[i] === '--golden') args.golden = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else if (argv[i] === '--alpha') args.alpha = true;
    else if (argv[i] === '--update-golden') args.updateGolden = true;
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root || !args.imgdiff || !args.golden) {
    throw new Error(
      'usage: run_gltf_viewer.mjs --app FILE --root DIR --imgdiff FILE --golden FILE ' +
        '[--alpha] [--update-golden]'
    );
  }
  return args;
}

async function main() {
  const args = parseArgs();
  if (!fs.existsSync(args.app) || !fs.existsSync(args.root)) {
    return missingPrerequisite(`missing wasm build: ${args.app}`);
  }
  const chrome = findChrome();
  if (!chrome) {
    return missingPrerequisite('no Chrome for Testing build found; set EOS_CHROME_EXECUTABLE');
  }

  let chromium;
  try {
    ({ chromium } = await import('playwright-core'));
  } catch (error) {
    return missingPrerequisite(`playwright-core is not installed (${error.message})`);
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
    const captureErrors = watchErrors(page, 'chrome');
    const printDepthFormat = trackDepthFormat(page, 'chrome');

    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    const query = new URLSearchParams({ capture: '1' });
    if (args.alpha) query.set('model', 'alpha');
    await page.goto(`http://127.0.0.1:${port}/${relative}?${query.toString()}`);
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

    const out = args.out ?? path.join(path.dirname(args.app), 'gltf_viewer_web.png');
    fs.writeFileSync(out, Buffer.from(base64, 'base64'));
    console.log(`wrote ${out}`);
    if (!printDepthFormat()) {
      return 1;
    }

    if (args.updateGolden) {
      fs.copyFileSync(out, args.golden);
      console.log(`updated golden ${args.golden}`);
      return 0;
    }

    const diff = runImgDiff(args.imgdiff, out, args.golden, [
      '--rmse',
      '0.002',
      '--max-delta',
      '2',
    ]);

    // Also exercise the real canvas path: configure, acquire, render, present.
    const canvasPage = await browser.newPage();
    const canvasErrors = watchErrors(canvasPage, 'canvas');
    const canvasQuery = new URLSearchParams();
    if (args.alpha) canvasQuery.set('model', 'alpha');
    const canvasQueryString = canvasQuery.toString();
    await canvasPage.goto(
      `http://127.0.0.1:${port}/${relative}${canvasQueryString ? `?${canvasQueryString}` : ''}`
    );
    await canvasPage.waitForFunction(() => window.eosReady === true, null, {
      timeout: 120000,
    });
    await canvasPage.close();
    if (captureErrors.length !== 0 || canvasErrors.length !== 0) {
      console.error('WebGPU/page errors were reported');
      return 1;
    }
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
