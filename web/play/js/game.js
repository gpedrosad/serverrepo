// Estado del juego y protocolo 7.6 (lo que manda server/YurOTS/ots/source/protocol76.cpp).
// Doc: docs/CLIENTE_WEB.md

import { Reader, Writer } from "./net.js";

export const DIR = { N: 0, E: 1, S: 2, W: 3 };
const SPEAK_WITH_POS = new Set([0x01, 0x02, 0x03, 0x10, 0x11]);
const SPEAK_WITH_CHANNEL = new Set([0x05, 0x0a, 0x0e]);
export const CREATURE_MARK = 0x63;
// Caminar parejo: el próximo paso se manda `stepLead` ms antes de que termine el que se ve. Si llega antes de
// tiempo, el server lo programa para el fin del paso actual, y la confirmación cae justo cuando
// termina el paso anterior: sin frenada en cada casilla. `stepLead` se ajusta solo con cada paso (measureStep).
const STEP_LEAD_START = 160, STEP_LEAD_MIN = 60, STEP_LEAD_MAX = 400;
// El paso se dibuja un poco más largo que lo que dura en el server (hasta 80 ms): si la confirmación del siguiente
// llega un poco tarde por la red, no se ve una frenada. El siguiente sale de donde quedó dibujado, así que la
// velocidad media es la misma y la imagen va unos 4 px detrás, siempre igual.
const WALK_SLACK = 0.15, WALK_SLACK_MAX = 80;

export const key = (x, y, z) => x + y * 65536 + z * 4294967296;
export const samePos = (a, b) => a.x === b.x && a.y === b.y && a.z === b.z;
const STEP_OFFSETS = [[0, -1], [1, 0], [0, 1], [-1, 0], [1, -1], [1, 1], [-1, 1], [-1, -1]];

export class Game {
  constructor(things, ev) {
    this.things = things;
    this.ev = ev;                 // callbacks de la interfaz (ui.js)
    this.conn = null;
    this.reset();
  }

  reset() {
    this.playerId = 0;
    this.cam = { x: 0, y: 0, z: 7 };
    this.tiles = new Map();
    this.creatures = new Map();
    this.stats = null;
    this.skills = [];
    this.icons = 0;
    this.inventory = new Array(11).fill(null);
    this.containers = new Map();
    this.effects = [];
    this.missiles = [];
    this.animTexts = [];
    this.speech = [];
    this.attackId = 0;
    this.followId = 0;
    this.worldLight = { level: 255, color: 215 };
    this.pendingStep = null;      // {dir, at, lead}
    this.autoWalk = null;
    this.stepLead = STEP_LEAD_START;
    this.online = false;
  }

  get player() { return this.creatures.get(this.playerId) || null; }

  // ---------- mapa ----------
  tile(x, y, z) { return this.tiles.get(key(x, y, z)) || null; }
  tileAt(p) { return this.tile(p.x, p.y, p.z); }

  prio(th) {
    if (th.isCreature) return 3;
    const t = this.things.item(th.id);
    if (!t) return 4;
    if (t.ground) return 0;
    if (t.splash) return 1;
    if (t.border || t.bottom || t.top) return 2;
    return 4;
  }

  addThing(pos, th) {
    const k = key(pos.x, pos.y, pos.z);
    let arr = this.tiles.get(k);
    if (!arr) { arr = []; this.tiles.set(k, arr); }
    const p = this.prio(th);
    if (p === 0 && arr.length && this.prio(arr[0]) === 0) { arr[0] = th; return; }
    const append = p <= 2;
    let i = 0;
    for (; i < arr.length; i++) {
      const op = this.prio(arr[i]);
      if ((append && op > p) || (!append && op >= p)) break;
    }
    arr.splice(i, 0, th);
    if (th.isCreature) th.pos = { x: pos.x, y: pos.y, z: pos.z };
  }

  removeAt(pos, stackpos) {
    const arr = this.tileAt(pos);
    if (!arr || stackpos >= arr.length) return null;
    const [th] = arr.splice(stackpos, 1);
    return th;
  }

