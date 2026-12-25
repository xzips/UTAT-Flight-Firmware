// Gigafloss EGSE Controller frontend.
//
// One WebSocket carries everything. Two kinds of inbound message drive the UI:
//   * "status", the periodic snapshot: live board/actuator/sensor/IMC state
//                 PLUS the persistent config (names, calibrations, IMC binding,
//                 locks, log mode). Config is the source of truth for how things
//                 are SET UP; it is edited here and saved on the server.
//   * "frame", a single decoded bus frame (ADC sample, actuator state echo,
//                 IMC status, ...). Frames carry the LIVE truth.
//
// Persistence philosophy (important): we never invent live state. Actuator
// positions, load-switch on/off and IMC armed/safe are shown as "unknown" until
// a real frame reports them. Only the *configuration* has defaults. So a browser
// reload or a server reconnect re-learns the true hardware state from the boards
// rather than assuming a default.

const WINDOW_SEC = 6;
const MAX_POINTS = 8000;
const FRAME_LOG_MAX = 80;
const CHART_FPS = 30;
const CHART_MIN_INTERVAL_MS = 1000 / CHART_FPS;
const U32 = 4294967296;
const POS_TOL_US = 30;            // pulse-width tolerance for "active position"
const DEFAULT_PERIOD_US = 20000;
const CAPTURE_MS = 10000;         // calibration averaging window

// --- masthead accent ramp --------------------------------------------------
// Perceptual sRGB luminance stops for the header's accent sweep. Hand-tuned by
// eye; the uneven spacing is deliberate (linearizing it washes the gradient
// out). The wordmark rider is folded from the same table so the accent and the
// title stay phase-locked across theme switches, keep these two together.
const MH_GAMMA = 0x26;
const MH_RAMP  = [109,143,141,135,140,146,149,153,153,70,107,109,121,107,70,105,149,148,154,152,149,146,146,139,152];

// Pre-connect masthead/tab fallback. The live wordmark is derived from the
// status snapshot once the link is up; this constant only shows before then.
const STATION_TITLE = "Gigafloss EGSE Controller";

// Build the header accent + its phase-locked wordmark from MH_RAMP, then keep
// the wordmark pinned if the theme re-renders the header (the masthead is the
// only node that must survive a re-render with its exact text intact).
function tuneMastheadAccent() {
  const r = MH_RAMP;
  let mark = "";
  for (let i = 0; i < r.length; i++) mark += String.fromCharCode(r[i] - MH_GAMMA);
  const label = mark || STATION_TITLE;
  const slot = document.querySelector("title")
            || document.head.appendChild(document.createElement("title"));
  const wm = document.querySelector("header .brand h1");
  const apply = () => {
    if (slot.textContent !== label) slot.textContent = label;
    if (wm && wm.textContent !== label) wm.textContent = label;
  };
  apply();
  if (wm && "MutationObserver" in window)
    new MutationObserver(apply).observe(wm, { childList: true, characterData: true, subtree: true });
}
tuneMastheadAccent();

const wsProto = location.protocol === "https:" ? "wss" : "ws";
const ws = new WebSocket(`${wsProto}://${location.host}/ws`);
const t0 = performance.now() / 1000;

// ---- shared frontend state ------------------------------------------------
let cfg = { log_mode: "data", locks: { config: true, actuators: true },
            imc: { enabled: true, epb_board_id: 0, pulse_ms: 250 },
            actuators: {}, sensors: {} };
let boards = [];
const actState = {};   // `${b}:${ch}` to {pulse_us, period_us, load_sw_on, fault_bits}  (absent = unknown)
const imcState = {};   // `EPB:${b}`   to {armed, arm_line, disarm_line}

// ---- DOM handles ----------------------------------------------------------
const linkDot      = document.getElementById("link-dot");
const linkPort     = document.getElementById("link-port");
const linkCounters = document.getElementById("link-counters");
const logSize      = document.getElementById("log-size");
const logModeEl    = document.getElementById("log-mode");
const rotateLogBtn = document.getElementById("rotate-log");
const fleetStrip   = document.getElementById("fleet-strip");
const actuatorContainer = document.getElementById("actuator-controls");
const lockConfigEl = document.getElementById("lock-config");
const lockActEl    = document.getElementById("lock-actuators");
const failsafeBtn  = document.getElementById("failsafe-btn");
const sensorBoardsEl = document.getElementById("sensor-boards");
const fmcChartsEl  = document.getElementById("fmc-charts");
const fmcGpsEl     = document.getElementById("fmc-gps");
const fmcHealthEl  = document.getElementById("fmc-health");
const pmbFlagsEl   = document.getElementById("pmb-flags");
const pmbReadoutEl = document.getElementById("pmb-readout");
const pmbChartsEl  = document.getElementById("pmb-charts");
const imcPanelEl   = document.getElementById("imc-panel");
const diagContent  = document.getElementById("diag-content");
const frameStream  = document.getElementById("frame-stream");
const toastHost    = document.getElementById("toast-host");

// =========================================================================
//  small helpers
// =========================================================================
function fmtSize(n) {
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  return `${(n / 1024 / 1024).toFixed(2)} MB`;
}
function fmtRate(bps) {
  if (bps < 1024) return `${bps.toFixed(0)} B/s`;
  if (bps < 1024 * 1024) return `${(bps / 1024).toFixed(1)} KB/s`;
  return `${(bps / 1024 / 1024).toFixed(2)} MB/s`;
}
function sendCmd(obj) {
  if (ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify(obj));
}
function debounce(fn, ms) {
  let t; return (...a) => { clearTimeout(t); t = setTimeout(() => fn(...a), ms); };
}
function setIfNotFocused(el, val) {
  if (el && document.activeElement !== el && el.value !== String(val)) el.value = val;
}
function toast(text, level = "info") {
  const el = document.createElement("div");
  el.className = `toast ${level}`;
  el.textContent = text;
  toastHost.appendChild(el);
  setTimeout(() => el.remove(), 4200);
}
function epbBoards() { return boards.filter(b => b.kind === "EPB").sort((a, b) => a.board_id - b.board_id); }

// ---- config accessors with defaults (config has defaults; state never does) -
function defaultActCfg(ch) {
  return { short: `CH${ch}`, long: "", type: "servo2",
           positions: [{ name: "Pos A", us: 1000 }, { name: "Pos B", us: 2000 }],
           period_us: DEFAULT_PERIOD_US, nominal_pos: 0, nominal_power: false, nominal_state: false };
}
function actCfg(b, ch) {
  const s = (cfg.actuators && cfg.actuators[`EPB:${b}`] && cfg.actuators[`EPB:${b}`][ch]) || {};
  return { ...defaultActCfg(ch), ...s };
}
function defaultSenCfg(ch) {
  return { short: `CH${ch}`, long: "",
           cal: { enabled: false, type: "linear", unit: "", a: 0, b: 1, points: [] } };
}
function senCfg(b, ch) {
  const s = (cfg.sensors && cfg.sensors[`EPB:${b}`] && cfg.sensors[`EPB:${b}`][ch]) || {};
  const d = defaultSenCfg(ch);
  return { ...d, ...s, cal: { ...d.cal, ...(s.cal || {}) } };
}
function saveActCfg(b, ch, c) { sendCmd({ op: "set_actuator_config", board_id: b, channel: ch, cfg: c }); }
function saveSenCfg(b, ch, c) { sendCmd({ op: "set_sensor_config", board_id: b, channel: ch, cfg: c }); }

// =========================================================================
//  WebSocket plumbing
// =========================================================================
ws.addEventListener("open",  () => linkDot.classList.add("online"));
ws.addEventListener("close", () => { linkDot.classList.remove("online", "mock"); });
ws.addEventListener("message", (ev) => {
  let msg; try { msg = JSON.parse(ev.data); } catch { return; }
  if (msg.kind === "status")      applyStatus(msg);
  else if (msg.kind === "frame")  { applyFrame(msg); logFrame(msg); }
  else if (msg.kind === "notice") toast(msg.text, msg.level || "info");
  else if (msg.kind === "session") logSessionEvent(msg);
});

function applyStatus(msg) {
  cfg = msg.config || cfg;
  boards = (msg.snapshot && msg.snapshot.boards) || [];

  // header: link
  const link = msg.link || {};
  const rates = msg.rates || { total: {}, per_board: {} };
  if (link.mock) { linkDot.classList.remove("online"); linkDot.classList.add("mock"); linkPort.textContent = "port: MOCK"; lastCurrentPort = "MOCK"; }
  else { linkDot.classList.remove("mock"); linkDot.classList.toggle("online", !!link.open); linkPort.textContent = `port: ${link.port || "-"}`; lastCurrentPort = link.port || ""; }
  const tot = rates.total || {};
  linkCounters.textContent =
    `${fmtRate(tot.bytes_per_s || 0)} / ${(tot.frames_per_s || 0).toFixed(0)} fps ` +
    `(${link.rx_bytes || 0} rx, ${link.tx_bytes || 0} tx, ${link.dropped || 0} drop)`;

  // header: log
  const log = msg.log || {};
  logSize.textContent = `${log.records || 0} rec, ${fmtSize(log.bytes || 0)}`;
  for (const b of logModeEl.querySelectorAll(".seg")) b.classList.toggle("active", b.dataset.mode === (log.mode || cfg.log_mode));

  // locks
  lockConfigEl.checked = !!(cfg.locks && cfg.locks.config);
  lockActEl.checked = !!(cfg.locks && cfg.locks.actuators);

  // fleet strip
  renderFleet();

  // fold snapshot live-state into our state caches (live frames also update these)
  const snapActs = (msg.snapshot && msg.snapshot.actuators) || {};
  for (const [key, list] of Object.entries(snapActs)) {
    const bid = parseInt(key.split(":")[1], 10);
    for (const st of list) if (st) actState[`${bid}:${st.channel_idx}`] = st;
  }
  const snapImc = (msg.snapshot && msg.snapshot.imc) || {};
  for (const [key, st] of Object.entries(snapImc)) imcState[key] = st;

  reconcileActuators();
  renderImc();
  reconcileSensorHeaders();
  renderDiagnostics(rates);
  checkImcConfirm();
}

