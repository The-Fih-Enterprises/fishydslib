/**
 * @file dc_platform.c
 * @brief Internal cross-platform runtime helpers.
 */

#include "core/dc_platform.h"
#include "core/dc_alloc.h"

#include <errno.h>

#if !defined(_WIN32)
#include <time.h>
#include <unistd.h>
#endif

int dc_platform_now_monotonic_ms(uint64_t* out_ms) {
    if (!out_ms) return 0;
#if defined(_WIN32)
    *out_ms = (uint64_t)GetTickCount64();
    return 1;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    if (ts.tv_sec < 0 || ts.tv_nsec < 0) return 0;
    *out_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    return 1;
#endif
}

int dc_platform_now_epoch_ms(uint64_t* out_ms) {
    if (!out_ms) return 0;
#if defined(_WIN32)
    FILETIME ft;
    ULARGE_INTEGER ticks;
    const uint64_t epoch_bias_100ns = 116444736000000000ULL;
    GetSystemTimeAsFileTime(&ft);
    ticks.LowPart = ft.dwLowDateTime;
    ticks.HighPart = ft.dwHighDateTime;
    if (ticks.QuadPart < epoch_bias_100ns) return 0;
    *out_ms = (ticks.QuadPart - epoch_bias_100ns) / 10000ULL;
    return 1;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    if (ts.tv_sec < 0 || ts.tv_nsec < 0) return 0;
    *out_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    return 1;
#endif
}

void dc_platform_sleep_ms(uint64_t ms) {
    if (ms == 0) return;
#if defined(_WIN32)
    while (ms > 0) {
        DWORD chunk = (ms > 0xFFFFFFFFULL) ? 0xFFFFFFFFUL : (DWORD)ms;
        Sleep(chunk);
        ms -= (uint64_t)chunk;
    }
#else
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000ULL);
    req.tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
    }
#endif
}

size_t dc_platform_cpu_count(void) {
#if defined(_WIN32)
    DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (count == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        count = si.dwNumberOfProcessors;
    }
    return count > 0 ? (size_t)count : 1u;
#else
    long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? (size_t)count : 1u;
#endif
}

int dc_platform_localtime_safe(const time_t* t, struct tm* out) {
    if (!t || !out) return 0;
#if defined(_WIN32) || defined(__STDC_LIB_EXT1__)
    return localtime_s(out, t) == 0;
#elif defined(_POSIX_VERSION) || defined(__unix__) || defined(__APPLE__)
    return localtime_r(t, out) != NULL;
#else
    struct tm* tmp = localtime(t);
    if (!tmp) return 0;
    *out = *tmp;
    return 1;
#endif
}

int dc_platform_gmtime_safe(const time_t* t, struct tm* out) {
    if (!t || !out) return 0;
#if defined(_WIN32) || defined(__STDC_LIB_EXT1__)
    return gmtime_s(out, t) == 0;
#elif defined(_POSIX_VERSION) || defined(__unix__) || defined(__APPLE__)
    return gmtime_r(t, out) != NULL;
#else
    struct tm* tmp = gmtime(t);
    if (!tmp) return 0;
    *out = *tmp;
    return 1;
#endif
}

int dc_platform_mutex_init(dc_platform_mutex_t* mutex) {
    if (!mutex) return 0;
#if defined(_WIN32)
    InitializeSRWLock(mutex);
    return 1;
#else
    return pthread_mutex_init(mutex, NULL) == 0;
#endif
}

void dc_platform_mutex_destroy(dc_platform_mutex_t* mutex) {
    if (!mutex) return;
#if !defined(_WIN32)
    (void)pthread_mutex_destroy(mutex);
#else
    (void)mutex;
#endif
}

int dc_platform_mutex_lock(dc_platform_mutex_t* mutex) {
    if (!mutex) return 0;
#if defined(_WIN32)
    AcquireSRWLockExclusive(mutex);
    return 1;
#else
    return pthread_mutex_lock(mutex) == 0;
#endif
}

