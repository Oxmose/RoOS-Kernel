;-------------------------------------------------------------------------------
;
; File: KInit32.s
;
; Author: Alexy Torres Aurora Dugo
;
; Date: 28/06/2026
;
; Version: 1.0
;
; Kernel entry point and CPU initialization. This module setup high-memory
; kernel by mapping the first 4MB of memory 1:1 and 4MB in high memory.
; Paging is enabled.
; BSS is initialized (zeroed)
;-------------------------------------------------------------------------------

;-------------------------------------------------------------------------------
; INCLUDES
;-------------------------------------------------------------------------------
%include "config.inc"

;-------------------------------------------------------------------------------
; ARCH
;-------------------------------------------------------------------------------
[bits 32]

;-------------------------------------------------------------------------------
; DEFINES
;-------------------------------------------------------------------------------

; Multiboot header values
FLAGS    equ ((1<<0) | (1<<1))
MAGIC    equ 0xE85250D6
CHECKSUM equ -(MAGIC + FLAGS)

MULTIBOOT2_MAGIC equ 0x36d76289

;-------------------------------------------------------------------------------
; MACRO DEFINE
;-------------------------------------------------------------------------------
__kInitLow equ (__kInit - KERNEL_MEM_OFFSET)

; Kernel memory layout
KERNEL_PML4_ENTRY equ (KERNEL_MEM_OFFSET >> 39)
KERNEL_PDP_ENTRY  equ (KERNEL_MEM_OFFSET >> 30)

;-------------------------------------------------------------------------------
; EXTERN DATA
;-------------------------------------------------------------------------------
extern _START_BSS_ADDR
extern _END_BSS_ADDR
extern _KERNEL_MB_DATA_BASE
extern _KERNEL_MB_DATA_SIZE

;-------------------------------------------------------------------------------
; EXTERN FUNCTIONS
;-------------------------------------------------------------------------------
extern __kInitx86_64
extern _kernelPGDir
extern _kernelPDP
extern _kernelPD

;-------------------------------------------------------------------------------
; EXPORTED FUNCTIONS
;-------------------------------------------------------------------------------
global __kInit
global __kInitLow

;-------------------------------------------------------------------------------
; EXPORTED DATA
;-------------------------------------------------------------------------------
global _fcw
global _multibootMagic
global _multibootInfoPtr

;-------------------------------------------------------------------------------
; CODE
;-------------------------------------------------------------------------------

;-------------------------------------------------------------------------------
; Multiboot header
section .multiboot
align 8
multibootHeaderStart:
  dd MAGIC
  dd 0x00000000
  dd multibootHeaderEnd - multibootHeaderStart
  dd -(MAGIC + (multibootHeaderEnd - multibootHeaderStart))
align 8
  ; info request
  dw 1
  dw 0
  dd 4 * 2 + 8
  dd 3
  dd 6
align 8
  ; module align
  dw 6
  dw 0
  dd 8
; Multiboot terminate tag
align 8
  dw 0
  dw 0
  dd 8
multibootHeaderEnd:

section .text
align 4
;-------------------------------------------------------------------------------
; Kernel entry point
__kInit:
  ; Make sure interrupts are disabled
  cli

  call __kInitValidateMultiboot

  call __kInitCopyMultiboot2Info

  ; Check for 64 bits compatibility
  jmp __kInitCheckLMAvailable

__kInitLMAvailable:
  ; Set 64 bits capable GDT
  lgdt [_gdtTmpPtr]

  ; Update code segment
  jmp dword (_gdtTmp.code_32 - _gdtTmp):__kInitInitLM

__kInitInitLM:
  ; Update data segments
  mov eax, (_gdtTmp.data_32 - _gdtTmp)
  mov ds, ax
  mov es, ax
  mov ss, ax

  mov ax, 0
  mov fs, ax
  mov gs, ax

  ; Init FPU
  fninit
  fldcw [_fcw]

  ; Enable SSE
  mov eax, cr0
  and al, ~0x04
  or  al, 0x2
  mov cr0, eax

  ; Init BSS
  mov  ebx, (_END_BSS_ADDR - KERNEL_MEM_OFFSET)
  mov  edi, (_START_BSS_ADDR - KERNEL_MEM_OFFSET)
  xor  esi, esi
