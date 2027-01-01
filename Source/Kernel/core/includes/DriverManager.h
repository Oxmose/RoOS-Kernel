/*******************************************************************************
 * @file DriverManager.h
 *
 * @see DriverManager.c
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

#ifndef CORE_DRIVERMANAGER_H_
#define CORE_DRIVERMANAGER_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdbool.h>
#include <DeviceTree.h>
#include <KernelError.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines the generic definition for a FDT driver used in the kernel */
typedef struct
{
  /** @brief Driver's name. */
  const char* pName;
  /** @brief Driver's description. */
  const char* pDescription;
  /** @brief Driver's compatible string. */
  const char* pCompatible;
  /** @brief Driver's version. */
  const char* pVersion;

  /**
   * @brief Driver's attatch function.
   *
   * @details Driver's attatch function. This function is called when a device
   * is detected and is compatible with the driver's compatible string.
   * It should initialize the driver and / or device.
   *
   * @param[in] kpFdtNode The FDT node that matches the driver's compatible.
   *
   * @return The functon should return the error state of the driver.
   */
  E_Return (*pDriverAttach)(const S_FDTNode* kpFdtNode);

  /**
   * @brief Driver's dettach function.
   *
   * @details Driver's dettach function. This function is called when a device
   * is detached or shutdown after being attached.
   * It should deinitialize the driver and / or device.
   *
   * @param[in] kpFdtNode The FDT node that matches the driver's compatible.
   *
   * @return The functon should return the error state of the driver.
   */
  E_Return (*pDriverDettach)(const S_FDTNode* kpFdtNode);
} S_FDTDriver;

/**
 * @brief Defines the generic definition for a layer driver used in the kernel
 */
typedef struct
{
  /** @brief Driver's name. */
  const char* pName;
  /** @brief Driver's description. */
  const char* pDescription;
  /** @brief Driver's version. */
  const char* pVersion;
  /** @brief Driver's layer. */
  uint32_t layer;

  /**
   * @brief Driver's attatch function.
   *
   * @details Driver's attatch function. This function is called when a device
   * is detected and is compatible with the driver's compatible string.
   * It should initialize the driver and / or device.
   *
   * @return The functon should return the error state of the driver.
   */
  E_Return (*pDriverAttach)(void);

  /**
   * @brief Driver's dettach function.
   *
   * @details Driver's dettach function. This function is called when a device
   * is detached or shutdown after being attached.
   * It should deinitialize the driver and / or device.
   *
   * @return The functon should return the error state of the driver.
   */
  E_Return (*pDriverDettach)(void);
} S_LayerDriver;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Registers a new FDT driver.
 *
 * @details Registers a new driver in the kernel's FDT driver table.
 *
 * @param[in] DRIVER The driver to add to the FDT driver table.
 */
#define DRIVERMGR_REG_FDT(DRIVER)                                \
    S_FDTDriver* DRVENT_##DRIVER                                 \
    __attribute__ ((section (".roos_fdtdriver_tbl"))) = &DRIVER

/**
 * @brief Registers a new layer driver.
 *
 * @details Registers a new driver in the kernel's layer driver table.
 *
 * @param[in] DRIVER The driver to add to the layer driver table.
 */
#define DRIVERMGR_REG_LAYER(DRIVER)                             \
    S_LayerDriver* DRVENT_##DRIVER                              \
    __attribute__ ((section (".roos_lyrdriver_tbl"))) = &DRIVER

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
 * @brief Initializes the driver manager.
 *
 * @param[in] kPreInit Tells if the pre-init-attach driver should be probed.
 *
 * @details Initializes the driver manager. This function will walk the FDT
 * and try to probe the registered drivers to initialize them and attach them.
 * In case of hard error, a panic is raised.
 */
void DriverManagerInit(const bool kPreInit);

/**
 * @brief Registers the device data of a node.
 *
 * @details Registers the device data of a node. The data can be any structure
 * or information that the driver corresponding to the phandle has defined.
 * If a data was already associated, it is overriden.
 *
 * @param[in] kpFdtNode The FDT handle node to associate the data with.
 * @param[in] pData The data to associate.
 *
 * @return The success or error status is returned.
 */
E_Return DriverManagerSetDeviceData(const S_FDTNode* kpFdtNode,
                                    void*            pData);

/**
 * @brief Returns the device data of a given phandle.
 *
 * @details Returns the device data of a given phandle. The data can
 * be any structure or information that the driver corresponding to the phandle
 * has defined. If nothing was defined, NULL is returned.
 *
 * @param[in] kHandle The FDT handle of the device controller to get.
 *
 * @return A pointer to the device controller is returned. NULL is returned if
 * no data was defined.
 */
void* DriverManagerGetDeviceData(const uint32_t kHandle);

#endif /* #ifndef CORE_DRIVERMANAGER_H_ */

/************************************ EOF *************************************/
