#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_NETMANAGER_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <Critical.h>
#include <Ethernet.h>
#include <errno.h>
#include <FastQueue.h>
#include <IOCTL.h>
#include <IPv4.h>
#include <KernelError.h>
#include <NetManager.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>
#include <string.h>

#define NETMANAGER_TEST_THREADS 4U
#define NETMANAGER_TEST_ITERATIONS 128U
#define NETMANAGER_TEST_SAME_CORE_THREADS 8U
#define NETMANAGER_TEST_SAME_CORE_ITERATIONS 64U
#define NETMANAGER_TEST_ASYNC_TIMEOUT_NS 1000000000ULL
#define NETMANAGER_SEND_MODE_NORMAL 0U
#define NETMANAGER_SEND_MODE_EAGAIN 1U
#define NETMANAGER_SEND_MODE_ERROR 2U

#include <NetworkTestHelpers.h>

typedef struct
{
  S_KernelSemaphore* pSemaphore;
  T_U32Atomic        executionCount;
} S_NetManagerTaskContext;

typedef struct
{
  S_NetBuffer* pBuffer;
  ssize_t      result;
} S_NetManagerTransmitContext;

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic failures;
  uint32_t         workerIndex;
  uint32_t         iterations;
} S_NetManagerStressContext;

typedef struct
{
  S_NetManagerStressContext* pStress;
  S_KernelSemaphore*         pStartSemaphore;
  S_KernelSemaphore*         pReadySemaphore;
} S_NetManagerSameCoreContext;

static E_Return           sNetManagerUplinkResult;
static E_Return           sNetManagerDownlinkResult;
static ssize_t            sNetManagerControlResult;
static uint32_t           sNetManagerControlCommand;
static void*              spNetManagerControlArgument;
static S_KernelSemaphore* spNetManagerInterruptSemaphore;
static S_KernelSemaphore* spNetManagerSendSemaphore;
static T_U32Atomic        sNetManagerNextSendMode;
static T_U32Atomic        sNetManagerSendCalls;
static T_U32Atomic        sNetManagerInterruptCalls;

static E_Return _NetManagerTestUp(S_NetworkDevice* pDevice)
{
  (void)pDevice;
  return sNetManagerUplinkResult;
}

static E_Return _NetManagerTestDown(S_NetworkDevice* pDevice)
{
  (void)pDevice;
  return sNetManagerDownlinkResult;
}

static ssize_t _NetManagerTestControl(S_NetworkDevice* pDevice,
                                      const uint32_t   kCommand,
                                      void*            pArg)
{
  (void)pDevice;
  sNetManagerControlCommand = kCommand;
  spNetManagerControlArgument = pArg;
  return sNetManagerControlResult;
}

static ssize_t _NetManagerTestSend(S_NetworkDevice* pDevice,
                                   S_NetBuffer*     pBuffer,
                                   const bool       kIsLastOfBurst,
                                   const bool       kIsBlocking)
{
  uint32_t sendMode;

  AtomicIncrement32(&sNetManagerSendCalls);
  sendMode = AtomicExchange32(&sNetManagerNextSendMode,
                              NETMANAGER_SEND_MODE_NORMAL);
  if (sendMode == NETMANAGER_SEND_MODE_EAGAIN)
  {
    if (spNetManagerSendSemaphore != NULL)
    {
      (void)KernelSemaphorePost(spNetManagerSendSemaphore);
    }
    return -EAGAIN;
  }
  if (sendMode == NETMANAGER_SEND_MODE_ERROR)
  {
    return -EIO;
  }

  return NetworkTestSend(pDevice, pBuffer, kIsLastOfBurst, kIsBlocking);
}

static void _NetManagerTestInterrupt(void* pDriverData,
                                    const uint32_t kQueueIdx)
{
  (void)pDriverData;
  (void)kQueueIdx;
  AtomicIncrement32(&sNetManagerInterruptCalls);
  if (spNetManagerInterruptSemaphore != NULL)
  {
    (void)KernelSemaphorePost(spNetManagerInterruptSemaphore);
  }
}

static void _NetManagerPeriodicTestTask(void* pArg)
{
  S_NetManagerTaskContext* pContext;

  pContext = (S_NetManagerTaskContext*)pArg;
  AtomicIncrement32(&pContext->executionCount);
  (void)KernelSemaphorePost(pContext->pSemaphore);
}

static void* _NetManagerTransmitRoutine(void* pArg)
{
  S_NetManagerTransmitContext* pContext;

  pContext = (S_NetManagerTransmitContext*)pArg;
  pContext->result = NetManagerTransmitPacket(pContext->pBuffer, true, true);
  return NULL;
}

