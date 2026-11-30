#ifndef IME_TSF_LOCK_H
#define IME_TSF_LOCK_H

#include <stdbool.h>

/* Kept independent of COM so the lock state can be exercised on every host. */
typedef enum { IME_TSF_UNLOCKED, IME_TSF_READ, IME_TSF_READWRITE } ime_tsf_access;
typedef enum { IME_TSF_GRANTED, IME_TSF_ASYNC, IME_TSF_SYNC_DENIED } ime_tsf_lock_result;

typedef struct {
    ime_tsf_access active;
    ime_tsf_access pending;
} ime_tsf_lock;

ime_tsf_lock_result ime_tsf_request_lock(ime_tsf_lock *lock, ime_tsf_access access, bool synchronous);
void ime_tsf_end_grant(ime_tsf_lock *lock);
ime_tsf_access ime_tsf_grant_pending(ime_tsf_lock *lock);
bool ime_tsf_has_access(const ime_tsf_lock *lock, ime_tsf_access minimum);

#endif
