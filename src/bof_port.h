/* Windows C runtime names the game's own files use, for Linux and Android. CMakeLists.txt force-includes it there;
 * Windows builds never see it. */
#ifndef BOF_PORT_H
#define BOF_PORT_H
#if !defined(_WIN32) && !defined(__ASSEMBLER__)
#include <strings.h>
#include <unistd.h>
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _strdup strdup

/* src/bof_ap.c's lock, clock and wipe */
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
typedef pthread_mutex_t CRITICAL_SECTION;
#define InitializeCriticalSection(m) pthread_mutex_init((m), NULL)
#define EnterCriticalSection(m) pthread_mutex_lock(m)
#define LeaveCriticalSection(m) pthread_mutex_unlock(m)
#define GetCurrentProcessId() ((unsigned long)getpid())
static inline unsigned long long GetTickCount64(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long long)t.tv_sec * 1000u + (unsigned long long)t.tv_nsec / 1000000u;
}
/* 100 ns steps since 1601, as Windows counts them */
typedef struct FILETIME { unsigned int dwLowDateTime, dwHighDateTime; } FILETIME;
static inline void GetSystemTimeAsFileTime(FILETIME *ft)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    const unsigned long long n = ((unsigned long long)t.tv_sec + 11644473600ull) * 10000000ull + (unsigned long long)t.tv_nsec / 100u;
    ft->dwLowDateTime = (unsigned int)n;
    ft->dwHighDateTime = (unsigned int)(n >> 32);
}
static inline void SecureZeroMemory(void *p, size_t n)
{
    volatile unsigned char *b = (volatile unsigned char *)p;
    while (n--) *b++ = 0;
}

/* src/bof_ap_net.c's worker thread. A wait that runs out leaves the thread to end by itself, as on Windows. */
#include <stdlib.h>
typedef long LONG;
typedef unsigned int DWORD;
typedef void *LPVOID;
#define WINAPI
#define InterlockedExchange(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define Sleep(ms) usleep((useconds_t)(ms) * 1000u)
typedef struct BofThread { DWORD (*fn)(LPVOID); LPVOID arg; int done, refs; } BofThread, *HANDLE;
static inline void bof_thread_release(BofThread *t) { if (__atomic_sub_fetch(&t->refs, 1, __ATOMIC_SEQ_CST) == 0) free(t); }
static inline void *bof_thread_main(void *p)
{
    BofThread *t = (BofThread *)p;
    t->fn(t->arg);
    __atomic_store_n(&t->done, 1, __ATOMIC_SEQ_CST);
    bof_thread_release(t);
    return NULL;
}
static inline HANDLE CreateThread(void *sec, size_t stack, DWORD (*fn)(LPVOID), LPVOID arg, DWORD flags, DWORD *id)
{
    (void)sec; (void)stack; (void)flags; (void)id;
    BofThread *t = (BofThread *)calloc(1, sizeof *t);
    pthread_t h;
    if (!t) return NULL;
    t->fn = fn; t->arg = arg; t->refs = 2;
    if (pthread_create(&h, NULL, bof_thread_main, t) != 0) { free(t); return NULL; }
    pthread_detach(h);
    return t;
}
static inline DWORD WaitForSingleObject(HANDLE t, DWORD ms)
{
    for (DWORD waited = 0; !__atomic_load_n(&t->done, __ATOMIC_SEQ_CST); waited += 5) {
        if (waited >= ms) return 0x102;   /* WAIT_TIMEOUT */
        Sleep(5);
    }
    return 0;
}
static inline void CloseHandle(HANDLE t) { bof_thread_release(t); }

/* Android 8 and 9 have no timespec_get (the engine's shader_warmup.h asks it for the time of day). */
#if defined(__ANDROID__) && __ANDROID_API__ < 29
#ifndef TIME_UTC
#define TIME_UTC 1
#endif
static inline int bof_timespec_get(struct timespec *t, int base) { return clock_gettime(CLOCK_REALTIME, t) == 0 ? base : 0; }
#define timespec_get bof_timespec_get
#endif
#endif
#endif
