/*******************************************************************************
 * @file IPv4.c
 *
 * @see IPv4.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 19/11/2026
 *
 * @version 1.0
 *
 * @brief IPv4 protocol manager.
 *
 * @details IPv4 protocol manager. The functions of this module allows to
 * abtract the use of the IPv4 protocol and its management. The IPv4
 * protocol provides a simple interface to manage the IPv4 protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <UDP.h>
#include <ARP.h>
#include <ICMP.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <Memory.h>
#include <Critical.h>
#include <Ethernet.h>
#include <NetBuffer.h>
#include <NetManager.h>
#include <KernelError.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <IPv4.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "IPV4"

/** @brief IPv4 header version. */
#define IPV4_HEADER_VERSION 4U
/** @brief Minimum IPv4 header length in bytes. */
#define IPV4_HEADER_MIN_IHL 20U

/** @brief IPv4 Header Flag: Don't Fragment (DF). */
#define IPV4_FLAG_DF 0x4000U
/** @brief IPv4 Header Flag: More Fragments (MF). */
#define IPV4_FLAG_MF 0x2000U
/** @brief IPv4 Fragment Offset mask (low 13 bits). */
#define IPV4_FRAG_OFF_MASK 0x1FFFU

/** @brief Default Ethernet IPv4 MTU in bytes. */
#define IPV4_DEFAULT_MTU ETH_MTU
/** @brief Maximum IPv4 datagram total length (RFC 791). */
#define IPV4_MAX_PACKET_LEN 65535U
/** @brief Default Time-To-Live for outbound IPv4 datagrams. */
#define IPV4_DEFAULT_TTL 64U

/** @brief Number of slots in the IPv4 reassembly pool. */
#define IPV4_REASSEMBLY_SLOTS 8U
/** @brief Maximum payload size for IPv4 packets. */
#define IPV4_MAX_PAYLOAD_SIZE (IPV4_MAX_PACKET_LEN - IPV4_HEADER_MIN_LEN)
/** @brief Maximum number of fragments for IPv4 reassembly. */
#define IPV4_REASSEMBLY_MAX_FRAGMENTS ((IPV4_MAX_PAYLOAD_SIZE + 7U) / 8U)
/** @brief Size of the reassembly bitmap in bytes. */
#define IPV4_REASSEMBLY_BITMAP_SIZE ((IPV4_REASSEMBLY_MAX_FRAGMENTS + 7U) / 8U)
/** @brief Time-To-Live for IPv4 reassembly in nanoseconds. */
#define IPV4_REASEMBLY_TTL_NS 30000000000ULL
/** @brief Time-To-Live refresh interval for IPv4 reassembly in nanoseconds. */
#define IPV4_REASEMBLY_TTL_REFRESH_NS 1000000000ULL

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief IPv4 packet assembly structure. */
typedef struct
{
  /** @brief Flag indicating if the assembly is free. */
  bool isFree;
  /** @brief Flag indicating if the assembly is complete. */
  bool hasLast;
  /** @brief Flag indicating if the assembly is in progress. */
  bool isAssembling;
  /** @brief Source IPv4 address. */
  uint32_t srcIPv4;
  /** @brief Destination IPv4 address. */
  uint32_t dstIPv4;
  /** @brief Protocol type. */
  uint8_t protocolType;
  /** @brief Identification. */
  uint16_t identification;
  /** @brief Expected total length. */
  uint16_t expectedTotalLength;
  /** @brief Time to live in nanoseconds. */
  uint64_t ttlNs;
  /** @brief Network device. */
  S_NetworkDevice* pDevice;
  /** @brief Bitmap of received fragments. */
  uint8_t bitmap[IPV4_REASSEMBLY_BITMAP_SIZE];
  /** @brief Data buffer. */
  uint8_t data[IPV4_MAX_PAYLOAD_SIZE];
} S_IPv4PacketAssembly;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the IPv4 driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the IPv4 driver to ensure correctness of
 * execution. Due to the critical nature of the IPv4 driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define IPV4_ASSERT(COND, MSG, ERROR) {                  \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Check if the target IPv4 address is local to the device.
 *
 * @details This function checks if the target IPv4 address is local to the
 * specified network device. It compares the target address with the device's
 * IP address, network address, and other relevant addresses.
 *
 * @param[in] pDevice The network device to check against.
 * @param[in] kDstIPv4Address The target IPv4 address to check.
 *
 * @return true if the target address is local to the device, false otherwise.
 */
static bool _IsLocalTargetAddress(const S_NetworkDevice* pDevice,
                                  const uint32_t         kDstIPv4Address);

/**
 * @brief Process an IPv4 packet.
 *
 * @details This function processes an IPv4 packet. It extracts the relevant
 * information from the packet and processes it accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the IPv4 packet.
 * @param[in] kSrcIpv4 The source IPv4 address of the packet.
 * @param[in] kDstIpv4 The destination IPv4 address of the packet.
 * @param[in] kProtocolType The protocol type of the packet.
 */
static void _ProcessIPv4Packet(S_NetBuffer*   pBuffer,
                               const uint32_t kSrcIpv4,
                               const uint32_t kDstIpv4,
                               const uint8_t  kProtocolType);

/**
 * @brief Handle an IPv4 fragment.
 *
 * @details This function handles an IPv4 fragment. It processes the fragment
 * and reassembles it if necessary.
 *
 * @param[in, out] pBuffer The network buffer containing the IPv4 fragment.
 * @param[in] kSrcIpv4 The source IPv4 address of the fragment.
 * @param[in] kDstIpv4 The destination IPv4 address of the fragment.
 * @param[in] kIdentification The identification of the fragment.
 * @param[in] kFragOffset The fragment offset of the fragment.
 * @param[in] kProtocolType The protocol type of the fragment.
 *
 * @return A pointer to the reassembled buffer if reassembly is complete,
 * NULL otherwise.
 */
static S_NetBuffer* _HandleFragment(S_NetBuffer*   pBuffer,
                                    const uint32_t kSrcIpv4,
                                    const uint32_t kDstIpv4,
                                    const uint16_t kIdentification,
                                    const uint16_t kFragOffset,
                                    const uint8_t  kProtocolType);
/**
 * @brief Check if an IPv4 packet assembly is complete.
 *
 * @details This function checks if the specified IPv4 packet assembly is
 * complete.
 *
 * @param[in] pAssembly The assembly to check.
 *
 * @return true if the assembly is complete, false otherwise.
 */
static bool _IsAssemblyComplete(const S_IPv4PacketAssembly* pAssembly);

/**
 * @brief Mark a fragment as received in the assembly.
 *
 * @details This function marks a fragment as received in the specified
 * assembly. It updates the bitmap of received fragments accordingly.
 *
 * @param[in, out] pAssembly The assembly to update.
 * @param[in] kFragOffset The fragment offset of the received fragment.
 * @param[in] kFragLength The length of the received fragment.
 * @param[in, out] pIsDuplicate Pointer to a boolean that will be set to true if
 * the fragment is a duplicate, false otherwise.
 *
 * @return true if the fragment was successfully marked as received, false
 * otherwise.
 */
static bool _MarkFragmentReceived(S_IPv4PacketAssembly* pAssembly,
                                  const uint16_t        kFragOffset,
                                  const uint32_t        kFragLength,
                                  bool*                 pIsDuplicate);

/**
 * @brief Refresh routine for IPv4 packet assemblies.
 *
 * @details This function is called periodically to refresh the TTL of IPv4
 * packet assemblies. It decrements the TTL of each assembly and frees any
 * assemblies that have expired.
 *
 * @param[in] pArgs The arguments for the refresh routine (not used).
 */
static void _ReassemblyRefreshRoutine(void* pArgs);

/**
 * @brief Transmit a fragmented IPv4 packet.
 *
 * @details This function transmits a fragmented IPv4 packet. It handles the
 * fragmentation of the packet and sends each fragment accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the IPv4 packet to
 * transmit.
 * @param[in] kSrcIPv4Address The source IPv4 address for the packet.
 * @param[in] kDstIPv4Address The destination IPv4 address for the packet.
 * @param[in] kNextHopIPv4Address The next hop IPv4 address for the packet.
 * @param[in] kProtocolType The protocol type of the packet.
 * @param[in] kMtu The maximum transmission unit (MTU) for fragmentation.
 * @param[in] kPacketId The identification for the packet.
 * @param[in] kIsLastOfBurst Flag indicating if this is the last packet of a
 * burst.
 * @param[in] kIsBlocking Flag indicating if the transmission should block
 * until complete.
 * @param[in] kpNextHopMAC Pointer to the next hop MAC address for the packet.
 *
 * @return The total payload length transmitted, or a negative error code on
 * failure.
 */
static ssize_t _TransmitFragmentedPacket(S_NetBuffer*   pBuffer,
                                         const uint32_t kSrcIPv4Address,
                                         const uint32_t kDstIPv4Address,
                                         const uint32_t kNextHopIPv4Address,
                                         const uint8_t  kProtocolType,
                                         const size_t   kMtu,
                                         const uint32_t kPacketId,
                                         const bool     kIsLastOfBurst,
                                         const bool     kIsBlocking,
                                         const uint8_t* kpNextHopMAC);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief The pool of IPv4 packet assemblies. */
static S_IPv4PacketAssembly* spPacketAssemblies;
/** @brief Lock for synchronizing access to the packet assemblies. */
static T_Spinlock sPacketAssembliesLock;
/** @brief Periodic task handler for the IPV4 module. */
static T_NetManagerTaskHandle sIPV4TaskHandler;
/** @brief Atomic counter for generating unique packet IDs. */
static T_U32Atomic sPacketId;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static bool _IsLocalTargetAddress(const S_NetworkDevice* pDevice,
                                  const uint32_t         kDstIPv4Address)
{
  bool isTargetLocal;
  uint32_t devIP;
  uint32_t devMask;

  devIP   = pDevice->ipv4Address;
  devMask = pDevice->ipv4Netmask;

  if (kDstIPv4Address == devIP)
  {
    isTargetLocal = true;
  }
  else if (devMask != IPV4_ADDR_ANY &&
           devMask != 0xFFFFFFFFU &&
           devMask != 0xFEFFFFFFU &&
           kDstIPv4Address == ((devIP & devMask) | ~devMask))
  {
    isTargetLocal = true;
  }
  else if (kDstIPv4Address == IPV4_ADDR_BROADCAST)
  {
    isTargetLocal = true;
  }
  else if (kDstIPv4Address == IPV4_ADDR_ANY)
  {
    isTargetLocal = true;
  }
  else if (devIP == IPV4_ADDR_ANY)
  {
    isTargetLocal = true;
  }
  else if (pDevice->isLoopback == true)
  {
    isTargetLocal = (kDstIPv4Address & IPV4_ADDR_LOOPBACK_MASK) ==
                    IPV4_ADDR_LOOPBACK_NET;
  }
  else
  {
    isTargetLocal = false;
  }

  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
               MODULE_NAME,
               "IPv4 destination %u.%u.%u.%u is %s",
               kDstIPv4Address & 0xFF,
               (kDstIPv4Address >> 8) & 0xFF,
               (kDstIPv4Address >> 16) & 0xFF,
               (kDstIPv4Address >> 24) & 0xFF,
               isTargetLocal ? "local" : "not local");

  return isTargetLocal;
}