  detachCreature(c) {
    if (!c.pos) return;
    const arr = this.tileAt(c.pos);
    if (arr) {
      const i = arr.indexOf(c);
      if (i >= 0) arr.splice(i, 1);
    }
  }

  placeCreature(c, pos) {
    this.detachCreature(c);
    this.addThing(pos, c);
  }

  // Borra lo que quedó fuera de la vista (18x14 alrededor de la cámara, con los pisos visibles).
  pruneTiles() {
    const { x, y, z } = this.cam;
    for (const [k, arr] of this.tiles) {
      const tz = Math.floor(k / 4294967296);
      const rest = k - tz * 4294967296;
      const ty = Math.floor(rest / 65536);
      const tx = rest - ty * 65536;
      const off = z - tz;
      if (tx < x - 8 + off - 1 || tx > x + 9 + off + 1 || ty < y - 6 + off - 1 || ty > y + 7 + off + 1 ||
          (z <= 7 && tz > 7) || (z > 7 && Math.abs(tz - z) > 2)) {
        for (const th of arr) if (th.isCreature && th.id !== this.playerId) th.pos = null;
        this.tiles.delete(k);
      }
    }
  }

  // ---------- lectura ----------
  readOutfit(r) {
    const type = r.u8();
    if (type) return { type, head: r.u8(), body: r.u8(), legs: r.u8(), feet: r.u8(), item: 0 };
    return { type: 0, head: 0, body: 0, legs: 0, feet: 0, item: r.u16() };
  }

  readCreature(r, mark) {
    let c;
    if (mark === 0x61) {
      const remove = r.u32();
      const id = r.u32();
      const name = r.str();
      if (remove && remove !== id) {
        const old = this.creatures.get(remove);
        if (old) { this.detachCreature(old); this.creatures.delete(remove); }
      }
      c = this.creatures.get(id);
      if (!c) { c = { isCreature: true, id, pos: null, walk: null, square: null }; this.creatures.set(id, c); }
      c.name = name;
    } else {
      const id = r.u32();
      c = this.creatures.get(id);
      if (!c) { c = { isCreature: true, id, name: "?", pos: null, walk: null, square: null }; this.creatures.set(id, c); }
    }
    c.health = r.u8();
    c.dir = r.u8();
    c.outfit = this.readOutfit(r);
    c.light = { level: r.u8(), color: r.u8() };
    c.speed = r.u16();
    c.skull = r.u8();
    c.shield = r.u8();
    return c;
  }

  // Ítem o criatura. Devuelve la cosa (para criaturas, el objeto criatura).
  readThing(r) {
    const id = r.u16();
    if (id === 0x61 || id === 0x62) return this.readCreature(r, id);
    if (id === CREATURE_MARK) {
      const c = this.creatures.get(r.u32());
      const dir = r.u8();
      if (c) c.dir = dir;
      return c ? { turned: c } : null;
    }
    return this.readItem(r, id);
  }

  readItem(r, id = r.u16()) {
    const t = this.things.item(id);
    const item = { id, count: 1 };
    if (t && (t.stackable || t.fluid || t.splash)) item.count = r.u8();
    return item;
  }

  // Lee cosas hasta el marcador [n, 0xFF]; devuelve n.
  readTile(r, pos) {
    const k = key(pos.x, pos.y, pos.z);
    const old = this.tiles.get(k);
    if (old) for (const th of old) if (th.isCreature) th.pos = null;
    this.tiles.delete(k);
    for (let n = 0; ; n++) {
      if (r.peek16() >= 0xff00) return r.u16() & 0xff;
      const th = this.readThing(r);
      if (!th || th.turned) continue;
      if (th.isCreature) this.placeCreature(th, pos);
      else this.addRaw(pos, th);
    }
  }

  addRaw(pos, th) {
    const k = key(pos.x, pos.y, pos.z);
    let arr = this.tiles.get(k);
    if (!arr) { arr = []; this.tiles.set(k, arr); }
    arr.push(th);
  }

  clearTile(pos) {
    const k = key(pos.x, pos.y, pos.z);
    const old = this.tiles.get(k);
    if (old) {
      for (const th of old) if (th.isCreature) th.pos = null;
      this.tiles.delete(k);
    }
  }

