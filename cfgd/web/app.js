/* cfgd web panel - generic profile-driven UI (no external dependencies) */
(function () {
  'use strict';

  const $ = (id) => document.getElementById(id);

  /* ---------- API token (auto from ?token= for the embedded window, else prompt/localStorage) ---------- */
  const TOKEN_KEY = 'cfgd_token';
  let API_TOKEN = '';
  (function initToken() {
    try {
      const u = new URL(location.href);
      const qt = u.searchParams.get('token');
      if (qt) {
        API_TOKEN = qt;
        try { localStorage.setItem(TOKEN_KEY, qt); } catch (e) { /* ignore */ }
        u.searchParams.delete('token');
        history.replaceState(null, '', u.pathname + u.search + u.hash);
      } else {
        API_TOKEN = localStorage.getItem(TOKEN_KEY) || '';
      }
    } catch (e) { /* ignore */ }
  })();

  /* ---------- HID usage / action helpers ---------- */
  const USAGE = {};
  (function buildUsage() {
    const letters = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ';
    for (let i = 0; i < 26; i++) USAGE[0x04 + i] = letters[i];
    const digits = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '0'];
    for (let i = 0; i < 10; i++) USAGE[0x1E + i] = digits[i];
    Object.assign(USAGE, {
      0x28: 'Enter', 0x29: 'Esc', 0x2A: 'Backspace', 0x2B: 'Tab', 0x2C: 'Space',
      0x2D: '-', 0x2E: '=', 0x2F: '[', 0x30: ']', 0x31: '\\', 0x33: ';', 0x34: "'",
      0x35: '`', 0x36: ',', 0x37: '.', 0x38: '/', 0x39: 'CapsLock',
      0x3A: 'F1', 0x3B: 'F2', 0x3C: 'F3', 0x3D: 'F4', 0x3E: 'F5', 0x3F: 'F6',
      0x40: 'F7', 0x41: 'F8', 0x42: 'F9', 0x43: 'F10', 0x44: 'F11', 0x45: 'F12',
      0x46: 'PrintScreen', 0x47: 'ScrollLock', 0x48: 'Pause', 0x49: 'Insert',
      0x4A: 'Home', 0x4B: 'PgUp', 0x4C: 'Delete', 0x4D: 'End', 0x4E: 'PgDn',
      0x4F: 'Right', 0x50: 'Left', 0x51: 'Down', 0x52: 'Up', 0x65: 'Menu',
      0x66: 'Power', 0x6F: 'Brightness+', 0x70: 'Brightness-', 0x81: 'Power', 0x82: 'Sleep', 0x83: 'Wake', 0xE2: 'Mute',
      0xB5: 'NextTrack', 0xB6: 'PrevTrack', 0xCD: 'Play/Pause', 0xE9: 'Volume+', 0xEA: 'Volume-'
    });
    for (let i = 0; i < 12; i++) USAGE[0x68 + i] = 'F' + (13 + i);
  })();
  const MODBITS = [[0x01, 'LCtrl'], [0x02, 'LShift'], [0x04, 'LAlt'], [0x08, 'LGUI'],
                   [0x10, 'RCtrl'], [0x20, 'RShift'], [0x40, 'RAlt'], [0x80, 'RGUI']];
  /* Consumer Page (0x0C) usages, grouped for the media-key picker */
  const MEDIA_GROUPS = [
    ['Воспроизведение', [
      [0xCD, 'Play/Pause (воспроизведение/пауза)'],
      [0xB0, 'Play (воспроизведение)'],
      [0xB1, 'Pause (пауза)'],
      [0xB7, 'Stop (стоп)'],
      [0xB5, 'Next Track (следующий трек)'],
      [0xB6, 'Previous Track (предыдущий трек)'],
      [0xB3, 'Fast Forward (вперёд)'],
      [0xB4, 'Rewind (назад)'],
      [0xB2, 'Record (запись)'],
      [0xB8, 'Eject (извлечь)'],
      [0xB9, 'Random Play (случайный порядок)'],
      [0xBC, 'Repeat (повтор)'],
    ]],
    ['Громкость и звук', [
      [0xE9, 'Volume Up (громкость +)'],
      [0xEA, 'Volume Down (громкость −)'],
      [0xE2, 'Mute (выключить звук)'],
      [0xE5, 'Bass Up (басы +)'],
      [0xE6, 'Bass Down (басы −)'],
      [0xE7, 'Treble Up (высокие +)'],
      [0xE8, 'Treble Down (высокие −)'],
      [0xE3, 'Bass Boost (усиление басов)'],
      [0xE4, 'Loudness (громкость/тонкомпенсация)'],
    ]],
    ['Яркость и подсветка', [
      [0x6F, 'Brightness Up (яркость +)'],
      [0x70, 'Brightness Down (яркость −)'],
      [0x72, 'Backlight Toggle (подсветка вкл/выкл)'],
      [0x74, 'Backlight Up (подсветка +)'],
      [0x75, 'Backlight Down (подсветка −)'],
    ]],
    ['Браузер и приложения', [
      [0x221, 'Browser Search (поиск)'],
      [0x223, 'Browser Home (домашняя страница)'],
      [0x224, 'Browser Back (назад)'],
      [0x225, 'Browser Forward (вперёд)'],
      [0x226, 'Browser Stop (остановить)'],
      [0x227, 'Browser Refresh (обновить)'],
      [0x228, 'Browser Bookmarks (закладки)'],
      [0x192, 'Launch Browser (браузер)'],
      [0x18E, 'Launch Calculator (калькулятор)'],
      [0x186, 'Launch Email (почта)'],
      [0x19C, 'Launch Run (выполнить)'],
      [0x196, 'Launch Explorer / файлы'],
      [0x1A6, 'Launch Desktop (рабочий стол)'],
      [0x19B, 'Launch Control Panel (панель управления)'],
    ]],
    ['Питание и система', [
      [0x30, 'Power (питание)'],
      [0x31, 'Reset (сброс)'],
      [0x32, 'Sleep (сон)'],
      [0x40, 'Menu (меню)'],
      [0x41, 'Menu Pick (выбор)'],
      [0x42, 'Menu Up (вверх)'],
      [0x43, 'Menu Down (вниз)'],
      [0x44, 'Menu Left (влево)'],
      [0x45, 'Menu Right (вправо)'],
      [0x46, 'Menu Escape (выход)'],
    ]],
  ];
  const CONSUMER_NAMES = {};
  MEDIA_GROUPS.forEach(([, items]) => items.forEach(([code, name]) => {
    CONSUMER_NAMES[code] = name.split(' (')[0];
  }));
  const KEYCFG_DEFAULTS = { act: 416, rel: 149, range: 1850, curve: 0, mode: 0, rt_down: 30, rt_up: 30, dz_top: 0, dz_bottom: 0,
                            adv_type: 0, adv_partner: 255, adv_mode: 0, adv_hold: [0, 0], adv_time: 200,
                            adv_dks_thr: [10, 20, 30, 35], adv_dks_actions: [[0, 0], [0, 0], [0, 0], [0, 0]],
                            adv_tap2: [0, 0], adv_tap3: [0, 0] };

  function usageName(u) {
    return USAGE[u] || ('0x' + u.toString(16).toUpperCase().padStart(2, '0'));
  }
  function consumerName(u) {
    return CONSUMER_NAMES[u] || ('0x' + u.toString(16).toUpperCase().padStart(4, '0'));
  }
  function hex4(u) { return '0x' + Number(u).toString(16).toUpperCase().padStart(4, '0'); }
  function modNames(mask) {
    return MODBITS.filter((m) => mask & m[0]).map((m) => m[1]);
  }
  function actionLabel(a) {
    const t = a[0], x = a[1], y = a[2];
    if (t === 0x10) {
      if (x === 0 && y === 0) return '—';
      if (y === 0) return modNames(x).join('+') || '—';
      const ms = modNames(x).map((n) => n.replace(/^[LR]/, ''));
      return (ms.length ? ms.join('+') + '+' : '') + usageName(y);
    }
    if (t === 0x30) {
      const u = x | (y << 8);
      return 'Медиа: ' + consumerName(u);
    }
    if (t === 0x40) {
      const u = x | (y << 8);
      return 'Система: ' + usageName(u);
    }
    if (t === 0xF0) {
      if (x === 0xFF) return 'Fn → слой ' + (y + 1);
      return 'Fn-код 0x' + x.toString(16).toUpperCase().padStart(2, '0');
    }
    if (t === 0x60) {
      const nm = (typeof kmacSlotName === 'function') ? kmacSlotName(x) : '';
      const mn = y === 1 ? 'вкл/выкл' : (y === 2 ? '1 раз' : 'удерж.');
      return 'Макрос ' + x + (nm ? ' «' + nm + '»' : '') + ' · ' + mn;
    }
    if (t === 0x70) {
      const nm = (typeof profileSlotName === 'function') ? profileSlotName(x) : '';
      return 'Профиль ' + x + (nm ? ' «' + nm + '»' : '');
    }
    if (t === 0 && x === 0 && y === 0) return '—';
    return '0x' + t.toString(16).toUpperCase().padStart(2, '0') + ':' + x + ':' + y;
  }
  /* physical scan index i -> stock keymap index (ADC2/high-half keys lag by one slot) */
  function k2m(i) { return (i & 1) ? (i + 78) % 80 : i; }

  /* ---------- app state ---------- */
  const app = {
    profile: null, status: null, keys: 80, layers: 4,
    keymap: {},          /* layer -> actions[80] indexed by stock keymap index */
    keycfg: [],          /* indexed by scan index */
    depths: new Array(80).fill(0), values: new Array(80).fill(0),
    calibrated: false, scans: 0, mode: 0, keysInfoAt: 0, scansRate: 0,
    lt: null, ltColors: [], ltSelKey: -1, ltPending: null, ltSaveTimer: null, ltPollAt: 0,
    comboCapture: false, comboHeld: new Set(), comboMods: 0, comboUsage: 0, comboMedia: 0, comboType: 0x10,
    fullcal: { active: false, done: 0, keys: [] },
    scripts: [], scParams: [], scCurrent: '', scriptsTimer: null, scRunning: false,
    mouse: null, mbtnKey: {}, mouseKeyCapture: -1,
    macros: {}, macroEditBtn: 3, macroEdit: null, macroKeyCapture: false, combo: null,
    profiles: null,
    axes: [],
    combos: [], comboSlot: 0, comboEdit: null,
    kmacRecording: false, kmacRecLast: 0, kmacRecMod: 0, kmacRecMap: {},
    kmac: null, kmacSlot: 0, kmacSlots: [], kmacCaps: { slots: 8, max_steps: 32, name_len: 16 },
    selKey: -1, selLayer: 0, selMapKey: -1,
    editor: { type: 0x10, mods: 0, usage: 0, media: 0xCD, fnLayer: 1, macroSlot: 0, macroMode: 0, profileSlot: 0 },
    captureArmed: false, pollTimer: null, keysTimer: null, activePage: 'overview',
    statusTimer: null,
  };

  function toast(msg, isErr) {
    const t = $('toast');
    t.textContent = msg;
    t.className = 'toast' + (isErr ? ' err' : '');
    t.hidden = false;
    clearTimeout(toast._t);
    toast._t = setTimeout(() => { t.hidden = true; }, 3200);
  }

  async function api(path, opts) {
    const doFetch = async (tok) => {
      const o = Object.assign({}, opts || {});
      o.headers = Object.assign({}, (opts && opts.headers) || {}, tok ? { 'X-CFGD-Token': tok } : {});
      return fetch(path, o);
    };
    try {
      let res = await doFetch(API_TOKEN);
      if (res.status === 401) {
        const entered = window.prompt('Требуется токен доступа cfgd.\nОн лежит в файле token.txt рядом с cfgd.exe:', '');
        if (entered && entered.trim()) {
          API_TOKEN = entered.trim();
          try { localStorage.setItem(TOKEN_KEY, API_TOKEN); } catch (e) { /* ignore */ }
          res = await doFetch(API_TOKEN);
        }
      }
      let data = null;
      try { data = await res.json(); } catch (e) { data = { ok: false, error: 'HTTP ' + res.status }; }
      if (!res.ok && data && data.ok === undefined) data.ok = false;
      if (!res.ok && data && !data.error) data.error = 'HTTP ' + res.status;
      return data;
    } catch (e) {
      return { ok: false, error: 'сервер недоступен: ' + e.message };
    }
  }
  function post(path, body) {
    return api(path, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body || {}),
    });
  }

  function cleanHex(s) { return (s || '').replace(/(0x|[\s:,_-])/gi, ''); }
  function hexToBytes(hex) {
    const h = cleanHex(hex);
    if (h.length % 2 || /[^0-9a-f]/i.test(h)) return null;
    const out = [];
    for (let i = 0; i < h.length; i += 2) out.push(parseInt(h.substr(i, 2), 16));
    return out;
  }
  function bytesToHex(arr) { return arr.map((b) => b.toString(16).padStart(2, '0')).join(' '); }
  function parseAddr(s) {
    const t = String(s || '').trim();
    if (/^0x[0-9a-f]+$/i.test(t)) return parseInt(t, 16) >>> 0;
    if (/^[0-9]+$/.test(t)) return parseInt(t, 10) >>> 0;
    return null;
  }
  function hex32(n) { return '0x' + (n >>> 0).toString(16).padStart(8, '0'); }
  function dumpHex(base, bytes) {
    let out = '';
    for (let off = 0; off < bytes.length; off += 16) {
      const chunk = bytes.slice(off, off + 16);
      const hex = chunk.map((b) => b.toString(16).padStart(2, '0')).join(' ').padEnd(47, ' ');
      const asc = chunk.map((b) => (b >= 32 && b < 127 ? String.fromCharCode(b) : '.')).join('');
      out += hex32(base + off) + '  ' + hex + '  ' + asc + '\n';
    }
    return out || '(пусто)';
  }

  /* ---------- status ---------- */
  function stateClass(st) { return ['custom', 'upgrader', 'stock', 'disconnected'].includes(st) ? st : 'unknown'; }
  const STATE_TEXT = {
    custom: 'Подключено (наша прошивка)', upgrader: 'Режим загрузчика (Upgrader)',
    stock: 'Стоковая прошивка', disconnected: 'Устройство не найдено',
  };
  function renderStatus() {
    const s = app.status; if (!s) return;
    const d = s.device || {};
    const st = d.state || 'disconnected';
    const badge = $('state-badge');
    badge.textContent = STATE_TEXT[st] || st;
    badge.className = 'badge badge-' + stateClass(st);
    $('ov-profile').textContent = (s.profile && s.profile.name) || '—';
    $('ov-state').textContent = STATE_TEXT[st] || st;
    const pf = app.profile || {}; const tr = pf.transport || {};
    $('ov-usb').textContent = d.connected
      ? `${tr.vid || '?'}:${tr.pid || '?'} — ${d.product || pf.name || ''}`
      : (st === 'upgrader' ? 'Upgrader' : (st === 'stock' ? 'Стоковая прошивка' : `не найдено (${tr.vid || '?'}:${tr.pid || '?'})`));
    $('ov-info').textContent = d.info_ok ? d.info : '—';
    const bf = $('ov-bf');
    if (d.has_bootflag && d.bootflag !== null && d.bootflag !== undefined) {
      bf.textContent = d.bootflag === 0 ? 'bf=0 — прошивка подтверждена' : 'bf=1 — trial-флаг установлен (сброс → Upgrader)';
    } else bf.textContent = '—';
    const isCustom = st === 'custom';
    ['btn-ping', 'btn-reboot', 'btn-enterboot', 'btn-read', 'btn-raw', 'usb-poll-apply'].forEach((id) => {
      const el = $(id); if (el) el.disabled = !isCustom;
    });
  }
  async function refreshStatus() {
    const s = await api('/api/status');
    if (s && s.ok) {
      app.status = s; renderStatus(); $('server-ver').textContent = s.server || '';
    } else {
      const badge = $('state-badge'); badge.textContent = 'сервер недоступен'; badge.className = 'badge badge-disconnected';
    }
  }

  /* ---------- tabs ---------- */
  function setupPages(profile) {
    const pages = (profile.ui && Array.isArray(profile.ui.pages) && profile.ui.pages.length) ? profile.ui.pages : ['overview', 'console'];
    const titles = { overview: 'Обзор', keys: 'Клавиши', axes: 'Оси', keymap: 'Раскладка', profiles: 'Профили', combos: 'Комбо', macros: 'Макросы', lighting: 'Подсветка', mouse: 'Мышь', scripts: 'Lua-скрипты', console: 'Консоль' };
    const tabs = $('tabs'); tabs.innerHTML = '';
    let first = null;
    pages.forEach((id) => {
      if (!$('page-' + id)) return;
      const b = document.createElement('button');
      b.textContent = titles[id] || id; b.dataset.page = id;
      b.addEventListener('click', () => selectPage(id));
      tabs.appendChild(b);
      if (!first) first = id;
    });
    /* allow direct links like /#keys or /#keymap (survives page refresh) */
    const want = (location.hash || '').replace(/^#/, '');
    if (want && pages.indexOf(want) >= 0 && $('page-' + want)) selectPage(want);
    else if (first) selectPage(first);
  }
  function selectPage(id) {
    app.activePage = id;
    if (history.replaceState) history.replaceState(null, '', '#' + id);
    document.body.classList.toggle('wide-layout', id === 'keys' || id === 'keymap' || id === 'combos' || id === 'macros' || id === 'lighting');
    document.querySelectorAll('.page').forEach((p) => { p.hidden = p.id !== 'page-' + id; });
    document.querySelectorAll('#tabs button').forEach((b) => b.classList.toggle('active', b.dataset.page === id));
    if (id === 'overview') { loadUsbPoll(); }
    if (id === 'keys') { loadKeysPage(); startKeysPolling(); }
    if (id === 'axes') { loadAxesPage(); startKeysPolling(); }
    if (id === 'keymap') { loadKeymapPage(); startKeysPolling(); }
    if (id === 'profiles') { loadProfilesPage(); }
    if (id === 'combos') { loadCombosPage(); }
    if (id === 'macros') { loadMacrosPage(); }
    if (id === 'lighting') { loadLightingPage(); startKeysPolling(); }
    if (id === 'mouse') { loadMousePage(false); }
    if (id === 'scripts') { loadScriptsPage(); }
    if (id !== 'scripts') stopScriptsPolling();
    if (id !== 'keys' && id !== 'keymap' && id !== 'lighting' && id !== 'axes') { stopKeysPolling(); }
  }

  /* ---------- keys page ---------- */
  async function ensureLayer(layer) {
    if (app.keymap[layer]) return app.keymap[layer];
    const r = await api('/api/keymap?layer=' + layer);
    if (r && r.ok) { app.keymap[layer] = r.actions; return r.actions; }
    return null;
  }
  function keyName(i) {
    const map0 = app.keymap[0];
    if (!map0) return 'K' + i;
    return actionLabel(map0[k2m(i)]);
  }

  /* Build a physical keyboard layout (profile.ui.layout: rows of 16u) inside container.
   * cb(i, label, item) returns the inner HTML of the key button, or null to skip. */
  function fallbackLayout() {
    /* if the profile has no physical layout (old server/profile), show a plain 10x8 grid */
    const rows = [];
    for (let r = 0; r < 8; r++) {
      const row = [];
      for (let c = 0; c < 10; c++) row.push({ i: r * 10 + c, label: keyName(r * 10 + c), w: 1 });
      rows.push(row);
    }
    return rows;
  }
  function buildKbLayout(container, idPrefix, cb, onKeyClick) {
    container.innerHTML = '';
    const box = document.createElement('div'); box.className = 'kb-box';
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || fallbackLayout();
    layout.forEach((row) => {
      const r = document.createElement('div'); r.className = 'kb-row';
      row.forEach((item) => {
        if (item.gap) {
          const g = document.createElement('div'); g.className = 'kb-gap';
          g.style.gridColumn = 'span ' + Math.round(item.gap * 4);
          r.appendChild(g); return;
        }
        const inner = cb(item.i, item.label, item);
        if (inner === null) return;
        const c = document.createElement('button');
        c.className = 'kcard kb-key'; c.id = idPrefix + item.i; c.type = 'button';
        c.style.gridColumn = 'span ' + Math.round((item.w || 1) * 4);
        c.dataset.w = item.w || 1;
        c.innerHTML = inner;
        c.addEventListener('click', () => onKeyClick(item.i));
        r.appendChild(c);
      });
      box.appendChild(r);
    });
    container.appendChild(box);
  }

  function layoutLabel(i) {
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || null;
    let label = null;
    if (layout) layout.forEach((row) => row.forEach((it) => { if (it.i === i) label = it.label; }));
    return label || '';
  }
  function buildKeysGrid() {
    buildKbLayout($('keys-grid'), 'kcard-', (i, label) =>
      `<span class="kmeta" id="kmeta-${i}">#${i}</span>` +
      `<span class="kval" id="kval-${i}">0</span>` +
      `<span class="kname">${label}</span>` +
      `<span class="kact" id="kact-${i}"></span>` +
      `<div class="bar"><div class="bar-fill" id="kbar-${i}"></div></div>`,
      selectKey);
    updateKeysCards();
  }
  /* show current layer-0 action and RT mode badge on every key of the live layout */
  function updateKeysCards() {
    const map0 = app.keymap[0];
    for (let i = 0; i < 80; i++) {
      const card = $('kcard-' + i);
      if (!card) continue;
      const phys = layoutLabel(i) || 'K' + i;
      if (map0) {
        const act = actionLabel(map0[k2m(i)]);
        const el = $('kact-' + i);
        if (el) { el.textContent = act; el.classList.toggle('remap', act !== phys); }
      }
      const c = app.keycfg[i];
      const mode = c ? (c.mode || 0) : 0;
      const meta = $('kmeta-' + i);
      const fc = app.fullcal && app.fullcal.active && app.fullcal.keys && app.fullcal.keys[i];
      const atype = c ? (c.adv_type || 0) : 0;
      const abadge = atype === 1 ? 'TGL' : (atype === 2 ? 'MT' : (atype === 3 ? 'SOCD' :
        (atype === 4 ? 'DKS' : (atype === 5 ? 'AS' : (atype === 6 ? 'OS' : (atype === 7 ? 'TD' : (atype === 8 ? 'RS' : (atype === 9 ? 'LT' : ''))))))));
      if (meta) {
        meta.innerHTML = '#' + i + (mode === 1 ? '<span class="rtbadge">RT</span>' :
          (mode === 2 ? '<span class="rtbadge">RT∞</span>' : '')) +
          (abadge ? '<span class="advbadge">' + abadge + '</span>' : '') +
          (fc ? '<span class="calbadge">✓</span>' : '');
      }
      card.classList.toggle('cal-done', !!fc);
      card.title = `${phys} (#${i})` + (map0 ? ` → ${actionLabel(map0[k2m(i)])}` : '') +
        (c && c.curve ? ` · кривая: ${curveName(c.curve)}` : '') +
        (mode ? ` · ${mode === 1 ? 'Rapid Trigger' : 'непрерывный RT'} ${(c.rt_down / 100).toFixed(2)}/${(c.rt_up / 100).toFixed(2)} мм` : '');
    }
  }
  const CURVE_PRESETS = [
    { id: 0, name: 'Линейная', desc: 'Пропорционально ходу: 50% хода = 50% эффективной глубины.' },
    { id: 1, name: 'Мягкая', desc: 'Быстрый рост в начале: порог достигается раньше, нажимать легче.' },
    { id: 2, name: 'Жёсткая', desc: 'Медленный рост в начале: для порога нужно продавить глубже.' },
    { id: 3, name: 'S-кривая', desc: 'Плавный старт и финиш, быстрый рост в середине хода.' },
  ];
  function curveName(c) { return (CURVE_PRESETS[c] || CURVE_PRESETS[0]).name; }
  function curveEffective(d, curve) {
    const x = Math.max(0, Math.min(1600, d));
    if (curve === 1) return 1600 - (1600 - x) * (1600 - x) / 1600;
    if (curve === 2) return x * x / 1600;
    if (curve === 3) { const t = x / 1600; return (3 * t * t - 2 * t * t * t) * 1600; }
    return x;
  }
  function drawCurvePreview() {
    const cv = $('ke-curve-canvas'); if (!cv || !cv.getContext) return;
    const curve = Math.max(0, Math.min(3, Number(($('ke-curve') || {}).value) || 0));
    const ctx = cv.getContext('2d'), W = cv.width, H = cv.height;
    const padL = 30, padR = 10, padT = 10, padB = 22;
    const gw = W - padL - padR, gh = H - padT - padB;
    const X = (d) => padL + d / 1600 * gw;
    const Y = (v) => padT + gh - v / 1600 * gh;
    ctx.clearRect(0, 0, W, H);
    ctx.lineWidth = 1; ctx.strokeStyle = '#2a2f3a';
    for (let k = 0; k <= 4; k++) {
      const gx = padL + gw * k / 4, gy = padT + gh * k / 4;
      ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, padT + gh); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + gw, gy); ctx.stroke();
    }
    ctx.strokeStyle = '#8b93a3'; ctx.lineWidth = 1; ctx.setLineDash([4, 4]);
    ctx.beginPath(); ctx.moveTo(X(0), Y(0)); ctx.lineTo(X(1600), Y(1600)); ctx.stroke();
    ctx.setLineDash([]);
    ctx.strokeStyle = '#4f8cff'; ctx.lineWidth = 2.5;
    ctx.beginPath();
    for (let i = 0; i <= 64; i++) {
      const d = i * 1600 / 64, v = curveEffective(d, curve);
      if (i === 0) ctx.moveTo(X(d), Y(v)); else ctx.lineTo(X(d), Y(v));
    }
    ctx.stroke();
    ctx.fillStyle = '#8b93a3'; ctx.font = '10px sans-serif';
    ctx.fillText('ход', W / 2 - 10, H - 5);
    ctx.save(); ctx.translate(10, H / 2 + 20); ctx.rotate(-Math.PI / 2); ctx.fillText('эфф. глубина', 0, 0); ctx.restore();
    ctx.fillText('0', padL - 8, padT + gh + 11);
    ctx.fillText('1600', padL - 4, padT - 2);
    const desc = $('ke-curve-desc');
    if (desc) desc.textContent = (CURVE_PRESETS[curve] || CURVE_PRESETS[0]).desc;
  }

  function fillKeUsageSelect(sel) {
    if (!sel || sel.options.length) return;
    sel.innerHTML = '<option value="0">0 (пусто / только модификаторы)</option>';
    Object.keys(USAGE).map(Number).sort((a, b) => a - b).forEach((u) => {
      if (u < 0x04 || u > 0x73) return;
      const o = document.createElement('option'); o.value = String(u);
      o.textContent = `${usageName(u)} (0x${u.toString(16)})`;
      sel.appendChild(o);
    });
  }
  function setupAdvUi() {
    const ps = $('ke-adv-partner');
    if (ps && !ps.options.length) {
      const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || [];
      layout.forEach((row) => row.forEach((it) => {
        if (it.gap || it.i === undefined) return;
        const o = document.createElement('option');
        o.value = String(it.i); o.textContent = `${it.label} (#${it.i})`;
        ps.appendChild(o);
      }));
    }
    ['ke-adv-hold-usage', 'ke-adv-tap2-usage', 'ke-adv-tap3-usage'].forEach((id) => fillKeUsageSelect($(id)));
    const mb = $('ke-adv-hold-mods');
    if (mb && !mb.children.length) {
      MODBITS.forEach(([bit, name]) => {
        const l = document.createElement('label');
        const cb = document.createElement('input'); cb.type = 'checkbox'; cb.value = bit; cb.id = 'ke-adv-mod-' + bit;
        l.appendChild(cb); l.appendChild(document.createTextNode(' ' + name));
        mb.appendChild(l);
      });
    }
    ['ke-adv-tap2', 'ke-adv-tap3'].forEach((prefix) => {
      const box = $(prefix + '-mods'); if (!box || box.children.length) return;
      MODBITS.forEach(([bit, name]) => {
        const l = document.createElement('label');
        const cb = document.createElement('input'); cb.type = 'checkbox'; cb.value = bit; cb.id = prefix + '-mod-' + bit;
        l.appendChild(cb); l.appendChild(document.createTextNode(' ' + name));
        box.appendChild(l);
      });
    });
    const rows = $('ke-adv-dks-rows');
    if (rows && !rows.children.length) {
      for (let s = 0; s < 4; s++) {
        const row = document.createElement('div'); row.className = 'ke-dks-row';
        const num = document.createElement('span'); num.className = 'ke-dks-num'; num.textContent = 'Ступень ' + (s + 1);
        row.appendChild(num);
        const thrLabel = document.createElement('label'); thrLabel.appendChild(document.createTextNode('Порог, мм '));
        const thr = document.createElement('input'); thr.type = 'number'; thr.id = 'ke-dks-thr-' + s;
        thr.min = '0'; thr.max = '4'; thr.step = '0.1'; thr.value = '0';
        thrLabel.appendChild(thr); row.appendChild(thrLabel);
        const usLabel = document.createElement('label'); usLabel.appendChild(document.createTextNode('Клавиша '));
        const us = document.createElement('select'); us.id = 'ke-dks-usage-' + s;
        fillKeUsageSelect(us);
        usLabel.appendChild(us); row.appendChild(usLabel);
        const mods = document.createElement('div'); mods.className = 'mods';
        MODBITS.forEach(([bit, name]) => {
          const l = document.createElement('label');
          const cb = document.createElement('input'); cb.type = 'checkbox'; cb.value = bit; cb.id = 'ke-dks-mod-' + s + '-' + bit;
          l.appendChild(cb); l.appendChild(document.createTextNode(' ' + name));
          mods.appendChild(l);
        });
        row.appendChild(mods);
        rows.appendChild(row);
      }
    }
  }
  function updateAdvUi() {
    const t = Number($('ke-adv-type').value) || 0;
    const showHold = (t === 2 || t === 7);
    const showTime = (t === 2 || t === 5 || t === 7);
    $('ke-adv-hold').hidden = !showHold;
    $('ke-adv-time-wrap').hidden = !showTime;
    if ($('ke-adv-time-label')) $('ke-adv-time-label').textContent = t === 7 ? 'Порог удержания и окно между тапами, мс' : 'Порог удержания, мс';
    $('ke-adv-pair-wrap').hidden = !(t === 3 || t === 8 || t === 9);
    $('ke-adv-modtap').hidden = t !== 2;
    $('ke-adv-socd').hidden = t !== 3;
    $('ke-adv-dks').hidden = t !== 4;
    $('ke-adv-autoshift').hidden = t !== 5;
    $('ke-adv-oneshot').hidden = t !== 6;
    $('ke-adv-tapdance').hidden = t !== 7;
    $('ke-adv-rs').hidden = t !== 8;
    $('ke-adv-lt').hidden = t !== 9;
  }
  async function loadKeysPage() {
    await ensureLayer(0);
    setupAdvUi();
    if (!$('keys-grid').children.length) buildKeysGrid();
    const r = await api('/api/keys/config');
    if (r && r.ok) {
      app.keycfg = r.keys;
      updateKeysCards();
      if (app.selKey >= 0) fillKeyEditor(app.selKey);
    } else if (r) toast('Настройки клавиш: ' + (r.error || 'ошибка'), true);
    await refreshFullCal();
    await pollKeysOnce();
  }

  function fullcalUi() {
    const fc = app.fullcal || { active: false, done: 0, keys: [] };
    const banner = $('fullcal-banner');
    if (banner) banner.hidden = !fc.active;
    if (fc.active) {
      if ($('fullcal-progress')) $('fullcal-progress').textContent = `${fc.done || 0} / 80`;
      if ($('fullcal-bar')) $('fullcal-bar').style.width = Math.min(100, ((fc.done || 0) / 80) * 100) + '%';
    }
    updateKeysCards();
  }
  async function refreshFullCal() {
    const fc = await api('/api/keys/fullcal');
    if (fc && fc.ok) {
      app.fullcal = { active: !!fc.active, done: fc.done || 0, keys: fc.keys || [] };
      fullcalUi();
    }
  }
  async function startFullCal() {
    if (app.comboCapture) cancelComboCapture(true);
    const r = await post('/api/keys/fullcal/start', {});
    if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет ответа'), true); return; }
    app.fullcal = { active: true, done: 0, keys: [] };
    app.captureArmed = false; if ($('km-capture-hint')) $('km-capture-hint').hidden = true;
    fullcalUi();
    toast('Калибровка полного хода запущена: нажмите каждую клавишу до упора и отпустите по 2 раза');
  }
  async function finishFullCal() {
    const r = await post('/api/keys/fullcal/finish', {});
    if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет ответа'), true); return; }
    app.fullcal = { active: false, done: 0, keys: [] };
    if ($('fullcal-banner')) $('fullcal-banner').hidden = true;
    toast(`Калибровка полного хода сохранена: ${r.calibrated} клавиш`);
    await loadKeysPage();
  }

  function precisionModes() {
    return (app.profile && app.profile.ui && app.profile.ui.precision_modes) || [
      { id: 0, name: 'Точный (raw)', desc: 'без фильтра и мёртвой зоны' },
      { id: 1, name: 'Баланс', desc: 'EMA 1/2 + мёртвая зона 5' },
      { id: 2, name: 'Тихий', desc: 'EMA 1/4 + мёртвая зона 8' },
    ];
  }
  function buildModeButtons() {
    const box = $('mode-btns'); if (!box) return;
    const modes = precisionModes();
    box.innerHTML = '';
    modes.forEach((m) => {
      const b = document.createElement('button');
      b.className = 'small' + (m.id === app.mode ? ' active' : '');
      b.textContent = m.name; b.dataset.mode = m.id;
      b.addEventListener('click', () => setPrecisionMode(m.id));
      box.appendChild(b);
    });
    renderModeDesc();
  }
  function renderModeDesc() {
    const el = $('mode-desc'); if (!el) return;
    const m = precisionModes().find((x) => x.id === app.mode);
    el.textContent = m ? (m.desc || '') : '';
    document.querySelectorAll('#mode-btns button').forEach((b) => {
      b.classList.toggle('active', Number(b.dataset.mode) === app.mode);
    });
  }
  async function setPrecisionMode(mode) {
    const r = await post('/api/keys/mode', { mode });
    if (r.ok) { app.mode = mode; toast('Режим точности: ' + (precisionModes().find((x) => x.id === mode) || {}).name + ' — сохранено'); }
    else toast('Ошибка: ' + r.error, true);
    renderModeDesc();
  }

  function setMmPair(nId, rId, v) {
    const vv = Math.max(0, Math.min(255, Math.round(Number(v) || 0)));
    $(rId).value = vv;
    $(nId).value = (vv / 100).toFixed(2);
  }
  function getMmValue(nId, rId, min, max) {
    let v = Math.round((Number($(nId).value) || 0) * 100);
    if (!isFinite(v)) v = Number($(rId).value) || 0;
    return Math.max(min, Math.min(max, v));
  }
  function fillKeyEditor(i) {
    const c = app.keycfg[i] || KEYCFG_DEFAULTS;
    $('ke-empty').hidden = true; $('ke-body').hidden = false;
    $('ke-title').textContent = keyTitle(i);
    $('ke-act-n').value = c.act; $('ke-act-r').value = Math.min(1600, c.act);
    $('ke-rel-n').value = c.rel; $('ke-rel-r').value = Math.min(1600, c.rel);
    $('ke-range-n').value = c.range; $('ke-range-r').value = Math.min(4000, c.range);
    $('ke-curve').value = String(c.curve || 0);
    drawCurvePreview();
    $('ke-mode').value = String(c.mode || 0);
    setMmPair('ke-rt-down-n', 'ke-rt-down-r', c.rt_down != null ? c.rt_down : 30);
    setMmPair('ke-rt-up-n', 'ke-rt-up-r', c.rt_up != null ? c.rt_up : 30);
    setMmPair('ke-dz-top-n', 'ke-dz-top-r', c.dz_top || 0);
    setMmPair('ke-dz-bot-n', 'ke-dz-bot-r', c.dz_bottom || 0);
    setupAdvUi();
    $('ke-adv-type').value = String(c.adv_type || 0);
    const partner = (c.adv_partner != null && c.adv_partner < 80) ? c.adv_partner : (Number($('ke-adv-partner').value) || 0);
    $('ke-adv-partner').value = String(partner);
    $('ke-adv-mode').value = String(c.adv_mode || 0);
    const hold = Array.isArray(c.adv_hold) ? c.adv_hold : [0, 0];
    MODBITS.forEach(([bit]) => { const cb = $('ke-adv-mod-' + bit); if (cb) cb.checked = !!(hold[0] & bit); });
    $('ke-adv-hold-usage').value = String(hold[1] || 0);
    $('ke-adv-time').value = c.adv_time || 200;
    const dksThr = Array.isArray(c.adv_dks_thr) ? c.adv_dks_thr : KEYCFG_DEFAULTS.adv_dks_thr;
    const dksAct = Array.isArray(c.adv_dks_actions) ? c.adv_dks_actions : KEYCFG_DEFAULTS.adv_dks_actions;
    for (let s = 0; s < 4; s++) {
      const thr = $('ke-dks-thr-' + s);
      if (thr) thr.value = ((Number(dksThr[s]) || 0) / 10).toFixed(1);
      const act = (dksAct && dksAct[s]) || [0, 0];
      const us = $('ke-dks-usage-' + s); if (us) us.value = String(act[1] || 0);
      MODBITS.forEach(([bit]) => { const cb = $('ke-dks-mod-' + s + '-' + bit); if (cb) cb.checked = !!(act[0] & bit); });
    }
    const tap2 = Array.isArray(c.adv_tap2) ? c.adv_tap2 : [0, 0];
    const tap3 = Array.isArray(c.adv_tap3) ? c.adv_tap3 : [0, 0];
    $('ke-adv-tap2-usage').value = String(tap2[1] || 0);
    $('ke-adv-tap3-usage').value = String(tap3[1] || 0);
    MODBITS.forEach(([bit]) => {
      const c2 = $('ke-adv-tap2-mod-' + bit); if (c2) c2.checked = !!(tap2[0] & bit);
      const c3 = $('ke-adv-tap3-mod-' + bit); if (c3) c3.checked = !!(tap3[0] & bit);
    });
    updateAdvUi();
  }
  function keyTitle(i) {
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || null;
    let label = null;
    if (layout) layout.forEach((row) => row.forEach((it) => { if (it.i === i) label = it.label; }));
    label = label || keyName(i);
    return `${label}  (#${i}, слой 0: ${keyName(i)})`;
  }

  function selectKey(i) {
    app.selKey = i;
    document.querySelectorAll('#keys-grid .kcard').forEach((el) => el.classList.remove('selected'));
    const el = $('kcard-' + i); if (el) el.classList.add('selected');
    fillKeyEditor(i);
    const ed = $('keys-editor');
    if (ed) {
      const r = ed.getBoundingClientRect();
      if (r.top > window.innerHeight - 140 || r.bottom < 80) {
        ed.scrollIntoView({ behavior: 'smooth', block: 'center' });
      }
    }
  }
  function syncPair(nId, rId) {
    const n = $(nId), r = $(rId);
    n.addEventListener('input', () => { r.value = Math.min(Number(r.max), Number(n.value) || 0); });
    r.addEventListener('input', () => { n.value = r.value; });
  }

  async function applyKeyCfg() {
    if (app.selKey < 0) return;
    const i = app.selKey;
    let act = Number($('ke-act-n').value) || 0;
    let rel = Number($('ke-rel-n').value) || 0;
    let range = Number($('ke-range-n').value) || 200;
    act = Math.max(20, Math.min(1600, act));
    rel = Math.max(0, Math.min(act, rel));
    range = Math.max(200, Math.min(4000, range));
    const mode = Math.max(0, Math.min(2, Number($('ke-mode').value) || 0));
    const rt_down = getMmValue('ke-rt-down-n', 'ke-rt-down-r', 5, 255);
    const rt_up = getMmValue('ke-rt-up-n', 'ke-rt-up-r', 5, 255);
    const dz_top = getMmValue('ke-dz-top-n', 'ke-dz-top-r', 0, 255);
    const dz_bottom = getMmValue('ke-dz-bot-n', 'ke-dz-bot-r', 0, 255);
    const curve = Math.max(0, Math.min(3, Number($('ke-curve').value) || 0));
    const adv_type = Math.max(0, Math.min(9, Number($('ke-adv-type').value) || 0));
    let adv_partner = 255, adv_mode = 0;
    let holdMods = 0;
    MODBITS.forEach(([bit]) => { const cb = $('ke-adv-mod-' + bit); if (cb && cb.checked) holdMods |= bit; });
    const adv_hold = [holdMods, Number($('ke-adv-hold-usage').value) || 0];
    let adv_time = Math.max(20, Math.min(2000, Math.round((Number($('ke-adv-time').value) || 200) / 10) * 10));
    if (adv_type === 3 || adv_type === 8 || adv_type === 9) {
      adv_partner = Number($('ke-adv-partner').value);
      if (adv_partner === i) { toast('Парная клавиша не может совпадать с выбранной', true); return; }
      adv_mode = adv_type === 3 ? (Number($('ke-adv-mode').value) || 0) : 0;
    }
    const adv_dks_thr = [];
    const adv_dks_actions = [];
    for (let s = 0; s < 4; s++) {
      const mm = Number(($('ke-dks-thr-' + s) || {}).value) || 0;
      adv_dks_thr.push(Math.max(0, Math.min(40, Math.round(mm * 10))));
      let stageMods = 0;
      MODBITS.forEach(([bit]) => { const cb = $('ke-dks-mod-' + s + '-' + bit); if (cb && cb.checked) stageMods |= bit; });
      const stageUsage = Number(($('ke-dks-usage-' + s) || {}).value) || 0;
      adv_dks_actions.push([stageMods, Math.max(0, Math.min(127, stageUsage))]);
    }
    const readPair = (prefix, usageId) => {
      let m = 0;
      MODBITS.forEach(([bit]) => { const cb = $(prefix + '-mod-' + bit); if (cb && cb.checked) m |= bit; });
      const u = Math.max(0, Math.min(127, Number(($(usageId) || {}).value) || 0));
      return [m, u];
    };
    const adv_tap2 = readPair('ke-adv-tap2', 'ke-adv-tap2-usage');
    const adv_tap3 = readPair('ke-adv-tap3', 'ke-adv-tap3-usage');
    const base = { index: i, act, rel, range, curve, mode, rt_down, rt_up, dz_top, dz_bottom,
                   adv_type, adv_partner, adv_mode, adv_hold, adv_time,
                   adv_dks_thr, adv_dks_actions, adv_tap2, adv_tap3 };
    const items = [base];
    const old = app.keycfg[i] || {};
    const pairType = (adv_type === 3 || adv_type === 8 || adv_type === 9);
    const needNewPair = pairType && adv_partner >= 0 && adv_partner < 80 && !(adv_type === 3 && adv_mode === 2);
    if (needNewPair) {
      items.push({ index: adv_partner, adv_type, adv_partner: i, adv_mode });
    } else if (adv_type === 3 && adv_mode === 2 && adv_partner >= 0 && adv_partner < 80) {
      const pc = app.keycfg[adv_partner];
      if (pc && pc.adv_type === 3 && pc.adv_partner === i) items.push({ index: adv_partner, adv_type: 0, adv_partner: 255, adv_mode: 0 });
    }
    if ((old.adv_type === 3 || old.adv_type === 8 || old.adv_type === 9) && old.adv_partner >= 0 && old.adv_partner < 80) {
      const oldp = old.adv_partner;
      const pc = app.keycfg[oldp];
      if (pc && (pc.adv_type === 3 || pc.adv_type === 8 || pc.adv_type === 9) && pc.adv_partner === i && !(needNewPair && oldp === adv_partner)) {
        items.push({ index: oldp, adv_type: 0, adv_partner: 255, adv_mode: 0 });
      }
    }
    const r = await post('/api/keys/config', { items });
    if (r.ok) {
      const cfg = await api('/api/keys/config');
      if (cfg && cfg.ok) app.keycfg = cfg.keys;
      fillKeyEditor(i);
      updateKeysCards();
      const mname = ['обычный', 'Rapid Trigger', 'непрерывный RT'][mode];
      const aname = ['', ', Toggle', ', Mod-Tap', ', SOCD', ', DKS', ', Auto-Shift', ', One-Shot', ', Tap-Dance', ', RS', ', LT'][adv_type];
      toast(`Клавиша #${i}: act=${act}, rel=${rel}, range=${range}, кривая: ${curveName(curve)}, режим: ${mname}${aname} — сохранено`);
    } else toast('Ошибка: ' + r.error, true);
  }

  /* ---------- live polling ---------- */
  function startKeysPolling() {
    stopKeysPolling();
    app.pollTimer = setInterval(() => { pollKeysOnce(); }, 120);
  }
  function stopKeysPolling() {
    if (app.pollTimer) { clearInterval(app.pollTimer); app.pollTimer = null; }
  }
  async function pollKeysOnce() {
    if (app.activePage !== 'keys' && app.activePage !== 'keymap' && app.activePage !== 'lighting' && app.activePage !== 'axes') return;
    const s = await api('/api/keys/state');
    if (!s || !s.ok) {
      if (s && s.error) $('keys-info').textContent = 'нет связи: ' + s.error;
      return;
    }
    app.depths = s.depths; app.values = s.values;
    app.calibrated = s.calibrated; app.scans = s.scans || 0;
    if (typeof s.mode === 'number' && s.mode !== app.mode) { app.mode = s.mode; renderModeDesc(); }
    const caps = !!(s.leds & 1);
    $('keys-info').textContent = `${app.calibrated ? 'калибровка ок' : 'калибровка…'} · сканов: ${app.scans} · Caps: ${caps ? 'вкл' : 'выкл'}`;
    const capsCard = $('kcard-60'); if (capsCard) capsCard.classList.toggle('caps', caps);
    const depthMax = 1600;
    for (let i = 0; i < app.keys; i++) {
      const d = s.depths[i] || 0;
      const card = $('kcard-' + i);
      if (card) {
        card.classList.toggle('down', d >= 120);
        const bar = $('kbar-' + i);
        if (bar) {
          bar.style.width = Math.min(100, (d / depthMax) * 100) + '%';
          bar.className = 'bar-fill' + (d >= 120 ? ' ok' : '');
        }
        const kv = $('kval-' + i); if (kv) kv.textContent = d;
      }
      const kmb = $('kmcard-' + i);
      if (kmb) {
        const isDown = d >= 200;
        kmb.classList.toggle('down', isDown);
      }
    }
    if (app.selKey >= 0) {
      const d = s.depths[app.selKey] || 0;
      $('ke-live').textContent = `глубина ${d} · АЦП ${s.values[app.selKey] || 0}`;
      const b = $('ke-bar'); b.style.width = Math.min(100, (d / depthMax) * 100) + '%';
      b.className = 'bar-fill' + (d >= 120 ? ' ok' : '');
    }
    if (app.activePage === 'keys' && app.fullcal && app.fullcal.active) {
      refreshFullCal();
    }
    if (app.activePage === 'lighting') {
      for (let i = 0; i < app.keys; i++) {
        const lc = $('ltcard-' + i);
        if (lc) lc.classList.toggle('down', (s.depths[i] || 0) >= 200);
      }
      if (app.ltSelKey >= 0) {
        const d = s.depths[app.ltSelKey] || 0;
        $('lt-key-live').textContent = `глубина ${d} · АЦП ${s.values[app.ltSelKey] || 0}`;
      }
      refreshLightingState(false);
    }
    if (app.activePage === 'axes') updateAxesLive(s);
    if (app.captureArmed && app.activePage === 'keymap') {
      for (let i = 0; i < app.keys; i++) {
        if ((s.depths[i] || 0) >= 350) { captureFromPhysicalKey(i); break; }
      }
    }
  }
  function captureFromPhysicalKey(i) {
    app.captureArmed = false;
    $('km-capture-hint').hidden = true;
    const a0 = app.keymap[0] && app.keymap[0][k2m(i)];
    if (!a0) { toast('Слой 0 ещё не загружен', true); return; }
    editAction([a0[0], a0[1], a0[2]]);
    toast(`Захвачено с физической клавиши #${i} (${keyName(i)}): ${actionLabel(a0)}`);
  }

  async function doCalibrate() {
    const r = await post('/api/keys/calibrate', {});
    toast(r.ok ? 'Калибровка покоя запущена (не нажимайте клавиши)' : 'Ошибка: ' + r.error, !r.ok);
  }
  async function doResetSettings() {
    if (!confirm('Сбросить ВСЕ настройки (пороги и все 4 слоя раскладки) к стоковым значениям и сохранить во flash?')) return;
    const r = await post('/api/keys/reset', {});
    if (r.ok) {
      toast('Настройки сброшены к стоковым');
      app.keymap = {}; app.keycfg = [];
      await loadKeysPage();
      if (app.activePage === 'keymap') await loadKeymapPage();
    } else toast('Ошибка: ' + r.error, true);
  }

  /* ---------- keymap page ---------- */
  function layerName(l) {
    return ['Слой 0 (базовый)', 'Слой 1 (Fn)', 'Слой 2', 'Слой 3'][l] || ('Слой ' + l);
  }
  function buildLayerTabs() {
    const box = $('layer-tabs'); box.innerHTML = '';
    for (let l = 0; l < app.layers; l++) {
      const b = document.createElement('button');
      b.className = 'small' + (l === app.selLayer ? ' active' : '');
      b.textContent = layerName(l); b.dataset.layer = l;
      b.addEventListener('click', async () => {
        app.selLayer = l; app.selMapKey = -1; app.captureArmed = false;
        buildLayerTabs(); await renderKeymapGrid(); $('km-empty').hidden = false; $('km-body').hidden = true;
      });
      box.appendChild(b);
    }
  }
  async function renderKeymapGrid() {
    await ensureLayer(0);
    await ensureLayer(app.selLayer);
    const map = app.keymap[app.selLayer] || [];
    $('km-title').textContent = 'Раскладка — ' + layerName(app.selLayer);
    buildKbLayout($('km-grid'), 'kmcard-', (i, label) => {
      const a = map[k2m(i)] || [0x10, 0, 0];
      return `<span class="kname kmact">${actionLabel(a)}</span><span class="ksub">${label}</span>`;
    }, selectMapKey);
    if (app.selMapKey >= 0) {
      const el = $('kmcard-' + app.selMapKey); if (el) el.classList.add('selected');
    }
  }
  async function loadKeymapPage() {
    await refreshProfilesCache();
    await refreshMacroSlotsCache();
    await ensureLayer(0);
    buildLayerTabs();
    await renderKeymapGrid();
  }
  function selectMapKey(i) {
    app.selMapKey = i; app.captureArmed = false; $('km-capture-hint').hidden = true;
    document.querySelectorAll('#km-grid .kcard').forEach((el) => el.classList.remove('selected'));
    const el = $('kmcard-' + i); if (el) el.classList.add('selected');
    const map = app.keymap[app.selLayer] || [];
    const a = map[k2m(i)] || [0x10, 0, 0];
    $('km-empty').hidden = true; $('km-body').hidden = false;
    $('km-key-title').textContent = `Слой ${app.selLayer} · клавиша #${i}`;
    $('km-key-sub').textContent = keyTitle(i);
    editAction([a[0], a[1], a[2]]);
  }

  function setupUsageSelect() {
    const sel = $('km-usage');
    sel.innerHTML = '<option value="0">0 (нет / только модификатор)</option>';
    Object.keys(USAGE).map(Number).sort((a, b) => a - b).forEach((u) => {
      if (u < 0x04 || u > 0x65) return;
      const o = document.createElement('option'); o.value = u; o.textContent = `${usageName(u)} (0x${u.toString(16)})`;
      sel.appendChild(o);
    });
  }
  function setupMediaSelect() {
    const sel = $('km-media'); if (!sel) return;
    sel.innerHTML = '';
    MEDIA_GROUPS.forEach(([group, items]) => {
      const og = document.createElement('optgroup'); og.label = group;
      items.forEach(([code, name]) => {
        const o = document.createElement('option');
        o.value = String(code); o.textContent = `${name} — ${hex4(code)}`;
        og.appendChild(o);
      });
      sel.appendChild(og);
    });
  }
  function setMediaSelect(code) {
    const sel = $('km-media'); if (!sel) return;
    const v = String(code);
    if (!Array.from(sel.options).some((o) => o.value === v)) {
      const o = document.createElement('option');
      o.value = v; o.textContent = `Другое: ${hex4(code)}`;
      sel.appendChild(o);
    }
    sel.value = v;
    const prev = $('km-media-preview');
    if (prev) prev.textContent = `${consumerName(code)} — ${hex4(code)} (Consumer Page 0x0C)`;
  }
  function setupModCheckboxes() {
    const box = $('km-mods'); box.innerHTML = '';
    MODBITS.forEach(([bit, name]) => {
      const l = document.createElement('label');
      const cb = document.createElement('input'); cb.type = 'checkbox'; cb.value = bit; cb.id = 'km-mod-' + bit;
      l.appendChild(cb); l.appendChild(document.createTextNode(' ' + name));
      box.appendChild(l);
    });
  }
  function fillKmMacroSlotOptions(selected) {
    const sel = $('km-macro-slot'); if (!sel) return;
    const n = (app.kmacCaps && app.kmacCaps.slots) || 8;
    sel.innerHTML = '';
    for (let s = 0; s < n; s++) {
      const o = document.createElement('option'); o.value = String(s);
      const nm = kmacSlotName(s);
      o.textContent = 'Слот ' + s + (nm ? ' — ' + nm : '');
      sel.appendChild(o);
    }
    sel.value = String(Math.max(0, Math.min(n - 1, Number(selected) || 0)));
  }
  function updateKmMacroPreview() {
    const slot = Number($('km-macro-slot').value) || 0;
    const mode = Number($('km-macro-mode').value) || 0;
    app.editor.macroSlot = slot; app.editor.macroMode = mode;
    $('km-macro-preview').textContent = actionLabel([0x60, slot, mode]);
  }
  function fillKmProfileSlotOptions(selected) {
    const sel = $('km-profile-slot'); if (!sel) return;
    sel.innerHTML = '';
    const slots = (app.profiles && app.profiles.slots) || [];
    for (let s = 0; s < 8; s++) {
      const info = slots.find((x) => x.slot === s);
      const o = document.createElement('option'); o.value = String(s);
      o.textContent = 'Профиль ' + s + (info && info.name ? ' — «' + info.name + '»' : '');
      sel.appendChild(o);
    }
    sel.value = String(Math.max(0, Math.min(7, Number(selected) || 0)));
  }
  function updateKmProfilePreview() {
    const slot = Math.max(0, Math.min(7, Number($('km-profile-slot').value) || 0));
    app.editor.profileSlot = slot;
    $('km-profile-preview').textContent = actionLabel([0x70, slot, 0]);
  }
  function readEditorToUi() {
    const e = app.editor;
    $('km-type').value = (e.type === 0x10 && e.mods === 0 && e.usage === 0) ? 'none'
      : (e.type === 0x10 ? '10' : (e.type === 0x30 ? '30' : (e.type === 0x40 ? '40' :
        (e.type === 0xF0 ? 'f0' : (e.type === 0x60 ? '60' : (e.type === 0x70 ? '70' : '10'))))));
    $('km-kbd-box').hidden = !(e.type === 0x10 && !(e.mods === 0 && e.usage === 0));
    $('km-media-box').hidden = e.type !== 0x30;
    $('km-sys-box').hidden = e.type !== 0x40;
    $('km-fn-box').hidden = e.type !== 0xF0;
    $('km-macro-box').hidden = e.type !== 0x60;
    $('km-profile-box').hidden = e.type !== 0x70;
    if (e.type === 0x10) {
      MODBITS.forEach(([bit]) => { const cb = $('km-mod-' + bit); if (cb) cb.checked = !!(e.mods & bit); });
      $('km-usage').value = String(e.usage || 0);
      $('km-kbd-preview').textContent = actionLabel([0x10, e.mods, e.usage]);
    }
    if (e.type === 0x30) {
      setMediaSelect(e.media);
    }
    if (e.type === 0x40) {
      $('km-system').value = String(e.system || 0x81);
    }
    if (e.type === 0xF0) {
      $('km-fn-layer').value = String(e.fnLayer);
    }
    if (e.type === 0x60) {
      fillKmMacroSlotOptions(e.macroSlot || 0);
      $('km-macro-slot').value = String(e.macroSlot || 0);
      $('km-macro-mode').value = String(e.macroMode || 0);
      $('km-macro-preview').textContent = actionLabel([0x60, e.macroSlot || 0, e.macroMode || 0]);
    }
    if (e.type === 0x70) {
      fillKmProfileSlotOptions(e.profileSlot || 0);
      $('km-profile-slot').value = String(Math.max(0, Math.min(7, e.profileSlot || 0)));
      $('km-profile-preview').textContent = actionLabel([0x70, e.profileSlot || 0, 0]);
    }
  }
  function editAction(a) {
    const e = app.editor;
    e.type = a[0]; e.mods = a[1] & 0xFF; e.usage = a[2] & 0xFF;
    if (a[0] === 0x30) e.media = (a[1] | (a[2] << 8)) || 0xCD;
    if (a[0] === 0x40) e.system = (a[1] | (a[2] << 8)) || 0x81;
    if (a[0] === 0xF0 && a[1] === 0xFF) e.fnLayer = a[2] || 1;
    if (a[0] === 0x60) { e.macroSlot = a[1] & 0xFF; e.macroMode = a[2] & 0xFF; }
    if (a[0] === 0x70) e.profileSlot = a[1] & 0xFF;
    readEditorToUi();
  }
  function uiToAction() {
    const t = $('km-type').value;
    if (t === 'none') return [0x10, 0, 0];
    if (t === '10') {
      let mods = 0;
      MODBITS.forEach(([bit]) => { const cb = $('km-mod-' + bit); if (cb && cb.checked) mods |= bit; });
      const usage = Number($('km-usage').value) || 0;
      return [0x10, mods, usage];
    }
    if (t === '30') {
      const u = Math.max(1, Math.min(0x2A0, Number($('km-media').value) || 0xCD));
      return [0x30, u & 0xFF, (u >> 8) & 0xFF];
    }
    if (t === '40') {
      const u = Number($('km-system').value) || 0x81;
      return [0x40, u & 0xFF, (u >> 8) & 0xFF];
    }
    if (t === 'f0') return [0xF0, 0xFF, Number($('km-fn-layer').value) || 1];
    if (t === '60') return [0x60, Number($('km-macro-slot').value) || 0, Number($('km-macro-mode').value) || 0];
    if (t === '70') return [0x70, Math.max(0, Math.min(7, Number($('km-profile-slot').value) || 0)), 0];
    return [0x10, 0, 0];
  }
  function onEditorTypeChange() {
    const t = $('km-type').value;
    const p = app.editor || {};
    const base = { media: p.media || 0xCD, fnLayer: p.fnLayer || 1, system: p.system || 0x81,
                   macroSlot: p.macroSlot || 0, macroMode: p.macroMode || 0, profileSlot: p.profileSlot || 0 };
    if (t === 'none') app.editor = Object.assign({ type: 0x10, mods: 0, usage: 0 }, base);
    else if (t === '10') {
      const keepPrev = (p.type === 0x10 && (p.mods || p.usage));
      app.editor = Object.assign({ type: 0x10, mods: keepPrev ? p.mods : 0, usage: keepPrev ? p.usage : 0x04 }, base);
    }
    else if (t === '30') app.editor = Object.assign({ type: 0x30, mods: 0, usage: 0 }, base);
    else if (t === '40') app.editor = Object.assign({ type: 0x40, mods: 0, usage: 0 }, base);
    else if (t === 'f0') app.editor = Object.assign({ type: 0xF0, mods: 0, usage: 0xFF }, base);
    else if (t === '60') app.editor = Object.assign({ type: 0x60, mods: 0, usage: 0 }, base);
    else if (t === '70') app.editor = Object.assign({ type: 0x70, mods: 0, usage: 0 }, base);
    readEditorToUi();
  }
  async function applyKeymap() {
    if (app.selMapKey < 0) return;
    const a = uiToAction();
    const i = app.selMapKey;
    const r = await post('/api/keymap', { layer: app.selLayer, first: k2m(i), actions: [a] });
    if (!r.ok) { toast('Ошибка: ' + r.error, true); return; }
    if (!app.keymap[app.selLayer]) app.keymap[app.selLayer] = new Array(80).fill(null).map(() => [0x10, 0, 0]);
    app.keymap[app.selLayer][k2m(i)] = a;
    /* update grid button */
    await renderKeymapGrid(); selectMapKey(i);
    updateKeysCards();
    toast(`Слой ${app.selLayer}, клавиша #${i}: ${actionLabel(a)} — сохранено`);
  }

  /* ---------- keymap JSON export / import (selected layer) ---------- */
  async function kmJsonExport() {
    await ensureLayer(app.selLayer);
    const actions = app.keymap[app.selLayer] || [];
    $('km-json').value = JSON.stringify({ layer: app.selLayer, actions: actions.map((a) => [a[0], a[1], a[2]]) }, null, 1);
    toast('JSON слоя ' + app.selLayer + ' готов');
  }
  async function kmJsonImport() {
    let data;
    try { data = JSON.parse($('km-json').value || ''); }
    catch (e) { toast('Некорректный JSON: ' + e.message, true); return; }
    const arr = Array.isArray(data) ? data : (data && Array.isArray(data.actions) ? data.actions : null);
    if (!arr || arr.length !== 80) { toast('Ожидается 80 действий: {"layer":N,"actions":[[type,a,b] ... 80]}', true); return; }
    const actions = [];
    for (let i = 0; i < 80; i++) {
      const a = arr[i];
      if (!Array.isArray(a) || a.length < 3) { toast('Действие #' + (i + 1) + ' должно быть [type,a,b]', true); return; }
      const t = Math.round(Number(a[0])), x = Math.round(Number(a[1])), y = Math.round(Number(a[2]));
      if (![t, x, y].every(Number.isFinite) || t < 0 || t > 255 || x < 0 || x > 255 || y < 0 || y > 255) {
        toast('Недопустимые значения в действии #' + (i + 1), true); return;
      }
      actions.push([t, x, y]);
    }
    const r = await post('/api/keymap', { layer: app.selLayer, first: 0, actions });
    if (!r || !r.ok) { toast('Ошибка записи раскладки: ' + ((r && r.error) || 'нет связи'), true); return; }
    app.keymap[app.selLayer] = actions;
    await renderKeymapGrid();
    if (app.selMapKey >= 0) selectMapKey(app.selMapKey);
    updateKeysCards();
    toast('Слой ' + app.selLayer + ' импортирован (80 действий) и сохранён');
  }

  /* ---------- profile slots page ---------- */
  function profileSlotName(slot) {
    const p = app.profiles;
    if (p && Array.isArray(p.slots)) {
      const s = p.slots.find((x) => x.slot === slot);
      if (s) return s.name || '';
    }
    return '';
  }
  function profileEscAttr(s) {
    return String(s || '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }
  async function refreshProfilesCache() {
    const r = await api('/api/profiles');
    if (r && r.ok) { app.profiles = r; return true; }
    return false;
  }
  function renderProfiles() {
    const box = $('profiles-list'); if (!box) return;
    const data = app.profiles; if (!data) return;
    let h = '';
    (data.slots || []).forEach((s) => {
      const slot = s.slot;
      const st = s.active ? 'активен' : (s.valid ? 'сохранён' : 'пуст');
      const cls = s.active ? 'profile-card active' : 'profile-card';
      const badge = s.active ? 'badge-ok' : (s.valid ? 'badge-custom' : 'badge-unknown');
      h += '<div class="' + cls + '" data-slot="' + slot + '">' +
        '<div class="profile-head"><h2>Профиль ' + slot + '</h2><span class="badge ' + badge + '">' + st + '</span></div>' +
        '<label class="field" style="margin-top:0">Название (до 16 байт UTF-8)' +
        '<input id="profile-name-' + slot + '" type="text" maxlength="16" value="' + profileEscAttr(s.name || '') + '" placeholder="Профиль ' + slot + '"></label>' +
        '<div class="row wrap">' +
        '<button type="button" class="small" data-action="rename">Сохранить имя</button>' +
        '<button type="button" class="small primary" data-action="switch"' + (!s.valid || s.active ? ' disabled' : '') + '>Переключить</button>' +
        '<button type="button" class="small" data-action="store">Сохранить текущие</button>' +
        '<button type="button" class="small danger" data-action="clear"' + (!s.valid || s.active ? ' disabled' : '') + '>Очистить</button>' +
        '</div></div>';
    });
    box.innerHTML = h;
  }
  async function loadProfilesPage() {
    $('profiles-info').textContent = 'Чтение профилей…';
    const r = await api('/api/profiles');
    if (!r || !r.ok) {
      $('profiles-info').textContent = 'Ошибка: ' + ((r && r.error) || 'нет связи');
      $('profiles-list').innerHTML = '';
      return false;
    }
    app.profiles = r;
    renderProfiles();
    $('profiles-info').textContent = 'Активен профиль ' + r.active + ' · слотов: ' + (r.slots || []).length;
    return true;
  }
  async function onProfilesListClick(e) {
    const btn = e.target.closest('button[data-action]'); if (!btn) return;
    const card = btn.closest('.profile-card'); if (!card) return;
    const slot = Number(card.dataset.slot);
    const act = btn.dataset.action;
    const data = app.profiles;
    const info = data && data.slots ? data.slots.find((x) => x.slot === slot) : null;
    if (act === 'rename') {
      const inp = $('profile-name-' + slot);
      const name = inp ? inp.value.trim() : '';
      if (new TextEncoder().encode(name).length > 16) { toast('Название длиннее 16 байт UTF-8', true); return; }
      const r = await post('/api/profile/name', { slot, name });
      if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет связи'), true); return; }
      toast('Имя профиля ' + slot + ' сохранено');
      await loadProfilesPage();
    } else if (act === 'store') {
      if (info && info.valid && !confirm('Перезаписать профиль ' + slot + ' текущими настройками?')) return;
      const r = await post('/api/profile/store', { slot });
      if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет связи'), true); return; }
      toast('Текущие настройки сохранены в профиль ' + slot);
      await loadProfilesPage();
    } else if (act === 'switch') {
      if (!confirm('Переключить клавиатуру на профиль ' + slot + '?')) return;
      const r = await post('/api/profile/switch', { slot });
      if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет связи'), true); return; }
      app.keymap = {}; app.keycfg = []; app.lt = null; app.ltColors = []; app.ltSelKey = -1;
      app.combos = []; app.kmacSlots = [];
      app.editor = { type: 0x10, mods: 0, usage: 0, media: 0xCD, fnLayer: 1, macroSlot: 0, macroMode: 0, profileSlot: 0 };
      toast('Активен профиль ' + slot);
      await loadProfilesPage();
    } else if (act === 'clear') {
      if (!confirm('Очистить профиль ' + slot + '? Слот станет пустым.')) return;
      const r = await post('/api/profile/clear', { slot });
      if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет связи'), true); return; }
      toast('Профиль ' + slot + ' очищен');
      await loadProfilesPage();
    }
  }

  async function downloadBackup() {
    if ($('backup-info')) $('backup-info').textContent = 'Чтение flash…';
    const r = await api('/api/backup');
    if (!r || !r.ok) {
      if ($('backup-info')) $('backup-info').textContent = 'Ошибка';
      toast('Резервная копия: ' + ((r && r.error) || 'ошибка'), true);
      return;
    }
    const bytes = new Uint8Array(r.size);
    for (let i = 0; i < bytes.length; i++) bytes[i] = parseInt(r.data.substr(i * 2, 2), 16);
    const blob = new Blob([bytes], { type: 'application/octet-stream' });
    const a = document.createElement('a');
    const d = new Date(), p2 = (n) => String(n).padStart(2, '0');
    const ts = `${d.getFullYear()}${p2(d.getMonth() + 1)}${p2(d.getDate())}-${p2(d.getHours())}${p2(d.getMinutes())}${p2(d.getSeconds())}`;
    a.href = URL.createObjectURL(blob);
    a.download = `jet75-backup-${ts}.j75bak`;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    if ($('backup-info')) $('backup-info').textContent = `Сохранено ${r.size} Б · профиль ${r.active} · CRC ${r.crc32.toString(16)}`;
    toast('Резервная копия сохранена');
  }
  async function restoreBackupFile(file) {
    if (!file) return;
    if (!confirm('Восстановить резервную копию «' + file.name + '»? Все профили, настройки, макросы и оси будут заменены, клавиатура перезагрузится.')) return;
    const buf = await file.arrayBuffer();
    const bytes = new Uint8Array(buf);
    if (bytes.length !== 37392) {
      toast('Неверный размер файла .j75bak (ожидается 37392 байт)', true);
      return;
    }
    let hex = '';
    for (let i = 0; i < bytes.length; i++) hex += bytes[i].toString(16).padStart(2, '0');
    if ($('backup-info')) $('backup-info').textContent = 'Проверка и запись во flash…';
    const r = await post('/api/restore', { data: hex });
    if (!r || !r.ok) {
      if ($('backup-info')) $('backup-info').textContent = 'Ошибка';
      toast('Восстановление: ' + ((r && r.error) || 'ошибка'), true);
      return;
    }
    if ($('backup-info')) $('backup-info').textContent = `Восстановлено · активный профиль ${r.active} · перезагрузка…`;
    toast('Резервная копия восстановлена, клавиатура перезагружается');
    setTimeout(async () => { await loadProfilesPage(); if ($('backup-info')) $('backup-info').textContent = 'Готово · профиль ' + r.active; }, 1800);
  }

  async function uploadOtaFile(file) {
    if (!file) return;
    if (!confirm('Обновить прошивку из «' + file.name + '»? Пакет J75O будет проверен, записан во flash и клавиатура перезагрузится.')) return;
    const buf = await file.arrayBuffer();
    const bytes = new Uint8Array(buf);
    if (bytes.length < 32 || bytes.length > 56336 ||
        !(bytes[0] === 0x4a && bytes[1] === 0x37 && bytes[2] === 0x35 && bytes[3] === 0x4f)) {
      toast('Это не пакет .j75ota (J75O v1). Соберите прошивку: make -C firmware', true);
      return;
    }
    let hex = '';
    for (let i = 0; i < bytes.length; i++) hex += bytes[i].toString(16).padStart(2, '0');
    const btn = $('btn-ota-upload');
    if ($('ota-info')) $('ota-info').textContent = 'Загрузка и проверка CRC32…';
    if (btn) btn.disabled = true;
    const r = await post('/api/ota', { data: hex });
    if (btn) btn.disabled = false;
    if (!r || !r.ok) {
      if ($('ota-info')) $('ota-info').textContent = 'Ошибка';
      toast('OTA: ' + ((r && r.error) || 'ошибка'), true);
      return;
    }
    if ($('ota-info')) $('ota-info').textContent = `Принято ${r.bytes} Б (${r.pages} стр.) · перезагрузка…`;
    toast('Прошивка принята, клавиатура перезагружается');
    setTimeout(async () => {
      await loadProfilesPage();
      if ($('ota-info')) $('ota-info').textContent = `Готово · ${r.bytes} Б · CRC ${r.crc32.toString(16)}`;
    }, 3500);
  }

  /* ---------- keyboard combos / chords page ---------- */
  function comboKeyLabel(i) {
    return layoutLabel(i) || ('#' + i);
  }
  function setupCombosUi() {
    fillKeUsageSelect($('cmb-usage'));
    const mb = $('cmb-mods');
    if (mb && !mb.children.length) {
      MODBITS.forEach(([bit, name]) => {
        const l = document.createElement('label');
        const cb = document.createElement('input'); cb.type = 'checkbox'; cb.value = bit; cb.id = 'cmb-mod-' + bit;
        l.appendChild(cb); l.appendChild(document.createTextNode(' ' + name));
        mb.appendChild(l);
      });
    }
    const ms = $('cmb-media');
    if (ms && !ms.options.length) {
      MEDIA_GROUPS.forEach(([group, items]) => {
        const og = document.createElement('optgroup'); og.label = group;
        items.forEach(([code, name]) => {
          const o = document.createElement('option'); o.value = String(code); o.textContent = `${name} — ${hex4(code)}`;
          og.appendChild(o);
        });
        ms.appendChild(og);
      });
    }
  }
  function comboSlotLabel(idx) {
    const c = app.combos[idx];
    if (!c) return 'Комбо ' + idx + ' — пусто';
    const keys = (c.keys || []).filter((k) => k >= 0 && k < 80);
    if (!(c.window_ms > 0) || keys.length < 2) return 'Комбо ' + idx + ' — пусто';
    return `Комбо ${idx} — ${keys.map(comboKeyLabel).join('+')} → ${actionLabel(c.action || [0x10, 0, 0])} (${c.window_ms} мс)`;
  }
  function fillComboSlotSelect(selected) {
    const sel = $('cmb-slot'); if (!sel) return;
    sel.innerHTML = '';
    for (let i = 0; i < 16; i++) {
      const o = document.createElement('option'); o.value = String(i); o.textContent = comboSlotLabel(i);
      sel.appendChild(o);
    }
    sel.value = String(Math.max(0, Math.min(15, Number(selected) || 0)));
  }
  function comboActionFromUi() {
    const t = $('cmb-act-type').value;
    if (t === '30') {
      const u = Number($('cmb-media').value) || 0xCD;
      return [0x30, u & 0xFF, (u >> 8) & 0xFF];
    }
    if (t === '40') {
      const u = Number($('cmb-system').value) || 0x81;
      return [0x40, u & 0xFF, (u >> 8) & 0xFF];
    }
    let mods = 0;
    MODBITS.forEach(([bit]) => { const cb = $('cmb-mod-' + bit); if (cb && cb.checked) mods |= bit; });
    return [0x10, mods, Math.max(0, Math.min(127, Number($('cmb-usage').value) || 0))];
  }
  function comboActionNonEmpty(a) {
    return !!a && [0x30, 0x40, 0x10].includes(a[0]) && ((a[1] | a[2]) !== 0);
  }
  function updateComboPreview() {
    const a = comboActionFromUi();
    const keys = (app.comboEdit && app.comboEdit.keys) || [];
    const w = Number($('cmb-window').value) || 0;
    const desc = comboActionNonEmpty(a) ? actionLabel(a) : 'действие не выбрано';
    $('cmb-preview').textContent = `${keys.length} клав. → ${desc}` + (w > 0 ? ` · окно ${w} мс` : ' · выключено');
  }
  function updateComboActionUi() {
    const t = $('cmb-act-type').value;
    $('cmb-kbd-box').hidden = t !== '10';
    $('cmb-media-box').hidden = t !== '30';
    $('cmb-sys-box').hidden = t !== '40';
    updateComboPreview();
  }
  function updateComboMembersInfo() {
    const keys = (app.comboEdit && app.comboEdit.keys) || [];
    const el = $('cmb-members');
    if (!el) return;
    if (!keys.length) el.textContent = 'Кликните по клавишам на раскладке ниже, чтобы выбрать участников (2–4).';
    else el.textContent = `Выбрано (${keys.length}/4): ` + keys.map((k) => `${comboKeyLabel(k)} (#${k})`).join(', ');
  }
  function renderComboGrid() {
    const keys = (app.comboEdit && app.comboEdit.keys) || [];
    buildKbLayout($('cmb-grid'), 'cmbcard-', (i, label) => {
      const pos = keys.indexOf(i);
      return `<span class="kname">${label}</span><span class="ksub">${pos >= 0 ? ('✓ #' + (pos + 1)) : ''}</span>`;
    }, toggleComboKey);
    keys.forEach((k) => { const el = $('cmbcard-' + k); if (el) el.classList.add('selected'); });
  }
  function toggleComboKey(i) {
    if (!app.comboEdit) return;
    const keys = app.comboEdit.keys;
    const pos = keys.indexOf(i);
    if (pos >= 0) keys.splice(pos, 1);
    else {
      if (keys.length >= 4) { toast('В комбо можно выбрать до 4 клавиш', true); return; }
      keys.push(i);
      keys.sort((a, b) => a - b);
    }
    renderComboGrid();
    updateComboMembersInfo();
    updateComboPreview();
  }
  function fillComboEditor(idx) {
    const c = app.combos[idx] || { index: idx, keys: [], action: [0x10, 0, 0], window_ms: 0 };
    app.comboSlot = idx;
    app.comboEdit = { index: idx, keys: (c.keys || []).filter((k) => k >= 0 && k < 80).slice(0, 4),
                      action: (c.action || [0x10, 0, 0]).slice(0, 3), window_ms: c.window_ms || 0 };
    $('cmb-window').value = String(app.comboEdit.window_ms);
    const act = app.comboEdit.action;
    const t = act[0] === 0x30 ? '30' : (act[0] === 0x40 ? '40' : '10');
    $('cmb-act-type').value = t;
    if (t === '10') {
      MODBITS.forEach(([bit]) => { const cb = $('cmb-mod-' + bit); if (cb) cb.checked = !!(act[1] & bit); });
      const us = $('cmb-usage'); if (us) us.value = String(act[2] || 0);
    } else if (t === '30') {
      const ms = $('cmb-media');
      const code = (act[1] | (act[2] << 8)) || 0xCD;
      if (ms) {
        if (!Array.from(ms.options).some((o) => Number(o.value) === code)) {
          const o = document.createElement('option'); o.value = String(code); o.textContent = `Другое: ${hex4(code)}`;
          ms.appendChild(o);
        }
        ms.value = String(code);
      }
    } else {
      const sy = $('cmb-system');
      const code = (act[1] | (act[2] << 8)) || 0x81;
      if (sy) sy.value = String(code);
    }
    fillComboSlotSelect(idx);
    renderComboGrid();
    updateComboMembersInfo();
    updateComboActionUi();
  }
  async function loadCombosPage() {
    setupCombosUi();
    $('cmb-status').textContent = 'Чтение комбо из клавиатуры…';
    const r = await api('/api/combos');
    if (!r || !r.ok) {
      const msg = (r && r.error) || 'нет связи';
      $('cmb-status').textContent = 'Клавиатура недоступна: ' + msg;
      return false;
    }
    app.combos = (r.combos || []).slice(0, 16);
    while (app.combos.length < 16) app.combos.push({ index: app.combos.length, keys: [], action: [0x10, 0, 0], window_ms: 0 });
    app.comboSlot = Math.max(0, Math.min(15, app.comboSlot || 0));
    fillComboEditor(app.comboSlot);
    const enabled = app.combos.filter((c) => c.window_ms > 0 && (c.keys || []).length >= 2).length;
    $('cmb-status').textContent = `Включено комбо: ${enabled} из 16 · окно 10–250 мс, участники 2–4 клавиши`;
    return true;
  }
  function clearComboEditor() {
    if (!app.comboEdit) return;
    const idx = app.comboEdit.index;
    app.combos[idx] = { index: idx, keys: [], action: [0x10, 0, 0], window_ms: 0 };
    fillComboEditor(idx);
    toast('Поля очищены — нажмите «Сохранить», чтобы записать выключенное комбо');
  }
  async function saveCombo() {
    if (!app.comboEdit) return;
    const idx = app.comboEdit.index;
    const keys = app.comboEdit.keys.slice().sort((a, b) => a - b);
    const action = comboActionFromUi();
    let wms = Math.round((Number($('cmb-window').value) || 0) / 10) * 10;
    wms = Math.max(0, Math.min(250, wms));
    if (wms > 0) {
      if (keys.length < 2) { toast('Для включённого комбо выберите 2–4 клавиши', true); return; }
      if (!comboActionNonEmpty(action)) { toast('Выберите действие комбо (клавишу, медиа или систему)', true); return; }
    }
    const r = await post('/api/combo', { index: idx, keys, action, window_ms: wms });
    if (!r || !r.ok) { toast('Ошибка сохранения комбо: ' + ((r && r.error) || 'нет связи'), true); return; }
    app.comboSlot = idx;
    await loadCombosPage();
    toast('Комбо ' + idx + ' сохранено в клавиатуру');
  }

  /* ---------- keyboard macros page ---------- */
  function kmacCap() { return app.kmacCaps || { slots: 8, max_steps: 32, name_len: 16 }; }
  function kmacSlotName(slot) {
    const s = app.kmacSlots && app.kmacSlots[slot];
    return (s && s.name) ? s.name : '';
  }
  function kmacSlotOptionLabel(slot) {
    const s = app.kmacSlots && app.kmacSlots[slot];
    if (!s) return 'Слот ' + slot;
    return 'Слот ' + slot + ' — ' + (s.name || 'пусто') + ' (' + (s.count || 0) + ' шаг.)';
  }
  function fillKmacSlotSelect(selected) {
    const sel = $('kmac-slot'); if (!sel) return;
    const n = kmacCap().slots;
    sel.innerHTML = '';
    for (let s = 0; s < n; s++) {
      const o = document.createElement('option'); o.value = String(s);
      o.textContent = kmacSlotOptionLabel(s);
      sel.appendChild(o);
    }
    sel.value = String(Math.max(0, Math.min(n - 1, Number(selected) || 0)));
  }
  function updateKmacStatus(override) {
    const el = $('kmac-status'); if (!el) return;
    if (override) { el.textContent = override; return; }
    const caps = kmacCap();
    const saved = app.kmacSlots && app.kmacSlots[app.kmacSlot];
    el.textContent = `Сохранено в слоте ${app.kmacSlot}: ${saved ? (saved.count + ' шаг.') : '—'} · слотов ${caps.slots}, до ${caps.max_steps} шагов, название до ${caps.name_len} байт`;
  }
  function selectKmacSlot(slot) {
    if (app.kmacRecording) kmacRecordStop();
    const caps = kmacCap();
    if (slot < 0 || slot >= caps.slots) return;
    app.kmacSlot = slot;
    const src = (app.kmacSlots && app.kmacSlots[slot]) || { slot, name: '', count: 0, steps: [] };
    app.kmac = { slot, name: src.name || '', steps: (src.steps || []).map((s) => Object.assign({}, s)) };
    $('kmac-name').value = app.kmac.name;
    { const jt = $('kmac-json'); if (jt) jt.value = ''; }
    fillKmacSlotSelect(slot);
    renderKmacSteps();
    updateKmacStatus();
  }
  async function refreshMacroSlotsCache() {
    const r = await api('/api/macros');
    if (r && r.ok) {
      app.kmacSlots = r.slots || [];
      if (r.caps) app.kmacCaps = r.caps;
      return true;
    }
    return false;
  }
  async function loadMacrosPage() {
    if (app.kmacRecording) kmacRecordStop();
    updateKmacStatus('Чтение макросов из клавиатуры…');
    const r = await api('/api/macros');
    if (!r || !r.ok) {
      const msg = (r && r.error) || 'нет связи';
      updateKmacStatus('Клавиатура недоступна: ' + msg);
      return false;
    }
    app.kmacSlots = r.slots || [];
    if (r.caps) app.kmacCaps = r.caps;
    const caps = kmacCap();
    app.kmacSlot = Math.max(0, Math.min(caps.slots - 1, app.kmacSlot || 0));
    selectKmacSlot(app.kmacSlot);
    return true;
  }
  function kmacUsageOptionsHtml(selected) {
    let h = '<option value="0"' + (selected === 0 ? ' selected' : '') + '>0 — только модификаторы</option>';
    let found = selected === 0;
    for (let u = 0x04; u <= 0x73; u++) {
      if (!USAGE[u]) continue;
      if (u === selected) found = true;
      h += '<option value="' + u + '"' + (u === selected ? ' selected' : '') + '>' +
        usageName(u) + ' (0x' + u.toString(16).padStart(2, '0') + ')</option>';
    }
    if (!found) {
      h += '<option value="' + selected + '" selected>0x' + Number(selected).toString(16).toUpperCase().padStart(2, '0') + '</option>';
    }
    return h;
  }
  function kmacMediaOptionsHtml(selected) {
    let h = '', found = false;
    MEDIA_GROUPS.forEach(([group, items]) => {
      h += '<optgroup label="' + group + '">';
      items.forEach(([code, name]) => {
        if (code === selected) found = true;
        h += '<option value="' + code + '"' + (code === selected ? ' selected' : '') + '>' + name + ' — ' + hex4(code) + '</option>';
      });
      h += '</optgroup>';
    });
    if (!found) {
      h = '<option value="' + selected + '" selected>' + hex4(selected) + ' (другое)</option>' + h;
    }
    return h;
  }
  function kmacStepFieldsHtml(s) {
    const op = s.op || 'key';
    const has = (k) => Object.prototype.hasOwnProperty.call(s, k);
    if (op === 'key') {
      const usage = Number(s.usage) || 0, mods = Number(s.mods) || 0;
      let modsHtml = '';
      MODBITS.forEach(([bit, name]) => {
        modsHtml += '<label title="' + name + '"><input type="checkbox" data-field="mods" data-bit="' + bit + '"' +
          ((mods & bit) ? ' checked' : '') + '>' + name + '</label>';
      });
      return '<span class="kmac-op">Клавиша</span>' +
        '<label><input type="checkbox" data-field="down"' + (s.down !== false ? ' checked' : '') + '> Нажатие</label>' +
        '<select data-field="usage" title="HID usage">' + kmacUsageOptionsHtml(usage) + '</select>' +
        '<span class="kmac-mods">' + modsHtml + '</span>';
    }
    if (op === 'delay') {
      const ms = Math.max(0, Math.min(65535, Number(s.ms) || 0));
      return '<span class="kmac-op">Пауза</span>' +
        '<input type="number" data-field="ms" min="0" max="65535" step="1" value="' + ms + '"> мс';
    }
    if (op === 'consumer') {
      const usage = Number(s.usage) || 0xCD;
      return '<span class="kmac-op">Медиа</span>' +
        '<label><input type="checkbox" data-field="down"' + (s.down !== false ? ' checked' : '') + '> Нажатие</label>' +
        '<select data-field="usage">' + kmacMediaOptionsHtml(usage) + '</select>';
    }
    if (op === 'system') {
      const usage = Number(s.usage) || 0x81;
      return '<span class="kmac-op">Система</span>' +
        '<label><input type="checkbox" data-field="down"' + (s.down !== false ? ' checked' : '') + '> Нажатие</label>' +
        '<select data-field="usage">' +
          '<option value="129"' + (usage === 0x81 ? ' selected' : '') + '>Power (0x81)</option>' +
          '<option value="130"' + (usage === 0x82 ? ' selected' : '') + '>Sleep (0x82)</option>' +
          '<option value="131"' + (usage === 0x83 ? ' selected' : '') + '>Wake (0x83)</option>' +
        '</select>';
    }
    if (op === 'mouse') {
      const hasButtons = has('buttons');
      const mask = hasButtons ? (Number(s.buttons) || 0) : 0;
      let btns = '';
      [[1, 'ЛКМ'], [2, 'ПКМ'], [4, 'СКМ'], [8, 'Назад'], [16, 'Вперёд']].forEach(([bit, label]) => {
        btns += '<label title="' + label + '"><input type="checkbox" data-field="mbtn" data-bit="' + bit + '"' +
          ((mask & bit) ? ' checked' : '') + (hasButtons ? '' : ' disabled') + '>' + label + '</label>';
      });
      const dxv = has('dx') ? String(s.dx) : '';
      const dyv = has('dy') ? String(s.dy) : '';
      const wv = has('wheel') ? String(s.wheel) : '';
      return '<span class="kmac-op">Мышь</span>' +
        '<label><input type="checkbox" data-field="has_buttons"' + (hasButtons ? ' checked' : '') + '> Кнопки</label>' +
        '<span class="kmac-mods">' + btns + '</span>' +
        '<label>dx <input type="number" data-field="dx" min="-128" max="127" step="1" value="' + dxv + '"></label>' +
        '<label>dy <input type="number" data-field="dy" min="-128" max="127" step="1" value="' + dyv + '"></label>' +
        '<label>wheel <input type="number" data-field="wheel" min="-128" max="127" step="1" value="' + wv + '"></label>';
    }
    return '<span class="kmac-op">Конец</span><span class="muted small">остановить макрос</span>';
  }
  function renderKmacSteps() {
    const box = $('kmac-steps'); if (!box) return;
    const steps = (app.kmac && app.kmac.steps) || [];
    if (!steps.length) {
      box.innerHTML = '<div class="kmac-empty">Макрос пуст — добавьте шаги кнопками ниже.</div>';
      return;
    }
    let h = '';
    steps.forEach((s, i) => {
      h += '<div class="kmac-step" data-idx="' + i + '">' +
        '<span class="kmac-idx">#' + (i + 1) + '</span>' +
        '<div class="kmac-fields">' + kmacStepFieldsHtml(s) + '</div>' +
        '<div class="kmac-actions">' +
          '<button type="button" class="small" data-act="up"' + (i === 0 ? ' disabled' : '') + ' title="Выше">↑</button>' +
          '<button type="button" class="small" data-act="down"' + (i === steps.length - 1 ? ' disabled' : '') + ' title="Ниже">↓</button>' +
          '<button type="button" class="small danger" data-act="del" title="Удалить">✕</button>' +
        '</div></div>';
    });
    box.innerHTML = h;
  }
  function newKmac() {
    if (!app.kmac) return;
    if (app.kmacRecording) kmacRecordStop();
    app.kmac.name = ''; app.kmac.steps = [];
    $('kmac-name').value = '';
    renderKmacSteps();
    toast('Поля очищены — нажмите «Сохранить», чтобы записать пустой слот');
  }
  function addKmacStep(op) {
    if (!app.kmac) return;
    const caps = kmacCap();
    if (app.kmac.steps.length >= caps.max_steps) {
      toast('Достигнут предел: ' + caps.max_steps + ' шагов', true);
      return;
    }
    let s;
    if (op === 'key') s = { op: 'key', down: true, usage: 0x04, mods: 0 };
    else if (op === 'delay') s = { op: 'delay', ms: 50 };
    else if (op === 'consumer') s = { op: 'consumer', down: true, usage: 0xCD };
    else if (op === 'system') s = { op: 'system', down: true, usage: 0x81 };
    else if (op === 'mouse') s = { op: 'mouse', buttons: 1 };
    else return;
    app.kmac.steps.push(s);
    renderKmacSteps();
  }
  function onKmacStepsClick(e) {
    const btn = e.target.closest('button[data-act]'); if (!btn || !app.kmac) return;
    const row = btn.closest('.kmac-step');
    const idx = Number(row && row.dataset.idx);
    const act = btn.dataset.act, steps = app.kmac.steps;
    if (!(idx >= 0 && idx < steps.length)) return;
    if (act === 'del') steps.splice(idx, 1);
    else if (act === 'up' && idx > 0) { const t = steps[idx - 1]; steps[idx - 1] = steps[idx]; steps[idx] = t; }
    else if (act === 'down' && idx < steps.length - 1) { const t = steps[idx + 1]; steps[idx + 1] = steps[idx]; steps[idx] = t; }
    renderKmacSteps();
  }
  function onKmacStepsChange(e) {
    const el = e.target; if (!el || !app.kmac) return;
    const row = el.closest('.kmac-step'); if (!row) return;
    const idx = Number(row.dataset.idx), s = app.kmac.steps[idx];
    if (!s) return;
    const f = el.dataset.field;
    if (f === 'down') s.down = !!el.checked;
    else if (f === 'usage') {
      const v = Number(el.value) || 0;
      if (s.op === 'key') s.usage = Math.max(0, Math.min(127, v));
      else s.usage = Math.max(0, Math.min(65535, v));
    }
    else if (f === 'mods') {
      const bit = Number(el.dataset.bit) || 0;
      const cur = Number(s.mods) || 0;
      s.mods = el.checked ? (cur | bit) : (cur & ~bit);
    }
    else if (f === 'has_buttons') {
      if (el.checked) { if (!Object.prototype.hasOwnProperty.call(s, 'buttons')) s.buttons = 0; }
      else delete s.buttons;
      renderKmacSteps();
    }
    else if (f === 'mbtn') {
      const bit = Number(el.dataset.bit) || 0;
      let mask = Object.prototype.hasOwnProperty.call(s, 'buttons') ? (Number(s.buttons) || 0) : 0;
      mask = el.checked ? (mask | bit) : (mask & ~bit);
      s.buttons = mask & 0x1F;
    }
    else if (f === 'ms' || f === 'dx' || f === 'dy' || f === 'wheel') onKmacStepsInput(e);
  }
  function onKmacStepsInput(e) {
    const el = e.target; if (!el || !app.kmac) return;
    const row = el.closest('.kmac-step'); if (!row) return;
    const idx = Number(row.dataset.idx), s = app.kmac.steps[idx];
    if (!s) return;
    const f = el.dataset.field;
    const raw = String(el.value || '').trim();
    if (f === 'ms') {
      if (raw === '') { if (e.type === 'change') s.ms = 0; return; }
      const n = Number(raw);
      if (!isFinite(n)) return;
      s.ms = Math.max(0, Math.min(65535, Math.round(n)));
    }
    else if (f === 'dx' || f === 'dy' || f === 'wheel') {
      if (raw === '') { delete s[f]; return; }
      const n = Number(raw);
      if (!isFinite(n)) return;
      s[f] = Math.max(-128, Math.min(127, Math.round(n)));
    }
  }
  function utf8Len(s) {
    try { return new TextEncoder().encode(String(s || '')).length; }
    catch (e) { return unescape(encodeURIComponent(String(s || ''))).length; }
  }
  async function saveKmac(opts) {
    const silent = !!(opts && opts.silent);
    if (!app.kmac) return false;
    const caps = kmacCap();
    const name = $('kmac-name').value || '';
    if (utf8Len(name) > caps.name_len) {
      toast('Название длиннее ' + caps.name_len + ' байт (кириллица занимает 2 байта на символ)', true);
      return false;
    }
    const slot = app.kmac.slot;
    const steps = app.kmac.steps.map((s) => Object.assign({}, s));
    const r = await post('/api/macro', { slot, name, steps });
    if (!r || !r.ok) {
      toast('Ошибка сохранения макроса: ' + ((r && r.error) || 'нет связи'), true);
      return false;
    }
    const fresh = await api('/api/macros');
    if (fresh && fresh.ok) {
      app.kmacSlots = fresh.slots || [];
      if (fresh.caps) app.kmacCaps = fresh.caps;
    } else {
      app.kmacSlots[slot] = { slot, name, count: steps.length, steps };
    }
    app.kmacSlot = slot;
    selectKmacSlot(slot);
    if (!silent) toast('Слот ' + slot + ' сохранён в клавиатуру');
    return true;
  }
  async function playKmac() {
    if (!app.kmac) return;
    if (!app.kmac.steps.length) { toast('Макрос пуст — добавьте шаги', true); return; }
    if (!(await saveKmac({ silent: true }))) return;
    const r = await post('/api/macro/play', { slot: app.kmac.slot });
    if (!r || !r.ok) { toast('Ошибка запуска макроса: ' + ((r && r.error) || 'нет связи'), true); return; }
    toast('Слот ' + app.kmac.slot + ' сохранён и запущен один раз');
  }
  async function stopKmac() {
    const r = await post('/api/macro/stop', {});
    if (!r || !r.ok) { toast('Ошибка остановки: ' + ((r && r.error) || 'нет связи'), true); return; }
    toast('Макросы остановлены');
  }

  /* ---------- keyboard macro JSON import / export ---------- */
  function kmacJsonExport() {
    if (!app.kmac) return;
    const data = {
      name: $('kmac-name').value || app.kmac.name || '',
      steps: app.kmac.steps.map((s) => Object.assign({}, s)),
    };
    $('kmac-json').value = JSON.stringify(data, null, 2);
    toast('JSON слота ' + app.kmac.slot + ' готов — скопируйте текст или сохраните в файл');
  }
  function kmacSanitizeStep(s) {
    if (!s || typeof s !== 'object' || Array.isArray(s)) return null;
    const op = String(s.op || '');
    const num = (v, d) => { const n = Number(v); return Number.isFinite(n) ? n : d; };
    if (op === 'key') {
      const usage = Math.round(num(s.usage, 0)); if (usage < 0 || usage > 127) return null;
      const mods = Math.round(num(s.mods, 0)); if (mods < 0 || mods > 255) return null;
      return { op: 'key', down: s.down !== false, usage, mods };
    }
    if (op === 'delay') {
      const ms = Math.round(num(s.ms, 0)); if (ms < 0 || ms > 65535) return null;
      return { op: 'delay', ms };
    }
    if (op === 'consumer' || op === 'system') {
      const usage = Math.round(num(s.usage, 0)); if (usage < 0 || usage > 65535) return null;
      return { op, down: s.down !== false, usage };
    }
    if (op === 'mouse') {
      const out = { op: 'mouse' };
      const has = (k) => Object.prototype.hasOwnProperty.call(s, k);
      if (has('buttons')) {
        const b = Math.round(num(s.buttons, 0)); if (b < 0 || b > 31) return null; out.buttons = b;
      }
      if (has('dx') || has('dy')) {
        const dx = Math.round(num(s.dx, 0)), dy = Math.round(num(s.dy, 0));
        if (dx < -128 || dx > 127 || dy < -128 || dy > 127) return null;
        out.dx = dx; out.dy = dy;
      }
      if (has('wheel')) {
        const w = Math.round(num(s.wheel, 0)); if (w < -128 || w > 127) return null; out.wheel = w;
      }
      if (!has('buttons') && !has('dx') && !has('wheel')) return null;
      return out;
    }
    if (op === 'end') return { op: 'end' };
    return null;
  }
  function kmacJsonImport() {
    if (!app.kmac) return;
    let data;
    try { data = JSON.parse($('kmac-json').value || ''); }
    catch (e) { toast('Некорректный JSON: ' + e.message, true); return; }
    let stepsIn, nameIn = null;
    if (Array.isArray(data)) stepsIn = data;
    else if (data && typeof data === 'object' && Array.isArray(data.steps)) {
      stepsIn = data.steps;
      if (typeof data.name === 'string') nameIn = data.name;
    } else { toast('Ожидается массив шагов или объект {"name":"...","steps":[...]}', true); return; }
    const caps = kmacCap();
    if (stepsIn.length > caps.max_steps) { toast('Слишком много шагов: ' + stepsIn.length + ' (максимум ' + caps.max_steps + ')', true); return; }
    const steps = [];
    for (let i = 0; i < stepsIn.length; i++) {
      const s = kmacSanitizeStep(stepsIn[i]);
      if (!s) { toast('Шаг #' + (i + 1) + ' некорректен или содержит недопустимые значения', true); return; }
      steps.push(s);
    }
    if (nameIn !== null) {
      if (utf8Len(nameIn) > caps.name_len) { toast('Название длиннее ' + caps.name_len + ' байт', true); return; }
      app.kmac.name = nameIn;
      $('kmac-name').value = nameIn;
    }
    if (app.kmacRecording) kmacRecordStop();
    app.kmac.steps = steps;
    renderKmacSteps();
    toast('Импортировано шагов: ' + steps.length + ' — нажмите «Сохранить в клавиатуру»');
  }

  /* ---------- keyboard macro live recording ---------- */
  function updateKmacRecordBtn() {
    const b = $('kmac-record'); if (!b) return;
    b.textContent = app.kmacRecording ? '■ Остановить запись' : '● Записать';
    b.classList.toggle('recording', !!app.kmacRecording);
  }
  function kmacRecordStop(msg) {
    if (!app.kmacRecording) return;
    app.kmacRecording = false;
    app.kmacRecMap = {};
    app.kmacRecMod = 0;
    app.kmacRecLast = 0;
    updateKmacRecordBtn();
    if (msg) toast(msg);
  }
  function toggleKmacRecord() {
    if (app.kmacRecording) { kmacRecordStop('Запись макроса остановлена'); return; }
    if (!app.kmac) return;
    app.kmacRecording = true;
    app.kmacRecLast = 0;
    app.kmacRecMod = 0;
    app.kmacRecMap = {};
    updateKmacRecordBtn();
    toast('Запись макроса: нажимайте клавиши; остановить — кнопка «Остановить запись»');
  }
  function kmacRecordPush(step, dt) {
    const caps = kmacCap();
    if (dt >= 25 && app.kmac.steps.length + 2 <= caps.max_steps) {
      app.kmac.steps.push({ op: 'delay', ms: Math.max(1, Math.min(65535, Math.round(dt))) });
    }
    if (app.kmac.steps.length >= caps.max_steps) {
      kmacRecordStop('Достигнут предел ' + caps.max_steps + ' шагов — запись остановлена');
      return false;
    }
    app.kmac.steps.push(step);
    renderKmacSteps();
    app.kmacRecLast = performance.now();
    return true;
  }
  function onKmacRecordKey(e, down) {
    if (!app.kmacRecording) return;
    e.preventDefault();
    e.stopPropagation();
    if (e.repeat) return;
    const code = e.code || '';
    const modBit = MOD_CODES[code];
    if (modBit) {
      if (down) app.kmacRecMod |= modBit;
      else app.kmacRecMod &= ~modBit;
      return;
    }
    const usage = CODE_USAGE[code];
    if (usage === undefined) return;
    const now = performance.now();
    const dt = app.kmacRecLast ? (now - app.kmacRecLast) : 0;
    if (down) {
      const mods = app.kmacRecMod;
      app.kmacRecMap[code] = mods;
      kmacRecordPush({ op: 'key', down: true, usage, mods }, dt);
    } else {
      if (!Object.prototype.hasOwnProperty.call(app.kmacRecMap, code)) return;
      const mods = app.kmacRecMap[code];
      delete app.kmacRecMap[code];
      kmacRecordPush({ op: 'key', down: false, usage, mods }, dt);
    }
  }

  /* ---------- lighting page ---------- */
  const LIGHT_FX_FALLBACK = [
    { id: 0, name: 'Статическая раскладка', desc: 'У каждой клавиши свой цвет.' },
    { id: 1, name: 'Отклик на нажатие', desc: 'Плавный переход от базового к активному цвету по глубине.' },
    { id: 2, name: 'Радужная волна', desc: 'Радуга бежит по клавиатуре.' },
    { id: 3, name: 'Дыхание', desc: 'Переливание между базовым и активным цветом.' },
    { id: 4, name: 'Градиент', desc: 'Переход слева направо между цветами.' },
    { id: 6, name: 'Шлейф нажатий', desc: 'Нажатая клавиша вспыхивает и плавно гаснет к базовому цвету.' },
    { id: 7, name: 'Аврора', desc: 'Плавные волны между базовым и активным цветом.' },
    { id: 8, name: 'Рябь', desc: 'Концентрические волны от центра с белыми гребнями.' },
    { id: 5, name: 'Выключено', desc: 'Подсветка выключена.' },
  ];
  function lightingDefs() {
    const l = app.profile && app.profile.ui && app.profile.ui.lighting;
    return { effects: (l && l.effects) || LIGHT_FX_FALLBACK, presets: (l && l.presets) || [] };
  }
  function rgbToHex(c) {
    return '#' + [c[0] || 0, c[1] || 0, c[2] || 0].map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, '0')).join('');
  }
  function hexToRgb(h) {
    const m = /^#?([0-9a-f]{6})$/i.exec(h || '');
    if (!m) return [0, 0, 0];
    const n = parseInt(m[1], 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  }
  function buildLtGrid() {
    buildKbLayout($('lt-grid'), 'ltcard-', (i, label) =>
      `<span class="kname">${label}</span><span class="kswatch" id="ltswatch-${i}"></span>`, selectLtKey);
    document.querySelectorAll('#lt-grid .kcard').forEach((el) => el.classList.add('lt-key'));
  }
  function renderLtColors() {
    if (!app.ltColors || app.ltColors.length < 80) return;
    const staticMode = app.lt && app.lt.effect === 0;
    for (let i = 0; i < 80; i++) {
      const col = app.ltColors[k2m(i)] || [0, 0, 0];
      const sw = $('ltswatch-' + i);
      if (sw) sw.style.background = `rgb(${col[0]},${col[1]},${col[2]})`;
      const card = $('ltcard-' + i);
      if (card) {
        if (staticMode) {
          card.style.background = `linear-gradient(180deg, rgba(${col[0]},${col[1]},${col[2]},.62), rgba(${col[0]},${col[1]},${col[2]},.28))`;
          card.style.borderColor = `rgba(${col[0]},${col[1]},${col[2]},.9)`;
        } else {
          card.style.background = '';
          card.style.borderColor = '';
        }
      }
    }
  }
  function ltKeyLabel(i) {
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || null;
    let label = null;
    if (layout) layout.forEach((row) => row.forEach((it) => { if (it.i === i) label = it.label; }));
    return label || keyName(i);
  }
  function ltDefaultColor(i) {
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || null;
    let x = 0, w = 1, found = false;
    if (layout) {
      for (const row of layout) {
        let cx = 0;
        for (const it of row) {
          if (it.gap) { cx += it.gap; continue; }
          if (it.i === i) { x = cx; w = it.w || 1; found = true; break; }
          cx += (it.w || 1);
        }
        if (found) break;
      }
    }
    const xb = Math.round(Math.min(15.999, x + w / 2) / 16 * 255);
    return [110 - Math.floor(110 * xb / 255), 40 + Math.floor(190 * xb / 255), 200 + Math.floor(55 * xb / 255)];
  }
  function fillLightingUi() {
    const cfg = app.lt; if (!cfg) return;
    const defs = lightingDefs();
    const sel = $('lt-effect');
    if (sel.options.length !== defs.effects.length) {
      sel.innerHTML = '';
      defs.effects.forEach((e) => {
        const o = document.createElement('option'); o.value = String(e.id); o.textContent = e.name; sel.appendChild(o);
      });
    }
    sel.value = String(cfg.effect);
    $('lt-bright-r').value = cfg.brightness; $('lt-bright-n').value = cfg.brightness;
    $('lt-speed-r').value = cfg.speed; $('lt-speed-n').value = cfg.speed;
    const h1 = rgbToHex(cfg.color1), h2 = rgbToHex(cfg.color2);
    $('lt-c1').value = h1; $('lt-c1-hex').textContent = h1.toUpperCase();
    $('lt-c2').value = h2; $('lt-c2-hex').textContent = h2.toUpperCase();
    const flags = Number(cfg.flags) || 0;
    $('lt-flag-caps').checked = !!(flags & 1);
    $('lt-flag-fn').checked = !!(flags & 2);
    $('lt-flag-profile').checked = !!(flags & 4);
    const eff = defs.effects.find((x) => x.id === cfg.effect);
    $('lt-effect-desc').textContent = eff ? (eff.desc || '') : '';
    renderLtColors();
  }
  function buildLtPresets() {
    const box = $('lt-presets'); if (!box) return;
    box.innerHTML = '';
    const defs = lightingDefs();
    (defs.presets || []).forEach((p) => {
      const b = document.createElement('button'); b.className = 'small';
      const sw = document.createElement('span'); sw.className = 'sw';
      sw.style.background = `linear-gradient(135deg, rgb(${p.color1.join(',')}), rgb(${p.color2.join(',')}))`;
      b.appendChild(sw); b.appendChild(document.createTextNode(p.name));
      b.addEventListener('click', () => {
        $('lt-c1').value = rgbToHex(p.color1); $('lt-c1-hex').textContent = rgbToHex(p.color1).toUpperCase();
        $('lt-c2').value = rgbToHex(p.color2); $('lt-c2-hex').textContent = rgbToHex(p.color2).toUpperCase();
        queueLighting({ color1: p.color1, color2: p.color2 });
      });
      box.appendChild(b);
    });
  }
  async function loadLtColors() {
    const pc = await api('/api/lighting/perkey');
    if (pc && pc.ok) { app.ltColors = pc.colors; renderLtColors(); }
    else if (pc) toast('Цвета клавиш: ' + (pc.error || 'ошибка'), true);
  }
  async function loadLightingPage() {
    if (!$('lt-grid').children.length) buildLtGrid();
    buildLtPresets();
    await loadLtColors();
    const r = await api('/api/lighting');
    if (r && r.ok) { app.lt = r; app.ltPollAt = Date.now(); fillLightingUi(); $('lt-info').textContent = ''; }
    else if (r) toast('Подсветка: ' + (r.error || 'ошибка'), true);
    if (app.ltSelKey >= 0) selectLtKey(app.ltSelKey);
    await pollKeysOnce();
  }
  function ltValuesEqual(a, b) {
    if (Array.isArray(a) || Array.isArray(b)) {
      if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false;
      for (let i = 0; i < a.length; i++) if (Number(a[i]) !== Number(b[i])) return false;
      return true;
    }
    return Number(a) === Number(b);
  }
  function ltStateKey(c) {
    if (!c) return '';
    return JSON.stringify([c.effect, c.brightness, c.speed, c.color1, c.color2, c.flags]);
  }
  /* Stale-controls guard: while the lighting page sits idle (no pending local edit), re-read
   * the real keyboard state; if it changed via Fn keys/profile/another client, refresh the
   * controls so a later interaction never posts values from an old snapshot. */
  async function refreshLightingState(force) {
    if (!app.lt || app.activePage !== 'lighting') return;
    if (app.ltPending || app.ltSaveTimer) return;
    const now = Date.now();
    if (!force && (now - (app.ltPollAt || 0)) < 1500) return;
    app.ltPollAt = now;
    const r = await api('/api/lighting');
    if (!r || !r.ok) return;
    if (app.ltPending || app.ltSaveTimer) return;   /* user edited while request was in flight */
    if (ltStateKey(r) !== ltStateKey(app.lt)) {
      app.lt = r;
      fillLightingUi();
      $('lt-info').textContent = 'обновлено с клавиатуры';
    }
  }
  function queueLighting(patch) {
    if (!app.lt || !patch) return;
    /* Only queue actual changes vs the last known device state (ignores no-op/programmatic
     * events and prevents a stale control from re-sending its old value). */
    const effective = {};
    for (const k of Object.keys(patch)) {
      if (!ltValuesEqual(patch[k], app.lt[k])) effective[k] = patch[k];
    }
    if (!Object.keys(effective).length) return;
    app.lt = Object.assign({}, app.lt, effective);   /* optimistic: next queued patch sees fresh state */
    app.ltPending = Object.assign(app.ltPending || {}, effective);
    if (app.ltSaveTimer) clearTimeout(app.ltSaveTimer);
    $('lt-info').textContent = 'применяется…';
    app.ltSaveTimer = setTimeout(async () => {
      const body = app.ltPending || {}; app.ltPending = null; app.ltSaveTimer = null;
      const r = await post('/api/lighting', body);
      if (r && r.ok) {
        const hadMore = !!(app.ltPending || app.ltSaveTimer);
        app.lt = Object.assign({}, app.lt, r);
        if (!hadMore) {
          fillLightingUi();
          $('lt-info').textContent = 'применено · сохранение во flash…';
        }
      } else {
        $('lt-info').textContent = 'ошибка';
        toast('Подсветка: ' + ((r && r.error) || 'ошибка'), true);
      }
    }, 160);
  }
  function selectLtKey(i) {
    app.ltSelKey = i;
    document.querySelectorAll('#lt-grid .kcard').forEach((el) => el.classList.remove('selected'));
    const el = $('ltcard-' + i); if (el) el.classList.add('selected');
    $('lt-key-empty').hidden = true; $('lt-key-body').hidden = false;
    $('lt-key-title').textContent = `Клавиша «${ltKeyLabel(i)}» (#${i})`;
    const col = (app.ltColors && app.ltColors[k2m(i)]) || [0, 0, 0];
    $('lt-key-color').value = rgbToHex(col);
    $('lt-key-hex').textContent = rgbToHex(col).toUpperCase();
  }
  async function ltApplyKeyColor() {
    if (app.ltSelKey < 0) return;
    const i = app.ltSelKey, m = k2m(i);
    const col = hexToRgb($('lt-key-color').value);
    const r = await post('/api/lighting/perkey', { index: m, color: col });
    if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет ответа'), true); return; }
    app.ltColors[m] = col; renderLtColors();
    $('lt-key-hex').textContent = rgbToHex(col).toUpperCase();
    $('lt-info').textContent = 'цвет клавиши применён · сохранение во flash…';
  }
  async function ltFillAll() {
    if (app.ltSelKey < 0) return;
    const col = hexToRgb($('lt-key-color').value);
    const colors = [];
    for (let i = 0; i < 80; i++) colors.push(col.slice());
    const r = await post('/api/lighting/perkey', { colors });
    if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет ответа'), true); return; }
    app.ltColors = colors; renderLtColors();
    $('lt-info').textContent = 'все клавиши залиты · сохранение во flash…';
    toast('Все клавиши залиты цветом ' + rgbToHex(col).toUpperCase());
  }
  async function ltKeyDefault() {
    if (app.ltSelKey < 0) return;
    const i = app.ltSelKey, m = k2m(i);
    const col = ltDefaultColor(i);
    const r = await post('/api/lighting/perkey', { index: m, color: col });
    if (!r || !r.ok) { toast('Ошибка: ' + ((r && r.error) || 'нет ответа'), true); return; }
    app.ltColors[m] = col; renderLtColors();
    $('lt-key-color').value = rgbToHex(col); $('lt-key-hex').textContent = rgbToHex(col).toUpperCase();
    $('lt-info').textContent = 'цвет по умолчанию · сохранение во flash…';
  }

  /* ---------- virtual analog axes page ---------- */
  const AXIS_TARGET_NAMES = ['Mouse X', 'Mouse Y', 'Mouse wheel', 'Gamepad X', 'Gamepad Y', 'Gamepad Z', 'Gamepad Rz'];
  const AXIS_CURVE_NAMES = ['Линейная', 'Мягкая', 'Жёсткая', 'S-кривая'];
  function axVal(slot, suffix) { return $('ax' + slot + '-' + suffix); }
  function buildAxisCards() {
    const box = $('axes-list'); if (!box || box.children.length) return;
    const layout = (app.profile && app.profile.ui && app.profile.ui.layout) || [];
    const keys = layout.flatMap((row) => row.filter((it) => !it.gap && it.i !== undefined));
    box.innerHTML = '';
    for (let slot = 0; slot < 4; slot++) {
      const card = document.createElement('div');
      card.className = 'card';
      card.innerHTML =
        `<div class="row wrap" style="justify-content:space-between;align-items:center">
           <b>Ось ${slot + 1}</b>
           <label class="lt-inline"><input type="checkbox" id="ax${slot}-enabled"> включена</label>
         </div>
         <div class="ke-rt-grid">
           <label class="field">Клавиша-источник <select id="ax${slot}-source"></select></label>
           <label class="field">Назначение <select id="ax${slot}-target"></select></label>
           <label class="field">Мёртвая зона, мм <input id="ax${slot}-dz" type="number" min="0" max="4" step="0.05"></label>
           <label class="field">Диапазон насыщения, мм <input id="ax${slot}-range" type="number" min="0.05" max="4" step="0.05"></label>
           <label class="field">Кривая <select id="ax${slot}-curve"></select></label>
           <label class="field">Макс. выход (1..127) <input id="ax${slot}-max" type="number" min="1" max="127" step="1"></label>
         </div>
         <div class="row wrap">
           <label class="lt-inline"><input type="checkbox" id="ax${slot}-invert"> инвертировать</label>
           <button id="ax${slot}-save" class="primary small">Применить и сохранить</button>
           <span id="ax${slot}-live" class="muted small mono">—</span>
         </div>`;
      box.appendChild(card);
      const src = axVal(slot, 'source');
      const optNone = document.createElement('option'); optNone.value = '255'; optNone.textContent = '— нет —'; src.appendChild(optNone);
      keys.forEach((it) => {
        const o = document.createElement('option'); o.value = String(it.i); o.textContent = `${it.label} (#${it.i})`; src.appendChild(o);
      });
      const tgt = axVal(slot, 'target');
      AXIS_TARGET_NAMES.forEach((name, id) => {
        const o = document.createElement('option'); o.value = String(id); o.textContent = name; tgt.appendChild(o);
      });
      const crv = axVal(slot, 'curve');
      AXIS_CURVE_NAMES.forEach((name, id) => {
        const o = document.createElement('option'); o.value = String(id); o.textContent = name; crv.appendChild(o);
      });
      axVal(slot, 'save').addEventListener('click', () => saveAxis(slot));
    }
  }
  function fillAxisCard(slot, c) {
    c = c || { enabled: 0, source: 255, target: 0, deadzone: 100, range: 1200, curve: 0, invert: 0, max_output: 16 };
    axVal(slot, 'enabled').checked = !!c.enabled;
    axVal(slot, 'source').value = String(c.source);
    axVal(slot, 'target').value = String(c.target);
    axVal(slot, 'dz').value = (Number(c.deadzone) / 400).toFixed(2);
    axVal(slot, 'range').value = (Number(c.range) / 400).toFixed(2);
    axVal(slot, 'curve').value = String(c.curve);
    axVal(slot, 'invert').checked = !!c.invert;
    axVal(slot, 'max').value = String(c.max_output);
    axVal(slot, 'live').textContent = '—';
  }
  function readAxisForm(slot) {
    const dz = Math.max(0, Math.min(4, Number(axVal(slot, 'dz').value) || 0));
    const rng = Math.max(0.05, Math.min(4, Number(axVal(slot, 'range').value) || 0));
    return {
      index: slot,
      enabled: axVal(slot, 'enabled').checked ? 1 : 0,
      source: Number(axVal(slot, 'source').value),
      target: Number(axVal(slot, 'target').value),
      deadzone: Math.round(dz * 400),
      range: Math.round(rng * 400),
      curve: Number(axVal(slot, 'curve').value),
      invert: axVal(slot, 'invert').checked ? 1 : 0,
      max_output: Math.max(1, Math.min(127, Math.round(Number(axVal(slot, 'max').value) || 1))),
    };
  }
  async function loadAxesPage() {
    buildAxisCards();
    const r = await api('/api/axes');
    if (r && r.ok) {
      app.axes = r.axes || [];
      for (let s = 0; s < 4; s++) fillAxisCard(s, app.axes[s]);
      $('axes-info').textContent = '4 оси · общие для профилей';
    } else if (r) toast('Оси: ' + (r.error || 'ошибка'), true);
    await pollKeysOnce();
  }
  function updateAxesLive(s) {
    for (let slot = 0; slot < 4; slot++) {
      const cfg = readAxisForm(slot), el = axVal(slot, 'live'); if (!el) continue;
      if (!cfg.enabled) { el.textContent = 'выключена'; continue; }
      if (cfg.source >= 80) { el.textContent = 'источник не выбран'; continue; }
      const depth = (s.depths && s.depths[cfg.source]) || 0;
      const tname = AXIS_TARGET_NAMES[cfg.target] || '?';
      if (depth <= cfg.deadzone || cfg.range <= cfg.deadzone) {
        el.textContent = `глубина ${depth} · в мёртвой зоне`;
        continue;
      }
      let x = (depth - cfg.deadzone) * 1600 / (cfg.range - cfg.deadzone);
      x = Math.max(0, Math.min(1600, x));
      const lev = curveEffective(x, cfg.curve);
      const out = Math.round(lev * cfg.max_output / 1600);
      const signed = cfg.invert ? -out : out;
      el.textContent = cfg.target <= 2
        ? `глубина ${depth} → ${tname}: ${signed} ед/тик`
        : `глубина ${depth} → ${tname}: ${signed}`;
    }
  }
  async function saveAxis(slot) {
    const cfg = readAxisForm(slot);
    const r = await post('/api/axis', cfg);
    if (r && r.ok) {
      app.axes[slot] = r.axis;
      fillAxisCard(slot, r.axis);
      toast(`Ось ${slot + 1} сохранена во flash`);
    } else {
      toast('Ось: ' + ((r && r.error) || 'ошибка'), true);
    }
  }

  /* ---------- overview actions ---------- */
  async function loadUsbPoll() {
    const sel = $('usb-poll-mode'); const info = $('usb-poll-info');
    if (!sel) return;
    const r = await api('/api/usb_poll');
    if (!r || !r.ok) {
      if (info) info.textContent = 'недоступно: ' + ((r && r.error) || 'ошибка');
      return;
    }
    if (Array.isArray(r.modes) && r.modes.length) {
      sel.innerHTML = r.modes.map((m) => `<option value="${m.mode}">${m.label}</option>`).join('');
    }
    sel.value = String(r.mode);
    if (info) {
      info.textContent = `активно: ${r.hz} Гц · HS bInterval ${r.hs_interval} · FS bInterval ${r.fs_interval}`;
    }
  }
  async function applyUsbPoll() {
    const sel = $('usb-poll-mode'); const info = $('usb-poll-info');
    if (!sel) return;
    const mode = Number(sel.value);
    if (!confirm('Сменить частоту опроса USB на «' + sel.options[sel.selectedIndex].text + '»? Клавиатура перезагрузится и переподключится.')) return;
    if (info) info.textContent = 'сохранение и перезагрузка…';
    if ($('usb-poll-apply')) $('usb-poll-apply').disabled = true;
    const r = await post('/api/usb_poll', { mode });
    if (!r || !r.ok) {
      if ($('usb-poll-apply')) $('usb-poll-apply').disabled = false;
      if (info) info.textContent = 'Ошибка';
      toast('USB polling: ' + ((r && r.error) || 'ошибка'), true);
      return;
    }
    toast(`USB polling: режим ${r.hz} Гц сохранён, перезагрузка…`);
    setTimeout(async () => { await refreshStatus(); await loadUsbPoll(); if ($('usb-poll-apply')) $('usb-poll-apply').disabled = false; }, 2800);
  }
  async function doPing() {
    const bytes = [0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77];
    const r = await post('/api/ping', { data: bytesToHex(bytes) });
    if (r.ok) toast('PING OK: ' + r.data); else toast('PING: ' + r.error, true);
  }
  async function doRead() {
    const addr = parseAddr($('mem-addr').value);
    const len = parseInt($('mem-len').value, 10);
    if (addr === null) { toast('Некорректный адрес', true); return; }
    if (!(len >= 1 && len <= 48)) { toast('Длина 1..48', true); return; }
    const out = $('mem-out'); out.textContent = 'чтение…';
    const r = await post('/api/read', { addr: hex32(addr), len });
    if (!r.ok) { out.textContent = 'Ошибка: ' + r.error; return; }
    out.textContent = dumpHex(addr, hexToBytes(r.data) || []);
  }
  async function doReboot() {
    if (!confirm('Перезагрузить устройство? (trial-флаг уже сброшен, прошивка останется нашей)')) return;
    const r = await post('/api/reboot');
    toast(r.ok ? 'Команда перезагрузки отправлена' : 'Ошибка: ' + r.error, !r.ok);
    setTimeout(refreshStatus, 1500);
  }
  async function doEnterBoot() {
    if (!confirm('Войти в загрузчик (Upgrader 0x211B)? Прошивка запускаться не будет, пока не прошьёте образ через glw_flash.py.')) return;
    const r = await post('/api/enter_boot');
    toast(r.ok ? 'Устройство переходит в Upgrader…' : 'Ошибка: ' + r.error, !r.ok);
    setTimeout(refreshStatus, 1500);
  }

  /* ---------- raw console ---------- */
  function rawLog(line) {
    const el = $('raw-log'); el.textContent += (el.textContent ? '\n' : '') + line; el.scrollTop = el.scrollHeight;
  }
  async function sendRaw(cmdStr, dataStr) {
    const cmdNum = parseAddr(cmdStr);
    if (cmdNum === null || cmdNum > 255) { toast('cmd должен быть 0..255', true); return; }
    const bytes = dataStr ? hexToBytes(dataStr) : [];
    if (bytes === null) { toast('data: некорректный hex', true); return; }
    rawLog(`> cmd=${cmdNum} data=${bytesToHex(bytes) || '(нет)'}`);
    const r = await post('/api/raw', { cmd: cmdNum, data: bytesToHex(bytes) });
    if (r.ok) rawLog(`< ${r.reply}`); else { rawLog(`! ${r.error}`); toast('Ошибка: ' + r.error, true); }
  }

  /* ---------- init / bindings ---------- */
  function setupProfileUi(profile) {
    $('profile-name').textContent = profile.name || profile.id || 'устройство';
    $('profile-desc').textContent = profile.description || '';
    document.title = 'cfgd — ' + (profile.name || profile.id || '');
    $('api-base').textContent = location.origin;
    const cmds = (profile.protocol && profile.protocol.commands) || {};
    const examples = [
      `GET  ${location.origin}/api/status`,
      `GET  ${location.origin}/api/keys/state`,
      `GET  ${location.origin}/api/keys/config`,
      `GET  ${location.origin}/api/keymap?layer=0`,
      `POST ${location.origin}/api/keys/config   {"index":0,"act":300,"rel":120,"range":1850}`,
      `POST ${location.origin}/api/keymap        {"layer":0,"first":0,"actions":[[16,0,20]]}`,
      `GET  ${location.origin}/api/lighting`,
      `POST ${location.origin}/api/lighting      {"effect":1,"brightness":80,"speed":50,"color2":[0,220,255]}`,
      `POST ${location.origin}/api/lighting/perkey {"index":0,"color":[255,0,0]}`,
      `POST ${location.origin}/api/keys/calibrate`,
      `POST ${location.origin}/api/raw           {"cmd":${cmds.get_info ?? 1},"data":""}`,
      `POST ${location.origin}/api/reboot`,
      `POST ${location.origin}/api/enter_boot`,
      ``,
      `Авторизация API: заголовок  X-CFGD-Token: <токен>  (или ?token=<токен>).`,
      `Токен хранится в файле token.txt рядом с cfgd.exe.`,
    ].join('\n');
    $('api-examples').textContent = examples;

    const presets = (profile.ui && profile.ui.memory_presets) || [];
    const box = $('mem-presets'); box.innerHTML = '';
    presets.forEach((p) => {
      const b = document.createElement('button'); b.className = 'small'; b.textContent = p.label || (p.addr + ' / ' + p.len);
      b.addEventListener('click', () => { $('mem-addr').value = p.addr; $('mem-len').value = p.len; doRead(); });
      box.appendChild(b);
    });
    const rbox = $('raw-presets'); rbox.innerHTML = '';
    Object.keys(cmds).forEach((name) => {
      const b = document.createElement('button'); b.className = 'small';
      b.textContent = `${name} (0x${Number(cmds[name]).toString(16)})`;
      b.addEventListener('click', () => {
        $('raw-cmd').value = '0x' + Number(cmds[name]).toString(16);
        if (name === 'enter_boot' || name === 'reboot') { if (!confirm('Команда ' + name + ' перезагрузит устройство. Продолжить?')) return; }
        sendRaw($('raw-cmd').value, $('raw-data').value);
      });
      rbox.appendChild(b);
    });
  }

  /* ---------- Lua scripts page ---------- */
  function stopScriptsPolling() {
    if (app.scriptsTimer) { clearInterval(app.scriptsTimer); app.scriptsTimer = null; }
  }
  function startScriptsPolling() {
    stopScriptsPolling();
    app.scriptsTimer = setInterval(refreshScriptStatus, 500);
  }
  async function refreshScriptStatus() {
    const st = await api('/api/scripts/status');
    const el = $('sc-status'); if (!el) return;
    if (!st || !st.ok) { el.textContent = 'нет связи с сервером'; el.className = 'small sc-err'; return; }
    app.scRunning = !!st.running;
    if (st.running) {
      el.textContent = `выполняется: ${st.name} · ${Number(st.fps || 0).toFixed(1)} кадр/с`;
      el.className = 'small sc-ok';
    } else if (st.error) {
      el.textContent = 'ошибка: ' + st.error;
      el.className = 'small sc-err';
    } else {
      el.textContent = 'остановлен';
      el.className = 'muted small';
    }
  }
  async function loadScriptsList(selectName) {
    const r = await api('/api/scripts');
    const sel = $('sc-list'); if (!sel) return;
    app.scripts = (r && r.ok && r.scripts) ? r.scripts : [];
    sel.innerHTML = '';
    app.scripts.forEach((n) => {
      const o = document.createElement('option'); o.value = n; o.textContent = n; sel.appendChild(o);
    });
    if (selectName && app.scripts.includes(selectName)) sel.value = selectName;
    else if (app.scCurrent && app.scripts.includes(app.scCurrent)) sel.value = app.scCurrent;
    const cur = sel.value;
    if (cur) await loadScript(cur);
  }
  function renderScriptParams(defs) {
    const box = $('sc-params'); if (!box) return;
    box.innerHTML = '';
    app.scParams = defs || [];
    app.scParams.forEach((p) => {
      const lab = document.createElement('label'); lab.className = 'sc-param';
      const step = p.step > 0 ? p.step : ((p.max - p.min) / 100 || 0.1);
      const title = document.createElement('span');
      title.textContent = p.label || p.name;
      const range = document.createElement('input'); range.type = 'range';
      range.min = p.min; range.max = p.max; range.step = step; range.value = p.def; range.dataset.pname = p.name;
      const val = document.createElement('span'); val.className = 'sc-val'; val.textContent = String(p.def);
      range.addEventListener('input', () => { val.textContent = Number(range.value).toFixed(2).replace(/\.00$/, ''); });
      range.addEventListener('change', () => { if (app.scRunning) runScript(); });
      lab.appendChild(title); lab.appendChild(range); lab.appendChild(val);
      box.appendChild(lab);
    });
  }
  function collectScriptParams() {
    const out = {};
    document.querySelectorAll('#sc-params input[type=range]').forEach((el) => { out[el.dataset.pname] = Number(el.value); });
    return out;
  }
  async function loadScript(name) {
    app.scCurrent = name;
    const f = await api('/api/scripts/file?name=' + encodeURIComponent(name));
    if (!f || !f.ok) { toast('Скрипт: ' + ((f && f.error) || 'не найден'), true); return; }
    $('sc-name').value = name;
    $('sc-source').value = f.source || '';
    const pr = await post('/api/scripts/params', { name });
    if (pr && pr.ok) renderScriptParams(pr.params);
    else { renderScriptParams([]); if (pr && pr.error) $('sc-info').textContent = pr.error; }
  }
  async function loadScriptsPage() {
    await loadScriptsList();
    await refreshScriptStatus();
    startScriptsPolling();
  }
  async function runScript() {
    const name = $('sc-list').value;
    if (!name) { toast('Нет скриптов в папке scripts/', true); return; }
    const r = await post('/api/scripts/run', { name, params: collectScriptParams() });
    if (!r || !r.ok) { toast('Скрипт: ' + ((r && r.error) || 'ошибка'), true); $('sc-status').textContent = 'ошибка: ' + ((r && r.error) || '?'); $('sc-status').className = 'small sc-err'; return; }
    app.scRunning = true;
    toast('Lua-эффект запущен: ' + name);
    await refreshScriptStatus();
  }
  async function stopScript() {
    await post('/api/scripts/stop', {});
    app.scRunning = false;
    toast('Lua-эффект остановлен');
    await refreshScriptStatus();
  }
  async function saveScript() {
    const name = ($('sc-name').value || '').trim();
    if (!/^[A-Za-z0-9_-]{1,48}$/.test(name)) { toast('Имя файла: буквы, цифры, _ и - (до 48)', true); return; }
    const r = await post('/api/scripts/file', { name, source: $('sc-source').value });
    if (!r || !r.ok) { toast('Сохранение: ' + ((r && r.error) || 'ошибка'), true); return; }
    toast('Скрипт сохранён: ' + name);
    await loadScriptsList(name);
  }
  function newScript() {
    stopScript();
    app.scCurrent = '';
    $('sc-name').value = 'my_effect';
    $('sc-source').value = `-- My Lua effect\nparams = {\n  speed = { min = 0.2, max = 3, default = 1, step = 0.1, label = "Скорость" },\n}\n\nfunction frame(ctx)\n  local p = ctx.param\n  for _, k in ipairs(ctx.keys) do\n    local hue = (k.x * 24 + ctx.t * 60 * p.speed) % 360\n    local r, g, b = hsv(hue, 0.9, 0.7)\n    if k.pressed then r, g, b = 255, 255, 255 end\n    ctx.set(k.index, r, g, b)\n  end\nend\n`;
    renderScriptParams([]);
    $('sc-list').value = '';
    toast('Введите имя и нажмите «Сохранить»');
  }

  /* ---------- in-window key combination capture (waits until all keys are released) ---------- */
  const MOD_CODES = {
    ControlLeft: 0x01, ControlRight: 0x10, ShiftLeft: 0x02, ShiftRight: 0x20,
    AltLeft: 0x04, AltRight: 0x40, MetaLeft: 0x08, MetaRight: 0x80,
  };
  const CODE_USAGE = {
    Escape: 0x29,
    Digit1: 0x1E, Digit2: 0x1F, Digit3: 0x20, Digit4: 0x21, Digit5: 0x22,
    Digit6: 0x23, Digit7: 0x24, Digit8: 0x25, Digit9: 0x26, Digit0: 0x27,
    Minus: 0x2D, Equal: 0x2E, Backspace: 0x2A, Tab: 0x2B,
    KeyQ: 0x14, KeyW: 0x1A, KeyE: 0x08, KeyR: 0x15, KeyT: 0x17, KeyY: 0x1C, KeyU: 0x18,
    KeyI: 0x0C, KeyO: 0x12, KeyP: 0x13, BracketLeft: 0x2F, BracketRight: 0x30, Backslash: 0x31,
    KeyA: 0x04, KeyS: 0x16, KeyD: 0x07, KeyF: 0x09, KeyG: 0x0A, KeyH: 0x0B, KeyJ: 0x0D,
    KeyK: 0x0E, KeyL: 0x0F, Semicolon: 0x33, Quote: 0x34, Backquote: 0x35, Enter: 0x28,
    KeyZ: 0x1D, KeyX: 0x1B, KeyC: 0x06, KeyV: 0x19, KeyB: 0x05, KeyN: 0x11, KeyM: 0x10,
    Comma: 0x36, Period: 0x37, Slash: 0x38, Space: 0x2C, CapsLock: 0x39,
    F1: 0x3A, F2: 0x3B, F3: 0x3C, F4: 0x3D, F5: 0x3E, F6: 0x3F,
    F7: 0x40, F8: 0x41, F9: 0x42, F10: 0x43, F11: 0x44, F12: 0x45,
    PrintScreen: 0x46, ScrollLock: 0x47, Pause: 0x48, Insert: 0x49, Home: 0x4A, PageUp: 0x4B,
    Delete: 0x4C, End: 0x4D, PageDown: 0x4E, ArrowRight: 0x4F, ArrowLeft: 0x50,
    ArrowDown: 0x51, ArrowUp: 0x52, NumLock: 0x53, NumpadDivide: 0x54, NumpadMultiply: 0x55,
    NumpadSubtract: 0x56, NumpadAdd: 0x57, NumpadEnter: 0x58,
    Numpad1: 0x59, Numpad2: 0x5A, Numpad3: 0x5B, Numpad4: 0x5C, Numpad5: 0x5D,
    Numpad6: 0x5E, Numpad7: 0x5F, Numpad8: 0x60, Numpad9: 0x61, Numpad0: 0x62,
    NumpadDecimal: 0x63, IntlBackslash: 0x64, ContextMenu: 0x65,
  };
  const MEDIA_KEY_CODES = {
    MediaPlayPause: 0xCD, MediaTrackNext: 0xB5, MediaTrackPrevious: 0xB6,
    MediaStop: 0xB7, AudioVolumeUp: 0xE9, AudioVolumeDown: 0xEA, AudioVolumeMute: 0xE2,
  };
  function startComboCapture() {
    app.captureArmed = false; $('km-capture-hint').hidden = true;
    app.comboCapture = true;
    app.comboHeld = new Set();
    app.comboMods = 0; app.comboUsage = 0; app.comboMedia = 0; app.comboType = 0x10;
    $('km-combo').textContent = 'Отмена захвата';
    $('km-combo').classList.add('active');
    $('km-combo-hint').hidden = false;
    toast('Захват комбинации: нажмите клавиши и отпустите все…');
  }
  function cancelComboCapture(silent) {
    app.comboCapture = false;
    app.comboHeld = new Set();
    $('km-combo').textContent = 'Ввести комбинацию';
    $('km-combo').classList.remove('active');
    $('km-combo-hint').hidden = true;
    if (!silent) toast('Захват комбинации отменён');
  }
  function finishComboCapture() {
    const mods = app.comboMods, usage = app.comboUsage, media = app.comboMedia, type = app.comboType;
    cancelComboCapture(true);
    if (type === 0x30 && media) {
      app.editor = Object.assign({}, app.editor, { type: 0x30, mods: 0, usage: 0, media });
      $('km-type').value = '30';
      readEditorToUi();
      toast('Захвачено: ' + actionLabel([0x30, media & 0xFF, (media >> 8) & 0xFF]));
      return;
    }
    if (!usage && !mods) { toast('Ничего не захвачено', true); return; }
    if (usage) {
      const sel = $('km-usage');
      if (!Array.from(sel.options).some((o) => o.value === String(usage))) {
        const o = document.createElement('option'); o.value = String(usage);
        o.textContent = `${usageName(usage)} (0x${usage.toString(16)})`;
        sel.appendChild(o);
      }
    }
    app.editor = Object.assign({}, app.editor, { type: 0x10, mods, usage });
    $('km-type').value = '10';
    readEditorToUi();
    toast('Захвачено: ' + actionLabel([0x10, mods, usage]));
  }
  function onComboKeyDown(e) {
    if (!app.comboCapture) return;
    e.preventDefault(); e.stopPropagation();
    if (e.repeat) return;
    const id = e.code || e.key;
    if (e.code === 'Escape' && app.comboHeld.size === 0 && app.comboMods === 0 && !app.comboUsage && !app.comboMedia) {
      cancelComboCapture();
      return;
    }
    app.comboHeld.add(id);
    const mb = MOD_CODES[e.code];
    if (mb) { app.comboMods |= mb; return; }
    const media = MEDIA_KEY_CODES[e.key] || MEDIA_KEY_CODES[e.code];
    if (media) { app.comboType = 0x30; app.comboMedia = media; app.comboUsage = 0; return; }
    const u = CODE_USAGE[e.code];
    if (u) { app.comboType = 0x10; app.comboUsage = u; app.comboMedia = 0; }
  }
  function onComboKeyUp(e) {
    if (!app.comboCapture) return;
    e.preventDefault(); e.stopPropagation();
    const id = e.code || e.key;
    if (!app.comboHeld.has(id)) return;
    app.comboHeld.delete(id);
    if (app.comboHeld.size === 0) finishComboCapture();
  }

  /* ---------- mouse page (MCHOSE A7 Ultra) ---------- */
  const MOUSE_BTN_NAMES = ['Левая кнопка', 'Средняя (колесо)', 'Правая кнопка', 'Боковая «Вперёд»', 'Боковая «Назад»', 'Кнопка DPI'];
  const MOUSE_FUNC_OPTS = [
    [0x010000, 'ЛКМ'], [0x020000, 'ПКМ'], [0x040000, 'Средняя кнопка (колесо)'],
    [0x100000, 'Вперёд'], [0x080000, 'Назад'], [0x000200, 'Прокрутка вверх'], [0x00FE00, 'Прокрутка вниз'],
  ];
  const MOUSE_MEDIA_OPTS = [
    [0xE90000, 'Громкость +'], [0xEA0000, 'Громкость −'], [0xE20000, 'Выключить звук'],
    [0xCD0000, 'Воспроизведение / пауза'], [0xB60000, 'Предыдущий трек'],
    [0xB50000, 'Следующий трек'], [0xB70000, 'Стоп'],
  ];
  const MOUSE_DPI_OPTS = [[0x020000, 'DPI +'], [0x030000, 'DPI −'], [0x010000, 'Переключение DPI (по кругу)']];
  const MOUSE_PROFILE_OPTS = [
    [0x010000, 'Профиль 1'], [0x020000, 'Профиль 2'], [0x030000, 'Профиль 3'],
    [0x040000, 'Следующий профиль (по кругу)'], [0x040100, 'Предыдущий профиль (по кругу)'],
  ];
  function mouseKindOfVal(opts, v) { return opts.find((o) => o[0] === (v >>> 0)) ? true : false; }
  function mouseBtnKind(b) {
    if (!b) return 'default';
    const v = parseInt(b.value_hex, 16) >>> 0;
    if (b.type === 0) return 'default';
    if (b.type === 9) return 'disable';
    if (b.type === 1) return mouseKindOfVal(MOUSE_FUNC_OPTS, v) ? 'mouse' : 'raw';
    if (b.type === 2) return 'key';
    if (b.type === 3) return mouseKindOfVal(MOUSE_MEDIA_OPTS, v) ? 'media' : 'raw';
    if (b.type === 5) return mouseKindOfVal(MOUSE_DPI_OPTS, v) ? 'dpi' : 'raw';
    if (b.type === 10) return mouseKindOfVal(MOUSE_PROFILE_OPTS, v) ? 'profile' : 'raw';
    if (b.type === 4) return 'macro';
    return 'raw';
  }
  function mouseKeyLabel(mods, usage) {
    const m = [];
    if (mods & 1) m.push('Ctrl'); if (mods & 2) m.push('Shift'); if (mods & 4) m.push('Alt'); if (mods & 8) m.push('Win');
    return (m.length ? m.join('+') + '+' : '') + (usage ? usageName(usage) : '—');
  }
  function mouseBtnLabel(b) {
    const kind = mouseBtnKind(b);
    const v = parseInt(b.value_hex, 16) >>> 0;
    const by = (opts) => (opts.find((o) => o[0] === v) || [0, b.value_hex])[1];
    switch (kind) {
      case 'default': return 'по умолчанию';
      case 'disable': return 'отключена';
      case 'mouse': return by(MOUSE_FUNC_OPTS);
      case 'key': return mouseKeyLabel((v >>> 16) & 0xFF, (v >>> 8) & 0xFF);
      case 'media': return by(MOUSE_MEDIA_OPTS);
      case 'dpi': return by(MOUSE_DPI_OPTS);
      case 'profile': return by(MOUSE_PROFILE_OPTS);
      case 'macro': return b.macro_name ? ('макрос «' + b.macro_name + '»') : 'макрос';
      default: return 'тип ' + b.type + ' / ' + b.value_hex;
    }
  }
  function mouseFillSelect(sel, opts, val) {
    opts.forEach(([v, label]) => { const o = document.createElement('option'); o.value = String(v); o.textContent = label; sel.appendChild(o); });
    sel.value = String(opts.some((o) => o[0] === (val >>> 0)) ? (val >>> 0) : opts[0][0]);
  }
  function renderMouseBtnDetail(i) {
    const s = app.mouse; if (!s) return;
    const b = s.buttons[i];
    const curKind = mouseBtnKind(b);
    const curVal = parseInt(b.value_hex, 16) >>> 0;
    const kind = $('mbtn-type-' + i).value;
    const box = $('mbtn-detail-' + i);
    box.innerHTML = '';
    const initVal = (curKind === kind) ? curVal : null;
    if (kind === 'mouse' || kind === 'media' || kind === 'dpi' || kind === 'profile') {
      const sel = document.createElement('select');
      sel.id = { mouse: 'mbtn-mouse-', media: 'mbtn-media-', dpi: 'mbtn-dpi-', profile: 'mbtn-prof-' }[kind] + i;
      const opts = { mouse: MOUSE_FUNC_OPTS, media: MOUSE_MEDIA_OPTS, dpi: MOUSE_DPI_OPTS, profile: MOUSE_PROFILE_OPTS }[kind];
      mouseFillSelect(sel, opts, initVal === null ? -1 : initVal);
      box.appendChild(sel);
      return;
    }
    if (kind === 'key') {
      const k = app.mbtnKey[i] || { mods: 0, usage: 0 };
      const cap = document.createElement('button'); cap.className = 'small'; cap.id = 'mbtn-cap-' + i;
      const capturing = app.mouseKeyCapture === i;
      cap.textContent = capturing ? 'Отмена захвата' : 'Захватить клавишу';
      if (capturing) cap.classList.add('active');
      const prev = document.createElement('span'); prev.id = 'mbtn-keyprev-' + i;
      prev.className = capturing ? 'mbtn-hint' : 'mono';
      prev.textContent = capturing ? 'Нажмите клавишу… (Esc — отмена)' : mouseKeyLabel(k.mods, k.usage);
      cap.addEventListener('click', () => {
        if (app.mouseKeyCapture === i) { app.mouseKeyCapture = -1; renderMouseBtnDetail(i); return; }
        app.mouseKeyCapture = i;
        renderMouseBtnDetail(i);
        toast('Нажмите нужную клавишу (можно с Ctrl/Shift/Alt/Win)…');
      });
      box.appendChild(cap); box.appendChild(prev);
      return;
    }
    const hint = document.createElement('span'); hint.className = 'muted small';
    if (kind === 'default') hint.textContent = 'Заводское действие кнопки.';
    else if (kind === 'disable') hint.textContent = 'Кнопка отключена.';
    else if (kind === 'macro') hint.textContent = (b.macro_name ? ('Макрос «' + b.macro_name + '». ') : 'Макрос (имя ещё не задано). ') + 'Редактор — в карточке «Макросы и автокликер» ниже.';
    else hint.textContent = 'Тип ' + b.type + ', значение ' + b.value_hex + ' (без изменений).';
    box.appendChild(hint);
  }
  function buildMouseButtons(s) {
    const box = $('mbtn-rows'); box.innerHTML = '';
    app.mouseKeyCapture = -1;
    for (let i = 0; i < 6; i++) {
      const b = s.buttons[i];
      const v = parseInt(b.value_hex, 16) >>> 0;
      const kind = mouseBtnKind(b);
      app.mbtnKey[i] = (b.type === 2) ? { mods: (v >>> 16) & 0xFF, usage: (v >>> 8) & 0xFF } : { mods: 0, usage: 0 };
      const row = document.createElement('div'); row.className = 'mbtn-row';
      const name = document.createElement('div'); name.className = 'mbtn-name';
      name.innerHTML = MOUSE_BTN_NAMES[i] + '<span class="muted" id="mbtn-cur-' + i + '"></span>';
      name.querySelector('#mbtn-cur-' + i).textContent = 'сейчас: ' + mouseBtnLabel(b);
      const sel = document.createElement('select'); sel.id = 'mbtn-type-' + i;
      const opts = [['default', 'По умолчанию'], ['disable', 'Отключена'], ['mouse', 'Функция мыши'], ['key', 'Клавиша клавиатуры'],
                    ['media', 'Медиа-клавиша'], ['dpi', 'Управление DPI'], ['profile', 'Переключение профиля'], ['macro', 'Макрос']];
      if (kind === 'raw') opts.push(['raw', 'Тип ' + b.type + ': ' + b.value_hex]);
      opts.forEach(([val, label]) => { const o = document.createElement('option'); o.value = val; o.textContent = label; sel.appendChild(o); });
      sel.value = kind;
      const detail = document.createElement('div'); detail.className = 'mbtn-detail'; detail.id = 'mbtn-detail-' + i;
      const save = document.createElement('button'); save.className = 'primary small'; save.id = 'mbtn-save-' + i; save.textContent = 'Сохранить';
      sel.addEventListener('change', () => renderMouseBtnDetail(i));
      save.addEventListener('click', () => saveMouseButton(i));
      row.appendChild(name); row.appendChild(sel); row.appendChild(detail); row.appendChild(save);
      box.appendChild(row);
      renderMouseBtnDetail(i);
    }
  }
  function onMouseCaptureKeyDown(e) {
    if (app.macroKeyCapture) {
      e.preventDefault(); e.stopPropagation();
      if (e.repeat) return;
      if (e.code === 'Escape' && !e.ctrlKey && !e.shiftKey && !e.altKey && !e.metaKey) {
        app.macroKeyCapture = false; updateMacroCaptureBtn(); toast('Захват отменён'); return;
      }
      const u = CODE_USAGE[e.code];
      if (!u || !app.macroEdit) return;
      const mods = (e.ctrlKey ? 1 : 0) | (e.shiftKey ? 2 : 0) | (e.altKey ? 4 : 0) | (e.metaKey ? 8 : 0);
      const evs = app.macroEdit.events;
      if (evs.length + 8 > 255) { toast('Слишком много шагов макроса', true); app.macroKeyCapture = false; updateMacroCaptureBtn(); return; }
      for (const [bit, usage] of MACRO_MOD_USAGES) if (mods & bit) evs.push({ k: 'key', down: true, usage });
      evs.push({ k: 'key', down: true, usage: u });
      evs.push({ k: 'key', down: false, usage: u });
      for (const [bit, usage] of MACRO_MOD_USAGES.slice().reverse()) if (mods & bit) evs.push({ k: 'key', down: false, usage });
      app.macroKeyCapture = false; updateMacroCaptureBtn(); renderMacroSteps();
      toast('Добавлено нажатие: ' + mouseKeyLabel(mods, u));
      return;
    }
    if (app.mouseKeyCapture < 0) return;
    e.preventDefault(); e.stopPropagation();
    if (e.repeat) return;
    const i = app.mouseKeyCapture;
    if (e.code === 'Escape' && !e.ctrlKey && !e.shiftKey && !e.altKey && !e.metaKey) {
      app.mouseKeyCapture = -1; renderMouseBtnDetail(i); toast('Захват отменён'); return;
    }
    const u = CODE_USAGE[e.code];
    if (!u) return; /* pure modifier or unknown key: wait for the main key */
    const mods = (e.ctrlKey ? 1 : 0) | (e.shiftKey ? 2 : 0) | (e.altKey ? 4 : 0) | (e.metaKey ? 8 : 0);
    app.mbtnKey[i] = { mods, usage: u };
    app.mouseKeyCapture = -1;
    renderMouseBtnDetail(i);
    toast('Захвачено: ' + mouseKeyLabel(mods, u));
  }
  async function saveMouseButton(i) {
    const s = app.mouse; if (!s) return;
    const cur = s.buttons[i];
    const kind = $('mbtn-type-' + i).value;
    let type = 0, value = 0;
    if (kind === 'default') { type = 0; value = 0; }
    else if (kind === 'disable') { type = 9; value = 0xFFFFFF; }
    else if (kind === 'mouse') { type = 1; value = Number($('mbtn-mouse-' + i).value) >>> 0; }
    else if (kind === 'key') {
      const k = app.mbtnKey[i];
      if (!k || !k.usage) { toast('Сначала захватите клавишу («Захватить клавишу»)', true); return; }
      type = 2; value = (((k.mods & 0xFF) << 16) | ((k.usage & 0xFF) << 8)) >>> 0;
    }
    else if (kind === 'media') { type = 3; value = Number($('mbtn-media-' + i).value) >>> 0; }
    else if (kind === 'dpi') { type = 5; value = Number($('mbtn-dpi-' + i).value) >>> 0; }
    else if (kind === 'profile') { type = 10; value = Number($('mbtn-prof-' + i).value) >>> 0; }
    else if (kind === 'macro') { type = 4; value = 0; }
    else { type = cur.type; value = parseInt(cur.value_hex, 16) >>> 0; }
    const r = await post('/api/mouse/button', { index: i, type, value });
    if (r.ok) {
      await loadMousePage(false);
      const nb = app.mouse && app.mouse.buttons[i];
      toast(`Кнопка «${MOUSE_BTN_NAMES[i]}»: ${nb ? mouseBtnLabel(nb) : 'сохранено'} — сохранено`);
    } else toast('Ошибка: ' + r.error, true);
  }
  function fillMouseProfiles(s) {
    const box = $('mouse-profiles'); box.innerHTML = '';
    for (let slot = 0; slot < 3; slot++) {
      const el = document.createElement('div'); el.className = 'mprof' + (slot === s.profile ? ' active' : '');
      const head = document.createElement('div'); head.className = 'mprof-head';
      const title = document.createElement('span'); title.textContent = 'Профиль ' + (slot + 1);
      head.appendChild(title);
      if (slot === s.profile) { const bd = document.createElement('span'); bd.className = 'pbadge'; bd.textContent = 'АКТИВЕН'; head.appendChild(bd); }
      const inp = document.createElement('input'); inp.className = 'mprof-name'; inp.id = 'mprof-name-' + slot;
      inp.maxLength = 40; inp.value = s.profile_names[slot] || '';
      const row = document.createElement('div'); row.className = 'row wrap';
      const ren = document.createElement('button'); ren.className = 'small'; ren.id = 'mprof-rename-' + slot; ren.textContent = 'Сохранить имя';
      const sw = document.createElement('button'); sw.className = 'primary small'; sw.id = 'mprof-switch-' + slot; sw.textContent = 'Сделать активным';
      if (slot === s.profile) sw.disabled = true;
      const doRename = async () => {
        const name = inp.value.trim();
        if (!name) { toast('Имя профиля не может быть пустым', true); return; }
        ren.disabled = true;
        const r = await post('/api/mouse/profile/rename', { slot, name });
        ren.disabled = false;
        if (r.ok) { await loadMousePage(false); toast(`Профиль ${slot + 1}: имя сохранено`); }
        else toast('Ошибка: ' + r.error, true);
      };
      ren.addEventListener('click', doRename);
      inp.addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); doRename(); } });
      sw.addEventListener('click', async () => {
        sw.disabled = true;
        const r = await post('/api/mouse/profile', { slot });
        if (r.ok) { await loadMousePage(false); toast(`Активен профиль ${slot + 1}`); }
        else { sw.disabled = false; toast('Ошибка: ' + r.error, true); }
      });
      row.appendChild(ren); row.appendChild(sw);
      el.appendChild(head); el.appendChild(inp); el.appendChild(row);
      box.appendChild(el);
    }
  }
  function fillMouseDpi(s) {
    const d = s.dpi;
    const idxSel = $('mdpi-index'), cntSel = $('mdpi-count');
    idxSel.innerHTML = ''; cntSel.innerHTML = '';
    for (let i = 0; i < 6; i++) {
      const o = document.createElement('option'); o.value = String(i); o.textContent = 'Ступень ' + (i + 1) + ' — ' + d.values[i] + ' DPI'; idxSel.appendChild(o);
      const c = document.createElement('option'); c.value = String(i + 1); c.textContent = String(i + 1); cntSel.appendChild(c);
    }
    const cnt = Math.max(1, Math.min(6, d.count || 6));
    const act = Math.max(0, Math.min(cnt - 1, d.index || 0));
    idxSel.value = String(act); cntSel.value = String(cnt);
    const rows = $('mdpi-rows'); rows.innerHTML = '';
    for (let i = 0; i < 6; i++) {
      const row = document.createElement('div'); row.className = 'mdpi-row'; row.id = 'mdpi-row-' + i;
      const radio = document.createElement('input'); radio.type = 'radio'; radio.name = 'mdpi-act'; radio.value = String(i); radio.id = 'mdpi-act-' + i; radio.checked = (i === act);
      const lab = document.createElement('span'); lab.className = 'dlabel'; lab.textContent = '#' + (i + 1) + ' X / Y';
      const xi = document.createElement('input'); xi.type = 'number'; xi.id = 'mdpi-x-' + i; xi.min = '200'; xi.max = '42000'; xi.step = '50'; xi.value = String(d.values[i]); xi.title = 'DPI по оси X, ступень ' + (i + 1);
      const yi = document.createElement('input'); yi.type = 'number'; yi.id = 'mdpi-y-' + i; yi.min = '200'; yi.max = '42000'; yi.step = '50'; yi.value = String(d.values_y[i]); yi.title = 'DPI по оси Y, ступень ' + (i + 1);
      row.appendChild(radio); row.appendChild(lab); row.appendChild(xi); row.appendChild(yi);
      rows.appendChild(row);
    }
    const updateRows = () => {
      const c = Number(cntSel.value) || 6;
      let actIdx = -1;
      document.querySelectorAll('input[name="mdpi-act"]').forEach((r) => { if (r.checked) actIdx = Number(r.value); });
      if (actIdx >= c) { actIdx = c - 1; const r = $('mdpi-act-' + actIdx); if (r) r.checked = true; }
      for (let i = 0; i < 6; i++) {
        const dis = i >= c;
        $('mdpi-row-' + i).classList.toggle('disabled', dis);
        $('mdpi-act-' + i).disabled = dis; $('mdpi-x-' + i).disabled = dis; $('mdpi-y-' + i).disabled = dis;
      }
      idxSel.value = String(actIdx < 0 ? 0 : actIdx);
    };
    cntSel.onchange = updateRows;
    idxSel.onchange = () => { const r = $('mdpi-act-' + idxSel.value); if (r && !r.disabled) r.checked = true; };
    rows.onchange = () => { const r = document.querySelector('input[name="mdpi-act"]:checked'); if (r) idxSel.value = r.value; };
    updateRows();
  }
  async function applyMouseDpi() {
    const s = app.mouse; if (!s) return;
    const count = Number($('mdpi-count').value);
    const checked = document.querySelector('input[name="mdpi-act"]:checked');
    const index = checked ? Number(checked.value) : 0;
    const values = [], values_y = [];
    for (let i = 0; i < 6; i++) {
      const x = Number($('mdpi-x-' + i).value), y = Number($('mdpi-y-' + i).value);
      if (!Number.isFinite(x) || x < 200 || x > 42000 || !Number.isFinite(y) || y < 200 || y > 42000) {
        toast(`DPI ступени ${i + 1}: допустимо 200–42000`, true); return;
      }
      values.push(Math.round(x)); values_y.push(Math.round(y));
    }
    if (index >= count) { toast('Активная ступень больше числа ступеней', true); return; }
    const r = await post('/api/mouse/dpi', { index, count, values, values_y });
    if (r.ok) { await loadMousePage(false); toast('DPI сохранены'); }
    else toast('Ошибка: ' + r.error, true);
  }
  function fillMousePerf(s) {
    const p = s.performance, rates = s.device.rates || [];
    const rs = $('mperf-rate'); rs.innerHTML = '';
    rates.forEach((r, i) => { const o = document.createElement('option'); o.value = String(i); o.textContent = r + ' Гц'; rs.appendChild(o); });
    rs.value = String(Math.min(rates.length - 1, Math.max(0, p.rate_index || 0)));
    $('mperf-lod').value = String(Math.min(2, Math.max(0, p.lod_index || 0)));
    $('mperf-game').value = String(p.game_mode || 1);
    $('mperf-deb-r').value = p.debounce; $('mperf-deb-n').value = p.debounce;
    $('mperf-sleep-r').value = p.sleep; $('mperf-sleep-n').value = p.sleep;
    $('mperf-ripple').checked = !!p.ripple;
    $('mperf-angle').checked = !!p.angle_snap;
    $('mperf-msync').checked = !!p.motion_sync;
    $('mperf-rot').textContent = (p.rotate_deg || 0) + '°';
    $('mperf-info').textContent = '';
  }
  async function applyMousePerf() {
    const deb = Math.round(Number($('mperf-deb-n').value));
    const sleep = Math.round(Number($('mperf-sleep-n').value));
    if (!Number.isFinite(deb) || deb < 0 || deb > 20) { toast('Debounce: допустимо 0–20 мс', true); return; }
    if (!Number.isFinite(sleep) || sleep < 0 || sleep > 60) { toast('Сон: допустимо 0–60 мин (0 = никогда)', true); return; }
    let r = await post('/api/mouse/flags', {
      lod_index: Number($('mperf-lod').value), ripple: $('mperf-ripple').checked,
      angle_snap: $('mperf-angle').checked, motion_sync: $('mperf-msync').checked,
      game_mode: Number($('mperf-game').value),
    });
    if (!r.ok) { toast('Ошибка: ' + r.error, true); return; }
    r = await post('/api/mouse/debounce', { ms: deb });
    if (!r.ok) { toast('Ошибка: ' + r.error, true); return; }
    r = await post('/api/mouse/sleep', { minutes: sleep });
    if (!r.ok) { toast('Ошибка: ' + r.error, true); return; }
    r = await post('/api/mouse/rate', { index: Number($('mperf-rate').value) });
    if (!r.ok) { toast('Ошибка: ' + r.error, true); return; }
    await loadMousePage(false);
    toast('Настройки сенсора сохранены');
  }
  /* ---------- mouse macros editor + host combo ---------- */
  const MOUSE_MASK_NAMES = { 1: 'ЛКМ', 2: 'ПКМ', 4: 'СКМ', 8: 'Назад', 16: 'Вперёд' };
  const MACRO_MOD_USAGES = [[1, 0xE0], [2, 0xE1], [4, 0xE2], [8, 0xE3]];
  function macroEventLabel(e) {
    if (e.k === 'mouse') return (MOUSE_MASK_NAMES[e.mask] || ('маска ' + e.mask)) + (e.down ? ' ↓' : ' ↑');
    if (e.k === 'key') return 'Клавиша ' + usageName(e.usage) + (e.down ? ' ↓' : ' ↑');
    if (e.k === 'delay') return 'Пауза ' + Math.max(0, Number(e.ms) || 0) + ' мс';
    if (e.k === 'wheel') return 'Колесо ' + ((Number(e.dir) || 1) > 0 ? '↑' : '↓');
    return '?';
  }
  function macroCopyEvents(evs) { return evs.map((e) => Object.assign({}, e)); }
  function fillMacroKeySelect() {
    const sel = $('mmac-key'); if (!sel || sel.options.length) return;
    Object.keys(USAGE).map(Number).filter((u) => u >= 4).sort((a, c) => a - c).forEach((u) => {
      const o = document.createElement('option'); o.value = String(u);
      o.textContent = `${usageName(u)} (0x${u.toString(16).toUpperCase()})`; sel.appendChild(o);
    });
    sel.value = String(CODE_USAGE.KeyA || 4);
  }
  function updateMacroCaptureBtn() {
    const btn = $('mmac-key-capture'); if (!btn) return;
    btn.textContent = app.macroKeyCapture ? 'Отмена захвата (Esc)' : 'Захватить нажатие с клавиатуры';
    btn.classList.toggle('active', !!app.macroKeyCapture);
  }
  function renderMacroSteps() {
    const box = $('mmac-steps'); if (!box) return;
    const evs = (app.macroEdit && app.macroEdit.events) || [];
    box.innerHTML = '';
    if (!evs.length) {
      const d = document.createElement('div'); d.className = 'muted small';
      d.textContent = 'Шагов пока нет — добавьте действия ниже или нажмите пресет автокликера.';
      box.appendChild(d); return;
    }
    evs.forEach((e, idx) => {
      const row = document.createElement('div'); row.className = 'mmac-step';
      const n = document.createElement('span'); n.className = 'mmac-n'; n.textContent = String(idx + 1);
      const t = document.createElement('span'); t.className = 'mmac-label'; t.textContent = macroEventLabel(e);
      const up = document.createElement('button'); up.className = 'small'; up.textContent = '↑'; up.title = 'Выше';
      up.dataset.act = 'up'; up.dataset.idx = String(idx); if (idx === 0) up.disabled = true;
      const dn = document.createElement('button'); dn.className = 'small'; dn.textContent = '↓'; dn.title = 'Ниже';
      dn.dataset.act = 'down'; dn.dataset.idx = String(idx); if (idx === evs.length - 1) dn.disabled = true;
      const del = document.createElement('button'); del.className = 'small'; del.textContent = '×'; del.title = 'Удалить';
      del.dataset.act = 'del'; del.dataset.idx = String(idx);
      row.appendChild(n); row.appendChild(t); row.appendChild(up); row.appendChild(dn); row.appendChild(del);
      box.appendChild(row);
    });
  }
  function macroLoadEditor(button) {
    app.macroEditBtn = button;
    const saved = app.macros[button];
    app.macroEdit = saved
      ? { name: saved.name || '', trigger: saved.trigger || 0, events: macroCopyEvents(saved.events || []) }
      : { name: '', trigger: 0, events: [] };
    if (!app.macroEdit.name && app.mouse && app.mouse.buttons[button] && app.mouse.buttons[button].macro_name)
      app.macroEdit.name = app.mouse.buttons[button].macro_name;
    $('mmac-name').value = app.macroEdit.name;
    $('mmac-trigger').value = String(app.macroEdit.trigger);
    $('mmac-info').textContent = saved ? 'Загружен сохранённый макрос' : 'Новый макрос';
    renderMacroSteps();
  }
  function fillMacroPanel(keepEditor) {
    fillMacroKeySelect();
    const sel = $('mmac-btn'); if (!sel) return;
    sel.innerHTML = '';
    for (let i = 0; i < 6; i++) {
      const o = document.createElement('option'); o.value = String(i);
      let label = `${i + 1}. ${MOUSE_BTN_NAMES[i]}`;
      const b = app.mouse && app.mouse.buttons[i];
      if (b && b.type === 4) label += ' — макрос' + (b.macro_name ? ' «' + b.macro_name + '»' : '');
      o.textContent = label; sel.appendChild(o);
    }
    let btn = (typeof app.macroEditBtn === 'number' && app.macroEditBtn >= 0 && app.macroEditBtn <= 5) ? app.macroEditBtn : 3;
    if (!app.macroEdit && app.mouse && app.mouse.buttons[3] && app.mouse.buttons[3].type !== 4 &&
        app.mouse.buttons[4] && app.mouse.buttons[4].type === 4) btn = 4;
    sel.value = String(btn);
    if (keepEditor && app.macroEdit) {
      app.macroEditBtn = btn;
      renderMacroSteps();
      updateMacroCaptureBtn();
    } else macroLoadEditor(btn);
  }
  function addMacroEvent(e) {
    if (!app.macroEdit) return;
    if (app.macroEdit.events.length >= 255) { toast('Слишком много шагов (максимум 255)', true); return; }
    app.macroEdit.events.push(e);
    renderMacroSteps();
  }
  function addMacroStepFromButton(btn) {
    const kind = btn.dataset.add, arg = Number(btn.dataset.arg);
    if (kind === 'mouse-down') addMacroEvent({ k: 'mouse', down: true, mask: arg });
    else if (kind === 'mouse-up') addMacroEvent({ k: 'mouse', down: false, mask: arg });
    else if (kind === 'wheel') addMacroEvent({ k: 'wheel', dir: arg });
  }
  function addMacroDelay() {
    let ms = Math.round(Number($('mmac-delay').value));
    if (!Number.isFinite(ms)) ms = 50;
    ms = Math.max(0, Math.min(65535, ms));
    $('mmac-delay').value = String(ms);
    addMacroEvent({ k: 'delay', ms });
  }
  function addMacroKey(down) {
    const u = Number($('mmac-key').value) || 0;
    if (!u) { toast('Выберите клавишу', true); return; }
    addMacroEvent({ k: 'key', down: !!down, usage: u });
  }
  function toggleMacroCapture() {
    app.macroKeyCapture = !app.macroKeyCapture;
    updateMacroCaptureBtn();
    if (app.macroKeyCapture) toast('Нажмите клавишу или сочетание (Esc — отмена)…');
  }
  function applyAutoclickerPreset(trigger) {
    if (!app.macroEdit) return;
    let iv = Math.round(Number($('mmac-interval').value));
    if (!Number.isFinite(iv)) iv = 50;
    iv = Math.max(5, Math.min(5000, iv));
    $('mmac-interval').value = String(iv);
    app.macroEdit.trigger = trigger;
    $('mmac-trigger').value = String(trigger);
    app.macroEdit.name = trigger === 0 ? 'AutoClick Hold' : 'AutoClick Toggle';
    $('mmac-name').value = app.macroEdit.name;
    app.macroEdit.events = [
      { k: 'mouse', down: true, mask: 1 }, { k: 'delay', ms: iv },
      { k: 'mouse', down: false, mask: 1 }, { k: 'delay', ms: iv },
    ];
    renderMacroSteps();
    toast('Пресет автокликера загружен — нажмите «Записать макрос в мышь»');
  }
  function onMacroStepClick(e) {
    const btn = e.target.closest('button[data-act]'); if (!btn || !app.macroEdit) return;
    const idx = Number(btn.dataset.idx), act = btn.dataset.act, evs = app.macroEdit.events;
    if (act === 'del') evs.splice(idx, 1);
    else if (act === 'up' && idx > 0) { const t = evs[idx - 1]; evs[idx - 1] = evs[idx]; evs[idx] = t; }
    else if (act === 'down' && idx < evs.length - 1) { const t = evs[idx + 1]; evs[idx + 1] = evs[idx]; evs[idx] = t; }
    renderMacroSteps();
  }
  async function applyMacro() {
    if (!app.macroEdit) return;
    const name = ($('mmac-name').value || '').trim();
    const trigger = Number($('mmac-trigger').value) || 0;
    const events = app.macroEdit.events || [];
    if (!name) { toast('Введите название макроса', true); return; }
    if (new TextEncoder().encode(name).length > 48) { toast('Название слишком длинное (до 48 байт)', true); return; }
    if (!events.length) { toast('Добавьте хотя бы один шаг макроса', true); return; }
    if (events.length > 255) { toast('Слишком много шагов (максимум 255)', true); return; }
    const btn = app.macroEditBtn;
    const r = await post('/api/mouse/macro', { button: btn, name, trigger, events, assign: true });
    if (!r.ok) { toast('Ошибка: ' + (r.error || '?'), true); return; }
    app.macros[btn] = { name, trigger, events: macroCopyEvents(events) };
    app.macroEdit = { name, trigger, events: macroCopyEvents(events) };
    app.macroEditBtn = btn;
    await loadMousePage(false);
    $('mmac-info').textContent = `Записано: «${name}» → ${MOUSE_BTN_NAMES[btn]}`;
    toast(`Макрос «${name}» записан и назначен на кнопку «${MOUSE_BTN_NAMES[btn]}»`);
  }
  async function loadComboState() {
    const c = await api('/api/mouse/combo');
    if (!c || !c.ok) return;
    app.combo = c;
    const cb = $('mcombo-enabled'), info = $('mcombo-info');
    if (!cb || !info) return;
    cb.disabled = !c.supported;
    cb.checked = !!c.supported && !!c.enabled;
    if (!c.supported) info.textContent = ' — на этой ОС недоступно (только Windows)';
    else info.textContent = c.installed ? (c.enabled ? ' — перехват активен' : ' — выключено') : ' — перехват не установлен';
  }
  async function applyComboToggle() {
    const on = $('mcombo-enabled').checked;
    const r = await post('/api/mouse/combo', { enabled: on });
    if (!r.ok) { toast('Ошибка: ' + (r.error || '?'), true); await loadComboState(); return; }
    await loadComboState();
    toast(on ? 'Комбинация «боковая + колесо → громкость» включена' : 'Комбинация выключена');
  }
  async function loadMousePage(refreshToast) {
    await loadComboState();
    const s = await api('/api/mouse');
    if (!s || !s.ok) { toast('Ошибка API мыши: ' + ((s && s.error) || '?'), true); return; }
    app.mouse = s;
    const online = !!s.connected;
    $('mouse-offline').hidden = online; $('mouse-online').hidden = !online; $('mouse-settings').hidden = !online;
    const badge = $('mouse-badge');
    if (!online) { badge.textContent = 'не найдена'; badge.className = 'badge badge-disconnected'; return; }
    badge.textContent = 'подключена'; badge.className = 'badge badge-ok';
    const d = s.device;
    $('mouse-conn').textContent = d.kind === 'wired' ? 'USB-кабель (PID 0x0011)'
      : (d.kind === 'dongle8k' ? '2.4G приёмник 8K (PID 0x1020)' : '2.4G приёмник 1K (PID 0x1021)');
    $('mouse-fw').textContent = d.version || '—';
    if (d.has_devinfo) {
      let b = (d.battery >= 0 ? d.battery + '%' : '—');
      if (d.charging) b += ' — заряжается';
      $('mouse-batt').textContent = b;
    } else $('mouse-batt').textContent = 'нет данных';
    $('mouse-active-prof').textContent = '#' + (s.profile + 1) + ' — ' + (s.profile_names[s.profile] || '');
    const ms = await api('/api/mouse/macros');
    app.macros = {};
    if (ms && ms.ok && ms.macros) ms.macros.forEach((m) => { app.macros[m.button] = { name: m.name, trigger: m.trigger, events: m.events || [] }; });
    fillMouseProfiles(s); fillMouseDpi(s); fillMousePerf(s); buildMouseButtons(s);
    fillMacroPanel(!!app.macroEdit);
    if (refreshToast) toast('Настройки мыши перечитаны');
  }

  function bind() {
    /* mouse page */
    $('mouse-refresh').addEventListener('click', () => loadMousePage(true));
    $('mdpi-apply').addEventListener('click', applyMouseDpi);
    $('mperf-apply').addEventListener('click', applyMousePerf);
    $('mperf-deb-r').addEventListener('input', () => { $('mperf-deb-n').value = $('mperf-deb-r').value; });
    $('mperf-deb-n').addEventListener('input', () => { const v = Math.max(0, Math.min(20, Number($('mperf-deb-n').value) || 0)); $('mperf-deb-r').value = v; });
    $('mperf-sleep-r').addEventListener('input', () => { $('mperf-sleep-n').value = $('mperf-sleep-r').value; });
    $('mperf-sleep-n').addEventListener('input', () => { const v = Math.max(0, Math.min(60, Number($('mperf-sleep-n').value) || 0)); $('mperf-sleep-r').value = v; });
    window.addEventListener('keydown', onMouseCaptureKeyDown, true);
    window.addEventListener('blur', () => {
      if (app.macroKeyCapture) { app.macroKeyCapture = false; updateMacroCaptureBtn(); }
      if (app.mouseKeyCapture >= 0) { const i = app.mouseKeyCapture; app.mouseKeyCapture = -1; if (!$('page-mouse').hidden) renderMouseBtnDetail(i); }
    });
    $('mmac-btn').addEventListener('change', () => macroLoadEditor(Number($('mmac-btn').value)));
    $('mmac-name').addEventListener('input', () => { if (app.macroEdit) app.macroEdit.name = $('mmac-name').value; });
    $('mmac-trigger').addEventListener('change', () => { if (app.macroEdit) app.macroEdit.trigger = Number($('mmac-trigger').value); });
    $('mmac-preset-hold').addEventListener('click', () => applyAutoclickerPreset(0));
    $('mmac-preset-toggle').addEventListener('click', () => applyAutoclickerPreset(1));
    $('mmac-clear').addEventListener('click', () => { if (app.macroEdit) { app.macroEdit.events = []; renderMacroSteps(); } });
    document.querySelectorAll('.mmac-add').forEach((b) => b.addEventListener('click', () => addMacroStepFromButton(b)));
    $('mmac-add-delay').addEventListener('click', addMacroDelay);
    $('mmac-key-down').addEventListener('click', () => addMacroKey(true));
    $('mmac-key-up').addEventListener('click', () => addMacroKey(false));
    $('mmac-key-capture').addEventListener('click', toggleMacroCapture);
    $('mmac-apply').addEventListener('click', applyMacro);
    $('mmac-steps').addEventListener('click', onMacroStepClick);

    $('btn-refresh').addEventListener('click', async () => { await refreshStatus(); await loadUsbPoll(); toast('Статус обновлён'); });
    $('usb-poll-apply').addEventListener('click', applyUsbPoll);
    $('btn-ping').addEventListener('click', doPing);
    $('btn-read').addEventListener('click', doRead);
    $('btn-reboot').addEventListener('click', doReboot);
    $('btn-enterboot').addEventListener('click', doEnterBoot);
    $('btn-raw').addEventListener('click', () => sendRaw($('raw-cmd').value, $('raw-data').value));
    $('btn-raw-clear').addEventListener('click', () => { $('raw-log').textContent = ''; });
    $('mem-addr').addEventListener('keydown', (e) => { if (e.key === 'Enter') doRead(); });
    $('raw-data').addEventListener('keydown', (e) => { if (e.key === 'Enter') sendRaw($('raw-cmd').value, $('raw-data').value); });

    /* lighting page */
    $('lt-effect').addEventListener('change', () => {
      const defs = lightingDefs();
      const eff = defs.effects.find((x) => x.id === Number($('lt-effect').value));
      $('lt-effect-desc').textContent = eff ? (eff.desc || '') : '';
      queueLighting({ effect: Number($('lt-effect').value) });
    });
    $('lt-bright-r').addEventListener('input', () => {
      $('lt-bright-n').value = $('lt-bright-r').value;
      queueLighting({ brightness: Number($('lt-bright-r').value) });
    });
    $('lt-bright-n').addEventListener('change', () => {
      const v = Math.max(0, Math.min(100, Number($('lt-bright-n').value) || 0));
      $('lt-bright-n').value = v; $('lt-bright-r').value = v;
      queueLighting({ brightness: v });
    });
    $('lt-speed-r').addEventListener('input', () => {
      $('lt-speed-n').value = $('lt-speed-r').value;
      queueLighting({ speed: Number($('lt-speed-r').value) });
    });
    $('lt-speed-n').addEventListener('change', () => {
      const v = Math.max(0, Math.min(100, Number($('lt-speed-n').value) || 0));
      $('lt-speed-n').value = v; $('lt-speed-r').value = v;
      queueLighting({ speed: v });
    });
    $('lt-c1').addEventListener('input', () => {
      $('lt-c1-hex').textContent = $('lt-c1').value.toUpperCase();
      queueLighting({ color1: hexToRgb($('lt-c1').value) });
    });
    $('lt-c2').addEventListener('input', () => {
      $('lt-c2-hex').textContent = $('lt-c2').value.toUpperCase();
      queueLighting({ color2: hexToRgb($('lt-c2').value) });
    });
    const setLtFlagBit = (bit, on) => {
      const cur = app.lt ? (Number(app.lt.flags) || 0) : 0;
      const next = on ? (cur | bit) : (cur & ~bit);
      if (next !== cur) queueLighting({ flags: next });
    };
    $('lt-flag-caps').addEventListener('change', () => setLtFlagBit(1, $('lt-flag-caps').checked));
    $('lt-flag-fn').addEventListener('change', () => setLtFlagBit(2, $('lt-flag-fn').checked));
    $('lt-flag-profile').addEventListener('change', () => setLtFlagBit(4, $('lt-flag-profile').checked));
    $('lt-key-color').addEventListener('input', () => { $('lt-key-hex').textContent = $('lt-key-color').value.toUpperCase(); });
    $('lt-key-apply').addEventListener('click', ltApplyKeyColor);
    $('lt-fill-btn').addEventListener('click', ltFillAll);
    $('lt-key-default').addEventListener('click', ltKeyDefault);
    $('btn-light-refresh').addEventListener('click', async () => { await loadLightingPage(); toast('Подсветка перечитана'); });
    window.addEventListener('focus', () => { if (app.activePage === 'lighting') refreshLightingState(true); });
    document.addEventListener('visibilitychange', () => { if (!document.hidden && app.activePage === 'lighting') refreshLightingState(true); });

    /* Lua scripts page */
    $('sc-list').addEventListener('change', () => { loadScript($('sc-list').value); });
    $('sc-refresh').addEventListener('click', async () => { await loadScriptsList(); await refreshScriptStatus(); toast('Список скриптов обновлён'); });
    $('sc-run').addEventListener('click', runScript);
    $('sc-stop').addEventListener('click', stopScript);
    $('sc-save').addEventListener('click', saveScript);
    $('sc-new').addEventListener('click', newScript);

    /* keys page */
    syncPair('ke-act-n', 'ke-act-r'); syncPair('ke-rel-n', 'ke-rel-r'); syncPair('ke-range-n', 'ke-range-r');
    [['ke-rt-down-n', 'ke-rt-down-r'], ['ke-rt-up-n', 'ke-rt-up-r'], ['ke-dz-top-n', 'ke-dz-top-r'], ['ke-dz-bot-n', 'ke-dz-bot-r']].forEach(([n, r]) => {
      $(r).addEventListener('input', () => { $(n).value = (Number($(r).value) / 100).toFixed(2); });
      $(n).addEventListener('input', () => { const mm = Number($(n).value); if (isFinite(mm)) $(r).value = Math.round(mm * 100); });
    });
    $('ke-apply').addEventListener('click', applyKeyCfg);
    $('ke-default').addEventListener('click', () => {
      $('ke-act-n').value = 416; $('ke-act-r').value = 416;
      $('ke-rel-n').value = 149; $('ke-rel-r').value = 149;
      $('ke-range-n').value = 1850; $('ke-range-r').value = 1850;
      $('ke-curve').value = '0'; drawCurvePreview();
    });
    $('ke-curve').addEventListener('change', drawCurvePreview);
    $('ke-rt-default').addEventListener('click', () => {
      $('ke-mode').value = '0';
      setMmPair('ke-rt-down-n', 'ke-rt-down-r', 30);
      setMmPair('ke-rt-up-n', 'ke-rt-up-r', 30);
      setMmPair('ke-dz-top-n', 'ke-dz-top-r', 0);
      setMmPair('ke-dz-bot-n', 'ke-dz-bot-r', 0);
      $('ke-adv-type').value = '0';
      updateAdvUi();
    });
    $('ke-adv-type').addEventListener('change', updateAdvUi);
    buildModeButtons();
    $('btn-calibrate').addEventListener('click', doCalibrate);
    $('btn-calibrate-full').addEventListener('click', startFullCal);
    $('btn-fullcal-finish').addEventListener('click', finishFullCal);
    $('btn-reset-settings').addEventListener('click', doResetSettings);
    $('btn-keys-refresh').addEventListener('click', loadKeysPage);
    $('btn-axes-refresh').addEventListener('click', async () => { await loadAxesPage(); toast('Оси перечитаны'); });

    /* keymap page */
    setupUsageSelect(); setupModCheckboxes(); setupMediaSelect();
    $('km-media').addEventListener('change', () => {
      app.editor.media = Number($('km-media').value) || 0xCD;
      setMediaSelect(app.editor.media);
    });
    $('km-type').addEventListener('change', onEditorTypeChange);
    $('km-usage').addEventListener('change', () => {
      app.editor.usage = Number($('km-usage').value) || 0;
      app.editor.mods = 0; MODBITS.forEach(([bit]) => { if ($('km-mod-' + bit) && $('km-mod-' + bit).checked) app.editor.mods |= bit; });
      $('km-kbd-preview').textContent = actionLabel([0x10, app.editor.mods, app.editor.usage]);
    });
    MODBITS.forEach(([bit]) => {
      const cb = $('km-mod-' + bit); if (!cb) return;
      cb.addEventListener('change', () => {
        app.editor.mods = 0; MODBITS.forEach(([b2]) => { if ($('km-mod-' + b2) && $('km-mod-' + b2).checked) app.editor.mods |= b2; });
        $('km-kbd-preview').textContent = actionLabel([0x10, app.editor.mods, Number($('km-usage').value) || 0]);
      });
    });
    $('km-apply').addEventListener('click', applyKeymap);
    $('km-combo').addEventListener('click', () => {
      if (app.comboCapture) { cancelComboCapture(); return; }
      if (app.selMapKey < 0) { toast('Сначала выберите клавишу в раскладке', true); return; }
      startComboCapture();
    });
    $('km-capture').addEventListener('click', () => {
      if (app.selMapKey < 0) { toast('Сначала выберите клавишу в раскладке', true); return; }
      if (app.comboCapture) cancelComboCapture();
      app.captureArmed = true; $('km-capture-hint').hidden = false; toast('Нажмите клавишу на клавиатуре…');
    });
    window.addEventListener('keydown', onComboKeyDown, true);
    window.addEventListener('keyup', onComboKeyUp, true);
    window.addEventListener('blur', () => { if (app.comboCapture) cancelComboCapture(true); });
    $('km-macro-slot').addEventListener('change', updateKmMacroPreview);
    $('km-macro-mode').addEventListener('change', updateKmMacroPreview);
    $('km-profile-slot').addEventListener('change', updateKmProfilePreview);
    $('btn-keymap-refresh').addEventListener('click', async () => { app.keymap = {}; await loadKeymapPage(); toast('Раскладка перечитана'); });
    $('btn-keymap-reset').addEventListener('click', doResetSettings);
    $('km-json-export').addEventListener('click', kmJsonExport);
    $('km-json-import').addEventListener('click', kmJsonImport);

    /* profile slots page */
    $('profiles-refresh').addEventListener('click', loadProfilesPage);
    $('profiles-list').addEventListener('click', onProfilesListClick);
    $('btn-backup-download').addEventListener('click', downloadBackup);
    $('btn-backup-restore').addEventListener('click', () => $('backup-file').click());
    $('backup-file').addEventListener('change', async (e) => {
      const f = e.target.files && e.target.files[0];
      e.target.value = '';
      await restoreBackupFile(f);
    });
    $('btn-ota-upload').addEventListener('click', () => $('ota-file').click());
    $('ota-file').addEventListener('change', async (e) => {
      const f = e.target.files && e.target.files[0];
      e.target.value = '';
      await uploadOtaFile(f);
    });

    /* keyboard macros page */
    $('kmac-slot').addEventListener('change', () => selectKmacSlot(Number($('kmac-slot').value)));
    $('kmac-name').addEventListener('input', () => { if (app.kmac) app.kmac.name = $('kmac-name').value; });
    $('kmac-new').addEventListener('click', newKmac);
    $('kmac-save').addEventListener('click', () => saveKmac({}));
    $('kmac-play').addEventListener('click', playKmac);
    $('kmac-record').addEventListener('click', toggleKmacRecord);
    $('kmac-stop').addEventListener('click', stopKmac);
    $('kmac-json-export').addEventListener('click', kmacJsonExport);
    $('kmac-json-import').addEventListener('click', kmacJsonImport);
    $('kmac-json-copy').addEventListener('click', async () => {
      const ta = $('kmac-json'); if (!ta.value) { toast('Сначала нажмите «Экспорт в JSON»', true); return; }
      try { await navigator.clipboard.writeText(ta.value); toast('JSON скопирован в буфер'); }
      catch (e) { ta.select(); try { document.execCommand('copy'); toast('JSON скопирован'); } catch (e2) { toast('Не удалось скопировать', true); } }
    });
    $('kmac-json-paste').addEventListener('click', async () => {
      try { const t = await navigator.clipboard.readText(); $('kmac-json').value = t; toast('Вставлено из буфера'); }
      catch (e) { toast('Нет доступа к буферу — вставьте текст в поле вручную', true); }
    });
    window.addEventListener('keydown', (e) => onKmacRecordKey(e, true), true);
    window.addEventListener('keyup', (e) => onKmacRecordKey(e, false), true);
    $('kmac-refresh').addEventListener('click', async () => {
      const ok = await loadMacrosPage();
      if (ok) toast('Макросы перечитаны из клавиатуры');
    });
    $('kmac-add-key').addEventListener('click', () => addKmacStep('key'));
    $('kmac-add-delay').addEventListener('click', () => addKmacStep('delay'));
    $('kmac-add-media').addEventListener('click', () => addKmacStep('consumer'));
    $('kmac-add-sys').addEventListener('click', () => addKmacStep('system'));
    $('kmac-add-mouse').addEventListener('click', () => addKmacStep('mouse'));
    $('kmac-steps').addEventListener('click', onKmacStepsClick);
    $('kmac-steps').addEventListener('change', onKmacStepsChange);
    $('kmac-steps').addEventListener('input', onKmacStepsInput);

    /* keyboard combos page */
    setupCombosUi();
    $('cmb-slot').addEventListener('change', () => fillComboEditor(Number($('cmb-slot').value)));
    $('cmb-refresh').addEventListener('click', async () => {
      const ok = await loadCombosPage();
      if (ok) toast('Комбо перечитаны из клавиатуры');
    });
    $('cmb-clear').addEventListener('click', clearComboEditor);
    $('cmb-save').addEventListener('click', saveCombo);
    $('cmb-window').addEventListener('input', () => {
      if (app.comboEdit) app.comboEdit.window_ms = Number($('cmb-window').value) || 0;
      updateComboPreview();
    });
    $('cmb-act-type').addEventListener('change', updateComboActionUi);
    $('cmb-usage').addEventListener('change', updateComboPreview);
    $('cmb-media').addEventListener('change', updateComboPreview);
    $('cmb-system').addEventListener('change', updateComboPreview);
    MODBITS.forEach(([bit]) => { const cb = $('cmb-mod-' + bit); if (cb) cb.addEventListener('change', updateComboPreview); });
  }

  async function init() {
    bind();
    const p = await api('/api/profile');
    if (p && p.id) {
      app.profile = p;
      app.keys = (p.ui && p.ui.keys) || 80;
      app.layers = (p.ui && p.ui.layers) || 4;
      if (p.ui && p.ui.threshold_defaults) Object.assign(KEYCFG_DEFAULTS, p.ui.threshold_defaults);
      setupProfileUi(p); setupPages(p);
    } else {
      app.profile = {}; $('profile-name').textContent = 'Профиль не загружен'; setupPages({});
    }
    await refreshStatus();
    await loadUsbPoll();
    app.statusTimer = setInterval(refreshStatus, 3000);
  }

  document.addEventListener('DOMContentLoaded', init);
})();
