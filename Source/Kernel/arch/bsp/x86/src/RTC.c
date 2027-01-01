/*******************************************************************************
 * @file RTC.c
 *
 * @see RTC.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 25/05/2024
 *
 * @version 2.0
 *
 * @brief RTC (Real Time Clock) driver.
 *
 * @details RTC (Real Time Clock) driver. Used as the kernel's time base. Timer
 * source in the kernel. This driver provides basic access to the RTC.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/

/* Included headers */
#include <Panic.h>
#include <errno.h>
#include <X64Cpu.h>
#include <ProcFS.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <IOAPIC.h>
#include <Critical.h>
#include <KernelHeap.h>
#include <Interrupts.h>
#include <TimerManager.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <RTC.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/

/** @brief PROCFS directory path */
#define PROCFS_DIR_PATH "rtc"

/** @brief Initial RTC rate */
#define RTC_INIT_RATE_HZ 2U

/* CMOS registers  */
/** @brief CMOS seconds register id. */
#define CMOS_SECONDS_REGISTER 0x00U
/** @brief CMOS minutes register id. */
#define CMOS_MINUTES_REGISTER 0x02U
/** @brief CMOS hours register id. */
#define CMOS_HOURS_REGISTER   0x04U
/** @brief CMOS day register id. */
#define CMOS_DAY_REGISTER     0x07U
/** @brief CMOS month register id. */
#define CMOS_MONTH_REGISTER   0x08U
/** @brief CMOS year register id. */
#define CMOS_YEAR_REGISTER    0x09U
/** @brief CMOS century register id. */
#define CMOS_CENTURY_REGISTER 0x32U

/* CMOS setings */
/** @brief CMOS RTC enabler bit. */
#define CMOS_ENABLE_RTC 0x40U
/** @brief CMOS A register id. */
#define CMOS_REG_A 0x0AU
/** @brief CMOS B register id. */
#define CMOS_REG_B 0x0BU
/** @brief CMOS C register id. */
#define CMOS_REG_C 0x0CU
/** @brief CMOS A register UIP bit. */
#define CMOS_REG_A_UIP 0x80U

/** @brief RTC IRQ number */
#define RTC_IRQ_NUMBER 8U

/** @brief RTC CPU communication port */
#define RTC_CPU_COMM_PORT 0x70U
/** @brief RTC CPU data port */
#define RTC_CPU_DATA_PORT 0x71U

/** @brief RTC quartz frequency */
#define RTC_QUART_FREQUENCY 32768U
/** @brief RTC frequency low boundary */
#define RTC_FREQUENCY_LOW 2U
/** @brief RTC frequency high boundary */
#define RTC_FREQUENCY_HIGH 8192U

