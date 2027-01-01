#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_DHCP_ENABLED

#include <CPU.h>
#include <CPUSet.h>
#include <DHCP.h>
#include <errno.h>
#include <Ethernet.h>
#include <IPv4.h>
#include <KernelOutput.h>
#include <KernelSemaphore.h>
#include <Scheduler.h>
#include <TestFramework.h>
#include <TimerManager.h>
#include <UDP.h>

#include <NetworkTestHelpers.h>

#define DHCP_TEST_SERVER_IP 0x0200A8C0U
#define DHCP_TEST_OFFERED_IP 0x3200A8C0U
#define DHCP_TEST_NETMASK 0x00FFFFFFU
#define DHCP_TEST_GATEWAY 0x0100A8C0U
#define DHCP_TEST_PRIMARY_DNS 0x08080808U
#define DHCP_TEST_SECONDARY_DNS 0x01010101U
#define DHCP_TEST_SERVER_PORT 67U
#define DHCP_TEST_CLIENT_PORT 68U
#define DHCP_TEST_PACKET_LENGTH 576U

static void _DHCPTestProgress(const char* kpStep)
{
  KPrintf("[DHCPTest] %s\n", kpStep);
  KPrintfFlush();
}

typedef struct
{
  uint16_t srcPort;
  uint16_t dstPort;
  uint16_t length;
  uint16_t checksum;
} __attribute__((packed)) S_DHCPTestUDPHeader;

typedef struct
{
  uint8_t op;
  uint8_t htype;
  uint8_t hlen;
  uint8_t hops;
  uint32_t xid;
  uint16_t secs;
  uint16_t flags;
  uint32_t ciaddr;
  uint32_t yiaddr;
  uint32_t siaddr;
  uint32_t giaddr;
  uint8_t chaddr[16];
  uint8_t sname[64];
  uint8_t file[128];
  uint32_t magicCookie;
} __attribute__((packed)) S_DHCPTestMessageHeader;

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
} __attribute__((packed)) S_DHCPTestARPHeader;

typedef enum
{
  DHCP_TEST_REPLY_OFFER = 2,
  DHCP_TEST_REPLY_ACK = 5,
  DHCP_TEST_REPLY_NAK = 6
} E_DHCPTestReplyType;

typedef enum
{
  DHCP_TEST_MUTATE_NONE,
  DHCP_TEST_MUTATE_XID,
  DHCP_TEST_MUTATE_OPTIONS,
  DHCP_TEST_MUTATE_NO_SERVER_ID,
  DHCP_TEST_MUTATE_SHORT_PACKET
} E_DHCPTestMutation;

typedef struct
{
  T_U32Atomic discoverCount;
  T_U32Atomic selectingRequestCount;
  T_U32Atomic renewalRequestCount;
  T_U32Atomic rebindRequestCount;
  T_U32Atomic releaseCount;
  T_U32Atomic nakCount;
  T_U32Atomic injectionFailures;
  T_U32Atomic malformedResponsesSent;
  T_U32Atomic offerCount;
  T_U32Atomic ackCount;
  bool        discoverOptionsValid;
  bool        selectingRequestOptionsValid;
  bool        releaseOptionsValid;
  bool        malformedSequenceSent;
  bool        malformedAckSequenceSent;
  bool        nakNextRequest;
  bool        dropDiscoverResponses;
  bool        rebindSignalPosted;
  S_KernelSemaphore rebindSemaphore;
} S_DHCPTestContext;

static S_DHCPTestContext* spDHCPTestContext;

static bool _DHCPTestFindOption(const uint8_t* kpOptions,
                                const size_t   kOptionsLength,
                                const uint8_t  kOption,
                                uint8_t*       pValue,
                                size_t*        pValueLength)
{
  size_t offset;
  uint8_t option;
  uint8_t optionLength;
  bool found;

  offset = 0;
  found = false;
  while (offset < kOptionsLength)
  {
    option = kpOptions[offset++];
    if (option == 255U)
    {
      break;
    }
    if (option == 0U)
    {
      continue;
    }
    if (offset >= kOptionsLength)
    {
      break;
    }
    optionLength = kpOptions[offset++];
    if (offset + optionLength > kOptionsLength)
    {
      break;
    }
    if (option == kOption)
    {
      if (pValue != NULL)
      {
        memcpy(pValue, &kpOptions[offset], optionLength);
      }
      if (pValueLength != NULL)
      {
        *pValueLength = optionLength;
      }
      found = true;
      break;
    }
    offset += optionLength;
  }
  return found;
}

