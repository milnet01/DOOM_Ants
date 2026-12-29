// save_writer.c -- see save_writer.h.
#include "save_writer.h"

#include <stdio.h>
#include <stdlib.h>

#include <SDL.h>

#include "m_misc.h"

static SDL_Thread*	thread;		// the write running, or finished and not yet joined
static SDL_atomic_t	result;		// a savewrite_t

// The write in hand. The game thread fills it only while no write runs.
static struct
{
    char	name[256];
    void*	data;
    int		length;
} job;

static int SaveWriter_Work (void* unused)
{
    const boolean ok = M_WriteFileAtomic (job.name, job.data, job.length);

    (void) unused;
    free (job.data);
    if (!ok)
    {
	fprintf (stderr, "SaveWriter: could not write %s\n", job.name);
	SDL_AtomicSet (&result, SAVEWRITE_FAILED);
    }
    else	// leaves a failure nobody has been told of
	SDL_AtomicCAS (&result, SAVEWRITE_NONE, SAVEWRITE_DONE);
    return 0;
}

void SaveWriter_Start (const char* name, void* data, int length)
{
    static boolean	at_exit;

    SaveWriter_Wait ();

    // I_Error leaves through exit(), which must not end the game in the middle of a save.
    if (!at_exit)
	at_exit = atexit (SaveWriter_Wait) == 0;

    snprintf (job.name, sizeof(job.name), "%s", name);
    job.data = data;
    job.length = length;

    thread = SDL_CreateThread (SaveWriter_Work, "save", NULL);
    if (!thread)
	SaveWriter_Work (NULL);
}

savewrite_t SaveWriter_Poll (void)
{
    return (savewrite_t) SDL_AtomicSet (&result, SAVEWRITE_NONE);
}

void SaveWriter_Wait (void)
{
    if (thread)
	SDL_WaitThread (thread, NULL);
    thread = NULL;
}
