// Arranque del cliente web Retro76: carga sprites, entra a la cuenta, elige personaje y juega.
// Doc: docs/CLIENTE_WEB.md

import { Things } from "./things.js";
import { Game } from "./game.js";
import { UI } from "./ui.js";
import { requestCharList, openGame } from "./net.js";
import { t, applyStatic } from "./i18n.js";

const $ = (id) => document.getElementById(id);
const screens = ["screen-loading", "screen-login", "screen-chars", "screen-game"];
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

class App {
  constructor() {
    this.session = null;   // {account, password, chars, name}
    this.waitTimer = null;
  }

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
    try {
      const acc = localStorage.getItem("retro76.account");
      if (acc) $("login-account").value = acc;
    } catch (_) {}
    show("screen-login");
    (acc => (acc ? $("login-password") : $("login-account")).focus())($("login-account").value);
    const loop = (now) => { this.ui.frame(now); requestAnimationFrame(loop); };
    requestAnimationFrame(loop);
  }

  bindLogin() {
    $("login-form").addEventListener("submit", async (e) => {
      e.preventDefault();
      const account = Number($("login-account").value.trim());
      const password = $("login-password").value;
      const msg = $("login-msg");
      if (!account || !password) return;
      msg.style.color = "var(--muted)";
      msg.textContent = t("connecting");
      try {
        const res = await requestCharList(account, password, { dat: this.things.datSignature, spr: this.things.sprSignature });
        try { localStorage.setItem("retro76.account", String(account)); } catch (_) {}
        if (!res.chars.length) { msg.style.color = ""; msg.textContent = t("noChars"); return; }
        msg.textContent = "";
        this.session = { account, password, chars: res.chars, motd: res.motd, name: null };
        this.showChars();
      } catch (err) {
        msg.style.color = "";
        msg.textContent = err.message === "NO_CONNECT" ? t("noConnect") : err.message === "NO_ANSWER" ? t("noAnswer") : err.message;
      }
    });
    $("char-back").addEventListener("click", () => { this.session = null; show("screen-login"); });
    $("char-enter").addEventListener("click", () => this.enterSelected());
  }

  showChars(message = "") {
    const s = this.session;
    const list = $("char-list");
    list.textContent = "";
    let last = null;
    try { last = localStorage.getItem(`retro76.lastChar.${s.account}`); } catch (_) {}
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

  async enterSelected() {
    const s = this.session;
    if (!s || !s.name || this.entering) return;
    clearTimeout(this.waitTimer);
    this.entering = true;
    const msg = $("char-msg");
    msg.style.color = "var(--muted)";
    msg.textContent = t("enteringWorld");
    try { localStorage.setItem(`retro76.lastChar.${s.account}`, s.name); } catch (_) {}
    this.game.reset();
    this.serverMessage = null;
    try {
      const conn = await openGame(s.account, s.password, s.name, {
        onPacket: (d) => this.game.onPacket(d),
        onClose: () => this.onClosed(),
      });
      this.game.conn = conn;
    } catch (e) {
      this.entering = false;
      msg.style.color = "";
      msg.textContent = t("noConnect");
    }
  }

  onEnterGame() {
    this.entering = false;
    show("screen-game");
    this.ui.enterGame(this.session.name);
  }

  onServerMessage(text) { this.serverMessage = text; }

  onWaitingList(text, secs) {
    this.serverMessage = null;
    this.waiting = { text, secs };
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
      this.showChars(`${t("waiting")}: ${text}\n${t("retryIn", { s: secs })}`);
      this.waitTimer = setTimeout(() => this.enterSelected(), Math.max(3, secs) * 1000);
      return;
    }
    if (!wasOnline) {
      this.showChars(this.serverMessage || t("connLost"));
      return;
    }
    if (this.loggingOut) { this.loggingOut = false; this.showChars(); return; }
    const title = dead ? t("died") : t("disconnected");
    const text = dead ? t("diedText") : (this.serverMessage || t("connLost"));
    this.ui.modalInfo(title, text, [
      { label: t("chars"), fn: () => { this.ui.closeModal(); this.showChars(); } },
      { label: t("reconnect"), primary: true, fn: () => { this.ui.closeModal(); this.enterSelected(); } },
    ]);
  }
}

new App().start();