__bssInit:
  mov  [edi], esi
  add  edi, 4
  cmp  edi, ebx
  jb   __bssInit

__kInitInitPGdir:
  ; Init the page directory using its physical address
  mov ebx, (_kernelPDP - KERNEL_MEM_OFFSET)
  mov ecx, (_kernelPD - KERNEL_MEM_OFFSET)

  ; Setup 3 pages
  mov eax, 0x00000083
  mov [ecx], eax
  add eax, 0x200000
  add ecx, 8
  mov [ecx], eax
  add eax, 0x200000
  add ecx, 8
  mov [ecx], eax

  ; Set the PD in the kernel PDP
  mov ecx, (_kernelPD - KERNEL_MEM_OFFSET)
  or ecx, 0x3
  mov [ebx], ecx

  ; Set the high PD in the kernel PDP
  mov eax, KERNEL_PDP_ENTRY & 0xFFFFFFFF
  and eax, 0x1FF
  mov edx, 8
  mul edx
  add ebx, eax
  mov [ebx], ecx

  ; Set PML4
  mov ebx, (_kernelPDP - KERNEL_MEM_OFFSET)
  or ebx, 0x3
  mov eax, (_kernelPGDir - KERNEL_MEM_OFFSET)
  mov [eax], ebx

  mov eax, KERNEL_PML4_ENTRY
  and eax, 0x1FF
  mov ecx, 8
  mul ecx
  add eax, (_kernelPGDir - KERNEL_MEM_OFFSET)
  mov [eax], ebx

  ; Enable OSXSAVE, OSXMMEXCPT, OSFXSR, PGE, and PAE
  mov eax, cr4
  or  eax, 0x406A0
  mov cr4, eax

  ; Configure XCR0 for x87 + SSE (0x3), plus AVX (0x4) if supported by CPU
  mov eax, 1
  xor ecx, ecx
  cpuid
  mov  eax, 0x3
  test ecx, (1 << 28)
  jz   __kInitSetXCR0
  or   eax, 0x4
__kInitSetXCR0:
  mov ecx, 0
  mov edx, 0
  xsetbv

  ; Switch to compatibility mode, enable NXE and SYSCALL/SYSRET
  mov ecx, 0xC0000080
  rdmsr
  or  eax, 0x00000901
  wrmsr

  ; Set CR3
  mov eax, (_kernelPGDir - KERNEL_MEM_OFFSET)
  mov cr3, eax

  ; Enable paging
  mov eax, cr0
  and eax, 0x0FFFFFFF
  or  eax, 0x80010000
  mov cr0, eax

  ; Far jump to 64 bit mode
  jmp (_gdtTmp.code_64 - _gdtTmp):__kInit64bEntry

__kInitValidateMultiboot:
  ; Validate the Multiboot2 magic number
  cmp eax, MULTIBOOT2_MAGIC
  jne __invalidMB2Magic
  ret

__invalidMB2Magic:
  xor eax, eax
  xor ebx, ebx
  mov ecx, _noInvalidMB2MagicMessage
  jmp __kInitKernelError

__kInitCopyMultiboot2Info:
  mov esi, ebx
  ; Get the size of the Multiboot2 info structure
  mov ecx, [esi]
  mov ebx, _KERNEL_MB_DATA_SIZE
  cmp ebx, ecx
  jb  __kInitMB2InfoTooLarge

  ; Copy the Multiboot2 info structure to the kernel memory
  mov edi, _KERNEL_MB_DATA_BASE - KERNEL_MEM_OFFSET
  cld
  rep movsb
  ret

__kInitMB2InfoTooLarge:
  xor eax, eax
  xor ebx, ebx
  mov ecx, _mb2InfoTooLargeMessage
  jmp __kInitKernelError

;-------------------------------------------------------------------------------
; ARCH
[bits 64]

__kInit64bEntry:
  ; Load 64-bit data segment selectors before jumping to higher half
  mov ax, (_gdtTmp.data_64 - _gdtTmp)
  mov ds, ax
  mov es, ax
  mov ss, ax
  xor ax, ax
  mov fs, ax
  mov gs, ax

  mov rax, __kInitx86_64
  jmp rax

