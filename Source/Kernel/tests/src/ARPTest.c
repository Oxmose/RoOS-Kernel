#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_ARP_ENABLED

#include <errno.h>
#include <CPU.h>
#include <CPUSet.h>
#include <ARP.h>
#include <KernelError.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>

#define ARP_TEST_THREADS 4U
#define ARP_TEST_ITERATIONS 64U
#define ARP_TEST_SAME_CORE_THREADS 8U
#define ARP_TEST_SAME_CORE_ITERATIONS 32U
#define ARP_TEST_PEER_IP 0x0200A8C0U
#define ARP_TEST_SECOND_DEVICE_IP 0x0400A8C0U
#define ARP_TEST_UNRESOLVED_IP 0x0300A8C0U
#define ARP_TEST_PENDING_FLUSH_IP 0x0500A8C0U

#include <NetworkTestHelpers.h>

static const uint8_t sARPTestMACs[4][6] =
{
  {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE},
  {0x02, 0x10, 0x20, 0x30, 0x40, 0x50},
  {0x02, 0x11, 0x21, 0x31, 0x41, 0x51},
  {0x02, 0x12, 0x22, 0x32, 0x42, 0x52}
};

static S_NetworkTestLink sARPTestLink;
static S_NetworkDevice   sARPTestDevice;
static S_NetworkTestLink sARPSecondLink;
static S_NetworkDevice   sARPSecondDevice;

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic      failures;
} S_ARPStressContext;

typedef struct
{
  S_NetworkDevice*   pDevice;
  S_KernelSemaphore* pStartSemaphore;
  S_KernelSemaphore* pReadySemaphore;
  T_U32Atomic        failures;
} S_ARPSameCoreGroup;

typedef struct
{
  S_ARPSameCoreGroup* pGroup;
  uint32_t            workerIndex;
} S_ARPSameCoreContext;

static void* _ARPStressRoutine(void* pArg)
{
  S_ARPStressContext* pContext;
  S_NetBuffer*        pBuffer;
  uint32_t            i;
  ssize_t             retVal;

  pContext = (S_ARPStressContext*)pArg;
  for (i = 0; i < ARP_TEST_ITERATIONS; ++i)
  {
    pBuffer = NetBufferAllocate(pContext->pDevice, 16);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    pBuffer->length = sizeof(i);
    memcpy(pBuffer->pData, &i, sizeof(i));
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_PEER_IP,
                                     (i & 1U) != 0,
                                     false);
    if (retVal != (ssize_t)sizeof(i))
    {
      AtomicIncrement32(&pContext->failures);
      NetBufferFree(pBuffer);
    }
  }
  return NULL;
}

static S_NetBuffer* _ARPCreateFrame(S_NetworkDevice* pDevice,
                                    const uint16_t   kOpcode,
                                    const uint32_t   kSenderIp,
                                    const uint32_t   kTargetIp,
                                    const uint8_t*   kpSenderMAC)
{
  S_NetBuffer* pBuffer;
  uint8_t*     pARP;

  pBuffer = NetBufferAllocate(pDevice, 28);
  if (pBuffer != NULL)
  {
    pARP = pBuffer->pData;
    memset(pARP, 0, 28);
    pARP[0] = 0;
    pARP[1] = 1;
    pARP[2] = 0x08;
    pARP[3] = 0x00;
    pARP[4] = 6;
    pARP[5] = 4;
    pARP[6] = (uint8_t)(kOpcode >> 8);
    pARP[7] = (uint8_t)kOpcode;
    memcpy(pARP + 8, kpSenderMAC, 6);
    memcpy(pARP + 14, &kSenderIp, sizeof(kSenderIp));
    memcpy(pARP + 24, &kTargetIp, sizeof(kTargetIp));
    pBuffer->length = 28;
  }
  return pBuffer;
}

