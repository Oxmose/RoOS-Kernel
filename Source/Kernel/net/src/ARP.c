/*******************************************************************************
 * @file ARP.c
 *
 * @see ARP.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 19/11/2026
 *
 * @version 1.0
 *
 * @brief ARP protocol manager.
 *
 * @details ARP protocol manager. The functions of this module allows to
 * abtract the use of the ARP protocol and its management. The ARP
 * protocol provides a simple interface to manage the ARP protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <IPv4.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <Memory.h>
#include <Critical.h>
#include <Ethernet.h>
#include <NetBuffer.h>
#include <KernelError.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <ARP.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "ARP"

/** @brief ARP Hardware Type: Ethernet (10Mb). */
#define ARP_HRD_ETHERNET 1U
/** @brief ARP Protocol Type: IPv4. */
#define ARP_PRO_IPV4 ETH_TYPE_IPV4
/** @brief ARP Header + Payload size for Ethernet/IPv4 (28 bytes). */
#define ARP_PACKET_LEN 28U

/** @brief ARP Opcode: Request (who-has). */
#define ARP_OP_REQUEST 1U
/** @brief ARP Opcode: Reply (is-at). */
#define ARP_OP_REPLY 2U

/** @brief Maximum entries in the global ARP cache table. */
#define ARP_CACHE_SIZE 256U
/** @brief Maximum outbound packets queued per unresolved IPv4 address. */
#define ARP_MAX_PENDING_PKTS 64U
/** @brief Maximum ARP Request retransmissions before dropping packets. */
#define ARP_MAX_RETRIES 3U
/** @brief Maximum ARP Request retransmissions per periodic tick. */
#define ARP_MAX_RETRIES_PER_TICK 64U

/** @brief Entry lifetime in REACHABLE state (nanoseconds). */
#define ARP_REACHABLE_TIMEOUT_NS 60000000000ULL
/** @brief Additional lifetime in STALE state before eviction (nanoseconds). */
#define ARP_STALE_TIMEOUT_NS 240000000000ULL
/** @brief Retransmit interval for INCOMPLETE entries (nanoseconds). */
#define ARP_RETRY_INTERVAL_NS 1000000000ULL

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief ARP cache entry states. */
typedef enum
{
  /** @brief Entry is free and can be used. */
  ARP_STATE_FREE       = 0,
  /** @brief Entry is incomplete and waiting for a reply. */
  ARP_STATE_INCOMPLETE = 1,
  /** @brief Entry is reachable and can be used. */
  ARP_STATE_REACHABLE  = 2,
  /** @brief Entry is stale and can be evicted. */
  ARP_STATE_STALE      = 3,
  /** @brief Entry is in probe state, actively probing for reachability. */
  ARP_STATE_PROBE      = 4
} E_ARPState;

/** @brief ARP packet structure. */
typedef struct
{
  /** @brief Hardware type. */
  uint16_t hwType;
  /** @brief Protocol type. */
  uint16_t protocolType;
  /** @brief Hardware address length. */
  uint8_t hwLen;
  /** @brief Protocol address length. */
  uint8_t protLen;
  /** @brief Operation code. */
  uint16_t opCode;
  /** @brief Sender hardware address. */
  uint8_t sha[ETH_ADDR_LEN];
  /** @brief Sender protocol address. */
  uint32_t spa;
  /** @brief Target hardware address. */
  uint8_t tha[ETH_ADDR_LEN];
  /** @brief Target protocol address. */
  uint32_t tpa;
} __attribute__((packed)) S_ARPHeader;

/** @brief ARP cache entry structure. */
typedef struct
{
  /** @brief State of the entry. */
  E_ARPState state;

  /** @brief IPv4 address. */
  uint32_t ipv4Address;
  /** @brief MAC address. */
  uint8_t macAddress[ETH_ADDR_LEN];

  /** @brief Pointer to the network device associated with the entry. */
  S_NetworkDevice* pDevice;

  /** @brief Time to live (nanoseconds). */
  uint64_t ttlNs;
  /** @brief Number of retries for INCOMPLETE state. */
  uint8_t retries;
  /** @brief Number of pending packets for this entry. */
  uint8_t pendingPktCount;

  /** @brief Head of the linked list of pending packets for this entry. */
  S_NetBuffer* pPendingPktsHead;
  /** @brief Tail of the linked list of pending packets for this entry. */
  S_NetBuffer* pPendingPktsTail;
} S_ARPCacheEntry;

