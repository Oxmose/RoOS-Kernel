#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_NETBUFFER_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <Critical.h>
#include <FastQueue.h>
#include <KernelError.h>
#include <KernelSemaphore.h>
#include <NetBuffer.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>

#define NETBUFFER_TEST_THREADS 4U
#define NETBUFFER_TEST_ITERATIONS 256U
#define NETBUFFER_TEST_SAME_CORE_THREADS 8U

#include <NetworkTestHelpers.h>

typedef struct
{
  T_U32Atomic failures;
  uint32_t    iterations;
  uint32_t    workerIndex;
} S_NetBufferStressContext;

typedef struct
{
  S_NetBufferStressContext* pStress;
  S_KernelSemaphore*        pStartSemaphore;
  S_KernelSemaphore*        pReadySemaphore;
} S_NetBufferSameCoreContext;

static void* _NetBufferStressRoutine(void* pArg)
{
  S_NetBufferStressContext* pContext;
  S_NetBuffer*              pBuffer;
  uint8_t                   bytes[5] = {0x00, 0x01, 0xF2, 0x03, 0x04};
  uint8_t*                  pOriginalData;
  size_t                    payloadCapacity;
  uint32_t                  originalLength;
  uint32_t                  i;
  void*                     pHeader;

  pContext = (S_NetBufferStressContext*)pArg;
  for (i = 0; i < pContext->iterations; ++i)
  {
    switch ((i + pContext->workerIndex) % 3U)
    {
      case 0:
        payloadCapacity = sizeof(bytes);
        break;
      case 1:
        payloadCapacity = 64;
        break;
      default:
        payloadCapacity = 1900;
        break;
    }

    pBuffer = NetBufferAllocate(NULL, payloadCapacity);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }

    memcpy(pBuffer->pData, bytes, sizeof(bytes));
    pBuffer->length = sizeof(bytes);
    pOriginalData = pBuffer->pData;
    originalLength = pBuffer->length;
    pHeader = NetBufferPush(pBuffer, 8);
    if (pHeader == NULL ||
        pBuffer->pData != pOriginalData - 8 ||
        pBuffer->length != originalLength + 8)
    {
      AtomicIncrement32(&pContext->failures);
    }
    else if (NetBufferPull(pBuffer, 8) != pHeader ||
             pBuffer->pData != pOriginalData ||
             pBuffer->length != originalLength ||
             memcmp(pBuffer->pData, bytes, sizeof(bytes)) != 0)
    {
      AtomicIncrement32(&pContext->failures);
    }

    if (NetBufferPush(pBuffer, pBuffer->capacity) != NULL ||
        pBuffer->pData != pOriginalData ||
        pBuffer->length != originalLength)
    {
      AtomicIncrement32(&pContext->failures);
    }
    if (NetBufferPull(pBuffer, originalLength + 1U) != NULL ||
        pBuffer->pData != pOriginalData ||
        pBuffer->length != originalLength)
    {
      AtomicIncrement32(&pContext->failures);
    }
    if (NetChecksum(bytes, sizeof(bytes)) != 0xFB09)
    {
      AtomicIncrement32(&pContext->failures);
    }
    NetBufferFree(pBuffer);
  }

  return NULL;
}

static void* _NetBufferSameCoreRoutine(void* pArg)
{
  S_NetBufferSameCoreContext* pContext;
  E_Return                    error;

  pContext = (S_NetBufferSameCoreContext*)pArg;
  error = KernelSemaphorePost(pContext->pReadySemaphore);
  if (error != NO_ERROR)
  {
    AtomicIncrement32(&pContext->pStress->failures);
    return NULL;
  }
  error = KernelSemaphoreWait(pContext->pStartSemaphore, INFINITE_TIME_VALUE);
  if (error != NO_ERROR)
  {
    AtomicIncrement32(&pContext->pStress->failures);
    return NULL;
  }

  return _NetBufferStressRoutine(pContext->pStress);
}

