const state = {
  drives: [],
  selectedDrives: new Set(),
  results: [],
  filter: 'all',
  selected: new Set(),
  polling: null,
  sortBy: 'size',
  pathQuery: '',
  quarantineCount: 0,
  quarantineGB: 0,
  quarantineRoot: '',
  scannedOnce: false,
  elevated: false,
  hasUserRules: false,
  ruleset: '',
  cleanupPolling: null,
  cleanupBusy: false,
  cleanupActive: false,
  pendingCleanMode: 'quarantine',
};

const CAT_LABEL = {
  safe: '较安全',
  media: '旧影音/安装包',
  personal: '个人纪念',
  review: '待确认',
  keep: '建议保留',
};

const RISK_RANK = { high: 3, medium: 2, low: 1 };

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

function categoryStats() {
  const stats = {
    all: { count: 0, gb: 0 },
    safe: { count: 0, gb: 0 },
    media: { count: 0, gb: 0 },
    personal: { count: 0, gb: 0 },
    review: { count: 0, gb: 0 },
    keep: { count: 0, gb: 0 },
  };
  for (const item of state.results) {
    stats.all.count += 1;
    stats.all.gb += item.sizeGB;
    const bucket = stats[item.category];
    if (bucket) {
      bucket.count += 1;
      bucket.gb += item.sizeGB;
    }
  }
  for (const key of Object.keys(stats)) {
    stats[key].gb = Math.round(stats[key].gb * 100) / 100;
  }
  return stats;
}

function updateFilterChips() {
  const stats = categoryStats();
  for (const chip of $('filters').querySelectorAll('.chip')) {
    const cat = chip.dataset.cat;
    const base =
      cat === 'all'
        ? '全部'
        : CAT_LABEL[cat] || cat;
    const s = stats[cat] || { count: 0, gb: 0 };
    chip.textContent = state.results.length ? `${base} · ${s.count} · ${s.gb} GB` : base;
  }
}

function sortedFiltered(list) {
  const q = state.pathQuery.trim().toLowerCase();
  let out = list;
  if (q) out = out.filter((item) => String(item.path).toLowerCase().includes(q));
  const arr = [...out];
  if (state.sortBy === 'activity') {
    arr.sort((a, b) => {
      const ta = a.lastActivity ? Date.parse(a.lastActivity) : 0;
      const tb = b.lastActivity ? Date.parse(b.lastActivity) : 0;
      return ta - tb;
    });
  } else if (state.sortBy === 'risk') {
    arr.sort((a, b) => (RISK_RANK[b.risk] || 0) - (RISK_RANK[a.risk] || 0) || b.sizeGB - a.sizeGB);
  } else {
    arr.sort((a, b) => b.sizeGB - a.sizeGB);
  }
  return arr;
}

