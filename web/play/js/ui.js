// Interfaz del juego: paneles, chat, mochilas, menús, arrastrar y soltar, teclado y pantallas táctiles.

import { drawItemIcon, PALETTE } from "./things.js";
import { Renderer, healthColor } from "./render.js";
import { CREATURE_MARK } from "./game.js";
import { t, L } from "./i18n.js";

const $ = (id) => document.getElementById(id);
const INV = (slot) => ({ x: 0xffff, y: slot, z: 0 });
const CONT = (cid, i) => ({ x: 0xffff, y: 0x40 | cid, z: i });
const isPlayerId = (id) => id >= 0x10000000 && id < 0x20000000;
const isMonsterId = (id) => id >= 0x40000000;
const KEY_DIRS = {
  ArrowUp: 0, ArrowRight: 1, ArrowDown: 2, ArrowLeft: 3,
  Numpad8: 0, Numpad6: 1, Numpad2: 2, Numpad4: 3, Numpad9: 4, Numpad3: 5, Numpad1: 6, Numpad7: 7,
  PageUp: 4, PageDown: 5, End: 6, Home: 7,
};
const HOLD_REPEAT_MS = 280;      // tiempo con la tecla apretada antes de seguir caminando solo
const MSG_COLORS = { red: "#ff5c5c", white: "#ffffff", green: "#5cf05c", blue: "#7fb0ff", yellow: "#ffff00", orange: "#fe8b3a", lblue: "#a0d8ff" };

function el(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const k in attrs) {
    if (k === "class") e.className = attrs[k];
    else if (k.startsWith("on")) e.addEventListener(k.slice(2), attrs[k]);
    else if (k === "text") e.textContent = attrs[k];
    else e.setAttribute(k, attrs[k]);
  }
  for (const k of kids) if (k != null) e.append(k);
  return e;
}

export class UI {
  constructor(game, things, app) {
    this.game = game;
    this.things = things;
    this.app = app;               // main.js: reconectar, volver a personajes
    this.renderer = new Renderer(game, $("map"));
    this.held = new Map();        // direcciones apretadas (teclado / joystick): {dir, since}
    this.queuedStep = null;       // un toque que se da apenas termine el paso actual
    this.useWith = null;          // {pos, itemId, sp}
    this.drag = null;
    this.channels = new Map();
    this.activeTab = "default";
    this.charName = "";
    this.lastBattle = 0;
    this.bindStatic();
    this.resetChat();
  }

  // ---------- ciclo ----------
  frame(now) {
    const g = this.game;
    // Un toque = un paso (se da en el keydown). Si la tecla sigue apretada más de HOLD_REPEAT_MS, sigue caminando.
    // Sin esa espera, con mucha velocidad (GM, haste) el paso terminaba antes de soltar la tecla y daba dos.
    if (g.online && this.queuedStep !== null && g.canStep(now)) {
      g.walk(this.queuedStep);          // toque que llegó mientras terminaba el paso anterior
      this.queuedStep = null;
    } else if (g.online && this.held.size && g.canStep(now)) {
      const h = [...this.held.values()].pop();
      if (now - h.since >= HOLD_REPEAT_MS) g.walk(h.dir);
    }
    this.renderer.draw(now);
    if (now - this.lastBattle > 400) { this.lastBattle = now; this.renderBattle(); }
    if (now - (this.lastWake || 0) > 2000) { this.lastWake = now; this.updateWake(); }
  }

  enterGame(charName, opts = {}) {
    this.charName = charName;
    this.hotkeys = this.loadHotkeys();
    this.renderHotbar();
    document.body.classList.remove("chat-open");
    if (!opts.keepChat) this.resetChat();          // al reconectar solo se mantiene la conversación
    this.renderer.resize();
    this.renderInventory();
    this.renderContainers();
    this.renderStats();
    this.renderSkills();
    $("chat-input").value = "";
  }

  // ---------- eventos del juego (game.ev) ----------
  onEnterGame() { if (this.app.watching) this.app.onWatchStarted(); else this.app.onEnterGame(); }
  onDisconnectMessage(msg) { this.app.onServerMessage(msg); }
  onInfoBox(msg) { this.modalInfo(t("textTitle"), msg); }
  onWaitingList(msg, secs) { this.app.onWaitingList(msg, secs); }
  onMapChanged() { this.queuedStep = null; }
  onPlayerMoved() {}
  onContainers() { this.renderContainers(); }
  onInventory() { this.renderInventory(); }
  onBattle() { this.renderBattle(); }
  onStats() { this.renderStats(); }
  onSkills() { this.renderSkills(); }
  onIcons() { this.renderIcons(); }
  onVip() {}
  onVipStatus() {}

  onSpeak({ name, type, channel, text }) {
    const r = this.renderer;
    if (type === 0x09) {
      r.addCenter(`${name}: ${text}`, MSG_COLORS.red, 6000);
      this.log("default", `${name}: ${text}`, MSG_COLORS.red);
      return;
    }
    if (type === 0x04 || type === 0x0b) {
      const tab = `pm:${name}`;
      this.ensureTab(tab, name);
      this.log(tab, `${name}: ${text}`, MSG_COLORS.lblue);
      r.addCenter(`${name}: ${text}`, MSG_COLORS.lblue, 4500);
      return;
    }
    if (type === 0x05 || type === 0x0a || type === 0x0e) {
      const tab = `ch:${channel}`;
      if (!this.channels.has(tab)) this.ensureTab(tab, `#${channel}`);
      this.log(tab, `${name}: ${text}`, type === 0x05 ? MSG_COLORS.yellow : MSG_COLORS.red);
      return;
    }
    if (type === 0x10 || type === 0x11) { this.log("default", `${name}: ${text}`, MSG_COLORS.orange); return; }
    const verb = type === 2 ? "whispers" : type === 3 ? "yells" : "says";
    this.log("default", `${name} ${verb}: ${type === 3 ? text.toUpperCase() : text}`, MSG_COLORS.yellow);
  }

  onTextMessage(cls, text) {
    const r = this.renderer;
    switch (cls) {
      case 0x12: r.addCenter(text, MSG_COLORS.red); this.log("log", text, MSG_COLORS.red); break;
      case 0x13: r.addCenter(text, MSG_COLORS.white); this.log("log", text, MSG_COLORS.white); break;
      case 0x16: r.addCenter(text, MSG_COLORS.green, 4000); this.log("log", text, MSG_COLORS.green); break;
      case 0x17: r.setStatus(text); break;
      case 0x18: this.log("log", text, MSG_COLORS.blue); this.log("default", text, MSG_COLORS.blue); break;
      case 0x19: this.log("log", text, MSG_COLORS.red); this.log("default", text, MSG_COLORS.red); break;
      default: r.setStatus(text, 4500); this.log("log", text, MSG_COLORS.white);
    }
  }

