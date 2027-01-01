/*******************************************************************************
 * @file DriverManager.c
 *
 * @see DriverManager.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 25/05/2024
 *
 * @version 1.0
 *
 * @brief Kernel's driver and device manager.
 *
 * @details Kernel's driver and device manager. Used to register, initialize and
 * manage the drivers used in the kernel.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Includes */
#include <Panic.h>
#include <string.h>
#include <DeviceTree.h>
#include <KernelError.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <DriverManager.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "DRIVER_MGR"

/** @brief Compatible property name in FDT */
#define COMPATIBLE_PROP_NAME "compatible"

/** @brief Status property name in FDT */
#define STATUS_PROP_NAME "status"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the driver manager to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the driver manager to ensure correctness of
 * execution. Due to the critical nature of the driver manager, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define DRVMGR_ASSERT(COND, MSG, ERROR) {          \
  if ((COND) == false)                             \
  {                                                \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);  \
  }                                                \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Checks if a FDT node is enabled.
 *
 * @details Checks if a FDT node is enabled. The function checks the status
 * property of the node and returns true if the node is enabled, false
 * otherwise.
 *
 * @param[in] kpNode The node to check.
 *
 * @return True if the node is enabled, false otherwise.
 */
static bool _IsFdtNodeEnabled(const S_FDTNode* kpNode);

/**
 * @brief Attaches a compatible FDT driver to a node.
 *
 * @details Attaches a compatible FDT driver to a node. The function checks the
 * compatible property of the node and searches for a matching driver in the
 * registered drivers table. If a matching driver is found, its attach function
 * is called.
 *
 * @param[in] kpNode The node to attach the driver to.
 */
static void _AttachCompatibleFdtDriver(const S_FDTNode* kpNode);

/**
 * @brief Walks the FDT nodes starting from the current node.
 *
 * @details Walks the FDT nodes starting from the current node. The walk is
 * performed as a depth first search walk. For each node, the compatible is
 * compared to the list of registered drivers. If a driver is compatible, its
 * attach function is called.
 *
 * @param[in] kpNode The node to start the walk from.
 */
static void _WalkFdtNodes(const S_FDTNode* kpNode);

/**
 * @brief Initializes the layer drivers.
 *
 * @details Initializes the layer drivers. This function will walk the list of
 * registered layer drivers and call their attach function.
 *
 * @param[in] kPreInit Tells if the pre-init-attach driver should be probed.
 */
static void _InitLayerDrivers(const bool kPreInit);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Start address of the registered layer kernel drivers table */
extern const uintptr_t _START_LYR_DRV_TABLE_ADDR[];
/** @brief End address of the registered layer kernel drivers table */
extern const uintptr_t _END_LYR_DRV_TABLE_ADDR[];
/** @brief Start address of the registered FDT kernel drivers table */
extern const uintptr_t _START_FDT_DRV_TABLE_ADDR[];
/** @brief End address of the registered FDT kernel drivers table */
extern const uintptr_t _END_FDT_DRV_TABLE_ADDR[];

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/* None */

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static bool _IsFdtNodeEnabled(const S_FDTNode* kpNode)
{
  const char* kpStatus;
  size_t      propLen;
  bool        isEnabled;

  isEnabled = true;
  propLen   = 0U;
  kpStatus  = (const char*)FDTGetProp(kpNode, STATUS_PROP_NAME, &propLen);

  if (kpStatus != NULL)
  {
    if (propLen == 0U)
    {
      /* Empty boolean status; property is invalid/not okay */
      isEnabled = false;
    }
    else if ((propLen == 5U && strncmp(kpStatus, "okay", 5U) == 0) ||
             (propLen == 3U && strncmp(kpStatus, "ok", 3U) == 0))
    {
      isEnabled = true;
    }
    else
    {
      isEnabled = false;
    }
  }

  return isEnabled;
}

static void _AttachCompatibleFdtDriver(const S_FDTNode* kpNode)
{
  const char*        kpCompatible;
  const char*        kpCompatCursor;
  const S_FDTDriver* kpDriver;
  const uintptr_t*   kpDriverTableCursor;
  size_t             propLen;
  size_t             offset;
  size_t             entryLen;
  E_Return           retCode;
  bool               attached;

  propLen      = 0U;
  kpCompatible = (const char*)FDTGetProp(kpNode, COMPATIBLE_PROP_NAME, &propLen);
  if (kpCompatible == NULL || propLen == 0U)
  {
    return;
  }

  /* Walk compatible stringlist from most specific to most generic */
  offset   = 0U;
  attached = false;
  while (offset < propLen && !attached)
  {
    kpCompatCursor = kpCompatible + offset;
    entryLen       = strnlen(kpCompatCursor, propLen - offset);

    /* Ensure string is NUL-terminated within propLen */
    if (entryLen == 0U || (offset + entryLen) >= propLen)
    {
      break;
    }

    kpDriverTableCursor = _START_FDT_DRV_TABLE_ADDR;
    while (kpDriverTableCursor < _END_FDT_DRV_TABLE_ADDR)
    {
      kpDriver = (const S_FDTDriver*)(*kpDriverTableCursor);
      if (kpDriver == NULL)
       {
        break;
      }

      DRVMGR_ASSERT(kpDriver->pCompatible != NULL &&
                    kpDriver->pDriverAttach != NULL,
                    "Invalid FDT driver descriptor (NULL callback/compatible).",
                    ERR_INVALID_PARAMETER);

      if (strcmp(kpDriver->pCompatible, kpCompatCursor) == 0)
      {
        retCode = kpDriver->pDriverAttach(kpNode);
        if (retCode != NO_ERROR)
         {
          KERNEL_ERROR("%s failed to attach to node %s with error %d\n",
                       (kpDriver->pName != NULL) ? kpDriver->pName : "UNKNOWN",
                       (kpNode->pName != NULL) ? kpNode->pName : "UNKNOWN",
                       retCode);
        }
        else
        {
          KERNEL_INFO("%s attached to node %s\n",
                      (kpDriver->pName != NULL) ? kpDriver->pName : "UNKNOWN",
                      (kpNode->pName != NULL) ? kpNode->pName : "UNKNOWN");
          attached = true;
          break;
         }
       }

      ++kpDriverTableCursor;
    }

    offset += entryLen + 1U;
  }
}

