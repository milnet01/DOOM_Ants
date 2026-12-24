// new_file.h — writing a file under a name nothing holds yet (DOOM-0840).
//
// The screenshot writer's two rules, here so tests/new_file_test.cpp can drive
// them: a name is claimed by creating it exclusively, so a symlink planted at
// it is never written through, and a short write leaves no file behind.
#ifndef NEW_FILE_H
#define NEW_FILE_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

// MinGW has no symlink to follow, and Linux has no text mode.
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif

#define NEWFILE_TAKEN	(-1)

// Writes source to a file that does not exist yet. Returns 1 when written,
// NEWFILE_TAKEN when something already holds the name, and 0 on a failed
// write, with no file left.
static inline int NewFileWrite (const char* name, const void* source, int length)
{
    int		handle;
    int		ok;

    handle = open (name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_BINARY,
		   0666);
    if (handle == -1)
	return errno == EEXIST ? NEWFILE_TAKEN : 0;

    ok = write (handle, source, length) == length;
    if (close (handle) != 0)
	ok = 0;
    if (!ok)
	remove (name);
    return ok;
}

// NewFileWrite under the first free of the hundred names that the two digits at
// name[at] can spell, leaving that name in name. NEWFILE_TAKEN means all of
// them are held.
static inline int NewFileWriteNumbered (char* name, int at,
					const void* source, int length)
{
    int		i;
    int		got;

    for (i = 0; i <= 99; i++)
    {
	name[at] = i / 10 + '0';
	name[at + 1] = i % 10 + '0';
	// A folder at the name is not reported as taken on every system.
	if (access (name, 0) == 0)
	    continue;
	got = NewFileWrite (name, source, length);
	if (got != NEWFILE_TAKEN)
	    return got;
    }
    return NEWFILE_TAKEN;
}

#endif // NEW_FILE_H
