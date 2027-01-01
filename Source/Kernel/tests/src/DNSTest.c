#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_DNS_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <DNS.h>
#include <errno.h>
#include <Ethernet.h>
#include <IPv4.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <UDP.h>

#include <NetworkTestHelpers.h>

#define DNS_TEST_SERVER_IP 0x0200A8C0U
#define DNS_TEST_RESOLVED_IP 0x04030201U

typedef struct
{
  uint16_t srcPort;
  uint16_t dstPort;
  uint16_t length;
  uint16_t checksum;
} __attribute__((packed)) S_DNSTestUDPHeader;

typedef struct
{
  uint16_t transactionId;
  uint16_t flags;
  uint16_t questionCount;
  uint16_t answerCount;
  uint16_t authorityCount;
  uint16_t additionalCount;
} __attribute__((packed)) S_DNSTestHeader;

typedef struct
{
  uint16_t hwType;
  uint16_t protocolType;
  uint8_t hwLen;
  uint8_t protLen;
  uint16_t opCode;
  uint8_t sha[ETH_ADDR_LEN];
  uint32_t spa;
  uint8_t tha[ETH_ADDR_LEN];
  uint32_t tpa;
} __attribute__((packed)) S_DNSTestARPHeader;

typedef enum
{
  DNS_TEST_MODE_A,
  DNS_TEST_MODE_AAAA,
  DNS_TEST_MODE_CNAME,
  DNS_TEST_MODE_CNAME_LOOP,
  DNS_TEST_MODE_NO_RESPONSE,
  DNS_TEST_MODE_NXDOMAIN,
  DNS_TEST_MODE_NO_ANSWER,
  DNS_TEST_MODE_BAD_ID,
  DNS_TEST_MODE_BAD_SOURCE,
  DNS_TEST_MODE_TRUNCATED,
  DNS_TEST_MODE_SERVFAIL,
  DNS_TEST_MODE_SHORT_RESPONSE,
  DNS_TEST_MODE_BAD_A_LENGTH,
  DNS_TEST_MODE_BAD_COMPRESSION,
  DNS_TEST_MODE_BAD_PORT
} E_DNSTestMode;

typedef struct
{
  E_DNSTestMode    mode;
  T_U32Atomic      queryCount;
  T_U32Atomic      injectionFailures;
} S_DNSTestContext;

static S_DNSTestContext* spDNSTestContext;

static bool _DNSTestInjectUDPResponse(S_NetworkDevice* pDevice,
                                      const uint32_t   kSourceIP,
                                      const uint32_t   kDestinationIP,
                                      const uint16_t   kSourcePort,
                                      const uint16_t   kDestinationPort,
                                      const uint8_t*   kpPayload,
                                      const size_t     kPayloadLength);

static void _DNSTestWrite16(uint8_t* pBuffer, const uint16_t kValue)
{
  uint16_t networkValue;

  networkValue = HTONS(kValue);
  memcpy(pBuffer, &networkValue, sizeof(networkValue));
}

static void _DNSTestWrite32(uint8_t* pBuffer, const uint32_t kValue)
{
  uint32_t networkValue;

  networkValue = HTONL(kValue);
  memcpy(pBuffer, &networkValue, sizeof(networkValue));
}

static bool _DNSTestFindQuestion(const uint8_t* kpMessage,
                                 const size_t   kMessageLength,
                                 size_t*        pQuestionEnd,
                                 char*          pName,
                                 const size_t   kNameLength)
{
  size_t offset;
  size_t outputOffset;
  uint8_t labelLength;
  bool valid;

  valid = false;
  if (kpMessage != NULL && pQuestionEnd != NULL &&
      kMessageLength >= sizeof(S_DNSTestHeader) && pName != NULL &&
      kNameLength > 0)
  {
    offset = sizeof(S_DNSTestHeader);
    outputOffset = 0;
    while (offset < kMessageLength)
    {
      labelLength = kpMessage[offset++];
      if (labelLength == 0)
      {
        if (offset + 4U <= kMessageLength)
        {
          *pQuestionEnd = offset + 4U;
          pName[outputOffset] = '\0';
          valid = true;
        }
        break;
      }
      if (labelLength > 63U || offset + labelLength > kMessageLength ||
          outputOffset + labelLength + (outputOffset > 0 ? 1U : 0U) >=
            kNameLength)
      {
        break;
      }
      if (outputOffset > 0)
      {
        pName[outputOffset++] = '.';
      }
      memcpy(&pName[outputOffset], &kpMessage[offset], labelLength);
      outputOffset += labelLength;
      offset += labelLength;
    }
  }
  return valid;
}

