// Shared helpers for the Playwright image harnesses.
import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');

// Shared launch flags: CI runners have no GPU, so WebGPU runs on Chrome's
// SwiftShader fallback there.
export const chromeArgs = [
  '--no-sandbox',
  '--disable-gpu-sandbox',
  '--disable-dev-shm-usage',
  '--enable-unsafe-webgpu',
  '--enable-unsafe-swiftshader',
];

export const benchChromeArgs = [
  ...chromeArgs,
  '--enable-webgpu-developer-features',
  '--disable-gpu-vsync',
  '--disable-frame-rate-limit',
];

export function launchChrome(chromium, executablePath, args = chromeArgs, headless = true) {
  return chromium.launch({
    executablePath,
    headless,
    args,
  });
}

export function findChrome() {
  if (process.env.EOS_CHROME_EXECUTABLE) return process.env.EOS_CHROME_EXECUTABLE;
  const cache = path.join(process.env.HOME ?? '', '.cache/ms-playwright');
  if (fs.existsSync(cache)) {
    const builds = fs
      .readdirSync(cache)
      .filter((name) => /^chromium-\d+$/.test(name))
      .sort((a, b) => Number(a.split('-')[1]) - Number(b.split('-')[1]));
    for (let i = builds.length - 1; i >= 0; --i) {
      const candidate = path.join(cache, builds[i], 'chrome-linux64', 'chrome');
      if (fs.existsSync(candidate)) return candidate;
    }
  }
  for (const name of ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser']) {
    for (const directory of (process.env.PATH ?? '').split(path.delimiter)) {
      const candidate = path.join(directory, name);
      if (fs.existsSync(candidate)) return candidate;
    }
  }
  return null;
}

export async function startServer(root) {
  const child = spawn(process.execPath, [path.join(repoRoot, 'web/server.mjs'), root, '0'], {
    stdio: ['ignore', 'pipe', 'inherit'],
  });
  const port = await new Promise((resolve, reject) => {
    let buffer = '';
    const timer = setTimeout(() => reject(new Error('server did not start')), 10000);
    child.stdout.on('data', (chunk) => {
      buffer += chunk.toString();
      const match = /listening (\d+)/.exec(buffer);
      if (match) {
        clearTimeout(timer);
        resolve(Number(match[1]));
      }
    });
    child.on('exit', (code) => {
      clearTimeout(timer);
      reject(new Error(`server exited (${code})`));
    });
  });
  return { child, port };
}

export function runImgDiff(imgdiff, actual, golden, extra = []) {
  const proc = spawnSync(imgdiff, [actual, golden, ...extra], { stdio: 'inherit' });
  return proc.status ?? 1;
}

export function watchErrors(page, label) {
  const errors = [];
  page.on('pageerror', (error) => {
    errors.push(error.message);
    console.error(`[${label}] ${error.message}`);
  });
  page.on('console', (message) => {
    const text = message.text();
    console.log(`[${label}] ${text}`);
    if (text.startsWith('[E]')) {
      errors.push(text);
    } else if (
      message.type() === 'error' &&
      !text.startsWith('[') &&
      !text.includes('Failed to load resource') &&
      !text.includes('program exited') &&
      !text.includes('keepRuntimeAlive')
    ) {
      errors.push(text);
    }
  });
  return errors;
}

// Captures the renderer's chosen forward depth-stencil path from the page log.
// The returned callback prints it once the page has rendered.
export function trackDepthFormat(page, label) {
  let line = null;
  page.on('console', (message) => {
    const text = message.text();
    if (text.includes('forward depth-stencil:')) {
      line = text;
    }
  });
  return () => {
    if (!line) {
      console.error(`[${label}] missing forward depth-stencil log`);
      return false;
    }
    if (!line.includes('path=')) {
      console.error(`[${label}] forward depth-stencil log is missing the capability path`);
      return false;
    }
    console.log(`[${label}] ${line}`);
    return true;
  };
}

export const skipCode = 77;

export function missingPrerequisite(message) {
  console.error(message);
  return process.env.EOS_REQUIRE_WEB_TESTS === '1' ? 1 : skipCode;
}
