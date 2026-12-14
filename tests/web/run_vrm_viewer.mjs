// Headless Chrome capture harness for samples/02_vrm_viewer.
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
  const args = {
    out: null,
    updateGolden: false,
    model: 'seed',
    animationTime: null,
    tonemap: null,
    noOutline: false,
    noShadow: false,
    edges: false,
    cameraYaw: null,
    lightYaw: null,
    lightPitch: null,
    springSteps: null,
    referenceGolden: null,
    referenceRmse: '0.02',
    referenceMaxDelta: '128',
    referenceMaskClear: null,
    referenceCrop: null,
    skipGolden: false,
  };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--imgdiff') args.imgdiff = argv[++i];
    else if (argv[i] === '--golden') args.golden = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else if (argv[i] === '--model') args.model = argv[++i];
    else if (argv[i] === '--animation-time') args.animationTime = argv[++i];
    else if (argv[i] === '--tonemap') args.tonemap = argv[++i];
    else if (argv[i] === '--no-outline') args.noOutline = true;
    else if (argv[i] === '--no-shadow') args.noShadow = true;
    else if (argv[i] === '--edges') args.edges = true;
    else if (argv[i] === '--camera-yaw') args.cameraYaw = argv[++i];
    else if (argv[i] === '--light-yaw') args.lightYaw = argv[++i];
    else if (argv[i] === '--light-pitch') args.lightPitch = argv[++i];
    else if (argv[i] === '--spring-steps') args.springSteps = argv[++i];
    else if (argv[i] === '--reference-golden') args.referenceGolden = argv[++i];
    else if (argv[i] === '--reference-rmse') args.referenceRmse = argv[++i];
    else if (argv[i] === '--reference-max-delta') args.referenceMaxDelta = argv[++i];
    else if (argv[i] === '--reference-mask-clear') args.referenceMaskClear = argv[++i];
    else if (argv[i] === '--reference-crop') args.referenceCrop = argv[++i];
    else if (argv[i] === '--skip-golden') args.skipGolden = true;
    else if (argv[i] === '--update-golden') args.updateGolden = true;
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root || !args.imgdiff || !args.golden) {
    throw new Error(
      'usage: run_vrm_viewer.mjs --app FILE --root DIR --imgdiff FILE --golden FILE ' +
        '[--out FILE] [--model seed|deform] [--animation-time F] [--tonemap N] ' +
        '[--no-outline] [--no-shadow] [--edges] [--camera-yaw F] [--light-yaw F] [--light-pitch F] ' +
        '[--spring-steps N] [--reference-golden FILE] ' +
        '[--reference-rmse R] [--reference-max-delta D] [--skip-golden] [--update-golden]'
    );
  }
  return args;
}

function makeQuery(args, capture) {
  const query = new URLSearchParams();
  if (capture) query.set('capture', '1');
  if (args.model === 'deform') query.set('model', 'deform');
  if (args.animationTime !== null) query.set('animation_time', args.animationTime);
  if (args.tonemap !== null) query.set('tonemap', args.tonemap);
  if (args.noOutline) query.set('outline', '0');
  if (args.noShadow) query.set('shadows', '0');
  if (args.edges) query.set('edges', '1');
  if (args.cameraYaw !== null) query.set('camera_yaw', args.cameraYaw);
  if (args.lightYaw !== null) query.set('light_yaw', args.lightYaw);
  if (args.lightPitch !== null) query.set('light_pitch', args.lightPitch);
  if (args.springSteps !== null) query.set('spring_steps', args.springSteps);
  return query.toString();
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
      args: ['--no-sandbox', '--disable-gpu-sandbox', '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader'],
    });
    const page = await browser.newPage();
    const captureErrors = watchErrors(page, 'chrome');
    const printDepthFormat = trackDepthFormat(page, 'chrome');
    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    await page.goto(`http://127.0.0.1:${port}/${relative}?${makeQuery(args, true)}`);
    await page.waitForFunction(() => window.eosCaptureDone === true, null, { timeout: 120000 });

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
    const out = args.out ?? path.join(path.dirname(args.app), 'vrm_viewer_web.png');
    fs.writeFileSync(out, Buffer.from(base64, 'base64'));
    console.log(`wrote ${out}`);
    if (!printDepthFormat()) return 1;

    if (args.updateGolden) {
      fs.copyFileSync(out, args.golden);
      console.log(`updated golden ${args.golden}`);
      return 0;
    }

    let status = 0;
    if (!args.skipGolden) {
      status = runImgDiff(args.imgdiff, out, args.golden, ['--rmse', '0.002', '--max-delta', '2']);
      if (status !== 0) return status;
    }
    if (args.referenceGolden) {
      const referenceArgs = [
        '--rmse',
        args.referenceRmse,
        '--max-delta',
        args.referenceMaxDelta,
      ];
      if (args.referenceMaskClear !== null) {
        referenceArgs.push('--mask-clear', args.referenceMaskClear);
      }
      if (args.referenceCrop !== null) {
        referenceArgs.push('--crop', args.referenceCrop);
      }
      status = runImgDiff(args.imgdiff, out, args.referenceGolden, referenceArgs);
      if (status !== 0) return status;
    }

    // Exercise the interactive canvas path too.
    const canvasPage = await browser.newPage();
    const canvasErrors = watchErrors(canvasPage, 'canvas');
    const query = makeQuery(args, false);
    await canvasPage.goto(`http://127.0.0.1:${port}/${relative}${query ? `?${query}` : ''}`);
    await canvasPage.waitForFunction(() => window.eosReady === true, null, { timeout: 120000 });
    await canvasPage.close();
    if (captureErrors.length !== 0 || canvasErrors.length !== 0) {
      console.error('WebGPU/page errors were reported');
      return 1;
    }
    return status;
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
