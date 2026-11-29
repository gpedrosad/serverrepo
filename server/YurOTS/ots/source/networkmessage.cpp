//////////////////////////////////////////////////////////////////////
// OpenTibia - an opensource roleplaying game
//////////////////////////////////////////////////////////////////////
//
//////////////////////////////////////////////////////////////////////
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
// 
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software Foundation,
// Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
//////////////////////////////////////////////////////////////////////

#include <string>
#include <iostream>
#include <sstream>
#include <cstring>

#include <errno.h>
#include <fcntl.h>

#include "networkmessage.h"
#include "socket_debug.h"

#include "item.h"
#include "container.h"
#include "creature.h"
#include "player.h"

#include "position.h"



/******************************************************************************/

void setSocketHandshakeRecvTimeout(SOCKET socket)
{
	if(socket <= 0)
		return;
	struct timeval tv;
	tv.tv_sec = 5;
	tv.tv_usec = 0;
	setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	socketDebugLog("handshake timeout 5s on " + socketDescribeState(socket));
}

void setSocketGameRecvBlocking(SOCKET socket)
{
	if(socket <= 0)
		return;
	int flags = fcntl(socket, F_GETFL, 0);
	if(flags != -1)
		fcntl(socket, F_SETFL, flags & ~O_NONBLOCK);
	struct timeval tv;
	tv.tv_sec = 0;
	tv.tv_usec = 0;
	// Linux: {0,0} = recv bloqueante sin timeout (man 7 socket).
	setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	socketDebugLog("game recv blocking on " + socketDescribeState(socket));
}

/******************************************************************************/

NetworkMessage::NetworkMessage()
  : m_LastReadFailReason(""), m_LastReadErrno(0)
{
  Reset();
}

NetworkMessage::~NetworkMessage()
{
}


/******************************************************************************/

void NetworkMessage::Reset()
{
  m_MsgSize = 0;
  m_ReadPos = 2;
}


/******************************************************************************/

namespace {

bool recvExact(SOCKET socket, unsigned char* buf, int len, const char*& failReason, int& errOut)
{
	int received = 0;
	errOut = 0;
	while(received < len){
		int n = recv(socket, (char*)buf + received, len - received, 0);
		if(n > 0){
			received += n;
			continue;
		}
		if(n == 0){
			failReason = "peer closed connection";
			return false;
		}
		int errnum;
		errnum = errno;
		if(errnum == EAGAIN || errnum == EWOULDBLOCK){
			errOut = errnum;
			failReason = "recv timeout or would block";
			return false;
		}
		errOut = errnum;
		failReason = "recv error";
		return false;
	}
	return true;
}

} // namespace

bool NetworkMessage::ReadFromSocket(SOCKET socket)
{
	for(int attempt = 0; attempt < 2; attempt++){
		m_LastReadFailReason = "";
		m_LastReadErrno = 0;

		if(!recvExact(socket, m_MsgBuf, 2, m_LastReadFailReason, m_LastReadErrno)){
			const char* fail = m_LastReadFailReason;
			if(attempt == 0 && fail && strcmp(fail, "recv timeout or would block") == 0){
				socketDebugLog("recv header timeout, retry after game blocking on " + socketDescribeState(socket));
				setSocketGameRecvBlocking(socket);
				continue;
			}
			Reset();
			m_LastReadFailReason = fail;
			return false;
		}

		int datasize = m_MsgBuf[0] | (m_MsgBuf[1] << 8);
		if(datasize < 0 || datasize > NETWORKMESSAGE_MAXSIZE - 2){
			m_LastReadFailReason = "invalid packet size";
			const char* fail = m_LastReadFailReason;
			Reset();
			m_LastReadFailReason = fail;
			return false;
		}

		if(!recvExact(socket, m_MsgBuf + 2, datasize, m_LastReadFailReason, m_LastReadErrno)){
			const char* fail = m_LastReadFailReason;
			if(attempt == 0 && fail && strcmp(fail, "recv timeout or would block") == 0){
				socketDebugLog("recv body timeout size=" + std::to_string(datasize) + " on " + socketDescribeState(socket));
				setSocketGameRecvBlocking(socket);
				continue;
			}
			Reset();
			m_LastReadFailReason = fail;
			return false;
		}

		m_MsgSize = 2 + datasize;
		m_ReadPos = 2;
		return true;
	}

	m_LastReadFailReason = "recv timeout or would block";
	return false;
}