static void _ProcessIPv4Packet(S_NetBuffer*   pBuffer,
                               const uint32_t kSrcIpv4,
                               const uint32_t kDstIpv4,
                               const uint8_t  kProtocolType)
{
  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Processing IPv4 packet: src=%u.%u.%u.%u, "
                 "dst=%u.%u.%u.%u, protocol=%u, payloadLength=%zu",
                 kSrcIpv4 & 0xFF,
                 (kSrcIpv4 >> 8) & 0xFF,
                 (kSrcIpv4 >> 16) & 0xFF,
                 (kSrcIpv4 >> 24) & 0xFF,
                 kDstIpv4 & 0xFF,
                 (kDstIpv4 >> 8) & 0xFF,
                 (kDstIpv4 >> 16) & 0xFF,
                 (kDstIpv4 >> 24) & 0xFF,
                 kProtocolType,
                 pBuffer->length);
  }
  else
  {
    if (pBuffer != NULL)
    {
      NetBufferFree(pBuffer);
    }

    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Cannot process IPv4 packet: null buffer or device");
    return;
  }

  /* Process the IPv4 packet based on the protocol */
  switch (kProtocolType)
  {
    case IPV4_PROTOCOL_ICMP:
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received ICMP packet");
      /* Handle ICMP packet */
      ICMPReceiveFrame(pBuffer, kSrcIpv4, kDstIpv4);
      break;
    case IPV4_PROTOCOL_TCP:
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received TCP packet");
      /* Handle TCP packet */
      //TCPReceivePacket(pBuffer);
      NetBufferFree(pBuffer);
      break;
    case IPV4_PROTOCOL_UDP:
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received UDP packet");
      /* Handle UDP packet */
      UDPReceiveDatagram(pBuffer, kSrcIpv4, kDstIpv4);
      break;
    default:
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received unknown IPv4 protocol: %u",
                   kProtocolType);
       /* Re-expose the original IPv4 header (including any IP options) */
        if (pBuffer->ipHeaderLength > 0U &&
            NetBufferPush(pBuffer, pBuffer->ipHeaderLength) != NULL)
        {
          (void)ICMPSendError(pBuffer,
                              kDstIpv4,
                              kSrcIpv4,
                              ICMP_TYPE_DEST_UNREACHABLE,
                              ICMP_CODE_PROTO_UNREACHABLE,
                              0U);
        }
        else
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Failed to push IPv4 header back to buffer for ICMP "
                       "error response");
          NetBufferFree(pBuffer);
        }
      break;
  }
}

