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
//	DOOM Network game communication and protocol,
//	all OS independent parts.
//
//-----------------------------------------------------------------------------


static const char rcsid[] __attribute__((used)) = "$Id: d_net.c,v 1.3 1997/02/03 22:01:47 b1 Exp $";


#include <stddef.h>		// offsetof
#include "m_argv.h"
#include "m_menu.h"
#include "i_system.h"
#include "i_video.h"
#include "i_net.h"
#include "g_game.h"
#include "doomdef.h"
#include "doomstat.h"

#include "net_checksum.h"
#include "net_bounds.h"
#include "net_setup.h"

#define	NCMD_EXIT		0x80000000
#define	NCMD_RETRANSMIT		0x40000000
#define	NCMD_SETUP		0x20000000
#define	NCMD_KILL		0x10000000	// kill game
#define	NCMD_CHECKSUM	 	NET_CHECKSUM_MASK  // DOOM-0256: net_checksum.h owns it

 
doomcom_t*	doomcom;	
doomdata_t*	netbuffer;		// points inside doomcom


//
// NETWORKING
//
// gametic is the tic about to (or currently being) run
// maketic is the tick that hasn't had control made for it yet
// nettics[] has the maketics for all players 
//
// a gametic cannot be run until nettics[] > gametic for all players
//
#define	RESENDCOUNT	10
#define	PL_DRONE	0x80	// bit flag in doomdata->player

ticcmd_t	localcmds[BACKUPTICS];

ticcmd_t        netcmds[MAXPLAYERS][BACKUPTICS];
int         	nettics[MAXNETNODES];
boolean		nodeingame[MAXNETNODES];		// set false as nodes leave game
boolean		remoteresend[MAXNETNODES];		// set when local needs tics
int		resendto[MAXNETNODES];			// set when remote needs tics
int		resendcount[MAXNETNODES];

int		nodeforplayer[MAXPLAYERS];

// DOOM-0665: which player each node speaks for, and back; -1 is unbound.
// Kept apart from nodeforplayer, which TryRunTics indexes nettics[] with and
// so must never hold -1. net_bounds.h's NetNodeSpeaksFor holds the rule.
static int	boundplayer[MAXNETNODES];
static int	boundnode[MAXPLAYERS];

boolean		netkeeps1997;

int             maketic;
int		skiptics;
int		ticdup;		
int		maxsend;	// BACKUPTICS/(2*ticdup)-1


void D_ProcessEvents (void); 
void G_BuildTiccmd (ticcmd_t *cmd); 
void D_RunTic (void);
 
boolean		reboundpacket;
doomdata_t	reboundstore;



//
//
//
int NetbufferSize (void)
{
    return (int)(offsetof (doomdata_t, cmds)
		 + netbuffer->numtics * sizeof (netbuffer->cmds[0]));
}

//
// Checksum 
//
unsigned NetbufferChecksum (void)
{
    // net_checksum.h sums the bytes of netbuffer, which is in host order at
    // both ends, so peers of different endianness disagree; every platform
    // this project ships is little-endian. HGetPacket has already checked
    // that datalength equals NetbufferSize(), so every byte read arrived.
    // History: docs/history/game-loop-net.md.
    return NetDoomdataChecksum (netbuffer, NetbufferSize ());
}

//
//
//
int ExpandTics (int low)
{
    return NetExpandTics (low, maketic);
}



//
// HSendPacket
//
void
HSendPacket
 (int	node,
  int	flags )
{
    netbuffer->checksum = NetbufferChecksum () | flags;

    if (!node)
    {
	reboundstore = *netbuffer;
	reboundpacket = true;
	return;
    }

    if (demoplayback)
	return;

    if (!netgame)
	I_Error ("Tried to transmit to another node");
		
    doomcom->command = CMD_SEND;
    doomcom->remotenode = node;
    doomcom->datalength = NetbufferSize ();
	
    if (debugfile)
    {
	int		i;
	int		realretrans;
	if (netbuffer->checksum & NCMD_RETRANSMIT)
	    realretrans = ExpandTics (netbuffer->retransmitfrom);
	else
	    realretrans = -1;

	fprintf (debugfile,"send (%i + %i, R %i) [%i] ",
		 ExpandTics(netbuffer->starttic),
		 netbuffer->numtics, realretrans, doomcom->datalength);
	
	for (i=0 ; i<doomcom->datalength ; i++)
	    fprintf (debugfile,"%i ",((byte *)netbuffer)[i]);

	fprintf (debugfile,"\n");
    }

    I_NetCmd ();
}

