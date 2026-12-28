import {VideoRTC} from './video-rtc.js';

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => [...root.querySelectorAll(sel)];
const esc = (value) =>
  String(value ?? '').replace(/[&<>"']/g, (ch) => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[ch]));

const svg = (body) =>
  `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${body}</svg>`;

const ICON = {
  check: svg('<path d="m5 12 5 5L20 7"/>'),
  x: svg('<path d="M6 6l12 12M18 6 6 18"/>'),
  trash: svg('<path d="M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v6M14 11v6"/>'),
  camera: svg('<path d="M4 8h3l2-3h6l2 3h3a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V9a1 1 0 0 1 1-1Z"/><circle cx="12" cy="13" r="3.4"/>'),
  bigCam: svg('<path d="M3 8h4l2-3h6l2 3h4v11H3V8Z"/><circle cx="12" cy="13" r="3.5"/>'),
  volume: svg('<path d="M4 9v6h4l5 4V5L8 9H4Z"/><path d="M16 9a4 4 0 0 1 0 6M18.5 6.5a8 8 0 0 1 0 11"/>'),
  volumeX: svg('<path d="M4 9v6h4l5 4V5L8 9H4Z"/><path d="m16.5 9.5 5 5m0-5-5 5"/>'),
  maximize: svg('<path d="M8 3H5a2 2 0 0 0-2 2v3M16 3h3a2 2 0 0 1 2 2v3M8 21H5a2 2 0 0 1-2-2v-3M16 21h3a2 2 0 0 0 2-2v-3"/>'),
  minimize: svg('<path d="M8 3v3a2 2 0 0 1-2 2H3M16 3v3a2 2 0 0 0 2 2h3M8 21v-3a2 2 0 0 0-2-2H3M16 21v-3a2 2 0 0 1 2-2h3"/>'),
  sliders: svg('<path d="M4 6h9M19 6h1M4 12h3M13 12h7M4 18h11M21 18h0"/><circle cx="16" cy="6" r="2"/><circle cx="10" cy="12" r="2"/><circle cx="18" cy="18" r="2"/>'),
  wifiOff: svg('<path d="M3 3l18 18M8.5 13.5a5 5 0 0 1 4-1.4M5 10a10 10 0 0 1 3-2M12 5a13 13 0 0 1 7 2M19 10a10 10 0 0 0-2.5-1.7M12 19h.01"/>'),
};

const REGIONS = [
  ['cn', 'China (cn)'],
  ['sg', 'Singapore — Indonesia, Southeast Asia (sg)'],
  ['de', 'Europe (de)'],
  ['in', 'India (in)'],
  ['i2', 'India, older accounts (i2)'],
  ['ru', 'Russia (ru)'],
  ['tw', 'Taiwan (tw)'],
  ['us', 'United States (us)'],
];
const regionLabel = (value) => {
  const row = REGIONS.find((item) => item[0] === value);
  return row ? row[1] : value || 'unknown';
};

function setBusy(btn, busy) {
  if (!btn) return;
  if (busy) {
    if (!btn.dataset.idleHtml) btn.dataset.idleHtml = btn.innerHTML;
    btn.disabled = true;
    btn.classList.add('is-busy');
    btn.innerHTML = '<span class="spin"></span>';
  } else {
    btn.disabled = false;
    btn.classList.remove('is-busy');
    if (btn.dataset.idleHtml) {
      btn.innerHTML = btn.dataset.idleHtml;
      delete btn.dataset.idleHtml;
    }
  }
}

async function api(path, body) {
  const init = {method: body === undefined ? 'GET' : 'POST', headers: {}};
  if (body !== undefined) {
    init.headers['Content-Type'] = 'application/json';
    init.headers['X-MiCam'] = '1';
    init.body = JSON.stringify(body);
  }
  let response;
  try {
    response = await fetch(path, init);
  } catch (err) {
    throw new Error('Cannot reach the MiCam service.');
  }
  let data = null;
  try {
    data = await response.json();
  } catch (err) {
    data = null;
  }
  if (!response.ok) {
    throw new Error((data && data.error) || `Request failed (${response.status}).`);
  }
  return data || {};
}

/* ------------------------------------------------------------------ */
/* Toasts                                                              */
/* ------------------------------------------------------------------ */

function toast(title, body = '', kind = 'info', ms = 4500) {
  const box = $('#toasts');
  const el = document.createElement('div');
  el.className = `toast ${kind}`;
  el.innerHTML = `<div class="t-title">${esc(title)}</div>${body ? `<div class="t-body">${esc(body)}</div>` : ''}`;
  box.appendChild(el);
  let timer = setTimeout(close, ms);
  function close() {
    clearTimeout(timer);
    if (!el.isConnected) return;
    el.classList.add('out');
    setTimeout(() => el.remove(), 220);
  }
  el.addEventListener('click', close);
  return el;
}

/* ------------------------------------------------------------------ */
/* Modals                                                              */
/* ------------------------------------------------------------------ */

const modalStack = [];

function openModal({title, subtitle = '', wide = false, html = '', onClose = null}) {
  const wrap = document.createElement('div');
  wrap.className = 'modal-backdrop';
  wrap.innerHTML = `<div class="modal ${wide ? 'wide' : ''}" role="dialog" aria-modal="true">
    <div class="modal-head">
      <div><h2></h2>${subtitle ? '<p class="modal-sub"></p>' : ''}</div>
      <button class="icon-btn ghost modal-x" type="button" aria-label="Close">${ICON.x}</button>
    </div>
    <div class="modal-body">${html}</div>
  </div>`;
  $('h2', wrap).textContent = title;
  if (subtitle) $('.modal-sub', wrap).textContent = subtitle;
  $('#modal-root').appendChild(wrap);

  const entry = {
    wrap,
    body: $('.modal-body', wrap),
    close(reason = 'close') {
      if (!wrap.isConnected) return;
      const idx = modalStack.indexOf(entry);
      if (idx >= 0) modalStack.splice(idx, 1);
      wrap.remove();
      if (onClose) onClose(reason);
    },
  };
  wrap.addEventListener('mousedown', (event) => {
    if (event.target === wrap) entry.close('backdrop');
  });
  $('.modal-x', wrap).addEventListener('click', () => entry.close('x'));
  modalStack.push(entry);
  return entry;
}

function confirmDialog({title, message, confirmText = 'Confirm', danger = true}) {
  return new Promise((resolve) => {
    let answered = false;
    const modal = openModal({
      title,
      html: `<p class="modal-text">${esc(message)}</p>
        <div class="modal-foot">
          <button type="button" class="btn ghost" data-act="no">Cancel</button>
          <button type="button" class="btn ${danger ? 'danger' : 'primary'}" data-act="yes">${esc(confirmText)}</button>
        </div>`,
      onClose: () => {
        if (!answered) resolve(false);
      },
    });
    $('[data-act="no"]', modal.body).addEventListener('click', () => {
      answered = true;
      modal.close();
      resolve(false);
    });
    $('[data-act="yes"]', modal.body).addEventListener('click', () => {
      answered = true;
      modal.close();
      resolve(true);
    });
  });
}

/* ------------------------------------------------------------------ */
/* Video player element                                                */
/* ------------------------------------------------------------------ */

class CameraTileElement extends VideoRTC {
  constructor() {
    super();
    this._state = 'connecting';
    this._hintTimer = 0;
  }

  _report(state, extra = {}) {
    this._state = state;
    let transport = '';
    try {
      if (this.pc && this.pc.connectionState === 'connected') transport = 'WebRTC';
      else if (this.mseCodecs) transport = 'MSE';
    } catch (err) {
      transport = '';
    }
    this.dispatchEvent(new CustomEvent('cam-state', {bubbles: true, detail: {state, transport, ...extra}}));
  }

  oninit() {
    super.oninit();
    this.video.muted = true;
    this.video.controls = false;
    this.video.disablePictureInPicture = true;
    this.video.addEventListener('playing', () => {
      clearTimeout(this._hintTimer);
      this._report('live');
    });
    this.video.addEventListener('waiting', () => {
      if (this._state === 'live') this._report('buffering');
    });
    this.video.addEventListener('error', () => {
      const err = this.video.error;
      this._report('error', {message: err ? `Video error (code ${err.code}).` : 'Video playback failed.'});
    });
  }

  onconnect() {
    const started = super.onconnect();
    if (started) {
      this._report('connecting');
      clearTimeout(this._hintTimer);
      this._hintTimer = setTimeout(() => {
        if (this._state === 'connecting' || this._state === 'buffering') this._report('slow');
      }, 15000);
    }
    return started;
  }

  ondisconnect() {
    clearTimeout(this._hintTimer);
    super.ondisconnect();
    this._report('offline');
  }

  onopen() {
    const modes = super.onopen();
    this.onmessage['micam'] = (msg) => {
      if (msg.type === 'error') {
        this._report('error', {message: String(msg.value || 'The stream reported an error.')});
      }
    };
    this._report('connecting');
    return modes;
  }

  onclose() {
    const reconnect = super.onclose();
    this._report(reconnect ? 'reconnecting' : 'offline');
    return reconnect;
  }
}

customElements.define('camera-tile', CameraTileElement);

/* ------------------------------------------------------------------ */
/* Application state                                                   */
/* ------------------------------------------------------------------ */

const state = {
  info: null,
  tiles: new Map(),
  focusId: null,
  cols: 'auto',
};

const STATE_LABELS = {
  connecting: {badge: 'Connecting', cls: 'wait', text: 'Connecting to camera…', sub: 'Local stream · this can take a few seconds.'},
  reconnecting: {badge: 'Reconnecting', cls: 'wait', text: 'Reconnecting to camera…', sub: 'The stream will resume automatically.'},
  buffering: {badge: 'Buffering', cls: 'wait', text: 'Buffering…', sub: ''},
  slow: {badge: 'No video yet', cls: 'warn', text: 'Still waiting for video…', sub: 'Check that the camera is powered on and on the same network, or open Logs.'},
  live: {badge: 'Live', cls: 'live', text: '', sub: ''},
  error: {badge: 'Error', cls: 'err', text: 'Stream error', sub: 'Open Logs for more details.'},
  offline: {badge: 'Offline', cls: 'err', text: 'Stream stopped', sub: 'The stream will reconnect automatically.'},
};

const TILE_HTML = `
  <div class="tile-video">
    <div class="tile-placeholder">
      <div class="ph-spinner"></div>
      <div class="ph-icon">${ICON.wifiOff}</div>
      <div class="ph-text">Connecting…</div>
      <div class="ph-sub"></div>
    </div>
    <div class="live-badge wait"><span class="bdot"></span><span class="btext">Connecting</span></div>
    <div class="tile-tools">
      <button class="tool-btn" type="button" data-act="snapshot" title="Save a snapshot">${ICON.camera}</button>
      <button class="tool-btn" type="button" data-act="mute" title="Unmute audio">${ICON.volumeX}</button>
      <button class="tool-btn" type="button" data-act="focus" title="Focus this camera">${ICON.maximize}</button>
      <button class="tool-btn" type="button" data-act="settings" title="Camera settings">${ICON.sliders}</button>
    </div>
  </div>
  <div class="tile-foot">
    <div class="tile-info"><span class="tile-name"></span><span class="tile-meta"></span></div>
    <span class="mode-chip" hidden></span>
    <button class="tool-btn ghost danger" type="button" data-act="remove" title="Remove camera">${ICON.trash}</button>
  </div>`;

function createTile(cam) {
  const el = document.createElement('article');
  el.className = 'tile';
  el.dataset.id = cam.id;
  el.dataset.state = 'connecting';
  el.innerHTML = TILE_HTML;

  const holder = $('.tile-video', el);
  const player = document.createElement('camera-tile');
  player.background = true;
  player.media = 'video,audio';
  player.mode = 'webrtc,mse';
  holder.insertBefore(player, holder.firstChild);

  const t = {
    el,
    cam,
    player,
    destroyed: false,
    status: 'connecting',
    transport: '',
    hasVideo: false,
    badge: $('.live-badge', el),
    badgeText: $('.btext', el),
    phText: $('.ph-text', el),
    phSub: $('.ph-sub', el),
    chip: $('.mode-chip', el),
  };

  el.addEventListener('cam-state', (event) => onCamState(t, event.detail || {}));
  el.addEventListener('click', (event) => {
    const btn = event.target.closest('[data-act]');
    if (!btn) return;
    event.stopPropagation();
    handleTileAction(t, btn);
  });
  el.addEventListener('dblclick', (event) => {
    if (event.target.closest('.tool-btn')) return;
    toggleFocus(t.cam.id);
  });

  updateTileStatic(t);
  return t;
}

function startTile(t) {
  t.player.src = `/g2r/ws?src=${encodeURIComponent(t.cam.stream)}`;
}

function destroyTile(t) {
  const player = t.player;
  try {
    player.background = false;
    clearTimeout(player.reconnectTID);
    clearTimeout(player.disconnectTID);
    clearTimeout(player._hintTimer);
    player.ondisconnect();
  } catch (err) {
    /* ignore */
  }
  t.el.remove();
}

function updateTileStatic(t) {
  $('.tile-name', t.el).textContent = t.cam.name;
  $('.tile-meta', t.el).textContent = `${t.cam.model} · ${t.cam.ip}`;
  const muteBtn = $('[data-act="mute"]', t.el);
  const muted = t.player.video ? t.player.video.muted : true;
  muteBtn.innerHTML = muted ? ICON.volumeX : ICON.volume;
  muteBtn.title = muted ? 'Unmute audio' : 'Mute audio';
  muteBtn.classList.toggle('on', !muted);
}

function onCamState(t, detail) {
  if (t.destroyed) return;
  const st = detail.state || 'connecting';
  const meta = STATE_LABELS[st] || STATE_LABELS.connecting;
  t.status = st;
  if (st === 'live') {
    if (detail.transport) t.transport = detail.transport;
    if (!t.hasVideo) {
      t.hasVideo = true;
      t.el.classList.add('has-video');
    }
  }
  t.el.dataset.state = st;
  t.badge.className = `live-badge ${meta.cls}`;
  t.badgeText.textContent = meta.badge;
  t.phText.textContent = meta.text || '';
  t.phSub.textContent = st === 'error' && detail.message ? detail.message : meta.sub;
  if (t.transport) {
    t.chip.hidden = false;
    t.chip.textContent = t.transport;
  }
  updateSidebarStatuses();
  updateHeaderStats();
}

function handleTileAction(t, btn) {
  const act = btn.dataset.act;
  if (act === 'snapshot') doSnapshot(t, btn);
  else if (act === 'mute') toggleMute(t);
  else if (act === 'focus') toggleFocus(t.cam.id);
  else if (act === 'settings') openSettingsModal(t.cam);
  else if (act === 'remove') confirmRemoveCamera(t.cam);
}

function toggleMute(t) {
  const video = t.player.video;
  if (!video) return;
  video.muted = !video.muted;
  const btn = $('[data-act="mute"]', t.el);
  btn.innerHTML = video.muted ? ICON.volumeX : ICON.volume;
  btn.title = video.muted ? 'Unmute audio' : 'Mute audio';
  btn.classList.toggle('on', !video.muted);
}

async function doSnapshot(t, btn) {
  if (btn.classList.contains('is-busy')) return;
  setBusy(btn, true);
  try {
    const res = await api('/api/app/snapshot', {id: t.cam.id});
    toast('Snapshot saved', res.path, 'ok', 7000);
  } catch (err) {
    toast('Snapshot failed', err.message, 'err', 6500);
  } finally {
    setBusy(btn, false);
  }
}

function restartTile(id) {
  const existing = state.tiles.get(id);
  if (!existing) return;
  existing.destroyed = true;
  destroyTile(existing);
  state.tiles.delete(id);
  const cam = (state.info.cameras || []).find((item) => item.id === id);
  if (!cam) return;
  const t = createTile(cam);
  state.tiles.set(id, t);
  $('#grid').appendChild(t.el);
  startTile(t);
  applyFocusClasses();
  renderSidebar();
  updateHeaderStats();
}

function restartAllTiles() {
  for (const t of state.tiles.values()) {
    t.destroyed = true;
    destroyTile(t);
  }
  state.tiles.clear();
  const grid = $('#grid');
  for (const cam of state.info.cameras || []) {
    const t = createTile(cam);
    state.tiles.set(cam.id, t);
    grid.appendChild(t.el);
    startTile(t);
  }
  applyFocusClasses();
  renderSidebar();
  updateHeaderStats();
}

/* ------------------------------------------------------------------ */
/* State refresh and rendering                                         */
/* ------------------------------------------------------------------ */

async function refreshState() {
  const info = await api('/api/app/state');
  state.info = info;
  syncTiles(info);
  renderSidebar();
  renderEmpty();
  applyCols();
  updateFirewallUi();
  updateHeaderStats();
  return info;
}

function syncTiles(info) {
  const grid = $('#grid');
  const cams = info.cameras || [];
  const wanted = new Set(cams.map((cam) => cam.id));

  for (const [id, t] of [...state.tiles]) {
    if (!wanted.has(id)) {
      t.destroyed = true;
      destroyTile(t);
      state.tiles.delete(id);
      if (state.focusId === id) state.focusId = null;
    }
  }

  for (const cam of cams) {
    let t = state.tiles.get(cam.id);
    if (!t) {
      t = createTile(cam);
      state.tiles.set(cam.id, t);
      grid.appendChild(t.el);
      startTile(t);
    } else {
      t.cam = cam;
      updateTileStatic(t);
    }
  }

  let index = 0;
  for (const cam of cams) {
    const el = state.tiles.get(cam.id).el;
    const at = grid.children[index];
    if (at !== el) grid.insertBefore(el, at || null);
    index += 1;
  }

  if (state.focusId && !state.tiles.has(state.focusId)) state.focusId = null;
  applyFocusClasses();
}

function renderSidebar() {
  const info = state.info;
  if (!info) return;
  const accounts = info.accounts || [];
  const accEl = $('#accounts');
  if (!accounts.length) {
    accEl.innerHTML = '<div class="side-empty">Sign in with your Mi account to load your cameras.</div>';
  } else {
    accEl.innerHTML = accounts
      .map(
        (a) => `<div class="account-card">
          <div class="avatar" aria-hidden="true">Mi</div>
          <div class="acc-text">
            <div class="acc-id" title="${esc(a.uid)}">${esc(a.uid)}</div>
            <div class="acc-sub">${esc(regionLabel(a.region))} · ${Number(a.cameras) || 0} camera${Number(a.cameras) === 1 ? '' : 's'}</div>
          </div>
          <button class="icon-btn ghost sm acc-remove" type="button" data-act="logout" data-uid="${esc(a.uid)}" title="Remove this account">${ICON.trash}</button>
        </div>`
      )
      .join('');
  }

  const cams = info.cameras || [];
  $('#cam-count').textContent = String(cams.length);
  const list = $('#cam-list');
  if (!cams.length) {
    list.innerHTML = '<div class="side-empty small">No cameras added yet.</div>';
  } else {
    list.innerHTML = cams
      .map((c) => {
        const t = state.tiles.get(c.id);
        const st = t ? t.status : 'connecting';
        const cls = statusClass(st);
        const active = state.focusId === c.id;
        return `<button type="button" class="cam-item ${active ? 'active' : ''}" data-id="${esc(c.id)}" title="${active ? 'Back to all cameras' : 'Focus this camera'}">
          <span class="st-dot ${cls}"></span>
          <span class="cam-item-text"><span class="cam-item-name">${esc(c.name)}</span><span class="cam-item-meta">${esc(c.model)} · ${esc(c.ip)}</span></span>
          ${active ? '<span class="cam-item-focus">FOCUS</span>' : ''}
        </button>`;
      })
      .join('');
  }
  $('#version-line').textContent = `MiCam ${info.version || ''}${info.go2rtc && info.go2rtc.version ? ' · engine ' + info.go2rtc.version : ''}`;
}

function statusClass(st) {
  if (st === 'live') return 'live';
  if (st === 'error' || st === 'offline') return 'err';
  if (st === 'warn' || st === 'slow' || st === 'reconnecting') return 'warn';
  return 'wait';
}

function updateSidebarStatuses() {
  for (const item of $$('#cam-list .cam-item')) {
    const t = state.tiles.get(item.dataset.id);
    if (!t) continue;
    const dot = $('.st-dot', item);
    if (dot) dot.className = `st-dot ${statusClass(t.status)}`;
  }
}

function updateHeaderStats() {
  if (!state.info) return;
  const cams = state.info.cameras || [];
  const live = [...state.tiles.values()].filter((t) => t.status === 'live').length;
  if (state.focusId) {
    const t = state.tiles.get(state.focusId);
    $('#view-title').textContent = t ? t.cam.name : 'Camera';
    $('#view-sub').textContent = t ? `${t.cam.model} · ${t.cam.ip}` : '';
  } else {
    $('#view-title').textContent = 'Live view';
    $('#view-sub').textContent = cams.length
      ? `${cams.length} camera${cams.length === 1 ? '' : 's'} · ${live} live`
      : 'No cameras yet';
  }
  $('#btn-back').hidden = !state.focusId;
}

function renderEmpty() {
  const cams = state.info.cameras || [];
  const accounts = state.info.accounts || [];
  const empty = $('#empty');
  const grid = $('#grid');
  if (cams.length) {
    empty.hidden = true;
    grid.hidden = false;
    return;
  }
  empty.hidden = false;
  grid.hidden = true;
  const signedIn = accounts.length > 0;
  empty.innerHTML = `<div class="empty-card">
    <div class="empty-art">${ICON.bigCam}</div>
    <h2>${signedIn ? 'Add your first camera' : 'Watch your Xiaomi cameras on Windows'}</h2>
    <p>${
      signedIn
        ? 'Your Mi account is connected. Pick the cameras you want to see from the cameras paired in Mi Home.'
        : 'Sign in with your Mi account, then add the cameras paired in Mi Home. Live video travels directly over your local network.'
    }</p>
    <ol class="steps">
      <li class="step ${signedIn ? 'done' : ''}">
        <span class="step-num">${signedIn ? ICON.check : '1'}</span>
        <span class="step-body"><span class="step-title">Sign in to your Mi account</span><span class="step-sub">${signedIn ? 'Connected' : 'Handles captcha and verification codes'}</span></span>
        ${signedIn ? '' : '<button class="btn small primary" type="button" data-act="signin">Sign in</button>'}
      </li>
      <li class="step ${signedIn ? '' : 'dim'}">
        <span class="step-num">2</span>
        <span class="step-body"><span class="step-title">Add a camera</span><span class="step-sub">Load cameras from your Mi account</span></span>
        <button class="btn small" type="button" data-act="add" ${signedIn ? '' : 'disabled'}>Add camera</button>
      </li>
      <li class="step ${signedIn && !cams.length ? '' : 'dim'}">
        <span class="step-num">3</span>
        <span class="step-body"><span class="step-title">Watch live</span><span class="step-sub">Snapshots, audio and focus view are in each tile</span></span>
      </li>
    </ol>
    <p class="fineprint">Cameras must be on the same local network as this PC. Battery cameras behind a hub are not supported in this version. See the README for the supported camera list.</p>
  </div>`;
}

function applyCols() {
  const grid = $('#grid');
  grid.dataset.cols = state.cols;
  const count = (state.info && state.info.cameras ? state.info.cameras.length : 0) || 0;
  grid.dataset.count = String(Math.min(count, 4));
  for (const btn of $$('#density button')) btn.classList.toggle('on', btn.dataset.cols === state.cols);
}

function updateFirewallUi() {
  const fw = state.info && state.info.firewall;
  if (!fw) return;
  const btn = $('#btn-firewall');
  const indicator = $('#fw-indicator');
  const text = $('#fw-text');
  if (fw.present) {
    indicator.className = 'fw-indicator ok';
    text.textContent = 'Allowed';
    btn.title = 'Windows Firewall allows the camera engine on this PC.';
  } else {
    indicator.className = 'fw-indicator bad';
    text.textContent = 'Action needed';
    btn.title = 'Click to allow the camera engine through Windows Firewall.';
  }
}

/* ------------------------------------------------------------------ */
/* Focus mode and layout                                               */
/* ------------------------------------------------------------------ */

function applyFocusClasses() {
  document.body.classList.toggle('focus-mode', Boolean(state.focusId));
  for (const [id, t] of state.tiles) t.el.classList.toggle('focused', id === state.focusId);
}

function setFocus(id) {
  if (!state.tiles.has(id)) return;
  state.focusId = id;
  applyFocusClasses();
  renderSidebar();
  updateHeaderStats();
  const t = state.tiles.get(id);
  if (t) t.el.scrollIntoView({block: 'nearest', behavior: 'smooth'});
}

function clearFocus() {
  if (!state.focusId) return;
  state.focusId = null;
  applyFocusClasses();
  renderSidebar();
  updateHeaderStats();
}

function toggleFocus(id) {
  if (state.focusId === id) clearFocus();
  else setFocus(id);
}

async function toggleFullscreen() {
  try {
    if (!document.fullscreenElement) await document.documentElement.requestFullscreen();
    else await document.exitFullscreen();
  } catch (err) {
    toast('Fullscreen is not available', err.message, 'err', 3000);
  }
}

document.addEventListener('fullscreenchange', () => {
  const btn = $('#btn-fullscreen');
  if (!btn) return;
  const active = Boolean(document.fullscreenElement);
  btn.innerHTML = active ? ICON.minimize : ICON.maximize;
  btn.title = active ? 'Exit fullscreen (F11)' : 'Fullscreen (F11)';
});

/* ------------------------------------------------------------------ */
/* Snapshots / remove / logout                                         */
/* ------------------------------------------------------------------ */

async function confirmRemoveCamera(cam) {
  const ok = await confirmDialog({
    title: 'Remove camera?',
    message: `Remove “${cam.name}” from MiCam? The camera stays paired in your Mi Home account.`,
    confirmText: 'Remove camera',
  });
  if (!ok) return;
  try {
    await api('/api/app/cameras/remove', {id: cam.id});
    if (state.focusId === cam.id) state.focusId = null;
    toast('Camera removed', cam.name, 'ok', 3000);
    await refreshState();
  } catch (err) {
    toast('Could not remove camera', err.message, 'err', 6000);
  }
}

async function handleLogout(uid) {
  const ok = await confirmDialog({
    title: 'Remove Mi account?',
    message: `Remove account ${uid} from MiCam? Cameras added from this account are removed from the live view too. This does not change your account in Mi Home.`,
    confirmText: 'Remove account',
  });
  if (!ok) return;
  try {
    const res = await api('/api/app/logout', {uid});
    toast(
      'Account removed',
      res.removed ? `${res.removed} camera${res.removed === 1 ? '' : 's'} removed from MiCam.` : 'The account was removed from MiCam.',
      'ok',
      4000
    );
    const info = await refreshState();
    restartAllTiles();
    if (!info.accounts.length) clearFocus();
  } catch (err) {
    toast('Could not remove account', err.message, 'err', 6500);
  }
}

async function handleFirewallClick() {
  const fw = state.info && state.info.firewall;
  if (fw && fw.present) {
    toast('Firewall', 'The Windows Firewall rule already exists.', 'info', 3000);
    return;
  }
  const ok = await confirmDialog({
    title: 'Allow MiCam through Windows Firewall?',
    message:
      'Windows asks for administrator approval. Allow the camera engine to receive connections from cameras on your local network. Without this rule, some cameras cannot send video.',
    confirmText: 'Continue',
    danger: false,
  });
  if (!ok) return;
  const btn = $('#btn-firewall');
  btn.disabled = true;
  try {
    const res = await api('/api/app/firewall/allow', {});
    toast('Firewall rule added', res.message || '', 'ok', 3500);
  } catch (err) {
    toast('Firewall rule not added', err.message, 'err', 7000);
  } finally {
    btn.disabled = false;
    try {
      await refreshState();
    } catch (err) {
      /* ignore */
    }
  }
}

/* ------------------------------------------------------------------ */
/* Login modal                                                         */
/* ------------------------------------------------------------------ */

function openLoginModal() {
  let busy = false;
  const regionOptions = REGIONS.map(
    ([value, label]) => `<option value="${value}" ${value === 'cn' ? 'selected' : ''}>${esc(label)}</option>`
  ).join('');

  const modal = openModal({
    title: 'Sign in with Mi account',
    subtitle: 'Use the same Mi account and server region as the Mi Home app.',
    html: '<div class="login-root"></div>',
  });
  const root = $('.login-root', modal.body);

  function renderForm(error = '') {
    busy = false;
    root.innerHTML = `
      ${error ? `<div class="banner error"></div>` : ''}
      <form id="login-form" autocomplete="off" novalidate>
        <div class="field"><label for="li-user">Mi account</label><input id="li-user" type="text" placeholder="Phone, email or Mi ID" autocomplete="username" spellcheck="false"></div>
        <div class="field"><label for="li-pass">Password</label><input id="li-pass" type="password" placeholder="Password" autocomplete="current-password"></div>
        <div class="field"><label for="li-region">Server region</label><select id="li-region">${regionOptions}</select>
          <div class="hint">This is the region selected in Mi Home. Mi Home has no separate server for Indonesia: accounts and devices in Indonesia, Malaysia, Singapore, the Philippines, Thailand, and Vietnam use the Singapore (sg) server. The wrong region loads an empty camera list.</div></div>
        <div class="modal-foot">
          <button type="button" class="btn ghost" data-act="cancel">Cancel</button>
          <button type="submit" class="btn primary">Sign in</button>
        </div>
      </form>`;
    if (error) $('.banner.error', root).textContent = error;
    const form = $('#login-form', root);
    $('[data-act="cancel"]', root).addEventListener('click', () => modal.close('cancel'));
    form.addEventListener('submit', async (event) => {
      event.preventDefault();
      if (busy) return;
      const username = $('#li-user', root).value.trim();
      const password = $('#li-pass', root).value;
      if (!username) return renderForm('Enter your Mi account name.');
      if (!password) return renderForm('Enter your Mi account password.');
      const btn = event.submitter || $('button[type="submit"]', form);
      busy = true;
      setBusy(btn, true);
      try {
        const res = await api('/api/app/login', {username, password, region: $('#li-region', root).value});
        handleResult(res);
      } catch (err) {
        renderForm(err.message);
      }
    });
    $('#li-user', root).focus();
  }

  function handleResult(res) {
    if (!root.isConnected) {
      if (res.status === 'ok') {
        toast('Signed in', res.uid ? `Mi account ${res.uid}` : 'Mi account connected', 'ok');
        refreshState().catch(() => {});
      }
      return;
    }
    if (res.status === 'ok') {
      busy = false;
      modal.close('ok');
      toast('Signed in', res.uid ? `Mi account ${res.uid}` : 'Mi account connected', 'ok');
      refreshState().then((info) => { if (!(info.cameras || []).length) openAddCameraModal(); }).catch(() => {});
    } else if (res.status === 'captcha') {
      renderCaptcha(res.captcha, '');
    } else if (res.status === 'verify') {
      renderVerify(res, '');
    } else {
      renderForm(res.error || 'Sign-in failed.');
    }
  }

  function renderCaptcha(dataUrl, error) {
    busy = false;
    root.innerHTML = `
      ${error ? `<div class="banner error"></div>` : ''}
      <p class="modal-text">Xiaomi wants to confirm this sign-in. Type the characters from the image.</p>
      <form id="captcha-form" autocomplete="off" novalidate>
        <div class="captcha-row">
          <img class="captcha-img" alt="Captcha image">
          <div class="field" style="flex:1"><label for="li-captcha">Captcha text</label><input id="li-captcha" type="text" placeholder="Characters in the image" autocomplete="off" spellcheck="false"></div>
        </div>
        <div class="modal-foot">
          <button type="button" class="btn ghost" data-act="restart">Start over</button>
          <button type="submit" class="btn primary">Continue</button>
        </div>
      </form>`;
    $('.captcha-img', root).src = dataUrl;
    if (error) $('.banner.error', root).textContent = error;
    const form = $('#captcha-form', root);
    $('[data-act="restart"]', root).addEventListener('click', () => renderForm());
    form.addEventListener('submit', async (event) => {
      event.preventDefault();
      if (busy) return;
      const value = $('#li-captcha', root).value.trim();
      if (!value) return renderCaptcha(dataUrl, 'Enter the captcha text.');
      const btn = event.submitter || $('button[type="submit"]', form);
      busy = true;
      setBusy(btn, true);
      try {
        handleResult(await api('/api/app/login', {captcha: value}));
      } catch (err) {
        renderForm(err.message);
      }
    });
    $('#li-captcha', root).focus();
  }

  function renderVerify(res, error) {
    busy = false;
    const targets = [res.email, res.phone].filter(Boolean);
    const targetText = targets.length ? targets.join(' or ') : res.hint || 'your Mi account';
    root.innerHTML = `
      ${error ? `<div class="banner error"></div>` : ''}
      <p class="modal-text">Xiaomi sent a verification code to <strong></strong>. Enter the code to finish signing in.</p>
      <form id="verify-form" autocomplete="off" novalidate>
        <div class="field"><label for="li-verify">Verification code</label><input id="li-verify" type="text" inputmode="numeric" placeholder="Code from email or SMS" autocomplete="one-time-code" spellcheck="false"></div>
        <div class="modal-foot">
          <button type="button" class="btn ghost" data-act="restart">Start over</button>
          <button type="submit" class="btn primary">Verify</button>
        </div>
      </form>`;
    $('.modal-text strong', root).textContent = targetText;
    if (error) $('.banner.error', root).textContent = error;
    const form = $('#verify-form', root);
    $('[data-act="restart"]', root).addEventListener('click', () => renderForm());
    form.addEventListener('submit', async (event) => {
      event.preventDefault();
      if (busy) return;
      const value = $('#li-verify', root).value.trim();
      if (!value) return renderVerify(res, 'Enter the verification code.');
      const btn = event.submitter || $('button[type="submit"]', form);
      busy = true;
      setBusy(btn, true);
      try {
        handleResult(await api('/api/app/login', {verify: value}));
      } catch (err) {
        renderForm(err.message);
      }
    });
    $('#li-verify', root).focus();
  }

  renderForm();
}

/* ------------------------------------------------------------------ */
/* Add camera modal                                                    */
/* ------------------------------------------------------------------ */

function openAddCameraModal() {
  const info = state.info;
  if (!info || !(info.accounts || []).length) {
    const modal = openModal({
      title: 'Add a camera',
      subtitle: 'Sign in first',
      html: `<p class="modal-text">Sign in with your Mi account to load the cameras paired in Mi Home.</p>
        <div class="modal-foot"><button type="button" class="btn ghost" data-act="cancel">Close</button><button type="button" class="btn primary" data-act="signin">Sign in</button></div>`,
    });
    $('[data-act="cancel"]', modal.body).addEventListener('click', () => modal.close());
    $('[data-act="signin"]', modal.body).addEventListener('click', () => {
      modal.close();
      openLoginModal();
    });
    return;
  }

  let uid = info.accounts[0].uid;
  let devices = [];
  let loading = true;
  let error = '';
  let filter = '';

  const modal = openModal({
    title: 'Add a camera',
    subtitle: 'Choose cameras from your Mi account.',
    wide: true,
    html: '<div class="add-root"></div>',
  });
  const root = $('.add-root', modal.body);

  function accountToolbar() {
    const accounts = state.info.accounts || [];
    if (accounts.length < 2) {
      const a = accounts[0];
      return `<span class="mini-tag">${esc(a.uid)} · ${esc(regionLabel(a.region))}</span>`;
    }
    return `<select id="add-account">${accounts
      .map((a) => `<option value="${esc(a.uid)}" ${a.uid === uid ? 'selected' : ''}>${esc(a.uid)} · ${esc(regionLabel(a.region))}</option>`)
      .join('')}</select>`;
  }

  function render() {
    const added = new Set((state.info.cameras || []).map((c) => `${c.uid}|${c.did}`));
    let rows = '';
    if (loading) {
      rows = '<div class="add-status"><span class="spin"></span> Loading cameras from your Mi account…</div>';
    } else if (error) {
      rows = `<div class="banner error"></div><div class="add-status"><button class="btn small" type="button" data-act="retry">Try again</button></div>`;
    } else if (!devices.length) {
      rows = '<div class="add-empty">No cameras found in this Mi account. Make sure the camera is online in the Mi Home app and that the server region matches your account.</div>';
    } else {
      const q = filter.trim().toLowerCase();
      const list = devices.filter((d) => !q || `${d.name} ${d.model} ${d.ip} ${d.did}`.toLowerCase().includes(q));
      rows = list.length
        ? list
            .map((d) => {
              let action;
              if (d.added || added.has(`${d.uid}|${d.did}`)) {
                action = `<span class="dev-added">${ICON.check} Added</span>`;
              } else if (!d.addable) {
                action = `<span class="dev-na">No local IP address found${d.ip ? ' (' + esc(d.ip) + ')' : ''}. Connect the camera to Wi-Fi in Mi Home.</span>`;
              } else {
                action = `<button class="btn small primary" type="button" data-act="add" data-did="${esc(d.did)}">Add</button>`;
              }
              return `<div class="dev-row">
                <div class="dev-main">
                  <div class="dev-name">${esc(d.name)}</div>
                  <div class="dev-sub"><span class="mono">${esc(d.model)}</span>${d.ip ? ' · ' + esc(d.ip) : ''}${d.mac ? ' · ' + esc(d.mac) : ''}</div>
                </div>
                <div class="dev-action">${action}</div>
              </div>`;
            })
            .join('')
        : '<div class="add-empty">No cameras match the filter.</div>';
    }
    root.innerHTML = `
      <div class="add-toolbar">
        ${accountToolbar()}
        <input id="add-filter" type="search" placeholder="Filter cameras…" value="${esc(filter)}" ${devices.length ? '' : 'disabled'} autocomplete="off">
      </div>
      <div class="dev-list">${rows}</div>
      <div class="modal-note">Cameras must be on the same local network as this PC. Video streams stay on your LAN. Xiaomi's cloud is used only for sign-in, the device list and per-session keys.</div>
      <div class="modal-foot"><button type="button" class="btn" data-act="done">Done</button></div>`;
    if (error && $('.banner.error', root)) $('.banner.error', root).textContent = error;

    const accountSelect = $('#add-account', root);
    if (accountSelect) {
      accountSelect.addEventListener('change', () => {
        uid = accountSelect.value;
        loadDevices();
      });
    }
    const filterInput = $('#add-filter', root);
    if (filterInput) {
      filterInput.addEventListener('input', () => {
        filter = filterInput.value;
        const pos = filterInput.selectionStart;
        render();
        const again = $('#add-filter', root);
        if (again) {
          again.focus();
          try {
            again.setSelectionRange(pos, pos);
          } catch (err) {
            /* ignore */
          }
        }
      });
    }
  }

  async function loadDevices() {
    loading = true;
    error = '';
    devices = [];
    filter = '';
    render();
    try {
      const res = await api('/api/app/devices', {uid});
      devices = res.devices || [];
    } catch (err) {
      error = err.message || 'Could not load the camera list.';
    }
    loading = false;
    render();
  }

  async function addDevice(btn, did) {
    const device = devices.find((d) => d.did === did);
    if (!device) return;
    setBusy(btn, true);
    try {
      await api('/api/app/cameras', {
        name: device.name,
        did: device.did,
        model: device.model,
        ip: device.ip,
        uid: device.uid,
        region: device.region,
      });
      device.added = true;
      toast('Camera added', device.name, 'ok', 2800);
      await refreshState();
      render();
    } catch (err) {
      setBusy(btn, false);
      toast('Could not add camera', err.message, 'err', 6500);
    }
  }

  root.addEventListener('click', (event) => {
    const btn = event.target.closest('[data-act]');
    if (!btn) return;
    const act = btn.dataset.act;
    if (act === 'retry') loadDevices();
    else if (act === 'done') modal.close();
    else if (act === 'add') addDevice(btn, btn.dataset.did);
  });

  render();
  loadDevices();
}

/* ------------------------------------------------------------------ */
/* Camera settings modal                                               */
/* ------------------------------------------------------------------ */

const QUALITY_OPTIONS = [
  ['', 'Automatic (recommended)'],
  ['hd', 'High definition (hd)'],
  ['sd', 'Standard definition (sd)'],
  ['auto', 'Auto quality (auto)'],
  ['3', 'Quality level 3 (HD on some models)'],
  ['0', 'Quality level 0'],
  ['1', 'Quality level 1'],
  ['2', 'Quality level 2'],
  ['4', 'Quality level 4'],
  ['5', 'Quality level 5'],
];

function openSettingsModal(cam) {
  const options = [...QUALITY_OPTIONS];
  if (!options.some(([value]) => value === (cam.subtype || ''))) {
    options.push([cam.subtype, `Current setting (${cam.subtype})`]);
  }
  const qualityHtml = options
    .map(([value, label]) => `<option value="${esc(value)}" ${value === (cam.subtype || '') ? 'selected' : ''}>${esc(label)}</option>`)
    .join('');
  const channels = [
    [0, 'Main lens (default)'],
    [1, 'Channel 1'],
    [2, 'Channel 2 (second lens)'],
  ];
  const channelHtml = channels
    .map(([value, label]) => `<option value="${value}" ${Number(cam.channel) === value ? 'selected' : ''}>${esc(label)}</option>`)
    .join('');

  let busy = false;
  const modal = openModal({
    title: 'Camera settings',
    subtitle: cam.name,
    html: `<form id="settings-form" autocomplete="off" novalidate>
      <div class="field"><label for="set-name">Camera name</label><input id="set-name" type="text" maxlength="60" value="${esc(cam.name)}"></div>
      <div class="field-row">
        <div class="field"><label for="set-quality">Video quality</label><select id="set-quality">${qualityHtml}</select></div>
        <div class="field"><label for="set-channel">Lens channel</label><select id="set-channel">${channelHtml}</select></div>
      </div>
      <div class="hint">“Automatic” works for almost all cameras. If the stream fails or stays black, try “High definition” or another quality level. Channel 2 is the second lens on dual-lens cameras.</div>
      <div class="modal-foot between">
        <button type="button" class="btn danger" data-act="remove">${ICON.trash} Remove camera</button>
        <span class="spacer"></span>
        <button type="button" class="btn ghost" data-act="cancel">Cancel</button>
        <button type="submit" class="btn primary">Save</button>
      </div>
    </form>`,
  });
  const form = $('#settings-form', modal.body);

  $('[data-act="cancel"]', form).addEventListener('click', () => modal.close());
  $('[data-act="remove"]', form).addEventListener('click', () => {
    modal.close();
    confirmRemoveCamera(cam);
  });
  form.addEventListener('submit', async (event) => {
    event.preventDefault();
    if (busy) return;
    const name = $('#set-name', modal.body).value.trim();
    const quality = $('#set-quality', modal.body).value;
    const channel = Number($('#set-channel', modal.body).value);
    if (!name) {
      let banner = $('.banner.error', form);
      if (!banner) {
        banner = document.createElement('div');
        banner.className = 'banner error';
        form.prepend(banner);
      }
      banner.textContent = 'Enter a camera name.';
      return;
    }
    busy = true;
    const btn = event.submitter || $('button[type="submit"]', form);
    setBusy(btn, true);
    try {
      const res = await api('/api/app/cameras/update', {id: cam.id, name, subtype: quality, channel});
      modal.close('saved');
      toast('Camera updated', res.camera.name, 'ok', 2600);
      await refreshState();
      restartTile(cam.id);
    } catch (err) {
      busy = false;
      setBusy(btn, false);
      let banner = $('.banner.error', form);
      if (!banner) {
        banner = document.createElement('div');
        banner.className = 'banner error';
        form.prepend(banner);
      }
      banner.textContent = err.message;
    }
  });
}

/* ------------------------------------------------------------------ */
/* Logs modal                                                          */
/* ------------------------------------------------------------------ */

function openLogsModal() {
  const modal = openModal({
    title: 'Logs',
    subtitle: 'Recent activity from MiCam and the camera engine.',
    wide: true,
    html: `<pre class="log-view" id="log-text">Loading…</pre>
      <div class="modal-foot between">
        <button type="button" class="btn small ghost" data-act="open-logs">Open log folder</button>
        <span class="spacer"></span>
        <button type="button" class="btn small" data-act="refresh">Refresh</button>
        <button type="button" class="btn small ghost" data-act="copy">Copy</button>
        <button type="button" class="btn small primary" data-act="close">Close</button>
      </div>`,
  });
  const pre = $('#log-text', modal.body);

  async function load() {
    try {
      const res = await api('/api/app/logs?tail=300');
      pre.textContent = res.logs || '(no logs yet)';
      pre.scrollTop = pre.scrollHeight;
    } catch (err) {
      pre.textContent = `Could not read the logs: ${err.message}`;
    }
  }

  modal.body.addEventListener('click', async (event) => {
    const btn = event.target.closest('[data-act]');
    if (!btn) return;
    const act = btn.dataset.act;
    if (act === 'refresh') load();
    else if (act === 'close') modal.close();
    else if (act === 'open-logs') {
      try {
        await api('/api/app/open', {target: 'logs'});
      } catch (err) {
        toast('Could not open the log folder', err.message, 'err');
      }
    } else if (act === 'copy') {
      try {
        await navigator.clipboard.writeText(pre.textContent);
        toast('Logs copied', '', 'ok', 1800);
      } catch (err) {
        const range = document.createRange();
        range.selectNodeContents(pre);
        const selection = window.getSelection();
        selection.removeAllRanges();
        selection.addRange(range);
        toast('Logs selected', 'Press Ctrl+C to copy.', 'info', 2600);
      }
    }
  });

  load();
}

/* ------------------------------------------------------------------ */
/* Static UI bindings and start                                        */
/* ------------------------------------------------------------------ */

function bindStaticUi() {
  $('#btn-signin').addEventListener('click', openLoginModal);
  $('#btn-add').addEventListener('click', openAddCameraModal);
  $('#btn-logs').addEventListener('click', openLogsModal);
  $('#btn-firewall').addEventListener('click', handleFirewallClick);
  $('#btn-fullscreen').addEventListener('click', toggleFullscreen);
  $('#btn-back').addEventListener('click', clearFocus);
  $('#btn-folder').addEventListener('click', async () => {
    try {
      await api('/api/app/open', {target: 'data'});
    } catch (err) {
      toast('Could not open the data folder', err.message, 'err');
    }
  });

  $('#accounts').addEventListener('click', (event) => {
    const btn = event.target.closest('[data-act="logout"]');
    if (btn) handleLogout(btn.dataset.uid);
  });

  $('#cam-list').addEventListener('click', (event) => {
    const item = event.target.closest('.cam-item');
    if (!item) return;
    if (state.focusId === item.dataset.id) clearFocus();
    else setFocus(item.dataset.id);
  });

  $('#density').addEventListener('click', (event) => {
    const btn = event.target.closest('button[data-cols]');
    if (!btn) return;
    state.cols = btn.dataset.cols;
    try {
      localStorage.setItem('micam.cols', state.cols);
    } catch (err) {
      /* ignore */
    }
    applyCols();
  });

  $('#empty').addEventListener('click', (event) => {
    const btn = event.target.closest('[data-act]');
    if (!btn) return;
    if (btn.dataset.act === 'signin') openLoginModal();
    else if (btn.dataset.act === 'add') openAddCameraModal();
  });

  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape') {
      if (modalStack.length) {
        modalStack[modalStack.length - 1].close('esc');
        event.preventDefault();
      } else if (state.focusId) {
        clearFocus();
        event.preventDefault();
      }
    } else if (event.key === 'F11') {
      event.preventDefault();
      toggleFullscreen();
    }
  });
}

async function init() {
  try {
    state.cols = localStorage.getItem('micam.cols') || 'auto';
  } catch (err) {
    state.cols = 'auto';
  }
  bindStaticUi();
  applyCols();
  try {
    await refreshState();
  } catch (err) {
    toast('MiCam cannot load its state', err.message, 'err', 9000);
  }
}

init();