static S_NetBuffer* _HandleFragment(S_NetBuffer*   pBuffer,
                                    const uint32_t kSrcIpv4,
                                    const uint32_t kDstIpv4,
                                    const uint16_t kIdentification,
                                    const uint16_t kFragOffset,
                                    const uint8_t  kProtocolType)
{
  S_NetBuffer*          pCompBuffer;
  uint32_t              i;
  S_IPv4PacketAssembly* pAssembly;
  uint32_t              fragOffsetBlock;
  uint32_t              fragOffsetBytes;
  uint32_t              fragLength;
  bool                  moreFrags;
  bool                  isValid;
  bool                  lockHeld;
  bool                  isDuplicate;
  uint32_t              totalLen;
  S_NetworkDevice*      pDevice;
  uint32_t              expectedBlocks;
  uint32_t              blk;
  bool                  hasTrailingData;

  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling IPv4 fragment: src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
               "identification=%u, fragOffset=%u, protocol=%u",
               kSrcIpv4 & 0xFF,
               (kSrcIpv4 >> 8) & 0xFF,
               (kSrcIpv4 >> 16) & 0xFF,
               (kSrcIpv4 >> 24) & 0xFF,
               kDstIpv4 & 0xFF,
               (kDstIpv4 >> 8) & 0xFF,
               (kDstIpv4 >> 16) & 0xFF,
               (kDstIpv4 >> 24) & 0xFF,
               kIdentification,
               kFragOffset & IPV4_FRAG_OFF_MASK,
               kProtocolType);

  /* Validate the fragment */
  fragOffsetBlock = kFragOffset & IPV4_FRAG_OFF_MASK;
  fragOffsetBytes = fragOffsetBlock * 8U;
  fragLength      = pBuffer->length;
  moreFrags       = (kFragOffset & IPV4_FLAG_MF) != 0;


  pCompBuffer = NULL;

  if (fragLength > 0 &&
      ((moreFrags == true && fragLength % 8 == 0) || moreFrags == false) &&
      fragOffsetBytes + fragLength <= IPV4_MAX_PAYLOAD_SIZE)
  {

    pAssembly = NULL;

    SpinlockAcquire(&sPacketAssembliesLock);
    lockHeld = true;

    /* Search for an existing packet assembly */
    for (i = 0; i < IPV4_REASSEMBLY_SLOTS; ++i)
    {
      if (spPacketAssemblies[i].isFree == false)
      {
        if (spPacketAssemblies[i].srcIPv4 == kSrcIpv4 &&
            spPacketAssemblies[i].dstIPv4 == kDstIpv4 &&
            spPacketAssemblies[i].identification == kIdentification &&
            spPacketAssemblies[i].protocolType == kProtocolType &&
            spPacketAssemblies[i].pDevice == pBuffer->pDevice)
        {
          if (spPacketAssemblies[i].isAssembling == true)
          {
            /* Reassembly already completed for this packet; drop duplicate */
            pAssembly = NULL;
            break;
          }

          pAssembly = &spPacketAssemblies[i];
          break;
        }
      }
      else if (pAssembly == NULL)
      {
        /* Found a free slot for a new packet assembly */
        pAssembly = &spPacketAssemblies[i];
      }
    }

    if (pAssembly != NULL)
    {
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Using packet assembly slot %u for IPv4 fragment",
                  (uint32_t)(pAssembly - spPacketAssemblies));

      if (pAssembly->isFree == true)
      {
        /* Initialize the new packet assembly */
        pAssembly->pDevice             = pBuffer->pDevice;
        pAssembly->isFree              = false;
        pAssembly->hasLast             = false;
        pAssembly->isAssembling        = false;
        pAssembly->expectedTotalLength = 0;
        pAssembly->srcIPv4             = kSrcIpv4;
        pAssembly->dstIPv4             = kDstIpv4;
        pAssembly->identification      = kIdentification;
        pAssembly->protocolType        = kProtocolType;
        memset(pAssembly->bitmap, 0, sizeof(pAssembly->bitmap));
      }

      /* Update the fragment information */
      pAssembly->ttlNs = IPV4_REASEMBLY_TTL_NS;

      if (pAssembly->isFree == false)
      {
        /* Copy the fragment data into the assembly buffer */
        isDuplicate = false;
        isValid = _MarkFragmentReceived(pAssembly,
                                        fragOffsetBlock,
                                        fragLength,
                                        &isDuplicate);

        if (isValid == true)
        {
          /* Check reassembly integrity only after verifying non-overlap */
          if (moreFrags == false)
          {
            if (pAssembly->hasLast == true &&
                pAssembly->expectedTotalLength != fragOffsetBytes + fragLength)
            {
              pAssembly->isFree = true;
              isValid = false;
            }
            else
            {
              expectedBlocks = (fragOffsetBytes + fragLength + 7U) / 8U;
              hasTrailingData = false;

              for (blk = expectedBlocks; blk < IPV4_REASSEMBLY_MAX_FRAGMENTS; ++blk)
              {
                if ((pAssembly->bitmap[blk / 8U] & (1U << (blk % 8U))) != 0U)
                {
                  hasTrailingData = true;
                  break;
                }
              }

              if (hasTrailingData == true)
              {
                pAssembly->isFree = true;
                isValid = false;
              }
              else
              {
                pAssembly->hasLast = true;
                pAssembly->expectedTotalLength = fragOffsetBytes + fragLength;
              }
            }
          }
          else if (pAssembly->hasLast == true &&
                   pAssembly->expectedTotalLength < fragOffsetBytes + fragLength)
          {
            pAssembly->isFree = true;
            isValid = false;
          }
        }

        if (isValid == true)
        {
          memcpy(pAssembly->data + fragOffsetBytes,
                pBuffer->pData,
                pBuffer->length);

          /* Check if complete */
          if (_IsAssemblyComplete(pAssembly) == true)
          {
            KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                        MODULE_NAME,
                        "IPv4 packet reassembly complete: "
                        "src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
                        "identification=%u, protocol=%u",
                        kSrcIpv4 & 0xFF,
                        (kSrcIpv4 >> 8) & 0xFF,
                        (kSrcIpv4 >> 16) & 0xFF,
                        (kSrcIpv4 >> 24) & 0xFF,
                        kDstIpv4 & 0xFF,
                        (kDstIpv4 >> 8) & 0xFF,
                        (kDstIpv4 >> 16) & 0xFF,
                        (kDstIpv4 >> 24) & 0xFF,
                        kIdentification,
                        kProtocolType);

            totalLen = pAssembly->expectedTotalLength;
            pDevice = pAssembly->pDevice;

            /* Pin the slot while we allocate and copy outside the spinlock */
            pAssembly->isAssembling = true;
            SpinlockRelease(&sPacketAssembliesLock);
            lockHeld = false;

            /* Create a new network buffer for the reassembled packet */
            pCompBuffer = NetBufferAllocate(pDevice, totalLen);
            if (pCompBuffer != NULL)
            {
              /* Reset the buffer information as it is a special case */
              memcpy(pCompBuffer->pData,
                     pAssembly->data,
                     totalLen);
              pCompBuffer->length = totalLen;
              pCompBuffer->pDevice = pDevice;
              pCompBuffer->protocol = kProtocolType;
              pCompBuffer->pRxFragments = NULL;
              pCompBuffer->pNext = NULL;
            }
            else
            {
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Failed to allocate network buffer for reassembled IPv4"
                          " packet");
            }

            SpinlockAcquire(&sPacketAssembliesLock);
            pAssembly->isAssembling = false;
            pAssembly->isFree       = true;
            SpinlockRelease(&sPacketAssembliesLock);
          }
        }
        else if (isDuplicate == true)
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Dropping duplicate IPv4 fragment: "
                       "fragOffset=%u, fragLength=%u",
                       fragOffsetBlock,
                       fragLength);
        }
        else
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                      MODULE_NAME,
                      "IPv4 fragment marking failed: "
                      "fragOffset=%u, fragLength=%u",
                      fragOffsetBlock,
                      fragLength);
          pAssembly->isFree = true;
        }
      }
    }
    else
    {

      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                  MODULE_NAME,
                  "No available packet assembly slots for IPv4 fragment");
    }
    if (lockHeld == true)
    {
      SpinlockRelease(&sPacketAssembliesLock);
    }
  }
  else
  {
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping invalid IPv4 fragment: "
                 "fragOffset=%u, fragLength=%u, moreFrags=%u",
                 fragOffsetBlock,
                 fragLength,
                 moreFrags);
  }

  /* Free the original fragment */
  NetBufferFree(pBuffer);

  return pCompBuffer;
}