  readMap(r, x, y, z, w, h) {
    let startz, endz, step;
    if (z > 7) { startz = z - 2; endz = Math.min(15, z + 2); step = 1; }
    else { startz = 7; endz = 0; step = -1; }
    let skip = 0;
    for (let nz = startz; nz !== endz + step; nz += step) {
      const off = z - nz;
      for (let nx = 0; nx < w; nx++) {
        for (let ny = 0; ny < h; ny++) {
          const pos = { x: x + nx + off, y: y + ny + off, z: nz };
          if (skip > 0) { skip--; this.clearTile(pos); continue; }
          skip = this.readTile(r, pos);
        }
      }
    }
  }

  // ---------- paquetes ----------
  onPacket(data) {
    const r = new Reader(data);
    while (r.left > 0) {
      const op = r.u8();
      if (!this.parse(op, r)) {
        console.warn(`[retro76] opcode desconocido 0x${op.toString(16)} (quedaban ${r.left} bytes)`);
        break;
      }
    }
  }

  parse(op, r) {
    const ev = this.ev;
    switch (op) {
      case 0x0a: {
        this.playerId = r.u32();
        r.u16(); r.u8();
        this.online = true;
        ev.onEnterGame();
        this.sendModes();
        return true;
      }
      case 0x14: ev.onDisconnectMessage(r.str()); return true;
      case 0x15: ev.onInfoBox(r.str()); return true;
      case 0x16: { const msg = r.str(); const secs = r.u8(); ev.onWaitingList(msg, secs); return true; }
      case 0x1e: this.send(new Writer().u8(0x1e)); return true;
      case 0x64: {
        const p = r.pos();
        this.pendingStep = null;
        this.autoWalk = null;
        this.cam = p;
        this.tiles.clear();
        for (const c of this.creatures.values()) {
          c.pos = null;
          c.walk = null;
        }
        this.readMap(r, p.x - 8, p.y - 6, p.z, 18, 14);
        ev.onMapChanged();
        return true;
      }
      case 0x65: this.cam.y--; this.readMap(r, this.cam.x - 8, this.cam.y - 6, this.cam.z, 18, 1); this.pruneTiles(); return true;
      case 0x66: this.cam.x++; this.readMap(r, this.cam.x + 9, this.cam.y - 6, this.cam.z, 1, 14); this.pruneTiles(); return true;
      case 0x67: this.cam.y++; this.readMap(r, this.cam.x - 8, this.cam.y + 7, this.cam.z, 18, 1); this.pruneTiles(); return true;
      case 0x68: this.cam.x--; this.readMap(r, this.cam.x - 8, this.cam.y - 6, this.cam.z, 1, 14); this.pruneTiles(); return true;
      case 0x69: { const p = r.pos(); this.readTile(r, p); return true; }
      case 0x6a: {
        const p = r.pos();
        const th = this.readThing(r);
        if (th && !th.turned) {
          if (th.isCreature) this.placeCreature(th, p);
          else this.addThing(p, th);
          const arr = this.tileAt(p);
          if (arr && arr.length > 10) arr.length = 10;
        }
        return true;
      }
      case 0x6b: {
        const p = r.pos();
        const sp = r.u8();
        const th = this.readThing(r);
        if (th && !th.turned && !th.isCreature) {
          const arr = this.tileAt(p);
          if (arr && sp < arr.length && !arr[sp].isCreature) arr[sp] = th;
          else this.addThing(p, th);
        }
        return true;
      }
      case 0x6c: {
        const p = r.pos();
        const sp = r.u8();
        const th = this.removeAt(p, sp);
        if (th && th.isCreature) th.pos = null;
        return true;
      }
      case 0x6d: {
        const from = r.pos();
        const sp = r.u8();
        const to = r.pos();
        this.moveCreature(from, sp, to);
        return true;
      }
      case 0x6e: {
        const cid = r.u8();
        const itemId = r.u16();
        const name = r.str();
        const cap = r.u8();
        const hasParent = r.u8() === 1;
        const n = r.u8();
        const items = [];
        for (let i = 0; i < n; i++) items.push(this.readItem(r));
        this.containers.set(cid, { cid, itemId, name, cap, hasParent, items });
        ev.onContainers();
        return true;
      }
      case 0x6f: this.containers.delete(r.u8()); ev.onContainers(); return true;
      case 0x70: {
        const c = this.containers.get(r.u8());
        const item = this.readItem(r);
        if (c) { c.items.unshift(item); if (c.items.length > c.cap) c.items.length = c.cap; }
        ev.onContainers();
        return true;
      }
      case 0x71: {
        const c = this.containers.get(r.u8());
        const slot = r.u8();
        const item = this.readItem(r);
        if (c && slot < c.items.length) c.items[slot] = item;
        ev.onContainers();
        return true;
      }
      case 0x72: {
        const c = this.containers.get(r.u8());
        const slot = r.u8();
        if (c && slot < c.items.length) c.items.splice(slot, 1);
        ev.onContainers();
        return true;
      }
      case 0x78: { const s = r.u8(); this.inventory[s] = this.readItem(r); ev.onInventory(); return true; }
      case 0x79: { const s = r.u8(); this.inventory[s] = null; ev.onInventory(); return true; }
      case 0x7d: case 0x7e: {
        const name = r.str();
        const n = r.u8();
        const items = [];
        for (let i = 0; i < n; i++) items.push(this.readItem(r));
        ev.onTrade(op === 0x7d, name, items);
        return true;
      }
      case 0x7f: ev.onTradeClose(); return true;
      case 0x82: this.worldLight = { level: r.u8(), color: r.u8() }; return true;
      case 0x83: {
        const p = r.pos();
        const type = r.u8();
        if (this.things.effects[type]) this.effects.push({ pos: p, type, start: performance.now() });
        return true;
      }
      case 0x84: {
        const p = r.pos();
        const color = r.u8();
        const text = r.str();
        this.animTexts.push({ pos: p, color, text, start: performance.now() });
        return true;
      }
      case 0x85: {
        const from = r.pos();
        const to = r.pos();
        const type = r.u8();
        if (this.things.missiles[type]) {
          const dist = Math.hypot(to.x - from.x, to.y - from.y);
          this.missiles.push({ from, to, type, start: performance.now(), dur: Math.max(60, 150 * Math.sqrt(dist)) });
        }
        return true;
      }
      case 0x86: {
        const c = this.creatures.get(r.u32());
        const color = r.u8();
        if (c) c.square = { color, until: performance.now() + 1000 };
        return true;
      }
      case 0x8c: {
        const c = this.creatures.get(r.u32());
        const hp = r.u8();
        if (c) { c.health = hp; ev.onBattle(); }
        return true;
      }
      case 0x8d: { const c = this.creatures.get(r.u32()); const l = { level: r.u8(), color: r.u8() }; if (c) c.light = l; return true; }
      case 0x8e: { const c = this.creatures.get(r.u32()); const o = this.readOutfit(r); if (c) c.outfit = o; return true; }
      case 0x8f: { const c = this.creatures.get(r.u32()); const s = r.u16(); if (c) c.speed = s; return true; }
      case 0x90: { const c = this.creatures.get(r.u32()); const s = r.u8(); if (c) c.skull = s; return true; }
      case 0x91: { const c = this.creatures.get(r.u32()); const s = r.u8(); if (c) c.shield = s; return true; }
      case 0x96: {
        const id = r.u32();
        const itemId = r.u16();
        const maxLen = r.u16();
        const text = r.str();
        if (r.left >= 2) r.str();   // el server agrega un "unknown"
        ev.onTextWindow({ id, itemId, maxLen, text });
        return true;
      }
      case 0x97: {
        const id = r.u8();
        r.u16();
        r.u16();
        const text = r.str();
        ev.onHouseWindow({ id, text });
        return true;
      }
      case 0xa0: {
        this.stats = {
          hp: r.u16(), maxHp: r.u16(), cap: r.u16(), exp: r.u32(), level: r.u16(), levelPct: r.u8(),
          mana: r.u16(), maxMana: r.u16(), ml: r.u8(), mlPct: r.u8(), soul: r.u8(),
        };
        ev.onStats();
        return true;
      }
      case 0xa1: {
        this.skills = [];
        for (let i = 0; i < 7; i++) this.skills.push({ level: r.u8(), pct: r.u8() });
        ev.onSkills();
        return true;
      }
      case 0xa2: this.icons = r.u8(); ev.onIcons(); return true;
      case 0xa3: this.attackId = 0; this.followId = 0; ev.onBattle(); return true;
      case 0xaa: {
        const name = r.str();
        const type = r.u8();
        let pos = null, channel = 0;
        if (SPEAK_WITH_POS.has(type)) pos = r.pos();
        else if (SPEAK_WITH_CHANNEL.has(type)) channel = r.u16();
        const text = r.str();
        if (pos) this.speech.push({ name, type, pos, text, start: performance.now() });
        ev.onSpeak({ name, type, pos, channel, text });
        return true;
      }
      case 0xab: {
        const n = r.u8();
        const list = [];
        for (let i = 0; i < n; i++) list.push({ id: r.u16(), name: r.str() });
        ev.onChannelList(list);
        return true;
      }
      case 0xac: { const id = r.u16(); const name = r.str(); ev.onOpenChannel(id, name); return true; }
      case 0xad: ev.onOpenPrivate(r.str()); return true;
      case 0xb4: { const cls = r.u8(); const text = r.str(); ev.onTextMessage(cls, text); return true; }
      case 0xb5: {
        const dir = r.u8();
        const p = this.player;
        if (p) p.dir = dir;     // el paso que se estaba viendo termina solo (cortarlo hacía saltar unos píxeles)
        this.pendingStep = null;
        this.autoWalk = null;
        return true;
      }
      case 0xc8: {
        const outfit = { type: r.u8(), head: r.u8(), body: r.u8(), legs: r.u8(), feet: r.u8() };
        const first = r.u8(), last = r.u8();
        ev.onOutfitWindow(outfit, first, last);
        return true;
      }
      case 0xd2: { const id = r.u32(); const name = r.str(); const on = r.u8(); ev.onVip(id, name, on === 1); return true; }
      case 0xd3: ev.onVipStatus(r.u32(), true); return true;
      case 0xd4: ev.onVipStatus(r.u32(), false); return true;
      default: return false;
    }
  }

