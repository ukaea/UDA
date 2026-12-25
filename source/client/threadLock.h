#pragma once

// Internal to the client library (not installed)

#include "accAPI.h"

namespace uda
{
namespace client
{

/**
 * Held by an API function for a whole request: only one thread at a time uses the connections, a thread goes back to the one
 * it used last, and the one that this request ends with is recorded for its next. Every function that calls idamClient()
 * must hold it. Not recursive.
 */
class ThreadLock
{
  public:
    ThreadLock() { udaLockThread(); }
    ~ThreadLock() { udaUnlockThread(); }
    ThreadLock(const ThreadLock&) = delete;
    ThreadLock& operator=(const ThreadLock&) = delete;
};

} // namespace client
} // namespace uda
