// capture_stderr.h — what a call writes to stderr, so a test can check a warning.
#ifndef DOOM_TESTS_CAPTURE_STDERR_H
#define DOOM_TESTS_CAPTURE_STDERR_H

#include <cstdio>
#include <string>
#include <unistd.h>

// Runs 'f' and returns everything it wrote to stderr.
template <class F> static std::string stderr_of (F f)
{
    std::FILE*	tmp = std::tmpfile ();
    int		saved = dup (2);
    std::string	out;
    int		c;

    std::fflush (stderr);
    dup2 (fileno (tmp), 2);
    f ();
    std::fflush (stderr);
    dup2 (saved, 2);
    close (saved);
    std::rewind (tmp);
    while ((c = std::fgetc (tmp)) != EOF)
	out += (char) c;
    std::fclose (tmp);
    return out;
}

#endif
