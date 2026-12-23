; Program entry: rdi = argc, rsi = argv; the environment follows the end of argv.
bits 64
global _start
extern xev_main
section .text
_start:
    xor ebp, ebp
    and rsp, -16
    call xev_main
    ud2
