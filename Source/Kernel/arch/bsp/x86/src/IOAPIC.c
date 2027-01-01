/*******************************************************************************
 * @file IOAPIC.c
 *
 * @see IOAPIC.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 05/06/2024
 *
 * @version 2.0
 *
 * @brief IO-APIC (IO advanced programmable interrupt controller) driver.
 *
 * @details IO-APIC (IO advanced programmable interrupt controller) driver.
 * Allows to remap the IO-APIC IRQ, set the IRQs mask and manage EoI for the
 * X86 IO-APIC.
 *
 * @warning This driver also use the LAPIC driver to function correctly.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <MMIO.h>
#include <ACPI.h>
#include <errno.h>
#include <LAPIC.h>
#include <Panic.h>
#include <X64Cpu.h>
#include <ProcFS.h>
#include <Memory.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <Critical.h>
#include <Interrupts.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <IOAPIC.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief PROCFS directory path */
#define PROCFS_DIR_PATH "ioapic"
/** @brief PROCFS string length */
#define PROCFS_STRING_LENGTH 512U

/** @brief IO-APIC register selection. */
#define IOREGSEL 0x00U
/** @brief IO-APIC data access register. */
#define IOWIN 0x10U

/** @brief IO-APIC memory size */
#define IOAPIC_MEM_SIZE 0x50U

/** @brief IO-APIC ID register. */
#define IOAPICID  0x00U
/** @brief IO-APIC version register. */
#define IOAPICVER 0x01U
/** @brief IO-APIC redirection register base . */
#define IOREDTBLBASE 0x10U
/** @brief IO-APIC indexed redirection low register. */
#define IOREDTBLXL(IRQ) ((IRQ) * 2U + IOREDTBLBASE)
/** @brief IO-APIC indexed redirection high register. */
#define IOREDTBLXH(IRQ) ((IRQ) * 2U + 1U + IOREDTBLBASE)

/** @brief IOAPIC Version register version value mask */
#define IOAPIC_VERSION_MASK 0x000000FFU
/** @brief IOAPIC Version register redirection value mask */
#define IOAPIC_REDIR_MASK 0x00FF0000U
/** @brief IOAPIC Version register version value shift */
#define IOAPIC_VERSION_SHIFT 0U
/** @brief IOAPIC Version register redirection value shift */
#define IOAPIC_REDIR_SHIFT 16U
/** @brief Maximum redirection entries addressable via 8-bit IOREGSEL */
#define IOAPIC_MAX_REDIR_ENTRIES 120U

/** @brief IO-APIC delivery mode fixed. */
#define IO_APIC_DELIVERY_FIXED (0U << 8)
/** @brief IO-APIC delivery mode lowest priority. */
#define IO_APIC_DELIVERY_LOWEST (1U << 8)
/** @brief IO-APIC destination mode physical. */
#define IO_APIC_DEST_PHYSICAL (0U << 11)
/** @brief IO-APIC destination mode logical. */
#define IO_APIC_DEST_LOGICAL (1U << 11)
/** @brief IO-APIC polarity low. */
#define IO_APIC_POLARITY_LOW (1U << 13)
/** @brief IO-APIC polarity high. */
#define IO_APIC_POLARITY_HIGH (0U << 13)
/** @brief IO-APIC trigger mode edge. */
#define IO_APIC_TRIGGER_EDGE (0U << 15)
/** @brief IO-APIC trigger mode level. */
#define IO_APIC_TRIGGER_LEVEL (1U << 15)
/** @brief IO-APIC masked. */
#define IO_APIC_MASKED (1U << 16)

/** @brief Minimum external hardware interrupt vector (0x00..0x1F are CPU exceptions) */
#define IOAPIC_MIN_VECTOR 0x20U
/** @brief Maximum external hardware interrupt vector (0xFF is spurious) */
#define IOAPIC_MAX_VECTOR 0xFEU

