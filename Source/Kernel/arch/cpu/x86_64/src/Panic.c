/*******************************************************************************
 * @file Panic.c
 *
 * @see Panic.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 31/03/2023
 *
 * @version 1.0
 *
 * @brief Panic feature of the kernel.
 *
 * @details Kernel panic functions. Displays the CPU registers, the faulty
 * instruction, the interrupt ID and cause for a kernel panic. For a process
 * panic the panic will kill the process.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <X64Cpu.h>
#include <Memory.h>
#include <stdbool.h>
#include <Critical.h>
#include <Scheduler.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <Panic.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Defines the stack trace size */
#define STACK_TRACE_SIZE 6
/** @brief Defines the panic print buffer size. */
#define PANIC_PRINT_BUFFER_SIZE 512

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Prints a formated string to the screen. Used in panic for its lack
 * of locks.
 *
 * @details Prints the desired string to the screen. This uses the generic
 * graphic driver to output data. Used in panic for its lack of locks.
 *
 * @param[in] kpFmt The format string to output.
 * @param[in] ... format's parameters.
 */
static void _PanicPrintf(const char* kpFmt, ...);

/**
 * @brief Prints the kernel panic screen header.
 *
 * @details Prints the kernel panic screen header. The header contains the
 * title, the interrupt number, the error code and the error string that caused
 * the panic.
 *
 * @param[in] kpVCpu The pointer to the VCPU state at the moment of the panic.
 * @param[in] kInterrupt Tells if the panic occured in an interrupt.
 */
static void _PrintHeader(const S_VirtualCPU* kpVCpu, const bool kInterrupt);

/**
 * @brief Prints the CPU state at the moment of the panic.
 *
 * @details Prints the CPU state at the moment of the panic. All CPU registers
 * are dumped.
 *
 * @param[in] kpVCpu The pointer to the VCPU state at the moment of the panic.
 */
static void _PrintCpuState(const S_VirtualCPU* kpVCpu);

/**
 * @brief Prints the CPU flags at the moment of the panic.
 *
 * @details Prints the CPU flags at the moment of the panic. The flags are
 * pretty printed for better reading.
 *
 * @param[in] kpVCpu The pointer to the VCPU state at the moment of the panic.
 */
static void _PrintCpuFlags(const S_VirtualCPU* kpVCpu);

/**
 * @brief Prints the stack frame rewind at the moment of the panic.
 *
 * @details Prints the stack frame rewind at the moment of the panic. The frames
 * will be unwinded and the symbols printed based on the information passed by
 * multiboot at initialization time.
 *
 * @param[in] kpVCpu The pointer to the VCPU state at the moment of the panic.
 */
static void _PrintStackTrace(const S_VirtualCPU* kpVCpu);

/**
 * @brief Builds a VCPU when the panic is not called from an interrupt context.
 *
 * @details Builds a VCPU when the panic is not called from an interrupt
 * context. The VCPU is a copy of the current CPU state.
 *
 * @param[out] pVCPU The virtual CPU to create.
 */
static void _BuildVCPU(S_VirtualCPU* pVCPU);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Stores the current kernel panic error code. */
static uint32_t sPanicCode = 0;

/** @brief Stores the line at which the kernel panic was called. */
static uint32_t sPanicLine = 0;

/** @brief Stores the file from which the panic was called. */
static const char* skpPanicFile = NULL;

/** @brief Stores the module related to the panic. */
static const char* skpPanicModule = NULL;

/** @brief Stores the message related to the panic. */
static const char* skpPanicMsg = NULL;

/** @brief Panic lock */
static T_Spinlock sLock = SPINLOCK_INIT_VALUE;

/** @brief Panic print buffer cursor. */
static size_t sPanicBufferSize = 0;

/** @brief Panic print buffer. */
static char sPrintBuffer[PANIC_PRINT_BUFFER_SIZE];

