/*******************************************************************************
 * @file Interrupts.c
 *
 * @see Interrupts.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 31/03/2023
 *
 * @version 3.0
 *
 * @brief Interrupt manager.
 *
 * @details Interrupt manager. Allows to attach ISR to interrupt lines and
 * manage IRQ used by the CPU. We also define the general interrupt handler
 * here.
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
#include <stddef.h>
#include <string.h>
#include <stdbool.h>
#include <Critical.h>
#include <CtrlBlock.h>
#include <Scheduler.h>
#include <KernelHeap.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <Interrupts.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module's name */
#define MODULE_NAME "INTERRUPTS"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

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
#define INTERRUPT_ASSERT(COND, MSG, ERROR) {              \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Initial placeholder for the IRQ EOI driver.
 *
 * @param kIRQNumber Unused.
 */
static void _InitDriverSetIRQEOI(const uint32_t kIRQNumber);

/**
 * @brief Initial placeholder for the spurious handler driver.
 *
 * @param kIntNumber Unused.
 */
static E_InterruptType _InitDriverHandleSpurious(const uint32_t kIntNumber);

/**
 * @brief Kernel's spurious interrupt handler.
 *
 * @details Spurious interrupt handler. This function should only be
 * called by an assembly interrupt handler. The function will handle spurious
 * interrupts.
 */
static void _SpuriousHandler(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Stores the handlers for each interrupt. */
static T_InterruptHandler* spHandlerTable;

/** @brief The current interrupt driver to be used by the kernel. */
static S_InterruptDriver sInterruptDriver;

/** @brief Stores the CPU's interrupt configuration. */
static const S_CPUInterruptConfiguration* kspCpuInterruptConfig;

/** @brief Stores the interrupt allocation map. */
static uint64_t* spInterruptAllocMap;
/** @brief Stores the size of the interrupt allocation map. */
static uint32_t sInterruptAllocMapSize;

/** @brief Stores the interrupt lock. */
static T_Spinlock sInterruptLock = SPINLOCK_INIT_VALUE;

/** @brief The last core that was allocated an interrupt. */
static uint32_t sLastAllocatedCore = 0U;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _InitDriverSetIRQEOI(const uint32_t kIRQNumber)
{
  (void)kIRQNumber;
}

static E_InterruptType _InitDriverHandleSpurious(const uint32_t kIntNumber)
{
  (void)kIntNumber;
  return INTERRUPT_TYPE_REGULAR;
}

static void _SpuriousHandler(void)
{
  InterruptSetEOI(kspCpuInterruptConfig->spuriousInterruptLine);
}

void InterruptMainHandler(void)
{
  T_InterruptHandler handler;
  S_KernelThread*    pCurrentThread;
  uint32_t           intId;
  bool               schedule;

  /* Get the current thread */
  pCurrentThread = GetCurrentThread();
  intId          = CPUGetContextInterruptNumber(pCurrentThread);

  /* Check for spurious interrupt */
  if (sInterruptDriver.pHandleSpurious(intId) != INTERRUPT_TYPE_SPURIOUS)
  {
    /* Select custom handlers */
    if (intId < kspCpuInterruptConfig->totalInterruptLines &&
        spHandlerTable[intId] != NULL)
    {
      handler = spHandlerTable[intId];
    }
    else
    {
      handler = NULL;
      PANIC(ERR_UNAUTHORIZED_ACTION,
            MODULE_NAME,
            "Unhandled interrupt",
            true,
            false);
    }

    /* Execute the handler */
    schedule = handler();
  }
  else
  {
    _SpuriousHandler();
    schedule = true;
  }

  /* Schedule, we will never return */
  if (schedule == true)
  {
    SchedulerSchedule();
  }
  else
  {
    SchedulerRestoreThread(pCurrentThread);
  }

  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Interrupt Handler Returned.",
        true,
        false);
}

void InterruptInit(void)
{
  size_t   tableSize;
  uint32_t i;
  uint32_t totalLines;

  /* Get the CPU interrupt configuration */
  kspCpuInterruptConfig = CPUGetInterruptConfig();

  INTERRUPT_ASSERT(kspCpuInterruptConfig != NULL &&
                   kspCpuInterruptConfig->totalInterruptLines > 0U,
                   "Invalid CPU interrupt configuration.",
                   ERR_INVALID_PARAMETER);

  totalLines = kspCpuInterruptConfig->totalInterruptLines;
  INTERRUPT_ASSERT(kspCpuInterruptConfig->minFreeInterruptLine <=
                   kspCpuInterruptConfig->maxFreeInterruptLine &&
                   kspCpuInterruptConfig->maxFreeInterruptLine < totalLines &&
                   kspCpuInterruptConfig->schedulerInterruptLine < totalLines &&
                   kspCpuInterruptConfig->spuriousInterruptLine < totalLines &&
                   kspCpuInterruptConfig->ipiInterruptLine < totalLines,
                   "Interrupt configuration vectors out of bounds.",
                   ERR_INVALID_PARAMETER);

  tableSize = sizeof(T_InterruptHandler) * totalLines;

  /* Allocate and blank custom interrupt handlers */
  spHandlerTable = KMallocNoFree(tableSize);
  INTERRUPT_ASSERT(spHandlerTable != NULL,
                   "Failed to allocate memory for interrupt handlers.",
                   ERR_NO_MEMORY);

  memset(spHandlerTable, 0, tableSize);

  /* Setup the interrupts allocator */
  tableSize = totalLines / 64U;
  if ((totalLines & 63U) != 0U)
  {
    tableSize++;
  }
  sInterruptAllocMapSize = (uint32_t)tableSize;
  tableSize *= sizeof(uint64_t);
  spInterruptAllocMap = KMallocNoFree(tableSize);
  INTERRUPT_ASSERT(spInterruptAllocMap != NULL,
                   "Failed to allocate memory for interrupt allocation map.",
                   ERR_NO_MEMORY);

  memset(spInterruptAllocMap, 0, tableSize);

  /* Setup the non free interrupt lines from begining */
  for (i = 0U; i < (sInterruptAllocMapSize * 64U); ++i)
  {
    if (i > kspCpuInterruptConfig->minFreeInterruptLine &&
        i > kspCpuInterruptConfig->maxFreeInterruptLine)
    {
      spInterruptAllocMap[i / 64U] |= (1ULL << (i & 63U));
    }
  }
  for (i = 0; i < kspCpuInterruptConfig->minFreeInterruptLine; ++i)
  {
    spInterruptAllocMap[i / 64U] |= (1ULL << (i & 63U));
  }

  /* Setup the special interrupt lines */
  i = kspCpuInterruptConfig->schedulerInterruptLine;
  spInterruptAllocMap[i / 64U] |= (1ULL << (i & 63U));
  i = kspCpuInterruptConfig->spuriousInterruptLine;
  spInterruptAllocMap[i / 64U] |= (1ULL << (i & 63U));
  i = kspCpuInterruptConfig->ipiInterruptLine;
  spInterruptAllocMap[i / 64U] |= (1ULL << (i & 63U));

  /* Init driver */
  sInterruptDriver.pHandleSpurious    = _InitDriverHandleSpurious;
  sInterruptDriver.pSetEndOfInterrupt = _InitDriverSetIRQEOI;
}

