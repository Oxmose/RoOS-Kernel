/*******************************************************************************
 * @file ICMP.h
 *
 * @see ICMP.c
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

#ifndef __NET_ICMP_H_
#define __NET_ICMP_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <stddef.h>
#include <NetBuffer.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief ICMP Type: Echo Reply. */
#define ICMP_TYPE_ECHO_REPLY 0U
/** @brief ICMP Type: Destination Unreachable. */
#define ICMP_TYPE_DEST_UNREACHABLE 3U
/** @brief ICMP Type: Redirect. */
#define ICMP_TYPE_REDIRECT 5U
/** @brief ICMP Type: Echo Request. */
#define ICMP_TYPE_ECHO_REQUEST 8U
/** @brief ICMP Type: Time Exceeded. */
#define ICMP_TYPE_TIME_EXCEEDED 11U
/** @brief ICMP Type: Parameter Problem. */
#define ICMP_TYPE_PARAMETER_PROBLEM 12U
/** @brief ICMP Type: Timestamp Request. */
#define ICMP_TYPE_TIMESTAMP_REQUEST 13U
/** @brief ICMP Type: Timestamp Reply. */
#define ICMP_TYPE_TIMESTAMP_REPLY 14U
/** @brief ICMP Type: Extended Echo Request. */
#define ICMP_TYPE_EXTENDED_ECHO_REQUEST 42U
/** @brief ICMP Type: Extended Echo Reply. */
#define ICMP_TYPE_EXTENDED_ECHO_REPLY 43U

/** @brief ICMP Destination Unreachable Code: Network Unreachable. */
#define ICMP_CODE_NET_UNREACHABLE 0U
/** @brief ICMP Destination Unreachable Code: Host Unreachable. */
#define ICMP_CODE_HOST_UNREACHABLE 1U
/** @brief ICMP Destination Unreachable Code: Protocol Unreachable. */
#define ICMP_CODE_PROTO_UNREACHABLE 2U
/** @brief ICMP Destination Unreachable Code: Port Unreachable. */
#define ICMP_CODE_PORT_UNREACHABLE 3U
/** @brief ICMP Destination Unreachable Code: Fragmentation Needed. */
#define ICMP_CODE_FRAG_NEEDED 4U
/** @brief ICMP Destination Unreachable Code: Source Route Failed. */
#define ICMP_CODE_SRC_ROUTE_FAILED 5U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Parsed ICMP error report passed to upper transport layers. */
typedef struct
{
  /** @brief ICMP error type. */
  uint8_t  icmpType;
  /** @brief ICMP error code. */
  uint8_t  icmpCode;
  /** @brief Next hop MTU for the error. */
  uint16_t nextHopMtu;
  /** @brief Original source IP address of the packet that caused the error. */
  uint32_t origSrcIP;
  /** @brief Original dest IP address of the packet that caused the error. */
  uint32_t origDstIP;
  /** @brief Original protocol of the packet that caused the error. */
  uint8_t  origProtocol;
  /** @brief Original source port of the packet that caused the error. */
  uint16_t origSrcPort;
  /** @brief Original destination port of the packet that caused the error. */
  uint16_t origDstPort;
} S_ICMPErrorInfo;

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
 * @brief Receive an ICMP message.
 *
 * @details This function processes a received ICMP message. It extracts the
 * relevant information from the message and processes it accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the received ICMP
 * message.
 * @param[in] kSrcIp The source IP address from which the ICMP message was
 * received.
 * @param[in] kDstIp The destination IP address to which the ICMP message was
 * sent.
 */
void ICMPReceiveFrame(S_NetBuffer*   pBuffer,
                      const uint32_t kSrcIp,
                      const uint32_t kDstIp);

/**
 * @brief Send an ICMP error message.
 *
 * @details Constructs and transmits an ICMP error message (Type 3, 11, or 12)
 * quoting the original IPv4 header and the first 8 bytes of its payload.
 *
 * @param[in] pBuffer The network buffer pointing to the start of the original
 * IPv4 header that triggered the error.
 * @param[in] kSrcIp The source IPv4 address for the ICMP error message (network
 * byte order).
 * @param[in] kDstIp The destination IPv4 address for the ICMP error message
 * (network byte order).
 * @param[in] kType The ICMP error message type.
 * @param[in] kCode The ICMP error message code.
 * @param[in] kRestWord The 32-bit ICMP rest-of-header word in network byte
 * order (e.g., 0, HTONL(nextHopMtu), or HTONL(pointer << 24)).
 *
 * @return The number of bytes transmitted, 0 if suppressed per RFC 1122, or a
 * negative error code on failure.
 */
ssize_t ICMPSendError(S_NetBuffer*   pBuffer,
                      const uint32_t kSrcIp,
                      const uint32_t kDstIp,
                      const uint8_t  kType,
                      const uint8_t  kCode,
                      const uint32_t kRestWord);