  onChannelList(list) {
    const card = this.modal(t("channelsTitle"));
    for (const ch of list) {
      card.append(el("button", { text: ch.name, onclick: () => { this.game.openChannel(ch.id); this.closeModal(); } }));
    }
    const inp = el("input", { placeholder: t("privateTo"), maxlength: "30" });
    card.append(inp, el("div", { class: "row" },
      el("button", { text: t("close"), onclick: () => this.closeModal() }),
      el("button", { class: "primary", text: t("openPrivate"), onclick: () => {
        const n = inp.value.trim();
        if (n) { this.game.openPrivate(n); this.closeModal(); }
      } })));
  }

  onOpenChannel(id, name) { this.ensureTab(`ch:${id}`, name); this.selectTab(`ch:${id}`); }
  onOpenPrivate(name) { this.ensureTab(`pm:${name}`, name); this.selectTab(`pm:${name}`); }

  onTextWindow({ id, itemId, maxLen, text }) {
    const card = this.modal(t("textTitle"));
    const ta = el("textarea", { maxlength: String(maxLen || 1024) });
    ta.value = text;
    const canWrite = maxLen > text.length || maxLen > 0;
    card.append(ta, el("div", { class: "row" },
      el("button", { text: t("close"), onclick: () => this.closeModal() }),
      canWrite ? el("button", { class: "primary", text: t("save"), onclick: () => { this.game.textWindow(id, ta.value); this.closeModal(); } }) : null));
  }

  onHouseWindow({ id, text }) {
    const card = this.modal(t("houseTitle"));
    const ta = el("textarea");
    ta.value = text;
    card.append(ta, el("div", { class: "row" },
      el("button", { text: t("cancel"), onclick: () => this.closeModal() }),
      el("button", { class: "primary", text: t("save"), onclick: () => { this.game.houseWindow(id, ta.value); this.closeModal(); } })));
  }

  onTrade(own, name, items) {
    this.trade = this.trade || { own: null, them: null };
    if (own) this.trade.own = { name, items }; else this.trade.them = { name, items };
    this.renderTrade();
  }

  onTradeClose() { this.trade = null; if (this.modalKind === "trade") this.closeModal(); }

  onOutfitWindow(outfit, first, last) { this.outfitModal(outfit, first, last); }

  // ---------- paneles ----------
  bindStatic() {
    for (const b of document.querySelectorAll("#side-tabs button")) {
      b.addEventListener("click", () => {
        for (const o of document.querySelectorAll("#side-tabs button")) o.classList.toggle("on", o === b);
        for (const body of document.querySelectorAll(".tab-body")) body.classList.toggle("hidden", body.dataset.body !== b.dataset.tab);
        if (b.dataset.tab === "battle") this.renderBattle();
      });
    }
    for (const b of document.querySelectorAll("[data-fight]")) {
      b.addEventListener("click", () => {
        this.game.sendModes(Number(b.dataset.fight), this.game.chaseMode || 0);
        for (const o of document.querySelectorAll("[data-fight]")) o.classList.toggle("on", o === b);
      });
    }
    $("chase").addEventListener("click", () => {
      const on = !(this.game.chaseMode === 1);
      this.game.sendModes(this.game.fightMode || 2, on ? 1 : 0);
      $("chase").classList.toggle("on", on);
    });
    $("btn-hotkeys").addEventListener("click", () => this.hotkeysModal());
    $("btn-outfit").addEventListener("click", () => this.game.requestOutfit());
    $("btn-channels").addEventListener("click", () => this.game.requestChannels());
    $("btn-light").addEventListener("click", () => {
      this.renderer.lightOn = !this.renderer.lightOn;
      $("btn-light").textContent = this.renderer.lightOn ? t("lightOn") : t("lightOff");
      try { localStorage.setItem("retro76.light", this.renderer.lightOn ? "1" : "0"); } catch (_) {}
    });
    try { this.renderer.lightOn = localStorage.getItem("retro76.light") !== "0"; } catch (_) {}
    $("btn-light").textContent = this.renderer.lightOn ? t("lightOn") : t("lightOff");
    $("btn-help").addEventListener("click", () => this.helpModal());
    $("btn-account").addEventListener("click", () => this.accountModal());
    try { this.wakeOn = localStorage.getItem("retro76.wake") !== "0"; } catch (_) { this.wakeOn = true; }
    $("btn-wake").textContent = this.wakeOn ? t("wakeOn") : t("wakeOff");
    $("btn-wake").addEventListener("click", () => {
      this.wakeOn = !this.wakeOn;
      $("btn-wake").textContent = this.wakeOn ? t("wakeOn") : t("wakeOff");
      try { localStorage.setItem("retro76.wake", this.wakeOn ? "1" : "0"); } catch (_) {}
      this.updateWake();
    });
    document.addEventListener("visibilitychange", () => this.updateWake());
    $("btn-logout").addEventListener("click", () => {
      this.app.loggingOut = true;
      setTimeout(() => { this.app.loggingOut = false; }, 3000);
      this.game.logout();
    });
    $("chat-form").addEventListener("submit", (e) => { e.preventDefault(); this.sendChat(); });

    // equipo
    const equip = $("equip");
    for (let s = 1; s <= 10; s++) {
      const slot = this.slotEl({ slot: s });
      slot.style.gridArea = `s${s}`;
      slot.append(el("span", { class: "ph", text: L.slotNames[s] }));
      equip.append(slot);
    }

    this.bindMap();
    this.bindKeys();
    this.bindJoystick();
    window.addEventListener("resize", () => this.renderer.resize());
    new ResizeObserver(() => this.renderer.resize()).observe($("map"));
    document.addEventListener("pointerdown", (e) => {
      if (!$("menu").contains(e.target)) this.closeMenu();
    }, true);
    $("modal").addEventListener("pointerdown", (e) => { if (e.target === $("modal")) this.closeModal(); });
  }

  slotEl(src) {
    const s = el("div", { class: "slot" });
    if (src.slot) s.dataset.slot = src.slot;
    if (src.cid !== undefined) { s.dataset.cid = src.cid; s.dataset.index = src.index; }
    s.append(el("canvas", { width: "32", height: "32" }));
    s.addEventListener("pointerdown", (e) => this.slotPointerDown(e, s));
    s.addEventListener("contextmenu", (e) => { e.preventDefault(); this.slotMenu(s, e.clientX, e.clientY); });
    s.addEventListener("dblclick", () => this.slotUse(s));
    return s;
  }

  slotItem(s) {
    const g = this.game;
    if (s.dataset.slot) {
      const slot = Number(s.dataset.slot);
      const it = g.inventory[slot];
      return it ? { item: it, pos: INV(slot), sp: 0 } : null;
    }
    const c = g.containers.get(Number(s.dataset.cid));
    const i = Number(s.dataset.index);
    const it = c && c.items[i];
    return it ? { item: it, pos: CONT(c.cid, i), sp: i, cid: c.cid } : null;
  }

