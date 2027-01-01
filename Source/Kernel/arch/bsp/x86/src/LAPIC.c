/*******************************************************************************
 * @file LAPIC.c
 *
 * @see LAPIC.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 06/06/2024
 *
 * @version 2.0
 *
 * @brief Local APIC (Advanced programmable interrupt controller) driver.
 *
 * @details Local APIC (Advanced programmable interrupt controller) driver.
 * Manages x86 IRQs from the IO-APIC. IPI (inter processor interrupt) are also
 * possible thanks to the driver.
 * Manages  the X86 LAPIC timer using the LAPIC driver. The LAPIC timer can be
 * used for main timer or auxiliary timer.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <TSC.h>
#include <MMIO.h>
#include <ACPI.h>
#include <Panic.h>
#include <CPUID.h>
#include <errno.h>
#include <X64Cpu.h>
#include <stdlib.h>
#include <stdint.h>
#include <Memory.h>
#include <ProcFS.h>
#include <KernelHeap.h>
#include <KernelQueue.h>
#include <KernelError.h>
#include <TimerManager.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <LAPIC.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief PROCFS directory path */
#define PROCFS_DIR_PATH "lapic"
/** @brief PROCFS entry path */
#define PROCFS_ENTRY_PATH "info"
/** @brief PROCFS directory path for timers */
#define PROCFS_TIMER_DIR_PATH "timers"
/** @brief PROCFS string length */
#define PROCFS_STRING_LENGTH 256

/** @brief LAPIC Timer divider value : 1. */
#define LAPICT_DIVIDER_1 0xBU
/** @brief LAPIC Timer divider value : 2. */
#define LAPICT_DIVIDER_2 0x0U
/** @brief LAPIC Timer divider value : 4. */
#define LAPICT_DIVIDER_4 0x1U
/** @brief LAPIC Timer divider value : 8. */
#define LAPICT_DIVIDER_8 0x2U
/** @brief LAPIC Timer divider value : 16. */
#define LAPICT_DIVIDER_16 0x3U
/** @brief LAPIC Timer divider value : 32. */
#define LAPICT_DIVIDER_32 0x8U
/** @brief LAPIC Timer divider value : 64. */
#define LAPICT_DIVIDER_64 0x9U
/** @brief LAPIC Timer divider value : 128. */
#define LAPICT_DIVIDER_128 0xAU

/** @brief LAPIC Timer mode flag: periodic. */
#define LAPIC_TIMER_MODE_PERIODIC 0x20000U

/** @brief LAPIC Timer vector interrupt mask. */
#define LAPIC_LVT_INT_MASKED 0x10000U

/** @brief Calibration time in NS: 10ms */
#define LAPICT_CALIBRATION_DELAY 10000000U

/** @brief LAPIC ID register's offset. */
#define LAPIC_ID 0x0020U
/** @brief LAPIC version register's offset. */
#define LAPIC_VER 0x0030U
/** @brief LAPIC trask priority register's offset. */
#define LAPIC_TPR 0x0080U
/** @brief LAPIC arbitration policy register's offset. */
#define LAPIC_APR 0x0090U
/** @brief LAPIC processor priority register's offset. */
#define LAPIC_PPR 0x00A0U
/** @brief LAPIC EOI register's offset. */
#define LAPIC_EOI 0x00B0U
/** @brief LAPIC remote read register's offset. */
#define LAPIC_RRD 0x00C0U
/** @brief LAPIC logical destination register's offset. */
#define LAPIC_LDR 0x00D0U
/** @brief LAPIC destination format register's offset. */
#define LAPIC_DFR 0x00E0U
/** @brief LAPIC Spurious interrupt vector register's offset. */
#define LAPIC_SVR 0x00F0U
/** @brief LAPIC in service register's offset. */
#define LAPIC_ISR 0x0100U
/** @brief LAPIC trigger mode register's offset. */
#define LAPIC_TMR 0x0180U
/** @brief LAPIC interrupt request register's offset. */
#define LAPIC_IRR 0x0200U
/** @brief LAPIC error status register's offset. */
#define LAPIC_ESR 0x0280U
/** @brief LAPIC interrupt command (low) register's offset. */
#define LAPIC_ICRLO 0x0300U
/** @brief LAPIC interrupt command (high) register's offset. */
#define LAPIC_ICRHI 0x0310U
/** @brief LAPIC local vector table timer register's offset. */
#define LAPIC_TIMER 0x0320U
/** @brief LAPIC local vector table thermal sensor register's offset. */
#define LAPIC_THERMAL 0x0330U
/** @brief LAPIC local vector table PMC register's offset. */
#define LAPIC_PERF 0x0340U
/** @brief LAPIC local vector table lint0 register's offset. */
#define LAPIC_LINT0 0x0350U
/** @brief LAPIC local vector table lint1 register's offset. */
#define LAPIC_LINT1 0x0360U
/** @brief LAPIC local vector table error register's offset. */
#define LAPIC_ERROR 0x0370U
/** @brief LAPIC timer initial count register's offset. */
#define LAPIC_TICR 0x0380U
/** @brief LAPIC timer current count register's offset. */
#define LAPIC_TCCR 0x0390U
/** @brief LAPIC timer divide configuration register's offset. */
#define LAPIC_TDCR 0x03E0U

/** @brief LAPIC delivery mode fixed. */
#define ICR_FIXED 0x00000000U
/** @brief LAPIC delivery mode lowest priority. */
#define ICR_LOWEST 0x00000100U
/** @brief LAPIC delivery mode SMI. */
#define ICR_SMI 0x00000200U
/** @brief LAPIC delivery mode NMI. */
#define ICR_NMI 0x00000400U
/** @brief LAPIC delivery mode init IPI. */
#define ICR_INIT 0x00000500U
/** @brief LAPIC delivery mode startup IPI. */
#define ICR_STARTUP 0x00000600U
/** @brief LAPIC delivery mode external. */
#define ICR_EXTERNAL 0x00000700u

/** @brief LAPIC destination mode physical. */
#define ICR_PHYSICAL 0x00000000U
/** @brief LAPIC destination mode logical. */
#define ICR_LOGICAL 0x00000800U

/** @brief LAPIC Delivery status idle. */
#define ICR_IDLE 0x00000000U
/** @brief LAPIC Delivery status pending. */
#define ICR_SEND_PENDING 0x00001000U

/** @brief LAPIC Level deassert enable flag. */
#define ICR_DEASSERT 0x00000000U
/** @brief LAPIC Level deassert disable flag. */
#define ICR_ASSERT 0x00004000U

/** @brief LAPIC trigger mode edge. */
#define ICR_EDGE 0x00000000U
/** @brief LAPIC trigger mode level. */
#define ICR_LEVEL 0x00008000U

/** @brief LAPIC destination shorthand none. */
#define ICR_NO_SHORTHAND 0x00000000U
/** @brief LAPIC destination shorthand self only. */
#define ICR_SELF 0x00040000U
/** @brief LAPIC destination shorthand all and self. */
#define ICR_ALL_INCLUDING_SELF 0x00080000U
/** @brief LAPIC destination shorthand all but self. */
#define ICR_ALL_EXCLUDING_SELF 0x000C0000U

/** @brief LAPIC destination flag shift. */
#define ICR_DESTINATION_SHIFT 24U

