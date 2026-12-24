// net_bounds.h — DOOM-0386: how many tics a received datagram can actually hold.
//
// A game packet arrives from an unauthenticated UDP peer, so everything in it is
// untrusted (docs/standards/security.md). DOOM-0093 bounded the declared tic
// count against the cmds[] ARRAY, which stops the array overflow; it says nothing
// about whether the datagram carried that many commands. recvfrom's byte count
// lived in a local the copy loop then reused as its counter, so by the time
// anything could have compared them the count was gone.
//
// What that allowed: a 9-byte datagram declaring 12 tics passes the array check
// (12 <= BACKUPTICS) and the loop copies ~95 bytes of uninitialised stack into
// netbuffer->cmds, and from there into netcmds[][] as movement, buttons and
// consistancy. Not an out-of-bounds read -- the receive struct is fully
// allocated -- which is why a sanitizer does not see it and why the bound has to
// be written rather than discovered.
//
// Factored out here, rather than left inline in i_net.c, so tests can hold the
// boundary cases against it with no socket and no peer — the same reason
// save_bounds.h and wad_bounds.h exist.
#ifndef NET_BOUNDS_H
#define NET_BOUNDS_H

// Does a datagram of `received` bytes actually carry `numtics` commands, given a
// fixed header of `headersize` bytes and `cmdsize` bytes per command?
//
// The division is the point. Testing `headersize + numtics * cmdsize <= received`
// multiplies an attacker-controlled count and can wrap; dividing what is left
// after the header cannot.
// `static inline`, not plain `static`: two translation units include this header
// and each uses only one of the two predicates, so plain `static` warns about the
// other under -Wall.
static inline int NetPacketHoldsTics (int received, int numtics, int headersize, int cmdsize)
{
    if (headersize < 0 || cmdsize <= 0 || numtics < 0)
	return 0;
    if (received < headersize)
	return 0;
    return numtics <= (received - headersize) / cmdsize;
}

// DOOM-0401: does a doomcom's declared population fit the arrays the engine
// indexes with those counts? The two counts index arrays of DIFFERENT sizes:
// numnodes indexes nodeingame[MAXNETNODES], numplayers indexes
// playeringame[MAXPLAYERS], and MAXNETNODES is twice MAXPLAYERS.
//
// What that allowed: I_InitNetwork sets numplayers = numnodes and bounds only
// numnodes, so `-net 1 h1 h2 h3 h4 h5` reached D_CheckNetGame with numplayers
// of 6. Its fill loop then wrote playeringame[4] and [5], which in d_net.c's
// translation unit is the memory after a MAXPLAYERS-sized boolean array -- a
// write past the end of the array, from a plain command line.
//
// DOOM is a four-player game: players[], playeringame[], netcmds[] and the
// demo format are all MAXPLAYERS. So a larger population is refused rather
// than truncated -- dropping the extra hosts silently would start a game the
// operator did not ask for.
static inline int NetPopulationFits (int numnodes, int numplayers,
			      int maxnetnodes, int maxplayers)
{
    if (numnodes < 1 || numplayers < 1)
	return 0;
    if (numnodes > maxnetnodes)
	return 0;
    return numplayers <= maxplayers;
}

// Is `consoleplayer` one of the `numplayers` slots D_CheckNetGame marks in game?
//
// I_InitNetwork takes it from `-net <n>` as myargv[i+1][0]-'1' and nothing
// bounded it: `-net 9 host` gave 8 and `-net 0 host` gave -1, and from there it
// indexes players[], netcmds[] and playeringame[] (all MAXPLAYERS) on every
// tic -- G_BuildTiccmd writes a whole ticcmd_t through netcmds[consoleplayer].
// A number inside MAXPLAYERS but past the host list is refused too: that slot is
// never marked in game, so P_SetupLevel spawns no body for it and the renderer
// dereferences a NULL player mobj on the first frame.
static inline int NetConsolePlayerFits (int consoleplayer, int numplayers)
{
    return consoleplayer >= 0 && consoleplayer < numplayers;
}

// DOOM-0839: the slot `-net`'s player number names, from 0, or -1 when `text` is
// not a single digit from 1. Reading only the first character took an address
// given without a number as player 1 with no hosts.
static inline int NetPlayerNumber (const char* text)
{
    if (text[0] < '1' || text[0] > '9' || text[1])
	return -1;
    return text[0] - '1';
}

// DOOM-0665: the first tic NetUpdate resends to a node. A peer's retransmit
// request sets `resendto` from one byte, which ExpandTics can widen to a tic
// in the future or far in the past. NetUpdate sends maketic - resendto tics,
// and a count outside 0..backuptics ended the game with I_Error, so one
// forged packet stopped it for everyone. Clamped to the tics still held, which
// before tic `backuptics` start at tic 0, not below it (DOOM-0755).
static inline int NetResendStart (int resendto, int maketic, int backuptics)
{
    int oldest = maketic - backuptics > 0 ? maketic - backuptics : 0;

    if (resendto > maketic)
	return maketic;
    if (resendto < oldest)
	return oldest;
    return resendto;
}

// DOOM-0665: may a packet from `node` speak for `player`? The player field is
// the peer's own claim, and nothing tied it to the node it came from, so one
// peer could send commands, or a leave message, as another player. A node is
// bound to the first player it names, and a player to the first node naming
// it; after that a packet breaking either binding is dropped. -1 is unbound.
// The caller checks both indices are in range first.
static inline int NetNodeSpeaksFor (int* boundplayer, int* boundnode,
				    int node, int player)
{
    if (boundplayer[node] != -1)
	return boundplayer[node] == player;
    if (boundnode[player] != -1)
	return 0;
    boundplayer[node] = player;
    boundnode[player] = node;
    return 1;
}

// DOOM-0839: what reading the socket found, when it is not a node's packet.
#define NET_NO_PACKET	(-1)	// nothing waiting
#define NET_REJECTED	(-2)	// a datagram was read and refused
#define NET_MAX_SKIPS	64	// refused datagrams one call reads past

// Reads until a packet is accepted or nothing is waiting, so that junk from any
// host does not pass for an empty queue and starve the peers' packets behind
// it. It gives up after NET_MAX_SKIPS rejects, so a flood cannot stall a frame.
// `read` takes one datagram and returns its node, NET_NO_PACKET or
// NET_REJECTED; this returns the node, or NET_NO_PACKET.
static inline int NetFirstAccepted (int (*read) (void))
{
    int		i;
    int		node;

    for (i=0 ; i<NET_MAX_SKIPS ; i++)
    {
	node = read ();
	if (node != NET_REJECTED)
	    return node;
    }
    return NET_NO_PACKET;
}

// ExpandTics: a packet carries only the low byte of a tic number, and this
// widens it to a full tic near `maketic`. A byte within 64 of maketic's low
// byte stays in maketic's block of 256; one further above it is taken from the
// block before, and one further below from the block after. The three cases
// cover every value, so the result is always within 191 tics of maketic.
static inline int NetExpandTics (int low, int maketic)
{
    int delta = low - (maketic&0xff);

    if (delta >= -64 && delta <= 64)
	return (maketic&~0xff) + low;
    if (delta > 64)
	return (maketic&~0xff) - 256 + low;
    return (maketic&~0xff) + 256 + low;
}

#endif
