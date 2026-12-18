// Web bench runner. Loads samples/03_bench and writes the JSON report.
import fs from 'node:fs';
import path from 'node:path';
import {
  benchChromeArgs,
  findChrome,
  launchChrome,
  missingPrerequisite,
  startServer,
  watchErrors,
} from './harness.mjs';

function parseArgs() {
  const args = {
    app: null,
    root: null,
    out: null,
    scene: 'scale',
    frames: '10',
    warmup: '1',
    width: '64',
    height: '64',
    allowSwiftShader: false,
    requireFrameTime: false,
    machine: null,
    driver: null,
  };
  const argv = process.argv.slice(2);
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--app') args.app = argv[++i];
    else if (argv[i] === '--root') args.root = argv[++i];
    else if (argv[i] === '--out') args.out = argv[++i];
    else if (argv[i] === '--scene') args.scene = argv[++i];
    else if (argv[i] === '--frames') args.frames = argv[++i];
    else if (argv[i] === '--warmup') args.warmup = argv[++i];
    else if (argv[i] === '--width') args.width = argv[++i];
    else if (argv[i] === '--height') args.height = argv[++i];
    else if (argv[i] === '--allow-swiftshader') args.allowSwiftShader = true;
    else if (argv[i] === '--require-frame-time') args.requireFrameTime = true;
    else if (argv[i] === '--machine') args.machine = argv[++i];
    else if (argv[i] === '--driver') args.driver = argv[++i];
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root) {
    throw new Error(
      'usage: run_bench.mjs --app FILE --root DIR [--out FILE] [--scene scale|characters] ' +
        '[--frames N] [--warmup N] [--width N] [--height N] [--machine NAME] [--driver VERSION]'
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
    browser = await launchChrome(chromium, chrome, benchChromeArgs);
    const page = await browser.newPage();
    const errors = watchErrors(page, 'bench');
    const relative = path.relative(args.root, args.app).split(path.sep).join('/');
    const query = new URLSearchParams({
      frames: args.frames,
      warmup: args.warmup,
      width: args.width,
      height: args.height,
    });
    query.set('scene', args.scene);
    if (args.allowSwiftShader) query.set('allow_swiftshader', '1');
    if (args.machine) query.set('machine', args.machine);
    if (args.driver) query.set('driver', args.driver);
    await page.goto(`http://127.0.0.1:${port}/${relative}?${query.toString()}`);
    await page.waitForFunction(() => window.eosBenchDone === true, null, { timeout: 300000 });
    const error = await page.evaluate(() => window.eosBenchError ?? null);
    if (error) {
      console.error(`bench failed: ${error}`);
      return 1;
    }
    const result = await page.evaluate(() => window.eosBenchResult ?? null);
    if (!result) {
      console.error('bench produced no result');
      return 1;
    }
    const requiredKeys = [
      'scene',
      'width',
      'height',
      'warmupFrames',
      'measuredFrames',
      'timestampQuery',
      'timestampResolutionNs',
      'gpuMsPerPass',
      'cpuMs',
      'renderMs',
      'frameTimeMs',
      'latencyMs',
      'stats',
      'adapter',
      'droppedFrames',
    ];
    for (const key of requiredKeys) {
      if (!(key in result)) {
        console.error(`bench result is missing required key: ${key}`);
        return 1;
      }
    }
    if (!result.stats || typeof result.stats.instances !== 'number' || result.stats.wgpuCalls <= 0) {
      console.error('bench result has invalid stats');
      return 1;
    }
    if (!result.cpuMs || !result.cpuMs.prepare || result.cpuMs.prepare.samples !== Number(args.frames)) {
      console.error('bench result has invalid CPU summary');
      return 1;
    }
    if (args.requireFrameTime && (!result.frameTimeMs || result.frameTimeMs.samples !== Number(args.frames))) {
      console.error('bench result is missing frameTimeMs');
      return 1;
    }
    if (args.requireFrameTime && (!result.latencyMs || result.latencyMs.samples !== Number(args.frames))) {
      console.error('bench result is missing latencyMs');
      return 1;
    }
    const json = JSON.stringify(result, null, 2) + '\n';
    if (args.out) {
      fs.mkdirSync(path.dirname(args.out), { recursive: true });
      fs.writeFileSync(args.out, json);
      console.log(`wrote ${args.out}`);
    } else {
      process.stdout.write(json);
    }
    if (errors.length !== 0) {
      console.error('WebGPU/page errors were reported');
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