  moveCreature(from, sp, to) {
    const arr = this.tileAt(from);
    let c = arr && arr[sp] && arr[sp].isCreature ? arr[sp] : null;
    if (!c && arr) c = arr.find((t) => t.isCreature) || null;
    if (!c) return;
    this.placeCreature(c, to);
    const dx = to.x - from.x, dy = to.y - from.y;
    if (dy < 0) c.dir = DIR.N; else if (dy > 0) c.dir = DIR.S;
    if (dx > 0) c.dir = DIR.E; else if (dx < 0) c.dir = DIR.W;
    const now = performance.now();
    const ownStep = c.id === this.playerId && this.pendingStep;
    const offset = ownStep && STEP_OFFSETS[ownStep.dir];
    if (offset && from.z === to.z && dx === offset[0] && dy === offset[1]) {
      this.measureStep(c, now);
      this.pendingStep = null;
    }
    if (from.z === to.z && Math.abs(dx) <= 1 && Math.abs(dy) <= 1) {
      const t = this.tileAt(to);
      const ground = t && t[0] && !t[0].isCreature ? this.things.item(t[0].id) : null;
      const gspeed = ground && ground.ground && ground.speed ? ground.speed : 150;
      const dur = Math.max(80, Math.min(2000, (1000 * gspeed) / (c.speed || 220)));
      // Si el paso anterior todavía no terminó de verse, el nuevo sale desde donde está dibujada (sin salto).
      const [ox, oy] = this.walkOffsetExact(c, now);
      const vdur = dur + Math.min(WALK_SLACK_MAX, dur * WALK_SLACK);
      c.walk = { fx: ox - dx * 32, fy: oy - dy * 32, start: now, dur: vdur, end: now + dur };
    } else {
      c.walk = null;
    }
    if (c.id === this.playerId) {
      this.ev.onPlayerMoved();
    }
  }

