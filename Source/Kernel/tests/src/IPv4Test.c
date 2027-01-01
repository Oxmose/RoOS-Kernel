#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_IPV4_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <errno.h>
#include <Ethernet.h>
#include <IPv4.h>
#include <KernelError.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>

#define IPV4_TEST_THREADS 4U
#define IPV4_TEST_ITERATIONS 96U
#define IPV4_TEST_SAME_CORE_THREADS 8U
#define IPV4_TEST_SAME_CORE_ITERATIONS 48U

#include <NetworkTestHelpers.h>

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic      failures;
  uint32_t         iterations;
  uint32_t         workerIndex;
} S_IPv4StressContext;

typedef struct
{
  S_IPv4StressContext* pStress;
  S_KernelSemaphore*   pStartSemaphore;
  S_KernelSemaphore*   pReadySemaphore;
} S_IPv4SameCoreContext;

static S_NetBuffer* _IPv4TestCreateFrame(S_NetworkDevice* pDevice,
                                         const uint8_t    kHeaderLength,
                                         const uint32_t   kSrcIPv4Address,
                                         const uint32_t   kDstIPv4Address,
                                         const uint8_t    kProtocol,
                                         const uint16_t   kIdentification,
                                         const uint16_t   kFragmentField,
                                         const uint8_t*   kpPayload,
                                         const size_t     kPayloadLength)
{
  S_NetBuffer*  pBuffer;
  S_IPV4Header* pHeader;
  size_t        totalLength;

  totalLength = kHeaderLength + kPayloadLength;
  pBuffer = NetBufferAllocate(pDevice, totalLength);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, totalLength);
    pHeader = (S_IPV4Header*)pBuffer->pData;
    pHeader->versionIHL = (uint8_t)(0x40U | (kHeaderLength / 4U));
    pHeader->totalLength = HTONS((uint16_t)totalLength);
    pHeader->identification = HTONS(kIdentification);
    pHeader->flagsFragmentOffset = HTONS(kFragmentField);
    pHeader->timeToLive = 64;
    pHeader->protocol = kProtocol;
    pHeader->srcIPAddress = kSrcIPv4Address;
    pHeader->dstIPAddress = kDstIPv4Address;
    if (kPayloadLength > 0)
    {
      memcpy(pBuffer->pData + kHeaderLength, kpPayload, kPayloadLength);
    }
    pHeader->headerChecksum = NetChecksum(pHeader, kHeaderLength);
    pBuffer->length = totalLength;
  }

  return pBuffer;
}

static bool _IPv4TestCapturedFramesValid(S_NetworkTestLink* pLink,
                                         S_NetworkDevice*   pDevice,
                                         uint32_t*          pIPv4FrameCount)
{
  S_NetBuffer*  pBuffer;
  S_IPV4Header* pHeader;
  uint32_t      i;
  uint32_t      txCount;

  *pIPv4FrameCount = 0;
  txCount = pLink->txCount;
  if (txCount > NETWORK_TEST_MAX_TX_PACKETS)
  {
    return false;
  }

  for (i = 0; i < txCount; ++i)
  {
    pBuffer = pLink->transmittedBuffers[i];
    if (pBuffer == NULL || pBuffer->length < ETH_HEADER_LEN)
    {
      return false;
    }

    if (pBuffer->pData[12] == 0x08 && pBuffer->pData[13] == 0x06)
    {
      continue;
    }
    if (pBuffer->length < ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN +
                          sizeof(uint32_t) ||
        pBuffer->pData[12] != 0x08 ||
        pBuffer->pData[13] != 0x00)
    {
      return false;
    }

    pHeader = (S_IPV4Header*)(pBuffer->pData + ETH_HEADER_LEN);
    if (pHeader->versionIHL != 0x45 ||
        NTOHS(pHeader->totalLength) !=
          IPV4_HEADER_MIN_LEN + sizeof(uint32_t) ||
        pHeader->timeToLive != 64 ||
        pHeader->protocol != IPV4_PROTOCOL_UDP ||
        pHeader->srcIPAddress != pDevice->ipv4Address ||
        pHeader->dstIPAddress != IPV4_ADDR_BROADCAST ||
        NetChecksum(pHeader, IPV4_HEADER_MIN_LEN) != 0)
    {
      return false;
    }
    ++(*pIPv4FrameCount);
  }

  return true;
}

