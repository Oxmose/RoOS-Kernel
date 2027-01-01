/*******************************************************************************
 * @file Scheduler.c
 *
 * @see Scheduler.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 30/06/2024
 *
 * @version 6.0
 *
 * @brief Kernel's thread scheduler.
 *
 * @details Kernel's thread scheduler. Thread creation and management functions
 * are located in this file.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <Panic.h>
#include <errno.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <Memory.h>
#include <Signals.h>
#include <Critical.h>
#include <FastQueue.h>
#include <CtrlBlock.h>
#include <VirtualFS.h>
#include <KernelHeap.h>
#include <UHashtable.h>
#include <KernelError.h>
#include <TimerManager.h>
#include <CoreProcessFS.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <Scheduler.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "SCHEDULER"

/** @brief Main process name */
#define MAIN_PROCESS_NAME "kernel\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
/** @brief Init process name */
#define INIT_PROCESS_NAME "init\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
/** @brief Idle threads name */
#define IDLE_THREAD_NAME "kidle\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
/** @brief Scheduler requests queue size in number of elements */
#define SCHEDULER_REQUEST_QUEUE_SIZE 255

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines a scheduling context. */
typedef struct
{
  /** @brief Currently executing thread in this context. */
  S_KernelThread* pCurrentThread;
  /** @brief Context idle thread. */
  S_KernelThread* pIdleThread;
  /** @brief Context ready thread list. */
  S_KernelQueue* pReadyList[KERNEL_LOWEST_PRIORITY + 1];
  /** @brief Context sleeping thread list. */
  S_KernelQueue* pSleepingList;
  /** @brief Stores the highest priority currently present in the context. */
  uint32_t highestPriority;
  /** @brief CPU identifier to which the context is associated. */
  uint32_t mappedCpu;
  /** @brief Stores the queues queues */
  S_FastQueue** ppRequestQueues;
  /** @brief Stores the context statistics. */
  S_ScheduleContextStatistics stats;
} S_ScheduleContext;

/** @brief Defines the types of scheduler request. */
typedef enum
{
  /** @brief Request to update a thread state. */
  REQUEST_THREAD_STATE_UPDATE,
  /** @brief Request to signal a thread. */
  REQUEST_THREAD_SIGNAL
} E_SchedulerRequestType;

/** @brief Defines a scheduler request structure. */
typedef struct
{
  /** @brief The type of request */
  E_SchedulerRequestType type;
  /** @brief Parameters of the request */
  void* pParams[3];
} S_SchedulerRequest;

