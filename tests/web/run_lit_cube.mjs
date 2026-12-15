// Headless Chrome golden test for samples/01_lit_cube.
import fs from 'node:fs';
import path from 'node:path';
import {
  findChrome,
  launchChrome,
  missingPrerequisite,
  runImgDiff,
  startServer,
  trackDepthFormat,
  watchErrors,
} from './harness.mjs';

function parseArgs() {
  const args = {
    out: null,
    updateGolden: false,
    variant: null,
    gain: null,
    tonemap: null,
    multiMaterial: false,
    multiDefinition: false,
    mtoon: false,
    shadows: false,
    shadowsLow: false,
    outlineWorld: false,
    outlineScreen: false,
    outlineLit: false,
    edges: false,
    eyebrow: false,
    deform: false,
    bloom: false,
  };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--imgdiff') args.imgdiff = argv[++i];
    else if (argv[i] === '--golden') args.golden = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else if (argv[i] === '--variant') args.variant = argv[++i];
    else if (argv[i] === '--gain') args.gain = argv[++i];
    else if (argv[i] === '--tonemap') args.tonemap = argv[++i];
    else if (argv[i] === '--multi-material') args.multiMaterial = true;
    else if (argv[i] === '--multi-definition') args.multiDefinition = true;
    else if (argv[i] === '--mtoon') args.mtoon = true;
    else if (argv[i] === '--shadows') args.shadows = true;
    else if (argv[i] === '--shadows-low') args.shadowsLow = true;
    else if (argv[i] === '--outline-world') args.outlineWorld = true;
    else if (argv[i] === '--outline-screen') args.outlineScreen = true;
    else if (argv[i] === '--outline-lit') args.outlineLit = true;
    else if (argv[i] === '--edges') args.edges = true;
    else if (argv[i] === '--eyebrow') args.eyebrow = true;
    else if (argv[i] === '--deform') args.deform = true;
    else if (argv[i] === '--bloom') args.bloom = true;
    else if (argv[i] === '--update-golden') args.updateGolden = true;
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root || !args.imgdiff || !args.golden) {
    throw new Error(
      'usage: run_lit_cube.mjs --app FILE --root DIR --imgdiff FILE --golden FILE ' +
        '[--variant N] [--gain F] [--tonemap N] [--multi-material] ' +
        '[--multi-definition] [--mtoon] [--shadows] [--shadows-low] [--outline-world] ' +
        '[--outline-screen] [--outline-lit] [--edges] [--eyebrow] [--deform] [--bloom] [--update-golden]'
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
    browser = await launchChrome(chromium, chrome);
    const page = await browser.newPage();
    const captureErrors = watchErrors(page, 'chrome');
    const printDepthFormat = trackDepthFormat(page, 'chrome');

    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    const query = new URLSearchParams({ capture: '1' });
    if (args.variant !== null) query.set('variant', args.variant);
    if (args.gain !== null) query.set('gain', args.gain);
    if (args.tonemap !== null) query.set('tonemap', args.tonemap);
    if (args.multiMaterial) query.set('multi', '1');
    if (args.multiDefinition) query.set('multi_definition', '1');
    if (args.mtoon) query.set('mtoon', '1');
    if (args.shadows) query.set('shadows', '1');
    if (args.shadowsLow) query.set('shadows_low', '1');
    if (args.outlineWorld) query.set('outline_world', '1');
    if (args.outlineScreen) query.set('outline_screen', '1');
    if (args.outlineLit) query.set('outline_lit', '1');
    if (args.edges) query.set('edges', '1');
    if (args.eyebrow) query.set('eyebrow', '1');
    if (args.deform) query.set('deform', '1');
    if (args.bloom) query.set('bloom', '1');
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

    const out = args.out ?? path.join(path.dirname(args.app), 'lit_cube_web.png');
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
    await canvasPage.goto(`http://127.0.0.1:${port}/${relative}`);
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
