"""Lee datos del server Retro76 para la web."""
from __future__ import annotations

import hmac
import json
import os
import re
import secrets
import threading
import socket
import struct
import subprocess
import time
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from pathlib import Path
from xml.sax.saxutils import escape

from debug_log import log_ot_probe
from spells import build_spells_payload

VOCATIONS = ["Rook", "Sorcerer", "Druid", "Paladin", "Knight"]
VOC_SHORT = ["—", "S", "D", "P", "K"]
ACCOUNT_MIN = 100_000
ACCOUNT_MAX = 999_999
FEMALE_LOOK = {1: "136", 2: "137", 3: "139", 4: "133"}
MALE_LOOK = {1: "130", 2: "130", 3: "131", 4: "131"}
SKILL_NAMES = {
    0: "Fist",
    2: "Sword",
    4: "Distance",
    5: "Shield",
    6: "Fishing",
}
VOC_TEMPLATES = frozenset({"0", "1", "2", "3", "4"})
HIDDEN_RANK_PLAYERS = frozenset({"yurez", "yurez the next", "gm kaiser", "test sorc", "test knight"})


# Personajes de cuentas que tienen un GM/CM (access > 0): son de prueba del staff (p. ej. "Master Sorcerer" lvl 1952
# en la cuenta de GM Retro) y no salen en rankings, online ni perfiles. Se recalcula cada minuto.
_STAFF_CACHE: dict = {"at": 0.0, "dir": None, "names": frozenset()}


def refresh_staff_names(players_dir: Path) -> frozenset:
    import time
    now = time.time()
    if _STAFF_CACHE["dir"] == str(players_dir) and now - _STAFF_CACHE["at"] < 60:
        return _STAFF_CACHE["names"]
    accounts: set[str] = set()
    owners: dict[str, list[str]] = {}
    if players_dir.is_dir():
        for path in players_dir.glob("*.xml"):
            if path.stem in VOC_TEMPLATES:
                continue
            try:
                root = ET.parse(path).getroot()
            except ET.ParseError:
                continue
            acc = root.get("account", "")
            owners.setdefault(acc, []).append((root.get("name") or path.stem).strip().lower())
            try:
                if int(root.get("access", "0") or 0) > 0 and acc:
                    accounts.add(acc)
            except ValueError:
                pass
    names = frozenset(n for acc in accounts for n in owners.get(acc, []))
    _STAFF_CACHE.update(at=now, dir=str(players_dir), names=names)
    return names


def is_public_rank_player(name: str) -> bool:
    key = name.strip().lower()
    return key not in HIDDEN_RANK_PLAYERS and key not in _STAFF_CACHE["names"]


def player_save_path(players_dir: Path, name: str) -> Path:
    return players_dir / f"{name.strip().lower()}.xml"


def player_name_taken(players_dir: Path, name: str) -> bool:
    key = name.strip().lower()
    if not players_dir.is_dir():
        return False
    for path in players_dir.glob("*.xml"):
        if path.stem in VOC_TEMPLATES:
            continue
        if path.stem.lower() == key:
            return True
    return False


def read_server_ip(config_path: Path) -> str:
    if not config_path.is_file():
        return "127.0.0.1"
    for line in config_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = re.match(r'^\s*ip\s*=\s*"([^"]+)"', line)
        if m and m.group(1) != "auto":
            return m.group(1)
    return "127.0.0.1"


def fmt_num(n: int) -> str:
    return f"{n:,}".replace(",", ".")


def rel_time(ts: int) -> str:
    if ts <= 0:
        return "—"
    diff = int(time.time()) - ts
    if diff < 60:
        return "ahora"
    if diff < 3600:
        return f"hace {diff // 60}m"
    if diff < 86400:
        return f"hace {diff // 3600}h"
    if diff < 604800:
        return f"hace {diff // 86400}d"
    return datetime.fromtimestamp(ts).strftime("%d/%m/%y")


