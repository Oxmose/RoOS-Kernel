/*******************************************************************************
 * @file UART.c
 *
 * @see UART.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 24/05/2024
 *
 * @version 2.1
 *
 * @brief UART communication driver.
 *
 * @details UART communication driver. Initializes the uart ports as in and
 * output. The uart can be used to output data or communicate with other
 * prepherals that support this communication method
 *
 * @warning Only one UART can be used as input at the moment.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/

/* Included headers */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <X64Cpu.h>
#include <Critical.h>
#include <VirtualFS.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <DebugOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <UART.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "X86 UART"

/** @brief Serial data length flag: 5 bits. */
#define SERIAL_DATA_LENGTH_5 0x00U
/** @brief Serial data length flag: 6 bits. */
#define SERIAL_DATA_LENGTH_6 0x01U
/** @brief Serial data length flag: 7 bits. */
#define SERIAL_DATA_LENGTH_7 0x02U
/** @brief Serial data length flag: 8 bits. */
#define SERIAL_DATA_LENGTH_8 0x03U

/** @brief Serial parity bit flag: 1 bit. */
#define SERIAL_STOP_BIT_1 0x00U
/** @brief Serial parity bit flag: 2 bits. */
#define SERIAL_STOP_BIT_2 0x04U

/** @brief Serial parity bit settings flag: none. */
#define SERIAL_PARITY_NONE 0x00U
/** @brief Serial parity bit settings flag: odd. */
#define SERIAL_PARITY_ODD 0x01U
/** @brief Serial parity bit settings flag: even. */
#define SERIAL_PARITY_EVEN 0x03U
/** @brief Serial parity bit settings flag: mark. */
#define SERIAL_PARITY_MARK 0x05U
/** @brief Serial parity bit settings flag: space. */
#define SERIAL_PARITY_SPACE 0x07U

/** @brief Serial break control flag enabled. */
#define SERIAL_BREAK_CTRL_ENABLED 0x40U
/** @brief Serial break control flag disabled. */
#define SERIAL_BREAK_CTRL_DISABLED 0x00U

/** @brief Serial dlab flag enabled. */
#define SERIAL_DLAB_ENABLED 0x80U
/** @brief Serial dlab flag disabled. */
#define SERIAL_DLAB_DISABLED 0x00U

/** @brief Serial fifo enable flag. */
#define SERIAL_ENABLE_FIFO 0x01U
/** @brief Serial fifo clear receive flag. */
#define SERIAL_CLEAR_RECV_FIFO 0x02U
/** @brief Serial fifo clear send flag. */
#define SERIAL_CLEAR_SEND_FIFO 0x04U
/** @brief Serial DMA accessed fifo flag. */
#define SERIAL_DMA_ACCESSED_FIFO 0x08U

/** @brief Serial fifo depth flag: 14 bits. */
#define SERIAL_FIFO_DEPTH_14 0x00U
/** @brief Serial fifo depth flag: 64 bits. */
#define SERIAL_FIFO_DEPTH_64 0x10U

/** @brief Line Status Register Transmitter Holding Register Empty bit */
#define SERIAL_LSR_THRE 0x20U

/** @brief Defines the port that is used for the first communication port. */
#define COMM0_PORT 0x3F8U

/** @brief Comm 0 device path */
#define COMM0_DEVICE_PATH "/dev/uart/0"

/**
 * @brief Computes the data port for the serial port which base port ID is
 * given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_DATA_PORT(PORT) (PORT)
/**
 * @brief Computes the aux data port for the serial port which base port ID is
 * given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_DATA_PORT_2(PORT) (PORT + 1U)
/**
 * @brief Computes the fifo command port for the serial port which base port ID
 * is given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_FIFO_COMMAND_PORT(PORT) (PORT + 2U)
/**
 * @brief Computes the line command port for the serial port which base port ID
 * is given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_LINE_COMMAND_PORT(PORT) (PORT + 3U)
/**
 * @brief Computes the modem command port for the serial port which base port ID
 * is given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_MODEM_COMMAND_PORT(PORT) (PORT + 4U)
/**
 * @brief Computes the line status port for the serial port which base port ID
 * is given as parameter.
 *
 * @param[in] PORT The base port ID of the serial port.
 */
#define SERIAL_LINE_STATUS_PORT(PORT) (PORT + 5U)

/** @brief Defines the port that is used to print debug data. */
#define SERIAL_DEBUG_PORT 0x3F8U

/** @brief Cast a pointer to a UART driver controller */
#define GET_CONTROLLER(PTR) ((S_UARTController*)PTR)

/** @brief Maximum poll iterations waiting for Transmitter Holding Register Empty */
#define SERIAL_TX_TIMEOUT_SPINS 100000U

