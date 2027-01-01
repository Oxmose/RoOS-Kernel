/*******************************************************************************
 * @file UDP.c
 *
 * @see UDP.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 27/11/2026
 *
 * @version 1.0
 *
 * @brief UDP protocol manager.
 *
 * @details UDP protocol manager. The functions of this module allows to
 * abtract the use of the UDP protocol and its management. The UDP
 * protocol provides a simple interface to manage the UDP protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <ARP.h>
#include <CPU.h>
#include <ICMP.h>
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
#include <TimerManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <UDP.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "UDP"

/** @brief Maximum number of UDP endpoints. */
#define UDP_MAX_ENDPOINTS 1024U
static_assert((UDP_MAX_ENDPOINTS % 64U) == 0U,
              "UDP_MAX_ENDPOINTS must be a multiple of 64");

/** @brief Maximum total size of received UDP datagrams per endpoint. */
#define UDP_MAX_RX_QUEUE_BYTES (128U * 1024U)
/** @brief Number of hash buckets (must be a power of 2). */
#define UDP_HASH_BUCKET_COUNT 64U
/** @brief Hash bucket bitmask. */
#define UDP_HASH_MASK (UDP_HASH_BUCKET_COUNT - 1U)

/** @brief Maximum number of UDP packets to send in a single batch. */
#define UDP_MAX_BATCH_SIZE 64U

/** @brief Ephemeral port range start for UDP. */
#define UDP_EPHEMERAL_PORT_START 49152U
/** @brief Ephemeral port range end for UDP. */
#define UDP_EPHEMERAL_PORT_END 65535U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief The match score for a UDP endpoint. */
typedef enum
{
  /** @brief No match found. */
  MATCH_SCORE_NONE = 0,
  /** @brief Wildcard match found, but not connected. */
  MATCH_SCORE_WILDCARD_DISCONNECTED = 1,
  /** @brief Wildcard match found and connected. */
  MATCH_SCORE_WILDCARD_CONNECTED = 2,
  /** @brief Exact match found, but not connected. */
  MATCH_SCORE_IP_DISCONNECTED = 3,
  /** @brief Exact match found and connected. */
  MATCH_SCORE_IP_CONNECTED = 4
} E_MatchScore;

/** @brief UDP header structure. */
typedef struct
{
  /** @brief Source port number. */
  uint16_t srcPort;
  /** @brief Destination port number. */
  uint16_t dstPort;
  /** @brief Length of the UDP datagram (header + payload). */
  uint16_t length;
  /** @brief Checksum for error-checking of the header and payload. */
  uint16_t checksum;
} __attribute__((packed)) S_UDPHeader;

