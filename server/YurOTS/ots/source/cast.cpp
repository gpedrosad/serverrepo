// Transmisión en vivo: ver cast.h y docs/CLIENTE_WEB.md#en-vivo
#include "cast.h"

#include <map>
#include <mutex>
#include <errno.h>
#include <sys/socket.h>

#include "networkmessage.h"
#include "player.h"
#include "game.h"
#include "luascript.h"
#include "socket_debug.h"

extern Game g_game;
extern LuaScript g_config;

namespace {
	struct Entry {
		SOCKET s;
		bool wantSnapshot;
	};
	std::mutex registryLock;
	std::map<unsigned long, Entry> registry;   // id del jugador -> conexión de la web
}

bool Cast::allowed(const Player* player)
{
	// GMs no: ven y hacen cosas que no son del juego normal
	return player && player->access < g_config.ACCESS_PROTECT;
}

bool Cast::poll(unsigned long playerId, bool& wantSnapshot)
{
	wantSnapshot = false;
	std::lock_guard<std::mutex> lock(registryLock);
	std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
	if (it == registry.end())
		return false;
	wantSnapshot = it->second.wantSnapshot;
	it->second.wantSnapshot = false;
	return true;
}

void Cast::drop(unsigned long playerId)
{
	std::lock_guard<std::mutex> lock(registryLock);
	std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
	if (it == registry.end())
		return;
	shutdown(it->second.s, SHUT_RDWR);   // el hilo de Cast::serve ve el corte y cierra el socket
	registry.erase(it);
}

bool Cast::send(unsigned long playerId, NetworkMessage& msg)
{
	std::lock_guard<std::mutex> lock(registryLock);
	std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
	if (it == registry.end())
		return false;
	if (msg.WriteToSocketNoWait(it->second.s))
		return true;
	shutdown(it->second.s, SHUT_RDWR);
	registry.erase(it);
	return false;
}

void Cast::serve(NetworkMessage& header, SOCKET s, bool trustedPeer)
{
	const unsigned char m0 = header.GetByte(), m1 = header.GetByte(), m2 = header.GetByte(), m3 = header.GetByte();
	const std::string name = header.GetString();
	if (m0 != 'R' || m1 != '7' || m2 != '6' || m3 != 'C' || !trustedPeer) {
		socketDebugLog("cast rejected: bad header or untrusted peer " + socketPeerIp(s));
		closesocket(s);
		return;
	}

	unsigned long playerId = 0;
	{
		OTSYS_THREAD_LOCK_CLASS lockClass(g_game.gameLock, "Cast::serve()");
		Player* player = g_game.getPlayerByName(name);
		if (player && !player->isRemoved && allowed(player)) {
			playerId = player->getID();
			std::lock_guard<std::mutex> lock(registryLock);
			std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
			if (it != registry.end())
				shutdown(it->second.s, SHUT_RDWR);   // una sola conexión de la web por jugador
			Entry e;
			e.s = s;
			e.wantSnapshot = true;
			registry[playerId] = e;
		}
	}

	NetworkMessage reply;
	reply.AddByte(0xFF);
	reply.AddByte(playerId ? 'O' : 'N');
	reply.WriteToSocket(s);
	if (!playerId) {
		closesocket(s);
		return;
	}
	socketDebugLog("cast start player=" + name);

	int sndbuf = 512 * 1024;   // la web lee al toque; esto solo cubre picos (una foto son ~10 KB)
	setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&sndbuf, sizeof(sndbuf));
	setSocketGameRecvBlocking(s);

	for (;;) {
		char c = 0;
		const int n = recv(s, &c, 1, 0);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		if (c == 'S') {
			std::lock_guard<std::mutex> lock(registryLock);
			std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
			if (it != registry.end() && it->second.s == s)
				it->second.wantSnapshot = true;
		}
	}

	{
		std::lock_guard<std::mutex> lock(registryLock);
		std::map<unsigned long, Entry>::iterator it = registry.find(playerId);
		if (it != registry.end() && it->second.s == s)
			registry.erase(it);
	}
	socketDebugLog("cast end player=" + name);
	closesocket(s);
}