/** @brief Stack-allocated retry item for ARP periodic retransmission. */
typedef struct
{
  /** @brief Network device to send the ARP request on. */
  S_NetworkDevice* pDevice;
  /** @brief Sender IPv4 address snapshot. */
  uint32_t senderIPv4;
  /** @brief Target IPv4 address to resolve. */
  uint32_t ipv4Address;
  /** @brief Destination Ethernet MAC. */
  uint8_t dstMAC[ETH_ADDR_LEN];
} S_ARPRetryItem;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the ARP driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the ARP driver to ensure correctness of
 * execution. Due to the critical nature of the ARP driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define ARP_ASSERT(COND, MSG, ERROR) {                   \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Lookup an ARP cache entry by IPv4 address and device.
 *
 * @details Lookup an ARP cache entry by IPv4 address and device. This function
 * searches the global ARP cache for an entry matching the specified IPv4
 * address and network device.
 *
 * @param[in] kIPv4Address The IPv4 address to look up.
 * @param[in] kpDevice The network device associated with the entry.
 *
 * @return A pointer to the ARP cache entry if found, or NULL if not found.
 */
static S_ARPCacheEntry* _ARPLookup(const uint32_t         kIPv4Address,
                                   const S_NetworkDevice* kpDevice);

/**
 * @brief Add a new ARP cache entry.
 *
 * @details Add a new ARP cache entry. This function adds a new entry to the
 * global ARP cache with the specified IPv4 address, MAC address, and network
 * device. If the cache is full, it will evict the oldest stale entry.
 *
 * @param[in] kIPv4Address The IPv4 address for the new entry.
 * @param[in] kpMACAddress Pointer to the MAC address for the new entry.
 * @param[in] pDevice The network device associated with the new entry.
 *
 * @return A pointer to the newly added ARP cache entry, or NULL if no free
 * entry is available.
 */
static S_ARPCacheEntry* _ARPAddEntry(const uint32_t   kIPv4Address,
                                     const uint8_t*   kpMACAddress,
                                     S_NetworkDevice* pDevice);

/**
 * @brief Send an ARP packet.
 *
 * @details Send an ARP packet. This function constructs and sends an ARP
 * packet with the specified parameters using the provided network device.
 *
 * @param[in] pDevice The network device to use for sending the ARP packet.
 * @param[in] kOpCode The operation code (request or reply) for the ARP packet.
 * @param[in] kpDstEthernetMAC Pointer to the destination MAC address.
 * @param[in] kpTargetMAC Pointer to the target MAC address (for replies).
 * @param[in] kSenderIPv4 The sender's IPv4 address.
 * @param[in] kTargetIPv4 The target's IPv4 address.
 */
static void _SendARPPacket(S_NetworkDevice* pDevice,
                           const uint16_t   kOpCode,
                           const uint8_t*   kpDstEthernetMAC,
                           const uint8_t*   kpTargetMAC,
                           const uint32_t   kSenderIPv4,
                           const uint32_t   kTargetIPv4);
/**
 * @brief Periodic task routine for the ARP module.
 *
 * @details Periodic task routine for the ARP module. This function is called
 * periodically to manage the ARP cache, retransmit requests, and evict stale
 * entries.
 *
 * @param[in] pArg Pointer to the argument passed to the periodic task, usually
 * NULL.
 */
static void _ARPPeriodicTaskRoutine(void* pArg);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Global ARP cache table. */
static S_ARPCacheEntry* spARPCache;
/** @brief Spinlock for synchronizing access to the ARP cache. */
static T_Spinlock sARPCacheLock;
/** @brief Periodic task handler for the ARP module. */
static T_NetManagerTaskHandle sARPPeriodicTaskHandler;
/** @brief Broadcast MAC address. */
static const uint8_t skBroadcastMAC[ETH_ADDR_LEN] =
{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
/** @brief Zero MAC address. */
static const uint8_t skZeroMAC[ETH_ADDR_LEN] =
{0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static S_ARPCacheEntry* _ARPLookup(const uint32_t         kIPv4Address,
                                   const S_NetworkDevice* kpDevice)
{
  uint32_t         i;
  S_ARPCacheEntry* pEntry;

  pEntry = NULL;
  for (i = 0; i < ARP_CACHE_SIZE; ++i)
  {
    if (spARPCache[i].state != ARP_STATE_FREE &&
        spARPCache[i].ipv4Address == kIPv4Address &&
        spARPCache[i].pDevice == kpDevice)
    {
      pEntry = &spARPCache[i];
      KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Found ARP cache entry for IP: %u.%u.%u.%u | "
                   "MAC: %02X:%02X:%02X:%02X:%02X:%02X",
                   kIPv4Address & 0xFF,
                   (kIPv4Address >> 8) & 0xFF,
                   (kIPv4Address >> 16) & 0xFF,
                   (kIPv4Address >> 24) & 0xFF,
                   pEntry->macAddress[0],
                   pEntry->macAddress[1],
                   pEntry->macAddress[2],
                   pEntry->macAddress[3],
                   pEntry->macAddress[4],
                   pEntry->macAddress[5]);
      break;
    }
  }

  if (pEntry == NULL)
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "No ARP cache entry found for IP: %u.%u.%u.%u",
                 kIPv4Address & 0xFF,
                 (kIPv4Address >> 8) & 0xFF,
                 (kIPv4Address >> 16) & 0xFF,
                 (kIPv4Address >> 24) & 0xFF);
  }

  return pEntry;
}

