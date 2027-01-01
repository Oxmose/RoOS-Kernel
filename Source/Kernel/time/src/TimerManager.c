/*******************************************************************************
 * @file TimerManager.c
 *
 * @see TimerManager.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 17/05/2023
 *
 * @version 1.0
 *
 * @brief Kernel's time management methods.
 *
 * @details Kernel's time management method. Allow to define timers and keep
 * track on the system's time.
 *
 * @warning All the interrupt managers and timer sources drivers must be
 * initialized before using any of these functions.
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
#include <Critical.h>
#include <KernelHeap.h>
#include <KernelQueue.h>
#include <KernelError.h>
#include <KernelWorker.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <TimerManager.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "TIME MGT"

/** @brief Defines the year of the Epoch */
#define TIMESTAMP_START_YEAR 1970ULL
/** @brief Defines the number of seconds in a leap year */
#define SEC_PER_LEAP_YEAR 31622400ULL
/** @brief Defines the number of seconds in a year */
#define SEC_PER_YEAR 31536000ULL
/** @brief Defines the number of seconds in a day */
#define SEC_PER_DAY 86400ULL
/** @brief Defines the number of seconds in an hour */
#define SEC_PER_HOUR 3600ULL
/** @brief Defines the number of seconds in a minute */
#define SEC_PER_MINUTES 60ULL
/** @brief Tells if the year X is a leap year. */
#define IS_LEAP_YEAR(X) ((((X) % 4 == 0) && ((X) % 100 != 0)) || \
                         ((X) % 400 == 0))

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief A node in the periodic task table. */
typedef struct S_TimerPeriodicNode
{
  /** @brief Pointer to the task structure. */
  S_TimerPeriodicTask* pInfo;
  /** @brief Next release time of the task in nanoseconds. */
  uint64_t nextReleaseTime;
  /** @brief CPU ID where the task is running. */
  uint32_t cpuId;
  /** @brief Reference count tracking active table membership and queued jobs. */
  uint32_t refCount;
  /** @brief True while the periodic task has not been removed. */
  bool isActive;
  /** @brief True while a worker instance is queued or running. */
  bool isQueued;

  /** @brief Pointer to the next node in the periodic task table. */
  struct S_TimerPeriodicNode* pNext;
} S_TimerPeriodicNode;


