/*******************************************************************************
 * @file DeviceTree.c
 *
 * @see DeviceTree.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 22/05/2024
 *
 * @version 1.0
 *
 * @brief Device file tree driver.
 *
 * @details  This file provides the device file tree driver used by roOs.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/

/* Included headers */
#include <Panic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <KernelHeap.h>
#include <KernelError.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <DeviceTree.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "DEVTREE"

/** @brief FDT Magic number */
#define FDT_MAGIC_NUMBER 0xD00DFEEDU
/** @brief FDT Begin node identifier */
#define FDT_BEGIN_NODE 0x00000001U
/** @brief FDT End node identifier */
#define FDT_END_NODE 0x00000002U
/** @brief FDT Property identifier */
#define FDT_PROP 0x00000003U
/** @brief FDT NOP identifier */
#define FDT_NOP 0x00000004U
/** @brief FDT End of structure block identifier */
#define FDT_END 0x00000009U

/** @brief Maximum length for a FDT property name */
#define FDT_PROPERTY_NAME_MAX_LENGTH 64U
/** @brief Maximum length for a FDT node name */
#define FDT_NODE_NAME_MAX_LENGTH 64U

/** @brief Initial address cells value */
#define INIT_ADDR_CELLS 2U
/** @brief Initial size cells value */
#define INIT_SIZE_CELLS 1U

/** @brief FDT cells size  */
#define FDT_CELL_SIZE sizeof(uint32_t)

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief File Device Tree Header structure. */
typedef struct
{
  /** @brief FDT Magic number */
  uint32_t magic;
  /** @brief FDT total size  */
  uint32_t size;
  /** @brief FDT structures offset */
  uint32_t offStructs;
  /** @brief FDT strings offset */
  uint32_t offStrings;
  /** @brief FDT reserved memory map */
  uint32_t offMemRsvMap;
  /** @brief FDT version */
  uint32_t version;
  /** @brief FDT last compatible version */
  uint32_t lastCompatVersion;
  /** @brief FDT boot CPU identifier */
  uint32_t bootCPUId;
  /** @brief FDT string table size */
  uint32_t sizeStrings;
  /** @brief FDT structures table size */
  uint32_t sizeStructs;
} S_FDTHeader;

/** @brief pHandle struct */
typedef struct S_PHandle
{
  /** @brief pHandle identifier */
  uint32_t id;
  /** @brief Link to the node */
  void* pLink;

  /** @brief Next phandle in the list */
  struct S_PHandle* pNext;
} S_PHandle;

/** @brief Internal descriptor for the FDT */
typedef struct
{
  /** @brief Number of structures */
  uint32_t nbStructs;
   /** @brief String table size in bytes */
  uint32_t sizeStrings;
  /** @brief Reserved memory map maximum byte size */
  uint32_t maxMemRsvBytes;
  /** @brief Struct table pointer */
  uint32_t* pStructs;
  /** @brief String table pointer */
  const char* pStrings;
  /** @brief Reserved memory pointer  */
  const uint64_t* pResMemory;

  /** @brief First root node of the FDT */
  S_FDTNode* pFirstNode;

  /** @brief FDT pHandle list */
  S_PHandle* pHandleList;

  /** @brief FDT available memory regions list */
  S_FDTMemoryNode* pFirstMemoryNode;

  /** @brief FDT reserved memory regions list */
  S_FDTMemoryNode* pFirstReservedMemoryNode;
} S_FDTDescriptor;

/** @brief Specific property actions */
typedef struct
{
  /** @brief Action name (property name) */
  const char*  pName;
  /** @brief Action function pointer */
  void (*pAction)(S_FDTNode*, S_FDTProperty*);
} S_SpecificPropertyAction;

/** @brief Specific property table */
typedef struct
{
  /** @brief Number of properties with specific action. */
  uint32_t numberOfProps;
  /** @brief Table of actions */
  S_SpecificPropertyAction pSpecProps[4];
} S_SpecificPropertyActionTable;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/** @brief Align memory with FDT boundaries. */
#define ALIGN(VAL, ALIGN_V) \
  ((((VAL) + ((ALIGN_V) - 1)) / (ALIGN_V)) * (ALIGN_V))