__kInitEnd:
  ; Disable interrupt and loop forever
  cli
  hlt
  jmp __kInitEnd


;-------------------------------------------------------------------------------
; ARCH
[bits 32]

;-------------------------------------------------------------------------------
; Long mode availability test
__kInitCheckLMAvailable:
  ; Setup mini stack
  mov eax, _miniStackEnd
  sub eax, 8
  mov esp, eax

  ; 1. Check CPUID availability

  ; Get flags
  pushfd
  pop eax

  ; Update flags
  mov  ebx, eax
  xor  eax, 0x00200000
  push eax
  popfd

  ; Get flags
  pushfd
  pop eax

  ; Update back flags
  push ebx
  popfd

  ; Compare eax and ebx, should have one bit flipped
  cmp eax, ebx
  je  __kInitLMUnAvailable

  ; 2. Check CPUID extended features
  mov eax, 0x80000000
  cpuid
  cmp eax, 0x80000001
  jb  __kInitLMUnAvailable

  ; 3. Detect LM with CPUID
  mov eax, 0x80000001
  cpuid
  and edx, 0x20000000
  cmp edx, 0
  je __kInitLMUnAvailable

  ; 4. Verify required XSAVE feature (CPUID.01H:ECX[bit 26])
  mov eax, 1
  xor ecx, ecx
  cpuid
  test ecx, (1 << 26)
  jz  __kInitNoXSAVE

  jmp __kInitLMAvailable

__kInitNoXSAVE:
  xor eax, eax
  xor ebx, ebx
  mov ecx, _noXSAVEMessage
  jmp __kInitKernelError

__kInitLMUnAvailable:
  xor eax, eax
  xor ebx, ebx
  mov ecx, _noLMMessage
  jmp __kInitKernelError

;-------------------------------------------------------------------------------
; Error output function
__kInitKernelError: ; Print string pointed by BX
  ; Compute start address
  mov edx, 160
  mul edx      ; eax now contains the offset in lines
  add eax, ebx ; Offset is half complete
  add eax, ebx ; Offset is complete

  add eax, 0xB8000 ; VGA buffer address
  mov ebx, ecx

__kInitKernelErrorLoop:      ; Display loop
  mov cl, [ebx]            ; Load character into cx
  cmp cl, 0                 ; Compare for NULL end
  je __kInitKernelErrorEnd ; If NULL exit
  mov ch, 0x07
  mov [eax], cx             ; Printf current character
  add eax, 2                ; Move cursor

  add ebx, 1                   ; Move to next character
  jmp __kInitKernelErrorLoop ; Loop

__kInitKernelErrorEnd:
  cli
  hlt
  jmp  __kInitKernelErrorEnd

;-------------------------------------------------------------------------------
; DATA
;-------------------------------------------------------------------------------
_noLMMessage:
  db "System is not 64 Bits compatible."
  db 0

_noXSAVEMessage:
  db "CPU does not support required XSAVE feature."
  db 0

_noInvalidMB2MagicMessage:
  db "Invalid Multiboot2 magic number."
  db 0

_mb2InfoTooLargeMessage:
  db "Multiboot2 info structure is too large to fit in kernel memory."
  db 0

align 4
_multibootMagic:
  dd 0x00000000
_multibootInfoPtr:
  dd 0x00000000

;-------------------------------------------------------------------------------
; Boot temporary GDT
align 16
_gdtTmp:
  .null:
    dd 0x00000000
    dd 0x00000000
  .code_32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9A
    db 0xCF
    db 0x00
  .data_32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x92
    db 0xCF
    db 0x00
  .code_64:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9A
    db 0xAF
    db 0x00
  .data_64:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x92
    db 0xCF
    db 0x00

_gdtTmpPtr:                     ; GDT pointer for 16bit access
  dw _gdtTmpPtr - _gdtTmp - 1 ; GDT limit
  dd _gdtTmp                    ; GDT base address

_miniStack:
  times 0x20 db 0x00
_miniStackEnd:

_fcw:
  dw 0x037F

; EOF