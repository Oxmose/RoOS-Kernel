/*******************************************************************************
 * @file DHCP.c
 *
 * @see DHCP.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 02/12/2026
 *
 * @version 1.0
 *
 * @brief DHCP protocol manager.
 *
 * @details DHCP protocol manager. The functions of this module allows to
 * abtract the use of the DHCP protocol and its management. The DHCP
 * protocol provides a simple interface to manage the DHCP protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <UDP.h>
#include <ARP.h>
#include <IPv4.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <Ethernet.h>
#include <Critical.h>
#include <Scheduler.h>
#include <KernelHeap.h>
#include <NetManager.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <TimerManager.h>
#include <KernelSemaphore.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <DHCP.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "DHCP"

/** @brief The stack size for the DHCP client thread. */
#define DHCP_CLIENT_STACK_SIZE 4096
/** @brief The priority for the DHCP client thread. */
#define DHCP_CLIENT_PRIORITY 5
/** @brief The interval in nanoseconds for retrying DHCP requests. */
#define DHCP_CLIENT_PERIOD_NS 1000000000
/** @brief RX poll interval while actively acquiring a lease (50 ms). */
#define DHCP_ACQUIRE_POLL_NS 50000000ULL
/** @brief Wait window after ARPProbe for conflict replies (100 ms). */
#define DHCP_ARP_PROBE_WAIT_NS 100000000ULL
/** @brief The magic cookie for DHCP messages. */
#define DHCP_MAGIC_COOKIE 0x63825363U

/** @brief The DHCP client port number. */
#define DHCP_CLIENT_PORT 68
/** @brief The DHCP server port number. */
#define DHCP_SERVER_PORT 67U

/** @brief The initial retransmission interval in seconds DHCP requests. */
#define DHCP_INITIAL_RETX_SEC 4U
/** @brief The maximum retransmission interval in seconds DHCP requests. */
#define DHCP_MAX_RETX_SEC 64U

/** @brief Infinite lease time value per RFC 2131. */
#define DHCP_LEASE_INFINITE 0xFFFFFFFFU

/** @brief DHCP opcode: BOOTREQUEST. */
#define DHCP_OP_BOOTREQUEST 1U
/** @brief DHCP opcode: BOOTREPLY. */
#define DHCP_OP_BOOTREPLY 2U
/** @brief DHCP hardware type: Ethernet. */
#define DHCP_HTYPE_ETHERNET 1U
/** @brief DHCP flag: BROADCAST. */
#define DHCP_FLAG_BROADCAST 0x8000U

/** @brief Minimum BOOTP/DHCP UDP payload length for legacy compatibility. */
#define DHCP_MIN_PACKET_LEN 300U
/** @brief Standard DHCP maximum message buffer size (RFC 2131 §2). */
#define DHCP_MAX_PACKET_LEN 576U

/** @brief DHCP Message type: Discover. */
#define DHCP_MSG_DISCOVER 1U
/** @brief DHCP Message type: Offer. */
#define DHCP_MSG_OFFER 2U
/** @brief DHCP Message type: Request. */
#define DHCP_MSG_REQUEST 3U
/** @brief DHCP Message type: Decline. */
#define DHCP_MSG_DECLINE 4U
/** @brief DHCP Message type: Acknowledgment. */
#define DHCP_MSG_ACK 5U
/** @brief DHCP Message type: Negative Acknowledgment. */
#define DHCP_MSG_NAK 6U
/** @brief DHCP Message type: Release. */
#define DHCP_MSG_RELEASE 7U

/** @brief DHCP Option Code: Pad. */
#define DHCP_OPT_PAD 0U
/** @brief DHCP Option Code: Subnet Mask. */
#define DHCP_OPT_SUBNET_MASK 1U
/** @brief DHCP Option Code: Router. */
#define DHCP_OPT_ROUTER 3U
/** @brief DHCP Option Code: DNS Server. */
#define DHCP_OPT_DNS_SERVER 6U
/** @brief DHCP Option Code: Host Name. */
#define DHCP_OPT_REQUESTED_IP 50U
/** @brief DHCP Option Code: Lease Time. */
#define DHCP_OPT_LEASE_TIME 51U
/** @brief DHCP Option Code: Message Type. */
#define DHCP_OPT_MESSAGE_TYPE 53U
/** @brief DHCP Option Code: Server Identifier. */
#define DHCP_OPT_SERVER_ID 54U
/** @brief DHCP Option Code: Parameter Request List. */
#define DHCP_OPT_PARAM_REQ_LIST 55U
/** @brief DHCP Option Code: Renewal (T1) Time Value. */
#define DHCP_OPT_RENEWAL_T1 58U
/** @brief DHCP Option Code: Rebinding (T2) Time Value. */
#define DHCP_OPT_REBINDING_T2 59U
/** @brief DHCP Option Code: Vendor Class Identifier. */
#define DHCP_OPT_CLIENT_IDENTIFIER 61U
/** @brief DHCP Option Code: End. */
#define DHCP_OPT_END 255U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief The possible states of a DHCP client. */
typedef enum
{
  /** @brief The DHCP client is in the initialization state. */
  DHCP_CLIENT_STATE_INIT,
  /** @brief The DHCP client is in the selecting state. */
  DHCP_CLIENT_STATE_SELECTING,
  /** @brief The DHCP client is in the requesting state. */
  DHCP_CLIENT_STATE_REQUESTING,
  /** @brief The DHCP client is in the bound state. */
  DHCP_CLIENT_STATE_BOUND,
  /** @brief The DHCP client is in the renewing state. */
  DHCP_CLIENT_STATE_RENEWING,
  /** @brief The DHCP client is in the rebinding state. */
  DHCP_CLIENT_STATE_REBINDING
} E_DHCPClientState;

/** @brief Structure representing a DHCP client. */
typedef struct S_DHCPClient
{
  /** @brief The network device associated with the DHCP client. */
  S_NetworkDevice* pDevice;
  /** @brief The UDP handle for the DHCP client. */
  T_UDPHandle udpHandle;

  /** @brief The current state of the DHCP client. */
  E_DHCPClientState state;

  /** @brief The transaction ID for the DHCP client. */
  uint32_t transactionId;
  /** @brief The time since when the acquisition started. */
  uint16_t secsElapsed;

  /** @brief The offered IP address from the DHCP server. */
  uint32_t offeredIPAddress;
  /** @brief The offered netmask from the DHCP server. */
  uint32_t offeredNetmask;
  /** @brief The offered gateway from the DHCP server. */
  uint32_t offeredGateway;
  /** @brief The offered primary DNS server from the DHCP server. */
  uint32_t dnsPrimary;
  /** @brief The offered secondary DNS server from the DHCP server. */
  uint32_t dnsSecondary;
  /** @brief The DHCP server IP address. */
  uint32_t serverIp;

  /** @brief Total lease duration in seconds (Option 51). */
  uint32_t leaseTimeSec;
  /** @brief Renewal timer T1 in seconds (Option 58, default 50%). */
  uint32_t t1Sec;
  /** @brief Rebinding timer T2 in seconds (Option 59, default 87.5%). */
  uint32_t t2Sec;
  /** @brief Elapsed seconds since lease was bound. */
  uint32_t leaseElapsedSec;

  /** @brief Seconds remaining until next retransmission. */
  uint32_t retxTimerSec;
  /** @brief Current retransmission backoff interval in seconds. */
  uint32_t retxBackoffSec;

  /** @brief Semaphore posted when client transitions to DHCP_STATE_BOUND. */
  S_KernelSemaphore boundSemaphore;
  /** @brief Per-client spinlock. */
  T_Spinlock lock;

  /** @brief Per-client reference count. */
  T_U32Atomic refCount;

  /** @brief Flag indicating the client has been stopped/released. */
  bool stopped;

  /** @brief The next DHCP client in the linked list. */
  struct S_DHCPClient* pNext;
} S_DHCPClient;

