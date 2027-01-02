/*******************************************************************************
 * @file Multiboot.h
 *
 * @see Multiboot.c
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

#ifndef X86_MULTIBOOT_H_
#define X86_MULTIBOOT_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief Multiboot2 memory map entry type */
typedef enum
{
  /** @brief Memory region is available for use */
  MULTIBOOT_MEMORY_AVAILABLE,
  /** @brief Memory region is reserved and should not be used */
  MULTIBOOT_MEMORY_RESERVED,
  /** @brief Memory region is reserved for ACPI tables */
  MULTIBOOT_MEMORY_ACPI_RECLAIMABLE,
  /** @brief Memory region is reserved for ACPI NVS */
  MULTIBOOT_MEMORY_NVS,
  /** @brief Memory region is reserved for bad RAM */
  MULTIBOOT_MEMORY_BADRAM
} E_MultibootMemoryMapEntryType;

/** @brief Multiboot2 memory map entry type */
typedef struct
{
  /** @brief Base address of the memory region */
  uintptr_t baseAddr;
  /** @brief Length of the memory region */
  uintptr_t length;
  /** @brief Type of the memory region */
  E_MultibootMemoryMapEntryType type;
} S_MultibootMemoryMapEntry;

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
 * @brief Initializes the multiboot2 data.
 *
 * @details Initializes the multiboot2 data. This function validates the
 * multiboot2 specification and extracts the necessary information from the
 * multiboot2 header.
 */
void MultibootInit(void);

/**
 * @brief Extracts the memory map from the multiboot2 information structure.
 *
 * @details Extracts the memory map from the multiboot2 information structure.
 *
 * @param[out] pMemoryMapEntries Pointer to an array of memory map entries to
 * populate with the extracted memory map.
 * @param[in] kEntriesMax Maximum number of entries that can be stored in the
 * provided array.
 *
 * @return The number of memory map entries extracted and stored in the provided
 * array is returned. If an error occurs, a negative value is returned.
 */
int32_t MultibootGetMemoryMap(S_MultibootMemoryMapEntry* pMemoryMapEntries,
                              const uint32_t             kEntriesMax);

#endif /* #ifndef X86_MULTIBOOT_H_ */

/************************************ EOF *************************************/