static void* _NetManagerStressRoutine(void* pArg)
{
  S_NetManagerStressContext* pContext;
  S_NetworkFragmentList*     pFragments;
  S_NetBuffer*               pBuffer;
  uint32_t                   iteration;
  uint32_t                   i;
  ssize_t                    retVal;

  pContext = (S_NetManagerStressContext*)pArg;
  for (i = 0; i < pContext->iterations; ++i)
  {
    pFragments = NetManagerAllocateFragmentList();
    if (pFragments == NULL)
    {
      AtomicIncrement32(&pContext->failures);
    }
    else
    {
      pFragments->fragmentCount = 0;
      NetManagerFreeFragmentList(pFragments, NULL);
    }

    if (IPV4GetRouteDevice(pContext->pDevice->ipv4Address) !=
        pContext->pDevice)
    {
      AtomicIncrement32(&pContext->failures);
    }

    pBuffer = NetBufferAllocate(pContext->pDevice, 8);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
    }
    else
    {
      pBuffer->pData[0] = 0xA5;
      pBuffer->pData[1] = (uint8_t)pContext->workerIndex;
      iteration = i;
      memcpy(pBuffer->pData + 2, &iteration, sizeof(iteration));
      pBuffer->pData[6] = 0x5A;
      pBuffer->pData[7] = 0xC3;
      pBuffer->length = 8;
      retVal = NetManagerTransmitPacket(pBuffer, true, false);
      if (retVal != 8)
      {
        AtomicIncrement32(&pContext->failures);
        NetBufferFree(pBuffer);
      }
    }

    NetManagerSubmitTask(pContext->pDevice);
  }
  return NULL;
}

static void* _NetManagerSameCoreStressRoutine(void* pArg)
{
  S_NetManagerSameCoreContext* pContext;
  E_Return                     error;

  pContext = (S_NetManagerSameCoreContext*)pArg;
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

  return _NetManagerStressRoutine(pContext->pStress);
}

static bool _NetManagerStressBuffersValid(S_NetworkTestLink* pLink,
                                         const uint32_t     kExpectedCount,
                                         const uint32_t     kFirstWorker,
                                         const uint32_t     kWorkerCount,
                                         const uint32_t     kIterations)
{
  S_NetBuffer* pBuffer;
  uint32_t     i;
  uint32_t     iteration;
  uint32_t     txCount;
  uint32_t     worker;
  uint32_t     workerIndex;
  uint8_t      seen[NETMANAGER_TEST_THREADS +
                    NETMANAGER_TEST_SAME_CORE_THREADS]
                   [NETMANAGER_TEST_ITERATIONS];

  memset(seen, 0, sizeof(seen));
  txCount = pLink->txCount;
  if (txCount != kExpectedCount ||
      txCount > NETWORK_TEST_MAX_TX_PACKETS)
  {
    return false;
  }

  for (i = 0; i < txCount; ++i)
  {
    pBuffer = pLink->transmittedBuffers[i];
    if (pBuffer == NULL ||
        pBuffer->pData == NULL ||
        pBuffer->length != 8 ||
        pBuffer->pData[0] != 0xA5 ||
        (uint32_t)pBuffer->pData[1] < kFirstWorker ||
        (uint32_t)pBuffer->pData[1] >= kFirstWorker + kWorkerCount ||
        pBuffer->pData[6] != 0x5A ||
        pBuffer->pData[7] != 0xC3)
    {
      return false;
    }

    memcpy(&iteration, pBuffer->pData + 2, sizeof(iteration));
    workerIndex = pBuffer->pData[1];
    if (iteration >= kIterations ||
        workerIndex >= NETMANAGER_TEST_THREADS +
                         NETMANAGER_TEST_SAME_CORE_THREADS ||
        seen[workerIndex][iteration] != 0)
    {
      return false;
    }
    seen[workerIndex][iteration] = 1;
  }

  for (worker = kFirstWorker; worker < kFirstWorker + kWorkerCount; ++worker)
  {
    for (iteration = 0; iteration < kIterations; ++iteration)
    {
      if (seen[worker][iteration] == 0)
      {
        return false;
      }
    }
  }

  return true;
}

