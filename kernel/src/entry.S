# Every interrupt, fault and system call comes through here.
.section .text

.macro stub n
.if \n == 8 || (\n >= 10 && \n <= 14) || \n == 17 || \n == 21 || \n == 29 || \n == 30
.else
    push $0                     # stand in for the error code the CPU didn't push
.endif
    push $\n
    jmp common
    .balign 16
.endm

.balign 16
.global interrupt_stubs
interrupt_stubs:                # 16 bytes each
.altmacro
.set i, 0
.rept 256
    stub %i
    .set i, i + 1
.endr
.noaltmacro

common:
    push %rax; push %rbx; push %rcx; push %rdx; push %rsi; push %rdi; push %rbp
    push %r8; push %r9; push %r10; push %r11; push %r12; push %r13; push %r14; push %r15
    cld
    mov %rsp, %rdi
    call interrupt
.global return_to_user          # new processes start here
return_to_user:
    pop %r15; pop %r14; pop %r13; pop %r12; pop %r11; pop %r10; pop %r9; pop %r8
    pop %rbp; pop %rdi; pop %rsi; pop %rdx; pop %rcx; pop %rbx; pop %rax
    add $16, %rsp
    iretq

# void switch_stack(uint64_t *save, uint64_t load)
# Pauses this kernel stack and continues on another one.
.global switch_stack
switch_stack:
    push %rbx; push %rbp; push %r12; push %r13; push %r14; push %r15
    mov %rsp, (%rdi)
    mov %rsi, %rsp
    pop %r15; pop %r14; pop %r13; pop %r12; pop %rbp; pop %rbx
    ret

.section .note.GNU-stack,"",@progbits
