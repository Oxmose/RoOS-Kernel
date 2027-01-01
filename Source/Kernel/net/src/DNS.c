/*******************************************************************************
 * @file DNS.c
 *
 * @see DNS.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 04/12/2026
 *
 * @version 1.0
 *
 * @brief DNS protocol manager.
 *
 * @details DNS protocol manager. The functions of this module allows to
 * abtract the use of the DNS protocol and its management. The DNS
 * protocol provides a simple interface to manage the DNS protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <UDP.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <Memory.h>
#include <Critical.h>
#include <NetBuffer.h>
#include <Scheduler.h>
#include <NetManager.h>
#include <TimerManager.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <DNS.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "DNS"

/** @brief Maximum length of a hostname. */
#define DNS_MAX_HOSTNAME_LENGTH 255U
/** @brief Size of the DNS cache. */
#define DNS_CACHE_SIZE 256U
/** @brief Size of the DNS hash table. */
#define DNS_TABLE_SIZE 512U
/** @brief Invalid index value for DNS cache entries. */
#define DNS_INVALID_IDX -1
/** @brief DNS server UDP port (host byte order). */
#define DNS_SERVER_PORT 53U
/** @brief Maximum number of CNAME redirects allowed. */
#define DNS_MAX_CNAME_REDIRECTS 16U
/** @brief Maximum number of pointer hops allowed when decoding a DNS name. */
#define DNS_MAX_POINTER_HOPS 16U
/** @brief Minimum TTL value for DNS cache entries in seconds. */
#define DNS_MIN_TTL_SEC 5U
/** @brief Maximum TTL value for DNS cache entries in seconds. */
#define DNS_MAX_TTL_SEC 86400U
/** @brief Maximum size of a DNS packet. */
#define DNS_MAX_PACKET_SIZE 512U
/** @brief Maximum number of retries for DNS queries. */
#define DNS_MAX_RETRIES 3U
/** @brief DNS class for Internet (IN). */
#define DNS_CLASS_IN 1U
/** @brief DNS flags: Query/Response. */
#define DNS_FLAG_QR 0x8000U
/** @brief DNS flags: Truncated message. */
#define DNS_FLAG_TC 0x0200U
/** @brief DNS flags: Recursion Desired. */
#define DNS_FLAG_RD 0x0100U
/** @brief DNS response code mask. */
#define DNS_RCODE_MASK 0x000FU
/** @brief DNS response code: No error. */
#define DNS_RCODE_NOERROR 0U
/** @brief DNS response code: Format error. */
#define DNS_RCODE_NXDOMAIN 3U
/** @brief DNS response timeout in nanoseconds. */
#define DNS_RESPONSE_TIMEOUT_NS 500000000ULL
/** @brief DNS response delay in nanoseconds. */
#define DNS_RESPONSE_DELAY_NS 10000000ULL

/* Check that the DNS hash table is larger than the DNS cache. */
#if DNS_TABLE_SIZE < DNS_CACHE_SIZE
#error "DNS_TABLE_SIZE must be greater than or equal to DNS_CACHE_SIZE"
#endif
#define IS_POWER_OF_TWO(x) ((x) > 0 && (((x) & ((x) - 1)) == 0))
static_assert(IS_POWER_OF_TWO(DNS_TABLE_SIZE),
              "DNS_TABLE_SIZE must be a power of two");
static_assert(IS_POWER_OF_TWO(DNS_CACHE_SIZE),
              "DNS_CACHE_SIZE must be a power of two");

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief DNS entry type enumeration. */
typedef enum
{
  /** @brief DNS entry type for A records. */
  DNS_ENTRY_TYPE_A = 1,
  /** @brief DNS entry type for AAAA records. */
  DNS_ENTRY_TYPE_AAAA = 28,
  /** @brief DNS entry type for canonical names (CNAME). */
  DNS_ENTRY_TYPE_CNAME = 5,
} E_DNSEntryType;

/** @brief DNS IP entry structure. */
typedef struct
{
  /** @brief The IP address in network byte order. */
  union
  {
    /** @brief The IP address in network byte order. */
    uint32_t ipv4Address;
    /** @brief The IP address as an array of bytes. */
    uint8_t ipv6Address[16];
  };
} S_DNSIpEntry;

