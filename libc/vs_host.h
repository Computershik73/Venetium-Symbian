/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * What the engine's image and the program that loads it know of each other.
 *
 * The engine (Chromium with musl) is one position-dependent image without
 * imports. Whoever loads it -- host/symbian on a phone, host/qemu on a PC --
 * gives it a stack and this table; everything the engine wants of the system
 * goes through `syscall`, with Linux' numbers and conventions (EABI, time64)
 * and the few of our own below.
 */
#ifndef VS_HOST_H_
#define VS_HOST_H_

#ifdef __cplusplus
extern "C" {
#endif

#define VS_HOST_VERSION 1

/* Stacks. Every thread that runs the engine's code does so on a stack from
 * VS_SYS_stack_alloc: a slot of VS_STACK_SLOT bytes, aligned to its size, of
 * which the lowest `size` bytes are backed by memory. The slot's first word
 * is the thread's pointer (what __aeabi_read_tp returns), found from the
 * stack pointer alone: Symbian has no thread register for a program to set. */
#define VS_STACK_SLOT 0x100000u

/* Our own calls. Linux' for 32-bit ARM end below 500 and at 0xf0000. */
#define VS_SYS_BASE 0x5600
#define VS_SYS_stack_alloc (VS_SYS_BASE + 0) /* (size) -> slot or -errno */
#define VS_SYS_stack_free (VS_SYS_BASE + 1)  /* (slot) */
/* (fn, sp, arg, int* tid_here, int* clear_here) -> tid or -errno. `clear_here`
 * is zeroed and woken (futex) when the thread has ended, as Linux'
 * CLONE_CHILD_CLEARTID does. */
#define VS_SYS_thread_start (VS_SYS_BASE + 2)
#define VS_SYS_exit_free (VS_SYS_BASE + 3) /* (slot): free it, end the thread */
#define VS_SYS_log (VS_SYS_BASE + 4)       /* (text, length) */
/* (address, size): code was written there, the caches are to be told. */
#define VS_SYS_cacheflush (VS_SYS_BASE + 5)
/* Memory: (VsMemory*) */
#define VS_SYS_memory (VS_SYS_BASE + 6)

/* (address, size): the memory of these pages goes back, their addresses stay.
 * VS_SYS_commit (mprotect does it too) backs them again, with zeros. */
#define VS_SYS_decommit (VS_SYS_BASE + 7)
#define VS_SYS_commit (VS_SYS_BASE + 8)

/* (name, sockaddr_in[], how many): the addresses of a name -> their number. */
#define VS_SYS_resolve (VS_SYS_BASE + 9)

/* (1 or 0): a page moves under the finger, or does no more. While it does, its
 * scripts come after everything else that wants the processor. */
#define VS_SYS_scrolling (VS_SYS_BASE + 10)
/* () -> how long the processor has had nothing to do since the start,
 * milliseconds (31 bits), or -ENOSYS */
#define VS_SYS_idle (VS_SYS_BASE + 11)
/* (): the log is told what the engine's memory is: stacks, shared, code... */
#define VS_SYS_memory_tell (VS_SYS_BASE + 12)

/* From here on: the program around the engine (engine/venetium_symbian). */
#define VS_SYS_APP (VS_SYS_BASE + 0x100)

/* mmap: this memory will hold generated code (Symbian keeps such memory in
 * chunks of their own, which are executable from the start). */
#define VS_MAP_CODE 0x10000000

typedef struct VsMemory {
  unsigned total;         /* bytes of RAM in the device */
  unsigned free;          /* of them, free now */
  unsigned mapped;        /* backed by memory for the engine */
  unsigned reserved;      /* addresses the engine holds */
  unsigned address_space; /* addresses there are for it */
} VsMemory;

typedef long (*VsSyscall)(long n, long a, long b, long c, long d, long e, long f);

typedef struct VsStart {
  unsigned version;
  VsSyscall syscall;
  /* The thread-local variables' first values, from the image. */
  const void* tls_image;
  unsigned tls_file_size;
  unsigned tls_size;
  unsigned tls_align;
  /* argc, argv[], 0, envp[], 0, auxv[]: as Linux puts it on a stack. */
  long* arguments;
} VsStart;

/* The image's entry: called on a stack from VS_SYS_stack_alloc, returns never
 * (exit_group ends it). */
typedef void (*VsEntry)(const VsStart* start);

#ifdef __cplusplus
}
#endif

#endif /* VS_HOST_H_ */