static S_ARPCacheEntry* _ARPAddEntry(const uint32_t   kIPv4Address,
                                     const uint8_t*   kpMACAddress,
                                     S_NetworkDevice* pDevice)
{
  uint32_t         i;
  S_ARPCacheEntry* pEntry;

  pEntry = NULL;
  for (i = 0; i < ARP_CACHE_SIZE; ++i)
  {
    /* Get a free entry */
    if (spARPCache[i].state == ARP_STATE_FREE)
    {
      pEntry = &spARPCache[i];
      break;
    }

    /* Evict a stale entry */
    if (spARPCache[i].state == ARP_STATE_STALE)
    {
      /* Get the oldest stale entry */
      if (pEntry == NULL ||
          spARPCache[i].ttlNs < pEntry->ttlNs)
      {
        pEntry = &spARPCache[i];
      }
    }
  }

  KERNEL_DEBUG(ARP_DEBUG_ENABLED,
               MODULE_NAME,
               "Adding ARP cache entry %p for IP: %u.%u.%u.%u | "
               "MAC: %02X:%02X:%02X:%02X:%02X:%02X",
               pEntry,
               kIPv4Address & 0xFF,
               (kIPv4Address >> 8) & 0xFF,
               (kIPv4Address >> 16) & 0xFF,
               (kIPv4Address >> 24) & 0xFF,
               kpMACAddress[0],
               kpMACAddress[1],
               kpMACAddress[2],
               kpMACAddress[3],
               kpMACAddress[4],
               kpMACAddress[5]);

  if (pEntry != NULL)
  {
    pEntry->ipv4Address = kIPv4Address;
    pEntry->pDevice = pDevice;
    pEntry->retries = 0;
    pEntry->pendingPktCount = 0;
    pEntry->pPendingPktsHead = NULL;
    pEntry->pPendingPktsTail = NULL;
    memcpy(pEntry->macAddress, kpMACAddress, ETH_ADDR_LEN);
  }

  return pEntry;
}

static void _SendARPPacket(S_NetworkDevice* pDevice,
                           const uint16_t   kOpCode,
                           const uint8_t*   kpDstEthernetMAC,
                           const uint8_t*   kpTargetMAC,
                           const uint32_t   kSenderIPv4,
                           const uint32_t   kTargetIPv4)
{
  S_NetBuffer* pBuffer;
  S_ARPHeader* pARP;
  ssize_t      retVal;

  if (pDevice == NULL || kpDstEthernetMAC == NULL || kpTargetMAC == NULL)
  {
    return;
  }

  /* Allocate a buffer for the ARP packet */
  pBuffer = NetBufferAllocate(pDevice, 0);
  if (pBuffer != NULL)
  {
    pARP = (S_ARPHeader*)NetBufferPush(pBuffer, ARP_PACKET_LEN);
    if (pARP != NULL)
    {
      KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Sending ARP packet: opcode=%u, target IP=%u.%u.%u.%u",
                   kOpCode,
                   kTargetIPv4 & 0xFF,
                   (kTargetIPv4 >> 8) & 0xFF,
                   (kTargetIPv4 >> 16) & 0xFF,
                   (kTargetIPv4 >> 24) & 0xFF);
      /* Fill the ARP packet */
      pARP->hwType = HTONS(ARP_HRD_ETHERNET);
      pARP->protocolType = HTONS(ARP_PRO_IPV4);
      pARP->hwLen = ETH_ADDR_LEN;
      pARP->protLen = sizeof(uint32_t);
      pARP->opCode = HTONS(kOpCode);

      UnpackMACAddress(pDevice->macAddress, pARP->sha);
      memcpy(pARP->tha, kpTargetMAC, ETH_ADDR_LEN);

      pARP->spa = kSenderIPv4;
      pARP->tpa = kTargetIPv4;

      /* Transmit the ARP packet */
      retVal = EthernetTransmitFrame(pBuffer,
                                     kpDstEthernetMAC,
                                     ETH_TYPE_ARP,
                                     true,
                                     false);
      if (retVal < 0)
      {
        KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to transmit ARP packet, error: %d", retVal);
        NetBufferFree(pBuffer);
      }
    }
    else
    {
      /* Free the buffer if we failed to push the ARP packet */
      NetBufferFree(pBuffer);
    }
  }
}

