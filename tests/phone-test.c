/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 * out/vstest.sis: libc-test.c and kernel-test.c, one after the other. */
#include <stdio.h>
int libc_test(int argc, char** argv);
int kernel_test(int argc, char** argv);
int main(int argc, char** argv) {
  puts("-- libc"); int a = libc_test(argc, argv);
  puts("-- kernel"); int b = kernel_test(argc, argv);
  puts(a || b ? "== FAILED" : "== all right"); return a || b;
}