/** @brief UART Interrupt status data available mask */
#define UART_INT_STATUS_DATA_AVAILABLE 0x1U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief Serial baudrate enumation. Enumerates all the supported baudrates.
 * The value of the enumeration is the transmission rate divider.
 */
typedef enum
{
  /** @brief Baudrate 50Bd. */
  BAUDRATE_50     = 2304,
  /** @brief Baudrate 75Bd. */
  BAUDRATE_75     = 1536,
  /** @brief Baudrate 150Bd. */
  BAUDRATE_150    = 768,
  /** @brief Baudrate 300Bd. */
  BAUDRATE_300    = 384,
  /** @brief Baudrate 600Bd. */
  BAUDRATE_600    = 192,
  /** @brief Baudrate 1200Bd. */
  BAUDRATE_1200   = 96,
  /** @brief Baudrate 1800Bd. */
  BAUDRATE_1800   = 64,
  /** @brief Baudrate 2400Bd. */
  BAUDRATE_2400   = 48,
  /** @brief Baudrate 4800Bd. */
  BAUDRATE_4800   = 24,
  /** @brief Baudrate 7200Bd. */
  BAUDRATE_7200   = 16,
  /** @brief Baudrate 9600Bd. */
  BAUDRATE_9600   = 12,
  /** @brief Baudrate 14400Bd. */
  BAUDRATE_14400  = 8,
  /** @brief Baudrate 19200Bd. */
  BAUDRATE_19200  = 6,
  /** @brief Baudrate 38400Bd. */
  BAUDRATE_38400  = 3,
  /** @brief Baudrate 57600Bd. */
  BAUDRATE_57600  = 2,
  /** @brief Baudrate 115200Bd. */
  BAUDRATE_115200 = 1,
} E_UARTBaudrate;

/** @brief x86 UART driver controller. */
typedef struct
{
  /** @brief CPU command port. */
  uint16_t cpuCommPort;
  /** @brief Baudrate */
  E_UARTBaudrate baudrate;
  /** @brief Device path */
  const char* kpDevicePath;
  /** @brief VFS driver */
  T_VFSDriver* pVFSDriver;
} S_UARTController;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Attaches the UART driver to the system.
 *
 * @details Attaches the UART driver to the system. This function will
 * initialize the UART hardware and retreive the UART parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _UartAttach(void);

/**
 * @brief Sets line parameters for the desired port.
 *
 * @details Sets line parameters for the desired port.
 *
 * @param[in] kAttr The settings for the port's line.
 * @param[in] kCom The port to set.
 */
static inline void _UartSetLine(const uint8_t kAttr, const uint16_t kCom);

/**
 * @brief Sets buffer parameters for the desired port.
 *
 * @details Sets buffer parameters for the desired port.
 *
 * @param[in] kAttr The settings for the port's line.
 * @param[in] kCom The port to set.
 *
 * @return The success state or the error code.
 */
static inline void _UartSetBuffer(const uint8_t kAttr, const uint16_t kCom);

/**
 * @brief Sets the port's baudrate.
 *
 * @details Sets the port's baudrate.
 *
 * @param[in] kRate The desired baudrate for the port.
 * @param[in] kCom The port to set.
 */
static inline void _UartSetBaudrate(const E_UARTBaudrate kRate,
                                    const uint16_t       kCom);

/**
 * @brief Writes the data given as patameter on the desired port.
 *
 * @details The function will output the data given as parameter on the selected
 * port. This call is blocking until the data has been sent to the uart port
 * controller.
 *
 * @param[in] kPort The desired port to write the data to.
 * @param[in] kData The byte to write to the uart port.
 */
static inline void _UartWrite(const uint16_t kPort, const uint8_t kData);

/**
 * @brief Returns the canonical baudrate for a given BPS baudrate
 *
 * @details Returns the canonical baudrate for a given BPS baudrate based on the
 * driver's specifications.
 *
 * @param[in] kBaudrate The BPS baudrate to convert.
 *
 * @return The canonical baudrate for a given BPS baudrate is returned.
*/
static E_UARTBaudrate _UartGetCanonicalRate(const uint32_t kBaudrate);

/**
 * @brief Initializes the UART port with the desired settings.
 *
 * @details Initializes the UART port with the desired settings. This function
 * will set the line parameters, buffer parameters and baudrate for the
 * selected port.
 *
 * @param[in] kPort The desired port to initialize.
 * @param[in] kRate The desired baudrate for the port.
 */
static void _UartInitPort(const uint16_t kPort, const E_UARTBaudrate kRate);