/** @brief Structure representing parsed DHCP options. */
typedef struct S_ParsedDHCPOptions
{
  /** @brief The DHCP message type (Option 53). */
  uint8_t messageType;
  /** @brief The requested IP address (Option 50). */
  uint32_t requestedIp;
  /** @brief The server identifier (Option 54). */
  uint32_t serverId;
  /** @brief The subnet mask (Option 1). */
  uint32_t subnetMask;
  /** @brief The gateway/gateway address (Option 3). */
  uint32_t gateway;
  /** @brief The primary DNS server address (Option 6). */
  uint32_t dnsPrimary;
  /** @brief The secondary DNS server address (Option 6, if present). */
  uint32_t dnsSecondary;
  /** @brief The lease time in seconds (Option 51). */
  uint32_t leaseTimeSec;
  /** @brief The renewal timer T1 in seconds (Option 58). */
  uint32_t t1Sec;
  /** @brief The rebinding timer T2 in seconds (Option 59). */
  uint32_t t2Sec;
} S_ParsedDHCPOptions;

/** @brief The structure representing a DHCP message header. */
typedef struct
{
  /** @brief The operation code (1 for request, 2 for reply). */
  uint8_t op;
  /** @brief The hardware type (1 for Ethernet). */
  uint8_t htype;
  /** @brief The hardware address length (6 for Ethernet). */
  uint8_t hlen;
  /** @brief The number of hops (0 for client). */
  uint8_t hops;
  /** @brief The transaction ID (randomly generated by the client). */
  uint32_t xid;
  /** @brief Seconds elapsed since the client started trying to acquire. */
  uint16_t secs;
  /** @brief Flags (0 for unicast, 1 for broadcast). */
  uint16_t flags;
  /** @brief The client IP address (0 for request). */
  uint32_t ciaddr;
  /** @brief The your (client) IP address (0 for request). */
  uint32_t yiaddr;
  /** @brief The next server IP address (0 for request). */
  uint32_t siaddr;
  /** @brief The relay agent IP address (0 for request). */
  uint32_t giaddr;
  /** @brief The client hardware address (MAC address). */
  uint8_t chaddr[16];
  /** @brief The server host name (optional). */
  uint8_t sname[64];
  /** @brief The boot file name (optional). */
  uint8_t file[128];
  /** @brief The magic cookie (0x63825363). */
  uint32_t magicCookie;
} __attribute__((packed)) S_DHCPMessageHeader;

/** @brief The structure representing a DHCP message. */
typedef struct
{
  /** @brief The DHCP message header. */
  S_DHCPMessageHeader header;
  /** @brief The DHCP options (variable length). */
  uint8_t options[312];
} __attribute__((packed)) S_DHCPMessage;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the DHCP to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the DHCP to ensure correctness of
 * execution. Due to the critical nature of the DHCP, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define DHCP_ASSERT(COND, MSG, ERROR) {             \
  if ((COND) == false)                              \
  {                                                 \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);   \
  }                                                 \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Timer handler for the DHCP client.
 *
 * @details This function is called by the timer manager when the DHCP client
 * timer expires. It signals the DHCP worker thread to process any pending
 * DHCP tasks, such as retransmissions or state transitions.
 *
 * @param[in] pArg Unused argument.
 */
static void _TimerHandler(void* pArg);

/**
 * @brief DHCP client worker function.
 *
 * @details DHCP client worker function. This function is executed in the
 * context of the DHCP client thread and handles the processing of DHCP client
 * tasks, such as sending requests, handling responses, and managing state
 * transitions.
 *
 * @param[in] pArg Unused argument.
 *
 * @return This function does not return. It runs indefinitely until the DHCP
 * client is stopped.
 */
static void* _ClientWorkerRoutine(void* pArg);

/**
 * @brief Process a DHCP client task.
 *
 * @details This function processes a DHCP client task. It handles the
 * state machine for the DHCP client, including sending requests, handling
 * responses, and managing retransmissions and timeouts.
 *
 * @param[in] pClient Pointer to the DHCP client to process.
 */
static void _ProcessDHCPClientTask(S_DHCPClient* pClient);

/** @brief Get the DHCP client associated with a network device.
 *
 * @details This function retrieves the DHCP client that is associated with the
 * specified network device.
 *
 * @param[in] pDevice Pointer to the network device for which to get the
 * associated DHCP client.
 *
 * @return The function returns a pointer to the associated DHCP client, or NULL
 * if no such client exists.
 */
static S_DHCPClient* _GetClientForDevice(S_NetworkDevice* pDevice);

/**
 * @brief Build and send a DHCP message for the specified client.
 *
 * @details This function constructs a DHCP message based on the current state
 * of the client and sends it to the appropriate destination. It handles the
 * construction of the DHCP header, options, and transmission through the
 * associated network device.
 *
 * @param[in, out] pClient Pointer to the DHCP client for which to build and
 * send the message.
 * @param[in] kMessageType The type of DHCP message to send (e.g., DHCPDISCOVER,
 * DHCPOFFER, DHCPREQUEST, DHCPACK).
 * @param[in] kDstIP The destination IP address to send the message to. This
 * is typically the broadcast address or the DHCP server's IP address.
 *
 * @return The function returns the number of bytes sent on success, or a
 * negative error code on failure (e.g., if transmission fails).
 */
static int32_t _DHCPBuildAndSend(S_DHCPClient*  pClient,
                                 const uint8_t  kMessageType,
                                 const uint32_t kDstIP);

/**
 * @brief Parse DHCP options from a received DHCP message.
 *
 * @details This function parses the DHCP options from a received DHCP message
 * and populates the provided S_ParsedDHCPOptions structure with the relevant
 * information. It handles the extraction of various DHCP options such as
 * message type, requested IP address, server identifier, subnet mask, gateway,
 * DNS servers, lease time, renewal timer, and rebinding timer.
 *
 * @param[in] kpOptions Pointer to the buffer containing the DHCP options.
 * @param[in] kOptionsLength The length of the options buffer in bytes.
 * @param[out] pParsedOptions Pointer to the structure where parsed options will
 * be stored.
 *
 * @return The function returns 0 on success, or a negative error code on
 * failure (e.g., if the options are malformed or required options are missing).
 */
static int32_t _ParseDHCPOptions(const uint8_t*       kpOptions,
                                 const size_t         kOptionsLength,
                                 S_ParsedDHCPOptions* pParsedOptions);

/**
 * @brief Handle a received DHCP message for the specified client.
 *
 * @details This function processes a received DHCP message for the specified
 * client. It validates the message, extracts relevant information, and updates
 * the client's state accordingly. It handles different DHCP message types
 * (e.g., DHCPOFFER, DHCPACK, DHCPNAK) and performs necessary actions based on
 * the current state of the client.
 *
 * @param[in, out] pClient Pointer to the DHCP client that received the message.
 * @param[in] kpPacket Pointer to the buffer containing the received DHCP
 * message.
 * @param[in] kPacketLength The length of the received packet in bytes.
 * @param[in] kSrcPort The source port from which the DHCP message was received.
 */
static void _HandleDHCPMessage(S_DHCPClient*  pClient,
                               const uint8_t* kpPacket,
                               const size_t   kPacketLength,
                               const uint16_t kSrcPort);

/**
 * @brief Release a reference to a DHCP client.
 *
 * @details This function decrements the reference count of the specified DHCP
 * client. If the reference count reaches zero, it cleans up and frees the
 * resources associated with the client, including closing the UDP handle and
 * removing the client from the global list.
 *
 * @param[in] pClient Pointer to the DHCP client to release.
 */
static void _ReleaseClient(S_DHCPClient* pClient);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief The list of DHCP clients. */
static S_DHCPClient* spDHCPClientList;
/** @brief Lock for synchronizing access to the DHCP client list. */
static T_Spinlock sDHCPClientListLock;
/** @brief Counter for generating unique DHCP transaction IDs. */
static T_U32Atomic sTransactionIdCounter;

/** @brief The list of parameters to request from the DHCP server. */
static const uint8_t skParamReqList[] =
{
  DHCP_OPT_SUBNET_MASK,
  DHCP_OPT_ROUTER,
  DHCP_OPT_DNS_SERVER,
  DHCP_OPT_LEASE_TIME,
  DHCP_OPT_RENEWAL_T1,
  DHCP_OPT_REBINDING_T2
};

/** @brief The semaphore used to signal the DHCP worker thread. */
static S_KernelSemaphore sDhcpWorkerSem;

