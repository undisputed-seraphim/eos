// Captures the pinned three-vrm reference render in headless Chrome.
import fs from 'node:fs';
import path from 'node:path';
import { chromium } from 'playwright-core';
import { findChrome, repoRoot, startServer, watchErrors } from '../web/harness.mjs';

function parseArgs() {
  const args = {
    model: '/tests/assets/Seed-san/vrm/Seed-san.vrm',
    out: 'seed_san_three_vrm_512.png',
    width: 512,
    height: 512,
    animationTime: -1,
    outlines: true,
    cameraYaw: 0,
    lightYaw: 0.5667292175,
    lightPitch: 0.8870356412,
    springSteps: 0,
  };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--model') args.model = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else if (argv[i] === '--width') args.width = Number(argv[++i]);
    else if (argv[i] === '--height') args.height = Number(argv[++i]);
    else if (argv[i] === '--animation-time') args.animationTime = Number(argv[++i]);
    else if (argv[i] === '--camera-yaw') args.cameraYaw = Number(argv[++i]);
    else if (argv[i] === '--light-yaw') args.lightYaw = Number(argv[++i]);
    else if (argv[i] === '--light-pitch') args.lightPitch = Number(argv[++i]);
    else if (argv[i] === '--spring-steps') args.springSteps = Number(argv[++i]);
    else if (argv[i] === '--no-outline') args.outlines = false;
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  return args;
}

async function main() {
  const args = parseArgs();
  if (!fs.existsSync(path.join(repoRoot, 'tests/vrm_reference/node_modules/@pixiv/three-vrm'))) {
    throw new Error('tests/vrm_reference dependencies are not installed; run npm ci there');
  }
  const chrome = findChrome();
  if (!chrome) throw new Error('no Chrome for Testing build found; set EOS_CHROME_EXECUTABLE');
  const { child, port } = await startServer(repoRoot);
  let browser;
  try {
    browser = await chromium.launch({
      executablePath: chrome,
      headless: true,
      args: ['--no-sandbox', '--disable-gpu-sandbox', '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader'],
    });
    const page = await browser.newPage({ viewport: { width: args.width, height: args.height } });
    const errors = watchErrors(page, 'three-vrm');
    const query = new URLSearchParams({
      model: args.model,
      width: String(args.width),
      height: String(args.height),
      outline: args.outlines ? '1' : '0',
      camera_yaw: String(args.cameraYaw),
      light_yaw: String(args.lightYaw),
      light_pitch: String(args.lightPitch),
    });
    if (args.animationTime >= 0) query.set('animation_time', String(args.animationTime));
    if (args.springSteps > 0) query.set('spring_steps', String(args.springSteps));
    await page.goto(`http://127.0.0.1:${port}/tests/vrm_reference/render.html?${query.toString()}`);
    await page.waitForFunction(() => window.eosReferenceDone === true, null, { timeout: 120000 });
    const error = await page.evaluate(() => window.eosReferenceError ?? null);
    if (error) {
      console.error(`reference render failed: ${error}`);
      return 1;
    }
    const base64 = await page.evaluate(() => window.eosReference ?? null);
    if (!base64) {
      console.error('reference capture produced no data');
      return 1;
    }
    fs.mkdirSync(path.dirname(args.out), { recursive: true });
    fs.writeFileSync(args.out, Buffer.from(base64, 'base64'));
    console.log(`wrote ${args.out}`);
    if (errors.length !== 0) {
      console.error('three-vrm page errors were reported');
      return 1;
    }
    return 0;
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
