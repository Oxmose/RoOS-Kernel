/*******************************************************************************
 * @file DNS.h
 *
 * @see DNS.c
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

#ifndef __NET_DNS_H_
#define __NET_DNS_H_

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
 * @brief Initialize the DNS protocol manager.
 *
 * @details This function initializes the DNS protocol manager. It sets up any
 * necessary data structures and prepares the DNS protocol for operation. This
 * function should be called during the kernel initialization process.
 */
void DNSInit(void);

/**
 * @brief Resolve a hostname to an IP address using DNS.
 *
 * @details This function resolves a given hostname to its corresponding IP
 * address using the DNS protocol. It performs a DNS query and waits for the
 * response. If the resolution is successful, the resolved IP address is stored
 * in the provided output parameter.
 *
 * @param[in] kpHostname The hostname to resolve (e.g., "example.com").
 * @param[out] pResolvedIP Pointer to a variable where the resolved IP address
 * will be stored in network byte order.
 *
 * @return 0 on success, or a negative error code on failure.
 */
int32_t DNSResolve(const char* kpHostname, uint32_t* pResolvedIP);

/**
 * @brief Resolve a hostname to an IPv6 address using DNS.
 *
 * @details This function resolves a given hostname to its corresponding IPv6
 * address using the DNS protocol. It performs a DNS query and waits for the
 * response. If the resolution is successful, the resolved IPv6 address is stored
 * in the provided output parameter.
 *
 * @param[in] kpHostname The hostname to resolve (e.g., "example.com").
 * @param[out] pResolvedIP Pointer to a variable where the resolved IPv6 address
 * will be stored in network byte order (16 bytes).
 *
 * @return 0 on success, or a negative error code on failure.
 */
int32_t DNSResolveIPv6(const char* kpHostname, uint8_t* pResolvedIP);

/**
 * @brief Flush the DNS cache.
 *
 * @details This function flushes the DNS cache, removing all cached entries.
 * It can be used to clear outdated or invalid DNS records and force the system
 * to perform fresh DNS lookups for subsequent requests.
 */
void DNSFlushCache(void);

#endif /* #ifndef __NET_DNS_H_ */

/************************************ EOF *************************************/