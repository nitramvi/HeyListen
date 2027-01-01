/* (HeyListen, from longshot 0bedaaad3, #3455: the crash entering adult Lost Woods, "read of guest 0" with lr 0x83331040) The
   sound manager's stop queue and the lock its adder forgets.

   A module of the sound manager keeps a queue of sounds to stop (count +0x128, room +0x12c, nodes +0x130, a free list +0x138)
   under its own nn::os mutex at +0x30. The queue's update (f_83330fc0) and its other users (f_833315a0, f_83331770, f_83331f10)
   lock it. The adder, f_833316a0 (x0: the module; from an actor's teardown), takes a node off the free list and appends it with
   no lock: on another thread while the update walks the queue, the update reads a node that is not written yet, or the free list
   loses a node and the adder takes a null one. Here the whole adder runs with the module's mutex held (host/hl_wrap.c), as the
   update does. The mutex is recursive, so an adder called under it already goes on.

   HOS_SOUND_QUEUE_LOCK=0: the adder with no lock, as shipped. */
#include "hl_host.h"
#include "hl_wrap.h"
#include <stdlib.h>

#define F_STOP_QUEUE_ADD 0x833316a0ULL
#define QUEUE_MUTEX 0x30

/* (the hash of the text as lifted: the lift prints it when it is another, and leaves the function as it was) */
HL_WRAP_HOOK(833316a0, "e7bab86926a52ea3");

static void queue_before(Ctx *c, HlWrapCall *call) {
    if (!call->arg[0]) return;
    call->scratch[0] = call->arg[0] + QUEUE_MUTEX;   /* (kept: the same mutex is let go whatever x0 is after) */
    const int waited = hos_guest_mutex_lock(call->scratch[0], c);
    static volatile uint64_t adds, waits;
    const uint64_t n = __atomic_add_fetch(&adds, 1, __ATOMIC_RELAXED);
    if (!waited) return;
    const uint64_t w = __atomic_add_fetch(&waits, 1, __ATOMIC_RELAXED);
    if ((w & (w - 1)) == 0)   /* (the 1st, then each power of two) */
        hos_log("sound queue: the stop queue's adder found its lock held by another thread %llu times in %llu adds",
                (unsigned long long)w, (unsigned long long)n);
}

static void queue_after(Ctx *c, HlWrapCall *call) {
    (void)c;
    if (call->scratch[0]) hos_guest_mutex_unlock(call->scratch[0]);
}

__attribute__((constructor)) static void hl_sound_queue_init(void) {
    /* HOS_SOUND_QUEUE_LOCK=0: the sound stop queue's adder (f_833316a0) runs with no lock, as the game ships it. On by default:
       it runs with the queue's own mutex held, as the queue's other users do (the crash entering adult Lost Woods). */
    const char *e = getenv("HOS_SOUND_QUEUE_LOCK");
    if (e && atoi(e) == 0) return;
    hl_wrap_register(F_STOP_QUEUE_ADD, queue_before, queue_after, NULL);
}
