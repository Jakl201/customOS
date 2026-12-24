/* The system library for xcc, linked once and for all to a place of its own. main is where every program of xcc begins, see BASE in user/bin/xcc/xcc.h. */
ENTRY(_start)
main = 0x401000;
HIDDEN(__tls_start = 0); HIDDEN(__tdata_end = 0); HIDDEN(__tls_end = 0); HIDDEN(__tls_align = 1); /* xcc knows no thread-local variables */
HIDDEN(__init_start = 0); HIDDEN(__init_end = 0); HIDDEN(__fini_start = 0); HIDDEN(__fini_end = 0); /* and nothing that runs before main */
PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }
SECTIONS {
    . = 0x10000000;
    .text : { *(.text .text.*) } :text
    . = ALIGN(4096);
    .rodata : { *(.rodata .rodata.*) } :rodata
    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.*) *(COMMON) } :data
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) *(.debug*) }
}
