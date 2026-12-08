/*******************************************************************************
 * @file UDP.h
 *
 * @see UDP.c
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

#ifndef __NET_UDP_H_
#define __NET_UDP_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <ICMP.h>
#include <stdint.h>
#include <stddef.h>
#include <NetBuffer.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Maximum number of received UDP datagrams per endpoint. */
#define UDP_MAX_RX_DATAGRAMS 32U

/** @brief Maximum payload size for UDP datagrams. */
#define UDP_MAX_PAYLOAD_SIZE 65507U

/** @brief Invalid UDP handle constant. */
#define UDP_INVALID_HANDLE 0ULL

/** @brief Offset of the checksum field in the UDP header (6 bytes). */
#define UDP_HEADER_CHECKSUM_OFFSET 6U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Opaque generation-tagged handle to a UDP endpoint. */
typedef uintptr_t T_UDPHandle;


/** @brief UDP datagram structure. */
typedef struct S_UDPDatagram
{
  /** @brief Pointer to the network buffer containing the UDP datagram. */
  S_NetBuffer* pBuffer;
  /** @brief Sender IPv4 address (network byte order). */
  uint32_t srcIp;
  /** @brief Sender UDP port (host byte order). */
  uint16_t srcPort;
} S_UDPDatagram;

/** @brief UDP endpoint structure. */
typedef struct S_UDPEndpoint
{
  /** @brief Local IP address of the endpoint. */
  uint32_t localIPAddress;
  /** @brief Remote IP address of the endpoint. */
  uint32_t remoteIPAddress;
  /** @brief Local port number of the endpoint. */
  uint16_t localPort;
  /** @brief Remote port number of the endpoint. */
  uint16_t remotePort;
  /** @brief Pointer to the network device associated with the endpoint. */
  S_NetworkDevice* pDevice;

  /** @brief  Table of UDP datagrams received for this endpoint. */
  S_UDPDatagram rxDatagrams[UDP_MAX_RX_DATAGRAMS];
  /** @brief Count of received UDP datagrams for this endpoint. */
  uint32_t rxDatagramCount;
  /** @brief Index of the head of the received UDP datagrams. */
  uint32_t rxDatagramHeadIndex;
  /** @brief Index of the tail of the received UDP datagrams. */
  uint32_t rxDatagramTailIndex;
  /** @brief Total length of received UDP datagrams for this endpoint. */
  size_t rxDatagramTotalLength;
  /** @brief Semaphore for synchronizing access to the received datagrams. */
  S_KernelSemaphore rxSemaphore;

  /** @brief Spinlock for synchronizing access to the endpoint. */
  T_Spinlock lock;

  /** @brief Pending error code for the endpoint. */
  int32_t pendingError;
  /** @brief Path MTU for the endpoint. */
  uint16_t pathMTU;

  /** @brief Pointer to the next UDP endpoint in the list. */
  struct S_UDPEndpoint* pNext;
  /** @brief Pointer to the previous UDP endpoint in the list. */
  struct S_UDPEndpoint* pPrev;

  /** @brief Flag indicating if the endpoint is bound to a local port. */
  bool isBound;
  /** @brief Flag indicating if the endpoint is closing. */
  bool closing;

  /** @brief Monotonic generation counter to prevent stale handle aliasing. */
  uint32_t generation;
  /** @brief Reference count keeping the endpoint alive while in use. */
  uint32_t refCount;
} S_UDPEndpoint;

/** @brief Structure representing a batch of UDP packets to send. */
typedef struct
{
  /** @brief Pointer to the ndata to send. */
  const void* pBuffer;
  /** @brief Length of the data to send. */
  size_t toSend;
  /** @brief UDP endpoint handle. */
  ssize_t result;
  /** @brief Destination IPv4 address (network byte order). */
  uint32_t dstIp;
  /** @brief Destination UDP port (host byte order). */
  uint16_t dstPort;
} S_UDPBatchPacket;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/* None */

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
/**
 * @brief Initialize the UDP protocol manager.
 *
 * @details This function initializes the UDP protocol manager. It sets up any
 * necessary data structures and prepares the UDP protocol for operation. This
 * function should be called during the kernel initialization process.
 */
void UDPInit(void);

/**
 * @brief Receive an UDP datagram.
 *
 * @details This function processes a received UDP datagram. It extracts the
 * relevant information from the datagram and process the UDP request or reply
 * accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the received UDP
 * datagram.
 * @param[in] kSrcIPAddress The source IP address of the received UDP datagram.
 * @param[in] kDstIPAddress The destination IP address of the received UDP datagram.
 */
void UDPReceiveDatagram(S_NetBuffer*   pBuffer,
                        const uint32_t kSrcIPAddress,
                        const uint32_t kDstIPAddress);

/**
 * @brief Create a new UDP endpoint.
 *
 * @details This function creates a new UDP endpoint. It allocates memory for
 * the endpoint and initializes its fields. The endpoint can then be used to
 * send and receive UDP datagrams.
 *
 * @return A pointer to the newly created UDP endpoint, or NULL if the creation
 * failed (e.g., due to memory allocation failure).
 */
T_UDPHandle UDPCreate(void);

/**
 * @brief Bind a UDP endpoint to a local IP address and port.
 *
 * @details This function binds the specified UDP endpoint to the given local
 * IP address and port. It updates the endpoint's fields and registers it with
 * the UDP protocol manager.
 *
 * @param[in, out] kHandle The UDP endpoint to bind.
 * @param[in] pDevice The network device associated with the endpoint.
 * @param[in] kLocalIPAddress The local IP address to bind the endpoint to.
 * @param[in] kLocalPort The local port number to bind the endpoint to.
 *
 * @return 0 on success, or a negative error code on failure (e.g., if the
 * port is already in use).
 */