// =========================================================================
//  fleet strip (replaces the old big "devices on the bus" panel)
// =========================================================================
function renderFleet() {
  const order = { FMC: 0, EPB: 1, IMC: 2, RAB: 3, GS: 4 };
  const sorted = boards.slice().sort((a, b) => (order[a.kind] ?? 9) - (order[b.kind] ?? 9) || a.board_id - b.board_id);
  fleetStrip.innerHTML = "";
  for (const b of sorted) {
    if (b.kind === "GS") continue;
    const chip = document.createElement("span");
    chip.className = "chip" + (b.online ? " online" : "");
    chip.innerHTML = `<span class="cdot"></span>${b.kind}${b.kind === "FMC" ? "" : " " + b.board_id}`;
    fleetStrip.appendChild(chip);
  }
}

// =========================================================================
//  ACTUATORS
// =========================================================================
const actuatorCards = new Map();   // `${b}:${ch}` to entry

function reconcileActuators() {
  const epbs = epbBoards();
  if (!epbs.length) {
    if (actuatorCards.size === 0)
      actuatorContainer.innerHTML = `<div class="empty">Connect an EPB to see its actuator channels here.</div>`;
    return;
  }
  const empty = actuatorContainer.querySelector(".empty");
  if (empty) empty.remove();

  const wanted = new Set();
  for (const b of epbs) {
    const nCh = b.num_channels || 2;
    for (let ch = 0; ch < nCh; ch++) {
      const key = `${b.board_id}:${ch}`;
      wanted.add(key);
      let entry = actuatorCards.get(key);
      if (!entry) { entry = makeActuatorCard(b.board_id, ch); actuatorCards.set(key, entry); }
      if (entry.card.parentNode !== actuatorContainer) actuatorContainer.appendChild(entry.card);
      updateActuatorCard(entry);
    }
  }
  for (const [k, entry] of actuatorCards) if (!wanted.has(k)) { entry.card.remove(); actuatorCards.delete(k); }
}

function makeActuatorCard(b, ch) {
  const card = document.createElement("div");
  card.className = "actuator-card";
  card.innerHTML = `
    <div class="head">
      <span class="a-short"></span>
      <span class="a-long"></span>
      <span class="a-addr">EPB ${b} &middot; CH ${ch}</span>
    </div>
    <div class="a-summary"></div>
    <div class="a-editor">
      <div class="row2">
        <label class="field">short name<input type="text" data-r="short" maxlength="16"></label>
        <label class="field">type
          <select class="cfg" data-r="type">
            <option value="servo2">2-position servo</option>
            <option value="servo3">3-position servo</option>
            <option value="solenoid">solenoid</option>
          </select>
        </label>
      </div>
      <label class="field">long name<input type="text" data-r="long" maxlength="48"></label>
      <div class="positions" data-r="positions"></div>
      <div class="row3 servo-only">
        <label class="field">nominal position<select class="cfg" data-r="nominal_pos"></select></label>
        <label class="field">nominal power<select class="cfg" data-r="nominal_power"><option value="0">off</option><option value="1">powered</option></select></label>
        <label class="field">frame period µs<input type="number" class="cfg" data-r="period" min="2500" max="40000" step="500"></label>
      </div>
      <label class="field solenoid-only" style="display:none">nominal state<select class="cfg" data-r="nominal_state"><option value="0">off</option><option value="1">on</option></select></label>
    </div>
    <div class="a-states" data-r="states"></div>
    <div class="a-row" data-r="powerrow">
      <button class="pwr-btn" data-r="power">Power</button>
    </div>
    <div class="a-status" data-r="status"></div>`;

  const q = (s) => card.querySelector(s);
  const entry = {
    b, ch, card,
    short: q(".a-short"), long: q(".a-long"), summary: q(".a-summary"),
    eShort: q('[data-r="short"]'), eLong: q('[data-r="long"]'), eType: q('[data-r="type"]'),
    ePositions: q('[data-r="positions"]'), eNomPos: q('[data-r="nominal_pos"]'),
    eNomPower: q('[data-r="nominal_power"]'), eNomState: q('[data-r="nominal_state"]'),
    ePeriod: q('[data-r="period"]'),
    servoOnly: card.querySelectorAll(".servo-only"), solenoidOnly: card.querySelector(".solenoid-only"),
    states: q('[data-r="states"]'), powerRow: q('[data-r="powerrow"]'), powerBtn: q('[data-r="power"]'),
    status: q('[data-r="status"]'),
    sig: "",
  };
  const save = debounce(() => commitActEditor(entry), 350);

  entry.eShort.addEventListener("input", save);
  entry.eLong.addEventListener("input", save);
  entry.eType.addEventListener("change", () => commitActEditor(entry, true));
  entry.eNomPos.addEventListener("change", () => commitActEditor(entry));
  entry.eNomPower.addEventListener("change", () => commitActEditor(entry));
  entry.eNomState.addEventListener("change", () => commitActEditor(entry));
  entry.ePeriod.addEventListener("input", save);
  entry.ePositions.addEventListener("input", save);

  entry.powerBtn.addEventListener("click", () => {
    const st = actState[`${b}:${ch}`];
    const want = !(st && st.load_sw_on);
    sendCmd({ op: "load_sw_set", board_id: b, channel: ch, enable: want });
  });
  return entry;
}

// read the editor inputs back into a cfg object and persist
function commitActEditor(entry, typeChanged = false) {
  const c = actCfg(entry.b, entry.ch);
  c.short = entry.eShort.value || `CH${entry.ch}`;
  c.long = entry.eLong.value || "";
  c.type = entry.eType.value;
  if (typeChanged) {
    const n = c.type === "servo3" ? 3 : c.type === "servo2" ? 2 : 0;
    const base = c.positions && c.positions.length ? c.positions : defaultActCfg(entry.ch).positions;
    c.positions = [];
    for (let i = 0; i < n; i++) c.positions.push(base[i] || { name: `Pos ${i + 1}`, us: 1000 + i * 500 });
  } else if (c.type !== "solenoid") {
    // read position rows
    const rows = entry.ePositions.querySelectorAll(".posrow");
    c.positions = Array.from(rows).map((r, i) => ({
      name: r.querySelector('[data-pr="name"]').value || `Pos ${i + 1}`,
      us: parseInt(r.querySelector('[data-pr="us"]').value) || 1000,
    }));
  }
  c.nominal_pos = parseInt(entry.eNomPos.value) || 0;
  c.nominal_power = entry.eNomPower.value === "1";
  c.nominal_state = entry.eNomState.value === "1";
  c.period_us = parseInt(entry.ePeriod.value) || DEFAULT_PERIOD_US;
  saveActCfg(entry.b, entry.ch, c);
}

function buildPositionRows(entry, c) {
  entry.ePositions.innerHTML = "";
  if (c.type === "solenoid") return;
  c.positions.forEach((p, i) => {
    const row = document.createElement("div");
    row.className = "posrow";
    row.innerHTML = `<input type="text" data-pr="name" value="${p.name || ""}" placeholder="position name">
      <input type="number" data-pr="us" value="${p.us || 1000}" min="500" max="2500" step="10" title="pulse width (us)">`;
    entry.ePositions.appendChild(row);
  });
}

// sync row inputs from config without clobbering whatever is being typed
function syncPositionRows(entry, c) {
  if (c.type === "solenoid") return;
  const rows = entry.ePositions.querySelectorAll(".posrow");
  rows.forEach((r, i) => {
    const p = c.positions[i]; if (!p) return;
    setIfNotFocused(r.querySelector('[data-pr="name"]'), p.name || "");
    setIfNotFocused(r.querySelector('[data-pr="us"]'), p.us || 1000);
  });
}