/** @brief Stores the interrupt titles. */
static char* skpInterruptHeader[] =
{
  "Division by zero",
  "Single-step interrupt",
  "Non maskable interrupt",
  "Breakpoint",
  "Overflow",
  "Bounds",
  "Invalid Opcode",
  "Coprocessor not available",
  "Double fault",
  "Coprocessor Segment Overrun",
  "Invalid Task State Segment",
  "Segment not present",
  "Stack Fault",
  "General protection fault",
  "Page fault",
  "Unknown 15",
  "Math Fault",
  "Alignment Check",
  "Machine Check",
  "SIMD Floating-Point Exception",
  "Virtualization Exception",
  "Control Protection Exception"
};
/** @brief Dummy Context Buffer */
static uint8_t sDummyContextBuffer[1024] = {0};
/** @brief Dummy CPU state and interrupt context */
static S_CPUState* sDummyCPUState = (S_CPUState*)sDummyContextBuffer;
/** @brief Dummy interrupt context */
static S_InterruptContext* sDummyIntContext =
  (S_InterruptContext*)(sDummyContextBuffer + sizeof(S_CPUState));

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _PanicPrintf(const char* kpFmt, ...)
{
  __builtin_va_list args;

  if (kpFmt != NULL)
  {
    __builtin_va_start(args, kpFmt);
    sPanicBufferSize = vsnprintf(sPrintBuffer,
                                 PANIC_PRINT_BUFFER_SIZE,
                                 kpFmt,
                                 args);
    __builtin_va_end(args);

    if (sPanicBufferSize >= PANIC_PRINT_BUFFER_SIZE)
    {
      sPanicBufferSize = PANIC_PRINT_BUFFER_SIZE - 1U;
    }

    /* Display */
    sPrintBuffer[sPanicBufferSize] = 0;
    KPrintf(sPrintBuffer);
    KPrintfFlush();
    sPanicBufferSize = 0;
  }
}

static void _PrintHeader(const S_VirtualCPU* kpVCpu, const bool kInterrupt)
{
  const S_InterruptContext* kpIntState;
  uint32_t                  intId;

  kpIntState = (const S_InterruptContext*)(kpVCpu->context +
                                           sizeof(S_CPUState));
  intId      = (uint32_t)(kpIntState->intId & 0xFFULL);
  _PanicPrintf("\n================================================================================\n");
  _PanicPrintf("                              *** KERNEL PANIC ***\n");
  _PanicPrintf("================================================================================\n");
  _PanicPrintf("Vector: 0x%02X (%u) | Mode: %s | CPU: %u | ErrCode: 0x%08llX\n",
               intId,
               intId,
               kInterrupt ? "Hardware/Exception" : "Software Assert",
               CPUGetId(),
               (uint64_t)kpIntState->errorCode);

  if (intId < 22)
  {
    _PanicPrintf("Cause : %s", skpInterruptHeader[intId]);
  }
  else
  {
    _PanicPrintf("Cause : Kernel-initiated panic");
  }

  /* Decode #PF error code bits when Vector == 14 */
  if (kInterrupt == true && intId == 14U)
  {
    uint64_t err = kpIntState->errorCode;
    _PanicPrintf(" [%s | %s | %s%s%s%s]",
                 (err & 0x01ULL) ? "Protection" : "Not-Present",
                 (err & 0x02ULL) ? "Write" : "Read",
                 (err & 0x04ULL) ? "User" : "Kernel",
                 (err & 0x08ULL) ? " | Reserved-Bit" : "",
                 (err & 0x10ULL) ? " | Inst-Fetch" : "",
                 (err & 0x20ULL) ? " | PK" : "");
  }

  _PanicPrintf("\nRIP   : 0x%016llX\n", (uint64_t)kpIntState->rip);

}