  paintSlot(s, item) {
    const cv = s.querySelector("canvas");
    const old = s.querySelector(".count");
    if (old) old.remove();
    const ph = s.querySelector(".ph");
    if (!item) { cv.getContext("2d").clearRect(0, 0, 32, 32); if (ph) ph.classList.remove("hidden"); return; }
    if (ph) ph.classList.add("hidden");
    drawItemIcon(this.things, cv, item.id, item.count);
    const tp = this.things.item(item.id);
    if (tp && tp.stackable && item.count > 1) s.append(el("span", { class: "count", text: String(item.count) }));
  }

  renderInventory() {
    for (const s of $("equip").children) this.paintSlot(s, this.game.inventory[Number(s.dataset.slot)]);
  }

  renderContainers() {
    const box = $("containers");
    box.textContent = "";
    for (const c of [...this.game.containers.values()].sort((a, b) => a.cid - b.cid)) {
      const icon = el("canvas", { width: "16", height: "16" });
      drawItemIcon(this.things, icon, c.itemId, 1);
      const head = el("div", { class: "cont-head" }, icon, el("span", { class: "t", text: c.name }),
        c.hasParent ? el("button", { text: "↑", title: t("up"), onclick: () => this.game.upContainer(c.cid) }) : null,
        el("button", { text: "✕", title: t("close"), onclick: () => this.game.closeContainer(c.cid) }));
      const body = el("div", { class: "cont-body" });
      body.dataset.cid = c.cid;
      for (let i = 0; i < c.cap; i++) {
        const s = this.slotEl({ cid: c.cid, index: i });
        this.paintSlot(s, c.items[i] || null);
        body.append(s);
      }
      box.append(el("div", { class: "cont" }, head, body));
    }
  }

  renderStats() {
    const s = this.game.stats;
    if (!s) return;
    const pct = (a, b) => (b ? Math.max(0, Math.min(100, (a * 100) / b)) : 0);
    $("hp-fill").style.width = `${pct(s.hp, s.maxHp)}%`;
    $("hp-text").textContent = `${s.hp} / ${s.maxHp}`;
    $("mp-fill").style.width = `${pct(s.mana, s.maxMana)}%`;
    $("mp-text").textContent = `${s.mana} / ${s.maxMana}`;
    $("xp-fill").style.width = `${s.levelPct}%`;
    $("xp-text").textContent = `${s.exp.toLocaleString()} exp · ${s.levelPct}%`;
    $("st-level").textContent = s.level;
    $("st-ml").textContent = s.ml;
    $("st-cap").textContent = Math.floor(s.cap / 100);
    $("st-soul").textContent = s.soul;
    this.renderSkills();
  }

  renderSkills() {
    const box = $("skills");
    box.textContent = "";
    const s = this.game.stats;
    if (s) {
      box.append(el("span", { text: t("level") }), el("span", { text: `${s.level} (${s.levelPct}%)` }));
      box.append(el("span", { text: t("magic") }), el("span", { text: `${s.ml} (${s.mlPct}%)` }));
    }
    this.game.skills.forEach((sk, i) => {
      box.append(el("span", { text: L.skillNames[i] }), el("span", { text: `${sk.level} (${sk.pct}%)` }));
    });
  }

  renderIcons() {
    const box = $("icons");
    box.textContent = "";
    for (const bit of [1, 2, 4, 8, 16, 32, 64, 128]) {
      if (this.game.icons & bit) box.append(el("span", { text: L.iconNames[bit] }));
    }
  }

  renderBattle() {
    const g = this.game, p = g.player;
    const box = $("battle");
    if (!p || !p.pos) return;
    const list = [];
    for (const c of g.creatures.values()) {
      if (c === p || !c.pos || c.pos.z !== p.pos.z) continue;
      if (Math.abs(c.pos.x - p.pos.x) > 7 || Math.abs(c.pos.y - p.pos.y) > 5) continue;
      if (c.outfit && !c.outfit.type && !c.outfit.item) continue;
      list.push(c);
    }
    list.sort((a, b) => Math.max(Math.abs(a.pos.x - p.pos.x), Math.abs(a.pos.y - p.pos.y)) -
      Math.max(Math.abs(b.pos.x - p.pos.x), Math.abs(b.pos.y - p.pos.y)));
    const sig = list.map((c) => `${c.id}:${c.health}`).join(",") + `|${g.attackId}|${g.followId}`;
    if (sig === this.battleSig) return;
    this.battleSig = sig;
    box.textContent = "";
    if (!list.length) { box.append(el("li", { class: "empty", text: t("battleEmpty") })); return; }
    for (const c of list) {
      const li = el("li", { class: c.id === g.attackId ? "target" : c.id === g.followId ? "follow" : "" },
        el("span", { text: c.name }),
        el("div", { class: "hb" }, el("div", { style: `width:${c.health}%;background:${healthColor(c.health)}` })));
      li.addEventListener("click", () => {
        if (this.useWith) { this.applyUseWithCreature(c); return; }
        g.attack(c.id);
      });
      li.addEventListener("contextmenu", (e) => { e.preventDefault(); this.creatureMenu(c, e.clientX, e.clientY); });
      box.append(li);
    }
  }

  // ---------- chat ----------
  resetChat() {
    this.channels.clear();
    $("chat-tabs").textContent = "";
    $("chat-log").textContent = "";
    this.ensureTab("default", t("default"), false);
    this.ensureTab("log", t("serverLog"), false);
    this.selectTab("default");
  }

  ensureTab(key, name, closable = true) {
    if (this.channels.has(key)) return this.channels.get(key);
    const btn = el("button", { text: name });
    if (closable) {
      const x = el("span", { class: "x", text: "×" });
      x.addEventListener("click", (e) => { e.stopPropagation(); this.closeTab(key); });
      btn.append(x);
    }
    btn.addEventListener("click", () => this.selectTab(key));
    $("chat-tabs").append(btn);
    const ch = { key, name, lines: [], btn };
    this.channels.set(key, ch);
    return ch;
  }

  closeTab(key) {
    const ch = this.channels.get(key);
    if (!ch) return;
    if (key.startsWith("ch:")) this.game.closeChannel(Number(key.slice(3)));
    ch.btn.remove();
    this.channels.delete(key);
    if (this.activeTab === key) this.selectTab("default");
  }

  selectTab(key) {
    this.activeTab = key;
    const log = $("chat-log");
    log.textContent = "";
    for (const ch of this.channels.values()) {
      ch.btn.classList.toggle("on", ch.key === key);
      if (ch.key === key) ch.btn.classList.remove("unread");
    }
    const ch = this.channels.get(key);
    if (ch) for (const ln of ch.lines) log.append(ln);
    log.scrollTop = log.scrollHeight;
    $("chat-mode").classList.toggle("hidden", key !== "default" && key !== "log");
  }

