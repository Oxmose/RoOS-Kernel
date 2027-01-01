/*******************************************************************************
 * @file ICMP.c
 *
 * @see ICMP.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 22/11/2026
 *
 * @version 1.0
 *
 * @brief ICMP protocol manager.
 *
 * @details ICMP protocol manager. The functions of this module allows to
 * abtract the use of the ICMP protocol and its management. The ICMP
 * protocol provides a simple interface to manage the ICMP protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <UDP.h>
#include <IPv4.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <Critical.h>
#include <NetBuffer.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <TimerManager.h>
#include <KernelSemaphore.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <ICMP.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "ICMP"

/** @brief ICMP Code: Fragmentation Needed. */
#define ICMP_CODE_FRAG_NEEDED 4U

/** @brief ICMP Timestamp Request message length. */
#define ICMP_TIMESTAMP_MSG_LEN (sizeof(S_ICMPHeader) + \
                                sizeof(S_ICMPTimestampRequest))

/** @brief ICMP Timestamp Request non-UTC flag. */
#define ICMP_TIMESTAMP_NON_UTC_FLAG 0x80000000U

/** @brief ICMP Quote bytes. */
#define ICMP_QUOTE_BYTES 8U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief ICMP packet structure. */
typedef struct
{
  /** @brief Type of the ICMP message. */
  uint8_t type;
  /** @brief Code of the ICMP message. */
  uint8_t code;
  /** @brief Checksum of the ICMP message. */
  uint16_t checksum;
} __attribute__((packed)) S_ICMPHeader;

/** @brief ICMP Echo Request/Reply structure. */
typedef struct
{
  /** @brief Identifier of the Echo Request or Reply. */
  uint16_t identifier;
  /** @brief Sequence number of the Echo Request or Reply. */
  uint16_t sequenceNumber;
} __attribute__((packed)) S_ICMPEcho;

/** @brief ICMP Quoted Ports structure. */
typedef struct
{
  /** @brief Source port of the quoted packet. */
  uint16_t srcPort;
  /** @brief Destination port of the quoted packet. */
  uint16_t dstPort;
} __attribute__((packed)) S_ICMPQuotedPorts;

/** @brief ICMP Timestamp Request structure. */
typedef struct
{
  /** @brief Identifier of the Timestamp Request. */
  uint16_t identifier;
  /** @brief Sequence number of the Timestamp Request. */
  uint16_t sequenceNumber;
  /** @brief Originate timestamp of the Timestamp Request. */
  uint32_t originateTimestamp;
  /** @brief Receive timestamp of the Timestamp Request. */
  uint32_t receiveTimestamp;
  /** @brief Transmit timestamp of the Timestamp Request. */
  uint32_t transmitTimestamp;
} __attribute__((packed)) S_ICMPTimestampRequest;

/** @brief Structure representing a ping request. */
typedef struct S_PingRequest
{
  /** @brief Identifier of the ping request. */
  uint16_t identifier;
  /** @brief Sequence number of the ping request. */
  uint16_t sequenceNumber;
  /** @brief Target IP address of the ping request. */
  uint32_t targetIp;
  /** @brief Network device used to transmit the request. */
  S_NetworkDevice* pDevice;
  /** @brief Network buffer for the ping reply. */
  S_NetBuffer* pReplyBuffer;
  /** @brief Semaphore to signal the completion of the ping request. */
  S_KernelSemaphore* pSemaphore;
  /** @brief Timestamp of the ping request. */
  struct S_PingRequest* pNext;
} S_PingRequest;