static bool _IsAssemblyComplete(const S_IPv4PacketAssembly* pAssembly)
{
  bool     isComplete;
  uint32_t totalFragments;
  uint32_t i;

  if (pAssembly->hasLast == true && pAssembly->expectedTotalLength > 0)
  {
    totalFragments = (pAssembly->expectedTotalLength + 7U) / 8U;
    isComplete = true;

    for (i = 0; i < totalFragments; ++i)
    {
      if ((pAssembly->bitmap[i / 8] & (1ULL << (i % 8))) == 0)
      {
        isComplete = false;
        break;
      }
    }
  }
  else
  {
    isComplete = false;
  }

  return isComplete;
}

static bool _MarkFragmentReceived(S_IPv4PacketAssembly* pAssembly,
                                  const uint16_t        kFragOffset,
                                  const uint32_t        kFragLength,
                                  bool*                 pIsDuplicate)
{
  uint32_t i;
  uint32_t endOffset;
  uint32_t alreadySetCount;
  uint32_t totalBlocks;
  bool     isNew;

  totalBlocks     = (kFragLength + 7U) / 8U;
  endOffset       = kFragOffset + totalBlocks;
  alreadySetCount = 0U;
  *pIsDuplicate   = false;

  for (i = kFragOffset; i < endOffset; ++i)
  {
    if ((pAssembly->bitmap[i / 8] & (1ULL << (i % 8))) != 0U)
    {
      ++alreadySetCount;
    }
  }

  if (alreadySetCount == totalBlocks)
  {
    *pIsDuplicate = true;
    return false;
  }
  else if (alreadySetCount > 0U)
  {
    return false;
  }

  isNew = true;
  for (i = kFragOffset; i < endOffset; ++i)
  {
    pAssembly->bitmap[i / 8] |= (1ULL << (i % 8));
  }

  return isNew;
}

static void _ReassemblyRefreshRoutine(void* pArgs)
{
  uint32_t              i;
  uint32_t              errCount;
  S_IPv4PacketAssembly* pAssembly;
  S_NetBuffer*          pErrBufs[IPV4_REASSEMBLY_SLOTS];
  uint32_t              srcIps[IPV4_REASSEMBLY_SLOTS];
  uint32_t              dstIps[IPV4_REASSEMBLY_SLOTS];
  S_IPV4Header*         pFakeIpHdr;
  size_t                quotePayloadLen;

  (void)pArgs;

  errCount = 0;

  SpinlockAcquire(&sPacketAssembliesLock);
  for (i = 0; i < IPV4_REASSEMBLY_SLOTS; ++i)
  {
    pAssembly = &spPacketAssemblies[i];
    if (pAssembly->isFree == false  &&
        spPacketAssemblies[i].isAssembling == false)
    {
      if (pAssembly->ttlNs > IPV4_REASEMBLY_TTL_REFRESH_NS)
      {
        pAssembly->ttlNs -= IPV4_REASEMBLY_TTL_REFRESH_NS;
      }
      else
      {
        /* RFC 1122 3.2.2.4: Send ICMP Time Exceeded if fragment 0 arrived */
        if ((pAssembly->bitmap[0] & 0x01U) != 0U && pAssembly->pDevice != NULL)
        {
          quotePayloadLen = (pAssembly->hasLast && pAssembly->expectedTotalLength < 8U) ?
                            pAssembly->expectedTotalLength : 8U;
          pErrBufs[errCount] = NetBufferAllocate(pAssembly->pDevice,
                                      IPV4_HEADER_MIN_LEN + quotePayloadLen);
          if (pErrBufs[errCount] != NULL)
          {
            pFakeIpHdr = (S_IPV4Header*)pErrBufs[errCount]->pData;
            pFakeIpHdr->versionIHL          = (IPV4_HEADER_VERSION << 4U) | 5U;
            pFakeIpHdr->typeOfService       = 0;
            pFakeIpHdr->totalLength         = HTONS(IPV4_HEADER_MIN_LEN + quotePayloadLen);
            pFakeIpHdr->identification      = HTONS(pAssembly->identification);
            pFakeIpHdr->flagsFragmentOffset = HTONS(IPV4_FLAG_MF);
            pFakeIpHdr->timeToLive          = 1;
            pFakeIpHdr->protocol            = pAssembly->protocolType;
            pFakeIpHdr->headerChecksum      = 0;
            pFakeIpHdr->srcIPAddress        = pAssembly->srcIPv4;
            pFakeIpHdr->dstIPAddress        = pAssembly->dstIPv4;
            memcpy(pErrBufs[errCount]->pData + IPV4_HEADER_MIN_LEN,
                   pAssembly->data,
                   quotePayloadLen);
            pErrBufs[errCount]->length = IPV4_HEADER_MIN_LEN + quotePayloadLen;

            srcIps[errCount] = pAssembly->srcIPv4;
            dstIps[errCount] = pAssembly->dstIPv4;

            ++errCount;
          }
        }
        pAssembly->isFree = true;
      }
    }
  }
  SpinlockRelease(&sPacketAssembliesLock);

  for (i = 0; i < errCount; ++i)
  {
    (void)ICMPSendError(pErrBufs[i],
                        dstIps[i],
                        srcIps[i],
                        ICMP_TYPE_TIME_EXCEEDED,
                      1U,
                      0U);
  }
}