  log(key, text, color) {
    const ch = this.channels.get(key) || this.ensureTab(key, key);
    const d = new Date();
    const ln = el("div", { style: `color:${color}` },
      el("span", { class: "time", text: `${String(d.getHours()).padStart(2, "0")}:${String(d.getMinutes()).padStart(2, "0")} ` }), text);
    ch.lines.push(ln);
    if (ch.lines.length > 300) ch.lines.shift();
    if (key === this.activeTab) {
      const log = $("chat-log");
      const atBottom = log.scrollHeight - log.scrollTop - log.clientHeight < 40;
      log.append(ln);
      while (log.childNodes.length > 300) log.firstChild.remove();
      if (atBottom) log.scrollTop = log.scrollHeight;
    } else {
      ch.btn.classList.add("unread");
    }
  }

  sendChat() {
    const inp = $("chat-input");
    const text = inp.value.trim();
    inp.value = "";
    if (!text) { inp.blur(); return; }
    const g = this.game;
    const tab = this.activeTab;
    const pm = /^\*([^*]+)\*\s*(.+)$/.exec(text);
    if (pm) {
      g.say(pm[2], 0x04, pm[1].trim());
      this.ensureTab(`pm:${pm[1].trim()}`, pm[1].trim());
      this.log(`pm:${pm[1].trim()}`, `${this.charName}: ${pm[2]}`, MSG_COLORS.lblue);
      return;
    }
    if (tab.startsWith("pm:")) {
      const to = tab.slice(3);
      g.say(text, 0x04, to);
      this.log(tab, `${this.charName}: ${text}`, MSG_COLORS.lblue);
    } else if (tab.startsWith("ch:")) {
      g.say(text, 0x05, Number(tab.slice(3)));
    } else {
      g.say(text, Number($("chat-mode").value) || 1);
    }
  }

  // ---------- mapa: mouse y toque ----------
  bindMap() {
    const cv = $("map");
    cv.addEventListener("contextmenu", (e) => e.preventDefault());
    cv.addEventListener("pointermove", (e) => {
      if (e.pointerType === "mouse") this.renderer.hover = this.renderer.screenToPos(e.clientX, e.clientY);
    });
    cv.addEventListener("pointerleave", () => { this.renderer.hover = null; });
    cv.addEventListener("pointerdown", (e) => {
      if (e.button === 2) {
        const pos = this.renderer.screenToPos(e.clientX, e.clientY);
        if (pos) this.tileMenu(pos, e.clientX, e.clientY);
        return;
      }
      if (e.button !== 0) return;
      const pos = this.renderer.screenToPos(e.clientX, e.clientY);
      if (!pos) return;
      const start = { x: e.clientX, y: e.clientY, pos, pointerType: e.pointerType, shift: e.shiftKey, ctrl: e.ctrlKey || e.metaKey, alt: e.altKey };
      let longTimer = null;
      if (e.pointerType !== "mouse") {
        longTimer = setTimeout(() => { longTimer = "fired"; this.tileMenu(pos, start.x, start.y); }, 480);
      }
      const move = (ev) => {
        if (Math.hypot(ev.clientX - start.x, ev.clientY - start.y) < 9) return;
        if (longTimer && longTimer !== "fired") clearTimeout(longTimer);
        cleanup();
        if (longTimer === "fired") return;
        const arr = this.game.tileAt(pos);
        const i = this.game.topMove(arr);
        if (i < 0) return;
        const th = arr[i];
        this.startDrag({ pos, sp: i, itemId: this.game.thingId(th), item: th.isCreature ? null : th }, ev);
      };
      const up = (ev) => {
        cleanup();
        if (longTimer === "fired") return;
        if (longTimer) clearTimeout(longTimer);
        this.mapClick(pos, start);
      };
      const cleanup = () => {
        window.removeEventListener("pointermove", move);
        window.removeEventListener("pointerup", up);
        window.removeEventListener("pointercancel", cleanup);
      };
      window.addEventListener("pointermove", move);
      window.addEventListener("pointerup", up);
      window.addEventListener("pointercancel", cleanup);
    });
  }

  mapClick(pos, mods) {
    const g = this.game;
    const arr = g.tileAt(pos);
    if (this.useWith) { this.applyUseWithTile(pos); return; }
    if (mods.shift) { this.lookAt(pos); return; }
    if (mods.ctrl) { this.useTile(pos); return; }
    const c = g.topCreature(arr);
    if (c && c.id !== g.playerId && (mods.alt || isMonsterId(c.id))) { g.attack(c.id); return; }
    this.walkTo(pos);
  }

  walkTo(pos) {
    const g = this.game, p = g.player;
    if (!p || !p.pos) return;
    const dx = pos.x - p.pos.x, dy = pos.y - p.pos.y;
    if (!dx && !dy) return;
    if (Math.abs(dx) <= 1 && Math.abs(dy) <= 1) {
      const map = { "0,-1": 0, "1,0": 1, "0,1": 2, "-1,0": 3, "1,-1": 4, "1,1": 5, "-1,1": 6, "-1,-1": 7 };
      this.queueStep(map[`${dx},${dy}`]);
      return;
    }
    const path = g.findPath(pos);
    if (path && path.length) {
      this.queuedStep = null;
      g.autoWalkTo(path);
    }
    else this.renderer.setStatus("There is no way.");
  }

  queueStep(dir) {
    this.queuedStep = null;
    if (this.game.canStep(performance.now())) this.game.walk(dir);
    else this.queuedStep = dir;
  }

  stopMovement() {
    this.held.clear();
    this.queuedStep = null;
    this.game.stop();
  }

  lookAt(pos) {
    const g = this.game, arr = g.tileAt(pos);
    const i = g.topLook(arr);
    if (i < 0) return;
    g.look(pos, g.thingId(arr[i]), i);
  }

  useTile(pos) {
    const g = this.game, arr = g.tileAt(pos);
    const i = g.topUse(arr);
    if (i < 0) return;
    const th = arr[i];
    if (th.isCreature) return;
    const tp = this.things.item(th.id);
    if (tp && tp.multiUse) { this.beginUseWith({ pos, itemId: th.id, sp: i }); return; }
    g.use(pos, th.id, i, g.freeContainerId());
  }

  beginUseWith(src) {
    this.useWith = src;
    $("map").classList.add("crosshair");
    $("usewith-hint").classList.remove("hidden");
  }

  endUseWith() {
    this.useWith = null;
    $("map").classList.remove("crosshair");
    $("usewith-hint").classList.add("hidden");
  }

  applyUseWithTile(pos) {
    const g = this.game, src = this.useWith;
    this.endUseWith();
    const arr = g.tileAt(pos);
    const i = g.topMultiUse(arr);
    if (i < 0) return;
    const th = arr[i];
    if (th.isCreature) g.useOnCreature(src.pos, src.itemId, src.sp, th.id);
    else g.useWith(src.pos, src.itemId, src.sp, pos, th.id, i);
  }

  applyUseWithCreature(c) {
    const src = this.useWith;
    this.endUseWith();
    this.game.useOnCreature(src.pos, src.itemId, src.sp, c.id);
  }

