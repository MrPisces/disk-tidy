const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawn } = require('child_process');
const { logger } = require('./logger');

/**
 * Open a folder with visible explorer.exe, then force the window to the foreground.
 */
function openFolderForeground(folderPath) {
  const target = String(folderPath);
  const resultFile = path.join(
    os.tmpdir(),
    `disk-tidy-open-${process.pid}-${Date.now()}.json`
  );

  const explorer = spawn('explorer.exe', [target], {
    detached: true,
    stdio: 'ignore',
    windowsHide: false,
  });
  explorer.on('error', (err) => {
    logger.error('open.explorer_error', `explorer 启动失败: ${target} — ${err.message}`, {
      openTarget: target,
      error: err.message,
    });
  });
  explorer.unref();
  logger.info('open.explorer', `已调用 explorer.exe 打开: ${target}`, {
    openTarget: target,
    pid: explorer.pid || null,
  });

  const pathB64 = Buffer.from(target, 'utf16le').toString('base64');
  const outB64 = Buffer.from(resultFile, 'utf16le').toString('base64');

  // Force-foreground via Win32 (Alt unlock + AttachThreadInput + SetForegroundWindow)
  const script = `
$ErrorActionPreference = 'SilentlyContinue'
$p = [Text.Encoding]::Unicode.GetString([Convert]::FromBase64String('${pathB64}'))
$out = [Text.Encoding]::Unicode.GetString([Convert]::FromBase64String('${outB64}'))
$leaf = [IO.Path]::GetFileName($p.TrimEnd([char]92))
if ([string]::IsNullOrWhiteSpace($leaf)) { $leaf = $p }

$result = @{
  path = $p
  leaf = $leaf
  exists = [bool](Test-Path -LiteralPath $p)
  activated = $false
  matchedTitle = $null
  error = $null
}

try {
  Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class DiskTidyFg {
  public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc lpEnumFunc, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
  [DllImport("user32.dll")] public static extern bool AllowSetForegroundWindow(int dwProcessId);
  [DllImport("user32.dll")] public static extern bool FlashWindow(IntPtr hWnd, bool bInvert);
  static readonly IntPtr HWND_TOPMOST = new IntPtr(-1);
  static readonly IntPtr HWND_NOTOPMOST = new IntPtr(-2);
  const uint SWP_NOMOVE = 0x0002;
  const uint SWP_NOSIZE = 0x0001;
  const uint SWP_SHOWWINDOW = 0x0040;
  public static List<IntPtr> FindByTitle(string leaf) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => {
      if (!IsWindowVisible(h)) return true;
      var sb = new StringBuilder(512);
      GetWindowText(h, sb, sb.Capacity);
      var t = sb.ToString();
      if (string.IsNullOrEmpty(t)) return true;
      if (t == leaf || t.IndexOf(leaf, StringComparison.OrdinalIgnoreCase) >= 0)
        list.Add(h);
      return true;
    }, IntPtr.Zero);
    return list;
  }
  public static bool ForceFocus(IntPtr h) {
    if (h == IntPtr.Zero) return false;
    // Do NOT simulate Alt: it triggers Explorer KeyTips (floating shortcut letters).
    AllowSetForegroundWindow(-1);
    ShowWindow(h, 9); // SW_RESTORE
    IntPtr fg = GetForegroundWindow();
    uint pid;
    uint fgThread = GetWindowThreadProcessId(fg, out pid);
    uint thisThread = GetCurrentThreadId();
    if (fgThread != thisThread) AttachThreadInput(thisThread, fgThread, true);
    BringWindowToTop(h);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    bool ok = SetForegroundWindow(h);
    if (fgThread != thisThread) AttachThreadInput(thisThread, fgThread, false);
    if (!ok) FlashWindow(h, true);
    return ok || GetForegroundWindow() == h;
  }
}
"@
} catch {}

try {
  Start-Sleep -Milliseconds 600
  $ok = $false
  $title = $null
  1..20 | ForEach-Object {
    if ($ok) { return }
    $handles = [DiskTidyFg]::FindByTitle($leaf)
    foreach ($h in $handles) {
      if ([DiskTidyFg]::ForceFocus($h)) {
        $ok = $true
        $sb = New-Object System.Text.StringBuilder 512
        [void][DiskTidyFg]::GetWindowText($h, $sb, 512)
        $title = $sb.ToString()
        break
      }
    }
    if (-not $ok) {
      $w = New-Object -ComObject WScript.Shell
      if ($w.AppActivate($leaf)) { $ok = $true; $title = $leaf }
    }
    if (-not $ok) { Start-Sleep -Milliseconds 150 }
  }
  $result.activated = [bool]$ok
  $result.matchedTitle = $title
} catch {
  $result.error = $_.Exception.Message
}

try {
  $json = ($result | ConvertTo-Json -Compress)
  [IO.File]::WriteAllText($out, $json, [Text.UTF8Encoding]::new($false))
} catch {}
`;

  const encoded = Buffer.from(script, 'utf16le').toString('base64');
  const ps = spawn(
    'powershell.exe',
    ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-WindowStyle', 'Hidden', '-EncodedCommand', encoded],
    { detached: true, stdio: 'ignore', windowsHide: true }
  );
  ps.on('error', (err) => {
    logger.warn('open.focus_error', err.message, { openTarget: target });
  });
  ps.unref();

  setTimeout(() => {
    try {
      if (!fs.existsSync(resultFile)) {
        logger.warn('open.verify_missing', `打开后未拿到校验结果: ${target}`, {
          openTarget: target,
          resultFile,
        });
        return;
      }
      const info = JSON.parse(fs.readFileSync(resultFile, 'utf8'));
      logger.info(
        'open.verify',
        `打开校验: ${target} | activated=${info.activated} title=${info.matchedTitle || '-'}${info.error ? ` error=${info.error}` : ''}`,
        { openTarget: target, ...info }
      );
      try {
        fs.unlinkSync(resultFile);
      } catch {
        /* ignore */
      }
    } catch (err) {
      logger.warn('open.verify_error', err.message, { openTarget: target });
    }
  }, 3500);
}

module.exports = { openFolderForeground };
