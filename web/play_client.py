"""Archivos del cliente web (/play/). Doc: docs/CLIENTE_WEB.md

- La página y el JS están en web/play/ (sin compilar: módulos ES).
- Los sprites son los mismos que publica el updater del cliente de PC (web/updater/files/data/things/760), así el
  cliente web queda al día solo cuando se publican ítems o looks nuevos.
- Tibia.spr (22 MB) se comprime una vez a web/state/play-cache/ (~11 MB) y el navegador lo descomprime.
"""
from __future__ import annotations

import gzip
import shutil
import threading
from pathlib import Path

from client_updater import UPDATER_FILES_DIR

WEB_DIR = Path(__file__).resolve().parent
PLAY_DIR = WEB_DIR / "play"
THINGS_DIR = UPDATER_FILES_DIR / "data" / "things" / "760"
CACHE_DIR = WEB_DIR / "state" / "play-cache"
TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".png": "image/png",
    ".svg": "image/svg+xml",
    ".json": "application/json; charset=utf-8",
}
_gz_lock = threading.Lock()


def _stamp(path: Path) -> str:
    st = path.stat()
    return f"{int(st.st_mtime)}-{st.st_size}"


def version() -> str:
    """Cambia cuando cambia cualquier archivo del cliente web (para no quedar con JS viejo en caché)."""
    newest = 0
    for p in PLAY_DIR.rglob("*"):
        if p.is_file():
            newest = max(newest, int(p.stat().st_mtime))
    return str(newest)


def index_html() -> bytes:
    return (PLAY_DIR / "index.html").read_text(encoding="utf-8").replace("__V__", version()).encode("utf-8")


def assets() -> dict:
    dat, spr = THINGS_DIR / "Tibia.dat", THINGS_DIR / "Tibia.spr"
    sv = _stamp(spr)
    return {
        "dat": f"things/Tibia.dat?v={_stamp(dat)}",
        "spr": f"things/Tibia.spr?v={sv}",
        "sprGz": f"things/Tibia.spr.gz?v={sv}",
    }


def spr_gz() -> Path:
    """Tibia.spr comprimido (se arma la primera vez que se pide, por partes: el VPS tiene 1 GB de RAM)."""
    spr = THINGS_DIR / "Tibia.spr"
    target = CACHE_DIR / f"Tibia.spr.{_stamp(spr)}.gz"
    if target.is_file():
        return target
    with _gz_lock:
        if target.is_file():
            return target
        CACHE_DIR.mkdir(parents=True, exist_ok=True)
        tmp = target.with_suffix(".tmp")
        with spr.open("rb") as src, gzip.open(tmp, "wb", compresslevel=6) as dst:
            shutil.copyfileobj(src, dst, 1024 * 1024)
        tmp.replace(target)
        for old in CACHE_DIR.glob("Tibia.spr.*.gz"):
            if old != target:
                old.unlink(missing_ok=True)
    return target


def static_file(rel: str) -> Path | None:
    """Archivo de web/play/ (o None si no existe o se sale de la carpeta)."""
    if not rel or ".." in rel.split("/"):
        return None
    path = (PLAY_DIR / rel).resolve()
    if not str(path).startswith(str(PLAY_DIR.resolve()) + "/") or not path.is_file():
        return None
    if path.suffix.lower() not in TYPES:
        return None
    return path