/** @brief LAPIC DFR value for Cluster Logical Destination Model */
#define LAPIC_DFR_CLUSTER_MODEL 0x0FFFFFFFU
/** @brief LAPIC Cluster Logical Mode shift for the 4-bit Cluster ID */
#define LAPIC_CLUSTER_ID_SHIFT 4U
/** @brief Maximum CPUs per cluster in Cluster Logical Mode */
#define LAPIC_CLUSTER_MAX_CPUS 4U
/** @brief Maximum supported CPUs in Cluster Logical Mode */
#define LAPIC_CLUSTER_MODE_MAX_TOTAL_CPUS 60U

/** @brief IA32_APIC_BASE MSR address */
#define MSR_IA32_APIC_BASE 0x0000001BU
/** @brief IA32_APIC_BASE x2APIC enable bit (bit 10) */
#define MSR_IA32_APIC_BASE_X2APIC (1ULL << 10)
/** @brief IA32_APIC_BASE global APIC enable bit (bit 11) */
#define MSR_IA32_APIC_BASE_ENABLE (1ULL << 11)
/** @brief Base MSR address for x2APIC registers */
#define X2APIC_MSR_BASE 0x00000800U
/** @brief Convert MMIO register offset to x2APIC MSR address */
#define X2APIC_REG_TO_MSR(REG) (X2APIC_MSR_BASE + ((REG) >> 4U))
/** @brief CPUID Leaf 1 ECX bit 21: x2APIC support */
#define CPUID_FEAT_ECX_X2APIC (1U << 21)

/** @brief Delay between INIT and STARTUP IPI in NS (10ms) */
#define LAPIC_CPU_INIT_DELAY_NS 10000000ULL

/** @brief Delay between two STARTUP IPI in NS (200us) */
#define LAPIC_CPU_STARTUP_DELAY_NS 200000U

/** @brief Delay between the STARTUP IPI and waiting for the core to be booted. */
#define LAPIC_CPU_STARTUP_WAIT_DELAY_NS 10000000ULL

/** @brief Defines the LAPIC memory size */
#define LAPIC_MEMORY_SIZE 0x1000U

/** @brief Defines the number of times the CPU startup IPI is retried */
#define LAPIC_CPU_STARTUP_RETRIES 5U

/** @brief Defines the LAPIC timer frequency in HZ */
#define LAPIC_TIMER_FREQUENCY_HZ CONFIG_SCHEDULER_TICK_FREQUENCY_HZ

/** @brief Current module name */
#define MODULE_NAME "X86 LAPIC"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Local APIC hardware operations vtable. */
typedef struct
{
  /**
   * @brief Reads a 32-bit LAPIC register.
   *
   * @details Reads a 32-bit LAPIC register. The register is specified by its
   * offset from the LAPIC base address.
   *
   * @param[in] kRegister The offset of the LAPIC register to read.
   *
   * @return The value of the LAPIC register is returned.
   */
  uint32_t (*pRead)(const uint32_t kRegister);


  /**
   * @brief Writes a 32-bit LAPIC register
   *
   * @details Writes a 32-bit LAPIC register. The register is specified by its
   * offset from the LAPIC base address.
   *
   * @param[in] kRegister The offset of the LAPIC register to write.
   * @param[in] kVal The value to write to the LAPIC register.
   */
  void (*pWrite)(const uint32_t kRegister, const uint32_t kVal);

  /**
   * @brief Sends a physical-mode IPI (or INIT/SIPI) to a 32-bit APIC ID.
   *
   * @details Sends a physical-mode IPI (or INIT/SIPI) to a 32-bit APIC ID.
   *
   * @param[in] kLAPICId The 32-bit APIC ID to send the IPI to.
   * @param[in] kIcrLow The value to write to the ICR low register.
   */
  void (*pSendIPI)(const uint32_t kLAPICId, const uint32_t kIcrLow);

  /**
   * @brief Returns the current CPU's 32-bit Local APIC ID
   *
   * @details Returns the current CPU's 32-bit Local APIC ID.
   *
   * @return The 32-bit Local APIC ID of the current CPU.
   */
  uint32_t (*pGetId)(void);
} S_LAPICOps;

/** @brief x86 LAPIC driver controller. */
typedef struct S_LAPICController
{
  /** @brief LAPIC base physical address */
  uintptr_t baseAddr;
  /** @brief LAPIC memory mapping size */
  size_t mappingSize;
  /** @brief CPU's spurious interrupt line */
  uint32_t spuriousIntLine;
  /** @brief True if x2APIC MSR mode is active */
  bool isX2APIC;
  /** @brief Active register/IPI operations vtable */
  const S_LAPICOps* kpOps;
  /** @brief List of present LAPICs from the ACPI. */
  const S_LAPICNode* pLAPICList;
} S_LAPICController;

/** @brief x86 LAPIC Timer driver controller. */
typedef struct
{
  /** @brief LAPIC Timer interrupt number. */
  uint8_t interruptNumber;
  /** @brief LAPIC Timer internal frequency. One per CPU */
  uint64_t* pInternalFrequency;
  /** @brief Selected interrupt frequency. */
  uint64_t selectedFrequency;
  /** @brief Bus frequency divider. */
  uint32_t divider;
  /** @brief Keeps track on the LAPIC Timer enabled state. One per CPU */
  uint32_t* pDisabledNesting;
  /** @brief LAPIC base addresss */
  uintptr_t lapicBaseAddress;
} S_LAPICTimerController;

/** @brief Structure for handling LAPIC timer entries in the proc filesystem. */
typedef struct
{
  /** @brief CPU identifier */
  uint32_t cpuId;
  /** @brief Current offset in the entry */
  size_t offset;
  /** @brief Type of the entry */
  uint32_t type;
} S_LAPICTimerProcFSHandle;


/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the LAPIC to ensure correctness of execution.
 *
 * @details Assert macro used by the LAPIC to ensure correctness of execution.
 * Due to the critical nature of the LAPIC, any error generates a kernel
 * panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define LAPIC_ASSERT(COND, MSG, ERROR) {                \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);       \
  }                                                     \
}

/**
 * @brief Sets the value for a STARTUP IPI of the startup code.
 *
 * @details Sets the value for a STARTUP IPI of the startup code. The startup
 * IPI send the startup code address on a 4k page boundary. Thus we only send
 * the page ID.
 */
#define LAPIC_STARTUP_ADDR(ADDR) ((((uintptr_t)(ADDR)) >> 12) & 0xFFU)

/** @brief Cast a pointer to a LAPIC timer driver controller */
#define GET_CONTROLLER(PTR) ((S_LAPICTimerController*)PTR)

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Attaches the LAPIC driver to the system.
 *
 * @details Attaches the LAPIC driver to the system. This function will
 * initialize the LAPIC hardware and retreive the LAPIC parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Reads into the LAPIC controller memory.
 *
 * @details Reads into the LAPIC controller memory.
 *
 * @param[in] kRegister The register to read.
 *
 * @return The value contained in the register.
 */
static inline uint32_t _Read(const uint32_t kRegister);

/**
 * @brief Writes to the LAPIC controller memory.
 *
 * @details Writes to the LAPIC controller memory.
 *
 * @param[in] kRegister The register to write.
 * @param[in] kVal The value to write to the register.
 */
static inline void _Write(const uint32_t kRegister, const uint32_t kVal);

/**
 * @brief Configures xAPIC Cluster Logical Destination Mode for a CPU.
 *
 * @details Programs DFR and sets a unique (cluster, local bit) ID in LDR.
 *
 * @param[in] kCpuId The logical CPU identifier (0..59).
 */
static void _SetXAPICClusterLogicalId(const uint32_t kCpuId);

/**
 * @brief Detects if the system has X2APIC support.
 *
 * @details Detects if the system has X2APIC support.
 *
 * @return True if X2APIC is supported, false otherwise.
 */
