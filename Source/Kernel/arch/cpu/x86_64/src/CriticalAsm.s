;-------------------------------------------------------------------------------
;
; File: CriticalAsm.s
;
; Author: Alexy Torres Aurora Dugo
;
; Date: 29/06/2026
;
; Version: 1.0
;
; CPU synchronization functions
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
; None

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
global SpinlockAcquireISR
global SpinlockReleaseISR
global AtomicIncrement32
global AtomicDecrement32
global AtomicOr32
global AtomicAnd32
global AtomicExchange32
global AtomicCompareExchange32
global AtomicLoad32
global CPUMemoryFenceRelease
global CPUMemoryFenceAcquire
global CPUGetFirstBitToOne
global CPUGetLastBitToOne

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
; Lock Spinlock
;
; Param:
;     Input: rdi: Address of the lock
SpinlockAcquireISR:
  cmp     dword [rdi], 0
  jne     __pauseSpinlockPause

__spinlockTryAcquire:
  mov         eax, 1
  xchg dword [rdi], eax
  test        eax, eax
  jz          __spinlockAcquired

__pauseSpinlockPause:
  pause
  cmp     dword [rdi], 0
  jne     __pauseSpinlockPause
  jmp     __spinlockTryAcquire

__spinlockAcquired:
  ret

;-------------------------------------------------------------------------------
; Unlock spinlock
;
; Param:
;     Input: rdi: Address of the lock
SpinlockReleaseISR:
  xor  eax, eax
  xchg dword [rdi], eax
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic increment
;
; Param:
;     Input: rdi: T_U32Atomic value to increment
;  Return:
;     Output: rax: previous value
AtomicIncrement32:
  mov  eax, 1
  lock xadd dword [rdi], eax
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic decrement
;
; Param:
;     Input: rdi: T_U32Atomic value to decrement
;  Return:
;     Output: rax: previous value
AtomicDecrement32:
  mov  eax, -1
  lock xadd dword [rdi], eax
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic or
;
; Param:
;     Input: rdi: T_U32Atomic value to or
;     Input: rsi: value to OR with
; Return:
;     Output: rax: previous value
AtomicOr32:
  mov  eax, [rdi]
.retry:
  mov  edx, eax
  or   edx, esi
  lock cmpxchg [rdi], edx
  jnz  .retry
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic and
;
; Param:
;     Input: rdi: T_U32Atomic value to and
;     Input: rsi: value to AND with
; Return:
;     Output: rax: previous value
AtomicAnd32:
  mov  eax, [rdi]
.retry:
  mov  edx, eax
  and  edx, esi
  lock cmpxchg [rdi], edx
  jnz  .retry
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic compare and exchange
;
; Param:
;     Input: rdi: T_U32Atomic pointer
;     Input: rsi: expected value
;     Input: rdx: desired new value
; Return:
;     Output: rax: previous value (equals expected if exchange succeeded)
AtomicCompareExchange32:
  mov  eax, esi
  lock cmpxchg [rdi], edx
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic exchange
;
; Param:
;     Input: rdi: T_U32Atomic value to exchange
;     Input: rsi: new value to exchange with
; Return:
;     Output: rax: previous value
AtomicExchange32:
  mov  eax, esi
  xchg dword [rdi], eax
  ret

;-------------------------------------------------------------------------------
; 32 Bits atomic load
;
; Param:
;     Input: rdi: T_U32Atomic value to exchange
; Return:
;     Output: rax: atomic loaded value
AtomicLoad32:
  mov  eax, [rdi]
  ret

;-------------------------------------------------------------------------------
; CPU Memory acquire fence
;
; Param:
;     None
CPUMemoryFenceAcquire:
  mfence
  ret

;-------------------------------------------------------------------------------
; CPU Memory release fence
;
; Param:
;     None
CPUMemoryFenceRelease:
  mfence
  ret

;-------------------------------------------------------------------------------
; CPU Get first bit to one
;
; Param:
;     rdi: Input value to scan for the first bit set to one
; Return:
;     rax: Index of the first bit set to one (0-based).
;          If input is zero, returns 64.
CPUGetFirstBitToOne:
  xor  eax, eax
  bsf  rax, rdi
  mov  edx, 64
  cmovz eax, edx
  ret

;-------------------------------------------------------------------------------
; CPU Get last bit to one
;
; Param:
;     rdi: Input value to scan for the last bit set to one
; Return:
;     rax: Index of the last bit set to one (0-based).
;          If input is zero, returns 64.
CPUGetLastBitToOne:
  xor  eax, eax
  bsr  rax, rdi
  mov  edx, 64
  cmovz eax, edx
  ret

;-------------------------------------------------------------------------------
; DATA
;-------------------------------------------------------------------------------
; None

; EOF