static void* _NetBufferTestRoutine(void* pArg)
{
  S_NetworkTestLink       link;
  S_NetworkDevice         device;
  S_NetworkFragmentList*  pFragments;
  S_NetBuffer*            pBuffer;
  S_NetworkPacketBuffer   rxFreeBuffer;
  uint8_t                 rxData0[8] = {1, 2, 3, 4};
  uint8_t                 rxData1[8] = {5, 6, 7, 8};
  uint8_t*                pLinear;
  uint8_t                 checksumData[4] = {0x00, 0x01, 0xF2, 0x03};
  void*                   pOriginalData;
  size_t                  originalLength;
  uint32_t                freedBufferCount;
  bool                    isRxBufferReturned;
  S_NetBufferStressContext stress[NETBUFFER_TEST_THREADS];
  S_KernelThread*         threads[NETBUFFER_TEST_THREADS];
  S_NetBufferStressContext sameCoreStress[NETBUFFER_TEST_SAME_CORE_THREADS];
  S_NetBufferSameCoreContext sameCoreContexts[NETBUFFER_TEST_SAME_CORE_THREADS];
  S_KernelThread*         sameCoreThreads[NETBUFFER_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore       startSemaphore;
  S_KernelSemaphore       readySemaphore;
  S_CPUMask               cpuMask;
  char                    name[32] = "NETBUF_STRESS";
  char                    sameCoreName[32] = "NETBUF_SAME_CORE";
  E_Return                error;
  uint32_t                i;
  uint32_t                cpuCount;
  void*                   threadResult;
  uint32_t                createdThreads;
  uint32_t                cleanupIndex;
  bool                    startSemaphoreInitialized;
  bool                    readySemaphoreInitialized;
  bool                    sameCoreStarted;

  (void)pArg;

  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_CHECKSUM_EVEN_ID,
                         NetChecksum(checksumData, sizeof(checksumData)) ==
                           0xFB0D,
                         0xFB0D,
                         NetChecksum(checksumData, sizeof(checksumData)),
                         TEST_NETBUFFER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_CHECKSUM_ODD_LOW_ID,
                         NetChecksum(checksumData, 1) == 0xFFFF,
                         0xFFFF,
                         NetChecksum(checksumData, 1),
                         TEST_NETBUFFER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_CHECKSUM_ODD_HIGH_ID,
                         NetChecksum(checksumData + 1, 1) == 0xFFFE,
                         0xFFFE,
                         NetChecksum(checksumData + 1, 1),
                         TEST_NETBUFFER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_CHECKSUM_EMPTY_ID,
                         NetChecksum(checksumData, 0) == 0xFFFF,
                         0xFFFF,
                         NetChecksum(checksumData, 0),
                         TEST_NETBUFFER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_PSEUDO_CHECKSUM_ID,
                         NetPseudoHeaderChecksum(0,
                                                 0,
                                                 17,
                                                 sizeof(checksumData),
                                                 checksumData) == 0xE60D,
                         0xE60D,
                         NetPseudoHeaderChecksum(0,
                                                 0,
                                                 17,
                                                 sizeof(checksumData),
                                                 checksumData),
                         TEST_NETBUFFER_ENABLED);

  error = NetworkTestInitDevice(&device, &link) ? NO_ERROR :
                                                   ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETBUFFER_ENABLED);
  if (error != NO_ERROR)
  {
    NetworkTestDrainLink(&link);
    TEST_FRAMEWORK_END();
    return NULL;
  }

  pBuffer = NetBufferAllocate(&device, 64);
  TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_ALLOCATE_ID,
                            pBuffer != NULL,
                            0,
                            (uintptr_t)pBuffer,
                            TEST_NETBUFFER_ENABLED);
  if (pBuffer != NULL)
  {
    pBuffer->length = 4;
    pOriginalData = pBuffer->pData;
    originalLength = pBuffer->length;
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PUSH_ZERO_ID,
                              NetBufferPush(pBuffer, 0) == pOriginalData &&
                                pBuffer->length == originalLength,
                              (uintptr_t)pOriginalData,
                              (uintptr_t)pBuffer->pData,
                              TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PULL_ZERO_ID,
                              NetBufferPull(pBuffer, 0) == pOriginalData &&
                                pBuffer->length == originalLength,
                              (uintptr_t)pOriginalData,
                              (uintptr_t)pBuffer->pData,
                              TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PUSH_ID,
                              NetBufferPush(pBuffer, 8) != NULL,
                              0,
                              1,
                              TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PUSH_TOO_LARGE_ID,
                              NetBufferPush(pBuffer, pBuffer->capacity) ==
                                NULL,
                              0,
                              1,
                              TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PULL_TOO_LARGE_ID,
                              NetBufferPull(pBuffer, 100) == NULL,
                              0,
                              1,
                              TEST_NETBUFFER_ENABLED);
    NetBufferFree(pBuffer);
  }
  TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PUSH_NULL_ID,
                            NetBufferPush(NULL, 1) == NULL,
                            0,
                            1,
                            TEST_NETBUFFER_ENABLED);
  TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_PULL_NULL_ID,
                            NetBufferPull(NULL, 1) == NULL,
                            0,
                            1,
                            TEST_NETBUFFER_ENABLED);
  NetBufferFree(NULL);

  device.bufferSize = sizeof(rxData0);
  device.pFreeBufferQueue = FQueueCreate(15, sizeof(S_NetworkPacketBuffer));
  pFragments = NetManagerAllocateFragmentList();
  if (pFragments != NULL)
  {
    pFragments->fragmentCount = 0;
  }
  if (pFragments != NULL && device.pFreeBufferQueue != NULL)
  {
    pFragments->fragmentCount = 2;
    pFragments->pFragments[0].buffer.virtAddr = (uintptr_t)rxData0;
    pFragments->pFragments[0].size = 4;
    pFragments->pFragments[1].buffer.virtAddr = (uintptr_t)rxData1;
    pFragments->pFragments[1].size = 4;
    pBuffer = NetBufferFromRX(&device, pFragments);
    pLinear = pBuffer == NULL ? NULL : pBuffer->pData;
    TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_RX_LINEARIZED_LENGTH_ID,
                           pBuffer != NULL && pBuffer->length == 8,
                           8,
                           pBuffer == NULL ? 0 : pBuffer->length,
                           TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_RX_LINEARIZED_DATA_ID,
                           pLinear != NULL && memcmp(pLinear,
                                                    "\1\2\3\4\5\6\7\10",
                                                    8) == 0,
                           1,
                           pLinear != NULL &&
                             memcmp(pLinear,
                                    "\1\2\3\4\5\6\7\10",
                                    8) == 0,
                           TEST_NETBUFFER_ENABLED);
    if (pBuffer != NULL)
    {
      NetBufferFree(pBuffer);
    }
    else
    {
      NetManagerFreeFragmentList(pFragments, &device);
    }
  }
  else
  {
    TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_RX_SETUP_ID,
                              false,
                              1,
                              0,
                              TEST_NETBUFFER_ENABLED);
    if (pFragments != NULL)
    {
      NetManagerFreeFragmentList(pFragments, &device);
    }
  }

  if (device.pFreeBufferQueue != NULL)
  {
    memset(&rxFreeBuffer, 0, sizeof(rxFreeBuffer));
    freedBufferCount = 0;
    while (FQueuePop(device.pFreeBufferQueue, &rxFreeBuffer) == true)
    {
      ++freedBufferCount;
    }
    TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_RX_FRAGMENTS_RETURNED_ID,
                           freedBufferCount == 2,
                           2,
                           freedBufferCount,
                           TEST_NETBUFFER_ENABLED);

    pFragments = NetManagerAllocateFragmentList();
    if (pFragments != NULL)
    {
      pFragments->fragmentCount = 1;
      pFragments->pFragments[0].buffer.virtAddr = (uintptr_t)rxData1;
      pFragments->pFragments[0].size = 4;
      pBuffer = NetBufferFromRX(&device, pFragments);
      TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_RX_SINGLE_FRAGMENT_ID,
                                pBuffer != NULL &&
                                  pBuffer->pData == rxData1 &&
                                  pBuffer->length == 4,
                                (uintptr_t)rxData1,
                                pBuffer == NULL ? 0 :
                                  (uintptr_t)pBuffer->pData,
                                TEST_NETBUFFER_ENABLED);
      if (pBuffer != NULL)
      {
        NetBufferFree(pBuffer);
        isRxBufferReturned = FQueuePop(device.pFreeBufferQueue,
                                       &rxFreeBuffer);
        TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_RX_SINGLE_FRAGMENT_RETURNED_ID,
                               isRxBufferReturned == true &&
                                 rxFreeBuffer.virtAddr ==
                                   (uintptr_t)rxData1,
                               1,
                               isRxBufferReturned &&
                                 rxFreeBuffer.virtAddr ==
                                   (uintptr_t)rxData1,
                               TEST_NETBUFFER_ENABLED);
      }
      else
      {
        NetManagerFreeFragmentList(pFragments, &device);
      }
    }
    else
    {
      TEST_POINT_ASSERT_POINTER(TEST_NETBUFFER_RX_SINGLE_FRAGMENT_ID,
                                false,
                                1,
                                0,
                                TEST_NETBUFFER_ENABLED);
    }

    while (FQueuePop(device.pFreeBufferQueue, &rxFreeBuffer) == true)
    {
    }
    FQueueDestroy(device.pFreeBufferQueue);
    device.pFreeBufferQueue = NULL;
  }

  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  for (i = 0; i < NETBUFFER_TEST_THREADS; ++i)
  {
    stress[i].iterations = NETBUFFER_TEST_ITERATIONS;
    stress[i].workerIndex = i;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _NetBufferStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETBUFFER_ENABLED);
    if (error != NO_ERROR)
    {
      for (cleanupIndex = 0; cleanupIndex < createdThreads; ++cleanupIndex)
      {
        error = JoinThread(threads[cleanupIndex], &threadResult);
        TEST_POINT_ASSERT_RCODE(
          TEST_NETBUFFER_STRESS_THREAD_JOIN_ID(cleanupIndex),
          error == NO_ERROR,
          NO_ERROR,
          error,
          TEST_NETBUFFER_ENABLED);
        TEST_POINT_ASSERT_UINT(
          TEST_NETBUFFER_STRESS_THREAD_FAILURES_ID(cleanupIndex),
          stress[cleanupIndex].failures == 0,
          0,
          stress[cleanupIndex].failures,
          TEST_NETBUFFER_ENABLED);
      }
      NetworkTestDrainLink(&link);
      TEST_FRAMEWORK_END();
      return NULL;
    }
    ++createdThreads;
  }

  for (i = 0; i < createdThreads; ++i)
  {
    error = JoinThread(threads[i], &threadResult);
    TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETBUFFER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_NETBUFFER_ENABLED);
  }

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  createdThreads = 0;
  error = KernelSemaphoreInit(&startSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETBUFFER_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETBUFFER_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      for (i = 0; i < NETBUFFER_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].iterations = NETBUFFER_TEST_ITERATIONS;
        sameCoreStress[i].workerIndex = i + NETBUFFER_TEST_THREADS;
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _NetBufferSameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETBUFFER_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETBUFFER_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETBUFFER_ENABLED);
      }

      sameCoreStarted =
        createdThreads == NETBUFFER_TEST_SAME_CORE_THREADS;
      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETBUFFER_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_SAME_CORE_THREAD_FAILURES_ID(i),
                               sameCoreStress[i].failures == 0,
                               0,
                               sameCoreStress[i].failures,
                               TEST_NETBUFFER_ENABLED);
      }
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_NETBUFFER_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_NETBUFFER_ENABLED);
  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETBUFFER_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETBUFFER_ENABLED);
  }

  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void NetBufferTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "NETBUF_TEST";
  uint32_t        cpu;

  CPU_MASK_RESET(cpuMask);
  for (cpu = 0; cpu < CPUGetCount(); ++cpu)
  {
    CPU_MASK_SET(cpuMask, cpu);
  }

  error = CreateThread(&pTestThread,
                       true,
                       0,
                       name,
                       0x3000,
                       cpuMask,
                       _NetBufferTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_NETBUFFER_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETBUFFER_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
