#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_UDP_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <Ethernet.h>
#include <errno.h>
#include <IPv4.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <UDP.h>
#include <TimerManager.h>

#define UDP_TEST_THREADS 4U
#define UDP_TEST_ITERATIONS 48U
#define UDP_TEST_SAME_CORE_THREADS 8U
#define UDP_TEST_LOCAL_PORT 53000U
#define UDP_TEST_STRESS_LOCAL_PORT_BASE 53100U
#define UDP_TEST_PEER_IP 0x0200A8C0U
#define UDP_TEST_PEER_PORT 9123U

#include <NetworkTestHelpers.h>

typedef struct
{
  uint16_t srcPort;
  uint16_t dstPort;
  uint16_t length;
  uint16_t checksum;
} __attribute__((packed)) S_UDPTestHeader;

typedef struct
{
  uint32_t srcIPAddress;
  uint32_t dstIPAddress;
  uint8_t  reserved;
  uint8_t  protocol;
  uint16_t udpLength;
} __attribute__((packed)) S_UDPTestPseudoHeader;

typedef struct
{
  T_UDPHandle        handle;
  S_KernelSemaphore started;
  uint8_t            data;
  ssize_t            result;
} S_UDPBlockingReceiveContext;

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic      failures;
  uint32_t         workerIndex;
  uint32_t         iterations;
} S_UDPStressContext;

typedef struct
{
  S_UDPStressContext* pStress;
  S_KernelSemaphore*  pStartSemaphore;
  S_KernelSemaphore*  pReadySemaphore;
} S_UDPSameCoreContext;

static S_NetBuffer* _UDPTestCreateDatagram(S_NetworkDevice* pDevice,
                                           const uint16_t   kSrcPort,
                                           const uint16_t   kDstPort,
                                           const uint16_t   kUdpLength,
                                           const size_t     kBufferLength,
                                           const uint16_t   kChecksum)
{
  S_NetBuffer*       pBuffer;
  S_UDPTestHeader*   pHeader;

  pBuffer = NetBufferAllocate(pDevice, kBufferLength);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, kBufferLength);
    if (kBufferLength >= sizeof(S_UDPTestHeader))
    {
      pHeader = (S_UDPTestHeader*)pBuffer->pData;
      pHeader->srcPort = HTONS(kSrcPort);
      pHeader->dstPort = HTONS(kDstPort);
      pHeader->length = HTONS(kUdpLength);
      pHeader->checksum = kChecksum;
    }
    if (kBufferLength > sizeof(S_UDPTestHeader))
    {
      memset(pBuffer->pData + sizeof(S_UDPTestHeader),
             0x55,
             kBufferLength - sizeof(S_UDPTestHeader));
    }
    pBuffer->length = kBufferLength;
  }

  return pBuffer;
}

static bool _UDPTestChecksumValid(const S_IPV4Header*   pIPv4Header,
                                  const S_UDPTestHeader* pUDPHeader)
{
  S_UDPTestPseudoHeader pseudoHeader;
  uint8_t               checksumData[sizeof(S_UDPTestPseudoHeader) +
                                     sizeof(S_UDPTestHeader) + 4U];
  size_t                udpLength;

  udpLength = NTOHS(pUDPHeader->length);
  if (udpLength != sizeof(S_UDPTestHeader) + 4U)
  {
    return false;
  }

  pseudoHeader.srcIPAddress = pIPv4Header->srcIPAddress;
  pseudoHeader.dstIPAddress = pIPv4Header->dstIPAddress;
  pseudoHeader.reserved = 0;
  pseudoHeader.protocol = IPV4_PROTOCOL_UDP;
  pseudoHeader.udpLength = pUDPHeader->length;
  memcpy(checksumData, &pseudoHeader, sizeof(pseudoHeader));
  memcpy(checksumData + sizeof(pseudoHeader), pUDPHeader, udpLength);

  return NetChecksum(checksumData, sizeof(pseudoHeader) + udpLength) == 0;
}

static void* _UDPBlockingReceiveRoutine(void* pArg)
{
  S_UDPBlockingReceiveContext* pContext;

  pContext = (S_UDPBlockingReceiveContext*)pArg;
  (void)KernelSemaphorePost(&pContext->started);
  pContext->result = UDPReceiveFrom(pContext->handle,
                                    &pContext->data,
                                    sizeof(pContext->data),
                                    NULL,
                                    NULL,
                                    true,
                                    100000ULL);
  return NULL;
}

