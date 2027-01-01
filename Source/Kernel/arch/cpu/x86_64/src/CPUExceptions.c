/*******************************************************************************
 * @file CPUExceptions.c
 *
 * @see X64CPU.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 28/06/2026
 *
 * @version 1.0
 *
 * @brief x64 CPU exception handlers.
 *
 * @details x64 CPU exception handlers.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <Panic.h>
#include <stdint.h>
#include <Signals.h>
#include <CtrlBlock.h>
#include <Scheduler.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <X64Cpu.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "CPU_X64"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

 /** @brief Defines a CPU exception handler structure. */
typedef struct
{
  /** @brief The exception line number. */
  uint32_t line;
  /** @brief The exception handler function pointer. */
  bool     (*handler)(void);
} S_ExcHandler;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Asserts a condition and generates a kernel panic in case of failure.
 *
 * @details Asserts a condition and generates a kernel panic in case of failure.
 *
 * @param[in] COND The condition to verify.
 * @param[in] MSG The message to print in case of error.
 * @param[in] ERROR The error code.
 *
*/
#define CPU_ASSERT(COND, MSG, ERROR) {            \
  if ((COND) == false)                            \
  {                                               \
    PANIC(ERROR, MODULE_NAME, MSG, false, false); \
  }                                               \
}

/**
 * @brief Helper macro to handle exceptions that can occur in either user mode
 * (delivered as a signal) or kernel mode (immediate kernel panic).
 *
 * @details This macro checks if the current thread is returning to user mode.
 * If it is, it signals the thread with the specified signal number. If not, it
 * triggers a kernel panic with the provided message.
 *
 * @param[in] EXC_LINE The line number of the exception.
 * @param[in] SIG_NUM The signal number to send to the thread if in user mode.
 * @param[in] PANIC_MSG The message to use for the kernel panic if not in user
 * mode.
 */
#define HANDLE_USER_OR_KERNEL_EXC(EXC_LINE, SIG_NUM, PANIC_MSG) do {      \
  pCurrThread = (CPUGetLocalStorage() != NULL) ?                          \
                 GetCurrentThread() : NULL;                               \
  if (pCurrThread == NULL || pCurrThread->pVCpu == NULL ||                \
      !CPUIsReturningToUser(pCurrThread))                                 \
  {                                                                       \
    PANIC(ERR_UNAUTHORIZED_ACTION, MODULE_NAME, PANIC_MSG, true, false);  \
  }                                                                       \
  pCurrThread->errorTable.exceptionId = (EXC_LINE);                       \
  pCurrThread->errorTable.instAddr    = CPUGetContextIP(pCurrThread);     \
  pCurrThread->errorTable.pExecVCpu   = pCurrThread->pVCpu;               \
  SignalThread(pCurrThread, (SIG_NUM));                                   \
  return true;                                                            \
} while (0)

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Handles a division by zero exception.
 *
 * @details Handles a divide by zero exception raised by the cpu. The thread
 * will be signaled.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _DivisionByZeroHandler(void);