/** @brief Current module name */
#define MODULE_NAME "X86 RTC"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief x86 RTC driver controller. */
typedef struct
{
  /** @brief RTC IRQ number. */
  int16_t irqNumber;
  /** @brief Selected interrupt frequency. */
  uint64_t selectedFrequency;
  /** @brief Keeps track on the RTC enabled state. */
  uint32_t disabledNesting;
  /** @brief Driver's lock */
  T_Spinlock lock;
} S_RTCController;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the RTC to ensure correctness of execution.
 *
 * @details Assert macro used by the RTC to ensure correctness of execution.
 * Due to the critical nature of the RTC, any error generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define RTC_ASSERT(COND, MSG, ERROR) {                    \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/** @brief Cast a pointer to a RTC driver controller */
#define GET_CONTROLLER(PTR) ((S_RTCController*)PTR)

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Reads a value from a CMOS register.
 *
 * @details Reads a value from a CMOS register. This function will read the
 * value from the CMOS register specified by the register parameter.
 *
 * @param[in] kRegister The CMOS register to read from.
 *
 * @return The value read from the CMOS register.
 */
static inline uint8_t _CMOSRead(const uint8_t kRegister);

/**
 * @brief Writes a value to a CMOS register.
 *
 * @details Writes a value to a CMOS register. This function will write the
 * value to the CMOS register specified by the register parameter.
 *
 * @param[in] kRegister The CMOS register to write to.
 * @param[in] kValue The value to write to the CMOS register.
 */
static inline void _CMOSWrite(const uint8_t kRegister, const uint8_t kValue);

/**
 * @brief Converts a BCD value to binary.
 *
 * @details Converts a BCD value to binary. This function will convert the
 * BCD value specified by the bcd parameter to binary.
 *
 * @param[in] kBcd The BCD value to convert.
 *
 * @return The binary value converted from the BCD value.
 */
static inline uint8_t _BCDToBinary(const uint8_t kBcd);

/**
 * @brief Computes the weekday from a date.
 *
 * @details Computes the weekday from a date. This function will compute the
 * weekday from the date specified by the year, month and day parameters.
 *
 * @param[in] year The year of the date.
 * @param[in] month The month of the date.
 * @param[in] day The day of the date.
 *
 * @return The weekday computed from the date.
 */
static uint16_t _ComputeWeekday(uint16_t year, uint16_t month, uint16_t day);

/**
 * @brief Attaches the RTC driver to the system.
 *
 * @details Attaches the RTC driver to the system. This function will initialize
 * the RTC hardware and retreive the RTC parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Initial RTC interrupt handler.
 *
 * @details RTC interrupt handler set at the initialization of the RTC.
 * Dummy routine setting EOI.
 *
 * @return Returns if the scheduler shall be called on return.
 */
static bool _DummyHandler(void);

/**
 * @brief Enables RTC ticks.
 *
 * @details Enables RTC ticks by clearing the RTC's IRQ mask.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _Enable(void* pDrvCtrl);

/**
 * @brief Disables RTC ticks.
 *
 * @details Disables RTC ticks by setting the RTC's IRQ mask.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _Disable(void* pDrvCtrl);

/**
 * @brief Sets the RTC's tick frequency.
 *
 * @details Sets the RTC's tick frequency. The value must be between 2Hz and
 * 8192Hz.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 * @param[in] kFrequency The new frequency to be set to the RTC.
 *
 * @warning The value must be between 2Hz and 8192Hz. The lower boundary RTC
 * frequency will be selected (refer to the code to understand the 14 available
 * frequencies).
 */
static void _SetFrequency(void* pDrvCtrl, const uint64_t kFrequency);

/**
 * @brief Returns the RTC tick frequency in Hz.
 *
 * @details Returns the RTC tick frequency in Hz.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The RTC tick frequency in Hz.
 */
static uint64_t _GetFrequency(void* pDrvCtrl);

/**
 * @brief Sets the RTC tick handler.
 *
 * @details Sets the RTC tick handler. This function will be called at each RTC
 * tick received.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 * @param[in] handler The handler of the RTC interrupt.
 *
 * @return The success state or the error code.
 */
static E_Return _SetHandler(void* pDrvCtrl, T_InterruptHandler handler);

/**
 * @brief Removes the RTC tick handler.
 *
 * @details Removes the RTC tick handler.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The success state or the error code.
 */
static E_Return _RemoveHandler(void* pDrvCtrl);

/**
 * @brief Returns the current date.
 *
 * @details Returns the current date in RTC date format.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The current date in in RTC date format
 */
static S_Date _GetDate(void* pDrvCtrl);

/**
 * @brief Returns the current daytime in seconds.
 *
 * @details Returns the current daytime in seconds.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The current daytime in seconds.
 */
static S_DayTime _GetDaytime(void* pDrvCtrl);

/**
 * @brief Updates the system's time and date.
 *
 * @details Updates the system's time and date. This function also reads the
 * CMOS registers. By doing that, the RTC registers are cleaned and the RTC able
 * to interrupt the CPU again.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 * @param[out] pDate The date to update.
 * @param[out] pTime The time to update.
 *
 * @warning You MUST call that function in every RTC handler or the RTC will
 * never raise interrupt again.
 */
static void _UpdateTime(void* pDrvCtrl, S_Date* pDate, S_DayTime* pTime);

/**
 * @brief Sends EOI to RTC itself.
 *
 * @details Sends EOI to RTC itself. The RTC requires to acknoledge its
 * interrupts otherwise, no further interrupt is generated.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _AcknowledgeInt(void* pDrvCtrl);

/**
 * @brief Opens the ProcFS main entry.
 *
 * @details Opens the ProcFS main entry. This function will open the
 * ProcFS main entry and return a pointer to the file handle. The file handle
 * will be used to read the information from the kernel.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] kpPath The path to the ProcFS entry.
 * @param[in] flags The flags for opening the file.
 * @param[in] mode The mode for opening the file.
 *
 * @return The pointer to the file handle or a negative error code in case of
 * error.
 */
static void* _ProcFSOpen(void*       pDriverData,
                         const char* kpPath,
                         int32_t     flags,
                         int32_t     mode);

/**
 * @brief Closes the ProcFS main entry.
 *
 * @details Closes the ProcFS main entry. This function will close the
 * ProcFS main entry and free the resources used by the entry.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 *
 * @return The success state or the error code.
 */
static int32_t _ProcFSClose(void* pDriverData, void* pFileHandle);

/**
 * @brief Read the ProcFS main entry.
 *
 * @details Read the ProcFS main entry. This function will read the
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSRead(void*  pDriverData,
                           void*  pFileHandle,
                           void*  pBuffer,
                           size_t count);

/**
 * @brief Creates the ProcFS entry for the driver.
 *
 * @details Creates the ProcFS entry for the driver. This function will
 * create the ProcFS entry for the driver and register it in the ProcFS.
 * The entry will be used to read the information from the kernel. The
 * entry will be created in the /proc/rtc directory.
 *
 * @return The success state or the error code.
 */
static E_Return _CreateProcFSEntry(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief RTC driver instance. */
static S_LayerDriver  sX86RTCDriver =
{
  .pName         = "X86 RTC Driver",
  .pDescription  = "X86 Real Time Clock Driver for roOs",
  .pVersion      = "2.0",
  .layer         = 2,
  .pDriverAttach = _Attach
};

/** @brief ProcFS entry for the RTC driver  */
static S_ProcFSDirEntry* spProcFSEntry = NULL;

/** @brief PROCFS operations */
static S_ProcFSFileOperations sProcFSOps =
{
  .pOpen    = _ProcFSOpen,
  .pClose   = _ProcFSClose,
  .pRead    = _ProcFSRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief RTC driver control structure */
static S_RTCController* spDrvCtrl = NULL;

/** @brief Month table for weekday computation */
static const uint8_t skMonthTable[12] =
{
  0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static inline uint8_t _CMOSRead(const uint8_t kRegister)
{
  CPUPortWriteByte(kRegister & 0x7F, RTC_CPU_COMM_PORT);
  return CPUPortReadByte(RTC_CPU_DATA_PORT);
}

static inline void _CMOSWrite(const uint8_t kRegister, const uint8_t kValue)
{
  CPUPortWriteByte(kRegister & 0x7F, RTC_CPU_COMM_PORT);
  CPUPortWriteByte(kValue, RTC_CPU_DATA_PORT);
}

static inline uint8_t _BCDToBinary(const uint8_t kBcd)
{
  return (uint8_t)((kBcd & 0x0F) + ((kBcd >> 4) * 10));
}

static uint16_t _ComputeWeekday(uint16_t year, uint16_t month, uint16_t day)
{
  if (month < 1 || month > 12)
  {
    return 1;
  }
  if (month < 3)
  {
    --year;
  }
  /* 1 = Sunday .. 7 = Saturday */
  return (uint16_t)((year + year / 4 - year / 100 + year / 400 +
                     skMonthTable[month - 1] + day) % 7 + 1);
}

static E_Return _Attach(void)
{
  E_Return       retCode;
  uint8_t        prevOred;
  S_KernelTimer* pTimerDrv;
  E_Return       error;

  if (spDrvCtrl == NULL)
  {
    /* Init structures */
    spDrvCtrl = KMallocNoFree(sizeof(S_RTCController));
    RTC_ASSERT(spDrvCtrl != NULL,
               "Failed to allocate RTC driver controller",
               ERR_NO_MEMORY);
    memset(spDrvCtrl, 0, sizeof(S_RTCController));
    SPINLOCK_INIT(spDrvCtrl->lock);

    pTimerDrv = KMallocNoFree(sizeof(S_KernelTimer));
    RTC_ASSERT(pTimerDrv != NULL,
               "Failed to allocate RTC driver timer",
               ERR_NO_MEMORY);
    memset(pTimerDrv, 0, sizeof(S_KernelTimer));

    pTimerDrv->pGetFrequency  = _GetFrequency;
    pTimerDrv->pGetDate       = _GetDate;
    pTimerDrv->pGetDaytime    = _GetDaytime;
    pTimerDrv->pEnable        = _Enable;
    pTimerDrv->pDisable       = _Disable;
    pTimerDrv->pSetHandler    = _SetHandler;
    pTimerDrv->pRemoveHandler = _RemoveHandler;
    pTimerDrv->pTickManager   = _AcknowledgeInt;
    pTimerDrv->pDriverCtrl    = spDrvCtrl;

    spDrvCtrl->irqNumber = AllocateInterruptLine();
    RTC_ASSERT(spDrvCtrl->irqNumber >= 0,
               "Failed to allocate interrupt line.",
               ERR_EXCEEDED_LIMIT);
    spDrvCtrl->selectedFrequency = RTC_INIT_RATE_HZ;

    /* Init system times */
    spDrvCtrl->disabledNesting = 1;

    /* Enable RTC */
    prevOred = _CMOSRead(CMOS_REG_B);
    _CMOSWrite(CMOS_REG_B, prevOred | CMOS_ENABLE_RTC);

    /* Set RTC frequency */
    _SetFrequency(spDrvCtrl, spDrvCtrl->selectedFrequency);

    /* Just dummy read register C to unlock interrupt */
    _AcknowledgeInt(spDrvCtrl);

    error = TimeManagerAddTimer(pTimerDrv, RTC_TIMER);
    RTC_ASSERT(error == NO_ERROR,
               "Failed to register the RTC driver in the timer manager",
               error);

    /* Register the ProcFS driver */
    retCode = _CreateProcFSEntry();
    RTC_ASSERT(retCode == NO_ERROR,
               "Failed to create ProcFS entry",
               retCode);

    _Enable(spDrvCtrl);
    _AcknowledgeInt(spDrvCtrl);
  }
  else
  {
    retCode = ERR_UNAUTHORIZED_ACTION;
  }

  return retCode;
}

static bool _DummyHandler(void)
{
  _AcknowledgeInt(spDrvCtrl);
  return false;
}

static void _Enable(void* pDrvCtrl)
{
  S_RTCController* pRtcCtrl;
  uint32_t         intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pRtcCtrl->lock);

  if (pRtcCtrl->disabledNesting > 0)
  {
    --pRtcCtrl->disabledNesting;
  }

  if (pRtcCtrl->disabledNesting == 0 && pRtcCtrl->selectedFrequency != 0)
  {
    IOAPICSetupIRQ(RTC_IRQ_NUMBER,
                   pRtcCtrl->irqNumber,
                   0,
                   IOAPIC_TRIGGER_MODE_EDGE,
                   IOAPIC_POLARITY_HIGH);
  }

  SpinlockReleaseISR(&pRtcCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _Disable(void* pDrvCtrl)
{
  S_RTCController* pRtcCtrl;
  uint32_t         intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pRtcCtrl->lock);

  if (pRtcCtrl->disabledNesting < UINT32_MAX)
  {
    ++pRtcCtrl->disabledNesting;
  }

  IOAPICDisableIRQ(RTC_IRQ_NUMBER);

  SpinlockReleaseISR(&pRtcCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _SetFrequency(void* pDrvCtrl, const uint64_t kFrequency)
{
  uint32_t         prevRate;
  uint32_t         rate;
  S_RTCController* pRtcCtrl;
  uint32_t         intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  if (kFrequency >= RTC_FREQUENCY_LOW && kFrequency <= RTC_FREQUENCY_HIGH)
  {
    /* Choose the closest rate to the frequency */
    if (kFrequency < 4)
    {
      rate = 15;
    }
    else if (kFrequency < 8)
    {
      rate = 14;
    }
    else if (kFrequency < 16)
    {
      rate = 13;
    }
    else if (kFrequency < 32)
    {
      rate = 12;
    }
    else if (kFrequency < 64)
    {
      rate = 11;
    }
    else if (kFrequency < 128)
    {
      rate = 10;
    }
    else if (kFrequency < 256)
    {
      rate = 9;
    }
    else if (kFrequency < 512)
    {
      rate = 8;
    }
    else if (kFrequency < 1024)
    {
      rate = 7;
    }
    else if (kFrequency < 2048)
    {
      rate = 6;
    }
    else if (kFrequency < 4096)
    {
      rate = 5;
    }
    else if (kFrequency < 8192)
    {
      rate = 4;
    }
    else
    {
      rate = 3;
    }

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&pRtcCtrl->lock);

    prevRate = _CMOSRead(CMOS_REG_A);
    _CMOSWrite(CMOS_REG_A, (prevRate & 0xF0) | (uint8_t)rate);

    pRtcCtrl->selectedFrequency = (RTC_QUART_FREQUENCY >> (rate - 1));

    SpinlockReleaseISR(&pRtcCtrl->lock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

static uint64_t _GetFrequency(void* pDrvCtrl)
{
  S_RTCController* pRtcCtrl;
  uint64_t         freq;
  uint32_t         intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pRtcCtrl->lock);

  freq = pRtcCtrl->selectedFrequency;

  SpinlockReleaseISR(&pRtcCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return freq;
}

static E_Return _SetHandler(void* pDrvCtrl, T_InterruptHandler handler)
{
  E_Return         err;
  S_RTCController* pRtcCtrl;
  uint32_t         intState;


  if (handler != NULL)
  {
    pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&pRtcCtrl->lock);

    err = InterruptRegister(pRtcCtrl->irqNumber, handler);

    SpinlockReleaseISR(&pRtcCtrl->lock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
  else
  {
    err = ERR_INVALID_PARAMETER;
  }

  return err;
}

static E_Return _RemoveHandler(void* pDrvCtrl)
{
  return _SetHandler(pDrvCtrl, _DummyHandler);
}

static S_DayTime _GetDaytime(void* pDrvCtrl)
{
  S_DayTime retTime;
  S_Date    retDate;

  _UpdateTime(pDrvCtrl, &retDate, &retTime);
  return retTime;
}

static S_Date _GetDate(void* pDrvCtrl)
{
  S_DayTime retTime;
  S_Date    retDate;

  _UpdateTime(pDrvCtrl, &retDate, &retTime);
  return retDate;
}

static void _UpdateTime(void* pDrvCtrl, S_Date* pDate, S_DayTime* pTime)
{
  S_RTCController* pRtcCtrl;
  uint8_t         sec0;
  uint8_t         min0;
  uint8_t         hr0;
  uint8_t         day0;
  uint8_t         mon0;
  uint8_t         yr0;
  uint8_t         cen0;
  uint8_t         sec1;
  uint8_t         min1;
  uint8_t         hr1;
  uint8_t         day1;
  uint8_t         mon1;
  uint8_t         yr1;
  uint8_t         cen1;
  uint8_t         regB;
  uint32_t        spins;
  uint32_t        retries;
  uint32_t        intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pRtcCtrl->lock);

  /* Read twice when UIP == 0 until two snapshots match */
  retries = 5;
  do
  {
    spins = 100000;
    while ((_CMOSRead(CMOS_REG_A) & CMOS_REG_A_UIP) != 0 && --spins > 0)
    {
    }

    sec0 = _CMOSRead(CMOS_SECONDS_REGISTER);
    min0 = _CMOSRead(CMOS_MINUTES_REGISTER);
    hr0  = _CMOSRead(CMOS_HOURS_REGISTER);
    day0 = _CMOSRead(CMOS_DAY_REGISTER);
    mon0 = _CMOSRead(CMOS_MONTH_REGISTER);
    yr0  = _CMOSRead(CMOS_YEAR_REGISTER);
    cen0 = (CMOS_CENTURY_REGISTER != 0) ? _CMOSRead(CMOS_CENTURY_REGISTER) : 0;

    spins = 100000;
    while ((_CMOSRead(CMOS_REG_A) & CMOS_REG_A_UIP) != 0 && --spins > 0)
    {
    }

    sec1 = _CMOSRead(CMOS_SECONDS_REGISTER);
    min1 = _CMOSRead(CMOS_MINUTES_REGISTER);
    hr1  = _CMOSRead(CMOS_HOURS_REGISTER);
    day1 = _CMOSRead(CMOS_DAY_REGISTER);
    mon1 = _CMOSRead(CMOS_MONTH_REGISTER);
    yr1  = _CMOSRead(CMOS_YEAR_REGISTER);
    cen1 = (CMOS_CENTURY_REGISTER != 0) ? _CMOSRead(CMOS_CENTURY_REGISTER) : 0;
  } while ((sec0 != sec1 || min0 != min1 || hr0 != hr1 ||
            day0 != day1 || mon0 != mon1 || yr0 != yr1 || cen0 != cen1) &&
           --retries > 0);

  regB = _CMOSRead(CMOS_REG_B);

  SpinlockReleaseISR(&pRtcCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  pTime->seconds = sec0;
  pTime->minutes = min0;
  pTime->hours   = hr0;
  pDate->day     = day0;
  pDate->month   = mon0;
  pDate->year    = yr0;

  /* Convert BCD to binary if BCD mode is active (Reg B bit 2 == 0) */
  if ((regB & 0x04) == 0)
  {
    pTime->seconds = _BCDToBinary(pTime->seconds);
    pTime->minutes = _BCDToBinary(pTime->minutes);
    pTime->hours   = (uint8_t)(_BCDToBinary(pTime->hours & 0x7F) |
                               (pTime->hours & 0x80));
    pDate->day     = _BCDToBinary((uint8_t)pDate->day);
    pDate->month   = _BCDToBinary((uint8_t)pDate->month);
    pDate->year    = _BCDToBinary((uint8_t)pDate->year);
    cen0           = _BCDToBinary(cen0);
  }

  /* Convert 12-hour format to 24-hour format if Reg B bit 1 == 0 */
  if ((regB & 0x02) == 0)
  {
    uint8_t isPM = (pTime->hours & 0x80) != 0;
    uint8_t h12  = pTime->hours & 0x7F;
    if (isPM != 0)
    {
      pTime->hours = (h12 == 12) ? 12 : (uint8_t)((h12 + 12) % 24);
    }
    else
    {
      pTime->hours = (h12 == 12) ? 0 : h12;
    }
  }

  /* Apply century with fallback if CMOS century register is unimplemented */
  if (CMOS_CENTURY_REGISTER != 0 && cen0 >= 19 && cen0 <= 21)
  {
    pDate->year += (uint16_t)cen0 * 100;
  }
  else
  {
    pDate->year += 2000;
  }

  pDate->weekday = _ComputeWeekday(pDate->year, pDate->month, pDate->day);
}

static void _AcknowledgeInt(void* pDrvCtrl)
{
  S_RTCController* pRtcCtrl;
  uint32_t        intState;

  pRtcCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pRtcCtrl->lock);

  /* Reading Register C clears pending RTC interrupt flags */
  (void)_CMOSRead(CMOS_REG_C);
  InterruptSetEOI(pRtcCtrl->irqNumber);

  SpinlockReleaseISR(&pRtcCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void* _ProcFSOpen(void*       pDriverData,
                         const char* kpPath,
                         int32_t     flags,
                         int32_t     mode)
{
  size_t* pHandle;

  (void)pDriverData;
  (void)mode;
  if (flags == O_RDONLY && *kpPath == 0)
  {
    pHandle = KMallocUser(sizeof(size_t), NULL);
    if (pHandle != NULL)
    {
      *pHandle = 0;
    }
    else
    {
      pHandle = (void*)-ENOMEM;
    }
  }
  else
  {
    pHandle = (void*)-EINVAL;
  }

  return pHandle;
}

static int32_t _ProcFSClose(void* pDriverData, void* pFileHandle)
{
  int32_t retCode;

  (void)pDriverData;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    KFreeUser(pFileHandle, NULL);
    retCode = 0;
  }
  else
  {
    retCode = -EBADF;
  }

  return retCode;
}

static ssize_t _ProcFSRead(void*  pDriverData,
                           void*  pFileHandle,
                           void*  pBuffer,
                           size_t count)
{
  int32_t   retCode;
  char      tempBuffer[128];
  size_t    size;
  ssize_t   written;
  size_t    offset;
  size_t    toWrite;
  size_t*   pBufferOffset;
  size_t    bufferOffset;
  S_DayTime retTime;
  S_Date    retDate;
  uint8_t*  pOut;

  (void)pDriverData;

  if ((uintptr_t)pFileHandle == 0 || (uintptr_t)pFileHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pBuffer != NULL)
  {
    retCode = 0;
    pBufferOffset = (size_t*)pFileHandle;
    bufferOffset = *pBufferOffset;
    pOut = (uint8_t*)pBuffer;

    /* Generate CPU info */
    size = snprintf(tempBuffer,
                    sizeof(tempBuffer),
                    "Ports 0x%x (Comm) 0x%x (Data)\n"
                    "IRQ Identifier: %d\n"
                    "Quartz Frequency: %u Hz\n",
                    RTC_CPU_COMM_PORT,
                    RTC_CPU_DATA_PORT,
                    spDrvCtrl->irqNumber,
                    RTC_QUART_FREQUENCY);

    if (size >= sizeof(tempBuffer))
    {
      size = sizeof(tempBuffer) - 1U;
    }
    written = size - bufferOffset;

    if (written > 0)
    {
      offset  = size - written;
      toWrite = MIN(written, (ssize_t)count);
      memcpy(pOut, tempBuffer + offset, toWrite);
      *pBufferOffset += toWrite;
      pOut           += toWrite;
      retCode        += toWrite;
      count          -= toWrite;
      bufferOffset   = 0;
    }
    else
    {
      bufferOffset -= size;
    }

    if (count > 0)
    {
      size = snprintf(tempBuffer,
                      sizeof(tempBuffer),
                      "Interrupt Frequency: %llu Hz\n"
                      "Frequency Range: [%u; %u]\n"
                      "Nesting: %u\n",
                      spDrvCtrl->selectedFrequency,
                      RTC_FREQUENCY_LOW,
                      RTC_FREQUENCY_HIGH,
                      spDrvCtrl->disabledNesting);

      if (size >= sizeof(tempBuffer))
      {
        size = sizeof(tempBuffer) - 1U;
      }
      written = size - bufferOffset;

      if (written > 0)
      {
        offset  = size - written;
        toWrite = MIN(written, (ssize_t)count);
        memcpy(pOut, tempBuffer + offset, toWrite);
        *pBufferOffset += toWrite;
        pOut           += toWrite;
        retCode        += toWrite;
        count          -= toWrite;
        bufferOffset   = 0;
      }
      else
      {
        bufferOffset -= size;
      }

      if (count > 0)
      {

        _UpdateTime(spDrvCtrl, &retDate, &retTime);

        size = snprintf(tempBuffer,
                        sizeof(tempBuffer),
                        "%d:%d:%d %d/%d/%d",
                        retTime.hours,
                        retTime.minutes,
                        retTime.seconds,
                        retDate.day,
                        retDate.month,
                        retDate.year);

         if (size >= sizeof(tempBuffer))
        {
          size = sizeof(tempBuffer) - 1U;
        }
        written = size - bufferOffset;

        if (written > 0)
        {
          offset  = size - written;
          toWrite = MIN(written, (ssize_t)count);
          memcpy(pOut, tempBuffer + offset, toWrite);
          *pBufferOffset += toWrite;
          retCode        += toWrite;
          count          -= toWrite;
          bufferOffset   = 0;
        }
        else
        {
          bufferOffset -= size;
        }
      }
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;
}

static E_Return _CreateProcFSEntry(void)
{
  E_Return retCode;

  /* Create the entry */
  retCode = ProcFSCreateEntry(PROCFS_DIR_PATH,
                              0444,
                              NULL,
                              &sProcFSOps,
                              NULL,
                              &spProcFSEntry);
  return retCode;
}


/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86RTCDriver);

/************************************ EOF *************************************/