static void _PrintCpuState(const S_VirtualCPU* kpVCpu)
{
  const S_CPUState*         kpCPUState;
  const S_InterruptContext* kpIntState;
  uint64_t                  CR0;
  uint64_t                  CR2;
  uint64_t                  CR3;
  uint64_t                  CR4;
  uint64_t                  efer;
  uint64_t                  gsBase;
  uint64_t                  kernGsBase;
  uint32_t                  msrLo;
  uint32_t                  msrHi;

  kpIntState = (const S_InterruptContext*)(kpVCpu->context +
                                           sizeof(S_CPUState));

  kpCPUState = (const S_CPUState*)kpVCpu->context;

  __asm__ __volatile__ ("mov %%cr0, %%rax\n\t"
                        "mov %%rax, %0\n\t"
                        "mov %%cr2, %%rax\n\t"
                        "mov %%rax, %1\n\t"
                        "mov %%cr3, %%rax\n\t"
                        "mov %%rax, %2\n\t"
                        "mov %%cr4, %%rax\n\t"
                        "mov %%rax, %3\n\t"
                        : "=m" (CR0), "=m" (CR2), "=m" (CR3), "=m" (CR4)
                        : /* no input */
                        : "%rax");

  __asm__ __volatile__ ("rdmsr" : "=a"(msrLo), "=d"(msrHi) : "c"(0xC0000080U));
  efer = ((uint64_t)msrHi << 32) | msrLo;

  __asm__ __volatile__ ("rdmsr" : "=a"(msrLo), "=d"(msrHi) : "c"(0xC0000101U));
  gsBase = ((uint64_t)msrHi << 32) | msrLo;

  __asm__ __volatile__ ("rdmsr" : "=a"(msrLo), "=d"(msrHi) : "c"(0xC0000102U));
  kernGsBase = ((uint64_t)msrHi << 32) | msrLo;

  _PanicPrintf("\n------------------------------ Registers ---------------------------------------\n");
  _PanicPrintf("RAX: 0x%016llX | RBX: 0x%016llX | RCX: 0x%016llX\n",
               (uint64_t)kpCPUState->rax,
               (uint64_t)kpCPUState->rbx,
               (uint64_t)kpCPUState->rcx);
  _PanicPrintf("RDX: 0x%016llX | RSI: 0x%016llX | RDI: 0x%016llX\n",
               (uint64_t)kpCPUState->rdx,
               (uint64_t)kpCPUState->rsi,
               (uint64_t)kpCPUState->rdi);
  _PanicPrintf("RBP: 0x%016llX | RSP: 0x%016llX | R8 : 0x%016llX\n",
               (uint64_t)kpCPUState->rbp,
               (uint64_t)kpIntState->rsp,
               (uint64_t)kpCPUState->r8);
  _PanicPrintf("R9 : 0x%016llX | R10: 0x%016llX | R11: 0x%016llX\n",
               (uint64_t)kpCPUState->r9,
               (uint64_t)kpCPUState->r10,
               (uint64_t)kpCPUState->r11);
  _PanicPrintf("R12: 0x%016llX | R13: 0x%016llX | R14: 0x%016llX\n",
               (uint64_t)kpCPUState->r12,
               (uint64_t)kpCPUState->r13,
               (uint64_t)kpCPUState->r14);
  _PanicPrintf("R15: 0x%016llX | CS : 0x%04X (CPL=%u)    | SS : 0x%04X\n",
               (uint64_t)kpCPUState->r15,
               (uint32_t)(kpIntState->cs & 0xFFFFU),
               (uint32_t)(kpIntState->cs & 0x3U),
               (uint32_t)(kpIntState->ss & 0xFFFFU));

  _PanicPrintf("\n--------------------------- Control & MSRs -------------------------------------\n");
  _PanicPrintf("CR0: 0x%016llX | CR2: 0x%016llX | CR3: 0x%016llX\n",
               (uint64_t)CR0,
               (uint64_t)CR2,
               (uint64_t)CR3);
  _PanicPrintf("CR4: 0x%016llX | EFER: 0x%016llX | KGS: 0x%016llX\n",
               (uint64_t)CR4,
               (uint64_t)efer,
               (uint64_t)gsBase);
  _PanicPrintf("UGS: 0x%016llX | ",
               (uint64_t)kernGsBase);
}

