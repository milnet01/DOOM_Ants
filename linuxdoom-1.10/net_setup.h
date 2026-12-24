// net_setup.h -- the game's settings in a net start's setup packet.
//
// The skill shares the retransmitfrom byte with flags d_net.c packs. A skill
// needs bits 0-2; bit 3 says that the key player records a demo.
//
// D_ArbitrateNetStart sends the game in doomdata_t's tic fields, and the
// episode and map share the one starttic byte: episode in bits 6-7, map in
// bits 0-5. Episode 4 does not fit in two bits; 4*64 is 256, which the byte
// wraps to 0. Episode 0 is never a real game, so 0 decodes as episode 4.
// Episodes 1-3, and episode 4's wrapped byte, are the bytes id's code sent,
// so an older build of this engine still reads episodes 1-3 correctly.
#ifndef __NET_SETUP__
#define __NET_SETUP__

static inline unsigned char NetStartPackSkill (int skill, int keeps1997)
{
    return (unsigned char) ((skill & 7) | (keeps1997 ? 8 : 0));
}

static inline int NetStartSkill (unsigned char retransmitfrom)
{
    return retransmitfrom & 7;
}

static inline int NetStartKeeps1997 (unsigned char retransmitfrom)
{
    return (retransmitfrom & 8) != 0;
}

// The episode is clamped to 1-4 first, as G_InitNew clamps it, so the peers
// start the episode the key player starts. Maps above 63 do not fit.
static inline unsigned char NetStartPack (int episode, int map)
{
    if (episode < 1)
	episode = 1;
    if (episode > 4)
	episode = 4;
    if (map < 0)
	map = 0;
    if (map > 0x3f)
	map = 0x3f;
    return (unsigned char) (((episode & 3) << 6) | map);
}

static inline int NetStartEpisode (unsigned char starttic)
{
    int episode = starttic >> 6;

    return episode ? episode : 4;
}

static inline int NetStartMap (unsigned char starttic)
{
    return starttic & 0x3f;
}

#endif
