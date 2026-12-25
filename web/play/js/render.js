// Dibujo del mapa: 15x11 cuadros de 32 px en un canvas interno de 480x352, escalado a la pantalla.
// Nombres, barras de vida y textos van encima, ya escalados, para que se lean nítidos.

import { itemPattern, itemAnim } from "./things.js";

export const VIEW_W = 15, VIEW_H = 11, TILE = 32;
const CX = 7, CY = 5;            // cuadro de la cámara dentro de la vista
const MAX_ELEVATION = 24;
const EFFECT_FRAME_MS = 100;
const DEBUG = new URLSearchParams(location.search).has("debug");
const PAT = [0, 0, 0];           // patrón del ítem que se está dibujando (se reusa en cada cuadro)

export function color8(c) {
  return `rgb(${Math.floor(c / 36) % 6 * 51},${Math.floor(c / 6) % 6 * 51},${(c % 6) * 51})`;
}

export function healthColor(p) {
  if (p >= 92) return "#00c000";
  if (p >= 60) return "#60c060";
  if (p >= 30) return "#c0c000";
  if (p >= 8) return "#c03030";
  if (p >= 3) return "#c00000";
  return "#500000";
}

const SPEECH_COLORS = { 1: "#ffff00", 2: "#ffff00", 3: "#ffff00", 0x10: "#fe6500", 0x11: "#fe6500" };

export class Renderer {
  constructor(game, canvas) {
    this.game = game;
    this.things = game.things;
    this.canvas = canvas;
    this.ctx = canvas.getContext("2d");
    // El mapa se dibuja en unidades de 480x352 en un canvas `k` veces más grande (k = escala de la pantalla
    // redondeada, 1 a 3): así al caminar se avanza de a 1/k píxel (suave en el celular, donde la imagen se agranda
    // ~3 veces) y los sprites siguen nítidos. Con píxeles enteros iba a tirones de 3 px.
    this.mapW = VIEW_W * TILE;
    this.mapH = VIEW_H * TILE;
    this.k = 1;
    this.map = document.createElement("canvas");
    this.mctx = this.map.getContext("2d");
    this.setMapResolution(1);
    this.light = document.createElement("canvas");
    this.light.width = this.mapW;
    this.light.height = this.mapH;
    this.lctx = this.light.getContext("2d");
    this.lightSpots = new Map();  // radio -> canvas con el degradé de la luz (se arma una vez)
    this.centerMsgs = [];     // {text, color, until}
    this.status = null;       // {text, until}
    this.hover = null;        // casilla bajo el mouse
    this.lightOn = true;
    this.scale = 1;
    this.offX = 0; this.offY = 0;
  }

  resize() {
    const r = this.canvas.getBoundingClientRect();
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    this.canvas.width = Math.max(1, Math.round(r.width * dpr));
    this.canvas.height = Math.max(1, Math.round(r.height * dpr));
    this.dpr = dpr;
    const s = Math.min(this.canvas.width / this.mapW, this.canvas.height / this.mapH);
    this.scale = s;
    this.offX = Math.round((this.canvas.width - this.mapW * s) / 2);
    this.offY = Math.round((this.canvas.height - this.mapH * s) / 2);
    this.setMapResolution(Math.max(1, Math.min(3, Math.round(s))));
  }

  setMapResolution(k) {
    if (k === this.k && this.map.width === this.mapW * k) return;
    this.k = k;
    this.map.width = this.mapW * k;
    this.map.height = this.mapH * k;
    this.mctx.imageSmoothingEnabled = false;      // sprites nítidos (cambiar el tamaño del canvas lo resetea)
    this.game.subpixel = k;                       // los desplazamientos al caminar se redondean a 1/k
  }

  // Píxel de pantalla (CSS) -> posición del mapa en el piso actual.
  screenToPos(clientX, clientY) {
    const g = this.game;
    const r = this.canvas.getBoundingClientRect();
    const px = ((clientX - r.left) * this.dpr - this.offX) / this.scale;
    const py = ((clientY - r.top) * this.dpr - this.offY) / this.scale;
    if (px < 0 || py < 0 || px >= this.mapW || py >= this.mapH) return null;
    const [vx, vy] = this.viewOffset(performance.now());
    const tx = Math.floor((px - vx) / TILE), ty = Math.floor((py - vy) / TILE);
    return { x: g.cam.x + tx - CX, y: g.cam.y + ty - CY, z: g.cam.z };
  }

