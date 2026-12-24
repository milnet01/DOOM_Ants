// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// $Log:$
//
// DESCRIPTION:
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: m_bbox.c,v 1.1 1997/02/03 22:45:10 b1 Exp $";

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <errno.h>

#ifdef _WIN32
// Windows has no BSD sockets; it uses Winsock2 (DOOM-0006). The handful of
// POSIX socket idioms this file needs are mapped onto their Winsock spellings
// below. Link against -lws2_32 and call WSAStartup before the first socket use.
// winsock2.h transitively typedefs `boolean` (unsigned char) via the Windows
// RPC headers, clashing with DOOM's enum `boolean`; this file never uses the
// Windows one, so rename it out of the way across just these includes.
#define boolean win_rpc_boolean
#include <winsock2.h>
#include <ws2tcpip.h>
#undef boolean
#define socket_errno        WSAGetLastError()
// DOOM-0756: not EWOULDBLOCK -- mingw's errno.h defines it as the CRT's 140,
// while Winsock reports WSAEWOULDBLOCK (10035). net_errno.h says why.
#define NET_RECV_NO_PACKET(err)	NetRecvNoPacketWinsock (err)
#include "net_errno.h"
_Static_assert (NET_WSAEWOULDBLOCK == WSAEWOULDBLOCK
		&& NET_WSAEMSGSIZE == WSAEMSGSIZE
		&& NET_WSAECONNRESET == WSAECONNRESET,
		"net_errno.h's Winsock codes match winsock2.h");
#ifndef IPPORT_USERRESERVED         // BSD netinet/in.h has this; Winsock doesn't
#define IPPORT_USERRESERVED 5000
#endif
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/ioctl.h>
#define socket_errno        errno
#define NET_RECV_NO_PACKET(err)	NetRecvNoPacketPosix (err)
#include "net_errno.h"
#endif

#include <stddef.h>		// offsetof, for the packet-length check

// DOOM-0404: describe the error the SOCKET call reported, not errno.
//
// The no-packet test in PacketGet was already Winsock-aware (socket_errno),
// but every message beside it read strerror(errno). Winsock does not set errno,
// so on Windows those printed whatever unrelated value the CRT happened to hold
// -- a network failure reporting itself as "No such file or directory", or as
// success. Pair each message with socket_errno through this.
#ifdef _WIN32
static const char* socket_strerror (int err)
{
    // Winsock codes are not CRT errnos, so strerror cannot name them.
    // FormatMessage can; it is the documented route for WSAGetLastError.
    static char buf[256];
    DWORD n = FormatMessageA (FORMAT_MESSAGE_FROM_SYSTEM
			      | FORMAT_MESSAGE_IGNORE_INSERTS,
			      NULL, (DWORD)err,
			      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			      buf, sizeof(buf), NULL);
    if (n == 0)
    {
	// No text for this code; the number is still the useful fact.
	snprintf (buf, sizeof(buf), "Winsock error %d", err);
	return buf;
    }
    // FormatMessage leaves a trailing CRLF that would break the I_Error line.
    while (n > 0 && (buf[n-1] == '\r' || buf[n-1] == '\n'))
	buf[--n] = '\0';
    return buf;
}
#else
#define socket_strerror(err)  strerror(err)
#endif

#include "net_bounds.h"
#include "i_system.h"
#include "d_event.h"
#include "d_net.h"
#include "net_swap.h"
#include "m_argv.h"

#include "doomstat.h"

#ifdef __GNUG__
#pragma implementation "i_net.h"
#endif
#include "i_net.h"





// DOOM-0434: id hand-rolled ntohl/ntohs/htonl/htons here -- its own comment was
// "For some odd reason..." -- and off-Windows they are now deleted in favour of
// the system's, which <netinet/in.h> and <arpa/inet.h> above already declare.
// Winsock supplies its own on Windows (DOOM-0006), so that half never had them.
//
// Removed because they COLLIDE at -O2: glibc defines these as macros only under
// __OPTIMIZE__, so the redefinition is invisible at -O0 and four warnings at -O2.
// They were also the platform-width trap this codebase keeps hitting -- the
// hand-rolled ntohl yielded `unsigned long`, which is 64-bit here and 32-bit on
// Windows, where the system's yields a uint32_t on both. The swap's value is the
// same either way; the type was not. glibc's compile to a single bswap.

void	NetSend (void);
boolean NetListen (void);


//
// NETWORKING
//

int	DOOMPORT =	(IPPORT_USERRESERVED +0x1d );

int			sendsocket;
int			insocket;

struct	sockaddr_in	sendaddress[MAXNETNODES];

void	(*netget) (void);
void	(*netsend) (void);


