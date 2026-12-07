/*******************************************************************************
 * @file ARP.h
 *
 * @see ARP.c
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

#ifndef __NET_ARP_H_
#define __NET_ARP_H_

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
/* None */

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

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
 * @brief Initialize the ARP protocol manager.
 *
 * @details This function initializes the ARP protocol manager. It sets up any
 * necessary data structures and prepares the ARP protocol for operation. This
 * function should be called during the kernel initialization process.
 */
void ARPInit(void);

/**
 * @brief Receive an ARP frame.
 *
 * @details This function processes a received ARP frame. It extracts the
 * relevant information from the frame and process the ARP request or reply
 * accordingly.
 *
 * @param[in, out] pBuffer The network buffer containing the received ARP frame.
 */
void ARPReceiveFrame(S_NetBuffer* pBuffer);

/**
 * @brief Resolve an IPv4 address to a MAC address and transmit the frame.
 *
 * @details This function resolves an IPv4 address to a MAC address using the
 * ARP protocol. If the MAC address is found in the ARP cache, it transmits the
 * frame immediately. If not, it sends an ARP request and waits for a reply
 * before transmitting the frame.
 *
 * @param[in, out] pBuffer The network buffer containing the data to be
 * transmitted.
 * @param[in] kIPv4Address The IPv4 address to resolve to a MAC address.
 * @param[in] kIsLastOfBurst Indicates if this is the last frame of a burst.
 * @param[in] kIsBlocking Indicates if the function should block until the
 * resolution is complete.
 *
 * @return The function returns a non-negative value on success or a negative
 * value on error.
 */
ssize_t ARPResolveTransmitFrame(S_NetBuffer*   pBuffer,
                                const uint32_t kIPv4Address,
                                const bool     kIsLastOfBurst,
                                const bool     kIsBlocking);

/**
 * @brief Probe an IPv4 address on the network.
 *
 * @details This function sends an ARP probe to check if the specified IPv4
 * address is already in use on the network. It helps to detect IP address
 * conflicts before assigning the address to a device.
 *
 * @param[in] pDevice The network device to use for sending the ARP probe.
 * @param[in] kIPv4Address The IPv4 address to probe on the network.
 */
void ARPProbe(S_NetworkDevice* pDevice, const uint32_t kIPv4Address);

/**
 * @brief Announce the device's IPv4 address on the network.
 *
 * @details This function sends an ARP announcement to inform other devices on
 * the network of the device's IPv4 address. This is typically used to update
 * the ARP caches of other devices and to prevent IP address conflicts.
 *
 * @param[in] pDevice The network device for which to announce the IPv4 address.
 * @param[in] kIPv4Address The IPv4 address to announce.
 */
void ARPAnnounce(S_NetworkDevice* pDevice, const uint32_t kIPv4Address);

/**
 * @brief Resolve the destination Ethernet MAC address for an IPv4 next-hop.
 *
 * @param[in] kpDevice Network device to resolve on.
 * @param[in] kIPv4Address Next-hop IPv4 address (network byte order).
 * @param[out] outMacAddress Buffer receiving the 6-byte Ethernet MAC address.
 *
 * @return true if the MAC address is immediately available (broadcast or
 * REACHABLE/STALE/PROBE cache hit), false if ARP resolution is pending.
 */
bool ARPResolveAddress(const S_NetworkDevice* kpDevice,
                       const uint32_t         kIPv4Address,
                       uint8_t                outMacAddress[ETH_ADDR_LEN]);

#endif /* #ifndef __NET_ARP_H_ */

/************************************ EOF *************************************/