// Textos de la interfaz del cliente web. Lo que manda el servidor queda en inglés (docs/gameplay/SERVER_LANGUAGE.md).

const ES = {
  loading: "Cargando el juego…", tagline: "Tibia 7.6 en el navegador. Sin descargar nada.",
  account: "Número de cuenta", password: "Contraseña", enter: "Entrar", create: "Crear cuenta",
  download: "Cliente para PC", site: "Sitio", pick: "Elegí tu personaje", back: "Volver", play: "Jugar",
  usewith: "Elegí dónde usarlo (Esc cancela)", lvl: "Nivel", cap: "Cap", soul: "Alma",
  tabInv: "Equipo", tabBattle: "Batalla", tabMore: "Más", hotkeys: "Teclas rápidas", outfit: "Ropa",
  channels: "Canales", light: "Oscuridad", help: "Controles", logout: "Salir", say: "Decir", whisper: "Susurrar",
  yell: "Gritar", send: "Enviar", chatPh: "Escribí y apretá Enter",
  offensive: "Ofensivo", balanced: "Balanceado", defensive: "Defensivo", chase: "Perseguir al blanco",
  loadingSprites: "Bajando sprites", unpacking: "Preparando sprites…", loadFail: "No se pudo cargar el juego. Recargá la página.",
  connecting: "Conectando…", noConnect: "No se pudo conectar con el servidor. Probá de nuevo en un rato.",
  noAnswer: "El servidor no respondió.", noChars: "Esta cuenta no tiene personajes. Creá uno en el sitio.",
  enteringWorld: "Entrando al mundo…", disconnected: "Desconectado", died: "Has muerto",
  diedText: "Volvés al templo. Hasta el nivel 15 no perdés nada.", reconnect: "Volver a entrar", chars: "Personajes",
  connLost: "Se cortó la conexión con el servidor.", waiting: "Lista de espera", retryIn: "Reintentando en {s} s…",
  look: "Mirar", use: "Usar", open: "Abrir", useWith: "Usar con…", attack: "Atacar", stopAttack: "Dejar de atacar",
  follow: "Seguir", stopFollow: "Dejar de seguir", message: "Mensaje privado", rotate: "Girar", trade: "Tradear con…",
  invite: "Invitar a party", join: "Unirse a la party", revoke: "Cancelar invitación", leave: "Salir de la party",
  assignHotkey: "Asignar a tecla…", copyName: "Copiar nombre", walkHere: "Caminar acá",
  default: "Default", serverLog: "Server Log", noTarget: "No tenés un blanco.", notFound: "No tenés ese objeto en una mochila abierta.",
  battleEmpty: "No hay nadie cerca.", moveCount: "¿Cuántos mover?", ok: "Aceptar", cancel: "Cancelar", close: "Cerrar",
  save: "Guardar", hotkeysHelp: "Texto: se dice al apretar la tecla (por ejemplo exura o utani hur). Para runas y comida, asigná el objeto desde la mochila (clic derecho / tocarlo → Asignar a tecla).",
  autoSend: "enviar", onSelf: "en mí", onTarget: "en el blanco", withCross: "elegir dónde", item: "Objeto",
  clear: "Borrar", channelsTitle: "Canales", privateTo: "Privado con… (nombre)", openPrivate: "Abrir",
  outfitTitle: "Ropa", head: "Cabeza", body: "Cuerpo", legs: "Piernas", feet: "Pies", prev: "◀", next: "▶",
  tradeTitle: "Trade", tradeYou: "Tu oferta", tradeThem: "Oferta de {n}", accept: "Aceptar", tradeWith: "Tradear con",
  nobody: "No hay jugadores cerca.", textTitle: "Texto", houseTitle: "Lista de la casa",
  helpTitle: "Controles",
  helpItems: [
    "Flechas o teclado numérico: caminar. Ctrl + flecha: girar.",
    "Clic en el piso: caminar hasta ahí. Clic en un monstruo: atacarlo.",
    "Clic derecho (o mantener apretado en el celular): mirar, usar, atacar, seguir y más.",
    "Doble clic en un objeto de la mochila: usarlo. Arrastrar: moverlo.",
    "Runas: clic derecho → Usar con… y después clic en el blanco. O asignalas a una tecla F1–F12.",
    "Escribí y apretá Enter para hablar (los hechizos se dicen así: exura, utevo lux…).",
    "Esc: dejar de atacar, de seguir o de caminar.",
    "En el celular: joystick para caminar, ⚔ ataca al monstruo más cercano (tocalo de nuevo para pasar al siguiente), ✋ para todo. Tocar el mapa camina; mantener apretado abre el menú.",
  ],
  skillNames: ["Puño", "Maza", "Espada", "Hacha", "Distancia", "Escudo", "Pesca"],
  level: "Nivel", magic: "Magic level", exp: "Experiencia",
  iconNames: { 1: "Envenenado", 2: "Quemándote", 4: "Electrificado", 8: "Borracho", 16: "Escudo de maná", 32: "Paralizado", 64: "Rápido", 128: "En combate" },
  slotNames: { 1: "Cabeza", 2: "Collar", 3: "Mochila", 4: "Armadura", 5: "Mano der.", 6: "Mano izq.", 7: "Piernas", 8: "Pies", 9: "Anillo", 10: "Munición" },
  up: "Subir", lightOn: "Oscuridad: sí", lightOff: "Oscuridad: no",
  logoutConfirm: "Salir",
  install: "Instalar como app", installIos: "En iPhone: tocá Compartir y después \"Agregar a inicio\" para tenerlo como app.",
  attackNext: "Atacar al más cercano", stopAll: "Parar", chatBtn: "Chat", fullscreen: "Pantalla completa",
};