function visibleResults() {
  const base = state.filter === 'all' ? state.results : state.results.filter((r) => r.category === state.filter);
  return sortedFiltered(base);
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

function updateQuarantineBadge(count, totalGB, root) {
  state.quarantineCount = count || 0;
  state.quarantineGB = totalGB || 0;
  if (root) state.quarantineRoot = root;
  const badge = $('quarantineBadge');
  if (state.quarantineCount > 0) {
    badge.hidden = false;
    badge.textContent = String(state.quarantineCount);
  } else {
    badge.hidden = true;
  }
}

async function refreshQuarantineMeta() {
  try {
    const res = await fetch('/api/meta');
    const data = await res.json();
    if (data.quarantine) {
      updateQuarantineBadge(data.quarantine.count, data.quarantine.totalGB, data.quarantine.root);
    }
    state.elevated = !!data.elevated;
    state.hasUserRules = !!data.hasUserRules;
    state.ruleset = data.ruleset || '';
    updateSettingsMeta();
  } catch {
    /* ignore */
  }
}

function updateSettingsMeta() {
  if ($('settingsRulesMeta')) {
    $('settingsRulesMeta').textContent =
      `规则包：${state.ruleset || '—'}${state.hasUserRules ? '（已叠加用户规则）' : ''}`;
  }
  if ($('settingsElevatedMeta')) {
    $('settingsElevatedMeta').textContent = state.elevated
      ? '权限：已是管理员'
      : '权限：普通用户（部分系统路径可能清理失败）';
  }
  if ($('clearUserRules')) $('clearUserRules').hidden = !state.hasUserRules;
  if ($('elevateBtn')) $('elevateBtn').disabled = !!state.elevated;
}

function anyModalOpen() {
  return ![
    'confirmModal',
    'permanentModal',
    'keepWarnModal',
    'quarantineModal',
    'guideModal',
    'reportModal',
    'historyModal',
    'settingsModal',
    'cleanupProgressModal',
  ].every((id) => $(id).hidden);
}

function releaseModalBody() {
  if (!anyModalOpen()) document.body.classList.remove('modal-open');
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

function emptyStateHtml() {
  if (!state.scannedOnce) {
    return `<div class="empty">
      <p>选择磁盘后点「开始扫描」，找出大且少用的文件夹。</p>
      <p class="empty-tip">建议先看「较安全」，确认后再清理；默认进入隔离区可恢复。</p>
    </div>`;
  }
  if (state.pathQuery.trim()) {
    return `<div class="empty">
      <p>没有匹配「${escapeHtml(state.pathQuery.trim())}」的路径。</p>
      <p class="empty-tip">清空过滤关键词，或换分类再看。</p>
    </div>`;
  }
  if (state.filter !== 'all') {
    return `<div class="empty">
      <p>当前分类暂无结果。</p>
      <p class="empty-tip">试试「全部」，或降低最小体积后再扫一次。</p>
    </div>`;
  }
  return `<div class="empty">
    <p>未发现达到最小体积的大文件夹。</p>
    <p class="empty-tip">可尝试：把最小体积调小、多选其他磁盘，或检查是否已清理过。</p>
  </div>`;
}

function renderResults() {
  const root = $('results');
  const list = visibleResults();
  root.innerHTML = '';
  updateFilterChips();

  if (!list.length) {
    root.innerHTML = emptyStateHtml();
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
          <button type="button" class="btn ghost btn-copy" data-path="${escapeHtml(item.path)}">复制</button>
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
      row.querySelector('.btn-copy').addEventListener('click', () => {
        copyPath(item.path).catch((e) => alert(e.message));
      });
      root.appendChild(row);
    });
  }

  updateSelectionUI();
}

async function copyPath(targetPath) {
  try {
    await navigator.clipboard.writeText(targetPath);
  } catch {
    const ta = document.createElement('textarea');
    ta.value = targetPath;
    document.body.appendChild(ta);
    ta.select();
    document.execCommand('copy');
    ta.remove();
  }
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
  const scanning = !!state.polling;
  if (count > 0 && !scanning && !state.cleanupBusy) {
    dock.hidden = false;
    $('dockSummary').textContent = `准备清理 ${count} 项 · 约 ${gb} GB`;
    $('dockHint').textContent = '默认移入隔离区，可在保留期内恢复。';
    $('askDelete').disabled = false;
  } else {
    dock.hidden = true;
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
  $('progressEta').textContent = data.running
    ? formatEta(data.etaSeconds)
    : data.phase === 'done'
      ? '已完成'
      : data.phase === 'cancelled'
        ? '已取消'
        : '估计剩余 —';
  $('scanStatus').textContent = data.progress || (data.running ? '扫描中…' : '完成');
  panel.classList.toggle('is-active', !!data.running);
  $('cancelScan').hidden = !data.running;
  $('cancelScan').disabled = !data.running;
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
  state.results = [];
  renderResults();
  $('startScan').disabled = true;
  $('askDelete').disabled = true;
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
    $('askDelete').disabled = false;
    alert(data.error || '无法开始扫描');
    return;
  }

  if (state.polling) clearInterval(state.polling);
  state.polling = setInterval(pollScan, 500);
  pollScan();
}