/** @brief The atomic variable indicating if a tick has been requested. */
static T_U32Atomic sTickRequested;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _TimerHandler(void* pArg)
{
  E_Return error;
  bool     hasClients;

  (void)pArg;

  SpinlockAcquire(&sDHCPClientListLock);
  hasClients = (spDHCPClientList != NULL);
  SpinlockRelease(&sDHCPClientListLock);

  if (hasClients == true)
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "DHCP timer expired, signaling worker thread");
    AtomicOr32(&sTickRequested, 1U);
    error = KernelSemaphorePost(&sDhcpWorkerSem);
    DHCP_ASSERT(error == NO_ERROR,
                "Failed to post to DHCP worker semaphore",
                error);
  }
}

static void* _ClientWorkerRoutine(void* pArg)
{
  E_Return       error;
  S_DHCPClient*  pClient;
  uint8_t        rxBuf[DHCP_MAX_PACKET_LEN];
  ssize_t        rxLen;
  uint32_t       srcIp;
  uint16_t       srcPort;
  uint32_t       tickRequested;
  S_DHCPClient** ppClients;
  uint32_t       clientsCap;
  uint32_t       clientCount;
  uint32_t       i;
  bool           isInit;
  bool           isStopped;
  T_UDPHandle    udpHandle;
  bool           lockHeld;
  bool           hasAcquiringClient;
  uint64_t       waitTimeoutNs;

  (void)pArg;

  ppClients     = NULL;
  clientsCap    = 0U;
  waitTimeoutNs = INFINITE_TIME_VALUE;

  while (true)
  {
    /* Wait for a signal to process DHCP client tasks. */
    error = KernelSemaphoreWait(&sDhcpWorkerSem, waitTimeoutNs);
    if (error != NO_ERROR && waitTimeoutNs == INFINITE_TIME_VALUE)
    {
      DHCP_ASSERT(false,
                  "Failed to wait on DHCP worker semaphore",
                  error);
    }

    tickRequested = AtomicExchange32(&sTickRequested, 0U);
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Processing DHCP client tasks");

    /* Snapshot active clients under list lock so concurrent DHCPRelease
     * cannot truncate traversal. */
    SpinlockAcquire(&sDHCPClientListLock);
    lockHeld = true;
    while (true)
    {
      clientCount = 0U;
      pClient = spDHCPClientList;
      while (pClient != NULL)
      {
        ++clientCount;
        pClient = pClient->pNext;
      }

      if (clientCount == 0U || clientCount <= clientsCap)
      {
        break;
      }

      /* Grow snapshot array outside the spinlock */
      SpinlockRelease(&sDHCPClientListLock);
      lockHeld = false;
      if (ppClients != NULL)
      {
        KFree(ppClients);
      }
      ppClients = KMalloc(sizeof(S_DHCPClient*) * clientCount);
      if (ppClients == NULL)
      {
        clientsCap = 0U;
        break;
      }
      clientsCap = clientCount;
      SpinlockAcquire(&sDHCPClientListLock);
      lockHeld = true;
    }

    if (clientCount == 0U || ppClients == NULL)
    {
      if (lockHeld == true)
      {
        SpinlockRelease(&sDHCPClientListLock);
      }
      waitTimeoutNs = INFINITE_TIME_VALUE;
      continue;
    }

    i = 0U;
    pClient = spDHCPClientList;
    while (pClient != NULL && i < clientCount)
    {
      AtomicIncrement32(&pClient->refCount);
      ppClients[i++] = pClient;
      pClient = pClient->pNext;
    }
    clientCount = i;
    SpinlockRelease(&sDHCPClientListLock);

    hasAcquiringClient = false;
    for (i = 0U; i < clientCount; ++i)
    {
      pClient = ppClients[i];

      SpinlockAcquire(&pClient->lock);
      isStopped = pClient->stopped;
      isInit    = (pClient->state == DHCP_CLIENT_STATE_INIT);
      udpHandle = pClient->udpHandle;
      SpinlockRelease(&pClient->lock);

      if (isStopped == false)
      {
        /* Process the DHCP client task. */
        if (isInit == true || tickRequested == 1U)
        {
          _ProcessDHCPClientTask(pClient);
        }

        /* Drain all pending messages for the client. */
        while (udpHandle != UDP_INVALID_HANDLE)
        {
          rxLen = UDPReceiveFrom(udpHandle,
                                 rxBuf,
                                 DHCP_MAX_PACKET_LEN,
                                 &srcIp,
                                 &srcPort,
                                 false,
                                 0);
          if (rxLen > 0)
          {
            _HandleDHCPMessage(pClient, rxBuf, (size_t)rxLen, srcPort);
          }
          else
          {
            break;
          }
        }

        SpinlockAcquire(&pClient->lock);
        if (pClient->stopped == false &&
            (pClient->state == DHCP_CLIENT_STATE_INIT ||
             pClient->state == DHCP_CLIENT_STATE_SELECTING ||
             pClient->state == DHCP_CLIENT_STATE_REQUESTING))
        {
          hasAcquiringClient = true;
        }
        SpinlockRelease(&pClient->lock);
      }

      _ReleaseClient(pClient);
    }

    waitTimeoutNs = (hasAcquiringClient == true) ?
                    DHCP_ACQUIRE_POLL_NS :
                    INFINITE_TIME_VALUE;
  }

  return NULL;
}

