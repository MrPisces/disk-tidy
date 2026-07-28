const fs = require('fs');
const path = require('path');
const { classify } = require('./rules');

/**
 * List fixed/removable drives via native fs.statfs (no PowerShell).
 */
async function getDrives() {
  const drives = [];
  for (let i = 0; i < 26; i++) {
    const name = String.fromCharCode(65 + i); // A..Z
    const root = `${name}:\\`;
    try {
      // Skip obviously absent letters quickly
      fs.accessSync(root);
      const s = fs.statfsSync(root);
      const block = Number(s.bsize) || 0;
      const totalBytes = block * Number(s.blocks);
      const freeBytes = block * Number(s.bavail);
      if (!totalBytes) continue;
      const totalGB = Math.round((totalBytes / 1024 ** 3) * 100) / 100;
      const freeGB = Math.round((freeBytes / 1024 ** 3) * 100) / 100;
      const usedGB = Math.round((totalGB - freeGB) * 100) / 100;
      drives.push({ name, usedGB, freeGB, totalGB });
    } catch {
      /* drive not ready / not present */
    }
  }
  return drives;
}

function shouldSkipName(name) {
  const lower = String(name).toLowerCase();
  return lower === 'system volume information' || lower === '$recycle.bin';
}

/**
 * One native walk: accumulate bytes + latest mtime (same idea as C++ FindFirstFile).
 * Sync on purpose — avoids per-file Promise overhead; caller yields between targets.
 */
function walkAccumulate(targetPath, isDir) {
  let bytes = 0;
  let latestMs = null;

  const considerMtime = (mtimeMs) => {
    if (typeof mtimeMs !== 'number' || Number.isNaN(mtimeMs)) return;
    if (latestMs === null || mtimeMs > latestMs) latestMs = mtimeMs;
  };

  const walkFile = (filePath) => {
    try {
      const st = fs.statSync(filePath);
      bytes += st.size;
      considerMtime(st.mtimeMs);
    } catch {
      /* skip locked / gone */
    }
  };

  const walkDir = (dirPath) => {
    let entries;
    try {
      entries = fs.readdirSync(dirPath, { withFileTypes: true });
    } catch {
      return;
    }
    for (const ent of entries) {
      if (ent.name === '.' || ent.name === '..' || shouldSkipName(ent.name)) continue;
      const child = path.join(dirPath, ent.name);
      try {
        if (ent.isDirectory()) {
          walkDir(child);
        } else if (ent.isFile() || ent.isSymbolicLink()) {
          walkFile(child);
        } else {
          // Fallback for odd types
          const st = fs.statSync(child);
          if (st.isDirectory()) walkDir(child);
          else {
            bytes += st.size;
            considerMtime(st.mtimeMs);
          }
        }
      } catch {
        /* skip */
      }
    }
  };

  if (isDir) walkDir(targetPath);
  else walkFile(targetPath);

  return {
    bytes,
    lastActivity: latestMs === null ? null : new Date(latestMs).toISOString(),
  };
}

function folderSizeBytes(target) {
  try {
    const st = fs.statSync(target);
    return walkAccumulate(target, st.isDirectory()).bytes;
  } catch {
    return 0;
  }
}

async function listChildren(root) {
  try {
    const entries = await fs.promises.readdir(root, { withFileTypes: true });
    return entries
      .filter((e) => !shouldSkipName(e.name))
      .map((e) => ({
        name: e.name,
        fullPath: path.join(root, e.name),
        isDir: e.isDirectory(),
      }));
  } catch {
    return [];
  }
}

const KNOWN_EXTRA = [
  path.join(process.env.LOCALAPPDATA || '', 'Temp'),
  path.join(process.env.ProgramData || 'C:\\ProgramData', 'Package Cache'),
  'C:\\Windows\\Temp',
  'C:\\Windows\\SoftwareDistribution\\Download',
];