/** @brief Structure representing a timestamp request. */
typedef struct S_TimestampRequest
{
  /** @brief Identifier of the timestamp request. */
  uint16_t identifier;
  /** @brief Sequence number of the timestamp request. */
  uint16_t sequenceNumber;
  /** @brief Target IP address of the timestamp request. */
  uint32_t targetIp;
  /** @brief Network device used to transmit the request. */
  S_NetworkDevice* pDevice;
  /** @brief Network buffer for the timestamp reply. */
  S_NetBuffer* pReplyBuffer;
  /** @brief Semaphore to signal the completion of the timestamp request. */
  S_KernelSemaphore* pSemaphore;
  /** @brief Timestamp of the timestamp request. */
  struct S_TimestampRequest* pNext;
} S_TimestampRequest;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the ICMP driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the ICMP driver to ensure correctness of
 * execution. Due to the critical nature of the ICMP driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define ICMP_ASSERT(COND, MSG, ERROR) {                   \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/** @brief Handle an incoming ICMP Echo Reply message.
 *
 * @details This function processes an incoming ICMP Echo Reply message. It
 * checks for a matching ping request and signals the corresponding semaphore
 * if a match is found.
 *
 * @param[in] pBuffer Pointer to the network buffer containing the ICMP
 * message.
 * @param[in] kSrcIp The source IPv4 address of the ICMP message.
 * @param[in] kDstIp The destination IPv4 address of the ICMP message.
 */
static void _HandleEchoReply(S_NetBuffer*   pBuffer,
                             const uint32_t kSrcIp,
                             const uint32_t kDstIp);

/** @brief Handle an incoming ICMP Echo Request message.
 *
 * @details This function processes an incoming ICMP Echo Request message. It
 * prepares and sends an ICMP Echo Reply message in response.
 *
 * @param[in] pBuffer Pointer to the network buffer containing the ICMP
 * message.
 * @param[in] kSrcIp The source IPv4 address of the ICMP message.
 * @param[in] kDstIp The destination IPv4 address of the ICMP message.
 */
static void _HandleEchoRequest(S_NetBuffer*   pBuffer,
                               const uint32_t kSrcIp,
                               const uint32_t kDstIp);

/** @brief Handle an incoming ICMP Timestamp Reply message.
 *
 * @details This function processes an incoming ICMP Timestamp Reply message.
 * It handles the reply based on the type and code of the ICMP message.
 *
 * @param[in] pBuffer Pointer to the network buffer containing the ICMP
 * message.
 * @param[in] kSrcIp The source IPv4 address of the ICMP message.
 * @param[in] kDstIp The destination IPv4 address of the ICMP message.
 */
static void _HandleTimestampReply(S_NetBuffer*   pBuffer,
                                  const uint32_t kSrcIp,
                                  const uint32_t kDstIp);

/** @brief Handle an incoming ICMP Timestamp Request message.
 *
 * @details This function processes an incoming ICMP Timestamp Request message.
 * It prepares and sends an ICMP Timestamp Reply message in response.
 *
 * @param[in] pBuffer Pointer to the network buffer containing the ICMP
 * message.
 * @param[in] kSrcIp The source IPv4 address of the ICMP message.
 * @param[in] kDstIp The destination IPv4 address of the ICMP message.
 */
static void _HandleTimestampRequest(S_NetBuffer*   pBuffer,
                                    const uint32_t kSrcIp,
                                    const uint32_t kDstIp);

/** @brief Handle an incoming ICMP error message.
 *
 * @details This function processes an incoming ICMP error message. It handles
 * the error based on the type and code of the ICMP message.
 *
 * @param[in] kType The type of the ICMP error message.
 * @param[in] kCode The code of the ICMP error message.
 * @param[in] pBuffer Pointer to the network buffer containing the ICMP
 * message.
 * @param[in] kSrcIp The source IPv4 address of the ICMP message.
 * @param[in] kDstIp The destination IPv4 address of the ICMP message.
 */
static void _HandleICMPError(const uint8_t  kType,
                             const uint8_t  kCode,
                             S_NetBuffer*   pBuffer,
                             const uint32_t kSrcIp,
                             const uint32_t kDstIp);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief List of active ping requests. */
static S_PingRequest* spPingRequestList = NULL;
/** @brief Lock for synchronizing access to the ping request list. */
static T_Spinlock sPingRequestListLock = SPINLOCK_INIT_VALUE;
/** @brief List of active timestamp requests. */
static S_TimestampRequest* spTimestampRequestList = NULL;
/** @brief Lock for synchronizing access to the timestamp request list. */
static T_Spinlock sTimeStampRequestListLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _HandleEchoReply(S_NetBuffer*   pBuffer,
                             const uint32_t kSrcIp,
                             const uint32_t kDstIp)
{
  S_ICMPEcho*    pICMPEcho;
  S_PingRequest* pPingRequest;
  S_PingRequest* pPrevPingRequest;
  bool           isInvalid;
  E_Return       error;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling ICMP Echo Reply: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  /* Validate the source IP address */
  isInvalid = IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIp);

  if (isInvalid == false &&
      pBuffer->length >= sizeof(S_ICMPEcho))
  {
    pICMPEcho = (S_ICMPEcho*)pBuffer->pData;

    SpinlockAcquire(&sPingRequestListLock);

    pPrevPingRequest = NULL;
    pPingRequest     = spPingRequestList;
    while (pPingRequest != NULL)
    {
      if (pPingRequest->identifier == NTOHS(pICMPEcho->identifier) &&
          pPingRequest->sequenceNumber == NTOHS(pICMPEcho->sequenceNumber) &&
          (pPingRequest->pDevice == NULL || pPingRequest->pDevice == pBuffer->pDevice) &&
          (pPingRequest->targetIp == kSrcIp ||
           IPV4IsBroadcastOrMulticast(pBuffer->pDevice,
                                       pPingRequest->targetIp) == true))
      {
        /* Found the matching ping request */
        if (pPrevPingRequest == NULL)
        {
          spPingRequestList = pPingRequest->pNext;
        }
        else
        {
          pPrevPingRequest->pNext = pPingRequest->pNext;
        }
        pPingRequest->pReplyBuffer = pBuffer;
        break;
      }
      pPrevPingRequest = pPingRequest;
      pPingRequest = pPingRequest->pNext;
    }

    SpinlockRelease(&sPingRequestListLock);

    if (pPingRequest != NULL)
    {
      /* Signal the semaphore to indicate the ping reply was received */
      error = KernelSemaphorePost(pPingRequest->pSemaphore);
      ICMP_ASSERT(error == NO_ERROR,
                  "Failed to post ping request semaphore.",
                  error);
    }
    else
    {
      NetBufferFree(pBuffer);
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping ICMP Echo Reply: incomplete data");
    NetBufferFree(pBuffer);
  }
}

static void _HandleEchoRequest(S_NetBuffer*   pBuffer,
                               const uint32_t kSrcIp,
                               const uint32_t kDstIp)
{
  S_ICMPHeader* pICMPHeader;
  S_NetBuffer*  pReplyBuffer;
  bool          isInvalid;
  ssize_t       retCode;
  ssize_t       replySize;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling ICMP Echo Request: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  /* Validate the source IP address */
  isInvalid = IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIp) ||
              IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kSrcIp) ||
              (pBuffer->pDevice->ipv4Address == IPV4_ADDR_ANY);

  if (isInvalid == false &&
      pBuffer->length >= sizeof(S_ICMPEcho))
  {
    /* Alocate a new TX buffer */
    pReplyBuffer = NetBufferAllocate(pBuffer->pDevice,
                                     pBuffer->length + sizeof(S_ICMPHeader));
    if (pReplyBuffer != NULL)
    {
      /* Copy the received data to the reply buffer */
      memcpy(pReplyBuffer->pData + sizeof(S_ICMPHeader),
             pBuffer->pData,
             pBuffer->length);
      replySize = sizeof(S_ICMPHeader) + pBuffer->length;
      pReplyBuffer->length = replySize;

      /* Prepare the ICMP Echo Reply message header */
      pICMPHeader = (S_ICMPHeader*)pReplyBuffer->pData;
      pICMPHeader->type     = ICMP_TYPE_ECHO_REPLY;
      pICMPHeader->code     = 0;
      pICMPHeader->checksum = 0;

      /* Calculate the checksum */
      pICMPHeader->checksum = NetChecksum(pICMPHeader, pReplyBuffer->length);

      /* Transmit the ICMP Echo Reply message */
      retCode = IPV4TransmitFrame(pReplyBuffer,
                                  pBuffer->pDevice->ipv4Address,
                                  kSrcIp,
                                  IPV4_PROTOCOL_ICMP,
                                  true,
                                  false);
      if (retCode != replySize)
      {
        NetBufferFree(pReplyBuffer);
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Failed to transmit ICMP Echo Reply message: retCode=%zd",
                      retCode);
      }
      else
      {
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Transmitted ICMP Echo Reply message");
      }
    }
    else
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to allocate network buffer for ICMP Echo Reply");
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Dropping ICMP Echo Request: incomplete data");
  }
  NetBufferFree(pBuffer);
}

