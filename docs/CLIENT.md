# Cliente Tibia 7.6 para YurOTS

> Para jugar sin descargar nada está el cliente web (`https://retro76.cl/play/`): [CLIENTE_WEB.md](CLIENTE_WEB.md).

## Recomendado en Mac: OTClientV8

Usá **otclientv8-master** (sin Wine, sin IP changer manual):

```bash
./scripts/play-yurots-client.sh
```

Lee la IP de `config.lua` y conecta a `YurOTS` en el login. Por defecto busca el cliente en `~/Downloads/otclientv8-master` (variable `OTCLIENT_DIR` para otra ruta).

En el login elegí **YurOTS**, cuenta numérica + contraseña.

## Cliente oficial parcheado (Windows / Wine)

Cliente **oficial 7.6** parcheado como `YurOTS.exe` (sin IP changer).

## Generar para compartir (Desktop + ZIP)

```bash
python3 scripts/patch-tibia760-client.py --desktop
```

Crea:

- `~/Desktop/YurOTS-Cliente-7.6/` — carpeta lista para enviar
- `~/Desktop/YurOTS-Cliente-7.6.zip` — comprimido listo para adjuntar

## Solo en el repo (desarrollo)

```bash
python3 scripts/patch-tibia760-client.py
```

Salida en `client-760/` (gitignored).

## Jugar en Mac (Wine)

```bash
./scripts/play-yurots-client.sh
```

## Requisito

Copia de Tibia 7.6 en `~/Downloads/tibia76/` con `Tibia.exe`, `Tibia.dat`, `Tibia.spr`, `Tibia.pic`.

Tras cambiar `ip` en `config.lua`, volvé a ejecutar el script con `--desktop`.

## Cursor, crosshair y marcado de tiles

El cliente local de este repo usa varias capas visuales distintas alrededor del mouse:

- `pointer`: cursor base del cliente. No usa la flecha del sistema; carga un asset propio desde [client-local/data/cursors/cursors.otml](../client-local/data/cursors/cursors.otml).
- `target`: cursor temporal para acciones `use with`, trade y algunos hotkeys/action bar.
- `crosshair`: overlay dibujado sobre el tile (`sqm`) del mapa. Sus imágenes viven en `client-local/data/images/crosshair/`.
- `highlightThingsUnderCursor`: marcado del `thing` bajo el mouse, aplicado desde `UIGameMap` con `setMarked(...)`.

Referencias de código:

- Carga de cursores custom: [client-local/modules/client_styles/styles.lua](../client-local/modules/client_styles/styles.lua)
- Opción de `crosshair`: [client-local/modules/client_options/options.lua](../client-local/modules/client_options/options.lua)
- Opción de `Highlight things under cursor`: [client-local/modules/client_options/interface.otui](../client-local/modules/client_options/interface.otui)
- Marcado runtime bajo el mouse: [client-local/modules/game_interface/widgets/uigamemap.lua](../client-local/modules/game_interface/widgets/uigamemap.lua)

### Cambio aplicado en julio 2026

Se dejó por defecto:

- `Crosshair = None`
- `Highlight things under cursor = false`

Además se agregó una migración chica en `client_options/options.lua` para que clientes que ya tuvieran esos settings guardados también los apaguen una vez en el próximo arranque.

### Qué era cada cosa visual

- El "azul en las puntas del sqm" correspondía al `crosshair` `Default`.
- El resaltado automático al pasar el mouse sobre criaturas/items/tiles era `Highlight things under cursor`.
- El cursor de mano blanca viene del asset `pointer.png`; eso es independiente del `crosshair` y del highlight.

### Cómo volver a activarlo

En `Options > Interface`:

- `Crosshair`: `None`, `Default`, `Full`
- `Highlight things under cursor`: checkbox

Si alguna vez hace falta cambiar la forma del cursor base, los assets están en `client-local/data/cursors/` y el `hot-spot` se define en `cursors.otml`.

## Barras de vida y maná (ventana Health Info)

