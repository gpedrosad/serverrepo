// Arranque del cliente web Retro76: carga sprites, entra a la cuenta, elige personaje y juega.
// Doc: docs/CLIENTE_WEB.md

import { Things } from "./things.js";
import { Game } from "./game.js";
import { UI } from "./ui.js";
import { requestCharList, openGame, Connection, wsUrl } from "./net.js";
import { t, L, applyStatic } from "./i18n.js";

const $ = (id) => document.getElementById(id);
const screens = ["screen-loading", "screen-login", "screen-guest", "screen-newacc", "screen-chars", "screen-game"];
function show(id) { for (const s of screens) $(s).classList.toggle("hidden", s !== id); }

async function fetchWithProgress(url, onProgress) {
  const res = await fetch(url);
  if (!res.ok) throw new Error(`${url}: ${res.status}`);
  const total = Number(res.headers.get("Content-Length")) || 0;
  if (!res.body || !total) return new Uint8Array(await res.arrayBuffer());
  const reader = res.body.getReader();
  const chunks = [];
  let got = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    chunks.push(value);
    got += value.length;
    onProgress(got, total);
  }
  const out = new Uint8Array(got);
  let off = 0;
  for (const c of chunks) { out.set(c, off); off += c.length; }
  return out;
}

async function gunzip(bytes) {
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream("gzip"));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

async function loadThings() {
  const info = await (await fetch("assets.json", { cache: "no-store" })).json();
  const bar = $("load-bar"), txt = $("load-text");
  const mb = (n) => (n / 1048576).toFixed(1);
  const dat = await fetchWithProgress(info.dat, () => {});
  let spr;
  const useGz = typeof DecompressionStream !== "undefined" && info.sprGz;
  spr = await fetchWithProgress(useGz ? info.sprGz : info.spr, (got, total) => {
    bar.style.width = `${Math.round((got * 100) / total)}%`;
    txt.textContent = `${t("loadingSprites")}: ${mb(got)} / ${mb(total)} MB`;
  });
  if (useGz) { txt.textContent = t("unpacking"); spr = await gunzip(spr); }
  return new Things(dat.buffer.slice(dat.byteOffset, dat.byteOffset + dat.byteLength), spr.buffer);
}

// Celular / tablet: clases en <body> que usa play.css. ?mobile=1 lo fuerza (para probar en la PC).
const FORCE_MOBILE = /[?&]mobile=1\b/.test(location.search);
function updateLayout() {
  const coarse = window.matchMedia && matchMedia("(pointer: coarse)").matches;
  const w = window.innerWidth, h = window.innerHeight;
  const mobile = FORCE_MOBILE || (coarse && Math.min(w, h) <= 900) || w <= 860 || h <= 520;
  document.body.classList.toggle("mobile", mobile);
  document.body.classList.toggle("portrait", mobile && h > w);
}
updateLayout();
window.addEventListener("resize", updateLayout);
window.addEventListener("orientationchange", () => setTimeout(updateLayout, 150));

// Instalar como app: Android / Chrome dan el aviso; en iPhone se explica cómo.
function setupInstall() {
  const standalone = (window.matchMedia && (matchMedia("(display-mode: standalone)").matches ||
    matchMedia("(display-mode: fullscreen)").matches)) || navigator.standalone;
  if ("serviceWorker" in navigator) navigator.serviceWorker.register("sw.js").catch(() => {});
  if (standalone) return;
  let prompt = null;
  window.addEventListener("beforeinstallprompt", (e) => {
    e.preventDefault();
    prompt = e;
    $("install-btn").classList.remove("hidden");
  });
  $("install-btn").addEventListener("click", async () => {
    if (!prompt) return;
    prompt.prompt();
    try { await prompt.userChoice; } catch (_) {}
    prompt = null;
    $("install-btn").classList.add("hidden");
  });
  const ios = /iPhone|iPad|iPod/.test(navigator.userAgent) || (navigator.platform === "MacIntel" && navigator.maxTouchPoints > 1);
  if (ios) $("install-ios").classList.remove("hidden");
}