static void* _ARPSameCoreRoutine(void* pArg)
{
  S_ARPSameCoreContext* pContext;
  S_ARPSameCoreGroup*   pGroup;
  S_NetBuffer*          pBuffer;
  uint32_t              i;
  ssize_t               retVal;
  E_Return              error;

  pContext = (S_ARPSameCoreContext*)pArg;
  pGroup = pContext->pGroup;
  error = KernelSemaphorePost(pGroup->pReadySemaphore);
  if (error != NO_ERROR)
  {
    AtomicIncrement32(&pGroup->failures);
    return NULL;
  }
  error = KernelSemaphoreWait(pGroup->pStartSemaphore, INFINITE_TIME_VALUE);
  if (error != NO_ERROR)
  {
    AtomicIncrement32(&pGroup->failures);
    return NULL;
  }

  for (i = 0; i < ARP_TEST_SAME_CORE_ITERATIONS; ++i)
  {
    if ((i & 1U) == 0)
    {
      pBuffer = _ARPCreateFrame(pGroup->pDevice,
                                2,
                                ARP_TEST_PEER_IP,
                                pGroup->pDevice->ipv4Address,
                                sARPTestMACs[pContext->workerIndex % 4U]);
      if (pBuffer == NULL)
      {
        AtomicIncrement32(&pGroup->failures);
        continue;
      }
      ARPReceiveFrame(pBuffer);
    }
    else
    {
      pBuffer = NetBufferAllocate(pGroup->pDevice, 8);
      if (pBuffer == NULL)
      {
        AtomicIncrement32(&pGroup->failures);
        continue;
      }
      pBuffer->length = 8;
      retVal = ARPResolveTransmitFrame(pBuffer,
                                       ARP_TEST_PEER_IP,
                                       true,
                                       false);
      if (retVal != 8)
      {
        AtomicIncrement32(&pGroup->failures);
        NetBufferFree(pBuffer);
      }
    }
  }
  return NULL;
}