// One datagram off the socket, for HGetPacket: its node with netbuffer filled,
// NET_NO_PACKET, or NET_REJECTED.
static int ReadPacket (void)
{
    doomcom->command = CMD_GET;
    I_NetCmd ();

    if (doomcom->remotenode < 0)
	return doomcom->remotenode;

    if (doomcom->datalength != NetbufferSize ())
    {
	if (debugfile)
	    fprintf (debugfile,"bad packet length %i\n",doomcom->datalength);
	return NET_REJECTED;
    }

    if (NetbufferChecksum () != (netbuffer->checksum&NCMD_CHECKSUM) )
    {
	if (debugfile)
	    fprintf (debugfile,"bad packet checksum\n");
	return NET_REJECTED;
    }

    return doomcom->remotenode;
}

//
// HGetPacket
// Returns false if no packet is waiting
//
boolean HGetPacket (void)
{	
    if (reboundpacket)
    {
	*netbuffer = reboundstore;
	doomcom->remotenode = 0;
	reboundpacket = false;
	return true;
    }

    if (!netgame)
	return false;

    if (demoplayback)
	return false;
		
    if (NetFirstAccepted (ReadPacket) == NET_NO_PACKET)
	return false;

    if (debugfile)
    {
	int		realretrans;
	int	i;
			
	if (netbuffer->checksum & NCMD_SETUP)
	    fprintf (debugfile,"setup packet\n");
	else
	{
	    if (netbuffer->checksum & NCMD_RETRANSMIT)
		realretrans = ExpandTics (netbuffer->retransmitfrom);
	    else
		realretrans = -1;
	    
	    fprintf (debugfile,"get %i = (%i + %i, R %i)[%i] ",
		     doomcom->remotenode,
		     ExpandTics(netbuffer->starttic),
		     netbuffer->numtics, realretrans, doomcom->datalength);

	    for (i=0 ; i<doomcom->datalength ; i++)
		fprintf (debugfile,"%i ",((byte *)netbuffer)[i]);
	    fprintf (debugfile,"\n");
	}
    }
    return true;	
}


//
// GetPackets
//
char    exitmsg[80];

