# Primer golpe rápido contra monstruos

**Desde el 30 nov 2026.** Antes, al apuntar a un monstruo el primer golpe esperaba la vuelta entera de ataque
(`PLAYER_ATTACK_DELAY_MS`, ~1,3 s; más con armas lentas), y un knight que caminaba hasta el monstruo tampoco pegaba
al llegar: esperaba a que se cumpliera esa vuelta.

Ahora, solo contra monstruos (no jugadores ni summons de jugadores):

- **Al apuntar:** el primer golpe sale a los `FIRST_HIT_MIN_MS` (100 ms) si ya pasó la espera normal desde el último
  golpe (`Player::getInitialAttackDelayMs`).
- **Cuerpo a cuerpo sin estar al lado:** se vuelve a mirar cada `FIRST_HIT_RETRY_MS` (150 ms) y pega apenas queda
  al lado (`Game::checkCreatureAttacking`). Distancia y wands siguen con la vuelta normal si están fuera de rango.
- **Nunca más seguido que la espera normal:** `Player::lastAttackAt` guarda cuándo fue el último golpe (contra
  cualquier blanco) y `attackCooldownLeft` hace esperar lo que falta. Cambiar de blanco no hace pegar más rápido.

La espera normal es la de siempre (`getAttackDelayMsAgainst`: arma, Frenzy/Rapid Fire, novatos). Contra jugadores
no cambia nada, incluida la Nightglass Dagger (su primer golpe 6 % más rápido sigue valiendo en PvP).

Constantes en `const76.h`; `lastAttackAt` es un miembro nuevo de `Player` (compilar desde cero).