static bool _DetectX2APIC(void);

/**
 * @brief Enables X2APIC on the current core.
 *
 * @details Enables X2APIC on the current core. This function will enable
 * X2APIC mode on the current core by setting the appropriate bit in the
 * IA32_APIC_BASE MSR.
 */
static void _EnableX2APICOnCurrentCore(void);

/**
 * @brief Reads a LAPIC register using MMIO.
 *
 * @details Reads a LAPIC register using MMIO. This function will read the
 * value of the specified LAPIC register using memory-mapped I/O.
 *
 * @param[in] kRegister The register to read.
 *
 * @return The value contained in the register.
 */
static uint32_t _MMIOReadReg(const uint32_t kRegister);

/**
 * @brief Writes a value to a LAPIC register using MMIO.
 *
 * @details Writes a value to a LAPIC register using MMIO. This function will
 * write the specified value to the specified LAPIC register using
 * memory-mapped I/O.
 *
 * @param[in] kRegister The register to write.
 * @param[in] kVal The value to write to the register.
 */
static void _MMIOWriteReg(const uint32_t kRegister, const uint32_t kVal);

/**
 * @brief Sends an IPI to a CPU given its LAPIC id using MMIO.
 *
 * @details Sends an IPI to a CPU given its LAPIC id using MMIO. This function
 * will send an IPI to the specified CPU using memory-mapped I/O.
 *
 * @param[in] kLAPICId The LAPIC identifier IPI destination.
 * @param[in] kIcrLow The value to write to the ICR low register.
 */
static void _MMIOSendIPI(const uint32_t kLAPICId, const uint32_t kIcrLow);

/**
 * @brief Returns the LAPIC identifier using MMIO.
 *
 * @details Returns the LAPIC identifier using MMIO. This function will read
 * the LAPIC ID register using memory-mapped I/O and return the value.
 *
 * @return The LAPIC identifier is returned.
 */
static uint32_t _MMIOGetId(void);

/**
 * @brief Reads a LAPIC register using MSR.
 *
 * @details Reads a LAPIC register using MSR. This function will read the
 * value of the specified LAPIC register using model-specific registers.
 *
 * @param[in] kRegister The register to read.
 *
 * @return The value contained in the register.
 */
static uint32_t _MSRReadReg(const uint32_t kRegister);

/**
 * @brief Writes a value to a LAPIC register using MSR.
 *
 * @details Writes a value to a LAPIC register using MSR. This function will
 * write the specified value to the specified LAPIC register using
 * model-specific registers.
 *
 * @param[in] kRegister The register to write.
 * @param[in] kVal The value to write to the register.
 */
static void _MSRWriteReg(const uint32_t kRegister, const uint32_t kVal);

/**
 * @brief Sends an IPI to a CPU given its LAPIC id using MSR.
 *
 * @details Sends an IPI to a CPU given its LAPIC id using MSR. This function
 * will send an IPI to the specified CPU using model-specific registers.
 *
 * @param[in] kLAPICId The LAPIC identifier IPI destination.
 * @param[in] kIcrLow The value to write to the ICR low register.
 */
static void _MSRSendIPI(const uint32_t kLAPICId, const uint32_t kIcrLow);

/**
 * @brief Returns the LAPIC identifier using MSR.
 *
 * @details Returns the LAPIC identifier using MSR. This function will read
 * the LAPIC ID register using model-specific registers and return the value.
 *
 * @return The LAPIC identifier is returned.
 */
static uint32_t _MSRGetId(void);

/**
 * @brief Attaches the LAPIC Timer driver to the system.
 *
 * @details Attaches the LAPIC Timer driver to the system. This function will
 * initialize the LAPIC Timer hardware and retreive the LAPIC Timer parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _TimerAttach(void);

/**
 * @brief Calibrates the LAPIC Timer frequency.
 *
 * @details Calibrates the LAPIC Timer frequency. The LAPIC Timer has a base
 * frequency that needs to be detected. We use an alternate time base to
 * calculate it.
 */
static void _TimerCalibrate(void);

/**
 * @brief Initial LAPIC Timer interrupt handler.
 *
 * @details LAPIC Timer interrupt handler set at the initialization of the LAPIC
 * Timer. Dummy routine setting EOI.
 *
 * @param[in] pCurrThread Unused, the current thread at the
 * interrupt.
 *
 * @return Returns if the scheduler shall be called on return.
 */
static bool _TimerDummyHandler(void);

/**
 * @brief Enables LAPIC Timer ticks.
 *
 * @details Enables LAPIC Timer ticks by clearing the LAPIC Timer's IRQ mask.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _TimerEnable(void* pDrvCtrl);

/**
 * @brief Disables LAPIC Timer ticks.
 *
 * @details Disables LAPIC Timer ticks by setting the LAPIC Timer's IRQ mask.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _TimerDisable(void* pDrvCtrl);

/**
 * @brief Sets the LAPIC Timer's tick frequency.
 *
 * @details Sets the LAPIC Timer's tick frequency. The value must be between the
 * LAPIC Timer frequency range.
 *
 * @param[in] kFreq The new frequency to be set to the LAPIC Timer.
 *
 * @warning The value must be between in the LAPIC Timer frequency range.
 */
static void _TimerSetFrequency(const uint64_t kFreq);

/**
 * @brief Returns the LAPIC Timer tick frequency in Hz.
 *
 * @details Returns the LAPIC Timer tick frequency in Hz.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The LAPIC Timer tick frequency in Hz.
 */
static uint64_t _TimerGetFrequency(void* pDrvCtrl);

/**
 * @brief Sets the LAPIC Timer tick handler.
 *
 * @details Sets the LAPIC Timer tick handler. This function will be called at
 * each LAPIC Timer tick received.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 * @param[in] handler The handler of the LAPIC Timer interrupt.
 *
 * @return The success state or the error code.
 */
static E_Return _TimerSetHandler(void* pDrvCtrl, T_InterruptHandler handler);

/**
 * @brief Removes the LAPIC Timer tick handler.
 *
 * @details Removes the LAPIC Timer tick handler.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The success state or the error code.
 */
static E_Return _TimerRemoveHandler(void* pDrvCtrl);

/**
 * @brief Acknowledge interrupt.
 *
 * @details Acknowledge interrupt.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 */
static void _TimerAckInterrupt(void* pDrvCtrl);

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
 * entry will be created in the /proc/lapic directory.
 *
 * @return The success state or the error code.
 */
static E_Return _CreateProcFSEntry(void);

/**
 * @brief Opens the ProcFS timer entry.
 *
 * @details Opens the ProcFS timer entry. This function will open the
 * ProcFS timer entry and return a pointer to the file handle. The file handle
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
static void* _ProcFSTimerOpen(void*       pDriverData,
                              const char* kpPath,
                              int32_t     flags,
                              int32_t     mode);

/**
 * @brief Closes the ProcFS timer entry.
 *
 * @details Closes the ProcFS timer entry. This function will close the
 * ProcFS timer entry and free the resources used by the entry.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 *
 * @return The success state or the error code.
 */
static int32_t _ProcFSTimerClose(void* pDriverData, void* pFileHandle);

