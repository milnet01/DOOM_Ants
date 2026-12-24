// net_bounds_test.cpp — DOOM-0386: a datagram may not claim more tics than it carries.
//
// DOOM-0093 bounded the declared tic count against the cmds[] array, which stops
// the array overflow. Nothing compared it with the bytes actually received:
// recvfrom's count sat in a local that the copy loop then reused as its counter,
// so it was gone before anything could have. A 9-byte packet declaring 12 tics
// passes the array check and copies ~95 bytes of uninitialised stack into
// netcmds[][] as movement, buttons and consistancy, from an unauthenticated peer.
//
// That is not an out-of-bounds read -- the receive struct is fully allocated --
// so no sanitizer finds it, and i_net.c cannot be unit tested (it wants a socket
// and a peer). The bound therefore lives in net_bounds.h and is tested here, the
// way save_bounds.h and wad_bounds.h are.
#include <cstdio>
#include <climits>
#include <cstddef>

#include "../net_bounds.h"
#include "../d_net.h"
#include "check_util.h"

// The engine's sizes, written out here so a change to any is a deliberate edit to this
// test, and held to the real ones so the two cannot part.
static const int kHdr = 8;       // the packet header before cmds[]
static const int kCmd = 8;       // one ticcmd_t
static const int kTics = 12;     // BACKUPTICS
static const int kNodes = 8;     // MAXNETNODES
static const int kPlayers = 4;   // MAXPLAYERS
static_assert(kHdr == offsetof(doomdata_t, cmds), "kHdr is doomdata_t's header");
static_assert(kCmd == sizeof(ticcmd_t), "kCmd is ticcmd_t");
static_assert(kTics == BACKUPTICS, "kTics is BACKUPTICS");
static_assert(kNodes == MAXNETNODES, "kNodes is MAXNETNODES");
static_assert(kPlayers == MAXPLAYERS, "kPlayers is MAXPLAYERS");