def fmt_uptime(seconds: int) -> str:
    if seconds < 60:
        return f"{seconds}s"
    h, rem = divmod(seconds, 3600)
    m, s = divmod(rem, 60)
    if h:
        return f"{h}h {m}m"
    return f"{m}m {s}s"


# Nombres que se hacen pasar por el staff. Las palabras largas se buscan dentro del nombre ("Superadmin");
# las cortas solo como palabra entera ("God" sí, "Godzilla" no).
RESERVED_INSIDE = ("admin", "gamemaster", "moderator", "cipsoft", "soporte", "support")
RESERVED_WORDS = ("god", "staff", "tutor", "owner", "mod", "server", "servidor", "dev")
_create_lock = threading.Lock()   # crear cuenta: comprobar y escribir de a uno (si no, dos pedidos a la vez se pisan)


def _reserved_name(name: str) -> bool:
    flat = name.lower().replace(" ", "")
    if flat.startswith("gm") or flat.startswith("cm"):
        return True
    if any(w in flat for w in RESERVED_INSIDE):
        return True
    return any(w in RESERVED_WORDS for w in name.lower().split())


def _validate_registration(acc: int, name: str, password: str, sex: int, voc: int) -> str | None:
    if acc != 0 and (acc < ACCOUNT_MIN or acc > ACCOUNT_MAX):   # 0 = la web elige el número
        return f"Cuenta inválida (usa {ACCOUNT_MIN}-{ACCOUNT_MAX})"
    name = name.strip()
    if not re.fullmatch(r"[a-zA-Z ]{3,20}", name):
        return "Nombre inválido (3-20 letras y espacios)"
    if name.lower().startswith("gm"):
        return "El nombre no puede empezar por GM"
    if _reserved_name(name):
        return "Ese nombre está reservado"
    if not re.fullmatch(r"[a-zA-Z0-9]{3,20}", password):
        return "Contraseña inválida (3-20 alfanuméricos)"
    if sex not in (0, 1):
        return "Sexo inválido"
    if voc not in (1, 2, 3, 4):
        return "Vocación inválida"
    return None


def create_account(
    accounts_dir: Path,
    players_dir: Path,
    acc: int,
    name: str,
    password: str,
    sex: int,
    voc: int,
) -> dict:
    err = _validate_registration(acc, name, password, sex, voc)
    if err:
        return {"ok": False, "message": err}

    name = name.strip()
    acc_path = accounts_dir / f"{acc}.xml"
    player_path = player_save_path(players_dir, name)
    template_path = players_dir / f"{voc}.xml"

    with _create_lock:
        if acc == 0:
            acc = _free_account_number(accounts_dir)
            if not acc:
                return {"ok": False, "message": "No se pudo guardar la cuenta en el servidor"}
            acc_path = accounts_dir / f"{acc}.xml"
        return _create_account_locked(acc_path, player_path, template_path, players_dir, accounts_dir,
                                      acc, name, password, sex, voc)


def generate_password(length: int = 10) -> str:
    """Contraseña al azar para las cuentas de "jugar sin cuenta" (cliente web): letras y números, sin 0/O/1/l/I."""
    alphabet = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789"
    return "".join(secrets.choice(alphabet) for _ in range(length))


def change_password(accounts_dir: Path, acc: int, old: str, new: str) -> dict:
    """Cambia la contraseña de una cuenta si `old` es la actual. El OT lee accounts/<n>.xml en cada entrada."""
    if not re.fullmatch(r"[a-zA-Z0-9]{3,20}", new or ""):
        return {"ok": False, "message": "Contraseña inválida (3-20 letras y números)"}
    if acc < ACCOUNT_MIN or acc > ACCOUNT_MAX:
        return {"ok": False, "message": "Cuenta o contraseña incorrecta"}
    path = accounts_dir / f"{acc}.xml"
    with _create_lock:
        try:
            tree = ET.parse(path)
        except (OSError, ET.ParseError):
            return {"ok": False, "message": "Cuenta o contraseña incorrecta"}
        root = tree.getroot()
        if not hmac.compare_digest(root.get("pass", "").encode(), (old or "").encode()):
            return {"ok": False, "message": "Cuenta o contraseña incorrecta"}
        root.set("pass", new)
        tmp = path.with_suffix(".xml.tmp")
        try:
            tree.write(tmp, encoding="utf-8", xml_declaration=True)
            os.replace(tmp, path)
        except OSError:
            return {"ok": False, "message": "No se pudo guardar"}
    return {"ok": True}