static void _ARPPeriodicTaskRoutine(void* pArg)
{
  S_ARPCacheEntry* pEntry;
  S_NetBuffer*     pPendingPkt;
  S_ARPRetryItem   retryList[ARP_MAX_RETRIES_PER_TICK];
  S_NetBuffer*     pDropListHead;
  uint32_t         retries;
  uint32_t         i;

  (void)pArg;

  KERNEL_DEBUG(ARP_DEBUG_ENABLED,
               MODULE_NAME,
               "Running ARP periodic task");

  retries = 0;
  pDropListHead = NULL;
  /* Walk the ARP cache and update the timers */
  SpinlockAcquire(&sARPCacheLock);
  for (i = 0; i < ARP_CACHE_SIZE; ++i)
  {
    pEntry = &spARPCache[i];
    if (pEntry->state != ARP_STATE_FREE)
    {
      /* Decrement the TTL */
      if (pEntry->ttlNs > ARP_RETRY_INTERVAL_NS)
      {
        pEntry->ttlNs -= ARP_RETRY_INTERVAL_NS;
      }
      else
      {
        pEntry->ttlNs = 0;
      }


      if (pEntry->ttlNs == 0)
      {
        KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "ARP cache entry %p for IP: %u.%u.%u.%u has expired",
                     pEntry,
                     pEntry->ipv4Address & 0xFF,
                     (pEntry->ipv4Address >> 8) & 0xFF,
                     (pEntry->ipv4Address >> 16) & 0xFF,
                     (pEntry->ipv4Address >> 24) & 0xFF);
        /* Handle state transitions */
        switch (pEntry->state)
        {
          case ARP_STATE_INCOMPLETE:
            if (pEntry->retries < ARP_MAX_RETRIES)
            {
              if (retries < ARP_MAX_RETRIES_PER_TICK)
              {
                retryList[retries].pDevice     = pEntry->pDevice;
                retryList[retries].senderIPv4  = pEntry->pDevice->ipv4Address;
                retryList[retries].ipv4Address = pEntry->ipv4Address;
                memcpy(retryList[retries].dstMAC, skBroadcastMAC, ETH_ADDR_LEN);
                ++retries;
                ++pEntry->retries;
                pEntry->ttlNs = ARP_RETRY_INTERVAL_NS;
              }
            }
            else
            {
              /* Detach pending packets to free outside the spinlock */
              while (pEntry->pPendingPktsHead != NULL)
              {
                pPendingPkt = pEntry->pPendingPktsHead;
                pEntry->pPendingPktsHead = pPendingPkt->pNext;
                pPendingPkt->pNext = pDropListHead;
                pDropListHead = pPendingPkt;
              }
              pEntry->pPendingPktsTail = NULL;
              pEntry->pendingPktCount = 0;
              pEntry->state = ARP_STATE_FREE;
            }
            break;
          case ARP_STATE_PROBE:
            if (pEntry->retries < ARP_MAX_RETRIES)
            {
              if (retries < ARP_MAX_RETRIES_PER_TICK)
              {
                retryList[retries].pDevice     = pEntry->pDevice;
                retryList[retries].senderIPv4  = pEntry->pDevice->ipv4Address;
                retryList[retries].ipv4Address = pEntry->ipv4Address;
                memcpy(retryList[retries].dstMAC,
                      pEntry->macAddress,
                      ETH_ADDR_LEN);
                ++retries;
                ++pEntry->retries;
                pEntry->ttlNs = ARP_RETRY_INTERVAL_NS;
              }
            }
            else
            {
              /* Unicast probes failed; evict so next TX triggers broadcast */
              pEntry->state = ARP_STATE_FREE;
            }
            break;
          case ARP_STATE_REACHABLE:
            pEntry->state = ARP_STATE_STALE;
            pEntry->ttlNs = ARP_STALE_TIMEOUT_NS;
            break;

          case ARP_STATE_STALE:
            pEntry->state = ARP_STATE_FREE;
            break;
          default:
            break;
        }
      }
    }
  }
  SpinlockRelease(&sARPCacheLock);

  while (pDropListHead != NULL)
  {
    pPendingPkt = pDropListHead;
    pDropListHead = pDropListHead->pNext;
    pPendingPkt->pNext = NULL;
    NetBufferFree(pPendingPkt);
  }

  if (retries > 0)
  {
    /* Send ARP requests for the entries that need to be retried */
    for (i = 0; i < retries; ++i)
    {
      _SendARPPacket(retryList[i].pDevice,
                     ARP_OP_REQUEST,
                     retryList[i].dstMAC,
                     skZeroMAC,
                     retryList[i].senderIPv4,
                     retryList[i].ipv4Address);
    }
  }
}

void ARPInit(void)
{
  size_t   allocSize;
  E_Return error;
  uint32_t i;

  /* Initialize the ARP table */
  allocSize = ALIGN_UP(sizeof(S_ARPCacheEntry) * ARP_CACHE_SIZE,
                       KERNEL_PAGE_SIZE);
  sARPCacheLock = SPINLOCK_INIT_VALUE;
  spARPCache = MemoryKernelAllocate(allocSize,
                                    MEMMGR_MAP_KERNEL |
                                    MEMMGR_MAP_RW,
                                    &error);
  ARP_ASSERT(error == NO_ERROR, "Failed to allocate ARP cache", error);
  for (i = 0; i < ARP_CACHE_SIZE; ++i)
  {
    spARPCache[i].state = ARP_STATE_FREE;
  }

  /* Initialize the ARP periodic task*/
  sARPPeriodicTaskHandler = NetManagerAddPeriodicTask(_ARPPeriodicTaskRoutine,
                                                      NULL,
                                                      ARP_RETRY_INTERVAL_NS,
                                                      0);
  ARP_ASSERT(sARPPeriodicTaskHandler != NULL,
             "Failed to add ARP periodic task",
             ERR_NO_MEMORY);

  KERNEL_DEBUG(ARP_DEBUG_ENABLED,
               MODULE_NAME,
               "ARP initialized with %u cache entries",
               ARP_CACHE_SIZE);
}