/** @brief UDP batch route cache structure. */
typedef struct
{
  /** @brief Flag indicating if the cache entry is valid. */
  bool valid;
  /** @brief Destination IPv4 address (network byte order). */
  uint32_t dstIp;
  /** @brief Pointer to the network device to use for sending packets. */
  S_NetworkDevice* pTxDevice;
  /** @brief Next hop MAC address for the destination. */
  uint8_t nextHopMAC[ETH_ADDR_LEN];
} S_UDPBatchRouteCache;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the UDP driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the UDP driver to ensure correctness of
 * execution. Due to the critical nature of the UDP driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define UDP_ASSERT(COND, MSG, ERROR) {                   \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Hash a UDP port number to determine its corresponding hash bucket.
 *
 * @details This function computes the hash bucket index for a given UDP
 * port number. The hash is calculated using a simple modulo operation based
 * on the total number of hash buckets defined for the UDP protocol manager.
 *
 * @param[in] kPort The UDP port number to hash (in host byte order).
 *
 * @return The index of the hash bucket corresponding to the given port number.
 */
static uint16_t _HashPort(const uint16_t kPort);

/**
 * @brief Check if a given UDP port is already in use for a specific local
 * IP address and network device.
 *
 * @details This function checks the global UDP endpoint table to determine
 * if the specified local port is already bound to an existing UDP endpoint
 * for the given local IP address and network device. It ensures that no
 * two endpoints can bind to the same port on the same device.
 *
 * @param[in] kLocalIPAddress The local IP address to check.
 * @param[in] kLocalPort The local UDP port number to check.
 * @param[in] pDevice Pointer to the network device associated with the
 * endpoint.
 *
 * @return true if the port is already in use, false otherwise.
 */
static bool _IsPortUsed(const uint32_t         kLocalIPAddress,
                        const uint16_t         kLocalPort,
                        const S_NetworkDevice* pDevice);

/**
 * @brief Allocate an ephemeral UDP port for a specific local IP address and
 * network device.
 *
 * @details This function allocates an available ephemeral UDP port for the
 * given local IP address and network device. It ensures that the allocated port
 * is not already in use by another endpoint. On non-zero return, the caller
 * holds sUdpBucketLocks[_HashPort(allocatedPort)].
 *
 * @param[in] kLocalIPAddress The local IP address for which to allocate a port.
 * @param[in] pDevice Pointer to the network device associated with the
 * endpoint.
 *
 * @return The allocated ephemeral UDP port number, or 0 if no port is
 * available.
 */
static uint16_t _AllocateEphemeralPort(const uint32_t         kLocalIPAddress,
                                       const S_NetworkDevice* pDevice);

/**
 * @brief Bind a UDP endpoint to a specific local IP address, port, and
 * network device.
 *
 * @details This function binds the specified UDP endpoint to the given local
 * IP address, port number, and network device. It updates the global UDP
 * endpoint table to reflect the new binding.
 *
 * @param[in, out] pEndpoint Pointer to the UDP endpoint to bind.
 * @param[in] pDevice Pointer to the network device associated with the
 * endpoint.
 * @param[in] kLocalIPAddress The local IP address to bind the endpoint to.
 * @param[in] kLocalPort The local UDP port number to bind the endpoint to.
 *
 * @return 0 on success, or a negative error code on failure (e.g., if the
 * port is already in use).
 */
static int32_t _BindUDPEndPoint(S_UDPEndpoint*   pEndpoint,
                                S_NetworkDevice* pDevice,
                                const uint32_t   kLocalIPAddress,
                                const uint16_t   kLocalPort);

/**
 * @brief Unbind a UDP endpoint from its local IP address, port, and network
 * device.
 *
 * @details This function unbinds the specified UDP endpoint from its current
 * local IP address, port number, and network device. It removes the endpoint
 * from the global UDP endpoint table and marks it as unbound.
 *
 * @param[in, out] pEndpoint Pointer to the UDP endpoint to unbind.
 */
static void _UnbindUDPEndpoint(S_UDPEndpoint* pEndpoint);

/**
 * @brief Find a UDP endpoint by its local and remote addresses and port numbers.
 *
 * @details This function searches the global UDP endpoint table for an endpoint
 * that matches the specified local and remote addresses and port numbers.
 *
 * @param[in] kLocalIPAddress The local IP address to search for.
 * @param[in] kLocalPort The local UDP port number to search for.
 * @param[in] kRemoteIPAddress The remote IP address to search for.
 * @param[in] kRemotePort The remote UDP port number to search for.
 * @param[in] pDevice Pointer to the network device to search for.
 *
 * @return A pointer to the found UDP endpoint, or NULL if not found.
 */
static S_UDPEndpoint* _FindRXUDPEndpoint(const uint32_t         kLocalIPAddress,
                                         const uint16_t         kLocalPort,
                                         const uint32_t         kRemoteIPAddress,
                                         const uint16_t         kRemotePort,
                                         const S_NetworkDevice* pDevice);

/**
 * @brief Get a received UDP datagram from the endpoint's receive queue.
 *
 * @details This function retrieves a received UDP datagram from the specified
 * endpoint's receive queue. It copies the datagram data into the provided
 * buffer and returns the source address information.
 *
 * @param[in, out] pEndpoint Pointer to the UDP endpoint to retrieve the
 * datagram from.
 * @param[out] pBuffer Pointer to the buffer where the datagram data will be
 * copied.
 * @param[in] kBufferLength Length of the provided buffer in bytes.
 * @param[out] pSrcIPAddress Pointer to store the source IP address of the
 * received datagram.
 * @param[out] pSrcPort Pointer to store the source port number of the
 * received datagram.
 *
 * @return The number of bytes copied into the buffer on success, or a negative
 * error code on failure (e.g., if no datagrams are available).
 */
static ssize_t _UDPGetDatagram(S_UDPEndpoint* pEndpoint,
                               uint8_t*       pBuffer,
                               const size_t   kBufferLength,
                               uint32_t*      pSrcIPAddress,
                               uint16_t*      pSrcPort);

/**
 * @brief Map an ICMP error type and code to a corresponding errno value.
 *
 * @details This function maps the provided ICMP error type and code to a
 * corresponding errno value that can be used by the UDP protocol manager to
 * indicate the nature of the error encountered during communication.
 *
 * @param[in] kIcmpType The ICMP error type.
 * @param[in] kIcmpCode The ICMP error code.
 *
 * @return The corresponding errno value for the given ICMP error, or a
 * default error code if no specific mapping exists.
 */
static int32_t _UDPMapICMPErrorToErrno(const uint8_t kIcmpType,
                                       const uint8_t kIcmpCode);

/**
 * @brief Create a UDP handle from an index and generation number.
 *
 * @details This function constructs a UDP handle by combining the provided
 * index and generation number. The handle can be used to reference a specific
 * UDP endpoint in the global endpoint table.
 *
 * @param[in] kIndex The index of the UDP endpoint in the global table.
 * @param[in] kGeneration The generation number of the UDP endpoint.
 *
 * @return The constructed UDP handle.
 */
static inline T_UDPHandle _MakeUDPHandle(const uint32_t kIndex,
                                         const uint32_t kGeneration);

/**
 * @brief Acquire a UDP endpoint based on its handle.
 *
 * @details This function retrieves the UDP endpoint associated with the
 * provided handle. It checks the validity of the handle and ensures that the
 * endpoint is still active before returning it.
 *
 * @param[in] kHandle The UDP handle of the endpoint to acquire.
 *
 * @return A pointer to the acquired UDP endpoint, or NULL if the handle is
 * invalid or the endpoint is no longer active.
 */
static S_UDPEndpoint* _UDPAcquireEndpoint(const T_UDPHandle kHandle);

/**
 * @brief Acquire a UDP endpoint for closing based on its handle.
 *
 * @details This function retrieves the UDP endpoint associated with the
 * provided handle and prepares it for closure. It ensures that the endpoint
 * is valid and can be safely closed.
 *
 * @param[in] kHandle The UDP handle of the endpoint to acquire for closing.
 *
 * @return A pointer to the UDP endpoint to be closed, or NULL if the handle
 * is invalid or the endpoint cannot be acquired.
 */
static S_UDPEndpoint* _UDPAcquireEndpointForClose(const T_UDPHandle kHandle);

/**
 * @brief Reference a UDP endpoint to prevent it from being freed.
 *
 * @details This function increments the reference count of the specified UDP
 * endpoint, indicating that it is currently in use and should not be freed.
 *
 * @param[in, out] pEndpoint Pointer to the UDP endpoint to reference.
 */
static void _UDPReferenceEndpoint(S_UDPEndpoint* pEndpoint);

/**
 * @brief Release a UDP endpoint, potentially freeing it if no longer in use.
 *
 * @details This function decrements the reference count of the specified UDP
 * endpoint. If the reference count reaches zero, the endpoint is freed and
 * returned to the pool of available endpoints.
 *
 * @param[in, out] pEndpoint Pointer to the UDP endpoint to release.
 */
static void _UDPReleaseEndpoint(S_UDPEndpoint* pEndpoint);

/**
 * @brief Transmit a single UDP packet to a specified remote address and port.
 *
 * @details This function sends a single UDP packet from the specified endpoint
 * to the given remote IP address and port. It handles the construction of the
 * UDP header, checksum calculation, and transmission through the associated
 * network device.
 *
 * @param[in] pEndpoint Pointer to the UDP endpoint to send from.
 * @param[in] pDevice Pointer to the network device to use for transmission.
 * @param[in] kpData Pointer to the data buffer containing the payload to send.
 * @param[in] kDataLength Length of the data buffer in bytes.
 * @param[in] kRemoteIPAddress The remote IP address to send the packet to.
 * @param[in] kRemotePort The remote UDP port number to send the packet to.
 * @param[in] kIsLast Flag indicating if this is the last packet in a batch.
 * @param[in] kIsBlocking Flag indicating if the operation should block until
 * completion.
 * @param[in, out] pRouteCache Pointer to a route cache structure for optimizing
 * repeated transmissions to the same destination. Can be NULL if not used.
 *
 * @return The number of bytes sent on success, or a negative error code on
 * failure (e.g., if transmission fails).
 */
static ssize_t _TxOnePacket(S_UDPEndpoint*        pEndpoint,
                            S_NetworkDevice*      pDevice,
                            const uint8_t*        kpData,
                            const size_t          kDataLength,
                            const uint32_t        kRemoteIPAddress,
                            const uint16_t        kRemotePort,
                            const bool            kIsLast,
                            const bool            kIsBlocking,
                            S_UDPBatchRouteCache* pRouteCache);

/**
 * @brief Calculate the partial checksum for the UDP pseudo-header.
 *
 * @details This function computes the partial checksum for the UDP
 * pseudo-header, which includes the source and destination IP addresses,
 * protocol number, and UDP length. The result is used in the final checksum
 * calculation for UDP packets.
 *
 * @param[in] kSrcIP The source IP address (in host byte order).
 * @param[in] kDstIP The destination IP address (in host byte order).
 * @param[in] kUdpLenNBO The length of the UDP datagram (in network byte order).
 *
 * @return The computed partial checksum for the UDP pseudo-header.
 */
static inline uint16_t _UDPPseudoHeaderPartialSum(const uint32_t kSrcIP,
                                                  const uint32_t kDstIP,
                                                  const uint16_t kUdpLenNBO);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Hash table of bound UDP endpoints indexed by localPort. */
static S_UDPEndpoint* spUdpHashBuckets[UDP_HASH_BUCKET_COUNT] = {NULL};
/** @brief Per-bucket spinlocks protecting spUdpHashBuckets. */
static T_Spinlock sUdpBucketLocks[UDP_HASH_BUCKET_COUNT];
/** @brief Spinlock protecting ephemeral port allocation. */
static T_Spinlock sEphemeralPortLock = SPINLOCK_INIT_VALUE;
/** @brief Next candidate ephemeral port (host byte order). */
static uint16_t sNextEphemeralPort = UDP_EPHEMERAL_PORT_START;
/** @brief Pool of UDP endpoints. */
static S_UDPEndpoint* spUDPEnpointPool;
/** @brief Bitmap to track used UDP endpoints in the pool. */
static uint64_t sUDPEnpointPoolMap[(UDP_MAX_ENDPOINTS + 63U) / 64U];
/** @brief Spinlock to protect access to the UDP endpoint pool. */
static T_Spinlock sUDPEnpointPoolLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static uint16_t _HashPort(const uint16_t kPort)
{
  return (uint32_t)kPort & UDP_HASH_MASK;
}

static bool _IsPortUsed(const uint32_t         kLocalIPAddress,
                        const uint16_t         kLocalPort,
                        const S_NetworkDevice* pDevice)
{
  bool           isUsed;
  S_UDPEndpoint* pEndpoint;
  uint16_t       hashIndex;

  isUsed    = false;
  hashIndex = _HashPort(kLocalPort);

  pEndpoint = spUdpHashBuckets[hashIndex];
  while (pEndpoint != NULL)
  {
    if (pEndpoint->localPort == kLocalPort &&
        (pEndpoint->pDevice == NULL || pDevice == NULL || pEndpoint->pDevice == pDevice) &&
        (pEndpoint->localIPAddress == kLocalIPAddress ||
         pEndpoint->localIPAddress == IPV4_ADDR_ANY ||
         kLocalIPAddress == IPV4_ADDR_ANY))
    {
      isUsed = true;
      break;
    }
    pEndpoint = pEndpoint->pNext;
  }

  return isUsed;
}

static uint16_t _AllocateEphemeralPort(const uint32_t         kLocalIPAddress,
                                       const S_NetworkDevice* pDevice)
{
  uint16_t allocatedPort;
  uint16_t startPort;
  bool     inUse;
  uint16_t hashIndex;

  startPort     = sNextEphemeralPort;
  allocatedPort = 0;

  do
  {
    hashIndex = _HashPort(sNextEphemeralPort);
    SpinlockAcquire(&sUdpBucketLocks[hashIndex]);
    inUse = _IsPortUsed(kLocalIPAddress, sNextEphemeralPort, pDevice);

    if (inUse == false)
    {
      allocatedPort = sNextEphemeralPort;
      if (sNextEphemeralPort == UDP_EPHEMERAL_PORT_END)
      {
        sNextEphemeralPort = UDP_EPHEMERAL_PORT_START;
      }
      else
      {
        ++sNextEphemeralPort;
      }
      break;
    }
    SpinlockRelease(&sUdpBucketLocks[hashIndex]);

    if (sNextEphemeralPort == UDP_EPHEMERAL_PORT_END)
    {
      sNextEphemeralPort = UDP_EPHEMERAL_PORT_START;
    }
    else
    {
      ++sNextEphemeralPort;
    }
  } while (sNextEphemeralPort != startPort);


  return allocatedPort;
}

static int32_t _BindUDPEndPoint(S_UDPEndpoint*   pEndpoint,
                                S_NetworkDevice* pDevice,
                                const uint32_t   kLocalIPAddress,
                                const uint16_t   kLocalPort)
{
  uint16_t hashIndex;
  uint16_t selectedPort;
  int32_t  retVal;

  if (kLocalPort == 0U)
  {
    SpinlockAcquire(&sEphemeralPortLock);
    selectedPort = _AllocateEphemeralPort(kLocalIPAddress, pDevice);
    if (selectedPort == 0U)
    {
      SpinlockRelease(&sEphemeralPortLock);
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to allocate an ephemeral UDP port for binding: "
                   "localIP=%u.%u.%u.%u",
                   kLocalIPAddress & 0xFF,
                   (kLocalIPAddress >> 8) & 0xFF,
                   (kLocalIPAddress >> 16) & 0xFF,
                   (kLocalIPAddress >> 24) & 0xFF);
      return -EADDRNOTAVAIL;
    }
    hashIndex = _HashPort(selectedPort);
    SpinlockRelease(&sEphemeralPortLock);
  }
  else
  {
    selectedPort = kLocalPort;
    hashIndex    = _HashPort(selectedPort);
    SpinlockAcquire(&sUdpBucketLocks[hashIndex]);
  }

  SpinlockAcquire(&pEndpoint->lock);

  /* Re-check isBound atomically under both locks to prevent double-bind */
  if (pEndpoint->isBound == false && pEndpoint->closing == false)
  {
    if (_IsPortUsed(kLocalIPAddress, selectedPort, pDevice) == false)
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Binding UDP endpoint: localPort=%u, localIP=%u.%u.%u.%u",
                   selectedPort,
                   kLocalIPAddress & 0xFF,
                   (kLocalIPAddress >> 8) & 0xFF,
                   (kLocalIPAddress >> 16) & 0xFF,
                   (kLocalIPAddress >> 24) & 0xFF);

      /* Bind the endpoint */
      pEndpoint->localIPAddress = kLocalIPAddress;
      pEndpoint->localPort      = selectedPort;
      pEndpoint->pDevice        = pDevice;

      /* Add the endpoint to the hash table */
      pEndpoint->pNext = spUdpHashBuckets[hashIndex];
      pEndpoint->pPrev = NULL;
      if (spUdpHashBuckets[hashIndex] != NULL)
      {
        spUdpHashBuckets[hashIndex]->pPrev = pEndpoint;
      }
      spUdpHashBuckets[hashIndex] = pEndpoint;

      pEndpoint->isBound = true;
      retVal = 0;
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Attempted to bind a UDP endpoint to an already used port: "
                   "localPort=%u, localIP=%u.%u.%u.%u",
                   selectedPort,
                   kLocalIPAddress & 0xFF,
                   (kLocalIPAddress >> 8) & 0xFF,
                   (kLocalIPAddress >> 16) & 0xFF,
                   (kLocalIPAddress >> 24) & 0xFF);
      retVal = -EADDRINUSE;
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Attempted to bind an already bound UDP endpoint: "
                 "localPort=%u, localIP=%u.%u.%u.%u",
                 pEndpoint->localPort,
                 pEndpoint->localIPAddress & 0xFF,
                 (pEndpoint->localIPAddress >> 8) & 0xFF,
                 (pEndpoint->localIPAddress >> 16) & 0xFF,
                 (pEndpoint->localIPAddress >> 24) & 0xFF);
    retVal = -EINVAL;
  }
  SpinlockRelease(&pEndpoint->lock);
  SpinlockRelease(&sUdpBucketLocks[hashIndex]);

  return retVal;
}