/** @brief ACPI MADT MPS INTI Flags: Polarity mask (bits 1:0) */
#define ACPI_ISO_POLARITY_MASK 0x0003U
/** @brief ACPI MADT MPS INTI Flags: Polarity active high (01b) */
#define ACPI_ISO_POLARITY_HIGH 0x0001U
/** @brief ACPI MADT MPS INTI Flags: Polarity active low (11b) */
#define ACPI_ISO_POLARITY_LOW 0x0003U
/** @brief ACPI MADT MPS INTI Flags: Trigger mode mask (bits 3:2) */
#define ACPI_ISO_TRIGGER_MASK 0x000CU
/** @brief ACPI MADT MPS INTI Flags: Trigger mode edge (01b) */
#define ACPI_ISO_TRIGGER_EDGE 0x0004U
/** @brief ACPI MADT MPS INTI Flags: Trigger mode level (11b) */
#define ACPI_ISO_TRIGGER_LEVEL 0x000CU

/** @brief Current module name */
#define MODULE_NAME "X86 IO-APIC"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief x86 IO-APIC driver controller. */
typedef struct S_IOAPICController
{
  /** @brief IO-APIC base physical address */
  uintptr_t baseAddr;
  /** @brief IO-APIC mapping size */
  size_t mappingSize;
  /** @brief IO-APIC identifier. */
  uint8_t identifier;
  /** @brief IO-APIC version. */
  uint8_t version;
  /** @brief First IRQ handled by the current IO-APIC. */
  uint32_t gsib;
  /** @brief Last IRQ handled by the current IO-APIC. */
  uint32_t gsil;
  /** @brief The controller lock to avoid concurrent accesses */
  T_Spinlock lock;
  /** @brief On system with multiple IO-APICs link to the next */
  struct S_IOAPICController* pNext;
} S_IOAPICController;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the IO-APIC to ensure correctness of execution.
 *
 * @details Assert macro used by the IO-APIC to ensure correctness of execution.
 * Due to the critical nature of the IO-APIC, any error generates a kernel
 * panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define IOAPIC_ASSERT(COND, MSG, ERROR) {                 \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Reads into the IO APIC controller memory.
 *
 * @details Reads into the IO APIC controller memory.
 *
 * @param[in] pCtrl The controller to use.
 * @param[in] kRegister The register to read.
 *
 * @return The value contained in the register.
 */
static inline uint32_t _Read(S_IOAPICController* pCtrl,
                             const uint32_t     kRegister);

/**
 * @brief Writes to the IO APIC controller memory.
 *
 * @details Writes to the IO APIC controller memory.
 *
 * @param[in] pCtrl The controller to use.
 * @param[in] kRegister The register to write.
 * @param[in] kVal The value to write to the register.
 */
static inline void _Write(S_IOAPICController* pCtrl,
                          const uint32_t     kRegister,
                          const uint32_t     kVal);

/**
 * @brief Atomically updates a 64-bit IO-APIC redirection table entry.
 *
 * @details Masks the entry, writes the high 32-bit destination register, and
 * writes the low 32-bit configuration register under a single spinlock section.
 *
 * @param[in] pCtrl The IO-APIC controller.
 * @param[in] kIrqIdx The controller-relative IRQ index.
 * @param[in] kLowVal The low 32-bit redirection value.
 * @param[in] kHighVal The high 32-bit redirection value.
 */
static void _WriteRedirectionEntry(S_IOAPICController* pCtrl,
                                   const uint32_t      kIrqIdx,
                                   const uint32_t      kLowVal,
                                   const uint32_t      kHighVal);

/**
 * @brief Finds the IO-APIC controller responsible for a given GSI.
 *
 * @param[in] kGsi The Global System Interrupt number.
 *
 * @return Pointer to the matching IO-APIC controller, or NULL if not found.
 */
static S_IOAPICController* _FindControllerByGSI(const uint32_t kGsi);

/**
 * @brief Attaches the IO-APIC driver to the system.
 *
 * @details Attaches the IO-APIC driver to the system. This function will
 *  initialize the IO-APIC hardware and retreive the IO-APIC parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Sets the IRQ EOI for the desired IRQ number.
 *
 * @details Sets the IRQ EOI for the IRQ number given as parameter.
 *
 * @param[in] kIntNumber The interrupt number to set the EOI.
 */
static void _SetIRQEOI(const uint32_t kIntNumber);

/**
 * @brief Checks if the serviced interrupt is a spurious
 * interrupt. The function also handles the spurious interrupt.
 *
 * @details Checks if the serviced interrupt is a spurious
 * interrupt. The function also handles the spurious interrupt.
 *
 * @param[in] kIntNumber The interrupt number of the interrupt to
 * test.
 *
 * @return The function will return the interrupt type.
 * - INTERRUPT_TYPE_SPURIOUS if the current interrupt is a spurious one.
 * - INTERRUPT_TYPE_REGULAR if the current interrupt is a regular one.
 */
static E_InterruptType _HandleSpurious(const uint32_t kIntNumber);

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
 * entry will be created in the /proc/ioapic directory.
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
/** @brief IO-APIC driver instance. */
static S_LayerDriver  sX86IOAPICDriver =
{
  .pName         = "X86 IO-APIC Driver",
  .pDescription  = "X86 IO-APIC Driver for roOs",
  .pVersion      = "3.0",
  .layer         = 1,
  .pDriverAttach = _Attach
};

/** @brief IO-APIC interrupt driver instance. */
static S_InterruptDriver sIOAPICDriver =
{
  .pHandleSpurious      = _HandleSpurious,
  .pSetEndOfInterrupt   = _SetIRQEOI
};

/** @brief IO-APIC driver controller instance */
static S_IOAPICController* spDrvCtrl = NULL;

/** @brief CPU's spurious interrupt line */
static uint32_t sSpuriousIntLine;

/** @brief PROCFS main entry */
static S_ProcFSDirEntry* spProcFSMainEntry = NULL;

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

/** @brief PROCFS string */
static char sProcFSString[PROCFS_STRING_LENGTH] = {0};
/** @brief Length of the PROCFS string */
static size_t sProcFSStringLength = 0;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

 static inline uint32_t _Read(S_IOAPICController* pCtrl,
                             const uint32_t     kRegister)
{
  uint32_t value;
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pCtrl->lock);

  /* Get register value */
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOREGSEL), kRegister);
  value = _MMIORead32((void*)(pCtrl->baseAddr + IOWIN));

  SpinlockReleaseISR(&pCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return value;
}

