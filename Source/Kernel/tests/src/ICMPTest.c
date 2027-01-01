#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_ICMP_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <errno.h>
#include <Ethernet.h>
#include <ICMP.h>
#include <IPv4.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>

#define ICMP_TEST_THREADS 4U
#define ICMP_TEST_ITERATIONS 128U
#define ICMP_TEST_SAME_CORE_THREADS 8U
#define ICMP_TEST_SAME_CORE_ITERATIONS 64U
#define ICMP_TEST_ROUTE_IP 0x010200C0U
#define ICMP_TEST_ROUTE_BROADCAST 0xFF0200C0U

#include <NetworkTestHelpers.h>

typedef struct
{
  uint8_t  type;
  uint8_t  code;
  uint16_t checksum;
} __attribute__((packed)) S_ICMPTestHeader;

typedef struct
{
  uint16_t identifier;
  uint16_t sequenceNumber;
} __attribute__((packed)) S_ICMPTestEcho;

typedef struct
{
  uint16_t identifier;
  uint16_t sequenceNumber;
  uint32_t originateTimestamp;
  uint32_t receiveTimestamp;
  uint32_t transmitTimestamp;
} __attribute__((packed)) S_ICMPTestTimestamp;

typedef struct
{
  S_NetworkDevice* pDevice;
  T_U32Atomic      failures;
  uint32_t         iterations;
  uint16_t         identifier;
} S_ICMPStressContext;

typedef struct
{
  S_ICMPStressContext* pStress;
  S_KernelSemaphore*   pStartSemaphore;
  S_KernelSemaphore*   pReadySemaphore;
} S_ICMPSameCoreContext;

static void _ICMPTestProgress(const char* kpStep)
{
  KPrintf("[ICMPTest] %s\n", kpStep);
  KPrintfFlush();
}

static void _ICMPTestProgressIndexed(const char* kpStep,
                                    const uint32_t kIndex)
{
  KPrintf("[ICMPTest] %s %u\n", kpStep, kIndex);
  KPrintfFlush();
}

static S_NetBuffer* _ICMPTestCreateMessage(S_NetworkDevice* pDevice,
                                           const uint8_t    kType,
                                           const uint8_t    kCode,
                                           const size_t     kPayloadLength)
{
  S_NetBuffer*       pBuffer;
  S_ICMPTestHeader*  pHeader;
  size_t             messageLength;

  messageLength = sizeof(S_ICMPTestHeader) + kPayloadLength;
  pBuffer = NetBufferAllocate(pDevice, messageLength);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, messageLength);
    pHeader = (S_ICMPTestHeader*)pBuffer->pData;
    pHeader->type = kType;
    pHeader->code = kCode;
    pHeader->checksum = NetChecksum(pHeader, messageLength);
    pBuffer->length = messageLength;
  }

  return pBuffer;
}

static S_NetBuffer* _ICMPTestCreateReply(S_NetworkDevice* pDevice,
                                         const uint8_t*   kpRequest,
                                         const size_t     kRequestLength,
                                         const uint8_t    kReplyType,
                                         const bool       kWrongSequence)
{
  S_NetBuffer*       pBuffer;
  S_ICMPTestHeader*  pHeader;
  S_ICMPTestEcho*    pEcho;
  S_ICMPTestTimestamp* pTimestamp;

  pBuffer = NetBufferAllocate(pDevice, kRequestLength);
  if (pBuffer != NULL)
  {
    memcpy(pBuffer->pData, kpRequest, kRequestLength);
    pHeader = (S_ICMPTestHeader*)pBuffer->pData;
    pHeader->type = kReplyType;
    pHeader->checksum = 0;
    if (kReplyType == ICMP_TYPE_ECHO_REPLY && kWrongSequence == true)
    {
      pEcho = (S_ICMPTestEcho*)(pBuffer->pData + sizeof(*pHeader));
      pEcho->sequenceNumber =
        HTONS((uint16_t)(NTOHS(pEcho->sequenceNumber) + 1U));
    }
    else if (kReplyType == ICMP_TYPE_TIMESTAMP_REPLY)
    {
      pTimestamp =
        (S_ICMPTestTimestamp*)(pBuffer->pData + sizeof(*pHeader));
      pTimestamp->receiveTimestamp = HTONL(0x01020304U);
      pTimestamp->transmitTimestamp = HTONL(0x05060708U);
    }
    pHeader->checksum = NetChecksum(pHeader, kRequestLength);
    pBuffer->length = kRequestLength;
  }

  return pBuffer;
}