/**
 * @brief Handles an x87 floating point exception.
 *
 * @details Handles an x87 floating point exception raised by the cpu. The
 * thread will be signaled.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _X87FPExceptionHandler(void);

/**
 * @brief Handles an invalid instruction exception.
 *
 * @details Handles an invalid instruction exception raised by the cpu. The
 * thread will be signaled.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _InvalidInstructionHandler(void);

/**
 * @brief Handles a debug CPU exception.
 *
 * @details Handles a debug CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _DebugExceptionHandler(void);

/**
 * @brief Handles a breakpoint CPU exception.
 *
 * @details Handles a breakpoint CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _BreakpointExceptionHandler(void);

/**
 * @brief Handles an overflow CPU exception.
 *
 * @details Handles a overflow CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _OverflowExceptionHandler(void);

/**
 * @brief Handles a bound range exceeded CPU exception.
 *
 * @details Handles a bound range exceeded CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _BoundRangeExceptionHandler(void);

/**
 * @brief Handles a device not available CPU exception.
 *
 * @details Handles a device not available CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _DeviceNotAvailableExceptionHandler(void);

/**
 * @brief Handles a double fault CPU exception.
 *
 * @details Handles a double fault CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _DoubleFaultHandler(void);

/**
 * @brief Handles a coprocessor segment overrun CPU exception.
 *
 * @details Handles a coprocessor segment overrun CPU exception raised by the
 * cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _CoprocSegmentOverrunExceptionHandler(void);

/**
 * @brief Handles an invalid TSS CPU exception.
 *
 * @details Handles an invalid TSS CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _InvalidTSSExceptionHandler(void);

/**
 * @brief Handles a segment not present CPU exception.
 *
 * @details Handles a segment not present CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _SegmentNotPresentExceptionHandler(void);

/**
 * @brief Handles a stack segment fault CPU exception.
 *
 * @details Handles a stack segment fault CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _StackSegmentFaultExceptionHandler(void);

/**
 * @brief Handles a general protection fault CPU exception.
 *
 * @details Handles a general protection fault CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _GeneralProtectionExceptionHandler(void);

/**
 * @brief Handles an alignement check CPU exception.
 *
 * @details Handles an alignement check CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _AlignementCheckExceptionHandler(void);

/**
 * @brief Handles a machine check CPU exception.
 *
 * @details Handles a machine check CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _MachineCheckExceptionHandler(void);

/**
 * @brief Handles a SIMD floating point CPU exception.
 *
 * @details Handles a SIMD floating point CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _SIMDFPExceptionHandler(void);

/**
 * @brief Handles a virtualization CPU exception.
 *
 * @details Handles a virtualization CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _VirtualizationExceptionHandler(void);

/**
 * @brief Handles a control protection CPU exception.
 *
 * @details Handles a control protection CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _ControlProtectionExceptionHandler(void);

/**
 * @brief Handles an hypervisor injection CPU exception.
 *
 * @details Handles an hypervisor injection CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _HypervisorInjectionExceptionHandler(void);

/**
 * @brief Handles a VMM communication CPU exception.
 *
 * @details Handles a VMM communication CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _VMMCommunicationExceptionHandler(void);

/**
 * @brief Handles a security CPU exception.
 *
 * @details Handles a security CPU exception raised by the cpu.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _SecurityExceptionHandler(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief CPU exception handlers table. */
static const S_ExcHandler skExcHandlers[] =
{
  { DIVISION_BY_ZERO_EXC_LINE,         _DivisionByZeroHandler                },
  { DEBUG_EXC_LINE,                    _DebugExceptionHandler                },
  { BREAKPOINT_EXC_LINE,               _BreakpointExceptionHandler           },
  { OVERFLOW_EXC_LINE,                 _OverflowExceptionHandler             },
  { BOUND_RANGE_EXCEEDED_EXC_LINE,     _BoundRangeExceptionHandler           },
  { INVALID_INSTRUCTION_EXC_LINE,      _InvalidInstructionHandler            },
  { DEVICE_NOT_AVAILABLE_EXC_LINE,     _DeviceNotAvailableExceptionHandler   },
  { DOUBLE_FAULT_EXC_LINE,             _DoubleFaultHandler                   },
  { COPROC_SEGMENT_OVERRUN_EXC_LINE,   _CoprocSegmentOverrunExceptionHandler },
  { INVALID_TSS_EXC_LINE,              _InvalidTSSExceptionHandler           },
  { SEGMENT_NOT_PRESENT_EXC_LINE,      _SegmentNotPresentExceptionHandler    },
  { STACK_SEGMENT_FAULT_EXC_LINE,      _StackSegmentFaultExceptionHandler    },
  { GENERAL_PROTECTION_FAULT_EXC_LINE, _GeneralProtectionExceptionHandler    },
  { X87_FLOATING_POINT_EXC_LINE,       _X87FPExceptionHandler                },
  { ALIGNEMENT_CHECK_EXC_LINE,         _AlignementCheckExceptionHandler      },
  { MACHINE_CHECK_EXC_LINE,            _MachineCheckExceptionHandler         },
  { SIMD_FLOATING_POINT_EXC_LINE,      _SIMDFPExceptionHandler               },
  { VIRTUALIZATION_EXC_LINE,           _VirtualizationExceptionHandler       },
  { CONTROL_PROTECTION_EXC_LINE,       _ControlProtectionExceptionHandler    },
  { HYPERVISOR_INJECTION_EXC_LINE,     _HypervisorInjectionExceptionHandler  },
  { VMM_COMMUNICATION_EXC_LINE,        _VMMCommunicationExceptionHandler     },
  { SECURITY_EXC_LINE,                 _SecurityExceptionHandler             }
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static bool _DivisionByZeroHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(DIVISION_BY_ZERO_EXC_LINE,
                            THREAD_SIGFPE,
                            "Kernel division by zero exception");
}