void GetPackets (void)
{
    int		netconsole;
    int		netnode;
    ticcmd_t	*src, *dest;
    int		realend;
    int		realstart;
				 
    while ( HGetPacket() )
    {
	if (netbuffer->checksum & NCMD_SETUP)
	    continue;		// extra setup packet
			
	netconsole = netbuffer->player & ~PL_DRONE;
	netnode = doomcom->remotenode;

	// DOOM-0093: player is an attacker-controlled byte; masking PL_DRONE leaves
	// 0-127, but netconsole indexes MAXPLAYERS-sized arrays (playeringame,
	// nodeforplayer, netcmds). Drop packets naming a bogus player.
	if (netconsole < 0 || netconsole >= MAXPLAYERS)
	    continue;

	// DOOM-0665: before anything acts on the player field, even a leave.
	if (!NetNodeSpeaksFor (boundplayer, boundnode, netnode, netconsole))
	    continue;
	
	// to save bytes, only the low byte of tic numbers are sent
	// Figure out what the rest of the bytes are
	realstart = ExpandTics (netbuffer->starttic);		
	realend = (realstart+netbuffer->numtics);
	
	// check for exiting the game
	if (netbuffer->checksum & NCMD_EXIT)
	{
	    if (!nodeingame[netnode])
		continue;
	    nodeingame[netnode] = false;
	    playeringame[netconsole] = false;
	    strcpy (exitmsg, "Player 1 left the game");
	    exitmsg[7] += netconsole;	// [7] is the '1' of "Player 1"
	    players[consoleplayer].message = exitmsg;
	    if (demorecording)
		G_CheckDemoStatus ();
	    continue;
	}
	
	// DOOM-0707: the kill flag was for id's external DOS driver. No peer
	// of ours sends it, and over UDP any peer could, so drop the packet.
	if (netbuffer->checksum & NCMD_KILL)
	    continue;

	nodeforplayer[netconsole] = netnode;
	
	// check for retransmit request
	if ( resendcount[netnode] <= 0 
	     && (netbuffer->checksum & NCMD_RETRANSMIT) )
	{
	    resendto[netnode] = ExpandTics(netbuffer->retransmitfrom);
	    if (debugfile)
		fprintf (debugfile,"retransmit from %i\n", resendto[netnode]);
	    resendcount[netnode] = RESENDCOUNT;
	}
	else if (resendcount[netnode] > 0)	// at 0 it would count down forever
	    resendcount[netnode]--;
	
	// check for out of order / duplicated packet		
	if (realend == nettics[netnode])
	    continue;
			
	if (realend < nettics[netnode])
	{
	    if (debugfile)
		fprintf (debugfile,
			 "out of order packet (%i + %i)\n" ,
			 realstart,netbuffer->numtics);
	    continue;
	}
	
	// check for a missed packet
	if (realstart > nettics[netnode])
	{
	    // stop processing until the other system resends the missed tics
	    if (debugfile)
		fprintf (debugfile,
			 "missed tics from %i (%i - %i)\n",
			 netnode, realstart, nettics[netnode]);
	    remoteresend[netnode] = true;
	    continue;
	}

	// update command store from the packet
        {
	    int		start;

	    remoteresend[netnode] = false;
		
	    start = nettics[netnode] - realstart;		
	    src = &netbuffer->cmds[start];

	    while (nettics[netnode] < realend)
	    {
		dest = &netcmds[netconsole][nettics[netnode]%BACKUPTICS];
		nettics[netnode]++;
		*dest = *src;
		src++;
	    }
	}
    }
}


//
// NetUpdate
// Builds ticcmds for console player,
// sends out a packet
//
// The tic clock, I_GetTime ()/ticdup, as NetUpdate last read it; the next call
// makes a ticcmd for each clock tic since. TryRunTics winds it back one tic so
// a node falling behind the key player makes one ticcmd extra and catches up.
int      netupdatetime;

void NetUpdate (void)
{
    int             nowtime;
    int             newtics;
    int				i,j;
    int				realstart;
    int				gameticdiv;
    
    // check time
    nowtime = I_GetTime ()/ticdup;
    newtics = nowtime - netupdatetime;
    netupdatetime = nowtime;
	
    if (newtics <= 0) 	// nothing new to update
	goto listen; 

    if (skiptics <= newtics)
    {
	newtics -= skiptics;
	skiptics = 0;
    }
    else
    {
	skiptics -= newtics;
	newtics = 0;
    }
	
		
    netbuffer->player = consoleplayer;
    
    // build new ticcmds for console player
    gameticdiv = gametic/ticdup;
    for (i=0 ; i<newtics ; i++)
    {
	I_StartTic ();
	D_ProcessEvents ();
	if (maketic - gameticdiv >= BACKUPTICS/2-1)
	    break;          // can't hold any more
	
	//printf ("mk:%i ",maketic);
	G_BuildTiccmd (&localcmds[maketic%BACKUPTICS]);
	maketic++;
    }


    if (singletics)
	return;         // singletic update is synchronous
    
    // send the packet to the other nodes
    for (i=0 ; i<doomcom->numnodes ; i++)
	if (nodeingame[i])
	{
	    // DOOM-0665: resendto may come from a peer's request; see
	    // NetResendStart. The I_Error below can no longer fire.
	    realstart = NetResendStart (resendto[i], maketic, BACKUPTICS);
	    netbuffer->starttic = realstart;
	    netbuffer->numtics = maketic - realstart;
	    if (netbuffer->numtics > BACKUPTICS)
		I_Error ("NetUpdate: netbuffer->numtics > BACKUPTICS");

	    resendto[i] = maketic - doomcom->extratics;

	    for (j=0 ; j< netbuffer->numtics ; j++)
		netbuffer->cmds[j] = 
		    localcmds[(realstart+j)%BACKUPTICS];
					
	    if (remoteresend[i])
	    {
		netbuffer->retransmitfrom = nettics[i];
		HSendPacket (i, NCMD_RETRANSMIT);
	    }
	    else
	    {
		netbuffer->retransmitfrom = 0;
		HSendPacket (i, 0);
	    }
	}
    
    // listen for other packets
  listen:
    GetPackets ();
}