/** @brief Thread attributes for syscall */
typedef struct
{
  /** @brief Thread priority */
  uint8_t  priority;
  /** @brief Thread name */
  char name[THREAD_NAME_MAX_LENGTH];
  /** @brief Thread stack size */
  size_t stackSize;
  /** @brief Thread CPU affinity */
  S_CPUMask mappedCPUs;
} S_ThreadAttr;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the scheduler to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the scheduler to ensure correctness of
 * execution. Due to the critical nature of the scheduler, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define SCHED_ASSERT(COND, MSG, ERROR, IS_PROCESS) {   \
  if ((COND) == false)                                 \
  {                                                    \
    PANIC(ERROR, MODULE_NAME, MSG, false, IS_PROCESS); \
  }                                                    \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief IDLE thread routine.
 *
 * @details IDLE thread routine. This thread should always be ready, it is the
 * only thread running when no other trhread are ready. It allows better power
 * consumption management and CPU usage computation.
 *
 * @param[in] pArgs The argument to send to the IDLE thread, usualy NULL or the
 * CPU id.
 *
 * @warning The IDLE thread routine should never return.
 */
static void* _IdleRoutine(void* pArgs);

/**
 * @brief Kernel thread entry point routine wrapper.
 *
 * @details Kernel thread launch routine. Wrapper for the actual thread routine.
 * The wrapper will call the thread routine, pass its arguments and gather the
 * return value of the thread function to allow the joining thread to retreive
 * it. Some statistics about the thread might be added in this function.
 */
static void _SchedulerThreadEntry(void);


/**
 * @brief Thread exit point.
 *
 * @details Thread exit point. This function is called when a thread routine
 * returns. It will set the thread to the zombie state and clean its resources.
 * The thread will be removed from the scheduler.
 *
 * @param[out] pThread The thread that is exiting.
 */
static void _SchedulerThreadExit(S_KernelThread* pThread);

/**
 * @brief Creates the kernel main process.
 *
 * @details Creates the kernel main process. This is the first and last process
 * that will execute. It contains the IDLE threads and other kernel-critical
 * threads. The main process uses the kernel page directory.
 */
static void _CreateMainProcess(void);

/**
 * @brief Creates the idle thread for a CPU.
 *
 * @details Creates the idle thread for a CPU. The idle threds are part of
 * the kernel main process.
 *
 * @param[in, out] pContext The scheduling context to which the idle thread will
 * be added.
 * @param[in] kCPUId The CPU id for which the thread will be created.
 * @param[in, out] pMainProcess The pointer to the main process structure.
 */
static void _CreateIdleThread(S_ScheduleContext* pContext,
                              const uint32_t     kCPUId,
                              S_KernelProcess*   pMainProcess);

/**
 * @brief Elects the next running thread from a scheduler context.
 *
 * @details Elects the next running thread from a scheduler context. This will
 * set the thread to the running state and remove the thread from the context
 * ready list.
 *
 * @param[in, out] pContext The context to elect the thread from.
 *
 * @return The pointer to the elected thread is returned.
 */
static S_KernelThread* _ElectNextThread(S_ScheduleContext* pContext);

/**
 * @brief Manages the state of a thhread.
 *
 * @details Manages the state of a thread. This function will set the thread to
 * the desired state and update the context's ready or sleeping list
 * accordingly.
 *
 * @param[in, out] pThread The thread to manage.
 */
static void _ManageThreadState(S_KernelThread* pThread);

/**
 * @brief Selectes the next context to schedule a thread.
 *
 * @details Selectes the next context to schedule a thread. This function will
 * select the context to which the thread is mapped and return it.
 * If the thread is not mapped to any context, the function will return NULL.
 *
 * @param[in] pThread The thread to select the context for.
 *
 * @return The pointer to the selected context is returned. If the thread is not
 * mapped to any context, NULL is returned.
 */
static S_ScheduleContext* _SelectNextContext(S_KernelThread* pThread);

/**
 * @brief Sets a thread to the ready state.
 *
 * @details Sets a thread to the ready state. This will set the thread to ready
 * and add it to the context's ready list.
 *
 * @param[in, out] pContext The context to which the thread should be put on
 * the ready list.
 * @param[in, out] pThread The thread to set to ready.
 */
static void _SetThreadToReady(S_ScheduleContext* pContext,
                              S_KernelThread*    pThread);

/**
 * @brief Sets a thread to the sleeping state.
 *
 * @details Sets a thread to the sleeping state. This will set the thread to
 * sleeping add it to the context's sleeping list.
 *
 * @param[in, out] pContext The context to which the thread should be put on
 * the sleeping list.
 * @param[in, out] pThread The thread to set to sleeping.
 */
static void _SetThreadToSleeping(S_ScheduleContext* pContext,
                                 S_KernelThread*    pThread);

/**
 * @brief Sets a thread to the joining state.
 *
 * @details Sets a thread to the joining state. No context is updated as the
 * thread should be stored in the resource it is joining.
 *
 * @param[in, out] pThread The thread to set to joining.
 */
static void _SetThreadToJoining(S_KernelThread* pThread);

/**
 * @brief Sets a thread to the zombie state.
 *
 * @details Sets a thread to the zombie state.  No context is updated as the
 * thread should be stored in the resource that is joining it and will clean it.
 *
 * @param[in, out] pThread The thread to set to zombie.
 */
static void _SetThreadToZombie(S_KernelThread* pThread);

/**
 * @brief Releases the resources used by a thread and destroys it.
 *
 * @details Releases the resources used by a thread and destroys it. This
 * release all memory used by the thread and its internal kernel structures.
 *
 * @param[out] pThread The thread to clean.
 */
static void _CleanThread(S_KernelThread* pThread);


/**
 * @brief Dispatches a thread state update request.
 *
 * @details Dispatches a thread state update request. This function will send a
 * request to the scheduler context to update the state of a thread. The request
 * will be processed by the scheduler context in the next scheduling cycle.
 *
 * @param[in] pContext The context to which the request should be sent.
 * @param[in] pThread The thread to update the state of.
 * @param[in] kState The state to which the thread should be set.
 */
static void _DispatchThreadStateUpdateRequest(S_ScheduleContext*  pContext,
                                              S_KernelThread*     pThread,
                                              const E_ThreadState kState);

/**
 * @brief Handles scheduler requests.
 *
 * @details Handles scheduler requests. This function will process the requests
 * in the next scheduling cycle. It will update the state of the threads and
 * manage the context's ready and sleeping lists accordingly.
 *
 * @param[in] pContext The context for which to handle requests.
 */
static void _HandleSchedulerRequests(S_ScheduleContext* pContext);

/**
 * @brief Requests a thread state update.
 *
 * @details Requests a thread state update. This function will send a request to
 * the scheduler context to update the state of a thread. The request will be
 * processed by the scheduler context in the next scheduling cycle.
 *
 * @param[in] pContext The context to which the request should be sent.
 * @param[in] pThread The thread to update the state of.
 * @param[in] kState The state to which the thread should be set.
 */
static void _RequestThreadStateUpdate(S_ScheduleContext*  pContext,
                                      S_KernelThread*     pThread,
                                      const E_ThreadState kState);

/**
 * @brief Updates the context statistics.
 *
 * @details Updates the context statistics. This function will update the
 * statistics of a scheduler context. It will update context score and other
 * statistics.
 *
 * @param[in] pContext The context for which to update statistics.
 */
static void _UpdateContextStatistics(S_ScheduleContext* pContext);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/** @brief Stores the pointers to the scheduling contexts. */
S_ScheduleContext** ppSchedulerContext;

/************************** Static global variables ***************************/
/** @brief Stores the last allocated process ID. */
static T_U32Atomic sLastPID;
/** @brief Stores the last allocated thread ID. */
static T_U32Atomic sLastTID;
/** @brief Stores the scheduler state. */
static bool sIsInit = false;
/** @brief Store the main process */
static S_KernelProcess* spMainProcess;
/** @brief Stores the number of currently running threads. */
static T_U32Atomic sCurrentThreadsCount;
/** @brief Stores the pointers to the existing threads. */
static S_UHashtable* spThreadsTable;
/** @brief Stores the lock for the threads table. */
static T_Spinlock sThreadsTableLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void* _IdleRoutine(void* pArgs)
{
  (void)pArgs;

  while (true)
  {
    InterruptRestore(1);
    CPUHalt();
  }

  /* IDLE is not allowed to return */
  PANIC(ERR_UNAUTHORIZED_ACTION, MODULE_NAME, "IDLE returned", false, false);

  return NULL;
}

static void _SchedulerThreadEntry(void)
{
  S_KernelThread* pThread;

  pThread = GetCurrentThread();

  /* Set start time */
  pThread->startTime         = TimeGetUptime();
  pThread->currentKernelTime = 0;
  pThread->execTimeUser      = 0;
  pThread->execTimeKernel    = 0;

  /* Switch to user space if needed */
  if (pThread->type == THREAD_TYPE_KERNEL)
  {
    /* Call the thread routine */
    pThread->returnValue = pThread->pRoutine(pThread->pArgs);

    /* Call the exit function */
    _SchedulerThreadExit(pThread);
  }
  else
  {
    CPUEnterUserSpace((void*)pThread->stackEnd,
                      pThread->pRoutine,
                      pThread->pArgs);
    SCHED_ASSERT(false,
                 "Thread returned from user space",
                 ERR_UNAUTHORIZED_ACTION,
                 false);
  }

}

static void _SchedulerThreadExit(S_KernelThread* pThread)
{
  S_ScheduleContext* pContext;
  uint32_t           intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  SpinlockAcquireISR(&pThread->lock);

  /* Set thread as zombie */
  _SetThreadToZombie(pThread);

  /* TODO: If main thread, kill all other threads and join them */

  /* Check if a thread is waiting to join */
  if (pThread->pJoiningThread != NULL)
  {
    pContext = _SelectNextContext(pThread->pJoiningThread);
    _SetThreadToReady(pContext, pThread->pJoiningThread);
  }

  /* Set end time */
  pThread->endTime = TimeGetUptime();

  SpinlockReleaseISR(&pThread->lock);

  /* Ensure the preempt is handled correctly */
  pThread->preemptionCount = 0;

  /* Schedule, we should never come back */
  SchedulerSchedule();
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Thread returned at exit",
        false,
        true);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _CreateMainProcess(void)
{
  E_Return retCode;

  spMainProcess = KMallocNoFree(sizeof(S_KernelProcess));
  SCHED_ASSERT(spMainProcess != NULL,
               "Failed to allocate main process.",
               ERR_NO_MEMORY,
               false);

  memset(spMainProcess, 0, sizeof(S_KernelProcess));

  /* Initialize the heap */
  retCode = MemoryCreateProcessDataAndHeap(spMainProcess);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to create main process memory data.",
               retCode,
               false);

  /* Initialize the attributes */
  spMainProcess->pid         = AtomicIncrement32(&sLastPID);
  spMainProcess->pParent     = NULL;
  spMainProcess->pChildren   = KQueueCreate(spMainProcess->pHeap);
  SCHED_ASSERT(spMainProcess->pChildren != NULL,
               "Failed to create main process children queue.",
               ERR_NO_MEMORY,
               false);
  spMainProcess->pMainThread = NULL;
  spMainProcess->pThreads    = KQueueCreate(spMainProcess->pHeap);
  SCHED_ASSERT(spMainProcess->pThreads != NULL,
               "Failed to create main process threads queue.",
               ERR_NO_MEMORY,
               false);
  memcpy(spMainProcess->pName, MAIN_PROCESS_NAME, PROCESS_NAME_MAX_LENGTH);

  retCode = CoreProcessFSCreateEntry(spMainProcess);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to create main process ProcFS entry.",
               retCode,
               false);

  retCode = CreateProcessFDTable(spMainProcess);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to create main process FD table.",
               retCode,
               false);

  memset(spMainProcess->signalHandlers,
         0,
         sizeof(spMainProcess->signalHandlers));
  SPINLOCK_INIT(spMainProcess->signalLock);

  SPINLOCK_INIT(spMainProcess->lock);
}

static void _CreateIdleThread(S_ScheduleContext* pContext,
                              const uint32_t     kCPUId,
                              S_KernelProcess*   pMainProcess)
{
  S_KernelThread*    pIdle;
  S_KernelQueueNode* pNode;
  E_Return           retCode;
  uint32_t           intState;

  /* Create the thread */
  pIdle = KMallocUser(sizeof(S_KernelThread), pMainProcess->pHeap);
  SCHED_ASSERT(pIdle != NULL,
               "Failed to allocate IDLE thread.",
               ERR_NO_MEMORY,
               false);
  memset(pIdle, 0, sizeof(S_KernelThread));
  pIdle->pThreadNode = KQueueCreateNode(pIdle, pMainProcess->pHeap);
  SCHED_ASSERT(pIdle->pThreadNode != NULL,
               "Failed to create IDLE thread node.",
               ERR_NO_MEMORY,
               false);
  pIdle->tid                = AtomicIncrement32(&sLastTID);
  pIdle->type               = THREAD_TYPE_KERNEL;
  pIdle->pArgs              = NULL;
  pIdle->pEntryPoint        = _SchedulerThreadEntry;
  pIdle->pRoutine           = _IdleRoutine;
  pIdle->stackSize          = 0;
  pIdle->stackEnd           = (uintptr_t)NULL;
  pIdle->kernelStackSize    = CPUGetStackSize();
  pIdle->kernelStackEnd     = MemoryMapStack(pIdle->kernelStackSize,
                                             true,
                                             pMainProcess);
  SCHED_ASSERT(pIdle->kernelStackEnd != (uintptr_t)NULL,
               "Failed to allocate idle thread stack.",
               ERR_NO_MEMORY,
               false);
  pIdle->priority           = KERNEL_LOWEST_PRIORITY;
  pIdle->currentState       = THREAD_STATE_RUNNING;
  pIdle->previousState      = THREAD_STATE_READY;
  pIdle->mappedCPU          = kCPUId;
  pIdle->pProcess           = pMainProcess;
  pIdle->isScheduled        = false;
  pIdle->pJoiningThread     = NULL;
  pIdle->startTime          = 0;

  /* Create the VCPU after initializing the attributes */
  pIdle->pVCpu = CPUCreateVirtualCPU(pIdle);
  SCHED_ASSERT(pIdle->pVCpu != NULL,
               "Failed to allocate IDLE VCPU.",
               ERR_NO_MEMORY,
               false);

  CPU_MASK_RESET(pIdle->affinity);
  CPU_MASK_SET(pIdle->affinity, kCPUId);

  memcpy(pIdle->pName, IDLE_THREAD_NAME, THREAD_NAME_MAX_LENGTH);

  SPINLOCK_INIT(pIdle->lock);

  /* Update context */
  pContext->pIdleThread     = pIdle;
  pContext->pCurrentThread = pIdle;

  /* Link to main process */
  pNode = KQueueCreateNode(pIdle, pMainProcess->pHeap);
  SCHED_ASSERT(pNode != NULL,
               "Failed to create IDLE thread node.",
               ERR_NO_MEMORY,
               false);
  if (pMainProcess->pMainThread == NULL)
  {

    pMainProcess->pMainThread = pIdle;
  }
  KQueuePush(pNode, pMainProcess->pThreads);

  AtomicIncrement32(&sCurrentThreadsCount);

  retCode = CPUCreateTLS(pIdle);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to create IDLE thread TLS.",
               retCode,
               false);

  retCode = CoreProcessFSCreateThreadEntry(pIdle);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to create IDLE thread ProcFS entry.",
               retCode,
               false);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sThreadsTableLock);
  retCode = UHashtableSet(spThreadsTable, pIdle->tid, pIdle);
  SCHED_ASSERT(retCode == NO_ERROR,
               "Failed to add IDLE thread to threads table.",
               retCode,
               false);
  SpinlockReleaseISR(&sThreadsTableLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  SignalInitialize(pIdle, NULL);
}

