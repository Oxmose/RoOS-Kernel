;-------------------------------------------------------------------------------
;
; File: BIOSCall.s
;
; Author: Alexy Torres Aurora Dugo
;
; Date: 29/06/2026
;
; Version: 2.0
;
; BIOS Call functions for the x86_64 architecture.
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
%define CODE64 0x0008
%define DATA64 0x0010
%define CODE32 0x0018
%define DATA32 0x0020
%define CODE16 0x0028
%define DATA16 0x0030

%define MSR_IA32_EFER    0xC0000080
%define MSR_IA32_FS_BASE 0xC0000100
%define MSR_IA32_GS_BASE 0xC0000101

%define BIOS_CALL_DATA_SIZE  0x1000
%define BIOS_CALL_STACK_SIZE 0x1000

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
; None

;-------------------------------------------------------------------------------
; EXPORTED FUNCTIONS
;-------------------------------------------------------------------------------
global CPUBIOSCall

;-------------------------------------------------------------------------------
; EXPORTED DATA
;-------------------------------------------------------------------------------
; None

;-------------------------------------------------------------------------------
; CODE
;-------------------------------------------------------------------------------
section .bios_call_code
align 16

;-------------------------------------------------------------------------------
; Bios Call function
;
; Param:
;     Input: RDI: The address of the register array used for the call
;            RSI: The interrupt number to raise
;            RDX: The buffer to receive produced data (may be NULL)
;            RCX: The size for the buffer to receive produced data
;            R8:  The initial data location pointer (may be NULL)
;-------------------------------------------------------------------------------
CPUBIOSCall:
  ; Save interrupt state and disable interrupts
  pushfq
  cli
  cld

  ; Save caller's general-purpose and segment registers on caller's 64-bit stack
  push rbp
  push rax
  push rbx
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  push r12
  push r13
  push r14
  push r15

  ; Acquire non-reentrant BIOS call spinlock (protects shared low-memory buffers)
.acquire_lock:
  mov eax, 1
  xchg eax, [_biosCallLock]
  test eax, eax
  jz .lock_acquired
.spin_lock:
  pause
  cmp dword [_biosCallLock], 0
  jne .spin_lock
  jmp .acquire_lock
.lock_acquired:

  ; Save caller's 64-bit stack pointer and switch to low-memory stack
  mov [_savedRSP], rsp
  mov rsp, _biosCallStackTop

  ; Save arguments
  mov [_biosCallArray], rdi
  mov [_dataBuffer], rdx
  mov [_initialLocPtr], r8

  cmp rcx, BIOS_CALL_DATA_SIZE
  jbe .size_ok
  mov rcx, BIOS_CALL_DATA_SIZE
.size_ok:
  mov [_dataBufferSize], rcx

  ; Save current GDT, IDT, CR3, CR4, EFER, FS_BASE, GS_BASE
  sgdt [_savedGDTPointer]
  sidt [_savedIDTPointer]

  mov rax, cr3
  mov [_savedCR3], rax
  mov rax, cr4
  mov [_savedCR4], rax

  mov ecx, MSR_IA32_EFER
  rdmsr
  mov [_savedEFER], eax
  mov [_savedEFER + 4], edx

  mov ecx, MSR_IA32_FS_BASE
  rdmsr
  mov [_savedFSBase], eax
  mov [_savedFSBase + 4], edx

  mov ecx, MSR_IA32_GS_BASE
  rdmsr
  mov [_savedGSBase], eax
  mov [_savedGSBase + 4], edx

  ; Patch interrupt vector opcode (INT imm8)
  mov [_CPUBiosCallIssue], sil

  ; Copy input 16-bit registers (AX, BX, CX, DX = 8 bytes)
  mov rsi, [_biosCallArray]
  mov rdi, _biosCallRegisters
  mov rcx, 8
  rep movsb

  ; Copy input data buffer into _savedDataBuffer
  mov rsi, [_dataBuffer]
  mov rcx, [_dataBufferSize]
  test rsi, rsi
  jz .skip_in_data_copy
  test rcx, rcx
  jz .skip_in_data_copy
  mov rdi, _savedDataBuffer
  rep movsb