/** @brief DNS cache entry structure. */
typedef struct
{
  /** @brief Hostname associated with the IP address. */
  char hostname[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief Resolved IP address for the hostname. */
  S_DNSIpEntry ipEntry;
  /** @brief Timestamp of when the entry will be invalidated. */
  uint64_t ttlEnd;
  /** @brief Type of the DNS entry (A, AAAA, CNAME, etc.). */
  E_DNSEntryType entryType;

  /** @brief Hash value of the hostname for quick lookup. */
  uint64_t nameHash;
  /** @brief Hash table pointers for collision resolution. */
  int16_t hashNext;
  /** @brief LRU (Least Recently Used) pointers for cache eviction. */
  int16_t lruPrev;
  /** @brief LRU (Least Recently Used) pointers for cache eviction. */
  int16_t lruNext;
  /** @brief Flag indicating whether the cache entry is valid. */
  bool isValid;
} S_DNSCacheEntry;

/** @brief Context structure for DNS resolution */
typedef struct
{
  /** @brief The clean hostname being resolved */
  char cleanHostname[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief The current hostname being resolved */
  char currentName[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief The next CNAME to follow, if any */
  char nextCname[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief Flag indicating if a CNAME redirection occurred */
  char rrName[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief The target hostname for the DNS query */
  char targetName[DNS_MAX_HOSTNAME_LENGTH + 1];
  /** @brief Flag indicating if a CNAME redirection occurred */
  uint8_t queryBuffer[DNS_MAX_PACKET_SIZE];
  /** @brief Buffer to hold the DNS response */
  uint8_t responseBuffer[DNS_MAX_PACKET_SIZE];
} S_ResolveContext;

/** @brief DNS header structure. */
typedef struct
{
  /** @brief Transaction ID for the DNS query. */
  uint16_t transactionId;
  /** @brief Flags for the DNS query. */
  uint16_t flags;
  /** @brief Number of questions in the DNS query. */
  uint16_t questionCount;
  /** @brief Number of answers in the DNS response. */
  uint16_t answerCount;
  /** @brief Number of authority records in the DNS response. */
  uint16_t authorityCount;
  /** @brief Number of additional records in the DNS response. */
  uint16_t additionalCount;
} __attribute__((packed)) S_DNSHeader;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the DNS driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the DNS driver to ensure correctness of
 * execution. Due to the critical nature of the DNS driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define DNS_ASSERT(COND, MSG, ERROR) {              \
  if ((COND) == false)                              \
  {                                                 \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);   \
  }                                                 \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Convert a character to lowercase.
 *
 * @details This function converts a given character to its lowercase equivalent
 * if it is an uppercase letter. If the character is not an uppercase letter,
 * it returns the character unchanged.
 *
 * @param[in] kChar The character to convert.
 *
 * @return The lowercase equivalent of the character, or the character itself if
 * it is not an uppercase letter.
 */
static inline char _ToLowerCase(const char kChar);

/**
 * @brief Hash a domain name.
 *
 * @details This function computes a hash value for a given domain name using
 * the FNV-1a hashing algorithm. The hash is case-insensitive, meaning that
 * uppercase and lowercase letters are treated as equivalent.
 *
 * @param[in] kpName The domain name to hash.
 *
 * @return The computed hash value for the domain name.
 */
static uint64_t _HashDomain(const char* kpName);

/**
 * @brief Compare two domain names for equality.
 *
 * @details This function compares two domain names in a case-insensitive manner.
 * It returns true if the domain names are equal, and false otherwise.
 *
 * @param[in] kpDomainA The first domain name to compare.
 * @param[in] kpDomainB The second domain name to compare.
 *
 * @return true if the domain names are equal, false otherwise.
 */
static bool _CompareDomains(const char* kpDomainA, const char* kpDomainB);

/**
 * @brief Copy a domain name to a destination buffer.
 *
 * @details This function copies a domain name from the source string to the
 * destination buffer, converting all characters to lowercase. The destination
 * buffer must be large enough to hold the domain name and a null terminator.
 *
 * @param[out] pDst The destination buffer where the domain name will be copied.
 * @param[in] kpSrc The source string containing the domain name to copy.
 */
static void _CopyDomainName(char* pDst, const char* kpSrc);

/**
 * @brief Unlink a cache entry from the LRU list.
 *
 * @details This function removes a cache entry from the LRU (Least Recently Used)
 * list, updating the previous and next pointers of adjacent entries accordingly.
 *
 * @param[in] kIdx The index of the cache entry to unlink.
 */
static void _UnlinkCache(const int16_t kIdx);

/**
 * @brief Link a cache entry to the head of the LRU list.
 *
 * @details This function adds a cache entry to the head of the LRU (Least Recently Used)
 * list, updating the previous and next pointers of adjacent entries accordingly.
 *
 * @param[in] kIdx The index of the cache entry to link.
 */
static void _LinkCache(const int16_t kIdx);

/**
 * @brief Remove a cache entry from the hash table.
 *
 * @details This function removes a cache entry from the hash table, updating
 * the linked list of entries in the corresponding hash bucket.
 *
 * @param[in] kIdx The index of the cache entry to remove.
 */
static void _RemoveEntry(const int16_t kIdx);

/**
 * @brief Free a cache entry and add it to the free list.
 *
 * @details This function marks a cache entry as invalid and adds it to the
 * free list, making it available for future use.
 *
 * @param[in] kIdx The index of the cache entry to free.
 */
static void _FreeEntry(const int16_t kIdx);

/**
 * @brief Initialize the DNS cache.
 *
 * @details This function initializes the DNS cache, setting up the LRU list,
 * free list, and hash table. It prepares the cache for use by clearing all
 * entries and marking them as invalid.
 */
static void _InitCache(void);

/**
 * @brief Find a cache entry for a given hostname and type.
 *
 * @details This function searches the DNS cache for an entry matching the
 * specified hostname and entry type. If a valid entry is found and it has not
 * expired, the resolved IP address is returned in the provided output parameter.
 *
 * @param[in] kpHostname The hostname to search for.
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[in] kTime The current time used to check for entry expiration.
 * @param[out] pIpEntry Pointer to a variable where the resolved IP address will be stored.
 *
 * @return true if a valid entry was found, false otherwise.
 */
static bool _FindEntry(const char*          kpHostname,
                       const E_DNSEntryType kType,
                       const uint64_t       kTime,
                       S_DNSIpEntry*        pIpEntry);

/**
 * @brief Add a new entry to the DNS cache.
 *
 * @details This function adds a new entry to the DNS cache for the specified
 * hostname and entry type. If the cache is full, it evicts the least recently
 * used entry to make space for the new entry. The resolved IP address is stored
 * in the provided IP entry structure.
 *
 * @param[in] kpHostname The hostname for which to add a cache entry.
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[in] kpIpEntry Pointer to the resolved IP address to store in the
 * cache.
 * @param[in] kTime The current time used to set the timestamp for the new
 * entry.
 */
static void _AddEntry(const char*          kpHostname,
                      const E_DNSEntryType kType,
                      const S_DNSIpEntry*  kpIpEntry,
                      const uint64_t       kTime);


/**
 * @brief Parse an IPv4 literal string into a 32-bit IP address.
 *
 * @details This function parses a string representing an IPv4 address in
 * dotted-decimal notation (e.g., "192.168.1.1") and converts it to a 32-bit
 * unsigned integer.
 *
 * @param[in] kpStr The string to parse.
 * @param[out] pOutIPv4 Pointer to a variable where the parsed IP address will
 * be stored.
 *
 * @return true if the string was successfully parsed, false otherwise.
 */
static bool _ParseIPv4Literal(const char* kpStr, uint32_t* pOutIPv4);

/**
 * @brief Parse an IPv6 literal string into a 16-byte IP address.
 *
 * @details This function parses a string representing an IPv6 address in
 * standard notation (e.g., "2001:0db8:85a3:0000:0000:8a2e:0370:7334") and
 * converts it to a 16-byte array.
 *
 * @param[in] kpStr The string to parse.
 * @param[out] outIPv6 Pointer to a 16-byte array where the parsed IP address
 * will be stored.
 *
 * @return true if the string was successfully parsed, false otherwise.
 */
static bool _ParseIPv6Literal(const char* kpStr, uint8_t outIPv6[16]);
/**
 * @brief Strip the trailing dot from a hostname if present.
 *
 * @details This function removes the trailing dot from a hostname string if
 * it exists. The trailing dot is often used to indicate a fully qualified
 * domain name (FQDN).
 *
 * @param[in,out] pHostname The hostname string to modify.
 */
static void _StripTrailingDot(char* pHostname);

/**
 * @brief Process a DNS response packet.
 *
 * @details This function processes a DNS response packet, extracting the
 * resolved IP address for the specified hostname and entry type. It handles
 * CNAME redirection if necessary and updates the provided output parameters
 * accordingly.
 *
 * @param[in] pContext Pointer to the context structure containing query
 * information.
 * @param[in] kResponseLen The length of the DNS response packet.
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[out] pResolvedIP Pointer to a variable where the resolved IP address
 * will be stored in network byte order.
 * @param[out] pCnameRedirected Pointer to a boolean indicating whether
 * CNAME redirection occurred.
 * @param[out] pQuerySuccess Pointer to a boolean indicating whether the query
 * was successful.
 * @param[out] pTtlSec Pointer to a variable where the TTL of the resolved
 * entry will be stored in seconds.
 * @param[in] txId The transaction ID of the DNS query to match the response
 * against.
 * @param[in] srcIp The source IP address from which the response was received.
 * @param[in] srcPort The source port from which the response was received.
 * @param[in] dnsIp The IP address of the DNS server that sent the response.
 *
 * @return 0 on success, or a negative error code on failure.
 */
static int32_t _ProcessDNSResponse(S_ResolveContext*    pContext,
                                   const size_t         kResponseLen,
                                   const E_DNSEntryType kType,
                                   void*                pResolvedIP,
                                   bool*                pCnameRedirected,
                                   bool*                pQuerySuccess,
                                   uint32_t*            pTtlSec,
                                   const uint16_t       txId,
                                   const uint32_t       srcIp,
                                   const uint16_t       srcPort,
                                   const uint32_t       dnsIp);

/**
 * @brief Send a DNS query for a given hostname and type.
 *
 * @details This function sends a DNS query for the specified hostname and
 * entry type (A, AAAA, etc.) to the provided DNS server IP address. It waits
 * for a response and processes it, handling CNAME redirection if necessary.
 *
 * @param[in] pContext Pointer to the context structure containing query
 * information.
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[out] pResolvedIP Pointer to a variable where the resolved IP address
 * will be stored in network byte order.
 * @param[in] pDnsIp Pointer to the DNS server IP address to query.
 * @param[out] pNextCname Pointer to a buffer where the next CNAME will be
 * stored if redirection occurs.
 * @param[out] pQuerySuccess Pointer to a boolean indicating whether the query
 * was successful.
 * @param[out] pTtlSec Pointer to a variable where the TTL of the resolved
 * entry will be stored in seconds.
 *
 * @return 0 on success, or a negative error code on failure.
*/
static int32_t _SendDNSQuery(S_ResolveContext*    pContext,
                             const E_DNSEntryType kType,
                             void*                pResolvedIP,
                             const uint32_t*      pDnsIp,
                             bool*                pCnameRedirected,
                             bool*                pQuerySuccess,
                             uint32_t*            pTtlSec);

/**
 * @brief Perform a DNS query for a given hostname and type.
 *
 * @details This function performs a DNS query for the specified hostname and
 * entry type (A, AAAA, etc.) using the provided list of DNS server IPs. It
 * handles CNAME redirection and returns the resolved IP address if successful.
 *
 * @param[in] pContext Pointer to the context structure containing query
 * information.
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[out] pResolvedIP Pointer to a variable where the resolved IP address
 * will be stored in network byte order.
 * @param[in] pDnsIps Array of DNS server IP addresses to query.
 * @param[in] kDnsCount The number of DNS server IPs in the array.
 *
 * @return 0 on success, or a negative error code on failure.
 */
static int32_t _PerformDNSQuery(S_ResolveContext*    pContext,
                                const E_DNSEntryType kType,
                                void*                pResolvedIP,
                                uint32_t*            pDnsIps,
                                const size_t         kDnsCount);

/**
 * @brief Resolve a hostname to an IP address using DNS.
 *
 * @details This function resolves a given hostname to its corresponding IP
 * address using the DNS protocol. It performs a DNS query and waits for the
 * response. If the resolution is successful, the resolved IP address is stored
 * in the provided output parameter.
 *
 * @param[in] kpHostname The hostname to resolve (e.g., "example.com").
 * @param[in] kType The type of DNS entry (A, AAAA, etc.).
 * @param[out] pResolvedIP Pointer to a variable where the resolved IP address
 * will be stored in network byte order.
 *
 * @return 0 on success, or a negative error code on failure.
 */
static int32_t _Resolve(const char*          kpHostname,
                        const E_DNSEntryType kType,
                        void*                pResolvedIP);

/**
 * @brief Encode a hostname into the DNS query format.
 *
 * @details This function encodes a given hostname into the DNS query format,
 * which consists of a series of labels prefixed by their length. The encoded
 * hostname is written to the provided output buffer.
 *
 * @param[in] kpHostname The hostname to encode (e.g., "example.com").
 * @param[out] pOutBuf Pointer to the output buffer where the encoded hostname
 * will be written.
 * @param[in] kMaxLen The maximum length of the output buffer.
 * @param[out] pOutWritten Pointer to a variable where the number of bytes
 * written to the output buffer will be stored.
 *
 * @return 0 on success, or a negative error code on failure.
 */
static int32_t _EncodeQName(const char*  kpHostname,
                            uint8_t*     pOutBuf,
                            const size_t kMaxLen,
                            size_t*      pOutWritten);

/**
 * @brief Decode a hostname from the DNS response format.
 *
 * @details This function decodes a hostname from the DNS response format,
 * which may include compression pointers. The decoded hostname is written to
 * the provided output buffer.
 *
 * @param[in] kpPacket Pointer to the DNS response packet.
 * @param[in] kPacketLen The length of the DNS response packet.
 * @param[in] kStartOffset The offset in the packet where the encoded hostname
 * starts.
 * @param[out] pOutName Pointer to the output buffer where the decoded hostname
 * will be written.
 * @param[in] kOutMaxLen The maximum length of the output buffer.
 * @param[out] pWireConsumed Pointer to a variable where the number of bytes
 * consumed from the packet will be stored.
 *
 * @return 0 on success, or a negative error code on failure.
 */
static int32_t _DecodeName(const uint8_t* kpPacket,
                           const size_t   kPacketLen,
                           const size_t   kStartOffset,
                           char*          pOutName,
                           const size_t   kOutMaxLen,
                           size_t*        pWireConsumed);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief DNS cache array. */
static S_DNSCacheEntry *spDnsCache;
/** @brief Array of hash table heads. */
static int16_t *spDnsHashTable;
/** @brief Head of the LRU list. */
static int16_t sDnsLRUHead;
/** @brief Tail of the LRU list. */
static int16_t sDnsLRUTail;
/** @brief Head of the free list. */
static int16_t sDnsFreeListHead;
/** @brief Spinlock for synchronizing access to the DNS cache. */
static T_Spinlock sDnsCacheLock;
/** @brief Counter for generating unique DNS transaction IDs. */
static T_U32Atomic sTransId;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static inline char _ToLowerCase(const char kChar)
{
  return (kChar >= 'A' && kChar <= 'Z') ? (char)(kChar + ('a' - 'A')) : kChar;
}

static uint64_t _HashDomain(const char* kpName)
{
  size_t i;
  uint64_t hash;

  /* Perform the hash calculation (FNV-1a hash). */
  hash = 14695981039346656037ULL;
  for (i = 0; kpName[i] != '\0'; ++i)
  {
    hash ^= (uint8_t)_ToLowerCase(kpName[i]);
    hash *= 1099511628211ULL;
  }
  return hash;
}

static bool _CompareDomains(const char* kpDomainA, const char* kpDomainB)
{
  size_t i;
  bool   isEqual;

  isEqual = true;
  i       = 0;
  while (kpDomainA[i] != '\0' && kpDomainB[i] != '\0')
  {
    if (_ToLowerCase(kpDomainA[i]) != _ToLowerCase(kpDomainB[i]))
    {
      isEqual = false;
      break;
    }
    ++i;
  }
  return isEqual && kpDomainA[i] == kpDomainB[i];
}

static void _CopyDomainName(char* pDst, const char* kpSrc)
{
  size_t i;

  for (i = 0; i < DNS_MAX_HOSTNAME_LENGTH && kpSrc[i] != '\0'; ++i)
  {
    pDst[i] = _ToLowerCase(kpSrc[i]);
  }
  pDst[i] = '\0';
}

static void _UnlinkCache(const int16_t kIdx)
{
  int16_t prev;
  int16_t next;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Unlinking cache entry at index %d",
               kIdx);

  prev = spDnsCache[kIdx].lruPrev;
  next = spDnsCache[kIdx].lruNext;

  if (prev != DNS_INVALID_IDX)
  {
    spDnsCache[prev].lruNext = next;
  }
  else
  {
    sDnsLRUHead = next;
  }

  if (next != DNS_INVALID_IDX)
  {
    spDnsCache[next].lruPrev = prev;
  }
  else
  {
    sDnsLRUTail = prev;
  }

  spDnsCache[kIdx].lruPrev = DNS_INVALID_IDX;
  spDnsCache[kIdx].lruNext = DNS_INVALID_IDX;
}

static void _LinkCache(const int16_t kIdx)
{
  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Linking cache entry at index %d to LRU head",
               kIdx);

  spDnsCache[kIdx].lruPrev = DNS_INVALID_IDX;
  spDnsCache[kIdx].lruNext = sDnsLRUHead;

  if (sDnsLRUHead != DNS_INVALID_IDX)
  {
    spDnsCache[sDnsLRUHead].lruPrev = kIdx;
  }
  sDnsLRUHead = kIdx;

  if (sDnsLRUTail == DNS_INVALID_IDX)
  {
    sDnsLRUTail = kIdx;
  }
}

static void _RemoveEntry(const int16_t kIdx)
{
  uint32_t entry;
  int16_t  curr;
  int16_t  prev;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Removing cache entry at index %d from hash table",
               kIdx);

  entry = (uint32_t)(spDnsCache[kIdx].nameHash & (DNS_TABLE_SIZE - 1));
  curr  = spDnsHashTable[entry];
  prev  = DNS_INVALID_IDX;

  while (curr != DNS_INVALID_IDX)
  {
    if (curr == kIdx)
    {
      if (prev != DNS_INVALID_IDX)
      {
        spDnsCache[prev].hashNext = spDnsCache[curr].hashNext;
      }
      else
      {
        spDnsHashTable[entry] = spDnsCache[curr].hashNext;
      }
      spDnsCache[kIdx].hashNext = DNS_INVALID_IDX;
      return;
    }
    prev = curr;
    curr = spDnsCache[curr].hashNext;
  }
}

static void _FreeEntry(const int16_t kIdx)
{
  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Freeing cache entry at index %d",
               kIdx);

  spDnsCache[kIdx].isValid = false;
  spDnsCache[kIdx].hashNext = sDnsFreeListHead;
  sDnsFreeListHead = kIdx;
}

static void _InitCache(void)
{
  size_t i;

  sDnsLRUHead = DNS_INVALID_IDX;
  sDnsLRUTail = DNS_INVALID_IDX;
  sDnsFreeListHead = 0;

  for (i = 0; i < DNS_CACHE_SIZE; ++i)
  {
    spDnsCache[i].isValid = false;
    spDnsCache[i].hashNext = (int16_t)(i + 1);
    spDnsCache[i].lruPrev = DNS_INVALID_IDX;
    spDnsCache[i].lruNext = DNS_INVALID_IDX;
  }
  spDnsCache[DNS_CACHE_SIZE - 1].hashNext = DNS_INVALID_IDX;

  for (i = 0; i < DNS_TABLE_SIZE; ++i)
  {
    spDnsHashTable[i] = DNS_INVALID_IDX;
  }
}

static bool _FindEntry(const char*          kpHostname,
                       const E_DNSEntryType kType,
                       const uint64_t       kTime,
                       S_DNSIpEntry*        pIpEntry)
{
  uint64_t nameHash;
  uint32_t entry;
  int16_t  curr;
  bool     found;
  uint32_t intState;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Searching for cache entry: hostname='%s', type=%d",
               kpHostname,
               kType);

  found = false;
  if (kpHostname != NULL && kpHostname[0] != '\0')
  {
    nameHash = _HashDomain(kpHostname);
    entry    = (uint32_t)(nameHash & (DNS_TABLE_SIZE - 1));

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sDnsCacheLock);

    curr = spDnsHashTable[entry];
    while (curr != DNS_INVALID_IDX)
    {
      if (spDnsCache[curr].isValid &&
          spDnsCache[curr].entryType == kType &&
          spDnsCache[curr].nameHash == nameHash &&
          _CompareDomains(spDnsCache[curr].hostname, kpHostname))
      {
        if (kTime < spDnsCache[curr].ttlEnd)
        {
          /* Update the LRU list */
          _UnlinkCache(curr);
          _LinkCache(curr);

          /* Return the IP entry */
          if (kType == DNS_ENTRY_TYPE_A)
          {
            memcpy(pIpEntry, &spDnsCache[curr].ipEntry, sizeof(uint32_t));
          }
          else if (kType == DNS_ENTRY_TYPE_AAAA)
          {
            memcpy(pIpEntry, &spDnsCache[curr].ipEntry, sizeof(uint8_t) * 16);
          }
          else
          {
            /* Unsupported entry type */
            break;
          }

          KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Cache hit for hostname='%s', type=%d",
                       kpHostname,
                       kType);
          found = true;
        }
        else
        {
          _RemoveEntry(curr);
          _UnlinkCache(curr);
          _FreeEntry(curr);
        }
        break;
      }
      curr = spDnsCache[curr].hashNext;
    }

    SpinlockReleaseISR(&sDnsCacheLock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Cache search result for hostname='%s', type=%d: %s",
               kpHostname,
               kType,
               found ? "found" : "not found");

  return found;
}