static S_KernelThread* _ElectNextThread(S_ScheduleContext* pContext)
{
  uint64_t           currentTime;
  uint32_t           i;
  S_KernelThread*    pNextThread;
  S_KernelThread*    pWakeupThread;
  S_KernelQueueNode* pNode;

  /* Update sleeping threads */
  currentTime = TimeGetUptime();
  pNode = pContext->pSleepingList->pTail;
  while (pNode != NULL)
  {
    /* If the current time is too low to wakeup the next ordered thread, stop */
    if (pNode->priority > currentTime)
    {
      break;
    }

    pWakeupThread = (S_KernelThread*)pNode->pData;

    /* Save the next node */
    pNode = pNode->pPrev;

    /* Wakeup the thread */
    SpinlockAcquireISR(&pWakeupThread->lock);
    if (pWakeupThread->pThreadNode->pQueuePtr == pContext->pSleepingList &&
        pWakeupThread->currentState == THREAD_STATE_SLEEPING)
    {
      KQueueRemove(pContext->pSleepingList, pWakeupThread->pThreadNode);
      _SetThreadToReady(pContext, pWakeupThread);
    }
    SpinlockReleaseISR(&pWakeupThread->lock);
  }

  /* Get the next thread */
  pNode = KQueuePop(pContext->pReadyList[pContext->highestPriority]);
  SCHED_ASSERT(pNode != NULL,
               "Ready queue empty during thread election.",
               ERR_INVALID_VALUE,
               false);
  pNextThread = (S_KernelThread*)pNode->pData;

  /* Update the priority */
  for (i = pContext->highestPriority; i < KERNEL_LOWEST_PRIORITY; ++i)
  {
    if (pContext->pReadyList[i]->size != 0)
    {
      break;
    }
  }
  pContext->highestPriority = i;

  return pNextThread;
}

static void _ManageThreadState(S_KernelThread* pThread)
{
  S_ScheduleContext* pContext;
  E_ThreadState      state;

  state = pThread->currentState;
  if (state == THREAD_STATE_RUNNING)
  {
    /* Select on which CPU the thread is going to execute */
    pContext = _SelectNextContext(pThread);

    /* Set the thread to ready */
    _SetThreadToReady(pContext, pThread);
  }
}

static S_ScheduleContext* _SelectNextContext(S_KernelThread* pThread)
{
  uint64_t highestScore;
  uint32_t cpuId;
  uint32_t i;
  uint32_t cpuCount;

  highestScore = 0;
  cpuCount     = CPUGetCount();

  /* Search for the core that has the best score */
  cpuId = 0;
  for (i = 0; i < cpuCount; ++i)
  {
    if (CPU_MASK_GET(pThread->affinity, i) != 0 &&
        ppSchedulerContext[i]->stats.score >= highestScore)
    {
      cpuId = i;
      highestScore = ppSchedulerContext[i]->stats.score;
    }
  }

  /* Preserve cache affinity on ties when current CPU is allowed */
  if (pThread->mappedCPU < cpuCount &&
      CPU_MASK_GET(pThread->affinity, pThread->mappedCPU) != 0 &&
      ppSchedulerContext[pThread->mappedCPU]->stats.score == highestScore)
  {
    cpuId = pThread->mappedCPU;
  }

  return ppSchedulerContext[cpuId];
}

static void _SetThreadToReady(S_ScheduleContext* pContext,
                              S_KernelThread*    pThread)
{
  uint32_t cpuId;

  cpuId = CPUGetId();

  if (pThread->currentState != THREAD_STATE_READY)
  {
    /* Check if we are in the correct context */
    if (cpuId == pContext->mappedCpu)
    {
      pThread->previousState = pThread->currentState;
      pThread->currentState  = THREAD_STATE_READY;

      /* Set to ready and add to the ready list */
      pThread->mappedCPU = cpuId;
      if (pThread->pThreadNode->pQueuePtr == NULL)
      {
        KQueuePush(pThread->pThreadNode, pContext->pReadyList[pThread->priority]);
      }

      /* Update the priority */
      if (pContext->highestPriority > pThread->priority)
      {
        pContext->highestPriority = pThread->priority;
      }
    }
    else
    {
      /* Send the request to the desired CPU */
      _RequestThreadStateUpdate(pContext, pThread, THREAD_STATE_READY);
    }
  }

}

static void _SetThreadToSleeping(S_ScheduleContext* pContext,
                                 S_KernelThread*    pThread)
{
  uint32_t cpuId;

  cpuId = CPUGetId();

  if (pThread->currentState != THREAD_STATE_SLEEPING)
  {
    pThread->previousState = pThread->currentState;
    pThread->currentState  = THREAD_STATE_SLEEPING;
  }

  /* Check if we are in the correct context */
  if (cpuId == pContext->mappedCpu)
  {
    /* Set to sleeping and add to the sleeping list */
    pThread->mappedCPU = cpuId;
    KQueuePushPrio(pThread->pThreadNode,
                   pContext->pSleepingList,
                   pThread->wakeupTime);
  }
  else
  {
    /* Send the request to the desired CPU */
    _RequestThreadStateUpdate(pContext, pThread, THREAD_STATE_SLEEPING);
  }
}

static void _SetThreadToJoining(S_KernelThread* pThread)
{
  if (pThread->currentState != THREAD_STATE_JOINING)
  {
    pThread->previousState = pThread->currentState;
    pThread->currentState  = THREAD_STATE_JOINING;
  }
}

static void _SetThreadToZombie(S_KernelThread* pThread)
{
  if (pThread->currentState != THREAD_STATE_ZOMBIE)
  {
    pThread->previousState = pThread->currentState;
    pThread->currentState  = THREAD_STATE_ZOMBIE;
  }
}

static void _CleanThread(S_KernelThread* pThread)
{
  S_KernelQueueNode* pNode;
  E_Return           error;
  uint32_t           intState;

  /* Free the memory used by the structures */
  CPUDestroyTLS(pThread);
  KQueueDestroyNode(&pThread->pThreadNode);
  MemoryUnmapStack(pThread->kernelStackEnd,
                   pThread->kernelStackSize,
                   true,
                   pThread->pProcess);
  if (pThread->type == THREAD_TYPE_USER)
  {
    MemoryUnmapStack(pThread->stackEnd,
                     pThread->stackSize,
                     false,
                     pThread->pProcess);
  }
  CPUDestroyVirtualCPU(pThread);
  CoreProcessFSDeleteThreadEntry(pThread);

  /* Unlink from process */
  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->pProcess->lock);
  pNode = pThread->pProcess->pThreads->pHead;
  while (pNode != NULL)
  {
    if (pNode->pData == pThread)
    {
      KQueueRemove(pThread->pProcess->pThreads, pNode);
      break;
    }

    pNode = pNode->pNext;
  }
  KQueueDestroyNode(&pNode);
  SpinlockReleaseISR(&pThread->pProcess->lock);

  SpinlockAcquireISR(&sThreadsTableLock);
  error = UHashtableRemove(spThreadsTable, pThread->tid, NULL);
  SCHED_ASSERT(error == NO_ERROR,
               "Failed to remove thread from threads table.",
               error,
               false);
  SpinlockReleaseISR(&sThreadsTableLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  KFreeUser(pThread, pThread->pProcess->pHeap);
}

