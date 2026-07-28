const state = {
  drives: [],
  selectedDrives: new Set(),
  results: [],
  filter: 'all',
  selected: new Set(),
  polling: null,
};

const CAT_LABEL = {
  safe: '较安全',
  media: '旧影音/安装包',
  personal: '个人纪念',
  review: '待确认',
  keep: '建议保留',
};

const $ = (id) => document.getElementById(id);

function formatDate(iso) {
  if (!iso) return '未知';
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return '未知';
  return d.toLocaleString('zh-CN', { hour12: false });
}

function formatEta(seconds) {
  if (seconds === null || seconds === undefined) return '估计剩余 —';
  if (seconds <= 0) return '即将完成';
  if (seconds < 60) return `估计剩余 ${seconds} 秒`;
  const m = Math.floor(seconds / 60);
  const s = seconds % 60;
  if (m < 60) return `估计剩余 ${m} 分 ${s} 秒`;
  const h = Math.floor(m / 60);
  return `估计剩余 ${h} 小时 ${m % 60} 分`;
}

function visibleResults() {
  if (state.filter === 'all') return state.results;
  return state.results.filter((r) => r.category === state.filter);
}

function selectedStats() {
  let count = 0;
  let gb = 0;
  for (const item of state.results) {
    if (state.selected.has(item.path)) {
      count += 1;
      gb += item.sizeGB;
    }
  }
  return { count, gb: Math.round(gb * 100) / 100 };
}

function selectedItems() {
  return state.results.filter((item) => state.selected.has(item.path));
}

async function loadDrives() {
  setDrivesLoading(true);
  try {
    const res = await fetch('/api/drives');
    const data = await res.json();
    if (!res.ok) throw new Error(data.error || '无法读取磁盘');
    state.drives = data.drives || [];

    if (state.selectedDrives.size === 0) {
      for (const d of state.drives) {
        if (d.freeGB < 30) state.selectedDrives.add(d.name);
      }
      if (state.selectedDrives.size === 0 && state.drives[0]) {
        state.selectedDrives.add(state.drives[0].name);
      }
    }
    renderDrives();
  } finally {
    setDrivesLoading(false);
  }
}

function setDrivesLoading(loading) {
  const overlay = $('drivesLoading');
  const btn = $('refreshDrives');
  if (overlay) overlay.hidden = !loading;
  if (btn) {
    btn.disabled = loading;
    btn.classList.toggle('is-loading', loading);
    btn.innerHTML = loading
      ? '<span class="spinner spinner-sm" aria-hidden="true"></span><span>刷新中…</span>'
      : '刷新磁盘';
  }
  const panel = document.querySelector('.drives-panel');
  if (panel) panel.classList.toggle('is-loading', loading);
}

function renderDrives() {
  const root = $('drives');
  root.innerHTML = '';
  for (const d of state.drives) {
    const usedPct = d.totalGB ? Math.min(100, Math.round((d.usedGB / d.totalGB) * 100)) : 0;
    const el = document.createElement('button');
    el.type = 'button';
    el.className = `drive${state.selectedDrives.has(d.name) ? ' selected' : ''}${d.freeGB < 15 ? ' tight' : ''}`;
    el.innerHTML = `
      <div class="drive-top">
        <span class="drive-letter">${d.name}:</span>
        <span class="drive-free">剩 ${d.freeGB} GB</span>
      </div>
      <div class="bar"><span style="width:${usedPct}%"></span></div>
      <div class="drive-meta">已用 ${d.usedGB} / ${d.totalGB} GB</div>
    `;
    el.addEventListener('click', () => {
      if (state.selectedDrives.has(d.name)) state.selectedDrives.delete(d.name);
      else state.selectedDrives.add(d.name);
      renderDrives();
    });
    root.appendChild(el);
  }
}