.skip_in_data_copy:

  ; Compute dynamic 16-bit Real Mode far pointer (CS:IP) for _CPUBiosCallRealMode
  mov rax, _CPUBiosCallRealMode
  mov rbx, rax
  shr rax, 4
  and rbx, 0x0F
  mov [_rmFarJmpOff], bx
  mov [_rmFarJmpSeg], ax

  ; Patch Real Mode immediates directly into code
  mov rax, _biosCallDataBase
  shr rax, 4
  mov [_rmPatchDataSeg1 + 1], ax
  mov [_rmPatchDataSeg2 + 1], ax

  mov rax, _biosCallRegisters
  sub rax, _biosCallDataBase
  mov [_rmPatchRegsOff1 + 1], ax
  mov [_rmPatchRegsOff2 + 1], ax

  mov rax, _savedDataBuffer
  sub rax, _biosCallDataBase
  mov [_rmPatchSavedBufOff + 1], ax

  ; Compute 16-bit SP relative to _biosCallDataBase
  mov rax, _biosCallStackTop
  sub rax, _biosCallDataBase
  mov [_rmPatchStackSP + 1], ax

  ; Load temporary GDT and far-jump to 32-bit compatibility mode
  lgdt [_gdt16Ptr]
  lea rax, [_CPUBiosCall32BitsGdtSetup]
  push qword CODE32
  push rax
  retfq

;-------------------------------------------------------------------------------
; 32-bit Compatibility / Protected Mode Transition
;-------------------------------------------------------------------------------
_CPUBiosCall32BitsGdtSetup:
[bits 32]
  mov ax, DATA32
  mov ds, ax
  mov es, ax
  mov fs, ax
  mov gs, ax
  mov ss, ax

  ; Disable paging (CR0.PG = 0, CR0.WP = 0)
  mov eax, cr0
  and eax, 0x7FFEFFFF
  mov cr0, eax

  ; Flush TLB
  xor eax, eax
  mov cr3, eax

  ; Disable Long Mode (IA32_EFER.LME = 0) before entering Real Mode
  mov ecx, MSR_IA32_EFER
  rdmsr
  and eax, ~(1 << 8)
  wrmsr

  ; Disable PAE (CR4.PAE = 0)
  mov eax, cr4
  and eax, ~(1 << 5)
  mov cr4, eax

  ; Jump to 16-bit Protected Mode segment
  jmp word CODE16:_CPUBiosCall16BitsGdtSetup

;-------------------------------------------------------------------------------
; 16-bit Protected Mode -> 16-bit Real Mode
;-------------------------------------------------------------------------------
_CPUBiosCall16BitsGdtSetup:
[bits 16]
  mov ax, DATA16
  mov ds, ax
  mov es, ax
  mov fs, ax
  mov gs, ax
  mov ss, ax

  ; Load Real Mode IVT (0x0000:0x03FF)
  lidt [_idt16Ptr]

  ; Disable Protected Mode (CR0.PE = 0)
  mov eax, cr0
  and al, ~0x01
  mov cr0, eax

  ; Far jump into Real Mode using dynamically computed CS:IP
  db 0xEA                  ; JMP FAR ptr16:16
_rmFarJmpOff:
  dw 0x0000
_rmFarJmpSeg:
  dw 0x0000

;-------------------------------------------------------------------------------
; 16-bit Real Mode Execution
;-------------------------------------------------------------------------------
_CPUBiosCallRealMode:
  ; Load DS, ES, SS with patched _biosCallDataBase >> 4
_rmPatchDataSeg1:
  mov ax, 0x0000
  mov ds, ax
  mov es, ax
  mov ss, ax
_rmPatchStackSP:
  mov sp, 0x0000

  ; Set ES:DI to _savedDataBuffer for VBE calls (0x4F00 / 0x4F01)
_rmPatchSavedBufOff:
  mov di, 0x0000

  ; Load input registers (AX, BX, CX, DX)
_rmPatchRegsOff1:
  mov si, 0x0000
  mov ax, [ds:si]
  mov bx, [ds:si + 2]
  mov cx, [ds:si + 4]
  mov dx, [ds:si + 6]

  ; Issue software BIOS interrupt
  db 0xCD
_CPUBiosCallIssue:
  db 0x00
  nop

  ; Ensure interrupts are disabled again (in case BIOS executed STI)
  cli
  cld

  ; Restore DS/ES to _rmDataSeg in case BIOS modified them
_rmPatchDataSeg2:
  mov bp, 0x0000
  mov ds, bp
  mov es, bp

  ; Save output registers (AX, BX, CX, DX)
_rmPatchRegsOff2:
  mov si, 0x0000
  mov [ds:si], ax
  mov [ds:si + 2], bx
  mov [ds:si + 4], cx
  mov [ds:si + 6], dx

  ; Re-enter 32-bit Protected Mode (CR0.PE = 1)
  mov eax, cr0
  or  eax, 0x00000001
  mov cr0, eax

  jmp dword CODE32:_CPUBiosCallProtectedMode