def _free_account_number(accounts_dir: Path) -> int:
    """Número de cuenta libre al azar (6 dígitos). Llamar con _create_lock tomado."""
    for _ in range(200):
        acc = ACCOUNT_MIN + secrets.randbelow(ACCOUNT_MAX - ACCOUNT_MIN + 1)
        if not (accounts_dir / f"{acc}.xml").exists():
            return acc
    return 0


def _create_account_locked(acc_path, player_path, template_path, players_dir, accounts_dir,
                           acc, name, password, sex, voc) -> dict:
    if acc_path.exists():
        return {"ok": False, "message": "Ese número de cuenta ya existe"}
    if player_name_taken(players_dir, name):
        return {"ok": False, "message": "Ese nombre ya está en uso"}
    if not template_path.is_file():
        return {"ok": False, "message": "Vocación no disponible"}

    try:
        account_xml = (
            '<?xml version="1.0"?>\n'
            f'<account pass="{escape(password)}" type="0" premDays="0">\n'
            f'\t<characters>\n\t\t<character name="{escape(name)}" />\n'
            f"\t</characters>\n</account>\n"
        )
        tree = ET.parse(template_path)
        root = tree.getroot()
        root.set("name", name)
        root.set("account", str(acc))
        root.set("sex", str(sex))
        look = root.find("look")
        if look is not None:
            look.set("type", MALE_LOOK[voc] if sex == 1 else FEMALE_LOOK[voc])

        accounts_dir.mkdir(parents=True, exist_ok=True)
        players_dir.mkdir(parents=True, exist_ok=True)
        with open(acc_path, "x", encoding="utf-8") as fh:   # "x": falla si ya existe, nunca pisa una cuenta
            fh.write(account_xml)
        tree.write(player_path, encoding="utf-8", xml_declaration=True)
    except FileExistsError:
        return {"ok": False, "message": "Ese número de cuenta ya existe"}
    except OSError:
        return {"ok": False, "message": "No se pudo guardar la cuenta en el servidor"}

    return {
        "ok": True,
        "account": acc,
        "message": f"Cuenta {acc} creada. Ingresa con ese número y tu contraseña en el cliente.",
    }


def read_max_players(config_path: Path) -> int:
    if not config_path.is_file():
        return 28
    for line in config_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = re.match(r'^\s*maxplayers\s*=\s*"?(\d+)"?', line)
        if m:
            return int(m.group(1))
    return 28


def _docker_inspect(field: str, container: str) -> str | None:
    try:
        result = subprocess.run(
            ["docker", "inspect", "-f", field, container],
            capture_output=True,
            text=True,
            timeout=3,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired):
        return None
    if result.returncode != 0:
        return None
    return result.stdout.strip()


def docker_container_running(container: str) -> bool | None:
    value = _docker_inspect("{{.State.Running}}", container)
    if value is None:
        return None
    return value == "true"


def docker_container_uptime_seconds(container: str) -> int:
    raw = _docker_inspect("{{.State.StartedAt}}", container)
    if not raw:
        return 0
    try:
        if raw.endswith("Z"):
            raw = raw[:-1] + "+00:00"
        # Docker emite fracciones con nanosegundos (9 dígitos); fromisoformat
        # solo acepta microsegundos (6). Truncar o el uptime queda en 0s.
        if "." in raw:
            head, frac_and_tz = raw.split(".", 1)
            digits = []
            tz = ""
            for i, ch in enumerate(frac_and_tz):
                if ch.isdigit():
                    digits.append(ch)
                else:
                    tz = frac_and_tz[i:]
                    break
            raw = f"{head}.{''.join(digits[:6])}{tz}"
        started = datetime.fromisoformat(raw)
        if started.tzinfo is None:
            started = started.replace(tzinfo=timezone.utc)
        return max(0, int((datetime.now(timezone.utc) - started).total_seconds()))
    except ValueError:
        return 0