  // La confirmación tenía que llegar cuando termina el paso que se veía (o, si se mandó tarde, una anticipación
  // después de mandarlo). Lo que se atrasó suma a la anticipación, lo que se adelantó resta, y baja 1 ms por paso
  // para no quedar más alta de lo necesario. No se mide la ida y vuelta sola: cuando el server espera el paso,
  // esa medida incluye la espera y se inflaría sola.
  measureStep(p, now) {
    const ps = this.pendingStep;
    if (!ps) return;
    const plan = Math.max(p.walk ? p.walk.end : 0, ps.at + ps.lead);
    const err = Math.max(-150, Math.min(300, now - plan));
    this.stepLead = Math.max(STEP_LEAD_MIN, Math.min(STEP_LEAD_MAX, this.stepLead + 0.3 * err - 1));
  }

  walkOffsetExact(c, now) {
    const w = c.walk;
    if (!w) return [0, 0, 1];
    const t = (now - w.start) / w.dur;
    if (t >= 1) return [0, 0, 1];
    const k = 1 - t;
    return [w.fx * k, w.fy * k, t];
  }

  // Desplazamiento en píxeles enteros (de 32) de una criatura que camina: sale de donde estaba y llega a 0.
  // Enteros para que los sprites no se vean borrosos ni con rayas entre casillas mientras se mueve.
  walkOffset(c, now) {
    const o = this.walkOffsetExact(c, now);
    o[0] = Math.round(o[0]); o[1] = Math.round(o[1]);
    return o;
  }