static void _UnbindUDPEndpoint(S_UDPEndpoint* pEndpoint)
{
  uint16_t hashIndex;

  SpinlockAcquire(&pEndpoint->lock);
  hashIndex = _HashPort(pEndpoint->localPort);
  SpinlockRelease(&pEndpoint->lock);
  SpinlockAcquire(&sUdpBucketLocks[hashIndex]);
  SpinlockAcquire(&pEndpoint->lock);

  if (pEndpoint->isBound == true)
  {
    /* Remove the endpoint from the hash table */
    if (pEndpoint->pPrev != NULL)
    {
      pEndpoint->pPrev->pNext = pEndpoint->pNext;
    }
    else
    {
      spUdpHashBuckets[hashIndex] = pEndpoint->pNext;
    }
    if (pEndpoint->pNext != NULL)
    {
      pEndpoint->pNext->pPrev = pEndpoint->pPrev;
    }

    pEndpoint->pNext = NULL;
    pEndpoint->pPrev = NULL;
    pEndpoint->isBound = false;

    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Unbound UDP endpoint: localPort=%u, localIP=%u.%u.%u.%u",
                 pEndpoint->localPort,
                 pEndpoint->localIPAddress & 0xFF,
                 (pEndpoint->localIPAddress >> 8) & 0xFF,
                 (pEndpoint->localIPAddress >> 16) & 0xFF,
                 (pEndpoint->localIPAddress >> 24) & 0xFF);

  }
  SpinlockRelease(&pEndpoint->lock);
  SpinlockRelease(&sUdpBucketLocks[hashIndex]);
}

static S_UDPEndpoint* _FindRXUDPEndpoint(const uint32_t         kSrcIPAddress,
                                         const uint16_t         kSrcPort,
                                         const uint32_t         kDstIPAddress,
                                         const uint16_t         kRDstPort,
                                         const S_NetworkDevice* pDevice)
{
  S_UDPEndpoint* pEndpoint;
  S_UDPEndpoint* pBestMatchEndpoint;
  uint16_t       hashIndex;
  E_MatchScore   matchScore;
  E_MatchScore   bestMatchScore;
  bool           isMatch;
  bool           isExactMatch;
  bool           isConnectedMatch;

  pEndpoint          = NULL;
  pBestMatchEndpoint = NULL;
  bestMatchScore     = MATCH_SCORE_NONE;

  KERNEL_DEBUG(UDP_DEBUG_ENABLED,
               MODULE_NAME,
               "Searching for UDP endpoint: srcPort=%u, dstPort=%u, "
               "srcIP=%u.%u.%u.%u, dstIP=%u.%u.%u.%u",
               kSrcPort,
               kRDstPort,
               kSrcIPAddress & 0xFF,
               (kSrcIPAddress >> 8) & 0xFF,
               (kSrcIPAddress >> 16) & 0xFF,
               (kSrcIPAddress >> 24) & 0xFF,
               kDstIPAddress & 0xFF,
               (kDstIPAddress >> 8) & 0xFF,
               (kDstIPAddress >> 16) & 0xFF,
                (kDstIPAddress >> 24) & 0xFF);

  hashIndex = _HashPort(kRDstPort);
  pEndpoint = spUdpHashBuckets[hashIndex];
  while (pEndpoint != NULL)
  {
    /* Skip endpoints that don't match the local port or device */
    if (pEndpoint->localPort != kRDstPort ||
        (pEndpoint->pDevice != NULL && pEndpoint->pDevice != pDevice))
    {
      pEndpoint = pEndpoint->pNext;
      continue;
    }

    /* CHeck local match */
    isExactMatch = pEndpoint->localIPAddress == kDstIPAddress;
    isMatch = isExactMatch || pEndpoint->localIPAddress == IPV4_ADDR_ANY;

    /* Check for remote match */
    isConnectedMatch = pEndpoint->remoteIPAddress != IPV4_ADDR_ANY &&
                       pEndpoint->remotePort != 0U &&
                       pEndpoint->remotePort == kSrcPort &&
                       pEndpoint->remoteIPAddress == kSrcIPAddress;
    isMatch &= isConnectedMatch || pEndpoint->remoteIPAddress == IPV4_ADDR_ANY;

    if (isMatch == true)
    {
      /* Exact IP match */
      if (isExactMatch == true)
      {
        if (isConnectedMatch == true)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Exact match found for UDP endpoint: %p",
                       pEndpoint);
          pBestMatchEndpoint = pEndpoint;
          break;
        }
        else
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Exact match found for UDP endpoint (not connected): %p",
                       pEndpoint);
          matchScore = MATCH_SCORE_IP_DISCONNECTED;
        }
      }
      else
      {
        if (isConnectedMatch == true)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Wildcard match found for UDP endpoint (connected): %p",
                       pEndpoint);
          matchScore = MATCH_SCORE_WILDCARD_CONNECTED;
        }
        else
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Wildcard match found for UDP endpoint (not connected):"
                       " %p",
                       pEndpoint);
          matchScore = MATCH_SCORE_WILDCARD_DISCONNECTED;
        }
      }

      if (matchScore > bestMatchScore)
      {
        bestMatchScore = matchScore;
        pBestMatchEndpoint = pEndpoint;
      }
    }
    pEndpoint = pEndpoint->pNext;
  }

  KERNEL_DEBUG(UDP_DEBUG_ENABLED,
               MODULE_NAME,
               "Best match UDP endpoint: %p, matchScore=%d",
               pBestMatchEndpoint,
               bestMatchScore);

  return pBestMatchEndpoint;
}

static ssize_t _UDPGetDatagram(S_UDPEndpoint* pEndpoint,
                               uint8_t*       pBuffer,
                               const size_t   kBufferLength,
                               uint32_t*      pSrcIPAddress,
                               uint16_t*      pSrcPort)
{
  ssize_t        retVal;
  S_UDPDatagram* pDatagram;
  S_NetBuffer*   pBufferToFree;


  pBufferToFree = NULL;
  SpinlockAcquire(&pEndpoint->lock);

  if (pEndpoint->closing == false)
  {
    if (pEndpoint->rxDatagramCount > 0)
    {
      pDatagram = &pEndpoint->rxDatagrams[pEndpoint->rxDatagramHeadIndex];
      retVal = MIN(kBufferLength, pDatagram->pBuffer->length);

      pBufferToFree = pDatagram->pBuffer;
      if (pSrcIPAddress != NULL)
      {
        *pSrcIPAddress = pDatagram->srcIp;
      }
      if (pSrcPort != NULL)
      {
        *pSrcPort = pDatagram->srcPort;
      }

      /* Update the datagram queue */
      pEndpoint->rxDatagramHeadIndex = (pEndpoint->rxDatagramHeadIndex + 1) %
                                        UDP_MAX_RX_DATAGRAMS;
      --pEndpoint->rxDatagramCount;
      pEndpoint->rxDatagramTotalLength -= pDatagram->pBuffer->length;
    }
    else
    {
      if (pEndpoint->pendingError != 0)
      {
        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Pending ICMP error for UDP endpoint: "
                     "pEndpoint=%p, pendingError=%d",
                     pEndpoint,
                     pEndpoint->pendingError);
        retVal = pEndpoint->pendingError;
        pEndpoint->pendingError = 0;
      }
      else
      {
        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "No pending UDP datagrams to receive");
        retVal = -EAGAIN;
      }
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Attempted to receive from a closing UDP endpoint: "
                 "pEndpoint=%p",
                 pEndpoint);
    retVal = -EINTR;
  }
  SpinlockRelease(&pEndpoint->lock);

  if (retVal >= 0)
  {
    if (retVal > 0)
    {
      /* Copy the data to the user buffer */
      memcpy(pBuffer, pBufferToFree->pData, (size_t)retVal);
    }

    /* Free the network buffer */
    NetBufferFree(pBufferToFree);
  }

  return retVal;
}

static int32_t _UDPMapICMPErrorToErrno(const uint8_t kIcmpType,
                                       const uint8_t kIcmpCode)
{
  int32_t mappedErr;

  switch (kIcmpType)
  {
    case ICMP_TYPE_DEST_UNREACHABLE:
      switch (kIcmpCode)
      {
        case ICMP_CODE_NET_UNREACHABLE:
          mappedErr = -ENETUNREACH;
          break;
        case ICMP_CODE_HOST_UNREACHABLE:
          mappedErr = -EHOSTUNREACH;
          break;
        case ICMP_CODE_PROTO_UNREACHABLE:
          mappedErr = -ENOPROTOOPT;
          break;
        case ICMP_CODE_PORT_UNREACHABLE:
          mappedErr = -ECONNREFUSED;
          break;
        case ICMP_CODE_FRAG_NEEDED:
          mappedErr = -EMSGSIZE;
          break;
        default:
          mappedErr = -EHOSTUNREACH;
          break;
      }
      break;

    case ICMP_TYPE_TIME_EXCEEDED:
      mappedErr = -ETIMEDOUT;
      break;

    case ICMP_TYPE_PARAMETER_PROBLEM:
      mappedErr = -EPROTO;
      break;

    default:
      mappedErr = -EIO;
      break;
  }

  return mappedErr;
}

