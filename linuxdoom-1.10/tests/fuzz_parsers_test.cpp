// fuzz_parsers_test.cpp — DOOM-0234: a damaged WAD, music lump or network packet is
// refused or read safely, never followed out of bounds.
//
// It compiles the shipped w_wad.c, mus2mid.c, i_net.c and d_net.c, feeds them a good
// input with a few bytes changed, thousands of times, and lets AddressSanitizer and
// UBSan (the Makefile adds both) be the judge. The seed is fixed, so every run is the
// same run. An I_Error is a refusal, and counts as safe.
//
// Not caught: a wrong value read from inside the right buffer, or a read of memory that was
// never written (W_AddFile's short-header check guards one).
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no network, no GPU.
#include <arpa/inet.h>
#include <fcntl.h>
#include <malloc.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "check_util.h"

typedef std::vector<unsigned char> bytes_t;

// The datagram the next recvfrom returns, once.
static bytes_t	datagram;
static bool	waiting;
static ssize_t FuzzRecvFrom (int, void* to, size_t room, int, struct sockaddr* from, socklen_t*)
{
    if (!waiting)
    {
	errno = EWOULDBLOCK;
	return -1;
    }
    waiting = false;
    const size_t n = std::min (room, datagram.size ());
    std::memcpy (to, datagram.data (), n);
    struct sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl (0x7f000001);
    std::memcpy (from, &a, sizeof a);
    return (ssize_t) n;
}

#include "../z_zone.h"
#undef Z_ChangeTag		// it reads the zone's header, which these blocks do not have
#define Z_ChangeTag(p, t)	((void) 0)

#define O_BINARY 0
#define rcsid rcsid_wad
#include "../w_wad.c"
#undef rcsid
#include "../mus2mid.c"
#define recvfrom FuzzRecvFrom
#define rcsid rcsid_inet
#include "../i_net.c"
#undef rcsid
#undef recvfrom
#define rcsid rcsid_dnet
#include "../d_net.c"
#undef rcsid

// A refused file leaves its directory behind, as it does in the game, where I_Error ends
// the run. So leaks are not the question here.
extern "C" const char* __asan_default_options () { return "detect_leaks=0"; }

// ---- Stubs for what the four files link against ----
struct refused {};
void I_Error (char*, ...) { throw refused (); }
void* Z_Malloc (int size, int, void* user)
{
    void* p = std::malloc (size);
    if (user) *(void**) user = p;
    return p;
}
void Z_Free (void* p) { std::free (p); }
void Z_ChangeTag2 (void*, int) {}
void** Z_BlockUser (const void*) { return NULL; }
boolean		netgame, demoplayback, demorecording, playeringame[MAXPLAYERS];
int		consoleplayer;
player_t	players[MAXPLAYERS];
FILE*		debugfile;
boolean G_CheckDemoStatus (void) { return false; }
// Named by code of d_net.c and i_net.c that this test never calls.
boolean		autostart, nomonsters, respawnparm, singletics, usergame, deathmatch;
int		displayplayer, gametic, startepisode, startmap, myargc;
int		eventhead, eventtail;
skill_t		startskill;
event_t		events[MAXEVENTS];
char**		myargv;
void D_ProcessEvents (void) {}
void D_RunTic (void) {}
void G_BuildTiccmd (ticcmd_t*) {}
int  I_GetTime (void) { return 0; }
boolean I_QuitRequested (void) { return false; }
void I_Sleep (int) {}
void I_StartTic (void) {}
void I_WaitVBL (int) {}
int  M_CheckParm (char*) { return 0; }
void M_Ticker (void) {}

static unsigned		state = 0xD0234u;
static unsigned rnd (void)		// xorshift32
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

// One to four changed bytes, and sometimes a cut end. The values that break bounds are
// tried more often than chance would.
static bytes_t damage (bytes_t b)
{
    static const unsigned char	nasty[] = { 0x00, 0x01, 0x7f, 0x80, 0xff };
    for (unsigned n = 1 + rnd () % 4 ; n && !b.empty () ; n--)
	b[rnd () % b.size ()] = rnd () % 2 ? nasty[rnd () % 5] : (unsigned char) rnd ();
    if (rnd () % 8 == 0)
	b.resize (rnd () % (b.size () + 1));
    return b;
}

