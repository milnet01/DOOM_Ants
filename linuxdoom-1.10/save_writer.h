// save_writer.h -- writes a finished savegame on its own thread (DOOM-0719).
//
// The write waits for the disk (M_WriteFileAtomic), about a fifth of a second on a hard
// drive, so it must not run on the game thread. One write runs at a time. Whatever reads
// a save calls SaveWriter_Wait first, or it could read the file being replaced.
// Every function here is for the game thread alone.

#ifndef __SAVE_WRITER__
#define __SAVE_WRITER__

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    SAVEWRITE_NONE,	// nothing new to tell
    SAVEWRITE_DONE,	// the save is on disk
    SAVEWRITE_FAILED	// it is not; the slot keeps its old file
} savewrite_t;

// Starts writing data, a malloc'd buffer this frees, to the file name. Waits first for a
// write already running. Writes before returning if the system refuses a thread.
void SaveWriter_Start (const char* name, void* data, int length);

// What finished since the last call. Never waits. A failure is reported even when a later
// save worked.
savewrite_t SaveWriter_Poll (void);

// Returns once no write is running. Its result is left for SaveWriter_Poll.
void SaveWriter_Wait (void);

#ifdef __cplusplus
}
#endif

#endif