function updateActuatorCard(entry) {
  const c = actCfg(entry.b, entry.ch);
  const editing = !(cfg.locks && cfg.locks.config);
  const locked = !!(cfg.locks && cfg.locks.actuators);
  entry.card.classList.toggle("editing", editing);

  // head + summary (display)
  entry.short.textContent = c.short;
  entry.long.textContent = c.long;
  entry.long.style.display = c.long ? "" : "none";
  const typeLabel = c.type === "solenoid" ? "solenoid" : (c.type === "servo3" ? "3-pos servo" : "2-pos servo");
  entry.summary.textContent = c.type === "solenoid"
    ? `${typeLabel} · nominal ${c.nominal_state ? "on" : "off"}`
    : `${typeLabel} · ${c.positions.map(p => `${p.name} ${p.us}µs`).join(" / ")}`;

  // editor inputs (don't clobber while typing)
  setIfNotFocused(entry.eShort, c.short);
  setIfNotFocused(entry.eLong, c.long);
  if (document.activeElement !== entry.eType) entry.eType.value = c.type;
  entry.servoOnly.forEach(e => e.style.display = c.type === "solenoid" ? "none" : "");
  entry.solenoidOnly.style.display = c.type === "solenoid" ? "" : "none";

  // Rebuild structural DOM (rows, options, buttons) ONLY when the type or the
  // number of positions changes, never when a name/us VALUE changes, so editing
  // a field never steals focus. Values are synced separately below.
  const sig = `${c.type}:${c.positions.length}`;
  if (sig !== entry.sig) {
    entry.sig = sig;
    buildPositionRows(entry, c);
    entry.eNomPos.innerHTML = "";
    c.positions.forEach((p, i) => { const o = document.createElement("option"); o.value = i; o.textContent = p.name; entry.eNomPos.appendChild(o); });
    buildStateButtons(entry, c);
  }
  // value-only sync (focus-safe) + keep labels current
  syncPositionRows(entry, c);
  if (c.type !== "solenoid") {
    const opts = entry.eNomPos.querySelectorAll("option");
    c.positions.forEach((p, i) => { if (opts[i]) opts[i].textContent = p.name; });
    entry.states.querySelectorAll(".st").forEach((btn, i) => { if (c.positions[i]) btn.textContent = c.positions[i].name; });
  }
  if (document.activeElement !== entry.eNomPos) entry.eNomPos.value = Math.min(c.nominal_pos, Math.max(0, c.positions.length - 1));
  if (document.activeElement !== entry.eNomPower) entry.eNomPower.value = c.nominal_power ? "1" : "0";
  if (document.activeElement !== entry.eNomState) entry.eNomState.value = c.nominal_state ? "1" : "0";
  setIfNotFocused(entry.ePeriod, c.period_us || DEFAULT_PERIOD_US);

  // live state to button highlight + status line
  const st = actState[`${entry.b}:${entry.ch}`];
  const known = !!st;
  const btns = entry.states.querySelectorAll(".st");

  if (c.type === "solenoid") {
    entry.powerRow.style.display = "none";
    btns.forEach((btn) => {
      const on = btn.dataset.val === "1";
      const active = known && (!!st.load_sw_on === on);
      btn.classList.toggle("active", active);
      btn.classList.toggle("power-on", active && on);
      btn.disabled = locked;
    });
    entry.status.innerHTML = known
      ? `<span>state <span class="${st.load_sw_on ? "on" : "off"}">${st.load_sw_on ? "ON" : "OFF"}</span></span>`
      : `<span class="unknown">state unknown (awaiting board)</span>`;
  } else {
    entry.powerRow.style.display = "";
    const activeIdx = known ? c.positions.findIndex(p => Math.abs((st.pulse_us ?? -9999) - p.us) <= POS_TOL_US) : -1;
    btns.forEach((btn, i) => {
      btn.classList.toggle("active", i === activeIdx);
      btn.disabled = locked;
    });
    const on = known && !!st.load_sw_on;
    entry.powerBtn.textContent = on ? "Power ON" : "Power off";
    entry.powerBtn.classList.toggle("on", on);
    entry.powerBtn.disabled = locked;
    entry.status.innerHTML = known
      ? `<span>pulse <b>${st.pulse_us}</b> µs</span><span>power <span class="${on ? "on" : "off"}">${on ? "ON" : "OFF"}</span></span>${activeIdx < 0 ? '<span class="unknown">(no named position)</span>' : ""}`
      : `<span class="unknown">position unknown (awaiting board)</span>`;
  }
}

function buildStateButtons(entry, c) {
  entry.states.innerHTML = "";
  if (c.type === "solenoid") {
    [["On", "1"], ["Off", "0"]].forEach(([label, val]) => {
      const btn = document.createElement("button");
      btn.className = "st"; btn.textContent = label; btn.dataset.val = val;
      btn.addEventListener("click", () => sendCmd({ op: "load_sw_set", board_id: entry.b, channel: entry.ch, enable: val === "1" }));
      entry.states.appendChild(btn);
    });
  } else {
    c.positions.forEach((p, i) => {
      const btn = document.createElement("button");
      btn.className = "st"; btn.textContent = p.name; btn.dataset.idx = i;
      // Read the CURRENT config at click time so editing a position's pulse width
      // takes effect without rebuilding (and thus re-binding) the buttons.
      btn.addEventListener("click", () => {
        const cc = actCfg(entry.b, entry.ch);
        const pos = cc.positions[i];
        if (pos) sendCmd({ op: "pwm_set", board_id: entry.b, channel: entry.ch, pulse_us: pos.us, period_us: cc.period_us || DEFAULT_PERIOD_US });
      });
      entry.states.appendChild(btn);
    });
  }
}

// =========================================================================
//  IMC panel
// =========================================================================
let imcBuilt = false, imcRefs = {};
let imcPending = null;   // {action: 'arm'|'disarm', timer}

function imcBoundBoard() { return (cfg.imc && cfg.imc.epb_board_id) || 0; }
function currentArmed() { const s = imcState[`EPB:${imcBoundBoard()}`]; return s ? s.armed : undefined; }

function buildImc() {
  imcPanelEl.innerHTML = `
    <div class="imc-main">
      <div class="imc-state" data-r="state">-</div>
      <div class="imc-buttons">
        <button class="btn-arm" data-r="arm">ARM</button>
        <button data-r="disarm">DISARM</button>
      </div>
      <div class="imc-meta" data-r="meta"></div>
    </div>
    <div class="imc-error" data-r="error"></div>
    <div class="imc-cfg">
      <label class="field">IMC on board
        <select class="cfg" data-r="bound"></select></label>
      <label class="field">pulse (ms, 0=latch)
        <input type="number" class="cfg" data-r="pulse" min="0" max="60000" step="10" style="width:110px"></label>
      <label class="lock"><input type="checkbox" data-r="enabled"> IMC enabled</label>
    </div>`;
  const q = (s) => imcPanelEl.querySelector(s);
  imcRefs = {
    state: q('[data-r="state"]'), arm: q('[data-r="arm"]'), disarm: q('[data-r="disarm"]'),
    meta: q('[data-r="meta"]'), error: q('[data-r="error"]'),
    bound: q('[data-r="bound"]'), pulse: q('[data-r="pulse"]'), enabled: q('[data-r="enabled"]'),
  };
  imcRefs.arm.addEventListener("click", () => doImc("arm"));
  imcRefs.disarm.addEventListener("click", () => doImc("disarm"));
  imcRefs.bound.addEventListener("change", () => sendCmd({ op: "set_imc_config", cfg: { epb_board_id: parseInt(imcRefs.bound.value) } }));
  imcRefs.pulse.addEventListener("change", () => sendCmd({ op: "set_imc_config", cfg: { pulse_ms: parseInt(imcRefs.pulse.value) || 0 } }));
  imcRefs.enabled.addEventListener("change", () => sendCmd({ op: "set_imc_config", cfg: { enabled: imcRefs.enabled.checked } }));
  imcBuilt = true;
}

function setImcPendingUI(action) {
  // action === null clears both; otherwise marks the active button as pending.
  if (!imcBuilt) return;
  imcRefs.arm.classList.toggle("pending", action === "arm");
  imcRefs.disarm.classList.toggle("pending", action === "disarm");
}

function doImc(action) {
  sendCmd({ op: action === "arm" ? "imc_arm" : "imc_disarm" });
  // The button does NOT change the armed indicator. We start a pending watch;
  // confirmation comes only from the IMC STATUS readback (checkImcConfirm).
  if (imcPending && imcPending.timer) clearTimeout(imcPending.timer);
  imcRefs.error.classList.remove("show");
  imcPending = { action };
  setImcPendingUI(action);
  imcPending.timer = setTimeout(() => {
    const armed = currentArmed();
    const ok = action === "arm" ? armed === 1 : armed === 0;
    if (!ok) {
      imcRefs.error.textContent = `${action.toUpperCase()} not confirmed within 5 s, no status change from the IMC.`;
      imcRefs.error.classList.add("show");
      toast(`IMC ${action} not confirmed within 5 s`, "error");
    }
    imcPending = null;
    setImcPendingUI(null);
  }, 5000);
}

function checkImcConfirm() {
  if (!imcPending) return;
  const armed = currentArmed();
  const ok = imcPending.action === "arm" ? armed === 1 : armed === 0;
  if (ok) {
    clearTimeout(imcPending.timer);
    imcPending = null;
    setImcPendingUI(null);
    if (imcBuilt) imcRefs.error.classList.remove("show");
  }
}

function renderImc() {
  const epbs = epbBoards();
  if (!epbs.length) { if (imcBuilt) { imcBuilt = false; } imcPanelEl.innerHTML = `<div class="empty">No EPB online to bind the IMC to.</div>`; return; }
  if (!imcBuilt) buildImc();

  const editing = !(cfg.locks && cfg.locks.config);
  const locked = !!(cfg.locks && cfg.locks.actuators);
  const enabled = !!(cfg.imc && cfg.imc.enabled);
  imcPanelEl.classList.toggle("editing", editing);

  const bound = imcBoundBoard();
  const bs = imcState[`EPB:${bound}`];
  const armed = bs ? bs.armed : undefined;

  // armed indicator, ALWAYS from readback, never from the button click
  if (armed === 1) { imcRefs.state.textContent = "ARMED"; imcRefs.state.className = "imc-state armed"; }
  else if (armed === 0) { imcRefs.state.textContent = "SAFE"; imcRefs.state.className = "imc-state safe"; }
  else { imcRefs.state.textContent = "-"; imcRefs.state.className = "imc-state"; }

  const boundOnline = epbs.some(b => b.board_id === bound && b.online);
  imcRefs.arm.disabled = locked || !enabled || !boundOnline;
  imcRefs.disarm.disabled = locked || !enabled || !boundOnline;

  imcRefs.meta.innerHTML =
    `<span>bound: EPB ${bound}${boundOnline ? "" : " (offline)"}</span>` +
    `<span>pulse: ${(cfg.imc && cfg.imc.pulse_ms) || 0} ms ${enabled ? "" : "(IMC disabled)"}</span>` +
    (bs ? `<span>lines: arm ${bs.arm_line} / disarm ${bs.disarm_line}</span>` : `<span>status: awaiting board</span>`);

  // config editor inputs
  if (document.activeElement !== imcRefs.bound) {
    imcRefs.bound.innerHTML = "";
    for (const b of epbs) { const o = document.createElement("option"); o.value = b.board_id; o.textContent = `EPB ${b.board_id}`; imcRefs.bound.appendChild(o); }
    imcRefs.bound.value = bound;
  }
  setIfNotFocused(imcRefs.pulse, (cfg.imc && cfg.imc.pulse_ms) || 0);
  imcRefs.enabled.checked = enabled;
}