static void _AddEntry(const char*          kpHostname,
                      const E_DNSEntryType kType,
                      const S_DNSIpEntry*  kpIpEntry,
                      const uint64_t       kTime)
{
  uint64_t nameHash;
  uint32_t entry;
  int16_t  newIdx;
  uint32_t intState;
  bool     found;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Adding cache entry: hostname='%s', type=%d",
               kpHostname,
               kType);

  if (kpHostname != NULL &&
      kpHostname[0] != '\0' &&
      (kType == DNS_ENTRY_TYPE_A || kType == DNS_ENTRY_TYPE_AAAA))
  {
    nameHash = _HashDomain(kpHostname);
    entry    = (uint32_t)(nameHash & (DNS_TABLE_SIZE - 1));
    found    = false;

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sDnsCacheLock);

    /* Search if already exist */
    newIdx = spDnsHashTable[entry];
    while (newIdx != DNS_INVALID_IDX)
    {
      if (spDnsCache[newIdx].isValid &&
          spDnsCache[newIdx].entryType == kType &&
          spDnsCache[newIdx].nameHash == nameHash &&
          _CompareDomains(spDnsCache[newIdx].hostname, kpHostname))
      {
        /* Save the IP entry and update the TTL */
        if (kType == DNS_ENTRY_TYPE_A)
        {
          memcpy(&spDnsCache[newIdx].ipEntry, kpIpEntry, sizeof(uint32_t));
        }
        else if (kType == DNS_ENTRY_TYPE_AAAA)
        {
          memcpy(&spDnsCache[newIdx].ipEntry, kpIpEntry, sizeof(uint8_t) * 16);
        }
        spDnsCache[newIdx].ttlEnd = kTime;

        /* Update the LRU list */
        _UnlinkCache(newIdx);
        _LinkCache(newIdx);

        found = true;
        break;
      }
      newIdx = spDnsCache[newIdx].hashNext;
    }

    if (found == false)
    {
      /* Check if there's a free entry */
      if (sDnsFreeListHead == DNS_INVALID_IDX)
      {
        /* Evict the least recently used entry */
        newIdx = sDnsLRUTail;
        _RemoveEntry(newIdx);
        _UnlinkCache(newIdx);
      }
      else
      {
        newIdx = sDnsFreeListHead;
        sDnsFreeListHead = spDnsCache[newIdx].hashNext;
      }

      /* Fill in the new cache entry */
      _CopyDomainName(spDnsCache[newIdx].hostname, kpHostname);
      if (kType == DNS_ENTRY_TYPE_A)
      {
        memcpy(&spDnsCache[newIdx].ipEntry, kpIpEntry, sizeof(uint32_t));
      }
      else
      {
        memcpy(&spDnsCache[newIdx].ipEntry, kpIpEntry, sizeof(uint8_t) * 16);
      }
      spDnsCache[newIdx].ttlEnd = kTime;
      spDnsCache[newIdx].entryType = kType;
      spDnsCache[newIdx].nameHash = nameHash;
      spDnsCache[newIdx].isValid = true;

      /* Link into the hash table */
      spDnsCache[newIdx].hashNext = spDnsHashTable[entry];
      spDnsHashTable[entry] = newIdx;

      /* Link into the LRU list */
      _LinkCache(newIdx);
    }

    SpinlockReleaseISR(&sDnsCacheLock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

static bool _ParseIPv4Literal(const char* kpStr, uint32_t* pOutIPv4)
{
  uint8_t  octets[4];
  uint32_t partIdx;
  uint32_t val;
  bool     hasDigits;
  bool     isValid;
  size_t   i;
  char     c;

  isValid   = false;
  partIdx   = 0U;
  val       = 0U;
  hasDigits = false;

  if (kpStr != NULL && pOutIPv4 != NULL)
  {
    for (i = 0U; kpStr[i] != '\0'; ++i)
    {
      c = kpStr[i];
      if (c >= '0' && c <= '9')
      {
        val = (val * 10U) + (uint32_t)(c - '0');
        if (val > 255U)
        {
          partIdx = 5U;
          break;
        }
        hasDigits = true;
      }
      else if (c == '.')
      {
        if (hasDigits == false || partIdx >= 3U)
        {
          partIdx = 5U;
          break;
        }
        octets[partIdx++] = (uint8_t)val;
        val               = 0U;
        hasDigits         = false;
      }
      else
      {
        partIdx = 5U;
        break;
      }
    }

    if (partIdx == 3U && hasDigits == true)
    {
      octets[3] = (uint8_t)val;
      memcpy(pOutIPv4, octets, sizeof(uint32_t));
      isValid = true;
    }
  }

  return isValid;
}

static bool _ParseIPv6Literal(const char* kpStr, uint8_t outIPv6[16])
{
  uint16_t groups[8];
  int32_t  doubleColonIdx;
  uint32_t groupCount;
  uint32_t val;
  uint32_t digits;
  uint32_t ipv4Mapped;
  size_t   i;
  bool     isValid;
  char     c;
  int32_t  hex;
  size_t   v4Start;
  uint32_t zeros;
  uint32_t tail;

  isValid        = false;
  doubleColonIdx = -1;
  groupCount     = 0U;
  val            = 0U;
  digits         = 0U;
  memset(groups, 0, sizeof(groups));

  if (kpStr != NULL && outIPv6 != NULL && kpStr[0] != '\0')
  {
    i = 0U;
    if (kpStr[0] == ':')
    {
      if (kpStr[1] != ':')
      {
        return false;
      }
      doubleColonIdx = 0;
      i              = 2U;
    }

    while (kpStr[i] != '\0')
    {
      c = kpStr[i];
      hex = -1;

      if (c >= '0' && c <= '9')
      {
        hex = c - '0';
      }
      else if (c >= 'a' && c <= 'f')
      {
        hex = 10 + (c - 'a');
      }
      else if (c >= 'A' && c <= 'F')
      {
        hex = 10 + (c - 'A');
      }

      if (hex >= 0)
      {
        if (digits >= 4U || groupCount >= 8U)
        {
          return false;
        }
        val = (val << 4U) | (uint32_t)hex;
        ++digits;
        ++i;
      }
      else if (c == ':')
      {
        if (digits == 0U || groupCount >= 8U)
        {
          return false;
        }
        groups[groupCount++] = (uint16_t)val;
        val                  = 0U;
        digits               = 0U;
        ++i;

        if (kpStr[i] == ':')
        {
          if (doubleColonIdx >= 0)
          {
            return false;
          }
          doubleColonIdx = (int32_t)groupCount;
          ++i;
        }
        else if (kpStr[i] == '\0')
        {
          return false;
        }
      }
      else if (c == '.' && digits > 0U && groupCount <= 6U)
      {
        /* Backtrack to start of current decimal octet for embedded IPv4 */
        v4Start = i - digits;
        if (_ParseIPv4Literal(&kpStr[v4Start], &ipv4Mapped) == false)
        {
          return false;
        }
        groups[groupCount++] = NTOHS((uint16_t)(ipv4Mapped & 0xFFFFU));
        groups[groupCount++] = NTOHS((uint16_t)(ipv4Mapped >> 16U));
        digits               = 0U;
        while (kpStr[i] != '\0')
        {
          ++i;
        }
        break;
      }
      else
      {
        return false;
      }
    }

    if (digits > 0U)
    {
      if (groupCount >= 8U)
      {
        return false;
      }
      groups[groupCount++] = (uint16_t)val;
    }

    if ((doubleColonIdx >= 0 && groupCount < 8U) ||
        (doubleColonIdx < 0 && groupCount == 8U))
    {
      zeros = 8U - groupCount;
      if (doubleColonIdx >= 0)
      {
        tail = groupCount - (uint32_t)doubleColonIdx;
        memmove(&groups[(uint32_t)doubleColonIdx + zeros],
                &groups[doubleColonIdx],
                tail * sizeof(uint16_t));
        memset(&groups[doubleColonIdx], 0, zeros * sizeof(uint16_t));
      }
      for (i = 0U; i < 8U; ++i)
      {
        outIPv6[i * 2U]      = (uint8_t)(groups[i] >> 8U);
        outIPv6[i * 2U + 1U] = (uint8_t)(groups[i] & 0xFFU);
      }
      isValid = true;
    }
  }

  return isValid;
}

static void _StripTrailingDot(char* pHostname)
{
  size_t len;

  if (pHostname != NULL)
  {
    len = strnlen(pHostname, DNS_MAX_HOSTNAME_LENGTH);
    while (len > 0U && pHostname[len - 1U] == '.')
    {
      pHostname[len - 1U] = '\0';
      len--;
    }
  }
}

static int32_t _ProcessDNSResponse(S_ResolveContext*    pContext,
                                   const size_t         kResponseLen,
                                   const E_DNSEntryType kType,
                                   void*                pResolvedIP,
                                   bool*                pCnameRedirected,
                                   bool*                pQuerySuccess,
                                   uint32_t*            pTtlSec,
                                   const uint16_t       txId,
                                   const uint32_t       srcIp,
                                   const uint16_t       srcPort,
                                   const uint32_t       dnsIp)
{
  S_DNSHeader* pHeader;
  uint16_t     flags;
  int32_t      result;
  uint8_t      rCode;
  uint16_t     answerCount;
  uint16_t     questionCount;
  size_t       offset;
  size_t       i;
  size_t       consumed;
  uint16_t     rrType;
  uint16_t     rrClass;
  uint32_t     rrTtl;
  uint16_t     rrDataLen;
  uint16_t     raw16;
  uint32_t     raw32;
  uint16_t     qType;
  uint16_t     qClass;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Processing DNS response for hostname='%s', type=%d",
               pContext->currentName,
               kType);

  result = 0;
  if (kResponseLen >= sizeof(S_DNSHeader))
  {
    pHeader = (S_DNSHeader*)pContext->responseBuffer;
    flags   = NTOHS(pHeader->flags);
    if (pHeader->transactionId == txId &&
        (flags & DNS_FLAG_QR) != 0 &&
        (flags & DNS_FLAG_TC) == 0 &&
        srcIp == dnsIp &&
        srcPort == DNS_SERVER_PORT)
    {
      rCode = (uint8_t)(flags & DNS_RCODE_MASK);
      if (rCode == DNS_RCODE_NOERROR)
      {
        offset = sizeof(S_DNSHeader);
        questionCount = NTOHS(pHeader->questionCount);
        answerCount   = NTOHS(pHeader->answerCount);

        strncpy(pContext->targetName,
                pContext->currentName,
                DNS_MAX_HOSTNAME_LENGTH);
        pContext->targetName[DNS_MAX_HOSTNAME_LENGTH] = '\0';

        /* Walk through the question section */
        for (i = 0; i < questionCount; ++i)
        {
          consumed = 0;
          result = _DecodeName(pContext->responseBuffer,
                               kResponseLen,
                               offset,
                               pContext->rrName,
                               sizeof(pContext->rrName),
                               &consumed);
          if (result < 0 || (offset + consumed + 4) > kResponseLen)
          {
            result = -EPROTO;
            break;
          }
          if (i == 0U)
          {
            memcpy(&raw16, &pContext->responseBuffer[offset + consumed], sizeof(uint16_t));
            qType = NTOHS(raw16);
            memcpy(&raw16, &pContext->responseBuffer[offset + consumed + 2], sizeof(uint16_t));
            qClass = NTOHS(raw16);
            _StripTrailingDot(pContext->rrName);
            if (!_CompareDomains(pContext->rrName, pContext->currentName) ||
                qType != (uint16_t)kType ||
                qClass != DNS_CLASS_IN)
            {
              result = -EINVAL;
              break;
            }
          }

          offset += consumed + 4;
        }

        if (result >= 0)
        {
          /* Walk through the answer section */
          for (i = 0; i < answerCount; ++i)
          {
            consumed = 0;
            result = _DecodeName(pContext->responseBuffer,
                                 kResponseLen,
                                 offset,
                                 pContext->rrName,
                                 sizeof(pContext->rrName),
                                 &consumed);
            if (result < 0 || (offset + consumed + 10) > kResponseLen)
            {
              result = -EPROTO;
              break;
            }
            offset += consumed;

            memcpy(&raw16, &pContext->responseBuffer[offset], sizeof(uint16_t));
            rrType = NTOHS(raw16);
            memcpy(&raw16, &pContext->responseBuffer[offset + 2], sizeof(uint16_t));
            rrClass = NTOHS(raw16);
            memcpy(&raw32, &pContext->responseBuffer[offset + 4], sizeof(uint32_t));
            rrTtl = NTOHL(raw32);
            memcpy(&raw16, &pContext->responseBuffer[offset + 8], sizeof(uint16_t));
            rrDataLen = NTOHS(raw16);
            offset += 10;

            if ((offset + rrDataLen) > kResponseLen)
            {
              result = -EPROTO;
              break;
            }

            if (rrClass == DNS_CLASS_IN &&
                _CompareDomains(pContext->rrName, pContext->targetName))
            {
              if (rrType == DNS_ENTRY_TYPE_CNAME)
              {
                KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                             MODULE_NAME,
                             "CNAME record found: %s -> (CNAME)",
                             pContext->rrName);
                consumed = 0;
                result = _DecodeName(pContext->responseBuffer,
                                     offset + rrDataLen,
                                     offset,
                                     pContext->nextCname,
                                     sizeof(pContext->nextCname),
                                     &consumed);
                if (result >= 0 && consumed == rrDataLen)
                {
                  _StripTrailingDot(pContext->nextCname);
                  strncpy(pContext->targetName,
                          pContext->nextCname,
                          DNS_MAX_HOSTNAME_LENGTH);
                  pContext->targetName[DNS_MAX_HOSTNAME_LENGTH] = '\0';
                  if (rrTtl < *pTtlSec)
                  {
                    *pTtlSec = rrTtl;
                  }
                  *pCnameRedirected = true;
                }
                else
                {
                  result = -EPROTO;
                }
              }
              else if (rrType == (uint16_t)kType)
              {
                KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                             MODULE_NAME,
                             "Answer record found: %s -> (Type %d)",
                             pContext->rrName,
                             rrType);

                if (kType == DNS_ENTRY_TYPE_A && rrDataLen == 4)
                {
                  memcpy(pResolvedIP, &pContext->responseBuffer[offset], 4);
                  *pQuerySuccess = true;
                  if (rrTtl < *pTtlSec)
                  {
                    *pTtlSec = rrTtl;
                  }
                  break;
                }
                else if (kType == DNS_ENTRY_TYPE_AAAA && rrDataLen == 16)
                {
                  memcpy(pResolvedIP, &pContext->responseBuffer[offset], 16);
                  *pQuerySuccess = true;
                  if (rrTtl < *pTtlSec)
                  {
                    *pTtlSec = rrTtl;
                  }
                  break;
                }
              }
            }

            offset += rrDataLen;
          }
          if (*pCnameRedirected == true || *pQuerySuccess == true)
          {
            result = 0;
          }
          else if (result >= 0)
          {
            KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                         MODULE_NAME,
                         "No valid answer found for hostname='%s', type=%d",
                         pContext->currentName,
                         kType);
            result = -ENOENT;
          }
        }
      }
      else if (rCode == DNS_RCODE_NXDOMAIN)
      {
        KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                     MODULE_NAME,
                     "DNS response indicates NXDOMAIN for hostname='%s'",
                     pContext->currentName);
        result = -ENOENT;
      }
      else
      {
        KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                     MODULE_NAME,
                     "DNS response error code %d for hostname='%s'",
                     rCode,
                     pContext->currentName);
        result = -EPROTO;
      }
    }
    else if ((flags & DNS_FLAG_TC) != 0U)
    {
      KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                    MODULE_NAME,
                    "DNS response is truncated for hostname='%s'",
                    pContext->currentName);
      result = -EMSGSIZE;
    }
    else
    {
      KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Invalid DNS response: transaction ID mismatch or source IP/port mismatch");
      result = -EINVAL;
    }
  }
  else
  {
    KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid DNS response: packet too short");
    result = -EINVAL;
  }

  return result;
}