E_Return InterruptSetDriver(const S_InterruptDriver* kpDriver)
{
  E_Return retCode;

  /* We can only set one interrupt manager*/
  INTERRUPT_ASSERT(sInterruptDriver.pHandleSpurious ==
                   _InitDriverHandleSpurious,
                   "Only one interrupt driver can be registered.",
                   ERR_UNAUTHORIZED_ACTION)

  if (kpDriver != NULL &&
      kpDriver->pHandleSpurious != NULL &&
      kpDriver->pSetEndOfInterrupt != NULL)
  {
    sInterruptDriver = *kpDriver;
    retCode          = NO_ERROR;
  }
  else
  {
    retCode = ERR_INVALID_PARAMETER;
  }

  return retCode;
}

E_Return InterruptRegister(const uint32_t           kInterruptId,
                           const T_InterruptHandler kHandler)
{
  E_Return retCode;
  uint32_t intState;

  if (kHandler != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sInterruptLock);
    if (kInterruptId < kspCpuInterruptConfig->totalInterruptLines)
    {
      if (spHandlerTable[kInterruptId] == NULL)
      {
        spHandlerTable[kInterruptId] = kHandler;
        retCode                      = NO_ERROR;
      }
      else
      {
        retCode = ERR_UNAUTHORIZED_ACTION;
      }
    }
    else
    {
      retCode = ERR_INVALID_PARAMETER;
    }
    SpinlockReleaseISR(&sInterruptLock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
  else
  {
    retCode = ERR_INVALID_PARAMETER;
  }

  return retCode;
}

E_Return InterruptRemove(const uint32_t kInterruptId)
{
  E_Return retCode;
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sInterruptLock);
  if (kInterruptId < kspCpuInterruptConfig->totalInterruptLines)
  {
    spHandlerTable[kInterruptId] = NULL;
    retCode = NO_ERROR;
  }
  else
  {
    retCode = ERR_INVALID_PARAMETER;
  }
  SpinlockReleaseISR(&sInterruptLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return retCode;
}

void InterruptRestore(const uint32_t kPrevState)
{
  if (kPrevState != 0)
  {
    CPUInterruptEnable();
  }
}

uint32_t InterruptDisable(void)
{
  return CPUInterruptDisable();
}

void InterruptSetEOI(const uint32_t kInterruptId)
{
  sInterruptDriver.pSetEndOfInterrupt(kInterruptId);
}

int32_t AllocateInterruptLine(void)
{
  uint32_t i;
  uint32_t j;
  int32_t  newInt;
  uint32_t intState;
  uint32_t candidate;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sInterruptLock);

  newInt = -1;
  for (i = 0; i < sInterruptAllocMapSize; ++i)
  {
    if (spInterruptAllocMap[i] != UINT64_MAX)
    {
      for (j = 0; j < 64; ++j)
      {
        candidate = (i * 64U) + j;
        if (candidate < kspCpuInterruptConfig->totalInterruptLines &&
            (spInterruptAllocMap[i] & (1ULL << j)) == 0ULL)
        {
          spInterruptAllocMap[i] |= (1ULL << j);
          newInt = (int32_t)candidate;
          i = sInterruptAllocMapSize;
          break;
        }
      }
    }
  }

  SpinlockReleaseISR(&sInterruptLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return newInt;
}

void FreeInterruptLine(const int32_t kInterruptId)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sInterruptLock);

  if (kInterruptId >= 0 &&
      (uint32_t)kInterruptId < kspCpuInterruptConfig->totalInterruptLines)
  {
    spInterruptAllocMap[kInterruptId / 64U] &= ~(1ULL << (kInterruptId & 63U));
  }

  SpinlockReleaseISR(&sInterruptLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

uint32_t GetBalancedInterruptHandlerCore(void)
{
  uint32_t nextCore;
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sInterruptLock);

  nextCore = (sLastAllocatedCore + 1U) % CPUGetCount();
  sLastAllocatedCore = nextCore;

  SpinlockReleaseISR(&sInterruptLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return nextCore;
}
/************************************ EOF *************************************/