void ARPReceiveFrame(S_NetBuffer* pBuffer)
{
  S_ARPHeader*     pARP;
  bool             isValid;
  bool             isLocalHost;
  S_ARPCacheEntry* pEntry;
  S_NetBuffer*     pPendingPktList;
  S_NetBuffer*     pPendingPkt;
  ssize_t          retVal;
  uint8_t          senderMAC[ETH_ADDR_LEN];
  uint8_t          localMAC[ETH_ADDR_LEN];
  uint32_t         devIP;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Receiving ARP frame");
    pARP = (S_ARPHeader*)NetBufferPull(pBuffer, ARP_PACKET_LEN);
    if (pARP != NULL)
    {
      KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received ARP packet: opcode=%u, "
                   "sender IP=%u.%u.%u.%u, "
                   "target IP=%u.%u.%u.%u",
                   NTOHS(pARP->opCode),
                   pARP->spa & 0xFF,
                   (pARP->spa >> 8) & 0xFF,
                   (pARP->spa >> 16) & 0xFF,
                   (pARP->spa >> 24) & 0xFF,
                   pARP->tpa & 0xFF,
                   (pARP->tpa >> 8) & 0xFF,
                   (pARP->tpa >> 16) & 0xFF,
                   (pARP->tpa >> 24) & 0xFF);
      /* Process the ARP packet */
      if (NTOHS(pARP->hwType) == ARP_HRD_ETHERNET &&
          NTOHS(pARP->protocolType) == ARP_PRO_IPV4 &&
          pARP->hwLen == ETH_ADDR_LEN &&
          pARP->protLen == sizeof(uint32_t) &&
          (NTOHS(pARP->opCode) == ARP_OP_REQUEST ||
           NTOHS(pARP->opCode) == ARP_OP_REPLY) &&
          EthernetIsAddressMulticast(pARP->sha) == false &&
          memcmp(pARP->sha, skZeroMAC, ETH_ADDR_LEN) != 0 &&
          ((pARP->spa == IPV4_ADDR_ANY &&
            NTOHS(pARP->opCode) == ARP_OP_REQUEST) ||
           IPV4IsBroadcastOrMulticast(pBuffer->pDevice, pARP->spa) == false))
      {
        isValid = true;
      }
      else
      {
        isValid = false;
        KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Dropping invalid ARP packet");
      }

      if (isValid == true)
      {
        memcpy(senderMAC, pARP->sha, ETH_ADDR_LEN);
        devIP = pBuffer->pDevice->ipv4Address;
        UnpackMACAddress(pBuffer->pDevice->macAddress, localMAC);

        if (pARP->tpa != 0 && pARP->tpa == devIP)
        {
          KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "ARP packet is for the local host");
          isLocalHost = true;
        }
        else
        {
          KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "ARP packet is not for the local host");
          isLocalHost = false;
        }

        SpinlockAcquire(&sARPCacheLock);
        /* Update the ARP cache */
        pPendingPktList = NULL;
        if (devIP != IPV4_ADDR_ANY &&
            pARP->spa == devIP &&
            memcmp(senderMAC, localMAC, ETH_ADDR_LEN) != 0)
        {
          KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "IPv4 address conflict detected for device %s",
                       pBuffer->pDevice->pName);
        }
        else if (pARP->spa != 0 && pARP->spa != devIP)
        {
          pEntry = _ARPLookup(pARP->spa, pBuffer->pDevice);
          if (pEntry != NULL)
          {
            memcpy(pEntry->macAddress, pARP->sha, ETH_ADDR_LEN);
            pEntry->state = ARP_STATE_REACHABLE;
            pEntry->ttlNs = ARP_REACHABLE_TIMEOUT_NS;
            pEntry->retries = 0;

            /* Check if we had any pending packet for this IP */
            if (pEntry->pendingPktCount > 0)
            {
              pPendingPktList = pEntry->pPendingPktsHead;
              pEntry->pPendingPktsHead = NULL;
              pEntry->pPendingPktsTail = NULL;
              pEntry->pendingPktCount = 0;
            }
          }
          else if (isLocalHost == true ||
                   (devIP == IPV4_ADDR_ANY &&
                    NTOHS(pARP->opCode) == ARP_OP_REPLY &&
                    memcmp(pARP->tha, localMAC, ETH_ADDR_LEN) == 0))
          {
            /* Add a new entry to the ARP cache */
            pEntry = _ARPAddEntry(pARP->spa, senderMAC, pBuffer->pDevice);
            if (pEntry != NULL)
            {
              pEntry->state = ARP_STATE_REACHABLE;
              pEntry->ttlNs = ARP_REACHABLE_TIMEOUT_NS;
              pEntry->retries = 0;
            }
          }
        }
        SpinlockRelease(&sARPCacheLock);

        /* If we had any pending packets, send them now */
        while (pPendingPktList != NULL)
        {
          pPendingPkt = pPendingPktList;
          pPendingPktList = pPendingPktList->pNext;
          pPendingPkt->pNext = NULL;
          retVal = EthernetTransmitFrame(pPendingPkt,
                                         senderMAC,
                                         ETH_TYPE_IPV4,
                                         pPendingPktList == NULL,
                                         false);
          if (retVal < 0)
          {
            KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Failed to transmit pending packet, error: %d",
                         retVal);
            NetBufferFree(pPendingPkt);
          }
        }

        /* Reply to ARP request */
        if (isLocalHost == true && NTOHS(pARP->opCode) == ARP_OP_REQUEST)
        {
          KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Replying to ARP request for local host");
          _SendARPPacket(pBuffer->pDevice,
                         ARP_OP_REPLY,
                         senderMAC,
                         senderMAC,
                         devIP,
                         pARP->spa);
        }
      }
    }
    else
    {
      KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Dropping ARP frame: incomplete packet");
    }

    /* Free the buffer */
    NetBufferFree(pBuffer);
  }
  else
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping ARP frame: null buffer");
  }
}