  // ---------- envío ----------
  send(w) { return this.conn ? this.conn.send(w) : false; }

  sendModes(fight = this.fightMode || 2, chase = this.chaseMode || 0) {
    this.fightMode = fight;
    this.chaseMode = chase;
    this.send(new Writer().u8(0xa0).u8(fight).u8(chase).u8(1));
  }

  walk(dir) {     // 0 N, 1 E, 2 S, 3 W, 4 NE, 5 SE, 6 SW, 7 NW
    const ops = [0x65, 0x66, 0x67, 0x68, 0x6a, 0x6b, 0x6c, 0x6d];
    if (!this.send(new Writer().u8(ops[dir]))) return;
    this.autoWalk = null;
    this.pendingStep = { dir, at: performance.now(), lead: this.stepLead };
    this.clearFollow();
  }

  // ¿Se puede mandar el próximo paso? (uno solo en espera, y a una ida y vuelta del final del paso actual)
  canStep(now) {
    if (this.pendingStep && now - this.pendingStep.at < 1000) return false;
    const p = this.player;
    if (p && p.walk && p.walk.end - now > this.stepLead) return false;
    return true;
  }

  turn(dir) { this.send(new Writer().u8(0x6f + dir)); }

  autoWalkTo(dirs) {
    if (!dirs.length) return;
    const code = { 0: 3, 1: 1, 2: 7, 3: 5, 4: 2, 5: 8, 6: 6, 7: 4 };
    const w = new Writer().u8(0x64).u8(Math.min(dirs.length, 255));
    for (const d of dirs.slice(0, 255)) w.u8(code[d]);
    if (this.send(w)) {
      this.autoWalk = { until: performance.now() + 500 };
      this.clearFollow();
    }
  }

  clearFollow() {
    if (!this.followId) return;
    this.followId = 0;
    this.ev.onBattle();
  }

  stop() {
    this.send(new Writer().u8(0xbe));
    this.pendingStep = null;
    this.autoWalk = null;
    this.attackId = 0;
    this.followId = 0;
    this.ev.onBattle();
  }
  logout() { this.send(new Writer().u8(0x14)); }

  attack(id) {
    this.attackId = this.attackId === id ? 0 : id;
    this.followId = 0;
    this.send(new Writer().u8(0xa1).u32(this.attackId));
    this.ev.onBattle();
  }

  follow(id) {
    this.followId = this.followId === id ? 0 : id;
    this.attackId = 0;
    this.send(new Writer().u8(0xa2).u32(this.followId));
    this.ev.onBattle();
  }

