/*******************************************************************************
 * @file TimerManagerTest.c
 *
 * @brief Kernel time manager integration tests.
 ******************************************************************************/
#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_TIME_ENABLED

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <CPU.h>
#include <Critical.h>
#include <KernelError.h>
#include <Scheduler.h>
#include <stdint.h>
#include <string.h>
#include <TimerManager.h>

/* Header file */
#include <TestFramework.h>

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
typedef struct
{
  S_KernelThread* pTestThread;
  T_U32Atomic callbackCount;
  T_U32Atomic workerCallbackCount;
} S_TimeManagerTaskTestContext;

typedef struct
{
  T_U32Atomic callbackCount;
  uint32_t expectedArgument;
} S_TimeManagerTimeoutTestContext;

static uint64_t sTimeManagerAuxTestValue = 0x54494D455F415558ULL;

static E_Return _TimeManagerRejectTimerHandler(void* pDriverCtrl,
                                              T_InterruptHandler handler)
{
  (void)pDriverCtrl;
  (void)handler;
  return ERR_UNAUTHORIZED_ACTION;
}

static S_DayTime _TimeManagerInvalidDaytime(void* pDriverCtrl)
{
  S_DayTime daytime;

  (void)pDriverCtrl;
  daytime.hours = UINT8_MAX;
  daytime.minutes = UINT8_MAX;
  daytime.seconds = UINT8_MAX;
  return daytime;
}

static uint64_t _TimeManagerAuxTestTime(void* pDriverCtrl)
{
  return *(uint64_t*)pDriverCtrl;
}

static void _TimeManagerPeriodicTask(void* pArg)
{
  S_TimeManagerTaskTestContext* pContext;

  pContext = pArg;
  if (pContext != NULL)
  {
    if (GetCurrentThread() != pContext->pTestThread)
    {
      AtomicIncrement32(&pContext->workerCallbackCount);
    }
    AtomicIncrement32(&pContext->callbackCount);
  }
}

static void _TimeManagerTimeoutTask(void* pArg)
{
  S_TimeManagerTimeoutTestContext* pContext;

  pContext = pArg;
  if (pContext != NULL && pContext->expectedArgument == 0x54494D45U)
  {
    AtomicIncrement32(&pContext->callbackCount);
  }
}

static bool _WaitForCounter(const T_U32Atomic* kpCounter,
                            const uint32_t    kExpected,
                            E_Return*         pSleepError)
{
  uint32_t i;

  *pSleepError = NO_ERROR;
  for (i = 0; i < 1000; ++i)
  {
    if (AtomicLoad32(kpCounter) >= kExpected)
    {
      return true;
    }

    *pSleepError = SleepNs(1000000ULL, NULL);
    if (*pSleepError != NO_ERROR)
    {
      return false;
    }
  }

  return AtomicLoad32(kpCounter) >= kExpected;
}

