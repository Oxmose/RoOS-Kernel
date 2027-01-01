#ifndef NETWORK_TEST_HELPERS_H_
#define NETWORK_TEST_HELPERS_H_

#include <string.h>

#include <CPU.h>
#include <Critical.h>
#include <Ethernet.h>
#include <IPv4.h>
#include <KernelQueue.h>
#include <NetBuffer.h>
#include <NetManager.h>

#define NETWORK_TEST_FRAME_CAPTURE_SIZE 2048U
#define NETWORK_TEST_MAX_TX_PACKETS 520U
#define NETWORK_TEST_RX_BUFFER_SIZE 1600U

typedef struct
{
  T_U32Atomic txCount;
  T_Spinlock captureLock;
  uint8_t lastFrame[NETWORK_TEST_FRAME_CAPTURE_SIZE];
  size_t lastFrameLength;
  S_NetBuffer* transmittedBuffers[NETWORK_TEST_MAX_TX_PACKETS];
} S_NetworkTestLink;

static inline ssize_t NetworkTestSend(S_NetworkDevice* pDevice,
                                      S_NetBuffer*     pBuffer,
                                      const bool       kIsLastOfBurst,
                                      const bool       kIsBlocking)
{
  S_NetworkTestLink* pLink;
  size_t             frameLength;
  size_t             copyLength;
  uint32_t           index;

  (void)kIsLastOfBurst;
  (void)kIsBlocking;

  pLink = (S_NetworkTestLink*)pDevice->pDriverData;
  frameLength = pBuffer->length;
  copyLength = frameLength < sizeof(pLink->lastFrame) ?
               frameLength : sizeof(pLink->lastFrame);
  SpinlockAcquire(&pLink->captureLock);
  memcpy(pLink->lastFrame, pBuffer->pData, copyLength);
  pLink->lastFrameLength = frameLength;
  index = AtomicIncrement32(&pLink->txCount);
  if (index < NETWORK_TEST_MAX_TX_PACKETS)
  {
    pLink->transmittedBuffers[index] = pBuffer;
  }
  SpinlockRelease(&pLink->captureLock);

  return (ssize_t)frameLength;
}

static inline E_Return NetworkTestUp(S_NetworkDevice* pDevice)
{
  (void)pDevice;
  return NO_ERROR;
}

static inline E_Return NetworkTestDown(S_NetworkDevice* pDevice)
{
  (void)pDevice;
  return NO_ERROR;
}

static inline ssize_t NetworkTestControl(S_NetworkDevice* pDevice,
                                         const uint32_t   kCommand,
                                         void*            pArg)
{
  (void)pDevice;
  (void)kCommand;
  (void)pArg;
  return 0;
}

static inline void NetworkTestInterrupt(void*          pDriverData,
                                        const uint32_t kQueueIdx)
{
  (void)pDriverData;
  (void)kQueueIdx;
}

