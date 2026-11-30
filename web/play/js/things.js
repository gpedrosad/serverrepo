// Tibia.dat / Tibia.spr 7.6 (los mismos que publica el updater del cliente: web/updater/files/data/things/760).
// Formato del .dat 7.55-7.72 (igual que scripts/client-rme/add_black_dragon_look.py).

export const PALETTE = [
  "FFFFFF", "FFD4BF", "FFE9BF", "FFFFBF", "E9FFBF", "D4FFBF", "BFFFBF", "BFFFD4",
  "BFFFE9", "BFFFFF", "BFE9FF", "BFD4FF", "BFBFFF", "D4BFFF", "E9BFFF", "FFBFFF",
  "FFBFE9", "FFBFD4", "FFBFBF", "DADADA", "BF9F8F", "BFAF8F", "BFBF8F", "AFBF8F",
  "9FBF8F", "8FBF8F", "8FBF9F", "8FBFAF", "8FBFBF", "8FAFBF", "8F9FBF", "8F8FBF",
  "9F8FBF", "AF8FBF", "BF8FBF", "BF8FAF", "BF8F9F", "BF8F8F", "B6B6B6", "BF7F5F",
  "BFAF8F", "BFBF5F", "9FBF5F", "7FBF5F", "5FBF5F", "5FBF7F", "5FBF9F", "5FBFBF",
  "5F9FBF", "5F7FBF", "5F5FBF", "7F5FBF", "9F5FBF", "BF5FBF", "BF5F9F", "BF5F7F",
  "BF5F5F", "919191", "BF6A3F", "BF943F", "BFBF3F", "94BF3F", "6ABF3F", "3FBF3F",
  "3FBF6A", "3FBF94", "3FBFBF", "3F94BF", "3F6ABF", "3F3FBF", "6A3FBF", "943FBF",
  "BF3FBF", "BF3F94", "BF3F6A", "BF3F3F", "6D6D6D", "FF5500", "FFAA00", "FFFF00",
  "AAFF00", "54FF00", "00FF00", "00FF54", "00FFAA", "00FFFF", "00A9FF", "0055FF",
  "0000FF", "5500FF", "A900FF", "FE00FF", "FF00AA", "FF0055", "FF0000", "484848",
  "BF3F00", "BF7F00", "BFBF00", "7FBF00", "3FBF00", "00BF00", "00BF3F", "00BF7F",
  "00BFBF", "007FBF", "003FBF", "0000BF", "3F00BF", "7F00BF", "BF00BF", "BF007F",
  "BF003F", "BF0000", "242424", "7F2A00", "7F5500", "7F7F00", "557F00", "2A7F00",
  "007F00", "007F2A", "007F55", "007F7F", "00547F", "002A7F", "00007F", "2A007F",
  "54007F", "7F007F", "7F0055", "7F002A", "7F0000",
].map((h) => [parseInt(h.slice(0, 2), 16), parseInt(h.slice(2, 4), 16), parseInt(h.slice(4, 6), 16)]);

function newThing() {
  return {
    ground: false, speed: 0, border: false, bottom: false, top: false, container: false, stackable: false,
    forceUse: false, multiUse: false, writable: false, fluid: false, splash: false, notWalkable: false,
    notMoveable: false, blockProjectile: false, notPathable: false, pickupable: false, hangable: false,
    rotateable: false, light: null, dontHide: false, floorChange: false, dispX: 0, dispY: 0, elevation: 0,
    lyingCorpse: false, animateAlways: false, minimap: 0, fullGround: false,
    width: 1, height: 1, layers: 1, patX: 1, patY: 1, patZ: 1, anim: 1, sprites: null,
  };
}

export class Things {
  constructor(datBuf, sprBuf) {
    this.parseDat(new Uint8Array(datBuf));
    this.spr = new Uint8Array(sprBuf);
    this.sprDv = new DataView(this.spr.buffer, this.spr.byteOffset, this.spr.byteLength);
    this.sprSignature = this.sprDv.getUint32(0, true);
    this.sprCount = this.sprDv.getUint16(4, true);
    this.spriteCache = new Map();
    this.outfitCache = new Map();
  }