static int32_t _SendDNSQuery(S_ResolveContext*    pContext,
                             const E_DNSEntryType kType,
                             void*                pResolvedIP,
                             const uint32_t*      pDnsIp,
                             bool*                pCnameRedirected,
                             bool*                pQuerySuccess,
                             uint32_t*            pTtlSec)
{
  int32_t      result;
  S_DNSHeader* pHeader;
  size_t       nameLen;
  size_t       txLen;
  T_UDPHandle  udpHandle;
  uint32_t     retry;
  uint32_t     srcIp;
  uint16_t     srcPort;
  int32_t      internalResult;
  uint64_t     startTime;
  uint16_t     qTypeNbo;
  uint16_t     qClassNbo;

  /* Initialize values */
  *pCnameRedirected = false;
  *pQuerySuccess    = false;
  *pTtlSec          = DNS_MAX_TTL_SEC;

  /* Initialize the query buffer */
  memset(pContext->queryBuffer, 0, sizeof(pContext->queryBuffer));
  pHeader = (S_DNSHeader*)pContext->queryBuffer;
  pHeader->transactionId = HTONS((uint16_t)AtomicIncrement32(&sTransId));
  pHeader->flags = HTONS(DNS_FLAG_RD);
  pHeader->questionCount = HTONS(1U);

  /* Encode the hostname */
  result = _EncodeQName(pContext->currentName,
                        pContext->queryBuffer + sizeof(S_DNSHeader),
                        sizeof(pContext->queryBuffer) - sizeof(S_DNSHeader) - 4,
                        &nameLen);
  if (result >= 0)
  {
    /* Set the query type and class */
    txLen = sizeof(S_DNSHeader) + nameLen;
    qTypeNbo  = HTONS(kType);
    qClassNbo = HTONS(DNS_CLASS_IN);
    memcpy(&pContext->queryBuffer[txLen], &qTypeNbo, sizeof(uint16_t));
    memcpy(&pContext->queryBuffer[txLen + 2U], &qClassNbo, sizeof(uint16_t));
    txLen += 4;

    /* Opend the UDP socket */
    udpHandle = UDPCreate();
    if (udpHandle != UDP_INVALID_HANDLE)
    {
      for (retry = 0; retry < DNS_MAX_RETRIES; ++retry)
      {
        KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Sending DNS query for hostname='%s', type=%d to DNS: "
                     " server %u.%u.%u.%u (attempt %u)",
                     pContext->currentName,
                     kType,
                     *pDnsIp & 0xFF,
                     (*pDnsIp >> 8) & 0xFF,
                     (*pDnsIp >> 16) & 0xFF,
                     (*pDnsIp >> 24) & 0xFF,
                     retry + 1);
        /* Send the DNS query */
        result = UDPSendTo(udpHandle,
                           NULL,
                           pContext->queryBuffer,
                           txLen,
                           *pDnsIp,
                           DNS_SERVER_PORT,
                           false);
        if (result >=0)
        {

          KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                       MODULE_NAME,
                       "DNS query sent successfully for hostname='%s', type=%d",
                       pContext->currentName,
                       kType);

          srcIp   = 0;
          srcPort = 0;
          /* Wait for the response */
          startTime = TimeGetUptime();
          result    = -ETIMEDOUT;
          while ((TimeGetUptime() - startTime) < DNS_RESPONSE_TIMEOUT_NS)
          {
            result = UDPReceiveFrom(udpHandle,
                                    pContext->responseBuffer,
                                    sizeof(pContext->responseBuffer),
                                    &srcIp,
                                    &srcPort,
                                    false,
                                    0);
            if (result > 0)
            {
              result = _ProcessDNSResponse(pContext,
                                           (size_t)result,
                                           kType,
                                           pResolvedIP,
                                           pCnameRedirected,
                                           pQuerySuccess,
                                           pTtlSec,
                                           pHeader->transactionId,
                                           srcIp,
                                           srcPort,
                                           *pDnsIp);
              if (result != -EINVAL)
              {
                break;
              }
              result = -ETIMEDOUT;
            }
            else if (result < 0 && result != -EAGAIN)
            {
              break;
            }
            else
            {
              SleepNs(DNS_RESPONSE_DELAY_NS, NULL);
            }
          }
          if (result >= 0 ||
              result == -ENOENT ||
              result == -EMSGSIZE ||
              result == -EPROTO)
          {
            /* Definitive response processed */
            break;
          }
          if (result == -ETIMEDOUT)
          {
            KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                         MODULE_NAME,
                         "No DNS response received for hostname='%s', type=%d "
                         "from server %u.%u.%u.%u (attempt %u)",
                         pContext->currentName,
                         kType,
                         *pDnsIp & 0xFF,
                         (*pDnsIp >> 8) & 0xFF,
                         (*pDnsIp >> 16) & 0xFF,
                         (*pDnsIp >> 24) & 0xFF,
                         retry + 1);
          }
        }
      }

      internalResult = UDPClose(udpHandle);
      DNS_ASSERT(internalResult == 0,
                 "Failed to close UDP socket",
                 internalResult);
    }
    else
    {
      result = -ENOMEM;
    }
  }

  return result;
}

