#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_ETHERNET_ENABLED

#include <CPU.h>
#include <errno.h>
#include <CPUSet.h>
#include <Ethernet.h>
#include <KernelError.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TimerManager.h>
#include <TestFramework.h>

#define ETHERNET_TEST_THREADS 4U
#define ETHERNET_TEST_ITERATIONS 128U
#define ETHERNET_TEST_SAME_CORE_THREADS 8U
#define ETHERNET_TEST_SAME_CORE_ITERATIONS 64U

#include <NetworkTestHelpers.h>

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic      failures;
  uint32_t         iterations;
} S_EthernetStressContext;

typedef struct
{
  S_EthernetStressContext* pStress;
  S_KernelSemaphore*       pStartSemaphore;
  S_KernelSemaphore*       pReadySemaphore;
} S_EthernetSameCoreContext;

static ssize_t _EthernetTestFailSend(S_NetworkDevice* pDevice,
                                     S_NetBuffer*     pBuffer,
                                     const bool       kIsLastOfBurst,
                                     const bool       kIsBlocking)
{
  (void)pDevice;
  (void)pBuffer;
  (void)kIsLastOfBurst;
  (void)kIsBlocking;
  return -EIO;
}

static void* _EthernetStressRoutine(void* pArg)
{
  S_EthernetStressContext* pContext;
  S_NetBuffer*             pBuffer;
  const uint8_t            dstMAC[ETH_ADDR_LEN] = {0x02, 1, 2, 3, 4, 5};
  uint32_t                 i;
  ssize_t                  retVal;

  pContext = (S_EthernetStressContext*)pArg;
  for (i = 0; i < pContext->iterations; ++i)
  {
    pBuffer = NetBufferAllocate(pContext->pDevice, 32);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    pBuffer->length = sizeof(i);
    memcpy(pBuffer->pData, &i, sizeof(i));
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   (i & 1U) != 0,
                                   false);
    if (retVal < (ssize_t)ETH_HEADER_LEN)
    {
      AtomicIncrement32(&pContext->failures);
      NetBufferFree(pBuffer);
    }
  }
  return NULL;
}

static void* _EthernetSameCoreRoutine(void* pArg)
{
  S_EthernetSameCoreContext* pContext;
  E_Return                   error;

  pContext = (S_EthernetSameCoreContext*)pArg;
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

  return _EthernetStressRoutine(pContext->pStress);
}