function emitProgress(onProgress, info) {
  onProgress(info);
}

function yieldEventLoop() {
  return new Promise((resolve) => setImmediate(resolve));
}

/**
 * Scan selected drive roots (e.g. ['C','D','F']).
 * @param {string[]} driveLetters
 * @param {{ minGB?: number, onProgress?: (info: object) => void }} options
 */
async function scanDrives(driveLetters, options = {}) {
  const minGB = options.minGB ?? 0.5;
  const onProgress = options.onProgress || (() => {});
  const findings = [];
  const seen = new Set();
  const targets = [];

  emitProgress(onProgress, {
    message: '正在收集待扫描目录…',
    current: 0,
    total: 0,
    percent: 0,
    etaSeconds: null,
    phase: 'collect',
  });

  for (const letter of driveLetters) {
    const root = `${letter.replace(/:$/, '')}:\\`;
    if (!fs.existsSync(root)) continue;

    const children = await listChildren(root);
    for (const child of children) {
      const key = child.fullPath.toLowerCase();
      if (seen.has(key)) continue;
      seen.add(key);
      targets.push(child);
    }

    for (const child of children) {
      if (!child.isDir) continue;
      const base = child.name.toLowerCase();
      if (
        base === 'program files' ||
        base === 'program files (x86)' ||
        base === 'users' ||
        base === 'game' ||
        base === 'steamlibrary'
      ) {
        const grand = await listChildren(child.fullPath);
        for (const g of grand) {
          const key = g.fullPath.toLowerCase();
          if (seen.has(key)) continue;
          seen.add(key);
          targets.push(g);
        }
      }
    }
  }

  for (const extra of KNOWN_EXTRA) {
    if (!extra || !fs.existsSync(extra)) continue;
    const key = extra.toLowerCase();
    if (seen.has(key)) continue;
    seen.add(key);
    try {
      const st = await fs.promises.stat(extra);
      targets.push({ name: path.basename(extra), fullPath: extra, isDir: st.isDirectory() });
    } catch {
      /* skip */
    }
  }

  const total = targets.length;
  const startedAt = Date.now();
  const durations = [];

  for (let i = 0; i < targets.length; i++) {
    const target = targets[i];
    const stepStarted = Date.now();
    const current = i + 1;
    const percent = total ? Math.round((i / total) * 100) : 0;

    let etaSeconds = null;
    if (durations.length > 0) {
      const avg = durations.reduce((a, b) => a + b, 0) / durations.length;
      etaSeconds = Math.max(0, Math.round((avg * (total - i)) / 1000));
    }

    emitProgress(onProgress, {
      message: `正在扫描：${target.fullPath}`,
      current,
      total,
      percent,
      etaSeconds,
      phase: 'scan',
    });

    // Let HTTP progress polling breathe between heavy walks
    await yieldEventLoop();

    const { bytes: sizeBytes, lastActivity } = walkAccumulate(target.fullPath, target.isDir);
    const sizeGB = Math.round((sizeBytes / 1024 ** 3) * 100) / 100;

    if (sizeGB >= minGB) {
      const meta = classify({ path: target.fullPath, sizeGB, lastActivity });
      findings.push({
        id: Buffer.from(target.fullPath).toString('base64url'),
        path: target.fullPath,
        sizeGB,
        sizeBytes,
        lastActivity,
        ...meta,
      });
    }

    durations.push(Date.now() - stepStarted);
    if (durations.length > 12) durations.shift();
  }

  const elapsed = Math.round((Date.now() - startedAt) / 1000);
  emitProgress(onProgress, {
    message: `扫描完成，共 ${findings.length} 项（耗时 ${elapsed} 秒）`,
    current: total,
    total,
    percent: 100,
    etaSeconds: 0,
    phase: 'done',
  });

  findings.sort((a, b) => b.sizeGB - a.sizeGB);
  return findings;
}

module.exports = { getDrives, scanDrives, folderSizeBytes };