async function cancelScan() {
  $('cancelScan').disabled = true;
  const res = await fetch('/api/scan/cancel', { method: 'POST' });
  const data = await res.json().catch(() => ({}));
  if (!res.ok) {
    $('cancelScan').disabled = false;
    alert(data.error || '无法取消扫描');
  }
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
    state.scannedOnce = true;
    if (data.error) {
      $('scanStatus').textContent = `失败：${data.error}`;
      $('resultHint').textContent = '扫描失败';
    } else if (data.phase === 'cancelled') {
      $('resultHint').textContent = `已取消 · 返回 ${state.results.length} 项 · 可继续查看「较安全」`;
      const safeCount = state.results.filter((r) => r.category === 'safe').length;
      if (safeCount > 0) {
        state.filter = 'safe';
        for (const c of $('filters').querySelectorAll('.chip')) {
          c.classList.toggle('active', c.dataset.cat === 'safe');
        }
      }
    } else {
      $('resultHint').textContent =
        state.results.length > 0
          ? `共 ${state.results.length} 项 · 建议先清理「较安全」`
          : '未发现达标项 · 可调小最小体积或换盘再扫';
      const safeCount = state.results.filter((r) => r.category === 'safe').length;
      if (safeCount > 0) {
        state.filter = 'safe';
        for (const c of $('filters').querySelectorAll('.chip')) {
          c.classList.toggle('active', c.dataset.cat === 'safe');
        }
      }
    }
    renderResults();
  }
}

const KEEP_WARN_SKIP_KEY = 'disk-tidy-skip-keep-warn';
const GUIDE_KEY = 'disk-tidy-guide-seen';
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
  releaseModalBody();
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

function selectedCleanMode() {
  const checked = document.querySelector('input[name="cleanMode"]:checked');
  return checked ? checked.value : 'quarantine';
}

function syncCleanModeUI() {
  const mode = selectedCleanMode();
  const permanent = mode === 'permanent';
  $('retainDays').disabled = permanent;
  $('confirmDelete').textContent = permanent ? '下一步：永久删除' : '确认移入隔离区';
  const pathHint = $('confirmQuarantinePath');
  if (permanent) {
    pathHint.hidden = true;
  } else {
    pathHint.hidden = false;
    pathHint.textContent = `隔离区路径：${state.quarantineRoot || '（启动后自动创建）'}`;
  }
}

function openConfirmModal() {
  const items = selectedItems();
  if (!items.length) return;

  const keepItems = items.filter((item) => item.category === 'keep');
  const { count, gb } = selectedStats();
  let body = `将处理 ${count} 项，约 ${gb} GB。`;
  if (keepItems.length) {
    body += `\n\n其中包含 ${keepItems.length} 项「建议保留」，风险较高，请再次确认。`;
  }
  $('confirmBody').textContent = body;
  $('confirmBody').classList.toggle('warn', keepItems.length > 0);

  document.querySelector('input[name="cleanMode"][value="quarantine"]').checked = true;
  syncCleanModeUI();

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
  releaseModalBody();
  $('confirmDelete').disabled = false;
  $('confirmDelete').textContent = '确认清理';
  $('confirmBody').classList.remove('warn');
}