/**
 * @brief Asserts a condition and generates a kernel panic in case of failure.
 *
 * @details Asserts a condition and generates a kernel panic in case of failure.
 *
 * @param[in] COND The condition to verify.
 * @param[in] MSG The message to print in case of error.
 * @param[in] ERROR The error code.
 *
*/
#define DEVTREE_ASSERT(COND, MSG, ERROR) {              \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);       \
  }                                                     \
}
/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Links a node to another in the FDT tree.
 *
 * @details Links a node to another in the FDT tree. This is used to reverse the
 * FDT read order (First Read Last Seen).
 *
 * @param[in, out] pNode The node to link.
 * @param[in, out] pLinkNode The next node to link.
*/
static inline void _LinkNode(S_FDTNode* pNode, S_FDTNode* pLinkNode);

/**
 * @brief Links a property to another in the FDT tree.
 *
 * @details Links a property to another in the FDT tree. This is used to reverse
 * the FDT read order (First Read Last Seen).
 *
 * @param[in, out] pProp The property to link.
 * @param[in, out] pLinkProp The next property to link.
*/
static inline void _LinkProperty(S_FDTProperty* pProp,
                                 S_FDTProperty* pLinkProp);

/**
 * @brief Parses a node in the FDT.
 *
 * @details Parses a node in the FDT based on the current offset. The function
 * populates the node and returns it.
 *
 * @param[in, out] pOffset The current offset in the FDT. The offset is updated
 * by this function.
 * @param[in] kAddrCells Current address-cells value.
 * @param[in] kSizeCells Current size-cells value.
 * @param[in] kIsResMemSubNode Tells if the current node is a reserved-memory
 * sub-node.
 *
 * @return A new node parsed from the FDT is returned.
*/
static S_FDTNode* _ParseNode(uint32_t*     pOffset,
                             const uint8_t kAddrCells,
                             const uint8_t kSizeCells,
                             const bool    kIsResMemSubNode);

/**
 * @brief Parses a property in the FDT.
 *
 * @details Parses a property in the FDT based on the current offset. The
 * function populates the property and returns it.
 *
 * @param[in, out] pOffset The current offset in the FDT. The offset is updated
 * by this function.
 * @param[in] pNode The node from which we should parse the property from.
 *
 * @return A new property parsed from the FDT is returned.
*/
static S_FDTProperty* _ParseProperty(uint32_t* pOffset, S_FDTNode* pNode);

/**
 * @brief Applies an action on a node for a specific property.
 *
 * @details Applies an action on a node for a specific property. Some properties
 * such as address-cells and size-cells have specific effect on parsing. This
 * function applies the action based on the property given as parameter.
 *
 * @param[in, out] pNode The node where the property was found. Might be
 * modified by the specific property action.
 * @param[in] pProperty The property to apply.
*/
static void _ApplyPropertyAction(S_FDTNode* pNode, S_FDTProperty* pProperty);

/**
 * @brief Applies an action on a node for a specific property.
 *
 * @details Applies an action on a node for a specific property. Some properties
 * such as address-cells and size-cells have specific effect on parsing. This
 * function applies the action based on the property given as parameter.
 *
 * @param[in, out] pNode The node where the property was found. Might be
 * modified by the specific property action.
 * @param[in] pProperty The property to apply.
*/
static void _ApplyActionAddressCells(S_FDTNode*     pNode,
                                     S_FDTProperty* pProperty);

/**
 * @brief Applies an action on a node for a specific property.
 *
 * @details Applies an action on a node for a specific property. Some properties
 * such as address-cells and size-cells have specific effect on parsing. This
 * function applies the action based on the property given as parameter.
 *
 * @param[in, out] pNode The node where the property was found. Might be
 * modified by the specific property action.
 * @param[in] pProperty The property to apply.
*/
static void _ApplyActionSizeCells(S_FDTNode* pNode, S_FDTProperty* pProperty);

/**
 * @brief Applies an action on a node for a specific property.
 *
 * @details Applies an action on a node for a specific property. Some properties
 * such as address-cells and size-cells have specific effect on parsing. This
 * function applies the action based on the property given as parameter.
 *
 * @param[in, out] pNode The node where the property was found. Might be
 * modified by the specific property action.
 * @param[in] pProperty The property to apply.
*/
static void _ApplyActionPhandle(S_FDTNode*     pNode,
                                S_FDTProperty* pProperty);

/**
 * @brief Reads a property from the internal FDT.
 *
 * @details Reads a property from the internal FDT. The function reads the
 * property and gets its size. The size is updated in pReadSize.
 *
 * @param[in] kpProperty The property to read.
 * @param[out] pReadSize The buffer that receives the property size.
 *
 * @return The pointer to the property cells is returned.
*/
static inline const void* _FDTInternalReadProp(const S_FDTProperty* kpProperty,
                                               size_t*              pReadSize);

