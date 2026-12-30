/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * The files Chromium reads at its start, as constants of the engine's image: the
 * phone reads the pages of them that are used from the disk, as it does with
 * code, and drops them again when memory is short. As files they would be
 * read whole into memory that is not given back: 12 MB. */
#define FILE_(name, path) \
	.section .rodata.name,"a",%progbits; .p2align 6; .global name; .type name,%object; \
name:	.incbin path; .global name##_end; name##_end: .byte 0; .size name, name##_end - name

FILE_(vs_icu_data, "icudtl.dat")
FILE_(vs_v8_snapshot, "snapshot_blob.bin")
FILE_(vs_resources, "content_shell.pak")
/* EasyList and EasyPrivacy, indexed (Venetium-iOS' tools/build-filters.sh). */
FILE_(vs_filters, "filters/filters.indexed")

	.section .note.GNU-stack,"",%progbits