int32_t UDPBind(const T_UDPHandle kHandle,
                S_NetworkDevice*  pDevice,
                const uint32_t    kLocalIPAddress,
                const uint16_t    kLocalPort);

/**
 * @brief Connect a UDP endpoint to a remote IP address and port.
 *
 * @details This function connects the specified UDP endpoint to the given
 * remote IP address and port. It updates the endpoint's fields to reflect the
 * connection.
 *
 * @param[in, out] kHandle The UDP endpoint to connect.
 * @param[in] kRemoteIPAddress The remote IP address to connect the endpoint to.
 * @param[in] kRemotePort The remote port number to connect the endpoint to.
 *
 * @return 0 on success, or a negative error code on failure (e.g., if the
 * endpoint is not bound).
 */
int32_t UDPConnect(const T_UDPHandle kHandle,
                   const uint32_t    kRemoteIPAddress,
                   const uint16_t    kRemotePort);

/**
 * @brief Send data to a remote UDP endpoint.
 *
 * @details This function sends the specified data to the given remote UDP
 * endpoint. It constructs a UDP datagram and transmits it over the network.
 *
 * @param[in] kHandle The UDP endpoint to send data from.
 * @param[in] pDevice The network device to use for sending the data.
 * @param[in] kpData Pointer to the data to send.
 * @param[in] kDataLength Length of the data to send (in bytes).
 * @param[in] kRemoteIPAddress The remote IP address to send the data to.
 * @param[in] kRemotePort The remote port number to send the data to.
 * @param[in] kIsBlocking Flag indicating whether the send operation should
 * block.
 *
 * @return The number of bytes sent on success, or a negative error code on
 * failure (e.g., if the endpoint is not connected).
 */
ssize_t UDPSendTo(const T_UDPHandle kHandle,
                  S_NetworkDevice*  pDevice,
                  const uint8_t*    kpData,
                  const size_t      kDataLength,
                  const uint32_t    kRemoteIPAddress,
                  const uint16_t    kRemotePort,
                  const bool        kIsBlocking);

/**
 * @brief Send a batch of UDP packets to remote endpoints.
 *
 * @details This function sends a batch of UDP packets to their respective
 * remote endpoints. It constructs UDP datagrams for each packet and transmits
 * them over the network.
 *
 * @param[in] kHandle The UDP endpoint to send data from.
 * @param[in] pDevice The network device to use for sending the data.
 * @param[in, out] kpPackets Pointer to an array of UDP batch packets to send.
 * @param[in] kPacketCount The number of packets in the batch.
 * @param[in] kIsBlocking Flag indicating whether the send operation should
 * block.
 *
 * @return The number of bytes sent on success, or a negative error code on
 * failure (e.g., if the endpoint is not connected).
 */
ssize_t UDPSendBatchTo(const T_UDPHandle kHandle,
                       S_NetworkDevice*  pDevice,
                       S_UDPBatchPacket* kpPackets,
                       const size_t      kPacketCount,
                       const bool        kIsBlocking);

/**
 * @brief Receive data from a remote UDP endpoint.
 *
 * @details This function receives data from the specified UDP endpoint. It
 * retrieves a UDP datagram from the endpoint's receive queue and copies the
 * data into the provided buffer.
 *
 * @param[in] kHandle The UDP endpoint to receive data from.
 * @param[out] pBuffer Pointer to the buffer to store the received data.
 * @param[in] kBufferLength Length of the buffer (in bytes).
 * @param[out] pSrcIPAddress Pointer to store the source IP address of the
 * received datagram.
 * @param[out] pSrcPort Pointer to store the source port number of the
 * received datagram.
 * @param[in] kIsBlocking Flag indicating whether the receive operation should
 * block.
 * @param[in] kTimeoutMs The timeout in milliseconds to wait for a datagram if
 * kIsBlocking is true.
 *
 * @return The number of bytes received on success, or a negative error code on
 * failure (e.g., if there are no datagrams available).
 */
ssize_t UDPReceiveFrom(const T_UDPHandle kHandle,
                       uint8_t*          pBuffer,
                       const size_t      kBufferLength,
                       uint32_t*         pSrcIPAddress,
                       uint16_t*         pSrcPort,
                       const bool        kIsBlocking,
                       const uint64_t    kTimeoutMs);

/**
 * @brief Close a UDP endpoint.
 *
 * @details This function closes the specified UDP endpoint. It releases any
 * resources associated with the endpoint and removes it from the UDP protocol
 * manager.
 *
 * @param[in, out] kHandle The UDP endpoint to close.
 *
 * @return 0 on success, or a negative error code on failure (e.g., if the
 * endpoint is already closed).
 */
int32_t UDPClose(const T_UDPHandle kHandle);

/**
 * @brief Handle an ICMP error related to a UDP endpoint.
 *
 * @details This function processes an ICMP error message that is related to a
 * specific UDP endpoint. It updates the endpoint's state and notifies any
 * waiting threads of the error.
 *
 * @param[in] kpErrorInfo Pointer to the ICMP error information structure.
 */
void UDPHandleICMPError(const S_ICMPErrorInfo* kpErrorInfo);

#endif /* #ifndef __NET_UDP_H_ */

/************************************ EOF *************************************/