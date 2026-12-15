#ifndef DC_PLATFORM_H
#define DC_PLATFORM_H

/**
 * @file dc_platform.h
 * @brief Internal cross-platform runtime helpers (clocks, mutexes, condvars, threads, CPU topology).
 */

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef SRWLOCK dc_platform_mutex_t;
typedef CONDITION_VARIABLE dc_platform_cond_t;
typedef HANDLE dc_platform_thread_t;
#else
#include <pthread.h>
typedef pthread_mutex_t dc_platform_mutex_t;
typedef pthread_cond_t dc_platform_cond_t;
typedef pthread_t dc_platform_thread_t;
#endif

typedef void (*dc_platform_thread_fn)(void* arg);

#ifdef __cplusplus
extern "C" {
#endif

int dc_platform_now_monotonic_ms(uint64_t* out_ms);
int dc_platform_now_epoch_ms(uint64_t* out_ms);
void dc_platform_sleep_ms(uint64_t ms);
size_t dc_platform_cpu_count(void);

int dc_platform_localtime_safe(const time_t* t, struct tm* out);
int dc_platform_gmtime_safe(const time_t* t, struct tm* out);

int dc_platform_mutex_init(dc_platform_mutex_t* mutex);
void dc_platform_mutex_destroy(dc_platform_mutex_t* mutex);
int dc_platform_mutex_lock(dc_platform_mutex_t* mutex);
int dc_platform_mutex_unlock(dc_platform_mutex_t* mutex);

int dc_platform_cond_init(dc_platform_cond_t* cond);
void dc_platform_cond_destroy(dc_platform_cond_t* cond);
int dc_platform_cond_wait(dc_platform_cond_t* cond, dc_platform_mutex_t* mutex);
int dc_platform_cond_wait_ms(dc_platform_cond_t* cond, dc_platform_mutex_t* mutex, uint32_t timeout_ms);
void dc_platform_cond_signal(dc_platform_cond_t* cond);
void dc_platform_cond_broadcast(dc_platform_cond_t* cond);

int dc_platform_thread_create(dc_platform_thread_t* thread, dc_platform_thread_fn fn, void* arg);
int dc_platform_thread_join(dc_platform_thread_t thread);

#ifdef __cplusplus
}
#endif

#endif /* DC_PLATFORM_H */