/**
 * @brief Read the ProcFS timer entry.
 *
 * @details Read the ProcFS timer entry. This function will read the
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
static ssize_t _ProcFSTimerRead(void*  pDriverData,
                                void*  pFileHandle,
                                void*  pBuffer,
                                size_t count);
/**
 * @brief Reads the directory entry for the ProcFS timer entry.
 *
 * @details Reads the directory entry for the ProcFS timer entry. This function
 * will read the directory entry for the ProcFS timer entry and write it to the
 * buffer given as parameter. The function will return 1 if there is a directory
 * entry to read, 0 if there is no more directory entry to or an error code.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pDirEntry The directory entry to write the information to.
 *
 * @return The function returns 1 if there is a directory entry to read, 0 if
 * there is no more directory entry to read or an error code.
 */
static int32_t _ProcFSTimerReadDir(void*             pDriverData,
                                   void*             pFileHandle,
                                   S_DirectoryEntry* pDirEntry);

/**
 * @brief Creates the ProcFS entry for the timer driver.
 *
 * @details Creates the ProcFS entry for the timer driver. This function will
 * create the ProcFS entry for the timer driver and register it in the ProcFS.
 * The entry will be used to read the information from the kernel. The
 * entry will be created in the /proc/lapic/timers/x directory.
 *
 * @return The success state or the error code.
 */