// Sesión recordada en este dispositivo (docs/CLIENTE_WEB.md#sesión-recordada): {account, password, name}.
// La contraseña queda en el navegador: por eso es opcional ("Recordarme") y hay "Olvidar en este dispositivo".
const SESSION_KEY = "retro76.session";
function loadSession() {
  try { const s = JSON.parse(localStorage.getItem(SESSION_KEY) || "null"); return s && s.account && s.password ? s : null; }
  catch (_) { return null; }
}
function saveSession(s) {
  try { localStorage.setItem(SESSION_KEY, JSON.stringify({ account: s.account, password: s.password, name: s.name || null })); } catch (_) {}
}
function forgetSession() { try { localStorage.removeItem(SESSION_KEY); } catch (_) {} }

const RECONNECT_DELAYS = [1, 2, 3, 5, 8, 10, 15];      // segundos; el último se repite
const RECONNECT_MAX_MS = 4 * 60 * 1000;                // ~4 min: alcanza para un reinicio del servidor
// El server manda un ping cada 5 s: sin nada en DEAD_MS la conexión está muerta aunque el WebSocket siga "abierto"
// (celular que vuelve de otra app: el socket quedó colgado y el aviso de cierre llega mucho después).
const DEAD_MS = 12000;
const DEAD_ON_RETURN_MS = 7000;
const OVERLAY_DELAY_MS = 2500;                         // una reconexión rápida no muestra el aviso

// Nombres sugeridos para "jugar sin cuenta" (3-20 letras, como pide web/data.py)
const NAME_A = ["Ar", "Bel", "Cor", "Dra", "El", "Fen", "Gal", "Har", "Is", "Jor", "Kae", "Lor", "Mor", "Nar", "Or",
  "Per", "Ras", "Syl", "Tor", "Ul", "Val", "Wyn", "Zar", "Ka", "Mi", "Thal", "Bran", "Ery", "Gwen", "Os"];
const NAME_B = ["a", "e", "i", "o", "ae", "ia", "", "", "an", "en"];
const NAME_C = ["ric", "dor", "wen", "las", "mir", "thas", "nor", "ra", "dan", "rion", "vyn", "gar", "lis", "mund",
  "tan", "wyn", "dil", "ros", "len", "na"];
function randomName() {
  const pick = (a) => a[Math.floor(Math.random() * a.length)];
  const n = pick(NAME_A) + pick(NAME_B) + pick(NAME_C);
  return n.charAt(0).toUpperCase() + n.slice(1).toLowerCase();
}

const VOCS = [4, 3, 1, 2];                             // knight, paladin, sorcerer, druid
const LOOKS = { 1: { 1: 130, 2: 130, 3: 131, 4: 131 }, 0: { 1: 136, 2: 137, 3: 139, 4: 133 } };   // web/data.py

class App {
  constructor() {
    this.session = null;   // {account, password, chars, name, remember}
    this.waitTimer = null;
    this.reconnect = null; // {since, tries, timer}
  }

  get sigs() { return { dat: this.things.datSignature, spr: this.things.sprSignature }; }