function openPermanentModal() {
  const items = selectedItems();
  const { count, gb } = selectedStats();
  $('permanentBody').textContent =
    `即将永久删除 ${count} 项，约 ${gb} GB。此操作不会进入隔离区，通常也无法从回收站恢复。`;

  const list = $('permanentList');
  list.innerHTML = '';
  for (const item of items.slice(0, 8)) {
    const li = document.createElement('li');
    li.className = 'warn-item';
    li.textContent = `${item.sizeGB} GB  ·  ${item.path}`;
    list.appendChild(li);
  }
  if (items.length > 8) {
    const li = document.createElement('li');
    li.textContent = `…… 另外还有 ${items.length - 8} 项`;
    list.appendChild(li);
  }

  $('permanentConfirm').checked = false;
  $('permanentConfirmBtn').disabled = false;
  $('permanentConfirmBtn').textContent = '确认永久删除';
  $('confirmModal').hidden = true;
  $('permanentModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closePermanentModal() {
  $('permanentModal').hidden = true;
  releaseModalBody();
}

function backFromPermanentModal() {
  $('permanentModal').hidden = true;
  $('confirmModal').hidden = false;
  document.body.classList.add('modal-open');
  syncCleanModeUI();
}

function onConfirmCleanClick() {
  const mode = selectedCleanMode();
  if (mode === 'permanent') {
    openPermanentModal();
    return;
  }
  doDelete('quarantine', false).catch((e) => alert(e.message));
}

async function doDelete(mode, permanentConfirmed) {
  const paths = [...state.selected];
  if (!paths.length) {
    alert('未选择任何路径');
    return;
  }

  const cleanMode = mode || selectedCleanMode();
  if (cleanMode === 'permanent' && !permanentConfirmed && !$('permanentConfirm').checked) {
    alert('请先勾选「我已了解：此操作不可恢复」');
    return;
  }
  const confirmedPermanent = cleanMode === 'permanent' && (permanentConfirmed || $('permanentConfirm').checked);

  if (cleanMode === 'permanent') {
    $('permanentConfirmBtn').disabled = true;
    $('permanentConfirmBtn').textContent = '删除中…';
  } else {
    $('confirmDelete').disabled = true;
    $('confirmDelete').textContent = '隔离中…';
  }
  $('askDelete').disabled = true;

  const retainDays = Number($('retainDays').value) === 7 ? 7 : 30;
  state.pendingCleanMode = cleanMode;
  state.cleanupActive = true;

  let res;
  let data = {};
  try {
    res = await fetch('/api/delete', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        paths,
        confirmed: true,
        mode: cleanMode,
        permanentConfirmed: !!confirmedPermanent,
        retainDays,
        drives: [...state.selectedDrives],
      }),
    });
    data = await res.json().catch(() => ({}));
  } catch (e) {
    state.cleanupActive = false;
    if (cleanMode === 'permanent') {
      $('permanentConfirmBtn').disabled = false;
      $('permanentConfirmBtn').textContent = '确认永久删除';
    } else {
      $('confirmDelete').disabled = false;
      syncCleanModeUI();
    }
    $('askDelete').disabled = false;
    throw e;
  }

  if (!res.ok) {
    state.cleanupActive = false;
    alert(data.error || '清理失败');
    closeConfirmModal();
    closePermanentModal();
    $('askDelete').disabled = false;
    $('confirmDelete').disabled = false;
    $('permanentConfirmBtn').disabled = false;
    $('permanentConfirmBtn').textContent = '确认永久删除';
    syncCleanModeUI();
    return;
  }

  if (data.quarantineRoot) state.quarantineRoot = data.quarantineRoot;
  closeConfirmModal();
  closePermanentModal();
  showCleanupProgress(cleanMode, paths.length);
  if (state.cleanupPolling) clearInterval(state.cleanupPolling);
  state.cleanupPolling = setInterval(() => {
    pollCleanup().catch((e) => console.error(e));
  }, 300);
  await pollCleanup();
}

function setCleanupBusy(busy) {
  state.cleanupBusy = !!busy;
  document.body.classList.toggle('cleanup-busy', state.cleanupBusy);
  document.body.classList.toggle('modal-open', state.cleanupBusy || anyModalOpen());
}

function showCleanupProgress(mode, total) {
  $('cleanupTitle').textContent = mode === 'permanent' ? '正在永久删除' : '正在移入隔离区';
  const pathEl = $('cleanupQuarantinePath');
  if (mode === 'quarantine') {
    pathEl.hidden = false;
    pathEl.textContent = `隔离区路径：${state.quarantineRoot || '—'}`;
  } else {
    pathEl.hidden = true;
  }
  $('cleanupPercent').textContent = '0%';
  $('cleanupCount').textContent = `0 / ${total || 0}`;
  $('cleanupFill').style.width = '0%';
  $('cleanupStatus').textContent = '准备中…';
  $('cleanupCurrentPath').textContent = '';
  $('cancelCleanup').disabled = false;
  $('cancelCleanup').textContent = '取消';
  $('cleanupProgressModal').hidden = false;
  setCleanupBusy(true);
}

