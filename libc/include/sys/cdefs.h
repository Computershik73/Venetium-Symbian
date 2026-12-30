/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 * What Chromium uses of glibc's <sys/cdefs.h>, which musl has not. */
#ifndef VS_SYS_CDEFS_H_
#define VS_SYS_CDEFS_H_
#ifdef __cplusplus
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#define __THROW
#else
#define __BEGIN_DECLS
#define __END_DECLS
#define __THROW
#endif
#define __P(arguments) arguments
#define __CONCAT(a, b) a##b
#define __STRING(x) #x
#endif
