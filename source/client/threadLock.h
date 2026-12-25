#pragma once

// Internal to the client library (not installed)

#include "accAPI.h"

namespace uda
{
namespace client
{

/** Whether the calling thread is between udaLockThread() and udaUnlockThread() */
bool threadHoldsLock();

/**
 * Held by an API function for a whole request: only one thread at a time uses the connections, a thread goes back to the one
 * it used last, and the one that this request ends with is recorded for its next. Every function that calls idamClient()
 * must hold it. Does nothing if the calling thread has already called udaLockThread(): its udaUnlockThread() then records the
 * connection.
 */
class ThreadLock
{
  public:
    ThreadLock() : taken_(!threadHoldsLock())
    {
        if (taken_) udaLockThread();
    }
    ~ThreadLock()
    {
        if (taken_) udaUnlockThread();
    }
    ThreadLock(const ThreadLock&) = delete;
    ThreadLock& operator=(const ThreadLock&) = delete;

  private:
    const bool taken_;
};

} // namespace client
} // namespace uda