int dc_platform_mutex_unlock(dc_platform_mutex_t* mutex) {
    if (!mutex) return 0;
#if defined(_WIN32)
    ReleaseSRWLockExclusive(mutex);
    return 1;
#else
    return pthread_mutex_unlock(mutex) == 0;
#endif
}

int dc_platform_cond_init(dc_platform_cond_t* cond) {
    if (!cond) return 0;
#if defined(_WIN32)
    InitializeConditionVariable(cond);
    return 1;
#else
    return pthread_cond_init(cond, NULL) == 0;
#endif
}

void dc_platform_cond_destroy(dc_platform_cond_t* cond) {
    if (!cond) return;
#if !defined(_WIN32)
    (void)pthread_cond_destroy(cond);
#else
    (void)cond;
#endif
}

int dc_platform_cond_wait(dc_platform_cond_t* cond, dc_platform_mutex_t* mutex) {
    if (!cond || !mutex) return 0;
#if defined(_WIN32)
    return SleepConditionVariableSRW(cond, mutex, INFINITE, 0) != 0;
#else
    return pthread_cond_wait(cond, mutex) == 0;
#endif
}

int dc_platform_cond_wait_ms(dc_platform_cond_t* cond, dc_platform_mutex_t* mutex, uint32_t timeout_ms) {
    if (!cond || !mutex) return 0;
#if defined(_WIN32)
    return SleepConditionVariableSRW(cond, mutex, (DWORD)timeout_ms, 0) != 0;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    ts.tv_sec += (time_t)(timeout_ms / 1000u);
    ts.tv_nsec += (long)((timeout_ms % 1000u) * 1000000u);
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(cond, mutex, &ts) == 0;
#endif
}

void dc_platform_cond_signal(dc_platform_cond_t* cond) {
    if (!cond) return;
#if defined(_WIN32)
    WakeConditionVariable(cond);
#else
    (void)pthread_cond_signal(cond);
#endif
}

void dc_platform_cond_broadcast(dc_platform_cond_t* cond) {
    if (!cond) return;
#if defined(_WIN32)
    WakeAllConditionVariable(cond);
#else
    (void)pthread_cond_broadcast(cond);
#endif
}

typedef struct {
    dc_platform_thread_fn fn;
    void* arg;
} dc_platform_thread_start_t;

#if defined(_WIN32)
static DWORD WINAPI dc_platform_thread_trampoline(LPVOID param) {
    dc_platform_thread_start_t* start = (dc_platform_thread_start_t*)param;
    dc_platform_thread_fn fn = start->fn;
    void* arg = start->arg;
    dc_free(start);
    fn(arg);
    return 0;
}
#else
static void* dc_platform_thread_trampoline(void* param) {
    dc_platform_thread_start_t* start = (dc_platform_thread_start_t*)param;
    dc_platform_thread_fn fn = start->fn;
    void* arg = start->arg;
    dc_free(start);
    fn(arg);
    return NULL;
}
#endif

int dc_platform_thread_create(dc_platform_thread_t* thread, dc_platform_thread_fn fn, void* arg) {
    if (!thread || !fn) return 0;
    dc_platform_thread_start_t* start = (dc_platform_thread_start_t*)dc_alloc(sizeof(*start));
    if (!start) return 0;
    start->fn = fn;
    start->arg = arg;
#if defined(_WIN32)
    HANDLE h = CreateThread(NULL, 0, dc_platform_thread_trampoline, start, 0, NULL);
    if (!h) {
        dc_free(start);
        return 0;
    }
    *thread = h;
    return 1;
#else
    if (pthread_create(thread, NULL, dc_platform_thread_trampoline, start) != 0) {
        dc_free(start);
        return 0;
    }
    return 1;
#endif
}

int dc_platform_thread_join(dc_platform_thread_t thread) {
#if defined(_WIN32)
    if (!thread) return 0;
    DWORD rc = WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    return rc == WAIT_OBJECT_0;
#else
    return pthread_join(thread, NULL) == 0;
#endif
}