static void _WalkFdtNodes(const S_FDTNode* kpNode)
{
  /* Iterate siblings in a loop to keep stack depth O(tree_depth) */
  while (kpNode != NULL)
  {
    /* Prune entire subtree if node status is disabled */
    if (_IsFdtNodeEnabled(kpNode))
    {
      _AttachCompatibleFdtDriver(kpNode);

      /* Walk children only when parent node is enabled */
      _WalkFdtNodes(FDTGetChild(kpNode));
    }
    kpNode = FDTGetNextNode(kpNode);
  }
}

static void _InitLayerDrivers(const bool kPreInit)
{
  uint32_t             currentLayer;
  uint32_t             maxLayer;
  const S_LayerDriver* kpLayerDriver;
  const uintptr_t*     kpDriverTableCursor;
  E_Return             retCode;

  /* Initialize the layer drivers */
  if (kPreInit == true)
  {
    maxLayer     = 0U;
    currentLayer = 0U;
  }
  else
  {
    maxLayer     = 1U;
    currentLayer = 1U;
  }

  while (currentLayer <= maxLayer)
  {
    KERNEL_DEBUG(DRIVER_MGR_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Attaching layer drivers for layer %d",
                  currentLayer);
    kpDriverTableCursor = _START_LYR_DRV_TABLE_ADDR;
    while (kpDriverTableCursor < _END_LYR_DRV_TABLE_ADDR)
    {
      kpLayerDriver = (const S_LayerDriver*)(*kpDriverTableCursor);
      if (kpLayerDriver == NULL)
      {
        break;
      }

      DRVMGR_ASSERT(kpLayerDriver->pDriverAttach != NULL,
                    "Invalid layer driver descriptor (NULL attach callback).",
                    ERR_INVALID_PARAMETER);

      if (kPreInit == false && kpLayerDriver->layer > maxLayer)
      {
        maxLayer = kpLayerDriver->layer;
      }
      if (kpLayerDriver->layer == currentLayer)
      {
        KERNEL_DEBUG(DRIVER_MGR_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Attaching layer driver %s",
                      kpLayerDriver->pName);
        retCode = kpLayerDriver->pDriverAttach();
        if (retCode != NO_ERROR)
        {
          KERNEL_ERROR("Failed to attach layer driver %s with error %d\n",
                        kpLayerDriver->pName,
                        retCode);
        }
      }
      ++kpDriverTableCursor;
    }

    KERNEL_DEBUG(DRIVER_MGR_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Finished attaching layer drivers for layer %d",
                  currentLayer);
    if (kPreInit == true || currentLayer == UINT32_MAX)
    {
      break;
    }
    ++currentLayer;
  }
}

void DriverManagerInit(const bool kPreInit)
{
  const S_FDTNode* kpFdtRootNode;

  /* Initialize the layer drivers */
  _InitLayerDrivers(kPreInit);

  if (kPreInit == false)
  {
    /* Get the FDT root node and walk it to register drivers */
    kpFdtRootNode = FDTGetRoot();
    if (kpFdtRootNode != NULL)
    {
      /* Perform the registration */
      _WalkFdtNodes(kpFdtRootNode);
    }
    else
    {
      KERNEL_ERROR("Failed to get FDT root node.\n");
    }
  }
}

E_Return DriverManagerSetDeviceData(const S_FDTNode* kpFdtNode,
                                    void*            pData)
{
  E_Return retCode;

  /* Check parameters */
  if (kpFdtNode != NULL)
  {
    /* Not clean, but this avoids a lot of function calls and
     * processing.
     */
    ((S_FDTNode*)kpFdtNode)->pDevData = pData;
    retCode = NO_ERROR;
  }
  else
  {
    retCode = ERR_INVALID_PARAMETER;
  }

  return retCode;
}

void* DriverManagerGetDeviceData(const uint32_t kHandle)
{
  void*            pDevData;
  const S_FDTNode* kpNode;

  /* Get the node and return the device data */
  pDevData = NULL;
  kpNode = FDTGetNodeByHandle(kHandle);
  if (kpNode != NULL)
  {
    pDevData = kpNode->pDevData;
  }

  return pDevData;
}

/************************************ EOF *************************************/