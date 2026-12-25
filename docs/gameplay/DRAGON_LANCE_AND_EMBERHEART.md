# Dark Dragon Lance y Emberheart Staff

![Sprites de inventario, ampliados y a escala de juego](img/dragon-lance-emberheart.png)

| Ítem | Server / client ID | Combate | Obtención |
|---|---|---|---|
| Dark Dragon Lance | `20661` / `6061` | Dos manos, axe fighting, ataque 49 y defensa 23 | Black Dragon, 0,4% |
| Emberheart Staff | `20662` / `6062` | Fuego a un blanco, daño base 56–68, 12 de maná y alcance 5 | Dark Spider, 0,8% |

La lanza usa el alcance cuerpo a cuerpo y la cadencia normal. Su punta de colmillo
tiene detalles violeta. El bastón es de una mano y usa el sistema de wands para
sorcerers y druids, incluidas sus promociones, desde nivel 35. Su llama roja
tiene tres cuadros. El bastón emite luz roja y usa el proyectil y el impacto de
fuego del cliente. El daño recibe el bonus de ML habitual y acepta Violet Gem.

El bastón sale de la [Dark Spider](DARK_SPIDER.md) al fondo del Nido de Seda Negra.
La lanza sale del Black Dragon base. El GM puede crear los ítems con
`/i 20661 1` y `/i 20662 1` después de aplicarlos.

La definición de la lanza hereda el slot de double axe (`2387`). El bastón hereda
el grupo y los flags de Wand of Inferno (`2187`), que carece de bloque WEAPON2.
`getWandId()` e `isWandItem()` lo reconocen y `Game::useWand()` aplica el daño,
alcance y coste. `decor=True` en el instalador copia los atributos del OTB del
prototipo sin inventarle estadísticas de melee.

```bash
python3.11 scripts/client-rme/add_custom_items.py \
  --things devtools/rme/rme-client-760 \
  --otb server/YurOTS/ots/data/items/items-zagan-test.otb \
  --otb server/YurOTS/ots/data/items/items.otb --only 20661 20662
```

Assets, OTB, loot y lógica preparados en el repositorio local. Para habilitar el
bastón en combate hay que compilar C++ y publicar los assets del cliente antes
de aplicar el binario nuevo.