// Sin reintentos ni esperas: si el socket se llena, false (el que lee no da abasto y se corta).
bool NetworkMessage::WriteToSocketNoWait(SOCKET socket)
{
	if (m_MsgSize == 0)
		return true;
	m_MsgBuf[0] = (unsigned char)(m_MsgSize);
	m_MsgBuf[1] = (unsigned char)(m_MsgSize >> 8);
	const int total = m_MsgSize + 2;
	int sent = 0;
	while (sent < total) {
		const int b = send(socket, (char*)m_MsgBuf + sent, total - sent, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (b > 0) {
			sent += b;
			continue;
		}
		if (b < 0 && errno == EINTR)
			continue;
		return false;
	}
	return true;
}

bool NetworkMessage::WriteToSocket(SOCKET socket)
{
	if (m_MsgSize == 0)
		return true;

	m_MsgBuf[0] = (unsigned char)(m_MsgSize);
	m_MsgBuf[1] = (unsigned char)(m_MsgSize >> 8);
  
	bool ret = true;
	int sendBytes = 0;
	int flags;
	const int retryDelayMs = 10;

	flags = 0;
	// Keep recv blocking for gameplay, but make individual sends bounded so one
	// slow client cannot stall the whole server forever.
	#ifdef MSG_DONTWAIT
	flags |= MSG_DONTWAIT;
	#endif
	#ifdef MSG_NOSIGNAL
	flags |= MSG_NOSIGNAL;
	#endif
	int retry = 0;
	int maxRetries = 10;
	maxRetries = 100;
	  	do{
	    	int b = send(socket, (char*)m_MsgBuf+sendBytes, std::min(m_MsgSize-sendBytes+2, 1000), flags);
			if(b <= 0){
				int errnum = errno;
				if(errnum == EINTR){
					b = 0;
					continue;
				}
				if(errnum == EAGAIN || errnum == EWOULDBLOCK){
					b = 0;
					OTSYS_SLEEP(retryDelayMs);
					retry++;
					if(retry >= maxRetries){
						ret = false;
						break;
					}
				}
				else
			{
				ret = false;
				break;
			}
		}
		else
			retry = 0;
    	sendBytes += b;
	}while(sendBytes < m_MsgSize+2);


  return ret;
}


/******************************************************************************/


// Lecturas con tope. Antes un paquete mas corto de lo que el parser esperaba devolvia bytes viejos
// del buffer, y GetRaw armaba un string de largo negativo: std::length_error sin atrapar = servidor
// caido (alcanzaba un paquete vacio, sin login). Ahora lo que falta se lee como 0 / string vacio.
bool NetworkMessage::canRead(int count)
{
  if(count >= 0 && m_ReadPos >= 2 && count <= m_MsgSize - m_ReadPos)
    return true;
  if(m_ReadPos < m_MsgSize)
    m_ReadPos = m_MsgSize;	// el resto del paquete tampoco se lee
  return false;
}

unsigned char NetworkMessage::GetByte()
{
  if(!canRead(1))
    return 0;
  return m_MsgBuf[m_ReadPos++];
}


unsigned short NetworkMessage::GetU16()
{
  if(!canRead(2))
    return 0;
  unsigned short v = ((m_MsgBuf[m_ReadPos]) | (m_MsgBuf[m_ReadPos+1] << 8));
  m_ReadPos += 2;
  return v;
}

unsigned short NetworkMessage::GetItemId()
{
	unsigned short v = this->GetU16();
	return (unsigned short)Item::items.reverseLookUp(v);
}

unsigned int NetworkMessage::GetU32()
{
  if(!canRead(4))
    return 0;
  unsigned int v = ((m_MsgBuf[m_ReadPos  ]      ) | (m_MsgBuf[m_ReadPos+1] <<  8) |
                    (m_MsgBuf[m_ReadPos+2] << 16) | (m_MsgBuf[m_ReadPos+3] << 24));
  m_ReadPos += 4;
  return v;
}


std::string NetworkMessage::GetString()
{
  int stringlen = GetU16();
  if (!canRead(stringlen))
	  return std::string();

  char* v = (char*)(m_MsgBuf+m_ReadPos);
  m_ReadPos += stringlen;
  return std::string(v, stringlen);
}

std::string NetworkMessage::GetRaw(){
  int stringlen = m_MsgSize- m_ReadPos;
  if (stringlen <= 0 || !canRead(stringlen))
	  return std::string();

  char* v = (char*)(m_MsgBuf+m_ReadPos);
  m_ReadPos += stringlen;
  return std::string(v, stringlen);
}

Position NetworkMessage::GetPosition() {
  Position pos;
  pos.x = GetU16();
  pos.y = GetU16();
  pos.z = GetByte();
  return pos;
}


void NetworkMessage::SkipBytes(int count)
{
  if(canRead(count))
    m_ReadPos += count;
}


/******************************************************************************/


void NetworkMessage::AddByte(unsigned char value)
{
  if(!canAdd(1))
    return;
  m_MsgBuf[m_ReadPos++] = value;
  m_MsgSize++;
}


void NetworkMessage::AddU16(unsigned short value)
{
  if(!canAdd(2))
    return;
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value);
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value >> 8);
  m_MsgSize += 2;
}