static ssize_t _TransmitFragmentedPacket(S_NetBuffer*   pBuffer,
                                         const uint32_t kSrcIPv4Address,
                                         const uint32_t kDstIPv4Address,
                                         const uint32_t kNextHopIPv4Address,
                                         const uint8_t  kProtocolType,
                                         const size_t   kMtu,
                                         const uint32_t kPacketId,
                                         const bool     kIsLastOfBurst,
                                         const bool     kIsBlocking,
                                         const uint8_t* kpNextHopMAC)
{
  ssize_t       totalPayload;
  ssize_t       retVal;
  ssize_t       txRes;
  ssize_t       offset;
  ssize_t       fragSize;
  ssize_t       currentFragSize;
  S_NetBuffer*  pFragment;
  S_IPV4Header* pIPv4Header;
  bool          isLastFragment;
  bool          isLast;

  totalPayload = (ssize_t)pBuffer->length;
  fragSize = ((ssize_t)kMtu - (ssize_t)IPV4_HEADER_MIN_LEN - (ssize_t)ETH_HEADER_LEN) & ~7L;
  if (fragSize > 0)
  {
    retVal = 0;
    offset = 0;

    while (offset < totalPayload)
    {
      currentFragSize = totalPayload - offset;
      if (currentFragSize > fragSize)
      {
        currentFragSize = fragSize;
        isLastFragment  = false;
      }
      else
      {
        isLastFragment = true;
      }

      pFragment = NetBufferAllocate(pBuffer->pDevice, (size_t)currentFragSize);
      if (pFragment == NULL)
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to allocate network buffer for IPv4 fragment");
        retVal = -ENOMEM;
        break;
      }

      pIPv4Header = (S_IPV4Header*)NetBufferPush(pFragment,
                                                 IPV4_HEADER_MIN_LEN);
      if (pIPv4Header == NULL)
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to push IPv4 header for fragment");
        NetBufferFree(pFragment);
        retVal = -ENOBUFS;
        break;
      }

      pIPv4Header->versionIHL          = (IPV4_HEADER_VERSION << 4U) |
                                         (IPV4_HEADER_MIN_IHL / 4U);
      pIPv4Header->typeOfService       = 0U;
      pIPv4Header->totalLength         = HTONS((uint16_t)(IPV4_HEADER_MIN_LEN +
                                                          currentFragSize));
      pIPv4Header->identification      = HTONS((uint16_t)kPacketId);
      pIPv4Header->flagsFragmentOffset = HTONS((uint16_t)((offset / 8) |
                                               (isLastFragment ?
                                                0U : IPV4_FLAG_MF)));
      pIPv4Header->timeToLive          = IPV4_DEFAULT_TTL;
      pIPv4Header->protocol            = kProtocolType;
      pIPv4Header->headerChecksum      = 0U;
      pIPv4Header->srcIPAddress        = kSrcIPv4Address;
      pIPv4Header->dstIPAddress        = kDstIPv4Address;

      memcpy((uint8_t*)pFragment->pData + IPV4_HEADER_MIN_LEN,
             (const uint8_t*)pBuffer->pData + offset,
             (size_t)currentFragSize);
      pFragment->length += (size_t)currentFragSize;

      pIPv4Header->headerChecksum = NetChecksum(pIPv4Header,
                                                IPV4_HEADER_MIN_LEN);

      isLast = (isLastFragment && kIsLastOfBurst);
      if (kpNextHopMAC != NULL)
      {
        txRes = EthernetTransmitFrame(pFragment,
                                      kpNextHopMAC,
                                      ETH_TYPE_IPV4,
                                      isLast,
                                      kIsBlocking);
      }
      else
      {
        txRes = ARPResolveTransmitFrame(pFragment,
                                        kNextHopIPv4Address,
                                        isLast,
                                        kIsBlocking);
      }
      if (txRes < 0)
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to transmit IPv4 fragment: error=%zd",
                     txRes);
        NetBufferFree(pFragment);
        retVal = txRes;
        break;
      }

      offset += currentFragSize;
    }
  }
  else
  {
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid MTU for IPv4 fragmentation: mtu=%zu",
                 kMtu);
    retVal = -EMSGSIZE;
  }

  /* Ownership invariant:
   * - On success (retVal == 0): free original pBuffer (fragments own TX)
   *   and return totalPayload.
   * - On error (retVal < 0): leave pBuffer intact so caller frees it. */
  if (retVal == 0)
  {
    retVal = totalPayload;
    NetBufferFree(pBuffer);
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Successfully transmitted IPv4 packet in fragments: "
                 "totalPayload=%zd",
                 retVal);
  }

  return retVal;
}


void IPV4Init(void)
{
  E_Return error;
  uint32_t i;
  size_t   allocSize;

  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
               MODULE_NAME,
               "Initializing IPv4 reassembly pool");

  allocSize = ALIGN_UP(sizeof(S_IPv4PacketAssembly) * IPV4_REASSEMBLY_SLOTS,
                       KERNEL_PAGE_SIZE);
  spPacketAssemblies = MemoryKernelAllocate(allocSize,
                                            MEMMGR_MAP_KERNEL |
                                            MEMMGR_MAP_RW,
                                            &error);

  IPV4_ASSERT(error == NO_ERROR,
              "Failed to allocate IPv4 packet assembly pool",
              error);

  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
               MODULE_NAME,
               "Allocated IPv4 reassembly pool at %p, size=%zu",
               spPacketAssemblies,
               allocSize);

  for (i = 0; i < IPV4_REASSEMBLY_SLOTS; ++i)
  {
    spPacketAssemblies[i].isFree = true;
    spPacketAssemblies[i].isAssembling = false;
  }
  sPacketAssembliesLock = SPINLOCK_INIT_VALUE;

  sIPV4TaskHandler = NetManagerAddPeriodicTask(_ReassemblyRefreshRoutine,
                                               NULL,
                                               IPV4_REASEMBLY_TTL_REFRESH_NS,
                                               0);
  IPV4_ASSERT(sIPV4TaskHandler != NULL,
              "Failed to add IPv4 periodic task",
              ERR_NO_MEMORY);

  sPacketId = 0;

  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
               MODULE_NAME,
               "IPv4 initialized with %u reassembly slots",
               IPV4_REASSEMBLY_SLOTS);
}