/**
 * @brief UART VFS open hook.
 *
 * @details UART VFS open hook. This function returns a handle to control the
 * UART driver through VFS.
 *
 * @param[in, out] pDrvCtrl The UART driver that was registered in the VFS.
 * @param[in] kpPath The path in the UART driver mount point.
 * @param[in] flags The open flags, must be O_RDWR.
 * @param[in] mode Unused.
 *
 * @return The function returns an internal handle used by the driver during
 * file operations.
 */
static void* _VFSOpen(void*       pDrvCtrl,
                      const char* kpPath,
                      int         flags,
                      int         mode);

/**
 * @brief UART VFS close hook.
 *
 * @details UART VFS close hook. This function closes a handle that was created
 * when calling the open function.
 *
 * @param[in, out] pDrvCtrl The UART driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static int32_t _VFSClose(void* pDrvCtrl, void* pHandle);

/**
 * @brief UART VFS Read hook.
 *
 * @details UART VFS read hook. This function reads data from the UART
 * framebuffer.
 *
 * @param[in, out] pDrvCtrl The UART driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] pBuffer The buffer that contains the string to write.
 * @param[in] count The number of bytes of the string to write.
 *
 * @return The function returns the number of bytes written or a negative error
 * code on error.
 */
static ssize_t _VFSRead(void*  pDrvCtrl,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count);

/**
 * @brief UART VFS write hook.
 *
 * @details UART VFS write hook. This function writes a string to the UART
 * framebuffer.
 *
 * @param[in, out] pDrvCtrl The UART driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] kpBuffer The buffer that contains the string to write.
 * @param[in] count The number of bytes of the string to write.
 *
 * @return The function returns the number of bytes written or a negative error
 * code on error.
 */