/**
 * @brief Send an ICMP Echo Request message.
 *
 * @details This function sends an ICMP Echo Request message. It constructs the
 * appropriate ICMP Echo Request message based on the provided parameters and
 * sends it to the specified destination.
 *
 * @param[in] pDevice The network device through which the ICMP Echo Request
 * will be sent.
 * @param[in] kSrcIp The source IP address from which the ICMP Echo Request
 * will be sent.
 * @param[in] kDstIp The destination IP address to which the ICMP Echo Request
 * will be sent.
 * @param[in] kIdentifier The identifier for the ICMP Echo Request message.
 * @param[in] kSequenceNumber The sequence number for the ICMP Echo Request
 * message.
 * @param[in] kpAdditionalData Pointer to additional data to include in the
 * ICMP Echo Request message (optional).
 * @param[in] kAdditionalDataLength Length of the additional data in bytes.
 *
 * @return The number of bytes transmitted, or a negative error code on
 * failure.
 */
ssize_t ICMPSendEchoRequest(S_NetworkDevice* pDevice,
                            const uint32_t   kSrcIp,
                            const uint32_t   kDstIp,
                            const uint16_t   kIdentifier,
                            const uint16_t   kSequenceNumber,
                            const uint8_t*   kpAdditionalData,
                            const size_t     kAdditionalDataLength);

/**
 * @brief Send an ICMP Timestamp Request message.
 *
 * @details This function sends an ICMP Timestamp Request message. It constructs
 * the appropriate ICMP Timestamp Request message based on the provided
 * parameters and sends it to the specified destination.
 *
 * @param[in] pDevice The network device through which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kSrcIp The source IP address from which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kDstIp The destination IP address to which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kIdentifier The identifier for the ICMP Timestamp Request
 * message.
 * @param[in] kSequenceNumber The sequence number for the ICMP Timestamp
 * Request message.
 * @param[out] pOriginateTimestamp Pointer to store the originate timestamp
 * value from the ICMP Timestamp Request message.
 *
 * @return The number of bytes transmitted, or a negative error code on
 * failure.
 */
ssize_t ICMPSendTimestampRequest(S_NetworkDevice* pDevice,
                                 const uint32_t   kSrcIp,
                                 const uint32_t   kDstIp,
                                 const uint16_t   kIdentifier,
                                 const uint16_t   kSequenceNumber,
                                 uint32_t*        pOriginateTimestamp);

/**
 * @brief Send an ICMP Echo Request and wait for a reply.
 *
 * @details This function sends an ICMP Echo Request message and waits for a
 * reply. It constructs the appropriate ICMP Echo Request message based on the
 * provided parameters, sends it to the specified destination, and waits for a
 * reply.
 *
 * @param[in] pDevice The network device through which the ICMP Echo Request
 * will be sent.
 * @param[in] kSrcIp The source IP address from which the ICMP Echo Request
 * will be sent.
 * @param[in] kDstIp The destination IP address to which the ICMP Echo Request
 * will be sent.
 * @param[in] kIdentifier The identifier for the ICMP Echo Request message.
 * @param[in] kSequenceNumber The sequence number for the ICMP Echo Request
 * message.
 * @param[in] kpAdditionalData Pointer to additional data to include in the
 * ICMP Echo Request message (optional).
 * @param[in] kAdditionalDataLength Length of the additional data in bytes.
 * @param[in] kTimeoutMs The timeout in milliseconds to wait for a reply.
 * @param[out] ppReplyBuffer Pointer to store the received reply buffer.
 *
 * @return The number of bytes received in the reply, or a negative error code
 * on failure or timeout.
 */
ssize_t ICMPPing(S_NetworkDevice* pDevice,
                 const uint32_t   kSrcIp,
                 const uint32_t   kDstIp,
                 const uint16_t   kIdentifier,
                 const uint16_t   kSequenceNumber,
                 const uint8_t*   kpAdditionalData,
                 const size_t     kAdditionalDataLength,
                 const uint64_t   kTimeoutMs,
                 S_NetBuffer**    ppReplyBuffer);

/**
 * @brief Send an ICMP Timestamp Request and wait for a reply.
 *
 * @details This function sends an ICMP Timestamp Request message and waits for
 * a reply. It constructs the appropriate ICMP Timestamp Request message based
 * on the provided parameters, sends it to the specified destination, and waits
 * for a reply.
 *
 * @param[in] pDevice The network device through which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kSrcIp The source IP address from which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kDstIp The destination IP address to which the ICMP Timestamp
 * Request will be sent.
 * @param[in] kIdentifier The identifier for the ICMP Timestamp Request
 * message.
 * @param[in] kSequenceNumber The sequence number for the ICMP Timestamp
 * Request message.
 * @param[in] kTimeoutMs The timeout in milliseconds to wait for a reply.
 * @param[out] pOriginateTimestamp Pointer to store the originate timestamp
 * value from the ICMP Timestamp Reply message.
 * @param[out] pReceiveTimestamp Pointer to store the receive timestamp value
 * from the ICMP Timestamp Reply message.
 * @param[out] pTransmitTimestamp Pointer to store the transmit timestamp value
 * from the ICMP Timestamp Reply message.
 *
 * @return The number of bytes received in the reply, or a negative error code
 * on failure or timeout.
 */
ssize_t ICMPRequestTimestamp(S_NetworkDevice* pDevice,
                             const uint32_t   kSrcIp,
                             const uint32_t   kDstIp,
                             const uint16_t   kIdentifier,
                             const uint16_t   kSequenceNumber,
                             const uint64_t   kTimeoutMs,
                             uint32_t*        pOriginateTimestamp,
                             uint32_t*        pReceiveTimestamp,
                             uint32_t*        pTransmitTimestamp);
#endif /* #ifndef __NET_ICMP_H_ */

/************************************ EOF *************************************/