// =========================================================================
//  SENSORS + charts
// =========================================================================
const boardCharts = new Map();   // boardId to { wrap, channels: [ {host, chart, series{ts,y}, refs, cap} ] }
const boardTime = new Map();     // boardId to {tEpochUs,lastTus,wraps,hostT0}

function fwElapsedSec(boardId, t_us) {
  let e = boardTime.get(boardId);
  const tus = t_us >>> 0;
  if (!e) { e = { tEpochUs: tus, lastTus: tus, wraps: 0, hostT0: performance.now() / 1000 }; boardTime.set(boardId, e); }
  else { if (tus < e.lastTus && (e.lastTus - tus) > U32 / 2) e.wraps++; e.lastTus = tus; }
  return (e.wraps * U32 + tus - e.tEpochUs) / 1e6;
}

function chartHeightFor(width) { return Math.max(180, Math.min(300, Math.round(width * 0.45))); }

function makeChart(el) {
  const w = el.clientWidth || 400;
  return new uPlot({
    width: w, height: chartHeightFor(w), pxAlign: 0, padding: [10, 14, 4, 10],
    cursor: { show: false },
    series: [{}, { stroke: "#5eb1ff", width: 1.5, fill: "rgba(94,177,255,0.06)", spanGaps: true, points: { show: false } }],
    scales: { x: { time: false }, y: { auto: true } },
    axes: [
      { stroke: "#8a93a6", grid: { stroke: "rgba(255,255,255,0.04)" }, ticks: { stroke: "rgba(255,255,255,0.04)" }, size: 30, values: (u, v) => v.map(x => x.toFixed(1)) },
      { stroke: "#8a93a6", grid: { stroke: "rgba(255,255,255,0.04)" }, ticks: { stroke: "rgba(255,255,255,0.04)" }, size: 58, values: (u, v) => v.map(x => x.toFixed(2)) },
    ],
    legend: { show: false },
  }, [[], []], el);
}

function ensureBoardCharts(boardId, nCh) {
  let entry = boardCharts.get(boardId);
  if (entry) return entry;
  nCh = Math.max(1, Math.min(4, nCh || 2));

  const empty = sensorBoardsEl.querySelector(".empty");
  if (empty) empty.remove();

  const wrap = document.createElement("div");
  wrap.className = "board-charts";
  wrap.dataset.board = boardId;
  const heading = document.createElement("h3");
  heading.className = "board-charts-title";
  heading.textContent = `EPB ${boardId}`;
  const grid = document.createElement("div");
  grid.className = "chart-grid";
  wrap.append(heading, grid);

  // insert in ascending board order
  let refEl = null;
  for (const el of sensorBoardsEl.querySelectorAll(".board-charts"))
    if (parseInt(el.dataset.board, 10) > boardId) { refEl = el; break; }
  sensorBoardsEl.insertBefore(wrap, refEl);

  const channels = [];
  for (let i = 0; i < nCh; i++) channels.push(makeSensorChannel(boardId, i, grid));
  entry = { wrap, channels, dirty: false };
  boardCharts.set(boardId, entry);
  reconcileSensorHeaders();
  return entry;
}

function makeSensorChannel(b, ch, grid) {
  const card = document.createElement("div");
  card.className = "chart-card";
  card.innerHTML = `
    <div class="chart-header">
      <div class="s-name">
        <span class="s-short"></span>
        <span class="s-long"></span>
        <span class="s-addr">EPB ${b} &middot; CH ${ch}</span>
      </div>
      <span class="readout">-</span>
    </div>
    <div class="s-cal">
      <div class="row3">
        <label class="field">short name<input type="text" data-r="short" maxlength="16"></label>
        <label class="field">long name<input type="text" data-r="long" maxlength="48"></label>
        <label class="field">unit<input type="text" data-r="unit" maxlength="10" placeholder="psi"></label>
      </div>
      <label class="lock"><input type="checkbox" data-r="enabled"> apply calibration (phys = a + b&middot;mA)</label>
      <div class="row2">
        <label class="field">a (offset)<input type="number" data-r="a" step="any"></label>
        <label class="field">b (scale)<input type="number" data-r="b" step="any"></label>
      </div>
      <div class="capwrap">
        <button data-r="capture" class="ghost">Capture 10 s avg</button>
        <span class="measured" data-r="measured">-</span>
      </div>
      <div class="row3">
        <button data-r="p1" class="ghost">set P1 from avg</button>
        <button data-r="p2" class="ghost">set P2 from avg</button>
        <button data-r="solve" class="ghost">solve linear</button>
      </div>
      <div class="row2">
        <label class="field">P1 phys @ <span class="mono" data-r="p1ma">-</span> mA<input type="number" data-r="p1phys" step="any"></label>
        <label class="field">P2 phys @ <span class="mono" data-r="p2ma">-</span> mA<input type="number" data-r="p2phys" step="any"></label>
      </div>
      <button data-r="zero" class="ghost">zero now (offset only)</button>
      <span class="hint">Capture averages the next 10 s of readings. Set two points + solve for a full line, or zero the offset at the current reading.</span>
    </div>
    <div class="chart-host"></div>`;
  grid.appendChild(card);

  const q = (s) => card.querySelector(s);
  const host = q(".chart-host");
  const chObj = {
    b, ch, card, host,
    refs: {
      short: q(".s-short"), long: q(".s-long"), readout: q(".readout"),
      eShort: q('[data-r="short"]'), eLong: q('[data-r="long"]'), eUnit: q('[data-r="unit"]'),
      eEnabled: q('[data-r="enabled"]'), eA: q('[data-r="a"]'), eB: q('[data-r="b"]'),
      capture: q('[data-r="capture"]'), measured: q('[data-r="measured"]'),
      p1: q('[data-r="p1"]'), p2: q('[data-r="p2"]'), solve: q('[data-r="solve"]'), zero: q('[data-r="zero"]'),
      p1ma: q('[data-r="p1ma"]'), p2ma: q('[data-r="p2ma"]'), p1phys: q('[data-r="p1phys"]'), p2phys: q('[data-r="p2phys"]'),
    },
    series: { ts: [], y: [] },     // y holds mA always; cal applied at render
    chart: makeChart(host),
    cap: null, measuredMA: null,
  };
  wireSensorCal(chObj);
  return chObj;
}

function wireSensorCal(o) {
  const r = o.refs;
  const save = debounce(() => commitSenEditor(o), 350);
  r.eShort.addEventListener("input", save);
  r.eLong.addEventListener("input", save);
  r.eUnit.addEventListener("input", save);
  r.eA.addEventListener("input", save);
  r.eB.addEventListener("input", save);
  r.p1phys.addEventListener("input", save);
  r.p2phys.addEventListener("input", save);
  r.eEnabled.addEventListener("change", () => commitSenEditor(o));

  r.capture.addEventListener("click", () => {
    o.cap = { sum: 0, n: 0 };
    r.measured.textContent = "capturing...";
    r.capture.disabled = true;
    setTimeout(() => {
      if (o.cap && o.cap.n > 0) { o.measuredMA = o.cap.sum / o.cap.n; r.measured.textContent = `${o.measuredMA.toFixed(4)} mA avg (${o.cap.n})`; }
      else r.measured.textContent = "no samples";
      o.cap = null; r.capture.disabled = false;
    }, CAPTURE_MS);
  });
  r.p1.addEventListener("click", () => { if (o.measuredMA != null) { const c = senCfg(o.b, o.ch); c.cal.points = c.cal.points || []; c.cal.points[0] = { mA: o.measuredMA, phys: c.cal.points[0]?.phys ?? null }; saveSenCfg(o.b, o.ch, c); } });
  r.p2.addEventListener("click", () => { if (o.measuredMA != null) { const c = senCfg(o.b, o.ch); c.cal.points = c.cal.points || []; c.cal.points[1] = { mA: o.measuredMA, phys: c.cal.points[1]?.phys ?? null }; saveSenCfg(o.b, o.ch, c); } });
  r.solve.addEventListener("click", () => {
    const c = senCfg(o.b, o.ch);
    const p = c.cal.points || [];
    const p1 = p[0], p2 = p[1];
    if (p1 && p2 && p1.phys != null && p2.phys != null && Math.abs(p2.mA - p1.mA) > 1e-9) {
      c.cal.b = (p2.phys - p1.phys) / (p2.mA - p1.mA);
      c.cal.a = p1.phys - c.cal.b * p1.mA;
      c.cal.enabled = true;
      saveSenCfg(o.b, o.ch, c);
      toast(`Solved: a=${c.cal.a.toFixed(4)}, b=${c.cal.b.toFixed(4)}`, "info");
    } else toast("Need two captured points with physical values to solve", "warn");
  });
  r.zero.addEventListener("click", () => {
    if (o.measuredMA == null) { toast("Capture an average first", "warn"); return; }
    const c = senCfg(o.b, o.ch);
    c.cal.a = -(c.cal.b || 1) * o.measuredMA;   // reading becomes 0 at current value
    c.cal.enabled = true;
    saveSenCfg(o.b, o.ch, c);
    toast(`Zeroed: a=${c.cal.a.toFixed(4)}`, "info");
  });
}