static int32_t _PerformDNSQuery(S_ResolveContext*    pContext,
                                const E_DNSEntryType kType,
                                void*                pResolvedIP,
                                uint32_t*            pDnsIps,
                                const size_t         kDnsCount)
{
  int32_t  result;
  size_t   i;
  size_t   j;
  uint32_t ttlSec;
  uint32_t minTtl;
  uint64_t ttlNew;
  bool     cnameRedirected;
  bool     querySuccess;

  /* Get the current hostname and clean it */
  strncpy(pContext->currentName,
          pContext->cleanHostname,
          DNS_MAX_HOSTNAME_LENGTH);
  pContext->currentName[DNS_MAX_HOSTNAME_LENGTH] = '\0';
  _StripTrailingDot(pContext->currentName);

  minTtl = DNS_MAX_TTL_SEC;

  /* Perform the DNS query and handle CNAME redirection */
  for (i = 0; i < DNS_MAX_CNAME_REDIRECTS; ++i)
  {
    ttlSec          = DNS_MAX_TTL_SEC;
    cnameRedirected = false;
    querySuccess    = false;

    for (j = 0; j < kDnsCount; ++j)
    {
      KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Attempting DNS query for hostname='%s', type=%d using "
                   "DNS server %u.%u.%u.%u",
                   pContext->currentName,
                   kType,
                   pDnsIps[j] & 0xFF,
                   (pDnsIps[j] >> 8) & 0xFF,
                   (pDnsIps[j] >> 16) & 0xFF,
                   (pDnsIps[j] >> 24) & 0xFF);
      /* Send the DNS query to the current DNS server */
      result = _SendDNSQuery(pContext,
                             kType,
                             pResolvedIP,
                             &pDnsIps[j],
                             &cnameRedirected,
                             &querySuccess,
                             &ttlSec);
      if (cnameRedirected == true || querySuccess == true || result == -ENOENT)
      {
        break;
      }
    }

    if (querySuccess == true)
    {
      /* Add the resolved entry to the cache */
      KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Resolved hostname: %s, TTL: %u seconds",
                   pContext->currentName,
                   ttlSec);
      if (ttlSec < minTtl)
      {
        minTtl = ttlSec;
      }
      if (minTtl < DNS_MIN_TTL_SEC)
      {
        minTtl = DNS_MIN_TTL_SEC;
      }
      if (ttlSec < DNS_MIN_TTL_SEC)
      {
        ttlSec = DNS_MIN_TTL_SEC;
      }
      else if (ttlSec > DNS_MAX_TTL_SEC)
      {
        ttlSec = DNS_MAX_TTL_SEC;
      }
      ttlNew = (uint64_t)minTtl + (TimeGetUptime() / 1000000000ULL);
      _AddEntry(pContext->cleanHostname, kType, pResolvedIP, ttlNew);
      if (_CompareDomains(pContext->currentName, pContext->cleanHostname) == false)
      {
        ttlNew = (uint64_t)ttlSec + (TimeGetUptime() / 1000000000ULL);
        _AddEntry(pContext->currentName, kType, pResolvedIP, ttlNew);
        KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Adding resolved entry to cache for CNAME '%s' -> '%s', type=%d",
                     pContext->cleanHostname,
                     pContext->currentName,
                     kType);
      }

      result = 0;
      break;
    }
    else if (cnameRedirected == true)
    {
      /* Follow the CNAME redirection */
      if (ttlSec < minTtl)
      {
        minTtl = ttlSec;
      }
      strncpy(pContext->currentName,
              pContext->nextCname,
              DNS_MAX_HOSTNAME_LENGTH);
      pContext->currentName[DNS_MAX_HOSTNAME_LENGTH] = '\0';
      _StripTrailingDot(pContext->currentName);
      result = -ELOOP;
    }
    else
    {
      if (result == 0)
      {
        /* No more CNAME redirections and query failed */
        result = -ENOENT;
      }
      break;
    }
  }

  return result;
}