function renderResults() {
  const root = $('results');
  const list = visibleResults();
  root.innerHTML = '';

  if (!list.length) {
    root.innerHTML = `<div class="empty">暂无结果。选择磁盘后点「开始扫描」。</div>`;
  } else {
    list.forEach((item, idx) => {
      const isKeep = item.category === 'keep';
      const row = document.createElement('div');
      row.className = `row${isKeep ? ' keep-row' : ''}`;
      row.style.animationDelay = `${Math.min(idx, 12) * 0.03}s`;
      row.innerHTML = `
        <label class="row-check">
          <input type="checkbox" ${state.selected.has(item.path) ? 'checked' : ''} />
        </label>
        <div class="row-main">
          <p class="path">${escapeHtml(item.path)}</p>
          <p class="reason">${escapeHtml(item.reason)}</p>
          <span class="badge ${item.category}">${CAT_LABEL[item.category] || item.category}</span>
        </div>
        <div class="row-side">
          <div class="size">${item.sizeGB} GB</div>
          <div class="when">${formatDate(item.lastActivity)}</div>
        </div>
        <div class="row-actions">
          <button type="button" class="btn ghost btn-open" data-path="${escapeHtml(item.path)}">打开</button>
        </div>
      `;
      const cb = row.querySelector('input');
      cb.addEventListener('change', async () => {
        if (cb.checked) {
          if (isKeep && !(await confirmKeepSelection([item]))) {
            cb.checked = false;
            return;
          }
          state.selected.add(item.path);
        } else {
          state.selected.delete(item.path);
        }
        updateSelectionUI();
      });
      row.querySelector('.btn-open').addEventListener('click', () => {
        openInExplorer(item.path).catch((e) => alert(e.message));
      });
      root.appendChild(row);
    });
  }

  updateSelectionUI();
}

function escapeHtml(s) {
  return String(s)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function updateSelectionUI() {
  const { count, gb } = selectedStats();
  $('selectedMeta').textContent = `已选 ${count} 项 · ${gb} GB`;
  const dock = $('dock');
  if (count > 0) {
    dock.hidden = false;
    $('dockSummary').textContent = `准备删除 ${count} 项 · 约 ${gb} GB`;
  } else {
    dock.hidden = true;
    closeConfirmModal();
  }
}

function updateProgressUI(data) {
  const panel = $('progressPanel');
  panel.hidden = false;

  const percent = Math.max(0, Math.min(100, Number(data.percent) || 0));
  const current = data.current || 0;
  const total = data.total || 0;

  $('progressFill').style.width = `${percent}%`;
  $('progressPercent').textContent = `${percent}%`;
  $('progressCount').textContent = total ? `${current} / ${total}` : '收集中…';
  $('progressEta').textContent = data.running ? formatEta(data.etaSeconds) : (data.phase === 'done' ? '已完成' : '估计剩余 —');
  $('scanStatus').textContent = data.progress || (data.running ? '扫描中…' : '完成');
  panel.classList.toggle('is-active', !!data.running);
}

async function openInExplorer(targetPath) {
  const res = await fetch('/api/open', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ path: targetPath }),
  });
  let data = {};
  try {
    data = await res.json();
  } catch {
    throw new Error(res.ok ? '打开目录失败' : `打开目录失败（HTTP ${res.status}），请重启服务后再试`);
  }
  if (!res.ok) throw new Error(data.error || '无法打开目录');
}

function syncMinGBCustomUI() {
  const isCustom = $('minGBPreset').value === 'custom';
  $('minGBCustomWrap').hidden = !isCustom;
  if (isCustom) $('minGBCustom').focus();
}

function readMinGB() {
  const preset = $('minGBPreset').value;
  const raw = preset === 'custom' ? Number($('minGBCustom').value) : Number(preset);
  if (!Number.isFinite(raw) || raw <= 0) {
    throw new Error('请输入有效的最小体积（大于 0 的数字）');
  }
  return raw;
}

