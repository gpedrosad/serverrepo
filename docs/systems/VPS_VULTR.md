# Servidor en el VPS de Vultr (São Paulo)

Desde el **27 nov 2026** el servidor del juego y la web corren en un VPS de Vultr en São Paulo. La ThinkPad
queda con el juego apagado (`yurots` detenido, sin reinicio automático) y sus datos congelados como respaldo.

| Item | Valor |
|------|-------|
| Acceso | `ssh vps` (alias de `~/.ssh/config` de la Mac: usuario `gonzalo`, clave `~/.ssh/id_ed25519`). `root` entra con la misma clave |
| Máquina | Vultr Cloud Compute Regular Performance `vc2-1c-1gb`: 1 vCPU, 1 GB RAM, 2,4 GB de swap (viene así), 25 GB SSD, 1 TB/mes, US$ 5/mes. Ubuntu 24.04 x64, hora de Chile (`America/Santiago`) |
| IP / dominio | `216.128.175.142` (IPv4; IPv6 `2001:19f0:b800:2957:5400:7ff:fe19:3c1b`). **`retro76.cl`** y `www` apuntan acá (Cloudflare, registros A en **DNS only**: con la nube naranja el cliente no llega al puerto 7171) |
| Repo | `~/apps/serverrepo`, rama `main`; cliente en `~/apps/clienteretro` (solo lectura: en el VPS no hay credenciales de GitHub para pushear) |
| Juego | contenedor `yurots` de `docker-compose.prod.yml`, puerto **7171–7172**. `config.lua` tiene `ip = "216.128.175.142"` como cambio local sin commitear (igual que la ThinkPad tenía su IP) |
| Web | **https://retro76.cl**: Caddy (`/etc/caddy/Caddyfile`, certificado Let's Encrypt automático) → contenedor `retro76-web` en `127.0.0.1:8080` (`python:3.12-slim`, red del host, usuario `gonzalo`) que corre `web/server.py`. `www` y `http://` redirigen a `https://retro76.cl`, **salvo** `/api/updater.php` y `/updater/files/*`, que van por HTTP plano (el updater del cliente). El 8080 sigue abierto para los clientes que todavía apuntan a la IP |
| Firewall | `ufw`: 22, 7171–7172, 8080, 80, 443 |
| Métricas | cron de `gonzalo` cada 5 min: `scripts/ot/collect-metrics.py`; informe `scripts/ot/metrics-report.py` ([METRICAS.md](METRICAS.md)) |
| Respaldo | cron de `gonzalo` al minuto 17: `scripts/deploy/auto-backup-runtime.sh` → `~/backups/auto/`. La Mac lo trae a `~/Retro76-backups/vps-auto/` con `scripts/deploy/pull-auto-backups.sh` (launchd, 13:00 y al prender) |
| No está en el VPS | el mapa interactivo de monstruos (8077) y la web 2 (8076) siguen en la ThinkPad, solo en la red local |

## Cron

Todo en el crontab de `gonzalo` del VPS (`crontab -l`), cada línea marcada con `# retro76-...`:

| Cuándo | Qué | Log |
|--------|-----|-----|
| cada 2 min | `scripts/ot/ot-watchdog.sh`: si el juego no responde al protocolo 2 veces seguidas, guarda un diagnóstico y lo reinicia con `restart -t 45` (guarda a los conectados). Docker marca `unhealthy` pero no reinicia solo | `~/backups/logs/watchdog.log` |
| cada 5 min | `scripts/ot/collect-metrics.py`: métricas e hitos del embudo ([METRICAS.md](METRICAS.md)) | `~/backups/metrics.log` |
| minuto 17 de cada hora | `scripts/deploy/auto-backup-runtime.sh`: respaldo de jugadores, cuentas, casas y estado de la web | `~/backups/auto/backup.log` |
| domingo 04:30 | `scripts/deploy/prune-runtime.sh`: borra registros de más de 12 meses, respaldos de deploy viejos (deja 15 y los de 30 días), recorta logs de más de 5 MB e imágenes de Docker colgadas. Nunca toca jugadores | `~/backups/logs/prune.log` |

**Mantenimiento largo** (cambiar el binario a mano, pruebas con el juego apagado): `touch ~/.local/state/ot-watchdog/paused`
antes y `rm` al terminar; si no, el watchdog lo vuelve a levantar a los ~4 minutos. Los reinicios del deploy normal no
lo disparan (espera 90 s desde el arranque y necesita 2 fallos seguidos).

