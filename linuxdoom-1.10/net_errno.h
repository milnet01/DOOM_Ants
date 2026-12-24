// net_errno.h — DOOM-0756: which recvfrom failures mean "no packet".
//
// PacketGet polls a non-blocking socket every tic, so "nothing waiting" is the
// normal result and any other failure ends the game through I_Error. i_net.c
// tested socket_errno against EWOULDBLOCK, falling back to WSAEWOULDBLOCK only
// when EWOULDBLOCK was undefined. mingw-w64's errno.h defines EWOULDBLOCK as
// 140, a CRT number, while WSAGetLastError reports 10035. So on Windows the
// first empty poll of a netgame ended it.
//
// Winsock also fails a UDP read for two things that are not errors for a game:
// WSAEMSGSIZE, a datagram bigger than the buffer (any host can send one), and
// WSAECONNRESET, an ICMP "port unreachable" from an earlier send to a peer that
// is not listening yet. On Linux neither happens on this unconnected socket: an
// oversized datagram is truncated, and the size checks after it refuse it.
//
// The Winsock codes are the documented WSA* values, written here so a Linux test
// can hold them; i_net.c checks them against winsock2.h at compile time.
#ifndef NET_ERRNO_H
#define NET_ERRNO_H

#include <errno.h>

#define NET_WSAEWOULDBLOCK	10035
#define NET_WSAEMSGSIZE		10040
#define NET_WSAECONNRESET	10054

// Windows: `err` is WSAGetLastError's value.
static inline int NetRecvNoPacketWinsock (int err)
{
    return err == NET_WSAEWOULDBLOCK
	|| err == NET_WSAEMSGSIZE
	|| err == NET_WSAECONNRESET;
}

// Windows: whether that failure used up something queued, so that more may be
// waiting behind it. Only an empty queue ends a read pass.
static inline int NetRecvSkippedWinsock (int err)
{
    return err == NET_WSAEMSGSIZE
	|| err == NET_WSAECONNRESET;
}

// POSIX: `err` is errno. EAGAIN and EWOULDBLOCK may differ; either means empty.
static inline int NetRecvNoPacketPosix (int err)
{
    return err == EAGAIN || err == EWOULDBLOCK;
}

#endif