static void* _IPv4StressRoutine(void* pArg)
{
  S_IPv4StressContext* pContext;
  S_NetBuffer*         pBuffer;
  S_NetBuffer*         pLastFragment;
  S_NetBuffer*         pFirstFragment;
  uint8_t              fragmentPayload[16];
  uint32_t             i;
  uint32_t             j;
  uint16_t             identification;
  ssize_t              retVal;

  pContext = (S_IPv4StressContext*)pArg;
  for (i = 0; i < pContext->iterations; ++i)
  {
    memcpy(fragmentPayload, &i, sizeof(i));
    memcpy(fragmentPayload + sizeof(i), &pContext->workerIndex, sizeof(i));
    for (j = 2U * sizeof(i); j < sizeof(fragmentPayload); ++j)
    {
      fragmentPayload[j] = (uint8_t)(i + j + pContext->workerIndex);
    }

    pBuffer = NetBufferAllocate(pContext->pDevice, 32);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    pBuffer->length = sizeof(i);
    memcpy(pBuffer->pData, &i, sizeof(i));
    retVal = IPV4TransmitFrame(pBuffer,
                               IPV4_ADDR_ANY,
                               IPV4_ADDR_BROADCAST,
                               IPV4_PROTOCOL_UDP,
                               true,
                               false);
    if (retVal != (ssize_t)sizeof(i))
    {
      AtomicIncrement32(&pContext->failures);
      NetBufferFree(pBuffer);
    }

    identification = (uint16_t)(pContext->workerIndex *
                                 pContext->iterations + i);
    pLastFragment = _IPv4TestCreateFrame(pContext->pDevice,
                                         IPV4_HEADER_MIN_LEN,
                                         0x0200A8C0U,
                                         pContext->pDevice->ipv4Address,
                                         IPV4_PROTOCOL_TCP,
                                         identification,
                                         1,
                                         fragmentPayload + 8,
                                         8);
    pFirstFragment = _IPv4TestCreateFrame(pContext->pDevice,
                                          IPV4_HEADER_MIN_LEN,
                                          0x0200A8C0U,
                                          pContext->pDevice->ipv4Address,
                                          IPV4_PROTOCOL_TCP,
                                          identification,
                                          0x2000,
                                          fragmentPayload,
                                          8);
    if (pLastFragment == NULL || pFirstFragment == NULL)
    {
      NetBufferFree(pLastFragment);
      NetBufferFree(pFirstFragment);
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    IPV4ReceiveFrame(pLastFragment);
    IPV4ReceiveFrame(pFirstFragment);
  }
  return NULL;
}

static void* _IPv4SameCoreRoutine(void* pArg)
{
  S_IPv4SameCoreContext* pContext;
  E_Return               error;

  pContext = (S_IPv4SameCoreContext*)pArg;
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

  return _IPv4StressRoutine(pContext->pStress);
}

static void* _IPv4TestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice   device;
  S_NetBuffer*       pBuffer;
  S_IPV4Header*      pHeader;
  S_IPv4StressContext stress[IPV4_TEST_THREADS];
  S_KernelThread*    threads[IPV4_TEST_THREADS];
  S_IPv4StressContext sameCoreStress[IPV4_TEST_SAME_CORE_THREADS];
  S_IPv4SameCoreContext sameCoreContexts[IPV4_TEST_SAME_CORE_THREADS];
  S_KernelThread*    sameCoreThreads[IPV4_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore  startSemaphore;
  S_KernelSemaphore  readySemaphore;
  S_CPUMask          cpuMask;
  char               name[32] = "IPV4_STRESS";
  char               sameCoreName[32] = "IPV4_SAME_CORE";
  E_Return           error;
  ssize_t            retVal;
  uint32_t           i;
  uint32_t           cpuCount;
  uint32_t           txIndex;
  uint32_t           createdThreads;
  uint32_t           cleanupIndex;
  uint32_t           expectedTxCount;
  uint32_t           ipv4FrameCount;
  uint8_t            fragmentPayload[20];
  void*              threadResult;
  bool               startSemaphoreInitialized;
  bool               readySemaphoreInitialized;
  bool               sameCoreStarted;
  bool               capturedFramesValid;

  (void)pArg;
  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device,
                                    &link,
                                    254,
                                    3,
                                    CPUGetId()) : ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_IPV4_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_IPV4_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_BROADCAST_ADDRESS_ID,
                         IPV4IsBroadcastOrMulticast(NULL,
                                                    IPV4_ADDR_BROADCAST),
                         1,
                         IPV4IsBroadcastOrMulticast(NULL,
                                                    IPV4_ADDR_BROADCAST),
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_ANY_ADDRESS_ID,
                         IPV4IsBroadcastOrMulticast(NULL, IPV4_ADDR_ANY),
                         1,
                         IPV4IsBroadcastOrMulticast(NULL, IPV4_ADDR_ANY),
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_MULTICAST_ADDRESS_ID,
                         IPV4IsBroadcastOrMulticast(NULL, 0x010101E0U),
                         1,
                         IPV4IsBroadcastOrMulticast(NULL, 0x010101E0U),
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_SUBNET_BROADCAST_ID,
                         IPV4IsBroadcastOrMulticast(&device, 0xFF00A8C0U),
                         1,
                         IPV4IsBroadcastOrMulticast(&device, 0xFF00A8C0U),
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_UNICAST_ADDRESS_ID,
                         IPV4IsBroadcastOrMulticast(&device, 0x0300A8C0U) == false,
                         0,
                         IPV4IsBroadcastOrMulticast(&device, 0x0300A8C0U),
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_NETWORK_ADDRESS_ID,
                         IPV4IsBroadcastOrMulticast(&device, 0x0000A8C0U) ==
                           false,
                         0,
                         IPV4IsBroadcastOrMulticast(&device, 0x0000A8C0U),
                         TEST_IPV4_ENABLED);
  device.ipv4Netmask = 0xFFFFFFFFU;
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_HOST_MASK_UNICAST_ID,
                         IPV4IsBroadcastOrMulticast(&device, 0x0300A8C0U) ==
                           false,
                         0,
                         IPV4IsBroadcastOrMulticast(&device, 0x0300A8C0U),
                         TEST_IPV4_ENABLED);
  device.ipv4Netmask = 0x00FFFFFFU;
  TEST_POINT_ASSERT_UBYTE(TEST_IPV4_SPECIAL_UNICAST_ID,
                         IPV4IsBroadcastOrMulticast(&device, 0x010000F0U) ==
                           false,
                         0,
                         IPV4IsBroadcastOrMulticast(&device, 0x010000F0U),
                         TEST_IPV4_ENABLED);

  pBuffer = NetBufferAllocate(&device, 16);
  if (pBuffer != NULL)
  {
    pBuffer->length = 4;
    retVal = IPV4TransmitFrame(pBuffer,
                               IPV4_ADDR_ANY,
                               IPV4_ADDR_BROADCAST,
                               IPV4_PROTOCOL_UDP,
                               true,
                               false);
  }
  else
  {
    retVal = -1;
  }
  TEST_POINT_ASSERT_INT(TEST_IPV4_TRANSMIT_ID,
                        retVal == 4,
                        4,
                        retVal,
                        TEST_IPV4_ENABLED);
  pHeader = (S_IPV4Header*)(link.lastFrame + ETH_HEADER_LEN);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_TRANSMIT_HEADER_ID,
                         pHeader->versionIHL == 0x45 &&
                           NTOHS(pHeader->totalLength) ==
                             IPV4_HEADER_MIN_LEN + 4 &&
                           pHeader->timeToLive == 64 &&
                           pHeader->protocol == IPV4_PROTOCOL_UDP &&
                           pHeader->srcIPAddress == device.ipv4Address &&
                           pHeader->dstIPAddress == IPV4_ADDR_BROADCAST &&
                           (NTOHS(pHeader->flagsFragmentOffset) & 0x4000U) !=
                             0 &&
                           NetChecksum(pHeader, IPV4_HEADER_MIN_LEN) == 0,
                         1,
                         pHeader->protocol,
                         TEST_IPV4_ENABLED);

  pBuffer = NetBufferAllocate(&device, 8);
  if (pBuffer != NULL)
  {
    pBuffer->length = 8;
    device.netMTU = IPV4_HEADER_MIN_LEN;
    retVal = IPV4TransmitFrame(pBuffer,
                               device.ipv4Address,
                               IPV4_ADDR_BROADCAST,
                               IPV4_PROTOCOL_UDP,
                               true,
                               false);
    device.netMTU = 1500;
    NetBufferFree(pBuffer);
  }
  else
  {
    retVal = 0;
  }
  TEST_POINT_ASSERT_INT(TEST_IPV4_MTU_TOO_SMALL_ID,
                        retVal == -EMSGSIZE,
                        -EMSGSIZE,
                        retVal,
                        TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_IPV4_NULL_TRANSMIT_ID,
                        IPV4TransmitFrame(NULL,
                                          0,
                                          IPV4_ADDR_BROADCAST,
                                          IPV4_PROTOCOL_UDP,
                                          false,
                                          false) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_IPV4_ENABLED);

  pBuffer = NetBufferAllocate(&device, 4);
  if (pBuffer != NULL)
  {
    pBuffer->length = 4;
    device.ipv4Gateway = IPV4_ADDR_ANY;
    retVal = IPV4TransmitFrame(pBuffer,
                               device.ipv4Address,
                               0x0401A8C0U,
                               IPV4_PROTOCOL_TCP,
                               true,
                               false);
    device.ipv4Gateway = 0x0200A8C0U;
    NetBufferFree(pBuffer);
  }
  else
  {
    retVal = 0;
  }
  TEST_POINT_ASSERT_INT(TEST_IPV4_MISSING_GATEWAY_ID,
                        retVal == -ENETUNREACH,
                        -ENETUNREACH,
                        retVal,
                        TEST_IPV4_ENABLED);

  memset(fragmentPayload, 0x5C, sizeof(fragmentPayload));
  pBuffer = NetBufferAllocate(&device, sizeof(fragmentPayload));
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, fragmentPayload, sizeof(fragmentPayload));
    pBuffer->length = sizeof(fragmentPayload);
    device.netMTU = ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN + 8;
    txIndex = link.txCount;
    retVal = IPV4TransmitFrame(pBuffer,
                               device.ipv4Address,
                               IPV4_ADDR_BROADCAST,
                               IPV4_PROTOCOL_TCP,
                               true,
                               false);
    device.netMTU = 1500;
    if (retVal < 0)
    {
      NetBufferFree(pBuffer);
    }
  }
  else
  {
    retVal = 0;
    txIndex = link.txCount;
  }
  TEST_POINT_ASSERT_INT(TEST_IPV4_FRAGMENTED_TRANSMIT_ID,
                        retVal == sizeof(fragmentPayload),
                        sizeof(fragmentPayload),
                        retVal,
                        TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_FRAGMENT_TX_COUNT_ID,
                         link.txCount == txIndex + 3,
                         txIndex + 3,
                         link.txCount,
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_LAST_FRAGMENT_VALID_ID,
                         link.lastFrameLength == ETH_MIN_FRAME_LEN &&
                           NTOHS(((S_IPV4Header*)(link.lastFrame +
                                                  ETH_HEADER_LEN))->totalLength)
                             == IPV4_HEADER_MIN_LEN + 4 &&
                           (NTOHS(((S_IPV4Header*)(link.lastFrame +
                                                   ETH_HEADER_LEN))
                                    ->flagsFragmentOffset) & 0x1FFFU) == 2 &&
                           NetChecksum(link.lastFrame + ETH_HEADER_LEN,
                                       IPV4_HEADER_MIN_LEN) == 0,
                         1,
                         link.lastFrameLength == ETH_MIN_FRAME_LEN,
                         TEST_IPV4_ENABLED);

  pBuffer = NetBufferAllocate(&device, 20);
  if (pBuffer != NULL)
  {
    pBuffer->length = 2;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, 20);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_SHORT_RX_BUFFER_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1010,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->versionIHL = 0x65;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_VERSION_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1011,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->versionIHL = 0x44;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_SHORT_IHL_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1012,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->versionIHL = 0x46;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_LONG_IHL_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1013,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->totalLength = HTONS(19);
    ((S_IPV4Header*)pBuffer->pData)->headerChecksum =
      NetChecksum(pBuffer->pData, IPV4_HEADER_MIN_LEN);
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_TOTAL_LENGTH_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1014,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->timeToLive = 63;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_TTL_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1018,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    ((S_IPV4Header*)pBuffer->pData)->totalLength = HTONS(21);
    ((S_IPV4Header*)pBuffer->pData)->headerChecksum =
      NetChecksum(pBuffer->pData, IPV4_HEADER_MIN_LEN);
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_INVALID_OVERSIZED_LENGTH_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }
  IPV4ReceiveFrame(NULL);

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 0x0300A8C0U,
                                 IPV4_PROTOCOL_TCP,
                                 0x1015,
                                 0,
                                 NULL,
                                 0);
  IPV4ReceiveFrame(pBuffer);

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN + 4,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x1016,
                                 0,
                                 NULL,
                                 0);
  if (pBuffer != NULL)
  {
    IPV4ReceiveFrame(pBuffer);
    pBuffer = _IPv4TestCreateFrame(&device,
                                   IPV4_HEADER_MIN_LEN,
                                   0x0200A8C0U,
                                   device.ipv4Address,
                                   IPV4_PROTOCOL_TCP,
                                   0x1017,
                                   0,
                                   NULL,
                                   0);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_OPTIONS_RX_BUFFER_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  {
    uint8_t reassemblyData[16];
    memset(reassemblyData, 0xA7, sizeof(reassemblyData));
    pBuffer = _IPv4TestCreateFrame(&device,
                                   IPV4_HEADER_MIN_LEN,
                                   0x0200A8C0U,
                                   device.ipv4Address,
                                   IPV4_PROTOCOL_TCP,
                                   0x2020,
                                   1,
                                   reassemblyData + 8,
                                   8);
    IPV4ReceiveFrame(pBuffer);
    pBuffer = _IPv4TestCreateFrame(&device,
                                   IPV4_HEADER_MIN_LEN,
                                   0x0200A8C0U,
                                   device.ipv4Address,
                                   IPV4_PROTOCOL_TCP,
                                   0x2020,
                                   0x2000,
                                   reassemblyData,
                                   8);
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_REASSEMBLY_BUFFER_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x2021,
                                 0x2000,
                                 fragmentPayload,
                                 7);
  IPV4ReceiveFrame(pBuffer);
  pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
  TEST_POINT_ASSERT_POINTER(TEST_IPV4_FRAGMENT_WITHOUT_FIRST_ID,
                            pBuffer != NULL,
                            0,
                            (uintptr_t)pBuffer,
                            TEST_IPV4_ENABLED);
  NetBufferFree(pBuffer);

  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x2022,
                                 0x2000,
                                 fragmentPayload,
                                 16);
  IPV4ReceiveFrame(pBuffer);
  pBuffer = _IPv4TestCreateFrame(&device,
                                 IPV4_HEADER_MIN_LEN,
                                 0x0200A8C0U,
                                 device.ipv4Address,
                                 IPV4_PROTOCOL_TCP,
                                 0x2022,
                                 1,
                                 fragmentPayload + 8,
                                 8);
  IPV4ReceiveFrame(pBuffer);
  pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
  TEST_POINT_ASSERT_POINTER(TEST_IPV4_OVERLAPPING_FRAGMENT_ID,
                            pBuffer != NULL,
                            0,
                            (uintptr_t)pBuffer,
                            TEST_IPV4_ENABLED);
  NetBufferFree(pBuffer);

  pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, IPV4_HEADER_MIN_LEN);
    pHeader = (S_IPV4Header*)pBuffer->pData;
    pHeader->versionIHL = 0x45;
    pHeader->totalLength = HTONS(IPV4_HEADER_MIN_LEN);
    pHeader->timeToLive = 64;
    pHeader->protocol = 253;
    pHeader->srcIPAddress = 0x0200A8C0U;
    pHeader->dstIPAddress = device.ipv4Address;
    pHeader->headerChecksum = NetChecksum(pHeader, IPV4_HEADER_MIN_LEN);
    pBuffer->length = IPV4_HEADER_MIN_LEN;
    IPV4ReceiveFrame(pBuffer);
    pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
    TEST_POINT_ASSERT_POINTER(TEST_IPV4_UNKNOWN_PROTOCOL_RX_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_IPV4_ENABLED);
    NetBufferFree(pBuffer);
  }

  NetworkTestDrainLink(&link);
  link.txCount = 0;
  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  for (i = 0; i < IPV4_TEST_THREADS; ++i)
  {
    stress[i].pDevice = &device;
    stress[i].iterations = IPV4_TEST_ITERATIONS;
    stress[i].workerIndex = i;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _IPv4StressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_IPV4_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_IPV4_ENABLED);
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
    TEST_POINT_ASSERT_RCODE(TEST_IPV4_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_IPV4_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_IPV4_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_IPV4_ENABLED);
  }
  expectedTxCount = IPV4_TEST_THREADS * IPV4_TEST_ITERATIONS;
  capturedFramesValid = _IPv4TestCapturedFramesValid(&link,
                                                     &device,
                                                     &ipv4FrameCount);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_STRESS_TX_COUNT_ID,
                         capturedFramesValid &&
                           ipv4FrameCount == expectedTxCount,
                         expectedTxCount,
                         ipv4FrameCount,
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_STRESS_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_IPV4_ENABLED);

  NetworkTestDrainLink(&link);
  link.txCount = 0;

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  expectedTxCount = 0;
  error = KernelSemaphoreInit(&startSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_IPV4_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_IPV4_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      createdThreads = 0;
      for (i = 0; i < IPV4_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreStress[i].pDevice = &device;
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].iterations = IPV4_TEST_SAME_CORE_ITERATIONS;
        sameCoreStress[i].workerIndex = i + IPV4_TEST_THREADS;
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _IPv4SameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_IPV4_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_IPV4_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_IPV4_ENABLED);
      }
      sameCoreStarted = createdThreads == IPV4_TEST_SAME_CORE_THREADS;
      expectedTxCount = createdThreads * IPV4_TEST_SAME_CORE_ITERATIONS;

      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_IPV4_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_IPV4_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_IPV4_SAME_CORE_THREAD_FAILURES_ID(i),
                               sameCoreStress[i].failures == 0,
                               0,
                               sameCoreStress[i].failures,
                               TEST_IPV4_ENABLED);
      }
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_IPV4_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_IPV4_ENABLED);
  capturedFramesValid = _IPv4TestCapturedFramesValid(&link,
                                                     &device,
                                                     &ipv4FrameCount);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_SAME_CORE_TX_COUNT_ID,
                         capturedFramesValid &&
                           ipv4FrameCount == expectedTxCount,
                         expectedTxCount,
                         ipv4FrameCount,
                         TEST_IPV4_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_IPV4_SAME_CORE_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_IPV4_ENABLED);

  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_IPV4_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_IPV4_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_IPV4_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_IPV4_ENABLED);
  }

  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void IPv4Test(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "IPV4_TEST";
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
                       _IPv4TestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_IPV4_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_IPV4_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
