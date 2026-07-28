const express = require('express');
const fs = require('fs');
const path = require('path');
const { getDrives, scanDrives } = require('./scanner');
const { deletePaths } = require('./cleaner');
const { logger, installProcessHandlers } = require('./logger');
const { openFolderForeground } = require('./opener');

installProcessHandlers();

const app = express();
const PORT = process.env.PORT || 3789;

app.use(express.json({ limit: '2mb' }));
app.use(express.static(path.join(__dirname, '..', 'web')));

let scanState = {
  running: false,
  progress: '',
  current: 0,
  total: 0,
  percent: 0,
  etaSeconds: null,
  phase: 'idle',
  results: [],
  startedAt: null,
  finishedAt: null,
  error: null,
};

app.get('/api/drives', async (_req, res) => {
  try {
    const drives = await getDrives();
    logger.info('drives.list', `读取到 ${drives.length} 个磁盘`, {
      drives: drives.map((d) => ({
        name: d.name,
        totalGB: d.totalGB,
        usedGB: d.usedGB,
        freeGB: d.freeGB,
      })),
    });
    res.json({ drives });
  } catch (err) {
    logger.error('drives.list', err.message, { stack: err.stack });
    res.status(500).json({ error: err.message });
  }
});

app.get('/api/scan/status', (_req, res) => {
  res.json(scanState);
});

app.post('/api/scan', async (req, res) => {
  if (scanState.running) {
    logger.warn('scan.reject', '扫描正在进行中');
    return res.status(409).json({ error: '扫描正在进行中' });
  }

  const drives = Array.isArray(req.body?.drives) ? req.body.drives : [];
  const minGB = Number(req.body?.minGB) > 0 ? Number(req.body.minGB) : 0.5;

  if (!drives.length) {
    logger.warn('scan.reject', '未选择磁盘');
    return res.status(400).json({ error: '请至少选择一个磁盘' });
  }

  scanState = {
    running: true,
    progress: '开始扫描…',
    current: 0,
    total: 0,
    percent: 0,
    etaSeconds: null,
    phase: 'collect',
    results: [],
    startedAt: new Date().toISOString(),
    finishedAt: null,
    error: null,
  };

  logger.info('scan.start', '开始扫描', { drives, minGB, startedAt: scanState.startedAt });
  res.json({ ok: true, message: '扫描已开始' });

  let lastLoggedPhase = scanState.phase;
  let lastLoggedPercentBucket = -1;

  try {
    const results = await scanDrives(drives, {
      minGB,
      onProgress: (info) => {
        if (typeof info === 'string') {
          scanState.progress = info;
          return;
        }
        scanState.progress = info.message || '';
        scanState.current = info.current ?? scanState.current;
        scanState.total = info.total ?? scanState.total;
        scanState.percent = info.percent ?? scanState.percent;
        scanState.etaSeconds = info.etaSeconds ?? null;
        scanState.phase = info.phase || scanState.phase;

        const bucket = Math.floor((Number(scanState.percent) || 0) / 25);
        if (scanState.phase !== lastLoggedPhase || bucket !== lastLoggedPercentBucket) {
          lastLoggedPhase = scanState.phase;
          lastLoggedPercentBucket = bucket;
          logger.info('scan.progress', scanState.progress || '扫描进行中', {
            phase: scanState.phase,
            percent: scanState.percent,
            current: scanState.current,
            total: scanState.total,
            etaSeconds: scanState.etaSeconds,
          });
        }
      },
    });
    scanState.results = results;
    scanState.percent = 100;
    scanState.etaSeconds = 0;
    scanState.phase = 'done';
    if (!scanState.progress) {
      scanState.progress = `完成，共 ${results.length} 项`;
    }

    const byCategory = {};
    let totalGB = 0;
    for (const item of results) {
      byCategory[item.category] = (byCategory[item.category] || 0) + 1;
      totalGB += Number(item.sizeGB) || 0;
    }
    logger.info('scan.done', `扫描完成，共 ${results.length} 项`, {
      count: results.length,
      totalGB: Math.round(totalGB * 100) / 100,
      byCategory,
      drives,
      minGB,
      durationMs: Date.now() - Date.parse(scanState.startedAt),
    });
  } catch (err) {
    scanState.error = err.message;
    scanState.progress = '扫描失败';
    scanState.phase = 'error';
    logger.error('scan.error', err.message, {
      drives,
      minGB,
      stack: err.stack,
    });
  } finally {
    scanState.running = false;
    scanState.finishedAt = new Date().toISOString();
  }
});

