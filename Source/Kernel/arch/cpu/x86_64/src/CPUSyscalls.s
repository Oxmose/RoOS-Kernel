;-------------------------------------------------------------------------------
;
; File: CPUSyscalls.s
;
; Author: Alexy Torres Aurora Dugo
;
; Date: 29/08/2026
;
; Version: 1.0
;
; CPU System Call management functions
;-------------------------------------------------------------------------------

;-------------------------------------------------------------------------------
; INCLUDES
;-------------------------------------------------------------------------------
%include "config.inc"

;-------------------------------------------------------------------------------
; ARCH
;-------------------------------------------------------------------------------
[bits 64]

;-------------------------------------------------------------------------------
; DEFINES
;-------------------------------------------------------------------------------
%define VCPU_OFF_KERNEL_STACK 0x10
%define VCPU_OFF_USER_STACK   0x18
%define VCPU_OFF_HANDLE       0x20

; Clear TF (0x100), IF (0x200), DF (0x400), IOPL (0x3000), NT (0x4000), AC (0x40000)
%define SYSCALL_RFLAGS_MASK   0x47700

%define MSR_IA32_EFER         0xC0000080
%define MSR_IA32_STAR         0xC0000081
%define MSR_IA32_LSTAR        0xC0000082
%define MSR_IA32_FMASK        0xC0000084
%define EFER_SCE_BIT          0x01

%define USER_MAX_CANONICAL    0x00007FFFFFFFFFFF

%define CPU_LOCAL_STORAGE_OFF_VCPU 0x08

;-------------------------------------------------------------------------------
; MACRO DEFINE
;-------------------------------------------------------------------------------
; None

;-------------------------------------------------------------------------------
; EXTERN DATA
;-------------------------------------------------------------------------------
; None

;-------------------------------------------------------------------------------
; EXTERN FUNCTIONS
;-------------------------------------------------------------------------------
extern SystemCallDispatcher
extern SignalManage

;-------------------------------------------------------------------------------
; EXPORTED FUNCTIONS
;-------------------------------------------------------------------------------
global CPUSystemCallInit
global CPUSyscallHandler

;-------------------------------------------------------------------------------
; EXPORTED DATA
;-------------------------------------------------------------------------------
; None

;-------------------------------------------------------------------------------
; CODE
;-------------------------------------------------------------------------------
section .text
align 4

;-------------------------------------------------------------------------------
; Initialize the MSR registers for system calls
;
; Param:
;     RDI - The address of the system call handler
;     RSI - The user code segment selector
;     RDX - The kernel code segment selector
CPUSystemCallInit:
  ; Save handler RIP and kernel CS before clobbering RDX/RAX in rdmsr/wrmsr
  mov r8, rdi
  mov r9, rdx

  ; Enable IA32_EFER.SCE (System Call Extensions)
  mov ecx, MSR_IA32_EFER
  rdmsr
  or  eax, EFER_SCE_BIT
  wrmsr

  ; Setup segment for user (exit: SYSRET loads CS = STAR[63:48]+16, SS = STAR[63:48]+8)
  and rsi, 0xFFFF
  sub rsi, 16
  or  rsi, 3
  shl rsi, 16

  ; Setup segment for kernel (entry: SYSCALL loads CS = STAR[47:32], SS = STAR[47:32]+8)
  and r9, 0xFFFF

  ; Merge into IA32_STAR
  mov rdx, r9
  or  rdx, rsi
  xor eax, eax
  mov ecx, MSR_IA32_STAR
  wrmsr

  ; Setup the entry RIP in IA32_LSTAR
  mov rax, r8
  mov rdx, r8
  shr rdx, 32
  mov ecx, MSR_IA32_LSTAR
  wrmsr

  ; Setup the flags mask in IA32_FMASK
  mov eax, SYSCALL_RFLAGS_MASK
  xor edx, edx
  mov ecx, MSR_IA32_FMASK
  wrmsr

  ret