static void _ProcessDHCPClientTask(S_DHCPClient* pClient)
{
  bool     sendDiscover;
  bool     sendRequest;
  bool     wakeWorker;
  uint32_t dstIp;
  E_Return error;

  sendDiscover = false;
  sendRequest  = false;
  wakeWorker   = false;
  dstIp        = IPV4_ADDR_BROADCAST;

  SpinlockAcquire(&pClient->lock);

  if (pClient->stopped == true)
  {
    SpinlockRelease(&pClient->lock);
    return;
  }

  switch (pClient->state)
  {
    case DHCP_CLIENT_STATE_INIT:
      pClient->state        = DHCP_CLIENT_STATE_SELECTING;
      pClient->retxTimerSec = pClient->retxBackoffSec;
      sendDiscover          = true;
      break;

    case DHCP_CLIENT_STATE_SELECTING:
      if (pClient->secsElapsed < UINT16_MAX)
      {
        ++pClient->secsElapsed;
      }
      if (pClient->retxTimerSec > 1U)
      {
        --pClient->retxTimerSec;
      }
      else
      {
        if (pClient->retxBackoffSec < DHCP_MAX_RETX_SEC)
        {
          pClient->retxBackoffSec *= 2U;
        }
        pClient->retxTimerSec = pClient->retxBackoffSec;
        sendDiscover          = true;
      }
      break;

    case DHCP_CLIENT_STATE_REQUESTING:
      if (pClient->secsElapsed < UINT16_MAX)
      {
        ++pClient->secsElapsed;
      }
      if (pClient->retxTimerSec > 1U)
      {
        --pClient->retxTimerSec;
      }
      else
      {
        if (pClient->retxBackoffSec >= DHCP_MAX_RETX_SEC)
        {
          /* Exhausted retries in REQUESTING -> restart from INIT */
          pClient->state            = DHCP_CLIENT_STATE_INIT;
          pClient->offeredIPAddress = IPV4_ADDR_ANY;
          pClient->serverIp         = IPV4_ADDR_ANY;
          pClient->transactionId    = AtomicIncrement32(&sTransactionIdCounter);
          pClient->secsElapsed      = 0U;
          pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;
          pClient->retxTimerSec     = 0U;
          wakeWorker                = true;
        }
        else
        {
          pClient->retxBackoffSec *= 2U;
          pClient->retxTimerSec    = pClient->retxBackoffSec;
          sendRequest              = true;
          dstIp                    = IPV4_ADDR_BROADCAST;
        }
      }
      break;

    case DHCP_CLIENT_STATE_BOUND:
      if (pClient->leaseTimeSec != DHCP_LEASE_INFINITE)
      {
        ++pClient->leaseElapsedSec;
        if (pClient->leaseElapsedSec >= pClient->t1Sec)
        {
          pClient->state         = DHCP_CLIENT_STATE_RENEWING;
          pClient->transactionId = AtomicIncrement32(&sTransactionIdCounter);
          pClient->secsElapsed   = 0U;
          pClient->retxTimerSec  = 60U;
          sendRequest            = true;
          dstIp                  = pClient->serverIp;
        }
      }
      break;

    case DHCP_CLIENT_STATE_RENEWING:
      if (pClient->secsElapsed < UINT16_MAX)
      {
        ++pClient->secsElapsed;
      }
      ++pClient->leaseElapsedSec;
      if (pClient->leaseElapsedSec >= pClient->t2Sec)
      {
        pClient->state        = DHCP_CLIENT_STATE_REBINDING;
        pClient->retxTimerSec = 60U;
        sendRequest           = true;
        dstIp                 = IPV4_ADDR_BROADCAST;
      }
      else if (pClient->retxTimerSec > 1U)
      {
        --pClient->retxTimerSec;
      }
      else
      {
        uint32_t remToT2      = pClient->t2Sec - pClient->leaseElapsedSec;
        pClient->retxTimerSec = (remToT2 > 120U) ? (remToT2 / 2U) : 60U;
        sendRequest           = true;
        dstIp                 = pClient->serverIp;
      }
      break;

    case DHCP_CLIENT_STATE_REBINDING:
      if (pClient->secsElapsed < UINT16_MAX)
      {
        ++pClient->secsElapsed;
      }
      ++pClient->leaseElapsedSec;
      if (pClient->leaseElapsedSec >= pClient->leaseTimeSec)
      {
        /* Lease expired: clear interface config and restart at INIT */
        pClient->pDevice->ipv4Address      = IPV4_ADDR_ANY;
        pClient->pDevice->ipv4Netmask      = IPV4_ADDR_ANY;
        pClient->pDevice->ipv4Gateway      = IPV4_ADDR_ANY;
        pClient->pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
        pClient->pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;

        pClient->state            = DHCP_CLIENT_STATE_INIT;
        pClient->offeredIPAddress = IPV4_ADDR_ANY;
        pClient->serverIp         = IPV4_ADDR_ANY;
        pClient->transactionId    = AtomicIncrement32(&sTransactionIdCounter);
        pClient->secsElapsed      = 0U;
        pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;
        wakeWorker                = true;
        pClient->retxTimerSec     = 0U;
      }
      else if (pClient->retxTimerSec > 1U)
      {
        --pClient->retxTimerSec;
      }
      else
      {
        uint32_t remToExp     = pClient->leaseTimeSec - pClient->leaseElapsedSec;
        pClient->retxTimerSec = (remToExp > 120U) ? (remToExp / 2U) : 60U;
        sendRequest           = true;
        dstIp                 = IPV4_ADDR_BROADCAST;
      }
      break;

    default:
      break;
  }

  SpinlockRelease(&pClient->lock);

  if (wakeWorker == true)
  {
    error = KernelSemaphorePost(&sDhcpWorkerSem);
    DHCP_ASSERT(error == NO_ERROR,
                "Failed to post to DHCP worker semaphore",
                error);
  }

  if (sendDiscover == true)
  {
    (void)_DHCPBuildAndSend(pClient, DHCP_MSG_DISCOVER, IPV4_ADDR_BROADCAST);
  }
  else if (sendRequest == true)
  {
    (void)_DHCPBuildAndSend(pClient, DHCP_MSG_REQUEST, dstIp);
  }
}

static S_DHCPClient* _GetClientForDevice(S_NetworkDevice* pDevice)
{
  S_DHCPClient* pClient;

  pClient = spDHCPClientList;
  while (pClient != NULL)
  {
    if (pClient->pDevice == pDevice)
    {
      break;
    }
    pClient = pClient->pNext;
  }

  return pClient;
}

static int32_t _DHCPBuildAndSend(S_DHCPClient*  pClient,
                                 const uint8_t  kMessageType,
                                 const uint32_t kDstIP)
{
  S_DHCPMessage*    pMsg;
  ssize_t           sendResult;
  uint8_t           packet[DHCP_MAX_PACKET_LEN];
  uint32_t          offset;
  uint32_t          txId;
  uint16_t          secsElapsed;
  uint32_t          offeredIp;
  uint32_t          serverIp;
  E_DHCPClientState state;
  T_UDPHandle       udpHandle;
  S_NetworkDevice*  pDevice;

  SpinlockAcquire(&pClient->lock);
  if (pClient->stopped == true && kMessageType != DHCP_MSG_RELEASE)
  {
    SpinlockRelease(&pClient->lock);
    return -EINTR;
  }
  txId        = pClient->transactionId;
  secsElapsed = pClient->secsElapsed;
  offeredIp   = pClient->offeredIPAddress;
  serverIp    = pClient->serverIp;
  state       = pClient->state;
  udpHandle   = pClient->udpHandle;
  pDevice     = pClient->pDevice;
  SpinlockRelease(&pClient->lock);

  if (udpHandle == UDP_INVALID_HANDLE)
  {
    return -EBADF;
  }

  pMsg = (S_DHCPMessage*)packet;
  memset(pMsg, 0, sizeof(S_DHCPMessage));

  /* Build the message. */
  pMsg->header.op    = DHCP_OP_BOOTREQUEST;
  pMsg->header.htype = DHCP_HTYPE_ETHERNET;
  pMsg->header.hlen  = ETH_ADDR_LEN;
  pMsg->header.xid   = HTONL(txId);
  pMsg->header.secs  = HTONS(secsElapsed);
  pMsg->header.yiaddr = IPV4_ADDR_ANY;
  pMsg->header.siaddr = IPV4_ADDR_ANY;
  pMsg->header.giaddr = IPV4_ADDR_ANY;
  UnpackMACAddress(pDevice->macAddress, pMsg->header.chaddr);
  pMsg->header.magicCookie = HTONL(DHCP_MAGIC_COOKIE);

  /* Set the ciaddr and flags based on the message type and client state. */
  if (kMessageType == DHCP_MSG_RELEASE ||
      (kMessageType == DHCP_MSG_REQUEST &&
        (state == DHCP_CLIENT_STATE_RENEWING ||
         state == DHCP_CLIENT_STATE_REBINDING)))
  {
    pMsg->header.ciaddr = offeredIp;
    pMsg->header.flags  = 0U;
  }
  else
  {
    pMsg->header.ciaddr = IPV4_ADDR_ANY;
    pMsg->header.flags  = HTONS(DHCP_FLAG_BROADCAST);
  }

  offset = 0;

  /* Build the options */
  pMsg->options[offset++] = DHCP_OPT_MESSAGE_TYPE;
  pMsg->options[offset++] = 1;
  pMsg->options[offset++] = kMessageType;

  pMsg->options[offset++] = DHCP_OPT_CLIENT_IDENTIFIER;
  pMsg->options[offset++] = 1 + ETH_ADDR_LEN;
  pMsg->options[offset++] = DHCP_HTYPE_ETHERNET;
  memcpy(&pMsg->options[offset], pMsg->header.chaddr, ETH_ADDR_LEN);
  offset += ETH_ADDR_LEN;

  /* Option 50: Requested IP Address (SELECTING REQUEST and DECLINE only) */
  if (kMessageType == DHCP_MSG_DECLINE ||
      (kMessageType == DHCP_MSG_REQUEST &&
      state == DHCP_CLIENT_STATE_REQUESTING))
  {
    pMsg->options[offset++] = DHCP_OPT_REQUESTED_IP;
    pMsg->options[offset++] = sizeof(uint32_t);
    memcpy(&pMsg->options[offset],
           &offeredIp,
           sizeof(uint32_t));
    offset += sizeof(uint32_t);
  }

  /* Option 54: Server Identifier (SELECTING REQUEST, DECLINE, and RELEASE) */
  if (kMessageType == DHCP_MSG_DECLINE ||
      kMessageType == DHCP_MSG_RELEASE ||
      (kMessageType == DHCP_MSG_REQUEST && state == DHCP_CLIENT_STATE_REQUESTING))
  {
    pMsg->options[offset++] = DHCP_OPT_SERVER_ID;
    pMsg->options[offset++] = sizeof(uint32_t);
    memcpy(&pMsg->options[offset], &serverIp, sizeof(uint32_t));
    offset += sizeof(uint32_t);
  }

  /* Option 55: Parameter Request List (DISCOVER and REQUEST) */
  if (kMessageType == DHCP_MSG_DISCOVER || kMessageType == DHCP_MSG_REQUEST)
  {
    pMsg->options[offset++] = DHCP_OPT_PARAM_REQ_LIST;
    pMsg->options[offset++] = (uint8_t)sizeof(skParamReqList);
    memcpy(&pMsg->options[offset], skParamReqList, sizeof(skParamReqList));
    offset += sizeof(skParamReqList);
  }

  /* Option 255: End Option */
  pMsg->options[offset++] = DHCP_OPT_END;

  offset += sizeof(S_DHCPMessageHeader);
  /* Ensure the offset is at least the minimum length. */
  if (offset < DHCP_MIN_PACKET_LEN)
  {
    offset = DHCP_MIN_PACKET_LEN;
  }

  KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                MODULE_NAME,
                "Sending DHCP message: pClient=%p, "
                "messageType=%u, dstIP=%u.%u.%u.%u",
                pClient,
                kMessageType,
                kDstIP & 0xFF,
                (kDstIP >> 8) & 0xFF,
                (kDstIP >> 16) & 0xFF,
                (kDstIP >> 24) & 0xFF);

  sendResult = UDPSendTo(udpHandle,
                         pDevice,
                         packet,
                         offset,
                         kDstIP,
                         DHCP_SERVER_PORT,
                         false);
  if (sendResult == offset)
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Successfully sent DHCP message: pClient=%p, "
                 "messageType=%u, dstIP=%u.%u.%u.%u",
                 pClient,
                 kMessageType,
                 kDstIP & 0xFF,
                 (kDstIP >> 8) & 0xFF,
                 (kDstIP >> 16) & 0xFF,
                 (kDstIP >> 24) & 0xFF);
    sendResult = 0;
  }
  else
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to send DHCP message: pClient=%p, "
                 "messageType=%u, dstIP=%u.%u.%u.%u, error=%d",
                 pClient,
                 kMessageType,
                 kDstIP & 0xFF,
                 (kDstIP >> 8) & 0xFF,
                 (kDstIP >> 16) & 0xFF,
                 (kDstIP >> 24) & 0xFF,
                 sendResult);
  }

  return sendResult;
}