static void _RequestThreadStateUpdate(S_ScheduleContext*  pContext,
                                      S_KernelThread*     pThread,
                                      const E_ThreadState kState)
{
  uint32_t           cpuId;
  S_SchedulerRequest request;
  S_IPIParameters    ipiParams;

  cpuId = CPUGetId();

  /* Prepare the request */
  request.type = REQUEST_THREAD_STATE_UPDATE;
  request.pParams[0] = pThread;
  request.pParams[1] = (void*)kState;

  /* Send the request */
  FQueuePush(pContext->ppRequestQueues[cpuId], &request);

  /* Request IPI */
  ipiParams.function = IPI_FUNC_SCHEDULE;
  ipiParams.pData    = NULL;
  CPUSendIPI(CPU_IPI_SEND_TO(pContext->mappedCpu), &ipiParams);
}

static void _RequestThreadSignaled(S_KernelThread* pThread)
{
  uint32_t           cpuId;
  S_SchedulerRequest request;
  S_ScheduleContext* pContext;
  S_IPIParameters    ipiParams;

  if (pThread->mappedCPU >= CPUGetCount())
  {
    return;
  }

  cpuId = CPUGetId();
  pContext = ppSchedulerContext[pThread->mappedCPU];

  /* Prepare the request */
  request.type = REQUEST_THREAD_SIGNAL;
  request.pParams[0] = pThread;

  /* Send the request */
  FQueuePush(pContext->ppRequestQueues[cpuId], &request);

  /* Request IPI */
  ipiParams.function = IPI_FUNC_SCHEDULE;
  ipiParams.pData    = NULL;
  CPUSendIPI(CPU_IPI_SEND_TO(pThread->mappedCPU), &ipiParams);
}

static void _HandleSchedulerRequests(S_ScheduleContext* pContext)
{
  uint32_t           cpuCount;
  uint32_t           i;
  bool               available;
  S_SchedulerRequest request;
  S_KernelThread*    pThread;

  cpuCount = CPUGetCount();

  /* Dispatch the request from all cores */
  for (i = 0; i < cpuCount; ++i)
  {
    available = FQueuePop(pContext->ppRequestQueues[i], &request);
    while (available == true)
    {
      switch (request.type)
      {
        case REQUEST_THREAD_STATE_UPDATE:
          _DispatchThreadStateUpdateRequest(pContext,
                                            request.pParams[0],
                                            (E_ThreadState)request.pParams[1]);
          break;
        case REQUEST_THREAD_SIGNAL:
          pThread = (S_KernelThread*)request.pParams[0];
          /* If the thread CPU is not the current one, it was already upated */
          if (pThread->mappedCPU == CPUGetId())
          {
            SetThreadSignaled(pThread);
          }
          break;
        default:
          PANIC(ERR_INVALID_VALUE,
                MODULE_NAME,
                "Invalid request.",
                false,
                false);
      }
      available = FQueuePop(pContext->ppRequestQueues[i], &request);
    }
  }
}

static void _DispatchThreadStateUpdateRequest(S_ScheduleContext*  pContext,
                                              S_KernelThread*     pThread,
                                              const E_ThreadState kState)
{
  switch (kState)
  {
    case THREAD_STATE_READY:
      SpinlockAcquireISR(&pThread->lock);
      _SetThreadToReady(pContext, pThread);
      SpinlockReleaseISR(&pThread->lock);
      break;
    case THREAD_STATE_SLEEPING:
      SpinlockAcquireISR(&pThread->lock);
      _SetThreadToSleeping(pContext, pThread);
      SpinlockReleaseISR(&pThread->lock);
      break;
    default:
      PANIC(ERR_INVALID_VALUE,
            MODULE_NAME,
            "Invalid state update.",
            false,
            false);
  }
}

static void _UpdateContextStatistics(S_ScheduleContext* pContext)
{
  uint64_t currentTime;
  uint64_t elapsedTime;
  uint32_t timeIdx;

  /* Get the current time */
  currentTime = TimeGetUptime();
  elapsedTime = currentTime - pContext->stats.lastTime;

  timeIdx = pContext->stats.timesIdx;

  /* Retrieve the averages */
  pContext->stats.idleTime -= pContext->stats.idleTimes[timeIdx];
  pContext->stats.totalTime -= pContext->stats.totalTimes[timeIdx];

  /* Store the time to the correct index */
  if (pContext->pCurrentThread == pContext->pIdleThread)
  {
    pContext->stats.idleTimes[timeIdx] = elapsedTime;
  }
  else
  {
    pContext->stats.idleTimes[timeIdx] = 0;
  }
  pContext->stats.totalTimes[timeIdx] = elapsedTime;

  /* Update the averages */
  pContext->stats.idleTime += pContext->stats.idleTimes[timeIdx];
  pContext->stats.totalTime += pContext->stats.totalTimes[timeIdx];

  /* Update the last recorded time */
  pContext->stats.lastTime = currentTime;

  /* Calculate the context score */
  pContext->stats.score = pContext->stats.idleTime  * 10000ULL /
                          (pContext->stats.totalTime + 1);

  /* Update the elapsed time for the thread */
  if (pContext->pCurrentThread->type == THREAD_TYPE_USER)
  {
    pContext->pCurrentThread->execTimeUser +=
      elapsedTime - pContext->pCurrentThread->currentKernelTime; // TODO: Register the current kernel time.
    pContext->pCurrentThread->execTimeKernel +=
      pContext->pCurrentThread->currentKernelTime;

    pContext->pCurrentThread->currentKernelTime = 0;
  }
  else
  {
    pContext->pCurrentThread->execTimeKernel += elapsedTime;
  }

  /* Update the index */
  pContext->stats.timesIdx = (timeIdx + 1) % CPU_LOAD_TICK_WINDOW;
}

void SchedulerInit(void)
{
  uint32_t              i;
  uint32_t              j;
  uint32_t              cpuCount;
  E_Return              errorCode;
  S_FastQueue*          pQueue;
  uint64_t              currentTime;
  S_UHashtableAllocator allocator;

  /* Initialize parameters */
  cpuCount = CPUGetCount();
  sLastPID = 0;
  sLastTID = 0;
  currentTime = TimeGetUptime();
  sCurrentThreadsCount = 0;

  /* Create the threads table */
  allocator.pMalloc = KMalloc;
  allocator.pFree = KFree;
  spThreadsTable = UHashtableCreate(allocator, &errorCode);
  SCHED_ASSERT(spThreadsTable != NULL && errorCode == NO_ERROR,
               "Failed to create threads table.",
               errorCode,
               false);

  /* Create the Main Kernel Process */
  _CreateMainProcess();

  /* Create the scheduling contexts. */
  ppSchedulerContext = KMallocNoFree(sizeof(S_ScheduleContext*) * cpuCount);
  SCHED_ASSERT(ppSchedulerContext != NULL,
               "Failed to allocate scheduler contexts.",
               ERR_NO_MEMORY,
               false);

  /* Initialize the contexts */
  for (i = 0; i < cpuCount; ++i)
  {
    ppSchedulerContext[i] = KMallocNoFree(sizeof(S_ScheduleContext));
    SCHED_ASSERT(ppSchedulerContext[i] != NULL,
                 "Failed to allocate scheduler context.",
                 ERR_NO_MEMORY,
                 false);
    /* Create the ready list queues */
    for (j = 0; j <= KERNEL_LOWEST_PRIORITY; ++j)
    {
      ppSchedulerContext[i]->pReadyList[j] = KQueueCreate(NULL);
      SCHED_ASSERT(ppSchedulerContext[i]->pReadyList[j] != NULL,
                   "Failed to create ready list.",
                   ERR_NO_MEMORY,
                   false);
    }

    /* Create the sleeping list queue */
    ppSchedulerContext[i]->pSleepingList   = KQueueCreate(NULL);
    SCHED_ASSERT(ppSchedulerContext[i]->pSleepingList != NULL,
                 "Failed to create sleeping list.",
                 ERR_NO_MEMORY,
                 false);

    ppSchedulerContext[i]->highestPriority = KERNEL_LOWEST_PRIORITY;
    ppSchedulerContext[i]->mappedCpu       = i;
    ppSchedulerContext[i]->stats.score     = 0;

    /* Create the requests queues */
    ppSchedulerContext[i]->ppRequestQueues = KMallocNoFree(sizeof(S_FastQueue*) *
                                                           cpuCount);
    SCHED_ASSERT(ppSchedulerContext[i]->ppRequestQueues != NULL,
                 "Failed to allocate request queues.",
                 ERR_NO_MEMORY,
                 false);

    for (j = 0; j < cpuCount; ++j)
    {
      pQueue = FQueueCreate(SCHEDULER_REQUEST_QUEUE_SIZE,
                            sizeof(S_SchedulerRequest));
      SCHED_ASSERT(pQueue != NULL,
                   "Failed to create request queue.",
                   ERR_NO_MEMORY,
                   false);

      ppSchedulerContext[i]->ppRequestQueues[j] = pQueue;
    }

    /* Initialize the statistics */
    memset(&ppSchedulerContext[i]->stats,
           0,
           sizeof(S_ScheduleContextStatistics));
    ppSchedulerContext[i]->stats.idleTime = currentTime;
    ppSchedulerContext[i]->stats.idleTimes[0] = currentTime;
    ppSchedulerContext[i]->stats.totalTime = currentTime;
    ppSchedulerContext[i]->stats.totalTimes[0] = currentTime;
    ppSchedulerContext[i]->stats.timesIdx = 1;
    ppSchedulerContext[i]->stats.lastTime = currentTime;

    /* Create the Idle thread for the context */
    _CreateIdleThread(ppSchedulerContext[i], i, spMainProcess);
  }

  CPUSetupLocalStorage(0);
  CPUUpdateMemoryConfig(ppSchedulerContext[0]->pIdleThread);

  sIsInit = true;

  TEST_POINT_FUNCTION(SchedulerTest, TEST_SCHEDULER_ENABLED);
}