static size_t _DHCPTestAppendOption(uint8_t*      pOptions,
                                    const size_t  kOffset,
                                    const uint8_t kCode,
                                    const uint8_t kLength,
                                    const void*   kpValue)
{
  pOptions[kOffset] = kCode;
  pOptions[kOffset + 1U] = kLength;
  memcpy(&pOptions[kOffset + 2U], kpValue, kLength);
  return kOffset + 2U + kLength;
}

static size_t _DHCPTestBuildOptions(uint8_t* pOptions,
                                    const E_DHCPTestReplyType kReplyType,
                                    const bool kIncludeServerId)
{
  size_t offset;
  uint32_t address;
  uint32_t leaseValue;
  uint32_t t1Value;
  uint32_t t2Value;
  uint32_t routers[2];
  uint32_t dnsServers[2];

  offset = 0;
  pOptions[offset++] = 53U;
  pOptions[offset++] = 1U;
  pOptions[offset++] = (uint8_t)kReplyType;

  if (kIncludeServerId)
  {
    address = DHCP_TEST_SERVER_IP;
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   54U,
                                   (uint8_t)sizeof(address),
                                   &address);
  }

  if (kReplyType == DHCP_TEST_REPLY_OFFER ||
      kReplyType == DHCP_TEST_REPLY_ACK)
  {
    address = DHCP_TEST_OFFERED_IP;
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   50U,
                                   (uint8_t)sizeof(address),
                                   &address);

    address = DHCP_TEST_NETMASK;
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   1U,
                                   (uint8_t)sizeof(address),
                                   &address);

    routers[0] = DHCP_TEST_GATEWAY;
    routers[1] = 0x0300A8C0U;
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   3U,
                                   (uint8_t)sizeof(routers),
                                   routers);

    dnsServers[0] = DHCP_TEST_PRIMARY_DNS;
    dnsServers[1] = DHCP_TEST_SECONDARY_DNS;
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   6U,
                                   (uint8_t)sizeof(dnsServers),
                                   dnsServers);

    leaseValue = HTONL(12U);
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   51U,
                                   (uint8_t)sizeof(leaseValue),
                                   &leaseValue);
    t1Value = HTONL(2U);
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   58U,
                                   (uint8_t)sizeof(t1Value),
                                   &t1Value);
    t2Value = HTONL(4U);
    offset = _DHCPTestAppendOption(pOptions,
                                   offset,
                                   59U,
                                   (uint8_t)sizeof(t2Value),
                                   &t2Value);

    pOptions[offset++] = 200U;
    pOptions[offset++] = 1U;
    pOptions[offset++] = 0x5AU;
    pOptions[offset++] = 0U;
  }

  pOptions[offset++] = 255U;
  return offset;
}