  async start() {
    applyStatic();
    setupInstall();
    show("screen-loading");
    try {
      this.things = await loadThings();
    } catch (e) {
      console.error(e);
      $("load-text").textContent = t("loadFail");
      return;
    }
    this.game = new Game(this.things, null);
    this.ui = new UI(this.game, this.things, this);
    this.game.ev = this.ui;
    window.retro76 = this;      // para depurar desde la consola
    this.bindLogin();
    this.bindGuest();
    // Un error en un cuadro no puede cortar el ciclo: si no, el juego queda congelado (pantalla quieta, no camina).
    let lastErr = 0;
    const loop = (now) => {
      requestAnimationFrame(loop);
      try { this.ui.frame(now); } catch (e) { if (now - lastErr > 5000) { lastErr = now; console.error(e); } }
    };
    requestAnimationFrame(loop);
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) return;
      if (this.reconnect) this.retryNow();
      else if (this.connectionLooksDead(DEAD_ON_RETURN_MS)) this.dropDeadConnection();
    });
    setInterval(() => {
      if (!document.hidden && this.connectionLooksDead(DEAD_MS)) this.dropDeadConnection();
    }, 1000);
    window.addEventListener("online", () => { if (this.reconnect) this.retryNow(); });
    const params = new URLSearchParams(location.search);
    if (params.has("vivo")) { this.startWatch(params.get("vivo") || ""); return; }
    const saved = loadSession();
    let knownAccount = null;
    try { knownAccount = localStorage.getItem("retro76.account"); } catch (_) {}
    if (saved) this.autoEnter(saved);
    else if (knownAccount) this.showLogin();      // ya entró alguna vez con cuenta en este dispositivo
    else this.showGuest();                        // primera vez: directo a elegir el nombre
  }

  showLogin(message = "") {
    try {
      const acc = localStorage.getItem("retro76.account");
      if (acc && !$("login-account").value) $("login-account").value = acc;
    } catch (_) {}
    const msg = $("login-msg");
    msg.style.color = "";
    msg.textContent = message;
    show("screen-login");
  }

  // Entrar directo con la sesión recordada: valida la cuenta (lista de personajes) y entra con el último.
  async autoEnter(saved) {
    $("char-list").textContent = "";
    $("char-motd").textContent = "";
    $("char-msg").style.color = "var(--muted)";
    $("char-msg").textContent = t("autoEnter", { n: saved.name || saved.account });
    show("screen-chars");
    try {
      const res = await requestCharList(saved.account, saved.password, this.sigs);
      if (!res.chars.length) throw new Error(t("noChars"));
      const name = res.chars.some((c) => c.name === saved.name) ? saved.name : res.chars[0].name;
      this.session = { account: saved.account, password: saved.password, chars: res.chars, motd: res.motd, name, remember: true };
      saveSession(this.session);
      this.enterSelected();
    } catch (err) {
      if (err.message === "NO_CONNECT" || err.message === "NO_ANSWER") {
        // el servidor no responde (reinicio): reintenta solo, sin olvidar la sesión
        $("char-msg").textContent = `${t("noConnect")}\n${t("retryIn", { s: 5 })}`;
        this.waitTimer = setTimeout(() => this.autoEnter(saved), 5000);
        return;
      }
      forgetSession();                         // contraseña cambiada o cuenta borrada
      this.showLogin(err.message);
    }
  }

  bindLogin() {
    $("login-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const account = Number($("login-account").value.trim());
      const password = $("login-password").value;
      const remember = $("login-remember").checked;
      const msg = $("login-msg");
      if (!account || !password) return;
      msg.style.color = "var(--muted)";
      msg.textContent = t("connecting");
      try {
        const res = await requestCharList(account, password, this.sigs);
        try { localStorage.setItem("retro76.account", String(account)); } catch (_) {}
        if (!res.chars.length) { msg.style.color = ""; msg.textContent = t("noChars"); return; }
        msg.textContent = "";
        this.session = { account, password, chars: res.chars, motd: res.motd, name: null, remember };
        if (remember) saveSession(this.session); else forgetSession();
        this.showChars();
      } catch (err) {
        msg.style.color = "";
        msg.textContent = err.message === "NO_CONNECT" ? t("noConnect") : err.message === "NO_ANSWER" ? t("noAnswer") : err.message;
      }
    });
    $("char-back").addEventListener("click", () => {
      clearTimeout(this.waitTimer);
      this.session = null;
      forgetSession();
      $("login-password").value = "";
      this.showLogin();
    });
    $("char-enter").addEventListener("click", () => this.enterSelected());
  }

  // "Jugar sin cuenta": nombre + vocación + sexo -> /api/quick-account crea cuenta y personaje.
  bindGuest() {
    let voc = 4, sex = 1, formTs = 0;
    const pick = $("guest-voc");
    const drawVocs = () => {
      pick.textContent = "";
      for (const v of VOCS) {
        const b = document.createElement("button");
        b.type = "button";
        b.classList.toggle("on", v === voc);
        const cv = document.createElement("canvas");
        cv.width = 32; cv.height = 32;
        const img = this.things.outfitFrame(LOOKS[sex][v], 2, 0, [78, 69, 58, 76]);
        if (img) { const c = cv.getContext("2d"); c.drawImage(img, 32 - img.width, 32 - img.height); }
        b.append(cv, document.createTextNode(L.vocNames[v]));
        b.addEventListener("click", () => { voc = v; drawVocs(); });
        pick.append(b);
      }
    };
    this.showGuest = () => {
      formTs = Date.now() / 1000;
      $("guest-msg").textContent = "";
      if (!$("guest-name").value) $("guest-name").value = randomName();
      drawVocs();
      show("screen-guest");
    };
    $("guest-btn").addEventListener("click", () => this.showGuest());
    $("guest-dice").addEventListener("click", () => { $("guest-name").value = randomName(); $("guest-msg").textContent = ""; });
    for (const b of document.querySelectorAll("#guest-sex button")) {
      b.addEventListener("click", () => {
        sex = Number(b.dataset.sex);
        for (const o of document.querySelectorAll("#guest-sex button")) o.classList.toggle("on", o === b);
        drawVocs();
      });
    }
    $("guest-back").addEventListener("click", () => this.showLogin());
    $("guest-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const msg = $("guest-msg");
      const name = $("guest-name").value.trim().replace(/\s+/g, " ");
      msg.style.color = "var(--muted)";
      msg.textContent = t("creating");
      try {
        const res = await fetch("/api/quick-account", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ name, voc, sex, company: $("guest-company").value, form_ts: formTs }),
        });
        const data = await res.json();
        if (!data.ok) {
          msg.style.color = "";
          msg.textContent = data.message || t("noConnect");
          if (/uso|reservado/i.test(data.message || "")) $("guest-name").select();
          return;
        }
        msg.textContent = "";
        this.session = { account: data.account, password: data.password, chars: [{ name: data.name, world: "Retro76" }],
          motd: "", name: data.name, remember: true };
        saveSession(this.session);
        try { localStorage.setItem("retro76.account", String(data.account)); } catch (_) {}
        $("newacc-number").textContent = data.account;
        $("newacc-pass").textContent = data.password;
        show("screen-newacc");
      } catch (_) {
        msg.style.color = "";
        msg.textContent = t("noConnect");
      }
    });
    $("newacc-go").addEventListener("click", () => this.enterSelected());
  }

  showChars(message = "") {
    const s = this.session;
    const list = $("char-list");
    list.textContent = "";
    let last = s.name;
    try { last = last || localStorage.getItem(`retro76.lastChar.${s.account}`); } catch (_) {}
    s.name = s.chars.some((c) => c.name === last) ? last : s.chars[0].name;
    for (const c of s.chars) {
      const li = document.createElement("li");
      li.append(document.createTextNode(c.name));
      const w = document.createElement("span");
      w.textContent = c.world;
      li.append(w);
      li.classList.toggle("on", c.name === s.name);
      li.addEventListener("click", () => {
        s.name = c.name;
        for (const o of list.children) o.classList.toggle("on", o === li);
      });
      li.addEventListener("dblclick", () => { s.name = c.name; this.enterSelected(); });
      list.append(li);
    }
    $("char-motd").textContent = (s.motd || "").replace(/^\d+\n/, "");
    $("char-msg").style.color = "";
    $("char-msg").textContent = message;
    show("screen-chars");
  }

  async enterSelected({ silent = false } = {}) {
    const s = this.session;
    if (!s || !s.name || this.entering) return;
    clearTimeout(this.waitTimer);
    this.entering = true;
    const msg = $("char-msg");
    if (!silent) {
      msg.style.color = "var(--muted)";
      msg.textContent = t("enteringWorld");
    }
    try { localStorage.setItem(`retro76.lastChar.${s.account}`, s.name); } catch (_) {}
    if (s.remember) saveSession(s);
    this.game.reset();
    this.serverMessage = null;
    try {
      const conn = await openGame(s.account, s.password, s.name, {
        onPacket: (d) => { this.lastPacketAt = Date.now(); this.game.onPacket(d); },
        onClose: () => this.onClosed(),
      });
      this.game.conn = conn;
      this.lastPacketAt = Date.now();
    } catch (e) {
      this.entering = false;
      if (this.reconnect) { this.scheduleReconnect(); return; }
      msg.style.color = "";
      msg.textContent = t("noConnect");
    }
  }

  onEnterGame() {
    this.entering = false;
    const resumed = !!this.reconnect;
    this.stopReconnect();
    show("screen-game");
    this.ui.enterGame(this.session.name, { keepChat: resumed });
  }

  onServerMessage(text) { this.serverMessage = text; }

  onWaitingList(text, secs) {
    this.serverMessage = null;
    this.waiting = { text, secs };
  }

  // ---------- reconexión automática ----------
  startReconnect() {
    this.reconnect = { since: Date.now(), tries: 0, timer: null };
    $("reconnect-text").textContent = t("reconnecting");
    // al volver de otra pestaña o app suele entrar en ~1 s (el personaje sigue online, gracia del servidor):
    // el aviso solo aparece si tarda
    this.reconnect.overlayTimer = setTimeout(() => $("reconnect").classList.remove("hidden"), OVERLAY_DELAY_MS);
    this.scheduleReconnect();
  }

  connectionLooksDead(ms) {
    return !!(this.game && this.game.online && this.game.conn && !this.reconnect &&
              Date.now() - (this.lastPacketAt || 0) > ms);
  }

  // Socket colgado: se cierra sin esperar al navegador y se vuelve a entrar (reattach en el servidor).
  dropDeadConnection() {
    const conn = this.game.conn;
    if (!conn) return;
    console.warn("[retro76] conexión sin respuesta, reconectando");
    conn.close();
    this.onClosed();
  }

  scheduleReconnect() {
    const r = this.reconnect;
    if (!r) return;
    if (Date.now() - r.since > RECONNECT_MAX_MS) {
      // con la pestaña oculta (celular en otra app) no se rinde: espera y reintenta al volver (retryNow)
      if (document.hidden) { r.idle = true; return; }
      this.giveUpReconnect(t("connLost"));
      return;
    }
    const delay = RECONNECT_DELAYS[Math.min(r.tries, RECONNECT_DELAYS.length - 1)] * 1000;
    r.tries++;
    clearTimeout(r.timer);
    r.timer = setTimeout(() => this.enterSelected({ silent: true }), document.hidden ? Math.max(delay, 5000) : delay);
  }

  retryNow() {
    const r = this.reconnect;
    if (!r || this.entering) return;
    clearTimeout(r.timer);
    if (r.idle) { r.idle = false; r.since = Date.now(); r.tries = 0; }
    this.enterSelected({ silent: true });
  }

  stopReconnect() {
    if (this.reconnect) { clearTimeout(this.reconnect.timer); clearTimeout(this.reconnect.overlayTimer); }
    this.reconnect = null;
    $("reconnect").classList.add("hidden");
  }

  giveUpReconnect(text) {
    this.stopReconnect();
    show("screen-game");
    this.ui.modalInfo(t("disconnected"), `${t("reconnectFail")}\n${text}`, [
      { label: t("chars"), fn: () => { this.ui.closeModal(); this.showChars(); } },
      { label: t("reconnect"), primary: true, fn: () => { this.ui.closeModal(); this.enterSelected(); } },
    ]);
  }

  onClosed() {
    const g = this.game;
    const wasOnline = g.online;
    const dead = wasOnline && g.stats && g.stats.hp === 0;
    g.online = false;
    g.conn = null;
    this.entering = false;
    this.ui.closeModal();
    this.ui.endUseWith();
    if (this.waiting) {
      const { text, secs } = this.waiting;
      this.waiting = null;
      this.stopReconnect();
      this.showChars(`${t("waiting")}: ${text}\n${t("retryIn", { s: secs })}`);
      this.waitTimer = setTimeout(() => this.enterSelected(), Math.max(3, secs) * 1000);
      return;
    }
    if (this.reconnect) {
      // un reintento que no llegó a entrar: si el server dijo por qué (ban, etc.), se corta ahí
      if (this.serverMessage) this.giveUpReconnect(this.serverMessage);
      else this.scheduleReconnect();
      return;
    }
    if (!wasOnline) {
      this.showChars(this.serverMessage || t("connLost"));
      return;
    }
    if (this.loggingOut) { this.loggingOut = false; this.showChars(); return; }
    if (dead) {
      this.ui.modalInfo(t("died"), t("diedText"), [
        { label: t("chars"), fn: () => { this.ui.closeModal(); this.showChars(); } },
        { label: t("reconnect"), primary: true, fn: () => { this.ui.closeModal(); this.enterSelected(); } },
      ]);
      return;
    }
    if (this.serverMessage) { this.giveUpReconnect(this.serverMessage); return; }
    this.startReconnect();       // se cortó sin motivo (celular bloqueado, wifi, reinicio): vuelve a entrar solo
  }

  // ---------- En vivo (/vivo): mirar la pantalla de alguien, sin controles. docs/CLIENTE_WEB.md#en-vivo ----------
  // Sin nombre sigue al destacado (el más alto online): si sale, pasa solo al siguiente.
  startWatch(name) {
    this.watching = true;
    this.watchName = name;
    this.watchFollow = !name;
    document.body.classList.add("watching");
    for (const id of ["watch-bar", "watch-shield"]) $(id).classList.remove("hidden");
    show("screen-game");
    this.ui.enterGame("", {});
    $("watch-pick").addEventListener("change", (e) => {
      this.watchFollow = false;
      this.watchName = e.target.value;
      this.connectWatch();
    });
    this.refreshLive();                    // se conecta solo cuando sabe a quién mirar
    setInterval(() => this.refreshLive(), 10000);
  }

  async refreshLive() {
    try {
      const res = await fetch("/api/live", { cache: "no-store" });
      this.live = await res.json();
    } catch (_) {
      return;
    }
    const players = this.live.players || [];
    if (this.watchFollow) this.watchName = this.live.featured || "";
    const me = players.find((p) => p.name.toLowerCase() === (this.watchName || "").toLowerCase());
    $("watch-who").textContent = me ? `${me.name} · ${t("lvl")} ${me.level} · ${me.vocation}` : (this.watchName || "");
    $("watch-viewers").textContent = me ? `👁 ${me.viewers} · ${t("liveDelay", { s: this.live.delay })}` : "";
    const pick = $("watch-pick");
    pick.classList.toggle("hidden", players.length < 2);
    pick.replaceChildren(...players.map((p) => {
      const o = document.createElement("option");
      o.value = p.name;
      o.textContent = `${p.name} (${p.level})`;
      o.selected = p.name.toLowerCase() === (this.watchName || "").toLowerCase();
      return o;
    }));
    if (!this.watchConn && !this.watchTimer) this.connectWatch();
  }

  watchMessage(text) {
    $("watch-msg").classList.toggle("hidden", !text);
    $("watch-msg-text").textContent = text || "";
  }

  connectWatch() {
    clearTimeout(this.watchTimer);
    this.watchTimer = null;
    if (this.watchConn) { const old = this.watchConn; this.watchConn = null; old.close(); }
    this.game.reset();
    if (!this.watchName) { this.watchMessage(t("liveNobody")); return; }
    this.watchMessage(t("liveLoading", { s: (this.live && this.live.delay) || 30 }));
    const conn = new Connection({
      url: wsUrl("/ws/watch?name=" + encodeURIComponent(this.watchName)),
      onPacket: (d) => { if (this.watchConn === conn) this.game.onPacket(d); },
      onClose: () => { if (this.watchConn === conn) this.onWatchClosed(conn); },
    });
    this.watchConn = conn;
    conn.open().catch(() => { if (this.watchConn === conn) this.onWatchClosed(conn); });
  }

  onWatchStarted() {
    this.watchMessage("");
    this.ui.renderer.resize();
  }

  onWatchClosed(conn) {
    this.watchConn = null;
    this.game.online = false;
    const ended = conn.closeCode === 4000;
    this.watchMessage(ended ? t("liveEnded") : t("liveNobody"));
    if (ended && !this.watchFollow) this.watchFollow = true;   // terminó el que miraba: pasa al destacado
    this.watchTimer = setTimeout(() => { this.watchTimer = null; this.refreshLive(); }, 8000);
  }

  // ---------- Mi cuenta ----------
  forgetHere() {
    forgetSession();
    if (this.session) this.session.remember = false;
  }

  async changePassword(newPass) {
    const s = this.session;
    const res = await fetch("/api/change-password", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ account: s.account, password: s.password, new_password: newPass }),
    });
    const data = await res.json();
    if (data.ok) {
      s.password = newPass;
      if (s.remember) saveSession(s);
    }
    return data;
  }
}

new App().start();