static E_Return _CreateProcFSTimerEntry(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/

/** @brief Number of booted CPU counts defined in the CPU init assembly  */
extern volatile uint32_t _bootedCPUCount;

/** @brief Startup code address for secondary CPUs */
extern uint8_t _START_LOW_AP_STARTUP_ADDR;

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief LAPIC driver instance. */
static S_LayerDriver  sX86LAPICDriver =
{
  .pName         = "X86 Local APIC Driver",
  .pDescription  = "X86 LAPIC Driver for roOs",
  .pVersion      = "2.0",
  .layer         = 1,
  .pDriverAttach = _Attach
};

/** @brief LAPIC Timer driver instance. */
static S_LayerDriver  sX86LAPICTimerDriver =
{
  .pName         = "X86 LAPIC Timer Driver",
  .pDescription  = "X86 LAPIC Timer Driver for roOs",
  .pVersion      = "1.0",
  .layer         = 3,
  .pDriverAttach = _TimerAttach
};

/** @brief LAPIC driver controller instance. There will be only on for all
 * lapics, no need for dynamic allocation
 */
static S_LAPICController sDrvCtrl =
{
  .baseAddr        = 0ULL,
  .mappingSize     = 0ULL,
  .spuriousIntLine = 0U,
  .isX2APIC        = false,
  .kpOps           = NULL,
  .pLAPICList      = NULL
};

/** @brief MMIO xAPIC operations table */
static const S_LAPICOps ksXAPICOps =
{
  .pRead    = _MMIOReadReg,
  .pWrite   = _MMIOWriteReg,
  .pSendIPI = _MMIOSendIPI,
  .pGetId   = _MMIOGetId
};

/** @brief MSR x2APIC operations table */
static const S_LAPICOps ksX2APICOps =
{
  .pRead    = _MSRReadReg,
  .pWrite   = _MSRWriteReg,
  .pSendIPI = _MSRSendIPI,
  .pGetId   = _MSRGetId
};

/** @brief Local timer controller instance, used by AP CPU */
static S_LAPICTimerController* spDrvCtrl;

/** @brief ProcFS entry for the LAPIC driver */
static S_ProcFSDirEntry* spProcFSMainEntry = NULL;
/** @brief ProcFS main directory for the LAPIC driver */
static S_ProcFSDirEntry* spProcFSMainDirectory = NULL;
/** @brief ProcFS entry for the LAPIC timer driver  */
static S_ProcFSDirEntry* spProcFSTimerEntry = NULL;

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

/** @brief PROCFS timer operations */
static S_ProcFSFileOperations sProcFSTimerOps =
{
  .pOpen    = _ProcFSTimerOpen,
  .pClose   = _ProcFSTimerClose,
  .pRead    = _ProcFSTimerRead,
  .pWrite   = NULL,
  .pReadDir = _ProcFSTimerReadDir,
  .pIOCTL   = NULL
};

/** @brief PROCFS string */
static char sProcFSString[PROCFS_STRING_LENGTH] = {0};
/** @brief Length of the PROCFS string */
static size_t sProcFSStringLength = 0;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static inline uint32_t _Read(const uint32_t kRegister)
{
  return sDrvCtrl.kpOps->pRead(kRegister);
}

static inline void _Write(const uint32_t kRegister, const uint32_t kVal)
{
  sDrvCtrl.kpOps->pWrite(kRegister, kVal);
}

static void _SetXAPICClusterLogicalId(const uint32_t kCpuId)
{
  uint32_t clusterId;
  uint32_t localMask;
  uint32_t logicalDest;

  _Write(LAPIC_DFR, LAPIC_DFR_CLUSTER_MODEL);

  if (kCpuId < LAPIC_CLUSTER_MODE_MAX_TOTAL_CPUS)
  {
    clusterId   = kCpuId / LAPIC_CLUSTER_MAX_CPUS;
    localMask   = 1U << (kCpuId % LAPIC_CLUSTER_MAX_CPUS);
    logicalDest = (clusterId << LAPIC_CLUSTER_ID_SHIFT) | localMask;

    _Write(LAPIC_LDR, logicalDest << ICR_DESTINATION_SHIFT);
  }
  else
  {
    _Write(LAPIC_LDR, 0U);
  }
}

static bool _DetectX2APIC(void)
{
  const S_CPUFlagsInfo* pCPUFlagsInfo;

  pCPUFlagsInfo = CPUIDGetFlags();
  LAPIC_ASSERT(pCPUFlagsInfo != NULL, "Failed to get CPU flags", ERR_NOT_SUPPORTED);

  return pCPUFlagsInfo->x2apic;
}

static void _EnableX2APICOnCurrentCore(void)
{
  uint32_t low;
  uint32_t high;
  uint64_t apicBase;

  __asm__ volatile("rdmsr"
                   : "=a"(low), "=d"(high)
                   : "c"(MSR_IA32_APIC_BASE));

  apicBase = ((uint64_t)high << 32) | (uint64_t)low;
  apicBase |= (MSR_IA32_APIC_BASE_ENABLE | MSR_IA32_APIC_BASE_X2APIC);

  low  = (uint32_t)(apicBase & 0xFFFFFFFFULL);
  high = (uint32_t)(apicBase >> 32);

  __asm__ volatile("wrmsr"
                   :
                   :
                   "c"(MSR_IA32_APIC_BASE), "a"(low), "d"(high));
}

static uint32_t _MMIOReadReg(const uint32_t kRegister)
{
  return _MMIORead32((void*)(sDrvCtrl.baseAddr + kRegister));
}

static void _MMIOWriteReg(const uint32_t kRegister, const uint32_t kVal)
{
  _MMIOWrite32((void*)(sDrvCtrl.baseAddr + kRegister), kVal);
}

static void _MMIOSendIPI(const uint32_t kLAPICId, const uint32_t kIcrLow)
{
  LAPIC_ASSERT(kLAPICId < 0xFFU,
               "xAPIC destination ID exceeds 8-bit physical limit",
               ERR_INVALID_VALUE);

  while ((_MMIOReadReg(LAPIC_ICRLO) & ICR_SEND_PENDING) != 0U)
  {
    CPUPause();
  }

  _MMIOWriteReg(LAPIC_ICRHI, kLAPICId << ICR_DESTINATION_SHIFT);
  _MMIOWriteReg(LAPIC_ICRLO, kIcrLow);

  while ((_MMIOReadReg(LAPIC_ICRLO) & ICR_SEND_PENDING) != 0U)
  {
    CPUPause();
  }
}

static uint32_t _MMIOGetId(void)
{
  return (_MMIOReadReg(LAPIC_ID) >> 24U);
}

static uint32_t _MSRReadReg(const uint32_t kRegister)
{
  uint32_t low;
  uint32_t high;
  uint32_t msr;

  msr = X2APIC_REG_TO_MSR(kRegister);
  __asm__ volatile("rdmsr"
                   : "=a"(low), "=d"(high) : "c"(msr));

  return low;
}

static void _MSRWriteReg(const uint32_t kRegister, const uint32_t kVal)
{
  uint32_t msr;

  msr = X2APIC_REG_TO_MSR(kRegister);
  __asm__ volatile("wrmsr"
                   :
                   : "c"(msr), "a"(kVal), "d"(0U));
}

static void _MSRSendIPI(const uint32_t kLAPICId, const uint32_t kIcrLow)
{
  uint32_t msr;

  msr = X2APIC_REG_TO_MSR(LAPIC_ICRLO);
  __asm__ volatile("wrmsr"
                   :
                   : "c"(msr), "a"(kIcrLow), "d"(kLAPICId));
}

static uint32_t _MSRGetId(void)
{
  return _MSRReadReg(LAPIC_ID);
}

static E_Return _Attach(void)
{
  E_Return  retCode;
  uintptr_t lapicPhysAddr;
  size_t    toMap;

  retCode = NO_ERROR;

  /* Get the cpu's spurious int line */
  sDrvCtrl.spuriousIntLine = CPUGetInterruptConfig()->spuriousInterruptLine;

  /* Detect and select x2APIC (MSR) vs xAPIC (MMIO) backend */
  sDrvCtrl.isX2APIC = _DetectX2APIC();
  if (sDrvCtrl.isX2APIC == true)
  {
    sDrvCtrl.kpOps       = &ksX2APICOps;
    sDrvCtrl.baseAddr    = 0ULL;
    sDrvCtrl.mappingSize = 0U;
    _EnableX2APICOnCurrentCore();
  }
  else
  {
    sDrvCtrl.kpOps = &ksXAPICOps;

    /* Map the Local APIC MMIO region */
    lapicPhysAddr = ACPIGetLAPICBaseAddress() & ~PAGE_SIZE_MASK;
    toMap = LAPIC_MEMORY_SIZE + (
            ACPIGetLAPICBaseAddress() & PAGE_SIZE_MASK);
    toMap = (toMap + PAGE_SIZE_MASK) & ~PAGE_SIZE_MASK;

    sDrvCtrl.baseAddr = (uintptr_t)MemoryKernelMap((void*)lapicPhysAddr,
                                                    toMap,
                                                    MEMMGR_MAP_HARDWARE |
                                                    MEMMGR_MAP_KERNEL   |
                                                    MEMMGR_MAP_RW,
                                                    &retCode);
    LAPIC_ASSERT(sDrvCtrl.baseAddr != (uintptr_t)NULL && retCode == NO_ERROR,
                 "Failed to map LAPIC",
                 retCode);

    sDrvCtrl.baseAddr |= ACPIGetLAPICBaseAddress() & PAGE_SIZE_MASK;
    sDrvCtrl.mappingSize = toMap;

    /* Set unique Cluster Logical Destination ID for BSP (CPU 0) */
    _SetXAPICClusterLogicalId(0U);
  }

  /* Get the LAPIC list */
  sDrvCtrl.pLAPICList = ACPIGetLAPICList();

  /* Enable all interrupts */
  _Write(LAPIC_TPR, 0U);

  /* Set spurious interrupt vector */
  _Write(LAPIC_SVR, 0x100U | sDrvCtrl.spuriousIntLine);

  /* Setup the LAPIC IDs for the CPUs */
  CPUSetupLAPICIds();

  retCode = _CreateProcFSEntry();
  LAPIC_ASSERT(retCode == NO_ERROR, "Failed to create ProcFS entry", retCode);

  return retCode;
}

static E_Return _TimerAttach(void)
{
  uint32_t                           cpuCount;
  E_Return                           retCode;
  S_LAPICTimerController*             pDrvCtrl;
  S_KernelTimer*                     pTimerDrv;
  const S_CPUInterruptConfiguration* kpCPUIntConfig;

  pDrvCtrl  = NULL;
  pTimerDrv = NULL;

  cpuCount = CPUGetCount();

  /* Init structures */
  pDrvCtrl = KMallocNoFree(sizeof(S_LAPICTimerController));
  LAPIC_ASSERT(pDrvCtrl != NULL,
               "Failed to allocate LAPIC Timer driver controller",
               ERR_NO_MEMORY);

  spDrvCtrl = pDrvCtrl;
  memset(pDrvCtrl, 0, sizeof(S_LAPICTimerController));

  pDrvCtrl->pInternalFrequency = KMallocNoFree(sizeof(uint64_t) * cpuCount);
  LAPIC_ASSERT(pDrvCtrl->pInternalFrequency != NULL,
               "Failed to allocate LAPIC Timer internal frequency array",
               ERR_NO_MEMORY);
  memset(pDrvCtrl->pInternalFrequency, 0, sizeof(uint64_t) * cpuCount);

  pDrvCtrl->pDisabledNesting = KMallocNoFree(sizeof(uint32_t) * cpuCount);
  LAPIC_ASSERT(pDrvCtrl->pDisabledNesting != NULL,
               "Failed to allocate LAPIC Timer disabled nesting array",
               ERR_NO_MEMORY);
  memset(pDrvCtrl->pDisabledNesting, 0, sizeof(uint32_t) * cpuCount);

  pTimerDrv = KMallocNoFree(sizeof(S_KernelTimer));
  LAPIC_ASSERT(pTimerDrv != NULL,
               "Failed to allocate LAPIC Timer driver",
               ERR_NO_MEMORY);
  memset(pTimerDrv, 0, sizeof(S_KernelTimer));

  pTimerDrv->pGetFrequency  = _TimerGetFrequency;
  pTimerDrv->pEnable        = _TimerEnable;
  pTimerDrv->pDisable       = _TimerDisable;
  pTimerDrv->pSetHandler    = _TimerSetHandler;
  pTimerDrv->pRemoveHandler = _TimerRemoveHandler;
  pTimerDrv->pTickManager   = _TimerAckInterrupt;
  pTimerDrv->pDriverCtrl    = pDrvCtrl;

  kpCPUIntConfig = CPUGetInterruptConfig();

  /* Get interrupt lines */
  pDrvCtrl->interruptNumber = kpCPUIntConfig->schedulerInterruptLine;

  /* Get the settings */
  pDrvCtrl->selectedFrequency = LAPIC_TIMER_FREQUENCY_HZ;
  pDrvCtrl->divider           = LAPICT_DIVIDER_16;

  /* Set the base address */
  pDrvCtrl->lapicBaseAddress = LAPICGetBaseAddress();

  /* Init system times */
  pDrvCtrl->pDisabledNesting[0] = 1;

  /* Calibrate the LAPIC Timer */
  _TimerCalibrate();

  /* Set LAPIC Timer frequency */
  _TimerSetFrequency(pDrvCtrl->selectedFrequency);

  /* Set interrupt EOI */
  _TimerAckInterrupt(pDrvCtrl);

  retCode = TimeManagerAddTimer(pTimerDrv, MAIN_TIMER);
  LAPIC_ASSERT(retCode == NO_ERROR,
               "Failed to add LAPIC Timer to the Time Manager",
               retCode);

  retCode = _CreateProcFSTimerEntry();
  LAPIC_ASSERT(retCode == NO_ERROR,
               "Failed to create ProcFS timer entry",
               retCode);

  _TimerEnable(spDrvCtrl);

  return retCode;
}

static void _TimerCalibrate(void)
{
  uint64_t  startTime;
  uint64_t  endTime;
  uint64_t  period;
  uint32_t  lapicTimerCount;
  uint32_t  cpuId;

  cpuId = CPUGetId();

  /* Mask the LAPIC timer in one-shot mode before starting calibration */
  _Write(LAPIC_TIMER, LAPIC_LVT_INT_MASKED);

  /* Set the LAPIC Timer frequency divider */
  _Write(LAPIC_TDCR, spDrvCtrl->divider);

  /* Write the initial count to the counter */
  _Write(LAPIC_TICR, 0xFFFFFFFFU);

  /* Wait for LAPICT_CALIBRATION_DELAY ns using TSC */
  startTime = TSCGetTimeNs();
  do
  {
    endTime = TSCGetTimeNs();
  } while ((endTime - startTime) < LAPICT_CALIBRATION_DELAY);

  /* Now that we waited LAPICT_CALIBRATION_DELAY ns calculate the frequency */
  lapicTimerCount = 0xFFFFFFFFU - _Read(LAPIC_TCCR);
  _Write(LAPIC_TICR, 0U);

  /* If the period is smaller than the tick count, we cannot calibrate */
  period = endTime - startTime;
  LAPIC_ASSERT(period > 0 && lapicTimerCount > 0,
               "LAPIC Timer calibration period is too short.",
               ERR_EXCEEDED_LIMIT);

  /* Get the actual frequency and compute the interrupt count */
  spDrvCtrl->pInternalFrequency[cpuId] =
    ((uint64_t)lapicTimerCount * 1000000000ULL + (period / 2ULL)) / period;
}

static bool _TimerDummyHandler(void)
{
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "LAPIC Timer Dummy handler called",
        true, false);

  return false;
}

