/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The threads and semaphores of the PS2 kernel, on top of POSIX threads. See fake_kernel.c. */
#ifndef fake_ps2_kernel_h_
#define fake_ps2_kernel_h_

typedef int s32;
typedef unsigned long long u64;

#define THS_RUN     0x01
#define THS_READY   0x02
#define THS_DORMANT 0x10

typedef struct
{
    int status;
    void *func;
    void *stack;
    int stack_size;
    void *gp_reg;
    int initial_priority;
    int current_priority;
    unsigned int attr;
    unsigned int option;
} ee_thread_t;

typedef ee_thread_t ee_thread_status_t;

typedef struct
{
    int count;
    int max_count;
    int init_count;
    int wait_threads;
    unsigned int attr;
    unsigned int option;
} ee_sema_t;

extern void *_gp;

/* These return an ID, or a negative number on failure */
int CreateThread(ee_thread_t *thread);
int StartThread(int thread_id, void *args);
int TerminateThread(int thread_id);
int DeleteThread(int thread_id);
int ReleaseWaitThread(int thread_id);
int GetThreadId(void);
int CreateSema(ee_sema_t *sema);
int DeleteSema(int sema_id);
int SignalSema(int sema_id);
int iSignalSema(int sema_id);
int WaitSema(int sema_id);
int PollSema(int sema_id);
int ReferSemaStatus(int sema_id, ee_sema_t *info);

/* Returns the state of the thread (THS_*), or a negative number on failure */
int ReferThreadStatus(int thread_id, ee_thread_status_t *info);

/* Returns the previous priority, or a negative number on failure */
int ChangeThreadPriority(int thread_id, int priority);

#define ExitHandler() ((void)0)

/* For the tests */

/* What exists right now, without the main thread */
extern int FakePS2_CountThreads(void);
extern int FakePS2_CountSemaphores(void);

/* Makes StartThread() fail */
extern bool fake_ps2_cant_start_threads;

/* Waits until a thread has ended. Doesn't return if that takes too long. */
extern void FakePS2_WaitUntilDormant(int thread_id);

#endif /* fake_ps2_kernel_h_ */