void IPV4ReceiveFrame(S_NetBuffer* pBuffer)
{
  S_IPV4Header* pIPv4Header;
  uint32_t      headerLength;
  uint32_t      totalLength;
  uint16_t      checksum;
  bool          isLocalHost;
  uint32_t      srcIpv4;
  uint32_t      dstIpv4;
  uint8_t       protocolType;
  uint16_t      identification;
  uint16_t      fragOffset;
  bool          assembled;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    /* Process the received IPv4 frame */
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Processing received IPv4 frame");

    /* Validate the IPv4 header */
    pIPv4Header = (S_IPV4Header*)pBuffer->pData;
    if (pIPv4Header != NULL && pBuffer->length >= sizeof(S_IPV4Header))
    {
      /* Validate the header */
      headerLength = (pIPv4Header->versionIHL & 0x0F) * 4;
      if ((pIPv4Header->versionIHL >> 4) == IPV4_HEADER_VERSION &&
          headerLength >= IPV4_HEADER_MIN_IHL &&
          pBuffer->length >= headerLength)
      {
        totalLength = NTOHS(pIPv4Header->totalLength);
        if (totalLength <= pBuffer->length && totalLength >= headerLength)
        {
          /* Manage the header checksum */
          if ((pBuffer->checksumFlags & NET_BUFFER_CHECKSUM_RX_IPV4) != 0)
          {
            checksum = 0;
          }
          else
          {
            checksum = NetChecksum(pIPv4Header, headerLength);
          }
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "IPv4 header is valid: version=%u, headerLength=%u, "
                       "totalLength=%u, checksum=%x, "
                       "src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
                       "TTL=%u, protocol=%u",
                       pIPv4Header->versionIHL >> 4,
                       headerLength,
                       totalLength,
                       checksum,
                       (pIPv4Header->srcIPAddress) & 0xFF,
                       (pIPv4Header->srcIPAddress >> 8) & 0xFF,
                       (pIPv4Header->srcIPAddress >> 16) & 0xFF,
                       (pIPv4Header->srcIPAddress >> 24) & 0xFF,
                       (pIPv4Header->dstIPAddress) & 0xFF,
                       (pIPv4Header->dstIPAddress >> 8) & 0xFF,
                       (pIPv4Header->dstIPAddress >> 16) & 0xFF,
                       (pIPv4Header->dstIPAddress >> 24) & 0xFF,
                       pIPv4Header->timeToLive,
                       pIPv4Header->protocol);
          if (checksum == 0)
          {
            isLocalHost = _IsLocalTargetAddress(pBuffer->pDevice,
                                                pIPv4Header->dstIPAddress);
            if (isLocalHost == true)
            {
              assembled = false;

              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received IPv4 frame for local host");

              /* Trim the packet */
              totalLength = NTOHS(pIPv4Header->totalLength);
              if (pBuffer->length > totalLength)
              {
                pBuffer->length = totalLength;
              }

              srcIpv4        = pIPv4Header->srcIPAddress;
              dstIpv4        = pIPv4Header->dstIPAddress;
              identification = NTOHS(pIPv4Header->identification);
              fragOffset     = NTOHS(pIPv4Header->flagsFragmentOffset);
              protocolType   = pIPv4Header->protocol;

              /* Strip the header */
              NetBufferPull(pBuffer, headerLength);
              pBuffer->ipHeaderLength = headerLength;

              if ((fragOffset & (IPV4_FLAG_MF | IPV4_FRAG_OFF_MASK)) != 0)
              {
                /* Handle fragmented IPv4 packet */
                KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                             MODULE_NAME,
                             "Received fragmented IPv4 packet: "
                             "src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
                             "identification=%u, fragOffset=%u, protocol=%u",
                             srcIpv4 & 0xFF,
                             (srcIpv4 >> 8) & 0xFF,
                             (srcIpv4 >> 16) & 0xFF,
                             (srcIpv4 >> 24) & 0xFF,
                             dstIpv4 & 0xFF,
                             (dstIpv4 >> 8) & 0xFF,
                             (dstIpv4 >> 16) & 0xFF,
                             (dstIpv4 >> 24) & 0xFF,
                             identification,
                             fragOffset & IPV4_FRAG_OFF_MASK,
                             protocolType);
                /* Handle fragmented IPv4 packet */
                pBuffer = _HandleFragment(pBuffer,
                                          srcIpv4,
                                          dstIpv4,
                                          identification,
                                          fragOffset,
                                          protocolType);
                if (pBuffer != NULL)
                {
                  assembled = true;
                  pBuffer->ipHeaderLength = 0;
                  KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                               MODULE_NAME,
                               "IPv4 packet reassembly complete, processing: "
                               "src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
                               "identification=%u, protocol=%u",
                               srcIpv4 & 0xFF,
                               (srcIpv4 >> 8) & 0xFF,
                               (srcIpv4 >> 16) & 0xFF,
                               (srcIpv4 >> 24) & 0xFF,
                               dstIpv4 & 0xFF,
                               (dstIpv4 >> 8) & 0xFF,
                               (dstIpv4 >> 16) & 0xFF,
                               (dstIpv4 >> 24) & 0xFF,
                               identification,
                               protocolType);
                }
              }

              if (pBuffer != NULL)
              {
                /* Clear L4 checksum for assembled packets */
                if (assembled == true)
                {
                  pBuffer->checksumFlags &= ~NET_BUFFER_CHECKSUM_RX_L4;
                }

                KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                             MODULE_NAME,
                             "Received complete IPv4 packet: "
                             "src=%u.%u.%u.%u, dst=%u.%u.%u.%u, "
                             "identification=%u, protocol=%u",
                             srcIpv4 & 0xFF,
                             (srcIpv4 >> 8) & 0xFF,
                             (srcIpv4 >> 16) & 0xFF,
                             (srcIpv4 >> 24) & 0xFF,
                             dstIpv4 & 0xFF,
                             (dstIpv4 >> 8) & 0xFF,
                             (dstIpv4 >> 16) & 0xFF,
                             (dstIpv4 >> 24) & 0xFF,
                             identification,
                             protocolType);

                /* Process the IPv4 packet */
                _ProcessIPv4Packet(pBuffer,
                                   srcIpv4,
                                   dstIpv4,
                                   protocolType);
              }
            }
            else
            {
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                            MODULE_NAME,
                            "Dropping IPv4 frame: not for local host");
              NetBufferFree(pBuffer);
            }
          }
          else
          {
            KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Dropping IPv4 frame: invalid checksum, checksum=%x",
                         checksum);
            NetBufferFree(pBuffer);
          }
        }
        else
        {

          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Dropping IPv4 frame: invalid total length, "
                       "totalLength=%u, availableLength=%zu",
                       NTOHS(pIPv4Header->totalLength),
                       pBuffer == NULL ? 0U : pBuffer->length);
          NetBufferFree(pBuffer);
        }
      }
      else
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Dropping IPv4 frame: invalid header, "
                     "version=%u, headerLength=%u, availableLength=%zu",
                     pIPv4Header->versionIHL >> 4,
                     pIPv4Header->versionIHL & 0x0F,
                     pBuffer == NULL ? 0U : pBuffer->length);
        NetBufferFree(pBuffer);
      }
    }
    else
    {
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Dropping IPv4 frame: incomplete header");
      NetBufferFree(pBuffer);
    }
  }
  else
  {
    if (pBuffer != NULL)
    {
      NetBufferFree(pBuffer);
    }
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping IPv4 frame: null buffer or null device");
  }
}