// A net start still waiting after this long gives up. Long enough for every
// player to start their copy; short enough that a forgotten wait ends.
#define NETSTART_TIMEOUT_MINUTES	5

static int	netstartbegan;	// I_GetTime when D_ArbitrateNetStart began

//
// CheckAbort
//
void CheckAbort (void)
{
    event_t *ev;
    int		stoptic;
	
    stoptic = I_GetTime () + 2; 
    while (I_GetTime() < stoptic) 
	I_StartTic (); 
	
    I_StartTic ();
    for ( ; eventtail != eventhead
	      ; eventtail = (eventtail + 1)&(MAXEVENTS-1) )
    { 
	ev = &events[eventtail]; 
	if (ev->type == ev_keydown && ev->data1 == KEY_ESCAPE)
	    I_Error ("Network game synchronization aborted.");
    } 

    // No window exists yet, so I_StartTic reads no events and never sees the
    // quit SDL makes of SIGTERM or Ctrl-C (DOOM-0711).
    if (I_QuitRequested ())
	I_Error ("Network game synchronization aborted: quit requested.");
    if (I_GetTime () - netstartbegan >= NETSTART_TIMEOUT_MINUTES*60*TICRATE)
	I_Error ("Network game synchronization timed out after %d minutes.",
		 NETSTART_TIMEOUT_MINUTES);
}


//
// D_ArbitrateNetStart
//
void D_ArbitrateNetStart (void)
{
    int		i;
    boolean	gotinfo[MAXNETNODES];
	
    autostart = true;
    memset (gotinfo,0,sizeof(gotinfo));
    netstartbegan = I_GetTime ();
	
    if (doomcom->consoleplayer)
    {
	// listen for setup info from key player
	printf ("listening for network start info...\n");
	while (1)
	{
	    CheckAbort ();
	    if (!HGetPacket ())
		continue;
	    if (netbuffer->checksum & NCMD_SETUP)
	    {
		// The setup packet reuses the tic fields; the key player's
		// loop below says how.
		if (netbuffer->player != VERSION)
		    I_Error ("Different DOOM versions cannot play a net game!");
		startskill = NetStartSkill (netbuffer->retransmitfrom);
		netkeeps1997 = NetStartKeeps1997 (netbuffer->retransmitfrom);
		deathmatch = (netbuffer->retransmitfrom & 0xc0) >> 6;
		nomonsters = (netbuffer->retransmitfrom & 0x20) > 0;
		respawnparm = (netbuffer->retransmitfrom & 0x10) > 0;
		startmap = NetStartMap (netbuffer->starttic);
		startepisode = NetStartEpisode (netbuffer->starttic);
		return;
	    }
	}
    }
    else
    {
	// key player, send the setup info. G_RecordDemo has not run yet, so
	// ask the command line whether this machine records.
	i = M_CheckParm ("-record");
	netkeeps1997 = i && i < myargc-1;
	printf ("sending network start info...\n");
	do
	{
	    CheckAbort ();
	    // A setup packet carries no tics, so its fields carry the game:
	    // retransmitfrom = net_setup.h's skill and 1997-rules flag (bits
	    // 0-3), respawn (0x10), nomonsters (0x20) and deathmatch (bits
	    // 6-7); starttic = net_setup.h's episode and map;
	    // player = VERSION, so different builds refuse each other.
	    for (i=0 ; i<doomcom->numnodes ; i++)
	    {
		netbuffer->retransmitfrom = NetStartPackSkill (startskill, netkeeps1997);
		if (deathmatch)
		    netbuffer->retransmitfrom |= (deathmatch<<6);
		if (nomonsters)
		    netbuffer->retransmitfrom |= 0x20;
		if (respawnparm)
		    netbuffer->retransmitfrom |= 0x10;
		netbuffer->starttic = NetStartPack (startepisode, startmap);
		netbuffer->player = VERSION;
		netbuffer->numtics = 0;
		HSendPacket (i, NCMD_SETUP);
	    }

	    // At most 10 replies a pass, so CheckAbort still runs. A reply's
	    // player byte names its sender; bounded before it indexes gotinfo.
	    for(i = 10 ; i  &&  HGetPacket(); --i)
	    {
		if((netbuffer->player&0x7f) < MAXNETNODES)
		    gotinfo[netbuffer->player&0x7f] = true;
	    }

	    for (i=1 ; i<doomcom->numnodes ; i++)
		if (!gotinfo[i])
		    break;
	} while (i < doomcom->numnodes);
    }
}