  parseDat(d) {
    const dv = new DataView(d.buffer, d.byteOffset, d.byteLength);
    let p = 0;
    const u8 = () => d[p++];
    const u16 = () => { const v = dv.getUint16(p, true); p += 2; return v; };
    this.datSignature = dv.getUint32(0, true); p = 4;
    const itemCount = u16(), outfitCount = u16(), effectCount = u16(), missileCount = u16();
    const read = () => {
      const t = newThing();
      for (;;) {
        const a = u8();
        if (a === 0xff) break;
        switch (a) {
          case 0: t.ground = true; t.speed = u16(); break;
          case 1: t.border = true; break;
          case 2: t.bottom = true; break;
          case 3: t.top = true; break;
          case 4: t.container = true; break;
          case 5: t.stackable = true; break;
          case 6: t.forceUse = true; break;
          case 7: t.multiUse = true; break;
          case 8: case 9: t.writable = true; u16(); break;
          case 10: t.fluid = true; break;
          case 11: t.splash = true; break;
          case 12: t.notWalkable = true; break;
          case 13: t.notMoveable = true; break;
          case 14: t.blockProjectile = true; break;
          case 15: t.notPathable = true; break;
          case 16: t.pickupable = true; break;
          case 17: t.hangable = true; break;
          case 18: case 19: break;
          case 20: t.rotateable = true; break;
          case 21: t.light = { level: u16(), color: u16() }; break;
          case 22: t.dontHide = true; break;
          case 23: t.floorChange = true; break;
          case 24: t.dispX = u16(); t.dispY = u16(); break;
          case 25: t.elevation = u16(); break;
          case 26: t.lyingCorpse = true; break;
          case 27: t.animateAlways = true; break;
          case 28: t.minimap = u16(); break;
          case 29: u16(); break;
          case 30: t.fullGround = true; break;
          case 31: break;
          case 32: case 34: u16(); break;
          case 33: p += 6; { const n = u16(); p += n + 4; } break;
          default: throw new Error(`Tibia.dat: atributo desconocido ${a} en ${p}`);
        }
      }
      t.width = u8(); t.height = u8();
      if (t.width > 1 || t.height > 1) u8();
      t.layers = u8(); t.patX = u8(); t.patY = u8(); t.patZ = u8(); t.anim = u8();
      const n = t.width * t.height * t.layers * t.patX * t.patY * t.patZ * t.anim;
      t.sprites = new Uint16Array(n);
      for (let i = 0; i < n; i++) t.sprites[i] = u16();
      return t;
    };
    this.items = new Array(itemCount + 1);
    for (let id = 100; id <= itemCount; id++) this.items[id] = read();
    this.outfits = new Array(outfitCount + 1);
    for (let id = 1; id <= outfitCount; id++) this.outfits[id] = read();
    this.effects = new Array(effectCount + 1);
    for (let id = 1; id <= effectCount; id++) this.effects[id] = read();
    this.missiles = new Array(missileCount + 1);
    for (let id = 1; id <= missileCount; id++) this.missiles[id] = read();
    if (p !== d.length) console.warn(`[retro76] Tibia.dat leído ${p} de ${d.length} bytes`);
  }

  item(id) { return this.items[id] || null; }

  // ImageData RGBA 32x32 de un sprite (null si está vacío).
  spritePixels(id) {
    if (!id || id > this.sprCount) return null;
    const off = this.sprDv.getUint32(6 + (id - 1) * 4, true);
    if (!off) return null;
    const size = this.sprDv.getUint16(off + 3, true);
    let p = off + 5;
    const end = p + size;
    const img = new ImageData(32, 32);
    const px = img.data;
    let i = 0;
    while (p < end && i < 1024) {
      i += this.sprDv.getUint16(p, true);
      const colored = this.sprDv.getUint16(p + 2, true);
      p += 4;
      for (let k = 0; k < colored && i < 1024; k++, i++) {
        const o = i * 4;
        px[o] = this.spr[p]; px[o + 1] = this.spr[p + 1]; px[o + 2] = this.spr[p + 2]; px[o + 3] = 255;
        p += 3;
      }
    }
    return img;
  }

  // Canvas 32x32 cacheado (o null).
  sprite(id) {
    let c = this.spriteCache.get(id);
    if (c !== undefined) return c;
    const img = this.spritePixels(id);
    if (!img) { this.spriteCache.set(id, null); return null; }
    c = document.createElement("canvas");
    c.width = 32; c.height = 32;
    c.getContext("2d").putImageData(img, 0, 0);
    this.spriteCache.set(id, c);
    return c;
  }

  // Dibuja un tipo con su esquina inferior derecha en el cuadro (x, y) (píxeles del cuadro de 32).
  draw(ctx, t, x, y, xp, yp, zp, anim, layer = 0) {
    const w = t.width, h = t.height;
    const a = anim % t.anim;
    const base = ((((a * t.patZ + (zp % t.patZ)) * t.patY + (yp % t.patY)) * t.patX + (xp % t.patX)) * t.layers + layer);
    for (let hy = 0; hy < h; hy++) {
      for (let wx = 0; wx < w; wx++) {
        const sid = t.sprites[(base * h + hy) * w + wx];
        const c = sid && this.sprite(sid);
        if (c) ctx.drawImage(c, x - wx * 32, y - hy * 32);
      }
    }
  }