def server_status_from_files(
    online_file: Path,
    config_file: Path,
    peak_file: Path,
) -> dict:
    """Estado del OT sin abrir el puerto 7171 (online.xml + docker en prod)."""
    all_online = load_online(online_file)
    refresh_staff_names(online_file.parent / "players")
    public_online = [p for p in all_online if is_public_rank_player(p.get("name", ""))]
    players_online = len(public_online)

    docker_name = os.environ.get("OT_DOCKER_NAME", "yurots")
    mode = os.environ.get("OT_STATUS_SOURCE", "auto").lower()

    server_online = False
    uptime_seconds = 0
    source = "file"

    if mode == "file":
        server_online = online_file.is_file()
    elif mode == "docker":
        running = docker_container_running(docker_name)
        server_online = running is True
        source = "docker"
        if server_online:
            uptime_seconds = docker_container_uptime_seconds(docker_name)
    else:
        running = docker_container_running(docker_name)
        if running is not None:
            server_online = running
            source = "docker"
            if running:
                uptime_seconds = docker_container_uptime_seconds(docker_name)
        else:
            # Sin acceso a docker (la web corre en su propio contenedor en el VPS): el protocolo de estado del juego
            # da si está arriba y el uptime real. Sin esto la web mostraba "Uptime 0s".
            probe = fetch_server_status(os.environ.get("OT_HOST", "127.0.0.1"), int(os.environ.get("OT_PORT", "7171")),
                                        timeout=1.5, quiet=True)
            if probe.get("online"):
                server_online, uptime_seconds, source = True, int(probe.get("uptime_seconds", 0)), "status"
            else:
                server_online = players_online > 0 or online_file.is_file()
                source = "file"

    return {
        "online": server_online,
        "players_online": players_online,
        "players_max": read_max_players(config_file),
        "players_peak": load_players_peak(peak_file),
        "uptime_seconds": uptime_seconds,
        "servername": "Retro76",
        "version": "",
        "source": source,
    }


def fetch_server_status(host: str, port: int, timeout: float = 2.0, *, quiet: bool = False) -> dict:
    """Sonda protocolo info en 7171. Solo para scripts/diagnóstico — la web no lo usa."""
    out = {
        "online": False,
        "players_online": 0,
        "players_max": 28,
        "players_peak": 0,
        "uptime_seconds": 0,
        "servername": "Retro76",
        "version": "",
    }
    t0 = time.monotonic()
    err = ""
    try:
        payload = struct.pack("<H", 0xFFFF) + b"info"
        packet = struct.pack("<H", len(payload)) + payload
        with socket.create_connection((host, port), timeout) as sock:
            sock.settimeout(timeout)
            sock.sendall(packet)
            data = b""
            while True:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                data += chunk
        root = ET.fromstring(data.decode("utf-8", errors="replace"))
        out["online"] = True
        si = root.find("serverinfo")
        if si is not None:
            out["uptime_seconds"] = int(si.get("uptime", "0"))
            out["servername"] = si.get("servername", "Retro76")
            out["version"] = si.get("version", "")
            out["players_max"] = int(root.find("players").get("max", "28") if root.find("players") is not None else "28")
        pl = root.find("players")
        if pl is not None:
            out["players_online"] = int(pl.get("online", "0"))
            out["players_peak"] = int(pl.get("peak", "0"))
            out["players_max"] = int(pl.get("max", str(out["players_max"])))
    except OSError as exc:
        err = f"{type(exc).__name__}: {exc}"
    except ET.ParseError as exc:
        err = f"ParseError: {exc}"
        out["online"] = False
    finally:
        elapsed_ms = (time.monotonic() - t0) * 1000
        if not quiet:
            if out["online"]:
                log_ot_probe(
                    host,
                    port,
                    ok=True,
                    elapsed_ms=elapsed_ms,
                    players_online=out["players_online"],
                )
            else:
                log_ot_probe(host, port, ok=False, elapsed_ms=elapsed_ms, error=err)
    return out