static void _HandleTimestampReply(S_NetBuffer*   pBuffer,
                                  const uint32_t kSrcIp,
                                  const uint32_t kDstIp)
{


  S_ICMPTimestampRequest* pICMPTimestamp;
  S_TimestampRequest*     pTimeRequest;
  S_TimestampRequest*     pPrevTimeRequest;
  bool                    isInvalid;
  E_Return                error;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling ICMP Timestamp Reply: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  /* Validate the source IP address */
  isInvalid = IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIp);

  if (isInvalid == false &&
      pBuffer->length >= sizeof(S_ICMPTimestampRequest))
  {
    pICMPTimestamp = (S_ICMPTimestampRequest*)pBuffer->pData;

    SpinlockAcquire(&sTimeStampRequestListLock);

    pPrevTimeRequest = NULL;
    pTimeRequest     = spTimestampRequestList;
    while (pTimeRequest != NULL)
    {
      if (pTimeRequest->identifier == NTOHS(pICMPTimestamp->identifier) &&
          pTimeRequest->sequenceNumber == NTOHS(pICMPTimestamp->sequenceNumber) &&
          (pTimeRequest->pDevice == NULL || pTimeRequest->pDevice == pBuffer->pDevice) &&
          (pTimeRequest->targetIp == kSrcIp ||
           IPV4IsBroadcastOrMulticast(pBuffer->pDevice,
                                       pTimeRequest->targetIp) == true))
      {
        /* Found the matching timestamp request */
        if (pPrevTimeRequest == NULL)
        {
          spTimestampRequestList = pTimeRequest->pNext;
        }
        else
        {
          pPrevTimeRequest->pNext = pTimeRequest->pNext;
        }
        pTimeRequest->pReplyBuffer = pBuffer;
        break;
      }
      pPrevTimeRequest = pTimeRequest;
      pTimeRequest = pTimeRequest->pNext;
    }
    SpinlockRelease(&sTimeStampRequestListLock);

    if (pTimeRequest != NULL)
    {
      /* Signal the semaphore to indicate the timestamp reply was received */
      error = KernelSemaphorePost(pTimeRequest->pSemaphore);
      ICMP_ASSERT(error == NO_ERROR,
                  "Failed to post timestamp request semaphore.",
                  error);
    }
    else
    {
      NetBufferFree(pBuffer);
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping ICMP Timestamp Reply: incomplete data");
    NetBufferFree(pBuffer);
  }
}

static void _HandleTimestampRequest(S_NetBuffer*   pBuffer,
                                    const uint32_t kSrcIp,
                                    const uint32_t kDstIp)
{
  bool                    isInvalid;
  ssize_t                 retCode;
  S_ICMPTimestampRequest* pTimestampRequest;
  S_ICMPTimestampRequest* pReplyTs;
  S_ICMPHeader*           pICMPHeader;
  uint32_t                rxTime;
  S_NetBuffer*            pReplyBuffer;

  rxTime = TimeGetDayTimestamp();
  rxTime = HTONL(rxTime | ICMP_TIMESTAMP_NON_UTC_FLAG);

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling ICMP Timestamp Request: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  /* Validate the source IP address */
  isInvalid = IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIp) ||
              IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kSrcIp) ||
              (pBuffer->pDevice->ipv4Address == IPV4_ADDR_ANY);
  if (isInvalid == false &&
      pBuffer->length >= sizeof(S_ICMPTimestampRequest))
  {
    pTimestampRequest = NetBufferPull(pBuffer, sizeof(S_ICMPTimestampRequest));
    if (pTimestampRequest != NULL)
    {
      pReplyBuffer = NetBufferAllocate(pBuffer->pDevice,
                                       ICMP_TIMESTAMP_MSG_LEN);
      if (pReplyBuffer != NULL)
      {
        /* Prepare the ICMP header */
        pICMPHeader = (S_ICMPHeader*)pReplyBuffer->pData;
        pICMPHeader->type     = ICMP_TYPE_TIMESTAMP_REPLY;
        pICMPHeader->code     = 0;
        pICMPHeader->checksum = 0;

        /* Copy the original timestamp request data */
        pReplyTs = (S_ICMPTimestampRequest*)(pReplyBuffer->pData + sizeof(S_ICMPHeader));
        pReplyTs->identifier       = pTimestampRequest->identifier;
        pReplyTs->sequenceNumber   = pTimestampRequest->sequenceNumber;
        pReplyTs->originateTimestamp = pTimestampRequest->originateTimestamp;

        /* Update the receive and transmit timestamps */
        pReplyTs->receiveTimestamp  = rxTime;
        pReplyTs->transmitTimestamp = HTONL(TimeGetDayTimestamp() |
                                            ICMP_TIMESTAMP_NON_UTC_FLAG);

        pReplyBuffer->length = ICMP_TIMESTAMP_MSG_LEN;

        /* Recalculate the ICMP checksum */
        pICMPHeader->checksum = NetChecksum(pICMPHeader,
                                            ICMP_TIMESTAMP_MSG_LEN);

        /* Transmit the ICMP Timestamp Reply message */
        retCode = IPV4TransmitFrame(pReplyBuffer,
                                    pBuffer->pDevice->ipv4Address,
                                    kSrcIp,
                                    IPV4_PROTOCOL_ICMP,
                                    true,
                                    false);
        if (retCode != ICMP_TIMESTAMP_MSG_LEN)
        {
          NetBufferFree(pReplyBuffer);
          KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Failed to transmit ICMP Timestamp Reply message: "
                       "retCode=%zd",
                       retCode);
        }
        else
        {
          KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Transmitted ICMP Timestamp Reply message");
        }
      }
    }
  }

  NetBufferFree(pBuffer);
}

