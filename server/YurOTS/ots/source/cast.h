#ifndef __CAST_H__
#define __CAST_H__

// Transmisión en vivo (docs/CLIENTE_WEB.md#en-vivo): la web (web/live_cast.py) se conecta al puerto del juego
// con [u16 0xFFFD]["R76C"][nombre] y recibe una copia de lo que le llega al jugador, sin mensajes privados ni
// canales (Protocol76::WriteBuffer con toCast = false). Al conectarse y cada vez que la web manda 'S', recibe
// una foto completa (mapa, criaturas, stats, inventario) en un paquete que empieza con 0xFF 'S'.
//
// Un registro por jugador (id -> socket). Solo el hilo de la conexión (Cast::serve) cierra el socket: los
// demás lo cortan con shutdown() y el hilo ve el corte y lo cierra (así nunca se cierra un fd reusado).

#include "definitions.h"
#include "otsystem.h"
#include <string>

class NetworkMessage;
class Player;

namespace Cast {
	static const unsigned short PROTID = 0xFFFD;

	bool allowed(const Player* player);   // todos menos los GMs
	// Si la web está mirando a este jugador y si hay que mandarle una foto completa.
	bool poll(unsigned long playerId, bool& wantSnapshot);
	// Manda [u16 largo][datos] sin esperar, con el registro tomado (el socket no se puede cerrar en el medio).
	// Si no hay conexión o está llena (la web no lee), la corta y devuelve false.
	bool send(unsigned long playerId, NetworkMessage& msg);
	// El jugador se ocultó o salió: corta la conexión de la web.
	void drop(unsigned long playerId);
	// Hilo de la conexión (otserv.cpp, ConnectionHandler): ya se leyó el protId. Cierra el socket al salir.
	void serve(NetworkMessage& header, SOCKET s, bool trustedPeer);
}

#endif