static void* _UDPStressRoutine(void* pArg)
{
  S_UDPStressContext* pContext;
  T_UDPHandle         handle;
  S_NetBuffer*        pDatagram;
  uint8_t             txData[] = {0xDE, 0xAD, 0xBE, 0xEF};
  uint8_t             rxData[sizeof(txData)];
  uint32_t            srcIP;
  uint16_t            srcPort;
  uint16_t            localPort;
  uint32_t            i;
  ssize_t             retVal;

  pContext = (S_UDPStressContext*)pArg;
  localPort = (uint16_t)(UDP_TEST_STRESS_LOCAL_PORT_BASE +
                         pContext->workerIndex);
  for (i = 0; i < pContext->iterations; ++i)
  {
    handle = UDPCreate();
    if (handle == UDP_INVALID_HANDLE)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }

    if (UDPBind(handle,
                pContext->pDevice,
                IPV4_ADDR_ANY,
                localPort) != 0)
    {
      AtomicIncrement32(&pContext->failures);
    }
    else if (UDPConnect(handle,
                        IPV4_ADDR_BROADCAST,
                        UDP_TEST_PEER_PORT) != 0)
    {
      AtomicIncrement32(&pContext->failures);
    }
    else
    {
      retVal = UDPSendTo(handle,
                         pContext->pDevice,
                         txData,
                         sizeof(txData),
                         IPV4_ADDR_ANY,
                         0,
                         false);
      if (retVal != (ssize_t)sizeof(txData))
      {
        AtomicIncrement32(&pContext->failures);
      }

      pDatagram = _UDPTestCreateDatagram(pContext->pDevice,
                                         UDP_TEST_PEER_PORT,
                                         localPort,
                                         sizeof(S_UDPTestHeader) +
                                           sizeof(rxData),
                                         sizeof(S_UDPTestHeader) +
                                           sizeof(rxData),
                                         0);
      if (pDatagram == NULL)
      {
        AtomicIncrement32(&pContext->failures);
      }
      else
      {
        pDatagram->ipHeaderLength = IPV4_HEADER_MIN_LEN;
        UDPReceiveDatagram(pDatagram,
                           IPV4_ADDR_BROADCAST,
                           IPV4_ADDR_BROADCAST);
        retVal = UDPReceiveFrom(handle,
                                rxData,
                                sizeof(rxData),
                                &srcIP,
                                &srcPort,
                                false,
                                    100000ULL);
        if (retVal != (ssize_t)sizeof(rxData) ||
            srcIP != IPV4_ADDR_BROADCAST ||
            srcPort != UDP_TEST_PEER_PORT ||
            memcmp(rxData, "\x55\x55\x55\x55", sizeof(rxData)) != 0)
        {
          AtomicIncrement32(&pContext->failures);
        }
      }
    }

    if (UDPClose(handle) != 0)
    {
      AtomicIncrement32(&pContext->failures);
    }
  }
  return NULL;
}

static void* _UDPSameCoreRoutine(void* pArg)
{
  S_UDPSameCoreContext* pContext;
  E_Return              error;

  pContext = (S_UDPSameCoreContext*)pArg;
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

  return _UDPStressRoutine(pContext->pStress);
}