void NetworkMessage::AddU32(unsigned int value)
{
  if(!canAdd(4))
    return;
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value);
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value >>  8);
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value >> 16);
  m_MsgBuf[m_ReadPos++] = (unsigned char)(value >> 24);
  m_MsgSize += 4;
}


void NetworkMessage::AddString(const std::string &value)
{
  AddString(value.c_str());
}


void NetworkMessage::AddString(const char* value)
{
  unsigned long stringlen = (unsigned long) strlen(value);
  if(!canAdd(stringlen+2) || stringlen > 8192)
    return;
  AddU16((unsigned short)stringlen);
  strcpy((char*)m_MsgBuf + m_ReadPos, value);
  m_ReadPos += stringlen;
  m_MsgSize += stringlen;
}


/******************************************************************************/


void NetworkMessage::AddPosition(const Position &pos)
{
  AddU16(pos.x);
  AddU16(pos.y);
  AddByte(pos.z);
}


void NetworkMessage::AddItem(unsigned short id, unsigned char count)
{
	const ItemType &it = Item::items[id];

	AddU16(it.clientId);

	if(it.stackable || it.isSplash() || it.isFluidContainer())
		AddByte(count);
}

void NetworkMessage::AddItem(const Item *item)
{
	const ItemType &it = Item::items[item->getID()];

	AddU16(it.clientId);

	if(it.stackable || it.isSplash() || it.isFluidContainer())
    AddByte((unsigned char)item->getItemCountOrSubtype());
}

void NetworkMessage::AddItemId(const Item *item)
{
	const ItemType &it = Item::items[item->getID()];

	AddU16(it.clientId);
}

void NetworkMessage::JoinMessages(NetworkMessage &add){
	if(!canAdd(add.m_MsgSize))
      return;
	memcpy(&m_MsgBuf[m_ReadPos],&(add.m_MsgBuf[2]),add.m_MsgSize);
	m_ReadPos += add.m_MsgSize;
  	m_MsgSize += add.m_MsgSize;
}
