;-------------------------------------------------------------------------------
;
; File: InitAp.s
;
; Author: Alexy Torres Aurora Dugo
;
; Date: 07/06/2024
;
; Version: 1.0
;
; Kernel entry point for secondary cores. The CPU are switched to protected mode
; then long mode and the existing kernel page table is setup.
;-------------------------------------------------------------------------------

;-------------------------------------------------------------------------------
; INCLUDES
;-------------------------------------------------------------------------------
%include "config.inc"

;-------------------------------------------------------------------------------
; ARCH
;-------------------------------------------------------------------------------
[bits 16]

;-------------------------------------------------------------------------------
; DEFINES
;-------------------------------------------------------------------------------
%define CODE32 0x08
%define DATA32 0x10
%define CODE64 0x28
%define DATA64 0x30

%define CPUID_FEAT_ECX_AVX    (1 << 28)
%define CPUID_EXT_EDX_RDTSCP  (1 << 27)

%define MSR_IA32_EFER         0xC0000080
%define MSR_IA32_TSC_AUX      0xC0000103

;-------------------------------------------------------------------------------
; MACRO DEFINE
;-------------------------------------------------------------------------------

; None

;-------------------------------------------------------------------------------
; EXTERN DATA
;-------------------------------------------------------------------------------
extern _KERNEL_STACKS_BASE
extern _kernelPGDir
extern _bootedCPUCount
extern _fcw

;-------------------------------------------------------------------------------
; EXTERN FUNCTIONS
;-------------------------------------------------------------------------------
extern CPUAPInit

;-------------------------------------------------------------------------------
; EXPORTED FUNCTIONS
;-------------------------------------------------------------------------------

; None

;-------------------------------------------------------------------------------
; EXPORTED DATA
;-------------------------------------------------------------------------------
; None

;-------------------------------------------------------------------------------
; CODE
;-------------------------------------------------------------------------------

section .low_ap_startup_code
;-------------------------------------------------------------------------------
; Kernel entry AP point
[bits 16]
__kinitApCores:
  cli

  ; Ensure DS = 0 so lgdt [_gdt16Ptr] uses flat physical linear address
  xor ax, ax
  mov ds, ax

  ; Set GDT
  lgdt [_gdt16Ptr]

  ; Set PE bit in cr0
  mov eax, cr0
  or  eax, 0x1
  mov cr0, eax

  ; Jump to protected mode
  jmp dword CODE32:__kinitApPM

[bits 32]
__kinitApPM:
  ; Set Segments
  mov ax, DATA32
  mov ds, ax
  mov es, ax
  mov fs, ax
  mov gs, ax
  mov ss, ax

  ; Init FPU
  fninit
  fldcw [_fcw]

  ; Enable SSE
  mov eax, cr0
  and al, ~0x04
  or  al, 0x2
  mov cr0, eax

  ; Enable OSXSAVE, OSXMMEXCPT, OSFXSR, PGE, and PAE
  mov eax, cr4
  or  eax, 0x406A0
  mov cr4, eax

  ; Configure XCR0 for x87 + SSE (0x3), plus AVX (0x4) if supported by CPU
  mov eax, 1
  xor ecx, ecx
  cpuid
  mov  eax, 0x3
  test ecx, CPUID_FEAT_ECX_AVX
  jz   _setXCR0
  or   eax, 0x4
_setXCR0:
  mov ecx, 0
  mov edx, 0
  xsetbv

  ; Switch to compatibility mode, enable NXE and SYSCALL/SYSRET
  mov ecx, MSR_IA32_EFER
  rdmsr
  or  eax, 0x00000901
  wrmsr

  ; Set CR3
  mov eax, (_kernelPGDir - KERNEL_MEM_OFFSET)
  mov cr3, eax

  ; Enable paging and caches
  mov eax, cr0
  and eax, 0x0FFFFFFF
  or  eax, 0x80010000
  mov cr0, eax

  ; Far jump to 64 bit mode
  jmp CODE64:__kinitApPM64bEntry

[bits 64]
__kinitApPM64bEntry:
  ; Set Segments
  mov ax, DATA64
  mov ds, ax
  mov es, ax
  mov fs, ax
  mov gs, ax
  mov ss, ax

  ; Atomically claim a unique 0-based CPU index from _bootedCPUCount
  mov  rbx, _bootedCPUCount
  mov  rax, 1
  lock xadd dword [rbx], eax
  mov  r12, rax

  ; Compute top of this CPU's downward-growing kernel stack:
  ; RSP = _KERNEL_STACKS_BASE + (cpu_id + 1) * KERNEL_STACK_SIZE
  lea rax, [r12 + 1]
  mov rbx, KERNEL_STACK_SIZE
  mul rbx
  mov rbx, _KERNEL_STACKS_BASE
  add rax, rbx
  and rax, ~0x0F
  mov rsp, rax
  xor rbp, rbp

  ; Write the core ID into IA32_TSC_AUX (0xC0000103) if RDTSCP is supported
  mov eax, 0x80000000
  cpuid
  cmp eax, 0x80000001
  jb  _CallAPInit

  mov eax, 0x80000001
  cpuid
  test edx, CPUID_EXT_EDX_RDTSCP
  jz   _CallAPInit

  xor rdx, rdx
  mov rax, r12
  mov ecx, MSR_IA32_TSC_AUX
  wrmsr

_CallAPInit:
  ; rax contains the CPU ID, set as first parameter
  mov  rdi, r12
  mov  rax, CPUAPInit
  call rax

; We should never return
__kinitAp64PMEnd:
  cli
  hlt
  jmp __kinitAp64PMEnd

align 32
; Temporary GDT for AP
_gdt16:
  .null:
    dd 0x00000000
    dd 0x00000000
  .code_32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9B
    db 0xCF
    db 0x00
  .data_32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x93
    db 0xCF
    db 0x00
  .code_16:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9A
    db 0x0F
    db 0x00
  .data_16:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x92
    db 0x0F
    db 0x00
  .code_64:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9B
    db 0xAF
    db 0x00
  .data_64:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x93
    db 0xCF
    db 0x00

_gdt16Ptr:                                 ; GDT pointer for 16bit access
  dw _gdt16Ptr - _gdt16 - 1              ; GDT limit
  dd _gdt16                              ; GDT base address

;-------------------------------------------------------------------------------
; DATA
;-------------------------------------------------------------------------------
section .data