def parse_player(path: Path) -> dict | None:
    try:
        root = ET.parse(path).getroot()
    except ET.ParseError:
        return None
    if root.tag != "player":
        return None

    access = int(root.get("access", "0"))
    lastlogin = int(root.get("lastlogin", "0"))
    banned = int(root.get("banned", "0"))
    if access > 0 or lastlogin <= 0 or banned != 0:
        return None

    voc = int(root.get("voc", "0"))
    skills: dict[int, int] = {}
    skills_el = root.find("skills")
    if skills_el is not None:
        for sk in skills_el.findall("skill"):
            skills[int(sk.get("skillid", "0"))] = int(sk.get("level", "0"))

    skull_el = root.find("skull")
    frags = int(skull_el.get("kills", "0")) if skull_el is not None else 0
    skull = int(skull_el.get("type", "0")) if skull_el is not None else 0

    guild_el = root.find("guild")
    guild = guild_el.get("name", "") if guild_el is not None else ""

    deaths = []
    deaths_el = root.find("deaths")
    if deaths_el is not None:
        for d in deaths_el.findall("death"):
            t = int(d.get("time", "0"))
            if t > 0:
                deaths.append(
                    {
                        "victim": root.get("name", "?"),
                        "killer": d.get("name", "?"),
                        "level": int(d.get("level", "0")),
                        "time": t,
                    }
                )

    now = int(time.time())
    active = lastlogin > 0 and (now - lastlogin) < 300

    return {
        "name": root.get("name", "?"),
        "level": int(root.get("level", "1")),
        "exp": int(root.get("exp", "0")),
        "voc": voc,
        "vocation": VOCATIONS[voc] if 0 <= voc < len(VOCATIONS) else "?",
        "vocation_short": VOC_SHORT[voc] if 0 <= voc < len(VOC_SHORT) else "?",
        "maglevel": int(root.get("maglevel", "0")),
        "guild": guild,
        "frags": frags,
        "skull": skull,
        "lastlogin": lastlogin,
        "lastlogin_rel": rel_time(lastlogin),
        "active": active,
        "skills": skills,
        "deaths": deaths,
    }


def load_otinfo(otinfo_file: Path) -> list[dict]:
    if not otinfo_file.is_file():
        return []
    sections: list[dict] = []
    current_title = "Info"
    lines: list[str] = []
    for raw in otinfo_file.read_text(encoding="utf-8").splitlines():
        line = raw.rstrip()
        if not line.strip():
            if lines:
                sections.append({"title": current_title, "lines": lines})
                lines = []
            continue
        if line.isupper() and not line.startswith(" "):
            if lines:
                sections.append({"title": current_title, "lines": lines})
                lines = []
            current_title = line.strip()
        else:
            lines.append(line.strip())
    if lines:
        sections.append({"title": current_title, "lines": lines})
    return sections


def load_online(online_file: Path) -> list[dict]:
    if not online_file.is_file():
        return []
    try:
        root = ET.parse(online_file).getroot()
    except ET.ParseError:
        return []
    out = []
    for p in root.findall("player"):
        voc = int(p.get("voc", "0"))
        out.append(
            {
                "name": p.get("name", "?"),
                "level": int(p.get("level", "1")),
                "voc": voc,
                "vocation": VOCATIONS[voc] if 0 <= voc < len(VOCATIONS) else "?",
                "vocation_short": VOC_SHORT[voc] if 0 <= voc < len(VOC_SHORT) else "?",
                "exp": int(p.get("exp", "0")),
                "exp_fmt": fmt_num(int(p.get("exp", "0"))),
            }
        )
    out.sort(key=lambda x: (-x["level"], x["name"].lower()))
    return out


def load_daily_state(state_file: Path) -> dict:
    if state_file.is_file():
        try:
            return json.loads(state_file.read_text(encoding="utf-8"))
        except (json.JSONDecodeError, OSError):
            pass
    return {}