static bool _DHCPTestInjectUDP(S_NetworkDevice* pDevice,
                               const uint32_t   kSourceIP,
                               const uint32_t   kDestinationIP,
                               const uint16_t   kSourcePort,
                               const uint16_t   kDestinationPort,
                               const uint8_t*   kpPayload,
                               const size_t     kPayloadLength)
{
  S_EthernetHeader* pEthernet;
  S_IPV4Header* pIPv4;
  S_DHCPTestUDPHeader* pUDP;
  uint8_t frame[ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN +
                sizeof(S_DHCPTestUDPHeader) + DHCP_TEST_PACKET_LENGTH];
  uint8_t destinationMAC[ETH_ADDR_LEN];
  uint8_t sourceMAC[ETH_ADDR_LEN] = {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
  size_t udpLength;
  size_t frameLength;

  if (pDevice == NULL ||
      kpPayload == NULL ||
      kPayloadLength > DHCP_TEST_PACKET_LENGTH)
  {
    return false;
  }

  udpLength = sizeof(S_DHCPTestUDPHeader) + kPayloadLength;
  frameLength = ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN + udpLength;
  if (frameLength > sizeof(frame) || frameLength > pDevice->bufferSize)
  {
    return false;
  }

  if (kDestinationIP == IPV4_ADDR_BROADCAST)
  {
    memset(destinationMAC, 0xFF, sizeof(destinationMAC));
  }
  else
  {
    UnpackMACAddress(pDevice->macAddress, destinationMAC);
  }

  pEthernet = (S_EthernetHeader*)frame;
  memcpy(pEthernet->dstMAC, destinationMAC, sizeof(destinationMAC));
  memcpy(pEthernet->srcMAC, sourceMAC, sizeof(sourceMAC));
  pEthernet->protocol = HTONS(ETH_TYPE_IPV4);

  pIPv4 = (S_IPV4Header*)(frame + ETH_HEADER_LEN);
  memset(pIPv4, 0, sizeof(*pIPv4));
  pIPv4->versionIHL = 0x45;
  pIPv4->totalLength = HTONS((uint16_t)(IPV4_HEADER_MIN_LEN + udpLength));
  pIPv4->identification = HTONS(1U);
  pIPv4->timeToLive = 64U;
  pIPv4->protocol = IPV4_PROTOCOL_UDP;
  pIPv4->srcIPAddress = kSourceIP;
  pIPv4->dstIPAddress = kDestinationIP;
  pIPv4->headerChecksum = NetChecksum(pIPv4, sizeof(*pIPv4));

  pUDP = (S_DHCPTestUDPHeader*)((uint8_t*)pIPv4 + IPV4_HEADER_MIN_LEN);
  pUDP->srcPort = HTONS(kSourcePort);
  pUDP->dstPort = HTONS(kDestinationPort);
  pUDP->length = HTONS((uint16_t)udpLength);
  pUDP->checksum = 0;
  memcpy((uint8_t*)pUDP + sizeof(*pUDP), kpPayload, kPayloadLength);
  pUDP->checksum = NetPseudoHeaderChecksum(kSourceIP,
                                           kDestinationIP,
                                           IPV4_PROTOCOL_UDP,
                                           (uint16_t)udpLength,
                                           pUDP);
  if (pUDP->checksum == 0)
  {
    pUDP->checksum = 0xFFFFU;
  }

  return NetworkTestInjectFrame(pDevice, frame, frameLength);
}

static bool _DHCPTestInjectReply(S_NetworkDevice*              pDevice,
                                 const S_DHCPTestMessageHeader* pRequest,
                                 const E_DHCPTestReplyType      kReplyType,
                                 const E_DHCPTestMutation       kMutation)
{
  uint8_t packet[sizeof(S_DHCPTestMessageHeader) + 128U];
  S_DHCPTestMessageHeader* pReply;
  size_t optionsLength;
  size_t packetLength;

  memset(packet, 0, sizeof(packet));
  pReply = (S_DHCPTestMessageHeader*)packet;
  pReply->op = 2U;
  pReply->htype = 1U;
  pReply->hlen = ETH_ADDR_LEN;
  memcpy(&pReply->xid, &pRequest->xid, sizeof(pReply->xid));
  pReply->yiaddr = (kReplyType == DHCP_TEST_REPLY_NAK) ?
                     IPV4_ADDR_ANY : DHCP_TEST_OFFERED_IP;
  pReply->siaddr = DHCP_TEST_SERVER_IP;
  memcpy(pReply->chaddr, pRequest->chaddr, sizeof(pReply->chaddr));
  pReply->magicCookie = HTONL(0x63825363U);

  if (kMutation == DHCP_TEST_MUTATE_OPTIONS)
  {
    packet[sizeof(*pReply)] = 53U;
    packet[sizeof(*pReply) + 1U] = 1U;
    packet[sizeof(*pReply) + 2U] = (uint8_t)kReplyType;
    packet[sizeof(*pReply) + 3U] = 54U;
    packet[sizeof(*pReply) + 4U] = 255U;
    optionsLength = 5U;
  }
  else if (kMutation == DHCP_TEST_MUTATE_NO_SERVER_ID)
  {
    optionsLength = _DHCPTestBuildOptions(packet + sizeof(*pReply),
                                           kReplyType,
                                           false);
  }
  else
  {
    optionsLength = _DHCPTestBuildOptions(packet + sizeof(*pReply),
                                           kReplyType,
                                           true);
  }

  if (kMutation == DHCP_TEST_MUTATE_XID)
  {
    pReply->xid ^= HTONL(1U);
  }

  packetLength = kMutation == DHCP_TEST_MUTATE_SHORT_PACKET ?
                   sizeof(*pReply) - 1U :
                   sizeof(*pReply) + optionsLength;

  return _DHCPTestInjectUDP(pDevice,
                            DHCP_TEST_SERVER_IP,
                            IPV4_ADDR_BROADCAST,
                            DHCP_TEST_SERVER_PORT,
                            DHCP_TEST_CLIENT_PORT,
                            packet,
                            packetLength);
}

static bool _DHCPTestInjectARPReply(S_NetworkDevice* pDevice)
{
  uint8_t frame[ETH_HEADER_LEN + sizeof(S_DHCPTestARPHeader)];
  S_EthernetHeader* pEthernet;
  S_DHCPTestARPHeader* pARP;
  uint8_t serverMAC[ETH_ADDR_LEN] = {0x02, 0xA8, 0x00, 0x00, 0x00, 0x02};

  pEthernet = (S_EthernetHeader*)frame;
  UnpackMACAddress(pDevice->macAddress, pEthernet->dstMAC);
  memcpy(pEthernet->srcMAC, serverMAC, sizeof(serverMAC));
  pEthernet->protocol = HTONS(ETH_TYPE_ARP);

  pARP = (S_DHCPTestARPHeader*)(frame + ETH_HEADER_LEN);
  memset(pARP, 0, sizeof(*pARP));
  pARP->hwType = HTONS(1U);
  pARP->protocolType = HTONS(ETH_TYPE_IPV4);
  pARP->hwLen = ETH_ADDR_LEN;
  pARP->protLen = (uint8_t)sizeof(uint32_t);
  pARP->opCode = HTONS(2U);
  memcpy(pARP->sha, serverMAC, sizeof(serverMAC));
  pARP->spa = DHCP_TEST_SERVER_IP;
  UnpackMACAddress(pDevice->macAddress, pARP->tha);
  pARP->tpa = pDevice->ipv4Address;

  return NetworkTestInjectFrame(pDevice, frame, sizeof(frame));
}

static ssize_t _DHCPTestSend(S_NetworkDevice* pDevice,
                             S_NetBuffer*     pBuffer,
                             const bool       kIsLastOfBurst,
                             const bool       kIsBlocking)
{
  S_DHCPTestContext* pContext;
  S_EthernetHeader* pEthernet;
  S_IPV4Header* pIPv4;
  S_DHCPTestUDPHeader* pUDP;
  S_DHCPTestMessageHeader* pMessage;
  uint8_t messageType;
  uint8_t optionValue[16];
  uint8_t expectedClientId[1U + ETH_ADDR_LEN];
  uint8_t expectedParamList[6] = {1U, 3U, 6U, 51U, 58U, 59U};
  size_t messageTypeLength;
  size_t optionLength;
  size_t dhcpLength;
  uint32_t expectedAddress;
  bool isRequest;

  pContext = spDHCPTestContext;
  _DHCPTestProgress("send callback: transmit frame");
  if (NetworkTestSend(pDevice,
                      pBuffer,
                      kIsLastOfBurst,
                      kIsBlocking) < 0 ||
      pBuffer->length < ETH_HEADER_LEN + IPV4_HEADER_MIN_LEN +
                        sizeof(S_DHCPTestUDPHeader))
  {
    return -EIO;
  }
  _DHCPTestProgress("send callback: frame captured");

  pEthernet = (S_EthernetHeader*)pBuffer->pData;
  if (NTOHS(pEthernet->protocol) != ETH_TYPE_IPV4)
  {
    return (ssize_t)pBuffer->length;
  }
  pIPv4 = (S_IPV4Header*)(pBuffer->pData + ETH_HEADER_LEN);
  if (pIPv4->protocol != IPV4_PROTOCOL_UDP)
  {
    return (ssize_t)pBuffer->length;
  }
  pUDP = (S_DHCPTestUDPHeader*)((uint8_t*)pIPv4 + IPV4_HEADER_MIN_LEN);
  if (NTOHS(pUDP->dstPort) != DHCP_TEST_SERVER_PORT ||
      NTOHS(pUDP->length) < sizeof(*pUDP) + sizeof(*pMessage))
  {
    return (ssize_t)pBuffer->length;
  }

  dhcpLength = NTOHS(pUDP->length) - sizeof(*pUDP);
  pMessage = (S_DHCPTestMessageHeader*)((uint8_t*)pUDP + sizeof(*pUDP));
  messageTypeLength = 0;
  messageType = 0;
  (void)_DHCPTestFindOption((uint8_t*)pMessage +
                              sizeof(S_DHCPTestMessageHeader),
                            dhcpLength - sizeof(S_DHCPTestMessageHeader),
                            53U,
                            &messageType,
                            &messageTypeLength);
  if (messageTypeLength != 1U)
  {
    return (ssize_t)pBuffer->length;
  }

  isRequest = pMessage->ciaddr != IPV4_ADDR_ANY;
  if (messageType == 1U)
  {
    _DHCPTestProgress("send callback: DHCPDISCOVER received");
    AtomicIncrement32(&pContext->discoverCount);
    if (pContext->dropDiscoverResponses == true)
    {
      return (ssize_t)pBuffer->length;
    }
    optionLength = 0;
    pContext->discoverOptionsValid =
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          55U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(expectedParamList) &&
      memcmp(optionValue, expectedParamList, sizeof(expectedParamList)) == 0;
    _DHCPTestProgress("send callback: DISCOVER options checked");
    if (pContext->malformedSequenceSent == false)
    {
      _DHCPTestProgress("send callback: injecting short malformed OFFER");
      if (_DHCPTestInjectReply(pDevice,
                               pMessage,
                               DHCP_TEST_REPLY_OFFER,
                               DHCP_TEST_MUTATE_SHORT_PACKET) == false)
      {
        _DHCPTestProgress("send callback: short malformed OFFER failed");
        AtomicIncrement32(&pContext->injectionFailures);
      }
      else
      {
        _DHCPTestProgress("send callback: short malformed OFFER returned");
        _DHCPTestProgress("send callback: injecting XID-mismatch OFFER");
        if (_DHCPTestInjectReply(pDevice,
                                 pMessage,
                                 DHCP_TEST_REPLY_OFFER,
                                 DHCP_TEST_MUTATE_XID) == false)
        {
          _DHCPTestProgress("send callback: XID-mismatch OFFER failed");
          AtomicIncrement32(&pContext->injectionFailures);
        }
        else
        {
          pContext->malformedSequenceSent = true;
          AtomicIncrement32(&pContext->malformedResponsesSent);
          _DHCPTestProgress("send callback: malformed OFFERs returned");
        }
      }
    }
    _DHCPTestProgress("send callback: injecting valid DHCPOFFER");
    if (_DHCPTestInjectReply(pDevice,
                             pMessage,
                             DHCP_TEST_REPLY_OFFER,
                             DHCP_TEST_MUTATE_NONE) == false)
    {
      _DHCPTestProgress("send callback: valid DHCPOFFER failed");
      AtomicIncrement32(&pContext->injectionFailures);
    }
    else
    {
      AtomicIncrement32(&pContext->offerCount);
      _DHCPTestProgress("send callback: DHCPOFFER injected");
    }
  }
  else if (messageType == 3U && isRequest == false)
  {
    _DHCPTestProgress("send callback: selecting DHCPREQUEST received");
    AtomicIncrement32(&pContext->selectingRequestCount);
    expectedAddress = DHCP_TEST_OFFERED_IP;
    optionLength = 0;
    pContext->selectingRequestOptionsValid =
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          50U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(DHCP_TEST_OFFERED_IP) &&
      memcmp(optionValue,
             &expectedAddress,
             sizeof(DHCP_TEST_OFFERED_IP)) == 0;
    expectedAddress = DHCP_TEST_SERVER_IP;
    optionLength = 0;
    pContext->selectingRequestOptionsValid =
      pContext->selectingRequestOptionsValid &&
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          54U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(DHCP_TEST_SERVER_IP) &&
      memcmp(optionValue,
             &expectedAddress,
             sizeof(DHCP_TEST_SERVER_IP)) == 0;
    optionLength = 0;
    pContext->selectingRequestOptionsValid =
      pContext->selectingRequestOptionsValid &&
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          55U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(expectedParamList) &&
      memcmp(optionValue, expectedParamList, sizeof(expectedParamList)) == 0;
    if (pContext->nakNextRequest == true)
    {
      pContext->nakNextRequest = false;
      if (_DHCPTestInjectReply(pDevice,
                               pMessage,
                               DHCP_TEST_REPLY_NAK,
                               DHCP_TEST_MUTATE_NONE) == false)
      {
        AtomicIncrement32(&pContext->injectionFailures);
      }
      else
      {
        AtomicIncrement32(&pContext->nakCount);
        _DHCPTestProgress("send callback: DHCPNAK injected");
      }
    }
    else
    {
      if (pContext->malformedAckSequenceSent == false)
      {
        if (_DHCPTestInjectReply(pDevice,
                                 pMessage,
                                 DHCP_TEST_REPLY_ACK,
                                 DHCP_TEST_MUTATE_OPTIONS) == false ||
            _DHCPTestInjectReply(pDevice,
                                 pMessage,
                                 DHCP_TEST_REPLY_ACK,
                                 DHCP_TEST_MUTATE_NO_SERVER_ID) == false ||
            _DHCPTestInjectReply(pDevice,
                                 pMessage,
                                 DHCP_TEST_REPLY_ACK,
                                 DHCP_TEST_MUTATE_NONE) == false)
        {
          AtomicIncrement32(&pContext->injectionFailures);
        }
        else
        {
          pContext->malformedAckSequenceSent = true;
          AtomicIncrement32(&pContext->malformedResponsesSent);
          AtomicIncrement32(&pContext->ackCount);
          _DHCPTestProgress("send callback: ACK sequence injected");
        }
      }
      else if (_DHCPTestInjectReply(pDevice,
                                    pMessage,
                                    DHCP_TEST_REPLY_ACK,
                                    DHCP_TEST_MUTATE_NONE) == false)
      {
        AtomicIncrement32(&pContext->injectionFailures);
      }
      else
      {
        AtomicIncrement32(&pContext->ackCount);
        _DHCPTestProgress("send callback: DHCPACK injected");
      }
    }
  }
  else if (messageType == 3U && isRequest == true)
  {
    if (pIPv4->dstIPAddress == IPV4_ADDR_BROADCAST)
    {
      _DHCPTestProgress("send callback: rebind DHCPREQUEST received");
      AtomicIncrement32(&pContext->rebindRequestCount);
      if (_DHCPTestInjectReply(pDevice,
                               pMessage,
                               DHCP_TEST_REPLY_ACK,
                               DHCP_TEST_MUTATE_NONE) == false)
      {
        AtomicIncrement32(&pContext->injectionFailures);
      }
      else
      {
        AtomicIncrement32(&pContext->ackCount);
        _DHCPTestProgress("send callback: rebind DHCPACK injected");
        if (pContext->rebindSignalPosted == false)
        {
          pContext->rebindSignalPosted = true;
          _DHCPTestProgress("send callback: posting rebind semaphore");
          if (KernelSemaphorePost(&pContext->rebindSemaphore) != NO_ERROR)
          {
            _DHCPTestProgress("send callback: failed to signal rebind");
            AtomicIncrement32(&pContext->injectionFailures);
          }
        }
      }
    }
    else
    {
      _DHCPTestProgress("send callback: renewal DHCPREQUEST received");
      AtomicIncrement32(&pContext->renewalRequestCount);
    }
  }
  else if (messageType == 7U)
  {
    _DHCPTestProgress("send callback: DHCPRELEASE received");
    AtomicIncrement32(&pContext->releaseCount);
    expectedAddress = DHCP_TEST_SERVER_IP;
    optionLength = 0;
    pContext->releaseOptionsValid =
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          54U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(DHCP_TEST_SERVER_IP) &&
      memcmp(optionValue,
             &expectedAddress,
             sizeof(DHCP_TEST_SERVER_IP)) == 0;
    expectedClientId[0] = 1U;
    memcpy(&expectedClientId[1], pMessage->chaddr, ETH_ADDR_LEN);
    optionLength = 0;
    pContext->releaseOptionsValid =
      pContext->releaseOptionsValid &&
      _DHCPTestFindOption((uint8_t*)pMessage +
                            sizeof(S_DHCPTestMessageHeader),
                          dhcpLength - sizeof(S_DHCPTestMessageHeader),
                          61U,
                          optionValue,
                          &optionLength) &&
      optionLength == sizeof(expectedClientId) &&
      memcmp(optionValue,
             expectedClientId,
             sizeof(expectedClientId)) == 0;
  }

  return (ssize_t)pBuffer->length;
}

static void* _DHCPTestRoutine(void* pArg)
{
  static S_NetworkTestLink link;
  static S_NetworkDevice device;
  static S_DHCPTestContext context;
  S_NetworkDevice loopback;
  E_Return error;
  int32_t result;
  uint32_t expectedDiscoverCount;
  uint32_t expectedRequestCount;
  S_KernelSemaphore* pRebindSemaphore;
  (void)pArg;

  _DHCPTestProgress("test thread: started");
  memset(&context, 0, sizeof(context));
  spDHCPTestContext = &context;
  _DHCPTestProgress("stub device: initialize and register");
  error = NetworkTestInitDevice(&device, &link) ?
          NetworkTestRegisterDevice(&device, &link, 254, 6, CPUGetId()) :
          ERR_NO_MEMORY;
  TEST_POINT_ASSERT_RCODE(TEST_DHCP_DEVICE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DHCP_ENABLED);
  if (error != NO_ERROR)
  {
    _DHCPTestProgress("stub device: initialization failed");
    TEST_FRAMEWORK_END();
    return NULL;
  }
  device.operations.pSend = _DHCPTestSend;
  _DHCPTestProgress("stub device: initialized");

  _DHCPTestProgress("rebind semaphore: initialize");
  error = KernelSemaphoreInit(&context.rebindSemaphore,
                              KSEMAPHORE_FLAG_QUEUING_FIFO,
                              0);
  TEST_POINT_ASSERT_RCODE(TEST_DHCP_REBIND_SEMAPHORE_INIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DHCP_ENABLED);
  if (error != NO_ERROR)
  {
    _DHCPTestProgress("rebind semaphore: initialization failed");
    NetworkTestDisableRoute(&device);
    TEST_FRAMEWORK_END();
    return NULL;
  }
  pRebindSemaphore = &context.rebindSemaphore;
  _DHCPTestProgress("rebind semaphore: initialized");

  _DHCPTestProgress("argument validation: run");
  TEST_POINT_ASSERT_INT(TEST_DHCP_INVALID_ARGUMENTS_ID,
                        DHCPStart(NULL) == -EINVAL &&
                          DHCPAcquireAddress(NULL, 10U) == -EINVAL &&
                          DHCPRelease(NULL) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("argument validation: complete");
  _DHCPTestProgress("loopback validation: run");
  memset(&loopback, 0, sizeof(loopback));
  loopback.isLoopback = true;
  TEST_POINT_ASSERT_INT(TEST_DHCP_LOOPBACK_REJECTED_ID,
                        DHCPStart(&loopback) == -EINVAL &&
                          DHCPAcquireAddress(&loopback, 10U) == -EINVAL,
                        -EINVAL,
                        -EINVAL,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("loopback validation: complete");
  _DHCPTestProgress("release without lease: run");
  TEST_POINT_ASSERT_INT(TEST_DHCP_RELEASE_MISSING_ID,
                        DHCPRelease(&device) == -ENOENT,
                        -ENOENT,
                        -ENOENT,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("release without lease: complete");

  _DHCPTestProgress("ARP cache: seed server entry");
  if (_DHCPTestInjectARPReply(&device) == false)
  {
    _DHCPTestProgress("ARP cache: server entry injection failed");
    TEST_POINT_ASSERT_UINT(TEST_DHCP_ARP_SEED_ID, 0, 1, 0, TEST_DHCP_ENABLED);
    (void)KernelSemaphoreDestroy(pRebindSemaphore);
    NetworkTestDisableRoute(&device);
    TEST_FRAMEWORK_END();
    return NULL;
  }
  TEST_POINT_ASSERT_UINT(TEST_DHCP_ARP_SEED_ID, 1, 1, 1, TEST_DHCP_ENABLED);
  _DHCPTestProgress("ARP cache: server entry seeded");

  _DHCPTestProgress("DHCPStart: calling");
  result = DHCPStart(&device);
  _DHCPTestProgress("DHCPStart: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_START_ID,
                        result == 0,
                        0,
                        result,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("DHCPStart duplicate: calling");
  TEST_POINT_ASSERT_INT(TEST_DHCP_DUPLICATE_START_ID,
                        DHCPStart(&device) == -EALREADY,
                        -EALREADY,
                        -EALREADY,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("DHCPStart duplicate: returned");

  _DHCPTestProgress("initial DHCPAcquireAddress: calling");
  result = DHCPAcquireAddress(&device, 5000U);
  _DHCPTestProgress("initial DHCPAcquireAddress: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_ACQUIRE_ID,
                        result == 0 &&
                          device.ipv4Address == DHCP_TEST_OFFERED_IP &&
                          device.ipv4Netmask == DHCP_TEST_NETMASK &&
                          device.ipv4Gateway == DHCP_TEST_GATEWAY &&
                          device.ipv4DnsPrimary == DHCP_TEST_PRIMARY_DNS &&
                          device.ipv4DnsSecondary == DHCP_TEST_SECONDARY_DNS,
                        0,
                        result,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("DHCPAcquireAddress while bound: calling");
  TEST_POINT_ASSERT_INT(TEST_DHCP_ALREADY_BOUND_ID,
                        DHCPAcquireAddress(&device, 5000U) == 0,
                        0,
                        0,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("DHCPAcquireAddress while bound: returned");
  TEST_POINT_ASSERT_UINT(TEST_DHCP_MALFORMED_RESPONSES_ID,
                         context.malformedResponsesSent == 2U,
                         2U,
                         context.malformedResponsesSent,
                         TEST_DHCP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_DHCP_INITIAL_HANDSHAKE_ID,
                         context.discoverCount == 1U &&
                           context.offerCount == 1U &&
                           context.selectingRequestCount == 1U &&
                           context.ackCount == 1U,
                         4U,
                         context.discoverCount + context.offerCount +
                           context.selectingRequestCount + context.ackCount,
                         TEST_DHCP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_DHCP_REQUEST_OPTIONS_ID,
                           context.discoverOptionsValid &&
                             context.selectingRequestOptionsValid,
                           1U,
                           context.discoverOptionsValid &&
                             context.selectingRequestOptionsValid,
                           TEST_DHCP_ENABLED);
  _DHCPTestProgress("initial handshake: assertions complete");

  expectedDiscoverCount = context.discoverCount;
  expectedRequestCount = context.selectingRequestCount;
  _DHCPTestProgress("lease timers: waiting for rebind request");
  error = KernelSemaphoreWait(pRebindSemaphore, INFINITE_TIME_VALUE);
  _DHCPTestProgress("lease timers: rebind semaphore returned");
  TEST_POINT_ASSERT_RCODE(TEST_DHCP_REBIND_WAIT_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DHCP_ENABLED);
  _DHCPTestProgress("lease timers: settling after rebind");
  (void)SleepNs(100000000U, NULL);
  _DHCPTestProgress("lease timers: settle complete");
  TEST_POINT_ASSERT_UINT(TEST_DHCP_RENEW_REBIND_ID,
                         context.renewalRequestCount >= 1U &&
                           context.rebindRequestCount >= 1U &&
                           context.ackCount >= 2U,
                         1U,
                         context.rebindRequestCount > 0U ? 1U : 0U,
                         TEST_DHCP_ENABLED);

  _DHCPTestProgress("DHCPRelease: calling");
  result = DHCPRelease(&device);
  _DHCPTestProgress("DHCPRelease: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_RELEASE_ID,
                        result == 0 &&
                          device.ipv4Address == IPV4_ADDR_ANY &&
                          device.ipv4Netmask == IPV4_ADDR_ANY &&
                          device.ipv4Gateway == IPV4_ADDR_ANY &&
                          device.ipv4DnsPrimary == IPV4_ADDR_ANY &&
                          device.ipv4DnsSecondary == IPV4_ADDR_ANY,
                        0,
                        result,
                        TEST_DHCP_ENABLED);
  TEST_POINT_ASSERT_UINT(TEST_DHCP_RELEASE_SENT_ID,
                         context.releaseCount == 1U &&
                           context.releaseOptionsValid,
                         1U,
                         context.releaseCount,
                         TEST_DHCP_ENABLED);

  context.nakNextRequest = true;
  _DHCPTestProgress("DHCPAcquireAddress after NAK: calling");
  result = DHCPAcquireAddress(&device, 5000U);
  _DHCPTestProgress("DHCPAcquireAddress after NAK: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_NAK_RESTART_ID,
                        result == 0 &&
                          device.ipv4Address == DHCP_TEST_OFFERED_IP &&
                          context.nakCount == 1U &&
                          context.discoverCount == expectedDiscoverCount + 2U &&
                          context.selectingRequestCount ==
                            expectedRequestCount + 2U,
                        0,
                        result,
                        TEST_DHCP_ENABLED);
  _DHCPTestProgress("second DHCPRelease: calling");
  result = DHCPRelease(&device);
  _DHCPTestProgress("second DHCPRelease: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_SECOND_RELEASE_ID,
                        result == 0 &&
                          device.ipv4Address == IPV4_ADDR_ANY &&
                          context.releaseCount == 2U &&
                          DHCPRelease(&device) == -ENOENT,
                        0,
                        result,
                        TEST_DHCP_ENABLED);

  expectedDiscoverCount = context.discoverCount;
  context.dropDiscoverResponses = true;
  _DHCPTestProgress("DHCPAcquireAddress timeout: calling");
  result = DHCPAcquireAddress(&device, 50U);
  _DHCPTestProgress("DHCPAcquireAddress timeout: returned");
  TEST_POINT_ASSERT_INT(TEST_DHCP_ACQUIRE_TIMEOUT_ID,
                        result == -ETIMEDOUT &&
                          device.ipv4Address == IPV4_ADDR_ANY &&
                          context.discoverCount == expectedDiscoverCount + 1U,
                        -ETIMEDOUT,
                        result,
                        TEST_DHCP_ENABLED);
  context.dropDiscoverResponses = false;
  result = DHCPRelease(&device);
  TEST_POINT_ASSERT_INT(TEST_DHCP_TIMEOUT_CLEANUP_ID,
                        result == 0,
                        0,
                        result,
                        TEST_DHCP_ENABLED);

  TEST_POINT_ASSERT_UINT(TEST_DHCP_INJECTION_FAILURES_ID,
                         context.injectionFailures == 0U,
                         0U,
                         context.injectionFailures,
                         TEST_DHCP_ENABLED);

  _DHCPTestProgress("rebind semaphore: destroy");
  error = KernelSemaphoreDestroy(pRebindSemaphore);
  _DHCPTestProgress("rebind semaphore: destroyed");
  TEST_POINT_ASSERT_RCODE(TEST_DHCP_REBIND_SEMAPHORE_DESTROY_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DHCP_ENABLED);
  _DHCPTestProgress("test cleanup: disable route and drain frames");
  NetworkTestDisableRoute(&device);
  NetworkTestDrainLink(&link);
  _DHCPTestProgress("test: complete");
  TEST_FRAMEWORK_END();
  return NULL;
}

void DHCPTest(void)
{
  E_Return error;
  S_CPUMask cpuMask;
  S_KernelThread* pTestThread;
  char name[32] = "DHCP_TEST";
  uint32_t cpu;

  _DHCPTestProgress("test entry: creating worker thread");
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
                       _DHCPTestRoutine,
                       NULL,
                       NULL);
  _DHCPTestProgress("test entry: worker creation returned");
  TEST_POINT_ASSERT_RCODE(TEST_DHCP_TEST_THREAD_CREATE_ID,
                          error == NO_ERROR,
                          NO_ERROR,
                          error,
                          TEST_DHCP_ENABLED);
  if (error != NO_ERROR)
  {
    TEST_FRAMEWORK_END();
  }
}

#endif