static ssize_t _VFSWrite(void*       pDrvCtrl,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief UART driver instance. */
static S_LayerDriver  sX86UARTDriver =
{
  .pName          = "X86 UART Driver",
  .pDescription   = "X86 UART Driver for roOs",
  .pVersion       = "2.1",
  .layer          = 2,
  .pDriverAttach  = _UartAttach,
};

/** @brief Global lock protecting COM0 hardware registers across VFS & Debug */
static T_Spinlock sUartLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static E_Return _UartAttach(void)
{
  E_Return         retCode;
  S_UARTController* pDrvCtrl;
  E_UARTBaudrate   baudRate;

  /* Init structures */
  pDrvCtrl = KMallocNoFree(sizeof(S_UARTController));
  if (pDrvCtrl == NULL)
  {
    return ERR_NO_MEMORY;
  }

  SPINLOCK_INIT(sUartLock);

  baudRate = _UartGetCanonicalRate(CONFIG_COMM0_BAUDRATE);

  pDrvCtrl->cpuCommPort  = COMM0_PORT;
  pDrvCtrl->baudrate     = baudRate;
  pDrvCtrl->kpDevicePath = COMM0_DEVICE_PATH;


  /* Init line */
  _UartInitPort(pDrvCtrl->cpuCommPort, baudRate);

  /* Register VFS driver */
  pDrvCtrl->pVFSDriver = RegisterVFSDriver(pDrvCtrl->kpDevicePath,
                                           pDrvCtrl,
                                           _VFSOpen,
                                           _VFSClose,
                                           _VFSRead,
                                           _VFSWrite,
                                           NULL,
                                           NULL);
  if (pDrvCtrl->pVFSDriver != VFS_DRIVER_INVALID)
  {
    retCode = NO_ERROR;
  }
  else
  {
    retCode = ERR_INVALID_VALUE;
  }

  return retCode;
}

static inline void _UartSetLine(const uint8_t kAttr, const uint16_t kCom)
{
  CPUPortWriteByte(kAttr, SERIAL_LINE_COMMAND_PORT(kCom));
}

static inline void _UartSetBuffer(const uint8_t kAttr, const uint16_t kCom)
{
  CPUPortWriteByte(kAttr, SERIAL_FIFO_COMMAND_PORT(kCom));
}

static inline void _UartSetBaudrate(const E_UARTBaudrate kRate,
                                    const uint16_t       kCom)
{
  CPUPortWriteByte(SERIAL_DLAB_ENABLED, SERIAL_LINE_COMMAND_PORT(kCom));
  CPUPortWriteByte(kRate & 0x00FFU, SERIAL_DATA_PORT(kCom));
  CPUPortWriteByte((kRate >> 8) & 0x00FFU, SERIAL_DATA_PORT_2(kCom));
}

static inline void _UartWrite(const uint16_t kPort, const uint8_t kData)
{
  uint32_t timeout;

  /* Wait for empty transmit */
  timeout = SERIAL_TX_TIMEOUT_SPINS;
  while ((CPUPortReadByte(SERIAL_LINE_STATUS_PORT(kPort)) & SERIAL_LSR_THRE) == 0U &&
         --timeout > 0U)
  {}
  if (timeout == 0U)
  {
    return;
  }

  if (kData == '\n')
  {
    CPUPortWriteByte('\r', kPort);
    timeout = SERIAL_TX_TIMEOUT_SPINS;
    while ((CPUPortReadByte(SERIAL_LINE_STATUS_PORT(kPort)) & SERIAL_LSR_THRE) == 0U &&
           --timeout > 0U)
    {}
    if (timeout == 0U)
    {
      return;
    }
    CPUPortWriteByte('\n', kPort);
  }
  else
  {
    CPUPortWriteByte(kData, kPort);
  }
}

static E_UARTBaudrate _UartGetCanonicalRate(const uint32_t kBaudrate)
{
  if (kBaudrate == 0U || kBaudrate > 115200U)
  {
    return BAUDRATE_115200;
  }
  return (E_UARTBaudrate)(115200U / kBaudrate);
}

static void _UartInitPort(const uint16_t kPort, const E_UARTBaudrate kRate)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sUartLock);

  CPUPortWriteByte(0x00U, SERIAL_DATA_PORT_2(kPort));
  _UartSetBaudrate(kRate, kPort);
  _UartSetLine(SERIAL_DATA_LENGTH_8 |
               SERIAL_STOP_BIT_1    |
               SERIAL_PARITY_NONE   |
               SERIAL_DLAB_DISABLED,
               kPort);
  _UartSetBuffer(0xC0U                  |
                 SERIAL_ENABLE_FIFO     |
                 SERIAL_CLEAR_RECV_FIFO |
                 SERIAL_CLEAR_SEND_FIFO |
                 SERIAL_FIFO_DEPTH_14,
                 kPort);
  /* Assert DTR, RTS, and OUT2 (enables IRQ routing on x86 PCs) */
  CPUPortWriteByte(0x0BU, SERIAL_MODEM_COMMAND_PORT(kPort));

  SpinlockReleaseISR(&sUartLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void* _VFSOpen(void*       pDrvCtrl,
                      const char* kpPath,
                      int         flags,
                      int         mode)
{
  (void)pDrvCtrl;
  (void)mode;
  (void)flags;

  /* The path must be empty */
  if (kpPath == NULL || *kpPath != 0)
  {
    return (void*)-EINVAL;
  }

  /* We don't need a handle, return NULL */
  return NULL;
}

static int32_t _VFSClose(void* pDrvCtrl, void* pHandle)
{
  (void)pDrvCtrl;

  if (pHandle != NULL)
  {
    return -EBADF;
  }

  /* Nothing to do */
  return 0;
}

static ssize_t _VFSWrite(void*       pDrvCtrl,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count)
{
  const uint8_t* pCursor;
  size_t         countSave;
  uint16_t       port;
  uint32_t       intState;

  if (pHandle != NULL || pDrvCtrl == NULL)
  {
    return -EBADF;
  }
  if (kpBuffer == NULL && count > 0U)
  {
    return -EINVAL;
  }

  pCursor = (const uint8_t*)kpBuffer;
  port    = GET_CONTROLLER(pDrvCtrl)->cpuCommPort;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sUartLock);

  /* Output each byte of the buffer */
  countSave = count;
  while (count > 0U)
  {
    _UartWrite(port, *pCursor);
    ++pCursor;
    --count;
  }

  SpinlockReleaseISR(&sUartLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return (ssize_t)(countSave - count);
}

static ssize_t _VFSRead(void*  pDrvCtrl,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count)
{
  (void)pDrvCtrl;
  (void)pBuffer;
  (void)count;
  (void)pHandle;

  /* Not implemented */
  return -ENOSYS;
}

#if OUTPUT_DEBUG_ENABLE

void DebugOutputInit(void)
{
  _UartInitPort(SERIAL_DEBUG_PORT, DEBUG_LOG_UART_RATE);
}

void DebugOutputPutString(const char* kpString)
{
  uint32_t intState;

  if (kpString == NULL)
  {
    return;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sUartLock);

  while (*kpString)
  {
    _UartWrite(SERIAL_DEBUG_PORT, (uint8_t)*kpString);
    ++kpString;
  }

  SpinlockReleaseISR(&sUartLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void DebugOutputPutChar(const char kCharacter)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sUartLock);

  _UartWrite(SERIAL_DEBUG_PORT, (uint8_t)kCharacter);

  SpinlockReleaseISR(&sUartLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}
#endif

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86UARTDriver);

/************************************ EOF *************************************/