static inline T_UDPHandle _MakeUDPHandle(const uint32_t kIndex,
                                         const uint32_t kGeneration)
{
  return ((uint64_t)kGeneration << 32) | (uint64_t)kIndex;
}

static S_UDPEndpoint* _UDPAcquireEndpoint(const T_UDPHandle kHandle)
{
  uint32_t       index;
  uint32_t       generation;
  S_UDPEndpoint* pEndpoint;

  if (kHandle == UDP_INVALID_HANDLE)
  {
    return NULL;
  }

  index      = (uint32_t)(kHandle & 0xFFFFFFFFULL);
  generation = (uint32_t)(kHandle >> 32);

  if (index >= UDP_MAX_ENDPOINTS)
  {
    return NULL;
  }

  pEndpoint = &spUDPEnpointPool[index];

  SpinlockAcquire(&pEndpoint->lock);
  if (pEndpoint->generation == generation &&
      pEndpoint->closing == false &&
      pEndpoint->refCount > 0U)
  {
    ++pEndpoint->refCount;
  }
  else
  {
    SpinlockRelease(&pEndpoint->lock);
    pEndpoint = NULL;
  }

  if (pEndpoint != NULL)
  {
    SpinlockRelease(&pEndpoint->lock);
  }

  return pEndpoint;
}

static S_UDPEndpoint* _UDPAcquireEndpointForClose(const T_UDPHandle kHandle)
{
  uint32_t       index;
  uint32_t       generation;
  S_UDPEndpoint* pEndpoint;

  if (kHandle == UDP_INVALID_HANDLE)
  {
    return NULL;
  }

  index      = (uint32_t)(kHandle & 0xFFFFFFFFULL);
  generation = (uint32_t)(kHandle >> 32);

  if (index >= UDP_MAX_ENDPOINTS)
  {
    return NULL;
  }

  pEndpoint = &spUDPEnpointPool[index];

  SpinlockAcquire(&pEndpoint->lock);
  if (pEndpoint->generation == generation &&
      pEndpoint->closing == false &&
      pEndpoint->refCount > 0U)
  {
    /* Atomically mark closing so concurrent/duplicate UDPClose calls fail */
    pEndpoint->closing = true;
  }
  else
  {
    SpinlockRelease(&pEndpoint->lock);
    pEndpoint = NULL;
  }

  if (pEndpoint != NULL)
  {
    SpinlockRelease(&pEndpoint->lock);
  }

  return pEndpoint;
}

static void _UDPReferenceEndpoint(S_UDPEndpoint* pEndpoint)
{
  ++pEndpoint->refCount;
}

static void _UDPReleaseEndpoint(S_UDPEndpoint* pEndpoint)
{
  bool     shouldFree;
  E_Return error;
  uint32_t index;

  SpinlockAcquire(&pEndpoint->lock);

  UDP_ASSERT(pEndpoint->refCount > 0,
             "UDP endpoint refCount underflow",
             ERR_INVALID_PARAMETER);

  --pEndpoint->refCount;
  shouldFree = (pEndpoint->refCount == 0 && pEndpoint->closing == true);

  if (shouldFree == true)
  {
    /* Bump generation while still holding pEndpoint->lock before pool return */
    ++pEndpoint->generation;
    if (pEndpoint->generation == 0U)
    {
      pEndpoint->generation = 1U;
    }
  }

  SpinlockRelease(&pEndpoint->lock);

  if (shouldFree == true)
  {
    error = KernelSemaphoreDestroy(&pEndpoint->rxSemaphore);
    UDP_ASSERT(error == NO_ERROR,
               "Failed to destroy semaphore for UDP endpoint",
               error);

    SpinlockAcquire(&sUDPEnpointPoolLock);
    index = ((uintptr_t)pEndpoint - (uintptr_t)spUDPEnpointPool) /
            sizeof(S_UDPEndpoint);
    sUDPEnpointPoolMap[index / 64U] |= (1ULL << (index % 64ULL));
    SpinlockRelease(&sUDPEnpointPoolLock);
  }
}