static int32_t _Resolve(const char*          kpHostname,
                        const E_DNSEntryType kType,
                        void*                pResolvedIP)
{
  int32_t           result;
  uint64_t          currentTime;
  bool              inCache;
  uint8_t           parsedV6[16];
  uint32_t          parsedV4;
  uint32_t*         pDnsIps;
  uint32_t          dnsCount;
  S_ResolveContext* pContext;

  if (kpHostname != NULL && pResolvedIP != NULL && kpHostname[0] != '\0')
  {
    if (strnlen(kpHostname, DNS_MAX_HOSTNAME_LENGTH + 1) > DNS_MAX_HOSTNAME_LENGTH)
    {
      return -ENAMETOOLONG;
    }
    /* Check IP literals before stripping trailing dot */
    if (_ParseIPv4Literal(kpHostname, &parsedV4) == true)
    {
      if (kType == DNS_ENTRY_TYPE_A)
      {
        *(uint32_t*)pResolvedIP = parsedV4;
        return 0;
      }
      return -EINVAL;
    }
    if (_ParseIPv6Literal(kpHostname, parsedV6) == true)
    {
      if (kType == DNS_ENTRY_TYPE_AAAA)
      {
        memcpy(pResolvedIP, parsedV6, sizeof(parsedV6));
        return 0;
      }
      return -EINVAL;
    }

    pContext = KMalloc(sizeof(S_ResolveContext));
    if (pContext == NULL)
    {
      return -ENOMEM;
    }

    /* Prepare the hostname for resolution */
    strncpy(pContext->cleanHostname, kpHostname, DNS_MAX_HOSTNAME_LENGTH);
    pContext->cleanHostname[DNS_MAX_HOSTNAME_LENGTH] = '\0';
    _StripTrailingDot(pContext->cleanHostname);

    KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Resolving hostname: %s",
                 pContext->cleanHostname);

    if (pContext->cleanHostname[0] != '\0')
    {
      /* Get the current time in seconds */
      currentTime = TimeGetUptime() / 1000000000ULL;

      /* Check if the hostname is already in the cache */
      inCache = _FindEntry(pContext->cleanHostname,
                           kType,
                           currentTime,
                           (S_DNSIpEntry*)pResolvedIP);

      if (inCache == false)
      {
        pDnsIps = NetManagerGetAvailableDNS(&dnsCount);

        if (pDnsIps != NULL && dnsCount > 0)
        {
          /* Perform DNS resolution using the available DNS servers */
          result = _PerformDNSQuery(pContext,
                                    kType,
                                    pResolvedIP,
                                    pDnsIps,
                                    dnsCount);
          NetManagerReleaseDNS(pDnsIps);
        }
        else
        {
          if (pDnsIps != NULL)
          {
            NetManagerReleaseDNS(pDnsIps);
          }
          KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                       MODULE_NAME,
                       "No available DNS servers for resolution");
          result = -ENETUNREACH;
        }
      }
      else
      {
        result = 0;
      }
    }
    else
    {
      KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Invalid hostname after stripping trailing dot");
      result = -EINVAL;
    }

    KFree(pContext);
  }
  else
  {
    KERNEL_DEBUG(DNS_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameters for DNS resolution");
    result = -EINVAL;
  }

  return result;
}