static size_t _DNSTestEncodeName(const char* kpName,
                                uint8_t*     pBuffer,
                                const size_t kBufferLength)
{
  size_t nameLength;
  size_t labelStart;
  size_t labelLength;
  size_t outputLength;
  size_t i;

  nameLength = strlen(kpName);
  outputLength = 0;
  labelStart = 0;
  for (i = 0; i <= nameLength; ++i)
  {
    if (i == nameLength || kpName[i] == '.')
    {
      labelLength = i - labelStart;
      if (labelLength == 0 || labelLength > 63U ||
          outputLength + labelLength + 2U > kBufferLength)
      {
        return 0;
      }
      pBuffer[outputLength++] = (uint8_t)labelLength;
      memcpy(&pBuffer[outputLength], &kpName[labelStart], labelLength);
      outputLength += labelLength;
      labelStart = i + 1U;
    }
  }
  if (outputLength >= kBufferLength)
  {
    return 0;
  }
  pBuffer[outputLength++] = 0;
  return outputLength;
}

static bool _DNSTestInjectARPReply(S_NetworkDevice* pDevice)
{
  uint8_t frame[ETH_HEADER_LEN + sizeof(S_DNSTestARPHeader)];
  S_EthernetHeader* pEthernet;
  S_DNSTestARPHeader* pARP;
  uint8_t serverMAC[ETH_ADDR_LEN] = {0x02, 0xA8, 0x00, 0x00, 0x00, 0x02};

  pEthernet = (S_EthernetHeader*)frame;
  UnpackMACAddress(pDevice->macAddress, pEthernet->dstMAC);
  memcpy(pEthernet->srcMAC, serverMAC, sizeof(serverMAC));
  pEthernet->protocol = HTONS(ETH_TYPE_ARP);

  pARP = (S_DNSTestARPHeader*)(frame + ETH_HEADER_LEN);
  memset(pARP, 0, sizeof(*pARP));
  pARP->hwType = HTONS(1U);
  pARP->protocolType = HTONS(ETH_TYPE_IPV4);
  pARP->hwLen = ETH_ADDR_LEN;
  pARP->protLen = (uint8_t)sizeof(uint32_t);
  pARP->opCode = HTONS(2U);
  memcpy(pARP->sha, serverMAC, sizeof(serverMAC));
  pARP->spa = DNS_TEST_SERVER_IP;
  UnpackMACAddress(pDevice->macAddress, pARP->tha);
  pARP->tpa = pDevice->ipv4Address;

  return NetworkTestInjectFrame(pDevice, frame, sizeof(frame));
}