/** @brief A node in the timeout task table. */
typedef struct S_TimerTimeoutNode
{
  /** @brief Pointer to the task function. */
  T_TimerTimeoutTask pTask;
  /** @brief Pointer to the argument for the task function. */
  void* pArg;
  /** @brief Next release time of the task in nanoseconds. */
  uint64_t nextReleaseTime;
  /** @brief CPU ID where the task is running. */
  uint32_t cpuId;
  /** @brief Keepps track of the number of references */
  uint32_t refCount;
  /** @brief Tells if the node is linked in the timeout task table. */
  bool isLinked;

  /** @brief Pointer to the next node in the timeout task table. */
  struct S_TimerTimeoutNode* pNext;
  /** @brief Pointer to the previous node in the timeout task table. */
  struct S_TimerTimeoutNode* pPrev;
} S_TimerTimeoutNode;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the Time manager to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the Time manager to ensure correctness of
 * execution. Due to the critical nature of the Time manager, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define TIME_ASSERT(COND, MSG, ERROR) {                   \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief The kernel's main timer interrupt handler.
 *
 * @details The kernel's main timer interrupt handler. This must be connected to
 * the main timer of the system.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _MainTimerHandler(void);

/**
 * @brief The kernel's RTC timer interrupt handler.
 *
 * @details The kernel's RTC timer interrupt handler. This must be connected to
 * the RTC timer of the system.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _RTCTimerHandler(void);

/**
 * @brief Adds an auxiliary timer to the list.
 *
 * @details Adds an auxiliary timer to the list. The AUX timer list might be
 * initialized if not already and the timer is added to the list.
 *
 * @param[in] kpTimer The timer driver to add.
 *
 * @return Returns NO_ERROR on success, or an error code on failure.
 */
static E_Return _AddAuxTimer(const S_KernelTimer* kpTimer);

/**
 * @brief Worker callback to free a retired timeout node outside ISR context.
 *
 * @param[in] pArg Pointer to the S_TimerTimeoutNode to free.
 */
static void _FreeTimeoutNodeWorker(void* pArg);

/**
 * @brief Worker trampoline for periodic tasks that safely checks cancellation.
 *
 * @param[in] pArg Pointer to the S_TimerPeriodicNode.
 */
static void _PeriodicTaskWorker(void* pArg);

/**
 * @brief Converts timer ticks to nanoseconds without 64-bit multiplication
 * overflow.
 *
 * @param[in] kTicks Number of timer ticks.
 * @param[in] kFreq Timer frequency in Hz (must be > 0).
 *
 * @return Elapsed nanoseconds.
 */
static inline uint64_t _TicksToNs(const uint64_t kTicks, const uint64_t kFreq);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Stores the number of CPUs in the system */
static uint32_t sCpuCount;

/**
 * @brief The kernel's main timer interrupt source.
 *
 *  @details The kernel's main timer interrupt source. If it's function pointers
 * are NULL, the driver is not initialized.
 */
static S_KernelTimer sSysMainTimer =
{
  .pGetFrequency  = NULL,
  .pGetTimeNs     = NULL,
  .pSetTimeNs     = NULL,
  .pGetDate       = NULL,
  .pGetDaytime    = NULL,
  .pEnable        = NULL,
  .pDisable       = NULL,
  .pSetHandler    = NULL,
  .pRemoveHandler = NULL
};

/**
 * @brief The kernel's RTC timer interrupt source.
 *
 *  @details The kernel's RTC timer interrupt source. If it's function pointers
 * are NULL, the driver is not initialized.
 */
static S_KernelTimer sSysRtcTimer =
{
  .pGetFrequency  = NULL,
  .pGetTimeNs     = NULL,
  .pSetTimeNs     = NULL,
  .pGetDate       = NULL,
  .pGetDaytime    = NULL,
  .pEnable        = NULL,
  .pDisable       = NULL,
  .pSetHandler    = NULL,
  .pRemoveHandler = NULL,
};

/**
 * @brief The kernel's lifetime timer.
 *
 *  @details The kernel's lifetime timer. If it's function pointers
 * are NULL, the driver is not initialized.
 */
static S_KernelTimer sSysLifetimeTimer =
{
  .pGetFrequency  = NULL,
  .pGetTimeNs     = NULL,
  .pSetTimeNs     = NULL,
  .pGetDate       = NULL,
  .pGetDaytime    = NULL,
  .pEnable        = NULL,
  .pDisable       = NULL,
  .pSetHandler    = NULL,
  .pRemoveHandler = NULL,
};

/**
 * @brief Stores the number of main kernel's timer tick since the
 * initialization of the time manager.
 */
static volatile uint64_t* spSysTickCount;

/** @brief Auxiliary timers list */
static S_KernelQueue* spAuxTimersQueue = NULL;

/** @brief Active wait counter per CPU. */
static volatile uint64_t* spActiveWait;

/** @brief The table of periodic tasks */
static S_TimerPeriodicNode** spPeriodicTaskTable = NULL;

/** @brief The lock for the periodic task table */
static T_Spinlock* spPeriodicTaskTableLock;

/** @brief The table of timeout tasks */
static S_TimerTimeoutNode** spTimeoutTaskTable = NULL;

/** @brief The lock for the timeout task table */
static T_Spinlock* spTimeoutTaskTableLock;

/** @brief The next timeout task release time per CPU */
static volatile uint64_t* sNextTimeoutTaskReleaseTime;

/** @brief Lock protecting the auxiliary timers list */
static T_Spinlock sAuxTimersLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static bool _MainTimerHandler(void)
{
  uint32_t             cpuId;
  uint64_t             currentTimeNs;
  uint64_t             freq;
  S_TimerPeriodicTask* pTask;
  S_TimerPeriodicNode* pNode;
  S_TimerTimeoutNode*  pTimeoutNode;
  bool                 freeTimeoutNode;

  cpuId = CPUGetId();

  /* Add a tick count */
  ++spSysTickCount[cpuId];

  /* Execute periodic tasks */
  currentTimeNs = TimeGetUptime();
  SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
  pNode = spPeriodicTaskTable[cpuId];
  while (pNode != NULL)
  {
    if (pNode->isActive == true && currentTimeNs >= pNode->nextReleaseTime)
    {
      pTask = pNode->pInfo;
      /* Update the next execution time */
      pNode->nextReleaseTime += pTask->periodNs;
      if (pNode->nextReleaseTime <= currentTimeNs)
      {
        pNode->nextReleaseTime = currentTimeNs + pTask->periodNs;
      }

      /* Coalesce overlapping ticks and hold a reference while queued */
      if (pNode->isQueued == false)
      {
        pNode->isQueued = true;
        ++pNode->refCount;
        KWorkerSubmitTask(_PeriodicTaskWorker, pNode, NULL);
      }
    }
    pNode = pNode->pNext;
  }
  SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);

  /* Update the next timeout task release time */
  SpinlockAcquireISR(&spTimeoutTaskTableLock[cpuId]);
  if (sNextTimeoutTaskReleaseTime[cpuId] <= currentTimeNs)
  {
    while (spTimeoutTaskTable[cpuId] != NULL &&
           spTimeoutTaskTable[cpuId]->nextReleaseTime <= currentTimeNs)
    {
      pTimeoutNode = spTimeoutTaskTable[cpuId];

      /* Unlink the node */
      spTimeoutTaskTable[cpuId] = pTimeoutNode->pNext;
      if (spTimeoutTaskTable[cpuId] != NULL)
      {
        spTimeoutTaskTable[cpuId]->pPrev = NULL;
      }

      pTimeoutNode->isLinked = false;
      pTimeoutNode->pNext = NULL;
      pTimeoutNode->pPrev = NULL;

      SpinlockReleaseISR(&spTimeoutTaskTableLock[cpuId]);

      /* Call the task */
      pTimeoutNode->pTask(pTimeoutNode->pArg);

      SpinlockAcquireISR(&spTimeoutTaskTableLock[cpuId]);
      --pTimeoutNode->refCount;
      freeTimeoutNode = (pTimeoutNode->refCount == 0U);
      if (freeTimeoutNode == true)
      {
        SpinlockReleaseISR(&spTimeoutTaskTableLock[cpuId]);
        KWorkerSubmitTask(_FreeTimeoutNodeWorker, pTimeoutNode, NULL);
        SpinlockAcquireISR(&spTimeoutTaskTableLock[cpuId]);
      }
    }

    if (spTimeoutTaskTable[cpuId] != NULL)
    {
      sNextTimeoutTaskReleaseTime[cpuId] =
        spTimeoutTaskTable[cpuId]->nextReleaseTime;
    }
    else
    {
      sNextTimeoutTaskReleaseTime[cpuId] = INFINITE_TIME_VALUE;
    }
  }
  SpinlockReleaseISR(&spTimeoutTaskTableLock[cpuId]);

  /* Call the main timer's tick manager */
  if (sSysMainTimer.pTickManager != NULL)
  {
    sSysMainTimer.pTickManager(sSysMainTimer.pDriverCtrl);
  }

  /* Use coarse active wait if not lifetime timer is present */
  if (spActiveWait[cpuId] != 0 && sSysMainTimer.pGetFrequency != NULL)
  {
    freq = sSysMainTimer.pGetFrequency(sSysMainTimer.pDriverCtrl);
    if (freq != 0ULL)
    {
      /* Use ticks */
      if (spActiveWait[cpuId] <= _TicksToNs(spSysTickCount[cpuId], freq))
      {
        spActiveWait[cpuId] = 0;
      }
    }
  }

  return true;
}