ssize_t ARPResolveTransmitFrame(S_NetBuffer*   pBuffer,
                                const uint32_t kIPv4Address,
                                const bool     kIsLastOfBurst,
                                const bool     kIsBlocking)
{
  ssize_t          retVal;
  uint32_t         subNextBroad;
  S_ARPCacheEntry* pEntry;
  bool             sendRequest;
  ssize_t          packetLen;
  uint8_t          macAddress[ETH_ADDR_LEN];
  uint32_t         devIP;
  uint32_t         devNetmask;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Resolving ARP for IP: %u.%u.%u.%u",
                 kIPv4Address & 0xFF,
                 (kIPv4Address >> 8) & 0xFF,
                 (kIPv4Address >> 16) & 0xFF,
                 (kIPv4Address >> 24) & 0xFF);

    if (kIPv4Address == IPV4_ADDR_ANY)
    {
      return -EINVAL;
    }

    /* Loopback devices bypass ARP */
    if (pBuffer->pDevice->isLoopback == true)
    {
      packetLen = pBuffer->length;
      UnpackMACAddress(pBuffer->pDevice->macAddress, macAddress);
      retVal = EthernetTransmitFrame(pBuffer,
                                     macAddress,
                                     ETH_TYPE_IPV4,
                                     kIsLastOfBurst,
                                     kIsBlocking);
      return (retVal < 0) ? retVal : packetLen;
    }

    /* IPv4 multicast (224.0.0.0/4) maps directly to 01:00:5E:xx:yy:zz */
    if ((kIPv4Address & 0xF0U) == 0xE0U)
    {
      packetLen = pBuffer->length;
      macAddress[0] = 0x01U;
      macAddress[1] = 0x00U;
      macAddress[2] = 0x5EU;
      macAddress[3] = (uint8_t)((kIPv4Address >> 8) & 0x7FU);
      macAddress[4] = (uint8_t)((kIPv4Address >> 16) & 0xFFU);
      macAddress[5] = (uint8_t)((kIPv4Address >> 24) & 0xFFU);
      retVal = EthernetTransmitFrame(pBuffer,
                                     macAddress,
                                     ETH_TYPE_IPV4,
                                     kIsLastOfBurst,
                                     kIsBlocking);
      return (retVal < 0) ? retVal : packetLen;
    }

    /* Check for broadcast or subnet broadcast */
    devIP        = pBuffer->pDevice->ipv4Address;
    devNetmask   = pBuffer->pDevice->ipv4Netmask;
    subNextBroad = (devIP & devNetmask) | (~devNetmask);
    if (kIPv4Address != 0xFFFFFFFFU &&
        (devIP == IPV4_ADDR_ANY ||
         devNetmask == 0U ||
         devNetmask == 0xFFFFFFFFU ||
         devNetmask == 0xFEFFFFFFU ||
         kIPv4Address != subNextBroad))
    {
      sendRequest = false;

      /* Find an ARP entry for the destination IP */
      SpinlockAcquire(&sARPCacheLock);
      pEntry = _ARPLookup(kIPv4Address, pBuffer->pDevice);
      if (pEntry == NULL || pEntry->state == ARP_STATE_INCOMPLETE)
      {
        retVal = 0;
        /* If no entry is found or it's incomplete, we need to send an ARP
         * request
         */
        if (pEntry == NULL)
        {
          pEntry = _ARPAddEntry(kIPv4Address, skZeroMAC, pBuffer->pDevice);
          if (pEntry != NULL)
          {
            pEntry->state = ARP_STATE_INCOMPLETE;
            pEntry->ttlNs = ARP_RETRY_INTERVAL_NS;
            pEntry->retries = 0;
            sendRequest = true;
          }
          else
          {
            SpinlockRelease(&sARPCacheLock);
            retVal = -ENOBUFS;
          }
        }
        if (retVal == 0)
        {
          /* Queue the packet for later transmission */
          if (pEntry->pendingPktCount < ARP_MAX_PENDING_PKTS)
          {
            pBuffer->pNext = NULL;
            if (pEntry->pPendingPktsTail == NULL)
            {
              pEntry->pPendingPktsHead = pBuffer;
            }
            else
            {
              pEntry->pPendingPktsTail->pNext = pBuffer;
            }
            pEntry->pPendingPktsTail = pBuffer;
            ++pEntry->pendingPktCount;


            retVal = pBuffer->length;

            SpinlockRelease(&sARPCacheLock);

            if (sendRequest == true)
            {
              KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Sending ARP request for unresolved IP: "
                           "%u.%u.%u.%u",
                           kIPv4Address & 0xFF,
                           (kIPv4Address >> 8) & 0xFF,
                           (kIPv4Address >> 16) & 0xFF,
                           (kIPv4Address >> 24) & 0xFF);
              _SendARPPacket(pBuffer->pDevice,
                             ARP_OP_REQUEST,
                             skBroadcastMAC,
                             skZeroMAC,
                             devIP,
                             kIPv4Address);
            }

            KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Queued packet while resolving IP: "
                         "%u.%u.%u.%u",
                         kIPv4Address & 0xFF,
                         (kIPv4Address >> 8) & 0xFF,
                         (kIPv4Address >> 16) & 0xFF,
                         (kIPv4Address >> 24) & 0xFF);
          }
          else
          {
            SpinlockRelease(&sARPCacheLock);
            retVal = -ENOBUFS;
            KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Failed to queue packet for IP: %u.%u.%u.%u, "
                         "queue is full",
                         kIPv4Address & 0xFF,
                         (kIPv4Address >> 8) & 0xFF,
                         (kIPv4Address >> 16) & 0xFF,
                         (kIPv4Address >> 24) & 0xFF);
          }
        }
      }
      else
      {
        /* The entry was found, check if we need to update it */
        if (pEntry->state == ARP_STATE_STALE)
        {
          pEntry->state = ARP_STATE_PROBE;
          pEntry->ttlNs = ARP_RETRY_INTERVAL_NS;
          pEntry->retries = 1;
          sendRequest = true;
        }
        else
        {
          sendRequest = false;
        }
        memcpy(macAddress, pEntry->macAddress, ETH_ADDR_LEN);
        SpinlockRelease(&sARPCacheLock);

        if (sendRequest == true)
        {
          _SendARPPacket(pBuffer->pDevice,
                         ARP_OP_REQUEST,
                         macAddress,
                         skZeroMAC,
                         devIP,
                         kIPv4Address);
        }
        packetLen = pBuffer->length;
        retVal = EthernetTransmitFrame(pBuffer,
                                       macAddress,
                                       ETH_TYPE_IPV4,
                                       kIsLastOfBurst,
                                       kIsBlocking);
        retVal = (retVal < 0) ? retVal : packetLen;
        KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Transmitted resolved IPv4 frame for IP: "
                     "%u.%u.%u.%u, result=%d",
                     kIPv4Address & 0xFF,
                     (kIPv4Address >> 8) & 0xFF,
                     (kIPv4Address >> 16) & 0xFF,
                     (kIPv4Address >> 24) & 0xFF,
                     retVal);
      }
    }
    else
    {
      packetLen = pBuffer->length;
      /* Broadcast the packet*/
      retVal = EthernetTransmitFrame(pBuffer,
                                     skBroadcastMAC,
                                     ETH_TYPE_IPV4,
                                     kIsLastOfBurst,
                                     kIsBlocking);
      retVal = (retVal < 0) ? retVal : packetLen;
      KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Transmitted broadcast IPv4 frame, result=%d",
                   retVal);
    }
  }
  else
  {
    retVal = -EINVAL;
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to resolve ARP: null buffer");
  }

  return retVal;
}