static ssize_t _TxOnePacket(S_UDPEndpoint*        pEndpoint,
                            S_NetworkDevice*      pDevice,
                            const uint8_t*        kpData,
                            const size_t          kDataLength,
                            const uint32_t        kRemoteIPAddress,
                            const uint16_t        kRemotePort,
                            const bool            kIsLast,
                            const bool            kIsBlocking,
                            S_UDPBatchRouteCache* pRouteCache)
{
  ssize_t           retVal;
  uint32_t          dstIp;
  uint32_t          srcIp;
  uint16_t          dstPort;
  uint16_t          srcPort;
  uint16_t          pathMTU;
  S_NetworkDevice*  pTxDevice;
  bool              autoBind;
  S_NetBuffer*      pBuffer;
  S_UDPHeader*      pUDPHeader;
  ssize_t           toSend;
  uint32_t          nextHopIp;

  if (kpData != NULL || kDataLength == 0)
  {
    if (kDataLength <= UDP_MAX_PAYLOAD_SIZE)
    {
      SpinlockAcquire(&pEndpoint->lock);

      /* Check the current ICMP errors */
      if (pEndpoint->pendingError == 0 && pEndpoint->closing == false)
      {
        dstIp     = kRemoteIPAddress;
        dstPort   = kRemotePort;
        srcIp     = pEndpoint->localIPAddress;
        srcPort   = pEndpoint->localPort;
        pathMTU   = pEndpoint->pathMTU;
        autoBind  = (pEndpoint->isBound == false);
        pTxDevice = pDevice == NULL ? pEndpoint->pDevice : pDevice;

        /* Resolve connected vs explicit destination */
        if (pEndpoint->remoteIPAddress != IPV4_ADDR_ANY &&
            pEndpoint->remotePort != 0)
        {
          if (kRemoteIPAddress == IPV4_ADDR_ANY && kRemotePort == 0)
          {
            dstIp   = pEndpoint->remoteIPAddress;
            dstPort = pEndpoint->remotePort;
            retVal  = 0;
          }
          else if (kRemoteIPAddress == pEndpoint->remoteIPAddress &&
                  kRemotePort == pEndpoint->remotePort)
          {
            dstIp   = pEndpoint->remoteIPAddress;
            dstPort = pEndpoint->remotePort;
            retVal  = 0;
          }
          else
          {
            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "Attempted to send UDP datagram on connected endpoint "
                        "to a different remote address: pEndpoint=%p, "
                        "remoteIP=%u.%u.%u.%u, remotePort=%u",
                        pEndpoint,
                        kRemoteIPAddress & 0xFF,
                        (kRemoteIPAddress >> 8) & 0xFF,
                        (kRemoteIPAddress >> 16) & 0xFF,
                        (kRemoteIPAddress >> 24) & 0xFF,
                        kRemotePort);
            retVal = -EISCONN;
          }
        }
        else if (dstIp != IPV4_ADDR_ANY && dstPort != 0)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Sending UDP datagram to explicit destination: "
                      "pEndpoint=%p, remoteIP=%u.%u.%u.%u, remotePort=%u",
                      pEndpoint,
                      dstIp & 0xFF,
                      (dstIp >> 8) & 0xFF,
                      (dstIp >> 16) & 0xFF,
                      (dstIp >> 24) & 0xFF,
                      dstPort);
          retVal = 0;
        }
        else
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "No valid destination for UDP datagram: "
                      "pEndpoint=%p, remoteIP=%u.%u.%u.%u, remotePort=%u",
                      pEndpoint,
                      dstIp & 0xFF,
                      (dstIp >> 8) & 0xFF,
                      (dstIp >> 16) & 0xFF,
                      (dstIp >> 24) & 0xFF,
                      dstPort);
          retVal = -EDESTADDRREQ;
        }
        SpinlockRelease(&pEndpoint->lock);

        /* Enforce discovered Path MTU on connected endpoints */
        if (retVal == 0 && pathMTU > 0U &&
            (IPV4_HEADER_MIN_LEN + sizeof(S_UDPHeader) + kDataLength) >
            (size_t)pathMTU)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "UDP datagram exceeds discovered Path MTU: "
                        "pEndpoint=%p, pktLen=%zu, pathMTU=%u",
                        pEndpoint,
                        IPV4_HEADER_MIN_LEN + sizeof(S_UDPHeader) + kDataLength,
                        pathMTU);
          retVal = -EMSGSIZE;
        }

        if (retVal == 0 && pTxDevice == NULL)
        {
          pTxDevice = IPV4GetRouteDevice(dstIp);

          if (pTxDevice == NULL)
          {
            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "No route to host for UDP datagram: "
                        "pEndpoint=%p, remoteIP=%u.%u.%u.%u, remotePort=%u",
                        pEndpoint,
                        dstIp & 0xFF,
                        (dstIp >> 8) & 0xFF,
                        (dstIp >> 16) & 0xFF,
                        (dstIp >> 24) & 0xFF,
                        dstPort);
            retVal = -EHOSTUNREACH;
          }
        }

        if (retVal == 0 && autoBind == true)
        {
          retVal = _BindUDPEndPoint(pEndpoint,
                                    pDevice,
                                    IPV4_ADDR_ANY,
                                    0);
          if (retVal == -EINVAL)
          {
            SpinlockAcquire(&pEndpoint->lock);
            if (pEndpoint->isBound == true && pEndpoint->closing == false)
            {
              if (pDevice == NULL && pEndpoint->pDevice != NULL)
              {
                pTxDevice = pEndpoint->pDevice;
              }
              retVal = 0;
            }
            SpinlockRelease(&pEndpoint->lock);
          }
          if (retVal == 0)
          {
            SpinlockAcquire(&pEndpoint->lock);
            srcIp   = pEndpoint->localIPAddress;
            srcPort = pEndpoint->localPort;
            SpinlockRelease(&pEndpoint->lock);

            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "Auto-bound UDP endpoint for sending datagram: "
                        "pEndpoint=%p, localIP=%u.%u.%u.%u, localPort=%u",
                        pEndpoint,
                        srcIp & 0xFF,
                        (srcIp >> 8) & 0xFF,
                        (srcIp >> 16) & 0xFF,
                        (srcIp >> 24) & 0xFF,
                        srcPort);
          }
          else
          {
            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "Failed to auto-bind UDP endpoint for sending datagram: "
                        "pEndpoint=%p, error=%d",
                        pEndpoint,
                        retVal);
          }
        }

        if (retVal == 0 && pTxDevice != NULL)
        {
          /* Update the source IP address */
          if (srcIp == IPV4_ADDR_ANY)
          {
            srcIp = pTxDevice->ipv4Address;
          }

          /* Create the network packet */
          toSend = kDataLength + sizeof(S_UDPHeader);
          pBuffer = NetBufferAllocate(pTxDevice,
                                      toSend);
          if (pBuffer != NULL)
          {
            /* Setup header */
            pUDPHeader = (S_UDPHeader*)pBuffer->pData;
            pUDPHeader->srcPort  = HTONS(srcPort);
            pUDPHeader->dstPort  = HTONS(dstPort);
            pUDPHeader->length   = HTONS((uint16_t)toSend);
            pUDPHeader->checksum = 0;

            /* Copy the data */
            if (kDataLength > 0U)
            {
              memcpy(pBuffer->pData + sizeof(S_UDPHeader), kpData, kDataLength);
            }

            /* Updated the length */
            pBuffer->length = (uint32_t)toSend;

            /* Calculate the checksum */
            if (pBuffer->pDevice->supportTxOffload == true &&
                ((size_t)toSend +
                 IPV4_HEADER_MIN_LEN +
                 ETH_HEADER_LEN) <= pTxDevice->netMTU)
            {
              /* The device will calculate the checksum, only the header needs
               * to be set */
              pUDPHeader->checksum = _UDPPseudoHeaderPartialSum(srcIp,
                                                                dstIp,
                                                             pUDPHeader->length);
              pBuffer->checksumFlags |= NET_BUFFER_CHECKSUM_TX_UDP;
              pBuffer->l4HeaderOffset = 0;
            }
            else
            {
              pUDPHeader->checksum = NetPseudoHeaderChecksum(srcIp,
                                                             dstIp,
                                                             IPV4_PROTOCOL_UDP,
                                                             pBuffer->length,
                                                             pBuffer->pData);
              if (pUDPHeader->checksum == 0)
              {
                pUDPHeader->checksum = 0xFFFF;
              }
            }

            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "Sending UDP datagram: pEndpoint=%p, "
                        "srcIP=%u.%u.%u.%u, srcPort=%u, "
                        "dstIP=%u.%u.%u.%u, dstPort=%u, length=%zu",
                        pEndpoint,
                        srcIp & 0xFF,
                        (srcIp >> 8) & 0xFF,
                        (srcIp >> 16) & 0xFF,
                        (srcIp >> 24) & 0xFF,
                        srcPort,
                        dstIp & 0xFF,
                        (dstIp >> 8) & 0xFF,
                        (dstIp >> 16) & 0xFF,
                        (dstIp >> 24) & 0xFF,
                        dstPort,
                        kDataLength);

            pBuffer->pDevice = pTxDevice;


            if (pRouteCache != NULL &&
                pRouteCache->valid == true &&
                pRouteCache->dstIp == dstIp &&
                pRouteCache->pTxDevice == pTxDevice)
            {
              retVal = IPV4TransmitFrameWithMAC(pBuffer,
                                                srcIp,
                                                dstIp,
                                                pRouteCache->nextHopMAC,
                                                IPV4_PROTOCOL_UDP,
                                                kIsLast,
                                                kIsBlocking);
            }
            else
            {
              retVal = IPV4TransmitFrame(pBuffer,
                                         srcIp,
                                         dstIp,
                                         IPV4_PROTOCOL_UDP,
                                         kIsLast,
                                         kIsBlocking);
              if (retVal == toSend && pRouteCache != NULL)
              {
                if (IPV4GetNextHop(pTxDevice, dstIp, &nextHopIp) == true &&
                    ARPResolveAddress(pTxDevice,
                                      nextHopIp,
                                      pRouteCache->nextHopMAC) == true)
                {
                  pRouteCache->valid     = true;
                  pRouteCache->dstIp     = dstIp;
                  pRouteCache->pTxDevice = pTxDevice;
                }
              }
            }

            if (retVal != toSend)
            {
              KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Failed to send UDP datagram: pEndpoint=%p, "
                          "error=%d",
                          pEndpoint,
                          retVal);
              NetBufferFree(pBuffer);
              if (retVal >= 0)
              {
                KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                            MODULE_NAME,
                            "Unexpected short send for UDP datagram: "
                            "pEndpoint=%p, sent=%zd, expected=%zu",
                            pEndpoint,
                            retVal,
                            toSend);
                retVal = -EIO;
              }
            }
            else
            {
              KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Successfully sent UDP datagram: pEndpoint=%p, "
                          "length=%zu",
                          pEndpoint,
                          kDataLength);
              retVal = (ssize_t)kDataLength;
            }
          }
          else
          {
            retVal = -ENOMEM;
            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                        MODULE_NAME,
                        "Failed to allocate network buffer for UDP datagram: "
                        "pEndpoint=%p, dataLength=%zu",
                        pEndpoint,
                        kDataLength);
          }
        }
        else if (retVal == 0 && pTxDevice == NULL)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "No valid network device for sending UDP datagram: "
                      "pEndpoint=%p",
                      pEndpoint);
          retVal = -ENETUNREACH;
        }
      }
      else if (pEndpoint->closing == true)
      {
        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Attempted to send UDP datagram on a closing endpoint: "
                    "pEndpoint=%p",
                    pEndpoint);
        SpinlockRelease(&pEndpoint->lock);
        retVal = -EBADF;
      }
      else
      {

        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Pending ICMP error for UDP endpoint: pEndpoint=%p, "
                    "error=%d",
                    pEndpoint,
                    pEndpoint->pendingError);
        retVal = pEndpoint->pendingError;
        pEndpoint->pendingError = 0;
        SpinlockRelease(&pEndpoint->lock);
      }
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Attempted to send UDP datagram exceeding maximum payload "
                    "size: pEndpoint=%p, dataLength=%zu",
                    pEndpoint,
                    kDataLength);
      retVal = -EMSGSIZE;
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Attempted to send UDP datagram exceeding maximum payload "
                  "size: pEndpoint=%p, dataLength=%zu",
                  pEndpoint,
                  kDataLength);
    retVal = -EINVAL;
  }

  return retVal;
}

static inline uint16_t _UDPPseudoHeaderPartialSum(const uint32_t kSrcIP,
                                                  const uint32_t kDstIP,
                                                  const uint16_t kUdpLenNBO)
{
  uint32_t sum;

  sum  = (kSrcIP & 0xFFFFU) + (kSrcIP >> 16);
  sum += (kDstIP & 0xFFFFU) + (kDstIP >> 16);
  sum += HTONS((uint16_t)IPV4_PROTOCOL_UDP);
  sum += kUdpLenNBO;

  while (sum >> 16)
  {
    sum = (sum & 0xFFFFU) + (sum >> 16);
  }

  return (uint16_t)sum;
}

void UDPInit(void)
{
  size_t   allocSize;
  E_Return error;
  uint32_t i;

  /* Initialize the UDP endpoint pool */
  allocSize = ALIGN_UP(sizeof(S_UDPEndpoint) * UDP_MAX_ENDPOINTS,
                       KERNEL_PAGE_SIZE);
  spUDPEnpointPool = MemoryKernelAllocate(allocSize,
                                          MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL,
                                          &error);
  UDP_ASSERT(error == NO_ERROR, "Failed to allocate UDP endpoint pool", error);
  memset(sUDPEnpointPoolMap, 0xFFFFFFFF, sizeof(sUDPEnpointPoolMap));

  for (i = 0; i < UDP_HASH_BUCKET_COUNT; ++i)
  {
    SPINLOCK_INIT(sUdpBucketLocks[i]);
  }

  /* Initialize per-slot locks and generation counters once at boot */
  for (i = 0; i < UDP_MAX_ENDPOINTS; ++i)
  {
    spUDPEnpointPool[i].lock       = SPINLOCK_INIT_VALUE;
    spUDPEnpointPool[i].generation = 1U;
    spUDPEnpointPool[i].refCount   = 0U;
    spUDPEnpointPool[i].closing    = false;
  }
}