//
// UDPsocket
//
int UDPsocket (void)
{
    int	s;
	
    // allocate a socket. Close-on-exec where there is one, so the game-select
    // relaunch (D_RelaunchWithIwad) does not hand the bound port to the new
    // engine, which then could not bind it.
#ifdef SOCK_CLOEXEC
    s = socket (PF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
#else
    s = socket (PF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (s<0)
	I_Error ("can't create socket: %s", socket_strerror(socket_errno));
		
    return s;
}

//
// BindToLocalPort: `port` in host order, as -port gives it.
//
void
BindToLocalPort
( int	s,
  int	port )
{
    int			v;
    struct sockaddr_in	address;
	
    memset (&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons (port);
			
    v = bind (s, (void *)&address, sizeof(address));
    if (v == -1)
	I_Error ("BindToPort: bind: %s", socket_strerror(socket_errno));
}


//
// PacketSend
//
void PacketSend (void)
{
    doomdata_t	sw;
				
    NetPacketToWire (netbuffer, &sw);	// byte swap (net_swap.h)
		
    // Vanilla ignored a failed send (a lost packet is retransmitted).
    (void) sendto (sendsocket , (const char *)&sw, doomcom->datalength
		,0,(void *)&sendaddress[doomcom->remotenode]
		,sizeof(sendaddress[doomcom->remotenode]));

}


//
// PacketGet
//
void PacketGet (void)
{
    int			i;
    int			received;	// recvfrom's byte count
    struct sockaddr_in	fromaddress;
    socklen_t			fromlen;
    doomdata_t		sw;
				
    fromlen = sizeof(fromaddress);
    received = recvfrom (insocket, (char *)&sw, sizeof(sw), 0
			 , (struct sockaddr *)&fromaddress, &fromlen );
    if (received == -1 )
    {
	if (!NET_RECV_NO_PACKET (socket_errno))
	    I_Error ("GetPacket: %s", socket_strerror(socket_errno));
#ifdef _WIN32
	// A datagram too big, or a peer's port not open yet, is not an empty
	// queue.
	doomcom->remotenode = NetRecvSkippedWinsock (socket_errno)
	    ? NET_REJECTED : NET_NO_PACKET;
#else
	doomcom->remotenode = NET_NO_PACKET;
#endif
	return;
    }

    // id's debug print, kept: the first packet's length and leading bytes,
    // once per run.
    {
	static int first=1;
	if (first)
	{
	    // Only bytes that arrived: a packet shorter than 8 leaves the rest of sw unset.
	    int w[2];
	    if (received >= (int)sizeof w)
	    {
		memcpy (w, &sw, sizeof w);
		printf ("len=%d:p=[0x%x 0x%x] \n", received, w[0], w[1]);
	    }
	    else
		printf ("len=%d\n", received);
	}
	first = 0;
    }

    // find remote node number. Not from node 0, this machine: its address
    // was never set, so a packet from 0.0.0.0 would pass as the local player.
    for (i=1 ; i<doomcom->numnodes ; i++)
	if ( fromaddress.sin_addr.s_addr == sendaddress[i].sin_addr.s_addr )
	    break;

    if (i == doomcom->numnodes)
    {
	// packet is not from one of the players (new game broadcast)
	doomcom->remotenode = NET_REJECTED;
	return;
    }
	
    doomcom->remotenode = i;			// good packet from a game player
    doomcom->datalength = received;
	
    NetHeaderFromWire (&sw, netbuffer);	// byte swap (net_swap.h)

    // DOOM-0093: numtics is an attacker-controlled byte (0-255) but cmds[] holds
    // only BACKUPTICS entries -- a larger value overflows netbuffer->cmds (and
    // over-reads sw.cmds). Drop the malformed packet.
    if (netbuffer->numtics > BACKUPTICS)
    {
	doomcom->remotenode = NET_REJECTED;
	return;
    }

    // Drop a packet that holds fewer bytes than its numtics declares, or the
    // missing commands would be copied from uninitialised stack.
    if (!NetPacketHoldsTics (received, netbuffer->numtics,
			     (int)offsetof(doomdata_t, cmds),
			     (int)sizeof(sw.cmds[0])))
    {
	doomcom->remotenode = NET_REJECTED;
	return;
    }

    NetCmdsFromWire (&sw, netbuffer);
}



//
// I_InitNetwork
//
void I_InitNetwork (void)
{
    int			i;
    int			p;
    struct hostent*	hostentry;	// host information entry
	
    doomcom = malloc (sizeof (*doomcom) );
    if (!doomcom)
	I_Error ("I_InitNetwork: failed to allocate doomcom");
    memset (doomcom, 0, sizeof(*doomcom) );
    
    // set up for network
    i = M_CheckParm ("-dup");
    if (i && i< myargc-1)
    {
	doomcom->ticdup = atoi (myargv[i+1]);
	if (doomcom->ticdup < 1)
	    doomcom->ticdup = 1;
	if (doomcom->ticdup > 9)
	    doomcom->ticdup = 9;
    }
    else
	doomcom-> ticdup = 1;
	
    if (M_CheckParm ("-extratic"))
	doomcom-> extratics = 1;
    else
	doomcom-> extratics = 0;
		
    p = M_CheckParm ("-port");
    if (p && p<myargc-1)
    {
	DOOMPORT = atoi (myargv[p+1]);
	if (DOOMPORT < 1 || DOOMPORT > 65535)
	    I_Error ("I_InitNetwork: -port takes 1 to 65535, not %s", myargv[p+1]);
	printf ("using alternate port %i\n",DOOMPORT);
    }
    
    // parse network game options,
    //  -net <consoleplayer> <host> <host> ...
    i = M_CheckParm ("-net");
    if (!i)
    {
	// single player game
	netgame = false;
	doomcom->id = DOOMCOM_ID;
	doomcom->numplayers = doomcom->numnodes = 1;
	doomcom->deathmatch = false;
	doomcom->consoleplayer = 0;
	return;
    }

    // DOOM-0386: -dup and -port are both bounded against myargc below; -net was
    // not, so `doom -net` with nothing after it dereferenced myargv[myargc].
    // After a response file d_main.c leaves that tail unfilled, so it is a wild
    // pointer rather than the NULL the standard guarantees at argv[argc].
    if (i >= myargc-1)
	I_Error ("I_InitNetwork: -net needs a player number, "
		 "e.g. -net 1 <host> ...");

    netsend = PacketSend;
    netget = PacketGet;
    netgame = true;

#ifdef _WIN32
    {
	// Winsock must be started before any socket / gethostbyname call.
	WSADATA wsadata;
	if (WSAStartup (MAKEWORD(2,2), &wsadata) != 0)
	    I_Error ("I_InitNetwork: WSAStartup failed");
    }
#endif

    // parse player number and host list
    doomcom->consoleplayer = NetPlayerNumber (myargv[i+1]);
    if (doomcom->consoleplayer < 0)
	I_Error ("I_InitNetwork: -net needs a player number before the hosts, "
		 "e.g. -net 1 <host> ...; got %s", myargv[i+1]);

    doomcom->numnodes = 1;	// this node for sure
	
    i++;
    while (++i < myargc && myargv[i][0] != '-')
    {
	// DOOM-0254: sendaddress[] holds MAXNETNODES entries; vanilla let the
	// host list run on past it. This bounds sendaddress[] and nodeingame[],
	// both MAXNETNODES-sized -- and NOT playeringame[], which is MAXPLAYERS
	// and is half as long. D_CheckNetGame bounds that one (DOOM-0401).
	if (doomcom->numnodes >= MAXNETNODES)
	    I_Error ("I_InitNetwork: more than %d nodes in the -net host list",
		     MAXNETNODES);

	sendaddress[doomcom->numnodes].sin_family = AF_INET;
	sendaddress[doomcom->numnodes].sin_port = htons(DOOMPORT);
	if (myargv[i][0] == '.')
	{
	    sendaddress[doomcom->numnodes].sin_addr.s_addr 
		= inet_addr (myargv[i]+1);
	    if (sendaddress[doomcom->numnodes].sin_addr.s_addr == INADDR_NONE)
		I_Error ("I_InitNetwork: %s is not an IPv4 address", myargv[i]+1);
	}
	else
	{
	    hostentry = gethostbyname (myargv[i]);
	    if (!hostentry)
		I_Error ("gethostbyname: couldn't find %s", myargv[i]);
	    if (hostentry->h_addrtype != AF_INET
		|| hostentry->h_length != (int)sizeof (struct in_addr))
		I_Error ("gethostbyname: %s has no IPv4 address", myargv[i]);
	    memcpy (&sendaddress[doomcom->numnodes].sin_addr,
		    hostentry->h_addr_list[0], sizeof (struct in_addr));
	}
	doomcom->numnodes++;
    }
	
    doomcom->id = DOOMCOM_ID;
    doomcom->numplayers = doomcom->numnodes;
    
    // build message to receive
    insocket = UDPsocket ();
    BindToLocalPort (insocket,DOOMPORT);
    {
	// Non-blocking, or PacketGet would wait for a packet every tic.
#ifdef _WIN32
	u_long nonblock = 1;
	if (ioctlsocket (insocket, FIONBIO, &nonblock) != 0)
#else
	int nonblock = 1;
	if (ioctl (insocket, FIONBIO, &nonblock) != 0)
#endif
	    I_Error ("I_InitNetwork: cannot make the socket non-blocking: %s",
		     socket_strerror (socket_errno));
    }

    sendsocket = UDPsocket ();
}


void I_NetCmd (void)
{
    if (doomcom->command == CMD_SEND)
    {
	netsend ();
    }
    else if (doomcom->command == CMD_GET)
    {
	netget ();
    }
    else
	I_Error ("Bad net cmd: %i\n",doomcom->command);
}

