# Cliente web (jugar en el navegador)

Desde el 28 nov 2026: **https://retro76.cl/play/** (también `/jugar` y `/jogar`). Se juega sin descargar nada,
con la misma cuenta. Enlaces en la portada ("o juega en el navegador") y en `/cliente`.

## Qué opciones había y por qué este

| Opción | Por qué no / sí |
|---|---|
| OTClient (mehah) compilado a WebAssembly | Pesado (decenas de MB), hay que portar los módulos propios del cliente (`clienteretro`: íconos con cuenta regresiva, updater) y armar la compilación con emscripten. Usa 2-3 veces más CPU que el de escritorio. |
| Streaming de un cliente de escritorio (noVNC) | Un proceso por jugador en el VPS de 1 GB; con lag. |
| **Cliente propio en JavaScript** (elegido) | El protocolo 7.6 no tiene cifrado (sin RSA ni XTEA) y el server no manda opcodes propios: los íconos de hechizos van como texto (`SPELLS_FEEDBACK.md`). Pesa ~100 KB más los sprites. |

En los tres casos el navegador necesita un puente WebSocket → TCP, porque no puede abrir TCP.

## Piezas

| Dónde | Qué |
|---|---|
| `web/play/` | El cliente: `index.html`, `play.css` y módulos ES sin compilar en `js/` |
| `js/net.js` | WebSocket, armado de paquetes `[u16 largo][datos]`, lista de personajes y entrada al juego |
| `js/things.js` | Lee `Tibia.dat` (formato 7.55-7.72, igual que `scripts/client-rme/add_black_dragon_look.py`) y `Tibia.spr`; colorea outfits con la capa plantilla (amarillo cabeza, rojo cuerpo, verde piernas, azul pies) |
| `js/game.js` | Estado y protocolo: todos los opcodes que manda `protocol76.cpp`, acciones del jugador, A* para caminar con clic |
| `js/render.js` | Mapa de 15x11 en un canvas de 480x352 escalado; pisos visibles, elevación, caminar suave, efectos, proyectiles, luz (degradés cacheados por radio); nombres y textos nítidos encima |
| `js/ui.js` / `js/i18n.js` | Paneles, chat, mochilas, menús, arrastrar y soltar, teclado, d-pad táctil, teclas F1-F12. Textos en ES / EN / PT según el navegador |
| `web/ws_bridge.py` | Puente `/ws/game` → `127.0.0.1:7171`, dentro de `web/server.py` (un hilo por conexión, sin dependencias) |
| `web/play_client.py` | Sirve `/play/`, `assets.json` y los sprites; comprime `Tibia.spr` una vez en `web/state/play-cache/` |

Los sprites son los del updater del cliente de PC (`web/updater/files/data/things/760/`): al publicar ítems o
looks nuevos el cliente web los toma solo. Los `.dat` / `.spr` se piden con `?v=<mtime-tamaño>` y se cachean un
año; el JS va con `Cache-Control: no-cache`.

## Puente WebSocket

- Caddy ya pasa WebSockets: `retro76.cl → 127.0.0.1:8080` sin cambios en el Caddyfile.
- Revisa el `Origin` (mismo host o `retro76.cl`). Límites: 4 conexiones a la vez y 40 nuevas por minuto por IP,
  300 en total, frames de hasta 64 KB.