void ARPProbe(S_NetworkDevice* pDevice, const uint32_t kIPv4Address)
{
  S_ARPCacheEntry* pEntry;

  if (pDevice != NULL && kIPv4Address != 0)
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Probing ARP for IP: %u.%u.%u.%u",
                 kIPv4Address & 0xFF,
                 (kIPv4Address >> 8) & 0xFF,
                 (kIPv4Address >> 16) & 0xFF,
                 (kIPv4Address >> 24) & 0xFF);

    SpinlockAcquire(&sARPCacheLock);
    pEntry = _ARPLookup(kIPv4Address, pDevice);
    if (pEntry != NULL && pEntry->pendingPktCount == 0U)
    {
      pEntry->state = ARP_STATE_FREE;
    }
    SpinlockRelease(&sARPCacheLock);

    _SendARPPacket(pDevice,
                   ARP_OP_REQUEST,
                   skBroadcastMAC,
                   skZeroMAC,
                   0,
                   kIPv4Address);
  }
  else
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Rejected ARP probe: invalid device or IPv4 address");
  }
}

void ARPAnnounce(S_NetworkDevice* pDevice, const uint32_t kIPv4Address)
{
  if (pDevice != NULL && kIPv4Address != 0)
  {
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Announcing ARP for IP: %u.%u.%u.%u",
                 kIPv4Address & 0xFF,
                 (kIPv4Address >> 8) & 0xFF,
                 (kIPv4Address >> 16) & 0xFF,
                 (kIPv4Address >> 24) & 0xFF);
    _SendARPPacket(pDevice,
                   ARP_OP_REQUEST,
                   skBroadcastMAC,
                   skZeroMAC,
                   kIPv4Address,
                   kIPv4Address);
  }
}

