/* ==========================================================================
   MiniDB Studio v2 — Interactive Frontend Engine (Zero External Dependencies)
   ========================================================================== */
(function () {
  'use strict';

  const qs = (sel) => document.querySelector(sel);
  const qsa = (sel) => document.querySelectorAll(sel);
  const sleep = (ms) => new Promise((res) => setTimeout(res, ms));

  function esc(str) {
    return String(str)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function fmtBytes(bytes) {
    if (bytes >= 1024 * 1024) return (bytes / (1024 * 1024)).toFixed(2) + ' MB';
    if (bytes >= 1024) return (bytes / 1024).toFixed(1) + ' KB';
    return bytes + ' B';
  }

  // Global UI State
  let serverOnline = true;
  let lastResult = null;
  let sortState = { col: -1, asc: true };
  let queryHistory = [];
  let cachedTables = [];
  let diskSelectedIdx = -1;
  let diskDemoSeq = 900;
  let showServerSvg = false;
  let btAnimating = false;

  // =========================================================================
  // Toast Notifications
  // =========================================================================
  function toast(msg, kind = 'ok') {
    const c = qs('#toastContainer');
    const el = document.createElement('div');
    el.className = 'toast' + (kind === 'error' ? ' error' : kind === 'info' ? ' info' : '');
    el.textContent = msg;
    c.appendChild(el);
    setTimeout(() => {
      el.style.opacity = '0';
      el.style.transform = 'translateY(8px)';
      el.style.transition = 'all 0.25s ease';
      setTimeout(() => el.remove(), 260);
    }, 3000);
  }

  // =========================================================================
  // Theme Toggle (Dark / Light)
  // =========================================================================
  const btnTheme = qs('#btnTheme');
  function applyTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    try { localStorage.setItem('minidb_theme', t); } catch (_) {}
    qs('#themeIcon').innerHTML = t === 'light'
      ? '<path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"></path>'
      : '<circle cx="12" cy="12" r="4"></circle><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41"></path>';
  }
  const savedTheme = (() => { try { return localStorage.getItem('minidb_theme'); } catch (_) { return null; } })();
  if (savedTheme === 'light') applyTheme('light');
  btnTheme.addEventListener('click', () => {
    const cur = document.documentElement.getAttribute('data-theme') === 'light' ? 'light' : 'dark';
    applyTheme(cur === 'light' ? 'dark' : 'light');
  });

  // =========================================================================
  // Tabs
  // =========================================================================
  function switchTab(name) {
    qsa('.tab-btn').forEach((b) => b.classList.toggle('active', b.dataset.tab === name));
    qsa('.tab-panel').forEach((p) => p.classList.toggle('active', p.id === 'panel-' + name));
    if (name === 'tree') {
      if (showServerSvg) loadServerTreeSvg();
      else renderBTree();
    } else if (name === 'disk') {
      loadDiskMap();
    }
  }
  qsa('.tab-btn').forEach((b) => b.addEventListener('click', () => switchTab(b.dataset.tab)));

  // =========================================================================
  // SQL Syntax Highlighter + Synced Line Gutter
  // =========================================================================
  const SQL_KW = new Set([
    'SELECT','FROM','WHERE','INSERT','INTO','VALUES','UPDATE','SET','DELETE',
    'CREATE','TABLE','INDEX','ON','DROP','SHOW','TABLES','INDEXES','DESCRIBE',
    'DESC','EXPLAIN','ORDER','BY','ASC','DESC','LIMIT','AND','OR','BETWEEN',
    'LIKE','AS','PRIMARY','KEY','INT','INTEGER','BIGINT','DOUBLE','FLOAT',
    'TEXT','VARCHAR','NULL'
  ]);
  const SQL_FN = new Set(['COUNT','SUM','AVG','MIN','MAX']);

  function highlightSql(code) {
    let out = '';
    let i = 0;
    const n = code.length;
    while (i < n) {
      const ch = code[i];
      // Single-line comment
      if (ch === '-' && code[i + 1] === '-') {
        let j = i;
        while (j < n && code[j] !== '\n') j++;
        out += '<span class="tok-cmt">' + esc(code.slice(i, j)) + '</span>';
        i = j;
        continue;
      }
      // String literal
      if (ch === "'" || ch === '"') {
        const q = ch;
        let j = i + 1;
        while (j < n) {
          if (code[j] === q) {
            if (code[j + 1] === q) { j += 2; continue; }
            j++;
            break;
          }
          j++;
        }
        out += '<span class="tok-str">' + esc(code.slice(i, j)) + '</span>';
        i = j;
        continue;
      }
      // Number literal
      if (/[0-9]/.test(ch)) {
        let j = i;
        while (j < n && /[0-9.]/.test(code[j])) j++;
        out += '<span class="tok-num">' + esc(code.slice(i, j)) + '</span>';
        i = j;
        continue;
      }
      // Identifier / keyword / function
      if (/[A-Za-z_]/.test(ch)) {
        let j = i;
        while (j < n && /[A-Za-z0-9_]/.test(code[j])) j++;
        const word = code.slice(i, j);
        const up = word.toUpperCase();
        if (SQL_FN.has(up)) {
          out += '<span class="tok-fn">' + esc(word) + '</span>';
        } else if (SQL_KW.has(up)) {
          out += '<span class="tok-kw">' + esc(word) + '</span>';
        } else {
          out += esc(word);
        }
        i = j;
        continue;
      }
      // Operators
      if ('=<>!*'.includes(ch)) {
        out += '<span class="tok-op">' + esc(ch) + '</span>';
        i++;
        continue;
      }
      out += esc(ch);
      i++;
    }
    if (code.endsWith('\n')) out += ' ';
    return out;
  }

  const sqlInput = qs('#sqlInput');
  const sqlHighlight = qs('#sqlHighlight');
  const editorGutter = qs('#editorGutter');

  function syncEditor() {
    const val = sqlInput.value;
    sqlHighlight.innerHTML = highlightSql(val);
    const lines = Math.max(1, val.split('\n').length);
    let nums = '';
    for (let i = 1; i <= lines; i++) nums += i + (i < lines ? '\n' : '');
    editorGutter.textContent = nums;
  }

  sqlInput.addEventListener('input', syncEditor);
  sqlInput.addEventListener('scroll', () => {
    sqlHighlight.scrollTop = sqlInput.scrollTop;
    sqlHighlight.scrollLeft = sqlInput.scrollLeft;
    editorGutter.scrollTop = sqlInput.scrollTop;
  });
  sqlInput.addEventListener('keydown', (e) => {
    if ((e.ctrlKey || e.metaKey) && e.key === 'Enter') {
      e.preventDefault();
      runQuery();
    }
  });
  syncEditor();

  // Simple SQL formatter
  qs('#btnFormatSql').addEventListener('click', () => {
    let q = sqlInput.value.trim().replace(/\s+/g, ' ');
    q = q
      .replace(/\s+(FROM|WHERE|ORDER BY|LIMIT|SET|VALUES)\s+/gi, '\n$1 ')
      .replace(/\s+(AND|OR)\s+/gi, '\n  $1 ');
    sqlInput.value = q;
    syncEditor();
    toast('Formatted SQL query', 'info');
  });

  // =========================================================================
  // API Helpers & Sidebar Schema
  // =========================================================================
  async function refreshStatus() {
    try {
      const r = await fetch('/api/status');
      if (!r.ok) throw new Error('offline');
      const d = await r.json();
      serverOnline = true;
      qs('#statEngine').innerHTML = '<span class="pulse-dot"></span><span>Engine Ready</span>';
      qs('#statTables').textContent = d.tableCount + ' tables';
      qs('#statRows').textContent = d.totalRows + ' rows';
      qs('#statIndexes').textContent = d.indexCount + ' indexes';
    } catch (_) {
      serverOnline = false;
      qs('#statEngine').innerHTML = '<span style="color:var(--amber)">● Preview Mode</span>';
      qs('#statTables').textContent = 'local';
    }
  }

  async function refreshTables() {
    if (!serverOnline) {
      qs('#schemaList').innerHTML =
        '<div class="card-sub" style="font-size:0.76rem;">Start <code>./minidb --serve 8080</code> for live SQL &amp; disk inspection. The <strong>B+ Tree Playground</strong> works right now!</div>';
      return;
    }
    const r = await fetch('/api/tables');
    const d = await r.json();
    cachedTables = d.tables || [];
    const list = qs('#schemaList');
    const treeSel = qs('#treeTableSelect');
    const diskSel = qs('#diskTableSelect');
    const prevTree = treeSel.value;
    const prevDisk = diskSel.value;

    treeSel.innerHTML = '';
    diskSel.innerHTML = '';

    if (cachedTables.length === 0) {
      list.innerHTML = '<div class="card-sub" style="font-size:0.76rem;">No tables yet. Click <strong>Seed Demo</strong>!</div>';
      return;
    }

    list.innerHTML = cachedTables.map((t) => {
      const cols = t.columns.map((c) => `
        <div class="col-row">
          <span>${esc(c.name)}</span>
          <span class="col-badges">
            ${c.primaryKey ? '<span class="badge badge-pk">PK</span>' : ''}
            ${c.indexed && !c.primaryKey ? '<span class="badge badge-idx">IDX</span>' : ''}
            <span class="badge-type">${esc(c.type)}</span>
          </span>
        </div>
      `).join('');
      return `
        <div class="table-card">
          <div class="table-card-head">
            <button class="table-title-btn" onclick="window.__previewTable('${esc(t.name)}')">
              <span>${esc(t.name)}</span>
            </button>
            <span class="row-count-pill">${t.rows} rows</span>
          </div>
          <div class="col-list">${cols}</div>
          <div class="table-quick-actions">
            <button onclick="window.__previewTable('${esc(t.name)}')">SELECT</button>
            <button onclick="window.__openTreeFor('${esc(t.name)}')">TREE</button>
            <button onclick="window.__openDiskFor('${esc(t.name)}')">DISK</button>
          </div>
        </div>
      `;
    }).join('');

    cachedTables.forEach((t) => {
      const o1 = document.createElement('option');
      o1.value = t.name; o1.textContent = `${t.name} (${t.rows})`;
      treeSel.appendChild(o1);
      const o2 = document.createElement('option');
      o2.value = t.name; o2.textContent = `${t.name} (${fmtBytes(t.sizeBytes)})`;
      diskSel.appendChild(o2);
    });
    if (prevTree && cachedTables.some((t) => t.name === prevTree)) treeSel.value = prevTree;
    if (prevDisk && cachedTables.some((t) => t.name === prevDisk)) diskSel.value = prevDisk;
  }

  window.__previewTable = (name) => {
    switchTab('sql');
    sqlInput.value = `SELECT * FROM ${name} LIMIT 25;`;
    syncEditor();
    runQuery();
  };
  window.__openTreeFor = (name) => {
    qs('#treeTableSelect').value = name;
    switchTab('tree');
    syncKeysFromServer();
  };
  window.__openDiskFor = (name) => {
    qs('#diskTableSelect').value = name;
    switchTab('disk');
    loadDiskMap();
  };

  // =========================================================================
  // Query Pipeline Animation + History + Results Table
  // =========================================================================
  function resetPipeline() {
    for (let i = 1; i <= 5; i++) {
      const el = qs('#pipe' + i);
      el.className = 'pipe-step';
    }
  }

  async function animatePipeline(plan, success) {
    resetPipeline();
    const op = plan.operation || '';
    const isIdx = op.includes('INDEX');
    const isScan = op.includes('FULL');
    const elapsed = Number(plan.elapsedMs || 0).toFixed(3);

    qs('#latencyChip').textContent = elapsed + ' ms';
    qs('#pipe1 .pipe-detail').textContent = success ? 'AST validated' : 'Syntax / error';
    qs('#pipe2 .pipe-detail').textContent = isIdx ? 'B+ Tree chosen' : (isScan ? 'No index match' : op || 'Direct op');
    qs('#pipe3 .pipe-detail').textContent = isIdx ? (plan.index || 'B+ Tree') : (isScan ? 'Full scan' : 'Catalog');
    qs('#pipe4 .pipe-detail').textContent = isIdx ? 'Direct seekg()' : (plan.totalRows ? `${plan.rowsScanned} slots read` : 'Metadata');
    qs('#pipe5 .pipe-detail').textContent = `${plan.rowsReturned || 0} row(s)`;

    if (!success) {
      qs('#pipe1').classList.add('lit-red');
      qs('#scanMeterWrap').style.display = 'none';
      return;
    }

    const stages = [
      { id: 'pipe1', cls: 'lit' },
      { id: 'pipe2', cls: isIdx ? 'lit-green' : 'lit-amber' },
      { id: 'pipe3', cls: isIdx ? 'lit-green' : (isScan ? 'lit-amber' : 'lit') },
      { id: 'pipe4', cls: isIdx ? 'lit-green' : 'lit' },
      { id: 'pipe5', cls: 'lit-green' }
    ];
    for (const s of stages) {
      qs('#' + s.id).classList.add(s.cls);
      await sleep(55);
    }

    if (plan.totalRows > 0) {
      const pct = Math.min(100, (plan.rowsScanned / plan.totalRows) * 100);
      qs('#scanMeterWrap').style.display = 'flex';
      qs('#scanMeterText').textContent = `Rows scanned: ${plan.rowsScanned} / ${plan.totalRows} (${isIdx ? 'Index narrowed search!' : 'Linear scan'})`;
      qs('#scanMeterPct').textContent = pct.toFixed(1) + '%';
      const fill = qs('#scanMeterFill');
      fill.className = 'scan-meter-fill' + (isIdx ? '' : ' warn');
      fill.style.width = Math.max(2, pct) + '%';
    } else {
      qs('#scanMeterWrap').style.display = 'none';
    }
  }

  function pushHistory(sql, plan, ok) {
    queryHistory.unshift({ sql, ms: Number(plan.elapsedMs || 0).toFixed(2), op: plan.operation || '', ok });
    if (queryHistory.length > 14) queryHistory.pop();
    const list = qs('#historyList');
    list.innerHTML = queryHistory.map((h, i) => `
      <button class="history-item" data-hidx="${i}">
        <span class="history-sql">${esc(h.sql)}</span>
        <span class="history-meta">
          <span style="color:${h.ok ? 'var(--emerald)' : 'var(--rose)'}">${esc(h.op || (h.ok ? 'OK' : 'ERR'))}</span>
          <span>${h.ms} ms</span>
        </span>
      </button>
    `).join('');
    list.querySelectorAll('.history-item').forEach((btn) => {
      btn.addEventListener('click', () => {
        sqlInput.value = queryHistory[Number(btn.dataset.hidx)].sql;
        syncEditor();
        runQuery();
      });
    });
  }

  qs('#btnClearHistory').addEventListener('click', () => {
    queryHistory = [];
    qs('#historyList').innerHTML = '<div class="card-sub" style="font-size:0.74rem;">Executed queries appear here.</div>';
  });

  function renderResultTable() {
    const wrap = qs('#tableScroll');
    if (!lastResult || !lastResult.columns || lastResult.columns.length === 0) {
      wrap.style.display = 'none';
      qs('#resultFilter').style.display = 'none';
      qs('#btnExportCsv').style.display = 'none';
      qs('#btnExportJson').style.display = 'none';
      return;
    }

    const filter = qs('#resultFilter').value.trim().toLowerCase();
    let rows = lastResult.rows.slice();
    if (filter) {
      rows = rows.filter((r) => r.some((cell) => String(cell).toLowerCase().includes(filter)));
    }
    if (sortState.col >= 0) {
      const c = sortState.col;
      rows.sort((a, b) => {
        const va = a[c], vb = b[c];
        const na = Number(va), nb = Number(vb);
        const cmp = (!isNaN(na) && !isNaN(nb) && va !== '' && vb !== '')
          ? (na - nb)
          : String(va).localeCompare(String(vb));
        return sortState.asc ? cmp : -cmp;
      });
    }

    let html = '<table class="data-grid"><thead><tr>';
    lastResult.columns.forEach((col, ci) => {
      const arrow = sortState.col === ci ? (sortState.asc ? ' ▲' : ' ▼') : '';
      html += `<th data-ci="${ci}">${esc(col)}${arrow}</th>`;
    });
    html += '</tr></thead><tbody>';
    if (rows.length === 0) {
      html += `<tr><td colspan="${lastResult.columns.length}" style="text-align:center;color:var(--muted);padding:1.2rem;">(0 matching rows)</td></tr>`;
    } else {
      rows.forEach((r, ri) => {
        html += `<tr data-ri="${ri}">` + r.map((v) =>
          v === 'NULL' ? '<td class="null-cell">NULL</td>' : `<td>${esc(v)}</td>`
        ).join('') + '</tr>';
      });
    }
    html += '</tbody></table>';
    wrap.innerHTML = html;
    wrap.style.display = 'block';
    qs('#resultFilter').style.display = 'inline-block';
    qs('#btnExportCsv').style.display = 'inline-flex';
    qs('#btnExportJson').style.display = 'inline-flex';

    wrap.querySelectorAll('th').forEach((th) => {
      th.addEventListener('click', () => {
        const ci = Number(th.dataset.ci);
        if (sortState.col === ci) sortState.asc = !sortState.asc;
        else { sortState.col = ci; sortState.asc = true; }
        renderResultTable();
      });
    });

    wrap.querySelectorAll('tbody tr[data-ri]').forEach((tr) => {
      tr.addEventListener('click', () => {
        const rowArr = rows[Number(tr.dataset.ri)];
        const obj = {};
        lastResult.columns.forEach((col, idx) => { obj[col] = rowArr[idx]; });
        qs('#rowJsonPre').textContent = JSON.stringify(obj, null, 2);
        qs('#rowModal').classList.add('open');
      });
    });
  }

  qs('#resultFilter').addEventListener('input', renderResultTable);

  function downloadFile(name, content, type) {
    const blob = new Blob([content], { type });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = name;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  }

  qs('#btnExportCsv').addEventListener('click', () => {
    if (!lastResult) return;
    const escCsv = (s) => `"${String(s).replace(/"/g, '""')}"`;
    const lines = [lastResult.columns.map(escCsv).join(',')];
    lastResult.rows.forEach((r) => lines.push(r.map(escCsv).join(',')));
    downloadFile('minidb_result.csv', lines.join('\n'), 'text/csv');
    toast('Exported CSV file');
  });

  qs('#btnExportJson').addEventListener('click', () => {
    if (!lastResult) return;
    const out = lastResult.rows.map((r) => {
      const o = {};
      lastResult.columns.forEach((c, i) => { o[c] = r[i]; });
      return o;
    });
    downloadFile('minidb_result.json', JSON.stringify(out, null, 2), 'application/json');
    toast('Exported JSON file');
  });

  async function runQuery(overrideSql) {
    const sql = (overrideSql !== undefined ? overrideSql : sqlInput.value).trim();
    if (!sql) return;
    if (!serverOnline) {
      toast('Start ./minidb --serve 8080 to execute live SQL', 'info');
      return;
    }

    qs('#errorBox').style.display = 'none';
    qs('#planSummary').textContent = 'Running query on C++ engine...';
    sortState = { col: -1, asc: true };

    try {
      const r = await fetch('/api/query', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sql })
      });
      const d = await r.json();
      lastResult = d;
      pushHistory(sql, d.plan || {}, d.success);
      await animatePipeline(d.plan || {}, d.success);

      if (!d.success) {
        qs('#planSummary').textContent = 'Query failed.';
        qs('#errorBox').textContent = 'ERROR: ' + d.message;
        qs('#errorBox').style.display = 'block';
        qs('#tableScroll').style.display = 'none';
        qs('#resultTitle').textContent = 'Query Error';
        qs('#resultMeta').textContent = d.message;
        toast(d.message, 'error');
        return;
      }

      qs('#planSummary').textContent = d.message;
      qs('#resultTitle').textContent = `Query Output (${d.rows.length} row${d.rows.length === 1 ? '' : 's'})`;
      qs('#resultMeta').textContent = d.columns.length
        ? 'Click column headers to sort · Click any row to inspect JSON.'
        : d.message;
      renderResultTable();
      refreshStatus();
      refreshTables();
    } catch (e) {
      toast('Connection error: ' + e.message, 'error');
    }
  }

  qs('#btnRun').addEventListener('click', () => runQuery());
  qs('#btnExplain').addEventListener('click', () => {
    const q = sqlInput.value.trim();
    if (!q.toUpperCase().startsWith('EXPLAIN')) {
      sqlInput.value = 'EXPLAIN ' + q;
      syncEditor();
    }
    runQuery();
  });
  qsa('.preset-pill').forEach((btn) => {
    btn.addEventListener('click', () => {
      sqlInput.value = btn.dataset.sql;
      syncEditor();
      runQuery();
    });
  });
  qs('#btnSeed').addEventListener('click', async () => {
    if (!serverOnline) return toast('Server offline — start ./minidb --serve 8080', 'info');
    await fetch('/api/seed', { method: 'POST' });
    await refreshStatus();
    await refreshTables();
    toast('Demo tables seeded!');
    runQuery('SELECT * FROM students ORDER BY cgpa DESC LIMIT 10;');
  });

  // =========================================================================
  // Interactive B+ Tree Playground (Order 4 — Dramatic Live Splits!)
  // =========================================================================
  let nextNid = 1;
  class VisualBPlusTree {
    constructor(order = 4) {
      this.order = order;
      this.maxKeys = order - 1;
      this.reset();
    }
    reset() {
      nextNid = 1;
      this.root = { id: nextNid++, isLeaf: true, keys: [], children: [], next: null };
      this.keyCount = 0;
    }
    allNodes() {
      const levels = [];
      let cur = [this.root];
      while (cur.length) {
        levels.push(cur);
        const nxt = [];
        for (const node of cur) {
          if (!node.isLeaf) nxt.push(...node.children);
        }
        cur = nxt;
      }
      return levels;
    }
    stats() {
      const levels = this.allNodes();
      let nodeCount = 0;
      levels.forEach((l) => nodeCount += l.length);
      return { order: this.order, height: levels.length, nodes: nodeCount, keys: this.keyCount };
    }
    insert(key) {
      const trace = [];
      const splitNodes = [];
      const inserted = this._insertRec(this.root, key, trace, splitNodes);
      if (!inserted.ok) return { ok: false, trace, splitNodes };
      if (inserted.split) {
        const newRoot = {
          id: nextNid++,
          isLeaf: false,
          keys: [inserted.promoted],
          children: [this.root, inserted.newNode],
          next: null
        };
        this.root = newRoot;
        splitNodes.push(newRoot.id, inserted.newNode.id);
        trace.push({
          type: 'split',
          text: `Root overflow! Created NEW ROOT [${inserted.promoted}] — tree height grew to ${this.stats().height}!`
        });
      }
      return { ok: true, trace, splitNodes };
    }
    _insertRec(node, key, trace, splitNodes) {
      if (node.isLeaf) {
        trace.push({ nodeId: node.id, type: 'visit', text: `Reached leaf [${node.keys.join('|') || 'empty'}]` });
        if (node.keys.includes(key)) {
          trace.push({ nodeId: node.id, type: 'warn', text: `Key ${key} already exists (UNIQUE primary key rejected).` });
          return { ok: false, split: false };
        }
        let idx = 0;
        while (idx < node.keys.length && node.keys[idx] < key) idx++;
        node.keys.splice(idx, 0, key);
        this.keyCount++;
        trace.push({ nodeId: node.id, type: 'hit', text: `Inserted ${key} into leaf -> [${node.keys.join('|')}]` });

        if (node.keys.length > this.maxKeys) {
          const mid = Math.floor(node.keys.length / 2);
          const right = { id: nextNid++, isLeaf: true, keys: node.keys.splice(mid), children: [], next: node.next };
          node.next = right;
          splitNodes.push(node.id, right.id);
          trace.push({
            nodeId: node.id,
            type: 'split',
            text: `LEAF SPLIT (${this.maxKeys + 1} > ${this.maxKeys})! Split into [${node.keys.join('|')}] -> [${right.keys.join('|')}], promote ${right.keys[0]}`
          });
          return { ok: true, split: true, promoted: right.keys[0], newNode: right };
        }
        return { ok: true, split: false };
      }

      let ci = 0;
      while (ci < node.keys.length && key >= node.keys[ci]) ci++;
      const reason = ci === 0
        ? `${key} < ${node.keys[0]} → go left`
        : (ci === node.keys.length
            ? `${key} >= ${node.keys[ci - 1]} → go right`
            : `${node.keys[ci - 1]} <= ${key} < ${node.keys[ci]} → go middle`);
      trace.push({ nodeId: node.id, edgeTo: node.children[ci].id, type: 'visit', text: `Internal [${node.keys.join('|')}]: ${reason}` });

      const res = this._insertRec(node.children[ci], key, trace, splitNodes);
      if (!res.ok) return res;

      if (res.split) {
        node.keys.splice(ci, 0, res.promoted);
        node.children.splice(ci + 1, 0, res.newNode);
        if (node.keys.length > this.maxKeys) {
          const mid = Math.floor(node.keys.length / 2);
          const promoted = node.keys[mid];
          const rightKeys = node.keys.splice(mid + 1);
          node.keys.pop(); // remove promoted
          const rightChildren = node.children.splice(mid + 1);
          const right = { id: nextNid++, isLeaf: false, keys: rightKeys, children: rightChildren, next: null };
          splitNodes.push(node.id, right.id);
          trace.push({
            nodeId: node.id,
            type: 'split',
            text: `INTERNAL SPLIT! Promoted separator ${promoted} upward.`
          });
          return { ok: true, split: true, promoted, newNode: right };
        }
      }
      return { ok: true, split: false };
    }
    searchTrace(key) {
      const steps = [];
      let cur = this.root;
      while (cur && !cur.isLeaf) {
        let ci = 0;
        while (ci < cur.keys.length && key >= cur.keys[ci]) ci++;
        const next = cur.children[ci];
        steps.push({
          nodeId: cur.id,
          edgeTo: next.id,
          type: 'visit',
          text: `Compare ${key} against [${cur.keys.join('|')}] → follow child #${ci + 1}`
        });
        cur = next;
      }
      const found = cur.keys.includes(key);
      steps.push({
        nodeId: cur.id,
        type: found ? 'found' : 'notfound',
        text: found
          ? `FOUND ${key} inside leaf [${cur.keys.join('|')}] in ${steps.length + 1} hop(s) (vs ${this.keyCount} rows in Full Scan)!`
          : `NOT FOUND: ${key} is not in leaf [${cur.keys.join('|')}].`
      });
      return { found, steps };
    }
    rangeTrace(lo, hi) {
      const steps = [];
      let cur = this.root;
      while (cur && !cur.isLeaf) {
        let ci = 0;
        while (ci < cur.keys.length && lo >= cur.keys[ci]) ci++;
        const next = cur.children[ci];
        steps.push({
          nodeId: cur.id,
          edgeTo: next.id,
          type: 'visit',
          text: `Seek start key ${lo} in [${cur.keys.join('|')}] → descend to child #${ci + 1}`
        });
        cur = next;
      }
      const matched = [];
      while (cur) {
        const hits = cur.keys.filter((k) => k >= lo && k <= hi);
        matched.push(...hits);
        const hasMore = cur.next && cur.keys[cur.keys.length - 1] <= hi;
        steps.push({
          nodeId: cur.id,
          leafArrowTo: hasMore ? cur.next.id : null,
          type: hits.length ? 'found' : 'visit',
          text: hits.length
            ? `Leaf [${cur.keys.join('|')}] → collected [${hits.join(', ')}]${hasMore ? ' → jump via next pointer' : ''}`
            : `Leaf [${cur.keys.join('|')}] → passed range upper bound ${hi}`
        });
        if (!hasMore) break;
        cur = cur.next;
      }
      return { matched, steps };
    }
  }

  const bt = new VisualBPlusTree(4);
  const DEFAULT_DEMO_KEYS = [101, 107, 112, 119, 123, 128, 136, 141, 149, 153, 162, 171, 180, 189];
  DEFAULT_DEMO_KEYS.forEach((k) => bt.insert(k));

  function appendBtLog(stepLabel, text, cls = '') {
    const log = qs('#btLog');
    const row = document.createElement('div');
    row.className = 'bt-log-line';
    row.innerHTML = `<span class="bt-log-step">${esc(stepLabel)}</span><span class="${cls}">${esc(text)}</span>`;
    log.appendChild(row);
    log.scrollTop = log.scrollHeight;
  }

  function clearBtLog() {
    qs('#btLog').innerHTML = '';
  }

  function updateBtStats(hops) {
    const s = bt.stats();
    qs('#btStatOrder').textContent = s.order;
    qs('#btStatHeight').textContent = s.height;
    qs('#btStatNodes').textContent = s.nodes;
    qs('#btStatKeys').textContent = s.keys;
    if (hops !== undefined) qs('#btStatHops').textContent = hops;
  }

  function renderBTree(highlightMap = {}, litEdges = [], litLeafArrows = []) {
    updateBtStats();
    const levels = bt.allNodes();
    const svgW = Math.max(900, levels[levels.length - 1].length * 116 + 80);
    const levelH = 88;
    const nodeH = 38;
    const topPad = 36;
    const svgH = topPad + levels.length * levelH + 16;

    const coords = new Map();
    levels.forEach((nodes, lv) => {
      const n = nodes.length;
      const gap = 14;
      const boxW = Math.max(68, Math.min(128, Math.floor((svgW - 88 - gap * (n - 1)) / Math.max(1, n))));
      const totalW = n * boxW + (n - 1) * gap;
      const startX = Math.floor((svgW - totalW) / 2);
      const y = topPad + lv * levelH;
      nodes.forEach((node, idx) => {
        coords.set(node.id, { x: startX + idx * (boxW + gap), y, w: boxW, h: nodeH, node, lv });
      });
    });

    let svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${svgW} ${svgH}" class="bt-svg">`;
    svg += `<defs>
      <marker id="btLeafArrow" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
        <path d="M 0 1 L 10 5 L 0 9 z" fill="#34d399"/>
      </marker>
    </defs>`;

    // Parent -> child edges
    levels.forEach((nodes) => {
      nodes.forEach((p) => {
        if (p.isLeaf) return;
        const pc = coords.get(p.id);
        p.children.forEach((c) => {
          const cc = coords.get(c.id);
          const isLit = litEdges.some((e) => e[0] === p.id && e[1] === c.id);
          svg += `<line class="bt-edge ${isLit ? 'lit' : ''}" x1="${pc.x + pc.w / 2}" y1="${pc.y + pc.h}" x2="${cc.x + cc.w / 2}" y2="${cc.y}" stroke="#475569" stroke-width="1.6" opacity="0.8"/>`;
        });
      });
    });

    // Sibling leaf pointers
    const leaves = levels[levels.length - 1];
    for (let i = 0; i < leaves.length - 1; i++) {
      const a = coords.get(leaves[i].id);
      const b = coords.get(leaves[i + 1].id);
      const isLit = litLeafArrows.some((e) => e[0] === leaves[i].id && e[1] === leaves[i + 1].id);
      const y = a.y + a.h / 2;
      svg += `<line class="bt-edge ${isLit ? 'leaf-lit' : ''}" x1="${a.x + a.w + 1}" y1="${y}" x2="${b.x - 3}" y2="${y}" stroke="#34d399" stroke-width="1.6" stroke-dasharray="4,3" marker-end="url(#btLeafArrow)"/>`;
    }

    // Level labels
    levels.forEach((nodes, lv) => {
      const isRoot = lv === 0;
      const isLeaf = nodes[0].isLeaf;
      const y = topPad + lv * levelH + 23;
      svg += `<text x="12" y="${y}" fill="#64748b" font-family="system-ui,sans-serif" font-size="10" font-weight="700">${isRoot ? 'ROOT' : isLeaf ? 'LEAF' : 'INT'}</text>`;
    });

    // Nodes
    levels.forEach((nodes, lv) => {
      const isRoot = lv === 0;
      nodes.forEach((node) => {
        const c = coords.get(node.id);
        const state = highlightMap[node.id] || '';
        const fill = isRoot ? '#1e3a5f' : (node.isLeaf ? '#0f2e2b' : '#1e293b');
        const stroke = isRoot ? '#38bdf8' : (node.isLeaf ? '#34d399' : '#64748b');
        const label = node.keys.length ? node.keys.join(' | ') : 'empty';
        svg += `<g class="bt-node ${state}" data-nid="${node.id}">
          <rect x="${c.x}" y="${c.y}" width="${c.w}" height="${c.h}" rx="8" fill="${fill}" stroke="${stroke}" stroke-width="1.6"/>
          <text x="${c.x + c.w / 2}" y="${c.y + 23}" text-anchor="middle" fill="#f1f5f9" font-family="Consolas,monospace" font-size="11.5" font-weight="600">${esc(label)}</text>
        </g>`;
      });
    });

    svg += '</svg>';
    qs('#btStage').innerHTML = svg;
  }

  async function animateBtSearch() {
    if (btAnimating) return;
    const key = parseInt(qs('#btKeyInput').value, 10);
    if (isNaN(key)) return toast('Enter a valid integer key', 'error');
    showServerSvg = false;
    qs('#btnTreeModeToggle').textContent = 'C++ SVG Snapshot';
    btAnimating = true;
    clearBtLog();
    const delay = Number(qs('#btSpeed').value);
    const { steps } = bt.searchTrace(key);
    const hmap = {};
    const edges = [];

    renderBTree(hmap, edges);
    for (let i = 0; i < steps.length; i++) {
      const s = steps[i];
      if (i > 0 && hmap[steps[i - 1].nodeId] === 'visiting') {
        hmap[steps[i - 1].nodeId] = '';
      }
      hmap[s.nodeId] = s.type === 'visit' ? 'visiting' : s.type;
      if (s.edgeTo) edges.push([s.nodeId, s.edgeTo]);
      renderBTree(hmap, edges);
      appendBtLog(`STEP ${i + 1}`, s.text, s.type === 'found' ? 'bt-log-hit' : s.type === 'notfound' ? 'bt-log-warn' : '');
      await sleep(delay);
    }
    updateBtStats(steps.length);
    btAnimating = false;
  }

  async function animateBtInsert(overrideKey) {
    if (btAnimating) return;
    const key = overrideKey !== undefined ? overrideKey : parseInt(qs('#btKeyInput').value, 10);
    if (isNaN(key)) return toast('Enter a valid integer key', 'error');
    showServerSvg = false;
    qs('#btnTreeModeToggle').textContent = 'C++ SVG Snapshot';
    btAnimating = true;
    clearBtLog();
    const delay = Number(qs('#btSpeed').value);

    // First animate descending path on current tree
    const pre = bt.searchTrace(key);
    const hmap = {};
    const edges = [];
    for (let i = 0; i < pre.steps.length - 1; i++) {
      const s = pre.steps[i];
      hmap[s.nodeId] = 'visiting';
      if (s.edgeTo) edges.push([s.nodeId, s.edgeTo]);
      renderBTree(hmap, edges);
      appendBtLog(`SEEK ${i + 1}`, s.text);
      await sleep(delay * 0.75);
    }

    // Perform real insert
    const res = bt.insert(key);
    if (!res.ok) {
      toast(`Duplicate key ${key} rejected (PK unique)`, 'error');
      appendBtLog('REJECT', `Key ${key} already exists in B+ Tree.`, 'bt-log-warn');
      btAnimating = false;
      return;
    }

    const postMap = {};
    res.splitNodes.forEach((id) => { postMap[id] = 'split'; });
    renderBTree(postMap);
    res.trace.forEach((t, idx) => {
      const cls = t.type === 'split' ? 'bt-log-split' : t.type === 'hit' ? 'bt-log-hit' : '';
      appendBtLog(t.type === 'split' ? 'SPLIT!' : `STEP ${idx + 1}`, t.text, cls);
    });
    updateBtStats(pre.steps.length);
    if (res.splitNodes.length) {
      toast(`Inserted ${key} — triggered B+ Tree node split!`, 'info');
    } else {
      toast(`Inserted ${key} into B+ Tree`);
    }
    btAnimating = false;
  }

  async function animateBtRange() {
    if (btAnimating) return;
    const lo = parseInt(qs('#btRangeMin').value, 10);
    const hi = parseInt(qs('#btRangeMax').value, 10);
    if (isNaN(lo) || isNaN(hi) || lo > hi) return toast('Enter valid Min <= Max range', 'error');
    showServerSvg = false;
    qs('#btnTreeModeToggle').textContent = 'C++ SVG Snapshot';
    btAnimating = true;
    clearBtLog();
    const delay = Number(qs('#btSpeed').value);

    const { matched, steps } = bt.rangeTrace(lo, hi);
    const hmap = {};
    const edges = [];
    const leafArrows = [];
    for (let i = 0; i < steps.length; i++) {
      const s = steps[i];
      hmap[s.nodeId] = s.type === 'found' ? 'found' : 'visiting';
      if (s.edgeTo) edges.push([s.nodeId, s.edgeTo]);
      if (s.leafArrowTo) leafArrows.push([s.nodeId, s.leafArrowTo]);
      renderBTree(hmap, edges, leafArrows);
      appendBtLog(`STEP ${i + 1}`, s.text, s.type === 'found' ? 'bt-log-hit' : '');
      await sleep(delay);
    }
    appendBtLog('DONE', `Range [${lo}..${hi}] returned ${matched.length} key(s): [${matched.join(', ')}]`, 'bt-log-hit');
    updateBtStats(steps.length);
    btAnimating = false;
  }

  async function syncKeysFromServer() {
    if (!serverOnline) {
      toast('Server offline — using 14 built-in demo keys', 'info');
      return renderBTree();
    }
    const table = qs('#treeTableSelect').value;
    if (!table) return;
    const r = await fetch('/api/tree?table=' + encodeURIComponent(table));
    const d = await r.json();
    if (!d.success) return toast(d.message, 'error');
    bt.reset();
    const keys = (d.keys || []).slice(0, 26);
    keys.forEach((k) => bt.insert(k));
    clearBtLog();
    appendBtLog('SYNC', `Loaded ${keys.length} live primary keys from '${d.table}.${d.column}' (engine index order=${d.realStats.order}, height=${d.realStats.height}).`, 'bt-log-hit');
    renderBTree();
  }

  async function loadServerTreeSvg() {
    if (!serverOnline) return toast('Server offline — start ./minidb --serve 8080', 'info');
    const table = qs('#treeTableSelect').value;
    if (!table) return;
    const r = await fetch('/api/tree?table=' + encodeURIComponent(table));
    const d = await r.json();
    if (!d.success) return toast(d.message, 'error');
    qs('#btStage').innerHTML = d.svg;
    qs('#btStatOrder').textContent = d.realStats.order;
    qs('#btStatHeight').textContent = d.realStats.height;
    qs('#btStatNodes').textContent = d.realStats.nodes;
    qs('#btStatKeys').textContent = d.realStats.keys;
    clearBtLog();
    appendBtLog('SVG', `Showing exact C++ engine-rendered SVG for ${d.indexName}.`, 'bt-log-hit');
  }

  qs('#btnBtSearch').addEventListener('click', animateBtSearch);
  qs('#btnBtInsert').addEventListener('click', () => animateBtInsert());
  qs('#btnBtRange').addEventListener('click', animateBtRange);
  qs('#btnBtRandom').addEventListener('click', () => {
    const k = Math.floor(Math.random() * 200) + 1;
    qs('#btKeyInput').value = k;
    animateBtInsert(k);
  });
  qs('#btnBtDemo').addEventListener('click', () => {
    showServerSvg = false;
    qs('#btnTreeModeToggle').textContent = 'C++ SVG Snapshot';
    bt.reset();
    DEFAULT_DEMO_KEYS.forEach((k) => bt.insert(k));
    clearBtLog();
    appendBtLog('RESET', 'Reloaded 14 demo keys into Order-4 B+ Tree.');
    renderBTree();
  });
  qs('#btnTreeLoad').addEventListener('click', syncKeysFromServer);
  qs('#btnTreeModeToggle').addEventListener('click', () => {
    showServerSvg = !showServerSvg;
    qs('#btnTreeModeToggle').textContent = showServerSvg ? 'Interactive Mode' : 'C++ SVG Snapshot';
    if (showServerSvg) loadServerTreeSvg();
    else renderBTree();
  });

  // =========================================================================
  // Live Binary .mdb Disk Storage Map
  // =========================================================================
  async function loadDiskMap() {
    if (!serverOnline) return;
    const table = qs('#diskTableSelect').value;
    if (!table) return;
    const r = await fetch('/api/disk?table=' + encodeURIComponent(table));
    const d = await r.json();
    if (!d.success) return toast(d.message, 'error');

    qs('#diskPathSub').textContent = `Live byte layout of ${d.filePath} (${d.magic} v${d.version})`;
    qs('#diskSize').textContent = fmtBytes(d.fileSizeBytes);
    qs('#diskHeader').textContent = d.headerBytes + ' B';
    qs('#diskActive').textContent = d.activeSlots;
    qs('#diskTombstones').textContent = d.tombstoneSlots;
    qs('#diskWasted').textContent = fmtBytes(d.wastedBytes);

    const map = qs('#diskMap');
    let html = `
      <div class="disk-block header" data-kind="header">
        <div class="blk-top"><span>@0</span><span>${d.headerBytes}B</span></div>
        <div class="blk-bot">MNDB HEADER</div>
      </div>
    `;
    d.slots.forEach((s, i) => {
      const cls = s.alive ? 'active' : 'tombstone';
      html += `
        <div class="disk-block ${cls} ${diskSelectedIdx === i ? 'selected' : ''}" data-sidx="${i}">
          <div class="blk-top"><span>@${s.offset}</span><span>${s.payloadLen}/${s.slotCapacity}B</span></div>
          <div class="blk-bot">${s.alive ? 'ROW #' + s.rowId : 'DEAD #' + s.rowId}</div>
        </div>
      `;
    });
    map.innerHTML = html;

    const showInsp = (blockData) => {
      qs('#diskInspector').innerHTML = blockData.map(([k, v]) =>
        `<div class="insp-field"><span>${esc(k)}</span>${esc(v)}</div>`
      ).join('');
    };

    map.querySelector('.disk-block.header').addEventListener('click', () => {
      map.querySelectorAll('.disk-block').forEach((b) => b.classList.remove('selected'));
      map.querySelector('.disk-block.header').classList.add('selected');
      showInsp([
        ['Block Type', 'Header ("MNDB" Magic)'],
        ['Byte Offset', '0 .. ' + (d.headerBytes - 1)],
        ['Format Version', 'v' + d.version],
        ['Contains', 'Table name, column schema, PK/index flags, next_row_id']
      ]);
    });

    map.querySelectorAll('.disk-block[data-sidx]').forEach((el) => {
      el.addEventListener('click', () => {
        diskSelectedIdx = Number(el.dataset.sidx);
        const s = d.slots[diskSelectedIdx];
        map.querySelectorAll('.disk-block').forEach((b) => b.classList.remove('selected'));
        el.classList.add('selected');
        showInsp([
          ['Slot Status', s.alive ? 'ACTIVE (alive = 1)' : 'TOMBSTONE (alive = 0)'],
          ['Exact File Offset', s.offset + ' bytes'],
          ['Row ID', '#' + s.rowId],
          ['Payload / Capacity', `${s.payloadLen}B / ${s.slotCapacity}B (+17B header)`],
          ['Decoded Preview', s.preview]
        ]);
      });
    });
  }

  async function diskMutate(action) {
    if (!serverOnline) return toast('Server offline — start ./minidb --serve 8080', 'info');
    const table = qs('#diskTableSelect').value || 'students';
    if (table !== 'students' && action !== 'delete') {
      toast('Tip: switch to students table for quick live demos!', 'info');
    }
    if (action === 'insert') {
      diskDemoSeq++;
      const res = await fetch('/api/query', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          sql: `INSERT INTO students (id, name, dept, year, cgpa) VALUES (${diskDemoSeq}, 'Demo Student', 'CSE', 3, 9.25);`
        })
      }).then((r) => r.json());
      toast(res.success ? `Appended new row #${diskDemoSeq} at EOF` : res.message, res.success ? 'ok' : 'error');
    } else if (action === 'grow') {
      const targetId = diskDemoSeq;
      const res = await fetch('/api/query', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          sql: `UPDATE students SET name = 'Relocated Very Long Student Name Demo!' WHERE id = ${targetId};`
        })
      }).then((r) => r.json());
      toast(res.affectedRows ? 'Old slot tombstoned & new slot appended at EOF!' : 'Click "+ Insert Row" first to create a row to grow', 'info');
    } else if (action === 'delete') {
      const targetId = diskDemoSeq;
      const res = await fetch('/api/query', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sql: `DELETE FROM students WHERE id = ${targetId};` })
      }).then((r) => r.json());
      if (res.affectedRows) {
        diskDemoSeq--;
        toast(`Marked row ${targetId} as tombstone (alive=0) on disk!`);
      } else {
        toast('Click "+ Insert Row" first to demo deleting a row', 'info');
      }
    }
    await refreshStatus();
    await refreshTables();
    await loadDiskMap();
  }

  qs('#diskTableSelect').addEventListener('change', () => { diskSelectedIdx = -1; loadDiskMap(); });
  qs('#btnDiskRefresh').addEventListener('click', loadDiskMap);
  qs('#btnDiskInsert').addEventListener('click', () => diskMutate('insert'));
  qs('#btnDiskGrow').addEventListener('click', () => diskMutate('grow'));
  qs('#btnDiskDelete').addEventListener('click', () => diskMutate('delete'));

  // =========================================================================
  // Animated Benchmark Race + SVG Charts
  // =========================================================================
  function buildSvgBarChart(title, scanLabel, scanMs, idxLabel, idxMs, speedup, subNote) {
    const maxV = Math.max(scanMs, idxMs, 0.1);
    const w1 = Math.max(6, (scanMs / maxV) * 320);
    const w2 = Math.max(6, (idxMs / maxV) * 320);
    return `
      <div class="chart-card">
        <h3>${esc(title)}</h3>
        <svg viewBox="0 0 460 112" width="100%" style="display:block">
          <defs>
            <linearGradient id="gScan" x1="0" x2="1" y1="0" y2="0"><stop offset="0%" stop-color="#f97316"/><stop offset="100%" stop-color="#fb7185"/></linearGradient>
            <linearGradient id="gIdx" x1="0" x2="1" y1="0" y2="0"><stop offset="0%" stop-color="#06b6d4"/><stop offset="100%" stop-color="#34d399"/></linearGradient>
          </defs>
          <text x="0" y="20" fill="#94a3b8" font-family="Consolas,monospace" font-size="11">${esc(scanLabel)}</text>
          <rect x="0" y="28" width="320" height="18" rx="9" fill="rgba(148,163,184,0.12)"/>
          <rect x="0" y="28" width="${w1.toFixed(1)}" height="18" rx="9" fill="url(#gScan)"/>
          <text x="330" y="42" fill="#e2e8f0" font-family="Consolas,monospace" font-size="12" font-weight="700">${scanMs.toFixed(2)} ms</text>

          <text x="0" y="72" fill="#94a3b8" font-family="Consolas,monospace" font-size="11">${esc(idxLabel)}</text>
          <rect x="0" y="80" width="320" height="18" rx="9" fill="rgba(148,163,184,0.12)"/>
          <rect x="0" y="80" width="${w2.toFixed(1)}" height="18" rx="9" fill="url(#gIdx)"/>
          <text x="330" y="94" fill="#34d399" font-family="Consolas,monospace" font-size="12" font-weight="700">${idxMs.toFixed(2)} ms</text>
        </svg>
        <div class="speedup-badge">&#9889; ${speedup.toFixed(1)}x faster &middot; ${esc(subNote)}</div>
      </div>
    `;
  }

  qs('#btnRunBench').addEventListener('click', async () => {
    if (!serverOnline) return toast('Start ./minidb --serve 8080 to run live C++ benchmark', 'info');
    const rows = qs('#benchRows').value;
    const btn = qs('#btnRunBench');
    btn.disabled = true;
    qs('#benchStatus').innerHTML = `Inserting &amp; benchmarking <strong>${Number(rows).toLocaleString()}</strong> real disk-backed rows in C++...`;
    qs('#raceScanFill').style.transition = 'none';
    qs('#raceIdxFill').style.transition = 'none';
    qs('#raceScanFill').style.width = '0%';
    qs('#raceIdxFill').style.width = '0%';
    qs('#raceScanFill').textContent = '';
    qs('#raceIdxFill').textContent = '';

    try {
      const r = await fetch('/api/benchmark?rows=' + encodeURIComponent(rows));
      const b = await r.json();
      const rowsPerSec = Math.round((b.rowCount / Math.max(b.insertMs, 1)) * 1000);

      qs('#bkLookup').textContent = b.lookupSpeedup.toFixed(1) + 'x';
      qs('#bkRange').textContent = b.rangeSpeedup.toFixed(1) + 'x';
      qs('#bkInsert').textContent = (rowsPerSec / 1000).toFixed(1) + 'K/s';
      qs('#bkHeight').textContent = b.btreeHeight;
      qs('#raceScanTime').textContent = b.fullScanLookupMs.toFixed(2) + ' ms';
      qs('#raceIdxTime').textContent = b.btreeLookupMs.toFixed(2) + ' ms';
      qs('#benchStatus').innerHTML = `Inserted <strong>${b.rowCount.toLocaleString()}</strong> rows in <strong>${b.insertMs.toFixed(1)} ms</strong> (${b.btreeNodes} B+ Tree nodes, height ${b.btreeHeight}). Racing ${b.lookupQueries} random lookups...`;

      // Animate visual race proportional to real C++ timings
      const scanAnimMs = 2600;
      const idxAnimMs = Math.max(110, Math.round(scanAnimMs * (b.btreeLookupMs / Math.max(b.fullScanLookupMs, 0.1))));
      requestAnimationFrame(() => {
        qs('#raceIdxFill').style.transition = `width ${idxAnimMs}ms cubic-bezier(0.16, 1, 0.3, 1)`;
        qs('#raceScanFill').style.transition = `width ${scanAnimMs}ms linear`;
        qs('#raceIdxFill').style.width = '100%';
        qs('#raceIdxFill').textContent = 'FINISHED!';
        qs('#raceScanFill').style.width = '100%';
        setTimeout(() => { qs('#raceScanFill').textContent = 'done'; }, scanAnimMs);
      });

      const charts = qs('#benchCharts');
      charts.style.display = 'grid';
      charts.innerHTML =
        buildSvgBarChart(
          `${b.lookupQueries} Random Point Lookups (WHERE id = ?)`,
          'Full Table Scan O(N)', b.fullScanLookupMs,
          'B+ Tree Seek O(log N)', b.btreeLookupMs,
          b.lookupSpeedup, 'direct seekg()'
        ) +
        buildSvgBarChart(
          `${b.rangeQueries} Range Scans (100-row window)`,
          'Full Table Scan O(N)', b.fullScanRangeMs,
          'B+ Tree Leaf Scan O(log N + K)', b.btreeRangeMs,
          b.rangeSpeedup, 'leaf next ptrs'
        );

      toast(`Benchmark complete: ${b.lookupSpeedup.toFixed(1)}x faster lookups!`);
    } finally {
      btn.disabled = false;
    }
  });

  // =========================================================================
  // Command Palette (Ctrl+K) & Row Inspector Modal
  // =========================================================================
  const COMMANDS = [
    { label: 'Run: Top Students by CGPA', cat: 'SQL', run: () => { switchTab('sql'); sqlInput.value = 'SELECT * FROM students ORDER BY cgpa DESC LIMIT 10;'; syncEditor(); runQuery(); } },
    { label: 'Run: Primary Key Index Seek (id = 141)', cat: 'SQL', run: () => { switchTab('sql'); sqlInput.value = 'EXPLAIN SELECT * FROM students WHERE id = 141;'; syncEditor(); runQuery(); } },
    { label: 'Run: Range Scan (BETWEEN 115 AND 165)', cat: 'SQL', run: () => { switchTab('sql'); sqlInput.value = 'SELECT * FROM students WHERE id BETWEEN 115 AND 165;'; syncEditor(); runQuery(); } },
    { label: 'Run: SHOW INDEXES', cat: 'SQL', run: () => { switchTab('sql'); sqlInput.value = 'SHOW INDEXES;'; syncEditor(); runQuery(); } },
    { label: 'Open B+ Tree Playground', cat: 'TAB', run: () => switchTab('tree') },
    { label: 'Animate Search Key 141', cat: 'B+TREE', run: () => { switchTab('tree'); qs('#btKeyInput').value = 141; animateBtSearch(); } },
    { label: 'Open Live Disk Storage (.mdb) Map', cat: 'TAB', run: () => switchTab('disk') },
    { label: 'Open Benchmark Race', cat: 'TAB', run: () => switchTab('bench') },
    { label: 'Toggle Light / Dark Theme', cat: 'UI', run: () => btnTheme.click() }
  ];

  const cmdModal = qs('#cmdModal');
  const cmdInput = qs('#cmdInput');
  const cmdList = qs('#cmdList');

  function renderCmdList(filter = '') {
    const f = filter.trim().toLowerCase();
    const hits = COMMANDS.filter((c) => c.label.toLowerCase().includes(f) || c.cat.toLowerCase().includes(f));
    cmdList.innerHTML = hits.map((c, i) => `
      <button class="palette-item" data-cidx="${i}">
        <span>${esc(c.label)}</span>
        <span class="palette-cat">${esc(c.cat)}</span>
      </button>
    `).join('');
    cmdList.querySelectorAll('.palette-item').forEach((btn, idx) => {
      btn.addEventListener('click', () => {
        cmdModal.classList.remove('open');
        hits[idx].run();
      });
    });
  }

  function openCmdPalette() {
    cmdInput.value = '';
    renderCmdList('');
    cmdModal.classList.add('open');
    setTimeout(() => cmdInput.focus(), 40);
  }

  qs('#btnCmdPalette').addEventListener('click', openCmdPalette);
  cmdInput.addEventListener('input', () => renderCmdList(cmdInput.value));
  cmdModal.addEventListener('click', (e) => { if (e.target === cmdModal) cmdModal.classList.remove('open'); });
  qs('#rowModal').addEventListener('click', (e) => { if (e.target === qs('#rowModal')) qs('#rowModal').classList.remove('open'); });
  qs('#btnCloseRowModal').addEventListener('click', () => qs('#rowModal').classList.remove('open'));
  qs('#btnCopyRowJson').addEventListener('click', () => {
    navigator.clipboard?.writeText(qs('#rowJsonPre').textContent);
    toast('Copied row JSON to clipboard');
  });

  document.addEventListener('keydown', (e) => {
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k') {
      e.preventDefault();
      openCmdPalette();
    } else if (e.key === 'Escape') {
      cmdModal.classList.remove('open');
      qs('#rowModal').classList.remove('open');
    }
  });

  // =========================================================================
  // Boot
  // =========================================================================
  (async function init() {
    renderBTree();
    await refreshStatus();
    await refreshTables();
    if (serverOnline) {
      runQuery();
    }
  })();
})();