void UDPReceiveDatagram(S_NetBuffer*   pBuffer,
                        const uint32_t kSrcIPAddress,
                        const uint32_t kDstIPAddress)
{
  S_UDPHeader*      pUDPHeader;
  uint16_t          checkSum;
  S_UDPEndpoint*    pEndpoint;
  S_UDPDatagram*    pDatagram;
  E_Return          error;
  uint16_t          hashIndex;
  bool              accepted;
  bool              shouldWake;
  ssize_t           retVal;

  /* Validate the buffer */
  if (pBuffer != NULL)
  {
    accepted = false;
    shouldWake = false;

    /* Validate the buffer content */
    if (pBuffer->length >= sizeof(S_UDPHeader))
    {
      pUDPHeader = (S_UDPHeader*)pBuffer->pData;

      /* Validate the size */
      if (NTOHS(pUDPHeader->length) >= sizeof(S_UDPHeader) &&
          pBuffer->length >= NTOHS(pUDPHeader->length))
      {
        if (pUDPHeader->checksum != 0 &&
            (pBuffer->checksumFlags & NET_BUFFER_CHECKSUM_RX_L4) == 0)
        {
          /* Calculate the checksum */
          checkSum = NetPseudoHeaderChecksum(kSrcIPAddress,
                                             kDstIPAddress,
                                             IPV4_PROTOCOL_UDP,
                                             NTOHS(pUDPHeader->length),
                                             pBuffer->pData);
        }
        else
        {
          checkSum = 0;
        }

        if (checkSum == 0)
        {
          /* Trim the packet */
          pBuffer->length = NTOHS(pUDPHeader->length);

          hashIndex = _HashPort(NTOHS(pUDPHeader->dstPort));
          SpinlockAcquire(&sUdpBucketLocks[hashIndex]);

          /* Find the endpoint */
          pEndpoint = _FindRXUDPEndpoint(kSrcIPAddress,
                                         NTOHS(pUDPHeader->srcPort),
                                         kDstIPAddress,
                                         NTOHS(pUDPHeader->dstPort),
                                         pBuffer->pDevice);

          if (pEndpoint != NULL)
          {
            /* Attach the buffer to the endpoint */
            SpinlockAcquire(&pEndpoint->lock);
            if (pEndpoint->closing == false &&
                pEndpoint->rxDatagramCount < UDP_MAX_RX_DATAGRAMS &&
                pEndpoint->rxDatagramTotalLength + (pBuffer->length - sizeof(S_UDPHeader)) <=
                UDP_MAX_RX_QUEUE_BYTES)
            {
              /* Trim the packet to remove the UDP header */
              NetBufferPull(pBuffer, sizeof(S_UDPHeader));

              pDatagram = &pEndpoint->rxDatagrams[pEndpoint->rxDatagramTailIndex];
              pDatagram->pBuffer = pBuffer;
              pDatagram->srcIp = kSrcIPAddress;
              pDatagram->srcPort = NTOHS(pUDPHeader->srcPort);
              pEndpoint->rxDatagramTailIndex =
                (pEndpoint->rxDatagramTailIndex + 1) % UDP_MAX_RX_DATAGRAMS;
              ++pEndpoint->rxDatagramCount;
              pEndpoint->rxDatagramTotalLength += pBuffer->length;

              accepted   = true;
              shouldWake = true;
              _UDPReferenceEndpoint(pEndpoint);
            }
            else
            {
              KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Dropping UDP datagram due to endpoint closure or "
                           "queue overflow: endpoint=%p, closing=%d, "
                           "rxDatagramCount=%u, rxDatagramTotalLength=%u, "
                           "bufferLength=%u",
                           pEndpoint,
                           pEndpoint->closing,
                           pEndpoint->rxDatagramCount,
                           pEndpoint->rxDatagramTotalLength,
                           pBuffer->length);

            }
            SpinlockRelease(&pEndpoint->lock);
            SpinlockRelease(&sUdpBucketLocks[hashIndex]);
          }
          else
          {
            SpinlockRelease(&sUdpBucketLocks[hashIndex]);

            KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "No matching UDP endpoint found for datagram: "
                         "srcPort=%u, dstPort=%u, srcIP=%u.%u.%u.%u, "
                         "dstIP=%u.%u.%u.%u",
                         NTOHS(pUDPHeader->srcPort),
                         NTOHS(pUDPHeader->dstPort),
                         kSrcIPAddress & 0xFF,
                         (kSrcIPAddress >> 8) & 0xFF,
                         (kSrcIPAddress >> 16) & 0xFF,
                         (kSrcIPAddress >> 24) & 0xFF,
                         kDstIPAddress & 0xFF,
                         (kDstIPAddress >> 8) & 0xFF,
                         (kDstIPAddress >> 16) & 0xFF,
                         (kDstIPAddress >> 24) & 0xFF);

            if (pBuffer->pDevice != NULL &&
                pBuffer->pDevice->ipv4Address != IPV4_ADDR_ANY &&
                pBuffer->ipHeaderLength >= IPV4_HEADER_MIN_LEN &&
                IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIPAddress) ==
                false)
            {
              KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Sending ICMP Port Unreachable for UDP datagram: "
                           "srcPort=%u, dstPort=%u, srcIP=%u.%u.%u.%u, "
                           "dstIP=%u.%u.%u.%u",
                           NTOHS(pUDPHeader->srcPort),
                           NTOHS(pUDPHeader->dstPort),
                           kSrcIPAddress & 0xFF,
                           (kSrcIPAddress >> 8) & 0xFF,
                           (kSrcIPAddress >> 16) & 0xFF,
                           (kSrcIPAddress >> 24) & 0xFF,
                           kDstIPAddress & 0xFF,
                           (kDstIPAddress >> 8) & 0xFF,
                           (kDstIPAddress >> 16) & 0xFF,
                           (kDstIPAddress >> 24) & 0xFF);

              /* Restore the exact IPv4 header (including any IP options) */
              if (NetBufferPush(pBuffer, pBuffer->ipHeaderLength) != NULL)
              {
                retVal = ICMPSendError(pBuffer,
                                       kDstIPAddress,
                                       kSrcIPAddress,
                                       ICMP_TYPE_DEST_UNREACHABLE,
                                       ICMP_CODE_PORT_UNREACHABLE,
                                       0U);
                if (retVal < 0)
                {
                  KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                               MODULE_NAME,
                               "Failed to send ICMP Port Unreachable message: "
                               "error=%zd",
                               retVal);
                }
                accepted = true;
              }
              else
              {
                KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                             MODULE_NAME,
                             "Failed to restore IPv4 header for ICMP error "
                             "message");
              }
            }
          }
        }
        else
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Received UDP datagram with invalid checksum: "
                       "calculated=%04X, received=%04X",
                       checkSum,
                       pUDPHeader->checksum);
        }

        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Received UDP datagram: srcPort=%u, dstPort=%u, length=%u",
                    NTOHS(pUDPHeader->srcPort),
                    NTOHS(pUDPHeader->dstPort),
                    pBuffer->length);
      }
      else
      {

        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Received UDP datagram with mismatched length: "
                     "buffer length=%u, UDP length=%u",
                     pBuffer->length,
                     NTOHS(pUDPHeader->length));
      }
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received UDP datagram with invalid length: %u",
                   pBuffer->length);
    }

    /* Free the buffer when it was rejected */
    if (accepted == true && shouldWake == true)
    {
      /* Signal the semaphore to indicate a new datagram is available */
      error = KernelSemaphorePost(&pEndpoint->rxSemaphore);
      UDP_ASSERT(error == NO_ERROR,
                  "Failed to signal UDP endpoint semaphore",
                  error);
      _UDPReleaseEndpoint(pEndpoint);
    }
    else if (accepted == false)
    {
      NetBufferFree(pBuffer);
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Received NULL buffer in UDPReceiveDatagram");
  }
}

T_UDPHandle UDPCreate(void)
{
  uint32_t       i;
  uint32_t       index;
  uint32_t       wordIndex;
  uint32_t       slotIndex;
  S_UDPEndpoint* pEndpoint;
  T_UDPHandle    handle;
  E_Return       error;

  pEndpoint = NULL;
  slotIndex = 0;
  handle    = UDP_INVALID_HANDLE;

  /* Find a free endpoint */
  SpinlockAcquire(&sUDPEnpointPoolLock);
  for (i = 0; i < UDP_MAX_ENDPOINTS; i += 64U)
  {
    wordIndex = i / 64U;
    if (sUDPEnpointPoolMap[wordIndex] != 0)
    {
      index = CPUGetFirstBitToOne(sUDPEnpointPoolMap[wordIndex]);
      sUDPEnpointPoolMap[wordIndex] &= ~(1ULL << index);
      slotIndex = i + index;
      pEndpoint = &spUDPEnpointPool[slotIndex];
      break;
    }
  }
  SpinlockRelease(&sUDPEnpointPoolLock);

  /* Initialize the endpoint */
  if (pEndpoint != NULL)
  {
    error = KernelSemaphoreInit(&pEndpoint->rxSemaphore,
                                KSEMAPHORE_FLAG_QUEUING_PRIO,
                                0);

    if (error == NO_ERROR)
    {
      SpinlockAcquire(&pEndpoint->lock);
      pEndpoint->localIPAddress        = IPV4_ADDR_ANY;
      pEndpoint->remoteIPAddress       = IPV4_ADDR_ANY;
      pEndpoint->localPort             = 0;
      pEndpoint->remotePort            = 0;
      pEndpoint->pDevice               = NULL;
      pEndpoint->rxDatagramCount       = 0;
      pEndpoint->rxDatagramHeadIndex   = 0;
      pEndpoint->rxDatagramTailIndex   = 0;
      pEndpoint->rxDatagramTotalLength = 0;
      pEndpoint->pendingError          = 0;
      pEndpoint->pathMTU               = 0;
      pEndpoint->pNext                 = NULL;
      pEndpoint->pPrev                 = NULL;
      pEndpoint->isBound               = false;
      pEndpoint->closing               = false;
      pEndpoint->refCount              = 1U;
      handle = _MakeUDPHandle(slotIndex, pEndpoint->generation);
      SpinlockRelease(&pEndpoint->lock);
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to initialize semaphore for UDP endpoint at %p: "
                   "error=%d",
                   pEndpoint,
                   error);
      /* Release the endpoint back to the pool */
      SpinlockAcquire(&sUDPEnpointPoolLock);
      sUDPEnpointPoolMap[wordIndex] |= (1ULL << index);
      SpinlockRelease(&sUDPEnpointPoolLock);
      pEndpoint = NULL;
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to allocate UDP endpoint: no free endpoints "
                 "available");
  }

  return handle;
}