static ssize_t _ICMPTestSendWithReply(S_NetworkDevice* pDevice,
                                      S_NetBuffer*     pBuffer,
                                      const bool       kIsLastOfBurst,
                                      const bool       kIsBlocking)
{
  S_IPV4Header*   pIPv4Header;
  S_ICMPTestHeader* pICMPHeader;
  S_NetBuffer*    pWrongReply;
  S_NetBuffer*    pReply;
  size_t          icmpLength;
  ssize_t         retVal;

  (void)kIsLastOfBurst;
  (void)kIsBlocking;

  pIPv4Header = (S_IPV4Header*)(pBuffer->pData + ETH_HEADER_LEN);
  icmpLength = NTOHS(pIPv4Header->totalLength) - IPV4_HEADER_MIN_LEN;
  pICMPHeader = (S_ICMPTestHeader*)(pBuffer->pData + ETH_HEADER_LEN +
                                   IPV4_HEADER_MIN_LEN);
  pWrongReply = NULL;
  pReply = NULL;
  _ICMPTestProgress("send callback: building simulated reply");

  if (pICMPHeader->type == ICMP_TYPE_ECHO_REQUEST)
  {
    pWrongReply = _ICMPTestCreateReply(pDevice,
                                       (const uint8_t*)pICMPHeader,
                                       icmpLength,
                                       ICMP_TYPE_ECHO_REPLY,
                                       true);
    pReply = _ICMPTestCreateReply(pDevice,
                                  (const uint8_t*)pICMPHeader,
                                  icmpLength,
                                  ICMP_TYPE_ECHO_REPLY,
                                  false);
    if (pWrongReply == NULL || pReply == NULL)
    {
      NetBufferFree(pWrongReply);
      NetBufferFree(pReply);
      return -ENOMEM;
    }
  }
  else if (pICMPHeader->type == ICMP_TYPE_TIMESTAMP_REQUEST)
  {
    pReply = _ICMPTestCreateReply(pDevice,
                                  (const uint8_t*)pICMPHeader,
                                  icmpLength,
                                  ICMP_TYPE_TIMESTAMP_REPLY,
                                  false);
    if (pReply == NULL)
    {
      return -ENOMEM;
    }
  }

  _ICMPTestProgress("send callback: transmitting request");
  retVal = NetworkTestSend(pDevice,
                           pBuffer,
                           kIsLastOfBurst,
                           kIsBlocking);
  if (retVal >= 0)
  {
    if (pWrongReply != NULL)
    {
      _ICMPTestProgress("send callback: inject mismatched echo reply");
      ICMPReceiveFrame(pWrongReply,
                       pIPv4Header->dstIPAddress,
                       pDevice->ipv4Address);
    }
    if (pReply != NULL)
    {
      _ICMPTestProgress("send callback: inject matching reply");
      ICMPReceiveFrame(pReply,
                       pIPv4Header->dstIPAddress,
                       pDevice->ipv4Address);
    }
  }
  else
  {
    NetBufferFree(pWrongReply);
    NetBufferFree(pReply);
  }

  _ICMPTestProgress("send callback: complete");
  return retVal;
}

static void* _ICMPStressRoutine(void* pArg)
{
  S_ICMPStressContext* pContext;
  S_NetBuffer*         pBuffer;
  S_ICMPTestHeader*    pICMPHeader;
  S_ICMPTestEcho*      pEcho;
  uint8_t              payload[4];
  uint32_t             i;
  ssize_t              retVal;

  pContext = (S_ICMPStressContext*)pArg;
  for (i = 0; i < pContext->iterations; ++i)
  {
    payload[0] = (uint8_t)pContext->identifier;
    payload[1] = (uint8_t)(i >> 8);
    payload[2] = (uint8_t)i;
    payload[3] = 0xA5;
    retVal = ICMPSendEchoRequest(pContext->pDevice,
                                 pContext->pDevice->ipv4Address,
                                 IPV4_ADDR_BROADCAST,
                                 pContext->identifier,
                                 (uint16_t)i,
                                 payload,
                                 sizeof(payload));
    if (retVal != (ssize_t)sizeof(payload))
    {
      AtomicIncrement32(&pContext->failures);
    }

    pBuffer = NetBufferAllocate(pContext->pDevice, 4);
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    pBuffer->length = 1;
    ICMPReceiveFrame(pBuffer,
                     pContext->pDevice->ipv4Address,
                     IPV4_ADDR_BROADCAST);

    pBuffer = _ICMPTestCreateMessage(pContext->pDevice,
                                     ICMP_TYPE_ECHO_REPLY,
                                     0,
                                     sizeof(S_ICMPTestEcho));
    if (pBuffer == NULL)
    {
      AtomicIncrement32(&pContext->failures);
      continue;
    }
    pICMPHeader = (S_ICMPTestHeader*)pBuffer->pData;
    pEcho = (S_ICMPTestEcho*)(pBuffer->pData + sizeof(*pICMPHeader));
    pEcho->identifier = HTONS(pContext->identifier);
    pEcho->sequenceNumber = HTONS((uint16_t)i);
    pICMPHeader->checksum = 0;
    pICMPHeader->checksum = NetChecksum(pICMPHeader, pBuffer->length);
    ICMPReceiveFrame(pBuffer,
                     0x0200A8C0U,
                     pContext->pDevice->ipv4Address);
  }
  return NULL;
}

static void* _ICMPSameCoreRoutine(void* pArg)
{
  S_ICMPSameCoreContext* pContext;
  E_Return               error;

  pContext = (S_ICMPSameCoreContext*)pArg;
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

  return _ICMPStressRoutine(pContext->pStress);
}