;-------------------------------------------------------------------------------
; 32-bit Protected Mode -> 64-bit Long Mode
;-------------------------------------------------------------------------------
_CPUBiosCallProtectedMode:
[bits 32]
  mov ax, DATA32
  mov ds, ax
  mov es, ax
  mov fs, ax
  mov gs, ax
  mov ss, ax

  ; Restore CR4 (re-enables PAE) and page table CR3
  mov eax, [_savedCR4]
  mov cr4, eax
  mov eax, [_savedCR3]
  mov cr3, eax

  ; Restore IA32_EFER (re-enables LME) BEFORE enabling paging
  mov eax, [_savedEFER]
  mov edx, [_savedEFER + 4]
  mov ecx, MSR_IA32_EFER
  wrmsr

  ; Enable paging (CR0.PG = 1, CR0.WP = 1)
  mov eax, cr0
  or  eax, 0x80010000
  mov cr0, eax

  ; Far jump back into 64-bit Long Mode
  jmp dword CODE64:_CPUBiosCallLongMode

;-------------------------------------------------------------------------------
; 64-bit Long Mode Restoration
;-------------------------------------------------------------------------------
_CPUBiosCallLongMode:
[bits 64]
  mov ax, DATA64
  mov ds, ax
  mov es, ax
  mov ss, ax
  xor eax, eax
  mov fs, ax
  mov gs, ax

  ; Restore kernel GDT and IDT
  lgdt [_savedGDTPointer]
  lidt [_savedIDTPointer]

  ; Restore IA32_FS_BASE and IA32_GS_BASE MSRs
  mov eax, [_savedFSBase]
  mov edx, [_savedFSBase + 4]
  mov ecx, MSR_IA32_FS_BASE
  wrmsr

  mov eax, [_savedGSBase]
  mov edx, [_savedGSBase + 4]
  mov ecx, MSR_IA32_GS_BASE
  wrmsr

  ; Copy returned registers back to caller's S_BIOSRegisters struct
  mov rdi, [_biosCallArray]
  test rdi, rdi
  jz .skip_regs_copy
  mov ax, [_biosCallRegisters]
  mov [rdi], ax
  mov ax, [_biosCallRegisters + 2]
  mov [rdi + 2], ax
  mov ax, [_biosCallRegisters + 4]
  mov [rdi + 4], ax
  mov ax, [_biosCallRegisters + 6]
  mov [rdi + 6], ax
.skip_regs_copy:

  ; Copy produced data buffer back to caller if buffer != NULL && size > 0
  mov rdi, [_dataBuffer]
  mov rcx, [_dataBufferSize]
  test rdi, rdi
  jz .skip_data_copy
  test rcx, rcx
  jz .skip_data_copy
  mov rsi, _savedDataBuffer
  cld
  rep movsb
.skip_data_copy:

  ; Write initial data location pointer if R8 != NULL
  mov r8, [_initialLocPtr]
  test r8, r8
  jz .skip_init_loc
  lea rax, [_savedDataBuffer]
  mov [r8], rax
.skip_init_loc:

  ; Switch back to caller's 64-bit stack
  mov rsp, [_savedRSP]

  ; Release BIOS call lock
  mov dword [_biosCallLock], 0

  ; Restore caller's registers and RFLAGS
  pop r15
  pop r14
  pop r13
  pop r12
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rbx
  pop rax
  pop rbp
  popfq
  ret

;-------------------------------------------------------------------------------
; DATA
;-------------------------------------------------------------------------------
section .bios_call_data
align 16
_biosCallDataBase:
  ; Temporary GDT for BIOS Calls
  _gdt16:
  .null:
    dd 0x00000000
    dd 0x00000000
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
    db 0x93
    db 0xCF
    db 0x00
  .code32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9B
    db 0xCF
    db 0x00
  .data32:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x93
    db 0xCF
    db 0x00
  .code16:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x9B
    db 0x0F
    db 0x00
  .data16:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 0x93
    db 0x0F
    db 0x00
  _gdt16Ptr:
    dw _gdt16Ptr - _gdt16 - 1
    dd _gdt16
    dd 0x00000000
align 16
_idt16Ptr:
  dw 0x03FF
  dd 0x00000000

align 16
_biosCallLock:
  dd 0x00000000

_rmDataSeg:
  dw 0x0000

_rmRegsOff:
  dw 0x0000

_rmSavedBufOff:
  dw 0x0000

_rmStackSP:
  dw 0x0000

align 16
_savedRSP:
  dq 0
_savedCR3:
  dq 0
_savedCR4:
  dq 0
_savedEFER:
  dq 0
_savedFSBase:
  dq 0
_savedGSBase:
  dq 0
_dataBuffer:
  dq 0
_dataBufferSize:
  dq 0
_biosCallArray:
  dq 0
_initialLocPtr:
  dq 0
_biosCallRegisters:
  times 16 db 0x00

align 16
_savedIDTPointer:
  times 12 db 0x00

align 16
_savedGDTPointer:
  times 12 db 0x00

align 16
_savedDataBuffer:
  times BIOS_CALL_DATA_SIZE db 0x00

align 16
_biosCallStack:
  times BIOS_CALL_STACK_SIZE db 0x00
_biosCallStackTop:
; EOF