static inline void _Write(S_IOAPICController* pCtrl,
                          const uint32_t     kRegister,
                          const uint32_t     kVal)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pCtrl->lock);

  /* Set register value */
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOREGSEL), kRegister);
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOWIN), kVal);

  SpinlockReleaseISR(&pCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static void _WriteRedirectionEntry(S_IOAPICController* pCtrl,
                                   const uint32_t      kIrqIdx,
                                   const uint32_t      kLowVal,
                                   const uint32_t      kHighVal)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pCtrl->lock);

  _MMIOWrite32((void*)(pCtrl->baseAddr + IOREGSEL), IOREDTBLXL(kIrqIdx));
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOWIN), IO_APIC_MASKED);
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOREGSEL), IOREDTBLXH(kIrqIdx));
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOWIN), kHighVal);
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOREGSEL), IOREDTBLXL(kIrqIdx));
  _MMIOWrite32((void*)(pCtrl->baseAddr + IOWIN), kLowVal);

  SpinlockReleaseISR(&pCtrl->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static S_IOAPICController* _FindControllerByGSI(const uint32_t kGsi)
{
  S_IOAPICController* pCtrl;

  pCtrl = spDrvCtrl;
  while (pCtrl != NULL)
  {
    if (kGsi >= pCtrl->gsib && kGsi < pCtrl->gsil)
    {
      break;
    }
    pCtrl = pCtrl->pNext;
  }

  return pCtrl;
}

static E_Return _Attach(void)
{
  S_IOAPICController*  pNewDrvCtrl;
  const S_IOAPICNode* kpIOAPICNode;
  E_Return            retCode;
  uint32_t            i;
  uint32_t            ioapicVerRegister;
  uintptr_t           ioApicPhysAddr;
  size_t              toMap;
  uint32_t            irqId;
  uint32_t            redirCount;

  /* Get CPU's spurious interrupt line */
  sSpuriousIntLine = CPUGetInterruptConfig()->spuriousInterruptLine;

  /* Get the IOAPICs */
  kpIOAPICNode = ACPIGetIOAPICList();
  while (kpIOAPICNode != NULL)
  {
    pNewDrvCtrl = KMallocNoFree(sizeof(S_IOAPICController));
    IOAPIC_ASSERT(pNewDrvCtrl != NULL,
                  "Failed to allocate memory for IO-APIC driver",
                  ERR_NO_MEMORY);

    memset(pNewDrvCtrl, 0, sizeof(S_IOAPICController));
    /* Link IO APIC controller */
    pNewDrvCtrl->pNext = spDrvCtrl;
    spDrvCtrl = pNewDrvCtrl;

    SPINLOCK_INIT(pNewDrvCtrl->lock);

    /* Map the IO APIC */
    ioApicPhysAddr = kpIOAPICNode->ioApic.ioApicAddr & ~PAGE_SIZE_MASK;
    toMap = IOAPIC_MEM_SIZE +
            (kpIOAPICNode->ioApic.ioApicAddr & PAGE_SIZE_MASK);
    toMap = (toMap + PAGE_SIZE_MASK) & ~PAGE_SIZE_MASK;

    pNewDrvCtrl->baseAddr = (uintptr_t)MemoryKernelMap(
                                            (void*)ioApicPhysAddr,
                                            toMap,
                                            MEMMGR_MAP_HARDWARE |
                                            MEMMGR_MAP_KERNEL   |
                                            MEMMGR_MAP_RW,
                                            &retCode);
    IOAPIC_ASSERT(retCode == NO_ERROR,
                  "Failed to map IO-APIC memory",
                  retCode);

    pNewDrvCtrl->baseAddr |= kpIOAPICNode->ioApic.ioApicAddr & PAGE_SIZE_MASK;
    pNewDrvCtrl->mappingSize = toMap;

    /* Setup the controller */
    pNewDrvCtrl->identifier = kpIOAPICNode->ioApic.ioApicId;
    pNewDrvCtrl->gsib = kpIOAPICNode->ioApic.globalSystemInterruptBase;

    /* Get the version and max IRQ number */
    ioapicVerRegister = _Read(pNewDrvCtrl, IOAPICVER);
    pNewDrvCtrl->version = (ioapicVerRegister & IOAPIC_VERSION_MASK) >>
                            IOAPIC_VERSION_SHIFT;

    redirCount = 1U + ((ioapicVerRegister & IOAPIC_REDIR_MASK) >> IOAPIC_REDIR_SHIFT);
    IOAPIC_ASSERT(redirCount <= IOAPIC_MAX_REDIR_ENTRIES,
                  "IO-APIC redirection count exceeds IOREGSEL range",
                  ERR_INVALID_VALUE);
    pNewDrvCtrl->gsil = pNewDrvCtrl->gsib + redirCount;

    /* Disable all IRQ for this IOAPIC */
    for (i = pNewDrvCtrl->gsib; i < pNewDrvCtrl->gsil; ++i)
    {
      irqId = i - pNewDrvCtrl->gsib;
      _WriteRedirectionEntry(pNewDrvCtrl, irqId, IO_APIC_MASKED, 0U);
    }

    KERNEL_DEBUG(IOAPIC_DRIVER_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Attached IO-APIC ID: %u, Version: %u, GSI %u / %u",
                  pNewDrvCtrl->identifier,
                  pNewDrvCtrl->version,
                  pNewDrvCtrl->gsib,
                  pNewDrvCtrl->gsil - 1);

    /* Go to next */
    kpIOAPICNode = kpIOAPICNode->pNext;
  }

  /* Register as interrupt controller */
  retCode = InterruptSetDriver(&sIOAPICDriver);
  IOAPIC_ASSERT(retCode == NO_ERROR,
                "Failed to register IO-APIC in interrupt manager",
                retCode);

  retCode = _CreateProcFSEntry();
  IOAPIC_ASSERT(retCode == NO_ERROR, "Failed to create ProcFS entry", retCode);

  return retCode;
}

static void _SetIRQEOI(const uint32_t kIntNumber)
{
  (void)kIntNumber;
  /* Calls the LAPIC EOI function */
  LAPICSetIRQEOI();
}

static E_InterruptType _HandleSpurious(const uint32_t kIntNumber)
{
  E_InterruptType intType;

  intType = INTERRUPT_TYPE_REGULAR;

  /* Check for LAPIC spurious interrupt. */
  if (kIntNumber == sSpuriousIntLine)
  {
    intType = INTERRUPT_TYPE_SPURIOUS;
  }

  return intType;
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
    if (pEntryOffset != NULL)
    {
      *pEntryOffset = 0;
    }
    else
    {
      pEntryOffset = (void*)-ENOMEM;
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
  E_Return                  retCode;
  const S_IOAPICController* kpCtrl;
  int32_t                   written;
  size_t                    remaining;

  retCode = ProcFSCreateEntry(PROCFS_DIR_PATH,
                              0444,
                              NULL,
                              &sProcFSOps,
                              NULL,
                              &spProcFSMainEntry);
  if (retCode == NO_ERROR)
  {
    if (spDrvCtrl != NULL)
    {
      sProcFSStringLength = 0U;
      kpCtrl = spDrvCtrl;
      while (kpCtrl != NULL && sProcFSStringLength < (PROCFS_STRING_LENGTH - 1U))
      {
        written = snprintf(sProcFSString + sProcFSStringLength,
                           PROCFS_STRING_LENGTH - sProcFSStringLength,
                           "Base Address: 0x%p\n"
                           "Mapping Size: %lu\n"
                           "Identifier: %u\n"
                           "Version: %u\n"
                           "First Interrupt: %u\n"
                           "Last Interrupt: %u\n"
                           "Spurious Interrupt Line: %u\n",
                           (void*)kpCtrl->baseAddr,
                           (uint64_t)kpCtrl->mappingSize,
                           kpCtrl->identifier,
                           kpCtrl->version,
                           kpCtrl->gsib,
                           kpCtrl->gsil - 1U,
                           sSpuriousIntLine);
        if (written > 0)
        {
          remaining = PROCFS_STRING_LENGTH - sProcFSStringLength - 1U;
          sProcFSStringLength += MIN((size_t)written, remaining);
        }
        kpCtrl = kpCtrl->pNext;
      }
    }
    else
    {
      written = snprintf(sProcFSString,
                         PROCFS_STRING_LENGTH,
                         "No IO-APIC detected\n");
      if (written > 0)
      {
        sProcFSStringLength = MIN((size_t)written,
                                  (size_t)(PROCFS_STRING_LENGTH - 1U));
      }
    }
  }

  return retCode;
}

void IOAPICSetupIRQ(const uint32_t            kIRQNumber,
                    const uint32_t            kInterruptLine,
                    const uint32_t            kCoreDestination,
                    const E_IOAPICTriggerMode kTriggerMode,
                    const E_IOAPICPolarity    kPolarity)
{
  uint32_t             registerLow;
  uint32_t             registerHigh;
  uint32_t             remapIRQ;
  uint32_t             lapicId;
  uint16_t             overrideFlags;
  E_IOAPICTriggerMode  effectiveTrigger;
  E_IOAPICPolarity     effectivePolarity;
  S_IOAPICController*  pCtrl;

  IOAPIC_ASSERT((kInterruptLine >= IOAPIC_MIN_VECTOR) &&
                (kInterruptLine <= IOAPIC_MAX_VECTOR),
                "Invalid interrupt vector for IO-APIC",
                ERR_INVALID_VALUE);

  /* Get the APIC infomartion */
  lapicId = CPUGetLAPICIdByCore(kCoreDestination);
  IOAPIC_ASSERT(lapicId < 0xFFU,
                "Invalid destination LAPIC ID",
                ERR_INVALID_VALUE);

  remapIRQ = ACPIGetRemapedIRQ(kIRQNumber);
  overrideFlags = ACPIGetIRQOverrideFlags(kIRQNumber);

  /* Find the controller */
  pCtrl = _FindControllerByGSI(remapIRQ);

  IOAPIC_ASSERT(pCtrl != NULL,
                "Failed to find the IO-APIC controller for the given IRQ",
                ERR_INVALID_VALUE);

  KERNEL_DEBUG(IOAPIC_DRIVER_DEBUG_ENABLED,
                MODULE_NAME,
                "Setting up IRQ %u on IO-APIC ID: %u, GSI %u / %u",
                kIRQNumber,
                pCtrl->identifier,
                pCtrl->gsib,
                pCtrl->gsil - 1);

  /* Apply ACPI MADT Interrupt Source Override polarity/trigger if specified */
  effectiveTrigger  = kTriggerMode;
  effectivePolarity = kPolarity;
  if ((overrideFlags & ACPI_ISO_TRIGGER_MASK) == ACPI_ISO_TRIGGER_EDGE)
  {
    effectiveTrigger = IOAPIC_TRIGGER_MODE_EDGE;
  }
  else if ((overrideFlags & ACPI_ISO_TRIGGER_MASK) == ACPI_ISO_TRIGGER_LEVEL)
  {
    effectiveTrigger = IOAPIC_TRIGGER_MODE_LEVEL;
  }

  if ((overrideFlags & ACPI_ISO_POLARITY_MASK) == ACPI_ISO_POLARITY_HIGH)
  {
    effectivePolarity = IOAPIC_POLARITY_HIGH;
  }
  else if ((overrideFlags & ACPI_ISO_POLARITY_MASK) == ACPI_ISO_POLARITY_LOW)
  {
    effectivePolarity = IOAPIC_POLARITY_LOW;
  }

  /* Update the IRQ number */
  remapIRQ -= pCtrl->gsib;

  /* Prepare the IRQ registers */
  registerLow  = kInterruptLine;
  registerHigh = (lapicId << 24);

  /* Setup the IRQ modes */
  registerLow |= IO_APIC_DELIVERY_FIXED | IO_APIC_DEST_PHYSICAL;
  if (effectiveTrigger == IOAPIC_TRIGGER_MODE_EDGE)
  {
    registerLow |= IO_APIC_TRIGGER_EDGE;
  }
  else
  {
    registerLow |= IO_APIC_TRIGGER_LEVEL;
  }

  if (effectivePolarity == IOAPIC_POLARITY_LOW)
  {
    registerLow |= IO_APIC_POLARITY_LOW;
  }
  else
  {
    registerLow |= IO_APIC_POLARITY_HIGH;
  }

  _WriteRedirectionEntry(pCtrl, remapIRQ, registerLow, registerHigh);
}

void IOAPICDisableIRQ(const uint32_t kIRQNumber)
{
  uint32_t            remapIRQ;
  S_IOAPICController* pCtrl;

  remapIRQ = ACPIGetRemapedIRQ(kIRQNumber);

  KERNEL_DEBUG(IOAPIC_DRIVER_DEBUG_ENABLED,
                MODULE_NAME,
                "Disabling IRQ %u on IO-APIC",
                kIRQNumber);

  /* Find the controller */
  pCtrl = _FindControllerByGSI(remapIRQ);

  IOAPIC_ASSERT(pCtrl != NULL,
                "Failed to find the IO-APIC controller for the given IRQ",
                ERR_INVALID_VALUE);

  /* Update the IRQ number */
  remapIRQ -= pCtrl->gsib;

  _WriteRedirectionEntry(pCtrl, remapIRQ, IO_APIC_MASKED, 0U);
}

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86IOAPICDriver);

/************************************ EOF *************************************/