function updateCleanupProgressUI(data) {
  const percent = Math.max(0, Math.min(100, Number(data.percent) || 0));
  const current = data.current || 0;
  const total = data.total || 0;
  $('cleanupFill').style.width = `${percent}%`;
  $('cleanupPercent').textContent = `${percent}%`;
  $('cleanupCount').textContent = total ? `${current} / ${total}` : '—';
  $('cleanupStatus').textContent = data.progress || (data.running ? '处理中…' : '完成');
  $('cleanupCurrentPath').textContent = data.currentPath || '';
  if (data.quarantineRoot) {
    state.quarantineRoot = data.quarantineRoot;
    if (data.mode !== 'permanent') {
      $('cleanupQuarantinePath').hidden = false;
      $('cleanupQuarantinePath').textContent = `隔离区路径：${data.quarantineRoot}`;
    }
  }
  if (data.running) {
    $('cancelCleanup').disabled = false;
    $('cancelCleanup').textContent = '取消';
  }
}

async function cancelCleanup() {
  $('cancelCleanup').disabled = true;
  $('cancelCleanup').textContent = '取消中…';
  const res = await fetch('/api/delete/cancel', { method: 'POST' });
  const data = await res.json().catch(() => ({}));
  if (!res.ok) {
    $('cancelCleanup').disabled = false;
    $('cancelCleanup').textContent = '取消';
    alert(data.error || '无法取消');
  }
}

async function pollCleanup() {
  const res = await fetch('/api/delete/status');
  const data = await res.json();
  updateCleanupProgressUI(data);

  const finished =
    state.cleanupActive &&
    !data.running &&
    (data.phase === 'done' || data.phase === 'cancelled' || data.phase === 'error');

  if (!finished) return;

  state.cleanupActive = false;
  clearInterval(state.cleanupPolling);
  state.cleanupPolling = null;

  const failed = (data.results || []).filter((r) => r.status === 'failed' || r.status === 'partial');
  const ok = (data.results || []).filter(
    (r) => r.status === 'deleted' || r.status === 'cleaned' || r.status === 'quarantined',
  );

  for (const r of ok) state.selected.delete(r.path);
  state.results = state.results.filter(
    (item) => !ok.some((r) => r.path.toLowerCase() === item.path.toLowerCase()),
  );

  if (data.quarantine) {
    updateQuarantineBadge(data.quarantine.count, data.quarantine.totalGB, data.quarantineRoot);
  }

  $('cleanupProgressModal').hidden = true;
  setCleanupBusy(false);
  $('askDelete').disabled = false;
  renderResults();
  await loadDrives().catch(() => {});

  if (data.error) {
    alert(`清理失败：${data.error}`);
    return;
  }
  if (data.report) {
    showReportModal(data.report, data.mode || state.pendingCleanMode);
    if (data.phase === 'cancelled') {
      $('reportSummary').textContent = `已取消。${$('reportSummary').textContent}`;
    }
  } else {
    alert(
      (data.phase === 'cancelled' ? '已取消。' : '') +
        `成功处理 ${ok.length} 项` +
        (failed.length ? `\n失败 ${failed.length} 项` : ''),
    );
  }
}

function statusLabel(status) {
  const map = {
    deleted: '已删除',
    cleaned: '已清空',
    quarantined: '已隔离',
    failed: '失败',
    partial: '部分失败',
    missing: '缺失',
  };
  return map[status] || status;
}