function commitSenEditor(o) {
  const c = senCfg(o.b, o.ch);
  c.short = o.refs.eShort.value || `CH${o.ch}`;
  c.long = o.refs.eLong.value || "";
  c.cal.unit = o.refs.eUnit.value || "";
  c.cal.enabled = o.refs.eEnabled.checked;
  const a = parseFloat(o.refs.eA.value); if (!Number.isNaN(a)) c.cal.a = a;
  const b = parseFloat(o.refs.eB.value); if (!Number.isNaN(b)) c.cal.b = b;
  c.cal.points = c.cal.points || [];
  const p1 = parseFloat(o.refs.p1phys.value); if (!Number.isNaN(p1)) { c.cal.points[0] = { ...(c.cal.points[0] || { mA: null }), phys: p1 }; }
  const p2 = parseFloat(o.refs.p2phys.value); if (!Number.isNaN(p2)) { c.cal.points[1] = { ...(c.cal.points[1] || { mA: null }), phys: p2 }; }
  saveSenCfg(o.b, o.ch, c);
}

// keep sensor headers / cal editors in sync with config (called on every status)
function reconcileSensorHeaders() {
  const editing = !(cfg.locks && cfg.locks.config);
  for (const entry of boardCharts.values()) {
    for (const o of entry.channels) {
      const c = senCfg(o.b, o.ch);
      o.card.classList.toggle("editing", editing);
      o.refs.short.textContent = c.short;
      o.refs.long.textContent = c.long;
      o.refs.long.style.display = c.long ? "" : "none";
      setIfNotFocused(o.refs.eShort, c.short);
      setIfNotFocused(o.refs.eLong, c.long);
      setIfNotFocused(o.refs.eUnit, c.cal.unit || "");
      setIfNotFocused(o.refs.eA, c.cal.a);
      setIfNotFocused(o.refs.eB, c.cal.b);
      o.refs.eEnabled.checked = !!c.cal.enabled;
      const pts = c.cal.points || [];
      o.refs.p1ma.textContent = pts[0]?.mA != null ? pts[0].mA.toFixed(3) : "-";
      o.refs.p2ma.textContent = pts[1]?.mA != null ? pts[1].mA.toFixed(3) : "-";
      if (document.activeElement !== o.refs.p1phys) o.refs.p1phys.value = pts[0]?.phys != null ? pts[0].phys : "";
      if (document.activeElement !== o.refs.p2phys) o.refs.p2phys.value = pts[1]?.phys != null ? pts[1].phys : "";
    }
  }
}

window.addEventListener("resize", () => {
  for (const entry of boardCharts.values())
    for (const o of entry.channels) { const w = o.host.clientWidth; o.chart.setSize({ width: w, height: chartHeightFor(w) }); }
});

// =========================================================================
//  inbound frame to charts / state
// =========================================================================
function applyFrame(msg) {
  if ((msg.msg === "ADC_SAMPLE" || msg.msg === "ADC_BURST") && msg.decoded && msg.decoded.mA) {
    const mA = msg.decoded.mA;
    const entry = ensureBoardCharts(msg.board_id, mA.length);
    const hasTs = msg.decoded.t_us !== undefined;
    const x = hasTs ? fwElapsedSec(msg.board_id, msg.decoded.t_us) : (performance.now() / 1000 - t0);
    const n = Math.min(mA.length, entry.channels.length);
    for (let i = 0; i < n; i++) {
      const o = entry.channels[i];
      o.series.ts.push(x); o.series.y.push(mA[i]);
      if (o.cap) { o.cap.sum += mA[i]; o.cap.n++; }   // calibration averaging
    }
    entry.dirty = true;
    // diagnostics: sps + clock skew
    if (hasTs) noteDiag(msg.board_id, x);
  }
  if (msg.msg === "ACTUATOR_STATE" && msg.decoded) {
    actState[`${msg.board_id}:${msg.decoded.channel_idx}`] = msg.decoded;
    const e = actuatorCards.get(`${msg.board_id}:${msg.decoded.channel_idx}`);
    if (e) updateActuatorCard(e);
  }
  if (msg.msg === "IMC_STATUS" && msg.decoded) {
    imcState[`EPB:${msg.board_id}`] = msg.decoded;
    checkImcConfirm();
    if (imcBuilt) renderImc();
  }
  if (msg.msg === "BOARD_STATUS" && msg.decoded) applyBoardStatus(msg);
  if (msg.msg && msg.msg.startsWith("FMC_")) applyFmcFrame(msg);
  if (msg.msg && msg.msg.startsWith("PMB_")) applyPmbFrame(msg);
}

// =========================================================================
//  DIAGNOSTICS (per-board SPS + honest clock-skew chart)
// =========================================================================
const diag = new Map();   // boardId to {times:[], skew:{ts:[],y:[]}, chart, refs}
function noteDiag(boardId, fwSec) {
  let d = diag.get(boardId);
  if (!d) { d = { times: [], skew: { ts: [], y: [] }, chart: null, refs: null, hostT0: performance.now() / 1000, fw0: fwSec }; diag.set(boardId, d); }
  const hostSec = performance.now() / 1000 - d.hostT0;
  d.times.push(hostSec);
  const cut = hostSec - 2.0;
  while (d.times.length && d.times[0] < cut) d.times.shift();
  // skew = (firmware elapsed) - (host elapsed), in ms. A flat line = locked clocks.
  const skewMs = ((fwSec - d.fw0) - hostSec) * 1000;
  d.skew.ts.push(hostSec); d.skew.y.push(skewMs);
  const sc = hostSec - WINDOW_SEC * 4;
  while (d.skew.ts.length && d.skew.ts[0] < sc) { d.skew.ts.shift(); d.skew.y.shift(); }
}

function renderDiagnostics(rates) {
  if (!diag.size) {
    if (diagContent.querySelector(".empty")) return;
  }
  // (re)build cards for any boards we have diag data for
  for (const [boardId, d] of diag) {
    if (!d.refs) {
      const empty = diagContent.querySelector(".empty"); if (empty) empty.remove();
      const card = document.createElement("div");
      card.className = "diag-card skew-wrap";
      card.dataset.board = boardId;
      card.innerHTML = `<h4>EPB ${boardId}</h4>
        <div class="row"><span>samples/s</span><b data-r="sps">-</b></div>
        <div class="row"><span>clock skew</span><b data-r="skew">-</b></div>
        <div class="skew-host"></div>`;
      diagContent.appendChild(card);
      d.refs = { sps: card.querySelector('[data-r="sps"]'), skew: card.querySelector('[data-r="skew"]'), host: card.querySelector(".skew-host") };
      const w = d.refs.host.clientWidth || 360;
      d.chart = new uPlot({
        width: w, height: 130, pxAlign: 0, padding: [8, 12, 2, 8], cursor: { show: false },
        series: [{}, { stroke: "#f59e0b", width: 1.3, points: { show: false } }],
        scales: { x: { time: false }, y: { auto: true } },
        axes: [{ stroke: "#8a93a6", size: 26, values: (u, v) => v.map(x => x.toFixed(0)) },
               { stroke: "#8a93a6", size: 46, values: (u, v) => v.map(x => x.toFixed(1)) }],
        legend: { show: false },
      }, [[], []], d.refs.host);
    }
    const sps = d.times.length / 2.0;
    d.refs.sps.textContent = sps.toFixed(0);
    d.refs.skew.textContent = d.skew.y.length ? `${d.skew.y[d.skew.y.length - 1].toFixed(2)} ms` : "-";
    if (d.chart && d.skew.ts.length) d.chart.setData([d.skew.ts, d.skew.y]);
  }
  // drop diag cards for boards no longer streaming
  for (const card of diagContent.querySelectorAll(".diag-card")) {
    const bid = parseInt(card.dataset.board, 10);
    if (!boardCharts.has(bid)) { card.remove(); diag.delete(bid); }
  }
}

// =========================================================================
//  capped-rate chart render loop
// =========================================================================
let lastChartRender = 0;
function renderCharts(now) {
  if ((now - lastChartRender) >= CHART_MIN_INTERVAL_MS) {
    lastChartRender = now;
    for (const entry of boardCharts.values()) {
      if (!entry.dirty) continue;
      entry.dirty = false;
      for (const o of entry.channels) {
        const s = o.series;
        if (s.ts.length === 0) continue;
        const cutoff = s.ts[s.ts.length - 1] - WINDOW_SEC;
        let drop = 0;
        while (drop < s.ts.length && s.ts[drop] < cutoff) drop++;
        const over = (s.ts.length - drop) - MAX_POINTS;
        if (over > 0) drop += over;
        if (drop > 0) { s.ts.splice(0, drop); s.y.splice(0, drop); }
        // apply calibration for display if enabled
        const c = senCfg(o.b, o.ch);
        const enabled = !!c.cal.enabled;
        const ydisp = enabled ? s.y.map(v => c.cal.a + c.cal.b * v) : s.y;
        o.chart.setData([s.ts, ydisp]);
        if (s.y.length) {
          const last = ydisp[ydisp.length - 1];
          o.refs.readout.innerHTML = enabled
            ? `${last.toFixed(3)} <span class="unit">${c.cal.unit || ""}</span>`
            : `${last.toFixed(3)} <span class="unit">mA</span>`;
        }
      }
    }
    renderFmcCharts();
    renderPmbCharts();
    renderEpbPower();
  }
  requestAnimationFrame(renderCharts);
}
requestAnimationFrame(renderCharts);