static void* _ARPTestRoutine(void* pArg)
{
  S_NetBuffer*       pBuffer;
  S_ARPStressContext stress[ARP_TEST_THREADS];
  S_KernelThread*    threads[ARP_TEST_THREADS];
  S_ARPSameCoreGroup sameCoreGroup;
  S_ARPSameCoreContext sameCoreContexts[ARP_TEST_SAME_CORE_THREADS];
  S_KernelThread*    sameCoreThreads[ARP_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore  startSemaphore;
  S_KernelSemaphore  readySemaphore;
  S_CPUMask          cpuMask;
  char               name[32] = "ARP_STRESS";
  char               sameCoreName[32] = "ARP_SAME_CORE";
  E_Return           error;
  ssize_t            retVal;
  uint32_t           i;
  uint32_t           cpuCount;
  uint32_t           createdThreads;
  uint32_t           txIndex;
  uint32_t           expectedSameCoreTx;
  uint32_t           failureCount;
  uint32_t           capturedIndex;
  uint32_t           capturedTxCount;
  uint32_t           pendingFlushFrameCount;
  void*              threadResult;
  bool               frameAllocated;
  bool               secondDeviceInitialized;
  bool               startSemaphoreInitialized;
  bool               readySemaphoreInitialized;
  bool               sameCoreStarted;
  bool               capturedMacValid;
  bool               capturedFrameValid;
  bool               macMatched;
  uint32_t           macIndex;

  (void)pArg;

  error = NetworkTestInitDevice(&sARPTestDevice, &sARPTestLink) ?
          NetworkTestRegisterDevice(&sARPTestDevice,
                                    &sARPTestLink,
                                    254,
                                    0,
                                    CPUGetId()) : ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_ARP_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ARP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  ARPProbe(&sARPTestDevice, ARP_TEST_PEER_IP);
  ARPAnnounce(&sARPTestDevice, sARPTestDevice.ipv4Address);
  TEST_POINT_ASSERT_UINT(TEST_ARP_PROBE_ANNOUNCE_ID,
                         sARPTestLink.txCount == 2,
                         2,
                         sARPTestLink.txCount,
                         TEST_ARP_ENABLED);

  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 1;
    ARPReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
    TEST_POINT_ASSERT_POINTER(TEST_ARP_MALFORMED_BUFFER_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ARP_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _ARPCreateFrame(&sARPTestDevice,
                            2,
                            ARP_TEST_PEER_IP,
                            sARPTestDevice.ipv4Address,
                            sARPTestMACs[0]);
  frameAllocated = pBuffer != NULL;
  if (pBuffer != NULL)
  {
    ARPReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
    TEST_POINT_ASSERT_POINTER(TEST_ARP_RECEIVE_BUFFER_ALLOC_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ARP_ENABLED);
    NetBufferFree(pBuffer);
  }
  TEST_POINT_ASSERT_POINTER(TEST_ARP_INITIAL_REPLY_ALLOC_ID,
                            frameAllocated,
                            0,
                            frameAllocated ? 1 : 0,
                            TEST_ARP_ENABLED);

  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_PEER_IP,
                                     true,
                                     false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ARP_INITIAL_CACHE_TRANSMIT_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ARP_INITIAL_CACHE_TX_COUNT_ID,
                         sARPTestLink.txCount == 3,
                         3,
                         sARPTestLink.txCount,
                         TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_ARP_INITIAL_CACHE_MAC_ID,
                          memcmp(sARPTestLink.lastFrame,
                                 sARPTestMACs[0],
                                 6) == 0,
                          sARPTestMACs[0][0],
                          sARPTestLink.lastFrame[0],
                          TEST_ARP_ENABLED);

  pBuffer = _ARPCreateFrame(&sARPTestDevice,
                            2,
                            ARP_TEST_PEER_IP,
                            sARPTestDevice.ipv4Address,
                            sARPTestMACs[1]);
  frameAllocated = pBuffer != NULL;
  if (pBuffer != NULL)
  {
    ARPReceiveFrame(pBuffer);
  }
  TEST_POINT_ASSERT_POINTER(TEST_ARP_UPDATE_REPLY_ALLOC_ID,
                            frameAllocated,
                            0,
                            frameAllocated ? 1 : 0,
                            TEST_ARP_ENABLED);

  txIndex = sARPTestLink.txCount;
  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_PEER_IP,
                                     true,
                                     false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ARP_UPDATED_CACHE_TRANSMIT_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ARP_UPDATED_CACHE_TX_COUNT_ID,
                         sARPTestLink.txCount == txIndex + 1U,
                         txIndex + 1U,
                         sARPTestLink.txCount,
                         TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_ARP_UPDATED_CACHE_MAC_ID,
                          memcmp(sARPTestLink.lastFrame,
                                 sARPTestMACs[1],
                                 6) == 0,
                          sARPTestMACs[1][0],
                          sARPTestLink.lastFrame[0],
                          TEST_ARP_ENABLED);

  secondDeviceInitialized =
    NetworkTestInitDevice(&sARPSecondDevice, &sARPSecondLink);
  sARPSecondDevice.ipv4Address = ARP_TEST_SECOND_DEVICE_IP;
  TEST_POINT_ASSERT_UINT(TEST_ARP_SECOND_DEVICE_INIT_ID,
                         secondDeviceInitialized,
                         1,
                         secondDeviceInitialized ? 1 : 0,
                         TEST_ARP_ENABLED);
  if (secondDeviceInitialized)
  {
    pBuffer = NetBufferAllocate(&sARPSecondDevice, 8);
    if (pBuffer != NULL)
    {
      pBuffer->length = 8;
      retVal = ARPResolveTransmitFrame(pBuffer,
                                       ARP_TEST_PEER_IP,
                                       true,
                                       false);
    }
    else
    {
      retVal = -1;
    }
    TEST_POINT_ASSERT_INT(TEST_ARP_SECOND_DEVICE_RESOLVE_ID,
                          retVal == 8,
                          8,
                          retVal,
                          TEST_ARP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ARP_SECOND_DEVICE_REQUEST_COUNT_ID,
                           sARPSecondLink.txCount == 1,
                           1,
                           sARPSecondLink.txCount,
                           TEST_ARP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ARP_SECOND_DEVICE_REQUEST_FRAME_ID,
                           sARPSecondLink.lastFrame[12] == 0x08 &&
                           sARPSecondLink.lastFrame[13] == 0x06 &&
                           memcmp(sARPSecondLink.lastFrame,
                                  "\xFF\xFF\xFF\xFF\xFF\xFF",
                                  6) == 0,
                           1,
                           sARPSecondLink.lastFrame[13] == 0x06,
                           TEST_ARP_ENABLED);

    pBuffer = _ARPCreateFrame(&sARPSecondDevice,
                              2,
                              ARP_TEST_PEER_IP,
                              sARPSecondDevice.ipv4Address,
                              sARPTestMACs[2]);
    frameAllocated = pBuffer != NULL;
    if (pBuffer != NULL)
    {
      ARPReceiveFrame(pBuffer);
    }
    TEST_POINT_ASSERT_POINTER(TEST_ARP_SECOND_DEVICE_REPLY_ALLOC_ID,
                              frameAllocated,
                              0,
                              frameAllocated ? 1 : 0,
                              TEST_ARP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ARP_PENDING_PACKET_FLUSH_ID,
                           sARPSecondLink.txCount == 2 &&
                           sARPSecondLink.lastFrame[12] == 0x08 &&
                           sARPSecondLink.lastFrame[13] == 0x00,
                           1,
                           sARPSecondLink.txCount == 2,
                           TEST_ARP_ENABLED);
    TEST_POINT_ASSERT_UBYTE(TEST_ARP_SECOND_DEVICE_CACHE_MAC_ID,
                            memcmp(sARPSecondLink.lastFrame,
                                   sARPTestMACs[2],
                                   6) == 0,
                            sARPTestMACs[2][0],
                            sARPSecondLink.lastFrame[0],
                            TEST_ARP_ENABLED);
  }

  retVal = ARPResolveTransmitFrame(NULL, ARP_TEST_PEER_IP, false, false);
  TEST_POINT_ASSERT_INT(TEST_ARP_NULL_TRANSMIT_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ARP_ENABLED);
  ARPProbe(NULL, ARP_TEST_PEER_IP);
  ARPAnnounce(&sARPTestDevice, 0);

  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  for (i = 0; i < ARP_TEST_THREADS; ++i)
  {
    stress[i].pDevice = &sARPTestDevice;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _ARPStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_ARP_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ARP_ENABLED);
    if (error != NO_ERROR)
    {
      break;
    }
    ++createdThreads;
  }
  for (i = 0; i < createdThreads; ++i)
  {
    error = JoinThread(threads[i], &threadResult);
    TEST_POINT_ASSERT_RCODE(TEST_ARP_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ARP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ARP_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_ARP_ENABLED);
  }

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  expectedSameCoreTx = 0;
  error = KernelSemaphoreInit(&startSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ARP_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ARP_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      sameCoreGroup.pDevice = &sARPTestDevice;
      sameCoreGroup.pStartSemaphore = &startSemaphore;
      sameCoreGroup.pReadySemaphore = &readySemaphore;
      sameCoreGroup.failures = 0;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      createdThreads = 0;
      for (i = 0; i < ARP_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreContexts[i].pGroup = &sameCoreGroup;
        sameCoreContexts[i].workerIndex = i;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _ARPSameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ARP_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ARP_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ARP_ENABLED);
      }
      sameCoreStarted = createdThreads == ARP_TEST_SAME_CORE_THREADS;
      expectedSameCoreTx = createdThreads *
                           (ARP_TEST_SAME_CORE_ITERATIONS / 2U);

      txIndex = sARPTestLink.txCount;
      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_ARP_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ARP_ENABLED);
      }
      failureCount = sameCoreGroup.failures;
      TEST_POINT_ASSERT_UINT(TEST_ARP_SAME_CORE_FAILURES_ID,
                             failureCount == 0,
                             0,
                             failureCount,
                             TEST_ARP_ENABLED);
      TEST_POINT_ASSERT_UINT(TEST_ARP_SAME_CORE_TX_COUNT_ID,
                             sARPTestLink.txCount == txIndex +
                                                    expectedSameCoreTx,
                             txIndex + expectedSameCoreTx,
                             sARPTestLink.txCount,
                             TEST_ARP_ENABLED);
      TEST_POINT_ASSERT_UINT(TEST_ARP_SAME_CORE_THREAD_COUNT_ID,
                             sameCoreStarted,
                             1,
                             sameCoreStarted ? 1 : 0,
                             TEST_ARP_ENABLED);

      capturedFrameValid = true;
      capturedMacValid = true;
      for (capturedIndex = txIndex;
           capturedIndex < sARPTestLink.txCount &&
           capturedIndex < NETWORK_TEST_MAX_TX_PACKETS;
           ++capturedIndex)
      {
        pBuffer = sARPTestLink.transmittedBuffers[capturedIndex];
        if (pBuffer == NULL || pBuffer->length < 14 ||
            pBuffer->pData[12] != 0x08 ||
            pBuffer->pData[13] != 0x00)
        {
          capturedFrameValid = false;
          continue;
        }

        macMatched = false;
        for (macIndex = 0; macIndex < 4; ++macIndex)
        {
          if (memcmp(pBuffer->pData, sARPTestMACs[macIndex], 6) == 0)
          {
            macMatched = true;
            break;
          }
        }
        if (macMatched == false)
        {
          capturedMacValid = false;
        }
      }
      TEST_POINT_ASSERT_UINT(TEST_ARP_SAME_CORE_FRAME_TYPE_ID,
                             capturedFrameValid,
                             1,
                             capturedFrameValid ? 1 : 0,
                             TEST_ARP_ENABLED);
      TEST_POINT_ASSERT_UINT(TEST_ARP_SAME_CORE_FRAME_MAC_ID,
                             capturedMacValid,
                             1,
                             capturedMacValid ? 1 : 0,
                             TEST_ARP_ENABLED);

      pBuffer = _ARPCreateFrame(&sARPTestDevice,
                                2,
                                ARP_TEST_PEER_IP,
                                sARPTestDevice.ipv4Address,
                                sARPTestMACs[3]);
      frameAllocated = pBuffer != NULL;
      if (pBuffer != NULL)
      {
        ARPReceiveFrame(pBuffer);
      }
      TEST_POINT_ASSERT_POINTER(TEST_ARP_FINAL_UPDATE_REPLY_ALLOC_ID,
                                frameAllocated,
                                0,
                                frameAllocated ? 1 : 0,
                                TEST_ARP_ENABLED);
      txIndex = sARPTestLink.txCount;
      pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
      if (pBuffer != NULL)
      {
        pBuffer->length = 8;
        retVal = ARPResolveTransmitFrame(pBuffer,
                                         ARP_TEST_PEER_IP,
                                         true,
                                         false);
      }
      else
      {
        retVal = -1;
      }
      TEST_POINT_ASSERT_INT(TEST_ARP_FINAL_CACHE_TRANSMIT_ID,
                            retVal == 8,
                            8,
                            retVal,
                            TEST_ARP_ENABLED);
      TEST_POINT_ASSERT_UINT(TEST_ARP_FINAL_CACHE_MAC_ID,
                             sARPTestLink.txCount == txIndex + 1U &&
                             memcmp(sARPTestLink.lastFrame,
                                    sARPTestMACs[3],
                                    6) == 0,
                             1,
                             sARPTestLink.txCount == txIndex + 1U,
                             TEST_ARP_ENABLED);
    }
  }

  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ARP_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ARP_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ARP_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ARP_ENABLED);
  }

  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_UNRESOLVED_IP,
                                     true,
                                     false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ARP_INCOMPLETE_INITIAL_TX_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_ARP_ENABLED);
  txIndex = sARPTestLink.txCount;
  SleepNs(7000000000ULL, NULL);
  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_UNRESOLVED_IP,
                                     true,
                                     false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ARP_INCOMPLETE_RETRY_TX_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ARP_INCOMPLETE_RETRY_FRAME_ID,
                         sARPTestLink.txCount > txIndex &&
                         sARPTestLink.lastFrame[12] == 0x08 &&
                         sARPTestLink.lastFrame[13] == 0x06,
                         1,
                         sARPTestLink.txCount > txIndex,
                         TEST_ARP_ENABLED);

  pBuffer = NetBufferAllocate(&sARPTestDevice, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = ARPResolveTransmitFrame(pBuffer,
                                     ARP_TEST_PENDING_FLUSH_IP,
                                     true,
                                     false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ARP_PENDING_FLUSH_QUEUE_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_ARP_ENABLED);
  if (retVal < 0 && pBuffer != NULL)
  {
    NetBufferFree(pBuffer);
  }

  txIndex = sARPTestLink.txCount;
  pBuffer = _ARPCreateFrame(&sARPTestDevice,
                            2,
                            ARP_TEST_PENDING_FLUSH_IP,
                            sARPTestDevice.ipv4Address,
                            sARPTestMACs[0]);
  frameAllocated = pBuffer != NULL;
  if (pBuffer != NULL)
  {
    ARPReceiveFrame(pBuffer);
  }
  pendingFlushFrameCount = 0;
  SpinlockAcquire(&sARPTestLink.captureLock);
  capturedTxCount = sARPTestLink.txCount;
  for (capturedIndex = txIndex;
       capturedIndex < capturedTxCount &&
       capturedIndex < NETWORK_TEST_MAX_TX_PACKETS;
       ++capturedIndex)
  {
    pBuffer = sARPTestLink.transmittedBuffers[capturedIndex];
    if (pBuffer != NULL &&
        pBuffer->length >= 14 &&
        pBuffer->pData[12] == 0x08 &&
        pBuffer->pData[13] == 0x00)
    {
      ++pendingFlushFrameCount;
    }
  }
  SpinlockRelease(&sARPTestLink.captureLock);
  TEST_POINT_ASSERT_POINTER(TEST_ARP_INCOMPLETE_REPLY_ALLOC_ID,
                            frameAllocated,
                            0,
                            frameAllocated ? 1 : 0,
                            TEST_ARP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ARP_INCOMPLETE_PENDING_FLUSH_ID,
                         pendingFlushFrameCount == 1U,
                         1,
                         pendingFlushFrameCount,
                         TEST_ARP_ENABLED);

  NetworkTestDisableRoute(&sARPTestDevice);
  NetworkTestDrainLink(&sARPTestLink);
  if (secondDeviceInitialized)
  {
    NetworkTestDrainLink(&sARPSecondLink);
  }
  TEST_FRAMEWORK_END();
  return NULL;
}

void ARPTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "ARP_TEST";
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
                       _ARPTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_ARP_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ARP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
