// save_writer_test.cpp -- DOOM-0719: the save is written off the game thread, one write at
// a time, and its result is told once.
//
// M_WriteFileAtomic is a stand-in here that holds each write at a gate, so only the overlap
// check depends on time: it gives a wrong second write 300 ms to begin. SDL's threads and
// atomics are stand-ins too, since the tests link no SDL.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check_util.h"
#include "../save_writer.c"

struct SDL_Thread { std::thread t; };
static bool threads_refused;

extern "C" {
SDL_Thread* SDL_CreateThread (SDL_ThreadFunction fn, const char*, void* data)
{
    return threads_refused ? nullptr : new SDL_Thread { std::thread (fn, data) };
}
void SDL_WaitThread (SDL_Thread* thread, int*) { thread->t.join (); delete thread; }
int SDL_AtomicSet (SDL_atomic_t* a, int v) { return __atomic_exchange_n (&a->value, v, __ATOMIC_SEQ_CST); }
SDL_bool SDL_AtomicCAS (SDL_atomic_t* a, int was, int v)
{
    return __atomic_compare_exchange_n (&a->value, &was, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
	? SDL_TRUE : SDL_FALSE;
}
}

static std::mutex		m;
static std::condition_variable	cv;
static bool			gate_open;
static bool			write_ok = true;
static int			running_now, most_at_once;
static std::vector<std::string>	written;	// "name:data", in the order they finished
static std::thread::id		writer_id;

boolean M_WriteFileAtomic (char const* name, void* source, int length)
{
    std::unique_lock<std::mutex> lock (m);
    writer_id = std::this_thread::get_id ();
    if (++running_now > most_at_once)
	most_at_once = running_now;
    cv.notify_all ();
    cv.wait (lock, [] { return gate_open; });
    written.push_back (std::string (name) + ":" + std::string ((const char*) source, length));
    running_now--;
    return write_ok;
}

static void set_gate (bool open)
{
    { std::lock_guard<std::mutex> lock (m); gate_open = open; }
    cv.notify_all ();
}

static void start (const char* name, const char* text)
{
    void* data = std::malloc (std::strlen (text));
    std::memcpy (data, text, std::strlen (text));
    SaveWriter_Start (name, data, (int) std::strlen (text));
}

int main ()
{
    check (SaveWriter_Poll () == SAVEWRITE_NONE, "nothing to tell before the first save");
    SaveWriter_Wait ();		// returns: no write is running

    // The gate is shut, so a Start that wrote on this thread would never come back.
    start ("a", "one");
    check (SaveWriter_Poll () == SAVEWRITE_NONE, "a save still being written tells nothing");
    set_gate (true);
    SaveWriter_Wait ();
    check (written.size () == 1 && written[0] == "a:one", "the save's bytes are written to its name");
    check (writer_id != std::this_thread::get_id (), "the write runs on its own thread");
    check (SaveWriter_Poll () == SAVEWRITE_DONE, "a finished save is told");
    check (SaveWriter_Poll () == SAVEWRITE_NONE, "and told once");

    // Two saves to one slot in a row share a temp file, so they must not overlap.
    set_gate (false);
    start ("a", "two");
    // The gate opens once a second write has begun, which must not happen, or after a while.
    std::thread opener ([]
    {
	{
	    std::unique_lock<std::mutex> lock (m);
	    cv.wait_for (lock, std::chrono::milliseconds (300), [] { return running_now > 1; });
	}
	set_gate (true);
    });
    start ("a", "three");
    opener.join ();
    SaveWriter_Wait ();
    check (written.size () == 3 && written[1] == "a:two" && written[2] == "a:three",
	   "a second save follows the first");
    check (most_at_once == 1, "two writes never run at once");
    SaveWriter_Poll ();

    write_ok = false;
    start ("a", "four");
    SaveWriter_Wait ();
    check (SaveWriter_Poll () == SAVEWRITE_FAILED, "a failed write is told");
    start ("a", "five");
    SaveWriter_Wait ();
    write_ok = true;
    start ("b", "six");
    SaveWriter_Wait ();
    check (SaveWriter_Poll () == SAVEWRITE_FAILED, "a later good save does not hide a failure");

    threads_refused = true;
    start ("a", "seven");
    check (written.back () == "a:seven" && SaveWriter_Poll () == SAVEWRITE_DONE,
	   "with no thread to be had, the save is written before Start returns");

    return check_summary ("save_writer");
}
