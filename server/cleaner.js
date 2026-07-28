const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFile } = require('child_process');
const { promisify } = require('util');
const { logger } = require('./logger');

const execFileAsync = promisify(execFile);

function runPs(script) {
  const encoded = Buffer.from(script, 'utf16le').toString('base64');
  return execFileAsync(
    'powershell.exe',
    ['-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-EncodedCommand', encoded],
    { windowsHide: true, maxBuffer: 20 * 1024 * 1024, encoding: 'utf8' }
  );
}

const BLOCKED = [
  /^[A-Z]:\\$/i,
  /^[A-Z]:\\Windows$/i,
  /^[A-Z]:\\Windows\\(?!Temp$|SoftwareDistribution\\Download$)/i,
  /^[A-Z]:\\Program Files$/i,
  /^[A-Z]:\\Program Files \(x86\)$/i,
  /^[A-Z]:\\ProgramData$/i,
  /^[A-Z]:\\Users$/i,
  /^[A-Z]:\\Users\\[^\\]+$/i,
  /\\System Volume Information$/i,
  /\\\$Recycle\.Bin/i,
  /pagefile\.sys$/i,
  /hiberfil\.sys$/i,
];

function assertSafeToDelete(target) {
  const normalized = path.resolve(target);
  for (const re of BLOCKED) {
    if (re.test(normalized)) {
      throw new Error(`拒绝删除受保护路径: ${normalized}`);
    }
  }
  const home = process.env.USERPROFILE;
  if (home && normalized.toLowerCase() === path.resolve(home).toLowerCase()) {
    throw new Error('拒绝删除整个用户目录');
  }
  return normalized;
}

/** Map noisy / encoded OS messages to clear Chinese hints. */
function normalizeDeleteError(raw, targetPath) {
  const text = String(raw || '').replace(/\u0000/g, '').trim();
  const lower = text.toLowerCase();

  if (/所有权|ownership|takeown/i.test(text)) {
    return `没有该路径的所有权权限，请尝试以管理员身份运行本工具后再删：${targetPath}`;
  }
  if (/拒绝访问|access is denied|unauthorizedaccess/i.test(text) || lower.includes('access is denied')) {
    return `拒绝访问：文件可能被占用，或需要管理员权限：${targetPath}`;
  }
  if (/正由另一进程|being used|in use|共享冲突|file is being used/i.test(text)) {
    return `文件正在被其他程序占用，请关闭后重试：${targetPath}`;
  }
  if (/找不到|cannot find|not find|does not exist/i.test(text)) {
    return `路径不存在或已被删除：${targetPath}`;
  }
  if (!text || /[\uFFFD]|����/.test(text)) {
    return `删除失败（权限不足、文件占用或需要管理员权限）：${targetPath}`;
  }
  return `${text}：${targetPath}`;
}

async function removePath(target) {
  const full = assertSafeToDelete(target);
  if (!fs.existsSync(full)) {
    return { path: full, status: 'missing', error: null };
  }

  const isTemp =
    full.toLowerCase() === path.join(process.env.LOCALAPPDATA || '', 'Temp').toLowerCase() ||
    full.toLowerCase() === (process.env.TEMP || '').toLowerCase() ||
    /^[a-z]:\\windows\\temp$/i.test(full) ||
    /^[a-z]:\\windows\\softwaredistribution\\download$/i.test(full);

  const resultFile = path.join(
    os.tmpdir(),
    `disk-tidy-del-${process.pid}-${Date.now()}-${Math.random().toString(16).slice(2)}.json`
  );

  try {
    // Write result JSON as UTF-8 file to avoid PowerShell console encoding garbling Chinese.
    const script = [
      "$ErrorActionPreference = 'Continue'",
      `$outFile = @'\n${resultFile.replace(/'/g, "''")}\n'@`,
      `$p = @'\n${full.replace(/'/g, "''")}\n'@`,
      `$isTemp = ${isTemp ? '$true' : '$false'}`,
      'function Write-Result($obj) {',
      '  $json = ($obj | ConvertTo-Json -Compress)',
      '  $utf8 = New-Object System.Text.UTF8Encoding $false',
      '  [System.IO.File]::WriteAllText($outFile, $json, $utf8)',
      '}',
      'try {',
      '  if (-not (Test-Path -LiteralPath $p)) {',
      '    Write-Result @{ status = \'missing\'; error = $null }',
      '    exit 0',
      '  }',
      '  # Best-effort ownership/ACL; do not abort on failure',
      '  & takeown.exe /F $p /R /D Y 2>$null | Out-Null',
      '  $aclUser = $env:USERNAME + \':(OI)(CI)F\'',
      '  & icacls.exe $p /grant $aclUser /T /C /Q 2>$null | Out-Null',
      '  if ($isTemp) {',
      '    $failed = 0',
      '    Get-ChildItem -LiteralPath $p -Force -ErrorAction SilentlyContinue | ForEach-Object {',
      '      try {',
      '        attrib -R -S -H $_.FullName /S /D 2>$null | Out-Null',
      '        Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction Stop',
      '      } catch { $failed++ }',
      '    }',
      '    Write-Result @{ status = \'cleaned\'; error = $(if ($failed -gt 0) { "$failed files skipped" } else { $null }); failedCount = $failed }',
      '    exit 0',
      '  }',
      '  attrib -R -S -H $p /S /D 2>$null | Out-Null',
      '  Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction Stop',
      '  if (Test-Path -LiteralPath $p) {',
      '    Write-Result @{ status = \'partial\'; error = \'path_still_exists\' }',
      '  } else {',
      '    Write-Result @{ status = \'deleted\'; error = $null }',
      '  }',
      '} catch {',
      '  Write-Result @{ status = \'failed\'; error = $_.Exception.Message }',
      '}',
    ].join('\n');

    await runPs(script);

    if (!fs.existsSync(resultFile)) {
      return {
        path: full,
        status: 'failed',
        error: normalizeDeleteError('no_result', full),
      };
    }

    const raw = fs.readFileSync(resultFile, 'utf8');
    const info = JSON.parse(raw.trim() || '{}');

    if (info.status === 'cleaned' && info.failedCount > 0) {
      return {
        path: full,
        status: 'cleaned',
        error: `${info.failedCount} 个文件被占用已跳过`,
      };
    }

    if (info.status === 'partial' || info.error === 'path_still_exists') {
      return {
        path: full,
        status: 'partial',
        error: normalizeDeleteError('拒绝访问或文件占用，路径仍存在', full),
      };
    }

    if (info.status === 'failed') {
      return {
        path: full,
        status: 'failed',
        error: normalizeDeleteError(info.error, full),
      };
    }

    return {
      path: full,
      status: info.status || 'failed',
      error: info.error ? normalizeDeleteError(info.error, full) : null,
    };
  } catch (err) {
    logger.error('delete.removePath', err.message, { path: full, stack: err.stack });
    return {
      path: full,
      status: 'failed',
      error: normalizeDeleteError(err.message, full),
    };
  } finally {
    try {
      if (fs.existsSync(resultFile)) fs.unlinkSync(resultFile);
    } catch {
      /* ignore */
    }
  }
}

/**
 * @param {string[]} paths
 */
async function deletePaths(paths) {
  const results = [];
  for (const p of paths) {
    const result = await removePath(p);
    logger.info('delete.item', `${result.status}: ${result.path}`, {
      status: result.status,
      error: result.error,
    });
    results.push(result);
  }
  return results;
}

module.exports = { deletePaths, assertSafeToDelete };