  viewOffset(now) {
    const p = this.game.player;
    if (!p || !p.pos) return [0, 0];
    const [ox, oy] = this.game.walkOffset(p, now);
    return [-ox, -oy];
  }

  limitsView(arr) {
    if (!arr || !arr.length) return false;
    const f = arr[0];
    if (f.isCreature) return false;
    const t = this.things.item(f.id);
    return !!t && !t.dontHide && (t.ground || t.bottom);
  }

  lookPossible(x, y, z) {
    const arr = this.game.tile(x, y, z);
    if (!arr) return true;
    for (const th of arr) {
      if (th.isCreature) continue;
      const t = this.things.item(th.id);
      if (t && t.blockProjectile) return false;
    }
    return true;
  }

  firstVisibleFloor() {
    const { x, y, z } = this.game.cam;
    let first = z > 7 ? Math.max(z - 2, 8) : 0;
    for (let ix = -1; ix <= 1 && first < z; ix++) {
      for (let iy = -1; iy <= 1 && first < z; iy++) {
        const px = x + ix, py = y + iy;
        if (!((ix === 0 && iy === 0) || (Math.abs(ix) !== Math.abs(iy) && this.lookPossible(px, py, z)))) continue;
        let uz = z, cx = px, cy = py;
        while (uz - 1 >= first && uz - 1 >= 0) {
          uz--; cx++; cy++;
          if (this.limitsView(this.game.tile(px, py, uz))) { first = uz + 1; break; }
          if (this.limitsView(this.game.tile(cx, cy, uz))) { first = uz + 1; break; }
        }
      }
    }
    return first;
  }