function showReportModal(report, mode) {
  const s = report.summary || {};
  const parts = [];
  if (s.quarantined) parts.push(`隔离 ${s.quarantined} 项`);
  if (s.deleted) parts.push(`删除 ${s.deleted} 项`);
  if (s.cleaned) parts.push(`清空 ${s.cleaned} 项`);
  parts.push(`失败 ${s.failed || 0} 项`);
  parts.push(`缺失 ${s.missing || 0} 项`);
  $('reportSummary').textContent = (mode === 'permanent' ? '永久删除：' : '隔离清理：') + parts.join('，') + '。';

  const space = $('reportSpace');
  const expected = Number(report.expectedFreeGB) || 0;
  const actual = Number(report.actualFreedGB) || 0;
  let spaceHtml = `<div>预计释放 <strong>${expected}</strong> GB · 磁盘剩余变化约 <strong>${actual >= 0 ? '+' : ''}${actual}</strong> GB</div>`;
  if (Array.isArray(report.driveLetters) && report.driveLetters.length) {
    spaceHtml += '<ul class="space-lines">';
    for (let i = 0; i < report.driveLetters.length; i++) {
      const before = (report.freeBeforeGB || [])[i];
      const after = (report.freeAfterGB || [])[i];
      if (before == null || after == null) continue;
      const delta = Math.round((after - before) * 100) / 100;
      spaceHtml += `<li>${report.driveLetters[i]}: 剩余 ${before} → ${after} GB（${delta >= 0 ? '+' : ''}${delta}）</li>`;
    }
    spaceHtml += '</ul>';
  }
  space.innerHTML = spaceHtml;

  const list = $('reportList');
  list.innerHTML = '';
  let needsAdmin = false;
  for (const item of (report.items || []).slice(0, 12)) {
    const li = document.createElement('li');
    li.textContent = `[${statusLabel(item.status)}] ${item.sizeGB || 0} GB · ${item.path}${item.error ? ' — ' + item.error : ''}`;
    if (item.status === 'failed' || item.status === 'partial') li.classList.add('warn-item');
    if (item.error && /管理员|权限|拒绝访问|Access/i.test(item.error)) needsAdmin = true;
    list.appendChild(li);
  }
  if ((report.items || []).length > 12) {
    const li = document.createElement('li');
    li.textContent = `…… 另外还有 ${report.items.length - 12} 项`;
    list.appendChild(li);
  }

  $('reportMeta').textContent = `报告 ID：${report.id} · ${report.createdAt || ''}（可与 log/app-*.log 对照）`;
  const elevateBtn = $('reportElevate');
  elevateBtn.hidden = !(needsAdmin && !state.elevated);
  $('reportModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closeReportModal() {
  $('reportModal').hidden = true;
  releaseModalBody();
}

async function openQuarantineModal() {
  const res = await fetch('/api/quarantine');
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || '无法读取隔离区');

  updateQuarantineBadge(data.count, data.totalGB);
  $('quarantineSummary').textContent =
    data.count > 0
      ? `共 ${data.count} 项 · 占用约 ${data.totalGB} GB · 路径 ${data.root || state.quarantineRoot || ''}`
      : `暂无隔离项。路径：${data.root || state.quarantineRoot || '—'}`;
  if (data.root) state.quarantineRoot = data.root;

  const list = $('quarantineList');
  list.innerHTML = '';
  for (const item of data.items || []) {
    const li = document.createElement('li');
    li.className = 'q-item';
    li.innerHTML = `
      <div class="q-main">
        <strong>${item.sizeGB || 0} GB</strong>
        <span>${escapeHtml(item.originalPath)}</span>
        <span class="q-meta">隔离于 ${escapeHtml(item.quarantinedAt || '')} · 保留 ${item.retainDays || 30} 天 · 到期 ${escapeHtml(item.expireAt || '')}</span>
      </div>
      <div class="q-actions">
        <button type="button" class="btn ghost btn-sm" data-restore="${escapeHtml(item.id)}">恢复</button>
        <button type="button" class="btn danger btn-sm" data-destroy="${escapeHtml(item.id)}">销毁</button>
      </div>
    `;
    list.appendChild(li);
  }

  list.onclick = async (e) => {
    const restoreId = e.target?.dataset?.restore;
    const destroyId = e.target?.dataset?.destroy;
    if (restoreId) {
      e.target.disabled = true;
      const r = await fetch('/api/quarantine/restore', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ id: restoreId }),
      });
      const body = await r.json();
      if (!r.ok) {
        alert(body.error || '恢复失败');
        e.target.disabled = false;
        return;
      }
      await openQuarantineModal();
      return;
    }
    if (destroyId) {
      if (!confirm('确认立即销毁该隔离项？此操作不可恢复。')) return;
      e.target.disabled = true;
      const r = await fetch('/api/quarantine/destroy', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ id: destroyId, confirmed: true }),
      });
      const body = await r.json();
      if (!r.ok) {
        alert(body.error || '销毁失败');
        e.target.disabled = false;
        return;
      }
      await openQuarantineModal();
    }
  };

  $('quarantineModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closeQuarantineModal() {
  $('quarantineModal').hidden = true;
  releaseModalBody();
}