def save_daily_state(state_file: Path, state: dict) -> None:
    state_file.parent.mkdir(parents=True, exist_ok=True)
    state_file.write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")


def load_players_peak(peak_file: Path) -> int:
    if not peak_file.is_file():
        return 0
    try:
        data = json.loads(peak_file.read_text(encoding="utf-8"))
        return max(0, int(data.get("players_peak", 0)))
    except (json.JSONDecodeError, OSError, TypeError, ValueError):
        return 0


def update_players_peak(peak_file: Path, *candidates: int) -> int:
    stored = load_players_peak(peak_file)
    new_peak = stored
    for value in candidates:
        try:
            new_peak = max(new_peak, int(value))
        except (TypeError, ValueError):
            continue
    if new_peak > stored:
        peak_file.parent.mkdir(parents=True, exist_ok=True)
        tmp = peak_file.with_suffix(".json.tmp")
        tmp.write_text(
            json.dumps({"players_peak": new_peak}, ensure_ascii=False, indent=2),
            encoding="utf-8",
        )
        tmp.replace(peak_file)
    return new_peak


def daily_rankings(players: list[dict], state_file: Path) -> tuple[list[dict], list[dict]]:
    today = datetime.now().strftime("%Y%m%d")
    state = load_daily_state(state_file)

    if state.get("date") != today:
        state = {
            "date": today,
            "exp_baseline": {p["name"]: p["exp"] for p in players},
            "frags_baseline": {p["name"]: p["frags"] for p in players},
        }

    exp_base: dict = state.setdefault("exp_baseline", {})
    frags_base: dict = state.setdefault("frags_baseline", {})

    for p in players:
        name = p["name"]
        if name not in exp_base:
            exp_base[name] = p["exp"]
        if name not in frags_base:
            frags_base[name] = p["frags"]

    power: list[dict] = []
    frags_today: list[dict] = []
    for p in players:
        gain = max(0, p["exp"] - int(exp_base.get(p["name"], p["exp"])))
        frag_gain = max(0, p["frags"] - int(frags_base.get(p["name"], p["frags"])))
        if gain > 0:
            row = {
                "name": p["name"],
                "level": p["level"],
                "vocation_short": p["vocation_short"],
                "gain": gain,
                "gain_fmt": fmt_num(gain),
            }
            power.append(row)
        if frag_gain > 0:
            frags_today.append(
                {
                    "name": p["name"],
                    "level": p["level"],
                    "vocation_short": p["vocation_short"],
                    "frags": frag_gain,
                }
            )

    power.sort(key=lambda x: (-x["gain"], -x["level"], x["name"].lower()))
    frags_today.sort(key=lambda x: (-x["frags"], -x["level"], x["name"].lower()))

    state["date"] = today
    save_daily_state(state_file, state)
    return power, frags_today


def top_fraggers(players: list[dict]) -> list[dict]:
    rows = [
        {
            "name": p["name"],
            "level": p["level"],
            "vocation_short": p["vocation_short"],
            "frags": p["frags"],
            "skull": p["skull"],
        }
        for p in players
        if p["frags"] > 0
    ]
    rows.sort(key=lambda x: (-x["frags"], -x["level"], x["name"].lower()))
    return rows


# Misma fórmula que Creature::getExpForLv + diepercent[1]=7 + pvpunderdogexp_percent=80.
# Hasta `lowlevel` (30) se pierde `lowleveldiepercent` (2): Player::getLostExperience.
_DIE_PERCENT_EXP = 7
_LOWLEVEL = 30
_LOWLEVEL_DIE_PERCENT_EXP = 2
_NEWBIE_PROTECTION_LEVEL = 15   # hasta acá no pierde nada (NEWBIE_PROTECTION.md)
_PVP_KILL_EXP_PERCENT = 80


def exp_for_level(level: int) -> int:
    lv = max(1, int(level))
    return int((50 * lv * lv * lv) / 3 - 100 * lv * lv + (850 * lv) / 3 - 200)