  draw(now) {
    const g = this.game;
    const m = this.mctx;
    m.setTransform(this.k, 0, 0, this.k, 0, 0);
    m.fillStyle = "#000";
    m.fillRect(0, 0, this.mapW, this.mapH);
    if (!g.online) return;
    const [vx, vy] = this.viewOffset(now);
    const cz = g.cam.z;
    const first = this.firstVisibleFloor();
    const last = cz > 7 ? Math.min(15, cz + 2) : 7;
    this.creatureSpots = [];
    for (let z = last; z >= first; z--) this.drawFloor(z, now, vx, vy, z === cz);
    if (this.lightOn) this.drawLight(now, vx, vy, first);
    // pantalla
    const ctx = this.ctx;
    ctx.imageSmoothingEnabled = false;
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, this.canvas.width, this.canvas.height);
    ctx.drawImage(this.map, this.offX, this.offY, this.mapW * this.scale, this.mapH * this.scale);
    this.drawOverlay(now, vx, vy);
    if (DEBUG) this.drawDebug(now);
  }

  // /play/?debug: cuadros por segundo, el cuadro más lento del último segundo y cómo vienen los pasos.
  drawDebug(now) {
    const d = this.dbg || (this.dbg = { last: now, frames: 0, worst: 0, fps: 0, worstShown: 0, since: now });
    d.worst = Math.max(d.worst, now - d.last);
    d.last = now;
    d.frames++;
    if (now - d.since >= 1000) {
      d.fps = Math.round((d.frames * 1000) / (now - d.since));
      d.worstShown = Math.round(d.worst);
      d.frames = 0; d.worst = 0; d.since = now;
    }
    const g = this.game;
    const txt = `${d.fps} fps · peor ${d.worstShown} ms · x${this.k} · antic. ${Math.round(g.stepLead)} ms · ` +
      `último paso ${g.lastStepLate > 0 ? "+" : ""}${g.lastStepLate ?? "-"} ms`;
    this.text(txt, this.offX + 6, this.offY + 18, "#00ff80", 14, "left");
  }

  tileScreen(x, y, z, vx, vy) {
    const g = this.game;
    const off = g.cam.z - z;
    return [(x - off - g.cam.x + CX) * TILE + vx, (y - off - g.cam.y + CY) * TILE + vy];
  }

  // Dibuja un ítem en la casilla (sx, sy) con la elevación acumulada; devuelve la elevación nueva.
  drawItem(th, t, pos, sx, sy, elev, now) {
    const pat = itemPattern(t, th.count, pos, PAT);
    this.things.draw(this.mctx, t, sx - t.dispX - elev, sy - t.dispY - elev, pat[0], pat[1], pat[2], itemAnim(t, now));
    return t.elevation ? Math.min(MAX_ELEVATION, elev + t.elevation) : elev;
  }

  drawFloor(z, now, vx, vy, isCam) {
    const g = this.game, T = this.things, m = this.mctx;
    const off = g.cam.z - z;
    // Una casilla de más a cada lado: al encadenar pasos la vista puede correrse algo más de 32 px (si no, quedaba
    // una franja negra en el borde al caminar hacia la derecha o hacia abajo).
    const x0 = g.cam.x - CX - 2 + off, x1 = g.cam.x + CX + 2 + off;
    const y0 = g.cam.y - CY - 2 + off, y1 = g.cam.y + CY + 2 + off;
    const baseX = (CX - off - g.cam.x) * TILE + vx, baseY = (CY - off - g.cam.y) * TILE + vy;
    const pos = { x: 0, y: 0, z };
    // 1) pisos, bordes y manchas
    for (let y = y0; y <= y1; y++) {
      for (let x = x0; x <= x1; x++) {
        const arr = g.tile(x, y, z);
        if (!arr) continue;
        const sx = baseX + x * TILE, sy = baseY + y * TILE;
        pos.x = x; pos.y = y;
        for (const th of arr) {
          if (th.isCreature) continue;
          const t = T.item(th.id);
          if (t && (t.ground || t.border || t.splash)) this.drawItem(th, t, pos, sx, sy, 0, now);
        }
      }
    }
    // 2) el resto, cuadro por cuadro
    for (let y = y0; y <= y1; y++) {
      for (let x = x0; x <= x1; x++) {
        const arr = g.tile(x, y, z);
        if (!arr) continue;
        const sx = baseX + x * TILE, sy = baseY + y * TILE;
        pos.x = x; pos.y = y;
        let elev = 0, creatures = false;
        for (const th of arr) {
          if (th.isCreature) { creatures = true; continue; }
          const t = T.item(th.id);
          if (t && t.bottom && !t.ground && !t.border && !t.splash && !t.top) elev = this.drawItem(th, t, pos, sx, sy, elev, now);
        }
        for (let i = arr.length - 1; i >= 0; i--) {
          const th = arr[i];
          if (th.isCreature) continue;
          const t = T.item(th.id);
          if (t && !t.ground && !t.border && !t.bottom && !t.top) elev = this.drawItem(th, t, pos, sx, sy, elev, now);
        }
        if (creatures) {
          for (let i = arr.length - 1; i >= 0; i--) {
            const th = arr[i];
            if (th.isCreature) this.drawCreature(th, sx, sy, elev, now, isCam);
          }
        }
        for (const th of arr) {
          if (th.isCreature) continue;
          const t = T.item(th.id);
          if (t && t.top) elev = this.drawItem(th, t, pos, sx, sy, elev, now);
        }
      }
    }
    // 3) efectos y proyectiles de este piso
    g.effects = g.effects.filter((e) => {
      const t = T.effects[e.type];
      const frame = Math.floor((now - e.start) / EFFECT_FRAME_MS);
      if (!t || frame >= Math.max(t.anim, 1) * (t.anim > 1 ? 1 : 6)) return false;
      if (e.pos.z === z) {
        const [sx, sy] = this.tileScreen(e.pos.x, e.pos.y, z, vx, vy);
        T.draw(m, t, sx - t.dispX, sy - t.dispY, e.pos.x, e.pos.y, e.pos.z, t.anim > 1 ? frame : 0);
      }
      return true;
    });
    g.missiles = g.missiles.filter((ms) => {
      const k = (now - ms.start) / ms.dur;
      if (k >= 1) return false;
      if (ms.from.z !== z) return true;
      const t = T.missiles[ms.type];
      const [ax, ay] = this.tileScreen(ms.from.x, ms.from.y, z, vx, vy);
      const [bx, by] = this.tileScreen(ms.to.x, ms.to.y, z, vx, vy);
      const [xp, yp] = missilePattern(ms.to.x - ms.from.x, ms.to.y - ms.from.y);
      T.draw(m, t, ax + (bx - ax) * k - t.dispX, ay + (by - ay) * k - t.dispY, xp, yp, 0, Math.floor((now - ms.start) / EFFECT_FRAME_MS));
      return true;
    });
  }

  drawCreature(c, sx, sy, elev, now, isCam) {
    const g = this.game, T = this.things, m = this.mctx;
    const [wx, wy, prog] = g.walkOffset(c, now);
    const o = c.outfit;
    let baseX = sx + wx - elev, baseY = sy + wy - elev;
    if (o && o.type) {
      const t = T.outfits[o.type];
      if (t) {
        let frame = 0;
        if (c.walk && prog < 1 && t.anim > 1) frame = 1 + (Math.floor(prog * (t.anim - 1)) % (t.anim - 1));
        else if (t.animateAlways && t.anim > 1) frame = Math.floor(now / 200) % t.anim;
        const img = T.outfitFrame(o.type, c.dir, frame, [o.head, o.body, o.legs, o.feet]);
        if (img) m.drawImage(img, baseX - t.dispX - (img.width - 32), baseY - t.dispY - (img.height - 32));
        baseX -= t.dispX; baseY -= t.dispY;
      }
    } else if (o && o.item) {
      const t = T.item(o.item);
      if (t) T.draw(m, t, baseX - t.dispX, baseY - t.dispY, 0, 0, 0, itemAnim(t, now));
    } else {
      return;     // invisible
    }
    if (isCam && baseX > -24 && baseY > -24 && baseX < VIEW_W * TILE - 8 && baseY < VIEW_H * TILE - 8) {
      this.creatureSpots.push({ c, x: baseX, y: baseY });
    }
  }

  drawLight(now, vx, vy, first) {
    const g = this.game, T = this.things;
    const ambient = g.cam.z > 7 ? 0 : g.worldLight.level;
    const dark = Math.min(0.82, Math.max(0, 1 - ambient / 255) * 0.9);
    if (dark < 0.03) return;
    const l = this.lctx;
    l.globalCompositeOperation = "source-over";
    l.clearRect(0, 0, this.light.width, this.light.height);
    l.fillStyle = `rgba(0,0,0,${dark})`;
    l.fillRect(0, 0, this.light.width, this.light.height);
    l.globalCompositeOperation = "destination-out";
    const spot = (cx, cy, level) => {
      const img = this.lightSpot(Math.round(Math.max(1, level) * TILE * 0.62 + 16));
      l.drawImage(img, cx - img.width / 2, cy - img.height / 2);
    };
    const p = g.player;
    // un poco de luz propia siempre, para que nunca quede negro del todo
    if (p && p.pos) spot(CX * TILE + 16, CY * TILE + 16, Math.max(3, p.light ? p.light.level : 0));
    for (const c of g.creatures.values()) {
      if (c === p || !c.pos || c.pos.z !== g.cam.z || !c.light || !c.light.level) continue;
      const [sx, sy] = this.tileScreen(c.pos.x, c.pos.y, c.pos.z, vx, vy);
      const [wx, wy] = g.walkOffset(c, now);
      spot(sx + wx + 16, sy + wy + 16, c.light.level);
    }
    const z = g.cam.z;
    for (let y = g.cam.y - CY - 2; y <= g.cam.y + CY + 2; y++) {
      for (let x = g.cam.x - CX - 2; x <= g.cam.x + CX + 2; x++) {
        const arr = g.tile(x, y, z);
        if (!arr) continue;
        for (const th of arr) {
          if (th.isCreature) continue;
          const t = T.item(th.id);
          if (t && t.light && t.light.level) {
            const [sx, sy] = this.tileScreen(x, y, z, vx, vy);
            spot(sx + 16, sy + 16, t.light.level);
            break;
          }
        }
      }
    }
    this.mctx.imageSmoothingEnabled = true;       // la luz es un degradé: escalada suave se ve mejor
    this.mctx.drawImage(this.light, 0, 0, this.mapW, this.mapH);
    this.mctx.imageSmoothingEnabled = false;
  }

  // Degradé de una luz de radio `rad`, armado una sola vez (antes se creaba un degradé por luz en cada cuadro).
  lightSpot(rad) {
    let c = this.lightSpots.get(rad);
    if (c) return c;
    c = document.createElement("canvas");
    c.width = c.height = rad * 2;
    const x = c.getContext("2d");
    const grd = x.createRadialGradient(rad, rad, 0, rad, rad, rad);
    grd.addColorStop(0, "rgba(0,0,0,1)");
    grd.addColorStop(0.55, "rgba(0,0,0,0.75)");
    grd.addColorStop(1, "rgba(0,0,0,0)");
    x.fillStyle = grd;
    x.fillRect(0, 0, rad * 2, rad * 2);
    this.lightSpots.set(rad, c);
    return c;
  }

  // ---------- encima del mapa (en píxeles de pantalla) ----------
  toScreen(mx, my) { return [this.offX + mx * this.scale, this.offY + my * this.scale]; }

  text(str, x, y, color, size, align = "center") {
    const ctx = this.ctx;
    ctx.font = `bold ${size}px Verdana, Tahoma, sans-serif`;
    ctx.textAlign = align;
    ctx.textBaseline = "alphabetic";
    ctx.lineWidth = Math.max(2, size / 4);
    ctx.strokeStyle = "#000";
    ctx.lineJoin = "round";
    ctx.strokeText(str, x, y);
    ctx.fillStyle = color;
    ctx.fillText(str, x, y);
  }

  wrap(text, maxChars) {
    const words = text.split(" ");
    const lines = [];
    let cur = "";
    for (const w of words) {
      if ((cur + " " + w).trim().length > maxChars && cur) { lines.push(cur); cur = w; }
      else cur = (cur + " " + w).trim();
    }
    if (cur) lines.push(cur);
    return lines;
  }

  drawOverlay(now, vx, vy) {
    const g = this.game, ctx = this.ctx, s = this.scale;
    const fs = Math.round(Math.max(10, Math.min(15, 9 * s * 0.55 + 4)) * (this.dpr > 1 ? 1.25 : 1));
    ctx.save();
    ctx.beginPath();
    ctx.rect(this.offX, this.offY, this.mapW * s, this.mapH * s);
    ctx.clip();
    // casilla bajo el mouse
    if (this.hover && this.hover.z === g.cam.z) {
      const [hx, hy] = this.tileScreen(this.hover.x, this.hover.y, this.hover.z, vx, vy);
      const [a, b] = this.toScreen(hx, hy);
      ctx.strokeStyle = "rgba(255,255,255,0.35)";
      ctx.lineWidth = Math.max(1, s / 2);
      ctx.strokeRect(a + 1, b + 1, TILE * s - 2, TILE * s - 2);
    }
    // nombres y vida
    for (const { c, x, y } of this.creatureSpots || []) {
      const [ax, ay] = this.toScreen(x, y);
      const cx = ax + 16 * s;
      const col = healthColor(c.health);
      const isTarget = c.id === g.attackId, isFollow = c.id === g.followId;
      if (isTarget || isFollow || (c.square && c.square.until > now)) {
        ctx.strokeStyle = isTarget ? "#ff2020" : isFollow ? "#20ff20" : color8(c.square.color);
        ctx.lineWidth = Math.max(2, s);
        ctx.strokeRect(ax + 1, ay + 1, 32 * s - 2, 32 * s - 2);
      }
      if (c.skull) this.drawSkull(c.skull, ax + 26 * s, ay + 2 * s, 7 * s);
      const barW = 27 * s, barH = Math.max(3, 3 * s);
      const by = ay - 5 * s;
      ctx.fillStyle = "#000";
      ctx.fillRect(cx - barW / 2 - 1, by - 1, barW + 2, barH + 2);
      ctx.fillStyle = col;
      ctx.fillRect(cx - barW / 2, by, (barW * c.health) / 100, barH);
      this.text(c.name || "", cx, by - 3 * s, col, fs);
    }
    // textos que suben (daño, curación, exp)
    g.animTexts = g.animTexts.filter((t) => {
      const k = (now - t.start) / 1000;
      if (k >= 1) return false;
      if (t.pos.z !== g.cam.z) return true;
      const [sx, sy] = this.tileScreen(t.pos.x, t.pos.y, t.pos.z, vx, vy);
      const [ax, ay] = this.toScreen(sx + 16, sy + 8 - k * 30);
      this.text(t.text, ax, ay, color8(t.color), fs);
      return true;
    });
    // lo que dicen
    const groups = new Map();
    g.speech = g.speech.filter((sp) => {
      const life = Math.min(9000, 3000 + sp.text.length * 60);
      if (now - sp.start > life) return false;
      if (sp.pos.z !== g.cam.z) return true;
      const k = `${sp.pos.x},${sp.pos.y}`;
      if (!groups.has(k)) groups.set(k, []);
      groups.get(k).push(sp);
      return true;
    });
    const placed = [];     // cajas ya dibujadas: si dos se pisan (gente hablando al lado), la nueva sube
    const ctxFont = `bold ${fs}px Verdana, Tahoma, sans-serif`;
    for (const list of groups.values()) {
      const lines = [];
      for (const sp of list.slice(-3)) {
        const color = SPEECH_COLORS[sp.type] || "#ffff00";
        const verb = sp.type === 2 ? "whispers" : sp.type === 3 ? "yells" : "says";
        const head = sp.type >= 0x10 ? null : `${sp.name} ${verb}:`;
        if (head) lines.push([head, color]);
        for (const ln of this.wrap(sp.type === 3 ? sp.text.toUpperCase() : sp.text, 32)) lines.push([ln, color]);
      }
      const p0 = list[0].pos;
      const [sx, sy] = this.tileScreen(p0.x, p0.y, p0.z, vx, vy);
      let [ax, ay] = this.toScreen(sx + 16, sy - 14);
      ay -= (lines.length - 1) * (fs + 2);
      ax = Math.max(80, Math.min(this.canvas.width - 80, ax));
      ctx.font = ctxFont;
      const w = Math.max(...lines.map(([ln]) => ctx.measureText(ln).width)) + 6;
      const h = lines.length * (fs + 2);
      let top = ay - fs;
      for (let guard = 0; guard < 8; guard++) {
        const hit = placed.find((b) => ax - w / 2 < b.x + b.w / 2 && ax + w / 2 > b.x - b.w / 2 && top < b.top + b.h && top + h > b.top);
        if (!hit) break;
        top = hit.top - h - 2;
      }
      top = Math.max(4, top);
      placed.push({ x: ax, w, top, h });
      ay = top + fs;
      for (const [ln, color] of lines) { this.text(ln, ax, ay, color, fs); ay += fs + 2; }
    }
    // mensajes al centro y estado abajo
    this.centerMsgs = this.centerMsgs.filter((cm) => cm.until > now);
    let cy = this.offY + this.mapH * s * 0.42;
    for (const cm of this.centerMsgs.slice(-3)) {
      for (const ln of this.wrap(cm.text, 48)) {
        this.text(ln, this.canvas.width / 2, cy, cm.color, Math.round(fs * 1.1));
        cy += fs * 1.35;
      }
    }
    if (this.status && this.status.until > now) {
      this.text(this.status.text, this.canvas.width / 2, this.offY + this.mapH * s - fs * 0.8, "#ffffff", fs);
    }
    ctx.restore();
  }

  drawSkull(type, x, y, r) {
    const colors = { 1: "#ffff00", 2: "#00c000", 3: "#ffffff", 4: "#ff2020", 5: "#ff66cc" };
    const ctx = this.ctx;
    ctx.beginPath();
    ctx.arc(x, y + r, r, 0, Math.PI * 2);
    ctx.fillStyle = colors[type] || "#ffffff";
    ctx.fill();
    ctx.lineWidth = 1.5;
    ctx.strokeStyle = "#000";
    ctx.stroke();
  }

  addCenter(text, color, ms = 3500) { this.centerMsgs.push({ text, color, until: performance.now() + ms }); }
  setStatus(text, ms = 3500) { this.status = { text, until: performance.now() + ms }; }
}

function missilePattern(dx, dy) {
  if (dx === 0 && dy === 0) return [1, 1];
  const ang = Math.atan2(-dy, dx) * 180 / Math.PI;     // 0 = este, 90 = norte
  const a = (ang + 360) % 360;
  if (a < 22.5 || a >= 337.5) return [2, 1];   // E
  if (a < 67.5) return [2, 0];                 // NE
  if (a < 112.5) return [1, 0];                // N
  if (a < 157.5) return [0, 0];                // NO
  if (a < 202.5) return [0, 1];                // O
  if (a < 247.5) return [0, 2];                // SO
  if (a < 292.5) return [1, 2];                // S
  return [2, 2];                               // SE
}