static void _HandleICMPError(const uint8_t  kType,
                             const uint8_t  kCode,
                             S_NetBuffer*   pBuffer,
                             const uint32_t kSrcIp,
                             const uint32_t kDstIp)
{
  const uint32_t*          kpRestWord;
  const uint8_t*           kpQuotedData;
  size_t                   quotedLen;
  const S_IPV4Header*      kpOrigIP;
  uint32_t                 origIhlBytes;
  const S_ICMPQuotedPorts* kpPorts;
  S_ICMPErrorInfo          errInfo;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Handling ICMP error: type=%u, code=%u, srcIp=0x%08X, "
               "dstIp=0x%08X",
               kType,
               kCode,
               kSrcIp,
               kDstIp);

  if (pBuffer->length >= (sizeof(uint32_t) + IPV4_HEADER_MIN_LEN +
                          ICMP_QUOTE_BYTES))
  {
    kpRestWord = (const uint32_t*)NetBufferPull(pBuffer, sizeof(uint32_t));
    if (kpRestWord != NULL)
    {
      kpQuotedData = (const uint8_t*)pBuffer->pData;
      quotedLen    = pBuffer->length;
      kpOrigIP     = (const S_IPV4Header*)kpQuotedData;

      origIhlBytes = (kpOrigIP->versionIHL & 0x0FU) * 4U;
      if ((kpOrigIP->versionIHL >> 4U) == 4U &&
          origIhlBytes >= IPV4_HEADER_MIN_LEN &&
          (NTOHS(kpOrigIP->flagsFragmentOffset) & 0x1FFFU) == 0U &&
          quotedLen >= (origIhlBytes + ICMP_QUOTE_BYTES))
      {
        if (pBuffer->pDevice != NULL &&
            pBuffer->pDevice->ipv4Address != IPV4_ADDR_ANY &&
            kpOrigIP->srcIPAddress == pBuffer->pDevice->ipv4Address)
        {
          kpPorts = (const S_ICMPQuotedPorts*)(kpQuotedData + origIhlBytes);

          errInfo.icmpType     = kType;
          errInfo.icmpCode     = kCode;
          errInfo.nextHopMtu   = (kType == ICMP_TYPE_DEST_UNREACHABLE &&
                                  kCode == ICMP_CODE_FRAG_NEEDED) ?
                                 (uint16_t)(NTOHL(*kpRestWord) & 0xFFFFU) : 0U;
          errInfo.origSrcIP    = kpOrigIP->srcIPAddress;
          errInfo.origDstIP    = kpOrigIP->dstIPAddress;
          errInfo.origProtocol = kpOrigIP->protocol;
          errInfo.origSrcPort  = kpPorts->srcPort;
          errInfo.origDstPort  = kpPorts->dstPort;

          KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "ICMP Error type=%u code=%u for proto=%u (%u -> %u), "
                       "mtu=%u",
                       errInfo.icmpType,
                       errInfo.icmpCode,
                       errInfo.origProtocol,
                       NTOHS(errInfo.origSrcPort),
                       NTOHS(errInfo.origDstPort),
                       errInfo.nextHopMtu);

          switch (errInfo.origProtocol)
          {
            case IPV4_PROTOCOL_UDP:
              UDPHandleICMPError(&errInfo);
              break;
            case IPV4_PROTOCOL_TCP:
              /* TODO: Phase 3: TCPHandleICMPError(&errInfo); */
              break;
            default:
              break;
          }
        }
        else
        {
          KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Dropping ICMP error: original packet not from host");
        }
      }
      else
      {
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Dropping ICMP error: invalid quoted IPv4 header");
      }
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping ICMP error: quoted data too short");
  }

  NetBufferFree(pBuffer);
}

void ICMPReceiveFrame(S_NetBuffer*   pBuffer,
                      const uint32_t kSrcIp,
                      const uint32_t kDstIp)
{
  S_ICMPHeader* pICMPHeader;
  uint16_t      checkSum;

  if (pBuffer != NULL && pBuffer->pDevice != NULL && pBuffer->length >= sizeof(S_ICMPHeader))
  {
    pICMPHeader = (S_ICMPHeader*)NetBufferPull(pBuffer, sizeof(S_ICMPHeader));
    if (pICMPHeader != NULL)
    {
      checkSum = NetChecksum(pICMPHeader,
                             pBuffer->length + sizeof(S_ICMPHeader));
      if (checkSum == 0)
      {
        switch (pICMPHeader->type)
        {
          case ICMP_TYPE_ECHO_REPLY:
            if (pICMPHeader->code == 0)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Echo Reply message");
              _HandleEchoReply(pBuffer, kSrcIp, kDstIp);
            }
            else
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Echo Reply message with invalid code: code=%u",
                           pICMPHeader->code);
              NetBufferFree(pBuffer);
            }
            break;
          case ICMP_TYPE_DEST_UNREACHABLE:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ICMP Destination Unreachable message");
            _HandleICMPError(ICMP_TYPE_DEST_UNREACHABLE,
                             pICMPHeader->code,
                             pBuffer,
                             kSrcIp,
                             kDstIp);
            break;
          case ICMP_TYPE_REDIRECT:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ICMP Redirect message");
            NetBufferFree(pBuffer);
            break;
          case ICMP_TYPE_ECHO_REQUEST:
            if (pICMPHeader->code == 0)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Echo Request message");
              _HandleEchoRequest(pBuffer, kSrcIp, kDstIp);
            }
            else
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Echo Request message with invalid code: code=%u",
                           pICMPHeader->code);
              NetBufferFree(pBuffer);
            }
            break;
          case ICMP_TYPE_TIME_EXCEEDED:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ICMP Time Exceeded message");
            _HandleICMPError(ICMP_TYPE_TIME_EXCEEDED,
                             pICMPHeader->code,
                             pBuffer,
                             kSrcIp,
                             kDstIp);
            break;
          case ICMP_TYPE_PARAMETER_PROBLEM:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ICMP Parameter Problem message");
            _HandleICMPError(ICMP_TYPE_PARAMETER_PROBLEM,
                             pICMPHeader->code,
                             pBuffer,
                             kSrcIp,
                             kDstIp);
            break;
          case ICMP_TYPE_TIMESTAMP_REQUEST:
            if (pICMPHeader->code == 0)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Timestamp Request message");
              _HandleTimestampRequest(pBuffer, kSrcIp, kDstIp);
            }
            else
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Timestamp Request message with invalid code: code=%u",
                           pICMPHeader->code);
              NetBufferFree(pBuffer);
            }
            break;
          case ICMP_TYPE_TIMESTAMP_REPLY:
            if (pICMPHeader->code == 0)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Timestamp Reply message");
              _HandleTimestampReply(pBuffer, kSrcIp, kDstIp);
            }
            else
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Timestamp Reply message with invalid code: code=%u",
                           pICMPHeader->code);
              NetBufferFree(pBuffer);
            }
            break;
          case ICMP_TYPE_EXTENDED_ECHO_REQUEST:
            if (pICMPHeader->code == 0)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                          MODULE_NAME,
                          "Received ICMP Extended Echo Request message");
              NetBufferFree(pBuffer);
            }
            else
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Received ICMP Extended Echo Request message with invalid code: code=%u",
                           pICMPHeader->code);
              NetBufferFree(pBuffer);
            }
            break;
          case ICMP_TYPE_EXTENDED_ECHO_REPLY:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ICMP Extended Echo Reply message");
            NetBufferFree(pBuffer);
            break;
          default:
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received unknown ICMP message: type=%u, code=%u",
                         pICMPHeader->type,
                         pICMPHeader->code);
            NetBufferFree(pBuffer);
            break;
        }
      }
      else
      {
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Received invalid ICMP message: type=%u, code=%u, "
                     "checksum=0x%04X",
                     pICMPHeader->type,
                     pICMPHeader->code,
                     checkSum);

        NetBufferFree(pBuffer);
      }
    }
    else
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to pull ICMP header from buffer");
      NetBufferFree(pBuffer);
    }
  }
  else if (pBuffer != NULL)
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping ICMP frame: incomplete header");
    NetBufferFree(pBuffer);
  }
}