- **IP real** (desde el 28 nov 2026, ver [abajo](#ip-real)): el OT ve a cada jugador web con su IP, no con la
  del puente. El log `ws` además anota IP, cuenta y personaje (`ws abre ip=… game acc=… char='…'`).
- La entrada usa la cuenta y la contraseña igual que el cliente de PC; el formulario deja que el navegador
  guarde la contraseña. La página solo recuerda el número de cuenta y el último personaje (`localStorage`).

## Celular, tablet y app (28 nov 2026)

- `main.js` pone `body.mobile` (pantalla táctil de hasta 900 px de lado corto, o ventana de hasta 860 de ancho o
  520 de alto) y `body.portrait` si además es vertical. `play.css` arma el diseño con esas clases, no con media
  queries. **`/play/?mobile=1` fuerza el modo celular** en la PC (así se probó).
- **Vertical:** mapa arriba, barra de teclas, joystick + ⚔ ✋ a la izquierda del panel, chat abajo.
- **Horizontal:** mapa grande con el joystick abajo a la izquierda (en la franja negra) y ⚔ ✋ 💬 a la derecha;
  el chat es flotante y se abre con 💬 (con el chat abierto el joystick se esconde y los botones suben).
- **Joystick** de 8 direcciones (`bindJoystick` en `ui.js`): mientras se mantiene inclinado sigue caminando;
  al soltar frena. **⚔** ataca al monstruo más cercano y, tocado de nuevo, pasa al siguiente (`attackNext`).
  **✋** deja de atacar, seguir y caminar.
- **Barra de teclas** (F1-F12) visible en PC y celular: tocarla usa la tecla; vacía o clic derecho, configura.
- Botones y menús más grandes, inputs de 16 px (iOS no hace zoom al escribir), áreas seguras del notch,
  "Pantalla completa" en Más.
- **App instalable (PWA):** `manifest.json` (pantalla completa, cualquier orientación), íconos en `icons/`
  (sacados del favicon, escalados sin suavizar) y `sw.js` mínimo **sin handler de fetch** (el juego es online; un
  handler de fetch rompió iOS en otros clientes). En Android / Chrome aparece "Instalar como app" en la entrada;
  en iPhone, el texto de cómo agregarlo desde Compartir.

## Entrar fácil y quedarse online (28 nov 2026)

Objetivo: que nadie tenga que loguearse y que un corte (celular bloqueado, wifi, reinicio) no lo saque del juego.

- **Jugar sin cuenta** (primera visita a `/play/`): cae directo en "Elige el nombre de tu personaje", con un nombre
  ya sugerido (🎲 da otro, `randomName` en `main.js`), Knight y Hombre elegidos. Un toque en **Empezar** llama a
  `POST /api/quick-account` (`web/server.py`): crea cuenta y personaje con contraseña al azar
  (`generate_password` en `web/data.py`), sin captcha pero con el campo trampa, el tiempo mínimo del formulario y los
  límites por IP del registro (5 por hora, 15 por día). Después muestra número y contraseña para anotarlos y entra.
  Queda en `access_log` con `via="web_quick"`. Si el dispositivo ya entró con cuenta alguna vez, muestra el login.
- **Sesión recordada** (`retro76.session` en `localStorage`: cuenta, contraseña y último personaje): al abrir `/play/`
  entra directo. En el login es opcional ("Recordarme", marcado); "Cambiar de cuenta" y **Más → Mi cuenta → Olvidar
  en este dispositivo** la borran. Si la contraseña ya no sirve, la olvida y muestra el login; si el servidor no
  responde, reintenta cada 5 s.
- **Mi cuenta** (Más): número y contraseña (con 👁) y cambiar contraseña (`POST /api/change-password`, verifica la
  actual, `change_password` en `web/data.py`; los intentos fallidos cuentan en los límites por IP).
- **Reconexión automática** (`startReconnect` en `main.js`): si se corta sin que el servidor diga por qué, muestra
  "Se cortó la conexión. Volviendo a entrar…" y reintenta (1, 2, 3, 5, 8, 10 y cada 15 s, hasta ~4 min; al volver a
  la pestaña o al volver la red, al toque). Con la pestaña oculta no se rinde: pasados los ~4 min espera y vuelve a
  intentar apenas se vuelve a la pestaña. Mantiene el chat. El aviso solo aparece si tarda más de 2,5 s: al volver
  de otra pestaña o app el personaje sigue online (gracia, abajo) y entra en ~1 s sin que se note.
- **Conexión colgada** (`connectionLooksDead` / `dropDeadConnection` en `main.js`): el servidor manda un ping cada
  5 s, así que si no llega nada en 12 s (o en 7 s al volver a la pestaña) la conexión está muerta aunque el
  WebSocket diga que sigue abierto. Pasa en el celular: el navegador congela la pestaña oculta y al volver el socket
  quedó colgado; el aviso de cierre del navegador llega mucho después. El cliente la cierra y vuelve a entrar. Si el servidor manda un mensaje (ban, etc.) o el
  personaje murió, no reintenta. Cubre también los reinicios del servidor.
- **Pantalla prendida** (Screen Wake Lock, `updateWake` en `ui.js`): mientras se juega el celular no apaga la
  pantalla (si la apaga, el navegador corta). Más → "Pantalla prendida: sí/no".
- **Gracia al cortarse** (servidor, `Protocol76::ReceiveLoop`): si la conexión se corta, el personaje sigue online
  hasta `disconnectgrace` minutos (config.lua; 15 si no está; 0 la apaga) y, si vuelve a entrar, retoma la misma
  sesión (el "reattach" que ya existía para los que se cortaban peleando). Vale **en cualquier lugar para quien juega
  desde el navegador** (entró por el puente: `forwardedIp != 0`) y **solo en zona protegida para el cliente de PC**
  (que fuera de zona protegida sale enseguida salvo que esté peleando, como siempre). Motivo: en el celular el
  navegador corta la conexión apenas se cambia de pestaña o de app (congela la página; desde JS no se puede evitar),
  así que la única forma de "no perder la conexión" es que el personaje espere en el servidor. Riesgo aceptado (28
  nov 2026): si se va mucho rato en una zona de caza, los monstruos lo pueden matar. Log de sockets:
  `disconnect grace start player=X web`.
- **No hay expulsión por inactividad:** `kicktime = 15` está en config.lua pero el código no lo usa. Con el juego
  abierto (y la pantalla prendida) se puede quedar todo lo que quiera.

Probado el 28 nov 2026 en un server de prueba: crear personaje con un toque (cuenta en la copia de prueba), recargar
la página y entrar directo, cortar en el templo y volver solo (chat conservado, `reattach` en el log), 70 s cortado
en el templo siguiendo online, cortado en una zona de caza sin gracia, cambiar contraseña y volver a entrar directo
con la nueva, pantalla prendida activa.

## En vivo

`https://retro76.cl/vivo` (también `/watch`, `/assistir`, `/vivo/Nombre`; redirigen a `/play/?vivo`): cualquiera,
sin cuenta, mira la pantalla de alguien que está jugando. Por defecto el más alto online ("destacado"); si hay
más, se elige en la barra de arriba. Se ve **solo la pantalla**: mapa, criaturas, efectos, daños y lo que se dice
en voz alta. Sin inventario, mochilas, stats, skills, mensajes de estado, canales ni privados. Todos los jugadores
se pueden mirar (no hay comando para ocultarse, a pedido de Gonzalo, 29 nov 2026) salvo los GMs y los personajes
del staff, que tampoco salen en el ranking. Links en la portada y en la pantalla de "jugar sin cuenta".

- **OT** (`source/cast.h/.cpp`): la web se conecta al puerto del juego con `[u16 0xFFFD]["R76C"][nombre]` (solo
  desde 127.x / 172.16-31.x, como la IP real) y recibe una copia de lo que le llega al jugador.
  `Protocol76::WriteBuffer(msg, toCast)`: lo que no es pantalla se manda con `toCast = false` (inventario, stats,
  skills, íconos, contenedores, trade, mensajes de texto, cancelaciones, ventanas, VIP, canales, privados y
  avisos del servidor; en `sendCreatureSay` solo pasan say/whisper/yell/monstruos). La copia se junta en
  `CastBuffer` y sale en `flushOutputBuffer` sin esperar (`WriteToSocketNoWait`; si la web no lee, se corta).
  **Foto completa**: `Protocol76::checkCast` (desde `Game::checkCreature`, con `gameLock`, ~1 vez por segundo)
  arma 0x0A + mapa + luz con la lista de criaturas conocidas vacía (todas van con nombre) y la manda en un paquete
  que empieza con `0xFF 'S'`. Se manda al conectarse y cada vez que la web escribe `'S'`. Solo el hilo de
  `Cast::serve` cierra el socket; los demás hacen `shutdown()` (así nunca se escribe en un fd reusado). Sigue
  mientras el personaje esté en el juego (también durante la gracia) y termina cuando sale.
- **Web** (`web/live_cast.py`): una sola conexión al OT por jugador, la mire quien la mire. Todo se reparte con
  `LIVE_DELAY` segundos de retraso (30 por defecto) para que nadie lo use para encontrarlo en PvP. Pide una foto
  cada 15 s; el que entra a mirar arranca desde la última foto ya liberada. El canal del destacado queda abierto
  aunque nadie mire (el primero ya tiene imagen); los demás se cierran tras 60 s sin espectadores.
  `GET /api/live` (destacado, lista y cuántos miran), `GET /ws/watch?name=` (WebSocket solo de bajada: lo que manda
  el navegador se descarta, nunca llega al OT). Límites: 3 por IP, 300 en total. Log `vivo`.
- **Cliente** (`main.js`, `startWatch`): `body.watching` esconde paneles, barra de teclas, chat y controles; una
  capa encima del mapa bloquea los clics. Sin nombre sigue al destacado; si la transmisión termina (cierre 4000)
  pasa al siguiente.

Prueba: `scripts/ot/test-live-cast.py --web 127.0.0.1:8091 --ot 127.0.0.1:7275 --delay 5` (server y web de
prueba, la web con `LIVE_DELAY=5` y `ONLINE_FILE` apuntando al `online.xml` de la copia): foto con mapa, lo dicho
en voz alta sí y el privado no, GM 404, al salir del juego termina. Probado el 29 nov 2026, y en Chrome: el mapa a
pantalla completa con la barra "En vivo · nombre · nivel · 👁 · retraso · Jugar gratis", el personaje caminando y
hablando, sin errores en la consola.

## IP real

Sin esto el OT veía a todos los jugadores web con la IP de la red de Docker (`172.18.0.1`): un ban por IP a uno
baneaba a todos los web, y `lastip`, el log de entradas y las métricas por IP los juntaban.

- `web/ws_bridge.py` (`proxy_header`), al conectar al OT y antes de los bytes del navegador, manda
  `[u16 10][u16 0xFFFE]["R76P"][IPv4 en orden de red]`. La IP es la de `client_ip()` de `web/server.py` (detrás de
  Caddy, `X-Real-IP` / `X-Forwarded-For`, que solo se creen si la conexión es local). Con IPv6 no se manda nada
  y el OT ve la IP del puente.
- `otserv.cpp` (`ConnectionHandler`, `readProxyHeader`): si el primer paquete es ese, **y la conexión viene de
  la propia máquina** (`127.x` o `172.16-31.x`, la red de Docker), toma la IP y lee el paquete siguiente como
  siempre. Desde afuera no se cree (`proxy header ignored: untrusted peer` en el log de sockets): las
  conexiones de afuera llegan con su IP real por el NAT de Docker, nunca como `172.x`.
- Con esa IP: `isclientBanished` (bans por IP), `Protocol::getIP()` (→ `lastip`, que usa `/b`), el log de
  entradas (`data/logs/logins-*.jsonl`) y el log de sockets (`web client: real ip … via 172.18.0.1`).
- El cliente de PC y el pedido de estado no cambian (no mandan el paquete).
- Prueba: `scripts/ot/test-web-real-ip.py` en un server de prueba con bots y una web de prueba con el puente
  (pasos en [Probarlo](#probarlo-sin-tocar-el-server-donde-se-juega)), corrido en el VPS. Resultado del
  28 nov 2026: un jugador web desde `200.1.2.3` entra; `/b` lo banea por IP; desde `200.1.2.3` queda afuera
  ("Your IP is banished!") y otro de la misma cuenta desde `200.9.9.9` entra igual. Antes del cambio, los dos
  habrían quedado baneados.
- **Orden del deploy:** primero el binario del OT y después `retro76-web`. Un OT viejo no entiende el paquete
  `0xFFFE` y cortaría a los jugadores web.

## Controles

- Flechas / teclado numérico: caminar (manteniendo apretado sigue). Ctrl + flecha: girar. En el celular, joystick.
- Clic en el piso: caminar hasta ahí (A* sobre lo que se ve; si no encuentra camino, "There is no way.").
- Clic en un **monstruo**: atacarlo (a jugadores solo desde el menú, para no ganar skull sin querer).
  Alt + clic: atacar a cualquiera. Shift + clic: mirar. Ctrl + clic: usar.
- Clic derecho (o mantener apretado en el celular): Mirar, Usar / Abrir, Usar con…, Girar, Caminar acá, Atacar,
  Seguir, Mensaje privado y party.
- Mochilas: doble clic usa, arrastrar mueve (pide cantidad si es una pila), clic derecho abre el menú.
- Runas: "Usar con…" y clic en el blanco, en el mapa o en la lista de batalla. O asignarlas a F1-F12 desde el
  menú del objeto (en mí / en el blanco / elegir dónde). Las teclas también pueden decir un texto (`exura`).
  Se guardan por personaje en el navegador.
- Escribir cualquier letra va al chat; Enter envía; `*Nombre* texto` manda un privado. Esc: deja de atacar,
  seguir o caminar.

## Probarlo sin tocar el server donde se juega

> **No levantar el server de prueba en el VPS** (30 nov 2026): tiene 1 GB de RAM y un solo procesador. Un segundo
> `yurots` con el mapa entero mandó 130 MB del server real a swap (le quedaron 55 MB en RAM) y el juego se trababa
> al caminar (cada zona nueva del mapa se leía del disco), en el cliente de PC también. Hacerlo en la ThinkPad
> (tiene el juego apagado), y no correr pruebas pesadas en el Chrome de la Mac mientras alguien juega ahí. Si ya
> pasó: `grep VmSwap /proc/$(pgrep -f source/yurots | head -1)/status`; se arregla reiniciando `yurots` o con
> `sudo swapoff -a && sudo swapon -a`.

1. Servidor de prueba en el VPS (copia de los datos, puerto 7275, bots de `scripts/ot/make-test-bots.py`):
   ver `docs/systems/SANITIZER_TESTS.md` §3, con el binario de `~/apps/serverrepo` y `--name yurots-webtest`.
2. Web de prueba con el código de la rama, en otro puerto y apuntando a ese OT:
   ```bash
   rsync -a --delete --exclude state --exclude dist --exclude logs --exclude updater web/ vps:build/webclient-web/web/
   ssh vps 'cd ~/build/webclient-web && mkdir -p web/updater web/state && rsync -a ~/apps/serverrepo/web/updater/files web/updater/ && \
     docker run -d --name retro76-webtest --network host --user $(id -u):$(id -g) -e PORT=8091 -e WEB_BIND=127.0.0.1 \
     -e OT_PORT=7275 -v ~/build/webclient-web:/repo -w /repo/web python:3.12-slim python server.py'
   ssh -f -N -L 8091:127.0.0.1:8091 vps     # y abrir http://localhost:8091/play/
   ```
   En la Mac no hay Python 3.12 (`web/server.py` usa `cgi`, que ya no está en 3.13) ni Docker.
3. Entrar con la cuenta 111112 (Bot GM): `/killmonsters`, `/up`, `/down`, `/t` sirven para probar pisos.
4. Al terminar: `docker rm -f yurots-webtest retro76-webtest` y borrar `~/build/webclient-*` con un contenedor
   (los archivos del OT quedan de root).

Desde la consola del navegador, `window.retro76` tiene el estado (`.game`, `.things`, `.ui`).

Probado el 28 nov 2026 en Chrome (escritorio): lista de personajes, entrar, ver mapa y criaturas con sus
colores, caminar con flechas y con clic, cambiar de piso, hablar, mensajes del server, abrir la mochila,
arrastrar del inventario al piso y de vuelta, atacar con clic, menú del clic derecho, runa "usar con" en el
piso. El modo celular se probó con `?mobile=1` en una ventana angosta (vertical) y simulando 844x390
(horizontal): joystick (un toque = un paso; mantenido = sigue caminando y frena al soltar), ⚔ elige al monstruo
más cercano, barra de teclas, chat flotante. **Falta probarlo en un celular de verdad** (toques reales, teclado
del teléfono, instalar como app).

## Errores que ya pasaron

- **Dos pasos por toque de tecla** (GM, haste): el paso terminaba antes de soltar la tecla y la tecla "mantenida"
  daba otro. Ahora un toque da un paso en el keydown, y caminar solo arranca después de `HOLD_REPEAT_MS` (280 ms)
  con la tecla apretada (`ui.js`, `frame`). Un toque a mitad de un paso queda en `queuedStep` y se da al terminar.
  Mantener apretado no camina más rápido que la ida y vuelta al server (un paso pendiente a la vez).
- **El caminar "pegaba" en cada casilla** (30 nov 2026): el próximo paso se mandaba 90 ms antes de terminar el
  actual, y desde el celular la ida y vuelta (navegador → Caddy → puente → OT) suele ser más; el personaje quedaba
  quieto ese resto en cada casilla (con 150 ms de latencia: 560 ms por casilla en vez de 462 y una frenada por
  paso). Ahora (`game.js`):
  - **Anticipación que se ajusta sola** (`stepLead`, 60–400 ms): `measureStep` compara cuándo llegó la confirmación
    con cuándo tenía que llegar (al terminar el paso que se ve) y corrige. Mandar antes no pierde nada: el OT
    programa el paso al terminar la espera de movimiento. No medir la ida y vuelta sola: cuando el server espera, esa medida
    incluye la espera y la anticipación sube sin parar.
  - **Holgura visual**: el paso se dibuja hasta 80 ms (15 %) más largo que en el server, y el siguiente sale de
    donde quedó dibujado (`fx`, `fy`), así que una confirmación algo tarde no se nota y no hay saltos; la imagen va
    ~4 px detrás, siempre igual. `walk.end` es el final real (para mandar pasos) y `walk.dur` el dibujado.
  - Desplazamientos en píxeles enteros y `imageSmoothingEnabled = false` en el canvas del mapa: antes los sprites
    se veían borrosos y con rayas entre casillas mientras caminaba.
  - `0xB5` (no se pudo caminar) ya no corta la animación del paso que se estaba viendo (saltaba unos píxeles).
  Probado en el server de prueba con latencia agregada (+120–180 ms): 482 ms por casilla y 0 frenadas en 28
  pasos; antes, 560 ms y 4 frenadas en 7. Con personajes muy rápidos y una ida y vuelta mayor que un paso
  todavía frena un poco (haría falta más de un paso en vuelo).
- **Paso pendiente al perseguir o subir una escalera**: una confirmación de movimiento automático en otra
  dirección no cuenta como confirmación del paso manual. La descripción completa del mapa limpia el paso
  pendiente y la animación anterior. Teclado y joystick conservan la última dirección si todavía hay un paso en vuelo.
- **Un error al dibujar congelaba el juego**: el ciclo de `requestAnimationFrame` se cortaba con la excepción
  (pantalla quieta, no caminaba). Ahora `main.js` atrapa el error, lo anota en la consola y sigue.

- La escalera de criaturas: el server manda las cosas de cada casilla en este orden: piso, mancha, ítems de
  arriba (bordes, paredes), criaturas, ítems comunes (el último que llegó primero). El cliente guarda la casilla
  tal cual llega y, al agregar con `0x6A`, inserta con la misma regla. Si no, `0x6C` / `0x6D` sacan la cosa
  equivocada.
- La cámara no es la posición del jugador: la mueven `0x65`-`0x68` (como en OTClient). En un paso en diagonal el
  server manda primero la fila con la x vieja y después la columna con la y nueva.
- Los cambios de piso llegan como `0x64` (descripción entera), no como `0xBE` / `0xBF`.
- Los sprites 7.6 se ven "inclinados" (perspectiva del juego): no es un error de dibujo.