static bool _RTCTimerHandler(void)
{
  if (sSysRtcTimer.pTickManager != NULL)
  {
    sSysRtcTimer.pTickManager(sSysRtcTimer.pDriverCtrl);
  }

  return false;
}

static void _FreeTimeoutNodeWorker(void* pArg)
{
  if (pArg != NULL)
  {
    KFree(pArg);
  }
}

static E_Return _AddAuxTimer(const S_KernelTimer* kpTimer)
{
  S_KernelQueueNode* pNewNode;
  S_KernelTimer*     pTimerCopy;
  uint32_t           intState;

  pTimerCopy = KMalloc(sizeof(S_KernelTimer));
  if (pTimerCopy == NULL)
  {
    return ERR_NO_MEMORY;
  }
  *pTimerCopy = *kpTimer;

  pNewNode = KQueueCreateNode((void*)pTimerCopy, NULL);
  if (pNewNode == NULL)
  {
    KFree(pTimerCopy);
    return ERR_NO_MEMORY;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sAuxTimersLock);

  /* Create queue is it does not exist */
  if (spAuxTimersQueue == NULL)
  {
    spAuxTimersQueue = KQueueCreate(NULL);
    if (spAuxTimersQueue == NULL)
    {
      SpinlockReleaseISR(&sAuxTimersLock);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
      KFree(pNewNode);
      KFree(pTimerCopy);
      return ERR_NO_MEMORY;
    }
  }

  /* Add the timer to the queue */
  KQueuePush(pNewNode, spAuxTimersQueue);

  SpinlockReleaseISR(&sAuxTimersLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return NO_ERROR;
}

static void _PeriodicTaskWorker(void* pArg)
{
  S_TimerPeriodicNode* pNode;
  T_TimerPeriodicTask  taskFn;
  void*                taskArg;
  uint32_t             cpuId;
  uint32_t             intState;
  bool                 shouldRun;
  bool                 shouldFree;

  pNode = (S_TimerPeriodicNode*)pArg;
  if (pNode == NULL)
  {
    return;
  }

  cpuId     = pNode->cpuId;
  taskFn    = NULL;
  taskArg   = NULL;
  shouldRun = false;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
  if (pNode->isActive == true && pNode->pInfo != NULL)
  {
    taskFn    = pNode->pInfo->pTask;
    taskArg   = pNode->pInfo->pArg;
    shouldRun = (taskFn != NULL);
  }
  SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (shouldRun == true)
  {
    taskFn(taskArg);
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
  pNode->isQueued = false;
  --pNode->refCount;
  shouldFree = (pNode->refCount == 0U);
  SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (shouldFree == true)
  {
    KFree(pNode);
  }
}

static inline uint64_t _TicksToNs(const uint64_t kTicks, const uint64_t kFreq)
{
  return ((kTicks / kFreq) * 1000000000ULL) +
         (((kTicks % kFreq) * 1000000000ULL) / kFreq);
}

void TimeManagerInit(void)
{
  uint32_t i;

  /* Get the number of CPUs */
  sCpuCount = CPUGetCount();

  /* Initialize the structures */
  spSysTickCount = KMallocNoFree(sizeof(uint64_t) * sCpuCount);
  TIME_ASSERT(spSysTickCount != NULL, "Failed to allocate tick count", ERR_NO_MEMORY);
  spActiveWait = KMallocNoFree(sizeof(uint64_t) * sCpuCount);
  TIME_ASSERT(spActiveWait != NULL, "Failed to allocate active wait", ERR_NO_MEMORY);

  spPeriodicTaskTable = KMallocNoFree(sizeof(S_TimerPeriodicNode*) * sCpuCount);
  TIME_ASSERT(spPeriodicTaskTable != NULL, "Failed to allocate periodic table", ERR_NO_MEMORY);
  spPeriodicTaskTableLock = KMallocNoFree(sizeof(T_Spinlock) * sCpuCount);
  TIME_ASSERT(spPeriodicTaskTableLock != NULL, "Failed to allocate periodic locks", ERR_NO_MEMORY);

  spTimeoutTaskTable = KMallocNoFree(sizeof(S_TimerTimeoutNode*) * sCpuCount);
  TIME_ASSERT(spTimeoutTaskTable != NULL, "Failed to allocate timeout table", ERR_NO_MEMORY);
  spTimeoutTaskTableLock = KMallocNoFree(sizeof(T_Spinlock) * sCpuCount);
  TIME_ASSERT(spTimeoutTaskTableLock != NULL, "Failed to allocate timeout locks", ERR_NO_MEMORY);
  sNextTimeoutTaskReleaseTime = KMallocNoFree(sizeof(uint64_t) * sCpuCount);
  TIME_ASSERT(sNextTimeoutTaskReleaseTime != NULL, "Failed to allocate release time", ERR_NO_MEMORY);

  SPINLOCK_INIT(sAuxTimersLock);

  /* Create the threads table */
  for (i = 0; i < sCpuCount; ++i)
  {
    spPeriodicTaskTable[i] = NULL;
    SPINLOCK_INIT(spPeriodicTaskTableLock[i]);
    spTimeoutTaskTable[i] = NULL;
    SPINLOCK_INIT(spTimeoutTaskTableLock[i]);
    sNextTimeoutTaskReleaseTime[i] = INFINITE_TIME_VALUE;
    spSysTickCount[i] = 0;
    spActiveWait[i] = 0;
  }
}

uint64_t TimeGetUptime(void)
{
  uint32_t i;
  uint64_t time;
  uint64_t maxTick;
  uint64_t tick;
  uint64_t freq;
  uint32_t intState;

  if (sSysLifetimeTimer.pGetTimeNs != NULL)
  {
    CPUMemoryFenceAcquire();
    time = sSysLifetimeTimer.pGetTimeNs(sSysLifetimeTimer.pDriverCtrl);
  }
  else if (sSysMainTimer.pGetTimeNs != NULL)
  {
    CPUMemoryFenceAcquire();
    time = sSysMainTimer.pGetTimeNs(sSysMainTimer.pDriverCtrl);
  }
  else if (sSysMainTimer.pGetFrequency != NULL)
  {
    /* Get the highest time tick */
    maxTick = 0;
    for (i = 0; i < sCpuCount; ++i)
    {
      KERNEL_ENTER_CRITICAL_LOCAL(intState);
      SpinlockAcquireISR(&spPeriodicTaskTableLock[i]);
      tick = spSysTickCount[i];
      SpinlockReleaseISR(&spPeriodicTaskTableLock[i]);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
      if (maxTick < tick)
      {
        maxTick = tick;
      }
    }
    freq = sSysMainTimer.pGetFrequency(sSysMainTimer.pDriverCtrl);
    if (freq != 0ULL)
    {
      time = _TicksToNs(maxTick, freq);
    }
    else
    {
      time = 0;
    }
  }
  else
  {
    time = 0;
  }

  return time;
}

S_DayTime TimeGetDayTime(void)
{
  S_DayTime time;

  if (sSysRtcTimer.pGetDaytime != NULL)
  {
    CPUMemoryFenceAcquire();
    time = sSysRtcTimer.pGetDaytime(sSysRtcTimer.pDriverCtrl);
  }
  else
  {
    time.hours   = 0;
    time.minutes = 0;
    time.seconds = 0;
  }

  return time;
}

S_Date TimeGetDate(void)
{
  S_Date date;

  if (sSysRtcTimer.pGetDate != NULL)
  {
    CPUMemoryFenceAcquire();
    date = sSysRtcTimer.pGetDate(sSysRtcTimer.pDriverCtrl);
  }
  else
  {
    date.day     = 0;
    date.month   = 0;
    date.weekday = 0;
    date.year    = 0;
  }

  return date;
}

uint64_t TimeGetTicks(const uint32_t kCpuId)
{
  uint64_t ticks;
  uint32_t intState;

  if (kCpuId < sCpuCount)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&spPeriodicTaskTableLock[kCpuId]);
    ticks = spSysTickCount[kCpuId];
    SpinlockReleaseISR(&spPeriodicTaskTableLock[kCpuId]);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
    return ticks;
  }
  else
  {
    return 0;
  }
}