static void* _EthernetTestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice   device;
  S_NetBuffer*           pBuffer;
  uint8_t                dstMAC[ETH_ADDR_LEN] = {0, 1, 2, 3, 4, 5};
  uint8_t                broadcastMAC[ETH_ADDR_LEN];
  uint8_t                foreignMAC[ETH_ADDR_LEN] = {0x02, 6, 7, 8, 9, 10};
  uint8_t                multicastMAC[ETH_ADDR_LEN] = {0x01, 0, 0, 0, 0, 1};
  uint8_t                unpackedMAC[ETH_ADDR_LEN];
  uint8_t*               pOriginalData;
  uint8_t                payload[ETH_MTU - ETH_HEADER_LEN];
  uint8_t                minPayload[ETH_MIN_FRAME_LEN - ETH_HEADER_LEN];
  uint16_t               etherTypes[] = {ETH_TYPE_IPV6, ETH_TYPE_VLAN};
  S_EthernetStressContext stress[ETHERNET_TEST_THREADS];
  S_KernelThread*        threads[ETHERNET_TEST_THREADS];
  S_EthernetStressContext sameCoreStress[ETHERNET_TEST_SAME_CORE_THREADS];
  S_EthernetSameCoreContext sameCoreContexts[ETHERNET_TEST_SAME_CORE_THREADS];
  S_KernelThread*        sameCoreThreads[ETHERNET_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore      startSemaphore;
  S_KernelSemaphore      readySemaphore;
  S_CPUMask              cpuMask;
  char                   name[32] = "ETH_STRESS";
  char                   sameCoreName[32] = "ETH_SAME_CORE";
  E_Return               error;
  ssize_t                retVal;
  uint32_t               i;
  uint32_t               cpuCount;
  uint32_t               createdThreads;
  uint32_t               capturedIndex;
  uint32_t               expectedTxCount;
  uint32_t               cleanupIndex;
  void*                  threadResult;
  bool                   startSemaphoreInitialized;
  bool                   readySemaphoreInitialized;
  bool                   capturedFramesValid;
  bool                   sameCoreStarted;

  (void)pArg;
  memset(broadcastMAC, 0xFF, sizeof(broadcastMAC));
  UnpackMACAddress(0x050403020100ULL, unpackedMAC);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_UNPACK_MAC_ID,
                         memcmp(unpackedMAC, dstMAC, ETH_ADDR_LEN) == 0,
                         1,
                         memcmp(unpackedMAC, dstMAC, ETH_ADDR_LEN) == 0,
                         TEST_ETHERNET_ENABLED);
  UnpackMACAddress(0x060504030201ULL, unpackedMAC);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_UNICAST_ADDRESS_ID,
                         EthernetIsAddressMulticast(dstMAC) == false,
                         0,
                         EthernetIsAddressMulticast(dstMAC),
                         TEST_ETHERNET_ENABLED);
  dstMAC[0] = 0x03;
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_MULTICAST_ADDRESS_ID,
                         EthernetIsAddressMulticast(dstMAC),
                         1,
                         EthernetIsAddressMulticast(dstMAC),
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_BROADCAST_ADDRESS_ID,
                         EthernetIsAddressBroadcast(broadcastMAC),
                         1,
                         EthernetIsAddressBroadcast(broadcastMAC),
                         TEST_ETHERNET_ENABLED);

  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device,
                                   &link,
                                   254,
                                   1,
                                   CPUGetId()) : ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ETHERNET_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  pBuffer = NetBufferAllocate(&device, 16);
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, "test", 4);
    pBuffer->length = 4;
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   true,
                                   false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ETHERNET_SHORT_TRANSMIT_ID,
                        retVal == ETH_MIN_FRAME_LEN,
                        ETH_MIN_FRAME_LEN,
                        retVal,
                        TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_MIN_FRAME_LENGTH_ID,
                         link.lastFrameLength == ETH_MIN_FRAME_LEN,
                         ETH_MIN_FRAME_LEN,
                         link.lastFrameLength,
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_DESTINATION_MAC_ID,
                         memcmp(link.lastFrame, dstMAC, ETH_ADDR_LEN) == 0,
                         1,
                         memcmp(link.lastFrame, dstMAC, ETH_ADDR_LEN) == 0,
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_IPV4_TYPE_ID,
                         link.lastFrame[12] == 0x08 &&
                           link.lastFrame[13] == 0x00,
                         1,
                         link.lastFrame[12] == 0x08 &&
                           link.lastFrame[13] == 0x00,
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_SOURCE_MAC_ID,
                         memcmp(link.lastFrame + ETH_ADDR_LEN,
                                unpackedMAC,
                                ETH_ADDR_LEN) == 0,
                         1,
                         memcmp(link.lastFrame + ETH_ADDR_LEN,
                                unpackedMAC,
                                ETH_ADDR_LEN) == 0,
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_PAYLOAD_ID,
                         memcmp(link.lastFrame + ETH_HEADER_LEN,
                                "test",
                                4) == 0,
                         1,
                         memcmp(link.lastFrame + ETH_HEADER_LEN,
                                "test",
                                4) == 0,
                         TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_PADDING_ID,
                         memcmp(link.lastFrame + ETH_HEADER_LEN + 4,
                                (uint8_t[ETH_MIN_FRAME_LEN -
                                         ETH_HEADER_LEN - 4]){0},
                                ETH_MIN_FRAME_LEN - ETH_HEADER_LEN - 4) == 0,
                         1,
                         memcmp(link.lastFrame + ETH_HEADER_LEN + 4,
                                (uint8_t[ETH_MIN_FRAME_LEN -
                                         ETH_HEADER_LEN - 4]){0},
                                ETH_MIN_FRAME_LEN - ETH_HEADER_LEN - 4) == 0,
                         TEST_ETHERNET_ENABLED);

  memset(payload, 0xA5, sizeof(payload));
  pBuffer = NetBufferAllocate(&device, sizeof(payload));
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, payload, sizeof(payload));
    pBuffer->length = sizeof(payload);
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   true,
                                   false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ETHERNET_MTU_TRANSMIT_ID,
                        retVal == ETH_MTU,
                        ETH_MTU,
                        retVal,
                        TEST_ETHERNET_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_MTU_PAYLOAD_ID,
                         link.lastFrameLength == ETH_MTU &&
                           memcmp(link.lastFrame + ETH_HEADER_LEN,
                                  payload,
                                  sizeof(payload)) == 0,
                         1,
                         link.lastFrameLength == ETH_MTU,
                         TEST_ETHERNET_ENABLED);

  memset(minPayload, 0x5A, sizeof(minPayload));
  pBuffer = NetBufferAllocate(&device, sizeof(minPayload));
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, minPayload, sizeof(minPayload));
    pBuffer->length = sizeof(minPayload);
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   true,
                                   false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_ETHERNET_MIN_PAYLOAD_TRANSMIT_ID,
                        retVal == ETH_MIN_FRAME_LEN,
                        ETH_MIN_FRAME_LEN,
                        retVal,
                        TEST_ETHERNET_ENABLED);

  pBuffer = NetBufferAllocate(&device, 4);
  if (pBuffer != NULL)
  {
    pBuffer->length = 4;
    pOriginalData = pBuffer->pData;
    device.operations.pSend = _EthernetTestFailSend;
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   true,
                                   false);
    device.operations.pSend = NetworkTestSend;
    TEST_POINT_ASSERT_INT(TEST_ETHERNET_SEND_ERROR_RESTORE_ID,
                          retVal == -EIO &&
                            pBuffer->pData == pOriginalData &&
                            pBuffer->length == 4,
                          -EIO,
                          retVal,
                          TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = NetBufferAllocate(&device, 4);
  if (pBuffer != NULL)
  {
    pBuffer->length = 4;
    pBuffer->pData = pBuffer->pHead + ETH_HEADER_LEN - 1;
    retVal = EthernetTransmitFrame(pBuffer,
                                   dstMAC,
                                   ETH_TYPE_IPV4,
                                   true,
                                   false);
    TEST_POINT_ASSERT_INT(TEST_ETHERNET_INSUFFICIENT_HEADROOM_ID,
                          retVal == -ENOMEM,
                          -ENOMEM,
                          retVal,
                          TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }
  retVal = EthernetTransmitFrame(NULL,
                                dstMAC,
                                ETH_TYPE_IPV4,
                                true,
                                false);
  TEST_POINT_ASSERT_INT(TEST_ETHERNET_NULL_TRANSMIT_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ETHERNET_ENABLED);

  pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, broadcastMAC, ETH_ADDR_LEN);
    memcpy(pBuffer->pData + ETH_ADDR_LEN, unpackedMAC, ETH_ADDR_LEN);
    pBuffer->pData[12] = 0x88;
    pBuffer->pData[13] = 0xB5;
    pBuffer->length = ETH_HEADER_LEN;
    EthernetReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_ETHERNET_UNKNOWN_TYPE_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }
  EthernetReceiveFrame(NULL);

  pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN - 1);
  if (pBuffer != NULL)
  {
    pBuffer->length = ETH_HEADER_LEN - 1;
    EthernetReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_ETHERNET_SHORT_FRAME_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, foreignMAC, ETH_ADDR_LEN);
    memset(pBuffer->pData + ETH_ADDR_LEN, 0x22, ETH_ADDR_LEN);
    pBuffer->pData[12] = 0x88;
    pBuffer->pData[13] = 0xB5;
    pBuffer->length = ETH_HEADER_LEN;
    EthernetReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_ETHERNET_FOREIGN_MAC_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }

  for (i = 0; i < sizeof(etherTypes) / sizeof(etherTypes[0]); ++i)
  {
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    if (pBuffer != NULL)
    {
      memcpy(pBuffer->pData, broadcastMAC, ETH_ADDR_LEN);
      memcpy(pBuffer->pData + ETH_ADDR_LEN, unpackedMAC, ETH_ADDR_LEN);
      pBuffer->pData[12] = (uint8_t)(etherTypes[i] >> 8);
      pBuffer->pData[13] = (uint8_t)etherTypes[i];
      pBuffer->length = ETH_HEADER_LEN;
      EthernetReceiveFrame(pBuffer);
    }
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_ETHERNET_UNSUPPORTED_TYPE_RX_ID(i),
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, multicastMAC, ETH_ADDR_LEN);
    memcpy(pBuffer->pData + ETH_ADDR_LEN, unpackedMAC, ETH_ADDR_LEN);
    pBuffer->pData[12] = 0x88;
    pBuffer->pData[13] = 0xB5;
    pBuffer->length = ETH_HEADER_LEN;
    EthernetReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, ETH_HEADER_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_ETHERNET_MULTICAST_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ETHERNET_ENABLED);
    NetBufferFree(pBuffer);
  }

  NetworkTestDrainLink(&link);
  link.txCount = 0;
  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  for (i = 0; i < ETHERNET_TEST_THREADS; ++i)
  {
    stress[i].pDevice = &device;
    stress[i].iterations = ETHERNET_TEST_ITERATIONS;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _EthernetStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ETHERNET_ENABLED);
    if (error != NO_ERROR)
    {
      for (cleanupIndex = 0; cleanupIndex < createdThreads; ++cleanupIndex)
      {
        (void)JoinThread(threads[cleanupIndex], &threadResult);
      }
      NetworkTestDisableRoute(&device);
      NetworkTestDrainLink(&link);
      TEST_FRAMEWORK_END();
      return NULL;
    }
    ++createdThreads;
  }
  for (i = 0; i < createdThreads; ++i)
  {
    error = JoinThread(threads[i], &threadResult);
    TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ETHERNET_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ETHERNET_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_ETHERNET_ENABLED);
  }
  expectedTxCount = ETHERNET_TEST_THREADS * ETHERNET_TEST_ITERATIONS;
  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_STRESS_TX_COUNT_ID,
                         link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_ETHERNET_ENABLED);

  NetworkTestDrainLink(&link);
  link.txCount = 0;

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  expectedTxCount = 0;
  error = KernelSemaphoreInit(&startSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ETHERNET_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ETHERNET_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      createdThreads = 0;
      for (i = 0; i < ETHERNET_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreStress[i].pDevice = &device;
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].iterations =
          ETHERNET_TEST_SAME_CORE_ITERATIONS;
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _EthernetSameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ETHERNET_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ETHERNET_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ETHERNET_ENABLED);
      }
      sameCoreStarted = createdThreads == ETHERNET_TEST_SAME_CORE_THREADS;
      expectedTxCount = createdThreads *
                        ETHERNET_TEST_SAME_CORE_ITERATIONS;

      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ETHERNET_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_ETHERNET_SAME_CORE_THREAD_FAILURES_ID(i),
                               sameCoreStress[i].failures == 0,
                               0,
                               sameCoreStress[i].failures,
                               TEST_ETHERNET_ENABLED);
      }

      TEST_POINT_ASSERT_UINT(TEST_ETHERNET_SAME_CORE_TX_COUNT_ID,
                             link.txCount == expectedTxCount,
                             expectedTxCount,
                             link.txCount,
                             TEST_ETHERNET_ENABLED);
      capturedFramesValid = true;
      for (capturedIndex = 0;
           capturedIndex < link.txCount &&
           capturedIndex < NETWORK_TEST_MAX_TX_PACKETS;
           ++capturedIndex)
      {
        pBuffer = link.transmittedBuffers[capturedIndex];
        if (pBuffer == NULL ||
            pBuffer->length < ETH_HEADER_LEN ||
            pBuffer->pData[12] != 0x08 ||
            pBuffer->pData[13] != 0x00)
        {
          capturedFramesValid = false;
        }
      }
      TEST_POINT_ASSERT_UINT(TEST_ETHERNET_SAME_CORE_FRAME_VALID_ID,
                             capturedFramesValid,
                             1,
                             capturedFramesValid ? 1 : 0,
                             TEST_ETHERNET_ENABLED);
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_ETHERNET_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_ETHERNET_ENABLED);
  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ETHERNET_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ETHERNET_ENABLED);
  }

  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void EthernetTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "ETH_TEST";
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
                       _EthernetTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_ETHERNET_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ETHERNET_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