ssize_t ICMPSendError(S_NetBuffer*   pBuffer,
                      const uint32_t kSrcIp,
                      const uint32_t kDstIp,
                      const uint8_t  kType,
                      const uint8_t  kCode,
                      const uint32_t kRestWord)
{
  const S_IPV4Header* kpOrigIP;
  S_NetBuffer*        pErrorBuffer;
  S_ICMPHeader*       pICMPHeader;
  uint32_t            origIhlBytes;
  uint8_t             origIcmpType;
  size_t              quoteLen;
  size_t              totalLen;
  size_t              messageLength;
  ssize_t             retCode;

  retCode = -EINVAL;

  if (pBuffer != NULL && pBuffer->pDevice != NULL &&
      pBuffer->length >= IPV4_HEADER_MIN_LEN)
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Sending ICMP error: type=%u, code=%u, srcIp=0x%08X, "
                 "dstIp=0x%08X",
                 kType,
                 kCode,
                 kSrcIp,
                 kDstIp);

    /* RFC 1122 3.2.2: Never send an ICMP error to or from broadcast/multicast */
    if (IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kSrcIp) == true ||
        IPV4IsBroadcastOrMulticast(pBuffer->pDevice, kDstIp) == true)
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Suppressing ICMP error: broadcast/multicast address");
      retCode = 0;
    }
    else
    {
      kpOrigIP     = (const S_IPV4Header*)pBuffer->pData;
      origIhlBytes = (kpOrigIP->versionIHL & 0x0FU) * 4U;

      if ((kpOrigIP->versionIHL >> 4U) == 4U &&
          origIhlBytes >= IPV4_HEADER_MIN_LEN &&
          pBuffer->length >= origIhlBytes)
      {
        /* RFC 1122 3.2.2: Never send an ICMP error for a non-zero fragment
         * or in response to another ICMP error message */
        if ((NTOHS(kpOrigIP->flagsFragmentOffset) & 0x1FFFU) != 0U)
        {
          retCode = 0;
        }
        else if (kpOrigIP->protocol == IPV4_PROTOCOL_ICMP &&
                 pBuffer->length >= (origIhlBytes + 1U))
        {
          origIcmpType = *((const uint8_t*)pBuffer->pData + origIhlBytes);
          if (origIcmpType == ICMP_TYPE_DEST_UNREACHABLE ||
              origIcmpType == ICMP_TYPE_REDIRECT ||
              origIcmpType == ICMP_TYPE_TIME_EXCEEDED ||
              origIcmpType == ICMP_TYPE_PARAMETER_PROBLEM)
          {
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Suppressing ICMP error: original is ICMP error %u",
                         origIcmpType);
            retCode = 0;
          }
          else
          {
            retCode = 1;
          }
        }
        else
        {
          retCode = 1;
        }

        if (retCode == 1)
        {
          /* RFC 792 / RFC 1812: Quote original IPv4 header + 8 payload bytes */
          quoteLen = pBuffer->length;
          if (quoteLen > (origIhlBytes + ICMP_QUOTE_BYTES))
          {
            quoteLen = origIhlBytes + ICMP_QUOTE_BYTES;
          }

          totalLen     = sizeof(S_ICMPHeader) + sizeof(uint32_t) + quoteLen;
          pErrorBuffer = NetBufferAllocate(pBuffer->pDevice, totalLen);
          if (pErrorBuffer != NULL)
          {
            /* Prepare the 4-byte ICMP header + 4-byte rest word */
            pICMPHeader           = (S_ICMPHeader*)pErrorBuffer->pData;
            pICMPHeader->type     = kType;
            pICMPHeader->code     = kCode;
            pICMPHeader->checksum = 0;

            *(uint32_t*)(pErrorBuffer->pData + sizeof(S_ICMPHeader)) = HTONL(kRestWord);

            /* Copy the quoted original IPv4 header + 8 bytes of payload */
            memcpy(pErrorBuffer->pData + sizeof(S_ICMPHeader) + sizeof(uint32_t),
                   pBuffer->pData,
                   quoteLen);
            pErrorBuffer->length = totalLen;

            /* Calculate checksum over the full ICMP error message */
            pICMPHeader->checksum = NetChecksum(pICMPHeader,
                                                pErrorBuffer->length);

            /* Transmit the ICMP error message */
            messageLength = pErrorBuffer->length;
            retCode = IPV4TransmitFrame(pErrorBuffer,
                                        kSrcIp,
                                        kDstIp,
                                        IPV4_PROTOCOL_ICMP,
                                        true,
                                        false);
            if (retCode != (ssize_t)messageLength)
            {
              KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                           MODULE_NAME,
                           "Failed to transmit ICMP error message: retCode=%zd",
                           retCode);
              NetBufferFree(pErrorBuffer);
              retCode = -EIO;
            }
          }
          else
          {
            KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Failed to allocate network buffer for ICMP error");
            retCode = -ENOMEM;
          }
        }
      }
    }
  }

  NetBufferFree(pBuffer);

  return retCode;
}

