/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * The engine's image: two parts, which the loader places apart from each
 * other. What never changes is all in the first one, C++'s tables of
 * addresses too: Symbian reads that part from the disk page by page as it is
 * used and drops it again when memory is short, while every byte of the
 * second one is memory for as long as the program runs. */
ENTRY(vs_entry)
PHDRS
{
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
  tls PT_TLS FLAGS(4);
  dynamic PT_DYNAMIC FLAGS(4);
}
SECTIONS
{
  . = 0x10000000;
  .rodata : { *(.rodata .rodata.*) } :code
  .tdata : { *(.tdata .tdata.*) } :code :tls
  .tbss : { *(.tbss .tbss.*) } :code :tls
  .data.rel.ro : { *(.data.rel.ro .data.rel.ro.*) } :code
  .init_array : {
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
    PROVIDE_HIDDEN(__init_array_end = .);
  } :code
  .fini_array : {
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
    KEEP(*(.fini_array))
    PROVIDE_HIDDEN(__fini_array_end = .);
  } :code
  .got : { *(.got .got.*) } :code
  /* What the profile says is never run by itself, and what runs most by itself: a page
   * of 4 KB that is fetched for one function then has others in it that are wanted too.
   * (The first pattern that fits takes a section: so the cold ones are named first.) */
  .text : ALIGN(64) {
    *(.text.unlikely .text.unlikely.* .text.split.*)
    . = ALIGN(4096);
    *(.text.hot .text.hot.* .text.startup .text.startup.*)
    *(.text .text.*)
  } :code
  . = 0x40000000;
  .data : { *(.data .data.*) } :data
  /* Chromium's variables it wants to lock: pages of their own. */
  protected_memory : ALIGN(4096) { *(protected_memory) . = ALIGN(4096); } :data
  protected_memory_buffer : ALIGN(4096) { *(protected_memory_buffer) . = ALIGN(4096); } :data
  .bss : { *(.bss .bss.* COMMON) } :data
  .dynamic : { *(.dynamic) } :dynamic
  .rel.dyn : { *(.rel.dyn .rel.*) } :NONE
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .eh_frame* .note.* .comment) }
}