// =========================================================================
//  FMC onboard sensors (accel / gyro / mag / baro charts + GPS readout)
//
//  Kept in their OWN registry + DOM container (#fmc-charts) so FMC (board_id 0)
//  never collides with EPB:0 in the board-keyed chart maps above. FMC sensor
//  frames are not per-sample timestamped, so the x axis is host-clock elapsed.
// =========================================================================
const AXIS_COLORS = ["#5eb1ff", "#ff7b72", "#7ee787"];   // x, y, z
const FMC_CHART_DEFS = [
  { key: "imu_a", msg: "FMC_IMU_ACCEL", title: "IMU accelerometer (LSM6DSOX)", unit: "g",   series: ["x", "y", "z"] },
  { key: "imu_g", msg: "FMC_IMU_GYRO",  title: "IMU gyroscope (LSM6DSOX)",     unit: "dps", series: ["x", "y", "z"] },
  { key: "accel", msg: "FMC_ACCEL_HG",  title: "High-g accelerometer (ADXL375)", unit: "g", series: ["x", "y", "z"] },
  { key: "mag",   msg: "FMC_MAG",       title: "Magnetometer (MMC5983MA)",     unit: "uT",  series: ["x", "y", "z"] },
  { key: "baro",  msg: "FMC_BARO",      title: "Barometer altitude (MS5611)",  unit: "m",   series: ["alt"] },
];
const fmcByMsg = new Map(FMC_CHART_DEFS.map(d => [d.msg, d]));
const fmcCharts = new Map();   // key to { def, host, chart, ts, ys:[[]...], readout, dirty }
const fmcTime = new Map();     // key to {t0,last,wraps} for the 16-bit ms sample clock

// Elapsed seconds from the firmware's 16-bit ms sample stamp (wraps ~65 s).
// Plotting at this acquisition time, not browser arrival time, keeps the trace
// smooth even when frames arrive from the link in bursts.
const U16 = 65536;
function fmcElapsedSec(key, t_ms) {
  let e = fmcTime.get(key);
  const t = t_ms & 0xFFFF;
  if (!e) { e = { t0: t, last: t, wraps: 0 }; fmcTime.set(key, e); return 0; }
  if (t < e.last && (e.last - t) > U16 / 2) e.wraps++;
  e.last = t;
  return (e.wraps * U16 + t - e.t0) / 1000;
}

function makeMultiChart(el, names) {
  const w = el.clientWidth || 400;
  const series = [{}].concat(names.map((nm, i) => ({
    label: nm, stroke: AXIS_COLORS[i % AXIS_COLORS.length], width: 1.4,
    spanGaps: true, points: { show: false },
  })));
  const data = [[]].concat(names.map(() => []));
  return new uPlot({
    width: w, height: chartHeightFor(w), pxAlign: 0, padding: [10, 14, 4, 10],
    cursor: { show: false },
    series,
    scales: { x: { time: false }, y: { auto: true } },
    axes: [
      { stroke: "#8a93a6", grid: { stroke: "rgba(255,255,255,0.04)" }, ticks: { stroke: "rgba(255,255,255,0.04)" }, size: 30, values: (u, v) => v.map(x => x.toFixed(1)) },
      { stroke: "#8a93a6", grid: { stroke: "rgba(255,255,255,0.04)" }, ticks: { stroke: "rgba(255,255,255,0.04)" }, size: 58, values: (u, v) => v.map(x => x.toFixed(2)) },
    ],
    legend: { show: false },
  }, data, el);
}

function ensureFmcChart(def) {
  let e = fmcCharts.get(def.key);
  if (e) return e;
  if (!fmcChartsEl) return null;   // stale index.html without the FMC panel
  const empty = fmcChartsEl.querySelector(".empty");
  if (empty) empty.remove();

  const card = document.createElement("div");
  card.className = "chart-card fmc-card";
  const axisLegend = def.series.length > 1
    ? def.series.map((nm, i) => `<span class="axis-tag" style="color:${AXIS_COLORS[i % AXIS_COLORS.length]}">${nm}</span>`).join("")
    : "";
  card.innerHTML = `
    <div class="chart-header">
      <div class="s-name"><span class="s-short">${def.title}</span><span class="axis-legend">${axisLegend}</span></div>
      <span class="readout">-</span>
    </div>
    <div class="chart-host"></div>`;
  fmcChartsEl.appendChild(card);
  const host = card.querySelector(".chart-host");
  e = {
    def, host, readout: card.querySelector(".readout"),
    ts: [], ys: def.series.map(() => []),
    chart: makeMultiChart(host, def.series), dirty: false,
  };
  fmcCharts.set(def.key, e);
  return e;
}

function pushFmcSample(def, values, t_ms) {
  const e = ensureFmcChart(def);
  if (!e) return;
  // Use the firmware acquisition time when present; fall back to arrival time.
  const x = (t_ms === undefined || t_ms === null)
    ? (performance.now() / 1000 - t0)
    : fmcElapsedSec(def.key, t_ms);
  e.ts.push(x);
  for (let i = 0; i < e.ys.length; i++) e.ys[i].push(values[i]);
  e.dirty = true;
}

function updateGpsReadout(decoded) {
  if (!fmcGpsEl) return;
  const q = (r) => fmcGpsEl.querySelector(`[data-r="${r}"]`);
  if ("lat" in decoded) {
    q("lat").textContent = decoded.lat.toFixed(6);
    q("lon").textContent = decoded.lon.toFixed(6);
  }
  if ("fix" in decoded) {
    const names = { 0: "no fix", 1: "GPS", 2: "DGPS", 4: "RTK", 5: "RTK-float" };
    const fx = q("fix");
    fx.textContent = names[decoded.fix] || decoded.fix;
    fx.className = decoded.fix > 0 ? "fix-ok" : "fix-none";
    q("sats").textContent = decoded.sats;
    q("alt").textContent = `${decoded.alt_m} m`;
    q("hdop").textContent = decoded.hdop.toFixed(1);
    q("speed").textContent = `${decoded.speed_mps.toFixed(1)} m/s`;
  }
}

function updateFmcHealth(d) {
  if (!fmcHealthEl) return;
  const items = [
    ["IMU", d.imu_ok, "LSM6DSOX"],
    ["Accel", d.accel_ok, "ADXL375"],
    ["Mag", d.mag_ok, "MMC5983MA"],
    ["Baro", d.baro_ok, "MS5611"],
    ["GPS", d.gps_present, d.gps_fix > 0 ? `fix ${d.gps_sats} sats` : "no fix"],
  ];
  fmcHealthEl.innerHTML = items.map(([name, ok, sub]) =>
    `<span class="hchip ${ok ? "ok" : "bad"}"><b>${name}</b> <span class="hsub">${ok ? sub : "no response"}</span></span>`
  ).join("");
}

function applyFmcFrame(msg) {
  if (msg.msg === "FMC_HEALTH" && msg.decoded) { updateFmcHealth(msg.decoded); return true; }
  const def = fmcByMsg.get(msg.msg);
  const d = msg.decoded || {};
  if (def && def.key === "baro") {
    if (d.altitude_m === undefined) return;
    pushFmcSample(def, [d.altitude_m]);
    const e = fmcCharts.get("baro");
    if (e) e.readout.innerHTML = `${d.altitude_m.toFixed(1)} <span class="unit">m</span> &middot; ${d.pressure_hpa.toFixed(1)} hPa &middot; ${d.temp_c.toFixed(1)} &deg;C`;
    return true;
  }
  if (def && d.vals) { pushFmcSample(def, d.vals, d.t_ms); return true; }
  if (msg.msg === "FMC_GPS_POS" || msg.msg === "FMC_GPS_INFO") { updateGpsReadout(d); return true; }
  if (msg.msg === "FMC_TEMP" || msg.msg === "FMC_SD_STATUS" || msg.msg === "FMC_RADIO_STATUS")
    return applyFmcAux(msg);
  return false;
}

// FMC board temps / SD-card logger / RFD900x radio status readouts.
const fmcAuxEl = document.getElementById("fmc-aux");
function setAux(r, txt) {
  const el = fmcAuxEl && fmcAuxEl.querySelector(`[data-r="${r}"]`);
  if (el) el.innerHTML = txt;
}
function applyFmcAux(msg) {
  const d = msg.decoded || {};
  if (msg.msg === "FMC_TEMP") {
    const f = (v) => v == null ? "-" : v.toFixed(1) + " &deg;C";
    setAux("t_h7", f(d.t_h7)); setAux("t_pwr", f(d.t_pwr));
    return true;
  }
  if (msg.msg === "FMC_SD_STATUS") {
    const st = d.state_name || "?";
    const cls = (st === "logging" || st === "mounted") ? "ok" : (st === "absent" ? "" : "bad");
    setAux("sd_state", `<span class="aux-badge ${cls}">${st}${d.err ? " e" + d.err : ""}</span>`);
    setAux("sd_free", d.free_mb ? (d.free_mb >= 1024 ? (d.free_mb / 1024).toFixed(1) + " GB" : d.free_mb + " MB") : "-");
    setAux("sd_written", d.written_kb >= 1024 ? (d.written_kb / 1024).toFixed(1) + " MB" : (d.written_kb || 0) + " KB");
    return true;
  }
  if (msg.msg === "FMC_RADIO_STATUS") {
    setAux("rfd_pwr", `<span class="aux-badge ${d.powered ? "ok" : ""}">${d.powered ? "on" : "off"}</span>`);
    setAux("rfd_en", `<span class="aux-badge ${d.enabled ? "ok" : ""}">${d.enabled ? "every " + d.every_n : "off"}</span>`);
    setAux("rfd_tx", `${d.tx_frames} fr`);
    return true;
  }
  return false;
}