static bool _X87FPExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(X87_FLOATING_POINT_EXC_LINE,
                            THREAD_SIGFPE,
                            "Kernel x87 floating-point exception");
}

static bool _InvalidInstructionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(INVALID_INSTRUCTION_EXC_LINE,
                            THREAD_SIGILL,
                            "Kernel invalid instruction exception");
}

static bool _DebugExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(DEBUG_EXC_LINE,
                            THREAD_SIGTRAP,
                            "Kernel debug exception");
}

static bool _BreakpointExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(BREAKPOINT_EXC_LINE,
                            THREAD_SIGTRAP,
                            "Kernel breakpoint exception");
}

static bool _OverflowExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(OVERFLOW_EXC_LINE,
                            THREAD_SIGSEGV,
                            "Kernel overflow exception");
}

static bool _BoundRangeExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(BOUND_RANGE_EXCEEDED_EXC_LINE,
                            THREAD_SIGSEGV,
                            "Kernel bound range exceeded exception");
}

static bool _DeviceNotAvailableExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(DEVICE_NOT_AVAILABLE_EXC_LINE,
                            THREAD_SIGFPE,
                            "Kernel device not available exception");
}

static bool _DoubleFaultHandler(void)
{
  /* Double faults will directly crash the computer */
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Double fault detected",
        true,
        false);

  return true;
}

static bool _CoprocSegmentOverrunExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Co-processor segment overrun detected",
        true,
        false);

  return true;
}

static bool _InvalidTSSExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Invalid TSS detected",
        true,
        false);

  return true;
}

static bool _SegmentNotPresentExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(SEGMENT_NOT_PRESENT_EXC_LINE,
                            THREAD_SIGBUS,
                           "Kernel segment not present exception");
}

static bool _StackSegmentFaultExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(STACK_SEGMENT_FAULT_EXC_LINE,
                            THREAD_SIGSEGV,
                            "Kernel stack segment fault exception");
}

static bool _GeneralProtectionExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(GENERAL_PROTECTION_FAULT_EXC_LINE,
                            THREAD_SIGSEGV,
                            "Kernel general protection fault exception");
}

static bool _AlignementCheckExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(ALIGNEMENT_CHECK_EXC_LINE,
                            THREAD_SIGBUS,
                            "Kernel alignment check exception");
}

static bool _MachineCheckExceptionHandler(void)
{
  /* Hardware machine check exceptions are unrecoverable */
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Machine check exception detected",
        true,
        false);

  return true;
}

static bool _SIMDFPExceptionHandler(void)
{
  S_KernelThread* pCurrThread;
  HANDLE_USER_OR_KERNEL_EXC(SIMD_FLOATING_POINT_EXC_LINE,
                            THREAD_SIGFPE,
                            "Kernel SIMD floating-point exception");
}

static bool _VirtualizationExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Virtualization exception detected",
        true,
        false);

  return true;
}

static bool _ControlProtectionExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Control protection exception detected",
        true,
        false);

  return true;
}

static bool _HypervisorInjectionExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Hypervisor injection exception detected",
        true,
        false);

  return true;
}

static bool _VMMCommunicationExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "VMM communication exception detected",
        true,
        false);

  return true;
}

static bool _SecurityExceptionHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Security exception detected",
        true,
        false);

  return true;
}

void CPURegisterExceptions(void)
{
  uint32_t i;
  E_Return error;

  for (i = 0; i < (sizeof(skExcHandlers) / sizeof(skExcHandlers[0])); ++i)
  {
    error = InterruptRegister(skExcHandlers[i].line, skExcHandlers[i].handler);
    CPU_ASSERT(error == NO_ERROR, "Failed to register CPU exceptions.", error);
  }
}

/************************************ EOF *************************************/