static bool _UDPStressCapturedFramesValid(S_NetworkTestLink* pLink,
                                          S_NetworkDevice*   pDevice,
                                          const uint32_t     kExpectedCount)
{
  S_NetBuffer*     pBuffer;
  S_IPV4Header*    pIPv4Header;
  S_UDPTestHeader* pUDPHeader;
  uint32_t         i;
  uint32_t         txCount;
  uint32_t         srcPort;
  const uint8_t    kPayload[] = {0xDE, 0xAD, 0xBE, 0xEF};
  size_t           udpLength;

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
        pBuffer->length < ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN +
                            sizeof(S_UDPTestHeader) + sizeof(kPayload) ||
        pBuffer->pData[12] != 0x08 ||
        pBuffer->pData[13] != 0x00)
    {
      return false;
    }

    pIPv4Header = (S_IPV4Header*)(pBuffer->pData + ETH_HEADER_LEN);
    pUDPHeader = (S_UDPTestHeader*)(pBuffer->pData + ETH_HEADER_LEN +
                                    IPV4_HEADER_MIN_LEN);
    udpLength = NTOHS(pUDPHeader->length);
    srcPort = NTOHS(pUDPHeader->srcPort);
    if (pIPv4Header->versionIHL != 0x45 ||
        NTOHS(pIPv4Header->totalLength) !=
          IPV4_HEADER_MIN_LEN + sizeof(S_UDPTestHeader) + sizeof(kPayload) ||
        pIPv4Header->timeToLive != 64 ||
        pIPv4Header->protocol != IPV4_PROTOCOL_UDP ||
        pIPv4Header->srcIPAddress != pDevice->ipv4Address ||
        pIPv4Header->dstIPAddress != IPV4_ADDR_BROADCAST ||
        NetChecksum(pIPv4Header, IPV4_HEADER_MIN_LEN) != 0 ||
        srcPort < UDP_TEST_STRESS_LOCAL_PORT_BASE ||
        srcPort >= UDP_TEST_STRESS_LOCAL_PORT_BASE +
                     UDP_TEST_THREADS + UDP_TEST_SAME_CORE_THREADS ||
        NTOHS(pUDPHeader->dstPort) != UDP_TEST_PEER_PORT ||
        udpLength != sizeof(S_UDPTestHeader) + sizeof(kPayload) ||
        pUDPHeader->checksum == 0 ||
        _UDPTestChecksumValid(pIPv4Header, pUDPHeader) == false ||
        memcmp((uint8_t*)pUDPHeader + sizeof(S_UDPTestHeader),
               kPayload,
               sizeof(kPayload)) != 0)
    {
      return false;
    }
  }

  return true;
}

