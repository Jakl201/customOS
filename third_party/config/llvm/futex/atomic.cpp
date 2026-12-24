/* For Xevyron OS: atomic.cpp of libc++ takes the way of Linux, whose two calls <linux/futex.h> beside this file translates. The headers come first, they must not see the name. */
#include <__thread/timed_backoff_policy.h>
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <new>
#include <thread>
#include <type_traits>
#include <unistd.h>
#define __linux__ 1
#include "../../../llvm/libcxx/src/atomic.cpp"