def estimate_pvp_kill_exp(victim_level: int) -> int:
    """Exp aprox. que gana el killer (víctima en el piso de su level)."""
    if int(victim_level) <= _NEWBIE_PROTECTION_LEVEL:
        return 0
    percent = _LOWLEVEL_DIE_PERCENT_EXP if int(victim_level) <= _LOWLEVEL else _DIE_PERCENT_EXP
    lost = exp_for_level(victim_level) * percent // 100
    return lost * _PVP_KILL_EXP_PERCENT // 100


def top_player_killers(players: list[dict], deaths: list[dict]) -> list[dict]:
    """Ranking PvP desde registro de muertes: kills + exp estimada por matar."""
    by_name = {p["name"].lower(): p for p in players}
    kills: dict[str, int] = {}
    exp_gain: dict[str, int] = {}
    for d in deaths:
        killer = (d.get("killer") or "").strip()
        if not killer:
            continue
        key = killer.lower()
        if key not in by_name:
            continue
        kills[key] = kills.get(key, 0) + 1
        exp_gain[key] = exp_gain.get(key, 0) + estimate_pvp_kill_exp(int(d.get("level") or 0))
    rows = []
    for key, n in kills.items():
        p = by_name[key]
        gain = exp_gain.get(key, 0)
        rows.append(
            {
                "name": p["name"],
                "level": p["level"],
                "vocation_short": p["vocation_short"],
                "kills": n,
                "exp": gain,
                "exp_fmt": fmt_num(gain),
            }
        )
    rows.sort(key=lambda x: (-x["kills"], -x["level"], x["name"].lower()))
    return rows


def top_pk_exp(killers: list[dict]) -> list[dict]:
    rows = [r for r in killers if r.get("exp", 0) > 0]
    rows.sort(key=lambda x: (-x["exp"], -x["kills"], -x["level"], x["name"].lower()))
    return rows


def get_character_profile(players_dir: Path, name: str) -> dict | None:
    """Perfil público: nombre, level, ML y muertes del personaje."""
    raw = (name or "").strip()
    refresh_staff_names(players_dir)
    if not raw or not is_public_rank_player(raw):
        return None
    path = player_save_path(players_dir, raw)
    if not path.is_file():
        key = raw.lower()
        if players_dir.is_dir():
            for candidate in players_dir.glob("*.xml"):
                if candidate.stem.lower() == key:
                    path = candidate
                    break
        if not path.is_file():
            return None
    parsed = parse_player(path)
    if not parsed:
        return None
    if parsed["name"].lower() != raw.lower():
        return None
    deaths = sorted(parsed.get("deaths") or [], key=lambda d: -d["time"])

    def killer_is_player(killer: str) -> bool:
        key = (killer or "").strip()
        if not key or not is_public_rank_player(key):
            return False
        return player_save_path(players_dir, key).is_file()

    return {
        "name": parsed["name"],
        "level": parsed["level"],
        "maglevel": parsed["maglevel"],
        "vocation": parsed["vocation"],
        "vocation_short": parsed["vocation_short"],
        "exp": parsed["exp"],
        "exp_fmt": fmt_num(parsed["exp"]),
        "frags": parsed["frags"],
        "guild": parsed.get("guild") or "",
        "lastlogin_rel": parsed["lastlogin_rel"],
        "deaths": [
            {
                "killer": d["killer"],
                "killer_is_player": killer_is_player(d["killer"]),
                "level": d["level"],
                "time": d["time"],
                "time_rel": rel_time(d["time"]),
            }
            for d in deaths
        ],
    }


