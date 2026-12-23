; Kernel entry, interrupt stubs, system call entry and context switch.
bits 64
default rel

extern kmain
extern isr_dispatch
extern syscall_dispatch
global kernel_entry
global isr_table
global syscall_entry
global context_switch
global thread_trampoline
global enter_user
extern thread_start

section .text.entry
kernel_entry:                       ; rdi = struct boot_info *
    cli
    lea rsp, [boot_stack_top]
    xor ebp, ebp
    call kmain
.hang:
    hlt
    jmp .hang

section .text

%macro PUSH_REGS 0
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
%endmacro
%macro POP_REGS 0
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
%endmacro

%assign i 0
%rep 256
isr_stub_%+i:
  %if (i == 8) || (i >= 10 && i <= 14) || (i == 17) || (i == 21) || (i == 29) || (i == 30)
  %else
    push qword 0                    ; keep the frame uniform when the CPU pushes no error code
  %endif
    push qword i
    jmp isr_common
%assign i i+1
%endrep

isr_common:
    test byte [rsp + 24], 3         ; interrupted CS: from user mode?
    jz .from_kernel
    swapgs
.from_kernel:
    PUSH_REGS
    mov rdi, rsp
    lea rbp, [rsp + 8*8]            ; let backtraces continue through the saved rbp
    cld
    call isr_dispatch
isr_return:
    POP_REGS
    test byte [rsp + 24], 3
    jz .to_kernel
    swapgs
.to_kernel:
    add rsp, 16
    iretq

syscall_entry:
    swapgs
    mov [gs:8], rsp                 ; stash the user stack pointer
    mov rsp, [gs:0]                 ; per-thread kernel stack
    push qword 0x1B
    push qword [gs:8]
    push r11
    push qword 0x23
    push rcx
    push qword 0
    push qword 0x100                ; pseudo vector: system call
    PUSH_REGS
    mov rdi, rsp
    xor ebp, ebp
    call syscall_dispatch           ; takes the lock of the kernel, then allows interrupts
    POP_REGS
    add rsp, 16
    pop rcx                         ; rip
    add rsp, 8
    pop r11                         ; rflags
    pop rsp                         ; user stack
    swapgs
    o64 sysret

; int user_memcpy(void *dst, const void *src, size_t n): 0, or 1 when a page could not be provided.
; The page fault handler continues at user_memcpy_fail; nothing is on the stack at that point.
global user_memcpy, user_memcpy_fail
user_memcpy:
    mov rcx, rdx
    rep movsb
    xor eax, eax
    ret
user_memcpy_fail:
    mov eax, 1
    ret

; u64 efi_enter(u64 function, u64 cr3, u64 stack, const u64 args[5]): call the firmware, which uses the calling convention of Windows,
; with page tables and a stack of its own. Interrupts are off. When the firmware does something it must not do, exception()
; continues at efi_fault.
global efi_enter, efi_fault
efi_enter:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [efi_rsp], rsp
    mov rax, cr3
    mov [efi_cr3], rax
    mov r10, rdi
    mov r11, [rcx + 8]
    mov r8, [rcx + 16]
    mov r9, [rcx + 24]
    mov rax, [rcx + 32]
    mov rcx, [rcx]
    mov cr3, rsi
    lea rsp, [rdx - 48]             ; room for four arguments, then the fifth
    mov [rsp + 32], rax
    mov rdx, r11
    xor ebp, ebp
    fninit
    push qword 0x1F80
    ldmxcsr [rsp]
    add rsp, 8
    cld
    call r10
efi_leave:
    cli
    cld
    mov rcx, [efi_cr3]
    mov cr3, rcx
    mov rsp, [efi_rsp]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
efi_fault:
    mov rax, 0x8000000000000015     ; aborted
    jmp efi_leave

; void context_switch(u64 *save_rsp, u64 load_rsp)
context_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdi], rsp
    mov rsp, rsi
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

; First code executed by every new thread. r12 = function, r13 = argument.
thread_trampoline:
    mov rdi, r12
    mov rsi, r13
    xor ebp, ebp
    call thread_start
    ud2

; void enter_user(struct regs *frame): leave the kernel through a prepared frame
enter_user:
    cli
    mov rsp, rdi
    jmp isr_return

; Where the other cores begin. smp.c copies this to a page below 640 KiB. It leads from 16 through 32 to 64 bits.
section .rodata
global ap_code, ap_code_end, ap_info
align 16
bits 16
ap_code:
    cli
    cld
    mov ax, cs
    mov ds, ax
    xor ebx, ebx
    mov bx, ax
    shl ebx, 4                      ; the address of this page, from here on in ebx
    lea eax, [ebx + ap_gdt - ap_code]
    mov [ap_gdtr - ap_code + 2], eax
    lea eax, [ebx + ap_32 - ap_code]
    mov [ap_to32 - ap_code], eax
    lea eax, [ebx + ap_64 - ap_code]
    mov [ap_to64 - ap_code], eax
    o32 lgdt [ap_gdtr - ap_code]
    mov eax, cr0
    and eax, 0x9FFFFFFF             ; with caches
    or al, 1
    mov cr0, eax
    jmp dword far [ap_to32 - ap_code]
bits 32
ap_32:
    mov eax, 0x10
    mov ds, eax
    mov es, eax
    mov ss, eax
    mov eax, cr4
    or eax, 1 << 5                  ; PAE
    mov cr4, eax
    mov eax, [ebx + ap_info - ap_code]
    mov cr3, eax
    mov ecx, 0xC0000080             ; EFER: 64 bits, and the bit that forbids execution
    rdmsr
    or eax, [ebx + ap_info - ap_code + 8]
    wrmsr
    mov eax, cr0
    or eax, 1 << 31
    mov cr0, eax
    jmp far [ebx + ap_to64 - ap_code]
bits 64
ap_64:
    mov rdi, [rbx + ap_info - ap_code + 16]
    mov rsp, [rbx + ap_info - ap_code + 24]
    mov rax, [rbx + ap_info - ap_code + 32]
    xor ebp, ebp
    call rax
align 8
ap_gdt:
    dq 0, 0x00CF9A000000FFFF, 0x00CF92000000FFFF, 0x00AF9A000000FFFF
ap_gdtr:
    dw $ - ap_gdt - 1
    dd 0
align 4
ap_to32:
    dd 0
    dw 0x08
align 4
ap_to64:
    dd 0
    dw 0x18
align 8
ap_info:                            ; struct ap_info
    dq 0, 0, 0, 0, 0
ap_code_end:

align 8
isr_table:
%assign i 0
%rep 256
    dq isr_stub_%+i
%assign i i+1
%endrep

section .bss
align 16
efi_rsp: resq 1
efi_cr3: resq 1
boot_stack:
    resb 32768
boot_stack_top:
