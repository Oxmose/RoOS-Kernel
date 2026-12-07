/*******************************************************************************
 * @file NetBuffer.h
 *
 * @see NetBuffer.c
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 19/11/2026
 *
 * @version 1.0
 *
 * @brief Network buffer.
 *
 * @details Network buffer. The functions of this module allows
 * to abtract the use of the network buffers and their management. The network
 * buffer provides a simple interface to manage the network buffers.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

#ifndef __NET_NETBUFFER_H_
#define __NET_NETBUFFER_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <stddef.h>
#include <NetManager.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Network buffer checksum flags: no checksum. */
#define NET_BUFFER_CHECKSUM_NONE 0x00U
/** @brief Network buffer checksum flags: checksum required for IPv4. */
#define NET_BUFFER_CHECKSUM_TX_IPV4 0x01U
/** @brief Network buffer checksum flags: checksum required for TCP. */
#define NET_BUFFER_CHECKSUM_TX_TCP 0x02U
/** @brief Network buffer checksum flags: checksum required for UDP. */
#define NET_BUFFER_CHECKSUM_TX_UDP 0x04U
/** @brief Network buffer checksum flags: checksum valid for IPv4 RX. */
#define NET_BUFFER_CHECKSUM_RX_IPV4 0x08U
/** @brief Network buffer checksum flags: checksum valid for L4 RX. */
#define NET_BUFFER_CHECKSUM_RX_L4 0x10U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Network buffer structure. */
typedef struct S_NetBuffer
{
  /** @brief Start of underlying allocated buffer */
  uint8_t* pHead;
  /** @brief Pointer to the current protocol payload */
  uint8_t* pData;
  /** @brief Current valid payload length (bytes) */
  uint32_t length;
  /** @brief Total underlying buffer capacity (bytes) */
  uint32_t capacity;
  /** @brief The network device associated with the buffer. */
  S_NetworkDevice* pDevice;
  /** @brief The protocol associated with the buffer. */
  uint16_t protocol;
  /** @brief The IPv4 header length if the buffer contains an IPv4 packet. */
  uint32_t ipHeaderLength;
  /** @brief Optional backing fragment list if an RX descriptor buffer */
  S_NetworkFragmentList* pRxFragments;

  /** @brief The checksum flags. */
  uint8_t checksumFlags;
  /** @brief Byte offset from pData where IP header starts. */
  uint16_t ipHeaderOffset;
  /** @brief Byte offset from pData where L4 checksum calculation starts. */
  uint16_t l4HeaderOffset;

  /** @brief Pointer to the next buffer in the chain. */
  struct S_NetBuffer* pNext;
} S_NetBuffer;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Convert a 16-bit value from host byte order to network byte order.
 *
 * @details Convert a 16-bit value from host byte order to network byte order.
 * This macro takes a 16-bit value in host byte order and converts it to network
 * byte order (big-endian). It is used to ensure that data is transmitted in a
 * consistent byte order across different systems.
 *
 * @param[in] X The 16-bit value in host byte order to be converted.
 *
 * @return The 16-bit value in network byte order.
 */
#define HTONS(X) ((uint16_t)((((X) & 0x00FFU) << 8) | (((X) & 0xFF00U) >> 8)))

/**
 * @brief Convert a 16-bit value from network byte order to host byte order.
 *
 * @details Convert a 16-bit value from network byte order to host byte order.
 * This macro takes a 16-bit value in network byte order (big-endian) and
 * converts it to host byte order. It is used to ensure that data is interpreted
 * correctly on different systems with varying endianness.
 *
 * @param[in] X The 16-bit value in network byte order to be converted.
 *
 * @return The 16-bit value in host byte order.
 */
#define NTOHS(X) HTONS(X)

/**
 * @brief Convert a 32-bit value from host byte order to network byte order.
 *
 * @details Convert a 32-bit value from host byte order to network byte order.
 * This macro takes a 32-bit value in host byte order and converts it to network
 * byte order (big-endian). It is used to ensure that data is transmitted in a
 * consistent byte order across different systems.
 *
 * @param[in] X The 32-bit value in host byte order to be converted.
 *
 * @return The 32-bit value in network byte order.
 */
#define HTONL(X) ((uint32_t)((((X) & 0x000000FFUL) << 24) | \
                             (((X) & 0x0000FF00UL) << 8)  | \
                             (((X) & 0x00FF0000UL) >> 8)  | \
                             (((X) & 0xFF000000UL) >> 24)))

