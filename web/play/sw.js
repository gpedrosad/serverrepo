// Service worker mínimo para poder instalar el cliente web como app (docs/CLIENTE_WEB.md).
// Sin handler de fetch a propósito: el juego es online y no tiene que andar sin conexión; un fetch handler
// además rompió iOS en otros clientes web de Tibia. Los sprites ya quedan en la caché HTTP (immutable).
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", (event) => {
  event.waitUntil((async () => {
    for (const key of await caches.keys()) await caches.delete(key);
    await self.clients.claim();
  })());
});