;-------------------------------------------------------------------------------
; Handles a system call request from the user space.
;
; Param:
;     RDI - The system call ID to handle.
;     RSI - The first parameter for the system call.
;     RDX - The second parameter for the system call.
;     R10 - The third parameter for the system call.
;     R8  - The fourth parameter for the system call.
;     R9  - The fifth parameter for the system call.
CPUSyscallHandler:
  ; Switch from user to kernel stack
  swapgs
  mov rax, [gs:0]
  mov rax, [rax + CPU_LOCAL_STORAGE_OFF_VCPU]
  mov [rax + VCPU_OFF_USER_STACK], rsp
  mov rsp, [rax + VCPU_OFF_KERNEL_STACK]

  ; Create stack frame
  push rbx
  push r12
  push r13
  push r14
  push r15
  push rdi
  push rsi
  push rdx
  push rcx
  push r11
  push rbp
  push rax

  ; Move back the correct RCX value
  mov rcx, r10

  ; Relase the interrupts
  sti

  ; Call the system call dispatcher to handle the request
  call SystemCallDispatcher

  ; Ensure no interrupts are pending
  cli

  ; Save the system call return value in case a signal needs to be handled
  mov [rsp], rax

  ; Manage signals
  mov rdi, [gs:0]
  mov rdi, [rdi + CPU_LOCAL_STORAGE_OFF_VCPU]
  mov rdi, [rdi + VCPU_OFF_HANDLE]
  mov rsi, 1
  call SignalManage

  ; Restore the registers
  pop rax
  pop rbp
  pop r11
  pop rcx
  pop rdx
  pop rsi
  pop rdi
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx

  ; Guard against CVE-2012-0217: ensure RCX (user RIP) is canonical user address
  ; before switching to user stack and executing swapgs + sysret
  mov r8, USER_MAX_CANONICAL
  cmp rcx, r8
  ja  _nonCanonicalSysret

  ; Sanitize R11 (user RFLAGS): force IF (0x200) and reserved bit 1 (0x02), clear VM/IOPL
  and r11, 0x00000000003C0CD5
  or  r11, 0x0000000000000202

  ; Scrub scratch registers so no kernel pointers leak to user space
  xor r9, r9
  xor r10, r10

  ; Switch back to user stack and GS
  mov r8, [gs:0]
  mov r8, [r8 + CPU_LOCAL_STORAGE_OFF_VCPU]
  mov rsp, [r8 + VCPU_OFF_USER_STACK]
  xor r8, r8
  swapgs

  ; Return to user space
  o64 sysret

_nonCanonicalSysret:
  ; Fall back to IRETQ while still on kernel stack so #GP cannot occur with user GS/RSP
  mov rdx, [gs:0]
  mov rdx, [rdx + CPU_LOCAL_STORAGE_OFF_VCPU]
  mov r8, [rdx + VCPU_OFF_USER_STACK]

  ; Read user SS and CS from IA32_STAR[63:48]
  push rax
  push rcx
  push rdx
  mov ecx, MSR_IA32_STAR
  rdmsr
  shr edx, 16
  mov r9d, edx
  add r9d, 8                  ; User SS = STAR[63:48] + 8
  add edx, 16                 ; User CS = STAR[63:48] + 16
  mov r10d, edx
  pop rdx
  pop rcx
  pop rax

  ; Sanitize R11 (RFLAGS)
  and r11, 0x00000000003C0CD5
  or  r11, 0x0000000000000202

  ; Build IRETQ frame on kernel stack: SS, RSP, RFLAGS, CS, RIP
  push r9                     ; User SS
  push r8                     ; User RSP
  push r11                    ; User RFLAGS
  push r10                    ; User CS
  push rcx                    ; User RIP (will fault cleanly as Ring 3 #GP if non-canonical)

  xor r8, r8
  xor r9, r9
  xor r10, r10
  xor rdx, rdx
  swapgs
  iretq

;-------------------------------------------------------------------------------
; DATA
;-------------------------------------------------------------------------------
; None

; EOF