ssize_t IPV4TransmitFrame(S_NetBuffer*   pBuffer,
                          const uint32_t kSrcIPv4Address,
                          const uint32_t kDstIPv4Address,
                          const uint8_t  kProtocol,
                          const bool     kIsLastOfBurst,
                          const bool     kIsBlocking)
{
  ssize_t       totalPayload;
  ssize_t       fragSize;
  S_IPV4Header* pIPv4Header;
  bool          isValid;
  uint32_t      nextHopIPv4Address;
  uint32_t      srcIp;
  uint32_t      newPktId;
  ssize_t       result;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    totalPayload = pBuffer->length;
    fragSize = (pBuffer->pDevice->netMTU >= (IPV4_HEADER_MIN_LEN + ETH_HEADER_LEN + 8U)) ?
               (ssize_t)((pBuffer->pDevice->netMTU - IPV4_HEADER_MIN_LEN - ETH_HEADER_LEN) & ~7U) :
               -1;

    /* Validate the packet size */
    if (totalPayload + IPV4_HEADER_MIN_LEN <= IPV4_MAX_PACKET_LEN &&
        fragSize > 0)
    {
      /* Update the IP address*/
      if (kSrcIPv4Address == IPV4_ADDR_ANY)
      {
        srcIp = pBuffer->pDevice->ipv4Address;
      }
      else
      {
        srcIp = kSrcIPv4Address;
      }

      /* Get the next hop */
      isValid = IPV4GetNextHop(pBuffer->pDevice,
                               kDstIPv4Address,
                               &nextHopIPv4Address);
      if (isValid == true)
      {
        newPktId = AtomicIncrement32(&sPacketId);
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "IPv4 transmit packet ID=%u",
                     newPktId);
        if (pBuffer->length + IPV4_HEADER_MIN_LEN + ETH_HEADER_LEN <=
            pBuffer->pDevice->netMTU)
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Transmitting IPv4 packet without fragmentation");
          /* Setup the fragment header */
          pIPv4Header = NetBufferPush(pBuffer, IPV4_HEADER_MIN_LEN);
          if (pIPv4Header != NULL)
          {
            pIPv4Header->versionIHL = (IPV4_HEADER_VERSION << 4) |
                                      (IPV4_HEADER_MIN_IHL / 4);
            pIPv4Header->typeOfService = 0;
            pIPv4Header->totalLength = HTONS(pBuffer->length);
            pIPv4Header->identification = HTONS(newPktId);
            pIPv4Header->flagsFragmentOffset = HTONS(IPV4_FLAG_DF);
            pIPv4Header->timeToLive = IPV4_DEFAULT_TTL;
            pIPv4Header->protocol = kProtocol;
            pIPv4Header->headerChecksum = 0;
            pIPv4Header->srcIPAddress = srcIp;
            pIPv4Header->dstIPAddress = kDstIPv4Address;

            /* Manage checksum */
            if (pBuffer->pDevice->supportTxOffload == true)
            {
              pBuffer->checksumFlags |= NET_BUFFER_CHECKSUM_TX_IPV4;
              pBuffer->ipHeaderOffset = 0U;
              pBuffer->l4HeaderOffset += IPV4_HEADER_MIN_LEN;
            }
            else
            {
              pIPv4Header->headerChecksum = NetChecksum(pIPv4Header,
                                                        IPV4_HEADER_MIN_LEN);
            }

            result = pBuffer->length;
            totalPayload = ARPResolveTransmitFrame(pBuffer,
                                                   nextHopIPv4Address,
                                                   kIsLastOfBurst,
                                                   kIsBlocking);

            if (totalPayload < 0)
            {
              /* Set back the buffer to its original position */
              if (pBuffer->pDevice->supportTxOffload == true)
              {
                pBuffer->checksumFlags &= ~NET_BUFFER_CHECKSUM_TX_IPV4;
                pBuffer->l4HeaderOffset -= IPV4_HEADER_MIN_LEN;
              }

              /* Set back the buffer to its original position */
              NetBufferPull(pBuffer, IPV4_HEADER_MIN_LEN);
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Failed to transmit IPv4 fragment: error=%d",
                          totalPayload);
            }
            else
            {
              totalPayload = result - IPV4_HEADER_MIN_LEN;
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Successfully transmitted IPv4 packet: "
                           "totalPayload=%zd",
                           totalPayload);
            }
          }
          else
          {
            totalPayload = -ENOMEM;
          }
        }
        else
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "IPv4 packet requires fragmentation");
          totalPayload = _TransmitFragmentedPacket(pBuffer,
                                                   srcIp,
                                                   kDstIPv4Address,
                                                   nextHopIPv4Address,
                                                   kProtocol,
                                                   pBuffer->pDevice->netMTU,
                                                   newPktId,
                                                   kIsLastOfBurst,
                                                   kIsBlocking,
                                                   NULL);
        }
      }
      else
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to determine next hop for IPv4 packet");
        totalPayload = -ENETUNREACH;
      }
    }
    else
    {
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Rejecting IPv4 transmit: payloadLength=%zd, "
                   "fragmentPayloadSize=%zu",
                   totalPayload,
                   fragSize);
      totalPayload = -EMSGSIZE;
    }
  }
  else
  {
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Rejecting IPv4 transmit: null buffer or device");
    totalPayload = -EINVAL;
  }

  return totalPayload;
}