static int32_t _ParseDHCPOptions(const uint8_t*       kpOptions,
                                 const size_t         kOptionsLength,
                                 S_ParsedDHCPOptions* pParsedOptions)
{
  size_t  offset;
  uint8_t optionCode;
  uint8_t optionLen;
  int32_t retVal;

  retVal = -EINVAL;
  offset = 0;
  optionCode = 0;

  memset(pParsedOptions, 0, sizeof(S_ParsedDHCPOptions));
  while (offset < kOptionsLength)
  {
    optionCode = kpOptions[offset++];
    if (optionCode == DHCP_OPT_END)
    {
      retVal = 0;
      break;
    }
    else if (optionCode == DHCP_OPT_PAD)
    {
      continue;
    }

    if (offset >= kOptionsLength)
    {
      break;
    }

    optionLen = kpOptions[offset++];
    if (offset + optionLen > kOptionsLength)
    {
      break;
    }

    switch (optionCode)
    {
      case DHCP_OPT_MESSAGE_TYPE:
        if (optionLen == 1)
        {
          pParsedOptions->messageType = kpOptions[offset];
        }
        break;
      case DHCP_OPT_REQUESTED_IP:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->requestedIp,
                 &kpOptions[offset],
                 sizeof(uint32_t));
        }
        break;
      case DHCP_OPT_SERVER_ID:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->serverId,
                 &kpOptions[offset],
                 sizeof(uint32_t));
        }
        break;
      case DHCP_OPT_SUBNET_MASK:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->subnetMask,
                 &kpOptions[offset],
                 sizeof(uint32_t));
        }
        break;
      case DHCP_OPT_ROUTER:
        if (optionLen >= sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->gateway,
                 &kpOptions[offset],
                 sizeof(uint32_t));
        }
        break;
      case DHCP_OPT_DNS_SERVER:
        if (optionLen >= sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->dnsPrimary,
                 &kpOptions[offset],
                 sizeof(uint32_t));
          if (optionLen >= 2 * sizeof(uint32_t))
          {
            memcpy(&pParsedOptions->dnsSecondary,
                   &kpOptions[offset + sizeof(uint32_t)],
                   sizeof(uint32_t));
          }
        }
        break;
      case DHCP_OPT_LEASE_TIME:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->leaseTimeSec,
                 &kpOptions[offset],
                 sizeof(uint32_t));
          pParsedOptions->leaseTimeSec = NTOHL(pParsedOptions->leaseTimeSec);
        }
        break;
      case DHCP_OPT_RENEWAL_T1:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->t1Sec, &kpOptions[offset], sizeof(uint32_t));
          pParsedOptions->t1Sec = NTOHL(pParsedOptions->t1Sec);
        }
        break;
      case DHCP_OPT_REBINDING_T2:
        if (optionLen == sizeof(uint32_t))
        {
          memcpy(&pParsedOptions->t2Sec, &kpOptions[offset], sizeof(uint32_t));
          pParsedOptions->t2Sec = NTOHL(pParsedOptions->t2Sec);
        }
        break;
      default:
        /* Ignore unknown options */
        break;
    }
    offset += optionLen;
  }

  /* Validate mandatory Option 53 & Option 54, and apply RFC 2131 defaults */
  if (retVal == 0)
  {
    if (pParsedOptions->messageType == 0U ||
        pParsedOptions->serverId == IPV4_ADDR_ANY)
    {
      retVal = -EINVAL;
    }
    else if (pParsedOptions->leaseTimeSec > 0U)
    {
      if (pParsedOptions->leaseTimeSec == DHCP_LEASE_INFINITE)
      {
        pParsedOptions->t1Sec = DHCP_LEASE_INFINITE;
        pParsedOptions->t2Sec = DHCP_LEASE_INFINITE;
      }
      else
      {
        if (pParsedOptions->t1Sec == 0U ||
            pParsedOptions->t1Sec >= pParsedOptions->leaseTimeSec)
        {
          pParsedOptions->t1Sec = pParsedOptions->leaseTimeSec / 2U;
        }
        if (pParsedOptions->t2Sec == 0U ||
            pParsedOptions->t2Sec <= pParsedOptions->t1Sec ||
            pParsedOptions->t2Sec >= pParsedOptions->leaseTimeSec)
        {
          pParsedOptions->t2Sec = (uint32_t)(((uint64_t)pParsedOptions->leaseTimeSec * 7ULL) / 8ULL);
        }
      }
    }
  }

  return retVal;
}