int main()
{
    // --- Packets that carry what they claim. ---
    check(NetPacketHoldsTics(kHdr, 0, kHdr, kCmd) != 0,
          "a header-only packet may claim no tics");
    check(NetPacketHoldsTics(kHdr + kCmd, 1, kHdr, kCmd) != 0,
          "a packet with room for one tic may claim one");
    check(NetPacketHoldsTics(kHdr + kTics * kCmd, kTics, kHdr, kCmd) != 0,
          "a full packet may claim every tic it carries");
    check(NetPacketHoldsTics(kHdr + kTics * kCmd + 3, kTics, kHdr, kCmd) != 0,
          "trailing bytes beyond the last tic do not invalidate the packet");

    // --- Packets that do not. ---
    // The roadmap's case: 9 bytes on the wire, 12 tics declared. It passes the
    // BACKUPTICS array check, which is why the array check alone was not enough.
    check(NetPacketHoldsTics(9, kTics, kHdr, kCmd) == 0,
          "a 9-byte packet declaring 12 tics is refused");
    check(NetPacketHoldsTics(kHdr + kCmd, 2, kHdr, kCmd) == 0,
          "a packet claiming one more tic than it carries is refused");
    check(NetPacketHoldsTics(kHdr - 1, 0, kHdr, kCmd) == 0,
          "a packet shorter than the header is refused even claiming no tics");
    check(NetPacketHoldsTics(0, 0, kHdr, kCmd) == 0, "an empty datagram is refused");
    check(NetPacketHoldsTics(-1, 0, kHdr, kCmd) == 0,
          "a negative received count is refused");
    check(NetPacketHoldsTics(kHdr, -1, kHdr, kCmd) == 0, "a negative tic count is refused");

    // --- The overflow a naive `hdr + numtics * cmd <= received` check gets wrong. ---
    // Multiplying the attacker's count wraps; dividing what is left cannot.
    check(NetPacketHoldsTics(kHdr, INT_MAX, kHdr, kCmd) == 0,
          "a tic count near INT_MAX is refused, not wrapped into acceptance");
    check(NetPacketHoldsTics(INT_MAX, INT_MAX, kHdr, kCmd) == 0,
          "even the largest datagram cannot hold INT_MAX tics");

    // --- Degenerate shapes. ---
    check(NetPacketHoldsTics(64, 1, kHdr, 0) == 0, "a zero command size is refused");
    check(NetPacketHoldsTics(64, 1, -1, kCmd) == 0, "a negative header size is refused");

    // --- DOOM-0401: a doomcom's population against the arrays it indexes. ---
    // The two array sizes differ, which is the whole defect: MAXNETNODES is 8
    // and MAXPLAYERS is 4.

    check(NetPopulationFits(1, 1, kNodes, kPlayers) != 0,
          "a single-player doomcom fits");
    check(NetPopulationFits(4, 4, kNodes, kPlayers) != 0,
          "a full four-player game fits");

    // The roadmap's case: `-net 1 h1..h5` gives numnodes = numplayers = 6, which
    // is inside MAXNETNODES and past the end of playeringame[].
    check(NetPopulationFits(6, 6, kNodes, kPlayers) == 0,
          "six nodes claiming six players is refused, not accepted as 6 <= 8");
    check(NetPopulationFits(5, 5, kNodes, kPlayers) == 0,
          "the first population past MAXPLAYERS is refused");
    check(NetPopulationFits(8, 8, kNodes, kPlayers) == 0,
          "a full MAXNETNODES host list is refused as a player count");

    // A driver may legitimately run more nodes than players; the node count is
    // bounded by its own array, not by MAXPLAYERS.
    check(NetPopulationFits(8, 4, kNodes, kPlayers) != 0,
          "eight nodes carrying four players fits both arrays");
    check(NetPopulationFits(9, 4, kNodes, kPlayers) == 0,
          "one node past MAXNETNODES is refused");

    check(NetPopulationFits(0, 0, kNodes, kPlayers) == 0,
          "an empty doomcom is refused");
    check(NetPopulationFits(1, 0, kNodes, kPlayers) == 0,
          "a game with no players is refused");
    check(NetPopulationFits(-1, 1, kNodes, kPlayers) == 0,
          "a negative node count is refused");
    check(NetPopulationFits(1, -1, kNodes, kPlayers) == 0,
          "a negative player count is refused");
    check(NetPopulationFits(INT_MAX, INT_MAX, kNodes, kPlayers) == 0,
          "counts near INT_MAX are refused");

    // --- The console player's slot: `-net <n>` names it, unbounded. ---
    check(NetConsolePlayerFits(0, 1) != 0, "single player is slot 0 of 1");
    check(NetConsolePlayerFits(0, 4) != 0, "`-net 1` in a four-player game fits");
    check(NetConsolePlayerFits(3, 4) != 0, "`-net 4` in a four-player game fits");
    check(NetConsolePlayerFits(4, 4) == 0,
          "`-net 5` is refused -- players[] has four slots");
    check(NetConsolePlayerFits(8, 4) == 0,
          "`-net 9` is refused rather than indexing players[8]");
    check(NetConsolePlayerFits(-1, 4) == 0,
          "`-net 0` is refused rather than indexing players[-1]");
    check(NetConsolePlayerFits(2, 2) == 0,
          "`-net 3` with one host is refused: slot 2 is never in game");
    check(NetConsolePlayerFits('a' - '1', 4) == 0,
          "a non-digit player number is refused");

    // --- DOOM-0665: the resend start a peer's retransmit request sets. ---
    // BACKUPTICS is 12; maketic 100 holds tics 88..100.
    check_eq_int(NetResendStart(95, 100, kTics), 95, "an in-window request is kept");
    check_eq_int(NetResendStart(100, 100, kTics), 100, "a request for nothing new sends 0 tics");
    check_eq_int(NetResendStart(88, 100, kTics), 88, "the oldest tic still held is kept");
    check_eq_int(NetResendStart(101, 100, kTics), 100,
          "a future request is clamped: maketic - resendto would be negative");
    check_eq_int(NetResendStart(100 + 191, 100, kTics), 100,
          "the furthest future tic ExpandTics yields is clamped");
    check_eq_int(NetResendStart(87, 100, kTics), 88,
          "a request older than the window is clamped to the window");
    check_eq_int(NetResendStart(100 - 191, 100, kTics), 88,
          "the furthest past tic ExpandTics yields is clamped");
    for (int r = 100 - 300; r <= 100 + 300; r++)
    {
        const int n = 100 - NetResendStart(r, 100, kTics);
        if (n < 0 || n > kTics)
        {
            check(false, "every request yields 0..BACKUPTICS tics to send");
            break;
        }
    }
    // DOOM-0755: before tic BACKUPTICS the oldest tic held is tic 0, not maketic -
    // BACKUPTICS. ExpandTics(253) at maketic 5 gives -3, and localcmds[(-3 + j) % 12]
    // then read in front of the array and sent those bytes to the peer.
    check_eq_int(NetResendStart(-3, 5, kTics), 0,
          "a request before tic 0 early in the game is clamped to tic 0");
    {
        bool ok = true;
        for (int mt = 0; mt <= kTics; mt++)
            for (int r = mt - 300; r <= mt + 300; r++)
            {
                const int s = NetResendStart(r, mt, kTics);
                if (s < 0 || mt - s < 0 || mt - s > kTics) ok = false;
            }
        check(ok, "for every maketic 0..12 the start is a held tic: never negative, 0..BACKUPTICS sent");
    }

    // --- DOOM-0665: a node speaks only for the player it first named. ---
    {
        int pfn[8], nfp[4];
        for (int& v : pfn) v = -1;
        for (int& v : nfp) v = -1;
        check(NetNodeSpeaksFor(pfn, nfp, 0, 1) != 0, "the first packet binds node 0 to player 1");
        check(pfn[0] == 1 && nfp[1] == 0, "the binding is recorded both ways");
        check(NetNodeSpeaksFor(pfn, nfp, 0, 1) != 0, "node 0 may keep speaking for player 1");
        check(NetNodeSpeaksFor(pfn, nfp, 0, 2) == 0, "node 0 may not switch to player 2");
        check(NetNodeSpeaksFor(pfn, nfp, 3, 1) == 0, "node 3 may not claim player 1, who is node 0's");
        check_eq_int(pfn[3], -1, "a refused claim binds nothing");
        check(NetNodeSpeaksFor(pfn, nfp, 3, 2) != 0, "node 3 may take an unclaimed player");
        check(nfp[2] == 3 && pfn[0] == 1, "a new binding leaves the old one alone");
    }

    // --- ExpandTics: a tic's low byte widened to the tic nearest maketic. ---
    // maketic 0: a byte up to 64 is ahead in this block, one past 64 is behind.
    check_eq_int(NetExpandTics(0, 0), 0, "low 0 at maketic 0 is tic 0");
    check_eq_int(NetExpandTics(64, 0), 64, "64 ahead stays in maketic's block");
    check_eq_int(NetExpandTics(65, 0), -191, "65 ahead is taken from the block before");
    check_eq_int(NetExpandTics(255, 0), -1, "low 255 at maketic 0 is the tic just before");
    check_eq_int(NetExpandTics(253, 5), -3, "ExpandTics(253) at maketic 5 is tic -3");
    // maketic 255: the end of block 0.
    check_eq_int(NetExpandTics(255, 255), 255, "low 255 at maketic 255 is tic 255");
    check_eq_int(NetExpandTics(191, 255), 191, "64 behind stays in maketic's block");
    check_eq_int(NetExpandTics(190, 255), 446, "65 behind is taken from the block after");
    check_eq_int(NetExpandTics(0, 255), 256, "low 0 at maketic 255 is the next tic, 256");
    // maketic 256: the start of block 1.
    check_eq_int(NetExpandTics(0, 256), 256, "low 0 at maketic 256 is tic 256");
    check_eq_int(NetExpandTics(255, 256), 255, "low 255 at maketic 256 is the tic before, 255");
    check_eq_int(NetExpandTics(64, 256), 320, "64 ahead of maketic 256 is tic 320");
    check_eq_int(NetExpandTics(65, 256), 65, "65 ahead of maketic 256 is taken from block 0");
    {
        bool sameLow = true, near = true;
        int furthest = 0;
        for (int mt = 0; mt <= 1024; mt++)
            for (int low = 0; low <= 255; low++)
            {
                const int t = NetExpandTics(low, mt);
                if ((t & 0xff) != low) sameLow = false;
                if (t - mt < -191 || t - mt > 191) near = false;
                if (t - mt > furthest) furthest = t - mt;
            }
        check(sameLow, "every expanded tic keeps the low byte it was given");
        check(near, "every expanded tic is within 191 tics of maketic");
        check_eq_int(furthest, 191, "the furthest ahead an expanded tic reaches is 191");
    }

    // --- DOOM-0839: a rejected packet is not an empty queue. ---
    {
        static int junk, after, reads;   // rejects queued, then what follows them
        auto read = [] () -> int { reads++; if (junk > 0) { junk--; return NET_REJECTED; } return after; };
        junk = 5; after = 2; reads = 0;
        check_eq_int(NetFirstAccepted(read), 2, "rejects are skipped to the packet behind them");
        junk = 3; after = NET_NO_PACKET; reads = 0;
        check_eq_int(NetFirstAccepted(read), NET_NO_PACKET, "rejects and then nothing is an empty queue");
        junk = 100000; after = 2; reads = 0;
        check_eq_int(NetFirstAccepted(read), NET_NO_PACKET, "a flood gives up");
        check_eq_int(reads, NET_MAX_SKIPS, "after a bounded number of reads");
    }

    // --- DOOM-0839: -net's player number is one digit, never the start of an address. ---
    check_eq_int(NetPlayerNumber("1"), 0, "player 1 is slot 0");
    check_eq_int(NetPlayerNumber("4"), 3, "player 4 is slot 3");
    check_eq_int(NetPlayerNumber("192.168.1.5"), -1, "an address is not a player number");
    check_eq_int(NetPlayerNumber(".10.0.0.1"), -1, "nor is a dotted one");
    check_eq_int(NetPlayerNumber("12"), -1, "two digits are refused");
    check_eq_int(NetPlayerNumber("0"), -1, "there is no player 0");
    check_eq_int(NetPlayerNumber(""), -1, "an empty word is refused");

    return check_summary("net_bounds_test");
}
