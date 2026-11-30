#include "tsf_lock.h"

ime_tsf_lock_result ime_tsf_request_lock(ime_tsf_lock *lock, ime_tsf_access access, bool synchronous)
{
    if (lock->active == IME_TSF_UNLOCKED) {
        if (synchronous || lock->pending == IME_TSF_UNLOCKED) {
            lock->active = access;
            lock->pending = IME_TSF_UNLOCKED;
            return IME_TSF_GRANTED;
        }
    } else if (synchronous) {
        return IME_TSF_SYNC_DENIED;
    }

    if (access > lock->pending) {
        lock->pending = access;
    }
    return IME_TSF_ASYNC;
}

void ime_tsf_end_grant(ime_tsf_lock *lock)
{
    lock->active = IME_TSF_UNLOCKED;
}

ime_tsf_access ime_tsf_grant_pending(ime_tsf_lock *lock)
{
    if (lock->active != IME_TSF_UNLOCKED) {
        return IME_TSF_UNLOCKED;
    }
    lock->active = lock->pending;
    lock->pending = IME_TSF_UNLOCKED;
    return lock->active;
}

bool ime_tsf_has_access(const ime_tsf_lock *lock, ime_tsf_access minimum)
{
    return minimum != IME_TSF_UNLOCKED && lock->active >= minimum;
}