function closeGuideModal() {
  try {
    localStorage.setItem(GUIDE_KEY, '1');
  } catch {
    /* ignore */
  }
  $('guideModal').hidden = true;
  releaseModalBody();
}

async function openHistoryModal() {
  const res = await fetch('/api/reports');
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || '无法读取清理历史');

  const reports = data.reports || [];
  $('historySummary').textContent = reports.length
    ? `最近 ${reports.length} 次清理`
    : '还没有清理报告。完成一次清理后会出现在这里。';

  const list = $('historyList');
  list.innerHTML = '';
  for (const report of reports) {
    const s = report.summary || {};
    const li = document.createElement('li');
    li.className = 'q-item';
    const freed = Number(report.actualFreedGB) || 0;
    li.innerHTML = `
      <div class="q-main">
        <strong>${escapeHtml(report.createdAt || report.id || '')}</strong>
        <span>隔离 ${s.quarantined || 0} · 删除 ${s.deleted || 0} · 清空 ${s.cleaned || 0} · 失败 ${s.failed || 0}</span>
        <span class="q-meta">预计 ${report.expectedFreeGB || 0} GB · 磁盘变化 ${freed >= 0 ? '+' : ''}${freed} GB · ID ${escapeHtml(report.id || '')}</span>
      </div>
      <div class="q-actions">
        <button type="button" class="btn ghost btn-sm" data-report-id="${escapeHtml(report.id)}">查看</button>
      </div>
    `;
    li.querySelector('[data-report-id]').addEventListener('click', () => {
      closeHistoryModal();
      showReportModal(report);
    });
    list.appendChild(li);
  }

  $('historyModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closeHistoryModal() {
  $('historyModal').hidden = true;
  releaseModalBody();
}

async function openSettingsModal() {
  await refreshQuarantineMeta();
  updateSettingsMeta();
  $('settingsModal').hidden = false;
  document.body.classList.add('modal-open');
}

function closeSettingsModal() {
  $('settingsModal').hidden = true;
  releaseModalBody();
}

async function exportRules() {
  const res = await fetch('/api/rules/export');
  if (!res.ok) {
    const data = await res.json().catch(() => ({}));
    throw new Error(data.error || '导出失败');
  }
  const blob = await res.blob();
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = 'disktidy-ruleset-v1.json';
  a.click();
  URL.revokeObjectURL(url);
}

async function importRulesFile(file) {
  const text = await file.text();
  const res = await fetch('/api/rules/import', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: text,
  });
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || '导入失败');
  state.hasUserRules = !!data.hasUserRules;
  state.ruleset = data.ruleset || state.ruleset;
  updateSettingsMeta();
  alert(data.message || '导入成功，请重新扫描使分类生效');
}

async function clearUserRules() {
  if (!confirm('确认清除已导入的用户规则？')) return;
  const res = await fetch('/api/rules/clear-user', { method: 'POST' });
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || '清除失败');
  state.hasUserRules = false;
  state.ruleset = data.ruleset || state.ruleset;
  updateSettingsMeta();
  alert(data.message || '已清除用户规则');
}

async function requestElevate() {
  const res = await fetch('/api/elevate', { method: 'POST' });
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || '提权失败');
  alert(data.message || '已请求管理员启动');
}

function maybeShowGuide() {
  try {
    if (localStorage.getItem(GUIDE_KEY) === '1') return;
  } catch {
    /* show anyway */
  }
  $('guideModal').hidden = false;
  document.body.classList.add('modal-open');
}