async function startScan() {
  const drives = [...state.selectedDrives];
  if (!drives.length) {
    alert('请至少选择一个磁盘');
    return;
  }

  let minGB;
  try {
    minGB = readMinGB();
  } catch (e) {
    alert(e.message);
    if ($('minGBPreset').value === 'custom') $('minGBCustom').focus();
    else $('minGBPreset').focus();
    return;
  }

  state.selected.clear();
  $('startScan').disabled = true;
  $('resultHint').textContent = '扫描进行中…';
  updateProgressUI({
    running: true,
    percent: 0,
    current: 0,
    total: 0,
    etaSeconds: null,
    progress: '扫描启动中…',
    phase: 'collect',
  });

  const res = await fetch('/api/scan', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      drives,
      minGB,
    }),
  });
  const data = await res.json();
  if (!res.ok) {
    $('startScan').disabled = false;
    alert(data.error || '无法开始扫描');
    return;
  }

  if (state.polling) clearInterval(state.polling);
  state.polling = setInterval(pollScan, 500);
  pollScan();
}

async function pollScan() {
  const res = await fetch('/api/scan/status');
  const data = await res.json();
  updateProgressUI(data);

  if (!data.running) {
    clearInterval(state.polling);
    state.polling = null;
    $('startScan').disabled = false;
    state.results = data.results || [];
    if (data.error) {
      $('scanStatus').textContent = `失败：${data.error}`;
      $('resultHint').textContent = '扫描失败';
    } else {
      $('resultHint').textContent = `共 ${state.results.length} 项`;
    }
    renderResults();
  }
}

const KEEP_WARN_SKIP_KEY = 'disk-tidy-skip-keep-warn';
let keepWarnResolver = null;

function shouldSkipKeepWarn() {
  try {
    return localStorage.getItem(KEEP_WARN_SKIP_KEY) === '1';
  } catch {
    return false;
  }
}

function setSkipKeepWarn(skip) {
  try {
    if (skip) localStorage.setItem(KEEP_WARN_SKIP_KEY, '1');
    else localStorage.removeItem(KEEP_WARN_SKIP_KEY);
  } catch {
    /* ignore */
  }
}

function closeKeepWarnModal(accepted) {
  $('keepWarnModal').hidden = true;
  if ($('confirmModal').hidden) document.body.classList.remove('modal-open');
  if (keepWarnResolver) {
    const resolve = keepWarnResolver;
    keepWarnResolver = null;
    resolve(!!accepted);
  }
}

function confirmKeepSelection(keepItems) {
  if (!keepItems.length) return Promise.resolve(true);
  if (shouldSkipKeepWarn()) return Promise.resolve(true);

  $('keepWarnBody').textContent =
    `你勾选了 ${keepItems.length} 项「建议保留」内容。这些通常是系统、程序或重要数据目录，删除可能导致软件异常或数据丢失。`;

  const list = $('keepWarnList');
  list.innerHTML = '';
  for (const item of keepItems.slice(0, 5)) {
    const li = document.createElement('li');
    li.className = 'warn-item';
    li.textContent = item.path;
    list.appendChild(li);
  }
  if (keepItems.length > 5) {
    const li = document.createElement('li');
    li.textContent = `…… 另外还有 ${keepItems.length - 5} 项`;
    list.appendChild(li);
  }

  $('keepWarnDontAsk').checked = false;
  $('keepWarnModal').hidden = false;
  document.body.classList.add('modal-open');

  return new Promise((resolve) => {
    keepWarnResolver = resolve;
  });
}