int32_t UDPBind(const T_UDPHandle kHandle,
                S_NetworkDevice*  pDevice,
                const uint32_t    kLocalIPAddress,
                const uint16_t    kLocalPort)
{
  int32_t        retVal;
  S_UDPEndpoint* pEndpoint;
  bool           alreadyBound;
  uint32_t       devIP;

  pEndpoint = _UDPAcquireEndpoint(kHandle);

  if (pEndpoint != NULL)
  {
    if (pDevice != NULL || kLocalIPAddress == IPV4_ADDR_ANY)
    {
      SpinlockAcquire(&pEndpoint->lock);
      alreadyBound = pEndpoint->isBound;
      SpinlockRelease(&pEndpoint->lock);

      if (alreadyBound == false)
      {
        devIP = (pDevice != NULL) ? pDevice->ipv4Address : IPV4_ADDR_ANY;

        if (kLocalIPAddress == IPV4_ADDR_ANY || kLocalIPAddress == devIP)
        {
          retVal = _BindUDPEndPoint(pEndpoint,
                                    pDevice,
                                    kLocalIPAddress,
                                    kLocalPort);
        }
        else
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Attempted to bind UDP endpoint to an invalid IP address: "
                      "localIP=%u.%u.%u.%u, deviceIP=%u.%u.%u.%u",
                      kLocalIPAddress & 0xFF,
                      (kLocalIPAddress >> 8) & 0xFF,
                      (kLocalIPAddress >> 16) & 0xFF,
                      (kLocalIPAddress >> 24) & 0xFF,
                      devIP & 0xFF,
                      (devIP >> 8) & 0xFF,
                      (devIP >> 16) & 0xFF,
                      (devIP >> 24) & 0xFF);
          retVal = -EADDRNOTAVAIL;
        }
      }
      else
      {
        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Attempted to bind an already bound UDP endpoint: "
                    "pEndpoint=%p",
                    pEndpoint);
        retVal = -EINVAL;
      }
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Invalid parameters for UDPBind: pEndpoint=%p, "
                  "pDevice=%s",
                  pEndpoint,
                  pDevice != NULL ? pDevice->pName : "NULL");
      retVal = -EINVAL;
    }

    _UDPReleaseEndpoint(pEndpoint);
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for UDPBind: pEndpoint=%p",
                 pEndpoint);
    retVal = -EBADF;
  }

  return retVal;
}

int32_t UDPConnect(const T_UDPHandle kHandle,
                   const uint32_t    kRemoteIPAddress,
                   const uint16_t    kRemotePort)
{
  int32_t          retVal;
  S_UDPEndpoint*   pEndpoint;
  bool             isBound;
  S_NetworkDevice* pBoundDev;
  uint16_t         hashIndex;

  pEndpoint = _UDPAcquireEndpoint(kHandle);
  if (pEndpoint != NULL)
  {
    if (kRemoteIPAddress == IPV4_ADDR_ANY && kRemotePort == 0)
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Disolving UDP endpoint: pEndpoint=%p",
                   pEndpoint);

      while (true)
      {
        SpinlockAcquire(&pEndpoint->lock);
        isBound   = pEndpoint->isBound;
        hashIndex = _HashPort(pEndpoint->localPort);
        if (isBound == false)
        {
          pEndpoint->remoteIPAddress = IPV4_ADDR_ANY;
          pEndpoint->remotePort      = 0;
          pEndpoint->pathMTU         = 0;
          SpinlockRelease(&pEndpoint->lock);
          break;
        }
        SpinlockRelease(&pEndpoint->lock);

        SpinlockAcquire(&sUdpBucketLocks[hashIndex]);
        SpinlockAcquire(&pEndpoint->lock);
        if (pEndpoint->isBound == false ||
            _HashPort(pEndpoint->localPort) == hashIndex)
        {
          pEndpoint->remoteIPAddress = IPV4_ADDR_ANY;
          pEndpoint->remotePort      = 0;
          pEndpoint->pathMTU         = 0;
          SpinlockRelease(&pEndpoint->lock);
          SpinlockRelease(&sUdpBucketLocks[hashIndex]);
          break;
        }
        SpinlockRelease(&pEndpoint->lock);
        SpinlockRelease(&sUdpBucketLocks[hashIndex]);
      }

      retVal = 0;
    }
    else if (kRemoteIPAddress != IPV4_ADDR_ANY && kRemotePort != 0)
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Connecting UDP endpoint: pEndpoint=%p, "
                   "remoteIP=%u.%u.%u.%u, remotePort=%u",
                   pEndpoint,
                   kRemoteIPAddress & 0xFF,
                   (kRemoteIPAddress >> 8) & 0xFF,
                   (kRemoteIPAddress >> 16) & 0xFF,
                   (kRemoteIPAddress >> 24) & 0xFF,
                   kRemotePort);

      SpinlockAcquire(&pEndpoint->lock);
      isBound   = pEndpoint->isBound;
      pBoundDev = pEndpoint->pDevice;
      SpinlockRelease(&pEndpoint->lock);

      if (isBound == false)
      {
        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "UDP endpoint is not bound, attempting to auto-bind: "
                     "pEndpoint=%p",
                     pEndpoint);
        /* Auto bind to a local port */
        retVal = _BindUDPEndPoint(pEndpoint, pBoundDev, IPV4_ADDR_ANY, 0);
        if (retVal == -EINVAL)
        {
          SpinlockAcquire(&pEndpoint->lock);
          if (pEndpoint->isBound == true && pEndpoint->closing == false)
          {
            retVal = 0;
          }
          SpinlockRelease(&pEndpoint->lock);
        }
    }
      else
      {
        retVal = 0;
      }

      if (retVal == 0)
      {
        while (true)
        {
          SpinlockAcquire(&pEndpoint->lock);
          isBound   = pEndpoint->isBound;
          hashIndex = _HashPort(pEndpoint->localPort);
          if (isBound == false)
          {
            if (pEndpoint->remoteIPAddress != kRemoteIPAddress ||
                pEndpoint->remotePort != kRemotePort)
            {
              pEndpoint->pathMTU = 0U;
            }
            pEndpoint->remoteIPAddress = kRemoteIPAddress;
            pEndpoint->remotePort      = kRemotePort;
            SpinlockRelease(&pEndpoint->lock);
            break;
          }
          SpinlockRelease(&pEndpoint->lock);

          SpinlockAcquire(&sUdpBucketLocks[hashIndex]);
          SpinlockAcquire(&pEndpoint->lock);
          if (pEndpoint->isBound == false ||
              _HashPort(pEndpoint->localPort) == hashIndex)
          {
            if (pEndpoint->remoteIPAddress != kRemoteIPAddress ||
                pEndpoint->remotePort != kRemotePort)
            {
              pEndpoint->pathMTU = 0U;
            }
            pEndpoint->remoteIPAddress = kRemoteIPAddress;
            pEndpoint->remotePort      = kRemotePort;
            SpinlockRelease(&pEndpoint->lock);
            SpinlockRelease(&sUdpBucketLocks[hashIndex]);
            break;
          }
          SpinlockRelease(&pEndpoint->lock);
          SpinlockRelease(&sUdpBucketLocks[hashIndex]);
        }

        retVal = 0;

        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "UDP endpoint connected: pEndpoint=%p, "
                     "remoteIP=%u.%u.%u.%u, remotePort=%u",
                     pEndpoint,
                     kRemoteIPAddress & 0xFF,
                     (kRemoteIPAddress >> 8) & 0xFF,
                     (kRemoteIPAddress >> 16) & 0xFF,
                     (kRemoteIPAddress >> 24) & 0xFF,
                     kRemotePort);
      }
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Invalid parameters for UDPConnect: pEndpoint=%p, "
                   "remoteIP=%u.%u.%u.%u, remotePort=%u",
                   pEndpoint,
                   kRemoteIPAddress & 0xFF,
                   (kRemoteIPAddress >> 8) & 0xFF,
                   (kRemoteIPAddress >> 16) & 0xFF,
                   (kRemoteIPAddress >> 24) & 0xFF,
                   kRemotePort);
      retVal = -EINVAL;
    }

    _UDPReleaseEndpoint(pEndpoint);
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for UDPConnect: pEndpoint=%p",
                 pEndpoint);
    retVal = -EBADF;
  }

  return retVal;
}

ssize_t UDPSendTo(const T_UDPHandle kHandle,
                  S_NetworkDevice*  pDevice,
                  const uint8_t*    kpData,
                  const size_t      kDataLength,
                  const uint32_t    kRemoteIPAddress,
                  const uint16_t    kRemotePort,
                  const bool        kIsBlocking)
{
  ssize_t        retVal;
  S_UDPEndpoint* pEndpoint;

  pEndpoint = _UDPAcquireEndpoint(kHandle);
  if (pEndpoint != NULL)
  {
    retVal = _TxOnePacket(pEndpoint,
                          pDevice,
                          kpData,
                          kDataLength,
                          kRemoteIPAddress,
                          kRemotePort,
                          true,
                          kIsBlocking,
                          NULL);

    _UDPReleaseEndpoint(pEndpoint);
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Invalid parameter for UDPSendTo: pEndpoint=%p",
                  pEndpoint);
    retVal = -EBADF;
  }

  return retVal;
}

ssize_t UDPSendBatchTo(const T_UDPHandle kHandle,
                       S_NetworkDevice*  pDevice,
                       S_UDPBatchPacket* kpPackets,
                       const size_t      kPacketCount,
                       const bool        kIsBlocking)
{
  ssize_t              retVal;
  size_t               i;
  ssize_t              totalSent;
  S_UDPEndpoint*       pEndpoint;
  bool                 isLast;
  S_UDPBatchRouteCache routeCache;

  if (kpPackets != NULL && kPacketCount > 0)
  {

    pEndpoint = _UDPAcquireEndpoint(kHandle);
    if (pEndpoint != NULL)
    {
      routeCache.valid = false;
      totalSent = 0;
      for (i = 0; i < kPacketCount; ++i)
      {
        isLast = (((i + 1U) % UDP_MAX_BATCH_SIZE) == 0U) ||
                 (i == (kPacketCount - 1U));
        retVal = _TxOnePacket(pEndpoint,
                              pDevice,
                              kpPackets[i].pBuffer,
                              kpPackets[i].toSend,
                              kpPackets[i].dstIp,
                              kpPackets[i].dstPort,
                              isLast,
                              kIsBlocking,
                              &routeCache);
        kpPackets[i].result = retVal;
        if (retVal < 0)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Failed to send UDP datagram in batch: pEndpoint=%p, "
                       "packetIndex=%zu, error=%zd",
                       pEndpoint,
                       i,
                       retVal);
          if (totalSent != 0)
          {
            retVal = totalSent;
          }
          break;
        }
        ++totalSent;
      }

      if (totalSent > 0)
      {
        retVal = totalSent;
      }

      _UDPReleaseEndpoint(pEndpoint);
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Invalid parameter for UDPSendBatchTo: kHandle=0x%llx",
                   (unsigned long long)kHandle);
      retVal = -EBADF;
    }
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameters for UDPSendBatchTo: kHandle=0x%llx, "
                 "kpPackets=%p, kPacketCount=%zu",
                 (unsigned long long)kHandle,
                 kpPackets,
                 kPacketCount);
    retVal = -EINVAL;
  }

  return retVal;
}