  // ---------- menús ----------
  openMenu(items, x, y) {
    const m = $("menu");
    m.textContent = "";
    for (const it of items) {
      if (it === "-") { m.append(el("hr")); continue; }
      m.append(el("button", { text: it.label, onclick: () => { this.closeMenu(); it.fn(); } }));
    }
    m.classList.remove("hidden");
    const w = m.offsetWidth, h = m.offsetHeight;
    m.style.left = `${Math.max(4, Math.min(window.innerWidth - w - 4, x))}px`;
    m.style.top = `${Math.max(4, Math.min(window.innerHeight - h - 4, y))}px`;
  }

  closeMenu() { $("menu").classList.add("hidden"); }

  tileMenu(pos, x, y) {
    const g = this.game, arr = g.tileAt(pos);
    if (!arr || !arr.length) return;
    const items = [{ label: t("look"), fn: () => this.lookAt(pos) }];
    const ui = g.topUse(arr);
    if (ui >= 0 && !arr[ui].isCreature) {
      const th = arr[ui], tp = this.things.item(th.id);
      items.push({ label: tp && tp.container ? t("open") : t("use"), fn: () => g.use(pos, th.id, ui, g.freeContainerId()) });
      if (tp && tp.multiUse) items.push({ label: t("useWith"), fn: () => this.beginUseWith({ pos, itemId: th.id, sp: ui }) });
      if (tp && tp.rotateable) items.push({ label: t("rotate"), fn: () => g.rotate(pos, th.id, ui) });
    }
    items.push({ label: t("walkHere"), fn: () => this.walkTo(pos) });
    const c = g.topCreature(arr);
    if (c && c.id !== g.playerId) { items.push("-"); items.push(...this.creatureItems(c)); }
    if (c && c.id === g.playerId) { items.push("-", { label: t("outfit"), fn: () => g.requestOutfit() }); if (c.shield) items.push({ label: t("leave"), fn: () => g.leaveParty() }); }
    this.openMenu(items, x, y);
  }

  creatureItems(c) {
    const g = this.game;
    const items = [
      { label: g.attackId === c.id ? t("stopAttack") : t("attack"), fn: () => g.attack(c.id) },
      { label: g.followId === c.id ? t("stopFollow") : t("follow"), fn: () => g.follow(c.id) },
    ];
    if (isPlayerId(c.id)) {
      items.push({ label: t("message"), fn: () => { this.ensureTab(`pm:${c.name}`, c.name); this.selectTab(`pm:${c.name}`); $("chat-input").focus(); } });
      if (c.shield === 1) items.push({ label: t("join"), fn: () => g.joinParty(c.id) });
      else if (c.shield === 2) items.push({ label: t("revoke"), fn: () => g.revokeParty(c.id) });
      else if (!c.shield) items.push({ label: t("invite"), fn: () => g.inviteParty(c.id) });
      items.push({ label: t("copyName"), fn: () => navigator.clipboard && navigator.clipboard.writeText(c.name) });
    }
    return items;
  }

  creatureMenu(c, x, y) { this.openMenu(this.creatureItems(c), x, y); }

  slotMenu(s, x, y) {
    const it = this.slotItem(s);
    if (!it) return;
    const g = this.game, tp = this.things.item(it.item.id);
    const items = [
      { label: t("look"), fn: () => g.look(it.pos, it.item.id, it.sp) },
      { label: tp && tp.container ? t("open") : t("use"), fn: () => this.slotUse(s) },
    ];
    if (tp && tp.multiUse) items.push({ label: t("useWith"), fn: () => this.beginUseWith({ pos: it.pos, itemId: it.item.id, sp: it.sp }) });
    if (tp && tp.rotateable) items.push({ label: t("rotate"), fn: () => g.rotate(it.pos, it.item.id, it.sp) });
    items.push({ label: t("trade"), fn: () => this.tradePick(it) });
    items.push("-", { label: t("assignHotkey"), fn: () => this.hotkeysModal(it.item.id) });
    this.openMenu(items, x, y);
  }

  slotUse(s) {
    const it = this.slotItem(s);
    if (!it) return;
    const g = this.game, tp = this.things.item(it.item.id);
    if (tp && tp.multiUse) { this.beginUseWith({ pos: it.pos, itemId: it.item.id, sp: it.sp }); return; }
    const index = tp && tp.container && it.cid !== undefined ? it.cid : g.freeContainerId();
    g.use(it.pos, it.item.id, it.sp, index);
  }

  slotPointerDown(e, s) {
    if (e.button !== 0) return;
    const it = this.slotItem(s);
    const start = { x: e.clientX, y: e.clientY };
    let longTimer = null;
    if (e.pointerType !== "mouse") {
      longTimer = setTimeout(() => { longTimer = "fired"; if (it) this.slotMenu(s, start.x, start.y); }, 480);
    }
    const move = (ev) => {
      if (Math.hypot(ev.clientX - start.x, ev.clientY - start.y) < 8) return;
      cleanup();
      if (longTimer === "fired") return;
      if (longTimer) clearTimeout(longTimer);
      if (it) this.startDrag({ pos: it.pos, sp: it.sp, itemId: it.item.id, item: it.item }, ev);
    };
    const up = () => {
      cleanup();
      if (longTimer === "fired") return;
      if (longTimer) clearTimeout(longTimer);
      if (this.useWith) {
        const src = this.useWith;
        this.endUseWith();
        if (it) this.game.useWith(src.pos, src.itemId, src.sp, it.pos, it.item.id, it.sp);
        return;
      }
      if (e.pointerType !== "mouse" && it) this.slotMenu(s, start.x, start.y);   // toque corto: menú
    };
    const cleanup = () => {
      window.removeEventListener("pointermove", move);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", cleanup);
    };
    window.addEventListener("pointermove", move);
    window.addEventListener("pointerup", up);
    window.addEventListener("pointercancel", cleanup);
  }

  // ---------- arrastrar y soltar ----------
  startDrag(src, ev) {
    this.closeMenu();
    const ghost = $("drag-ghost");
    const cv = ghost.querySelector("canvas");
    if (src.item) drawItemIcon(this.things, cv, src.item.id, src.item.count);
    else cv.getContext("2d").clearRect(0, 0, 32, 32);
    ghost.classList.remove("hidden");
    const place = (e) => { ghost.style.left = `${e.clientX}px`; ghost.style.top = `${e.clientY}px`; };
    place(ev);
    const move = (e) => place(e);
    const up = (e) => {
      window.removeEventListener("pointermove", move);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", cancel);
      ghost.classList.add("hidden");
      this.drop(src, e.clientX, e.clientY);
    };
    const cancel = () => {
      window.removeEventListener("pointermove", move);
      window.removeEventListener("pointerup", up);
      window.removeEventListener("pointercancel", cancel);
      ghost.classList.add("hidden");
    };
    window.addEventListener("pointermove", move);
    window.addEventListener("pointerup", up);
    window.addEventListener("pointercancel", cancel);
  }