static void put32 (bytes_t& b, unsigned v)
{
    for (int i = 0 ; i < 4 ; i++) b.push_back ((unsigned char) (v >> (8 * i)));
}

// ---- WADs, and the lumps in them ----
static bytes_t good_wad (void)
{
    // A 2x4 patch: header, two column offsets, two one-post columns.
    const bytes_t patch = { 2,0, 4,0, 0,0, 0,0, 16,0,0,0, 25,0,0,0,
			    0,4,0, 1,2,3,4, 0, 0xff,  0,4,0, 5,6,7,8, 0, 0xff };
    // A MUS lump: play a note, wait, release it, end.
    const bytes_t mus = { 'M','U','S',0x1a, 9,0, 8,0, 0x90,0xbc,0x64,0x81,0x05, 0x00,0x3c, 0x60, 0x60 };
    const struct { const char* name; bytes_t data; } lumps[] =
	{ { "S_START", {} }, { "TROOA1", patch }, { "S_END", {} }, { "D_E1M1", mus }, { "TROOA1", patch } };

    bytes_t	b = { 'P','W','A','D' }, dir;
    put32 (b, 5);
    put32 (b, 0);
    for (const auto& l : lumps)
    {
	put32 (dir, (unsigned) b.size ());
	put32 (dir, (unsigned) l.data.size ());
	char name[8] = {};
	std::memcpy (name, l.name, std::strlen (l.name));
	dir.insert (dir.end (), name, name + 8);
	b.insert (b.end (), l.data.begin (), l.data.end ());
    }
    const unsigned at = (unsigned) b.size ();
    for (int i = 0 ; i < 4 ; i++) b[8 + i] = (unsigned char) (at >> (8 * i));
    b.insert (b.end (), dir.begin (), dir.end ());
    return b;
}

// Loads the file as the game does and reads every lump. Returns the lumps read, or -1
// for a file refused.
static int load_wad (char* path, const bytes_t& b)
{
    FILE* f = std::fopen (path, "wb");
    if (!f || (b.size () && std::fwrite (b.data (), b.size (), 1, f) != 1) || std::fclose (f))
    {
	check (false, "the test can write its WAD");
	std::exit (1);
    }

    const int	firstfd = dup (0);
    int		got = 0;
    lumpinfo = NULL; lumpcache = NULL; lumppatchok = NULL; numlumps = 0;
    try
    {
	char* files[] = { path, NULL };
	W_InitMultipleFiles (files);
	for (int i = 0 ; i < numlumps ; i++)
	{
	    char name[9] = {};
	    std::memcpy (name, lumpinfo[i].name, 8);
	    W_CheckNumForName (name);
	    W_PatchLumpOk (i);
	    const unsigned char* data = (const unsigned char*) W_CacheLumpNum (i, PU_CACHE);
	    unsigned char* midi = NULL;
	    int len = 0;
	    if (!mus2mid (data, W_LumpLength (i), &midi, &len))
	    {
		check (midi && len > 0, "a converted lump gives a MIDI file");
		std::free (midi);
	    }
	    got++;
	}
    }
    catch (const refused&) { got = -1; }

    for (int i = 0 ; lumpcache && i < numlumps ; i++)
	std::free (lumpcache[i]);
    std::free (lumpcache);
    std::free (lumppatchok);
    std::free (lumpinfo);
    for (int fd = firstfd ; fd < firstfd + 8 ; fd++)
	close (fd);
    return got;
}