  // Cuadro de outfit coloreado (capa plantilla en outfits de 2 capas). Canvas de w*32 x h*32.
  outfitFrame(lookType, dir, anim, colors) {
    const t = this.outfits[lookType];
    if (!t) return null;
    const a = anim % t.anim;
    const key = `${lookType}:${dir}:${a}:${t.layers > 1 ? colors.join(",") : ""}`;
    let c = this.outfitCache.get(key);
    if (c) return c;
    const W = t.width * 32, H = t.height * 32;
    c = document.createElement("canvas");
    c.width = W; c.height = H;
    const ctx = c.getContext("2d");
    const idx = (layer, hy, wx) => {
      const base = (((a * t.patZ) * t.patY) * t.patX + (dir % t.patX)) * t.layers + layer;
      return t.sprites[(base * t.height + hy) * t.width + wx];
    };
    const out = ctx.createImageData(W, H);
    const o = out.data;
    const cols = colors.map((i) => PALETTE[i] || PALETTE[0]);
    for (let hy = 0; hy < t.height; hy++) {
      for (let wx = 0; wx < t.width; wx++) {
        const basePx = this.spritePixels(idx(0, hy, wx));
        if (!basePx) continue;
        const tmpl = t.layers > 1 ? this.spritePixels(idx(1, hy, wx)) : null;
        const ox = (t.width - 1 - wx) * 32, oy = (t.height - 1 - hy) * 32;
        for (let i = 0; i < 1024; i++) {
          const s = i * 4;
          if (!basePx.data[s + 3]) continue;
          let r = basePx.data[s], g = basePx.data[s + 1], b = basePx.data[s + 2];
          if (tmpl && tmpl.data[s + 3]) {
            const tr = tmpl.data[s], tg = tmpl.data[s + 1], tb = tmpl.data[s + 2];
            let col = null;
            if (tr && tg && !tb) col = cols[0];           // amarillo: cabeza
            else if (tr && !tg && !tb) col = cols[1];     // rojo: cuerpo
            else if (!tr && tg && !tb) col = cols[2];     // verde: piernas
            else if (!tr && !tg && tb) col = cols[3];     // azul: pies
            if (col) { r = (r * col[0]) / 255; g = (g * col[1]) / 255; b = (b * col[2]) / 255; }
          }
          const d = ((oy + (i >> 5)) * W + ox + (i & 31)) * 4;
          o[d] = r; o[d + 1] = g; o[d + 2] = b; o[d + 3] = 255;
        }
      }
    }
    ctx.putImageData(out, 0, 0);
    if (this.outfitCache.size > 3000) this.outfitCache.clear();
    this.outfitCache.set(key, c);
    return c;
  }
}

// Patrón de un ítem según cantidad (apilables) o tipo de líquido. `out` (opcional) se reusa para no crear un
// arreglo por ítem en cada cuadro al dibujar el mapa.
export function itemPattern(t, count, pos, out = [0, 0, 0]) {
  if (t.stackable && t.patX * t.patY >= 8) {
    let i;
    if (count <= 1) i = 0;
    else if (count < 5) i = count - 1;
    else if (count < 10) i = 4;
    else if (count < 25) i = 5;
    else if (count < 50) i = 6;
    else i = 7;
    out[0] = i % t.patX; out[1] = Math.floor(i / t.patX) % t.patY; out[2] = 0;
  } else if (t.fluid || t.splash) {
    const c = count || 0;
    out[0] = c % t.patX; out[1] = Math.floor(c / t.patX) % t.patY; out[2] = 0;
  } else if (pos && !t.hangable) {
    out[0] = pos.x % t.patX; out[1] = pos.y % t.patY; out[2] = pos.z % t.patZ;
  } else {
    out[0] = 0; out[1] = 0; out[2] = 0;
  }
  return out;
}

const ITEM_FRAME_MS = 500;
export function itemAnim(t, now) {
  return t.anim > 1 ? Math.floor(now / ITEM_FRAME_MS) % t.anim : 0;
}

// Dibuja un ítem suelto (inventario / contenedores) en un canvas de 32x32.
export function drawItemIcon(things, canvas, id, count) {
  const ctx = canvas.getContext("2d");
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  const t = things.item(id);
  if (!t) return;
  const [xp, yp, zp] = itemPattern(t, count, null);
  const scale = canvas.width / 32;
  ctx.save();
  ctx.imageSmoothingEnabled = false;
  ctx.scale(scale, scale);
  if (t.width > 1 || t.height > 1) {
    const s = 1 / Math.max(t.width, t.height);
    ctx.scale(s, s);
    const W = t.width * 32, H = t.height * 32;
    things.draw(ctx, t, W - 32, H - 32, xp, yp, zp, 0);
  } else {
    things.draw(ctx, t, 0, 0, xp, yp, zp, 0);
  }
  ctx.restore();
}