ssize_t ICMPSendEchoRequest(S_NetworkDevice* pDevice,
                            const uint32_t   kSrcIp,
                            const uint32_t   kDstIp,
                            const uint16_t   kIdentifier,
                            const uint16_t   kSequenceNumber,
                            const uint8_t*   kpAdditionalData,
                            const size_t     kAdditionalDataLength)
{
  S_ICMPHeader* pICMPHeader;
  S_ICMPEcho*   pICMPEcho;
  size_t        messageLength;
  ssize_t       retCode;
  S_NetBuffer*  pEchoBuffer;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Sending ICMP Echo Request: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  if (pDevice != NULL &&
      (kAdditionalDataLength == 0U || kpAdditionalData != NULL))
  {
    pEchoBuffer = NetBufferAllocate(pDevice,
                                    sizeof(S_ICMPHeader) +
                                    sizeof(S_ICMPEcho) +
                                    kAdditionalDataLength);
    if (pEchoBuffer != NULL)
    {
      /* Prepare the ICMP Echo Request message */
      pICMPHeader = (S_ICMPHeader*)pEchoBuffer->pData;
      pICMPHeader->type     = ICMP_TYPE_ECHO_REQUEST;
      pICMPHeader->code     = 0;
      pICMPHeader->checksum = 0;

      /* Fill in the ICMP Echo Request data */
      pICMPEcho = (S_ICMPEcho*)(pEchoBuffer->pData + sizeof(S_ICMPHeader));
      pICMPEcho->identifier = HTONS(kIdentifier);
      pICMPEcho->sequenceNumber = HTONS(kSequenceNumber);
      if (kAdditionalDataLength > 0)
      {
        memcpy(pICMPEcho + 1, kpAdditionalData, kAdditionalDataLength);
      }
      pEchoBuffer->length = sizeof(S_ICMPHeader) +
                            sizeof(S_ICMPEcho) +
                            kAdditionalDataLength;

      /* Calculate the checksum */
      pICMPHeader->checksum = NetChecksum(pICMPHeader, pEchoBuffer->length);

      /* Transmit the ICMP Echo Request message */
      messageLength = pEchoBuffer->length;
      retCode = IPV4TransmitFrame(pEchoBuffer,
                                  kSrcIp,
                                  kDstIp,
                                  IPV4_PROTOCOL_ICMP,
                                  true,
                                  false);
      if (retCode != (ssize_t)messageLength)
      {
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Failed to transmit ICMP Echo Request message: retCode=%zd",
                    retCode);
        NetBufferFree(pEchoBuffer);
        retCode = -EIO;
      }
      else
      {
        retCode = kAdditionalDataLength;
      }
    }
    else
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Failed to allocate network buffer for ICMP Echo Request");
      retCode = -ENOMEM;
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameters for ICMP Echo Request");
    retCode = -EINVAL;
  }

  return retCode;
}

ssize_t ICMPSendTimestampRequest(S_NetworkDevice* pDevice,
                                 const uint32_t   kSrcIp,
                                 const uint32_t   kDstIp,
                                 const uint16_t   kIdentifier,
                                 const uint16_t   kSequenceNumber,
                                 uint32_t*        pOriginateTimestamp)
{
  S_ICMPHeader*           pICMPHeader;
  S_ICMPTimestampRequest* pICMPTimestamp;
  size_t                  messageLength;
  ssize_t                 retCode;
  S_NetBuffer*            pTimeBuffer;

  KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
               MODULE_NAME,
               "Sending ICMP Time Stamp Request: srcIp=0x%08X, dstIp=0x%08X",
               kSrcIp,
               kDstIp);

  if (pDevice != NULL && pOriginateTimestamp != NULL)
  {
    pTimeBuffer = NetBufferAllocate(pDevice,
                                    sizeof(S_ICMPHeader) +
                                    sizeof(S_ICMPTimestampRequest));
    if (pTimeBuffer != NULL)
    {
      /* Prepare the ICMP Time Stamp Request message */
      pICMPHeader = (S_ICMPHeader*)pTimeBuffer->pData;
      pICMPHeader->type     = ICMP_TYPE_TIMESTAMP_REQUEST;
      pICMPHeader->code     = 0;
      pICMPHeader->checksum = 0;

      /* Fill in the ICMP Time Stamp Request data */
      pICMPTimestamp = (S_ICMPTimestampRequest*)
                      (pTimeBuffer->pData + sizeof(S_ICMPHeader));
      pICMPTimestamp->identifier = HTONS(kIdentifier);
      pICMPTimestamp->sequenceNumber = HTONS(kSequenceNumber);
      pTimeBuffer->length = sizeof(S_ICMPHeader) +
                            sizeof(S_ICMPTimestampRequest);

      /* Populate the ICMP Time Stamp Request data */
      *pOriginateTimestamp = TimeGetDayTimestamp() |
                             ICMP_TIMESTAMP_NON_UTC_FLAG;
      pICMPTimestamp->originateTimestamp = HTONL(*pOriginateTimestamp);
      pICMPTimestamp->receiveTimestamp = 0;
      pICMPTimestamp->transmitTimestamp = 0;

      /* Calculate the checksum */
      pICMPHeader->checksum = NetChecksum(pICMPHeader, pTimeBuffer->length);

      /* Transmit the ICMP Time Stamp Request message */
      messageLength = pTimeBuffer->length;
      retCode = IPV4TransmitFrame(pTimeBuffer,
                                  kSrcIp,
                                  kDstIp,
                                  IPV4_PROTOCOL_ICMP,
                                  true,
                                  false);
      if (retCode != (ssize_t)messageLength)
      {
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Failed to transmit ICMP Time Stamp Request message: "
                    "retCode=%zd",
                    retCode);
        NetBufferFree(pTimeBuffer);
        retCode = -EIO;
      }
    }
    else
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Failed to allocate network buffer for ICMP Time Stamp"
                  " Request");
      retCode = -ENOMEM;
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameters for ICMP Time Stamp Request");
    return -EINVAL;
  }

  return retCode;
}