// ---- Packets ----
static void reset_net (void)
{
    std::memset (doomcom, 0, sizeof *doomcom);
    doomcom->numnodes = doomcom->numplayers = 2;
    doomcom->ticdup = 1;
    netbuffer = &doomcom->data;
    netget = PacketGet;
    netgame = true;
    sendaddress[1].sin_addr.s_addr = htonl (0x7f000001);
    ticdup = 1;
    maketic = 40;
    for (int i = 0 ; i < MAXNETNODES ; i++)
    {
	nettics[i] = 38;
	nodeingame[i] = i < 2;
	remoteresend[i] = false;
	resendto[i] = resendcount[i] = 0;
	boundplayer[i] = -1;
    }
    for (int i = 0 ; i < MAXPLAYERS ; i++)
    {
	playeringame[i] = i < 2;
	boundnode[i] = -1;
    }
}

static bytes_t good_packet (void)
{
    doomdata_t	host = {}, wire = {};
    host.player = 1;
    host.starttic = 38;
    host.numtics = 3;
    for (int i = 0 ; i < 3 ; i++)
	host.cmds[i].forwardmove = (char) (10 + i);
    const int size = (int) (offsetof (doomdata_t, cmds) + 3 * sizeof host.cmds[0]);
    host.checksum = NetDoomdataChecksum (&host, size);
    NetPacketToWire (&host, &wire);
    return bytes_t ((unsigned char*) &wire, (unsigned char*) &wire + size);
}

// Gives a damaged packet the checksum it should have, flags kept, so the damage gets past
// the checksum to the code behind it.
static void fix_checksum (bytes_t& b)
{
    if (b.size () < offsetof (doomdata_t, cmds) || b.size () > sizeof (doomdata_t))
	return;
    doomdata_t wire = {}, host = {};
    std::memcpy (&wire, b.data (), b.size ());
    NetHeaderFromWire (&wire, &host);
    if (host.numtics > BACKUPTICS)
	return;
    NetCmdsFromWire (&wire, &host);
    const unsigned sum = htonl ((host.checksum & ~NET_CHECKSUM_MASK)
				| NetDoomdataChecksum (&host, (int) b.size ()));
    std::memcpy (b.data (), &sum, sizeof sum);
}

int main ()
{
    char path[] = "/tmp/fuzz_parsers_XXXXXX.wad";
    const int fd = mkstemps (path, 4);
    check (fd >= 0, "the test can make its WAD");
    if (fd < 0)
	return check_summary ("fuzz_parsers");
    close (fd);
    std::fflush (stdout);		// the parsers print a line a file; keep only ours
    const int out = dup (1), null = open ("/dev/null", O_WRONLY);
    dup2 (null, 1);

    int whole = 0, no = 0;
    const int clean = load_wad (path, good_wad ());
    for (int i = 0 ; i < 20000 ; i++)
	load_wad (path, damage (good_wad ())) < 0 ? no++ : whole++;
    std::remove (path);

    doomcom = (doomcom_t*) std::malloc (sizeof *doomcom);
    reset_net ();
    datagram = good_packet ();
    waiting = true;
    GetPackets ();
    const int cleantics = nettics[1], cleancmd = netcmds[1][40 % BACKUPTICS].forwardmove;
    int took = 0;
    bool sane = true;
    for (int i = 0 ; i < 200000 ; i++)
    {
	if (i % 16 == 0)
	    reset_net ();
	datagram = damage (good_packet ());
	if (rnd () % 4)
	    fix_checksum (datagram);
	waiting = true;
	const int was = nettics[1];
	try { GetPackets (); } catch (const refused&) {}
	took += nettics[1] != was;
	sane = sane && nettics[1] >= was && nettics[1] - was <= BACKUPTICS && nettics[0] == 38;
    }

    std::fflush (stdout);
    dup2 (out, 1);
    check_eq_int (clean, 5, "the undamaged WAD loads and all its lumps are read");
    check (whole > 1000 && no > 1000, "damage reaches both the refusals and the readers behind them");
    check (cleantics == 41 && cleancmd == 12, "the undamaged packet is taken");
    check (took > 1000, "damaged packets reach the command store");
    check (sane, "a packet moves only its own node, by no more tics than it can hold");
    std::printf ("  %d damaged WADs read, %d refused; %d damaged packets taken\n", whole, no, took);
    return check_summary ("fuzz_parsers");
}