static inline E_Return NetworkTestRegisterDevice(S_NetworkDevice*  pDevice,
                                                 S_NetworkTestLink* pLink,
                                                 const uint8_t     kBus,
                                                 const uint8_t     kDevice,
                                                 const uint32_t    kCore)
{
  E_Return error;

  if (pDevice == NULL || pLink == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  KQueueDestroy(&pDevice->pTxWaitingQueue);
  error = NetManagerRegisterDevice(NetworkTestUp,
                                   NetworkTestDown,
                                   NetworkTestSend,
                                   NetworkTestControl,
                                   NetworkTestInterrupt,
                                   kBus,
                                   kDevice,
                                   0xFF,
                                   pLink,
                                   pDevice,
                                   kCore,
                                   false,
                                   false);
  if (error == NO_ERROR)
  {
    pDevice->ipv4Address = 0x0100A8C0U;
    pDevice->ipv4Netmask = 0x00FFFFFFU;
    pDevice->ipv4Gateway = 0x0200A8C0U;
    pDevice->netMTU = 1500U;
    error = NetManagerCreateBufferPool(NETWORK_TEST_RX_BUFFER_SIZE,
                                      4,
                                      16,
                                      pDevice);
  }

  return error;
}

static inline bool NetworkTestInjectFrame(S_NetworkDevice* pDevice,
                                          const uint8_t*   kpFrame,
                                          const size_t     kFrameLength)
{
  S_NetworkFragmentList* pFragments;
  S_NetworkPacketBuffer  packetBuffer;

  if (pDevice == NULL || kpFrame == NULL || kFrameLength == 0 ||
      kFrameLength > pDevice->bufferSize ||
      pDevice->pFreeBufferQueue == NULL)
  {
    return false;
  }

  pFragments = NetManagerAllocateFragmentList();
  if (pFragments == NULL)
  {
    return false;
  }

  if (FQueuePop(pDevice->pFreeBufferQueue, &packetBuffer) == false)
  {
    pFragments->fragmentCount = 0;
    NetManagerFreeFragmentList(pFragments, pDevice);
    return false;
  }

  memcpy((void*)packetBuffer.virtAddr, kpFrame, kFrameLength);
  pFragments->fragmentCount = 1;
  pFragments->pFragments[0].buffer = packetBuffer;
  pFragments->pFragments[0].size = (uint32_t)kFrameLength;
  pFragments->pFragments[0].checksumFlags = 0;
  NetManagerProcessReceivedPacket(pFragments, pDevice);

  return true;
}

static inline bool NetworkTestInjectIPv4Packet(S_NetworkDevice* pDevice,
                                               const uint32_t   kSourceIP,
                                               const uint32_t   kDestinationIP,
                                               const uint8_t    kProtocol,
                                               const uint8_t*   kpPayload,
                                               const size_t     kPayloadLength)
{
  S_EthernetHeader* pEthernetHeader;
  S_IPV4Header*     pIPv4Header;
  uint8_t           frame[NETWORK_TEST_FRAME_CAPTURE_SIZE];
  uint8_t           sourceMAC[ETH_ADDR_LEN] = {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
  uint8_t           destinationMAC[ETH_ADDR_LEN];
  size_t            packetLength;

  if (pDevice == NULL || (kpPayload == NULL && kPayloadLength != 0) ||
      kPayloadLength > UINT16_MAX - sizeof(S_IPV4Header))
  {
    return false;
  }

  packetLength = sizeof(S_IPV4Header) + kPayloadLength;
  if (ETH_HEADER_LEN + packetLength > sizeof(frame))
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

  pEthernetHeader = (S_EthernetHeader*)frame;
  memcpy(pEthernetHeader->dstMAC, destinationMAC, sizeof(destinationMAC));
  memcpy(pEthernetHeader->srcMAC, sourceMAC, sizeof(sourceMAC));
  pEthernetHeader->protocol = HTONS(ETH_TYPE_IPV4);

  pIPv4Header = (S_IPV4Header*)(frame + ETH_HEADER_LEN);
  memset(pIPv4Header, 0, sizeof(*pIPv4Header));
  pIPv4Header->versionIHL = 0x45;
  pIPv4Header->totalLength = HTONS((uint16_t)packetLength);
  pIPv4Header->identification = HTONS(1);
  pIPv4Header->timeToLive = 64;
  pIPv4Header->protocol = kProtocol;
  pIPv4Header->srcIPAddress = kSourceIP;
  pIPv4Header->dstIPAddress = kDestinationIP;
  pIPv4Header->headerChecksum = NetChecksum(pIPv4Header,
                                            sizeof(*pIPv4Header));
  if (kPayloadLength > 0)
  {
    memcpy(frame + ETH_HEADER_LEN + sizeof(*pIPv4Header),
           kpPayload,
           kPayloadLength);
  }

  return NetworkTestInjectFrame(pDevice,
                                frame,
                                ETH_HEADER_LEN + packetLength);
}

static inline bool NetworkTestInjectUnknownEthernetFrame(
  S_NetworkDevice* pDevice)
{
  uint8_t frame[ETH_HEADER_LEN];

  memset(frame, 0xFF, sizeof(frame));
  frame[12] = 0x88;
  frame[13] = 0xB5;

  return NetworkTestInjectFrame(pDevice, frame, sizeof(frame));
}

static inline void NetworkTestDisableRoute(S_NetworkDevice* pDevice)
{
  pDevice->ipv4Address = IPV4_ADDR_ANY;
  pDevice->ipv4Netmask = IPV4_ADDR_ANY;
  pDevice->ipv4Gateway = IPV4_ADDR_ANY;
}

static inline void NetworkTestDrainLink(S_NetworkTestLink* pLink)
{
  uint32_t i;
  uint32_t txCount;

  txCount = pLink->txCount;
  if (txCount > NETWORK_TEST_MAX_TX_PACKETS)
  {
    txCount = NETWORK_TEST_MAX_TX_PACKETS;
  }
  for (i = 0; i < txCount; ++i)
  {
    if (pLink->transmittedBuffers[i] != NULL)
    {
      NetBufferFree(pLink->transmittedBuffers[i]);
      pLink->transmittedBuffers[i] = NULL;
    }
  }
}

static inline void NetworkTestForgetTransmission(S_NetworkTestLink* pLink,
                                                 const uint32_t     kIndex)
{
  if (kIndex < NETWORK_TEST_MAX_TX_PACKETS)
  {
    pLink->transmittedBuffers[kIndex] = NULL;
  }
}

static inline bool NetworkTestInitDevice(S_NetworkDevice*  pDevice,
                                         S_NetworkTestLink* pLink)
{
  memset(pDevice, 0, sizeof(*pDevice));
  memset(pLink, 0, sizeof(*pLink));

  pLink->captureLock = SPINLOCK_INIT_VALUE;
  pDevice->macAddress = 0x060504030201ULL;
  pDevice->ipv4Address = 0x0100A8C0U;
  pDevice->ipv4Netmask = 0x00FFFFFFU;
  pDevice->ipv4Gateway = 0x0200A8C0U;
  pDevice->netMTU = 1500U;
  pDevice->pDriverData = pLink;
  pDevice->operations.pSend = NetworkTestSend;
  pDevice->pTxWaitingQueue = KQueueCreate(NULL);
  pDevice->txLock = SPINLOCK_INIT_VALUE;

  return pDevice->pTxWaitingQueue != NULL;
}

#endif