//
// D_CheckNetGame
// Works out player numbers among the net participants
//
extern	int			viewangleoffset;

void D_CheckNetGame (void)
{
    int             i;
	
    for (i=0 ; i<MAXNETNODES ; i++)
    {
	nodeingame[i] = false;
       	nettics[i] = 0;
	remoteresend[i] = false;	// set when local needs tics
	resendto[i] = 0;		// which tic to start sending
	boundplayer[i] = -1;		// DOOM-0665: bound by the first packet
    }
    for (i=0 ; i<MAXPLAYERS ; i++)
	boundnode[i] = -1;
	
    // I_InitNetwork sets doomcom and netgame
    I_InitNetwork ();
    if (doomcom->id != DOOMCOM_ID)
	I_Error ("Doomcom buffer invalid!");
    
    netbuffer = &doomcom->data;

    // DOOM-0401: the two counts index arrays of different sizes, and the fill
    // loops below trust both. numplayers comes straight from the host-list
    // length in I_InitNetwork, so without this `-net 1` with five hosts wrote
    // playeringame[] past its end. net_bounds.h carries the reasoning.
    if (!NetPopulationFits (doomcom->numnodes, doomcom->numplayers,
			    MAXNETNODES, MAXPLAYERS))
	I_Error ("D_CheckNetGame: %d node(s) and %d player(s) -- DOOM supports "
		 "at most %d players on %d nodes",
		 doomcom->numnodes, doomcom->numplayers,
		 MAXPLAYERS, MAXNETNODES);

    // `-net <n>` picks this slot and I_InitNetwork took it unbounded, so
    // `-net 9` indexed players[8] and netcmds[8] every tic. Command-line input
    // is a trust boundary (security.md); net_bounds.h carries the reasoning.
    if (!NetConsolePlayerFits (doomcom->consoleplayer, doomcom->numplayers))
	I_Error ("D_CheckNetGame: player %d is not one of the %d player(s) in "
		 "this game -- `-net` takes 1 to %d here",
		 doomcom->consoleplayer + 1, doomcom->numplayers,
		 doomcom->numplayers);

    consoleplayer = displayplayer = doomcom->consoleplayer;
    if (netgame)
	D_ArbitrateNetStart ();

    printf ("startskill %i  deathmatch: %i  startmap: %i  startepisode: %i\n",
	    startskill, deathmatch, startmap, startepisode);
	
    // read values out of doomcom
    ticdup = doomcom->ticdup;
    maxsend = BACKUPTICS/(2*ticdup)-1;
    if (maxsend<1)
	maxsend = 1;
			
    for (i=0 ; i<doomcom->numplayers ; i++)
	playeringame[i] = true;
    for (i=0 ; i<doomcom->numnodes ; i++)
	nodeingame[i] = true;
	
    printf ("player %i of %i (%i nodes)\n",
	    consoleplayer+1, doomcom->numplayers, doomcom->numnodes);

}


//
// D_QuitNetGame
// Called before quitting to leave a net game
// without hanging the other players
//
void D_QuitNetGame (void)
{
    int             i, j;

    if (netgame && usergame && consoleplayer != -1 && !demoplayback)
    {
	// send a bunch of packets for security
	netbuffer->player = consoleplayer;
	netbuffer->numtics = 0;
	for (i=0 ; i<4 ; i++)
	{
	    for (j=1 ; j<doomcom->numnodes ; j++)
		if (nodeingame[j])
		    HSendPacket (j, NCMD_EXIT);
	    I_WaitVBL (1);
	}
    }

    // After the packets, which HSendPacket logs here, and forgotten once closed:
    // I_Error and I_Quit can both reach this.
    if (debugfile)
    {
	fclose (debugfile);
	debugfile = NULL;
    }
}