static void _PrintCpuFlags(const S_VirtualCPU* kpVCpu)
{
  const S_InterruptContext* kpIntState;

  kpIntState = (const S_InterruptContext*)(kpVCpu->context +
                                           sizeof(S_CPUState));

  int8_t cf_f = (kpIntState->rflags & 0x1);
  int8_t pf_f = (kpIntState->rflags & 0x4) >> 2;
  int8_t af_f = (kpIntState->rflags & 0x10) >> 4;
  int8_t zf_f = (kpIntState->rflags & 0x40) >> 6;
  int8_t sf_f = (kpIntState->rflags & 0x80) >> 7;
  int8_t tf_f = (kpIntState->rflags & 0x100) >> 8;
  int8_t if_f = (kpIntState->rflags & 0x200) >> 9;
  int8_t df_f = (kpIntState->rflags & 0x400) >> 10;
  int8_t of_f = (kpIntState->rflags & 0x800) >> 11;
  int8_t nf_f = (kpIntState->rflags & 0x4000) >> 14;
  int8_t rf_f = (kpIntState->rflags & 0x10000) >> 16;
  int8_t vm_f = (kpIntState->rflags & 0x20000) >> 17;
  int8_t ac_f = (kpIntState->rflags & 0x40000) >> 18;
  int8_t id_f = (kpIntState->rflags & 0x200000) >> 21;
  int8_t iopl0_f = (kpIntState->rflags & 0x1000) >> 12;
  int8_t iopl1_f = (kpIntState->rflags & 0x2000) >> 13;
  int8_t vif_f = (kpIntState->rflags & 0x80000) >> 19;
  int8_t vip_f = (kpIntState->rflags & 0x100000) >> 20;

  _PanicPrintf("RFLAGS: 0x%p | ", kpIntState->rflags);

  if (cf_f != 0)
  {
    _PanicPrintf("CF ");
  }
  if (pf_f != 0)
  {
    _PanicPrintf("PF ");
  }
  if (af_f != 0)
  {
    _PanicPrintf("AF ");
  }
  if (zf_f != 0)
  {
    _PanicPrintf("ZF ");
  }
  if (sf_f != 0)
  {
    _PanicPrintf("SF ");
  }
  if (tf_f != 0)
  {
    _PanicPrintf("TF ");
  }
  if (if_f != 0)
  {
    _PanicPrintf("IF ");
  }
  if (df_f != 0)
  {
    _PanicPrintf("DF ");
  }
  if (of_f != 0)
  {
    _PanicPrintf("OF ");
  }
  if (nf_f != 0)
  {
    _PanicPrintf("NT ");
  }
  if (rf_f != 0)
  {
    _PanicPrintf("RF ");
  }
  if (vm_f != 0)
  {
    _PanicPrintf("VM ");
  }
  if (ac_f != 0)
  {
    _PanicPrintf("AC ");
  }
  if (vif_f != 0)
  {
    _PanicPrintf("VF ");
  }
  if (vip_f != 0)
  {
    _PanicPrintf("VP ");
  }
  if (id_f != 0)
  {
    _PanicPrintf("ID ");
  }
  if ((iopl0_f | iopl1_f) != 0)
  {
    _PanicPrintf("IO: %d ", (iopl0_f | iopl1_f << 1));
  }
  _PanicPrintf("\n");
}