/**
 * @brief Convert a 32-bit value from network byte order to host byte order.
 *
 * @details Convert a 32-bit value from network byte order to host byte order.
 * This macro takes a 32-bit value in network byte order (big-endian) and
 * converts it to host byte order. It is used to ensure that data is interpreted
 * correctly on different systems with varying endianness.
 *
 * @param[in] X The 32-bit value in network byte order to be converted.
 *
 * @return The 32-bit value in host byte order.
 */
#define NTOHL(X) HTONL(X)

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
 * @brief Initialize the network buffer module.
 *
 * @details This function initializes the network buffer module and prepares it
 * for use. It sets up any necessary data structures and resources required for
 * managing network buffers. This function should be called during the kernel
 * initialization process.
 */
void NetBufferInit(void);

/**
 * @brief Allocate a transmit buffer for a network device.
 *
 * @details This function allocates a transmit buffer for the specified network
 * device. The allocated buffer can be used to prepare data for transmission
 * over the network.
 *
 * @param[in] pDevice The network device for which to allocate the transmit
 * buffer.
 * @param[in] kPayloadCapacity The desired capacity of the payload in bytes.
 *
 * @return A pointer to the allocated transmit buffer, or NULL if allocation
 * fails.
 */
S_NetBuffer* NetBufferAllocate(S_NetworkDevice* pDevice,
                                 const size_t     kPayloadCapacity);

/**
 * @brief Allocate a receive buffer for a network device.
 *
 * @details This function allocates a receive buffer for the specified network
 * device. The allocated buffer can be used to receive data from the network.
 *
 * @param[in] pDevice The network device for which to allocate the receive
 * buffer.
 * @param[in] pFragments The list of fragments to be included in the receive
 * buffer.
 *
 * @return A pointer to the allocated receive buffer, or NULL if allocation
 * fails.
 */
S_NetBuffer* NetBufferFromRX(S_NetworkDevice*       pDevice,
                             S_NetworkFragmentList* pFragments);

/**
 * @brief Free a network buffer.
 *
 * @details This function frees a previously allocated network buffer. It
 * releases the memory associated with the buffer and returns it to the system.
 *
 * @param[in] pBuf The network buffer to be freed.
 */
void NetBufferFree(S_NetBuffer* pBuf);

/**
 * @brief Push data into the network buffer.
 *
 * @details This function pushes data into the network buffer, adjusting the
 * buffer's head pointer and length accordingly. It is used to add data to the
 * beginning of the buffer.
 *
 * @param[in, out] pBuf The network buffer to which data will be pushed.
 * @param[in] kHeaderLen The length of the data to be pushed in bytes.
 *
 * @return A pointer to the new head of the buffer after pushing the data.
 */
void* NetBufferPush(S_NetBuffer* pBuf, const size_t kHeaderLen);

/**
 * @brief Pull data from the network buffer.
 *
 * @details This function pulls data from the network buffer, adjusting the
 * buffer's head pointer and length accordingly. It is used to remove data from
 * the beginning of the buffer.
 *
 * @param[in, out] pBuf The network buffer from which data will be pulled.
 * @param[in] kHeaderLen The length of the data to be pulled in bytes.
 *
 * @return A pointer to the new head of the buffer after pulling the data.
 */
void* NetBufferPull(S_NetBuffer* pBuf, const size_t kHeaderLen);

/**
 * @brief Calculate the checksum of data.
 *
 * @details This function calculates the checksum of the provided data. It is
 * used to verify the integrity of data during transmission or storage.
 *
 * @param[in] kpData The pointer to the data for which to calculate the
 * checksum.
 * @param[in] kLength The length of the data in bytes.
 *
 * @return The calculated checksum as a 16-bit value.
 */
uint16_t NetChecksum(const void* kpData, const size_t kLength);

/**
 * @brief Calculate the pseudo-header checksum for IPv4.
 *
 * @details This function calculates the pseudo-header checksum for IPv4
 * packets. It is used in conjunction with the actual payload checksum to
 * ensure data integrity during transmission.
 *
 * @param[in] kSrcIP The source IPv4 address in network byte order.
 * @param[in] kDstIP The destination IPv4 address in network byte order.
 * @param[in] kProtocol The protocol number (e.g., TCP, UDP).
 * @param[in] kPayloadLen The length of the payload in bytes.
 * @param[in] kpPayload A pointer to the payload data.
 *
 * @return The calculated pseudo-header checksum as a 16-bit value.
 */
uint16_t NetPseudoHeaderChecksum(const uint32_t kSrcIP,
                                 const uint32_t kDstIP,
                                 const uint8_t  kProtocol,
                                 const uint16_t kPayloadLen,
                                 const void*    kpPayload);

#endif /* #ifndef __NET_NETBUFFER_H_ */

/************************************ EOF *************************************/