/*******************************************************************************
 * @file DHCP.h
 *
 * @see DHCP.c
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

#ifndef __NET_DHCP_H_
#define __NET_DHCP_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <NetManager.h>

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
 * @brief Initialize the DHCP protocol manager.
 *
 * @details This function initializes the DHCP protocol manager. It sets up any
 * necessary data structures and prepares the DHCP protocol for operation. This
 * function should be called during the kernel initialization process.
 */
void DHCPInit(void);

/**
 * @brief Acquire an IPv4 address using the DHCP protocol.
 *
 * @details This function attempts to acquire an IPv4 address for the specified
 * network device using the DHCP protocol. It sends a DHCPDISCOVER message and
 * waits for a DHCPOFFER response. If a valid offer is received, it sends a
 * DHCPREQUEST message to request the offered IP address. The function will
 * block until an IP address is acquired or the specified timeout is reached.
 *
 * @param[in, out] pDevice The network device for which to acquire an IP address.
 * @param[in] kTimeoutMs The maximum time to wait for an IP address in
 * milliseconds. A value of 0 indicates no timeout (wait indefinitely).
 *
 * @return The function returns 0 on success (IP address acquired) or a negative
 * value on error (e.g., timeout, network error).
 */
int32_t DHCPAcquireAddress(S_NetworkDevice* pDevice, const uint32_t kTimeoutMs);

/**
 * @brief Start the DHCP process for the specified network device.
 *
 * @details This function starts the DHCP process for the specified network
 * device.
 * It initializes the necessary data structures and begins the DHCP handshake.
 *
 * @param[in, out] pDevice The network device for which to start the DHCP
 * process.
 *
 * @return The function returns 0 on success or a negative value on error.
 */
int32_t DHCPStart(S_NetworkDevice* pDevice);

/**
 * @brief Release the IP address associated with the specified network device.
 *
 * @details This function releases the IP address associated with the specified
 * network device. It sends a DHCPRELEASE message to inform the DHCP server
 * that the IP address is no longer in use.
 *
 * @param[in, out] pDevice The network device for which to release the IP
 * address.
 *
 * @return The function returns 0 on success or a negative value on error.
 */
int32_t DHCPRelease(S_NetworkDevice* pDevice);

#endif /* #ifndef __NET_DHCP_H_ */

/************************************ EOF *************************************/