static int32_t _EncodeQName(const char*  kpHostname,
                            uint8_t*     pOutBuf,
                            const size_t kMaxLen,
                            size_t*      pOutWritten)
{
  size_t  outIdx;
  size_t  labelLenIdx;
  size_t  labelLen;
  size_t  i;
  int32_t retVal;
  char    c;

  outIdx      = 0U;
  labelLenIdx = 0U;
  labelLen    = 0U;

  if (kpHostname != NULL && pOutBuf != NULL && pOutWritten != NULL && kMaxLen >= 2U)
  {
    pOutBuf[outIdx++] = 0U;
    retVal = 0;

    for (i = 0U; kpHostname[i] != '\0'; ++i)
    {
      c = kpHostname[i];
      if (c == '.')
      {
        if (labelLen == 0U || labelLen > 63U || (outIdx + 1U) >= kMaxLen)
        {
          retVal = -EINVAL;
          break;
        }
        pOutBuf[labelLenIdx] = (uint8_t)labelLen;
        labelLenIdx          = outIdx;
        pOutBuf[outIdx++]    = 0U;
        labelLen             = 0U;
      }
      else
      {
        if (labelLen >= 63U || (outIdx + 1U) >= kMaxLen)
        {
          retVal = -EINVAL;
          break;
        }
        pOutBuf[outIdx++] = (uint8_t)c;
        ++labelLen;
      }
    }

    if (retVal == 0)
    {
      if (labelLen > 0U)
      {
        pOutBuf[labelLenIdx] = (uint8_t)labelLen;
        if ((outIdx + 1U) > kMaxLen)
        {
          retVal = -EINVAL;
        }
        else
        {
          pOutBuf[outIdx++] = 0U;
        }
      }
      *pOutWritten = outIdx;
    }
  }
  else
  {
    retVal = -EINVAL;
  }

  return retVal;
}