void TimeWaitNoScheduler(const uint64_t kNS)
{
  uint64_t currTime;
  uint64_t freq;
  uint64_t tick;
  uint32_t cpuId;
  uint32_t intState;

  cpuId = CPUGetId();

  spActiveWait[cpuId] = 0;

  if (sSysLifetimeTimer.pGetTimeNs == NULL)
  {
    if (sSysMainTimer.pGetTimeNs != NULL)
    {
      /* Use precise main timer time */
      currTime = sSysMainTimer.pGetTimeNs(sSysMainTimer.pDriverCtrl);
      while (sSysMainTimer.pGetTimeNs(sSysMainTimer.pDriverCtrl) <
             currTime + kNS){}
    }
    else if (sSysMainTimer.pGetFrequency != NULL)
    {
      /* Use ticks */
      freq = sSysMainTimer.pGetFrequency(sSysMainTimer.pDriverCtrl);
      if (freq != 0ULL)
      {
        KERNEL_ENTER_CRITICAL_LOCAL(intState);
        SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
        tick = spSysTickCount[cpuId];
        SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);
        KERNEL_EXIT_CRITICAL_LOCAL(intState);

        spActiveWait[cpuId] = kNS + _TicksToNs(tick, freq);
        while (spActiveWait[cpuId] > 0)
        {
          CPUPause();
        }
      }
    }
  }
  else
  {
    /* Get current time form lifetimer and wait */
    currTime = sSysLifetimeTimer.pGetTimeNs(sSysLifetimeTimer.pDriverCtrl);
    while (sSysLifetimeTimer.pGetTimeNs(sSysLifetimeTimer.pDriverCtrl) <
           currTime + kNS){}
  }
}