static void _HandleDHCPMessage(S_DHCPClient*  pClient,
                               const uint8_t* kpPacket,
                               const size_t   kPacketLength,
                               const uint16_t kSrcPort)
{
  S_DHCPMessage*      pMsg;
  S_ParsedDHCPOptions parsedOptions;
  int32_t             parseResult;
  uint8_t             mac[ETH_ADDR_LEN];
  uint8_t             conflictMAC[ETH_ADDR_LEN];
  bool                bound;
  bool                arpProbe;
  bool                notifyWaiters;
  E_Return            error;
  uint32_t            expectedXid;
  uint32_t            offeredIp;

  /* Validate the parameters */
  if (pClient != NULL &&
      kpPacket != NULL &&
      kPacketLength >= sizeof(S_DHCPMessageHeader) &&
      kSrcPort == DHCP_SERVER_PORT)
  {
    pMsg = (S_DHCPMessage*)kpPacket;

    UnpackMACAddress(pClient->pDevice->macAddress, mac);

    SpinlockAcquire(&pClient->lock);
    if (pClient->stopped == true)
    {
      SpinlockRelease(&pClient->lock);
      return;
    }
    expectedXid = pClient->transactionId;
    SpinlockRelease(&pClient->lock);

    /* Validate the transaction */
    if (pMsg->header.xid == HTONL(expectedXid) &&
        pMsg->header.magicCookie == HTONL(DHCP_MAGIC_COOKIE) &&
        pMsg->header.op == DHCP_OP_BOOTREPLY &&
        pMsg->header.htype == DHCP_HTYPE_ETHERNET &&
        pMsg->header.hlen == ETH_ADDR_LEN &&
        memcmp(pMsg->header.chaddr, mac, ETH_ADDR_LEN) == 0)
    {
      /* Parse the DHCP options */
      parseResult = _ParseDHCPOptions(pMsg->options,
                                      kPacketLength -
                                      __builtin_offsetof(S_DHCPMessage, options),
                                      &parsedOptions);
      if (parseResult == 0)
      {
        bound = false;

        SpinlockAcquire(&pClient->lock);

        if (pClient->stopped == true || pClient->transactionId != expectedXid)
        {
          SpinlockRelease(&pClient->lock);
          return;
        }

        /* Handle the message based on the parsed options and current state */
        if (pClient->state == DHCP_CLIENT_STATE_SELECTING &&
            parsedOptions.messageType == DHCP_MSG_OFFER &&
            pMsg->header.yiaddr != IPV4_ADDR_ANY)
        {
          /* Handle DHCPOFFER */
          pClient->offeredIPAddress = pMsg->header.yiaddr;
          pClient->offeredNetmask   = parsedOptions.subnetMask;
          pClient->offeredGateway   = parsedOptions.gateway;
          pClient->dnsPrimary       = parsedOptions.dnsPrimary;
          pClient->dnsSecondary     = parsedOptions.dnsSecondary;
          pClient->serverIp         = parsedOptions.serverId;
          pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;
          pClient->retxTimerSec     = pClient->retxBackoffSec;

          /* Transition to REQUESTING state */
          pClient->state = DHCP_CLIENT_STATE_REQUESTING;

          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Received DHCPOFFER: pClient=%p, "
                       "offeredIP=%u.%u.%u.%u, serverIP=%u.%u.%u.%u",
                       pClient,
                       pClient->offeredIPAddress & 0xFF,
                       (pClient->offeredIPAddress >> 8) & 0xFF,
                       (pClient->offeredIPAddress >> 16) & 0xFF,
                       (pClient->offeredIPAddress >> 24) & 0xFF,
                       pClient->serverIp & 0xFF,
                       (pClient->serverIp >> 8) & 0xFF,
                       (pClient->serverIp >> 16) & 0xFF,
                       (pClient->serverIp >> 24) & 0xFF);

          SpinlockRelease(&pClient->lock);

          /* Send DHCPREQUEST */
          _DHCPBuildAndSend(pClient, DHCP_MSG_REQUEST, IPV4_ADDR_BROADCAST);
        }
        else if ((pClient->state == DHCP_CLIENT_STATE_REQUESTING ||
                  pClient->state == DHCP_CLIENT_STATE_RENEWING   ||
                  pClient->state == DHCP_CLIENT_STATE_REBINDING) &&
                 parsedOptions.messageType == DHCP_MSG_ACK &&
                 pMsg->header.yiaddr != IPV4_ADDR_ANY &&
                 parsedOptions.leaseTimeSec > 0 &&
                 (pClient->state == DHCP_CLIENT_STATE_REBINDING ||
                  pClient->serverIp == IPV4_ADDR_ANY ||
                  parsedOptions.serverId == pClient->serverIp))
        {
          if (pClient->state == DHCP_CLIENT_STATE_REQUESTING)
          {
            arpProbe      = true;
            notifyWaiters = true;
          }
          else
          {
            arpProbe      = false;
            notifyWaiters = false;
          }

          pClient->offeredIPAddress = pMsg->header.yiaddr;
          pClient->serverIp         = parsedOptions.serverId;
          pClient->offeredNetmask   = (parsedOptions.subnetMask != IPV4_ADDR_ANY) ?
                                      parsedOptions.subnetMask : pClient->offeredNetmask;
          pClient->offeredGateway   = (parsedOptions.gateway != IPV4_ADDR_ANY) ?
                                      parsedOptions.gateway : pClient->offeredGateway;
          pClient->dnsPrimary       = (parsedOptions.dnsPrimary != IPV4_ADDR_ANY) ?
                                      parsedOptions.dnsPrimary : pClient->dnsPrimary;
          pClient->dnsSecondary     = (parsedOptions.dnsSecondary != IPV4_ADDR_ANY) ?
                                      parsedOptions.dnsSecondary :
                                      pClient->dnsSecondary;
          pClient->leaseTimeSec     = parsedOptions.leaseTimeSec;
          pClient->t1Sec            = parsedOptions.t1Sec;
          pClient->t2Sec            = parsedOptions.t2Sec;
          pClient->leaseElapsedSec  = 0U;
          pClient->retxTimerSec     = 0U;
          pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;
          offeredIp                 = pClient->offeredIPAddress;

          SpinlockRelease(&pClient->lock);

          /* RFC 2131 §4.4.1 / RFC 5227: Probe offered IP before binding */
          if (arpProbe == true)
          {
            ARPProbe(pClient->pDevice, offeredIp);
            SleepNs(DHCP_ARP_PROBE_WAIT_NS, NULL);

            if (ARPResolveAddress(pClient->pDevice, offeredIp, conflictMAC) == true)
            {
              SpinlockAcquire(&pClient->lock);
              if (pClient->stopped == true || pClient->transactionId != expectedXid)
              {
                SpinlockRelease(&pClient->lock);
                return;
              }
              SpinlockRelease(&pClient->lock);

              (void)_DHCPBuildAndSend(pClient, DHCP_MSG_DECLINE, IPV4_ADDR_BROADCAST);

              SpinlockAcquire(&pClient->lock);
              if (pClient->stopped == false && pClient->transactionId == expectedXid)
              {
                pClient->state            = DHCP_CLIENT_STATE_INIT;
                pClient->offeredIPAddress = IPV4_ADDR_ANY;
                pClient->serverIp         = IPV4_ADDR_ANY;
                pClient->transactionId    = AtomicIncrement32(&sTransactionIdCounter);
                pClient->secsElapsed      = 0U;
                pClient->retxTimerSec     = 0U;
                pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;
                SpinlockRelease(&pClient->lock);

                error = KernelSemaphorePost(&sDhcpWorkerSem);
                DHCP_ASSERT(error == NO_ERROR,
                            "Failed to post to DHCP worker semaphore",
                            error);
              }
              else
              {
                SpinlockRelease(&pClient->lock);
              }
              return;
            }
          }

          SpinlockAcquire(&pClient->lock);
          if (pClient->stopped == true || pClient->transactionId != expectedXid)
          {
            SpinlockRelease(&pClient->lock);
            return;
          }

          /* Apply network configuration to interface */
          pClient->pDevice->ipv4Address      = pClient->offeredIPAddress;
          pClient->pDevice->ipv4Netmask      = pClient->offeredNetmask;
          pClient->pDevice->ipv4Gateway      = pClient->offeredGateway;
          pClient->pDevice->ipv4DnsPrimary   = pClient->dnsPrimary;
          pClient->pDevice->ipv4DnsSecondary = pClient->dnsSecondary;
          pClient->state = DHCP_CLIENT_STATE_BOUND;

          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Setup interface %s with IP=%u.%u.%u.%u, "
                       "mask=%u.%u.%u.%u, gw=%u.%u.%u.%u, dns1=%u.%u.%u.%u, "
                       "dns2=%u.%u.%u.%u, lease=%us",
                       pClient->pDevice->pName,
                       pClient->offeredIPAddress & 0xFF,
                       (pClient->offeredIPAddress >> 8) & 0xFF,
                       (pClient->offeredIPAddress >> 16) & 0xFF,
                       (pClient->offeredIPAddress >> 24) & 0xFF,
                       pClient->offeredNetmask & 0xFF,
                       (pClient->offeredNetmask >> 8) & 0xFF,
                       (pClient->offeredNetmask >> 16) & 0xFF,
                       (pClient->offeredNetmask >> 24) & 0xFF,
                       pClient->offeredGateway & 0xFF,
                       (pClient->offeredGateway >> 8) & 0xFF,
                       (pClient->offeredGateway >> 16) & 0xFF,
                       (pClient->offeredGateway >> 24) & 0xFF,
                       pClient->dnsPrimary & 0xFF,
                       (pClient->dnsPrimary >> 8) & 0xFF,
                       (pClient->dnsPrimary >> 16) & 0xFF,
                       (pClient->dnsPrimary >> 24) & 0xFF,
                       pClient->dnsSecondary & 0xFF,
                       (pClient->dnsSecondary >> 8) & 0xFF,
                       (pClient->dnsSecondary >> 16) & 0xFF,
                       (pClient->dnsSecondary >> 24) & 0xFF,
                       pClient->leaseTimeSec);


          SpinlockRelease(&pClient->lock);

          ARPAnnounce(pClient->pDevice, offeredIp);
          bound = notifyWaiters;
        }
        else if ((pClient->state == DHCP_CLIENT_STATE_REQUESTING ||
                  pClient->state == DHCP_CLIENT_STATE_RENEWING   ||
                  pClient->state == DHCP_CLIENT_STATE_REBINDING) &&
                 parsedOptions.messageType == DHCP_MSG_NAK &&
                 (pClient->state == DHCP_CLIENT_STATE_REBINDING ||
                  pClient->serverIp == IPV4_ADDR_ANY ||
                  parsedOptions.serverId == pClient->serverIp))
        {
          /* RFC 2131 §4.4.1: On DHCPNAK, clear config and restart at INIT */
          pClient->pDevice->ipv4Address      = IPV4_ADDR_ANY;
          pClient->pDevice->ipv4Netmask      = IPV4_ADDR_ANY;
          pClient->pDevice->ipv4Gateway      = IPV4_ADDR_ANY;
          pClient->pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
          pClient->pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;

          pClient->state            = DHCP_CLIENT_STATE_INIT;
          pClient->offeredIPAddress = IPV4_ADDR_ANY;
          pClient->serverIp         = IPV4_ADDR_ANY;
          pClient->transactionId    = AtomicIncrement32(&sTransactionIdCounter);
          pClient->secsElapsed      = 0U;
          pClient->retxTimerSec     = 0U;
          pClient->retxBackoffSec   = DHCP_INITIAL_RETX_SEC;

          SpinlockRelease(&pClient->lock);

          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "RX DHCPNAK on %s: restarting DHCP discovery",
                       pClient->pDevice->pName);

          error = KernelSemaphorePost(&sDhcpWorkerSem);
          DHCP_ASSERT(error == NO_ERROR,
                      "Failed to post to DHCP worker semaphore",
                      error);
        }
        else
        {
          SpinlockRelease(&pClient->lock);
        }

        /* Notify the waiting thread if the address is bound */
        if (bound == true)
        {
          error = KernelSemaphorePostAll(&pClient->boundSemaphore);
          DHCP_ASSERT(error == NO_ERROR,
                      "Failed to post to DHCP bound semaphore",
                      error);
        }
      }
      else
      {
        KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to parse DHCP options: error=%d",
                     parseResult);
      }
    }
    else
    {
      KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received DHCP message with mismatched transaction ID: "
                   "expected=%u, received=%u",
                   expectedXid,
                   NTOHL(pMsg->header.xid));
    }
  }
  else
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameters for handling DHCP message");
  }
}