void SchedulerAPInit(const uint32_t kCPUId)
{
  CPUUpdateMemoryConfig(ppSchedulerContext[kCPUId]->pIdleThread);
}

bool SchedulerSchedule(void)
{
  uint32_t           cpuId;
  S_ScheduleContext* pCPUContext;
  S_KernelThread*    pCurrThread;
  S_KernelThread*    pOldThread;

  /* Get the scheduling context for the current CPU */
  cpuId       = CPUGetId();
  pCPUContext = ppSchedulerContext[cpuId];
  pCurrThread = pCPUContext->pCurrentThread;
  pOldThread  = pCurrThread;

  /* Update the context statistics */
  _UpdateContextStatistics(pCPUContext);

  /* Handle the requests for the current context */
  _HandleSchedulerRequests(pCPUContext);

  if (pCurrThread->preemptionCount == 0)
  {
    pCurrThread->needReschedule = false;

    /* If the process is running */
    if (pCurrThread->currentState == THREAD_STATE_RUNNING)
    {
      /* Manage the next state for the current thread */
      _ManageThreadState(pCurrThread);
    }

    /* Elect the new thread */
    pCurrThread = _ElectNextThread(pCPUContext);
    pCPUContext->pCurrentThread = pCurrThread;

    /* Wait for the thread to be schedulable */
    while (pCurrThread->isScheduled == true && pOldThread != pCurrThread) {}
    CPUMemoryFenceAcquire();
    pCurrThread->isScheduled = true;

    /* Update the thread state */
    pCurrThread->previousState = pCurrThread->currentState;
    pCurrThread->currentState  = THREAD_STATE_RUNNING;

    /* Update the memory configuration */
    CPUUpdateMemoryConfig(pCurrThread);

    /* Notify that the old thread is ready to be scheduled */
    if (pOldThread != pCurrThread)
    {
      pOldThread->isScheduled = false;
    }

    /* Restore the context, we will never return from this call */
    SchedulerRestoreThread(pCurrThread);
  }
  else
  {
    pCurrThread->needReschedule = true;

    /* Restore the CPU context */
    CPURestoreContext(pCurrThread);
  }

  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Scheduler returned after context restore.",
        false,
        false);

  return false;
}

S_KernelProcess* GetCurrentProcess(void)
{
  S_KernelProcess* pProcess;
  S_CPULocalData*  pCPUContext;
  uint32_t         intState;

  if (sIsInit == true)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    pCPUContext = CPUGetLocalStorage();
    pProcess = pCPUContext->pCurrentProcess;
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
  else
  {
    pProcess = spMainProcess;
  }

  return pProcess;
}

S_KernelThread* GetCurrentThread(void)
{
  S_CPULocalData* pCPUContext;
  S_KernelThread* pThread;
  uint32_t        intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  pCPUContext = CPUGetLocalStorage();
  pThread = pCPUContext->pCurrentThread;

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return pThread;
}

