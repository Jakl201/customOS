ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); tls PT_TLS FLAGS(4); }
SECTIONS {
    . = 0x400000;
    .text : { *(.text .text.*) } :text
    . = ALIGN(4096);
    .rodata : { *(.rodata .rodata.*) } :rodata
    /* C++: how to leave a function when an exception passes through it, and what runs before main and at the end */
    .eh_frame_hdr : { *(.eh_frame_hdr) } :rodata
    .eh_frame : { __eh_frame_start = .; KEEP(*(.eh_frame)) __eh_frame_end = .; } :rodata
    .gcc_except_table : { *(.gcc_except_table .gcc_except_table.*) } :rodata
    __eh_frame_hdr_start = SIZEOF(.eh_frame_hdr) > 0 ? ADDR(.eh_frame_hdr) : 0;
    __eh_frame_hdr_end = __eh_frame_hdr_start + SIZEOF(.eh_frame_hdr);
    .init_array : ALIGN(8) { __init_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) __init_end = .; } :rodata
    .fini_array : ALIGN(8) { __fini_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*))) KEEP(*(.fini_array)) __fini_end = .; } :rodata
    . = ALIGN(4096);
    .tdata : { __tls_start = .; *(.tdata .tdata.*) __tdata_end = .; } :data :tls
    .tbss : { *(.tbss .tbss.*) __tls_end = .; } :data :tls
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.*) *(COMMON) } :data
    __tls_align = MAX(ALIGNOF(.tdata), ALIGNOF(.tbss)); /* tls_tp() in user/lib/libc.c lays them out for each thread */
    /DISCARD/ : { *(.comment) *(.note*) }
}