static void* _TimeManagerAsyncTest(void* pArgs)
{
  S_TimeManagerTaskTestContext taskContext;
  S_TimeManagerTimeoutTestContext timeoutContext;
  S_DayTime daytime;
  S_KernelTimer timer;
  S_TimerPeriodicTask periodicTask;
  T_TimerHandle taskHandle;
  T_TimerHandle timeoutHandle;
  uint32_t cpuId;
  uint32_t invalidCpu;
  uint32_t auxTimerId;
  uint32_t callbackCount;
  E_Return error;
  bool callbackObserved;
  bool foundAuxTimer;

  (void)pArgs;

  cpuId = CPUGetId();
  invalidCpu = CPUGetCount();
  taskContext.pTestThread = GetCurrentThread();
  taskContext.callbackCount = 0;
  taskContext.workerCallbackCount = 0;
  periodicTask.pTask = _TimeManagerPeriodicTask;
  periodicTask.pArg = &taskContext;
  periodicTask.periodNs = 0;

  taskHandle = TimeManagerAddTask(NULL, 1000000ULL, cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_NULL_ID,
                            taskHandle == NULL,
                            0,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);
  periodicTask.pTask = NULL;
  taskHandle = TimeManagerAddTask(&periodicTask, 1000000ULL, cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_CALLBACK_ID,
                            taskHandle == NULL,
                            0,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);
  periodicTask.pTask = _TimeManagerPeriodicTask;
  taskHandle = TimeManagerAddTask(&periodicTask, 0, cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_PERIOD_ID,
                            taskHandle == NULL,
                            0,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);
  taskHandle = TimeManagerAddTask(&periodicTask, 1000000ULL, invalidCpu);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_CPU_ID,
                            taskHandle == NULL,
                            0,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);

  taskHandle = TimeManagerAddTask(&periodicTask, 0x100000000ULL, cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_LONG_ID,
                            taskHandle != NULL,
                            0xFFFFFFFFFFFFFFFFULL,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);
  if (taskHandle != NULL)
  {
    TEST_POINT_ASSERT_UDWORD(TEST_TIME_TASK_LONG_PERIOD_ID,
                             periodicTask.periodNs == 0x100000000ULL,
                             0x100000000ULL,
                             periodicTask.periodNs,
                             TEST_TIME_ENABLED);
    TimeManagerRemoveTask(taskHandle);
  }

  taskHandle = TimeManagerAddTask(&periodicTask, 100000000ULL, cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TASK_EXECUTE_ID,
                            taskHandle != NULL,
                            0xFFFFFFFFFFFFFFFFULL,
                            (uintptr_t)taskHandle,
                            TEST_TIME_ENABLED);
  if (taskHandle != NULL)
  {
    callbackObserved = _WaitForCounter(&taskContext.callbackCount, 1, &error);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TASK_EXECUTE_WAIT_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_TIME_TASK_EXECUTE_OBSERVED_ID,
                           callbackObserved,
                           1,
                           callbackObserved,
                           TEST_TIME_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_TIME_TASK_WORKER_ID,
                           AtomicLoad32(&taskContext.workerCallbackCount) > 0,
                           1,
                           AtomicLoad32(&taskContext.workerCallbackCount),
                           TEST_TIME_ENABLED);

    error = SleepNs(10000000ULL, NULL);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TASK_SETTLE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    TimeManagerRemoveTask(taskHandle);
    callbackCount = AtomicLoad32(&taskContext.callbackCount);
    error = SleepNs(120000000ULL, NULL);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TASK_STOP_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_TIME_TASK_STOP_COUNT_ID,
                           AtomicLoad32(&taskContext.callbackCount) ==
                             callbackCount,
                           callbackCount,
                           AtomicLoad32(&taskContext.callbackCount),
                           TEST_TIME_ENABLED);
  }

  timeoutContext.callbackCount = 0;
  timeoutContext.expectedArgument = 0x54494D45U;
  timeoutHandle = TimerManagerAddTimeout(NULL,
                                        &timeoutContext,
                                        1000000ULL,
                                        cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TIMEOUT_CALLBACK_ID,
                            timeoutHandle == NULL,
                            0,
                            (uintptr_t)timeoutHandle,
                            TEST_TIME_ENABLED);
  timeoutHandle = TimerManagerAddTimeout(_TimeManagerTimeoutTask,
                                        &timeoutContext,
                                        1000000ULL,
                                        invalidCpu);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TIMEOUT_CPU_ID,
                            timeoutHandle == NULL,
                            0,
                            (uintptr_t)timeoutHandle,
                            TEST_TIME_ENABLED);
  error = TimerManagerRemoveTimeout(NULL);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_TIMEOUT_REMOVE_NULL_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_TIME_ENABLED);

  timeoutHandle = TimerManagerAddTimeout(_TimeManagerTimeoutTask,
                                        &timeoutContext,
                                        100000000ULL,
                                        cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TIMEOUT_CANCEL_ID,
                            timeoutHandle != NULL,
                            0xFFFFFFFFFFFFFFFFULL,
                            (uintptr_t)timeoutHandle,
                            TEST_TIME_ENABLED);
  if (timeoutHandle != NULL)
  {
    error = TimerManagerRemoveTimeout(timeoutHandle);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TIMEOUT_CANCEL_REMOVE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    error = SleepNs(150000000ULL, NULL);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TIMEOUT_CANCELLED_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_TIME_TIMEOUT_CANCELLED_COUNT_ID,
                           AtomicLoad32(&timeoutContext.callbackCount) == 0,
                           0,
                           AtomicLoad32(&timeoutContext.callbackCount),
                           TEST_TIME_ENABLED);
  }

  timeoutHandle = TimerManagerAddTimeout(_TimeManagerTimeoutTask,
                                        &timeoutContext,
                                        0,
                                        cpuId);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_TIMEOUT_EXECUTE_ID,
                            timeoutHandle != NULL,
                            0xFFFFFFFFFFFFFFFFULL,
                            (uintptr_t)timeoutHandle,
                            TEST_TIME_ENABLED);
  if (timeoutHandle != NULL)
  {
    callbackObserved = _WaitForCounter(&timeoutContext.callbackCount,
                                      1,
                                      &error);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TIMEOUT_EXECUTE_WAIT_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_TIME_TIMEOUT_EXECUTE_OBSERVED_ID,
                           callbackObserved,
                           1,
                           callbackObserved,
                           TEST_TIME_ENABLED);
    error = TimerManagerRemoveTimeout(timeoutHandle);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_TIMEOUT_REMOVE_FIRED_ID,
                            error == ERR_NOT_FOUND,
                            ERR_NOT_FOUND,
                            error,
                            TEST_TIME_ENABLED);
  }

  error = TimeManagerAddTimer(NULL, MAIN_TIMER);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ADD_TIMER_NULL_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_TIME_ENABLED);

  memset(&timer, 0, sizeof(timer));
  error = TimeManagerAddTimer(&timer, (E_TimerType)99);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ADD_TIMER_TYPE_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_TIME_ENABLED);

  timer.pSetHandler = _TimeManagerRejectTimerHandler;
  error = TimeManagerAddTimer(&timer, MAIN_TIMER);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ADD_TIMER_MAIN_ERROR_ID,
                          error == ERR_UNAUTHORIZED_ACTION,
                          ERR_UNAUTHORIZED_ACTION,
                          error,
                          TEST_TIME_ENABLED);
  timer.pGetDaytime = _TimeManagerInvalidDaytime;
  error = TimeManagerAddTimer(&timer, RTC_TIMER);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ADD_TIMER_RTC_ERROR_ID,
                          error == ERR_UNAUTHORIZED_ACTION,
                          ERR_UNAUTHORIZED_ACTION,
                          error,
                          TEST_TIME_ENABLED);
  daytime = TimeGetDayTime();
  TEST_POINT_ASSERT_UBYTE(TEST_TIME_ADD_TIMER_RTC_ROLLBACK_ID,
                          daytime.hours < 24,
                          1,
                          daytime.hours,
                          TEST_TIME_ENABLED);

  memset(&timer, 0, sizeof(timer));
  timer.pGetTimeNs = _TimeManagerAuxTestTime;
  timer.pDriverCtrl = (void*)&sTimeManagerAuxTestValue;
  error = TimeManagerAddTimer(&timer, AUX_TIMER);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ADD_TIMER_AUX_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_TIME_ENABLED);
  foundAuxTimer = false;
  for (auxTimerId = 0; auxTimerId <= UINT8_MAX; ++auxTimerId)
  {
    if (TimeGetAuxTimeNs((uint8_t)auxTimerId) == sTimeManagerAuxTestValue)
    {
      foundAuxTimer = true;
      break;
    }
  }
  TEST_POINT_ASSERT_UINT(TEST_TIME_ADD_TIMER_AUX_READ_ID,
                         foundAuxTimer,
                         1,
                         foundAuxTimer,
                         TEST_TIME_ENABLED);

  return NULL;
}