static bool _ICMPTestCapturedFramesValid(S_NetworkTestLink* pLink)
{
  S_NetBuffer* pBuffer;
  uint32_t     i;
  uint32_t     txCount;

  txCount = pLink->txCount;
  if (txCount > NETWORK_TEST_MAX_TX_PACKETS)
  {
    return false;
  }

  for (i = 0; i < txCount; ++i)
  {
    pBuffer = pLink->transmittedBuffers[i];
    if (pBuffer == NULL ||
        pBuffer->length < ETH_HEADER_LEN +
                          IPV4_HEADER_MIN_LEN +
                          sizeof(S_ICMPTestHeader) +
                          sizeof(S_ICMPTestEcho) ||
        pBuffer->pData[12] != 0x08 ||
        pBuffer->pData[13] != 0x00 ||
        pBuffer->pData[ETH_HEADER_LEN + 9] != IPV4_PROTOCOL_ICMP ||
        pBuffer->pData[ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN] !=
          ICMP_TYPE_ECHO_REQUEST)
    {
      return false;
    }
  }

  return true;
}

static void* _ICMPTestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice   device;
  S_NetBuffer*      pBuffer;
  S_NetBuffer*      pReplyBuffer;
  S_IPV4Header*     pIPv4Header;
  S_ICMPTestHeader* pICMPHeader;
  S_ICMPStressContext stress[ICMP_TEST_THREADS];
  S_KernelThread*   threads[ICMP_TEST_THREADS];
  S_ICMPStressContext sameCoreStress[ICMP_TEST_SAME_CORE_THREADS];
  S_ICMPSameCoreContext sameCoreContexts[ICMP_TEST_SAME_CORE_THREADS];
  S_KernelThread*   sameCoreThreads[ICMP_TEST_SAME_CORE_THREADS];
  S_KernelSemaphore startSemaphore;
  S_KernelSemaphore readySemaphore;
  S_CPUMask         cpuMask;
  char              threadName[32] = "ICMP_STRESS";
  char              sameCoreName[32] = "ICMP_SAME_CORE";
  uint32_t          originateTimestamp;
  uint32_t          receiveTimestamp;
  uint32_t          transmitTimestamp;
  uint32_t          txIndex;
  uint32_t          replyReceiveTimestamp;
  uint32_t          replyTransmitTimestamp;
  uint32_t          cpuCount;
  uint32_t          i;
  uint32_t          createdThreads;
  uint32_t          cleanupIndex;
  uint32_t          expectedTxCount;
  const uint8_t     payload[] = {0xAA, 0x55, 0x13, 0x37};
  ssize_t           retVal;
  E_Return          error;
  void*             threadResult;
  bool              startSemaphoreInitialized;
  bool              readySemaphoreInitialized;
  bool              sameCoreStarted;
  bool              capturedFramesValid;
  bool              isStubRouteSelected;

  (void)pArg;

  _ICMPTestProgress("device initialization: start");
  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device,
                                    &link,
                                    254,
                                    2,
                                    CPUGetId()) : ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_ICMP_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ICMP_ENABLED);
  if (error != NO_ERROR)
  {
    NetworkTestDrainLink(&link);
    TEST_FRAMEWORK_END();
    return NULL;
  }

  _ICMPTestProgress("device initialization: complete");
  txIndex = link.txCount;
  _ICMPTestProgress("ICMPSendEchoRequest: valid request start");
  retVal = ICMPSendEchoRequest(&device,
                               device.ipv4Address,
                               IPV4_ADDR_BROADCAST,
                               0x1234,
                               1,
                               payload,
                               sizeof(payload));
  _ICMPTestProgress("ICMPSendEchoRequest: valid request returned");
  TEST_POINT_ASSERT_INT(TEST_ICMP_ECHO_REQUEST_SEND_ID,
                        retVal == sizeof(payload),
                        sizeof(payload),
                        retVal,
                        TEST_ICMP_ENABLED);
  if (retVal < 0 && link.txCount > txIndex)
  {
    NetworkTestForgetTransmission(&link, txIndex);
  }
  TEST_POINT_ASSERT_UINT(TEST_ICMP_ECHO_REQUEST_TX_COUNT_ID,
                         link.txCount == 1,
                         1,
                         link.txCount,
                         TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendEchoRequest: invalid payload start");
  retVal = ICMPSendEchoRequest(&device,
                               device.ipv4Address,
                               IPV4_ADDR_BROADCAST,
                               1,
                               1,
                               NULL,
                               sizeof(payload));
  TEST_POINT_ASSERT_INT(TEST_ICMP_ECHO_INVALID_PAYLOAD_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ICMP_ENABLED);
  _ICMPTestProgress("ICMPSendEchoRequest: NULL device start");
  retVal = ICMPSendEchoRequest(NULL,
                               0,
                               IPV4_ADDR_BROADCAST,
                               1,
                               1,
                               NULL,
                               0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ECHO_NULL_DEVICE_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ICMP_ENABLED);

  originateTimestamp = 0;
  txIndex = link.txCount;
  _ICMPTestProgress("ICMPSendTimestampRequest: valid request start");
  retVal = ICMPSendTimestampRequest(&device,
                                    device.ipv4Address,
                                    IPV4_ADDR_BROADCAST,
                                    0x4321,
                                    2,
                                    &originateTimestamp);
  _ICMPTestProgress("ICMPSendTimestampRequest: valid request returned");
  TEST_POINT_ASSERT_INT(TEST_ICMP_TIMESTAMP_REQUEST_SEND_ID,
                        retVal > 0,
                        1,
                        retVal,
                        TEST_ICMP_ENABLED);
  if (retVal < 0 && link.txCount > txIndex)
  {
    NetworkTestForgetTransmission(&link, txIndex);
  }
  TEST_POINT_ASSERT_UINT(TEST_ICMP_ORIGINATE_TIMESTAMP_ID,
                         originateTimestamp != 0,
                         1,
                         originateTimestamp != 0,
                         TEST_ICMP_ENABLED);
  _ICMPTestProgress("ICMPSendTimestampRequest: NULL output start");
  TEST_POINT_ASSERT_INT(TEST_ICMP_TIMESTAMP_NULL_OUTPUT_ID,
                        ICMPSendTimestampRequest(&device,
                                                 device.ipv4Address,
                                                 IPV4_ADDR_BROADCAST,
                                                 1,
                                                 1,
                                                 NULL) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_ICMP_ENABLED);

  pBuffer = NetBufferAllocate(&device, IPV4_HEADER_MIN_LEN);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, IPV4_HEADER_MIN_LEN);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x45;
    pBuffer->length = IPV4_HEADER_MIN_LEN;
  }
  _ICMPTestProgress("ICMPSendError: broadcast suppression start");
  retVal = ICMPSendError(pBuffer,
                         IPV4_ADDR_BROADCAST,
                         device.ipv4Address,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_BROADCAST_ERROR_SUPPRESSION_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_ICMP_ENABLED);
  _ICMPTestProgress("ICMPSendError: NULL buffer start");
  TEST_POINT_ASSERT_INT(TEST_ICMP_NULL_ERROR_BUFFER_ID,
                        ICMPSendError(NULL,
                                      device.ipv4Address,
                                      IPV4_ADDR_BROADCAST,
                                      ICMP_TYPE_DEST_UNREACHABLE,
                                      ICMP_CODE_HOST_UNREACHABLE,
                                      0) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPReceiveFrame: echo request with small MTU");
  device.netMTU = 20;
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_ECHO_REQUEST,
                                   0,
                                   sizeof(S_ICMPTestEcho));
  if (pBuffer != NULL)
  {
    ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  }
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_TIMESTAMP_REQUEST,
                                   0,
                                   sizeof(S_ICMPTestTimestamp));
  if (pBuffer != NULL)
  {
    _ICMPTestProgress("ICMPReceiveFrame: timestamp request with small MTU");
    ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  }
  device.netMTU = 1500;

  _ICMPTestProgress("ICMPReceiveFrame: short input buffer");
  pBuffer = NetBufferAllocate(&device, 4);
  if (pBuffer != NULL)
  {
    pBuffer->length = 1;
    ICMPReceiveFrame(pBuffer, device.ipv4Address, IPV4_ADDR_BROADCAST);
    _ICMPTestProgress("ICMPReceiveFrame: verify malformed-buffer reclamation");
    pBuffer = NetBufferAllocate(&device, 4);
    TEST_POINT_ASSERT_POINTER(TEST_ICMP_MALFORMED_RX_BUFFER_ID,
                              pBuffer != NULL,
                              0,
                              (uintptr_t)pBuffer,
                              TEST_ICMP_ENABLED);
    NetBufferFree(pBuffer);
  }
  _ICMPTestProgress("ICMPReceiveFrame: NULL buffer");
  ICMPReceiveFrame(NULL, device.ipv4Address, IPV4_ADDR_BROADCAST);

  _ICMPTestProgress("ICMPReceiveFrame: echo reply with invalid code");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_ECHO_REPLY,
                                   1,
                                   sizeof(S_ICMPTestEcho));
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: echo reply with unmatched sequence");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_ECHO_REPLY,
                                   0,
                                   sizeof(S_ICMPTestEcho));
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_ECHO_REPLY,
                                   0,
                                   sizeof(S_ICMPTestEcho));
  if (pBuffer != NULL)
  {
    ((S_ICMPTestHeader*)pBuffer->pData)->checksum = 0;
  }
  _ICMPTestProgress("ICMPReceiveFrame: echo reply with invalid checksum");
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: echo request with invalid code");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_ECHO_REQUEST,
                                   1,
                                   sizeof(S_ICMPTestEcho));
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: timestamp request with invalid code");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_TIMESTAMP_REQUEST,
                                   1,
                                   sizeof(S_ICMPTestTimestamp));
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: timestamp request with short payload");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_TIMESTAMP_REQUEST,
                                   0,
                                   sizeof(S_ICMPTestTimestamp) - 1);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: timestamp reply with invalid code");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_TIMESTAMP_REPLY,
                                   1,
                                   sizeof(S_ICMPTestTimestamp));
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: unsupported type");
  pBuffer = _ICMPTestCreateMessage(&device, 99, 0, 0);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: redirect");
  pBuffer = _ICMPTestCreateMessage(&device, ICMP_TYPE_REDIRECT, 0, 0);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: time exceeded");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_TIME_EXCEEDED,
                                   0,
                                   4 + IPV4_HEADER_MIN_LEN + 8);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: parameter problem");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_PARAMETER_PROBLEM,
                                   0,
                                   4 + IPV4_HEADER_MIN_LEN + 8);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: extended echo request code zero");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_EXTENDED_ECHO_REQUEST,
                                   0,
                                   0);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: extended echo request invalid code");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_EXTENDED_ECHO_REQUEST,
                                   1,
                                   0);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);
  _ICMPTestProgress("ICMPReceiveFrame: extended echo reply");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_EXTENDED_ECHO_REPLY,
                                   0,
                                   0);
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);

  _ICMPTestProgress("ICMPReceiveFrame: destination unreachable");
  pBuffer = _ICMPTestCreateMessage(&device,
                                   ICMP_TYPE_DEST_UNREACHABLE,
                                   ICMP_CODE_PORT_UNREACHABLE,
                                   4 + IPV4_HEADER_MIN_LEN + 8);
  if (pBuffer != NULL)
  {
    uint8_t* pQuotedIPv4;
    pQuotedIPv4 = pBuffer->pData + sizeof(S_ICMPTestHeader) + 4;
    pIPv4Header = (S_IPV4Header*)pQuotedIPv4;
    pIPv4Header->versionIHL = 0x45;
    pIPv4Header->protocol = IPV4_PROTOCOL_UDP;
    pIPv4Header->srcIPAddress = device.ipv4Address;
    pIPv4Header->dstIPAddress = 0x0200A8C0U;
    *(uint16_t*)(pQuotedIPv4 + IPV4_HEADER_MIN_LEN) = HTONS(12345);
    *(uint16_t*)(pQuotedIPv4 + IPV4_HEADER_MIN_LEN + 2) = HTONS(54321);
    pICMPHeader = (S_ICMPTestHeader*)pBuffer->pData;
    pICMPHeader->checksum = 0;
    pICMPHeader->checksum = NetChecksum(pBuffer->pData, pBuffer->length);
  }
  ICMPReceiveFrame(pBuffer, 0x0200A8C0U, device.ipv4Address);

  _ICMPTestProgress("ICMPSendError: short IPv4 packet");
  pBuffer = NetBufferAllocate(&device, 20);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 20);
    pBuffer->length = 19;
  }
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_SHORT_PACKET_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendError: noninitial fragment");
  pBuffer = NetBufferAllocate(&device, 20);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 20);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x45;
    pIPv4Header->flagsFragmentOffset = HTONS(1);
    pBuffer->length = 20;
  }
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_NONINITIAL_FRAGMENT_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendError: suppress ICMP error response");
  pBuffer = NetBufferAllocate(&device, 21);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 21);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x45;
    pIPv4Header->protocol = IPV4_PROTOCOL_ICMP;
    pBuffer->pData[IPV4_HEADER_MIN_LEN] = ICMP_TYPE_DEST_UNREACHABLE;
    pBuffer->length = 21;
  }
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_REPLY_SUPPRESSION_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendError: transmit failure");
  pBuffer = NetBufferAllocate(&device, 28);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 28);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x45;
    pIPv4Header->protocol = IPV4_PROTOCOL_UDP;
    pBuffer->length = 28;
  }
  device.netMTU = 20;
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  device.netMTU = 1500;
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_TRANSMIT_FAILURE_ID,
                        retVal == -EIO,
                        -EIO,
                        retVal,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendError: invalid IP version");
  pBuffer = NetBufferAllocate(&device, 20);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 20);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x65;
    pBuffer->length = 20;
  }
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_INVALID_VERSION_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ICMP_ENABLED);

  _ICMPTestProgress("ICMPSendError: invalid IP header length");
  pBuffer = NetBufferAllocate(&device, 20);
  if (pBuffer != NULL)
  {
    memset(pBuffer->pData, 0, 20);
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    pIPv4Header->versionIHL = 0x44;
    pBuffer->length = 20;
  }
  retVal = ICMPSendError(pBuffer,
                         device.ipv4Address,
                         0x0200A8C0U,
                         ICMP_TYPE_DEST_UNREACHABLE,
                         ICMP_CODE_HOST_UNREACHABLE,
                         0);
  TEST_POINT_ASSERT_INT(TEST_ICMP_ERROR_INVALID_IHL_ID,
                        retVal == -EINVAL,
                        -EINVAL,
                        retVal,
                        TEST_ICMP_ENABLED);

  device.operations.pSend = _ICMPTestSendWithReply;
  pReplyBuffer = NULL;
  _ICMPTestProgress("ICMPPing: begin synchronous echo test");
  retVal = ICMPPing(&device,
                    device.ipv4Address,
                    IPV4_ADDR_BROADCAST,
                    0x2345,
                    0x0067,
                    payload,
                    sizeof(payload),
                    100000ULL,
                    &pReplyBuffer);
  _ICMPTestProgress("ICMPPing: returned");
  TEST_POINT_ASSERT_INT(TEST_ICMP_PING_REPLY_LENGTH_ID,
                        retVal == sizeof(S_ICMPTestEcho) + sizeof(payload),
                        sizeof(S_ICMPTestEcho) + sizeof(payload),
                        retVal,
                        TEST_ICMP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ICMP_PING_REPLY_PAYLOAD_ID,
                         pReplyBuffer != NULL &&
                           pReplyBuffer->length ==
                             sizeof(S_ICMPTestEcho) + sizeof(payload) &&
                           memcmp(pReplyBuffer->pData +
                                    sizeof(S_ICMPTestEcho),
                                  payload,
                                  sizeof(payload)) == 0,
                         1,
                         pReplyBuffer != NULL,
                         TEST_ICMP_ENABLED);
  NetBufferFree(pReplyBuffer);

  originateTimestamp = 0;
  replyReceiveTimestamp = 0;
  replyTransmitTimestamp = 0;
  _ICMPTestProgress("ICMPRequestTimestamp: begin synchronous timestamp test");
  retVal = ICMPRequestTimestamp(&device,
                                device.ipv4Address,
                                IPV4_ADDR_BROADCAST,
                                0x2346,
                                0x0068,
                                100000ULL,
                                &originateTimestamp,
                                &replyReceiveTimestamp,
                                &replyTransmitTimestamp);
  _ICMPTestProgress("ICMPRequestTimestamp: returned");
  TEST_POINT_ASSERT_INT(TEST_ICMP_TIMESTAMP_REPLY_LENGTH_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_ICMP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ICMP_TIMESTAMP_REPLY_VALUES_ID,
                         replyReceiveTimestamp == 0x01020304U &&
                           replyTransmitTimestamp == 0x05060708U,
                         1,
                         replyReceiveTimestamp == 0x01020304U &&
                           replyTransmitTimestamp == 0x05060708U,
                         TEST_ICMP_ENABLED);

  device.operations.pSend = NetworkTestSend;
  pReplyBuffer = NULL;
  _ICMPTestProgress("ICMPPing: timeout without reply");
  retVal = ICMPPing(&device,
                    device.ipv4Address,
                    IPV4_ADDR_BROADCAST,
                    0x2347,
                    0x0069,
                    payload,
                    sizeof(payload),
                    50U,
                    &pReplyBuffer);
  TEST_POINT_ASSERT_INT(TEST_ICMP_PING_TIMEOUT_ID,
                        retVal == -ETIMEDOUT && pReplyBuffer == NULL,
                        -ETIMEDOUT,
                        retVal,
                        TEST_ICMP_ENABLED);

  originateTimestamp = 0;
  replyReceiveTimestamp = 0;
  replyTransmitTimestamp = 0;
  _ICMPTestProgress("ICMPRequestTimestamp: timeout without reply");
  retVal = ICMPRequestTimestamp(&device,
                                device.ipv4Address,
                                IPV4_ADDR_BROADCAST,
                                0x2348,
                                0x006A,
                                50U,
                                &originateTimestamp,
                                &replyReceiveTimestamp,
                                &replyTransmitTimestamp);
  TEST_POINT_ASSERT_INT(TEST_ICMP_TIMESTAMP_TIMEOUT_ID,
                        retVal == -ETIMEDOUT,
                        -ETIMEDOUT,
                        retVal,
                        TEST_ICMP_ENABLED);

  device.ipv4Address = ICMP_TEST_ROUTE_IP;
  device.ipv4Netmask = 0x00FFFFFFU;
  device.operations.pSend = _ICMPTestSendWithReply;
  pReplyBuffer = NULL;
  _ICMPTestProgress("ICMPPing: NULL device test");
  isStubRouteSelected =
    IPV4GetRouteDevice(ICMP_TEST_ROUTE_BROADCAST) == &device;
  if (isStubRouteSelected == true)
  {
    retVal = ICMPPing(NULL,
                      0,
                      ICMP_TEST_ROUTE_BROADCAST,
                      1,
                      1,
                      NULL,
                      0,
                      100000ULL,
                      &pReplyBuffer);
  }
  else
  {
    retVal = -ENETUNREACH;
  }
  TEST_POINT_ASSERT_INT(TEST_ICMP_NULL_PING_ID,
                        retVal == sizeof(S_ICMPTestEcho) &&
                          pReplyBuffer != NULL,
                        sizeof(S_ICMPTestEcho),
                        retVal,
                        TEST_ICMP_ENABLED);
  NetBufferFree(pReplyBuffer);

  originateTimestamp = 0;
  receiveTimestamp = 0;
  transmitTimestamp = 0;
  _ICMPTestProgress("ICMPRequestTimestamp: NULL device test");
  if (isStubRouteSelected == true)
  {
    retVal = ICMPRequestTimestamp(NULL,
                                  0,
                                  ICMP_TEST_ROUTE_BROADCAST,
                                  1,
                                  1,
                                  100000ULL,
                                  &originateTimestamp,
                                  &receiveTimestamp,
                                  &transmitTimestamp);
  }
  else
  {
    retVal = -ENETUNREACH;
  }
  TEST_POINT_ASSERT_INT(TEST_ICMP_NULL_TIMESTAMP_REQUEST_ID,
                        retVal == 0,
                        0,
                        retVal,
                        TEST_ICMP_ENABLED);
  device.operations.pSend = NetworkTestSend;
  device.ipv4Address = 0x0100A8C0U;
  device.ipv4Netmask = 0x00FFFFFFU;

  _ICMPTestProgress("multi-core stress: prepare");
  NetworkTestDrainLink(&link);
  link.txCount = 0;
  memset(stress, 0, sizeof(stress));
  cpuCount = CPUGetCount();
  createdThreads = 0;
  for (i = 0; i < ICMP_TEST_THREADS; ++i)
  {
    _ICMPTestProgressIndexed("multi-core stress: create worker", i);
    stress[i].pDevice = &device;
    stress[i].iterations = ICMP_TEST_ITERATIONS;
    stress[i].identifier = (uint16_t)(0x3000U + i);
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i % cpuCount);
    error = CreateThread(&threads[i],
                         true,
                         1,
                         threadName,
                         0x2000,
                         cpuMask,
                         _ICMPStressRoutine,
                         &stress[i],
                         NULL);
    TEST_POINT_ASSERT_RCODE(TEST_ICMP_STRESS_THREAD_CREATE_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ICMP_ENABLED);
    if (error != NO_ERROR)
    {
      for (cleanupIndex = 0; cleanupIndex < createdThreads; ++cleanupIndex)
      {
        _ICMPTestProgressIndexed("multi-core stress: cleanup join worker",
                                 cleanupIndex);
        (void)JoinThread(threads[cleanupIndex], &threadResult);
      }
      NetworkTestDisableRoute(&device);
      NetworkTestDrainLink(&link);
      TEST_FRAMEWORK_END();
      return NULL;
    }
    _ICMPTestProgressIndexed("multi-core stress: worker created", i);
    ++createdThreads;
  }
  for (i = 0; i < createdThreads; ++i)
  {
    _ICMPTestProgressIndexed("multi-core stress: wait for worker", i);
    error = JoinThread(threads[i], &threadResult);
    _ICMPTestProgressIndexed("multi-core stress: worker joined", i);
    TEST_POINT_ASSERT_RCODE(TEST_ICMP_STRESS_THREAD_JOIN_ID(i),
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ICMP_ENABLED);
    TEST_POINT_ASSERT_UINT(TEST_ICMP_STRESS_THREAD_FAILURES_ID(i),
                           stress[i].failures == 0,
                           0,
                           stress[i].failures,
                           TEST_ICMP_ENABLED);
  }
  expectedTxCount = ICMP_TEST_THREADS * ICMP_TEST_ITERATIONS;
  TEST_POINT_ASSERT_UINT(TEST_ICMP_STRESS_TX_COUNT_ID,
                         link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_ICMP_ENABLED);
  capturedFramesValid = _ICMPTestCapturedFramesValid(&link);
  TEST_POINT_ASSERT_UINT(TEST_ICMP_STRESS_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_ICMP_ENABLED);

  _ICMPTestProgress("same-core stress: prepare");
  NetworkTestDrainLink(&link);
  link.txCount = 0;

  startSemaphoreInitialized = false;
  readySemaphoreInitialized = false;
  sameCoreStarted = false;
  expectedTxCount = 0;
  _ICMPTestProgress("same-core stress: initialize start semaphore");
  error = KernelSemaphoreInit(&startSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_START_SEMAPHORE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ICMP_ENABLED);
  if (error == NO_ERROR)
  {
    startSemaphoreInitialized = true;
    _ICMPTestProgress("same-core stress: initialize ready semaphore");
    error = KernelSemaphoreInit(&readySemaphore,
                                KSEMAPHORE_FLAG_QUEUING_FIFO,
                                0);
    TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_READY_SEMAPHORE_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ICMP_ENABLED);
    if (error == NO_ERROR)
    {
      readySemaphoreInitialized = true;
      CPU_MASK_RESET(cpuMask);
      CPU_MASK_SET(cpuMask, CPUGetId());
      createdThreads = 0;
      for (i = 0; i < ICMP_TEST_SAME_CORE_THREADS; ++i)
      {
        _ICMPTestProgressIndexed("same-core stress: create worker", i);
        sameCoreStress[i].pDevice = &device;
        sameCoreStress[i].failures = 0;
        sameCoreStress[i].iterations = ICMP_TEST_SAME_CORE_ITERATIONS;
        sameCoreStress[i].identifier = (uint16_t)(0x4000U + i);
        sameCoreContexts[i].pStress = &sameCoreStress[i];
        sameCoreContexts[i].pStartSemaphore = &startSemaphore;
        sameCoreContexts[i].pReadySemaphore = &readySemaphore;
        error = CreateThread(&sameCoreThreads[i],
                             true,
                             1,
                             sameCoreName,
                             0x2000,
                             cpuMask,
                             _ICMPSameCoreRoutine,
                             &sameCoreContexts[i],
                             NULL);
        TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_THREAD_CREATE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ICMP_ENABLED);
        if (error != NO_ERROR)
        {
          break;
        }
        _ICMPTestProgressIndexed("same-core stress: worker created", i);
        ++createdThreads;
      }

      for (i = 0; i < createdThreads; ++i)
      {
        _ICMPTestProgressIndexed("same-core stress: wait for ready worker", i);
        error = KernelSemaphoreWait(&readySemaphore, INFINITE_TIME_VALUE);
        _ICMPTestProgressIndexed("same-core stress: worker ready", i);
        TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_READY_WAIT_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ICMP_ENABLED);
      }
      for (i = 0; i < createdThreads; ++i)
      {
        _ICMPTestProgressIndexed("same-core stress: release worker", i);
        error = KernelSemaphorePost(&startSemaphore);
        _ICMPTestProgressIndexed("same-core stress: worker released", i);
        TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_RELEASE_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ICMP_ENABLED);
      }
      sameCoreStarted = createdThreads == ICMP_TEST_SAME_CORE_THREADS;
      expectedTxCount = createdThreads * ICMP_TEST_SAME_CORE_ITERATIONS;

      for (i = 0; i < createdThreads; ++i)
      {
        _ICMPTestProgressIndexed("same-core stress: wait for worker", i);
        error = JoinThread(sameCoreThreads[i], &threadResult);
        _ICMPTestProgressIndexed("same-core stress: worker joined", i);
        TEST_POINT_ASSERT_RCODE(TEST_ICMP_SAME_CORE_THREAD_JOIN_ID(i),
                                error == NO_ERROR,
                                NO_ERROR,
                                error,
                                TEST_ICMP_ENABLED);
        TEST_POINT_ASSERT_UINT(TEST_ICMP_SAME_CORE_THREAD_FAILURES_ID(i),
                               sameCoreStress[i].failures == 0,
                               0,
                               sameCoreStress[i].failures,
                               TEST_ICMP_ENABLED);
      }
    }
  }

  TEST_POINT_ASSERT_UINT(TEST_ICMP_SAME_CORE_THREAD_COUNT_ID,
                         sameCoreStarted,
                         1,
                         sameCoreStarted ? 1 : 0,
                         TEST_ICMP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_ICMP_SAME_CORE_TX_COUNT_ID,
                         link.txCount == expectedTxCount,
                         expectedTxCount,
                         link.txCount,
                         TEST_ICMP_ENABLED);
  capturedFramesValid = _ICMPTestCapturedFramesValid(&link);
  TEST_POINT_ASSERT_UINT(TEST_ICMP_SAME_CORE_FRAME_VALID_ID,
                         capturedFramesValid,
                         1,
                         capturedFramesValid ? 1 : 0,
                         TEST_ICMP_ENABLED);

  if (readySemaphoreInitialized)
  {
    _ICMPTestProgress("same-core stress: destroy ready semaphore");
    error = KernelSemaphoreDestroy(&readySemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ICMP_READY_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ICMP_ENABLED);
  }
  if (startSemaphoreInitialized)
  {
    _ICMPTestProgress("same-core stress: destroy start semaphore");
    error = KernelSemaphoreDestroy(&startSemaphore);
    TEST_POINT_ASSERT_RCODE(TEST_ICMP_START_SEMAPHORE_DESTROY_ID,
                            error == NO_ERROR,
                            NO_ERROR,
                            error,
                            TEST_ICMP_ENABLED);
  }

  _ICMPTestProgress("test cleanup: disable route and drain device");
  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  _ICMPTestProgress("test complete");
  TEST_FRAMEWORK_END();
  return NULL;
}

void ICMPTest(void)
{
  E_Return        error;
  S_CPUMask       cpuMask;
  S_KernelThread* pTestThread;
  char            name[32] = "ICMP_TEST";
  uint32_t        cpu;

  CPU_MASK_RESET(cpuMask);
  for (cpu = 0; cpu < CPUGetCount(); ++cpu)
  {
    CPU_MASK_SET(cpuMask, cpu);
  }
  _ICMPTestProgress("test entry: create ICMP test thread");
  error = CreateThread(&pTestThread,
                       true,
                       0,
                       name,
                       0x3000,
                       cpuMask,
                       _ICMPTestRoutine,
                       NULL,
                       NULL);
  _ICMPTestProgress("test entry: ICMP test thread creation returned");
  TEST_POINT_ASSERT_RCODE(TEST_ICMP_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_ICMP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