app.post('/api/open', (req, res) => {
  const target = typeof req.body?.path === 'string' ? req.body.path.trim() : '';
  if (!target) {
    logger.warn('open.reject', '未提供路径');
    return res.status(400).json({ error: '未提供路径' });
  }

  logger.info('open.request', `收到打开请求: ${target}`, { requested: target });

  try {
    const full = path.resolve(target);
    if (!fs.existsSync(full)) {
      logger.warn('open.missing', `路径不存在或已被删除: ${full}`, {
        requested: target,
        resolved: full,
      });
      return res.status(404).json({ error: '路径不存在或已被删除' });
    }

    const stat = fs.statSync(full);
    const openTarget = stat.isDirectory() ? full : path.dirname(full);
    logger.info('open.target', `准备打开目录: ${openTarget}`, {
      requested: target,
      resolved: full,
      openTarget,
      isDirectory: stat.isDirectory(),
    });

    try {
      openFolderForeground(openTarget);
    } catch (err) {
      logger.error('open.spawn', `打开失败: ${openTarget} — ${err.message}`, {
        openTarget,
        requested: target,
        stack: err.stack,
      });
      return res.status(500).json({ error: '无法打开目录' });
    }

    logger.info('open.done', `已发起打开: ${openTarget}`, {
      openTarget,
      requested: target,
      resolved: full,
    });
    res.json({ ok: true, path: openTarget });
  } catch (err) {
    logger.error('open.error', `打开异常: ${target} — ${err.message}`, {
      requested: target,
      stack: err.stack,
    });
    res.status(500).json({ error: err.message });
  }
});

app.post('/api/delete', async (req, res) => {
  const paths = Array.isArray(req.body?.paths) ? req.body.paths : [];
  const confirmed = req.body?.confirmed === true;

  if (!confirmed) {
    logger.warn('delete.reject', '缺少二次确认');
    return res.status(400).json({ error: '请先二次确认后再删除' });
  }
  if (scanState.running) {
    logger.warn('delete.reject', '扫描进行中');
    return res.status(409).json({ error: '扫描进行中，请等待结束后再清理' });
  }
  if (!paths.length) {
    logger.warn('delete.reject', '未选择任何路径');
    return res.status(400).json({ error: '未选择任何路径' });
  }
  if (paths.length > 50) {
    logger.warn('delete.reject', '超过单次删除上限', { count: paths.length });
    return res.status(400).json({ error: '单次最多删除 50 项' });
  }

  const allowed = new Set(scanState.results.map((item) => String(item.path).toLowerCase()));
  for (const p of paths) {
    const key = String(p).toLowerCase();
    const resolved = path.resolve(p).toLowerCase();
    if (!allowed.has(key) && !allowed.has(resolved)) {
      logger.warn('delete.reject', '路径不在最近扫描结果中', { path: p });
      return res.status(400).json({ error: `只能清理最近一次扫描结果中的路径：${p}` });
    }
  }

  logger.info('delete.start', `准备删除 ${paths.length} 项`, { count: paths.length, paths });

  try {
    const results = await deletePaths(paths);
    const deleted = new Set(
      results.filter((r) => r.status === 'deleted' || r.status === 'cleaned').map((r) => r.path.toLowerCase())
    );
    scanState.results = scanState.results.filter((item) => !deleted.has(item.path.toLowerCase()));

    const summary = {
      total: results.length,
      deleted: results.filter((r) => r.status === 'deleted').length,
      cleaned: results.filter((r) => r.status === 'cleaned').length,
      failed: results.filter((r) => r.status === 'failed' || r.status === 'partial').length,
      missing: results.filter((r) => r.status === 'missing').length,
      results,
    };
    if (summary.failed > 0) {
      logger.warn('delete.done', `删除完成，失败 ${summary.failed} 项`, summary);
    } else {
      logger.info('delete.done', `删除完成，成功处理 ${summary.deleted + summary.cleaned} 项`, summary);
    }
    res.json({ results });
  } catch (err) {
    logger.error('delete.error', err.message, { paths, stack: err.stack });
    res.status(500).json({ error: err.message });
  }
});

app.get('*', (_req, res) => {
  res.sendFile(path.join(__dirname, '..', 'web', 'index.html'));
});

const server = app.listen(PORT, '127.0.0.1', () => {
  logger.info('server.start', `磁盘清理工具已启动: http://127.0.0.1:${PORT}`, {
    port: PORT,
    logDir: path.join(__dirname, '..', 'log'),
    node: process.version,
    cwd: process.cwd(),
  });
});

server.on('error', (err) => {
  if (err && err.code === 'EADDRINUSE') {
    logger.error(
      'server.port_in_use',
      `端口 ${PORT} 已被占用。请关闭已打开的磁盘清理工具窗口，或重新运行 start.bat。`
    );
    process.exit(1);
  }
  logger.error('server.listen', err.message, { code: err.code, stack: err.stack });
  process.exit(1);
});