static void _TimerEnable(void* pDrvCtrl)
{
  S_LAPICTimerController* pLAPICTimerCtrl;
  uint64_t                lapicInitCount;
  uint32_t                cpuId;
  uint32_t                intState;

  pLAPICTimerCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  cpuId = CPUGetId();


  if (pLAPICTimerCtrl->pDisabledNesting[cpuId] > 0)
  {
    --pLAPICTimerCtrl->pDisabledNesting[cpuId];
  }

  if (pLAPICTimerCtrl->pDisabledNesting[cpuId] == 0)
  {
    /* Set the frequency to set the init counter */
    lapicInitCount = pLAPICTimerCtrl->pInternalFrequency[cpuId] /
                     pLAPICTimerCtrl->selectedFrequency;

    LAPIC_ASSERT(lapicInitCount > 0ULL && lapicInitCount <= UINT32_MAX,
                 "LAPIC Timer initial count is out of range",
                 ERR_EXCEEDED_LIMIT);

    /* Enforce configured divider */
    _Write(LAPIC_TDCR, pLAPICTimerCtrl->divider);

    /* Write the initial count to the counter */
    _Write(LAPIC_TICR, (uint32_t)lapicInitCount);

    /* Enable interrupts */
    _Write(LAPIC_TIMER,
           pLAPICTimerCtrl->interruptNumber | LAPIC_TIMER_MODE_PERIODIC);
  }

  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _TimerDisable(void* pDrvCtrl)
{
  S_LAPICTimerController* pLAPICTimerCtrl;
  uint32_t                cpuId;
  uint32_t                intState;

  pLAPICTimerCtrl = GET_CONTROLLER(pDrvCtrl);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  cpuId = CPUGetId();

  if (pLAPICTimerCtrl->pDisabledNesting[cpuId] < UINT32_MAX)
  {
    ++pLAPICTimerCtrl->pDisabledNesting[cpuId];
  }

  /* Disable interrupt */
  _Write(LAPIC_TIMER, LAPIC_LVT_INT_MASKED);

  /* Set counter to 0 */
  _Write(LAPIC_TICR, 0);

  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _TimerSetFrequency(const uint64_t kFreq)
{
  uint64_t lapicInitCount;
  uint32_t cpuId;

  cpuId = CPUGetId();
  if (kFreq != 0)
  {
    lapicInitCount = spDrvCtrl->pInternalFrequency[cpuId] / kFreq;
    if (lapicInitCount != 0 && lapicInitCount <= UINT32_MAX)
    {
      /* Write the initial count to the counter */
      _Write(LAPIC_TICR, (uint32_t)lapicInitCount);
      spDrvCtrl->selectedFrequency = kFreq;
    }
  }
}

static uint64_t _TimerGetFrequency(void* pDrvCtrl)
{
  uint32_t               intState;
  uint64_t               frequency;
  S_LAPICTimerController* pLAPICTimerCtrl;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  pLAPICTimerCtrl = GET_CONTROLLER(pDrvCtrl);
  frequency = pLAPICTimerCtrl->selectedFrequency;

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return frequency;
}

static E_Return _TimerSetHandler(void* pDrvCtrl, T_InterruptHandler handler)
{
  E_Return               err;
  uint32_t               intState;
  S_LAPICTimerController* pLAPICTimerCtrl;

  if (handler != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);

    pLAPICTimerCtrl = GET_CONTROLLER(pDrvCtrl);
    _TimerDisable(pDrvCtrl);

    err = InterruptRegister(pLAPICTimerCtrl->interruptNumber, handler);
    if (err == NO_ERROR)
    {
      _TimerEnable(pDrvCtrl);
    }

    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
  else
  {
    err = ERR_INVALID_PARAMETER;
  }

  return err;
}

static E_Return _TimerRemoveHandler(void* pDrvCtrl)
{
  return _TimerSetHandler(pDrvCtrl, _TimerDummyHandler);
}

static void _TimerAckInterrupt(void* pDrvCtrl)
{
  S_LAPICTimerController* pLAPICTimerCtrl;

  pLAPICTimerCtrl = GET_CONTROLLER(pDrvCtrl);

  /* Set EOI */
  InterruptSetEOI(pLAPICTimerCtrl->interruptNumber);
}

static void* _ProcFSOpen(void*       pDriverData,
                         const char* kpPath,
                         int32_t     flags,
                         int32_t     mode)
{
  size_t* pEntryOffset;

  (void)pDriverData;
  (void)mode;

  if (flags == O_RDONLY && kpPath != NULL && *kpPath == 0)
  {
    pEntryOffset = KMallocUser(sizeof(size_t), NULL);
    if (pEntryOffset == NULL)
    {
      pEntryOffset = (void*)-ENOMEM;
    }
    else
    {
      *pEntryOffset = 0;
    }
  }
  else
  {
    pEntryOffset = (void*)-EINVAL;
  }

  return pEntryOffset;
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
  ssize_t retCode;
  size_t* pEntryOffset;

  (void)pDriverData;

  if ((uintptr_t)pFileHandle == 0 || (uintptr_t)pFileHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pBuffer != NULL)
  {
    pEntryOffset = (size_t*)pFileHandle;

    if (*pEntryOffset < sProcFSStringLength)
    {
      retCode = (ssize_t)MIN(count, sProcFSStringLength - *pEntryOffset);
      memcpy(pBuffer, sProcFSString + *pEntryOffset, retCode);
      *pEntryOffset += retCode;
    }
    else
    {
      retCode = 0;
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
  E_Return internalCode;
  int32_t  written;

  /* Create the main directory for the lapic and the lapic timers */
  retCode = ProcFSCreateDir(PROCFS_DIR_PATH, NULL, &spProcFSMainDirectory);
  if (retCode == NO_ERROR)
  {
    retCode = ProcFSCreateEntry(PROCFS_ENTRY_PATH,
                                0444,
                                spProcFSMainDirectory,
                                &sProcFSOps,
                                NULL,
                                &spProcFSMainEntry);
    if (retCode == NO_ERROR)
    {
      written = snprintf(sProcFSString,
                         PROCFS_STRING_LENGTH,
                         "Mode: %s\n"
                         "Base Address: 0x%p\n"
                         "Mapping Size: %lu\n"
                         "Spurious Interrupt Line: %u\n",
                         (sDrvCtrl.isX2APIC == true) ? "x2APIC (MSR)" : "xAPIC (MMIO)",
                         (void*)sDrvCtrl.baseAddr,
                         (uint64_t)sDrvCtrl.mappingSize,
                         sDrvCtrl.spuriousIntLine);
      if (written > 0)
      {
        sProcFSStringLength = MIN((size_t)written, (size_t)(PROCFS_STRING_LENGTH - 1U));
      }
    }
    else
    {
      internalCode = ProcFSRemoveDir(&spProcFSMainDirectory);
      LAPIC_ASSERT(internalCode == NO_ERROR,
                   "Failed to remove ProcFS main directory",
                   internalCode);
    }
  }

  return retCode;
}

static void* _ProcFSTimerOpen(void*       pDriverData,
                              const char* kpPath,
                              int32_t     flags,
                              int32_t     mode)
{
  S_LAPICTimerProcFSHandle* pHandle;
  const char*               kpPathCursor;
  uint32_t                  timerId;
  size_t                    dirLen;

  (void)pDriverData;
  (void)mode;

  dirLen = sizeof(PROCFS_TIMER_DIR_PATH) - 1U;
  if (flags == O_RDONLY && kpPath != NULL &&
     *kpPath != 0 &&
     strncmp(kpPath, PROCFS_TIMER_DIR_PATH, dirLen) == 0 &&
     strnlen(kpPath, VFS_PATH_MAX_LENGTH) > dirLen &&
     kpPath[dirLen] == VFS_PATH_DELIMITER)
  {
    kpPath += dirLen + 1U;

    /* Check that the path is valid */
    kpPathCursor = kpPath;
    while (*kpPathCursor != 0)
    {
      if (*kpPathCursor < '0' || *kpPathCursor > '9')
      {
        break;
      }
      ++kpPathCursor;
    }

    if (*kpPathCursor == 0)
    {
      timerId = (uint32_t)strtoul(kpPath, NULL, 10);
      if (timerId < CPUGetCount())
      {
        pHandle = KMallocUser(sizeof(S_LAPICTimerProcFSHandle), NULL);
        if (pHandle != NULL)
        {
          pHandle->offset = 0;
          pHandle->cpuId  = timerId;
          pHandle->type   = 0;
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
    }
    else
    {
      pHandle = (void*)-EINVAL;
    }
  }
  else if (flags == O_RDONLY && kpPath != NULL && *kpPath == 0)
  {
    pHandle = KMallocUser(sizeof(S_LAPICTimerProcFSHandle), NULL);
    if (pHandle != NULL)
    {
      pHandle->offset = 0;
      pHandle->cpuId  = 0;
      pHandle->type   = 1;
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

static int32_t _ProcFSTimerClose(void* pDriverData, void* pFileHandle)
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

static ssize_t _ProcFSTimerRead(void*  pDriverData,
                                void*  pFileHandle,
                                void*  pBuffer,
                                size_t count)
{
  ssize_t                      retCode;
  char                         tempBuffer[128];
  size_t                       size;
  size_t                       written;
  size_t                       offset;
  size_t                       toWrite;
  const S_LAPICNode*           kpLapicNode;
  uint32_t                     cpuId;
  S_LAPICTimerProcFSHandle*    pHandle;
  size_t                       bufferOffset;

  (void)pDriverData;

  if ((uintptr_t)pFileHandle == 0 || (uintptr_t)pFileHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pBuffer != NULL)
  {
    retCode = 0;
    pHandle = (S_LAPICTimerProcFSHandle*)pFileHandle;
    bufferOffset = pHandle->offset;

    if (pHandle->type == 0)
    {
      /* Generate CPU info */
      size = snprintf(tempBuffer,
                      sizeof(tempBuffer),
                      "CPU Identifier: %u\n",
                      pHandle->cpuId);
      if (size >= sizeof(tempBuffer))
      {
        size = sizeof(tempBuffer) - 1U;
      }

      if (bufferOffset < size)
      {
        written = size - bufferOffset;
        offset  = bufferOffset;
        toWrite = MIN(written, count);
        memcpy(pBuffer, tempBuffer + offset, toWrite);
        pHandle->offset += toWrite;
        pBuffer         = (uint8_t*)pBuffer + toWrite;
        retCode         += toWrite;
        count           -= toWrite;
        bufferOffset    = 0;
      }
      else
      {
        bufferOffset -= size;
      }

      if (count > 0)
      {
        /* Get the current entry */
        cpuId       = pHandle->cpuId;
        kpLapicNode = sDrvCtrl.pLAPICList;
        while (kpLapicNode != NULL && cpuId != 0)
        {
          kpLapicNode = kpLapicNode->pNext;
          --cpuId;
        }
        if (kpLapicNode != NULL)
        {
          size = snprintf(tempBuffer,
                          sizeof(tempBuffer),
                          "LAPIC CPU Identifier: %u\n"
                          "LAPIC Identifier: %u\n"
                          "Flags: %x\n",
                          kpLapicNode->lapic.cpuId,
                          kpLapicNode->lapic.lapicId,
                          kpLapicNode->lapic.flags);

          if (size >= sizeof(tempBuffer))
          {
            size = sizeof(tempBuffer) - 1U;
          }
          if (bufferOffset < size)
          {
            written = size - bufferOffset;
            offset  = bufferOffset;
            toWrite = MIN(written, count);
            memcpy(pBuffer, tempBuffer + offset, toWrite);
            pHandle->offset += toWrite;
            pBuffer         = (uint8_t*)pBuffer + toWrite;
            retCode         += toWrite;
            count           -= toWrite;
            bufferOffset    = 0;
          }
          else
          {
            bufferOffset -= size;
          }

          if (count > 0)
          {
            size = snprintf(tempBuffer,
                            sizeof(tempBuffer),
                            "Interrupt: %u\n"
                            "Frequency: %llu Hz\n"
                            "Interrupt Frequency: %llu Hz\n",
                            spDrvCtrl->interruptNumber,
                            spDrvCtrl->pInternalFrequency[pHandle->cpuId],
                            spDrvCtrl->selectedFrequency);

            if (size >= sizeof(tempBuffer))
            {
              size = sizeof(tempBuffer) - 1U;
            }
            if (bufferOffset < size)
            {
              written = size - bufferOffset;
              offset  = bufferOffset;
              toWrite = MIN(written, count);
              memcpy(pBuffer, tempBuffer + offset, toWrite);
              pHandle->offset += toWrite;
              pBuffer         = (uint8_t*)pBuffer + toWrite;
              retCode         += toWrite;
              count           -= toWrite;
              bufferOffset    = 0;
            }
            else
            {
              bufferOffset -= size;
            }
          }

          if (count > 0)
          {
            size = snprintf(tempBuffer,
                            sizeof(tempBuffer),
                            "Divider: %u\n"
                            "Nesting: %u\n"
                            "Base Address: 0x%p\n",
                            spDrvCtrl->divider,
                            spDrvCtrl->pDisabledNesting[pHandle->cpuId],
                            (void*)spDrvCtrl->lapicBaseAddress);
            if (size >= sizeof(tempBuffer))
            {
              size = sizeof(tempBuffer) - 1U;
            }
            if (bufferOffset < size)
            {
              written = size - bufferOffset;
              offset  = bufferOffset;
              toWrite = MIN(written, count);
              memcpy(pBuffer, tempBuffer + offset, toWrite);
              pHandle->offset += toWrite;
              retCode         += toWrite;
              count           -= toWrite;
              bufferOffset    = 0;
            }
            else
            {
              bufferOffset -= size;
            }
          }
        }
        else
        {
          size = snprintf(tempBuffer,
                      sizeof(tempBuffer),
                      "Unknown Timer\n");
          if (size >= sizeof(tempBuffer))
          {
            size = sizeof(tempBuffer) - 1U;
          }
          if (bufferOffset < size)
          {
            written = size - bufferOffset;
            offset  = bufferOffset;
            toWrite = MIN(written, count);
            memcpy(pBuffer, tempBuffer + offset, toWrite);
            pHandle->offset += toWrite;
            retCode         += toWrite;
            count           -= toWrite;
          }
        }
      }
    }
    else
    {
      retCode = -EINVAL;
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;
}

static int32_t _ProcFSTimerReadDir(void*             pDriverData,
                                   void*             pFileHandle,
                                   S_DirectoryEntry* pDirEntry)
{
  int32_t                   retCode;
  S_LAPICTimerProcFSHandle* pHandle;
  uint32_t                  cpuCount;

  (void)pDriverData;

  if ((uintptr_t)pFileHandle == 0 || (uintptr_t)pFileHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDirEntry != NULL)
  {
    pHandle = (S_LAPICTimerProcFSHandle*)pFileHandle;

    if (pHandle->type == 1)
    {
      cpuCount = CPUGetCount();

      if (pHandle->offset < (size_t)(cpuCount - 1U))
      {
        snprintf(pDirEntry->pName,
                sizeof(pDirEntry->pName),
                "%u",
                (uint32_t)pHandle->offset);
        ++pHandle->offset;
        retCode = 1;
      }
      else if (pHandle->offset == (size_t)(cpuCount - 1U))
      {
        snprintf(pDirEntry->pName,
                sizeof(pDirEntry->pName),
                "%u",
                (uint32_t)pHandle->offset);
        ++pHandle->offset;
        retCode = 0;
      }
      else
      {
        retCode = -ENOENT;
      }
    }
    else
    {
      retCode = -EBADF;
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;

}

static E_Return _CreateProcFSTimerEntry(void)
{
  E_Return retCode;

  /* Create the entry */
  retCode = ProcFSCreateEntry(PROCFS_TIMER_DIR_PATH,
                              0444,
                              spProcFSMainDirectory,
                              &sProcFSTimerOps,
                              NULL,
                              &spProcFSTimerEntry);
  return retCode;
}

void LAPICSetIRQEOI(void)
{
  _Write(LAPIC_EOI, 0U);
}

uintptr_t LAPICGetBaseAddress(void)
{
  return sDrvCtrl.baseAddr;
}

uint32_t LAPICGetLAPICId(void)
{
  return sDrvCtrl.kpOps->pGetId();
}

void LAPICStartCpu(const uint32_t kLAPICId)
{
  uint32_t tryCount;
  uint32_t oldBootedCpuCount;

  /* Clear error status register before sending INIT/SIPI */
  _Write(LAPIC_ESR, 0U);

  sDrvCtrl.kpOps->pSendIPI(kLAPICId,
                           ICR_ASSERT | ICR_INIT | ICR_PHYSICAL | ICR_LEVEL |
                           ICR_NO_SHORTHAND);

  /* Wait 10ms */
  TimeWaitNoScheduler(LAPIC_CPU_INIT_DELAY_NS);

  sDrvCtrl.kpOps->pSendIPI(kLAPICId,
                           ICR_DEASSERT | ICR_INIT | ICR_PHYSICAL | ICR_LEVEL |
                           ICR_NO_SHORTHAND);

  tryCount = 0;
  oldBootedCpuCount = _bootedCPUCount;

  do
  {
    sDrvCtrl.kpOps->pSendIPI(kLAPICId,
                             LAPIC_STARTUP_ADDR(&_START_LOW_AP_STARTUP_ADDR) |
                             ICR_ASSERT | ICR_STARTUP | ICR_PHYSICAL | ICR_EDGE |
                             ICR_NO_SHORTHAND);
    /* Wait and check if the number of CPUs was updated */
    TimeWaitNoScheduler(LAPIC_CPU_STARTUP_DELAY_NS);
    if (oldBootedCpuCount != _bootedCPUCount)
    {
      /* Our CPU increased the booted CPU count, stop */
      break;
    }
    ++tryCount;
  } while (tryCount < LAPIC_CPU_STARTUP_RETRIES);

  if (oldBootedCpuCount == _bootedCPUCount)
  {
    TimeWaitNoScheduler(LAPIC_CPU_STARTUP_WAIT_DELAY_NS);
  }

  LAPIC_ASSERT(oldBootedCpuCount != _bootedCPUCount,
               "Failed to start CPU",
               ERR_UNAUTHORIZED_ACTION);
}

void LAPICSendIPI(const uint32_t kLAPICId, const uint8_t kVector)
{
  uint32_t intState;

  /* Check if init */
  if (sDrvCtrl.kpOps == NULL)
  {
    return;
  }

  LAPIC_ASSERT(kVector >= 0x20U && kVector <= 0xFEU,
               "Invalid IPI interrupt vector (must be 0x20..0xFE)",
               ERR_INVALID_VALUE);

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  sDrvCtrl.kpOps->pSendIPI(kLAPICId,
                           ((uint32_t)kVector & 0xFFU) |
                           ICR_PHYSICAL | ICR_ASSERT | ICR_EDGE |
                           ICR_NO_SHORTHAND);

  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void LAPICInitApCPU(void)
{
  if (sDrvCtrl.isX2APIC == true)
  {
    _EnableX2APICOnCurrentCore();
  }
  else
  {
    /* Set unique Cluster Logical Destination ID for this AP (xAPIC only) */
    _SetXAPICClusterLogicalId(CPUGetId());
  }

  /* We are in a secondary CPU (AP CPU), just setup interrupts */
  _Write(LAPIC_TPR, 0U);

  /* Set spurious interrupt vector */
  _Write(LAPIC_SVR, 0x100U | sDrvCtrl.spuriousIntLine);

  /* Set EOI */
  _Write(LAPIC_EOI, 0U);
}

void LAPICTimerInitApCPU(void)
{
  uint32_t cpuId;

  cpuId = CPUGetId();

  /* We are in a secondary CPU (AP CPU), just setup the counter as all
   * LAPIC timers should have the same frequency
   */
  AtomicOr32(&spDrvCtrl->pDisabledNesting[cpuId], 1);

  /* Calibrate the timer */
  _TimerCalibrate();

  /* Set LAPIC Timer frequency */
  _TimerSetFrequency(spDrvCtrl->selectedFrequency);

  /* Enable the timer if needed based on the main cpu */
  if (AtomicLoad32(&spDrvCtrl->pDisabledNesting[0]) == 0)
  {
    _TimerEnable(spDrvCtrl);
  }

  /* Set interrupt EOI */
  _TimerAckInterrupt(spDrvCtrl);
}

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86LAPICDriver);
DRIVERMGR_REG_LAYER(sX86LAPICTimerDriver);

/************************************ EOF *************************************/