static void _PrintStackTrace(const S_VirtualCPU* kpVCpu)
{
  size_t                  i;
  uintptr_t               callAddr;
  bool                    isMapped;
  const S_CPUState*       kpCPUState;
  uintptr_t*              lastRBP;
  uintptr_t*              nextRBP;

  if (SchedulerIsInitialized() == false || GetCurrentProcess() == NULL)
  {
    _PanicPrintf("\nStack trace unavailable before scheduler init\n");
    return;
  }

  kpCPUState = (const S_CPUState*)(kpVCpu->context);
  lastRBP = (uintptr_t*)kpCPUState->rbp;

  _PanicPrintf("\n------------------------------ Stack Trace -------------------------------------");

  isMapped = MemoryIsMappedWithFlags(lastRBP,
                                     2 * sizeof(uintptr_t),
                                     MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL);
  for (i = 0; i < STACK_TRACE_SIZE && isMapped == true; ++i)
  {
    callAddr = *(lastRBP + 1);

    if (callAddr == 0x0) break;

    if (i % 3 == 0)
    {
      _PanicPrintf("\n");
    }
    else
    {
      _PanicPrintf(" | ");
    }

    _PanicPrintf("[%zu] 0x%016llX", i, (uint64_t)callAddr);
    nextRBP = (uintptr_t*)*lastRBP;
    if (nextRBP <= lastRBP)
    {
      break;
    }
    lastRBP  = nextRBP;
    isMapped = MemoryIsMappedWithFlags(lastRBP,
                                       2 * sizeof(uintptr_t),
                                       MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL);
  }
  _PanicPrintf("\n================================================================================\n");
}

static void _BuildVCPU(S_VirtualCPU* pVCPU)
{
  pVCPU->context = ((uintptr_t)sDummyCPUState);

  /* Get the CPU registers */
  __asm__ __volatile__ ("mov %%rsp, %0\n\t" : "=m" (sDummyCPUState->rsp));
  __asm__ __volatile__ ("mov %%rbp, %0\n\t" : "=m" (sDummyCPUState->rbp));
  __asm__ __volatile__ ("mov %%rdi, %0\n\t" : "=m" (sDummyCPUState->rdi));
  __asm__ __volatile__ ("mov %%rsi, %0\n\t" : "=m" (sDummyCPUState->rsi));
  __asm__ __volatile__ ("mov %%rdx, %0\n\t" : "=m" (sDummyCPUState->rdx));
  __asm__ __volatile__ ("mov %%rcx, %0\n\t" : "=m" (sDummyCPUState->rcx));
  __asm__ __volatile__ ("mov %%rbx, %0\n\t" : "=m" (sDummyCPUState->rbx));
  __asm__ __volatile__ ("mov %%rax, %0\n\t" : "=m" (sDummyCPUState->rax));
  __asm__ __volatile__ ("mov %%r8, %0\n\t"  : "=m" (sDummyCPUState->r8));
  __asm__ __volatile__ ("mov %%r9, %0\n\t"  : "=m" (sDummyCPUState->r9));
  __asm__ __volatile__ ("mov %%r10, %0\n\t" : "=m" (sDummyCPUState->r10));
  __asm__ __volatile__ ("mov %%r11, %0\n\t" : "=m" (sDummyCPUState->r11));
  __asm__ __volatile__ ("mov %%r12, %0\n\t" : "=m" (sDummyCPUState->r12));
  __asm__ __volatile__ ("mov %%r13, %0\n\t" : "=m" (sDummyCPUState->r13));
  __asm__ __volatile__ ("mov %%r14, %0\n\t" : "=m" (sDummyCPUState->r14));
  __asm__ __volatile__ ("mov %%r15, %0\n\t" : "=m" (sDummyCPUState->r15));


  /* Set dummy interrupt values */
  __asm__ __volatile__ ("mov %%cs, %0\n\t"  : "=m" (sDummyIntContext->cs));
  __asm__ __volatile__ ("mov %%ss, %0\n\t"  : "=m" (sDummyIntContext->ss));
  sDummyIntContext->rsp       = sDummyCPUState->rsp;
  sDummyIntContext->rip       = (uintptr_t)__builtin_return_address(0);
  sDummyIntContext->errorCode = 0xFFFF;
  sDummyIntContext->intId     = 0xFFFF;

  /* Save current state */
  __asm__ __volatile__("pushfq\n\t"
                       "pop %0\n\t"
                       : "=g" (sDummyIntContext->rflags)
                       :
                       : "memory");
}