//
// TryRunTics
//
void TryRunTics (void)
{
    int		i;
    int		lowtic;
    int		entertic;
    static int	oldentertics;
    static int	frameon;
    static int	frameskip[4];	// was this machine ahead, last four frames
    static int	oldnettics;
    int		realtics;
    int		availabletics;
    int		counts;
    
    // get real tics		
    entertic = I_GetTime ()/ticdup;
    realtics = entertic - oldentertics;
    oldentertics = entertic;
    
    // get available tics
    NetUpdate ();
	
    lowtic = MAXINT;
    for (i=0 ; i<doomcom->numnodes ; i++)
    {
	if (nodeingame[i])
	{
	    if (nettics[i] < lowtic)
		lowtic = nettics[i];
	}
    }
    availabletics = lowtic - gametic/ticdup;
    
    // decide how many tics to run
    if (realtics < availabletics-1)
	counts = realtics+1;
    else if (realtics < availabletics)
	counts = realtics;
    else
	counts = availabletics;
    
    if (counts < 1)
	counts = 1;
		
    frameon++;

    if (debugfile)
	fprintf (debugfile,
		 "=======real: %i  avail: %i  game: %i\n",
		 realtics, availabletics,counts);

    if (!demoplayback)
    {	
	// Keep pace with the key player, the first player in the game. Node 0
	// is this machine. Level with it or behind, NetUpdate makes one tic
	// sooner; ahead of it on four frames running, it skips one.
	for (i=0 ; i<MAXPLAYERS ; i++)
	    if (playeringame[i])
		break;
	if (consoleplayer == i)
	{
	    // the key player does not adapt
	}
	else
	{
	    if (nettics[0] <= nettics[nodeforplayer[i]])
	    {
		netupdatetime--;
		// printf ("-");
	    }
	    frameskip[frameon&3] = (oldnettics > nettics[nodeforplayer[i]]);
	    oldnettics = nettics[0];
	    if (frameskip[0] && frameskip[1] && frameskip[2] && frameskip[3])
	    {
		skiptics = 1;
		// printf ("+");
	    }
	}
    }// !demoplayback
	
    // wait for new tics if needed
    while (lowtic < gametic/ticdup + counts)	
    {
	NetUpdate ();   
	lowtic = MAXINT;
	
	for (i=0 ; i<doomcom->numnodes ; i++)
	    if (nodeingame[i] && nettics[i] < lowtic)
		lowtic = nettics[i];
	
	if (lowtic < gametic/ticdup)
	    I_Error ("TryRunTics: lowtic < gametic");
				
	// don't stay in here forever -- give the menu a chance to work
	if (I_GetTime ()/ticdup - entertic >= 20)
	{
	    M_Ticker ();
	    return;
	} 

	// Yield rather than spin while the next tic is not due: Classic, net
	// and demo play present once per tic, so this loop otherwise held one
	// core at 100% for most of every 28.6 ms tic. 1 ms is well inside a
	// tic, so the tic still runs on time.
	if (lowtic < gametic/ticdup + counts)
	    I_Sleep (1);
    }
    
    // run the count * ticdup dics
    while (counts--)
    {
	for (i=0 ; i<ticdup ; i++)
	{
	    if (gametic/ticdup > lowtic)
		I_Error ("gametic>lowtic");
	    D_RunTic ();
	    
	    // modify command for duplicated tics
	    if (i != ticdup-1)
	    {
		ticcmd_t	*cmd;
		int			buf;
		int			j;
				
		buf = (gametic/ticdup)%BACKUPTICS; 
		for (j=0 ; j<MAXPLAYERS ; j++)
		{
		    cmd = &netcmds[j][buf];
		    cmd->chatchar = 0;
		    if (cmd->buttons & BT_SPECIAL)
			cmd->buttons = 0;
		}
	    }
	}
	NetUpdate ();	// check for new console commands
    }
}