T_TimerHandle TimeManagerAddTask(S_TimerPeriodicTask* pTask,
                                 const uint64_t       kPeriodNs,
                                 const uint32_t       kCpuId)
{
  S_TimerPeriodicNode* pNode;
  uint32_t             intState;

  if (pTask == NULL || pTask->pTask == NULL || kPeriodNs == 0ULL || kCpuId >= sCpuCount)
  {
    return NULL;
  }

  pNode = KMalloc(sizeof(S_TimerPeriodicNode));

  if (pNode == NULL)
  {
    return NULL;
  }

  pTask->periodNs        = kPeriodNs;
  pNode->pInfo           = pTask;
  pNode->nextReleaseTime = TimeGetUptime() + kPeriodNs;
  pNode->cpuId           = kCpuId;
  pNode->refCount        = 1U;
  pNode->isActive        = true;
  pNode->isQueued        = false;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spPeriodicTaskTableLock[kCpuId]);
  pNode->pNext = spPeriodicTaskTable[kCpuId];
  spPeriodicTaskTable[kCpuId] = pNode;
  SpinlockReleaseISR(&spPeriodicTaskTableLock[kCpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return pNode;
}

void TimeManagerRemoveTask(T_TimerHandle taskHandle)
{
  S_TimerPeriodicNode* pNode;
  S_TimerPeriodicNode* pPrevious;
  uint32_t             cpuId;
  uint32_t             intState;
  bool                 found;
  bool                 shouldFree;
  bool                 isBusy;

  pNode = (S_TimerPeriodicNode*)taskHandle;
  if (pNode == NULL)
  {
    return;
  }

  cpuId      = pNode->cpuId;
  found      = false;
  shouldFree = false;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
  if (pNode == spPeriodicTaskTable[cpuId])
  {
    spPeriodicTaskTable[cpuId] = pNode->pNext;
    found = true;
  }
  else
  {
    pPrevious = spPeriodicTaskTable[cpuId];
    while (pPrevious != NULL && pPrevious->pNext != pNode)
    {
      pPrevious = pPrevious->pNext;
    }

    if (pPrevious != NULL)
    {
      pPrevious->pNext = pNode->pNext;
      found = true;
    }
  }
  if (found == true)
  {
    pNode->isActive = false;
    pNode->pInfo    = NULL;
    --pNode->refCount;
    shouldFree = (pNode->refCount == 0U);
  }

  SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (found == true)
  {
    if (shouldFree == true)
    {
      KFree(pNode);
    }
    else
    {
      /* Wait for any in-flight worker callback to finish before returning so
       * the caller can safely free pTask and pTask->pArg. */
      do
      {
        KERNEL_ENTER_CRITICAL_LOCAL(intState);
        SpinlockAcquireISR(&spPeriodicTaskTableLock[cpuId]);
        isBusy = pNode->isQueued;
        SpinlockReleaseISR(&spPeriodicTaskTableLock[cpuId]);
        KERNEL_EXIT_CRITICAL_LOCAL(intState);
        if (isBusy == true)
        {
          CPUPause();
        }
      } while (isBusy == true);
    }
  }
}

T_TimerHandle TimerManagerAddTimeout(T_TimerTimeoutTask pTask,
                                    void*               pArg,
                                    const uint64_t      kTimeoutNs,
                                    const uint32_t      kCpuId)
{
  S_TimerTimeoutNode* pNode;
  S_TimerTimeoutNode* pPrevious;
  S_TimerTimeoutNode* pCurrent;
  uint32_t            intState;
  uint64_t            currentTime;

  if (pTask == NULL || kCpuId >= sCpuCount)
  {
    return NULL;
  }

  currentTime = TimeGetUptime();
  pNode = KMalloc(sizeof(S_TimerTimeoutNode));
  if (pNode == NULL)
  {
    return NULL;
  }

  pNode->pTask           = pTask;
  pNode->pArg            = pArg;
  pNode->nextReleaseTime = (kTimeoutNs >= (INFINITE_TIME_VALUE - 1ULL - currentTime)) ?
                           (INFINITE_TIME_VALUE - 1ULL) :
                           (currentTime + kTimeoutNs);
  pNode->cpuId           = kCpuId;
  pNode->refCount        = 2;
  pNode->isLinked        = true;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spTimeoutTaskTableLock[kCpuId]);

  if (sNextTimeoutTaskReleaseTime[kCpuId] > pNode->nextReleaseTime)
  {
    sNextTimeoutTaskReleaseTime[kCpuId] = pNode->nextReleaseTime;
    pNode->pNext = spTimeoutTaskTable[kCpuId];
    if (spTimeoutTaskTable[kCpuId] != NULL)
    {
      spTimeoutTaskTable[kCpuId]->pPrev = pNode;
    }
    pNode->pPrev = NULL;
    spTimeoutTaskTable[kCpuId] = pNode;
  }
  else
  {
    pCurrent = spTimeoutTaskTable[kCpuId];
    pPrevious = NULL;
    while (pCurrent != NULL &&
          pCurrent->nextReleaseTime <= pNode->nextReleaseTime)
    {
      pPrevious = pCurrent;
      pCurrent  = pCurrent->pNext;
    }

    if (pPrevious != NULL)
    {
      /* Insert the new node after the previous node */
      pNode->pNext = pPrevious->pNext;
      pPrevious->pNext = pNode;
      pNode->pPrev = pPrevious;
      if (pNode->pNext != NULL)
      {
        pNode->pNext->pPrev = pNode;
      }
    }
    else
    {
      /* Insert the new node at the beginning of the list */
      if (spTimeoutTaskTable[kCpuId] != NULL)
      {
        spTimeoutTaskTable[kCpuId]->pPrev = pNode;
      }
      pNode->pPrev = NULL;
      pNode->pNext = spTimeoutTaskTable[kCpuId];
      spTimeoutTaskTable[kCpuId] = pNode;

      sNextTimeoutTaskReleaseTime[kCpuId] = pNode->nextReleaseTime;
    }
  }
  SpinlockReleaseISR(&spTimeoutTaskTableLock[kCpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return pNode;
}

E_Return TimerManagerRemoveTimeout(T_TimerHandle timeoutHandle)
{
  S_TimerTimeoutNode* pNode;
  S_TimerTimeoutNode* pPrevious;
  uint32_t            cpuId;
  uint32_t            intState;
  bool                toFree;
  E_Return            retCode;

  if (timeoutHandle == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  pNode = (S_TimerTimeoutNode*)timeoutHandle;
  cpuId = pNode->cpuId;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&spTimeoutTaskTableLock[cpuId]);

  if (pNode->isLinked)
  {
    if (pNode == spTimeoutTaskTable[cpuId])
    {
      spTimeoutTaskTable[cpuId] = pNode->pNext;
      if (spTimeoutTaskTable[cpuId] != NULL)
      {
        spTimeoutTaskTable[cpuId]->pPrev = NULL;
        sNextTimeoutTaskReleaseTime[cpuId] =
          spTimeoutTaskTable[cpuId]->nextReleaseTime;
      }
      else
      {
        sNextTimeoutTaskReleaseTime[cpuId] = INFINITE_TIME_VALUE;
      }
    }
    else
    {
      pPrevious = pNode->pPrev;
      if (pPrevious != NULL)
      {
        pPrevious->pNext = pNode->pNext;
      }
      if (pNode->pNext != NULL)
      {
        pNode->pNext->pPrev = pPrevious;
      }
    }

    pNode->pNext = NULL;
    pNode->pPrev = NULL;

    pNode->isLinked = false;

    --pNode->refCount;

    retCode = NO_ERROR;
  }
  else
  {
    retCode = ERR_NOT_FOUND;
  }

  --pNode->refCount;

  toFree = (pNode->refCount == 0);

  SpinlockReleaseISR(&spTimeoutTaskTableLock[cpuId]);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (toFree == true)
  {
    KFree(pNode);
  }
  return retCode;
}

E_Return TimeManagerAddTimer(S_KernelTimer*    pTimer,
                             const E_TimerType kTimerType)
{
  E_Return      retCode;
  S_KernelTimer prevTimer;

  if (pTimer == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  if (kTimerType == MAIN_TIMER)
  {
    if (pTimer->pSetHandler != NULL)
    {
      prevTimer = sSysMainTimer;

      sSysMainTimer = *pTimer;
      retCode = sSysMainTimer.pSetHandler(sSysMainTimer.pDriverCtrl,
                                          _MainTimerHandler);
      if (retCode != NO_ERROR)
      {
        sSysMainTimer = prevTimer;
      }
    }
    else
    {
      retCode = ERR_INVALID_PARAMETER;
    }
  }
  else if (kTimerType == RTC_TIMER)
  {
    prevTimer = sSysRtcTimer;
    sSysRtcTimer = *pTimer;
    retCode = NO_ERROR;
    if (sSysRtcTimer.pSetHandler != NULL)
    {
      retCode = sSysRtcTimer.pSetHandler(sSysRtcTimer.pDriverCtrl,
                                         _RTCTimerHandler);
      if (retCode != NO_ERROR)
      {
        sSysRtcTimer = prevTimer;
      }
    }
  }
  else if (kTimerType == LIFETIME_TIMER)
  {
    sSysLifetimeTimer = *pTimer;
    retCode = NO_ERROR;
  }
  else if (kTimerType == AUX_TIMER)
  {
    retCode = _AddAuxTimer(pTimer);
  }
  else
  {
    retCode = ERR_INVALID_PARAMETER;
  }

  return retCode;
}

uint64_t TimeGetAuxTimeNs(const uint8_t kAuxTimerId)
{
  S_KernelQueueNode* pNode;
  S_KernelTimer*     pTimer;
  uint8_t            auxTimerCount;
  uint64_t           time;
  uint64_t           (*pGetTimeNs)(void*) = NULL;
  void*              pDriverCtrl = NULL;
  uint32_t           intState;

  time = 0;
  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sAuxTimersLock);
  if (spAuxTimersQueue != NULL && spAuxTimersQueue->pHead != NULL)
  {
    pNode = spAuxTimersQueue->pHead;
    auxTimerCount = 0;
    while (pNode != NULL && kAuxTimerId > auxTimerCount)
    {
      pNode = pNode->pNext;
      ++auxTimerCount;
    }

    if (pNode != NULL)
    {
      pTimer = (S_KernelTimer*)pNode->pData;
      if (pTimer != NULL && pTimer->pGetTimeNs != NULL)
      {
        pGetTimeNs  = pTimer->pGetTimeNs;
        pDriverCtrl = pTimer->pDriverCtrl;
      }
    }
  }

  SpinlockReleaseISR(&sAuxTimersLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (pGetTimeNs != NULL)
  {
    time = pGetTimeNs(pDriverCtrl);
  }
  return time;
}

uint32_t TimeGetDayTimestamp(void)
{
  S_DayTime time;
  uint32_t  timestamp;

  time = TimeGetDayTime();

  timestamp = time.hours * SEC_PER_HOUR +
              time.minutes * SEC_PER_MINUTES +
              time.seconds;

  return timestamp;

}
/************************************ EOF *************************************/