void KernelPanic(const uint32_t kErrorCode,
                 const char*    kpModule,
                 const char*    kpMsg,
                 const char*    kpFile,
                 const size_t   kLine,
                 const bool     kFromInterrupt,
                 const bool     kIsProcess)
{
  const S_VirtualCPU* kpVCPU;
  S_VirtualCPU        buildVCPU;
  S_IPIParameters     ipiParams;
  S_KernelThread*     pThread;
  S_KernelProcess*    pProcess;

  if (kIsProcess == false)
  {
    /* We don't need interrupt anymore */
    InterruptDisable();

    /* Lock the panic */
    SpinlockAcquireISR(&sLock);

    /* Send the CPUs IPI */
    ipiParams.function = IPI_FUNC_PANIC;
    ipiParams.pData    = NULL;
    CPUSendIPI(CPU_IPI_BROADCAST_TO_OTHER, &ipiParams);

    /* Build the VCPU when not in an interrupt context */
    if (kFromInterrupt == false || GetCurrentThread() == NULL ||
        CPUGetVirtualCPU(GetCurrentThread()) == NULL)
    {
      _BuildVCPU(&buildVCPU);
      kpVCPU = &buildVCPU;
    }
    else
    {
      kpVCPU = CPUGetVirtualCPU(GetCurrentThread());
    }

    /* Set the parameters */
    sPanicCode     = kErrorCode;
    skpPanicModule = kpModule;
    skpPanicMsg    = kpMsg;
    skpPanicFile   = kpFile;
    sPanicLine     = kLine;

    _PrintHeader(kpVCPU, kFromInterrupt);
    _PrintCpuState(kpVCPU);
    _PrintCpuFlags(kpVCPU);

    /* Print panic information */
    _PanicPrintf("\n------------------------------ Information -------------------------------------\n");
    pThread = GetCurrentThread();
    pProcess = GetCurrentProcess();

    _PanicPrintf("Thread: %s | Process: %s\n",
                 (pThread != NULL) ? pThread->pName : "<none>",
                 (pProcess != NULL) ? pProcess->pName : "<none>");
    if (skpPanicFile != NULL)
    {
      _PanicPrintf("Location: %s:%u\n", skpPanicFile, sPanicLine);
    }
    if (skpPanicModule != NULL && skpPanicModule[0] != 0)
    {
      _PanicPrintf("[%s] ", skpPanicModule);
    }
    if (skpPanicMsg != NULL)
    {
      _PanicPrintf("%s (Error 0x%X / %u)\n", skpPanicMsg, sPanicCode, sPanicCode);
    }

    _PrintStackTrace(kpVCPU);



    /* Test point */
  #if TEST_PANIC_ENABLED
    TEST_POINT_ASSERT_RCODE(PANIC_TEST_SUCCESS_ID,
                            true,
                            NO_ERROR,
                            NO_ERROR,
                            TEST_PANIC_ENABLED);
    TEST_FRAMEWORK_END();
  #endif



    /* Wait intefinitely */
    while (1)
    {
      InterruptDisable();
      CPUHalt();
    }
  }
  else
  {
    /* Kill the process */
    /* TODO */

    while (1)
    {
      InterruptDisable();
      CPUHalt();
    }

    //SchedulerKillCurrentProcess(kErrorCode);
  }
}

void KernelPanicSecondary(void)
{
  /* Wait intefinitely */
  while (1)
  {
    InterruptDisable();
    CPUHalt();
  }
}

/************************************ EOF *************************************/