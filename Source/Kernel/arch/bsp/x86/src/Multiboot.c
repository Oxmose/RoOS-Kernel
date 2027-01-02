/*******************************************************************************
 * @file Multiboot.c
 *
 * @see Multiboot.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 01/01/2027
 *
 * @version 1.0
 *
 * @brief Multiboot2 manager.
 *
 * @details Multiboot2 manager. This module is responsible for validating the
 * Multiboot2 specification and extracting the necessary information from the
 * multiboot2 header.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <stdint.h>
#include <stddef.h>
#include <Memory.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <Multiboot.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "MULTIBOOT"

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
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
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Kernel symbols mapping: Kernel multiboot data start. */
extern uint8_t _KERNEL_MB_DATA_BASE[];

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Kernel symbols mapping: Kernel multiboot data address. */
static uintptr_t sMultibootDataAddr = (uintptr_t)_KERNEL_MB_DATA_BASE;
/** @brief Kernel multiboot data size. */
static size_t sMultibootInfoSize;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
void MultibootInit(void)
{
  uint32_t tagType;
  uint32_t tagSize;
  uint8_t* pCursor;

  /* Get the multiboot data size */
  sMultibootInfoSize = *(uint32_t*)sMultibootDataAddr;
  KERNEL_DEBUG(MULTIBOOT_DEBUG_ENABLED,
               MODULE_NAME,
               "Multiboot data size: %u bytes.",
               sMultibootInfoSize);

  /* Parse the multiboot data */
  pCursor = (uint8_t*)sMultibootDataAddr + sizeof(uint32_t) * 2;
  while (pCursor < (uint8_t*)(sMultibootDataAddr + sMultibootInfoSize))
  {
    tagType = *(uint32_t*)pCursor;
    tagSize = ALIGN_UP(*(uint32_t*)(pCursor + sizeof(uint32_t)), 8);
    KERNEL_DEBUG(MULTIBOOT_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Multiboot tag type: %u, size: %u bytes.",
                 tagType,
                 tagSize);
    if (tagType == 0)
    {
      break;
    }
    pCursor += tagSize;
  }

}

int32_t MultibootGetMemoryMap(S_MultibootMemoryMapEntry* pMemoryMapEntries,
                              const uint32_t             kEntriesMax)
{
  (void)pMemoryMapEntries;
  (void)kEntriesMax;

  return 0;
}

/************************************ EOF *************************************/