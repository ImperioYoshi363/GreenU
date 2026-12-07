// Imitacion minima de coreinit/mutex.h de wut para compilar stream.c en la PC (Windows).
#pragma once
#include <windows.h>

typedef struct
{
   CRITICAL_SECTION cs;
} OSMutex;

static inline void OSInitMutex(OSMutex *m)
{
   InitializeCriticalSection(&m->cs);
}

static inline void OSLockMutex(OSMutex *m)
{
   EnterCriticalSection(&m->cs);
}

static inline void OSUnlockMutex(OSMutex *m)
{
   LeaveCriticalSection(&m->cs);
}