function bindUI() {
  $('refreshDrives').addEventListener('click', () => loadDrives().catch((e) => alert(e.message)));
  $('startScan').addEventListener('click', () => startScan().catch((e) => alert(e.message)));
  $('cancelScan').addEventListener('click', () => cancelScan().catch((e) => alert(e.message)));
  $('minGBPreset').addEventListener('change', syncMinGBCustomUI);
  $('askDelete').addEventListener('click', openConfirmModal);
  $('cancelDelete').addEventListener('click', closeConfirmModal);
  $('confirmDelete').addEventListener('click', onConfirmCleanClick);
  $('cancelCleanup').addEventListener('click', () => cancelCleanup().catch((e) => alert(e.message)));
  $('permanentBack').addEventListener('click', backFromPermanentModal);
  $('permanentConfirmBtn').addEventListener('click', () => {
    if (!$('permanentConfirm').checked) {
      alert('请先勾选「我已了解：此操作不可恢复」');
      return;
    }
    doDelete('permanent', true).catch((e) => alert(e.message));
  });
  $('permanentModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.permanentClose) backFromPermanentModal();
  });
  $('reportClose').addEventListener('click', closeReportModal);
  $('reportElevate').addEventListener('click', () => requestElevate().catch((e) => alert(e.message)));
  $('reportOpenQuarantine').addEventListener('click', () => {
    closeReportModal();
    openQuarantineModal().catch((e) => alert(e.message));
  });
  $('reportModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.reportClose) closeReportModal();
  });
  $('openQuarantine').addEventListener('click', () => openQuarantineModal().catch((e) => alert(e.message)));
  $('quarantineClose').addEventListener('click', closeQuarantineModal);
  $('quarantineModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.qClose) closeQuarantineModal();
  });
  $('openHistory').addEventListener('click', () => openHistoryModal().catch((e) => alert(e.message)));
  $('historyClose').addEventListener('click', closeHistoryModal);
  $('historyModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.histClose) closeHistoryModal();
  });
  $('openSettings').addEventListener('click', () => openSettingsModal().catch((e) => alert(e.message)));
  $('settingsClose').addEventListener('click', closeSettingsModal);
  $('settingsModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.settingsClose) closeSettingsModal();
  });
  $('exportRules').addEventListener('click', () => exportRules().catch((e) => alert(e.message)));
  $('importRulesFile').addEventListener('change', (e) => {
    const file = e.target.files && e.target.files[0];
    e.target.value = '';
    if (!file) return;
    importRulesFile(file).catch((err) => alert(err.message));
  });
  $('clearUserRules').addEventListener('click', () => clearUserRules().catch((e) => alert(e.message)));
  $('elevateBtn').addEventListener('click', () => requestElevate().catch((e) => alert(e.message)));
  $('guideClose').addEventListener('click', closeGuideModal);
  $('guideModal').addEventListener('click', (e) => {
    if (e.target?.dataset?.guideClose) closeGuideModal();
  });

  for (const radio of document.querySelectorAll('input[name="cleanMode"]')) {
    radio.addEventListener('change', syncCleanModeUI);
  }

  $('sortBy').addEventListener('change', () => {
    state.sortBy = $('sortBy').value;
    renderResults();
  });
  $('pathFilter').addEventListener('input', () => {
    state.pathQuery = $('pathFilter').value || '';
    renderResults();
  });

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
    if (state.cleanupBusy) {
      if (e.key === 'Escape') {
        e.preventDefault();
        if (!$('cancelCleanup').disabled) cancelCleanup().catch((err) => alert(err.message));
      }
      return;
    }
    if (e.key !== 'Escape') return;
    if (!$('permanentModal').hidden) backFromPermanentModal();
    else if (!$('guideModal').hidden) closeGuideModal();
    else if (!$('settingsModal').hidden) closeSettingsModal();
    else if (!$('historyModal').hidden) closeHistoryModal();
    else if (!$('reportModal').hidden) closeReportModal();
    else if (!$('quarantineModal').hidden) closeQuarantineModal();
    else if (!$('keepWarnModal').hidden) closeKeepWarnModal(false);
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

  const syncSelectVisible = () => {
    const visible = visibleResults();
    const allSelected = visible.length > 0 && visible.every((item) => state.selected.has(item.path));
    $('selectVisible').checked = allSelected;
  };
  // keep checkbox in sync after filter changes
  $('filters').addEventListener('click', () => setTimeout(syncSelectVisible, 0));
  $('sortBy').addEventListener('change', () => setTimeout(syncSelectVisible, 0));
  $('pathFilter').addEventListener('input', () => setTimeout(syncSelectVisible, 0));
}

bindUI();
maybeShowGuide();
refreshQuarantineMeta();
loadDrives().catch((e) => {
  $('resultHint').textContent = e.message;
});
renderResults();