static void* _UDPTestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice   device;
  T_UDPHandle       handle;
  T_UDPHandle       duplicateHandle;
  T_UDPHandle       staleHandle;
  T_UDPHandle       freshHandle;
  T_UDPHandle       ephemeralHandle;
  T_UDPHandle       blockedHandle;
  S_NetBuffer*      pDatagram;
  uint8_t           rxData[16] = {0};
  const uint8_t     txData[] = {0xDE, 0xAD, 0xBE, 0xEF};
  uint32_t          srcIP;
  uint16_t          srcPort;
  uint8_t*          pUDP;
  S_IPV4Header*     pIPv4Header;
  S_UDPTestHeader*  pUDPHeader;
  uint32_t          originateSrcIP;
  uint32_t          rxCount;
  S_UDPBlockingReceiveContext blockingContext;
  S_KernelThread*   pBlockingThread;
  void*             blockingThreadResult;
  S_ICMPErrorInfo   errorInfo;
  S_UDPStressContext stress[UDP_TEST_THREADS];
  S_KernelThread*   threads[UDP_TEST_THREADS];
  S_UDPStressContext sameCoreStress[UDP_TEST_SAME_CORE_THREADS];
  S_UDPSameCoreContext sameCoreContexts[UDP_TEST_SAME_CORE_THREADS];
  S_KernelThread*   sameCoreThreads[UDP_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore startSemaphore;
  S_KernelSemaphore readySemaphore;
  S_CPUMask         cpuMask;
  char              name[32] = "UDP_STRESS";
  char              name2[32] = "UDP_BLOCK";
  char              sameCoreName[32] = "UDP_SAME_CORE";
  E_Return          error;
  ssize_t           retVal;
  uint32_t          i;
  uint32_t          cpuCount;
  void*             threadResult;
  uint32_t          createdThreads;
  uint32_t          cleanupIndex;
  uint32_t          expectedTxCount;
  bool              startSemaphoreInitialized;
  bool              readySemaphoreInitialized;
  bool              sameCoreStarted;
  bool              capturedFramesValid;
  bool              rxFrameSubmitted;

  (void)pArg;
  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device,
                                    &link,
                                    254,
                                    4,
                                    CPUGetId()) : ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_UDP_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_UDP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  handle = UDPCreate();
  TEST_POINT_ASSERT_POINTER(TEST_UDP_CREATE_ID,
                            handle != UDP_INVALID_HANDLE,
                            0,
                            (uintptr_t)handle,
                            TEST_UDP_ENABLED);
  if (handle == UDP_INVALID_HANDLE)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }

  retVal = UDPBind(handle,
                   &device,
                   device.ipv4Address,
                   UDP_TEST_LOCAL_PORT);
  TEST_POINT_ASSERT_INT(TEST_UDP_BIND_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);
  duplicateHandle = UDPCreate();
  retVal = UDPBind(duplicateHandle,
                   &device,
                   device.ipv4Address,
                   UDP_TEST_LOCAL_PORT);
  TEST_POINT_ASSERT_INT(TEST_UDP_DUPLICATE_BIND_ID,
                        retVal < 0,
                        -1,
                        retVal < 0 ? -1 : 0,
                        TEST_UDP_ENABLED);
  retVal = UDPConnect(handle,
                      IPV4_ADDR_BROADCAST,
                      UDP_TEST_PEER_PORT);
  TEST_POINT_ASSERT_INT(TEST_UDP_CONNECT_BROADCAST_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_CONNECT_ANY_ADDRESS_ID,
                        UDPConnect(handle,
                                   IPV4_ADDR_ANY,
                                   UDP_TEST_PEER_PORT) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_CONNECT_ZERO_PORT_ID,
                        UDPConnect(handle,
                                   UDP_TEST_PEER_IP,
                                   0) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_BIND_ALREADY_BOUND_ID,
                        UDPBind(handle,
                                &device,
                                device.ipv4Address,
                                UDP_TEST_LOCAL_PORT) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_BIND_UNAVAILABLE_ADDRESS_ID,
                        UDPBind(duplicateHandle,
                                &device,
                                0x0300A8C0U,
                                UDP_TEST_LOCAL_PORT + 1) == -EADDRNOTAVAIL,
                        -EADDRNOTAVAIL,
                        -EADDRNOTAVAIL,
                        TEST_UDP_ENABLED);

  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     IPV4_ADDR_BROADCAST,
                     UDP_TEST_PEER_PORT,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_SEND_BROADCAST_ID,
                        retVal == sizeof(txData),
                        sizeof(txData),
                        retVal,
                        TEST_UDP_ENABLED);
  pIPv4Header = (S_IPV4Header*)(link.lastFrame + ETH_HEADER_LEN);
  pUDPHeader = (S_UDPTestHeader*)(link.lastFrame + ETH_HEADER_LEN +
                                  IPV4_HEADER_MIN_LEN);
  TEST_POINT_ASSERT_UINT(TEST_UDP_IPV4_HEADER_ID,
                         link.lastFrameLength == ETH_MIN_FRAME_LEN &&
                           pIPv4Header->protocol == IPV4_PROTOCOL_UDP &&
                           NTOHS(pIPv4Header->totalLength) ==
                             IPV4_HEADER_MIN_LEN + sizeof(S_UDPTestHeader) +
                               sizeof(txData),
                         1,
                         pIPv4Header->protocol == IPV4_PROTOCOL_UDP,
                         TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_HEADER_AND_PAYLOAD_ID,
                         NTOHS(pUDPHeader->srcPort) == UDP_TEST_LOCAL_PORT &&
                           NTOHS(pUDPHeader->dstPort) == UDP_TEST_PEER_PORT &&
                           NTOHS(pUDPHeader->length) ==
                             sizeof(S_UDPTestHeader) + sizeof(txData) &&
                           memcmp((uint8_t*)pUDPHeader +
                                    sizeof(S_UDPTestHeader),
                                  txData,
                                  sizeof(txData)) == 0,
                         1,
                         NTOHS(pUDPHeader->length),
                         TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_CHECKSUM_ID,
                         pUDPHeader->checksum != 0 &&
                           _UDPTestChecksumValid(pIPv4Header, pUDPHeader),
                         1,
                         _UDPTestChecksumValid(pIPv4Header, pUDPHeader),
                         TEST_UDP_ENABLED);

  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     UDP_TEST_PEER_IP,
                     UDP_TEST_PEER_PORT,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_CONNECTED_DESTINATION_MISMATCH_ID,
                        retVal == -EISCONN,
                        -EISCONN,
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     IPV4_ADDR_ANY,
                     0,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_CONNECTED_SEND_ID,
                        retVal == sizeof(txData),
                        sizeof(txData),
                        retVal,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_MAX_PAYLOAD_ID,
                        UDPSendTo(handle,
                                  &device,
                                  txData,
                                  UDP_MAX_PAYLOAD_SIZE + 1U,
                                  IPV4_ADDR_BROADCAST,
                                  UDP_TEST_PEER_PORT,
                                  false) == -EMSGSIZE,
                        -EMSGSIZE,
                        -EMSGSIZE,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_DISCONNECT_ID,
                        UDPConnect(handle,
                                   IPV4_ADDR_ANY,
                                   0) == 0,
                        0,
                        0,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_DISCONNECTED_SEND_ID,
                        UDPSendTo(handle,
                                  &device,
                                  txData,
                                  sizeof(txData),
                                  IPV4_ADDR_ANY,
                                  0,
                                  false) == -EDESTADDRREQ,
                        -EDESTADDRREQ,
                        -EDESTADDRREQ,
                        TEST_UDP_ENABLED);
  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     IPV4_ADDR_BROADCAST,
                     UDP_TEST_PEER_PORT,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_SEND_AFTER_DISCONNECT_ID,
                        retVal == sizeof(txData),
                        sizeof(txData),
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPConnect(handle,
                      IPV4_ADDR_BROADCAST,
                      UDP_TEST_PEER_PORT);
  TEST_POINT_ASSERT_INT(TEST_UDP_RECONNECT_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);

  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_RECEIVE_EMPTY_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          true,
                          50U);
  TEST_POINT_ASSERT_INT(TEST_UDP_RECEIVE_TIMEOUT_ID,
                        retVal == -ETIMEDOUT,
                        -ETIMEDOUT,
                        retVal,
                        TEST_UDP_ENABLED);

  pDatagram = NetBufferAllocate(&device, 15);
  if (pDatagram != NULL)
  {
    pUDP = pDatagram->pData;
    memset(pUDP, 0, 15);
    *(uint16_t*)(pUDP + 0) = HTONS(UDP_TEST_PEER_PORT);
    *(uint16_t*)(pUDP + 2) = HTONS(UDP_TEST_LOCAL_PORT);
    *(uint16_t*)(pUDP + 4) = HTONS(11);
    memcpy(pUDP + 8, "udp", 3);
    pDatagram->length = 15;
    pDatagram->ipHeaderLength = IPV4_HEADER_MIN_LEN;
    rxFrameSubmitted = NetworkTestInjectIPv4Packet(
      &device,
      IPV4_ADDR_BROADCAST,
      device.ipv4Address,
      IPV4_PROTOCOL_UDP,
      pDatagram->pData,
      pDatagram->length);
    NetBufferFree(pDatagram);
  }
  else
  {
    rxFrameSubmitted = false;
  }
  TEST_POINT_ASSERT_UINT(TEST_UDP_NETMANAGER_RX_ID,
                         rxFrameSubmitted,
                         1,
                         rxFrameSubmitted ? 1 : 0,
                         TEST_UDP_ENABLED);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_RECEIVE_DATAGRAM_ID,
                        retVal == 3,
                        3,
                        retVal,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_RECEIVE_PAYLOAD_ID,
                         memcmp(rxData, "udp", 3) == 0,
                         1,
                         memcmp(rxData, "udp", 3) == 0,
                         TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_RECEIVE_SOURCE_ID,
                         srcIP == IPV4_ADDR_BROADCAST &&
                           srcPort == UDP_TEST_PEER_PORT,
                         1,
                         srcIP == IPV4_ADDR_BROADCAST &&
                           srcPort == UDP_TEST_PEER_PORT,
                         TEST_UDP_ENABLED);

  memset(&errorInfo, 0, sizeof(errorInfo));
  errorInfo.icmpType = ICMP_TYPE_DEST_UNREACHABLE;
  errorInfo.icmpCode = ICMP_CODE_PORT_UNREACHABLE;
  errorInfo.origSrcIP = device.ipv4Address;
  errorInfo.origProtocol = IPV4_PROTOCOL_UDP;
  errorInfo.origSrcPort = HTONS(UDP_TEST_LOCAL_PORT);
  errorInfo.origDstPort = HTONS(UDP_TEST_PEER_PORT);
  errorInfo.origDstIP = UDP_TEST_PEER_IP;
  errorInfo.origDstPort = HTONS(UDP_TEST_PEER_PORT + 1);
  UDPHandleICMPError(&errorInfo);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_ICMP_UNRELATED_ENDPOINT_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_UDP_ENABLED);
  errorInfo.origDstIP = IPV4_ADDR_BROADCAST;
  errorInfo.origDstPort = HTONS(UDP_TEST_PEER_PORT);
  UDPHandleICMPError(&errorInfo);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_ICMP_PORT_UNREACHABLE_ID,
                        retVal == -ECONNREFUSED,
                        -ECONNREFUSED,
                        retVal,
                        TEST_UDP_ENABLED);

  errorInfo.icmpCode = ICMP_CODE_FRAG_NEEDED;
  errorInfo.nextHopMtu = IPV4_HEADER_MIN_LEN + sizeof(S_UDPTestHeader);
  UDPHandleICMPError(&errorInfo);
  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     IPV4_ADDR_ANY,
                     0,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_ICMP_PATH_MTU_ID,
                        retVal == -EMSGSIZE,
                        -EMSGSIZE,
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPSendTo(handle,
                     &device,
                     txData,
                     sizeof(txData),
                     IPV4_ADDR_ANY,
                     0,
                     false);
  TEST_POINT_ASSERT_INT(TEST_UDP_ICMP_PATH_MTU_PERSISTENCE_ID,
                        retVal == -EMSGSIZE,
                        -EMSGSIZE,
                        retVal,
                        TEST_UDP_ENABLED);

  UDPReceiveDatagram(NULL,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader) - 1,
                                     sizeof(S_UDPTestHeader) - 1,
                                     0);
  UDPReceiveDatagram(pDatagram,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader) - 1,
                                     sizeof(S_UDPTestHeader),
                                     0);
  UDPReceiveDatagram(pDatagram,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader) + 1,
                                     sizeof(S_UDPTestHeader),
                                     0);
  UDPReceiveDatagram(pDatagram,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader),
                                     sizeof(S_UDPTestHeader),
                                     HTONS(1));
  UDPReceiveDatagram(pDatagram,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_MALFORMED_DATAGRAMS_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_UDP_ENABLED);

  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader),
                                     sizeof(S_UDPTestHeader),
                                     0);
  UDPReceiveDatagram(pDatagram,
                     IPV4_ADDR_BROADCAST,
                     device.ipv4Address);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          0,
                          NULL,
                          NULL,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_ZERO_LENGTH_RECEIVE_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);

  pDatagram = _UDPTestCreateDatagram(&device,
                                     UDP_TEST_PEER_PORT,
                                     UDP_TEST_LOCAL_PORT,
                                     sizeof(S_UDPTestHeader) + 1,
                                     sizeof(S_UDPTestHeader) + 1,
                                     0);
  UDPReceiveDatagram(pDatagram,
                     UDP_TEST_PEER_IP,
                     device.ipv4Address);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          &srcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_REMOTE_MISMATCH_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_UDP_ENABLED);

  for (rxCount = 0; rxCount < UDP_MAX_RX_DATAGRAMS + 1U; ++rxCount)
  {
    pDatagram = _UDPTestCreateDatagram(&device,
                                       UDP_TEST_PEER_PORT,
                                       UDP_TEST_LOCAL_PORT,
                                       sizeof(S_UDPTestHeader) + 1,
                                       sizeof(S_UDPTestHeader) + 1,
                                       0);
    if (pDatagram != NULL)
    {
      pDatagram->pData[sizeof(S_UDPTestHeader)] = (uint8_t)rxCount;
    }
    UDPReceiveDatagram(pDatagram,
                       IPV4_ADDR_BROADCAST,
                       device.ipv4Address);
  }
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          1,
                          NULL,
                          NULL,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_RX_QUEUE_FIRST_ID,
                        retVal == 1 && rxData[0] == 0,
                        1,
                        retVal,
                        TEST_UDP_ENABLED);
  for (rxCount = 1; rxCount < UDP_MAX_RX_DATAGRAMS; ++rxCount)
  {
    retVal = UDPReceiveFrom(handle,
                            rxData,
                            sizeof(rxData),
                            NULL,
                            NULL,
                            false,
                            100000ULL);
    if (retVal != 1 || rxData[0] != (uint8_t)rxCount)
    {
      break;
    }
  }
  TEST_POINT_ASSERT_UINT(TEST_UDP_RX_QUEUE_ORDER_ID,
                         rxCount == UDP_MAX_RX_DATAGRAMS,
                         UDP_MAX_RX_DATAGRAMS,
                         rxCount,
                         TEST_UDP_ENABLED);
  retVal = UDPReceiveFrom(handle,
                          rxData,
                          sizeof(rxData),
                          NULL,
                          NULL,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_RX_QUEUE_EMPTY_ID,
                        retVal == -EAGAIN,
                        -EAGAIN,
                        retVal,
                        TEST_UDP_ENABLED);

  ephemeralHandle = UDPCreate();
  retVal = UDPConnect(ephemeralHandle,
                      IPV4_ADDR_BROADCAST,
                      UDP_TEST_PEER_PORT);
  if (retVal == 0)
  {
    retVal = UDPSendTo(ephemeralHandle,
                       &device,
                       txData,
                       sizeof(txData),
                       IPV4_ADDR_ANY,
                       0,
                       false);
  }
  TEST_POINT_ASSERT_INT(TEST_UDP_EPHEMERAL_SEND_ID,
                        retVal == sizeof(txData),
                        sizeof(txData),
                        retVal,
                        TEST_UDP_ENABLED);
  pUDPHeader = (S_UDPTestHeader*)(link.lastFrame + ETH_HEADER_LEN +
                                  IPV4_HEADER_MIN_LEN);
  TEST_POINT_ASSERT_UINT(TEST_UDP_EPHEMERAL_PORT_RANGE_ID,
                         NTOHS(pUDPHeader->srcPort) >= 49152U &&
                           NTOHS(pUDPHeader->srcPort) <= 65535U,
                         1,
                         NTOHS(pUDPHeader->srcPort),
                         TEST_UDP_ENABLED);
  (void)UDPClose(ephemeralHandle);
  UDPHandleICMPError(NULL);

  TEST_POINT_ASSERT_INT(TEST_UDP_SEND_NULL_DATA_ID,
                        UDPSendTo(handle,
                                  &device,
                                  NULL,
                                  1,
                                  UDP_TEST_PEER_IP,
                                  UDP_TEST_PEER_PORT,
                                  false) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_RECEIVE_NULL_BUFFER_ID,
                        UDPReceiveFrom(handle,
                                       NULL,
                                       sizeof(rxData),
                                       &srcIP,
                                       &srcPort,
                                       false,
                                       100000ULL) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_UDP_ENABLED);

  staleHandle = handle;
  retVal = UDPClose(handle);
  TEST_POINT_ASSERT_INT(TEST_UDP_CLOSE_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPClose(staleHandle);
  TEST_POINT_ASSERT_INT(TEST_UDP_STALE_CLOSE_ID,
                        retVal == -EBADF,
                        -EBADF,
                        retVal,
                        TEST_UDP_ENABLED);
  retVal = UDPBind(staleHandle, &device, IPV4_ADDR_ANY, 1);
  TEST_POINT_ASSERT_INT(TEST_UDP_STALE_BIND_ID,
                        retVal == -EBADF,
                        -EBADF,
                        retVal,
                        TEST_UDP_ENABLED);

  originateSrcIP = 0;
  retVal = UDPReceiveFrom(staleHandle,
                          rxData,
                          sizeof(rxData),
                          &originateSrcIP,
                          &srcPort,
                          false,
                          100000ULL);
  TEST_POINT_ASSERT_INT(TEST_UDP_STALE_RECEIVE_ID,
                        retVal == -EBADF,
                        -EBADF,
                        retVal,
                        TEST_UDP_ENABLED);
  (void)UDPClose(duplicateHandle);

  freshHandle = UDPCreate();
  TEST_POINT_ASSERT_POINTER(TEST_UDP_FRESH_HANDLE_GENERATION_ID,
                            freshHandle != UDP_INVALID_HANDLE &&
                              freshHandle != staleHandle,
                            staleHandle,
                            freshHandle,
                            TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_UDP_STALE_REUSED_HANDLE_ID,
                        UDPClose(staleHandle) == -EBADF,
                        -EBADF,
                        -EBADF,
                        TEST_UDP_ENABLED);
  (void)UDPClose(freshHandle);

  blockedHandle = UDPCreate();
  retVal = UDPBind(blockedHandle,
                   &device,
                   device.ipv4Address,
                   UDP_TEST_LOCAL_PORT + 1);
  TEST_POINT_ASSERT_INT(TEST_UDP_BLOCKED_RECEIVE_BIND_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_UDP_ENABLED);
  memset(&blockingContext, 0, sizeof(blockingContext));
  blockingContext.handle = blockedHandle;
  error = KernelSemaphoreInit(&blockingContext.started,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_UDP_BLOCKED_RECEIVE_SEMAPHORE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_UDP_ENABLED);
  if (error == NO_ERROR)
  {
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, CPUGetId());
    error = CreateThread(&pBlockingThread,
                         true,
                         1,
                         name2,
                         0x2000,
                         cpuMask,
                         _UDPBlockingReceiveRoutine,
                         &blockingContext,
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_BLOCKED_RECEIVE_THREAD_CREATE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
    if (error == NO_ERROR)
    {
      (void)KernelSemaphoreWait(&blockingContext.started, INFINITE_TIME_VALUE);
      (void)SleepNs(10000000U, NULL);
      retVal = UDPClose(blockedHandle);
      TEST_POINT_ASSERT_INT(TEST_UDP_CLOSE_BLOCKED_RECEIVE_ID,
                            retVal == 0,
                            0,
                            retVal,
                            TEST_UDP_ENABLED);
      error = JoinThread(pBlockingThread, &blockingThreadResult);
      TEST_POINT_ASSERT_RCODE(TEST_UDP_BLOCKED_RECEIVE_THREAD_JOIN_ID,
                              error == NO_ERROR,
                              NO_ERROR,
                              error,
                              TEST_UDP_ENABLED);
      TEST_POINT_ASSERT_INT(TEST_UDP_BLOCKED_RECEIVE_INTERRUPTED_ID,
                            blockingContext.result == -EINTR,
                            -EINTR,
                            blockingContext.result,
                            TEST_UDP_ENABLED);
    }
    else
    {
      (void)UDPClose(blockedHandle);
    }
    error = KernelSemaphoreDestroy(&blockingContext.started);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_BLOCKED_RECEIVE_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
  }
  else
  {
    (void)UDPClose(blockedHandle);
  }

  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  NetworkTestDrainLink(&link);
  link.txCount = 0;
  for (i = 0; i < UDP_TEST_THREADS; ++i)
  {
    stress[i].pDevice = &device;
    stress[i].workerIndex = i;
    stress[i].iterations = UDP_TEST_ITERATIONS;
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         name,
                         0x2000,
                         cpuMask,
                         _UDPStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
    if (error != NO_ERROR)
    {
      for (cleanupIndex = 0; cleanupIndex < createdThreads; ++cleanupIndex)
      {
        error = JoinThread(threads[cleanupIndex], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_UDP_STRESS_THREAD_JOIN_ID(cleanupIndex),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_UDP_ENABLED);
        TEST_POINT_ASSERT_UINT(
          TEST_UDP_STRESS_THREAD_FAILURES_ID(cleanupIndex),
          stress[cleanupIndex].failures == 0,
          0,
          stress[cleanupIndex].failures,
          TEST_UDP_ENABLED);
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
    TEST_POINT_ASSERT_RCODE(TEST_UDP_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_UDP_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_UDP_ENABLED);
  }

  expectedTxCount = UDP_TEST_THREADS * UDP_TEST_ITERATIONS;
  capturedFramesValid = _UDPStressCapturedFramesValid(&link,
                                                      &device,
                                                      expectedTxCount);
  TEST_POINT_ASSERT_UINT(TEST_UDP_STRESS_TX_COUNT_ID,
                         capturedFramesValid &&
                           link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_STRESS_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_UDP_ENABLED);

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
  TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_UDP_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      for (i = 0; i < UDP_TEST_SAME_CORE_THREADS; ++i)
      {
        sameCoreStress[i].pDevice = &device;
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].workerIndex = i + UDP_TEST_THREADS;
        sameCoreStress[i].iterations = UDP_TEST_ITERATIONS;
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _UDPSameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_UDP_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_UDP_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        error = KernelSemaphorePost(&startSemaphore);
        TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_UDP_ENABLED);
      }

      sameCoreStarted = createdThreads == UDP_TEST_SAME_CORE_THREADS;
      expectedTxCount = createdThreads * UDP_TEST_ITERATIONS;
      for (i = 0; i < createdThreads; ++i)
      {
        error = JoinThread(sameCoreThreads[i], &threadResult);
        TEST_POINT_ASSERT_RCODE(TEST_UDP_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_UDP_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_UDP_SAME_CORE_THREAD_FAILURES_ID(i),
                               sameCoreStress[i].failures == 0,
                               0,
                               sameCoreStress[i].failures,
                               TEST_UDP_ENABLED);
      }
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_UDP_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_UDP_ENABLED);
  capturedFramesValid = _UDPStressCapturedFramesValid(&link,
                                                      &device,
                                                      expectedTxCount);
  TEST_POINT_ASSERT_UINT(TEST_UDP_SAME_CORE_TX_COUNT_ID,
                         capturedFramesValid &&
                           link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_UDP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_UDP_SAME_CORE_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_UDP_ENABLED);

  if (readySemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_UDP_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_UDP_ENABLED);
  }

  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void UDPTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "UDP_TEST";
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
                       _UDPTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_UDP_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_UDP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
