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
    hardwareGpu: false,
    requireFrameTime: false,
    headful: false,
    framesInFlight: null,
    machine: null,
    driver: null,
    gpuClockPolicy: 'default',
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
    else if (argv[i] === '--hardware-gpu') args.hardwareGpu = true;
    else if (argv[i] === '--require-frame-time') args.requireFrameTime = true;
    else if (argv[i] === '--headful') args.headful = true;
    else if (argv[i] === '--frames-in-flight') args.framesInFlight = argv[++i];
    else if (argv[i] === '--machine') args.machine = argv[++i];
    else if (argv[i] === '--driver') args.driver = argv[++i];
    else if (argv[i] === '--gpu-clock-policy') args.gpuClockPolicy = argv[++i];
    else throw new Error(`unknown argument: ${argv[i]}`);
  }
  if (!args.app || !args.root) {
    throw new Error(
      'usage: run_bench.mjs --app FILE --root DIR [--out FILE] [--scene scale|scale-inside|characters] ' +
        '[--frames N] [--warmup N] [--width N] [--height N] [--frames-in-flight N] ' +
        '[--hardware-gpu] [--headful] [--machine NAME] [--driver VERSION] [--gpu-clock-policy NAME]'
    );
  }
  if (args.out && (!args.machine || !args.driver)) {
    throw new Error('--out requires --machine and --driver for baseline provenance');
  }
  return args;
}

// Headless Chromium can tie completion callbacks to a display refresh. If
// throughput lands on a refresh period while the GPU frame is much shorter,
// the run measures the frame clock instead of rendering cost.
function displayBoundPeriod(result) {
  const frame = result.frameTimeMs?.median;
  const gpu = result.gpuMsPerPass?.frame?.median;
  const render = result.renderMs?.median;
  if (typeof frame !== 'number' || typeof gpu !== 'number' || typeof render !== 'number') return null;
  const periods = [1000 / 60, 1000 / 120, 1000 / 144];
  for (const period of periods) {
    if (
      Math.abs(frame - period) <= period * 0.03 &&
      gpu < period * 0.5 &&
      render < period * 0.5
    ) {
      return period;
    }
  }
  return null;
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
    const chromeArgs = args.hardwareGpu
      ? [...benchChromeArgs, '--use-angle=vulkan', '--enable-features=Vulkan']
      : benchChromeArgs;
    browser = await launchChrome(chromium, chrome, chromeArgs, !args.headful);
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
    if (args.framesInFlight) query.set('frames_in_flight', args.framesInFlight);
    if (args.machine) query.set('machine', args.machine);
    if (args.driver) query.set('driver', args.driver);
    if (args.gpuClockPolicy) query.set('gpu_clock_policy', args.gpuClockPolicy);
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
      'gpuClockPolicy',
      'pacing',
      'framesInFlight',
      'compiler',
      'buildType',
      'cxxFlags',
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
    if (!result.pacing || result.pacing === 'raf') {
      console.error(`bench ran without the uncapped pacing mode (pacing=${result.pacing})`);
      return 1;
    }
    if (typeof result.gpuClockCanary === 'number' && result.gpuClockCanary > 1.3) {
      console.error(
        `warning: GPU clock canary ${result.gpuClockCanary.toFixed(3)} exceeds 1.3; ` +
          'per-pass GPU timings from this run may be confounded by clock ramp-down'
      );
    }
    const displayBound = displayBoundPeriod(result);
    if (displayBound) {
      console.error(
        `frameTimeMs ${result.frameTimeMs.median} tracks a ${displayBound.toFixed(2)} ms display period ` +
          `while GPU frame is ${result.gpuMsPerPass.frame.median} ms; run is vsync-bound`
      );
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