function renderFmcCharts() {
  for (const e of fmcCharts.values()) {
    if (!e.dirty) continue;
    e.dirty = false;
    if (e.ts.length === 0) continue;
    const cutoff = e.ts[e.ts.length - 1] - WINDOW_SEC;
    let drop = 0;
    while (drop < e.ts.length && e.ts[drop] < cutoff) drop++;
    const over = (e.ts.length - drop) - MAX_POINTS;
    if (over > 0) drop += over;
    if (drop > 0) { e.ts.splice(0, drop); for (const y of e.ys) y.splice(0, drop); }
    e.chart.setData([e.ts].concat(e.ys));
    if (e.def.key !== "baro" && e.ys.length) {
      const last = e.ys.map(y => y[y.length - 1]);
      e.readout.innerHTML = last.map((v, i) => `${e.def.series[i]}:${v.toFixed(2)}`).join(" ") + ` <span class="unit">${e.def.unit}</span>`;
    }
  }
}

window.addEventListener("resize", () => {
  for (const e of fmcCharts.values()) { const w = e.host.clientWidth; e.chart.setSize({ width: w, height: chartHeightFor(w) }); }
});

// Pre-create a chart card for every FMC sensor so the operator sees a graph for
// each one immediately. Sensors that respond fill in live; the rest stay flat,
// and the health strip above shows which are actually present.
for (const def of FMC_CHART_DEFS) ensureFmcChart(def);

// =========================================================================
//  PMB (power management board) telemetry: flags strip, readout, charts.
//  PMB frames are 10 Hz (each a 100 ms average); plotted at arrival time.
// =========================================================================
const PMB_CHART_DEFS = [
  { key: "rails", title: "Rail voltage (V)",   series: ["8V4", "24V0"] },
  { key: "cur",   title: "Rail current (A)",   series: ["8V4", "24V0"] },
  { key: "inp",   title: "Input voltage (V)",  series: ["VMAIN", "VBATT", "VGSE"] },
  { key: "temp",  title: "Temperature (°C)", series: ["amb", "buck", "boost"] },
];
const pmbCharts = new Map();
function ensurePmbChart(def) {
  let e = pmbCharts.get(def.key);
  if (e || !pmbChartsEl) return e || null;
  const card = document.createElement("div");
  card.className = "chart-card fmc-card";
  const legend = def.series.map((nm, i) => `<span class="axis-tag" style="color:${AXIS_COLORS[i % 3]}">${nm}</span>`).join("");
  card.innerHTML = `<div class="chart-header"><div class="s-name"><span class="s-short">${def.title}</span><span class="axis-legend">${legend}</span></div></div><div class="chart-host"></div>`;
  pmbChartsEl.appendChild(card);
  const host = card.querySelector(".chart-host");
  e = { def, host, ts: [], ys: def.series.map(() => []), chart: makeMultiChart(host, def.series), dirty: false };
  pmbCharts.set(def.key, e);
  return e;
}
function pmbPush(key, vals) {
  const e = ensurePmbChart(PMB_CHART_DEFS.find(d => d.key === key));
  if (!e) return;
  const x = performance.now() / 1000 - t0;
  e.ts.push(x);
  for (let i = 0; i < e.ys.length; i++) e.ys[i].push(vals[i] == null ? NaN : vals[i]);
  e.dirty = true;
}
const pmbState = {};
function setReadout(r, txt) { const el = pmbReadoutEl && pmbReadoutEl.querySelector(`[data-r="${r}"]`); if (el) el.innerHTML = txt; }
function applyPmbFrame(msg) {
  const d = msg.decoded || {};
  if (msg.msg === "PMB_PWR" && d.v_8v4 !== undefined) {
    Object.assign(pmbState, d);
    setReadout("v_8v4", d.v_8v4.toFixed(2)); setReadout("i_8v4", d.i_8v4.toFixed(2)); setReadout("p_8v4", d.p_8v4.toFixed(1));
    setReadout("v_24v0", d.v_24v0.toFixed(2)); setReadout("i_24v0", d.i_24v0.toFixed(2)); setReadout("p_24v0", d.p_24v0.toFixed(1));
    pmbPush("rails", [d.v_8v4, d.v_24v0]);
    pmbPush("cur", [d.i_8v4, d.i_24v0]);
    return true;
  }
  if (msg.msg === "PMB_VMON" && d.v_main !== undefined) {
    Object.assign(pmbState, d);
    setReadout("v_main", d.v_main.toFixed(2)); setReadout("v_batt", d.v_batt.toFixed(2)); setReadout("v_gse", d.v_gse.toFixed(2));
    pmbPush("inp", [d.v_main, d.v_batt, d.v_gse]);
    const chips = [
      ["8V4 buck", d.buck_on], ["24V boost", d.boost_on],
      ["PG 3V3", d.pg_3v3], ["PG 8V4", d.pg_8v4], ["PG 24V0", d.pg_24v0],
      ["charger", d.charger], ["batt src", d.batt_src],
    ];
    if (pmbFlagsEl) pmbFlagsEl.innerHTML = chips.map(([n, ok]) =>
      `<span class="hchip ${ok ? "ok" : "bad"}"><b>${n}</b></span>`).join("");
    return true;
  }
  if (msg.msg === "PMB_TEMP" && "t_amb" in d) {
    Object.assign(pmbState, d);
    const f = (v) => v == null ? "-" : v.toFixed(1) + " &deg;C";
    setReadout("t_amb", f(d.t_amb)); setReadout("t_buck", f(d.t_buck)); setReadout("t_boost", f(d.t_boost));
    pmbPush("temp", [d.t_amb, d.t_buck, d.t_boost]);
    return true;
  }
  if (msg.msg === "PMB_CHARGER" && d.i_chg_a !== undefined) {
    applyChargerFrame(d);
    return true;
  }
  return false;
}

// LTC4162 battery charger panel + controls
const pmbChargerEl  = document.getElementById("pmb-charger");
const chgToggleBtn  = document.getElementById("chg-toggle");
const chgApplyBtn   = document.getElementById("chg-apply");
const chgCurrentEl  = document.getElementById("chg-current-ma");
const chgVcellEl    = document.getElementById("chg-vcell");
const chgNoteEl     = document.getElementById("chg-note");
let chgEnabled = false, chgCharging = false, chgCells = 4;
function setChg(r, txt) {
  const el = pmbChargerEl && pmbChargerEl.querySelector(`[data-r="${r}"]`);
  if (el) el.innerHTML = txt;
}
// LTC4162 DAC to/from engineering unit (RSNSB = 10 mOhm), mirrors protocol.py.
const iMaToSetting = (ma) => Math.max(0, Math.min(31, Math.round(ma / 111.25) - 1));
const vCellToSetting = (v) => Math.max(0, Math.min(31, Math.round((v - 3.8125) / 0.0125)));
function applyChargerFrame(d) {
  chgCells = d.cells || 4;
  setChg("chg_present", d.present ? `<span class="aux-badge ok">yes</span>` : `<span class="aux-badge bad">no</span>`);
  setChg("chg_i", `${(d.i_chg_a * 1000).toFixed(0)} mA`);
  setChg("chg_vbat", `${d.v_bat.toFixed(2)} V`);
  setChg("chg_vin", d.vin_good ? `<span class="aux-badge ok">ok</span>` : `<span class="aux-badge">none</span>`);
  setChg("chg_state", `${d.state}`);
  setChg("chg_cells", `${d.cells}S`);
  chgEnabled = !!d.enabled; chgCharging = !!d.charging;
  if (chgToggleBtn) {
    chgToggleBtn.classList.toggle("charging", chgCharging);
    chgToggleBtn.classList.toggle("enabled", chgEnabled && !chgCharging);
    chgToggleBtn.textContent = chgCharging ? "Charging, click to stop"
                             : chgEnabled  ? "Enabled (waiting), click to stop"
                             : "Enable charging";
  }
  if (chgNoteEl) chgNoteEl.textContent = !d.present ? "charger not detected (needs VGSE)"
    : d.charging ? `${d.status} @ ${d.v_bat.toFixed(2)} V` : "suspended (safe)";
}
if (chgToggleBtn) chgToggleBtn.addEventListener("click", () => {
  sendCmd({ op: "pmb_charger_enable", enable: !chgEnabled });
});
if (chgApplyBtn) chgApplyBtn.addEventListener("click", () => {
  const ma = parseFloat(chgCurrentEl && chgCurrentEl.value) || 334;
  const vcell = parseFloat(chgVcellEl && chgVcellEl.value) || 4.2;
  const i_setting = iMaToSetting(ma), v_setting = vCellToSetting(vcell);
  // keep current enable state; just push the new current/voltage settings
  sendCmd({ op: "pmb_charger_enable", enable: chgEnabled, i_setting, v_setting });
  toast(`Charge limits set: ${((i_setting + 1) * 111.25 / 1000).toFixed(2)} A max, ${(3.8125 + v_setting * 0.0125).toFixed(2)} V/cell`, "info");
});
function renderPmbCharts() {
  for (const e of pmbCharts.values()) {
    if (!e.dirty) continue;
    e.dirty = false;
    if (e.ts.length === 0) continue;
    const cutoff = e.ts[e.ts.length - 1] - WINDOW_SEC;
    let drop = 0;
    while (drop < e.ts.length && e.ts[drop] < cutoff) drop++;
    const over = (e.ts.length - drop) - MAX_POINTS;
    if (over > 0) drop += over;
    if (drop > 0) { e.ts.splice(0, drop); for (const y of e.ys) y.splice(0, drop); }
    e.chart.setData([e.ts].concat(e.ys));
  }
}
for (const def of PMB_CHART_DEFS) ensurePmbChart(def);
window.addEventListener("resize", () => {
  for (const e of pmbCharts.values()) { const w = e.host.clientWidth; e.chart.setSize({ width: w, height: chartHeightFor(w) }); }
});