ssize_t ICMPPing(S_NetworkDevice* pDevice,
                 const uint32_t   kSrcIp,
                 const uint32_t   kDstIp,
                 const uint16_t   kIdentifier,
                 const uint16_t   kSequenceNumber,
                 const uint8_t*   kpAdditionalData,
                 const size_t     kAdditionalDataLength,
                 const uint64_t   kTimeoutMs,
                 S_NetBuffer**    ppReplyBuffer)
{
  S_PingRequest     pingRequest;
  E_Return          error;
  ssize_t           retCode;
  S_KernelSemaphore semaphore;
  S_PingRequest*    pPrev;
  bool              wasInList;
  uint64_t          timeoutNs;

  /* Initialize the ping request structure */
  pingRequest.identifier     = kIdentifier;
  pingRequest.sequenceNumber = kSequenceNumber;
  pingRequest.targetIp       = kDstIp;
  pingRequest.pReplyBuffer   = NULL;
  pingRequest.pSemaphore     = &semaphore;

  if (pDevice == NULL)
  {
    pDevice = IPV4GetRouteDevice(kDstIp);
  }

  if (pDevice != NULL)
  {
    pingRequest.pDevice = pDevice;
    /* Create a semaphore for the ping request */
    error = KernelSemaphoreInit(&semaphore, KSEMAPHORE_FLAG_QUEUING_PRIO, 0);
    if (error == NO_ERROR)
    {
      /* Add the ping request to the list of active requests */
      SpinlockAcquire(&sPingRequestListLock);
      pingRequest.pNext = spPingRequestList;
      spPingRequestList = &pingRequest;
      SpinlockRelease(&sPingRequestListLock);

      /* Send the ICMP Echo Request */
      retCode = ICMPSendEchoRequest(pDevice,
                                    kSrcIp,
                                    kDstIp,
                                    kIdentifier,
                                    kSequenceNumber,
                                    kpAdditionalData,
                                    kAdditionalDataLength);
      if (retCode == (ssize_t)kAdditionalDataLength)
      {
        timeoutNs = (kTimeoutMs == 0U) ?
                    INFINITE_TIME_VALUE :
                    (kTimeoutMs * 1000000ULL);
        error = KernelSemaphoreWait(pingRequest.pSemaphore, timeoutNs);
        if (error != NO_ERROR)
        {
          wasInList = false;
          SpinlockAcquire(&sPingRequestListLock);
          /* Remove the ping request from the list of active requests */
          if (spPingRequestList == &pingRequest)
          {
            spPingRequestList = pingRequest.pNext;
            wasInList         = true;
          }
          else
          {
            pPrev = spPingRequestList;
            while (pPrev != NULL && pPrev->pNext != &pingRequest)
            {
              pPrev = pPrev->pNext;
            }
            if (pPrev != NULL)
            {
              pPrev->pNext = pingRequest.pNext;
              wasInList    = true;
            }
          }
          SpinlockRelease(&sPingRequestListLock);

          /* If RX already unlinked pingRequest right as timeout fired, wait for
           * its in-flight KernelSemaphorePost() to finish before destroy */
          if (wasInList == false)
          {
            while (KernelSemaphoreWait(&semaphore, INFINITE_TIME_VALUE) != NO_ERROR)
            {
            }
          }

          if (pingRequest.pReplyBuffer != NULL)
          {
            NetBufferFree(pingRequest.pReplyBuffer);
          }

          /* Timeout or error occurred */
          KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Ping request timed out or failed: error=%d",
                      error);

          retCode = -ETIMEDOUT;
        }
        else
        {
          if (pingRequest.pReplyBuffer != NULL)
          {
            retCode = pingRequest.pReplyBuffer->length;
            if (ppReplyBuffer != NULL)
            {
              *ppReplyBuffer = pingRequest.pReplyBuffer;
            }
            else
            {
              NetBufferFree(pingRequest.pReplyBuffer);
            }
          }
          else
          {
            if (ppReplyBuffer != NULL)
            {
              *ppReplyBuffer = NULL;
            }
            retCode = -EINTR;
          }
        }
      }
      else
      {
        wasInList = false;
        SpinlockAcquire(&sPingRequestListLock);
        /* Remove the ping request from the list of active requests */
        if (spPingRequestList == &pingRequest)
        {
          spPingRequestList = pingRequest.pNext;
          wasInList         = true;
        }
        else
        {
          pPrev = spPingRequestList;
          while (pPrev != NULL && pPrev->pNext != &pingRequest)
          {
            pPrev = pPrev->pNext;
          }
          if (pPrev != NULL)
          {
            pPrev->pNext = pingRequest.pNext;
            wasInList    = true;
          }
        }
        SpinlockRelease(&sPingRequestListLock);

        if (wasInList == false)
        {
          while (KernelSemaphoreWait(&semaphore, INFINITE_TIME_VALUE) != NO_ERROR)
          {
          }
        }

        if (pingRequest.pReplyBuffer != NULL)
        {
          NetBufferFree(pingRequest.pReplyBuffer);
        }

        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Failed to send ICMP Echo Request: retCode=%zd",
                    retCode);

        retCode = -EIO;
      }

      error = KernelSemaphoreDestroy(&semaphore);
      ICMP_ASSERT(error == NO_ERROR,
                  "Failed to destroy ping request semaphore.",
                  error);
    }
    else
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Failed to create semaphore for ping request: error=%d",
                  error);
      retCode = -EFAULT;
    }
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to find route to destination IP: dstIp=0x%08X",
                 kDstIp);
    retCode = -ENETUNREACH;
  }

  return retCode;
}