static void* _NetManagerTestRoutine(void* pArg)
{
  static S_NetworkTestLink   link;
  static S_NetworkDevice     device;
  S_NetworkFragmentList*     pFragments;
  S_NetworkPacketBuffer      packetBuffer;
  S_NetworkPacketBuffer      pooledBuffers[NET_MGR_MAX_FRAGMENT_COUNT];
  S_NetBuffer*               pBuffer;
  S_NetBuffer*               pCompletionBuffer;
  S_NetManagerStressContext  stress[NETMANAGER_TEST_THREADS];
  S_KernelThread*            threads[NETMANAGER_TEST_THREADS];
  S_KernelThread*            transmitThread;
  S_CPUMask                  cpuMask;
  S_KernelSemaphore          interruptSemaphore;
  S_KernelSemaphore          periodicSemaphore;
  S_KernelSemaphore          sendSemaphore;
  S_NetManagerTaskContext    taskContext;
  S_NetManagerTransmitContext transmitContext;
  char                       name[32] = "NETMGR_STRESS";
  char                       transmitName[32] = "NETMGR_TXWAIT";
  char                       sameCoreName[32] = "NETMGR_SAME_CORE";
  char                       interfacePath[NET_MGR_IFACE_NAME_MAX_LENGTH + 16];
  char                       invalidInterfacePath[NET_MGR_IFACE_NAME_MAX_LENGTH + 24];
  uint8_t                    vfsWriteData[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  uint32_t                   controlArgument = 0x12345678U;
  const char                 interfacePrefix[] = "/dev/net/";
  const char                 invalidSuffix[] = "/unexpected";
  E_Return                   error;
  ssize_t                    retVal;
  int32_t                    fileDescriptor;
  T_NetManagerTaskHandle     taskHandle;
  S_NetworkDevice*           pRouteDevice;
  uint32_t                   i;
  uint32_t                   cpuCount;
  uint32_t                   initialSendCalls;
  uint32_t                   poppedCount;
  uint32_t                   waitingThreadCount;
  size_t                     interfacePathLength;
  bool                       queueWasEmpty;
  bool                       periodicSemaphoreInitialized;
  bool                       sendSemaphoreInitialized;
  bool                       startSemaphoreInitialized;
  bool                       readySemaphoreInitialized;
  bool                       sameCoreStarted;
  bool                       rxFrameSubmitted;
  bool                       stressBuffersValid;
  void*                      threadResult;
  S_NetManagerStressContext  sameCoreStress[NETMANAGER_TEST_SAME_CORE_THREADS];
  S_NetManagerSameCoreContext sameCoreContexts[NETMANAGER_TEST_SAME_CORE_THREADS];
  S_KernelThread*            sameCoreThreads[NETMANAGER_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore          startSemaphore;
  S_KernelSemaphore          readySemaphore;
  uint32_t                   createdThreads;
  uint32_t                   cleanupIndex;
  uint32_t                   expectedTxCount;
  uint32_t                   initialInterruptCalls;

  (void)pArg;
  error = NetworkTestInitDevice(&device, &link) ? NO_ERROR :
                                                   ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }
  sNetManagerUplinkResult = NO_ERROR;
  sNetManagerDownlinkResult = NO_ERROR;
  sNetManagerControlResult = 0;
  sNetManagerControlCommand = 0;
  spNetManagerControlArgument = NULL;
  spNetManagerInterruptSemaphore = NULL;
  spNetManagerSendSemaphore = NULL;
  AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_NORMAL);
  AtomicExchange32(&sNetManagerSendCalls, 0);
  AtomicExchange32(&sNetManagerInterruptCalls, 0);

  error = NetManagerRegisterDevice(NULL,
                                   _NetManagerTestDown,
                                   _NetManagerTestSend,
                                   _NetManagerTestControl,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   &device,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_NULL_UPLINK_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_NETMANAGER_ENABLED);

  error = NetManagerRegisterDevice(_NetManagerTestUp,
                                   NULL,
                                   _NetManagerTestSend,
                                   _NetManagerTestControl,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   &device,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_NULL_DOWNLINK_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_NETMANAGER_ENABLED);

  error = NetManagerRegisterDevice(_NetManagerTestUp,
                                   _NetManagerTestDown,
                                   NULL,
                                   _NetManagerTestControl,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   &device,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_NULL_SEND_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_NETMANAGER_ENABLED);

  error = NetManagerRegisterDevice(_NetManagerTestUp,
                                   _NetManagerTestDown,
                                   _NetManagerTestSend,
                                   NULL,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   &device,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_NULL_CONTROL_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_NETMANAGER_ENABLED);

  error = NetManagerRegisterDevice(_NetManagerTestUp,
                                   _NetManagerTestDown,
                                   _NetManagerTestSend,
                                   _NetManagerTestControl,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   NULL,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_NULL_DEVICE_ID,
                          error == ERR_INVALID_PARAMETER,
                          ERR_INVALID_PARAMETER,
                          error,
                          TEST_NETMANAGER_ENABLED);

  KQueueDestroy(&device.pTxWaitingQueue);
  device.pTxWaitingQueue = NULL;
  error = NetManagerRegisterDevice(_NetManagerTestUp,
                                   _NetManagerTestDown,
                                   _NetManagerTestSend,
                                   _NetManagerTestControl,
                                   _NetManagerTestInterrupt,
                                   255,
                                   255,
                                   0xFF,
                                   &link,
                                   &device,
                                   CPUGetId(),
                                   false,
                                   false);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_REGISTER_DEVICE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_DEFAULT_IPV4_CONFIG_ID,
                         device.ipv4Address == IPV4_ADDR_ANY &&
                           device.ipv4Netmask == IPV4_ADDR_ANY &&
                           device.ipv4Gateway == IPV4_ADDR_ANY &&
                           device.ipv4DnsPrimary == IPV4_ADDR_ANY &&
                           device.ipv4DnsSecondary == IPV4_ADDR_ANY,
                         1,
                         device.ipv4Address == IPV4_ADDR_ANY &&
                           device.ipv4Netmask == IPV4_ADDR_ANY &&
                           device.ipv4Gateway == IPV4_ADDR_ANY &&
                           device.ipv4DnsPrimary == IPV4_ADDR_ANY &&
                           device.ipv4DnsSecondary == IPV4_ADDR_ANY,
                         TEST_NETMANAGER_ENABLED);
  device.ipv4Address = 0x0100A8C0U;
  device.ipv4Netmask = 0x00FFFFFFU;
  device.ipv4Gateway = 0x0200A8C0U;

  pRouteDevice = IPV4GetRouteDevice(device.ipv4Address);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_ROUTE_LOCAL_ID,
                         pRouteDevice == &device,
                         1,
                         pRouteDevice == &device,
                         TEST_NETMANAGER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_ROUTE_GATEWAY_ID,
                         IPV4GetRouteDevice(0x08080808U) == &device,
                         1,
                         IPV4GetRouteDevice(0x08080808U) == &device,
                         TEST_NETMANAGER_ENABLED);
  device.ipv4Address = IPV4_ADDR_ANY;
  device.ipv4Netmask = IPV4_ADDR_ANY;
  device.ipv4Gateway = IPV4_ADDR_ANY;
  TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_ROUTE_NO_GATEWAY_ID,
                            IPV4GetRouteDevice(0x08080808U) == NULL,
                            0,
                            (uintptr_t)IPV4GetRouteDevice(0x08080808U),
                            TEST_NETMANAGER_ENABLED);
  device.ipv4Address = 0x0100A8C0U;
  device.ipv4Netmask = 0x00FFFFFFU;
  device.ipv4Gateway = 0x0200A8C0U;

  error = NetManagerCreateBufferPool(250, 8, 16, &device);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_BUFFER_POOL_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_BUFFER_POOL_CONFIGURATION_ID,
                         device.bufferSize == 256 &&
                           device.bufferCount == 8 &&
                           device.reservedBufferCount == 7 &&
                           device.bufferPoolSize == 8 * 256 &&
                           device.reservedBufferPoolSize == 7 * 256,
                         1,
                         device.bufferSize == 256 &&
                           device.bufferCount == 8 &&
                           device.reservedBufferCount == 7 &&
                           device.bufferPoolSize == 8 * 256 &&
                           device.reservedBufferPoolSize == 7 * 256,
                         TEST_NETMANAGER_ENABLED);

  pFragments = NetManagerAllocateFragmentList();
  poppedCount = 0;
  if (pFragments != NULL)
  {
    while (poppedCount < device.reservedBufferCount &&
           FQueuePop(device.pFreeBufferQueue, &packetBuffer))
    {
      pFragments->pFragments[poppedCount].buffer = packetBuffer;
      pFragments->pFragments[poppedCount].size = 0;
      ++poppedCount;
    }
    pFragments->fragmentCount = (uint8_t)poppedCount;
  }
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_RESERVED_FRAGMENTS_RETURNED_ID,
                         pFragments != NULL &&
                           poppedCount == device.reservedBufferCount,
                         device.reservedBufferCount,
                         poppedCount,
                         TEST_NETMANAGER_ENABLED);
  if (pFragments != NULL)
  {
    NetManagerFreeFragmentList(pFragments, &device);
  }
  poppedCount = 0;
  queueWasEmpty = false;
  while (poppedCount < device.reservedBufferCount &&
         FQueuePop(device.pFreeBufferQueue, &pooledBuffers[poppedCount]))
  {
    ++poppedCount;
  }
  if (poppedCount == device.reservedBufferCount)
  {
    queueWasEmpty = !FQueuePop(device.pFreeBufferQueue, &packetBuffer);
    if (!queueWasEmpty)
    {
      FQueuePush(device.pFreeBufferQueue, &packetBuffer);
    }
  }
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_RESERVED_POOL_CAPACITY_ID,
                         poppedCount == device.reservedBufferCount &&
                           queueWasEmpty,
                         device.reservedBufferCount,
                         poppedCount,
                         TEST_NETMANAGER_ENABLED);
  for (i = 0; i < poppedCount; ++i)
  {
    FQueuePush(device.pFreeBufferQueue, &pooledBuffers[i]);
  }

  pFragments = NetManagerAllocateFragmentList();
  TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_FRAGMENT_LIST_ALLOCATE_ID,
                            pFragments != NULL,
                            0,
                            (uintptr_t)pFragments,
                            TEST_NETMANAGER_ENABLED);
  if (pFragments != NULL)
  {
    pFragments->fragmentCount = 0;
    NetManagerFreeFragmentList(pFragments, &device);
  }

  pFragments = NetManagerAllocateFragmentList();
  if (pFragments != NULL &&
      FQueuePop(device.pFreeBufferQueue, &packetBuffer))
  {
    memset((void*)packetBuffer.virtAddr, 0, ETH_HEADER_LEN - 1);
    pFragments->fragmentCount = 1;
    pFragments->pFragments[0].buffer = packetBuffer;
    pFragments->pFragments[0].size = ETH_HEADER_LEN - 1;
    NetManagerProcessReceivedPacket(pFragments, &device);
  }
  else
  {
    if (pFragments != NULL)
    {
      pFragments->fragmentCount = 0;
    }
    TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_SHORT_RX_SETUP_ID,
                              false,
                              1,
                              0,
                              TEST_NETMANAGER_ENABLED);
    if (pFragments != NULL)
    {
      NetManagerFreeFragmentList(pFragments, &device);
    }
  }

  rxFrameSubmitted = NetworkTestInjectUnknownEthernetFrame(&device);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_RX_PACKET_ID,
                         rxFrameSubmitted,
                         1,
                         rxFrameSubmitted ? 1 : 0,
                         TEST_NETMANAGER_ENABLED);

  pBuffer = NetBufferAllocate(&device, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    retVal = NetManagerTransmitPacket(pBuffer, true, false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TRANSMIT_PACKET_ID,
                        retVal == 8,
                        8,
                        retVal,
                        TEST_NETMANAGER_ENABLED);

  AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_EAGAIN);
  pBuffer = NetBufferAllocate(&device, 6);
  if (pBuffer != NULL)
  {
    pBuffer->length = 6;
    retVal = NetManagerTransmitPacket(pBuffer, true, false);
    NetBufferFree(pBuffer);
  }
  else
  {
    retVal = 0;
  }
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TRANSMIT_EAGAIN_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_NETMANAGER_ENABLED);
  AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_NORMAL);

  AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_ERROR);
  pBuffer = NetBufferAllocate(&device, 6);
  if (pBuffer != NULL)
  {
    pBuffer->length = 6;
    retVal = NetManagerTransmitPacket(pBuffer, true, false);
    NetBufferFree(pBuffer);
  }
  else
  {
    retVal = 0;
  }
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TRANSMIT_ERROR_ID,
                        retVal == -EIO,
                        -EIO,
                        retVal,
                        TEST_NETMANAGER_ENABLED);
  AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_NORMAL);

  pBuffer = NetBufferAllocate(&device, 8);
  TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_TX_COMPLETE_BUFFER_ALLOCATE_ID,
                            pBuffer != NULL,
                            0,
                            (uintptr_t)pBuffer,
                            TEST_NETMANAGER_ENABLED);
  if (pBuffer != NULL)
  {
    NetManagerNotifyTXComplete(pBuffer, false);
  }
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TRANSMIT_NULL_ID,
                        NetManagerTransmitPacket(NULL, false, false) < 0,
                        -1,
                        -1,
                        TEST_NETMANAGER_ENABLED);

  error = KernelSemaphoreInit(&interruptSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_INTERRUPT_SEMAPHORE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error == NO_ERROR)
  {
    spNetManagerInterruptSemaphore = &interruptSemaphore;
    NetManagerSubmitTask(&device);
    error = KernelSemaphoreWait(&interruptSemaphore,
                                NETMANAGER_TEST_ASYNC_TIMEOUT_NS);
    SleepNs(1000000U, NULL);
    spNetManagerInterruptSemaphore = NULL;
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_INTERRUPT_WAKE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_INTERRUPT_COUNT_ID,
                           sNetManagerInterruptCalls == 1,
                           1,
                           sNetManagerInterruptCalls,
                           TEST_NETMANAGER_ENABLED);
    error = KernelSemaphoreDestroy(&interruptSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_INTERRUPT_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
  }

  fileDescriptor = -1;
  sNetManagerUplinkResult = NO_ERROR;
  sNetManagerDownlinkResult = NO_ERROR;
  sNetManagerControlResult = 37;
  sNetManagerControlCommand = 0;
  spNetManagerControlArgument = NULL;
  interfacePathLength = sizeof(interfacePrefix) - 1 +
                        strlen(device.pName);
  memcpy(interfacePath, interfacePrefix, sizeof(interfacePrefix) - 1);
  memcpy(interfacePath + sizeof(interfacePrefix) - 1,
         device.pName,
         strlen(device.pName) + 1);
  memcpy(invalidInterfacePath, interfacePath, interfacePathLength);
  memcpy(invalidInterfacePath + interfacePathLength,
         invalidSuffix,
         sizeof(invalidSuffix));
  fileDescriptor = VFSOpen(interfacePath, O_RDONLY, 0);
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_OPEN_READ_ONLY_ID,
                        fileDescriptor >= 0,
                        1,
                        fileDescriptor,
                        TEST_NETMANAGER_ENABLED);
  if (fileDescriptor >= 0)
  {
    retVal = VFSWrite(fileDescriptor, vfsWriteData, sizeof(vfsWriteData));
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_READ_ONLY_WRITE_ID,
                          retVal == -EACCES,
                          -EACCES,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSClose(fileDescriptor);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_READ_ONLY_CLOSE_ID,
                          retVal == 0,
                          0,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
  }
  fileDescriptor = VFSOpen(interfacePath, O_WRONLY, 0);
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_OPEN_WRITE_ONLY_ID,
                        fileDescriptor >= 0,
                        1,
                        fileDescriptor,
                        TEST_NETMANAGER_ENABLED);
  if (fileDescriptor >= 0)
  {
    retVal = VFSRead(fileDescriptor, vfsWriteData, sizeof(vfsWriteData));
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_WRITE_ONLY_READ_ID,
                          retVal == -EACCES,
                          -EACCES,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSClose(fileDescriptor);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_WRITE_ONLY_CLOSE_ID,
                          retVal == 0,
                          0,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
  }
  fileDescriptor = VFSOpen(invalidInterfacePath, O_RDWR, 0);
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_OPEN_INVALID_PATH_ID,
                        fileDescriptor < 0,
                        -EINVAL,
                        fileDescriptor,
                        TEST_NETMANAGER_ENABLED);
  fileDescriptor = VFSOpen(interfacePath, O_RDWR, 0);
  TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_OPEN_ID,
                        fileDescriptor >= 0,
                        1,
                        fileDescriptor >= 0,
                        TEST_NETMANAGER_ENABLED);
  if (fileDescriptor >= 0)
  {
    retVal = VFSRead(fileDescriptor, NULL, 0);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_READ_NULL_ID,
                          retVal == -ENOSYS,
                          -ENOSYS,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSWrite(fileDescriptor, vfsWriteData, sizeof(vfsWriteData));
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_WRITE_ID,
                          retVal == -ENOSYS,
                          -ENOSYS,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSIOCTL(fileDescriptor, VFS_IOCTL_NET_IFACE_UP, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_INTERFACE_UP_ID,
                          retVal == 0,
                          0,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSIOCTL(fileDescriptor, VFS_IOCTL_NET_IFACE_DOWN, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_INTERFACE_DOWN_ID,
                          retVal == 0,
                          0,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    sNetManagerUplinkResult = ERR_UNAUTHORIZED_ACTION;
    retVal = VFSIOCTL(fileDescriptor, VFS_IOCTL_NET_IFACE_UP, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_INTERFACE_UP_ERROR_ID,
                          retVal == -EINVAL,
                          -EINVAL,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    sNetManagerDownlinkResult = ERR_UNAUTHORIZED_ACTION;
    retVal = VFSIOCTL(fileDescriptor, VFS_IOCTL_NET_IFACE_DOWN, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_INTERFACE_DOWN_ERROR_ID,
                          retVal == -EINVAL,
                          -EINVAL,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSIOCTL(fileDescriptor, 0xABCDU, &controlArgument);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_CONTROL_ID,
                          retVal == 37,
                          37,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_VFS_CONTROL_ARGUMENTS_ID,
                           sNetManagerControlCommand == 0xABCDU &&
                             spNetManagerControlArgument == &controlArgument,
                           1,
                           sNetManagerControlCommand == 0xABCDU &&
                             spNetManagerControlArgument == &controlArgument,
                           TEST_NETMANAGER_ENABLED);
    sNetManagerControlResult = -EIO;
    retVal = VFSIOCTL(fileDescriptor, 0xABCDU, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_CONTROL_ERROR_ID,
                          retVal == -EIO,
                          -EIO,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSClose(fileDescriptor);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_CLOSE_ID,
                          retVal == 0,
                          0,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSWrite(fileDescriptor, vfsWriteData, sizeof(vfsWriteData));
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_WRITE_CLOSED_ID,
                          retVal == -EBADF,
                          -EBADF,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSClose(fileDescriptor);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_CLOSE_CLOSED_ID,
                          retVal == -EBADF,
                          -EBADF,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSIOCTL(fileDescriptor, VFS_IOCTL_NET_IFACE_UP, NULL);
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_IOCTL_CLOSED_ID,
                          retVal == -EBADF,
                          -EBADF,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
    retVal = VFSRead(fileDescriptor, vfsWriteData, sizeof(vfsWriteData));
    TEST_POINT_ASSERT_INT(TEST_NETMANAGER_VFS_READ_CLOSED_ID,
                          retVal == -EBADF,
                          -EBADF,
                          retVal,
                          TEST_NETMANAGER_ENABLED);
  }

  error = KernelSemaphoreInit(&periodicSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  periodicSemaphoreInitialized = error == NO_ERROR;
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_PERIODIC_SEMAPHORE_INIT_ID,
                          periodicSemaphoreInitialized,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  taskHandle = NULL;
  if (periodicSemaphoreInitialized)
  {
    taskContext.pSemaphore = &periodicSemaphore;
    taskContext.executionCount = 0;
    taskHandle = NetManagerAddPeriodicTask(_NetManagerPeriodicTestTask,
                                           &taskContext,
                                           100000000U,
                                           CPUGetId());
  }
  TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_PERIODIC_TASK_CREATE_ID,
                            taskHandle != NULL,
                            0,
                            (uintptr_t)taskHandle,
                            TEST_NETMANAGER_ENABLED);
  if (taskHandle != NULL)
  {
    error = KernelSemaphoreWait(&periodicSemaphore, INFINITE_TIME_VALUE);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_PERIODIC_TASK_WAIT_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_PERIODIC_TASK_EXECUTION_ID,
                           taskContext.executionCount >= 1,
                           1,
                           taskContext.executionCount,
                           TEST_NETMANAGER_ENABLED);
    SleepNs(1000000U, NULL);
    NetManagerRemovePeriodicTask(taskHandle);
  }
  if (periodicSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&periodicSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_PERIODIC_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
  }

  error = KernelSemaphoreInit(&sendSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  sendSemaphoreInitialized = error == NO_ERROR;
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SEND_SEMAPHORE_INIT_ID,
                          sendSemaphoreInitialized,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (sendSemaphoreInitialized)
  {
    transmitContext.pBuffer = NetBufferAllocate(&device, 8);
    pCompletionBuffer = NetBufferAllocate(&device, 1);
    pBuffer = NetBufferAllocate(&device, 8);
    TEST_POINT_ASSERT_POINTER(TEST_NETMANAGER_TX_BUFFERS_ALLOCATE_ID,
                              transmitContext.pBuffer != NULL &&
                                pCompletionBuffer != NULL &&
                                pBuffer != NULL,
                              0,
                              (uintptr_t)transmitContext.pBuffer,
                              TEST_NETMANAGER_ENABLED);
    if (transmitContext.pBuffer != NULL &&
        pCompletionBuffer != NULL &&
        pBuffer != NULL)
    {
      transmitContext.pBuffer->length = 8;
      pCompletionBuffer->length = 1;
      pBuffer->length = 8;
      spNetManagerSendSemaphore = &sendSemaphore;
      initialSendCalls = sNetManagerSendCalls;
      AtomicExchange32(&sNetManagerNextSendMode,
                       NETMANAGER_SEND_MODE_EAGAIN);
      cpuCount = CPUGetCount();
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, (CPUGetId() + 1U) % cpuCount);
      error = CreateThread(&transmitThread,
                           true,
                           1,
                           transmitName,
                           0x2000,
                           cpuMask,
                           _NetManagerTransmitRoutine,
                           &transmitContext,
                           NULL);
      TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_TX_THREAD_CREATE_ID,
                              error == NO_ERROR,
                              NO_ERROR,
                              error,
                              TEST_NETMANAGER_ENABLED);
      if (error == NO_ERROR)
      {
        error = KernelSemaphoreWait(&sendSemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SEND_SEMAPHORE_WAIT_ID,
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETMANAGER_ENABLED);
        SleepNs(1000000U, NULL);
        SpinlockAcquire(&device.txLock);
        waitingThreadCount = device.pTxWaitingQueue->size;
        SpinlockRelease(&device.txLock);
        TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_TX_WAITING_THREAD_COUNT_ID,
                               waitingThreadCount == 1,
                               1,
                               waitingThreadCount,
                               TEST_NETMANAGER_ENABLED);
        if (waitingThreadCount != 0)
        {
          retVal = NetManagerTransmitPacket(pBuffer, true, false);
          NetBufferFree(pBuffer);
          TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TX_BACKPRESSURE_ID,
                                retVal == -EAGAIN,
                                -EAGAIN,
                                retVal,
                                TEST_NETMANAGER_ENABLED);
        }
        else
        {
          NetBufferFree(pBuffer);
        }
        NetManagerNotifyTXComplete(pCompletionBuffer, false);
        error = JoinThread(transmitThread, &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_TX_THREAD_JOIN_ID,
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_NETMANAGER_ENABLED);
        TEST_POINT_ASSERT_INT(TEST_NETMANAGER_TX_THREAD_RESULT_ID,
                              transmitContext.result == 8,
                              8,
                              transmitContext.result,
                              TEST_NETMANAGER_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_SEND_CALL_COUNT_ID,
                               sNetManagerSendCalls == initialSendCalls + 2,
                               initialSendCalls + 2,
                               sNetManagerSendCalls,
                               TEST_NETMANAGER_ENABLED);
      }
      else
      {
        NetBufferFree(transmitContext.pBuffer);
        NetBufferFree(pCompletionBuffer);
        NetBufferFree(pBuffer);
      }
    }
    else
    {
      if (transmitContext.pBuffer != NULL)
      {
        NetBufferFree(transmitContext.pBuffer);
      }
      if (pCompletionBuffer != NULL)
      {
        NetBufferFree(pCompletionBuffer);
      }
      if (pBuffer != NULL)
      {
        NetBufferFree(pBuffer);
      }
    }
    spNetManagerSendSemaphore = NULL;
    AtomicExchange32(&sNetManagerNextSendMode, NETMANAGER_SEND_MODE_NORMAL);
    error = KernelSemaphoreDestroy(&sendSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SEND_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
  }

  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  NetworkTestDrainLink(&link);
  link.txCount = 0;
  initialInterruptCalls = sNetManagerInterruptCalls;
  for (i = 0; i < NETMANAGER_TEST_THREADS; ++i)
  {
    stress[i].pDevice = &device;
    stress[i].workerIndex = i;
    stress[i].iterations = NETMANAGER_TEST_ITERATIONS;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _NetManagerStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
    if (error != NO_ERROR)
    {
      for (cleanupIndex = 0; cleanupIndex < createdThreads; ++cleanupIndex)
      {
        error = JoinThread(threads[cleanupIndex], &threadResult);
        TEST_POINT_ASSERT_RCODE(
          TEST_NETMANAGER_STRESS_THREAD_JOIN_ID(cleanupIndex),
          error == NO_ERROR,
          NO_ERROR,
          error,
          TEST_NETMANAGER_ENABLED);
        TEST_POINT_ASSERT_UINT(
          TEST_NETMANAGER_STRESS_THREAD_FAILURES_ID(cleanupIndex),
          stress[cleanupIndex].failures == 0,
          0,
          stress[cleanupIndex].failures,
          TEST_NETMANAGER_ENABLED);
      }
      NetworkTestDrainLink(&link);
      (void)NetManagerReleaseBufferPool(&device);
      TEST_FRAMEWORK_END();
      return NULL;
    }
    ++createdThreads;
  }
  for (i = 0; i < createdThreads; ++i)
  {
    error = JoinThread(threads[i], &threadResult);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_NETMANAGER_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_NETMANAGER_ENABLED);
  }

  expectedTxCount = NETMANAGER_TEST_THREADS * NETMANAGER_TEST_ITERATIONS;
  stressBuffersValid = _NetManagerStressBuffersValid(&link,
                                                    expectedTxCount,
                                                    0,
                                                    NETMANAGER_TEST_THREADS,
                                                    NETMANAGER_TEST_ITERATIONS);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_STRESS_TX_COUNT_ID,
                         stressBuffersValid &&
                           link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_NETMANAGER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_STRESS_BUFFER_VALID_ID,
                         stressBuffersValid,
                         1,
                         stressBuffersValid ? 1 : 0,
                         TEST_NETMANAGER_ENABLED);
  SleepNs(10000000U, NULL);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_STRESS_INTERRUPT_ID,
                         sNetManagerInterruptCalls > initialInterruptCalls,
                         1,
                         sNetManagerInterruptCalls,
                         TEST_NETMANAGER_ENABLED);

  NetworkTestDrainLink(&link);
  link.txCount = 0;

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  expectedTxCount = 0;
  createdThreads = 0;
  error = KernelSemaphoreInit(&startSemaphore,
                             KSEMAPHORE_FLAG_QUEUING_FIFO,
                             0);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                               KSEMAPHORE_FLAG_QUEUING_FIFO,
                               0);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SAME_CORE_READY_SEMAPHORE_ID,
                           error == NO_ERROR,
                           NO_ERROR,
                           error,
                           TEST_NETMANAGER_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      for (i = 0; i < NETMANAGER_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreStress[i].pDevice = &device;
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].workerIndex = i + NETMANAGER_TEST_THREADS;
        sameCoreStress[i].iterations =
          NETMANAGER_TEST_SAME_CORE_ITERATIONS;
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                            true,
                            1,
                            sameCoreName,
                            0x2000,
                            cpuMask,
                            _NetManagerSameCoreStressRoutine,
                            &sameCoreContexts[i],
                            NULL);
        TEST_POINT_ASSERT_RCODE(
          TEST_NETMANAGER_SAME_CORE_THREAD_CREATE_ID(i),
          error == NO_ERROR,
          NO_ERROR,
          error,
          TEST_NETMANAGER_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SAME_CORE_READY_WAIT_ID(i),
                               error == NO_ERROR,
                               NO_ERROR,
                               error,
                               TEST_NETMANAGER_ENABLED);
      }
      initialInterruptCalls = sNetManagerInterruptCalls;
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SAME_CORE_RELEASE_ID(i),
                               error == NO_ERROR,
                               NO_ERROR,
                               error,
                               TEST_NETMANAGER_ENABLED);
      }

      sameCoreStarted =
        createdThreads == NETMANAGER_TEST_SAME_CORE_THREADS;
      expectedTxCount =
        createdThreads * NETMANAGER_TEST_SAME_CORE_ITERATIONS;
      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_SAME_CORE_THREAD_JOIN_ID(i),
                               error == NO_ERROR,
                               NO_ERROR,
                               error,
                               TEST_NETMANAGER_ENABLED);
        TEST_POINT_ASSERT_UINT(
          TEST_NETMANAGER_SAME_CORE_THREAD_FAILURES_ID(i),
          sameCoreStress[i].failures == 0,
          0,
          sameCoreStress[i].failures,
          TEST_NETMANAGER_ENABLED);
      }
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_NETMANAGER_ENABLED);
  stressBuffersValid = _NetManagerStressBuffersValid(
    &link,
    expectedTxCount,
    NETMANAGER_TEST_THREADS,
    NETMANAGER_TEST_SAME_CORE_THREADS,
    NETMANAGER_TEST_SAME_CORE_ITERATIONS);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_SAME_CORE_TX_COUNT_ID,
                         stressBuffersValid &&
                           link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_NETMANAGER_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_SAME_CORE_BUFFER_VALID_ID,
                         stressBuffersValid,
                         1,
                         stressBuffersValid ? 1 : 0,
                         TEST_NETMANAGER_ENABLED);
  SleepNs(10000000U, NULL);
  TEST_POINT_ASSERT_UINT(TEST_NETMANAGER_SAME_CORE_INTERRUPT_ID,
                         sNetManagerInterruptCalls > initialInterruptCalls,
                         1,
                         sNetManagerInterruptCalls,
                         TEST_NETMANAGER_ENABLED);

  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_READY_SEMAPHORE_DESTROY_ID,
                           error == NO_ERROR,
                           NO_ERROR,
                           error,
                           TEST_NETMANAGER_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_START_SEMAPHORE_DESTROY_ID,
                           error == NO_ERROR,
                           NO_ERROR,
                           error,
                           TEST_NETMANAGER_ENABLED);
  }

  NetworkTestDisableRoute(&device);
  error = NetManagerReleaseBufferPool(&device);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_BUFFER_POOL_RELEASE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);

  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void NetManagerTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "NETMGR_TEST";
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
                       _NetManagerTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_NETMANAGER_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_NETMANAGER_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