  drop(src, x, y) {
    const target = document.elementFromPoint(x, y);
    let to = null;
    if (target && target.id === "map") to = this.renderer.screenToPos(x, y);
    else if (target) {
      const slot = target.closest(".slot");
      const body = target.closest(".cont-body");
      if (slot && slot.dataset.slot) to = INV(Number(slot.dataset.slot));
      else if (slot && slot.dataset.cid !== undefined) to = CONT(Number(slot.dataset.cid), Number(slot.dataset.index));
      else if (body) {
        const c = this.game.containers.get(Number(body.dataset.cid));
        to = CONT(Number(body.dataset.cid), c ? c.items.length : 0);
      }
    }
    if (!to) return;
    if (to.x === src.pos.x && to.y === src.pos.y && to.z === src.pos.z) return;
    const tp = src.item && this.things.item(src.item.id);
    const count = src.item ? src.item.count : 1;
    if (tp && tp.stackable && count > 1) {
      this.countModal(count, (n) => this.game.move(src.pos, src.itemId, src.sp, to, n));
    } else {
      this.game.move(src.pos, src.itemId, src.sp, to, tp && tp.stackable ? count : 1);
    }
  }

  // ---------- teclado ----------
  bindKeys() {
    const inp = $("chat-input");
    window.addEventListener("keydown", (e) => {
      if (!this.game.online || this.app.watching || $("screen-game").classList.contains("hidden")) return;
      const modalOpen = !$("modal").classList.contains("hidden");
      if (e.key === "Escape") {
        if (modalOpen) { this.closeModal(); return; }
        if (!$("menu").classList.contains("hidden")) { this.closeMenu(); return; }
        if (this.useWith) { this.endUseWith(); return; }
        if (document.activeElement === inp) inp.blur();
        this.stopMovement();
        return;
      }
      if (modalOpen) return;
      const fk = /^F(\d{1,2})$/.exec(e.key);
      if (fk && Number(fk[1]) >= 1 && Number(fk[1]) <= 12) { e.preventDefault(); this.runHotkey(Number(fk[1])); return; }
      const dir = KEY_DIRS[e.code] ?? KEY_DIRS[e.key];
      const typing = document.activeElement === inp && inp.value.length > 0;
      const inOtherInput = document.activeElement && document.activeElement !== inp &&
        ["INPUT", "TEXTAREA", "SELECT"].includes(document.activeElement.tagName);
      if (inOtherInput) return;
      if (dir !== undefined && !typing && !e.altKey) {
        e.preventDefault();
        if (e.ctrlKey || e.metaKey) { if (dir < 4 && !e.repeat) this.game.turn(dir); return; }
        if (!e.repeat && !this.held.has(e.code)) {
          this.held.set(e.code, { dir, since: performance.now() });
          this.queueStep(dir);
        }
        return;
      }
      if (e.key === "Enter" && document.activeElement !== inp) { e.preventDefault(); inp.focus(); return; }
      if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !e.altKey && document.activeElement !== inp) inp.focus();
    });
    window.addEventListener("keyup", (e) => { this.held.delete(e.code); });
    window.addEventListener("blur", () => {
      this.held.clear();
      this.queuedStep = null;
    });
  }

  // Joystick de 8 direcciones (celular): mientras se mantiene inclinado, camina.
  bindJoystick() {
    const zone = $("joystick"), knob = zone.querySelector(".knob");
    const dirFor = (dx, dy) => {
      const sector = Math.round(Math.atan2(dy, dx) / (Math.PI / 4));   // 0 E, 2 S, ±4 O, -2 N
      return { 0: 1, 1: 5, 2: 2, 3: 6, 4: 3, "-4": 3, "-3": 7, "-2": 0, "-1": 4 }[sector];
    };
    const move = (e) => {
      const r = zone.getBoundingClientRect();
      const cx = r.left + r.width / 2, cy = r.top + r.height / 2;
      let dx = e.clientX - cx, dy = e.clientY - cy;
      const max = r.width * 0.32, d = Math.hypot(dx, dy);
      if (d > max) { dx = (dx / d) * max; dy = (dy / d) * max; }
      knob.style.transform = `translate(${dx}px, ${dy}px)`;
      if (d < r.width * 0.14) { this.held.delete("joy"); return; }
      const dir = dirFor(dx, dy);
      const was = this.held.get("joy");
      if (!was || was.dir !== dir) {
        this.held.set("joy", { dir, since: performance.now() });
        this.queueStep(dir);
      }
    };
    const end = () => {
      this.held.delete("joy");
      knob.style.transform = "";
      zone.classList.remove("active");
    };
    zone.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      zone.setPointerCapture(e.pointerId);
      zone.classList.add("active");
      if (navigator.vibrate) try { navigator.vibrate(8); } catch (_) {}
      move(e);
    });
    zone.addEventListener("pointermove", (e) => { if (zone.hasPointerCapture(e.pointerId)) move(e); });
    zone.addEventListener("pointerup", end);
    zone.addEventListener("pointercancel", end);
    zone.addEventListener("lostpointercapture", end);

    $("act-attack").addEventListener("click", () => this.attackNext());
    $("act-stop").addEventListener("click", () => { this.endUseWith(); this.stopMovement(); });
    $("act-chat").addEventListener("click", () => {
      const open = document.body.classList.toggle("chat-open");
      if (open) setTimeout(() => $("chat-input").focus(), 30);
      else $("chat-input").blur();
      this.renderer.resize();
    });
    $("btn-fullscreen").addEventListener("click", () => {
      const el = document.documentElement;
      if (document.fullscreenElement) document.exitFullscreen();
      else if (el.requestFullscreen) el.requestFullscreen().catch(() => {});
      else if (el.webkitRequestFullscreen) el.webkitRequestFullscreen();
    });
  }

  // Ataca al monstruo más cercano; si ya hay blanco, pasa al siguiente.
  attackNext() {
    const g = this.game, p = g.player;
    if (!p || !p.pos) return;
    const list = [...g.creatures.values()].filter((c) => c.pos && isMonsterId(c.id) && c.pos.z === p.pos.z &&
      Math.abs(c.pos.x - p.pos.x) <= 7 && Math.abs(c.pos.y - p.pos.y) <= 5 && c.outfit && (c.outfit.type || c.outfit.item));
    if (!list.length) { this.renderer.setStatus(t("battleEmpty")); return; }
    const dist = (c) => Math.max(Math.abs(c.pos.x - p.pos.x), Math.abs(c.pos.y - p.pos.y));
    list.sort((a, b) => dist(a) - dist(b) || a.id - b.id);
    const i = list.findIndex((c) => c.id === g.attackId);
    const next = list[(i + 1) % list.length];
    if (next.id !== g.attackId) g.attack(next.id);
  }

  renderHotbar() {
    const bar = $("hotbar");
    bar.textContent = "";
    for (let n = 1; n <= 12; n++) {
      const hk = (this.hotkeys || {})[n];
      const b = el("button", { class: `hk${hk ? "" : " empty"}`, type: "button", title: `F${n}` }, el("span", { class: "k", text: `F${n}` }));
      if (hk && hk.itemId) {
        const cv = el("canvas", { width: "32", height: "32" });
        drawItemIcon(this.things, cv, hk.itemId, 1);
        b.append(cv);
      } else if (hk && hk.text) {
        b.append(el("span", { class: "tx", text: hk.text.slice(0, 12) }));
      }
      b.addEventListener("click", () => {
        if (!hk) { this.hotkeysModal(); return; }
        this.runHotkey(n);
        b.classList.add("flash");
        setTimeout(() => b.classList.remove("flash"), 180);
      });
      b.addEventListener("contextmenu", (e) => { e.preventDefault(); this.hotkeysModal(); });
      bar.append(b);
    }
  }

  // ---------- pantalla prendida (Screen Wake Lock) ----------
  // Mientras se juega, el celular no apaga la pantalla: si se apaga, el navegador corta la conexión.
  updateWake() {
    if (!("wakeLock" in navigator)) return;
    const want = this.wakeOn && this.game.online && !document.hidden;
    if (want && !this.wakeLock && !this.wakePending) {
      this.wakePending = true;
      navigator.wakeLock.request("screen").then((lock) => {
        this.wakeLock = lock;
        lock.addEventListener("release", () => { this.wakeLock = null; });
      }).catch(() => {}).finally(() => { this.wakePending = false; });
    } else if (!want && this.wakeLock) {
      this.wakeLock.release().catch(() => {});
      this.wakeLock = null;
    }
  }

  // ---------- Mi cuenta ----------
  accountModal() {
    const s = this.app.session;
    if (!s) return;
    const card = this.modal(t("myAccount"));
    const passEl = el("b", { class: "mono", text: "••••••" });
    let shown = false;
    const toggle = el("button", { type: "button", text: "👁", onclick: () => { shown = !shown; passEl.textContent = shown ? s.password : "••••••"; } });
    card.append(el("div", { class: "acc-box" },
      el("div", {}, el("span", { class: "muted small", text: t("account") }), el("b", { class: "mono", text: String(s.account) })),
      el("div", {}, el("span", { class: "muted small", text: t("password") }), el("span", {}, passEl, " ", toggle))));
    if (!s.remember) card.append(el("p", { class: "small muted", text: t("notSaved") }));
    card.append(el("p", { class: "small muted", text: t("newAccNote") }));
    const inp = el("input", { maxlength: "20", placeholder: t("newPassword"), autocomplete: "new-password" });
    const msg = el("p", { class: "msg" });
    card.append(inp, el("div", { class: "row" },
      el("button", { text: t("forget"), class: "danger", onclick: () => { this.app.forgetHere(); this.closeModal(); } }),
      el("button", { class: "primary", text: t("changePass"), onclick: async () => {
        const v = inp.value.trim();
        if (!/^[a-zA-Z0-9]{3,20}$/.test(v)) { msg.textContent = t("newPassword"); return; }
        msg.style.color = "var(--muted)";
        msg.textContent = "…";
        try {
          const r = await this.app.changePassword(v);
          msg.style.color = r.ok ? "var(--good)" : "";
          msg.textContent = r.ok ? t("passChanged") : (r.message || t("noConnect"));
          if (r.ok) { inp.value = ""; if (shown) passEl.textContent = s.password; }
        } catch (_) { msg.style.color = ""; msg.textContent = t("noConnect"); }
      } })), msg,
      el("div", { class: "row" }, el("button", { text: t("close"), onclick: () => this.closeModal() })));
  }

  // ---------- teclas rápidas ----------
  loadHotkeys() {
    try {
      const raw = localStorage.getItem(`retro76.hotkeys.${this.charName}`);
      if (raw) return JSON.parse(raw);
    } catch (_) {}
    return {};
  }

  saveHotkeys() {
    try { localStorage.setItem(`retro76.hotkeys.${this.charName}`, JSON.stringify(this.hotkeys)); } catch (_) {}
  }

  findItem(itemId) {
    const g = this.game;
    for (const c of [...g.containers.values()].sort((a, b) => a.cid - b.cid)) {
      const i = c.items.findIndex((it) => it.id === itemId);
      if (i >= 0) return { pos: CONT(c.cid, i), sp: i, item: c.items[i] };
    }
    for (let s = 1; s <= 10; s++) {
      const it = g.inventory[s];
      if (it && it.id === itemId) return { pos: INV(s), sp: 0, item: it };
    }
    return null;
  }

  runHotkey(n) {
    const hk = this.hotkeys[n];
    if (!hk) return;
    const g = this.game;
    if (hk.text) {
      if (hk.auto !== false) g.say(hk.text);
      else { const inp = $("chat-input"); inp.value = hk.text; inp.focus(); }
      return;
    }
    if (hk.itemId) {
      const found = this.findItem(hk.itemId);
      if (!found) { this.renderer.setStatus(t("notFound")); return; }
      const tp = this.things.item(hk.itemId);
      if (!tp || !tp.multiUse) { g.use(found.pos, hk.itemId, found.sp, g.freeContainerId()); return; }
      if (hk.mode === "self") g.useOnCreature(found.pos, hk.itemId, found.sp, g.playerId);
      else if (hk.mode === "target") {
        if (!g.attackId) { this.renderer.setStatus(t("noTarget")); return; }
        g.useOnCreature(found.pos, hk.itemId, found.sp, g.attackId);
      } else this.beginUseWith({ pos: found.pos, itemId: hk.itemId, sp: found.sp });
    }
  }

  hotkeysModal(assignItemId = null) {
    const card = this.modal(t("hotkeys"));
    card.append(el("p", { class: "muted small", text: t("hotkeysHelp") }));
    const rows = [];
    for (let n = 1; n <= 12; n++) {
      const hk = this.hotkeys[n] || {};
      const row = el("div", { class: "hk-row" }, el("b", { text: `F${n}` }));
      const state = { itemId: hk.itemId || 0, mode: hk.mode || "target" };
      const inp = el("input", { maxlength: "255", placeholder: "exura…" });
      inp.value = hk.text || "";
      const extra = el("label");
      const chk = el("input", { type: "checkbox" });
      chk.checked = hk.auto !== false;
      const sel = el("select");
      for (const [v, k] of [["target", "onTarget"], ["self", "onSelf"], ["with", "withCross"]]) {
        const o = el("option", { value: v, text: t(k) });
        sel.append(o);
      }
      sel.value = state.mode;
      const icon = el("canvas", { width: "24", height: "24" });
      const draw = () => {
        extra.textContent = "";
        if (state.itemId) {
          drawItemIcon(this.things, icon, state.itemId, 1);
          inp.classList.add("hidden");
          const tp = this.things.item(state.itemId);
          extra.append(icon);
          if (tp && tp.multiUse) extra.append(sel);
          extra.append(el("button", { text: "✕", title: t("clear"), onclick: () => { state.itemId = 0; draw(); } }));
        } else {
          inp.classList.remove("hidden");
          extra.append(chk, document.createTextNode(t("autoSend")));
        }
      };
      if (assignItemId && n === this.firstFreeHotkey()) { state.itemId = assignItemId; }
      draw();
      row.append(inp, extra);
      if (assignItemId) {
        row.style.cursor = "pointer";
        row.querySelector("b").addEventListener("click", () => {
          for (const r of rows) if (r.state.itemId === assignItemId && r.state !== state) { r.state.itemId = 0; r.draw(); }
          state.itemId = assignItemId; draw();
        });
      }
      rows.push({ n, inp, chk, sel, state, draw });
      card.append(row);
    }
    card.append(el("div", { class: "row" },
      el("button", { text: t("cancel"), onclick: () => this.closeModal() }),
      el("button", { class: "primary", text: t("save"), onclick: () => {
        const out = {};
        for (const r of rows) {
          if (r.state.itemId) out[r.n] = { itemId: r.state.itemId, mode: r.sel.value };
          else if (r.inp.value.trim()) out[r.n] = { text: r.inp.value.trim(), auto: r.chk.checked };
        }
        this.hotkeys = out;
        this.saveHotkeys();
        this.renderHotbar();
        this.closeModal();
      } })));
  }

  firstFreeHotkey() {
    for (let n = 1; n <= 12; n++) if (!this.hotkeys[n]) return n;
    return 12;
  }

  // ---------- ventanas ----------
  modal(title, kind = "") {
    const card = $("modal-card");
    card.textContent = "";
    card.append(el("h3", { text: title }));
    $("modal").classList.remove("hidden");
    this.modalKind = kind;
    return card;
  }

  closeModal() { $("modal").classList.add("hidden"); this.modalKind = ""; }

  modalInfo(title, text, buttons = null) {
    const card = this.modal(title);
    card.append(el("p", { style: "white-space:pre-line;margin:0", text }));
    const row = el("div", { class: "row" });
    for (const b of buttons || [{ label: t("ok"), primary: true, fn: () => this.closeModal() }]) {
      row.append(el("button", { class: b.primary ? "primary" : "", text: b.label, onclick: b.fn }));
    }
    card.append(row);
  }

  countModal(max, done) {
    const card = this.modal(t("moveCount"));
    const range = el("input", { type: "range", min: "1", max: String(max), value: String(max) });
    const num = el("input", { type: "number", min: "1", max: String(max), value: String(max) });
    range.addEventListener("input", () => { num.value = range.value; });
    num.addEventListener("input", () => { range.value = num.value; });
    const ok = () => { const n = Math.max(1, Math.min(max, Number(num.value) || max)); this.closeModal(); done(n); };
    num.addEventListener("keydown", (e) => { if (e.key === "Enter") ok(); });
    card.append(range, num, el("div", { class: "row" },
      el("button", { text: t("cancel"), onclick: () => this.closeModal() }),
      el("button", { class: "primary", text: t("ok"), onclick: ok })));
    setTimeout(() => num.select(), 30);
  }

  helpModal() {
    const card = this.modal(t("helpTitle"));
    const ul = el("ul", { class: "help-list" });
    for (const s of L.helpItems) ul.append(el("li", { text: s }));
    card.append(ul, el("div", { class: "row" }, el("button", { class: "primary", text: t("ok"), onclick: () => this.closeModal() })));
  }

  tradePick(it) {
    const g = this.game, p = g.player;
    const players = [...g.creatures.values()].filter((c) => c !== p && c.pos && isPlayerId(c.id) && p && p.pos &&
      c.pos.z === p.pos.z && Math.abs(c.pos.x - p.pos.x) <= 7 && Math.abs(c.pos.y - p.pos.y) <= 5);
    const card = this.modal(t("tradeWith"));
    if (!players.length) card.append(el("p", { class: "muted", text: t("nobody") }));
    for (const c of players) {
      card.append(el("button", { text: c.name, onclick: () => { g.requestTrade(it.pos, it.item.id, it.sp, c.id); this.closeModal(); } }));
    }
    card.append(el("div", { class: "row" }, el("button", { text: t("cancel"), onclick: () => this.closeModal() })));
  }

  renderTrade() {
    const tr = this.trade;
    if (!tr) return;
    const card = this.modal(t("tradeTitle"), "trade");
    const col = (side, counter) => {
      const box = el("div", { class: "cont" }, el("div", { class: "cont-head" },
        el("span", { class: "t", text: side ? (counter ? t("tradeThem", { n: side.name }) : t("tradeYou")) : "…" })));
      const body = el("div", { class: "cont-body" });
      (side ? side.items : []).forEach((item, i) => {
        const s = el("div", { class: "slot", title: t("look") }, el("canvas", { width: "32", height: "32" }));
        this.paintSlot(s, item);
        s.addEventListener("click", () => this.game.lookInTrade(counter, i));
        body.append(s);
      });
      box.append(body);
      return box;
    };
    card.append(col(tr.own, false), col(tr.them, true), el("div", { class: "row" },
      el("button", { text: t("cancel"), onclick: () => { this.game.closeTrade(); } }),
      tr.them ? el("button", { class: "primary", text: t("accept"), onclick: () => this.game.acceptTrade() }) : null));
  }

  outfitModal(outfit, first, last) {
    const o = { ...outfit };
    if (o.type < first || o.type > last) o.type = first;
    const card = this.modal(t("outfitTitle"));
    const prev = el("canvas", { width: "64", height: "64" });
    let part = 1;
    const parts = ["head", "body", "legs", "feet"];
    const draw = () => {
      const ctx = prev.getContext("2d");
      ctx.clearRect(0, 0, 64, 64);
      const img = this.things.outfitFrame(o.type, 2, 0, [o.head, o.body, o.legs, o.feet]);
      if (img) { ctx.imageSmoothingEnabled = false; ctx.drawImage(img, 64 - img.width, 64 - img.height); }
      for (const [i, sw] of swatches.entries()) sw.classList.toggle("on", i === o[parts[part - 1]]);
    };
    const partBtns = parts.map((p, i) => el("button", { text: t(p), onclick: () => {
      part = i + 1;
      partBtns.forEach((b, j) => b.classList.toggle("on", j === i));
      draw();
    } }));
    partBtns[0].classList.add("on");
    part = 1;
    const pal = el("div", { class: "palette" });
    const swatches = PALETTE.map((c, i) => {
      const sw = el("i", { style: `background:rgb(${c[0]},${c[1]},${c[2]})` });
      sw.addEventListener("click", () => { o[parts[part - 1]] = i; draw(); });
      pal.append(sw);
      return sw;
    });
    card.append(el("div", { class: "outfit-prev" },
      el("button", { text: t("prev"), onclick: () => { o.type = o.type <= first ? last : o.type - 1; draw(); } }),
      prev,
      el("button", { text: t("next"), onclick: () => { o.type = o.type >= last ? first : o.type + 1; draw(); } })),
    el("div", { class: "row", style: "justify-content:center" }, ...partBtns), pal,
    el("div", { class: "row" },
      el("button", { text: t("cancel"), onclick: () => this.closeModal() }),
      el("button", { class: "primary", text: t("ok"), onclick: () => { this.game.setOutfit(o); this.closeModal(); } })));
    draw();
  }
}