La ventana "Health Info" del panel derecho (barras de vida y maná) tiene `&save: false` en
`modules/game_healthinfo/healthinfo.otui`: nunca guarda si estaba abierta. Con `&autoOpen: 0`,
`UIMiniWindow:setup()` (`corelib/ui/uiminiwindow.lua`) la cerraba en cada login aunque el botón del menú
quedara prendido, y nadie veía las barras. Desde nov 2026 va `&autoOpen: 2`: se abre siempre, segunda en el
panel (el número ordena las ventanas: minimapa 1, health 2, inventario 3, botones 4).

## Ventana Battle simple (nov 2026)

`modules/game_battle` (en `clienteretro`, igual en `mac/` y `windows/`): desde el 22 nov 2026 la ventana Battle
es solo la lista, como en el 7.6. Sin los 5 botones de filtro (jugadores, NPCs, monstruos, calaveras, party),
sin los menús de orden y sin la flecha que los mostraba. Muestra todo lo visible en el piso, en el orden en que
apareció (el primero arriba): la lista no salta cuando los monstruos se mueven. Click izquierdo ataca, derecho
abre el menú, Shift+click mira; `battlePanel` sigue igual para los atajos de `game_hotkeys` y `game_interface`.

Error que ya pasó: al salir criaturas de la pantalla, la ventana apagaba el botón Battle del menú de arriba
(usaba la variable global `battleButton` en vez del botón de la lista).

## Cliente público Retro76 (clienteretro)

Distribución para jugadores: repo `~/apps/clienteretro` en la ThinkPad, zips en `web/downloads/`.

- **Auto-actualización:** el cliente se pone al día solo al abrirse. Publicar cambios (sprites, módulos):
  `python3 scripts/client-rme/publish_client.py` en la ThinkPad. Ver [CLIENT_UPDATER_RETRO76.md](./CLIENT_UPDATER_RETRO76.md)

### Condiciones e íconos de hechizos

La revisión de nov 2026, publicada el 18 de noviembre, incorpora varias filas de condiciones y recargas en la barra superior,
Health Info y el inventario cuando no caben los íconos; Health Info conserva visible su panel de condiciones.
Los contadores usan el tiempo transcurrido, para que una pausa del cliente no alargue la cuenta.

Invisibilidad tiene un indicador basado en el outfit recibido del servidor. Seed of Life separa la
semilla que recibís de la recarga de tu propio hechizo. Detalle, fuentes y pruebas:
[SPELLS_FEEDBACK.md](gameplay/SPELLS_FEEDBACK.md#revisión-de-la-barra-de-estados-18-nov-2026).

El código de estos cambios pertenece al repo separado `clienteretro` (`5d6568a`, pruebas `a962755`), con paridad Mac/Windows. La copia
local de revisión está en `devtools/clients/cliente-oficial-retro/` (enlace `cliente-oficial-retro`);
ese directorio está ignorado por `serverrepo`. Publicarlo requiere llevar los cambios al repo del cliente
en la ThinkPad y ejecutar su publicación; editar la copia local no actualiza a los jugadores.

## Minimapa completo (nov 2026)

El minimapa viene entero desde el principio, en todos los pisos: no hay que descubrirlo caminando.

- `game_minimap/minimap.lua` carga primero **`data/minimap.otmm`** si existe en el cliente; recién si no,
  el `minimap760.otmm` que cada jugador va guardando en su carpeta.
- Ese archivo lo arma `scripts/client-rme/build_minimap.py` desde `test.otbm` y lo copia
  `publish_client.py` a `mac/data/` y `windows/data/` **cada vez que se publica el cliente**: si cambia el
  mapa, alcanza con volver a publicar.
- Formato `.otmm` de OTClientV8: cabecera `OTMM`, bloques de 64×64 casillas comprimidos con **zlib** (no LZ4
  como en otclient), 3 bytes por casilla: marcas (1 vista, 2 no pasable, 4 no caminable), color del
  minimapa (atributo `0x1C` del `.dat`, el último entre suelo, bordes y ítems de abajo/arriba) y velocidad del
  suelo / 10 (100 sin suelo). Detalle en el encabezado de `build_minimap.py`.
- `build_minimap.py --compare <minimap760.otmm de un jugador>` compara con lo que vio un cliente real: con el
  de la Mac de Gonzalo (18 nov 2026) dio 93 % de casillas idénticas; el resto son zonas que cambiaron desde
  que se exploraron.
