const fs = require('fs');
const path = require('path');

const LOG_DIR = path.join(__dirname, '..', 'log');

function ensureLogDir() {
  if (!fs.existsSync(LOG_DIR)) {
    fs.mkdirSync(LOG_DIR, { recursive: true });
  }
}

function todayStamp() {
  const d = new Date();
  const y = d.getFullYear();
  const m = String(d.getMonth() + 1).padStart(2, '0');
  const day = String(d.getDate()).padStart(2, '0');
  return `${y}-${m}-${day}`;
}

function logFilePath() {
  return path.join(LOG_DIR, `app-${todayStamp()}.log`);
}

function safeData(data) {
  if (data === undefined) return undefined;
  try {
    return JSON.parse(JSON.stringify(data));
  } catch {
    return { note: 'data_not_serializable', raw: String(data) };
  }
}

/**
 * Write one structured operation log line (JSONL).
 * @param {'debug'|'info'|'warn'|'error'} level
 * @param {string} action  e.g. scan.start / delete.done / open.path
 * @param {string} [message]
 * @param {object} [data]
 */
function write(level, action, message, data) {
  ensureLogDir();
  const entry = {
    ts: new Date().toISOString(),
    level,
    action,
    message: message || undefined,
    data: safeData(data),
    pid: process.pid,
  };

  const line = `${JSON.stringify(entry)}\n`;
  try {
    fs.appendFileSync(logFilePath(), line, 'utf8');
  } catch (err) {
    console.error('[logger] write failed:', err.message);
  }

  const consoleLine = `[${entry.ts}] ${level.toUpperCase()} ${action}${message ? ` - ${message}` : ''}`;
  if (level === 'error') console.error(consoleLine, data || '');
  else if (level === 'warn') console.warn(consoleLine, data || '');
  else console.log(consoleLine);
}

const logger = {
  dir: LOG_DIR,
  debug: (action, message, data) => write('debug', action, message, data),
  info: (action, message, data) => write('info', action, message, data),
  warn: (action, message, data) => write('warn', action, message, data),
  error: (action, message, data) => write('error', action, message, data),
};

function installProcessHandlers() {
  process.on('uncaughtException', (err) => {
    // listen EADDRINUSE 已由 server.on('error') 处理；这里再拦一次避免堆栈刷屏
    if (err && err.code === 'EADDRINUSE') {
      logger.error(
        'server.port_in_use',
        `端口已被占用，请关闭旧进程后重试。`
      );
      process.exit(1);
      return;
    }
    logger.error('process.uncaughtException', err.message, {
      stack: err.stack,
    });
  });
  process.on('unhandledRejection', (reason) => {
    const message = reason instanceof Error ? reason.message : String(reason);
    const stack = reason instanceof Error ? reason.stack : undefined;
    logger.error('process.unhandledRejection', message, { stack });
  });
}

module.exports = { logger, installProcessHandlers, LOG_DIR };