function openConfirmModal() {
  const items = selectedItems();
  if (!items.length) return;

  const keepItems = items.filter((item) => item.category === 'keep');
  const { count, gb } = selectedStats();
  let body = `将永久删除 ${count} 项，约 ${gb} GB。删除后通常无法恢复。`;
  if (keepItems.length) {
    body += `\n\n其中包含 ${keepItems.length} 项「建议保留」，删除风险较高，请再次确认。`;
  }
  $('confirmBody').textContent = body;
  $('confirmBody').classList.toggle('warn', keepItems.length > 0);

  const list = $('confirmList');
  list.innerHTML = '';
  for (const item of items.slice(0, 8)) {
    const li = document.createElement('li');
    const tag = item.category === 'keep' ? '【建议保留】 ' : '';
    li.textContent = `${tag}${item.sizeGB} GB  ·  ${item.path}`;
    if (item.category === 'keep') li.classList.add('warn-item');
    list.appendChild(li);
  }
  if (items.length > 8) {
    const li = document.createElement('li');
    li.textContent = `…… 另外还有 ${items.length - 8} 项`;
    list.appendChild(li);
  }

  $('confirmModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closeConfirmModal() {
  $('confirmModal').hidden = true;
  document.body.classList.remove('modal-open');
  $('confirmDelete').disabled = false;
  $('confirmDelete').textContent = '确认删除';
  $('confirmBody').classList.remove('warn');
}

async function doDelete() {
  const paths = [...state.selected];
  if (!paths.length) return;

  $('confirmDelete').disabled = true;
  $('confirmDelete').textContent = '删除中…';
  $('askDelete').disabled = true;

  const res = await fetch('/api/delete', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ paths, confirmed: true }),
  });
  const data = await res.json();

  if (!res.ok) {
    alert(data.error || '删除失败');
    closeConfirmModal();
    $('askDelete').disabled = false;
    return;
  }

  const failed = (data.results || []).filter((r) => r.status === 'failed' || r.status === 'partial');
  const ok = (data.results || []).filter((r) => r.status === 'deleted' || r.status === 'cleaned');

  for (const r of ok) state.selected.delete(r.path);
  state.results = state.results.filter((item) => !ok.some((r) => r.path.toLowerCase() === item.path.toLowerCase()));

  closeConfirmModal();
  $('askDelete').disabled = false;
  renderResults();
  await loadDrives();

  let msg = `成功处理 ${ok.length} 项`;
  if (failed.length) {
    msg += `\n\n失败 ${failed.length} 项：\n` + failed.map((f) => `• ${f.path}\n  原因：${f.error || f.status}`).join('\n\n');
    msg += '\n\n提示：若是权限问题，请关闭本工具后，右键 start.bat → 以管理员身份运行，再重试删除。';
  }
  alert(msg);
}

function bindUI() {
  $('refreshDrives').addEventListener('click', () => loadDrives().catch((e) => alert(e.message)));
  $('startScan').addEventListener('click', () => startScan().catch((e) => alert(e.message)));
  $('minGBPreset').addEventListener('change', syncMinGBCustomUI);
  $('askDelete').addEventListener('click', openConfirmModal);
  $('cancelDelete').addEventListener('click', closeConfirmModal);
  $('confirmDelete').addEventListener('click', () => doDelete().catch((e) => alert(e.message)));

  $('confirmModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.close) closeConfirmModal();
  });

  $('keepWarnCancel').addEventListener('click', () => closeKeepWarnModal(false));
  $('keepWarnConfirm').addEventListener('click', () => {
    if ($('keepWarnDontAsk').checked) setSkipKeepWarn(true);
    closeKeepWarnModal(true);
  });
  $('keepWarnModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.keepClose) closeKeepWarnModal(false);
  });

  document.addEventListener('keydown', (e) => {
    if (e.key !== 'Escape') return;
    if (!$('keepWarnModal').hidden) closeKeepWarnModal(false);
    else if (!$('confirmModal').hidden) closeConfirmModal();
  });

  $('filters').addEventListener('click', (e) => {
    const btn = e.target.closest('.chip');
    if (!btn) return;
    state.filter = btn.dataset.cat;
    for (const c of $('filters').querySelectorAll('.chip')) c.classList.toggle('active', c === btn);
    renderResults();
  });

  $('selectVisible').addEventListener('change', async (e) => {
    const checked = e.target.checked;
    const visible = visibleResults();
    if (checked) {
      const keepItems = visible.filter((item) => item.category === 'keep' && !state.selected.has(item.path));
      if (keepItems.length && !(await confirmKeepSelection(keepItems))) {
        e.target.checked = false;
        return;
      }
      for (const item of visible) state.selected.add(item.path);
    } else {
      for (const item of visible) state.selected.delete(item.path);
    }
    renderResults();
  });
}

bindUI();
loadDrives().catch((e) => {
  $('resultHint').textContent = e.message;
});
renderResults();