const EN = {
  ...ES,
  loading: "Loading the game…", tagline: "Tibia 7.6 in your browser. Nothing to download.",
  account: "Account number", password: "Password", enter: "Log in", create: "Create account",
  download: "PC client", site: "Website", pick: "Choose your character", back: "Back", play: "Play",
  usewith: "Pick where to use it (Esc cancels)", lvl: "Level", soul: "Soul",
  tabInv: "Gear", tabBattle: "Battle", tabMore: "More", hotkeys: "Hotkeys", outfit: "Outfit",
  channels: "Channels", light: "Darkness", help: "Controls", logout: "Log out", say: "Say", whisper: "Whisper",
  yell: "Yell", send: "Send", chatPh: "Type and press Enter",
  offensive: "Offensive", balanced: "Balanced", defensive: "Defensive", chase: "Chase target",
  loadingSprites: "Downloading sprites", unpacking: "Preparing sprites…", loadFail: "Could not load the game. Reload the page.",
  connecting: "Connecting…", noConnect: "Could not reach the server. Try again in a while.",
  noAnswer: "The server did not answer.", noChars: "This account has no characters. Create one on the website.",
  enteringWorld: "Entering the world…", disconnected: "Disconnected", died: "You are dead",
  diedText: "You return to the temple. Up to level 15 you lose nothing.", reconnect: "Log in again", chars: "Characters",
  connLost: "The connection to the server was lost.", waiting: "Waiting list", retryIn: "Retrying in {s} s…",
  look: "Look", use: "Use", open: "Open", useWith: "Use with…", attack: "Attack", stopAttack: "Stop attack",
  follow: "Follow", stopFollow: "Stop follow", message: "Private message", rotate: "Rotate", trade: "Trade with…",
  invite: "Invite to party", join: "Join party", revoke: "Revoke invitation", leave: "Leave party",
  assignHotkey: "Assign to hotkey…", copyName: "Copy name", walkHere: "Walk here",
  noTarget: "You have no target.", notFound: "You don't have that item in an open backpack.",
  battleEmpty: "Nobody around.", moveCount: "How many?", ok: "OK", cancel: "Cancel", close: "Close",
  save: "Save", hotkeysHelp: "Text: said when you press the key (for example exura or utani hur). For runes and food, assign the item from your backpack (right click / tap it → Assign to hotkey).",
  autoSend: "send", onSelf: "on me", onTarget: "on target", withCross: "pick target", item: "Item",
  clear: "Clear", channelsTitle: "Channels", privateTo: "Private chat with… (name)", openPrivate: "Open",
  outfitTitle: "Outfit", head: "Head", body: "Body", legs: "Legs", feet: "Feet",
  tradeYou: "Your offer", tradeThem: "{n}'s offer", accept: "Accept", tradeWith: "Trade with",
  nobody: "No players around.", textTitle: "Text", houseTitle: "House list", helpTitle: "Controls",
  helpItems: [
    "Arrow keys or numpad: walk. Ctrl + arrow: turn.",
    "Click the floor: walk there. Click a monster: attack it.",
    "Right click (or long press on a phone): look, use, attack, follow and more.",
    "Double click an item in a backpack: use it. Drag: move it.",
    "Runes: right click → Use with… then click the target. Or assign them to an F1–F12 key.",
    "Type and press Enter to talk (spells are said this way: exura, utevo lux…).",
    "Esc: stop attacking, following or walking.",
    "On a phone: joystick to walk, ⚔ attacks the nearest monster (tap again for the next one), ✋ stops everything. Tap the map to walk; long press opens the menu.",
  ],
  skillNames: ["Fist", "Club", "Sword", "Axe", "Distance", "Shielding", "Fishing"],
  level: "Level", magic: "Magic level", exp: "Experience",
  iconNames: { 1: "Poisoned", 2: "Burning", 4: "Electrified", 8: "Drunk", 16: "Mana shield", 32: "Paralyzed", 64: "Haste", 128: "In battle" },
  slotNames: { 1: "Head", 2: "Necklace", 3: "Backpack", 4: "Armor", 5: "Right hand", 6: "Left hand", 7: "Legs", 8: "Feet", 9: "Ring", 10: "Ammo" },
  up: "Up", lightOn: "Darkness: on", lightOff: "Darkness: off", logoutConfirm: "Log out",
  install: "Install as an app", installIos: "On iPhone: tap Share and then \"Add to Home Screen\" to keep it as an app.",
  attackNext: "Attack the nearest", stopAll: "Stop", chatBtn: "Chat", fullscreen: "Full screen",
};