static void _ReleaseClient(S_DHCPClient* pClient)
{
  E_Return error;
  int32_t  closeRet;

  if (AtomicDecrement32(&pClient->refCount) == 1U)
  {
    error = KernelSemaphoreDestroy(&pClient->boundSemaphore);
    DHCP_ASSERT(error == NO_ERROR,
                "Failed to destroy DHCP bound semaphore",
                error);

    if (pClient->udpHandle != UDP_INVALID_HANDLE)
    {
      closeRet = UDPClose(pClient->udpHandle);
      DHCP_ASSERT(closeRet == 0,
                  "Failed to close UDP endpoint for DHCP client",
                  closeRet);
    }

    KFree(pClient);
  }
}

void DHCPInit(void)
{
  E_Return               error;
  S_KernelThread*        pThread;
  const char             threadName[THREAD_NAME_MAX_LENGTH] = "kdhcp";
  S_CPUMask              cpuMask;
  T_NetManagerTaskHandle periodicTaskHandle;

  /* Initialize the DHCP client list. */
  spDHCPClientList = NULL;
  sDHCPClientListLock = SPINLOCK_INIT_VALUE;
  sTransactionIdCounter = 0;

  error = KernelSemaphoreInit(&sDhcpWorkerSem,
                              KSEMAPHORE_FLAG_QUEUING_PRIO,
                               0);
  DHCP_ASSERT(error == NO_ERROR,
              "Failed to initialize DHCP worker semaphore",
              error);

  /* Create the periodic timer. */
  periodicTaskHandle = NetManagerAddPeriodicTask(_TimerHandler,
                                                 NULL,
                                                 DHCP_CLIENT_PERIOD_NS,
                                                 0);
  DHCP_ASSERT(periodicTaskHandle != NULL,
              "Failed to create DHCP periodic timer",
              -ENOMEM);

  /* Create the client thread */
  CPU_MASK_RESET(cpuMask);
  CPU_MASK_SET(cpuMask, 0);
  error = CreateThread(&pThread,
                       true,
                       DHCP_CLIENT_PRIORITY,
                       threadName,
                       DHCP_CLIENT_STACK_SIZE,
                       cpuMask,
                       _ClientWorkerRoutine,
                       NULL,
                       NULL);
  DHCP_ASSERT(error == NO_ERROR,
              "Failed to create DHCP client thread",
              error);

  KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
               MODULE_NAME,
               "DHCP client initialized successfully");
}

int32_t DHCPAcquireAddress(S_NetworkDevice* pDevice, const uint32_t kTimeoutMs)
{
  E_Return      error;
  int32_t       retVal;
  S_DHCPClient* pClient;
  uint64_t      timeoutNs;

  retVal = DHCPStart(pDevice);
  if (retVal == 0 || retVal == -EALREADY)
  {
    /* Wait for the DHCP client to acquire an address. */
    SpinlockAcquire(&sDHCPClientListLock);
    pClient = _GetClientForDevice(pDevice);
    if (pClient != NULL)
    {
      AtomicIncrement32(&pClient->refCount);
    }
    SpinlockRelease(&sDHCPClientListLock);
    if (pClient != NULL)
    {
      SpinlockAcquire(&pClient->lock);
      if (pClient->state == DHCP_CLIENT_STATE_BOUND ||
          pClient->state == DHCP_CLIENT_STATE_RENEWING ||
          pClient->state == DHCP_CLIENT_STATE_REBINDING)
      {
        SpinlockRelease(&pClient->lock);
        KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "DHCP client already bound for device: pDevice=%s",
                     pDevice->pName);
        retVal = 0;
      }
      else
      {
        /* Drain stale semaphore tokens while holding pClient->lock */
        while (KernelSemaphoreTryWait(&pClient->boundSemaphore, NULL) == NO_ERROR)
        {
        }

        SpinlockRelease(&pClient->lock);
        timeoutNs = (kTimeoutMs == 0U) ?
                    INFINITE_TIME_VALUE :
                    ((uint64_t)kTimeoutMs * 1000000ULL);
        error = KernelSemaphoreWait(&pClient->boundSemaphore, timeoutNs);
        if (error == NO_ERROR)
        {
          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "DHCP client acquired address for device: pDevice=%s",
                      pDevice->pName);
          SpinlockAcquire(&pClient->lock);
          if (pClient->stopped == false &&
              (pClient->state == DHCP_CLIENT_STATE_BOUND ||
               pClient->state == DHCP_CLIENT_STATE_RENEWING ||
               pClient->state == DHCP_CLIENT_STATE_REBINDING))
          {
            retVal = 0;
          }
          else
          {
            retVal = -EINTR;
          }
          SpinlockRelease(&pClient->lock);
        }
        else
        {
          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                      MODULE_NAME,
                      "DHCP client failed to acquire address for device: "
                      "pDevice=%s, error=%d",
                      pDevice->pName,
                      error);
          retVal = -ETIMEDOUT;
        }
      }

      _ReleaseClient(pClient);
    }
    else
    {
      KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "DHCP client not found for device: pDevice=%s",
                   pDevice->pName);
      retVal = -ENODEV;
    }
  }
  else
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to start DHCP client for device: pDevice=%s",
                 pDevice->pName);
  }

  return retVal;
}