/**
 * @brief Parses the reserved memory section of the FDT.
 *
 * @details Parses the reserved memory section of the FDT. A list of reserved
 * memory region will be created in teh FDT descriptor.
 */
static void _ParseReservedMemory(void);

/**
 * @brief Walks the FDT nodes starting from the root node and returns the
 * node with the requested name.
 *
 * @details Walks the FDT nodes starting from the root node and returns the
 * node with the requested name. The walk is
 * performed as a depth first search walk. For each node, the compatible is
 * compared to the list of registered drivers. If a driver is compatible, its
 * attach function is called. NULL is returned is the node is not found.
 *
 * @param[in] kpRootNode The root node to use.
 * @param[in] kpName The name of the node to find.
 *
 * @return The node with the requested name is returned or NULL if not found.
 */
static const S_FDTNode* _FindFDTNode(const S_FDTNode* kpRootNode,
                                     const char*      kpName);

/**
 * @brief Reads a multi-cell big-endian integer (1 or 2 cells) from FDT cells.
 *
 * @details Reads a multi-cell big-endian integer (1 or 2 cells) from FDT cells.
 * The function reads the cells and converts them to a CPU-endian integer.
 *
 * @param[in] kpCells The pointer to the FDT cells.
 * @param[in] kCellCount The number of cells to read (1 or 2).
 *
 * @return The converted integer is returned.
 */
static uint64_t _ReadFDTCells(const uint32_t* kpCells, const uint8_t kCellCount);

/**
 * @brief Appends a memory region node to a singly-linked memory list.
 *
 * @details Appends a memory region node to a singly-linked memory list. The
 * function creates a new memory node and appends it to the list. The list is
 * sorted by base address.
 *
 * @param[in, out] ppHead The head of the memory list.
 * @param[in] kBaseAddress The base address of the memory region.
 * @param[in] kSize The size of the memory region.
 */
static void _AppendMemoryNode(S_FDTMemoryNode** ppHead,
                              const uintptr_t   kBaseAddress,
                              const uintptr_t   kSize);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/

/** @brief The current contructed FDT desriptor. */
static S_FDTDescriptor sFDTDesc;