ssize_t UDPReceiveFrom(const T_UDPHandle kHandle,
                       uint8_t*          pBuffer,
                       const size_t      kBufferLength,
                       uint32_t*         pSrcIPAddress,
                       uint16_t*         pSrcPort,
                       const bool        kIsBlocking,
                       const uint64_t    kTimeoutMs)
{
  ssize_t        retVal;
  E_Return       error;
  S_UDPEndpoint* pEndpoint;
  uint64_t       startTime;
  uint64_t       timeoutNs;
  uint64_t       elapsedNs;
  uint64_t       waitNs;

  pEndpoint = _UDPAcquireEndpoint(kHandle);
  if (pEndpoint != NULL)
  {
    if (pBuffer != NULL || kBufferLength == 0)
    {
      while (true)
      {
        SpinlockAcquire(&pEndpoint->lock);
        if (pEndpoint->closing == true)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Attempted to receive from a closing UDP endpoint: "
                      "pEndpoint=%p",
                      pEndpoint);
          SpinlockRelease(&pEndpoint->lock);
          retVal = -EINTR;
          break;
        }

        /* Deliver pending ICMP error immediately when RX queue is empty */
        if (pEndpoint->rxDatagramCount == 0 && pEndpoint->pendingError != 0)
        {
          KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Pending ICMP error for UDP endpoint: pEndpoint=%p, "
                      "error=%d",
                      pEndpoint,
                      pEndpoint->pendingError);
          retVal = pEndpoint->pendingError;
          pEndpoint->pendingError = 0;

          (void)KernelSemaphoreTryWait(&pEndpoint->rxSemaphore, NULL);
          SpinlockRelease(&pEndpoint->lock);
          break;
        }
        SpinlockRelease(&pEndpoint->lock);
        if (kIsBlocking == false)
        {
          error = KernelSemaphoreTryWait(&pEndpoint->rxSemaphore, NULL);
          if (error == NO_ERROR)
          {
            retVal = _UDPGetDatagram(pEndpoint,
                                     pBuffer,
                                     kBufferLength,
                                     pSrcIPAddress,
                                     pSrcPort);
          }
          else
          {
            retVal = -EAGAIN;
          }
          break;
        }
        else
        {
          startTime = TimeGetUptime();
          timeoutNs = (kTimeoutMs == 0U) ?
                       INFINITE_TIME_VALUE :
                       (kTimeoutMs * 1000000ULL);
          retVal = -ETIMEDOUT;
          while (true)
          {

            waitNs = INFINITE_TIME_VALUE;
            if (timeoutNs != INFINITE_TIME_VALUE)
            {
              elapsedNs = TimeGetUptime() - startTime;
              if (elapsedNs >= timeoutNs)
              {
                retVal = -ETIMEDOUT;
                break;
              }
              waitNs = timeoutNs - elapsedNs;
            }

            error = KernelSemaphoreWait(&pEndpoint->rxSemaphore, waitNs);
            if (error == NO_ERROR)
            {
              retVal = _UDPGetDatagram(pEndpoint,
                                      pBuffer,
                                      kBufferLength,
                                      pSrcIPAddress,
                                      pSrcPort);
              if (retVal != -EAGAIN)
              {
                break;
              }
            }
            else
            {
              KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Failed to wait on semaphore for UDP receive: "
                          "pEndpoint=%p, error=%d",
                          pEndpoint,
                          error);
              retVal = -ETIMEDOUT;
              break;
            }
          }
          break;
        }
      }
    }
    else
    {
      KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Invalid parameters for UDPReceiveFrom: pEndpoint=%p, "
                  "pBuffer=%p, kBufferLength=%zu",
                  pEndpoint,
                  pBuffer,
                  kBufferLength);
      retVal = -EINVAL;
    }

    _UDPReleaseEndpoint(pEndpoint);
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for UDPReceiveFrom: pEndpoint=%p",
                 pEndpoint);
    retVal = -EBADF;
  }

  return retVal;
}

int32_t UDPClose(const T_UDPHandle kHandle)
{
  int32_t        retVal;
  S_NetBuffer*   pDropListHead;
  S_NetBuffer*   pDropListTail;
  S_NetBuffer*   pBufferToFree;
  uint32_t       error;
  S_UDPEndpoint* pEndpoint;

  pEndpoint = _UDPAcquireEndpointForClose(kHandle);
  if (pEndpoint != NULL)
  {
    _UnbindUDPEndpoint(pEndpoint);

    pDropListHead = NULL;
    pDropListTail = NULL;

    SpinlockAcquire(&pEndpoint->lock);

    pEndpoint->closing = true;

    /* Detach queued RX buffers under lock and free them after unlock */
    while (pEndpoint->rxDatagramCount > 0)
    {
      pBufferToFree = pEndpoint->rxDatagrams[pEndpoint->rxDatagramHeadIndex].pBuffer;
      if (pBufferToFree != NULL)
      {
        pBufferToFree->pNext = NULL;
        if (pDropListTail == NULL)
        {
          pDropListHead = pBufferToFree;
        }
        else
        {
          pDropListTail->pNext = pBufferToFree;
        }
        pDropListTail = pBufferToFree;
      }
      pEndpoint->rxDatagramHeadIndex = (pEndpoint->rxDatagramHeadIndex + 1) %
                                       UDP_MAX_RX_DATAGRAMS;
      --pEndpoint->rxDatagramCount;
    }
    pEndpoint->rxDatagramTotalLength = 0;
    SpinlockRelease(&pEndpoint->lock);

    while (pDropListHead != NULL)
    {
      pBufferToFree = pDropListHead;
      pDropListHead = pDropListHead->pNext;
      pBufferToFree->pNext = NULL;
      NetBufferFree(pBufferToFree);
    }

    error = KernelSemaphorePostAll(&pEndpoint->rxSemaphore);
    UDP_ASSERT(error == NO_ERROR,
               "Failed to signal all semaphore for UDP endpoint",
               error);

    /* Release the endpoint */
    _UDPReleaseEndpoint(pEndpoint);

    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "UDP endpoint closed: pEndpoint=%p",
                 pEndpoint);

    retVal = 0;
  }
  else
  {
    KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for UDPClose: pEndpoint=%p",
                 pEndpoint);
    retVal = -EBADF;
  }

  return retVal;
}

void UDPHandleICMPError(const S_ICMPErrorInfo* kpErrorInfo)
{
  S_UDPEndpoint* pCurr;
  S_UDPEndpoint* pTarget;
  uint16_t       origSrcPort;
  uint16_t       origDstPort;
  int32_t        mappedErr;
  uint16_t       hashIndex;
  bool           shouldWake;
  E_Return       error;

  if (kpErrorInfo != NULL && kpErrorInfo->origProtocol == IPV4_PROTOCOL_UDP)
  {
    /* S_ICMPErrorInfo ports are in network byte order; endpoint ports are host */
    origSrcPort = NTOHS(kpErrorInfo->origSrcPort);
    origDstPort = NTOHS(kpErrorInfo->origDstPort);
    pTarget     = NULL;
    shouldWake  = false;

    /* Find the matching local UDP endpoint under its per-bucket lock */
    hashIndex = _HashPort(origSrcPort);
    SpinlockAcquire(&sUdpBucketLocks[hashIndex]);

    pCurr = spUdpHashBuckets[hashIndex];
    while (pCurr != NULL)
    {
      if (pCurr->localPort == origSrcPort &&
          (pCurr->localIPAddress == IPV4_ADDR_ANY ||
           pCurr->localIPAddress == kpErrorInfo->origSrcIP))
      {
        /* RFC 1122 4.1.3.3: Deliver async ICMP errors to connected sockets
         * matching the exact remote (origDstIP, origDstPort) peer */
        if (pCurr->remoteIPAddress == kpErrorInfo->origDstIP &&
            pCurr->remotePort == origDstPort)
        {
          pTarget = pCurr;
          SpinlockAcquire(&pTarget->lock);
          break;
        }
      }
      pCurr = pCurr->pNext;
    }

    SpinlockRelease(&sUdpBucketLocks[hashIndex]);

    /* Record pending error & Path MTU under pTarget->lock */
    if (pTarget != NULL)
    {
      if (pTarget->closing == false)
      {
        mappedErr = _UDPMapICMPErrorToErrno(kpErrorInfo->icmpType,
                                            kpErrorInfo->icmpCode);

        /* Update Path MTU when router reports Fragmentation Needed (Code 4) */
        if (kpErrorInfo->icmpType == ICMP_TYPE_DEST_UNREACHABLE &&
            kpErrorInfo->icmpCode == ICMP_CODE_FRAG_NEEDED &&
            kpErrorInfo->nextHopMtu >= (IPV4_HEADER_MIN_LEN +
                                        sizeof(S_UDPHeader)) &&
            (pTarget->pathMTU == 0U ||
             kpErrorInfo->nextHopMtu < pTarget->pathMTU))
        {
          pTarget->pathMTU = kpErrorInfo->nextHopMtu;
        }

        if (pTarget->pendingError == 0)
        {
          shouldWake = true;
          _UDPReferenceEndpoint(pTarget);
        }
        pTarget->pendingError = mappedErr;

        KERNEL_DEBUG(UDP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Delivered ICMP error (type=%u, code=%u -> %d, mtu=%u) "
                     "to UDP port %u",
                     kpErrorInfo->icmpType,
                     kpErrorInfo->icmpCode,
                     mappedErr,
                     pTarget->pathMTU,
                     origSrcPort);
      }

      SpinlockRelease(&pTarget->lock);

      /* Wake any thread sleeping in UDPReceiveFrom() outside all locks */
      if (shouldWake == true)
      {
        error = KernelSemaphorePost(&pTarget->rxSemaphore);
        UDP_ASSERT(error == NO_ERROR,
                    "Failed to signal UDP endpoint semaphore",
                    error);
        _UDPReleaseEndpoint(pTarget);
      }
    }
  }
}
/************************************ EOF *************************************/