  say(text, type = 1, extra = null) {
    const w = new Writer().u8(0x96).u8(type);
    if (type === 0x04 || type === 0x0b) w.str(extra);
    if (type === 0x05 || type === 0x0a || type === 0x0e) w.u16(extra);
    w.str(text.slice(0, 255));
    this.send(w);
  }

  look(pos, itemId, sp) { this.send(new Writer().u8(0x8c).pos(pos).u16(itemId).u8(sp)); }
  use(pos, itemId, sp, index) { this.send(new Writer().u8(0x82).pos(pos).u16(itemId).u8(sp).u8(index)); }
  useWith(pos, itemId, sp, toPos, toId, toSp) {
    this.send(new Writer().u8(0x83).pos(pos).u16(itemId).u8(sp).pos(toPos).u16(toId).u8(toSp));
  }
  useOnCreature(pos, itemId, sp, cid) { this.send(new Writer().u8(0x84).pos(pos).u16(itemId).u8(sp).u32(cid)); }
  move(pos, itemId, sp, toPos, count) {
    this.send(new Writer().u8(0x78).pos(pos).u16(itemId).u8(sp).pos(toPos).u8(Math.max(1, Math.min(100, count))));
  }
  rotate(pos, itemId, sp) { this.send(new Writer().u8(0x85).pos(pos).u16(itemId).u8(sp)); }
  closeContainer(cid) { this.send(new Writer().u8(0x87).u8(cid)); }
  upContainer(cid) { this.send(new Writer().u8(0x88).u8(cid)); }
  textWindow(id, text) { this.send(new Writer().u8(0x89).u32(id).str(text)); }
  houseWindow(id, text) { this.send(new Writer().u8(0x8a).u8(id).str(text)); }
  requestChannels() { this.send(new Writer().u8(0x97)); }
  openChannel(id) { this.send(new Writer().u8(0x98).u16(id)); }
  closeChannel(id) { this.send(new Writer().u8(0x99).u16(id)); }
  openPrivate(name) { this.send(new Writer().u8(0x9a).str(name)); }
  requestOutfit() { this.send(new Writer().u8(0xd2)); }
  setOutfit(o) { this.send(new Writer().u8(0xd3).u8(o.type).u8(o.head).u8(o.body).u8(o.legs).u8(o.feet)); }
  addVip(name) { this.send(new Writer().u8(0xdc).str(name)); }
  requestTrade(pos, itemId, sp, cid) { this.send(new Writer().u8(0x7d).pos(pos).u16(itemId).u8(sp).u32(cid)); }
  lookInTrade(counter, index) { this.send(new Writer().u8(0x7e).u8(counter ? 1 : 0).u8(index)); }
  acceptTrade() { this.send(new Writer().u8(0x7f)); }
  closeTrade() { this.send(new Writer().u8(0x80)); }
  inviteParty(cid) { this.send(new Writer().u8(0xa3).u32(cid)); }
  joinParty(cid) { this.send(new Writer().u8(0xa4).u32(cid)); }
  revokeParty(cid) { this.send(new Writer().u8(0xa5).u32(cid)); }
  leaveParty() { this.send(new Writer().u8(0xa7)); }

  freeContainerId() {
    for (let i = 0; i < 16; i++) if (!this.containers.has(i)) return i;
    return 15;
  }

  // ---------- consultas de casilla (mismas reglas que OTClient) ----------
  itemType(th) { return th && !th.isCreature ? this.things.item(th.id) : null; }
  isCommon(th) {
    const t = this.itemType(th);
    return t && !t.ground && !t.border && !t.bottom && !t.top;
  }

  topCreature(arr) { return arr ? arr.find((t) => t.isCreature) || null : null; }

  topLook(arr) {
    if (!arr || !arr.length) return -1;
    const ci = arr.findIndex((t) => t.isCreature);
    if (ci >= 0) return ci;
    for (let i = 0; i < arr.length; i++) if (this.isCommon(arr[i])) return i;
    for (let i = arr.length - 1; i > 0; i--) { const t = this.itemType(arr[i]); if (t && !t.splash) return i; }
    return 0;
  }