def build_payload(
    players_dir: Path,
    otinfo_file: Path,
    online_file: Path,
    state_file: Path,
    ot_host: str,
    ot_port: int,
    server_ip: str = "127.0.0.1",
    peak_state_file: Path | None = None,
    config_file: Path | None = None,
    spells_file: Path | None = None,
) -> dict:
    if peak_state_file is None:
        peak_state_file = state_file.parent / "peak.json"
    if config_file is None:
        config_file = online_file.parent.parent / "config.lua"
    if spells_file is None:
        spells_file = config_file.parent / "data/spells/spells.xml"
    players: list[dict] = []
    all_deaths: list[dict] = []
    refresh_staff_names(players_dir)

    if players_dir.is_dir():
        for path in players_dir.glob("*.xml"):
            p = parse_player(path)
            if not p:
                continue
            pub = {k: v for k, v in p.items() if k not in ("skills", "deaths")}
            pub["exp_fmt"] = fmt_num(p["exp"])
            pub["club"] = p["skills"].get(1, 0)
            pub["sword"] = p["skills"].get(2, p["skills"].get(0, 0))
            pub["axe"] = p["skills"].get(3, 0)
            pub["distance"] = p["skills"].get(4, 0)
            players.append(pub)
            all_deaths.extend(p["deaths"])

    players.sort(key=lambda p: (-p["level"], -p["exp"], p["name"].lower()))
    public_players = [p for p in players if is_public_rank_player(p["name"])]

    by_ml = sorted(public_players, key=lambda p: (-p["maglevel"], -p["level"], p["name"].lower()))
    by_club = sorted(public_players, key=lambda p: (-p["club"], -p["level"], p["name"].lower()))
    by_sword = sorted(public_players, key=lambda p: (-p["sword"], -p["level"], p["name"].lower()))
    by_axe = sorted(public_players, key=lambda p: (-p["axe"], -p["level"], p["name"].lower()))
    by_dist = sorted(public_players, key=lambda p: (-p["distance"], -p["level"], p["name"].lower()))
    by_frags = sorted(public_players, key=lambda p: (-p["frags"], -p["level"], p["name"].lower()))

    # Las muertes de personajes de GM / cuentas del staff tampoco salen (ni en "Última muerte" de la portada).
    all_deaths = [d for d in all_deaths if is_public_rank_player(d.get("victim", ""))]
    all_deaths.sort(key=lambda d: -d["time"])
    public_names = {p["name"].strip().lower() for p in public_players}
    for i, d in enumerate(all_deaths[:20], 1):
        d["rank"] = i
        d["time_rel"] = rel_time(d["time"])
        d["killer_is_player"] = (d.get("killer") or "").strip().lower() in public_names

    status = server_status_from_files(online_file, config_file, peak_state_file)
    online = [p for p in load_online(online_file) if is_public_rank_player(p.get("name", ""))]
    status["players_online"] = len(online)
    status["uptime_fmt"] = fmt_uptime(status["uptime_seconds"])
    status["players_peak"] = update_players_peak(
        peak_state_file,
        status["players_peak"],
        status["players_online"],
        len(online),
    )
    powergamers, frags_today = daily_rankings(public_players, state_file)
    top_frags = top_fraggers(public_players)
    top_killers = top_player_killers(public_players, all_deaths)
    pk_exp = top_pk_exp(top_killers)

    return {
        "updated": datetime.now(timezone.utc).strftime("%H:%M:%S UTC"),
        "connect": {"host": server_ip, "port": ot_port},
        "server": status,
        "online": online,
        "powergamers": powergamers[:15],
        "top_fraggers": top_frags[:15],
        "top_killers": top_killers[:15],
        "top_pk_exp": pk_exp[:15],
        "frags_today": frags_today[:15],
        "players": public_players,
        "rankings": {
            "level": public_players,
            "ml": by_ml,
            "club": by_club,
            "sword": by_sword,
            "axe": by_axe,
            "distance": by_dist,
            "frags": by_frags,
        },
        "deaths": all_deaths[:20],
        "otinfo": load_otinfo(otinfo_file),
        # Versión en inglés para /en (archivo hermano OTINFO.en); vacía si no existe.
        "otinfo_en": load_otinfo(otinfo_file.with_name(otinfo_file.name + ".en")),
        # Y en portugués para /pt (OTINFO.pt).
        "otinfo_pt": load_otinfo(otinfo_file.with_name(otinfo_file.name + ".pt")),
        "vocations": VOCATIONS[1:],
        "spells": build_spells_payload(spells_file),
    }