const PT = {
  ...EN,
  loading: "Carregando o jogo…", tagline: "Tibia 7.6 no navegador. Sem baixar nada.",
  account: "Número da conta", password: "Senha", enter: "Entrar", create: "Criar conta",
  download: "Cliente para PC", pick: "Escolha seu personagem", back: "Voltar", play: "Jogar",
  usewith: "Escolha onde usar (Esc cancela)", lvl: "Nível", soul: "Alma",
  tabInv: "Equipamento", tabBattle: "Batalha", tabMore: "Mais", hotkeys: "Atalhos", outfit: "Roupa",
  channels: "Canais", light: "Escuridão", help: "Controles", logout: "Sair", say: "Falar", whisper: "Sussurrar",
  yell: "Gritar", send: "Enviar", chatPh: "Digite e aperte Enter",
  connecting: "Conectando…", noConnect: "Não foi possível conectar ao servidor. Tente de novo mais tarde.",
  noChars: "Esta conta não tem personagens. Crie um no site.", enteringWorld: "Entrando no mundo…",
  disconnected: "Desconectado", died: "Você morreu", diedText: "Você volta ao templo. Até o nível 15 você não perde nada.",
  reconnect: "Entrar de novo", chars: "Personagens", connLost: "A conexão com o servidor caiu.",
  look: "Olhar", use: "Usar", open: "Abrir", useWith: "Usar com…", attack: "Atacar", follow: "Seguir",
  message: "Mensagem privada", rotate: "Girar", trade: "Trocar com…", assignHotkey: "Atribuir a atalho…",
  battleEmpty: "Ninguém por perto.", moveCount: "Quantos mover?", ok: "OK", cancel: "Cancelar", close: "Fechar",
  save: "Salvar", noTarget: "Você não tem um alvo.", notFound: "Você não tem esse item numa mochila aberta.",
  helpTitle: "Controles",
  install: "Instalar como app", installIos: "No iPhone: toque Compartilhar e depois \"Adicionar à Tela de Início\" para ter como app.",
  attackNext: "Atacar o mais próximo", stopAll: "Parar", fullscreen: "Tela cheia",
};

const lang = (navigator.language || "es").slice(0, 2).toLowerCase();
export const L = lang === "pt" ? PT : lang === "en" ? EN : ES;
export const LANG = lang === "pt" ? "pt" : lang === "en" ? "en" : "es";

export function t(key, vars) {
  let s = L[key] ?? ES[key] ?? key;
  if (vars && typeof s === "string") for (const k in vars) s = s.replace(`{${k}}`, vars[k]);
  return s;
}

export function applyStatic(root = document) {
  document.documentElement.lang = LANG;
  for (const el of root.querySelectorAll("[data-t]")) el.textContent = t(el.dataset.t);
  for (const el of root.querySelectorAll("[data-tt]")) el.title = t(el.dataset.tt);
  const inp = document.getElementById("chat-input");
  if (inp) inp.placeholder = t("chatPh");
}
