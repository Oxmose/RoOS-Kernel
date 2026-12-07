/*******************************************************************************
 * @file Ethernet.h
 *
 * @see Ethernet.c
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 19/11/2026
 *
 * @version 1.0
 *
 * @brief Ethernet protocol manager.
 *
 * @details Ethernet protocol manager. The functions of this module allows to
 * abtract the use of the Ethernet protocol and its management. The Ethernet
 * protocol provides a simple interface to manage the Ethernet protocol.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

#ifndef __NET_ETHERNET_H_
#define __NET_ETHERNET_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <stddef.h>
#include <NetBuffer.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief EtherType: IPv4 */
#define ETH_TYPE_IPV4 0x0800U
/** @brief EtherType: ARP */
#define ETH_TYPE_ARP 0x0806U
/** @brief EtherType: IEEE 802.1Q VLAN Tag */
#define ETH_TYPE_VLAN 0x8100U
/** @brief EtherType: IPv6 */
#define ETH_TYPE_IPV6 0x86DDU

/** @brief Length of a MAC address in bytes. */
#define ETH_ADDR_LEN 6

/** @brief Ethernet II header length in bytes. */
#define ETH_HEADER_LEN 14U

/** @brief Standard Ethernet Layer-3 MTU in bytes. */
#define ETH_MTU 1514U
/** @brief Minimum Ethernet frame payload size on wire (excluding 4B FCS). */
#define ETH_MIN_FRAME_LEN 60U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Ethernet II header structure. */
typedef struct
{
  uint8_t dstMAC[ETH_ADDR_LEN];
  uint8_t srcMAC[ETH_ADDR_LEN];
  uint16_t protocol;
} __attribute__((packed)) S_EthernetHeader;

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
 * @brief Receive an Ethernet frame.
 *
 * @details This function processes a received Ethernet frame. It extracts the
 * relevant information from the frame and prepares it for further processing
 * by higher-level protocols.
 *
 * @param[in, out] pBuffer The network buffer containing the received Ethernet
 * frame.
 */
void EthernetReceiveFrame(S_NetBuffer* pBuffer);

/**
 * @brief Transmit an Ethernet frame.
 *
 * @details This function prepares and transmits an Ethernet frame. It sets the
 * destination MAC address, protocol type, and other relevant information before
 * sending the frame over the network.
 *
 * @param[in, out] pBuffer The network buffer containing the data to be
 * transmitted.
 * @param[in] kpDstMAC The destination MAC address for the Ethernet frame.
 * @param[in] kProtocol The protocol type for the Ethernet frame (e.g., IPv4,
 * IPv6).
 * @param[in] kIsLastOfBurst A flag indicating whether this is the last frame
 * in a burst of transmissions.
 * @param[in] kIsBlocking A flag indicating whether the transmission should be
 * blocking or non-blocking.
 *
 * @return The number of bytes transmitted, or a negative value if an error
 * occurred.
 */
ssize_t EthernetTransmitFrame(S_NetBuffer*   pBuffer,
                              const uint8_t* kpDstMAC,
                              const uint16_t kProtocol,
                              const bool     kIsLastOfBurst,
                              const bool     kIsBlocking);

/**
 * @brief Check if a MAC address is a multicast address.
 *
 * @details Check if a MAC address is a multicast address. A multicast address
 * is defined as an address with the least significant bit of the first byte
 * set to 1.
 *
 * @param[in] kpMAC Pointer to the MAC address to check.
 *
 * @return The function returns true if the MAC address is a multicast address,
 * false otherwise.
 */
static inline bool EthernetIsAddressMulticast(const uint8_t* kpMAC)
{
  return (kpMAC[0] & 0x01) != 0;
}

/**
 * @brief Unpack a MAC address from a 64-bit integer to a byte array.
 *
 * @details Unpack a MAC address from a 64-bit integer to a byte array. The
 * MAC address is stored in the least significant 48 bits of the integer.
 *
 * @param[in] kMAC The 64-bit integer containing the MAC address.
 * @param[out] pMAC Pointer to the byte array where the unpacked MAC address
 * will be stored. The array must have at least 6 bytes allocated.
 */
static inline void UnpackMACAddress(const uint64_t kMAC, uint8_t* pMAC)
{
  pMAC[0] = (uint8_t)(kMAC & 0xFF);
  pMAC[1] = (uint8_t)((kMAC >> 8) & 0xFF);
  pMAC[2] = (uint8_t)((kMAC >> 16) & 0xFF);
  pMAC[3] = (uint8_t)((kMAC >> 24) & 0xFF);
  pMAC[4] = (uint8_t)((kMAC >> 32) & 0xFF);
  pMAC[5] = (uint8_t)((kMAC >> 40) & 0xFF);
}

/**
 * @brief Check if a MAC address is a broadcast address.
 *
 * @details Check if a MAC address is a broadcast address. A broadcast address
 * is defined as an address with all bits set to 1.
 *
 * @param[in] kpMAC Pointer to the MAC address to check.
 *
 * @return The function returns true if the MAC address is a broadcast address,
 * false otherwise.
 */
static inline bool EthernetIsAddressBroadcast(const uint8_t* kpMAC)
{
  bool isBroadCast;

  isBroadCast = true;
  for (size_t i = 0; i < ETH_ADDR_LEN; ++i)
  {
    if (kpMAC[i] != 0xFF)
    {
      isBroadCast = false;
      break;
    }
  }
  return isBroadCast;
}

#endif /* #ifndef __NET_ETHERNET_H_ */

/************************************ EOF *************************************/