/** @brief Talbe that contains the specific properties actions. */
static S_SpecificPropertyActionTable sSpecPropTable =
{
  .numberOfProps = 4,
  .pSpecProps =
  {
    {"phandle",        _ApplyActionPhandle},
    {"linux,phandle",  _ApplyActionPhandle},
    {"#address-cells", _ApplyActionAddressCells},
    {"#size-cells",    _ApplyActionSizeCells},
  }
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static inline void _LinkNode(S_FDTNode* pNode, S_FDTNode* pLinkNode)
{

  while (pNode->pNextNode != NULL)
  {
    pNode = pNode->pNextNode;
  }
  pLinkNode->pNextNode = NULL;
  pNode->pNextNode     = pLinkNode;
}

static inline void _LinkProperty(S_FDTProperty* pProp,
                                 S_FDTProperty* pLinkProp)
{

  while (pProp->pNextProp != NULL)
  {
    pProp = pProp->pNextProp;
  }
  pLinkProp->pNextProp = NULL;
  pProp->pNextProp     = pLinkProp;
}

static inline const void* _FDTInternalReadProp(const S_FDTProperty* kpProperty,
                                               size_t*              pReadSize)
{
  void* pCells;

  if (kpProperty == NULL)
  {
    *pReadSize = 0;
    pCells = NULL;
  }
  else
  {
    *pReadSize = kpProperty->length;
    pCells = kpProperty->pCells;
  }

  return pCells;
}

static void _ApplyActionPhandle(S_FDTNode*     pNode,
                                S_FDTProperty* pProperty)
{
  S_PHandle* pNewHandle;
  S_PHandle* pCursor;
  uint32_t   handleId;

  if (pProperty->pCells == NULL || pProperty->length != sizeof(uint32_t))
  {
    return;
  }

  handleId = FDTTOCPU32(*pProperty->pCells);
  pCursor  = sFDTDesc.pHandleList;
  while (pCursor != NULL)
  {
    if (pCursor->id == handleId)
    {
      return;
    }
    pCursor = pCursor->pNext;
  }

  pNewHandle = KMallocNoFree(sizeof(S_PHandle));
  DEVTREE_ASSERT(pNewHandle != NULL,
                 "Failed to allocate memory for new phandle.",
                 ERR_NO_MEMORY);

  pNewHandle->id    = handleId;
  pNewHandle->pLink = (void*)pNode;
  pNewHandle->pNext = sFDTDesc.pHandleList;

  sFDTDesc.pHandleList = pNewHandle;
}

static void _ApplyActionAddressCells(S_FDTNode*     pNode,
                                     S_FDTProperty* pProperty)
{
  size_t          propertySize;
  const uint32_t* kpPropertyPtr;
  uint32_t        cells;

  propertySize  = 0;
  kpPropertyPtr = _FDTInternalReadProp(pProperty, &propertySize);
  if (kpPropertyPtr != NULL && propertySize == sizeof(uint32_t))
  {
    cells = FDTTOCPU32(*kpPropertyPtr);
    DEVTREE_ASSERT(cells <= 2U,
                   "Unsupported #address-cells value (> 2).",
                   ERR_INVALID_PARAMETER);
    pNode->addrCells = (uint8_t)cells;
  }
}

static void _ApplyActionSizeCells(S_FDTNode*     pNode,
                                  S_FDTProperty* pProperty)
{
  size_t          propertySize;
  const uint32_t* kpPropertyPtr;
  uint32_t        cells;

  propertySize  = 0;
  kpPropertyPtr = _FDTInternalReadProp(pProperty, &propertySize);
  if (kpPropertyPtr != NULL && propertySize == sizeof(uint32_t))
  {
    cells = FDTTOCPU32(*kpPropertyPtr);
    DEVTREE_ASSERT(cells <= 2U,
                   "Unsupported #size-cells value (> 2).",
                   ERR_INVALID_PARAMETER);
    pNode->sizeCells = (uint8_t)cells;
  }
}

static void _ApplyPropertyAction(S_FDTNode* pNode, S_FDTProperty* pProperty)
{
  size_t i;

  /* Check all properties */
  for (i = 0; i < sSpecPropTable.numberOfProps; ++i)
  {
    if (sSpecPropTable.pSpecProps[i].pAction != NULL &&
        strcmp(pProperty->pName, sSpecPropTable.pSpecProps[i].pName) == 0)
    {
      sSpecPropTable.pSpecProps[i].pAction(pNode, pProperty);
    }
  }
}

static S_FDTProperty* _ParseProperty(uint32_t* pOffset, S_FDTNode* pNode)
{
  S_FDTProperty*  pProperty;
  const char*     kpName;
  size_t          length;
  size_t          maxStrBytes;
  uint32_t        nameOffset;
  uint64_t        cellWords;
  const uint32_t* kpInitProperty;

  if (*pOffset >= sFDTDesc.nbStructs)
  {
    return NULL;
  }

  /* Check if start property */
  if (FDTTOCPU32(sFDTDesc.pStructs[*pOffset]) == FDT_PROP)
  {
    ++(*pOffset);

    /* Need at least 2 words for length and nameoff */
    DEVTREE_ASSERT((*pOffset + 2U) <= sFDTDesc.nbStructs,
                   "Truncated FDT property header.",
                   ERR_INVALID_PARAMETER);

    /* Allocate new property */
    pProperty = KMallocNoFree(sizeof(S_FDTProperty));
    DEVTREE_ASSERT(pProperty != NULL,
                   "Failed to allocate memory for new FDT property.",
                   ERR_NO_MEMORY);

    memset(pProperty, 0, sizeof(S_FDTProperty));

    kpInitProperty = (uint32_t*)&sFDTDesc.pStructs[*pOffset];
    *pOffset += 2;

    /* Get the length and name */
    pProperty->length = FDTTOCPU32(kpInitProperty[0]);
    nameOffset        = FDTTOCPU32(kpInitProperty[1]);
    DEVTREE_ASSERT(nameOffset < sFDTDesc.sizeStrings,
                   "FDT property name offset out of bounds.",
                   ERR_INVALID_PARAMETER);

    kpName      = sFDTDesc.pStrings + nameOffset;
    maxStrBytes = (size_t)(sFDTDesc.sizeStrings - nameOffset);
    length      = strnlen(kpName, maxStrBytes);
    DEVTREE_ASSERT(length < maxStrBytes,
                   "Unterminated FDT property name in string table.",
                   ERR_INVALID_PARAMETER);

    length = MIN(length, (size_t)(FDT_PROPERTY_NAME_MAX_LENGTH - 1U));

    pProperty->pName = KMallocNoFree(length + 1);
    DEVTREE_ASSERT(pProperty->pName != NULL,
                   "Failed to allocate memory for new FDT property name.",
                   ERR_NO_MEMORY);

    memcpy(pProperty->pName, kpName, length);
    pProperty->pName[length] = 0;

    cellWords = ((uint64_t)pProperty->length + (FDT_CELL_SIZE - 1ULL)) / FDT_CELL_SIZE;
    DEVTREE_ASSERT(((uint64_t)*pOffset + cellWords) <= (uint64_t)sFDTDesc.nbStructs,
                   "Truncated FDT property payload.",
                   ERR_INVALID_PARAMETER);

    /* Copy the property cells */
    if (pProperty->length != 0)
    {
      pProperty->pCells = KMallocNoFree(pProperty->length);
      DEVTREE_ASSERT(pProperty->pCells != NULL,
                     "Failed to allocate memory for new FDT property cells.",
                     ERR_NO_MEMORY);
      memcpy(pProperty->pCells,
             sFDTDesc.pStructs + *pOffset,
             pProperty->length);
    }
    else
    {
      pProperty->pCells = NULL;
    }

    *pOffset += (uint32_t)cellWords;

    _ApplyPropertyAction(pNode, pProperty);
  }
  else
  {
    pProperty = NULL;
  }

  return pProperty;
}

static S_FDTNode* _ParseNode(uint32_t*     pOffset,
                             const uint8_t kAddrCells,
                             const uint8_t kSizeCells,
                             const bool    kIsResMemSubNode)
{
  S_FDTNode*       pNode;
  S_FDTNode*       pChildNode;
  S_FDTNode*       retNode;
  S_FDTProperty*   pProperty;
  const char*      kpInitName;
  size_t           copyLen;
  size_t           rawLen;
  size_t           maxNameBytes;
  uint32_t         cursor;
  uint32_t         entryCells;
  uint32_t         totalCells;
  uint32_t         cellIdx;
  bool             isResMem;
  bool             nodeClosed;
  bool             isDisabled;
  uint64_t         rawBase;
  uint64_t         rawSize;

  /* Check if start node */
  retNode = NULL;
  if (*pOffset < sFDTDesc.nbStructs &&
      FDTTOCPU32(sFDTDesc.pStructs[*pOffset]) == FDT_BEGIN_NODE)
  {
    ++(*pOffset);
    DEVTREE_ASSERT(*pOffset < sFDTDesc.nbStructs,
                   "Truncated FDT node header.",
                   ERR_INVALID_PARAMETER);

    /* Allocate new node */
    pNode   = KMallocNoFree(sizeof(S_FDTNode));
    DEVTREE_ASSERT(pNode != NULL,
                   "Failed to allocate memory for new FDT node.",
                   ERR_NO_MEMORY);

    retNode = pNode;
    memset(pNode, 0, sizeof(S_FDTNode));

    pNode->addrCells = kAddrCells;
    pNode->sizeCells = kSizeCells;

    /* Get full NUL-terminated name length in stream, copy bounded name */
    kpInitName   = (const char*)&sFDTDesc.pStructs[*pOffset];
    maxNameBytes = (sFDTDesc.nbStructs - *pOffset) * FDT_CELL_SIZE;
    rawLen       = strnlen(kpInitName, maxNameBytes);
    DEVTREE_ASSERT(rawLen < maxNameBytes,
                   "Unterminated FDT node name.",
                   ERR_INVALID_PARAMETER);

    copyLen      = MIN(rawLen, (size_t)(FDT_NODE_NAME_MAX_LENGTH - 1U));
    pNode->pName = KMallocNoFree(copyLen + 1U);
    DEVTREE_ASSERT(pNode->pName != NULL,
                   "Failed to allocate memory for new FDT node name.",
                   ERR_NO_MEMORY);

    memcpy(pNode->pName, kpInitName, copyLen);
    pNode->pName[copyLen] = 0;

    isResMem = (strcmp(pNode->pName, "reserved-memory") == 0);
    nodeClosed = false;

    /* Update offset using true DTB string length */
    *pOffset += ALIGN(rawLen + 1U, FDT_CELL_SIZE) / FDT_CELL_SIZE;

    /* Walk the node until we reache the number of structs */
    while (sFDTDesc.nbStructs > *pOffset)
    {
      cursor = FDTTOCPU32(sFDTDesc.pStructs[*pOffset]);
      if (cursor == FDT_BEGIN_NODE)
      {
        /* New Child */
        pChildNode = _ParseNode(pOffset,
                                pNode->addrCells,
                                pNode->sizeCells,
                                isResMem);
        if (pChildNode != NULL)
        {
          pChildNode->pParentNode = pNode;
          if (pNode->pFirstChildNode == NULL)
          {
            pChildNode->pNextNode = NULL;
            pNode->pFirstChildNode = pChildNode;
          }
          else
          {
            _LinkNode(pNode->pFirstChildNode, pChildNode);
          }
        }
      }
      else if (cursor == FDT_PROP)
      {
        pProperty = _ParseProperty(pOffset, pNode);
        if (pProperty != NULL)
        {
          if (pNode->pProps == NULL)
          {
            pProperty->pNextProp = NULL;
            pNode->pProps = pProperty;
          }
          else
          {
            _LinkProperty(pNode->pProps, pProperty);
          }
        }
      }
      else if (cursor == FDT_NOP)
      {
        ++(*pOffset);
      }
      else if (cursor == FDT_END_NODE)
      {
        ++(*pOffset);
        nodeClosed = true;
       break;
      }
      else
      {
        DEVTREE_ASSERT(false,
                       "Unexpected token inside FDT node.",
                       ERR_INVALID_PARAMETER);
      }
    }
    DEVTREE_ASSERT(nodeClosed,
                   "Unterminated FDT node (missing FDT_END_NODE).",
                   ERR_INVALID_PARAMETER);

    /* Process reg after all node properties (including status) are parsed */
    if (strncmp(pNode->pName, "memory@", 7) == 0 || kIsResMemSubNode)
    {
      isDisabled = false;
      pProperty  = pNode->pProps;
      while (pProperty != NULL)
      {
        if (strcmp(pProperty->pName, "status") == 0 &&
            pProperty->pCells != NULL &&
            pProperty->length == sizeof("disabled") &&
            strncmp((const char*)pProperty->pCells, "disabled", sizeof("disabled")) == 0)
        {
          isDisabled = true;
          break;
        }
        pProperty = pProperty->pNextProp;
      }

      if (!isDisabled)
      {
        pProperty = pNode->pProps;
        while (pProperty != NULL)
        {
          if (strcmp(pProperty->pName, "reg") == 0 && pProperty->pCells != NULL)
          {
            entryCells = (uint32_t)kAddrCells + (uint32_t)kSizeCells;
            totalCells = pProperty->length / sizeof(uint32_t);
            if (entryCells > 0U)
            {
              for (cellIdx = 0U;
                   (cellIdx + entryCells) <= totalCells;
                   cellIdx += entryCells)
              {
                rawBase = _ReadFDTCells(pProperty->pCells + cellIdx, kAddrCells);
                rawSize = _ReadFDTCells(pProperty->pCells + cellIdx + kAddrCells, kSizeCells);

                if (rawSize > 0ULL && rawBase <= (uint64_t)UINTPTR_MAX)
                {
                  if (rawSize > ((uint64_t)UINTPTR_MAX - rawBase))
                  {
                    rawSize = (uint64_t)UINTPTR_MAX - rawBase;
                  }

                  if (kIsResMemSubNode)
                  {
                    _AppendMemoryNode(&sFDTDesc.pFirstReservedMemoryNode,
                                      (uintptr_t)rawBase,
                                      (uintptr_t)rawSize);
                  }
                  else
                  {
                    _AppendMemoryNode(&sFDTDesc.pFirstMemoryNode,
                                      (uintptr_t)rawBase,
                                      (uintptr_t)rawSize);
                  }
                }
              }
            }
          }
          pProperty = pProperty->pNextProp;
        }
      }
    }
  }

  return retNode;
}

static void _ParseReservedMemory(void)
{
  const uint64_t*  kpCursor;
  uint64_t         rawAddr;
  uint64_t         rawSize;
  uint32_t         bytesRead;

  /* Register the first node */
  kpCursor  = sFDTDesc.pResMemory;
  bytesRead = 0U;

  while ((bytesRead + (2U * sizeof(uint64_t))) <= sFDTDesc.maxMemRsvBytes)
  {
    rawAddr = FDTTOCPU64(kpCursor[0]);
    rawSize = FDTTOCPU64(kpCursor[1]);

    /* Terminated only when BOTH address and size are 0 */
    if (rawAddr == 0U && rawSize == 0U)
    {
      break;
    }

    if (rawSize > 0ULL && rawAddr <= (uint64_t)UINTPTR_MAX)
    {
      if (rawSize > ((uint64_t)UINTPTR_MAX - rawAddr))
      {
        rawSize = (uint64_t)UINTPTR_MAX - rawAddr;
      }
      _AppendMemoryNode(&sFDTDesc.pFirstReservedMemoryNode,
                        (uintptr_t)rawAddr,
                        (uintptr_t)rawSize);
    }

    kpCursor  += 2;
    bytesRead += 2U * sizeof(uint64_t);
  }
}

static const S_FDTNode* _FindFDTNode(const S_FDTNode* kpRootNode,
                                     const char*      kpName)
{
  const S_FDTNode* kpRetNode;

  if (kpName == NULL)
  {
    return NULL;
  }

  kpRetNode = NULL;
  while (kpRootNode != NULL && kpRetNode == NULL)
  {
    /* Check if the name is not found */
    if (strcmp(kpRootNode->pName, kpName) != 0)
    {
      /* Got to next nodes */
      kpRetNode = _FindFDTNode(FDTGetChild(kpRootNode), kpName);
      kpRootNode = FDTGetNextNode(kpRootNode);
    }
    else
    {
      kpRetNode = kpRootNode;
    }
  }

  return kpRetNode;
}

static uint64_t _ReadFDTCells(const uint32_t* kpCells, const uint8_t kCellCount)
{
  uint64_t value;
  uint8_t  i;

  value = 0ULL;
  for (i = 0U; i < kCellCount && i < 2U; ++i)
  {
    value = (value << 32U) | (uint64_t)FDTTOCPU32(kpCells[i]);
  }

  return value;
}

static void _AppendMemoryNode(S_FDTMemoryNode** ppHead,
                              const uintptr_t   kBaseAddress,
                              const uintptr_t   kSize)
{
  S_FDTMemoryNode* pMemNode;
  S_FDTMemoryNode* pCursor;

  pMemNode = KMallocNoFree(sizeof(S_FDTMemoryNode));
  DEVTREE_ASSERT(pMemNode != NULL,
                 "Failed to allocate memory for new FDT memory node.",
                 ERR_NO_MEMORY);

  pMemNode->baseAddress = kBaseAddress;
  pMemNode->size        = kSize;
  pMemNode->pNextNode   = NULL;

  if (*ppHead == NULL)
  {
    *ppHead = pMemNode;
  }
  else
  {
    pCursor = *ppHead;
    while (pCursor->pNextNode != NULL)
    {
      pCursor = pCursor->pNextNode;
    }
    pCursor->pNextNode = pMemNode;
  }
}

void DeviceTreeInit(const uintptr_t kStartAddr)
{
  const S_FDTHeader* kpHeader;
  S_FDTNode*         pNode;
  uint32_t           i;
  uint32_t           totalSize;
  uint32_t           offStructs;
  uint32_t           offStrings;
  uint32_t           offMemRsvMap;
  uint32_t           sizeStructs;
  uint32_t           sizeStrings;
  uint32_t           token;

  DEVTREE_ASSERT(kStartAddr != 0U,
                 "Invalid NULL device tree address.",
                 ERR_INVALID_PARAMETER);

  kpHeader = (S_FDTHeader*)kStartAddr;

  /* Check magic */
  DEVTREE_ASSERT(FDTTOCPU32(kpHeader->magic) == FDT_MAGIC_NUMBER,
                 "Invalid device tree magic number.",
                 ERR_INVALID_PARAMETER);
  totalSize    = FDTTOCPU32(kpHeader->size);
  offStructs   = FDTTOCPU32(kpHeader->offStructs);
  offStrings   = FDTTOCPU32(kpHeader->offStrings);
  offMemRsvMap = FDTTOCPU32(kpHeader->offMemRsvMap);
  sizeStructs  = FDTTOCPU32(kpHeader->sizeStructs);
  sizeStrings  = FDTTOCPU32(kpHeader->sizeStrings);

  DEVTREE_ASSERT(totalSize >= sizeof(S_FDTHeader) &&
                 FDTTOCPU32(kpHeader->lastCompatVersion) <= 17U &&
                 (offStructs % FDT_CELL_SIZE) == 0U &&
                 (sizeStructs % FDT_CELL_SIZE) == 0U &&
                 (offMemRsvMap % sizeof(uint64_t)) == 0U &&
                 offStructs <= totalSize && sizeStructs <= (totalSize - offStructs) &&
                 offStrings <= totalSize && sizeStrings <= (totalSize - offStrings) &&
                 offMemRsvMap <= totalSize,
                 "Corrupted FDT header offsets or sizes.",
                 ERR_INVALID_PARAMETER);

  memset(&sFDTDesc, 0, sizeof(S_FDTDescriptor));

  /* Get the structs and strings addresses */
  sFDTDesc.pStructs       = (uint32_t*)(kStartAddr + offStructs);
  sFDTDesc.pStrings       = (const char*)(kStartAddr + offStrings);
  sFDTDesc.pResMemory     = (const uint64_t*)(kStartAddr + offMemRsvMap);
  sFDTDesc.maxMemRsvBytes = totalSize - offMemRsvMap;
  sFDTDesc.sizeStrings    = sizeStrings;
  sFDTDesc.nbStructs      = sizeStructs / sizeof(uint32_t);

  /* Get the reserved memory regions */
  _ParseReservedMemory();

  /* Now start parsing the first level */
  i = 0U;
  while (i < sFDTDesc.nbStructs)
  {
    token = FDTTOCPU32(sFDTDesc.pStructs[i]);
    if (token == FDT_BEGIN_NODE)
    {
      pNode = _ParseNode(&i, INIT_ADDR_CELLS, INIT_SIZE_CELLS, false);
      if (pNode != NULL)
      {
        if (sFDTDesc.pFirstNode == NULL)
        {
          pNode->pNextNode    = NULL;
          sFDTDesc.pFirstNode = pNode;
        }
        else
        {
          _LinkNode(sFDTDesc.pFirstNode, pNode);
        }
      }
    }
    else if (token == FDT_NOP)
    {
      ++i;
    }
    else if (token == FDT_END)
    {
      break;
    }
    else
    {
      DEVTREE_ASSERT(false,
                     "Unexpected top-level token in FDT.",
                     ERR_INVALID_PARAMETER);
    }
  }
}

const void* FDTGetProp(const S_FDTNode* kpFDTNode,
                       const char*      kpName,
                       size_t*          pReadSize)
{
  const S_FDTProperty* kpProp;
  const void*          retVal;

  if (pReadSize != NULL)
  {
    *pReadSize = 0U;
  }

  retVal = NULL;
  if (kpFDTNode != NULL && kpName != NULL && pReadSize != NULL)
  {
    kpProp = kpFDTNode->pProps;
    while (kpProp != NULL)
    {
      /* Check name */
      if (strcmp(kpProp->pName, kpName) == 0)
      {
        /* Setup return, on NULL to tell the property is here, return 1 */
        if (kpProp->pCells == NULL)
        {
          retVal = (const void*)1;
          *pReadSize = 0;
        }
        else
        {
          retVal = (const void*)kpProp->pCells;
          *pReadSize = kpProp->length;
        }

        break;
      }

      kpProp = kpProp->pNextProp;
    }
  }

  return retVal;
}

const S_FDTNode* FDTGetRoot(void)
{
  return sFDTDesc.pFirstNode;
}

const S_FDTNode* FDTGetNextNode(const S_FDTNode* kpNode)
{
  if (kpNode != NULL)
  {
    return kpNode->pNextNode;
  }

  return NULL;
}

const S_FDTNode* FDTGetChild(const S_FDTNode* kpNode)
{
  if (kpNode != NULL)
  {
    return kpNode->pFirstChildNode;
  }

  return NULL;
}

const S_FDTProperty* FDTGetFirstProp(const S_FDTNode* kpNode)
{
  if (kpNode != NULL)
  {
    return kpNode->pProps;
  }

  return NULL;
}
const S_FDTProperty* FDTGetNextProp(const S_FDTProperty* kpProp)
{
  if (kpProp != NULL)
  {
    return kpProp->pNextProp;
  }

  return NULL;
}

const S_FDTNode* FDTGetNodeByHandle(const uint32_t kHandleId)
{
  const S_PHandle* kpHandle;
  const S_FDTNode* kpReturnNode;

  kpHandle     = sFDTDesc.pHandleList;
  kpReturnNode = NULL;
  while (kpHandle != NULL)
  {
    if (kpHandle->id == kHandleId)
    {
      kpReturnNode = (S_FDTNode*)kpHandle->pLink;
      break;
    }
    kpHandle = kpHandle->pNext;
  }

  return kpReturnNode;
}

const S_FDTMemoryNode* FDTGetMemory(void)
{
  return sFDTDesc.pFirstMemoryNode;
}

const S_FDTMemoryNode* FDTGetReservedMemory(void)
{
  return sFDTDesc.pFirstReservedMemoryNode;
}

const S_FDTNode* FDTGetNodeByName(const char* kpName)
{
  return _FindFDTNode(sFDTDesc.pFirstNode, kpName);
}

/************************************ EOF *************************************/