No se instaló el save de medianoche (`install-midnight-server-save.sh`): la ThinkPad tampoco lo tenía; el servidor
ya guarda solo cada 10 minutos.

## otservlist

**Desde el 1 dic 2026 no está en la lista** (ficha borrada para publicarla como nueva; agregar pide monedas, ver Historial). Estuvo en https://otservlist.org/ots/1667197 (cuenta de Gonzalo; editar en
`/servers/edit/1667197`): `retro76.cl:7171`, Chile (campo del formulario), 7.6, PvP, exp 5, descripción en español (1 dic 2026: navegador y celular, stages, sistemas propios, novatos, premium sin poder, En vivo). La lista no tiene campo
de web: la saca del protocolo de estado, o sea de `url` en `config.lua`, igual que `location` y el dueño
(`ownername`). **País: Chile desde el 1 dic 2026** (pedido de Gonzalo; el VPS sigue en São Paulo): `location = "Chile"`
es un cambio local del `config.lua` del VPS, como `ip` (en git sigue "Brazil"; no commitear ese archivo). Ojo con sus reglas: el "online" no puede contar personajes inactivos más de 15 min, x-logs ni más de 4
por IP (YurOTS cuenta a todos los conectados); si se llena de AFKs hay riesgo de ban de 30 a 90 días.

## Uso medido (27 nov 2026)

Con 0–1 jugadores: `yurots` 135–190 MB, `retro76-web` 21–35 MB, total de la máquina ~600 MB contando el
caché. CPU casi nula. El juego usa un solo núcleo y el binario es de 32 bits (no puede pasar de ~3–4 GB), así
que más vCPU o más RAM no lo hacen andar mejor; si algún día falta, el salto es al plan de 2 GB.

El tráfico lo pone la web, no el juego: cada publicación de sprites hace que cada cliente baje el
`Tibia.spr` entero (22 MB), y cada jugador nuevo baja el zip (22 MB Mac, 28 MB Windows).

## Deploy de cambios de datos (mapa, spawns, NPC, Lua, web)

Igual que en la ThinkPad, pero en el VPS no trabajan otras sesiones: el único cambio local es `config.lua` (la IP)
y las casas con dueño (`data/houses/*.xml`, runtime).

```bash
# 1. jugadores conectados (el reinicio los saca un momento)
python3 scripts/ot/ot-probe.py 216.128.175.142 7171

# 2. respaldo, actualizar y reiniciar (SIGTERM guarda a los conectados; -t 45 le da tiempo)
ssh vps 'set -e; cd ~/apps/serverrepo; D=server/YurOTS/ots/data; B=~/backups/pre-deploy-$(date +%Y%m%d-%H%M%S)
  mkdir -p "$B"; for f in players accounts vip online.xml queue.xml houseitems.xml houses guilds.xml private_trainers.xml scrolltexts.xml sponsors.xml; do
  [ -e "$D/$f" ] && cp -a "$D/$f" "$B/"; done; cp -a web/state "$B/web-state"
  git fetch -q origin main && git merge --ff-only origin/main && docker restart -t 45 yurots'

# 3. comprobar
ssh vps 'docker logs --since 3m yurots 2>&1 | grep -i "graceful\|Loaded in\|Running\|error"; docker ps'
python3 scripts/ot/ot-probe.py 216.128.175.142 7171
```

Si cambió `web/*.py`: `ssh vps 'docker restart retro76-web'`. `web/dist` se lee en cada pedido.

El contenedor de la web se creó así (si hay que recrearlo):

```bash
ssh vps 'cd ~/apps/serverrepo && docker rm -f retro76-web; docker run -d --name retro76-web --restart unless-stopped \
  --network host --user $(id -u):$(id -g) -e PORT=8080 -e SITE_URL=https://retro76.cl -e SERVER_IP=retro76.cl \
  -e UPDATER_FILES_URL=http://retro76.cl/updater/files -e TZ=America/Santiago -v /usr/share/zoneinfo:/usr/share/zoneinfo:ro \\
  --env-file ~/.config/retro76/stats.env -v ~/apps/serverrepo:/repo -w /repo/web python:3.12-slim python server.py'
```

