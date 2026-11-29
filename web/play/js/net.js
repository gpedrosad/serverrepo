// Red del cliente web: WebSocket hacia el puente de web/server.py (/ws/game), que lo pasa tal cual al
// puerto del juego. Protocolo 7.6 sin cifrado: cada paquete es [u16 largo][datos].
// Doc: docs/CLIENTE_WEB.md

const latin1 = new TextDecoder("latin1");

export class Reader {
  constructor(bytes) {
    this.b = bytes;
    this.dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    this.p = 0;
  }
  get left() { return this.b.length - this.p; }
  need(n) { if (this.p + n > this.b.length) throw new RangeError("fin del paquete"); }
  u8() { this.need(1); return this.b[this.p++]; }
  u16() { this.need(2); const v = this.dv.getUint16(this.p, true); this.p += 2; return v; }
  peek16() { this.need(2); return this.dv.getUint16(this.p, true); }
  u32() { this.need(4); const v = this.dv.getUint32(this.p, true); this.p += 4; return v; }
  str() {
    const n = this.u16();
    this.need(n);
    const s = latin1.decode(this.b.subarray(this.p, this.p + n));
    this.p += n;
    return s;
  }
  pos() { return { x: this.u16(), y: this.u16(), z: this.u8() }; }
}

export class Writer {
  constructor() { this.a = []; }
  u8(v) { this.a.push(v & 0xff); return this; }
  u16(v) { this.a.push(v & 0xff, (v >> 8) & 0xff); return this; }
  u32(v) { this.a.push(v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff); return this; }
  str(s) {
    s = String(s);
    this.u16(s.length);
    for (let i = 0; i < s.length; i++) {
      const c = s.charCodeAt(i);
      this.a.push(c < 256 ? c : 63);   // fuera de latin-1 -> '?'
    }
    return this;
  }
  pos(p) { return this.u16(p.x).u16(p.y).u8(p.z); }
  bytes() { return Uint8Array.from(this.a); }
}

export function wsUrl(path = "/ws/game") {
  return `${location.protocol === "https:" ? "wss" : "ws"}://${location.host}${path}`;
}

// Una conexión TCP del cliente original = un WebSocket. Junta los pedazos y entrega paquetes completos.
export class Connection {
  constructor({ onPacket, onClose, url }) {
    this.onPacket = onPacket;
    this.onClose = onClose;
    this.url = url || wsUrl();
    this.buf = new Uint8Array(0);
    this.ws = null;
    this.closed = false;
  }

  open(timeoutMs = 8000) {
    return new Promise((resolve, reject) => {
      let settled = false;
      const ws = new WebSocket(this.url);
      ws.binaryType = "arraybuffer";
      this.ws = ws;
      const timer = setTimeout(() => {
        if (!settled) { settled = true; try { ws.close(); } catch (_) {} reject(new Error("timeout")); }
      }, timeoutMs);
      ws.onopen = () => { if (!settled) { settled = true; clearTimeout(timer); resolve(); } };
      ws.onerror = () => { if (!settled) { settled = true; clearTimeout(timer); reject(new Error("ws")); } };
      ws.onmessage = (ev) => this.feed(new Uint8Array(ev.data));
      ws.onclose = (ev) => {
        this.closeCode = ev.code;
        clearTimeout(timer);
        if (!settled) { settled = true; reject(new Error("closed")); }
        if (!this.closed) { this.closed = true; this.onClose && this.onClose(); }
      };
    });
  }

  feed(chunk) {
    if (this.buf.length) {
      const joined = new Uint8Array(this.buf.length + chunk.length);
      joined.set(this.buf, 0);
      joined.set(chunk, this.buf.length);
      this.buf = joined;
    } else {
      this.buf = chunk;
    }
    let off = 0;
    while (this.buf.length - off >= 2) {
      const len = this.buf[off] | (this.buf[off + 1] << 8);
      if (this.buf.length - off - 2 < len) break;
      const payload = this.buf.subarray(off + 2, off + 2 + len);
      off += 2 + len;
      try {
        this.onPacket(payload);
      } catch (e) {
        console.error("[retro76] error leyendo paquete", e);
      }
    }
    this.buf = off ? this.buf.slice(off) : this.buf;
  }

  send(writerOrBytes) {
    if (!this.ws || this.ws.readyState !== WebSocket.OPEN) return false;
    const body = writerOrBytes instanceof Writer ? writerOrBytes.bytes() : writerOrBytes;
    const out = new Uint8Array(body.length + 2);
    out[0] = body.length & 0xff;
    out[1] = (body.length >> 8) & 0xff;
    out.set(body, 2);
    this.ws.send(out);
    return true;
  }

  close() {
    this.closed = true;
    if (this.ws) try { this.ws.close(); } catch (_) {}
  }
}

const OS_WINDOWS = 2;
const VERSION = 760;

// Pide la lista de personajes. Respuesta: {motd, chars:[{name, world}], premDays} o lanza Error(mensaje).
export function requestCharList(account, password, sigs) {
  return new Promise((resolve, reject) => {
    let done = false;
    const conn = new Connection({
      onPacket: (data) => {
        const r = new Reader(data);
        const out = { motd: "", chars: [], premDays: 0 };
        let error = null;
        while (r.left > 0) {
          const op = r.u8();
          if (op === 0x0a) { error = r.str(); break; }
          else if (op === 0x14) out.motd = r.str();
          else if (op === 0x64) {
            const n = r.u8();
            for (let i = 0; i < n; i++) {
              const name = r.str();
              const world = r.str();
              r.u32(); r.u16();             // ip y puerto: el cliente web siempre entra por el puente
              out.chars.push({ name, world });
            }
            out.premDays = r.u16();
          } else break;
        }
        done = true;
        conn.close();
        if (error) reject(new Error(error)); else resolve(out);
      },
      onClose: () => { if (!done) reject(new Error("NO_ANSWER")); },
    });
    conn.open().then(() => {
      const w = new Writer();
      w.u8(0x01).u16(OS_WINDOWS).u16(VERSION).u32(sigs.dat).u32(sigs.spr).u32(sigs.pic || 0);
      w.u32(account).str(password);
      conn.send(w);
    }).catch(() => reject(new Error("NO_CONNECT")));
  });
}

// Abre la conexión de juego. onPacket recibe cada paquete; devuelve la Connection ya enviada la entrada.
export async function openGame(account, password, name, handlers) {
  const conn = new Connection(handlers);
  await conn.open();
  const w = new Writer();
  w.u8(0x0a).u16(OS_WINDOWS).u16(VERSION).u8(0).u32(account).str(name).str(password);
  conn.send(w);
  return conn;
}