ssize_t ICMPRequestTimestamp(S_NetworkDevice* pDevice,
                             const uint32_t   kSrcIp,
                             const uint32_t   kDstIp,
                             const uint16_t   kIdentifier,
                             const uint16_t   kSequenceNumber,
                             const uint64_t   kTimeoutMs,
                             uint32_t*        pOriginateTimestamp,
                             uint32_t*        pReceiveTimestamp,
                             uint32_t*        pTransmitTimestamp)
{
  S_TimestampRequest      request;
  E_Return                error;
  ssize_t                 retCode;
  S_KernelSemaphore       semaphore;
  S_TimestampRequest*     pPrev;
  S_ICMPTimestampRequest* pICMPTimestamp;
  bool                    wasInList;
  uint64_t                timeoutNs;

  if (pOriginateTimestamp == NULL ||
      pReceiveTimestamp == NULL ||
      pTransmitTimestamp == NULL)
  {
    return -EINVAL;
  }

  if (pDevice == NULL)
  {
    pDevice = IPV4GetRouteDevice(kDstIp);

    if (pDevice == NULL)
    {
      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Failed to find route to destination IP: dstIp=0x%08X",
                  kDstIp);
      return -ENETUNREACH;
    }
  }

  /* Initialize the timestamp request structure */
  request.identifier     = kIdentifier;
  request.sequenceNumber = kSequenceNumber;
  request.targetIp       = kDstIp;
  request.pDevice        = pDevice;
  request.pReplyBuffer   = NULL;
  request.pSemaphore     = &semaphore;

  /* Create a semaphore for the timestamp request */
  error = KernelSemaphoreInit(&semaphore, KSEMAPHORE_FLAG_QUEUING_PRIO, 0);
  if (error == NO_ERROR)
  {
    /* Add the timestamp request to the list of active requests */
    SpinlockAcquire(&sTimeStampRequestListLock);
    request.pNext = spTimestampRequestList;
    spTimestampRequestList = &request;
    SpinlockRelease(&sTimeStampRequestListLock);

    /* Send the ICMP Echo Request */
    retCode = ICMPSendTimestampRequest(pDevice,
                                       kSrcIp,
                                       kDstIp,
                                       kIdentifier,
                                       kSequenceNumber,
                                       pOriginateTimestamp);
    if (retCode > 0)
    {
      timeoutNs = (kTimeoutMs == 0U) ?
                  INFINITE_TIME_VALUE :
                  (kTimeoutMs * 1000000ULL);
      error = KernelSemaphoreWait(request.pSemaphore, timeoutNs);
      if (error != NO_ERROR)
      {
        wasInList = false;
        SpinlockAcquire(&sTimeStampRequestListLock);
        /* Remove the timestamp request from the list of active requests */
        if (spTimestampRequestList == &request)
        {
          spTimestampRequestList = request.pNext;
          wasInList              = true;
        }
        else
        {
          pPrev = spTimestampRequestList;
          while (pPrev != NULL && pPrev->pNext != &request)
          {
            pPrev = pPrev->pNext;
          }
          if (pPrev != NULL)
          {
            pPrev->pNext = request.pNext;
            wasInList    = true;
          }
        }
        SpinlockRelease(&sTimeStampRequestListLock);

        if (wasInList == false)
        {
          while (KernelSemaphoreWait(&semaphore, INFINITE_TIME_VALUE) != NO_ERROR)
          {
          }
        }

        if (request.pReplyBuffer != NULL)
        {
          NetBufferFree(request.pReplyBuffer);
        }
        /* Timeout or error occurred */
        KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Timestamp request timed out or failed: error=%d",
                     error);
        retCode = -ETIMEDOUT;
      }
      else
      {
        if (request.pReplyBuffer != NULL)
        {
          pICMPTimestamp = (S_ICMPTimestampRequest*)request.pReplyBuffer->pData;
          *pReceiveTimestamp  = NTOHL(pICMPTimestamp->receiveTimestamp);
          *pTransmitTimestamp = NTOHL(pICMPTimestamp->transmitTimestamp);
          NetBufferFree(request.pReplyBuffer);
          retCode = 0;
        }
        else
        {
          retCode = -EINTR;
        }
      }
    }
    else
    {
      wasInList = false;
      SpinlockAcquire(&sTimeStampRequestListLock);
      /* Remove the timestamp request from the list of active requests */
      if (spTimestampRequestList == &request)
      {
        spTimestampRequestList = request.pNext;
        wasInList              = true;
      }
      else
      {
        pPrev = spTimestampRequestList;
        while (pPrev != NULL && pPrev->pNext != &request)
        {
          pPrev = pPrev->pNext;
        }
        if (pPrev != NULL)
        {
          pPrev->pNext = request.pNext;
          wasInList    = true;
        }
      }
      SpinlockRelease(&sTimeStampRequestListLock);

      if (wasInList == false)
      {
        while (KernelSemaphoreWait(&semaphore, INFINITE_TIME_VALUE) != NO_ERROR)
        {
        }
      }

      if (request.pReplyBuffer != NULL)
      {
        NetBufferFree(request.pReplyBuffer);
      }

      KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to send ICMP Timestamp Request: retCode=%zd",
                   retCode);
      retCode = -EIO;
    }

    error = KernelSemaphoreDestroy(&semaphore);
    ICMP_ASSERT(error == NO_ERROR,
                "Failed to destroy Timestamp request semaphore.",
                error);
  }
  else
  {
    KERNEL_DEBUG(ICMP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to create semaphore for Timestamp request: error=%d",
                 error);
    retCode = -EFAULT;
  }

  return retCode;
}

/************************************ EOF *************************************/