static int32_t _DecodeName(const uint8_t* kpPacket,
                          const size_t   kPacketLen,
                          const size_t   kStartOffset,
                          char*          pOutName,
                          const size_t   kOutMaxLen,
                          size_t*        pWireConsumed)
{
  size_t   cur;
  size_t   outIdx;
  size_t   consumed;
  uint32_t hops;
  bool     jumped;
  int32_t  retVal;
  uint8_t  len;

  if (kpPacket != NULL && pOutName != NULL && kOutMaxLen > 0U && kStartOffset < kPacketLen)
  {
    cur      = kStartOffset;
    outIdx   = 0U;
    consumed = 0U;
    hops     = 0U;
    jumped   = false;
    retVal   = 0;

    while (cur < kPacketLen)
    {
      len = kpPacket[cur];
      if (len == 0U)
      {
        if (jumped == false)
        {
          consumed = (cur - kStartOffset) + 1U;
        }
        break;
      }

      /* Compression pointer: top two bits == 11 (0xC0) */
      if ((len & 0xC0U) == 0xC0U)
      {
        if ((cur + 1U) >= kPacketLen || hops >= DNS_MAX_POINTER_HOPS)
        {
          retVal = -EINVAL;
          break;
        }
        if (jumped == false)
        {
          consumed = (cur - kStartOffset) + 2U;
          jumped   = true;
        }
        cur = (((size_t)(len & 0x3FU)) << 8U) | (size_t)kpPacket[cur + 1U];
        ++hops;
        continue;
      }

      /* Standard label (1..63 bytes) */
      if (len > 63U || (cur + 1U + len) > kPacketLen)
      {
        retVal = -EINVAL;
        break;
      }

      if (outIdx > 0U)
      {
        if ((outIdx + 1U) >= kOutMaxLen)
        {
          retVal = -ENAMETOOLONG;
          break;
        }
        pOutName[outIdx++] = '.';
      }

      if ((outIdx + len) >= kOutMaxLen)
      {
        retVal = -ENAMETOOLONG;
        break;
      }

      memcpy(&pOutName[outIdx], &kpPacket[cur + 1U], len);
      outIdx += len;
      cur    += 1U + (size_t)len;
    }

    if (retVal == 0)
    {
      if (cur >= kPacketLen)
      {
        retVal = -EINVAL;
      }
      else
      {
        pOutName[outIdx] = '\0';
        if (pWireConsumed != NULL)
        {
          *pWireConsumed = consumed;
        }
      }
    }
  }
  else
  {
    retVal = -EINVAL;
  }
  return retVal;
}


void DNSInit(void)
{
  size_t   allocSize;
  E_Return error;

  /* Allocate the DNS cache. */
  allocSize = ALIGN_UP(sizeof(S_DNSCacheEntry) * DNS_CACHE_SIZE,
                       KERNEL_PAGE_SIZE);
  spDnsCache = MemoryKernelAllocate(allocSize,
                                    MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
                                    &error);
  DNS_ASSERT(error == NO_ERROR, "Failed to allocate DNS cache", error);

  allocSize = ALIGN_UP(sizeof(int16_t) * DNS_TABLE_SIZE,
                       KERNEL_PAGE_SIZE);
  spDnsHashTable = MemoryKernelAllocate(allocSize,
                                        MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
                                        &error);
  DNS_ASSERT(error == NO_ERROR, "Failed to allocate DNS hash table", error);

  sDnsCacheLock = SPINLOCK_INIT_VALUE;
  sTransId = 0;

  /* Initialize the DNS cache entries and hash table. */
  _InitCache();
}

int32_t DNSResolve(const char* kpHostname, uint32_t* pResolvedIP)
{
  return _Resolve(kpHostname, DNS_ENTRY_TYPE_A, pResolvedIP);
}

int32_t DNSResolveIPv6(const char* kpHostname, uint8_t* pResolvedIP)
{
  return _Resolve(kpHostname, DNS_ENTRY_TYPE_AAAA, pResolvedIP);
}

void DNSFlushCache(void)
{
  uint32_t intState;

  KERNEL_DEBUG(DNS_DEBUG_ENABLED,
               MODULE_NAME,
               "Flushing DNS cache");

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sDnsCacheLock);

  /* Invalidate all cache entries. */
  _InitCache();

  SpinlockReleaseISR(&sDnsCacheLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}


/************************************ EOF *************************************/