void SetCurrentThreadToWaiting(S_KernelQueue* pWaitingList,
                               const bool     kIsInterruptible)
{
  S_KernelThread* pThread;
  uint32_t        intState;

  pThread = GetCurrentThread();

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->lock);

  if (kIsInterruptible == true)
  {
    pThread->currentState = THREAD_STATE_WAITING_INTERRUPTIBLE;
  }
  else
  {
    pThread->currentState = THREAD_STATE_WAITING_UNINTERRUPTIBLE;
  }

  if (pWaitingList != NULL)
  {
    KQueuePush(pThread->pThreadNode, pWaitingList);
  }

  SpinlockReleaseISR(&pThread->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void SetCurrentThreadToWaitingWithPriority(S_KernelQueue* pWaitingList,
                                           const uint64_t kPriority,
                                           const bool     kIsInterruptible)
{
  S_KernelThread* pThread;
  uint32_t        intState;

  pThread = GetCurrentThread();

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->lock);

  if (kIsInterruptible == true)
  {
    pThread->currentState = THREAD_STATE_WAITING_INTERRUPTIBLE;
  }
  else
  {
    pThread->currentState = THREAD_STATE_WAITING_UNINTERRUPTIBLE;
  }

  if (pWaitingList != NULL)
  {
    KQueuePushPrio(pThread->pThreadNode, pWaitingList, kPriority);
  }

  SpinlockReleaseISR(&pThread->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void KillCurrentThread(void)
{
  S_KernelThread* pThread;

  pThread = GetCurrentThread();

  _SchedulerThreadExit(pThread);
}

void SetThreadToReady(S_KernelThread* pThread)
{
  S_ScheduleContext* pContext;
  uint32_t           intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->lock);

  if (pThread->currentState != THREAD_STATE_READY &&
      pThread->currentState != THREAD_STATE_ZOMBIE &&
      pThread->currentState != THREAD_STATE_RUNNING)
  {
    pContext = _SelectNextContext(pThread);
    _SetThreadToReady(pContext, pThread);
  }

  SpinlockReleaseISR(&pThread->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void SetThreadSignaled(S_KernelThread* pThread)
{
  uint32_t           cpuId;
  S_ScheduleContext* pContext;
  uint32_t           intState;

  cpuId = CPUGetId();

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->lock);

  if (pThread->mappedCPU == cpuId)
  {
    /* We own the thread, so we can modify it */
    if (pThread->currentState != THREAD_STATE_READY &&
        pThread->currentState != THREAD_STATE_WAITING_UNINTERRUPTIBLE &&
        pThread->currentState != THREAD_STATE_ZOMBIE &&
        pThread->currentState != THREAD_STATE_RUNNING &&
        pThread->currentState != THREAD_STATE_JOINING &&
        pThread != GetCurrentThread())
    {
      /* Remove from current queue */
      if (pThread->pThreadNode->pQueuePtr != NULL)
      {
        KQueueRemove(pThread->pThreadNode->pQueuePtr, pThread->pThreadNode);
      }

      pThread->previousState = pThread->currentState;
      pThread->currentState  = THREAD_STATE_READY;

      pContext = ppSchedulerContext[cpuId];
      KQueuePush(pThread->pThreadNode, pContext->pReadyList[pThread->priority]);

      /* Update the priority */
      if (pContext->highestPriority > pThread->priority)
      {
        pContext->highestPriority = pThread->priority;
      }
    }
  }
  else
  {
    /* Send the request to the desired CPU */
    _RequestThreadSignaled(pThread);
  }

  SpinlockReleaseISR(&pThread->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void SetThreadPriority(S_KernelThread* pThread, const uint32_t kPriority)
{
  uint32_t           intState;
  uint32_t           cpuId;
  S_ScheduleContext* pContext;

  if (pThread == NULL || kPriority > KERNEL_LOWEST_PRIORITY)
  {
    return;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pThread->lock);

  cpuId = CPUGetId();
  if (pThread->currentState == THREAD_STATE_READY &&
      pThread->mappedCPU == cpuId &&
      pThread->pThreadNode->pQueuePtr != NULL)
  {
    pContext = ppSchedulerContext[cpuId];
    KQueueRemove(pThread->pThreadNode->pQueuePtr, pThread->pThreadNode);
    pThread->priority = kPriority;
    KQueuePush(pThread->pThreadNode, pContext->pReadyList[kPriority]);
    if (pContext->highestPriority > kPriority)
    {
      pContext->highestPriority = kPriority;
    }
  }
  else
  {
    pThread->priority = kPriority;
  }

  SpinlockReleaseISR(&pThread->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

bool SchedulerIsInitialized(void)
{
  return sIsInit;
}

E_Return CreateThread(S_KernelThread**      ppThread,
                      const bool            kIsKernel,
                      const uint8_t         kPriority,
                      const char            kName[THREAD_NAME_MAX_LENGTH],
                      const size_t          kStackSize,
                      const S_CPUMask       kMappedCPUs,
                      const T_ThreadRoutine kRoutine,
                      void*                 args,
                      S_KernelProcess*      pProcess)
{
  S_KernelThread*    pThread;
  S_KernelQueueNode* pNode;
  S_KernelProcess*   pCurrentProcess;
  S_ScheduleContext* pContext;
  E_Return           error;
  size_t             alignedStackSize;
  bool               validCPUSet;
  uint32_t           intState;

  validCPUSet = CPUValidateCPUMask(&kMappedCPUs);

  /* Perform checks */
  if (validCPUSet == true &&
      ppThread != NULL &&
      kPriority <= KERNEL_LOWEST_PRIORITY &&
      kName != NULL &&
      kStackSize != 0 &&
      kStackSize <= (SIZE_MAX - PAGE_SIZE_MASK) &&
      kRoutine != NULL)
  {
    alignedStackSize = ALIGN_UP(kStackSize, KERNEL_PAGE_SIZE);

    if (pProcess == NULL)
    {
      pCurrentProcess = GetCurrentProcess();
    }
    else
    {
      pCurrentProcess = pProcess;
    }

    /* Create the thread */
    pThread = KMallocUser(sizeof(S_KernelThread), pCurrentProcess->pHeap);
    if (pThread != NULL)
    {
      memset(pThread, 0, sizeof(S_KernelThread));
      pThread->pThreadNode = KQueueCreateNode(pThread, pCurrentProcess->pHeap);
      if (pThread->pThreadNode != NULL)
      {
        if (kIsKernel == true)
        {
          pThread->kernelStackSize = alignedStackSize;
        }
        else
        {
          pThread->kernelStackSize = CPUGetStackSize();
        }
        pThread->kernelStackEnd  = MemoryMapStack(pThread->kernelStackSize,
                                                  true,
                                                  pCurrentProcess);
        if (pThread->kernelStackEnd != (uintptr_t)NULL)
        {
          if (kIsKernel != true)
          {
            pThread->type      = THREAD_TYPE_USER;
            pThread->stackSize = alignedStackSize;
            pThread->stackEnd  = MemoryMapStack(alignedStackSize,
                                                false,
                                                pCurrentProcess);
          }
          else
          {
            pThread->type        = THREAD_TYPE_KERNEL;
          }

          if (pThread->type == THREAD_TYPE_KERNEL ||
              pThread->stackEnd != (uintptr_t)NULL)
          {
            pThread->tid             = AtomicIncrement32(&sLastTID);
            pThread->pArgs           = args;
            pThread->pEntryPoint     = _SchedulerThreadEntry;
            pThread->pRoutine        = kRoutine;
            pThread->priority        = kPriority;
            pThread->currentState    = THREAD_STATE_SLEEPING;
            pThread->previousState   = THREAD_STATE_SLEEPING;
            pThread->mappedCPU       = 0xFFFFFFFF;
            pThread->pProcess        = pCurrentProcess;
            pThread->isScheduled     = false;
            pThread->preemptionCount = 0;
            pThread->needReschedule  = false;
            pThread->pJoiningThread  = NULL;
            pThread->startTime       = 0;

            error = CPUCreateTLS(pThread);
            if (error == NO_ERROR)
            {
              /* Create the VCPU after initializing the attributes */
              pThread->pVCpu = CPUCreateVirtualCPU(pThread);
              if (pThread->pVCpu != NULL)
              {
                CPU_MASK_RESET(pThread->affinity);
                CPU_MASK_COPY(pThread->affinity, kMappedCPUs);

                memcpy(pThread->pName, kName, THREAD_NAME_MAX_LENGTH);
                pThread->pName[THREAD_NAME_MAX_LENGTH - 1] = 0;

                SPINLOCK_INIT(pThread->lock);

                /* Link to main process */
                pNode = KQueueCreateNode(pThread, pCurrentProcess->pHeap);
                if (pNode != NULL)
                {
                  error = CoreProcessFSCreateThreadEntry(pThread);
                  if (error == NO_ERROR)
                  {
                    /* Init signals before publishing the thread */
                    SignalInitialize(pThread, GetCurrentThread());

                    KERNEL_ENTER_CRITICAL_LOCAL(intState);
                    SpinlockAcquireISR(&sThreadsTableLock);
                    error = UHashtableSet(spThreadsTable, pThread->tid, pThread);
                    SCHED_ASSERT(error == NO_ERROR,
                                 "Failed to add thread to threads table.",
                                 error,
                                 false);
                    SpinlockReleaseISR(&sThreadsTableLock);
                    KERNEL_EXIT_CRITICAL_LOCAL(intState);

                    SpinlockAcquire(&pCurrentProcess->lock);
                    if (pCurrentProcess->pMainThread == NULL)
                    {
                      pCurrentProcess->pMainThread = pThread;
                    }
                    KQueuePush(pNode, pCurrentProcess->pThreads);
                    SpinlockRelease(&pCurrentProcess->lock);

                    AtomicIncrement32(&sCurrentThreadsCount);

                    /* Set return values */
                    *ppThread = pThread;

                    /* Put the thread in the scheduler context */
                    pContext = _SelectNextContext(pThread);
                    _SetThreadToReady(pContext, pThread);
                  }
                  else
                  {
                    KQueueDestroyNode(&pNode);
                    CPUDestroyVirtualCPU(pThread);
                    CPUDestroyTLS(pThread);
                    if (pThread->type == THREAD_TYPE_USER)
                    {
                      MemoryUnmapStack(pThread->stackEnd,
                                       pThread->stackSize,
                                       false,
                                       pCurrentProcess);
                    }
                    MemoryUnmapStack(pThread->kernelStackEnd,
                                     pThread->kernelStackSize,
                                     true,
                                     pCurrentProcess);
                    KQueueDestroyNode(&pThread->pThreadNode);
                    KFreeUser(pThread, pCurrentProcess->pHeap);
                  }
                }
                else
                {
                  CPUDestroyVirtualCPU(pThread);
                  CPUDestroyTLS(pThread);
                  if (pThread->type == THREAD_TYPE_USER)
                  {
                    MemoryUnmapStack(pThread->stackEnd,
                                     pThread->stackSize,
                                     false,
                                     pCurrentProcess);
                  }
                  MemoryUnmapStack(pThread->kernelStackEnd,
                                   pThread->kernelStackSize,
                                   true,
                                   pCurrentProcess);
                  KQueueDestroyNode(&pThread->pThreadNode);
                  KFreeUser(pThread, pCurrentProcess->pHeap);
                  error = ERR_NO_MEMORY;
                }
              }
              else
              {
                CPUDestroyTLS(pThread);
                if (pThread->type == THREAD_TYPE_USER)
                {
                  MemoryUnmapStack(pThread->stackEnd,
                                   pThread->stackSize,
                                   false,
                                   pCurrentProcess);
                }
                MemoryUnmapStack(pThread->kernelStackEnd,
                                 pThread->kernelStackSize,
                                 true,
                                 pCurrentProcess);
                KQueueDestroyNode(&pThread->pThreadNode);
                KFreeUser(pThread, pCurrentProcess->pHeap);
                error = ERR_NO_MEMORY;
              }
            }
            else
            {
              if (pThread->type == THREAD_TYPE_USER)
              {
                MemoryUnmapStack(pThread->stackEnd,
                                 pThread->stackSize,
                                 false,
                                 pCurrentProcess);
              }
              MemoryUnmapStack(pThread->kernelStackEnd,
                               pThread->kernelStackSize,
                               true,
                               pCurrentProcess);
              KQueueDestroyNode(&pThread->pThreadNode);
              KFreeUser(pThread, pCurrentProcess->pHeap);
            }
          }
          else
          {
            MemoryUnmapStack(pThread->kernelStackEnd,
                             pThread->kernelStackSize,
                             true,
                             pCurrentProcess);
            KQueueDestroyNode(&pThread->pThreadNode);
            KFreeUser(pThread, pCurrentProcess->pHeap);
            error = ERR_NO_MEMORY;
          }
        }
        else
        {
          KQueueDestroyNode(&pThread->pThreadNode);
          KFreeUser(pThread, pCurrentProcess->pHeap);
          error = ERR_NO_MEMORY;
        }
      }
      else
      {
        KFreeUser(pThread, pCurrentProcess->pHeap);
        error = ERR_NO_MEMORY;
      }
    }
    else
    {
      error = ERR_NO_MEMORY;
    }
  }
  else
  {
    error = ERR_INVALID_PARAMETER;
  }

  return error;
}

E_Return JoinThread(S_KernelThread* pThread,
                    void**          ppReturnValue)
{
  S_KernelThread* pCurrentThread;
  E_Return        error;
  uint32_t        intState;

  if (pThread == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  pCurrentThread = GetCurrentThread();

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  /* Ensure we are allowed to join the thread */
  if (pThread != pCurrentThread &&
      pThread != pThread->pProcess->pMainThread)
  {
    SpinlockAcquireISR(&pThread->lock);
    /* Check if a thread is already trying to join */
    if (pThread->pJoiningThread == NULL)
    {
      /* Check if the thread is not a zombie, block */
      while (pThread->currentState != THREAD_STATE_ZOMBIE)
      {
        _SetThreadToJoining(pCurrentThread);

        pThread->pJoiningThread = pCurrentThread;

        SpinlockReleaseISR(&pThread->lock);

        CPUSaveContextAndSchedule(pCurrentThread->pVCpu);

        SpinlockAcquireISR(&pThread->lock);
      }

      SpinlockReleaseISR(&pThread->lock);

      /* Ensure the thread is completely done */
      while (pThread->isScheduled == true) {}

      /* Setup the return information */
      if (ppReturnValue != NULL)
      {
        *ppReturnValue = pThread->returnValue;
      }

      /* Clean the thread */
      _CleanThread(pThread);
      AtomicDecrement32(&sCurrentThreadsCount);

      error = NO_ERROR;
    }
    else
    {
      SpinlockReleaseISR(&pThread->lock);
      error = ERR_UNAUTHORIZED_ACTION;
    }

  }
  else
  {
    error = ERR_UNAUTHORIZED_ACTION;
  }

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

E_Return SleepNs(const uint64_t kTimeNs, uint64_t* pRemainingTimeNS)
{
  E_Return           error;
  uint64_t           currentTime;
  uint64_t           wakeupTime;
  uint32_t           intState;
  S_KernelThread*    pThread;
  S_ScheduleContext* pNewContext;
  uint32_t           cpuId;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  /* Calculate the wakeup time and check for rollback */
  currentTime = TimeGetUptime();
  wakeupTime  = currentTime + kTimeNs;
  if (wakeupTime >= currentTime)
  {
    pThread = GetCurrentThread();

    /* Enqueue on the current CPU's sleeping list while transitioning off CPU */
    cpuId = CPUGetId();
    pNewContext = ppSchedulerContext[cpuId];

    /* Update the thread status */
    pThread->wakeupTime = wakeupTime;
    _SetThreadToSleeping(pNewContext, pThread);

    /* Schedule the thread*/
    CPUSaveContextAndSchedule(pThread->pVCpu);

    currentTime = TimeGetUptime();

    if (currentTime < wakeupTime)
    {
      if (pRemainingTimeNS != NULL)
      {
        *pRemainingTimeNS = wakeupTime - currentTime;
      }
      error = ERR_INTERRUPTED;
    }
    else
    {
      if (pRemainingTimeNS != NULL)
      {
        *pRemainingTimeNS = 0;
      }
      error = NO_ERROR;
    }
  }
  else
  {
    if (pRemainingTimeNS != NULL)
    {
      *pRemainingTimeNS = kTimeNs;
    }
    error = ERR_INVALID_PARAMETER;
  }

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

const S_ScheduleContextStatistics* SchedulerGetStatistics(const uint32_t kCPU)
{
  S_ScheduleContextStatistics* pData;

  if (kCPU >= CPUGetCount())
  {
    pData = NULL;
  }
  else
  {
    pData = &ppSchedulerContext[kCPU]->stats;
  }

  return pData;
}

const char* SchedulerGetThreadStateString(const E_ThreadState kState)
{
  const char* pStateStr;

  switch (kState)
  {
    case THREAD_STATE_READY:
      pStateStr = "READY";
      break;
    case THREAD_STATE_RUNNING:
      pStateStr = "RUNNING";
      break;
    case THREAD_STATE_SLEEPING:
      pStateStr = "SLEEPING";
      break;
    case THREAD_STATE_WAITING_INTERRUPTIBLE:
      pStateStr = "WAITING_I";
      break;
    case THREAD_STATE_WAITING_UNINTERRUPTIBLE:
      pStateStr = "WAITING_U";
      break;
    case THREAD_STATE_ZOMBIE:
      pStateStr = "ZOMBIE";
      break;
    case THREAD_STATE_JOINING:
      pStateStr = "JOINING";
      break;
    default:
      pStateStr = "UNKNOWN";
      break;
  }

  return pStateStr;
}

E_Return CreateInitProcess(S_KernelProcess** ppProcess)
{
  S_KernelProcess*   pProcess;
  S_KernelQueueNode* pNode;
  E_Return           retCode;

  /* Allocate the process structure */
  pProcess = KMalloc(sizeof(S_KernelProcess));
  if (pProcess != NULL)
  {
    memset(pProcess, 0, sizeof(S_KernelProcess));
    pProcess->pid         = AtomicIncrement32(&sLastPID);
    pProcess->pParent     = GetCurrentProcess();
    pProcess->pMainThread = NULL;
    memcpy(pProcess->pName, INIT_PROCESS_NAME, PROCESS_NAME_MAX_LENGTH);
    SPINLOCK_INIT(pProcess->lock);

    /* Initialize the heap */
    retCode = MemoryCreateProcessDataAndHeap(pProcess);
    if (retCode == NO_ERROR)
    {
      retCode = CoreProcessFSCreateEntry(pProcess);
      if (retCode == NO_ERROR)
      {
        retCode = CreateProcessFDTable(pProcess);
        if (retCode == NO_ERROR)
        {
          pProcess->pThreads  = KQueueCreate(pProcess->pHeap);
          if (pProcess->pThreads != NULL)
          {
            pProcess->pChildren = KQueueCreate(pProcess->pHeap);
            if (pProcess->pChildren != NULL)
            {
              pNode = KQueueCreateNode(pProcess, pProcess->pHeap);
              if (pNode != NULL)
              {
                /* Add to parent's children */
                if (pProcess->pParent != NULL)
                {
                  SpinlockAcquire(&pProcess->pParent->lock);
                  KQueuePush(pNode, pProcess->pParent->pChildren);
                  SpinlockRelease(&pProcess->pParent->lock);
                }

                memset(pProcess->signalHandlers,
                       0,
                       sizeof(pProcess->signalHandlers));
                SPINLOCK_INIT(pProcess->signalLock);

                *ppProcess = pProcess;
              }
              else
              {
                KQueueDestroy(&pProcess->pChildren);
                KQueueDestroy(&pProcess->pThreads);
                retCode = ERR_NO_MEMORY;
              }
            }
            else
            {
              KQueueDestroy(&pProcess->pThreads);
              retCode = ERR_NO_MEMORY;
            }
          }
          else
          {
            retCode = ERR_NO_MEMORY;
          }

          if (retCode != NO_ERROR)
          {
            DestroyProcessFDTable(pProcess);
            CoreProcessFSDeleteEntry(pProcess);
            MemoryDestroyProcessData(pProcess);
            KFree(pProcess);
          }
        }
        else
        {
          CoreProcessFSDeleteEntry(pProcess);
          MemoryDestroyProcessData(pProcess);
          KFree(pProcess);
        }
      }
      else
      {
        MemoryDestroyProcessData(pProcess);
        KFree(pProcess);
      }
    }
    else
    {
      KFree(pProcess);
    }
  }
  else
  {
    retCode = ERR_NO_MEMORY;
  }

  return retCode;
}

void SchedulerRestoreThread(S_KernelThread* pThread)
{
  /* Manage pending signals */
  SignalManage(pThread, false);

  /* Restore the CPU context */
  CPURestoreContext(pThread);
}

S_KernelThread* GetThreadById(const int32_t kThreadId)
{
  S_KernelThread* pThread;
  E_Return        error;
  uint32_t        intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sThreadsTableLock);
  error = UHashtableGet(spThreadsTable, kThreadId, (void**)&pThread);
  SpinlockReleaseISR(&sThreadsTableLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (error != NO_ERROR)
  {
    pThread = NULL;
  }

  return pThread;
}

bool IsThreadValid(const S_KernelThread* kpThread)
{
  S_KernelThread* pThread;
  E_Return        error;
  bool            valid;
  uint32_t        intState;

  if (kpThread != NULL &&
      MemoryIsMappedWithFlags(kpThread,
                              sizeof(S_KernelThread),
                              MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL) == true)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sThreadsTableLock);
    error = UHashtableGet(spThreadsTable, kpThread->tid, (void**)&pThread);
    SpinlockReleaseISR(&sThreadsTableLock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);

    if (error != NO_ERROR || pThread != kpThread)
    {
      valid = false;
    }
    else
    {
      valid = true;
    }
  }
  else
  {
    valid = false;
  }

  return valid;
}

bool IsThreadJoinable(const S_KernelThread* kpThread)
{
  bool             joinable;
  S_KernelProcess* pProcess;


  pProcess = GetCurrentProcess();

  if (IsThreadValid(kpThread) == true &&
      kpThread->pJoiningThread == NULL &&
      kpThread != GetCurrentThread() &&
      kpThread != pProcess->pMainThread &&
      kpThread->pProcess == pProcess)
  {
    joinable = true;
  }
  else
  {
    joinable = false;
  }

  return joinable;
}

/*******************************************************************************
 * SYSCALL HANDLERS
 ******************************************************************************/
void* SyscallSleepNs(void* pParam0,
                     void* pParam1,
                     void* pParam2,
                     void* pParam3,
                     void* pParam4)
{
  void*     retCode;
  E_Return  retVal;
  uint64_t  kTimeNs;
  uint64_t* pRemainingTimeNS;
  uint64_t  remainingNs;

  (void)pParam2;
  (void)pParam3;
  (void)pParam4;

  kTimeNs          = (uint64_t)(uintptr_t)pParam0;
  pRemainingTimeNS = (uint64_t*)pParam1;

  if (pRemainingTimeNS != NULL &&
      MemoryIsMappedWithFlags(pRemainingTimeNS,
                              sizeof(uint64_t),
                              MEMMGR_MAP_USER | MEMMGR_MAP_RW) == false)
  {
    return (void*)-EFAULT;
  }

  remainingNs = 0;
  retVal = SleepNs(kTimeNs, &remainingNs);

  if (pRemainingTimeNS != NULL)
  {
    if (MemoryIsMappedWithFlags(pRemainingTimeNS,
                                sizeof(uint64_t),
                                MEMMGR_MAP_USER | MEMMGR_MAP_RW) == false)
    {
      return (void*)-EFAULT;
    }
    *pRemainingTimeNS = remainingNs;
  }

  if (retVal == NO_ERROR)
  {
    retCode = (void*)0;
  }
  else if (retVal == ERR_INTERRUPTED)
  {
    retCode = (void*)-EINTR;
  }
  else
  {
    retCode = (void*)-EINVAL;
  }
  return (void*)retCode;
}

void* SyscallThreadCreate(void* pParam0,
                          void* pParam1,
                          void* pParam2,
                          void* pParam3,
                          void* pParam4)
{
  S_KernelThread** ppThread;
  S_KernelThread*  pCreatedThread;
  S_ThreadAttr*    pAttr;
  S_ThreadAttr     localAttr;
  E_Return         error;
  T_ThreadRoutine  routine;
  void*            args;
  void*            retCode;

  (void)pParam4;

  ppThread = (S_KernelThread**)pParam0;
  pAttr   = (S_ThreadAttr*)pParam1;
  routine = (T_ThreadRoutine)pParam2;
  args    = (void*)pParam3;

  if (MemoryIsMappedWithFlags(pAttr,
                              sizeof(S_ThreadAttr),
                              MEMMGR_MAP_USER | MEMMGR_MAP_RW) == true &&
      MemoryIsMappedWithFlags(ppThread,
                              sizeof(S_KernelThread*),
                              MEMMGR_MAP_USER | MEMMGR_MAP_RW) == true &&
      MemoryIsMappedWithFlags(routine,
                              sizeof(uint8_t),
                              MEMMGR_MAP_USER | MEMMGR_MAP_EXEC) == true)
  {
    /* Copy user attributes into kernel memory to prevent races */
    memcpy(&localAttr, pAttr, sizeof(S_ThreadAttr));

    error = CreateThread(&pCreatedThread,
                         false,
                         localAttr.priority,
                         localAttr.name,
                         localAttr.stackSize,
                         localAttr.mappedCPUs,
                         routine,
                         args,
                         NULL);

    if (error == NO_ERROR)
    {
      *ppThread = pCreatedThread;
      retCode = (void*)0;
    }
    else if (error == ERR_NO_MEMORY)
    {
      retCode = (void*)-ENOMEM;
    }
    else if (error == ERR_INVALID_PARAMETER)
    {
      retCode = (void*)-EINVAL;
    }
    else
    {
      retCode = (void*)-EFAULT;
    }
  }
  else
  {
    retCode = (void*)-EINVAL;
  }

  return retCode;
}

void* SyscallThreadJoin(void* pParam0,
                        void* pParam1,
                        void* pParam2,
                        void* pParam3,
                        void* pParam4)
{
  S_KernelThread* pThread;
  void**          returnValue;
  void*           threadRetVal;
  void*           retCode;
  E_Return        error;

  (void)pParam2;
  (void)pParam3;
  (void)pParam4;

  pThread = (S_KernelThread*)pParam0;
  returnValue = (void**)pParam1;

  if (IsThreadJoinable(pThread) == true &&
      (returnValue == NULL ||
       MemoryIsMappedWithFlags(returnValue,
                               sizeof(void*),
                               MEMMGR_MAP_RW | MEMMGR_MAP_USER) == true))
  {
    threadRetVal = NULL;
    error = JoinThread(pThread, &threadRetVal);
    if (error == NO_ERROR)
    {
      if (returnValue != NULL)
      {
        if (MemoryIsMappedWithFlags(returnValue,
                                    sizeof(void*),
                                    MEMMGR_MAP_RW | MEMMGR_MAP_USER) == false)
        {
          return (void*)-EFAULT;
        }
        *returnValue = threadRetVal;
      }
      retCode = (void*)0;
    }
    else if (error == ERR_UNAUTHORIZED_ACTION)
    {
      retCode = (void*)-EPERM;
    }
    else
    {
      retCode = (void*)-EINVAL;
    }
  }
  else
  {
    retCode = (void*)-EINVAL;
  }

  return retCode;
}

void* SyscallThreadExit(void* pParam0,
                        void* pParam1,
                        void* pParam2,
                        void* pParam3,
                        void* pParam4)
{
  S_KernelThread* pThread;

  (void)pParam1;
  (void)pParam2;
  (void)pParam3;
  (void)pParam4;

  pThread = GetCurrentThread();
  pThread->returnValue = pParam0;
  _SchedulerThreadExit(pThread);

  return NULL;
}

void* SyscallThreadGetSelf(void* pParam0,
                           void* pParam1,
                           void* pParam2,
                           void* pParam3,
                           void* pParam4)
{
  void** ppThread;
  void*  retCode;

  (void)pParam1;
  (void)pParam2;
  (void)pParam3;
  (void)pParam4;

  ppThread = (void**)pParam0;

  if (MemoryIsMappedWithFlags(ppThread,
                              sizeof(S_KernelThread*),
                              MEMMGR_MAP_RW | MEMMGR_MAP_USER) == true)
  {
    *ppThread = GetCurrentThread();
    retCode = (void*)0;
  }
  else
  {
    retCode = (void*)-EINVAL;
  }

  return retCode;
}

/************************************ EOF *************************************/