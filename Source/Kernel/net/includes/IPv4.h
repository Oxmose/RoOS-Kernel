/*******************************************************************************
 * @file IPv4.h
 *
 * @see IPv4.c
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

#ifndef __NET_IPV4_H_
#define __NET_IPV4_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <stddef.h>
#include <Ethernet.h>
#include <NetBuffer.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief IPv4 Limited Broadcast Address (255.255.255.255). */
#define IPV4_ADDR_BROADCAST 0xFFFFFFFFU
/** @brief IPv4 Unspecified Address (0.0.0.0). */
#define IPV4_ADDR_ANY 0x00000000U
/** @brief IPv4 Loopback Address Network (127.0.0.127). */
#define IPV4_ADDR_LOOPBACK_NET 0x0000007FU
/** @brief IPv4 Loopback Address Mask (255.0.0.255). */
#define IPV4_ADDR_LOOPBACK_MASK 0x000000FFU

/** @brief IPv4 Protocol Number: ICMP (RFC 792). */
#define IPV4_PROTOCOL_ICMP 1U
/** @brief IPv4 Protocol Number: TCP (RFC 9293). */
#define IPV4_PROTOCOL_TCP 6U
/** @brief IPv4 Protocol Number: UDP (RFC 768). */
#define IPV4_PROTOCOL_UDP 17U

/** @brief Standard IPv4 header size without options (20 bytes). */
#define IPV4_HEADER_MIN_LEN 20U
/** @brief Maximum IPv4 header size with options (60 bytes). */
#define IPV4_HEADER_MAX_LEN 60U

/** @brief Offset of the checksum field in the IPv4 header (10 bytes). */
#define IPV4_HEADER_CHECKSUM_OFFSET 10U
/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief IPv4 header structure. */
typedef struct
{
  /** @brief Version and IHL (Internet Header Length) */
  uint8_t versionIHL;
  /** @brief Type of Service */
  uint8_t typeOfService;
  /** @brief Total Length */
  uint16_t totalLength;
  /** @brief Identification */
  uint16_t identification;
  /** @brief Flags and Fragment Offset */
  uint16_t flagsFragmentOffset;
  /** @brief Time to Live */
  uint8_t timeToLive;
  /** @brief Protocol */
  uint8_t protocol;
  /** @brief Header Checksum */
  uint16_t headerChecksum;
  /** @brief Source IP Address */
  uint32_t srcIPAddress;
  /** @brief Destination IP Address */
  uint32_t dstIPAddress;
} __attribute__((packed)) S_IPV4Header;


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
 * @brief Initialize the IPv4 protocol manager.
 *
 * @details This function initializes the IPv4 protocol manager and prepares it
 * for use. It allocates necessary resources and sets up internal data
 * structures. This function should be called during the kernel initialization
 * process.
 */
void IPV4Init(void);

/**
 * @brief Receive an IPv4 frame.
 *
 * @details This function processes a received IPv4 frame. It extracts the
 * relevant information from the frame and processes the IPv4 packet
 * accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the received IPv4
 * frame.
 */
void IPV4ReceiveFrame(S_NetBuffer* pBuffer);

/**
 * @brief Resolve and transmit an IPv4 frame.
 *
 * @details This function resolves the destination IPv4 address and transmits
 * the IPv4 frame. It handles the necessary ARP resolution if required and
 * sends the frame to the appropriate network device.
 *
 * @param[in, out] pBuffer The network buffer containing the IPv4 frame to be
 * transmitted.
 * @param[in] kSrcIPv4Address The source IPv4 address to be used in the frame.
 * @param[in] kDstIPv4Address The destination IPv4 address to which the frame
 * should be sent.
 * @param[in] kProtocol The protocol number indicating the type of payload
 * contained in the IPv4 frame (e.g., TCP, UDP, ICMP).
 * @param[in] kIsLastOfBurst A flag indicating if this is the last frame in a
 * burst of frames to be transmitted.
 * @param[in] kIsBlocking A flag indicating if the transmission should be
 * blocking or non-blocking.
 *
 * @return The function returns a non-negative value on success or a negative
 * value on error.
 */
ssize_t IPV4TransmitFrame(S_NetBuffer*   pBuffer,
                          const uint32_t kSrcIPv4Address,
                          const uint32_t kDstIPv4Address,
                          const uint8_t  kProtocol,
                          const bool     kIsLastOfBurst,
                          const bool     kIsBlocking);

/**
 * @brief Transmit an IPv4 frame with a specified next hop MAC address.
 *
 * @details This function transmits an IPv4 frame to a specified destination
 * IPv4 address using the provided next hop MAC address. It constructs the
 * necessary IPv4 header and sends the frame through the associated network
 * device.
 *
 * @param[in, out] pBuffer The network buffer containing the IPv4 frame to be
 * transmitted.
 * @param[in] kSrcIPv4Address The source IPv4 address to be used in the frame.
 * @param[in] kDstIPv4Address The destination IPv4 address to which the frame
 * should be sent.
 * @param[in] kNextHopMAC The MAC address of the next hop for the transmission.
 * @param[in] kProtocol The protocol number indicating the type of payload
 * contained in the IPv4 frame (e.g., TCP, UDP, ICMP).
 * @param[in] kIsLastOfBurst A flag indicating if this is the last frame in a
 * burst of frames to be transmitted.
 * @param[in] kIsBlocking A flag indicating if the transmission should be
 * blocking or non-blocking.
 *
 * @return The function returns a non-negative value on success or a negative
 * value on error.
 */
ssize_t IPV4TransmitFrameWithMAC(S_NetBuffer*   pBuffer,
                                 const uint32_t kSrcIPv4Address,
                                 const uint32_t kDstIPv4Address,
                                 const uint8_t  kNextHopMAC[ETH_ADDR_LEN],
                                 const uint8_t  kProtocol,
                                 const bool     kIsLastOfBurst,
                                 const bool     kIsBlocking);


/** @brief Check if the given IPv4 address is a broadcast or multicast address.
 *
 * @details This function checks if the given IPv4 address is a broadcast or
 * multicast address based on the provided network device's configuration.
 *
 * @param[in] kpDevice Pointer to the network device structure.
 * @param[in] kIpv4 The IPv4 address to check.
 *
 * @return Returns true if the IPv4 address is a broadcast or multicast
 * address, false otherwise.
 */
bool IPV4IsBroadcastOrMulticast(const S_NetworkDevice* kpDevice,
                                const uint32_t         kIpv4);

/**
 * @brief Get the next hop IPv4 address for a given destination.
 *
 * @details This function determines the next hop IPv4 address for a given
 * destination IPv4 address and network device. It checks if the destination is
 * local or requires routing through a gateway.
 *
 * @param[in] pDevice The network device to use for determining the next hop.
 * @param[in] kDstIPv4Address The destination IPv4 address.
 * @param[out] pNextHopIPv4Address Pointer to store the next hop IPv4 address.
 *
 * @return true if a next hop was found, false otherwise.
 */
bool IPV4GetNextHop(const S_NetworkDevice* pDevice,
                    const uint32_t         kDstIPv4Address,
                    uint32_t*              pNextHopIPv4Address);

#endif /* #ifndef __NET_IPV4_H_ */

/************************************ EOF *************************************/