// fog_bake_timer.h -- when the fog-light grid is baked again after a sector plane moved
// (DOOM-0296, DOOM-0845). The grid is baked from live door and lift heights, and a bake
// costs too much to repeat on every frame a door travels, so it waits for the planes to
// stop. Spec DOOM-0011 section 4.4.
//
// The renderer and the tests reach the timer through this header, which needs no GPU.

#ifndef FOG_BAKE_TIMER_H
#define FOG_BAKE_TIMER_H

// Neither is measurable -- what they trade is a wait against a hitch, and no profiler
// produces that -- so both are play-test dials. kFogLightMaxWait IS argued: a 128-unit
// door at VDOORSPEED (2 units/tic) takes 64 tics = 1.83 s, so 4.0 s clears any ordinary
// door and only a travel over ~280 units trips it mid-motion, which self-corrects because
// the timer stays armed. kFogLightSettle is a first guess: a few traced frames, long
// enough that a door's last tic and its stop are not two bakes.
static const float kFogLightSettle  = 0.15f;   // seconds of stillness before the re-bake
static const float kFogLightMaxWait = 4.0f;    // ...or bake anyway; a crusher never settles

struct FogBakeTimer
{
    bool  armed = false;   // a plane moved, so a bake is owed
    bool  moved = false;   // ...and it moved since the last tick
    float still = 0.0f;    // seconds since a plane last moved
    float wait  = 0.0f;    // seconds this bake has been owed
};

enum FogBakeDue
{
    FOG_BAKE_NONE,
    FOG_BAKE_SETTLED,      // the planes stopped: the bake that counts
    FOG_BAKE_OVERDUE       // a plane is still moving: bake the map as it is now
};

// A plane moved. `wait` is left alone: it measures how long the bake has been owed, and
// restarting it here would keep a crusher from ever reaching the cap.
static inline void FogBakeMoved(FogBakeTimer& t)
{
    t.armed = true;
    t.moved = true;
    t.still = 0.0f;
}

// One traced frame, dt seconds after the last. `heldBake` says an overdue bake is still
// being worked through.
static inline FogBakeDue FogBakeTick(FogBakeTimer& t, float dt, bool heldBake)
{
    if (!t.armed)
        return FOG_BAKE_NONE;
    t.wait += dt;
    // The frame a plane moved in is not a still one. Counted as still, a frame longer than
    // kFogLightSettle settled by itself, and the next frame's movement threw its bake away.
    if (!t.moved)
        t.still += dt;
    t.moved = false;
    if (t.still >= kFogLightSettle)
    {
        t = FogBakeTimer();
        return FOG_BAKE_SETTLED;
    }
    if (t.wait >= kFogLightMaxWait)
    {
        // Still armed: on a merely long travel this bake records the half-open state, and
        // the settle above then bakes again with the door finished. A held bake that is
        // not done yet is left to finish: starting over would lose its rows.
        t.wait = 0.0f;
        return heldBake ? FOG_BAKE_NONE : FOG_BAKE_OVERDUE;
    }
    return FOG_BAKE_NONE;
}

#endif // FOG_BAKE_TIMER_H