int32_t DHCPStart(S_NetworkDevice* pDevice)
{
  int32_t        retVal;
  S_DHCPClient*  pClient;
  ssize_t        error;
  E_Return       retCode;

  if (pDevice != NULL && pDevice->isLoopback == false)
  {
    SpinlockAcquire(&sDHCPClientListLock);

    pClient = _GetClientForDevice(pDevice);

    SpinlockRelease(&sDHCPClientListLock);
    if (pClient == NULL)
    {
      /* Allocate the client */
      pClient = KMalloc(sizeof(S_DHCPClient));
      if (pClient == NULL)
      {
        KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to allocate memory for DHCP client: "
                     "pDevice=%s",
                     pDevice->pName);
        return -ENOMEM;
      }

      /* Create the UDP endpoint */
      pClient->udpHandle = UDPCreate();
      if (pClient->udpHandle != UDP_INVALID_HANDLE)
      {
        error = UDPBind(pClient->udpHandle,
                        pDevice,
                        IPV4_ADDR_ANY,
                        DHCP_CLIENT_PORT);
        if (error >= 0)
        {
          retCode = KernelSemaphoreInit(&pClient->boundSemaphore,
                                        KSEMAPHORE_FLAG_QUEUING_PRIO,
                                        0);
          if (retCode == NO_ERROR)
          {
            /* Initialize the client */
            SPINLOCK_INIT(pClient->lock);
            pClient->pDevice       = pDevice;
            pClient->stopped       = false;
            pClient->state         = DHCP_CLIENT_STATE_INIT;
            pClient->transactionId = AtomicIncrement32(&sTransactionIdCounter);

            pClient->secsElapsed          = 0;
            pClient->offeredIPAddress     = IPV4_ADDR_ANY;
            pClient->offeredNetmask       = IPV4_ADDR_ANY;
            pClient->offeredGateway       = IPV4_ADDR_ANY;
            pClient->dnsPrimary           = IPV4_ADDR_ANY;
            pClient->dnsSecondary         = IPV4_ADDR_ANY;
            pClient->serverIp             = IPV4_ADDR_ANY;
            pClient->leaseTimeSec         = 0;
            pClient->t1Sec                = 0;
            pClient->t2Sec                = 0;
            pClient->leaseElapsedSec      = 0;
            pClient->retxTimerSec         = 0;
            pClient->retxBackoffSec       = DHCP_INITIAL_RETX_SEC;

            pClient->refCount = 1U;

            /* Re-check under sDHCPClientListLock to avoid TOCTOU race */
            SpinlockAcquire(&sDHCPClientListLock);

            if (_GetClientForDevice(pDevice) != NULL)
            {
              SpinlockRelease(&sDHCPClientListLock);
              KernelSemaphoreDestroy(&pClient->boundSemaphore);
              UDPClose(pClient->udpHandle);
              KFree(pClient);
              return -EALREADY;
            }

            pDevice->ipv4Address      = IPV4_ADDR_ANY;
            pDevice->ipv4Netmask      = IPV4_ADDR_ANY;
            pDevice->ipv4Gateway      = IPV4_ADDR_ANY;
            pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
            pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;

            pClient->pNext = spDHCPClientList;
            spDHCPClientList = pClient;
            SpinlockRelease(&sDHCPClientListLock);

            retCode = KernelSemaphorePost(&sDhcpWorkerSem);
            DHCP_ASSERT(retCode == NO_ERROR,
                        "Failed to post to DHCP worker semaphore",
                        retCode);

            KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Started DHCP client for device: pDevice=%s",
                         pDevice->pName);

            retVal = 0;
          }
          else
          {
            KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Failed to initialize semaphore for DHCP client: "
                         "pDevice=%s",
                         pDevice->pName);
            UDPClose(pClient->udpHandle);
            KFree(pClient);
            retVal = -ENOMEM;
          }
        }
        else
        {
          KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                       MODULE_NAME,
                       "Failed to bind UDP endpoint for DHCP client: "
                       "pDevice=%s",
                       pDevice->pName);
          UDPClose(pClient->udpHandle);
          KFree(pClient);
          retVal = (error == -EADDRINUSE) ? -EALREADY : (int32_t)error;
        }
      }
      else
      {
        KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to create UDP endpoint for DHCP client: "
                     "pDevice=%s",
                     pDevice->pName);
        KFree(pClient);
        retVal = -ENOMEM;
      }
    }
    else
    {
      KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "DHCP client already exists for device: pDevice=%s",
                   pDevice->pName);
      retVal = -EALREADY;
    }
  }
  else
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for DHCPStart: pDevice=%p",
                 pDevice);
    retVal = -EINVAL;
  }

  return retVal;
}

int32_t DHCPRelease(S_NetworkDevice* pDevice)
{
  int32_t           retVal;
  S_DHCPClient*     pClient;
  S_DHCPClient*     pPrevClient;
  bool              sendRelease;
  uint32_t          serverIp;
  T_UDPHandle       udpHandle;
  E_DHCPClientState state;
  int32_t           closeRet;
  E_Return          error;

  if (pDevice != NULL)
  {
    /* Unlinkclient from the list */
    SpinlockAcquire(&sDHCPClientListLock);
    pClient = _GetClientForDevice(pDevice);
    if (pClient != NULL)
    {
      if (spDHCPClientList == pClient)
      {
        spDHCPClientList = pClient->pNext;
      }
      else
      {
        pPrevClient = spDHCPClientList;
        while (pPrevClient != NULL && pPrevClient->pNext != pClient)
        {
          pPrevClient = pPrevClient->pNext;
        }
        if (pPrevClient != NULL)
        {
          pPrevClient->pNext = pClient->pNext;
        }
      }
      pClient->pNext = NULL;
      SpinlockRelease(&sDHCPClientListLock);

      SpinlockAcquire(&pClient->lock);
      pClient->stopped = true;
      state       = pClient->state;
      serverIp    = pClient->serverIp;
      sendRelease = (state == DHCP_CLIENT_STATE_BOUND    ||
                     state == DHCP_CLIENT_STATE_RENEWING ||
                     state == DHCP_CLIENT_STATE_REBINDING) &&
                    serverIp != IPV4_ADDR_ANY;
      SpinlockRelease(&pClient->lock);

      /* Check if we should send a release message */
      if (sendRelease == true)
      {
        retVal = _DHCPBuildAndSend(pClient, DHCP_MSG_RELEASE, serverIp);
        KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                    MODULE_NAME,
                    "Sent DHCPRELEASE for device: pDevice=%s, "
                    "releaseResult=%d",
                    pDevice->pName,
                    retVal);
      }

      /* Close UDP handle immediately so port 68 is freed before return */
      SpinlockAcquire(&pClient->lock);
      udpHandle = pClient->udpHandle;
      pClient->udpHandle = UDP_INVALID_HANDLE;

      /* Clear the DHCP client data */
      pClient->pDevice->ipv4Address      = IPV4_ADDR_ANY;
      pClient->pDevice->ipv4Netmask      = IPV4_ADDR_ANY;
      pClient->pDevice->ipv4Gateway      = IPV4_ADDR_ANY;
      pClient->pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
      pClient->pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;

      SpinlockRelease(&pClient->lock);

      /* Wake any thread waiting in DHCPAcquireAddress before releasing */
      error = KernelSemaphorePostAll(&pClient->boundSemaphore);
      DHCP_ASSERT(error == NO_ERROR,
                  "Failed to post all to DHCP bound semaphore",
                  error);

      if (udpHandle != UDP_INVALID_HANDLE)
      {
        closeRet = UDPClose(udpHandle);
        DHCP_ASSERT(closeRet == 0,
                    "Failed to close UDP endpoint for DHCP client",
                    closeRet);
      }

      /* Release the client */
      _ReleaseClient(pClient);

      retVal = 0;
    }
    else
    {
      SpinlockRelease(&sDHCPClientListLock);

      KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                   MODULE_NAME,
                   "DHCP client not found for device: pDevice=%s",
                   pDevice->pName);
      retVal = -ENOENT;
    }
  }
  else
  {
    KERNEL_DEBUG(DHCP_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Invalid parameter for DHCPRelease: pDevice=%p",
                 pDevice);
    retVal = -EINVAL;
  }

  return retVal;
}
/************************************ EOF *************************************/