static void* TimeManagerTestRoutine(void* pArgs)
{
  S_Date    date;
  S_DayTime daytime;
  S_TimeSpec timeSpec;
  S_KernelThread* pTestThread;
  S_CPUMask cpuMask;
  uint64_t  startTime;
  uint64_t  endTime;
  uint64_t  cpuCount;
  uint64_t  startTicks;
  uint64_t  endTicks;
  uint64_t  invalidTicks;
  uint32_t  dayTimestamp;
  uint8_t   currentCpu;
  uint32_t  invalidCpu;
  E_Return  error;
  void*     pThreadResult;
  char      name[THREAD_NAME_MAX_LENGTH] = "TIME_TEST";

  (void)pArgs;

  /* Exercise all public data types and their documented fields. */
  timeSpec.tvSec = 0;
  timeSpec.tvNsec = 0;
  TEST_POINT_ASSERT_DWORD(TEST_TIME_TYPES_ID,
                          sizeof(timeSpec) >= sizeof(T_Time),
                          sizeof(T_Time),
                          sizeof(timeSpec),
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_TIME_TYPES_ID + 1,
                         MAIN_TIMER < RTC_TIMER && RTC_TIMER < AUX_TIMER &&
                         AUX_TIMER < LIFETIME_TIMER,
                         1,
                         MAIN_TIMER < RTC_TIMER && RTC_TIMER < AUX_TIMER &&
                         AUX_TIMER < LIFETIME_TIMER,
                         TEST_TIME_ENABLED);

  startTime = TimeGetUptime();
  TimeWaitNoScheduler(0);
  endTime = TimeGetUptime();
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_UPTIME_ID,
                           endTime >= startTime,
                           1,
                           endTime >= startTime,
                           TEST_TIME_ENABLED);

  daytime = TimeGetDayTime();
  TEST_POINT_ASSERT_UBYTE(TEST_TIME_DAYTIME_ID,
                          daytime.hours < 24,
                          1,
                          daytime.hours < 24,
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_TIME_DAYTIME_ID + 1,
                          daytime.minutes < 60,
                          1,
                          daytime.minutes < 60,
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_TIME_DAYTIME_ID + 2,
                          daytime.seconds < 60,
                          1,
                          daytime.seconds < 60,
                          TEST_TIME_ENABLED);

  date = TimeGetDate();
  TEST_POINT_ASSERT_HUINT(TEST_TIME_DATE_ID,
                          date.month >= 1 && date.month <= 12,
                          1,
                          date.month,
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_HUINT(TEST_TIME_DATE_ID + 1,
                          date.day >= 1 && date.day <= 31,
                          1,
                          date.day,
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_HUINT(TEST_TIME_DATE_ID + 2,
                          date.year >= 1970,
                          1970,
                          date.year,
                          TEST_TIME_ENABLED);

  currentCpu = CPUGetId();
  cpuCount = CPUGetCount();
  invalidCpu = UINT32_MAX;
  startTicks = TimeGetTicks(currentCpu);
  endTicks = TimeGetTicks(currentCpu);
  invalidTicks = TimeGetTicks(invalidCpu);
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_TICKS_ID,
                           currentCpu < cpuCount,
                           1,
                           currentCpu < cpuCount,
                           TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_TICKS_ID + 1,
                           endTicks >= startTicks,
                           1,
                           endTicks >= startTicks,
                           TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_TICKS_ID + 2,
                           invalidTicks == 0,
                           0,
                           invalidTicks,
                           TEST_TIME_ENABLED);

  startTime = TimeGetUptime();
  TimeWaitNoScheduler(1000000);
  endTime = TimeGetUptime();
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_WAIT_ZERO_ID,
                           endTime >= startTime,
                           1,
                           endTime >= startTime,
                           TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_WAIT_SHORT_ID,
                           endTime - startTime >= 1000000,
                           1000000,
                           endTime - startTime,
                           TEST_TIME_ENABLED);

  dayTimestamp = TimeGetDayTimestamp();
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_DAY_TIMESTAMP_ID,
                           dayTimestamp < 86400,
                           1,
                           dayTimestamp,
                           TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_UDWORD(TEST_TIME_AUX_INVALID_ID,
                           TimeGetAuxTimeNs(UINT8_MAX) == 0,
                           0,
                           TimeGetAuxTimeNs(UINT8_MAX),
                           TEST_TIME_ENABLED);

  CPU_MASK_RESET(cpuMask);
  CPU_MASK_SET(cpuMask, currentCpu);
  pTestThread = NULL;
  error = CreateThread(&pTestThread,
                       true,
                       0,
                       name,
                       0x1000,
                       cpuMask,
                       _TimeManagerAsyncTest,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ASYNC_THREAD_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_TIME_ENABLED);
  TEST_POINT_ASSERT_POINTER(TEST_TIME_ASYNC_THREAD_POINTER_ID,
                            pTestThread != NULL,
                            0xFFFFFFFFFFFFFFFFULL,
                            (uintptr_t)pTestThread,
                            TEST_TIME_ENABLED);
  if (error == NO_ERROR && pTestThread != NULL)
  {
    pThreadResult = NULL;
    error = JoinThread(pTestThread, &pThreadResult);
    TEST_POINT_ASSERT_RCODE(TEST_TIME_ASYNC_THREAD_JOIN_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_TIME_ENABLED);
  }

  TEST_FRAMEWORK_END();
  return NULL;
}

void TimeManagerTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[THREAD_NAME_MAX_LENGTH] = "TIME_TEST";

  CPU_MASK_RESET(cpuMask);
  CPU_MASK_SET(cpuMask, CPUGetId());
  pTestThread = NULL;
  error = CreateThread(&pTestThread,
                       true,
                       0,
                       name,
                       0x1000,
                       cpuMask,
                       TimeManagerTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_TIME_ROUTINE_THREAD_ID,
                          error == NO_ERROR && pTestThread != NULL,
                          NO_ERROR,
                          error,
                          TEST_TIME_ENABLED);
  if (error != NO_ERROR || pTestThread == NULL)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif /* TEST_TIME_ENABLED */

/************************************ EOF *************************************/