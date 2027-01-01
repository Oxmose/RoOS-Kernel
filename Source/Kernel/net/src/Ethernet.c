/*******************************************************************************
 * @file Ethernet.c
 *
 * @see Ethernet.h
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
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <ARP.h>
#include <IPv4.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <NetBuffer.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <Ethernet.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name. */
#define MODULE_NAME "ETHERNET"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the ethernet driver to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the ethernet driver to ensure correctness of
 * execution. Due to the critical nature of the ethernet driver, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define ETHERNET_ASSERT(COND, MSG, ERROR) {              \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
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
void EthernetReceiveFrame(S_NetBuffer* pBuffer)
{
  S_EthernetHeader* pHeader;
  uint8_t           unpackedMAC[ETH_ADDR_LEN];
  bool              accept;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    pHeader = (S_EthernetHeader*)NetBufferPull(pBuffer, ETH_HEADER_LEN);
    if (pHeader != NULL)
    {
      accept = EthernetIsAddressMulticast(pHeader->dstMAC);
      accept = accept || EthernetIsAddressBroadcast(pHeader->dstMAC);

      /* Check the destination MAC address */
      if (accept == false)
      {
        UnpackMACAddress(pBuffer->pDevice->macAddress, unpackedMAC);
        if (memcmp(unpackedMAC, pHeader->dstMAC, ETH_ADDR_LEN) == 0)
        {
          accept = true;
        }
        else
        {
          accept = false;
        }
      }

      KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Received Ethernet frame: "
                   "srcMAC=%02X:%02X:%02X:%02X:%02X:%02X, "
                   "dstMAC=%02X:%02X:%02X:%02X:%02X:%02X, protocol=0x%04X",
                   pHeader->srcMAC[0], pHeader->srcMAC[1], pHeader->srcMAC[2],
                   pHeader->srcMAC[3], pHeader->srcMAC[4], pHeader->srcMAC[5],
                   pHeader->dstMAC[0], pHeader->dstMAC[1], pHeader->dstMAC[2],
                   pHeader->dstMAC[3], pHeader->dstMAC[4], pHeader->dstMAC[5],
                   NTOHS(pHeader->protocol));
      if (accept == true)
      {
        /* Process the frame based on the protocol type */
        pBuffer->protocol = NTOHS(pHeader->protocol);
        switch (pBuffer->protocol)
        {
          case ETH_TYPE_IPV4:
            KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received IPv4 packet");
            /* Handle IPv4 packet */
            IPV4ReceiveFrame(pBuffer);
            break;
          case ETH_TYPE_ARP:
            KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received ARP packet");
            /* Handle ARP packet */
            ARPReceiveFrame(pBuffer);
            break;
          case ETH_TYPE_VLAN:
            KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received VLAN packet");
            /* Handle VLAN packet */
            //VLANReceiveFrame(pBuffer);
            NetBufferFree(pBuffer);
            break;
          case ETH_TYPE_IPV6:
            KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received IPv6 packet");
            /* Handle IPv6 packet */
            //IPV6ReceiveFrame(pBuffer);
            NetBufferFree(pBuffer);
            break;
          default:
            KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                         MODULE_NAME,
                         "Received unknown packet");
            /* Unknown protocol, drop the packet */
            NetBufferFree(pBuffer);
            break;
        }
      }
      else
      {
        NetBufferFree(pBuffer);
        KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Dropping Ethernet frame: destination MAC address does not"
                     " match");
      }
    }
    else
    {
      NetBufferFree(pBuffer);
      KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Dropping Ethernet frame: incomplete header");
    }
  }
  else
  {
    if (pBuffer != NULL)
    {
      NetBufferFree(pBuffer);
    }

    KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping Ethernet frame: null buffer or device");
  }
}

ssize_t EthernetTransmitFrame(S_NetBuffer*   pBuffer,
                              const uint8_t* kpDstEthernetMAC,
                              const uint16_t kProtocol,
                              const bool     kIsLastOfBurst,
                              const bool     kIsBlocking)
{
  ssize_t           retVal;
  size_t            originalLength;
  S_EthernetHeader* pHeader;
  uint8_t           unpackedMAC[ETH_ADDR_LEN];

  if (pBuffer != NULL &&
      pBuffer->pDevice != NULL &&
      kpDstEthernetMAC != NULL)
  {
    originalLength = pBuffer->length;
    pHeader = (S_EthernetHeader*)NetBufferPush(pBuffer, ETH_HEADER_LEN);
    if (pHeader != NULL)
    {

      /* Update the header positions for offload */
      if (pBuffer->checksumFlags != NET_BUFFER_CHECKSUM_NONE)
      {
        pBuffer->ipHeaderOffset += ETH_HEADER_LEN;
        pBuffer->l4HeaderOffset += ETH_HEADER_LEN;
      }

      /* Setup the MAC addresses */
      UnpackMACAddress(pBuffer->pDevice->macAddress, unpackedMAC);
      memcpy(pHeader->srcMAC, unpackedMAC, ETH_ADDR_LEN);
      memcpy(pHeader->dstMAC, kpDstEthernetMAC, ETH_ADDR_LEN);

      /* Setup the protocol */
      pHeader->protocol = HTONS(kProtocol);

      /* Pad the frame to the minimum size */
      if (pBuffer->length < ETH_MIN_FRAME_LEN)
      {
        if ((size_t)((pBuffer->pData - pBuffer->pHead) + ETH_MIN_FRAME_LEN) >
            pBuffer->capacity)
        {
          if (pBuffer->checksumFlags != NET_BUFFER_CHECKSUM_NONE)
          {
            pBuffer->ipHeaderOffset -= ETH_HEADER_LEN;
            pBuffer->l4HeaderOffset -= ETH_HEADER_LEN;
          }
          NetBufferPull(pBuffer, ETH_HEADER_LEN);
          pBuffer->length = originalLength;
          return -ENOBUFS;
        }
        memset(pBuffer->pData + pBuffer->length,
               0,
               ETH_MIN_FRAME_LEN - pBuffer->length);
        pBuffer->length = ETH_MIN_FRAME_LEN;
      }

      /* Send the frame */
      retVal = NetManagerTransmitPacket(pBuffer, kIsLastOfBurst, kIsBlocking);
      if (retVal < 0)
      {
        /* Set back the buffer to its original position */
        if (pBuffer->checksumFlags != NET_BUFFER_CHECKSUM_NONE)
        {
          pBuffer->ipHeaderOffset -= ETH_HEADER_LEN;
          pBuffer->l4HeaderOffset -= ETH_HEADER_LEN;
        }
        NetBufferPull(pBuffer, ETH_HEADER_LEN);
        pBuffer->length = originalLength;
        KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Failed to transmit Ethernet frame: error=%d",
                     retVal);
      }
      else
      {
        KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Transmitted Ethernet frame: protocol=0x%04X",
                     kProtocol);
      }
    }
    else
    {
      KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to push Ethernet header");
      retVal = -ENOMEM;
    }
  }
  else
  {
    KERNEL_DEBUG(ETHERNET_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to transmit Ethernet frame: null buffer");
    retVal = -EINVAL;
  }

  return retVal;
}


/************************************ EOF *************************************/