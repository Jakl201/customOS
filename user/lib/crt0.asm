; Program entry: rdi = argc, rsi = argv.
bits 64
global _start
extern nova_main
section .text
_start:
    xor ebp, ebp
    and rsp, -16
    call nova_main
    ud2