static bool _DNSTestBuildResponse(S_DNSTestContext* pContext,
                                  const uint8_t*     kpQuery,
                                  const size_t       kQueryLength,
                                  uint8_t*           pResponse,
                                  size_t*            pResponseLength)
{
  S_DNSTestHeader* pHeader;
  size_t questionEnd;
  size_t responseLength;
  size_t rdataLength;
  size_t nameLength;
  uint16_t queryType;
  uint32_t resolvedIPv4;
  uint32_t ttl;
  uint8_t address[16];
  char queryName[256];
  E_DNSTestMode mode;

  if (_DNSTestFindQuestion(kpQuery,
                           kQueryLength,
                           &questionEnd,
                           queryName,
                           sizeof(queryName)) == false)
  {
    return false;
  }

  mode = pContext->mode;
  if (mode == DNS_TEST_MODE_CNAME &&
      strcmp(queryName, "alias.test") == 0)
  {
    mode = DNS_TEST_MODE_A;
  }

  if (mode == DNS_TEST_MODE_SHORT_RESPONSE)
  {
    memcpy(pResponse, kpQuery, sizeof(S_DNSTestHeader));
    pHeader = (S_DNSTestHeader*)pResponse;
    pHeader->flags = HTONS(0x8180U);
    pHeader->answerCount = 0;
    *pResponseLength = sizeof(uint32_t);
    return true;
  }

  memcpy(pResponse, kpQuery, questionEnd);
  pHeader = (S_DNSTestHeader*)pResponse;
  pHeader->flags = HTONS(0x8180U);
  pHeader->answerCount = 0;
  responseLength = questionEnd;

  if (mode == DNS_TEST_MODE_BAD_ID)
  {
    pHeader->transactionId ^= HTONS(1U);
  }
  else if (mode == DNS_TEST_MODE_NXDOMAIN)
  {
    pHeader->flags = HTONS(0x8183U);
  }
  else if (mode == DNS_TEST_MODE_TRUNCATED)
  {
    pHeader->flags = HTONS(0x8380U);
  }
  else if (mode == DNS_TEST_MODE_SERVFAIL)
  {
    pHeader->flags = HTONS(0x8182U);
  }
  else if (mode != DNS_TEST_MODE_NO_ANSWER)
  {
    memcpy(&queryType, &kpQuery[questionEnd - 4U], sizeof(queryType));
    queryType = NTOHS(queryType);
    if (mode == DNS_TEST_MODE_BAD_COMPRESSION)
    {
      pResponse[responseLength] =
        (uint8_t)(0xC0U | ((responseLength >> 8U) & 0x3FU));
      pResponse[responseLength + 1U] = (uint8_t)responseLength;
      responseLength += 2U;
    }
    else
    {
      pResponse[responseLength++] = 0xC0;
      pResponse[responseLength++] = 0x0C;
    }
    if (mode == DNS_TEST_MODE_BAD_COMPRESSION)
    {
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite32(&pResponse[responseLength], 60U);
      responseLength += sizeof(uint32_t);
      _DNSTestWrite16(&pResponse[responseLength], 4U);
      responseLength += sizeof(uint16_t);
      memset(&pResponse[responseLength], 0, 4U);
      responseLength += 4U;
    }
    else if ((pContext->mode == DNS_TEST_MODE_CNAME &&
              strcmp(queryName, "alias.test") != 0) ||
             pContext->mode == DNS_TEST_MODE_CNAME_LOOP)
    {
      _DNSTestWrite16(&pResponse[responseLength], 5U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite32(&pResponse[responseLength], 60U);
      responseLength += sizeof(uint32_t);
      nameLength = _DNSTestEncodeName(
                                      pContext->mode ==
                                        DNS_TEST_MODE_CNAME_LOOP ?
                                        "loop.test" : "alias.test",
                                      &pResponse[responseLength + 2U],
                                      512U - responseLength - 2U);
      if (nameLength == 0)
      {
        return false;
      }
      _DNSTestWrite16(&pResponse[responseLength], (uint16_t)nameLength);
      responseLength += sizeof(uint16_t) + nameLength;
    }
    else if (mode == DNS_TEST_MODE_AAAA || queryType == 28U)
    {
      memset(address, 0, sizeof(address));
      address[0] = 0x20;
      address[1] = 0x01;
      address[2] = 0x0D;
      address[3] = 0xB8;
      address[15] = 0x01;
      _DNSTestWrite16(&pResponse[responseLength], 28U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite32(&pResponse[responseLength], 60U);
      responseLength += sizeof(uint32_t);
      _DNSTestWrite16(&pResponse[responseLength], (uint16_t)sizeof(address));
      responseLength += sizeof(uint16_t);
      memcpy(&pResponse[responseLength], address, sizeof(address));
      responseLength += sizeof(address);
    }
    else
    {
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      _DNSTestWrite16(&pResponse[responseLength], 1U);
      responseLength += sizeof(uint16_t);
      ttl = 1U;
      _DNSTestWrite32(&pResponse[responseLength], ttl);
      responseLength += sizeof(uint32_t);
      rdataLength = mode == DNS_TEST_MODE_BAD_A_LENGTH ? 3U : 4U;
      _DNSTestWrite16(&pResponse[responseLength], (uint16_t)rdataLength);
      responseLength += sizeof(uint16_t);
      resolvedIPv4 = DNS_TEST_RESOLVED_IP;
      memcpy(&pResponse[responseLength], &resolvedIPv4, rdataLength);
      responseLength += rdataLength;
    }
    pHeader->answerCount = HTONS(1U);
  }

  *pResponseLength = responseLength;
  return true;
}

static ssize_t _DNSTestSend(S_NetworkDevice* pDevice,
                            S_NetBuffer*     pBuffer,
                            const bool       kIsLastOfBurst,
                            const bool       kIsBlocking)
{
  S_DNSTestContext* pContext;
  S_IPV4Header* pIPv4;
  S_DNSTestUDPHeader* pUDP;
  uint8_t* pQuery;
  uint8_t response[512];
  size_t queryLength;
  size_t responseLength;
  uint32_t sourceIP;

  pContext = spDNSTestContext;
  if (NetworkTestSend(pDevice,
                      pBuffer,
                      kIsLastOfBurst,
                      kIsBlocking) < 0 ||
      pBuffer->length < ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN +
                        sizeof(S_DNSTestUDPHeader))
  {
    return -EIO;
  }
  if (NTOHS(((S_EthernetHeader*)pBuffer->pData)->protocol) != ETH_TYPE_IPV4)
  {
    return (ssize_t)pBuffer->length;
  }

  pIPv4 = (S_IPV4Header*)(pBuffer->pData + ETH_HEADER_LEN);
  if (pIPv4->protocol != IPV4_PROTOCOL_UDP)
  {
    return (ssize_t)pBuffer->length;
  }
  pUDP = (S_DNSTestUDPHeader*)((uint8_t*)pIPv4 + IPV4_HEADER_MIN_LEN);
  if (NTOHS(pUDP->dstPort) != 53U)
  {
    return (ssize_t)pBuffer->length;
  }

  queryLength = NTOHS(pUDP->length) - sizeof(*pUDP);
  pQuery = (uint8_t*)pUDP + sizeof(*pUDP);
  AtomicIncrement32(&pContext->queryCount);
  if (pContext->mode == DNS_TEST_MODE_NO_RESPONSE)
  {
    return (ssize_t)pBuffer->length;
  }
  if (_DNSTestBuildResponse(pContext,
                            pQuery,
                            queryLength,
                            response,
                            &responseLength) == false)
  {
    AtomicIncrement32(&pContext->injectionFailures);
    return (ssize_t)pBuffer->length;
  }

  sourceIP = pContext->mode == DNS_TEST_MODE_BAD_SOURCE ?
             DNS_TEST_SERVER_IP + 1U : DNS_TEST_SERVER_IP;
  if (_DNSTestInjectUDPResponse(pDevice,
                                sourceIP,
                                pDevice->ipv4Address,
                                pContext->mode == DNS_TEST_MODE_BAD_PORT ?
                                  54U : 53U,
                                NTOHS(pUDP->srcPort),
                                response,
                                responseLength) == false)
  {
    AtomicIncrement32(&pContext->injectionFailures);
  }

  return (ssize_t)pBuffer->length;
}

static bool _DNSTestInjectUDPResponse(S_NetworkDevice* pDevice,
                                      const uint32_t   kSourceIP,
                                      const uint32_t   kDestinationIP,
                                      const uint16_t   kSourcePort,
                                      const uint16_t   kDestinationPort,
                                      const uint8_t*   kpPayload,
                                      const size_t     kPayloadLength)
{
  S_DNSTestUDPHeader udpHeader;
  uint8_t datagram[sizeof(udpHeader) + 512U];

  if (kPayloadLength > 512U)
  {
    return false;
  }
  udpHeader.srcPort = HTONS(kSourcePort);
  udpHeader.dstPort = HTONS(kDestinationPort);
  udpHeader.length = HTONS((uint16_t)(sizeof(udpHeader) + kPayloadLength));
  udpHeader.checksum = 0;
  memcpy(datagram, &udpHeader, sizeof(udpHeader));
  memcpy(datagram + sizeof(udpHeader), kpPayload, kPayloadLength);
  udpHeader.checksum = NetPseudoHeaderChecksum(kSourceIP,
                                                kDestinationIP,
                                                IPV4_PROTOCOL_UDP,
                                                (uint16_t)(sizeof(udpHeader) +
                                                           kPayloadLength),
                                                datagram);
  if (udpHeader.checksum == 0)
  {
    udpHeader.checksum = 0xFFFFU;
  }
  memcpy(datagram, &udpHeader, sizeof(udpHeader));
  return NetworkTestInjectIPv4Packet(pDevice,
                                     kSourceIP,
                                     kDestinationIP,
                                     IPV4_PROTOCOL_UDP,
                                     datagram,
                                     sizeof(udpHeader) + kPayloadLength);
}

static void* _DNSTestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice device;
  static S_DNSTestContext context;
  uint32_t resolvedIPv4;
  uint8_t resolvedIPv6[16];
  char invalidHostname[65];
  uint8_t expectedIPv6[16] =
    {0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  uint32_t before;
  int32_t result;
  E_Return error;
  (void)pArg;

  context.mode = DNS_TEST_MODE_A;
  context.queryCount = 0;
  context.injectionFailures = 0;
  spDNSTestContext = &context;
  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device, &link, 254, 5, CPUGetId()) :
          ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_DNS_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DNS_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
    return NULL;
  }
  device.operations.pSend = _DNSTestSend;
  device.ipv4DnsPrimary = DNS_TEST_SERVER_IP;
  if (_DNSTestInjectARPReply(&device) == false)
  {
    TEST_POINT_ASSERT_UINT(TEST_DNS_ARP_SEED_ID, 0, 1, 0, TEST_DNS_ENABLED);
    NetworkTestDisableRoute(&device);
    TEST_FRAMEWORK_END();
    return NULL;
  }
  TEST_POINT_ASSERT_UINT(TEST_DNS_ARP_SEED_ID, 1, 1, 1, TEST_DNS_ENABLED);

  resolvedIPv4 = 0;
  result = DNSResolve("192.0.2.1", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_IPV4_LITERAL_ID,
                        result == 0 && resolvedIPv4 == 0x010200C0U,
                        0,
                        result,
                        TEST_DNS_ENABLED);
  result = DNSResolveIPv6("2001:db8::1", resolvedIPv6);
  TEST_POINT_ASSERT_INT(TEST_DNS_IPV6_LITERAL_ID,
                        result == 0 &&
                          memcmp(resolvedIPv6, expectedIPv6,
                                 sizeof(expectedIPv6)) == 0,
                        0,
                        result,
                        TEST_DNS_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_DNS_LITERAL_FAMILY_MISMATCH_ID,
                        DNSResolve("2001:db8::1", &resolvedIPv4) == -EINVAL &&
                          DNSResolveIPv6("192.0.2.1", resolvedIPv6) ==
                            -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_DNS_ENABLED);
  TEST_POINT_ASSERT_INT(TEST_DNS_INVALID_ARGUMENTS_ID,
                        DNSResolve(NULL, &resolvedIPv4) == -EINVAL &&
                          DNSResolve("name.test", NULL) == -EINVAL &&
                          DNSResolve("", &resolvedIPv4) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_DNS_ENABLED);
  before = context.queryCount;
  TEST_POINT_ASSERT_INT(TEST_DNS_INVALID_NAME_ID,
                        DNSResolve("bad..name", &resolvedIPv4) == -EINVAL &&
                          context.queryCount == before,
                        -EINVAL,
                        -EINVAL,
                        TEST_DNS_ENABLED);
  memset(invalidHostname, 'a', sizeof(invalidHostname) - 1U);
  invalidHostname[sizeof(invalidHostname) - 1U] = '\0';
  TEST_POINT_ASSERT_INT(TEST_DNS_LONG_LABEL_ID,
                        DNSResolve(invalidHostname, &resolvedIPv4) ==
                          -EINVAL &&
                          context.queryCount == before,
                        -EINVAL,
                        -EINVAL,
                        TEST_DNS_ENABLED);

  context.mode = DNS_TEST_MODE_A;
  DNSFlushCache();
  before = context.queryCount;
  result = DNSResolve("Cache.Test.", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_A_ANSWER_ID,
                        result == 0 && resolvedIPv4 == DNS_TEST_RESOLVED_IP,
                        0,
                        result,
                        TEST_DNS_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_DNS_QUERY_SENT_ID,
                         context.queryCount == before + 1U,
                         before + 1U,
                         context.queryCount,
                         TEST_DNS_ENABLED);
  result = DNSResolve("cache.test", &resolvedIPv4);
  TEST_POINT_ASSERT_UINT(TEST_DNS_CASE_INSENSITIVE_CACHE_ID,
                         result == 0 && context.queryCount == before + 1U,
                         before + 1U,
                         context.queryCount,
                         TEST_DNS_ENABLED);
  DNSFlushCache();
  result = DNSResolve("cache.test", &resolvedIPv4);
  TEST_POINT_ASSERT_UINT(TEST_DNS_CACHE_FLUSH_ID,
                         result == 0 && context.queryCount == before + 2U,
                         before + 2U,
                         context.queryCount,
                         TEST_DNS_ENABLED);

  DNSFlushCache();
  context.mode = DNS_TEST_MODE_AAAA;
  result = DNSResolveIPv6("ipv6.test", resolvedIPv6);
  TEST_POINT_ASSERT_UINT(TEST_DNS_AAAA_ANSWER_ID,
                         result == 0 &&
                           memcmp(resolvedIPv6, expectedIPv6,
                                  sizeof(expectedIPv6)) == 0,
                         1,
                         result == 0 &&
                           memcmp(resolvedIPv6, expectedIPv6,
                                  sizeof(expectedIPv6)) == 0,
                         TEST_DNS_ENABLED);

  DNSFlushCache();
  context.mode = DNS_TEST_MODE_CNAME;
  before = context.queryCount;
  result = DNSResolve("cname.test", &resolvedIPv4);
  TEST_POINT_ASSERT_UINT(TEST_DNS_CNAME_REDIRECT_ID,
                         result == 0 && resolvedIPv4 == DNS_TEST_RESOLVED_IP &&
                           context.queryCount == before + 2U,
                         1,
                         result == 0 && context.queryCount == before + 2U,
                         TEST_DNS_ENABLED);
  result = DNSResolve("alias.test", &resolvedIPv4);
  TEST_POINT_ASSERT_UINT(TEST_DNS_CNAME_CACHE_ID,
                         result == 0 && context.queryCount == before + 2U,
                         before + 2U,
                         context.queryCount,
                         TEST_DNS_ENABLED);

  DNSFlushCache();
  context.mode = DNS_TEST_MODE_CNAME_LOOP;
  before = context.queryCount;
  result = DNSResolve("loop.test", &resolvedIPv4);
  TEST_POINT_ASSERT_UINT(TEST_DNS_CNAME_LIMIT_ID,
                         result == -ELOOP &&
                           context.queryCount == before + 16U,
                         16U,
                         context.queryCount - before,
                         TEST_DNS_ENABLED);

  DNSFlushCache();
  context.mode = DNS_TEST_MODE_NXDOMAIN;
  result = DNSResolve("missing.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_NXDOMAIN_ID,
                        result == -ENOENT,
                        -ENOENT,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_NO_ANSWER;
  result = DNSResolve("empty.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_NO_ANSWER_ID,
                        result == -ENOENT,
                        -ENOENT,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_SERVFAIL;
  result = DNSResolve("servfail.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_SERVER_ERROR_ID,
                        result == -EPROTO,
                        -EPROTO,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_TRUNCATED;
  result = DNSResolve("truncated.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_TRUNCATED_RESPONSE_ID,
                        result == -EMSGSIZE,
                        -EMSGSIZE,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_BAD_ID;
  result = DNSResolve("badid.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_TRANSACTION_ID_MISMATCH_ID,
                        result == -EAGAIN,
                        -EAGAIN,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_BAD_SOURCE;
  result = DNSResolve("badsource.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_SOURCE_MISMATCH_ID,
                        result == -EAGAIN,
                        -EAGAIN,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_SHORT_RESPONSE;
  result = DNSResolve("short.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_SHORT_RESPONSE_ID,
                        result == -EAGAIN,
                        -EAGAIN,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_BAD_A_LENGTH;
  result = DNSResolve("badlength.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_INVALID_RDATA_LENGTH_ID,
                        result == -ENOENT,
                        -ENOENT,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_BAD_COMPRESSION;
  result = DNSResolve("badpointer.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_INVALID_COMPRESSION_ID,
                        result == -EPROTO,
                        -EPROTO,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_BAD_PORT;
  result = DNSResolve("badport.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_SOURCE_PORT_MISMATCH_ID,
                        result == -EAGAIN,
                        -EAGAIN,
                        result,
                        TEST_DNS_ENABLED);
  DNSFlushCache();
  context.mode = DNS_TEST_MODE_NO_RESPONSE;
  result = DNSResolve("timeout.test", &resolvedIPv4);
  TEST_POINT_ASSERT_INT(TEST_DNS_RESPONSE_TIMEOUT_ID,
                        result == -EAGAIN,
                        -EAGAIN,
                        result,
                        TEST_DNS_ENABLED);

  TEST_POINT_ASSERT_UINT(TEST_DNS_RESPONSE_INJECTION_ID,
                         context.injectionFailures == 0,
                         0,
                         context.injectionFailures,
                         TEST_DNS_ENABLED);
  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  TEST_FRAMEWORK_END();
  return NULL;
}

void DNSTest(void)
{
  E_Return error;
  S_CPUMask cpuMask;
  S_KernelThread* pTestThread;
  char name[32] = "DNS_TEST";
  uint32_t cpu;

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
                       _DNSTestRoutine,
                       NULL,
                       NULL);
  TEST_POINT_ASSERT_RCODE(TEST_DNS_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DNS_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
