#pragma once
#include <time.h>
#include <sched.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct xev_pthread *pthread_t;
typedef struct { unsigned size; int detached; } pthread_attr_t;
typedef struct { volatile unsigned v; int kind, depth; pthread_t owner; } pthread_mutex_t;
typedef int pthread_mutexattr_t, pthread_condattr_t, pthread_rwlockattr_t;
struct xev_waiter;
typedef struct { unsigned lock; int monotonic; struct xev_waiter *first, *last; } pthread_cond_t;
typedef struct { pthread_mutex_t m; pthread_cond_t c; int readers, writer; } pthread_rwlock_t;
typedef volatile unsigned pthread_once_t;
typedef unsigned pthread_key_t;
#define PTHREAD_MUTEX_INITIALIZER {0}
#define PTHREAD_COND_INITIALIZER {0, 0, 0, 0}
#define PTHREAD_RWLOCK_INITIALIZER {{0}, {0, 0, 0, 0}, 0, 0}
#define PTHREAD_ONCE_INIT 0
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
enum { PTHREAD_MUTEX_NORMAL, PTHREAD_MUTEX_RECURSIVE, PTHREAD_MUTEX_ERRORCHECK, PTHREAD_MUTEX_DEFAULT = 0 };
int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *arg), pthread_join(pthread_t t, void **result), pthread_detach(pthread_t t);
__attribute__((noreturn)) void pthread_exit(void *result);
pthread_t pthread_self(void);
int pthread_equal(pthread_t a, pthread_t b);
int pthread_attr_init(pthread_attr_t *a), pthread_attr_destroy(pthread_attr_t *a), pthread_attr_setstacksize(pthread_attr_t *a, size_t n), pthread_attr_setdetachstate(pthread_attr_t *a, int d);
int pthread_mutexattr_init(pthread_mutexattr_t *a), pthread_mutexattr_settype(pthread_mutexattr_t *a, int kind), pthread_mutexattr_destroy(pthread_mutexattr_t *a);
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a), pthread_mutex_destroy(pthread_mutex_t *m), pthread_mutex_lock(pthread_mutex_t *m), pthread_mutex_trylock(pthread_mutex_t *m), pthread_mutex_unlock(pthread_mutex_t *m);
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a), pthread_cond_destroy(pthread_cond_t *c), pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m), pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *until);
int pthread_condattr_init(pthread_condattr_t *a), pthread_condattr_destroy(pthread_condattr_t *a), pthread_condattr_setclock(pthread_condattr_t *a, int clock), pthread_condattr_getclock(const pthread_condattr_t *a, int *clock);
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *until), pthread_mutex_clocklock(pthread_mutex_t *m, int clock, const struct timespec *until), pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, int clock, const struct timespec *until);
int pthread_rwlock_tryrdlock(pthread_rwlock_t *l), pthread_rwlock_trywrlock(pthread_rwlock_t *l);
int pthread_cond_signal(pthread_cond_t *c), pthread_cond_broadcast(pthread_cond_t *c);
int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a), pthread_rwlock_destroy(pthread_rwlock_t *l), pthread_rwlock_rdlock(pthread_rwlock_t *l), pthread_rwlock_wrlock(pthread_rwlock_t *l), pthread_rwlock_unlock(pthread_rwlock_t *l);
int pthread_once(pthread_once_t *o, void (*f)(void));
int pthread_key_create(pthread_key_t *k, void (*end)(void *)), pthread_key_delete(pthread_key_t k), pthread_setspecific(pthread_key_t k, const void *v); /* up to 128 */
void *pthread_getspecific(pthread_key_t k);
#ifdef __cplusplus
}
#endif