ssize_t IPV4TransmitFrameWithMAC(S_NetBuffer*   pBuffer,
                                 const uint32_t kSrcIPv4Address,
                                 const uint32_t kDstIPv4Address,
                                 const uint8_t  kNextHopMAC[ETH_ADDR_LEN],
                                 const uint8_t  kProtocol,
                                 const bool     kIsLastOfBurst,
                                 const bool     kIsBlocking)
{
  ssize_t       totalPayload;
  ssize_t       fragSize;
  S_IPV4Header* pIPv4Header;
  bool          isValid;
  uint32_t      nextHopIPv4Address;
  uint32_t      srcIp;
  uint32_t      newPktId;
  ssize_t       result;

  if (pBuffer != NULL && pBuffer->pDevice != NULL && kNextHopMAC != NULL)
  {
    totalPayload = pBuffer->length;
    fragSize = (pBuffer->pDevice->netMTU >= (IPV4_HEADER_MIN_LEN + ETH_HEADER_LEN + 8U)) ?
               (ssize_t)((pBuffer->pDevice->netMTU - IPV4_HEADER_MIN_LEN - ETH_HEADER_LEN) & ~7U) :
               -1;

    /* Validate the packet size */
    if (totalPayload + IPV4_HEADER_MIN_LEN <= IPV4_MAX_PACKET_LEN &&
        fragSize > 0)
    {
      /* Update the IP address*/
      if (kSrcIPv4Address == IPV4_ADDR_ANY)
      {
        srcIp = pBuffer->pDevice->ipv4Address;
      }
      else
      {
        srcIp = kSrcIPv4Address;
      }

      /* Get the next hop */
      isValid = IPV4GetNextHop(pBuffer->pDevice,
                               kDstIPv4Address,
                               &nextHopIPv4Address);
      if (isValid == true)
      {
        newPktId = AtomicIncrement32(&sPacketId);
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "IPv4 transmit packet ID=%u",
                     newPktId);
        if (pBuffer->length + IPV4_HEADER_MIN_LEN + ETH_HEADER_LEN <=
            pBuffer->pDevice->netMTU)
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Transmitting IPv4 packet without fragmentation");
          /* Setup the fragment header */
          pIPv4Header = NetBufferPush(pBuffer, IPV4_HEADER_MIN_LEN);
          if (pIPv4Header != NULL)
          {
            pIPv4Header->versionIHL = (IPV4_HEADER_VERSION << 4) |
                                      (IPV4_HEADER_MIN_IHL / 4);
            pIPv4Header->typeOfService = 0;
            pIPv4Header->totalLength = HTONS(pBuffer->length);
            pIPv4Header->identification = HTONS(newPktId);
            pIPv4Header->flagsFragmentOffset = HTONS(IPV4_FLAG_DF);
            pIPv4Header->timeToLive = IPV4_DEFAULT_TTL;
            pIPv4Header->protocol = kProtocol;
            pIPv4Header->headerChecksum = 0;
            pIPv4Header->srcIPAddress = srcIp;
            pIPv4Header->dstIPAddress = kDstIPv4Address;

            /* Manage checksum */
            if (pBuffer->pDevice->supportTxOffload == true)
            {
              pBuffer->checksumFlags |= NET_BUFFER_CHECKSUM_TX_IPV4;
              pBuffer->ipHeaderOffset = 0U;
              pBuffer->l4HeaderOffset += IPV4_HEADER_MIN_LEN;
            }
            else
            {
              pIPv4Header->headerChecksum = NetChecksum(pIPv4Header,
                                                        IPV4_HEADER_MIN_LEN);
            }

            result = pBuffer->length;
            totalPayload = EthernetTransmitFrame(pBuffer,
                                                 kNextHopMAC,
                                                 ETH_TYPE_IPV4,
                                                 kIsLastOfBurst,
                                                 kIsBlocking);

            if (totalPayload < 0)
            {
              /* Set back the buffer to its original position */
              if (pBuffer->pDevice->supportTxOffload == true)
              {
                pBuffer->checksumFlags &= ~NET_BUFFER_CHECKSUM_TX_IPV4;
                pBuffer->l4HeaderOffset -= IPV4_HEADER_MIN_LEN;
              }

              NetBufferPull(pBuffer, IPV4_HEADER_MIN_LEN);
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Failed to transmit IPv4 fragment: error=%d",
                          totalPayload);
            }
            else
            {
              totalPayload = result - IPV4_HEADER_MIN_LEN;
              KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Successfully transmitted IPv4 packet: "
                           "totalPayload=%zd",
                           totalPayload);
            }
          }
          else
          {
            totalPayload = -ENOMEM;
          }
        }
        else
        {
          KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                       MODULE_NAME,
                       "IPv4 packet requires fragmentation");
          totalPayload = _TransmitFragmentedPacket(pBuffer,
                                                   srcIp,
                                                   kDstIPv4Address,
                                                   nextHopIPv4Address,
                                                   kProtocol,
                                                   pBuffer->pDevice->netMTU,
                                                   newPktId,
                                                   kIsLastOfBurst,
                                                   kIsBlocking,
                                                   kNextHopMAC);
        }
      }
      else
      {
        KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to determine next hop for IPv4 packet");
        totalPayload = -ENETUNREACH;
      }
    }
    else
    {
      KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Rejecting IPv4 transmit: payloadLength=%zd, "
                   "fragmentPayloadSize=%zu",
                   totalPayload,
                   fragSize);
      totalPayload = -EMSGSIZE;
    }
  }
  else
  {
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Rejecting IPv4 transmit: null buffer or device");
    totalPayload = -EINVAL;
  }

  return totalPayload;
}

bool IPV4IsBroadcastOrMulticast(const S_NetworkDevice* kpDevice,
                                const uint32_t         kIpv4)
{
  uint32_t subnetBroadcast;
  bool     isBoardOrMulti;
  uint32_t devIP;
  uint32_t devMask;

  if (kIpv4 == IPV4_ADDR_BROADCAST || kIpv4 == IPV4_ADDR_ANY)
  {
    isBoardOrMulti = true;
  }
  else if ((kIpv4 & 0xF0U) == 0xE0U)
  {
    isBoardOrMulti = true;
  }
  else if (kpDevice != NULL)
  {
    devIP   = kpDevice->ipv4Address;
    devMask = kpDevice->ipv4Netmask;
    if (devMask != IPV4_ADDR_ANY &&
        devMask != 0xFFFFFFFFU &&
        devMask != 0xFEFFFFFFU)
    {
      subnetBroadcast = (devIP & devMask) | (~devMask);
    }
    else
    {
      subnetBroadcast = 0U;
    }
    if (kIpv4 == subnetBroadcast)
    {
      isBoardOrMulti = true;
    }
    else
    {
      isBoardOrMulti = false;
    }
  }
  else
  {
    isBoardOrMulti = false;
  }

  return isBoardOrMulti;
}

bool IPV4GetNextHop(const S_NetworkDevice* pDevice,
                    const uint32_t         kDstIPv4Address,
                    uint32_t*              pNextHopIPv4Address)
{
  bool     isNextHopFound;
  uint32_t devIP;
  uint32_t devMask;

  if (pDevice == NULL || pNextHopIPv4Address == NULL)
  {
    return false;
  }

  devIP   = pDevice->ipv4Address;
  devMask = pDevice->ipv4Netmask;

  if (kDstIPv4Address == IPV4_ADDR_BROADCAST)
  {
    *pNextHopIPv4Address = IPV4_ADDR_BROADCAST;
    isNextHopFound = true;
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "IPv4 route: destination is broadcast");
  }
  else if ((kDstIPv4Address & 0xF0U) == 0xE0U)
  {
    *pNextHopIPv4Address = kDstIPv4Address;
    isNextHopFound = true;
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "IPv4 route: destination is multicast");
  }
  else if (kDstIPv4Address == IPV4_ADDR_ANY)
  {
    *pNextHopIPv4Address = IPV4_ADDR_ANY;
    isNextHopFound = true;
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "IPv4 route: destination is unspecified");
  }
  else if (devIP == IPV4_ADDR_ANY)
  {
    isNextHopFound = false;
  }
  else if (devMask == IPV4_ADDR_ANY ||
           (kDstIPv4Address & devMask) == (devIP & devMask))
  {
    *pNextHopIPv4Address = kDstIPv4Address;
    isNextHopFound = true;
    KERNEL_DEBUG(IPV4_DEBUG_ENABLED,
                 MODULE_NAME,
                 "IPv4 route: destination is on-link");
  }
  else
  {
    *pNextHopIPv4Address = pDevice->ipv4Gateway;
    isNextHopFound = (pDevice->ipv4Gateway != 0);
  }

  return isNextHopFound;
}

/************************************ EOF *************************************/