  topUse(arr) {
    if (!arr || !arr.length) return -1;
    for (let i = 0; i < arr.length; i++) {
      const th = arr[i];
      if (th.isCreature) continue;
      const t = this.itemType(th);
      if (t && (t.forceUse || (!t.ground && !t.border && !t.bottom && !t.top && !t.splash))) return i;
    }
    for (let i = arr.length - 1; i > 0; i--) {
      const t = this.itemType(arr[i]);
      if (t && !t.splash) return i;
    }
    return 0;
  }

  topMove(arr) {
    if (!arr || !arr.length) return -1;
    for (let i = 0; i < arr.length; i++) if (this.isCommon(arr[i])) return i;
    const ci = arr.findIndex((t) => t.isCreature);
    if (ci >= 0) return ci;
    return -1;
  }

  topMultiUse(arr) {
    if (!arr || !arr.length) return -1;
    const ci = arr.findIndex((t) => t.isCreature);
    if (ci >= 0) return ci;
    for (let i = 0; i < arr.length; i++) { const t = this.itemType(arr[i]); if (t && t.forceUse) return i; }
    for (let i = 0; i < arr.length; i++) if (this.isCommon(arr[i])) return i;
    for (let i = arr.length - 1; i > 0; i--) { const t = this.itemType(arr[i]); if (t && !t.splash) return i; }
    return 0;
  }

  thingId(th) { return th.isCreature ? CREATURE_MARK : th.id; }

  walkable(x, y, z, goal) {
    const arr = this.tile(x, y, z);
    if (!arr || !arr.length) return false;
    let hasGround = false;
    for (const th of arr) {
      if (th.isCreature) { if (!goal && th.id !== this.playerId) return false; continue; }
      const t = this.things.item(th.id);
      if (!t) continue;
      if (t.ground) hasGround = true;
      if (t.notWalkable || t.notPathable) return false;
      if (t.floorChange && !goal) return false;
    }
    return hasGround;
  }

  // A* en el piso actual, solo con lo que se ve. Devuelve direcciones (0..7) o null.
  findPath(to) {
    const p = this.player;
    if (!p || !p.pos || to.z !== p.pos.z) return null;
    const from = p.pos;
    if (from.x === to.x && from.y === to.y) return [];
    const z = from.z;
    const steps = [[0, -1, 0], [1, 0, 1], [0, 1, 2], [-1, 0, 3], [1, -1, 4], [1, 1, 5], [-1, 1, 6], [-1, -1, 7]];
    const k2 = (x, y) => x * 65536 + y;
    const open = [{ x: from.x, y: from.y, g: 0, f: 0 }];
    const came = new Map();
    const gScore = new Map([[k2(from.x, from.y), 0]]);
    const goalK = k2(to.x, to.y);
    let iter = 0;
    while (open.length && iter++ < 4000) {
      let bi = 0;
      for (let i = 1; i < open.length; i++) if (open[i].f < open[bi].f) bi = i;
      const cur = open.splice(bi, 1)[0];
      const ck = k2(cur.x, cur.y);
      if (ck === goalK) {
        const dirs = [];
        let k = ck;
        while (came.has(k)) { const c = came.get(k); dirs.push(c.dir); k = c.prev; }
        return dirs.reverse();
      }
      for (const [dx, dy, dir] of steps) {
        const nx = cur.x + dx, ny = cur.y + dy;
        if (Math.abs(nx - from.x) > 9 || Math.abs(ny - from.y) > 7) continue;
        const nk = k2(nx, ny);
        const isGoal = nk === goalK;
        if (!this.walkable(nx, ny, z, isGoal)) continue;
        const g = cur.g + (dir >= 4 ? 3 : 1);
        if (gScore.has(nk) && gScore.get(nk) <= g) continue;
        gScore.set(nk, g);
        came.set(nk, { prev: ck, dir });
        const h = Math.max(Math.abs(to.x - nx), Math.abs(to.y - ny));
        open.push({ x: nx, y: ny, g, f: g + h });
      }
    }
    return null;
  }
}
