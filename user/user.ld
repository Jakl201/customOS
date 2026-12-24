ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); tls PT_TLS FLAGS(4); }
SECTIONS {
    . = 0x400000;
    .text : { *(.text .text.*) } :text
    . = ALIGN(4096);
    .rodata : { *(.rodata .rodata.*) } :rodata
    . = ALIGN(4096);
    .tdata : { __tls_start = .; *(.tdata .tdata.*) __tdata_end = .; } :data :tls
    .tbss : { *(.tbss .tbss.*) __tls_end = .; } :data :tls
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.*) *(COMMON) } :data
    __tls_align = MAX(ALIGNOF(.tdata), ALIGNOF(.tbss)); /* tls_tp() in user/lib/libc.c lays them out for each thread */
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) }
}
