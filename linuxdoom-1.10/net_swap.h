// net_swap.h — the field-by-field byte swap a game packet takes on and off the wire.
//
// d_net.c checksums `netbuffer` in host byte order, but i_net.c sends a swapped
// copy and un-swaps it on arrival. Two peers agree only if that round trip
// gives back every byte the checksum covered, so a field either side forgets
// to copy breaks netplay. Kept here, not inline in PacketSend and PacketGet,
// so tests/net_checksum_test.cpp runs this code rather than a copy of it.
//
// Needs htonl, htons, ntohl and ntohs: include the platform's socket header
// (arpa/inet.h, or winsock2.h on Windows) before this one.
#ifndef NET_SWAP_H
#define NET_SWAP_H

#include "d_net.h"

// The packet `host` as it goes on the wire, into `wire`: header and
// host->numtics commands. The caller bounds numtics by BACKUPTICS.
static inline void NetPacketToWire (const doomdata_t* host, doomdata_t* wire)
{
    int c;

    wire->checksum = htonl(host->checksum);
    wire->player = host->player;
    wire->retransmitfrom = host->retransmitfrom;
    wire->starttic = host->starttic;
    wire->numtics = host->numtics;
    for (c = 0 ; c < host->numtics ; c++)
    {
	wire->cmds[c].forwardmove = host->cmds[c].forwardmove;
	wire->cmds[c].sidemove = host->cmds[c].sidemove;
	wire->cmds[c].angleturn = htons(host->cmds[c].angleturn);
	wire->cmds[c].consistancy = htons(host->cmds[c].consistancy);
	wire->cmds[c].chatchar = host->cmds[c].chatchar;
	wire->cmds[c].buttons = host->cmds[c].buttons;
    }
}

// The received header in `wire`, into `host`. Split from the commands so
// PacketGet can check host->numtics before any command is copied.
static inline void NetHeaderFromWire (const doomdata_t* wire, doomdata_t* host)
{
    host->checksum = ntohl(wire->checksum);
    host->player = wire->player;
    host->retransmitfrom = wire->retransmitfrom;
    host->starttic = wire->starttic;
    host->numtics = wire->numtics;
}

// The first host->numtics received commands in `wire`, into `host`. Call
// only after numtics has been checked against the array and the datagram.
static inline void NetCmdsFromWire (const doomdata_t* wire, doomdata_t* host)
{
    int c;

    for (c = 0 ; c < host->numtics ; c++)
    {
	host->cmds[c].forwardmove = wire->cmds[c].forwardmove;
	host->cmds[c].sidemove = wire->cmds[c].sidemove;
	host->cmds[c].angleturn = ntohs(wire->cmds[c].angleturn);
	host->cmds[c].consistancy = ntohs(wire->cmds[c].consistancy);
	host->cmds[c].chatchar = wire->cmds[c].chatchar;
	host->cmds[c].buttons = wire->cmds[c].buttons;
    }
}

#endif
