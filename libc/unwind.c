/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * What libc++abi and Rust's std call to go up the stack. Nothing in the engine
 * throws (-fno-exceptions, panic = abort) and its image has no tables to go up
 * by (libc/image.ld leaves them out): a throw is the end, and a backtrace is
 * empty. */
#include <stdint.h>
#include <stdlib.h>

enum { END_OF_STACK = 5, FAILURE = 9 };

#define END(name) int name(void); int name(void) { abort(); }
END(_Unwind_RaiseException)
END(_Unwind_Resume)
END(_Unwind_Resume_or_Rethrow)
END(_Unwind_ForcedUnwind)
END(__gnu_unwind_frame)

void _Unwind_DeleteException(void* e);
void _Unwind_DeleteException(void* e) {}
void _Unwind_Complete(void* e);
void _Unwind_Complete(void* e) {}
int _Unwind_Backtrace(void* step, void* arg);
int _Unwind_Backtrace(void* step, void* arg) { return END_OF_STACK; }
int _Unwind_VRS_Get(void* c, int k, uint32_t n, int r, void* v);
int _Unwind_VRS_Get(void* c, int k, uint32_t n, int r, void* v) { return FAILURE; }
int _Unwind_VRS_Set(void* c, int k, uint32_t n, int r, void* v);
int _Unwind_VRS_Set(void* c, int k, uint32_t n, int r, void* v) { return FAILURE; }
int _Unwind_VRS_Pop(void* c, int k, uint32_t n, int r);
int _Unwind_VRS_Pop(void* c, int k, uint32_t n, int r) { return FAILURE; }

#define NONE(name) uintptr_t name(void* c); uintptr_t name(void* c) { return 0; }
NONE(_Unwind_GetLanguageSpecificData)
NONE(_Unwind_GetRegionStart)
NONE(_Unwind_GetTextRelBase)
NONE(_Unwind_GetDataRelBase)
NONE(_Unwind_GetIP)
NONE(_Unwind_GetCFA)
NONE(_Unwind_FindEnclosingFunction)
uintptr_t _Unwind_GetIPInfo(void* c, int* before);
uintptr_t _Unwind_GetIPInfo(void* c, int* before) { if (before) *before = 0; return 0; }
uintptr_t _Unwind_GetGR(void* c, int r);
uintptr_t _Unwind_GetGR(void* c, int r) { return 0; }
void _Unwind_SetGR(void* c, int r, uintptr_t v);
void _Unwind_SetGR(void* c, int r, uintptr_t v) {}
void _Unwind_SetIP(void* c, uintptr_t v);
void _Unwind_SetIP(void* c, uintptr_t v) {}
int __aeabi_unwind_cpp_pr0(int s, void* e, void* c);
int __aeabi_unwind_cpp_pr0(int s, void* e, void* c) { return FAILURE; }
int __aeabi_unwind_cpp_pr1(int s, void* e, void* c);
int __aeabi_unwind_cpp_pr1(int s, void* e, void* c) { return FAILURE; }
int __aeabi_unwind_cpp_pr2(int s, void* e, void* c);
int __aeabi_unwind_cpp_pr2(int s, void* e, void* c) { return FAILURE; }