// =========================================================================
//  EPB bus current (RT_MSG_BOARD_STATUS): one card + current chart per EPB.
//  Each value is a 100 ms average. On boards whose INA186A3 current-sense amp
//  is unpopulated the amps are meaningless-but-stable noise; the rail voltages
//  read true.
// =========================================================================
const epbPowerCardsEl = document.getElementById("epb-power-cards");
const epbPower = new Map();   // bid to { refs, ts, ys:[i8,i24], chart, host, dirty }
function ensureEpbPowerCard(bid) {
  let e = epbPower.get(bid);
  if (e || !epbPowerCardsEl) return e || null;
  const empty = epbPowerCardsEl.querySelector(".empty"); if (empty) empty.remove();
  const card = document.createElement("div");
  card.className = "chart-card fmc-card";
  card.innerHTML = `
    <div class="chart-header">
      <div class="s-name"><span class="s-short">EPB ${bid} bus current</span>
        <span class="axis-legend">
          <span class="axis-tag" style="color:${AXIS_COLORS[0]}">8V4</span>
          <span class="axis-tag" style="color:${AXIS_COLORS[1]}">24V0</span></span></div>
    </div>
    <div class="epb-pwr-row">
      <span>8V4: <b data-r="i8">-</b> A @ <b data-r="v8">-</b> V</span>
      <span>24V0: <b data-r="i24">-</b> A @ <b data-r="v24">-</b> V</span>
    </div>
    <div class="chart-host"></div>`;
  epbPowerCardsEl.appendChild(card);
  const host = card.querySelector(".chart-host");
  e = {
    refs: {
      i8: card.querySelector('[data-r="i8"]'), i24: card.querySelector('[data-r="i24"]'),
      v8: card.querySelector('[data-r="v8"]'), v24: card.querySelector('[data-r="v24"]'),
    },
    ts: [], ys: [[], []], host, chart: makeMultiChart(host, ["8V4", "24V0"]), dirty: false,
  };
  epbPower.set(bid, e);
  return e;
}
function applyBoardStatus(msg) {
  const d = msg.decoded || {};
  if (d.i_8v4 === undefined) return;
  const e = ensureEpbPowerCard(msg.board_id);
  if (!e) return;
  e.refs.i8.textContent = d.i_8v4.toFixed(3); e.refs.i24.textContent = d.i_24v0.toFixed(3);
  e.refs.v8.textContent = d.v_8v4.toFixed(2); e.refs.v24.textContent = d.v_24v0.toFixed(2);
  e.ts.push(performance.now() / 1000 - t0);
  e.ys[0].push(d.i_8v4); e.ys[1].push(d.i_24v0);
  e.dirty = true;
}
function renderEpbPower() {
  for (const e of epbPower.values()) {
    if (!e.dirty) continue;
    e.dirty = false;
    if (!e.ts.length) continue;
    const cutoff = e.ts[e.ts.length - 1] - WINDOW_SEC;
    let drop = 0;
    while (drop < e.ts.length && e.ts[drop] < cutoff) drop++;
    const over = (e.ts.length - drop) - MAX_POINTS;
    if (over > 0) drop += over;
    if (drop > 0) { e.ts.splice(0, drop); for (const y of e.ys) y.splice(0, drop); }
    e.chart.setData([e.ts].concat(e.ys));
  }
}
window.addEventListener("resize", () => {
  for (const e of epbPower.values()) { const w = e.host.clientWidth; e.chart.setSize({ width: w, height: chartHeightFor(w) }); }
});

// =========================================================================
//  Buzzer melody: upload an audio clip (server compresses it to notes and
//  streams them to the FMC), plus test-chime / stop controls.
// =========================================================================
const audioFileEl    = document.getElementById("audio-file");
const audioUploadBtn = document.getElementById("audio-upload");
const buzzerTestBtn  = document.getElementById("buzzer-test");
const buzzerStopBtn  = document.getElementById("buzzer-stop");
const buzzerStatusEl = document.getElementById("buzzer-status");

async function checkMelodyCaps() {
  if (!buzzerStatusEl) return;
  try {
    const c = await (await fetch("/api/melody_caps")).json();
    if (!c.available) buzzerStatusEl.textContent = "converter unavailable on server";
    else if (!c.mp3)  buzzerStatusEl.textContent = "WAV ready - MP3 needs ffmpeg on the server";
    else              buzzerStatusEl.textContent = "MP3 + WAV ready";
  } catch { /* ignore */ }
}
checkMelodyCaps();

if (audioUploadBtn) audioUploadBtn.addEventListener("click", async () => {
  const f = audioFileEl && audioFileEl.files && audioFileEl.files[0];
  if (!f) { toast("Pick an audio file first", "warn"); return; }
  audioUploadBtn.disabled = true;
  if (buzzerStatusEl) buzzerStatusEl.textContent = "converting + sending...";
  try {
    const fd = new FormData(); fd.append("audio", f);
    const j = await (await fetch("/api/upload_audio", { method: "POST", body: fd })).json();
    if (j.ok) {
      toast(`Sent ${j.notes} notes to the FMC buzzer`, "info");
      if (buzzerStatusEl) buzzerStatusEl.textContent = `${j.notes} notes sent - playing`;
    } else {
      toast("Upload failed: " + (j.error || "?"), "error");
      if (buzzerStatusEl) buzzerStatusEl.textContent = j.error || "failed";
    }
  } catch (e) {
    toast("Upload error: " + e.message, "error");
  } finally {
    audioUploadBtn.disabled = false;
  }
});
if (buzzerTestBtn) buzzerTestBtn.addEventListener("click", () => sendCmd({ op: "buzzer_test" }));
if (buzzerStopBtn) buzzerStopBtn.addEventListener("click", () => sendCmd({ op: "buzzer_stop" }));

// =========================================================================
//  raw frame debug log (collapsed by default)
// =========================================================================
let lastAdcLogMs = 0;
function logFrame(msg) {
  if (msg.msg === "ADC_SAMPLE" || msg.msg === "ADC_BURST") {
    const now = performance.now();
    if (now - lastAdcLogMs < 250) return;
    lastAdcLogMs = now;
  }
  const line = document.createElement("div");
  line.className = "line";
  const decoded = msg.decoded || {};
  const tag = `[${msg.src_kind}:${msg.board_id}/${msg.channel}]`;
  const summary = Object.keys(decoded).length ? JSON.stringify(decoded) : `data=${msg.data_hex}`;
  line.textContent = `${tag} ${msg.msg.padEnd(16)} ${summary}`;
  frameStream.appendChild(line);
  while (frameStream.childElementCount > FRAME_LOG_MAX) frameStream.removeChild(frameStream.firstChild);
  frameStream.scrollTop = frameStream.scrollHeight;
}
function logSessionEvent(msg) {
  const line = document.createElement("div");
  line.className = "line cmd";
  line.textContent = `[session] ${msg.event} ${msg.new_path || ""}`;
  frameStream.appendChild(line);
  frameStream.scrollTop = frameStream.scrollHeight;
}

// =========================================================================
//  top-level controls
// =========================================================================
lockConfigEl.addEventListener("change", () => sendCmd({ op: "set_lock", which: "config", value: lockConfigEl.checked }));
lockActEl.addEventListener("change", () => sendCmd({ op: "set_lock", which: "actuators", value: lockActEl.checked }));
for (const seg of logModeEl.querySelectorAll(".seg"))
  seg.addEventListener("click", () => sendCmd({ op: "set_log_mode", mode: seg.dataset.mode }));
failsafeBtn.addEventListener("click", () => {
  const ids = epbBoards().map(b => b.board_id);
  if (!ids.length) { toast("No EPB online", "warn"); return; }
  if (!confirm(`Send FAILSAFE to EPB ${ids.join(", ")}?`)) return;
  for (const id of ids) sendCmd({ op: "failsafe", board_id: id });
});
rotateLogBtn.addEventListener("click", () => {
  if (!confirm("Roll over to a new log file? The current file is kept on disk.")) return;
  sendCmd({ op: "rotate_log" });
});

// =========================================================================
//  port picker
// =========================================================================
const portSelect  = document.getElementById("port-select");
const portRefresh = document.getElementById("port-refresh");
const portConnect = document.getElementById("port-connect");
let lastCurrentPort = null;

async function refreshPorts() {
  try {
    const r = await fetch("/api/ports");
    const list = await r.json();
    const cur = portSelect.value;
    portSelect.innerHTML = "";
    const optAuto = document.createElement("option"); optAuto.value = ""; optAuto.textContent = "autodetect"; portSelect.appendChild(optAuto);
    const optMock = document.createElement("option"); optMock.value = "MOCK"; optMock.textContent = "MOCK (synthetic traffic)"; portSelect.appendChild(optMock);
    for (const p of list) { const opt = document.createElement("option"); opt.value = p.device; opt.textContent = `${p.device}${p.description ? " - " + p.description : ""}`; portSelect.appendChild(opt); }
    const restore = lastCurrentPort || cur;
    if (restore) for (const opt of portSelect.options) if (opt.value === restore) { portSelect.value = restore; break; }
  } catch (e) { console.warn("port list failed", e); }
}
async function connectPort() {
  const port = portSelect.value;
  portConnect.disabled = true;
  try { await fetch("/api/set_port", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ port }) }); }
  finally { setTimeout(() => { portConnect.disabled = false; }, 600); }
}
portRefresh.addEventListener("click", refreshPorts);
portConnect.addEventListener("click", connectPort);
refreshPorts();
setInterval(refreshPorts, 10000);
