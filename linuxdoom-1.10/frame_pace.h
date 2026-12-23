// frame_pace.h -- DOOM-0277: the traced view's even frame rate.
//
// A traced frame that reaches the screen whenever it is ready lands on a 60 Hz
// display after one refresh, then two, then one: about 30 a second on average,
// and it judders. Paced, every frame stays on screen for the same number of
// refreshes. The renderer holds each finished frame back until just after the
// refresh BEFORE the one it should land on; with vsync (FIFO) the display then
// shows it on that refresh and no earlier.
//
// The renderer and the tests reach these decisions through this header, which
// needs no GPU.

#ifndef FRAME_PACE_H
#define FRAME_PACE_H

#define FP_FLOOR_FPS	30.0	// the traced view's floor (docs/standards/performance.md)
#define FP_MARGIN_MS	1.0	// hand a frame over this long after a refresh, not on it

// The display's rate, or 60 Hz when it reported none that makes sense.
static inline double FpSaneHz (double hz)
{
    return hz >= 20.0 && hz <= 1000.0 ? hz : 60.0;
}

// How many refreshes each traced frame stays on screen: the most that still
// shows at least FP_FLOOR_FPS frames a second. 60 Hz -> 2, 120 -> 4, 144 -> 4
// (36 a second), 50 -> 1. A rate a little under a whole multiple, like 59.94,
// counts as that multiple.
static inline int FpRefreshes (double hz)
{
    int n;

    n = (int) (FpSaneHz (hz) / FP_FLOOR_FPS + 0.05);
    return n < 1 ? 1 : n;
}

// The milliseconds of one refresh at that rate.
static inline double FpRefreshMs (double hz)
{
    return 1000.0 / FpSaneHz (hz);
}

// When to hand the next frame to the display, on the caller's clock in ms.
// shownAt is when the last frame reached the screen, or below 0 when that is
// not known; lastPresent is when it was handed over.
//
// The timer: one paced period after the last hand-over. Alone it drifts
// slowly against the display, so with shownAt the answer is just after the
// refresh before the target one, which a frame ready early cannot beat. That
// relies on the display holding a frame until its refresh. One that shows a
// frame at once (a display with no refresh, as a private test display is)
// reports shownAt just after the hand-over, so the timer, less two margins,
// stays the floor; on a display that holds, shownAt's answer is the later.
static inline double FpPresentAt (double shownAt, double lastPresent, double hz)
{
    int		n = FpRefreshes (hz);
    double	ms = FpRefreshMs (hz);
    double	timer = lastPresent + n * ms;
    double	shown;

    if (shownAt < 0.0)
	return timer;
    shown = shownAt + (n - 1) * ms + FP_MARGIN_MS;
    if (n == 1)
	return shown;		// a frame a refresh: FIFO alone holds the beat
    timer -= 2.0 * FP_MARGIN_MS;
    return shown > timer ? shown : timer;
}

// The traced frame's GPU budget for the Dynamic render scale: the floor's,
// or the paced period when pacing makes that shorter (144 Hz: 27.8 ms). Where
// a frame shows for one refresh, pacing holds nothing back, so the floor stands:
// at 50 Hz the scale must not shrink to reach 50 frames a second.
static inline float FpTracedBudgetMs (int paced, double hz)
{
    double	floorMs = 1000.0 / FP_FLOOR_FPS;
    int		n = FpRefreshes (hz);
    double	period = n * FpRefreshMs (hz);

    return (float) (paced && n > 1 && period < floorMs ? period : floorMs);
}

#endif