bool ARPResolveAddress(const S_NetworkDevice* kpDevice,
                       const uint32_t         kIPv4Address,
                       uint8_t                outMacAddress[ETH_ADDR_LEN])
{
  bool             retVal;
  uint32_t         subNextBroad;
  S_ARPCacheEntry* pEntry;
  bool             sendProbe;
  uint8_t          probeMAC[ETH_ADDR_LEN];
  uint32_t         devIP;
  uint32_t         devNetmask;

  retVal = false;
  if (kpDevice != NULL && outMacAddress != NULL)
  {
    if (kIPv4Address == IPV4_ADDR_ANY)
    {
      return false;
    }

    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Resolving ARP for IP: %u.%u.%u.%u",
                 kIPv4Address & 0xFF,
                 (kIPv4Address >> 8) & 0xFF,
                 (kIPv4Address >> 16) & 0xFF,
                 (kIPv4Address >> 24) & 0xFF);
    if (kpDevice->isLoopback == true)
    {
      UnpackMACAddress(kpDevice->macAddress, outMacAddress);
      return true;
    }

    if ((kIPv4Address & 0xF0U) == 0xE0U)
    {
      outMacAddress[0] = 0x01U;
      outMacAddress[1] = 0x00U;
      outMacAddress[2] = 0x5EU;
      outMacAddress[3] = (uint8_t)((kIPv4Address >> 8) & 0x7FU);
      outMacAddress[4] = (uint8_t)((kIPv4Address >> 16) & 0xFFU);
      outMacAddress[5] = (uint8_t)((kIPv4Address >> 24) & 0xFFU);
      return true;
    }

    /* Check for broadcast or subnet broadcast */
    devIP      = kpDevice->ipv4Address;
    devNetmask = kpDevice->ipv4Netmask;
    subNextBroad = (devIP & devNetmask) | (~devNetmask);
    if (kIPv4Address != 0xFFFFFFFFU &&
        (devIP == IPV4_ADDR_ANY ||
         devNetmask == 0U ||
         devNetmask == 0xFFFFFFFFU ||
         devNetmask == 0xFEFFFFFFU ||
         kIPv4Address != subNextBroad))
    {
      sendProbe = false;

      /* Find an ARP entry for the destination IP */
      SpinlockAcquire(&sARPCacheLock);
      pEntry = _ARPLookup(kIPv4Address, kpDevice);
      if (pEntry != NULL &&
          (pEntry->state == ARP_STATE_REACHABLE ||
           pEntry->state == ARP_STATE_STALE ||
           pEntry->state == ARP_STATE_PROBE))
      {
        if (pEntry->state == ARP_STATE_STALE)
        {
          pEntry->state = ARP_STATE_PROBE;
          pEntry->ttlNs = ARP_RETRY_INTERVAL_NS;
          pEntry->retries = 1;
          memcpy(probeMAC, pEntry->macAddress, ETH_ADDR_LEN);
          sendProbe = true;
        }

        retVal = true;
        memcpy(outMacAddress, pEntry->macAddress, ETH_ADDR_LEN);
      }
      else
      {
        retVal = false;
        KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Failed to resolve ARP: address not found");
      }
      SpinlockRelease(&sARPCacheLock);

      if (sendProbe == true)
      {
        _SendARPPacket((S_NetworkDevice*)kpDevice,
                        ARP_OP_REQUEST,
                        probeMAC,
                        skZeroMAC,
                        devIP,
                        kIPv4Address);
      }
    }
    else
    {
      memcpy(outMacAddress, skBroadcastMAC, ETH_ADDR_LEN);
      retVal = true;
    }
  }
  else
  {
    retVal = false;
    KERNEL_DEBUG(ARP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to resolve ARP: invalid device or output buffer");
  }

  return retVal;
}
/************************************ EOF *************************************/