`stats.env` tiene el token de la URL de métricas ([METRICAS.md](METRICAS.md#url-para-bots)); `TZ` + zoneinfo para que los días
de las métricas sean de hora de Chile. `UPDATER_FILES_URL` va fijo: detrás de Caddy, armada con el `Host`, la URL salía con `:8080`. `SERVER_IP` es solo
lo que la web muestra para conectarse; `config.lua` sigue con la IP numérica (`ip`) y `url = "https://retro76.cl"`.

Las reglas de siempre siguen: data de jugadores fuera de git, probar el locker del templo tras un mapa nuevo
([DEPOTS.md](../gameplay/DEPOTS.md)), nada de `git stash -u` / `git clean -fd` / `git reset --hard`.

## Cambios de C++

Se compila en el VPS con la imagen del servidor, en una copia aparte. Con 1 vCPU tarda ~5 minutos (`-j2`
alcanza; la RAM aguanta gracias al swap):

```bash
ssh vps 'rm -rf ~/build/deploy-src && mkdir -p ~/build/deploy-src && \
  rsync -a --exclude "*.o" --exclude yurots ~/apps/serverrepo/server/YurOTS/ots/source/ ~/build/deploy-src/ && \
  cd ~/build/deploy-src && docker run --rm --entrypoint "" -v "$PWD":/src -w /src serverrepo-yurots:latest make -j2 yurots \
  > build.log 2>&1; tail -1 build.log; grep -c "warning:" build.log'
```

Tiene que terminar con la línea del link y **0 avisos**. Para cambiar el binario: respaldar, `docker stop -t 45
yurots`, copiarlo con un contenedor (el archivo es de `root`) y `docker start yurots`:

```bash
ssh vps 'docker run --rm --entrypoint "" -v ~/apps/serverrepo/server/YurOTS:/app/YurOTS -v ~/build/deploy-src:/new \
  serverrepo-yurots:latest cp /new/yurots /app/YurOTS/ots/source/yurots'
```

Si cambia el `Dockerfile`: `ssh vps 'cd ~/apps/serverrepo && docker compose -f docker-compose.prod.yml build && docker compose -f docker-compose.prod.yml up -d'`.

## Cliente

El cliente apunta al dominio desde `clienteretro` `93f4663`: `init.lua` tiene
`updater = "http://retro76.cl/api/updater.php"` y `Servers = { ["Retro76"] = "retro76.cl:7171:760" }`. Si se cambia de
servidor, alcanza con cambiar el DNS. El updater va por HTTP plano a propósito: no está probado que el OTClientV8 3.2 siga
la redirección a HTTPS en un POST.

`publish_client.py` se sigue corriendo **en la ThinkPad** (ahí está el clone con credenciales de GitHub y el
entorno que arma el minimapa). Después de publicar, copiar lo publicado al VPS y traer el commit del cliente:

```bash
ssh thinkpad 'cd ~/apps/serverrepo && tar czf - web/updater/files web/downloads' | \
  ssh vps 'cd ~/apps/serverrepo && rm -rf web/updater/files && tar xzf - && git -C ~/apps/clienteretro pull -q'
```

El **cliente web** (`/play/`, [CLIENTE_WEB.md](../CLIENTE_WEB.md)) usa esos mismos `Tibia.dat` / `Tibia.spr` de
`web/updater/files`: queda al día con la misma copia. Su puente WebSocket (`/ws/game`) vive en `retro76-web` y se
conecta a `127.0.0.1:7171`; reiniciar `retro76-web` corta a los jugadores web (vuelven a entrar con un botón).

La web de la ThinkPad (8080) sigue prendida a propósito: un cliente viejo que todavía apunta a
`192.168.1.17` recibe de ahí el `init.lua` nuevo y queda apuntando al VPS. Se puede apagar cuando todos los
clientes hayan abierto al menos una vez.

## Pendiente

- **Cerrar el 8080** cuando todos los clientes hayan abierto una vez (ya apuntan a `retro76.cl`). Ojo: `web/server.py`
  confía en `X-Forwarded-For`, así que con el 8080 abierto alguien puede mandar una IP falsa al registro.
- **DDoS.** Sin protección. Vultr la vende aparte.
- Las rutas de la wiki apuntan al mapa interactivo de la ThinkPad (`192.168.1.17:8077`, "red local").

## Mudanza (27 nov 2026)

1. VPS: Docker, `ufw`, usuario `gonzalo`, clones de `serverrepo` y `clienteretro`, imagen construida y binario
   compilado desde `main` `65e8c08d` (0 avisos; mismo C++ que el binario de la ThinkPad, que ya incluía
   "usar de lejos").
2. ThinkPad: respaldo en `~/backups/pre-vps-20261127-164702`, `docker stop -t 45 yurots` (graceful shutdown
   complete) y `docker update --restart=no yurots`.
3. Copia a `~/apps/serverrepo` del VPS: `players`, `accounts`, `vip`, `houses`, `houseitems.xml`, `online.xml`,
   `queue.xml`, `guilds.xml`, `data/logs`, `web/state`, `web/.items-admin-token`, `web/downloads`,
   `web/updater/files` (1 cuenta, 8 personajes, 1 casa con dueño).
4. Juego y web arriba en el VPS (probe OK, 67 ms desde la Mac); cliente publicado con la IP nueva.
5. Dominio: en Cloudflare `retro76.cl` y `www` pasaron de `64.176.20.238` (el VPS viejo) a `216.128.175.142` en DNS only;
   Caddy sacó los certificados; cliente publicado con `retro76.cl` (`93f4663`).

## Historial

| Fecha | Qué |
|-------|-----|
| 2026-11-27 | Mudanza de la ThinkPad al VPS (ver arriba). `main` `65e8c08d`, binario compilado ahí (0 avisos). |
| 2026-11-27 | Dominio `retro76.cl` (Cloudflare DNS only) + Caddy con HTTPS; cliente apuntando al dominio (`clienteretro` `93f4663`). |
| 2026-11-27 | `config.lua`: `url = "https://retro76.cl"`, `location = "Brazil"`; ficha en otservlist (`/ots/1667197`). |
| 2026-12-01 | otservlist muestra **Chile**: `location = "Chile"` en el `config.lua` del VPS (cambio local, respaldo del archivo en `~/backups/config.lua.*`), `docker restart -t 45 yurots` (graceful shutdown complete, `Loaded in 1.76 s`); el pedido de estado responde `location="Chile"`. El VPS no se mudó. Respaldo `~/backups/pre-deploy-20261201-190257-location-chile`. |
| 2026-12-01 | Ficha de otservlist editada: país Chile en el formulario y descripción nueva en español (ya no dice "Host no Brasil"). |
| 2026-12-01 | **Ficha de otservlist borrada** (`/ots/1667197`, pedido de Gonzalo para volver a publicarla como nueva). Al agregarla de nuevo otservlist respondió que las cuentas con **0 monedas** no pueden agregar servidores: Retro76 quedó **fuera de la lista** hasta comprar monedas (Buy coins) o pedirle a otservlist que la restaure. Antes de borrar una ficha, mirar `/servers/add_step_2`. |
| 2026-11-27 | Web: personajes de cuentas con GM fuera de rankings/online/perfiles/muertes; premium en USD con pago por WhatsApp; detección de idioma; sin menciones a Chile; pulido visual (ui-taste); uptime real desde el protocolo de estado. |
| 2026-11-27 | Métricas: `collect-metrics.py` cada 5 min, métricas de la web, embudo con IP, informe `metrics-report.py` y URL privada `/stats/<token>` ([METRICAS.md](METRICAS.md)). |
| 2026-11-27 | Personajes nuevos nacen en nivel 8 (plantillas `players/1-4.xml`). |
| 2026-11-27 | Descargas por partes (antes enteras en RAM), métricas de la web a disco cada 30 s, cron de watchdog (2 min) y limpieza semanal. |
| 2026-11-27 | Novatos (`86258e40`): hasta nivel 30 pegan más rápido a monstruos (no trainers) y hasta el 15 no pierden nada al morir, con avisos ([NEWBIE_PROTECTION.md](../gameplay/NEWBIE_PROTECTION.md)). Salió en el deploy de `24a3e4ed` junto con la ayuda de niveles bajos. |
| 2026-11-27 | **Ayuda para nuevos** ([NIVELES_BAJOS.md](../gameplay/NIVELES_BAJOS.md), [NEWBIE_PROTECTION.md](../gameplay/NEWBIE_PROTECTION.md)), `main` `24a3e4ed`: exp +60 % en el 8 que baja nivel a nivel hasta el 20; hasta el 30 -2 % de exp al morir, monstruos pegan menos, más regen (sin comer hasta el 15), menos fallos, doble power/mega hit; training de bienvenida (22 h, una vez); primeros skills x4 (normal en skill 40 / ML 30); protección de novato y ataque más rápido de la otra sesión. Binario compilado desde cero en `~/build/deploy-src` (0 avisos), cambiado con `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.1 s`, probe OK con el jugador reconectado; `retro76-web` reiniciado. Respaldo `~/backups/pre-deploy-20261127-213739-niveles-bajos-2`. |
| 2026-11-27 | **Primeros pasos** ([PRIMEROS_PASOS.md](PRIMEROS_PASOS.md)), `main` `fee14a1e`: el servidor escribe `data/logs/play-AAAA-MM.jsonl` (resumen de cada sesión, posición cada 2 min hasta nivel 40, niveles y muertes) y `scripts/ot/first-steps-report.py` arma embudo, primeros pasos, dónde se va la gente y el modelo de retención. Binario desde cero (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.16 s`, probe OK; primera línea `pos` a los 2 min. Respaldo `~/backups/pre-deploy-20261127-215401-primeros-pasos`. |
| 2026-11-27 | **Portada y descarga** (`bbaabaa5`, [18-web-astro.md](../features/18-web-astro.md#menú-y-portada-nov-2026)): presentación con imagen real del juego y descarga según el sistema; `/cliente` con pasos de instalación y descarga automática. Loot x1 en la info (era x3, el `config.lua` tiene `lootmul = 1`). `retro76-web` reiniciado, páginas 200 en es/en/pt. Los LEEME de los zips decían "192.168.1.17, ThinkPad": cambiados en `clienteretro` `ab0a3ba` y reemplazados dentro de los zips publicados (mismos archivos y permisos; respaldo `~/backups/zips-20261127-222144`). |
| 2026-11-27 | **Web lo más simple posible** (`6a2b66c1`, [18-web-astro.md](../features/18-web-astro.md#menú-y-portada-nov-2026)): un botón "Jugar gratis", portada mínima, cuenta sin número ni contraseña repetida (el número lo asigna `web/data.py`), descarga solo del sistema del visitante. `retro76-web` reiniciado; páginas 200 en es/en/pt, el registro sigue frenando envíos de bots y `create_account` con número automático probado sobre carpetas temporales. Respaldo `~/backups/pre-deploy-20261127-222716-web-simple`. |
| 2026-11-27 | **Mac más fácil**: la app se mueve sola a Aplicaciones e instala XQuartz (instalador oficial comprobado por SHA-256); `clienteretro` `fbc2268`. Lanzador y LEEME reemplazados dentro de `web/downloads/Retro76-Mac.zip` (mismos archivos y permisos, el lanzador sigue `755`; respaldo `~/backups/zips-20261127-225227`) y pasos de Mac de la web en 4 en vez de 5. |
| 2026-11-28 | Elfos ~35 % más suaves y `exura` / `exura gran` con curación extra hasta el nivel 30 (`7c05b70a`, solo datos: reinicio, sin compilar). |
| 2026-11-28 | **Cliente web** (`d7122398`, [CLIENTE_WEB.md](../CLIENTE_WEB.md)): `https://retro76.cl/play/` para jugar en el navegador, con puente WebSocket `/ws/game` dentro de `retro76-web` (Caddy sin cambios). Solo web: `retro76-web` reiniciado, páginas 200, WebSocket por HTTPS probado con el pedido de estado y con una entrada fallida; OT sin tocar (probe OK). Respaldo de `web/state` en `~/backups/pre-deploy-*-cliente-web`. |
| 2026-11-28 | **Cliente web en el celular** (`7cb7761b`): joystick, ⚔ atacar al más cercano, barra F1-F12, chat flotante, app instalable (PWA). Solo archivos de `web/play/`: `git merge`, sin reiniciar. |
| 2026-11-28 | **IP real de los jugadores web** (`968e2089`, [CLIENTE_WEB.md](../CLIENTE_WEB.md#ip-real)): el puente manda la IP y el OT la usa en bans por IP, `lastip` y el log de entradas. Binario desde cero en `~/build/deploy-src` (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.2 s`, probe OK con el jugador reconectado; después `retro76-web` reiniciado. Probado en producción: el log de entradas muestra la IP real del visitante en vez de `172.18.0.1`. Respaldo `~/backups/pre-deploy-20261128-175355-ip-real` (incluye `yurots.old`). |
| 2026-11-28 | **Portada y cliente web** (`4bb46049`, `8e773d7c`): portada con jugar en el navegador y paisaje propio; un toque de tecla = un paso. Solo web, `git merge`. |
| 2026-11-28 | **Entrar fácil y quedarse online** (`37b257c6`, [CLIENTE_WEB.md](../CLIENTE_WEB.md#entrar-fácil-y-quedarse-online-28-nov-2026)): jugar sin cuenta (`/api/quick-account`), sesión recordada, reconexión automática, pantalla prendida, cambio de contraseña (`/api/change-password`) y, en el servidor, gracia de 15 min tras un corte en zona protegida. Binario desde cero (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.17 s`, probe OK; `retro76-web` reiniciado. Respaldo `~/backups/pre-deploy-20261128-194237-entrar-facil` (incluye `yurots.old`). |
| 2026-11-28 | **No perder al personaje al cambiar de pestaña** (`55172dbb` + `55c7e71f`, [CLIENTE_WEB.md](../CLIENTE_WEB.md#entrar-fácil-y-quedarse-online-28-nov-2026)): la gracia de 15 min tras un corte vale en cualquier lugar para quien juega desde el navegador (cliente de PC: solo en zona protegida, como antes); el cliente web detecta conexiones colgadas y reconecta sin aviso al volver. Binario desde cero (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.43 s`, probe OK; el cliente web solo pidió `git merge`. Probado en un server de prueba: web cortado fuera de zona protegida sigue online y retoma la sesión, PC en el mismo lugar sale. Respaldo `~/backups/pre-deploy-20261128-224450-gracia-web` (incluye `yurots.old`). |
| 2026-11-29 | **En vivo** (`53146761` + `27e90bc1`, [CLIENTE_WEB.md](../CLIENTE_WEB.md#en-vivo)): `https://retro76.cl/vivo` muestra la pantalla de quien juega (el más alto online por defecto), solo el mapa, con 30 s de retraso; links en la portada. Binario desde cero (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.57 s`, probe OK; `retro76-web` reiniciado. En producción: `/api/live` con Heraldo destacado y la transmisión lista (`cast start` en el log). Probado antes en un server de prueba con `scripts/ot/test-live-cast.py` y en Chrome. Respaldo `~/backups/pre-deploy-20261129-020244-en-vivo` (incluye `yurots.old`). |
| 2026-11-30 | **Caminar parejo en el cliente web** (`97041bb1`, [CLIENTE_WEB.md](../CLIENTE_WEB.md#errores-que-ya-pasaron)): anticipación del próximo paso que se ajusta a la latencia, holgura visual sin saltos, dibujo en píxeles enteros. Solo JS del cliente web: `git merge --ff-only`, sin reiniciar nada (los JS van con `no-cache`); `/play/` 200 y `game.js` nuevo servido. Probado antes en un server de prueba con +120–180 ms de latencia: 0 frenadas en 28 pasos. |
| 2026-11-30 | **El juego se trababa al caminar (también en el cliente de PC)**: un server de prueba levantado en el VPS para el cliente web mandó 130 MB del `yurots` real a swap (quedaron 55 MB en RAM); cada zona nueva del mapa se leía del disco. Bajado el de prueba, respaldo `~/backups/pre-deploy-20261130-162703-swap`, `docker restart -t 45 yurots` (graceful shutdown complete, `Loaded in 1.16 s`), 187 MB en RAM y 0 en swap, probe OK, el jugador volvió a entrar. Las pruebas van en la ThinkPad ([CLIENTE_WEB.md](../CLIENTE_WEB.md#probarlo-sin-tocar-el-server-donde-se-juega)). |
| 2026-11-30 | **Primer golpe rápido contra monstruos** (`fc93c175`, [PRIMER_GOLPE.md](../gameplay/PRIMER_GOLPE.md)): 100 ms al apuntar y, cuerpo a cuerpo, pega apenas llega al lado, sin bajar la espera normal entre golpes. Binario desde cero en `~/build/deploy-src` (0 avisos), `docker stop -t 45` (graceful shutdown complete), `Loaded in 1.15 s`, probe OK. Respaldo `~/backups/pre-deploy-20261130-171602-primer-golpe` (incluye `yurots.old`). |
