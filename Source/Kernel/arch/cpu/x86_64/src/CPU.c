/*******************************************************************************
 * @file CPU.c
 *
 * @see X64CPU.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 28/06/2026
 *
 * @version 1.0
 *
 * @brief x64 CPU management functions
 *
 * @details x64 CPU manipulation functions. Wraps inline assembly calls for
 * ease of development.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <LAPIC.h>
#include <CPUID.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include <Memory.h>
#include <ProcFS.h>
#include <FastQueue.h>
#include <Scheduler.h>
#include <KernelHeap.h>
#include <DeviceTree.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <DriverManager.h>
#include <InterruptHandlers.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <X64Cpu.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "CPU_X64"

/** @brief Stores the procfs cpu entry name */
#define CPUS_PROCFS_DIR_PATH "cpuinfo"
/** @brief CPU info buffer size */
#define CPUINFO_BUFFER_SIZE 4096

/***************************
 * GDT Flags
 **************************/
/** @brief Kernel's 64 bits code segment descriptor. */
#define KERNEL_CS_64 0x08U
/** @brief Kernel's 64 bits data segment descriptor. */
#define KERNEL_DS_64 0x10U
/** @brief User's 64 bits data segment descriptor. */
#define USER_DS_64 0x18U
/** @brief User's 64 bits code segment descriptor. */
#define USER_CS_64 0x20U
/** @brief Kernel's TSS segment descriptor. */
#define TSS_SEGMENT 0x30U

/** @brief Kernel's 64 bits code segment base address. */
#define KERNEL_CODE_SEGMENT_BASE_64  0x00000000U
/** @brief Kernel's 64 bits code segment limit address. */
#define KERNEL_CODE_SEGMENT_LIMIT_64 0x000FFFFFU
/** @brief Kernel's 64 bits data segment base address. */
#define KERNEL_DATA_SEGMENT_BASE_64  0x00000000U
/** @brief Kernel's 64 bits data segment limit address. */
#define KERNEL_DATA_SEGMENT_LIMIT_64 0x000FFFFFU

/** @brief User's 64 bits code segment base address. */
#define USER_CODE_SEGMENT_BASE_64  0x00000000U
/** @brief User's 64 bits code segment limit address. */
#define USER_CODE_SEGMENT_LIMIT_64 0x000FFFFFU
/** @brief User's 64 bits data segment base address. */
#define USER_DATA_SEGMENT_BASE_64  0x00000000U
/** @brief User's 64 bits data segment limit address. */
#define USER_DATA_SEGMENT_LIMIT_64 0x000FFFFFU

/** @brief GDT Accessed Bit */
#define GDT_ACCESS_BYTE_ACCESSED 0x01
/** @brief GDT Readable / Writeable Bit */
#define GDT_ACCESS_BYTE_WR 0x02
/** @brief GDT Direction Grow Up Bit */
#define GDT_ACCESS_BYTE_GROW_UP 0x00U
/** @brief GDT Direction Grow Down Bit */
#define GDT_ACCESS_BYTE_GROW_DOWN 0x04U
/** @brief GDT Conforming Clear Bit */
#define GDT_ACCESS_BYTE_NON_CONFORMING 0x00U
/** @brief GDT Conforming Set Bit */
#define GDT_ACCESS_BYTE_CONFORMING 0x04U
/** @brief GDT Executable Bit */
#define GDT_ACCESS_BYTE_EXEC 0x08U
/** @brief GDT System Segment Type 16B TSS Available Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_16B_TSS_AVAIL 0x01U
/** @brief GDT System Segment Type LDT Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_LDT 0x02U
/** @brief GDT System Segment Type 16B TSS Busy Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_16B_TSS_BUSY 0x03U
/** @brief GDT System Segment Type 32B TSS Available Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_32B_TSS_AVAIL 0x09U
/** @brief GDT System Segment Type 64B TSS Available Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_64B_TSS_AVAIL 0x09U
/** @brief GDT System Segment Type 32B TSS Busy Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_32B_TSS_BUSY 0x0BU
/** @brief GDT System Segment Type 64B TSS Busy Bit */
#define GDT_ACCESS_BYTE_SYS_TYPE_64B_TSS_BUSY 0x0BU

/** @brief GDT Type System Bit */
#define GDT_ACCESS_BYTE_SYSTEM 0x00U
/** @brief GDT Type Code or Data Bit */
#define GDT_ACCESS_BYTE_CODE_DATA 0x10U
/** @brief GDT Descriptor Level Ring 0 Bit */
#define GDT_ACCESS_BYTE_RING0 0x00U
/** @brief GDT Descriptor Level Ring 1 Bit */
#define GDT_ACCESS_BYTE_RING1 0x20U
/** @brief GDT Descriptor Level Ring 2 Bit */
#define GDT_ACCESS_BYTE_RING2 0x40U
/** @brief GDT Descriptor Level Ring 3 Bit */
#define GDT_ACCESS_BYTE_RING3 0x60U
/** @brief GDT Present Bit */
#define GDT_ACCESS_BYTE_PRESENT 0x80U

/** @brief GDT Long Mode Flag */
#define GDT_FLAG_LONGMODE_CODE 0x2U
/** @brief GDT DB 16 Bits Flag */
#define GDT_FLAG_DB_16B 0x0U
/** @brief GDT DB 32 Bits Flag */
#define GDT_FLAG_DB_32B 0x4U
/** @brief GDT Granularity 1B Flag */
#define GDT_FLAG_GRANULARITY_1B 0x0U
/** @brief GDT Granularity 4K Flag */
#define GDT_FLAG_GRANULARITY_4K 0x8U

/***************************
 * IDT Flags
 **************************/
/** @brief IDT flag: storage segment. */
#define IDT_FLAG_STORAGE_SEG 0x10U
/** @brief IDT flag: privilege level, ring 0. */
#define IDT_FLAG_PL0 0x00U
/** @brief IDT flag: privilege level, ring 1. */
#define IDT_FLAG_PL1 0x20U
/** @brief IDT flag: privilege level, ring 2. */
#define IDT_FLAG_PL2 0x40U
/** @brief IDT flag: privilege level, ring 3. */
#define IDT_FLAG_PL3 0x60U
/** @brief IDT flag: interrupt present. */
#define IDT_FLAG_PRESENT 0x80U

/** @brief IDT flag: interrupt type task gate. */
#define IDT_TYPE_TASK_GATE 0x05U
/** @brief IDT flag: interrupt type interrupt gate. */
#define IDT_TYPE_INT_GATE  0x0EU
/** @brief IDT flag: interrupt type trap gate. */
#define IDT_TYPE_TRAP_GATE 0x0FU

/***************************
 * CPU Interrupt Lines
 **************************/
/** @brief Minimal customizable accepted interrupt line. */
#define MIN_INTERRUPT_LINE 0x20U
/** @brief Maximal customizable accepted interrupt line. */
#define MAX_INTERRUPT_LINE (IDT_ENTRY_COUNT - 1)
/** @brief Defines the spurious interrupt line */
#define SPURIOUS_INT_LINE MAX_INTERRUPT_LINE
/** @brief Defines the software interrupt number for scheduling. */
#define SCHEDULER_SW_INT_LINE 0x20U
/** @brief Defines the interrupt line used to handle IPIs */
#define CPU_IPI_INT_LINE 0x21U

/***************************
 * Misc CPU Definitions
 **************************/
/** @brief CPU MXCSR Precision Interrupt Mask */
#define MXCSR_PRECISION_EXC_MASK 0x00001000U
/** @brief CPU WP bit in CR0 */
#define CPU_WP_BIT_CR0 0x10000U
/** @brief CPU MXCSR default value */
#define FX_DATA_MXCSR_VALUE 0x1F80U
/** @brief Offset of the MXCSR in the Fx data region */
#define FX_DATA_MXCSR_OFFSET 24U

/** @brief Thread's initial EFLAGS register value. */
#define KERNEL_THREAD_INIT_RFLAGS 0x202U

/** @brief Double fault special stack size */
#define DOUBLE_FAULT_STACK_SIZE 0x1000U

/** @brief IPI send flag CPU mask */
#define CPU_IPI_SEND_TO_CPU_MASK (CPU_IPI_SEND_TO(0xFFFFFFFFU))

/** @brief Size in number of elements of the IPI queues */
#define IPI_QUEUE_SIZE 511U

/** @brief Magic values for signaling from syscall */
#define SIGNAL_FROM_SYSCALL_MAGIC 0xA5A5AD00D1FCA110ULL
/** @brief Magic value for signaling from interrupt */
#define SIGNAL_FROM_INTERRUPT_MAGIC 0x5A5A1000BEEFCAFEULL

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/**
 * @brief CPU IDT entry. Describes an entry in the IDT.
 */
typedef struct
{
  /** @brief ISR low address. */
  uint16_t offLow;
  /** @brief Code segment selector. */
  uint16_t cSel;
  /** @brief Entry IST number. */
  uint8_t ist;
  /** @brief Entry flags. */
  uint8_t flags;
  /** @brief ISR middle address. */
  uint16_t offMid;
  /** @brief ISR high address. */
  uint32_t offHi;
  /** @brief Must be zero. */
  uint32_t reserved;
} S_CPUIDTEntry;

/**
 * @brief Define the GDT pointer, contains the  address and limit of the GDT.
 */
typedef struct
{
  /** @brief The GDT size. */
  uint16_t size;
  /** @brief The GDT address. */
  uintptr_t base;

  /** @brief Alignement padding. */
  uint8_t padding[6];
}__attribute__((packed)) S_GDTPtr;

/**
 * @brief Define the IDT pointer, contains the  address and limit of the IDT.
 */
typedef struct
{
  /** @brief The IDT size. */
  uint16_t size;
  /** @brief The IDT address. */
  uintptr_t base;
}__attribute__((packed)) S_IDTPtr;

/**
 * @brief CPU TSS abstraction structure. This is the representation the kernel
 * has of an intel's TSS entry.
 */
typedef struct
{
  /** @brief Reserved entry */
  uint32_t reserved0;
  /** @brief RSP for RING0 value. */
  uint64_t rsp0;
  /** @brief RSP for RING1 value. */
  uint64_t rsp1;
  /** @brief RSP for RING2 value */
  uint64_t rsp2;
  /** @brief Reserved entry */
  uint64_t reserved1;
  /** @brief Interrupt ST 1 */
  uint64_t ist1;
  /** @brief Interrupt ST 2 */
  uint64_t ist2;
  /** @brief Interrupt ST 3 */
  uint64_t ist3;
  /** @brief Interrupt ST 4 */
  uint64_t ist4;
  /** @brief Interrupt ST 5 */
  uint64_t ist5;
  /** @brief Interrupt ST 6 */
  uint64_t ist6;
  /** @brief Interrupt ST 7 */
  uint64_t ist7;
  /** @brief Reserved entry */
  uint64_t reserved2;
  /** @brief IO privileges map */
  uint16_t ioMapBase;
  /** @brief Reserved entry */
  uint16_t reserved3;
} __attribute__((__packed__)) S_CPUTSSEntry;

/** @brief CPU config structure */
typedef struct
{
  /** @brief CPU GDT space in memory. */
  uint64_t gdt[CPU_GDT_SIZE];
  /** @brief Kernel GDT structure pointer */
  S_GDTPtr gdtPtr;
  /** @brief CPU TSS space in memory. */
  S_CPUTSSEntry tss;
  /** @brief Pointer to the end of the kernel stack for the CPU. */
  uintptr_t kernelStackEnd;
  /** @brief CPU physical addressing width */
  uint8_t physAddressWidth;
  /** @brief CPU virtual addressing width */
  uint8_t virtAddressWidth;
  /** @brief CPU virtual 1GB page support */
  bool cpu1GBPageSupport;
  /** @brief Store the advances CPU information */
  S_CPUInformation cpuInfo;
  /** @brief Stores the kernel-allocated CPU Id */
  uint32_t cpuId;
} S_CPUConfig;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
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
#define CPU_ASSERT(COND, MSG, ERROR) {            \
  if ((COND) == false)                            \
  {                                               \
    PANIC(ERROR, MODULE_NAME, MSG, false, false); \
  }                                               \
}

/**
 * @brief Safely appends formatted text into pInfoBuffer without size_t
 * underflow on snprintf truncation.
 *
 * @param[in] WRITTEN The number of bytes written to the buffer.
 * @param[in] BUF The buffer to append the formatted text.
 * @param[in] REM The remaining size of the buffer.
 * @param[in] TOTAL The total size of the buffer.
 * @param[in] ... The formatted text to append.
 */
#define APPEND_INFO(WRITTEN, BUF, REM, TOTAL, ...) do {           \
  WRITTEN = (size_t)snprintf((BUF), (REM), __VA_ARGS__);          \
  if (WRITTEN >= (REM))                                           \
  {                                                               \
    *(TOTAL) = *(TOTAL) - ((REM) > 0U ? 1U : 0U);                 \
    return;                                                       \
  }                                                               \
  (BUF) += WRITTEN;                                               \
  (REM) -= WRITTEN;                                               \
} while (0)

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Setups the generic kernel's IDT in memory and loads it in the IDT
 * register.
 *
 * @details Setups a simple IDT for the kernel. Fills the entries in the IDT
 * table by adding basic support to the x86 exception (interrutps 0 to 32).
 * The rest of the interrupts are not set.
 */
static void _SetupIDT(void);

/**
 * @brief Setups the kernel's GDT in memory and loads it in the GDT register.
 *
 * @param[out] pCPUConfig CPU configuration for which the GDT is initialized.
 *
 * @details Setups a GDT for the kernel. Fills the entries in the GDT table and
 * load the new GDT in the CPU's GDT register.
 * Once done, the function sets the segment registers (CS, DS, ES, FS, GS, SS)
 * of the CPU according to the kernel's settings.
 */
static void _SetupGDT(S_CPUConfig* pCPUConfig);


/**
 *  @brief Setups the main CPU TSS for the kernel.
 *
 * @param[out] pCPUConfig CPU configuration for which the TSS is initialized.
 *
 * @details Initializes the main CPU's TSS with kernel settings in memory and
 * loads it in the TSS register.
 */
static void _SetupTSS(S_CPUConfig* pCPUConfig);

/**
 * @brief Formats a GDT entry.
 *
 * @details Formats data given as parameter into a standard GDT entry.
 * The result is directly written in the memory pointed by the entry parameter.
 *
 * @param[out] pEntry The pointer to the entry structure to format.
 * @param[in] kBase  The base address of the segment for the GDT entry.
 * @param[in] kLimit The limit address of the segment for the GDT entry.
 * @param[in] kAccess The access bits of segment for the GDT entry.
 * @param[in] kFlags The flags to be set for the GDT entry.
 */
static void _FormatGDTEntry(uint64_t*      pEntry,
                            const uint32_t kBase,
                            const uint32_t kLimit,
                            const uint8_t  kAccess,
                            const uint8_t  kFlags);

/**
 * @brief Formats a TSS entry.
 *
 * @details Formats data given as parameter into a standard TSS entry.
 * The result is directly written in the memory pointed by the entry parameter.
 *
 * @param[out] pEntry The pointer to the entry structure to format.
 * @param[in] kBase  The base address of the segment for the TSS entry.
 * @param[in] kSize The size of the segment for the TSS entry.
 * @param[in] kAccess  The access byte of segment for the TSS entry.
 * @param[in] kFlags The flags to be set for the TSS entry.
 */
static void _FormatTSSEntry(uint64_t*      pEntry,
                            const uint64_t kBase,
                            const uint32_t kSize,
                            const uint8_t  kAccess,
                            const uint8_t  kFlags);

/**
 * @brief Formats an IDT entry.
 *
 * @details Formats data given as parameter into a standard IDT entry.
 * The result is directly written in the memory pointed by the entry parameter.
 *
 * @param[out] pEntry The pointer to the entry structure to format.
 * @param[in] kandler The handler function for the IDT entry.
 * @param[in] kType  The type of segment for the IDT entry.
 * @param[in] kFlags The flags to be set for the IDT entry.
 * @param[in] kIst The IST to be set for the IDT entry.
 */
static void _FormatIDTEntry(S_CPUIDTEntry*  pEntry,
                            const uintptr_t kHandler,
                            const uint8_t   kType,
                            const uint32_t  kFlags,
                            const uint8_t   kIst);

/**
 * @brief Checks the architecture's feature and requirements for roOs.
 *
 * @details Checks the architecture's feature and requirements for roOs. If a
 * requirement is not met, a kernel panic is raised.
 *
 * @param[in] kCPUId The ID of the CPU to validate.
 */
static void _ValidateArchitecture(const uint32_t kCPUId);

/**
 * @brief IPI interrupt handler.
 *
 * @details IPI interrupt handler. Based on the IPI parameters, the handler
 * dispatches the IPI request.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _IPIInterruptHandler(void);

/**
 * @brief Initializes the IPI mechanism.
 *
 * @details Initializes the IPI mechanism. This will create the IPI queues and
 * register the IPI interrupt line.
 */
static void _InitializeIPI(void);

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
 * entry will be created in the /proc/cpuinfo directory.
 *
 * @return The success state or the error code.
 */
static E_Return _CreateProcFSEntry(void);

/**
 * @brief Creates the CPU information string.
 * @details Creates the CPU information string. This function will fill the
 * buffer as much as possible and return the generated size in pInfoSize.
 *
 * @param[in] kpInfo The CPU information for which the string should be
 * generated.
 * @param[out] pInfoBuffer The buffer used to store the generated string.
 * @param[in, out] pInfoSize The buffer size. This is updated oncethe generation
 * is finished, with the actual size of the generated string.
 */
static void _GenerateCPUInfoString(const S_CPUInformation* kpInfo,
                                   char*                   pInfoBuffer,
                                   size_t*                 pInfoSize);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Kernel stacks base symbol. */
extern int8_t _KERNEL_STACKS_BASE;
/** @brief Stores the number of CPU that booted. */
extern volatile uint32_t _bootedCPUCount;
/** @brief Stores the support for xsaveopt. */
extern uint32_t _xSaveoptSupported;

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/

/** @brief CPU configuration table. */
static S_CPUConfig* spCPUConfiguration[SOC_MAX_CPU_COUNT];

/**@brief Stores the number of detected CPUs */
static uint32_t sNumberOfCPUs;

/** @brief CPU IDT space in memory. */
static S_CPUIDTEntry sIDT[IDT_ENTRY_COUNT] __attribute__((aligned(8)));

/** @brief Kernel IDT structure */
static S_IDTPtr sIDTPtr __attribute__((aligned(8)));

/** @brief Stores the Double Fault Exception Special Stack */
static uint8_t sDFStack[DOUBLE_FAULT_STACK_SIZE * SOC_MAX_CPU_COUNT] __attribute__((aligned(8)));

/** @brief Queues used to communicate with IPIs. */
static S_FastQueue*** spIPIRequestQueue;

/** @brief Stores the CPUs LAPIS identifiers. */
static uint32_t spCPUIds[SOC_MAX_CPU_COUNT];

/** @brief Stores the booted CPU state. */
static volatile bool sAllCPUBooted;

/** @brief Stores the scheduler initialization state. */
static volatile bool sSchedulerInit = false;

/** @brief Stores the boot CPU local data for bootstrap. */
static S_CPULocalData sBootCPULocalData =
{
  .pSelf           = &sBootCPULocalData,
  .cpuReservedData = NULL,
  .pCurrentThread  = NULL,
  .pCurrentProcess = NULL,
  .cpuId           = 0U
};

/** @brief Stores the CPU interrupt handlers entry point */
static uintptr_t sIntHandlerTable[IDT_ENTRY_COUNT] =
{
  (uintptr_t)IntHandler0,
  (uintptr_t)IntHandler1,
  (uintptr_t)IntHandler2,
  (uintptr_t)IntHandler3,
  (uintptr_t)IntHandler4,
  (uintptr_t)IntHandler5,
  (uintptr_t)IntHandler6,
  (uintptr_t)IntHandler7,
  (uintptr_t)IntHandler8,
  (uintptr_t)IntHandler9,
  (uintptr_t)IntHandler10,
  (uintptr_t)IntHandler11,
  (uintptr_t)IntHandler12,
  (uintptr_t)IntHandler13,
  (uintptr_t)IntHandler14,
  (uintptr_t)IntHandler15,
  (uintptr_t)IntHandler16,
  (uintptr_t)IntHandler17,
  (uintptr_t)IntHandler18,
  (uintptr_t)IntHandler19,
  (uintptr_t)IntHandler20,
  (uintptr_t)IntHandler21,
  (uintptr_t)IntHandler22,
  (uintptr_t)IntHandler23,
  (uintptr_t)IntHandler24,
  (uintptr_t)IntHandler25,
  (uintptr_t)IntHandler26,
  (uintptr_t)IntHandler27,
  (uintptr_t)IntHandler28,
  (uintptr_t)IntHandler29,
  (uintptr_t)IntHandler30,
  (uintptr_t)IntHandler31,
  (uintptr_t)IntHandler32,
  (uintptr_t)IntHandler33,
  (uintptr_t)IntHandler34,
  (uintptr_t)IntHandler35,
  (uintptr_t)IntHandler36,
  (uintptr_t)IntHandler37,
  (uintptr_t)IntHandler38,
  (uintptr_t)IntHandler39,
  (uintptr_t)IntHandler40,
  (uintptr_t)IntHandler41,
  (uintptr_t)IntHandler42,
  (uintptr_t)IntHandler43,
  (uintptr_t)IntHandler44,
  (uintptr_t)IntHandler45,
  (uintptr_t)IntHandler46,
  (uintptr_t)IntHandler47,
  (uintptr_t)IntHandler48,
  (uintptr_t)IntHandler49,
  (uintptr_t)IntHandler50,
  (uintptr_t)IntHandler51,
  (uintptr_t)IntHandler52,
  (uintptr_t)IntHandler53,
  (uintptr_t)IntHandler54,
  (uintptr_t)IntHandler55,
  (uintptr_t)IntHandler56,
  (uintptr_t)IntHandler57,
  (uintptr_t)IntHandler58,
  (uintptr_t)IntHandler59,
  (uintptr_t)IntHandler60,
  (uintptr_t)IntHandler61,
  (uintptr_t)IntHandler62,
  (uintptr_t)IntHandler63,
  (uintptr_t)IntHandler64,
  (uintptr_t)IntHandler65,
  (uintptr_t)IntHandler66,
  (uintptr_t)IntHandler67,
  (uintptr_t)IntHandler68,
  (uintptr_t)IntHandler69,
  (uintptr_t)IntHandler70,
  (uintptr_t)IntHandler71,
  (uintptr_t)IntHandler72,
  (uintptr_t)IntHandler73,
  (uintptr_t)IntHandler74,
  (uintptr_t)IntHandler75,
  (uintptr_t)IntHandler76,
  (uintptr_t)IntHandler77,
  (uintptr_t)IntHandler78,
  (uintptr_t)IntHandler79,
  (uintptr_t)IntHandler80,
  (uintptr_t)IntHandler81,
  (uintptr_t)IntHandler82,
  (uintptr_t)IntHandler83,
  (uintptr_t)IntHandler84,
  (uintptr_t)IntHandler85,
  (uintptr_t)IntHandler86,
  (uintptr_t)IntHandler87,
  (uintptr_t)IntHandler88,
  (uintptr_t)IntHandler89,
  (uintptr_t)IntHandler90,
  (uintptr_t)IntHandler91,
  (uintptr_t)IntHandler92,
  (uintptr_t)IntHandler93,
  (uintptr_t)IntHandler94,
  (uintptr_t)IntHandler95,
  (uintptr_t)IntHandler96,
  (uintptr_t)IntHandler97,
  (uintptr_t)IntHandler98,
  (uintptr_t)IntHandler99,
  (uintptr_t)IntHandler100,
  (uintptr_t)IntHandler101,
  (uintptr_t)IntHandler102,
  (uintptr_t)IntHandler103,
  (uintptr_t)IntHandler104,
  (uintptr_t)IntHandler105,
  (uintptr_t)IntHandler106,
  (uintptr_t)IntHandler107,
  (uintptr_t)IntHandler108,
  (uintptr_t)IntHandler109,
  (uintptr_t)IntHandler110,
  (uintptr_t)IntHandler111,
  (uintptr_t)IntHandler112,
  (uintptr_t)IntHandler113,
  (uintptr_t)IntHandler114,
  (uintptr_t)IntHandler115,
  (uintptr_t)IntHandler116,
  (uintptr_t)IntHandler117,
  (uintptr_t)IntHandler118,
  (uintptr_t)IntHandler119,
  (uintptr_t)IntHandler120,
  (uintptr_t)IntHandler121,
  (uintptr_t)IntHandler122,
  (uintptr_t)IntHandler123,
  (uintptr_t)IntHandler124,
  (uintptr_t)IntHandler125,
  (uintptr_t)IntHandler126,
  (uintptr_t)IntHandler127,
  (uintptr_t)IntHandler128,
  (uintptr_t)IntHandler129,
  (uintptr_t)IntHandler130,
  (uintptr_t)IntHandler131,
  (uintptr_t)IntHandler132,
  (uintptr_t)IntHandler133,
  (uintptr_t)IntHandler134,
  (uintptr_t)IntHandler135,
  (uintptr_t)IntHandler136,
  (uintptr_t)IntHandler137,
  (uintptr_t)IntHandler138,
  (uintptr_t)IntHandler139,
  (uintptr_t)IntHandler140,
  (uintptr_t)IntHandler141,
  (uintptr_t)IntHandler142,
  (uintptr_t)IntHandler143,
  (uintptr_t)IntHandler144,
  (uintptr_t)IntHandler145,
  (uintptr_t)IntHandler146,
  (uintptr_t)IntHandler147,
  (uintptr_t)IntHandler148,
  (uintptr_t)IntHandler149,
  (uintptr_t)IntHandler150,
  (uintptr_t)IntHandler151,
  (uintptr_t)IntHandler152,
  (uintptr_t)IntHandler153,
  (uintptr_t)IntHandler154,
  (uintptr_t)IntHandler155,
  (uintptr_t)IntHandler156,
  (uintptr_t)IntHandler157,
  (uintptr_t)IntHandler158,
  (uintptr_t)IntHandler159,
  (uintptr_t)IntHandler160,
  (uintptr_t)IntHandler161,
  (uintptr_t)IntHandler162,
  (uintptr_t)IntHandler163,
  (uintptr_t)IntHandler164,
  (uintptr_t)IntHandler165,
  (uintptr_t)IntHandler166,
  (uintptr_t)IntHandler167,
  (uintptr_t)IntHandler168,
  (uintptr_t)IntHandler169,
  (uintptr_t)IntHandler170,
  (uintptr_t)IntHandler171,
  (uintptr_t)IntHandler172,
  (uintptr_t)IntHandler173,
  (uintptr_t)IntHandler174,
  (uintptr_t)IntHandler175,
  (uintptr_t)IntHandler176,
  (uintptr_t)IntHandler177,
  (uintptr_t)IntHandler178,
  (uintptr_t)IntHandler179,
  (uintptr_t)IntHandler180,
  (uintptr_t)IntHandler181,
  (uintptr_t)IntHandler182,
  (uintptr_t)IntHandler183,
  (uintptr_t)IntHandler184,
  (uintptr_t)IntHandler185,
  (uintptr_t)IntHandler186,
  (uintptr_t)IntHandler187,
  (uintptr_t)IntHandler188,
  (uintptr_t)IntHandler189,
  (uintptr_t)IntHandler190,
  (uintptr_t)IntHandler191,
  (uintptr_t)IntHandler192,
  (uintptr_t)IntHandler193,
  (uintptr_t)IntHandler194,
  (uintptr_t)IntHandler195,
  (uintptr_t)IntHandler196,
  (uintptr_t)IntHandler197,
  (uintptr_t)IntHandler198,
  (uintptr_t)IntHandler199,
  (uintptr_t)IntHandler200,
  (uintptr_t)IntHandler201,
  (uintptr_t)IntHandler202,
  (uintptr_t)IntHandler203,
  (uintptr_t)IntHandler204,
  (uintptr_t)IntHandler205,
  (uintptr_t)IntHandler206,
  (uintptr_t)IntHandler207,
  (uintptr_t)IntHandler208,
  (uintptr_t)IntHandler209,
  (uintptr_t)IntHandler210,
  (uintptr_t)IntHandler211,
  (uintptr_t)IntHandler212,
  (uintptr_t)IntHandler213,
  (uintptr_t)IntHandler214,
  (uintptr_t)IntHandler215,
  (uintptr_t)IntHandler216,
  (uintptr_t)IntHandler217,
  (uintptr_t)IntHandler218,
  (uintptr_t)IntHandler219,
  (uintptr_t)IntHandler220,
  (uintptr_t)IntHandler221,
  (uintptr_t)IntHandler222,
  (uintptr_t)IntHandler223,
  (uintptr_t)IntHandler224,
  (uintptr_t)IntHandler225,
  (uintptr_t)IntHandler226,
  (uintptr_t)IntHandler227,
  (uintptr_t)IntHandler228,
  (uintptr_t)IntHandler229,
  (uintptr_t)IntHandler230,
  (uintptr_t)IntHandler231,
  (uintptr_t)IntHandler232,
  (uintptr_t)IntHandler233,
  (uintptr_t)IntHandler234,
  (uintptr_t)IntHandler235,
  (uintptr_t)IntHandler236,
  (uintptr_t)IntHandler237,
  (uintptr_t)IntHandler238,
  (uintptr_t)IntHandler239,
  (uintptr_t)IntHandler240,
  (uintptr_t)IntHandler241,
  (uintptr_t)IntHandler242,
  (uintptr_t)IntHandler243,
  (uintptr_t)IntHandler244,
  (uintptr_t)IntHandler245,
  (uintptr_t)IntHandler246,
  (uintptr_t)IntHandler247,
  (uintptr_t)IntHandler248,
  (uintptr_t)IntHandler249,
  (uintptr_t)IntHandler250,
  (uintptr_t)IntHandler251,
  (uintptr_t)IntHandler252,
  (uintptr_t)IntHandler253,
  (uintptr_t)IntHandler254,
  (uintptr_t)IntHandler255
};

/** @brief Defines the CPU interrupt configuration */
const S_CPUInterruptConfiguration ksInterruptConfig =
{
  .totalInterruptLines    = IDT_ENTRY_COUNT,
  .minFreeInterruptLine   = MIN_INTERRUPT_LINE,
  .maxFreeInterruptLine   = MAX_INTERRUPT_LINE,
  .schedulerInterruptLine = SCHEDULER_SW_INT_LINE,
  .spuriousInterruptLine  = SPURIOUS_INT_LINE,
  .ipiInterruptLine       = CPU_IPI_INT_LINE,
};

/** @brief ProcFS entry for the CPU driver  */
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

/** @brief CPU local data pointer */
static S_CPULocalData* spCPULocalData;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _SetupIDT(void)
{
  uint32_t i;

  /* Blank the IDT */
  memset(sIDT, 0, sizeof(S_CPUIDTEntry) * IDT_ENTRY_COUNT);

  /* Set interrupt handlers for each interrupt */
  for (i = 0; i < IDT_ENTRY_COUNT; ++i)
  {
    if (i == DOUBLE_FAULT_EXC_LINE)
    {
      _FormatIDTEntry(&sIDT[i],
                      sIntHandlerTable[i],
                      IDT_TYPE_INT_GATE,
                      IDT_FLAG_PRESENT | IDT_FLAG_PL0,
                      1);
    }
    else
    {
      _FormatIDTEntry(&sIDT[i],
                      sIntHandlerTable[i],
                      IDT_TYPE_INT_GATE,
                      IDT_FLAG_PRESENT | IDT_FLAG_PL0,
                      0);
    }
  }

  /* Set the IDT descriptor */
  sIDTPtr.size = ((sizeof(S_CPUIDTEntry) * IDT_ENTRY_COUNT) - 1);
  sIDTPtr.base = (uintptr_t)&sIDT;

  /* Load the IDT */
  __asm__ __volatile__("lidt %0"
                       :
                       : "m" (sIDTPtr));

}

static void _SetupGDT(S_CPUConfig* pCPUConfig)
{
  /************************************
   * KERNEL GDT ENTRIES
   ***********************************/
  /* Set the kernel 64 bits code descriptor */
  const uint32_t kKernelCode64SegFlags  = GDT_FLAG_LONGMODE_CODE |
                                          GDT_FLAG_GRANULARITY_4K;
  const uint32_t kKernelCode64SegAccess = GDT_ACCESS_BYTE_EXEC           |
                                          GDT_ACCESS_BYTE_WR             |
                                          GDT_ACCESS_BYTE_CODE_DATA      |
                                          GDT_ACCESS_BYTE_PRESENT        |
                                          GDT_ACCESS_BYTE_NON_CONFORMING |
                                          GDT_ACCESS_BYTE_RING0;

  /* Set the kernel 64 bits data descriptor */
  const uint32_t kKernelData64SegFlags  = GDT_FLAG_DB_32B |
                                          GDT_FLAG_GRANULARITY_4K;
  const uint32_t kKernelData64SegAccess = GDT_ACCESS_BYTE_WR        |
                                          GDT_ACCESS_BYTE_CODE_DATA |
                                          GDT_ACCESS_BYTE_PRESENT   |
                                          GDT_ACCESS_BYTE_GROW_UP   |
                                          GDT_ACCESS_BYTE_RING0;

  /* Set the user 64 bits code descriptor */
  const uint32_t kUserCode64SegFlags  = GDT_FLAG_LONGMODE_CODE |
                                        GDT_FLAG_GRANULARITY_4K;
  const uint32_t kUserCode64SegAccess = GDT_ACCESS_BYTE_EXEC           |
                                        GDT_ACCESS_BYTE_WR             |
                                        GDT_ACCESS_BYTE_CODE_DATA      |
                                        GDT_ACCESS_BYTE_PRESENT        |
                                        GDT_ACCESS_BYTE_NON_CONFORMING |
                                        GDT_ACCESS_BYTE_RING3;

  /* Set the user 64 bits data descriptor */
  const uint32_t kUserData64SegFlags = GDT_FLAG_DB_32B |
                                       GDT_FLAG_GRANULARITY_4K;

  const uint32_t kUserData64SegAccess = GDT_ACCESS_BYTE_WR        |
                                        GDT_ACCESS_BYTE_CODE_DATA |
                                        GDT_ACCESS_BYTE_PRESENT   |
                                        GDT_ACCESS_BYTE_GROW_UP   |
                                        GDT_ACCESS_BYTE_RING3;

  /************************************
   * TSS ENTRY
   ***********************************/
  const uint32_t kTssSegFlags  = 0;
  const uint32_t kTssSegAccess = GDT_ACCESS_BYTE_EXEC     |
                                 GDT_ACCESS_BYTE_ACCESSED |
                                 GDT_ACCESS_BYTE_PRESENT  |
                                 GDT_ACCESS_BYTE_SYSTEM;

  /* Blank the GDT, set the NULL descriptor */
  memset(&pCPUConfig->gdt, 0, sizeof(pCPUConfig->gdt));

  /* Load the segments */
  _FormatGDTEntry(&pCPUConfig->gdt[KERNEL_CS_64 / 8],
                  KERNEL_CODE_SEGMENT_BASE_64,
                  KERNEL_CODE_SEGMENT_LIMIT_64,
                  kKernelCode64SegAccess,
                  kKernelCode64SegFlags);

  _FormatGDTEntry(&pCPUConfig->gdt[KERNEL_DS_64 / 8],
                  KERNEL_DATA_SEGMENT_BASE_64,
                  KERNEL_DATA_SEGMENT_LIMIT_64,
                  kKernelData64SegAccess,
                  kKernelData64SegFlags);

  _FormatGDTEntry(&pCPUConfig->gdt[USER_CS_64 / 8],
                  USER_CODE_SEGMENT_BASE_64,
                  USER_CODE_SEGMENT_LIMIT_64,
                  kUserCode64SegAccess,
                  kUserCode64SegFlags);

  _FormatGDTEntry(&pCPUConfig->gdt[USER_DS_64 / 8],
                  USER_DATA_SEGMENT_BASE_64,
                  USER_DATA_SEGMENT_LIMIT_64,
                  kUserData64SegAccess,
                  kUserData64SegFlags);

  _FormatTSSEntry(&pCPUConfig->gdt[TSS_SEGMENT / 8],
                  (uintptr_t)&pCPUConfig->tss,
                  sizeof(S_CPUTSSEntry) - 1,
                  kTssSegAccess,
                  kTssSegFlags);

  /* Set the GDT descriptor */
  pCPUConfig->gdtPtr.size = (sizeof(pCPUConfig->gdt) - 1);
  pCPUConfig->gdtPtr.base = (uintptr_t)&pCPUConfig->gdt;

  /* Load the GDT */
  __asm__ __volatile__("lgdt %0"
                       :
                       : "m" (pCPUConfig->gdtPtr));

  /* Load segment selectors with a far jump for CS*/
  __asm__ __volatile__("movw %w0,%%ds\n\t"
                       "movw %w0,%%es\n\t"
                       "movw %w0,%%ss\n\t"
                       :
                       : "r" (KERNEL_DS_64));
  __asm__ __volatile__("mov %0, %%rax\n\t"
                       "push %%rax\n\t"
                       "movabs $new_gdt_seg_, %%rax\n\t"
                       "push %%rax\n\t"
                       "lretq\n\t"
                       "new_gdt_seg_: \n\t"
                       :
                       : "i" (KERNEL_CS_64)
                       : "rax");

  /* Load the TSS */
  __asm__ __volatile__("ltr %0"
                       :
                       : "rm" ((uint16_t)(TSS_SEGMENT)));
}

static void _SetupTSS(S_CPUConfig* pCPUConfig)
{
  /* Blank the TSS */
  memset(&pCPUConfig->tss, 0, sizeof(S_CPUTSSEntry));

  /* Setup the ISTs */
  pCPUConfig->tss.ist1      = (uintptr_t)sDFStack +
                              (DOUBLE_FAULT_STACK_SIZE *
                               (pCPUConfig->cpuId + 1)) - ALIGN_16_BYTES;
  pCPUConfig->tss.rsp0      = ALIGN_DOWN(pCPUConfig->kernelStackEnd -
                                         ALIGN_16_BYTES,
                                         ALIGN_16_BYTES);
  pCPUConfig->tss.ioMapBase = sizeof(S_CPUTSSEntry);
}

static void _FormatGDTEntry(uint64_t*      pEntry,
                            const uint32_t kBase,
                            const uint32_t kLimit,
                            const uint8_t  kAccess,
                            const uint8_t  kFlags)
{
  *((uint32_t*)pEntry) = ((kBase & 0xFFFF) << 16) | (kLimit & 0xFFFF);
  *(((uint32_t*)pEntry) + 1) = ((kBase >> 16) & 0xFF) |
                               (kAccess << 8)         |
                               (kLimit & 0x000F0000)  |
                               ((kFlags & 0xF) << 20) |
                               (kBase & 0xFF000000);
}

static void _FormatTSSEntry(uint64_t*      pEntry,
                            const uint64_t kBase,
                            const uint32_t kSize,
                            const uint8_t  kAccess,
                            const uint8_t  kFlags)
{
  *((uint32_t*)pEntry) = ((kBase & 0xFFFF) << 16) | (kSize & 0xFFFF);
  *(((uint32_t*)pEntry) + 1) = ((kBase >> 16) & 0xFF) |
                               (kAccess << 8)         |
                               (kSize & 0x000F0000)   |
                               (kFlags << 20)         |
                               (kBase & 0xFF000000);
  *(((uint32_t*)pEntry) + 2) = (kBase >> 32) & 0xFFFFFFFF;
  *(((uint32_t*)pEntry) + 3) = 0;
}

static void _FormatIDTEntry(S_CPUIDTEntry*  pEntry,
                            const uintptr_t kHandler,
                            const uint8_t   kType,
                            const uint32_t  kFlags,
                            const uint8_t   kIst)
{
  /* Set offset */
  pEntry->offLow = kHandler & 0x000000000000FFFF;
  pEntry->offMid = (kHandler >> 16) & 0x000000000000FFFF;
  pEntry->offHi  = (kHandler >> 32) & 0x00000000FFFFFFFF;

  /* Set selector and flags */
  pEntry->cSel  = KERNEL_CS_64;
  pEntry->flags = (kFlags & 0xF0) | (kType & 0x0F);

  /* Set the rest of the attributes */
  pEntry->ist      = kIst;
  pEntry->reserved = 0;
}

static void _ValidateArchitecture(const uint32_t kCPUId)
{
  uint32_t          cr0Reg;
  S_CPUInformation* pNewCpuInfo;

  /* Link */
  pNewCpuInfo = &spCPUConfiguration[kCPUId]->cpuInfo;

  /* CPU identifier */
  pNewCpuInfo->id = kCPUId;

  /* Get the informations from CPUID */
  CPUIDAnalyzeCPU(pNewCpuInfo);

  /* Validate basic features */
  CPU_ASSERT(pNewCpuInfo->flags.fpu,
             "CPU does not support FPU",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.tsc,
             "CPU does not support TSC",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.apic,
             "CPU does not support APIC",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.pat,
             "CPU does not support PAT",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.fxsr,
             "CPU does not support FX instructions",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.xsave,
             "CPU does not support XSAVE/XRSTOR instructions",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.sse,
             "CPU does not support SSE",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.sse2,
             "CPU does not support SSE2",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.lm,
             "CPU is not 64 bits",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.lahf_lm,
             "CPU is not 64 bits",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->flags.syscall,
             "CPU does not support SYSCALL",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(pNewCpuInfo->physAddressWidth != 0 &&
             pNewCpuInfo->virtAddressWidth != 0,
             "CPU addressing width unavailable",
             ERR_NOT_SUPPORTED);
  CPU_ASSERT(KERNEL_VIRTUAL_ADDR_WIDTH == pNewCpuInfo->virtAddressWidth,
             "CPU addressing width incompatible with virtual address width",
             ERR_NOT_SUPPORTED);

  spCPUConfiguration[kCPUId]->cpu1GBPageSupport = pNewCpuInfo->flags.page1gb;
  spCPUConfiguration[kCPUId]->physAddressWidth = pNewCpuInfo->physAddressWidth;
  spCPUConfiguration[kCPUId]->virtAddressWidth = pNewCpuInfo->virtAddressWidth;

  /* Save the global support to xsaveopt */
  _xSaveoptSupported = pNewCpuInfo->flags.xsaveopt;

  if (pNewCpuInfo->id != 0)
  {
    /* Validate uniformity*/
    CPU_ASSERT(
      (pNewCpuInfo->flags.page1gb == spCPUConfiguration[0]->cpu1GBPageSupport &&
       pNewCpuInfo->physAddressWidth == spCPUConfiguration[0]->physAddressWidth &&
       pNewCpuInfo->virtAddressWidth == spCPUConfiguration[0]->virtAddressWidth),
      "Heterogenous configuration detected.",
      ERR_NOT_SUPPORTED);
  }

  /* Get the WP bit */
  __asm__ __volatile__ ("mov %%cr0, %%rax\n\t"
                        "mov %%eax, %0\n\t"
                        : "=m" (cr0Reg)
                        : /* no input */
                        : "%rax");
  pNewCpuInfo->wp = (cr0Reg & CPU_WP_BIT_CR0) == CPU_WP_BIT_CR0;
}

static bool _IPIInterruptHandler(void)
{
  S_IPIParameters params;
  bool            available;
  bool            doSchedule;
  uint32_t        i;
  uint32_t        cpuId;

  InterruptSetEOI(ksInterruptConfig.ipiInterruptLine);

  /* Get the next IPI request */
  doSchedule = false;
  cpuId = CPUGetId();
  for (i = 0; i < sNumberOfCPUs; ++i)
  {
    available = FQueuePop(spIPIRequestQueue[cpuId][i], (void*)&params);
    while (available == true)
    {
      /* Dispatch */
      switch (params.function)
      {
        case IPI_FUNC_PANIC:
          KernelPanicSecondary();
          break;
        case IPI_FUNC_TLB_INVAL:
          CPUInvalidateTLBEntry((uintptr_t)params.pData);
          break;
        case IPI_FUNC_SCHEDULE:
          doSchedule = true;
          break;
        default:
          PANIC(ERR_EXCEEDED_LIMIT,
                MODULE_NAME,
                "Unknown IPI function",
                false,
                false);
      }
      available = FQueuePop(spIPIRequestQueue[cpuId][i], (void*)&params);
    }
  }

  return doSchedule;
}

static void _InitializeIPI(void)
{
  uint32_t i;
  uint32_t j;
  E_Return error;

  /* Create the IPI queues */
  spIPIRequestQueue = KMallocNoFree(sizeof(S_FastQueue**) * sNumberOfCPUs);
  CPU_ASSERT(spIPIRequestQueue != NULL,
             "Failed to allocate IPI queues",
             ERR_NO_MEMORY);
  for (i = 0; i < sNumberOfCPUs; ++i)
  {
    spIPIRequestQueue[i] = KMallocNoFree(sizeof(S_FastQueue*) * sNumberOfCPUs);
    CPU_ASSERT(spIPIRequestQueue[i] != NULL,
               "Failed to allocate IPI queues",
               ERR_NO_MEMORY);
    for (j = 0; j < sNumberOfCPUs; ++j)
    {
      spIPIRequestQueue[i][j] = FQueueCreate(IPI_QUEUE_SIZE,
                                             sizeof(S_IPIParameters));
      CPU_ASSERT(spIPIRequestQueue[i][j] != NULL,
                 "Failed to create IPI queue",
                 ERR_NO_MEMORY);
    }
  }

  /* Register the IPI interrupt */
  error = InterruptRegister(ksInterruptConfig.ipiInterruptLine,
                            _IPIInterruptHandler);
  CPU_ASSERT(error == NO_ERROR, "Failed to register IPI interrupt", error);
}

void CPUInit(void)
{
  E_Return error;

  sNumberOfCPUs = 1;

  /* Setup the shared IDT */
  _SetupIDT();

  /* Point GS.base at bootstrap local storage never faults before SchedulerInit() */
  __asm__ __volatile__("wrmsr\n\t"
                       :
                       : "a"(((uintptr_t)&sBootCPULocalData) & 0xFFFFFFFFU),
                         "d"((uintptr_t)&sBootCPULocalData >> 32),
                         "c"(0xC0000101U)
                       : "memory");

  spCPUConfiguration[0] = KMallocNoFree(sizeof(S_CPUConfig));
  CPU_ASSERT(spCPUConfiguration[0] != NULL,
             "Failed to allocate CPU configuration",
             ERR_NO_MEMORY);

  memset(spCPUConfiguration[0], 0, sizeof(S_CPUConfig));
  /* Set the main CPU kernel stack */
  spCPUConfiguration[0]->kernelStackEnd = ((uintptr_t)&_KERNEL_STACKS_BASE) +
                                           KERNEL_STACK_SIZE - 1;
  spCPUConfiguration[0]->cpuId = 0;
  /* Setup the main CPU GDT and TSS */
  _SetupTSS(spCPUConfiguration[0]);
  _SetupGDT(spCPUConfiguration[0]);

  /* Validate architecture */
  _ValidateArchitecture(0);

  /* Init the procfs entries */
  error = _CreateProcFSEntry();
  CPU_ASSERT(error == NO_ERROR, "Failed to create ProcFS entry", error);

  /* Initialize the system calls */
  CPUSystemCallInit((uintptr_t)&CPUSyscallHandler, USER_CS_64, KERNEL_CS_64);

  sAllCPUBooted = false;
}

void CPUSetupLAPICIds(void)
{
  const S_LAPICNode* kpLapicNode;
  uint32_t           i;

  spCPUIds[0] = LAPICGetLAPICId();

  /* Check if we need to enable more CPUs */
  kpLapicNode = ACPIGetLAPICList();
  i = 1;
  while (kpLapicNode != NULL && i < SOC_MAX_CPU_COUNT)
  {
    /* If not self */
    if (spCPUIds[0] != kpLapicNode->lapic.lapicId &&
        (kpLapicNode->lapic.flags & 0x3U) != 0)
    {
      spCPUIds[i] = kpLapicNode->lapic.lapicId;
      ++i;
    }

    /* Go to next */
    kpLapicNode = kpLapicNode->pNext;
  }
}

void CPUStartSMP(void)
{
  const S_LAPICNode* kpLapicNode;
  uint32_t           nextCoreId;

  /* Check if the LAPIC driver was registered */
  CPU_ASSERT(_bootedCPUCount == 1,
             "Multiple CPUs already started.",
             ERR_UNAUTHORIZED_ACTION);

  sSchedulerInit = true;

  /* Initialize IPIs */
  _InitializeIPI();

  /* Check if we need to enable more CPUs */
  spCPUIds[0] = LAPICGetLAPICId();
  kpLapicNode = ACPIGetLAPICList();
  nextCoreId = 1;
  while (kpLapicNode != NULL && nextCoreId < SOC_MAX_CPU_COUNT)
  {
    /* If not self */
    if (spCPUIds[0] != kpLapicNode->lapic.lapicId)
    {
      /* Check if CPU can be started */
      if ((kpLapicNode->lapic.flags & 0x3U) != 0)
      {
        spCPUIds[nextCoreId++] = kpLapicNode->lapic.lapicId;
        /* Start the CPU */
        LAPICStartCpu(kpLapicNode->lapic.lapicId);
      }
    }

    /* Go to next */
    kpLapicNode = kpLapicNode->pNext;
  }

  /* Wait for all CPU to have booted */
  while (_bootedCPUCount < sNumberOfCPUs)
  {
    CPUPause();
  }

  sAllCPUBooted = true;
}

void CPUAPInit(const uint8_t kCPUId)
{
  /* Register the existing IDT */
  __asm__ __volatile__("lidt %0"
                       :
                       : "m" (sIDTPtr));

  /* Setup the local storage for the CPU */
  CPUSetupLocalStorage(kCPUId);
  SchedulerAPInit(kCPUId);

  /* Configure the memory management */
  MemoryAPInit();

  /* Create the internal structure */
  spCPUConfiguration[kCPUId] = KMallocNoFree(sizeof(S_CPUConfig));
  CPU_ASSERT(spCPUConfiguration[kCPUId] != NULL,
             "Failed to allocate CPU configuration",
             ERR_NO_MEMORY);

  memset(spCPUConfiguration[kCPUId], 0, sizeof(S_CPUConfig));
  /* Set the main CPU kernel stack */
  spCPUConfiguration[kCPUId]->kernelStackEnd =
    ((uintptr_t)&_KERNEL_STACKS_BASE) +
    (((kCPUId + 1) * KERNEL_STACK_SIZE) - 1);
  spCPUConfiguration[kCPUId]->cpuId = kCPUId;

  /* Setup the main CPU GDT and TSS */
  _SetupTSS(spCPUConfiguration[kCPUId]);
  _SetupGDT(spCPUConfiguration[kCPUId]);

  /* Validate architecture */
  _ValidateArchitecture(kCPUId);

  /* Initialize the CPU LAPIC */
  LAPICInitApCPU();
  LAPICTimerInitApCPU();

  /* Initialize the system calls */
  CPUSystemCallInit((uintptr_t)&CPUSyscallHandler, USER_CS_64, KERNEL_CS_64);

  KERNEL_INFO("CPU %d Started\n", kCPUId);

  /* Wait release and schedule */
  while (sAllCPUBooted != true)
  {
    CPUPause();
  }
  SchedulerSchedule();

  /* Once the scheduler is started, we should never come back here. */
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "CPU AP Init Returned",
        false,
        false);
}

uint32_t CPUGetLAPICId(void)
{
  return LAPICGetLAPICId();
}

uint32_t CPUGetLAPICIdByCore(const uint32_t kCoreId)
{
  return spCPUIds[kCoreId];
}

const S_VirtualCPU* CPUGetVirtualCPU(const S_KernelThread* kpThread)
{
  return (S_VirtualCPU*)kpThread->pVCpu;
}

void CPUSetCount(const uint32_t kCPUCount)
{
  sNumberOfCPUs = MIN(kCPUCount, SOC_MAX_CPU_COUNT);
}

uint32_t CPUGetCount(void)
{
  return sNumberOfCPUs;
}

uintptr_t CPUGetStackEnd(const uint32_t kCPUId)
{
  return ((uintptr_t)&_KERNEL_STACKS_BASE) +
         (((kCPUId + 1) * KERNEL_STACK_SIZE) - 1);
}

size_t CPUGetStackSize(void)
{
  return KERNEL_STACK_SIZE;
}

void CPUHalt(void)
{
  __asm__ __volatile__("mfence\n\thlt\n\t"
                       :
                       :
                       : "memory");
}

void CPUSetPageDirectory(const uintptr_t kNewPgDir)
{
  __asm__ __volatile__("mov %%rax, %%cr3"::"a"(kNewPgDir));
}

void CPUInvalidateTLBEntry(const uintptr_t kVirtAddress)
{
  if (kVirtAddress == 0)
  {
    __asm__ __volatile__("mov %%cr4, %%rax\n\t"
                         "and $0xFFFFFFFFFFFFFF7FULL, %%rax\n\t"
                         "mov %%rax, %%cr4\n\t"
                         "or  $0x80, %%rax\n\t"
                         "mov %%rax, %%cr4\n\t"
                         :
                         :
                         : "rax", "memory");
  }
  else
  {
    __asm__ __volatile__("invlpg (%0)": :"r"(kVirtAddress) : "memory");
  }
}

void* CPUCreateVirtualCPU(S_KernelThread* pThread)
{
  S_VirtualCPU*       pVCpu;
  uintptr_t           stack;
  size_t              fxDataSize;
  S_InterruptContext* pIntContext;
  S_CPUState*         pCPUState;
  uint64_t*           pMXCSR;
  bool                fxDataManaged;

  /* Allocate the new VCPU */
  pVCpu = KMallocUser(sizeof(S_VirtualCPU), pThread->pProcess->pHeap);
  if (pVCpu != NULL)
  {
    /* Setup the FX Data and align */
    if (pThread->type != THREAD_TYPE_KERNEL)
    {
      fxDataSize = spCPUConfiguration[0]->cpuInfo.fxStateSize + ALIGN_64_BYTES;
      pVCpu->fxDataRegionSize = fxDataSize;
      pVCpu->fxDataRegionNonAligned = (uintptr_t)KMallocUser(fxDataSize,
                                                  pThread->pProcess->pHeap);
      if (pVCpu->fxDataRegionNonAligned != (uintptr_t)NULL)
      {
        memset((void*)pVCpu->fxDataRegionNonAligned, 0, fxDataSize);
        pVCpu->fxDataRegion = ALIGN_UP(pVCpu->fxDataRegionNonAligned,
                                       ALIGN_64_BYTES);

        /* Set MXCSR */
        pMXCSR = (uint64_t*)(pVCpu->fxDataRegion + FX_DATA_MXCSR_OFFSET);
        *pMXCSR = FX_DATA_MXCSR_VALUE;
        *(pMXCSR + 1) = 0;

        fxDataManaged = true;
      }
      else
      {
        fxDataManaged = false;
      }
    }
    else
    {
      pVCpu->fxDataRegion = 0;
      pVCpu->fxDataRegionSize = 0;
      pVCpu->fxDataRegionNonAligned = 0;
      fxDataManaged = true;
    }

    if (fxDataManaged == true)
    {
      /* Setup the virtual CPU context */
      stack = pThread->kernelStackEnd;

      /* Setup the context */
      stack          = ALIGN_DOWN(stack - ALIGN_8_BYTES, ALIGN_8_BYTES);
      pIntContext    = (S_InterruptContext*)
                        (stack - sizeof(S_InterruptContext));
      pCPUState      = (S_CPUState*)((uintptr_t)pIntContext -
                                     sizeof(S_CPUState));

      pVCpu->context      = (uintptr_t)pCPUState;
      pVCpu->kernelStack  = stack;
      pVCpu->threadHandle = (uintptr_t)pThread;

      /* Setup the interrupt context, thread always start in kernel mode */
      pIntContext->intId     = 0;
      pIntContext->errorCode = 0;
      pIntContext->cs        = KERNEL_CS_64;
      pIntContext->ss        = KERNEL_DS_64;
      pIntContext->rflags    = KERNEL_THREAD_INIT_RFLAGS;
      pIntContext->rsp       = stack;

      /* Set the entry point */
      pIntContext->rip = (uintptr_t)pThread->pEntryPoint;
      pCPUState->rdi   = (uintptr_t)pThread->pArgs;

      /* Setup stack pointers */
      pCPUState->rsp = pVCpu->context;
      pCPUState->rbp = stack;

      /* Setup the CPU state */
      pCPUState->rax = 0;
      pCPUState->rbx = 1;
      pCPUState->rcx = 2;
      pCPUState->rdx = 3;
      pCPUState->rsi = 4;
      pCPUState->r8  = 5;
      pCPUState->r9  = 6;
      pCPUState->r10 = 7;
      pCPUState->r11 = 8;
      pCPUState->r12 = 9;
      pCPUState->r13 = 10;
      pCPUState->r14 = 11;
      pCPUState->r15 = 12;

      /* Setup GS for user */
      pCPUState->gsbase = 0;

      /* Initial chaining */
      pCPUState->savedContext = 0xFFFFFFFFFFFFFFFFULL;
    }
    else
    {
      KFreeUser(pVCpu, pThread->pProcess->pHeap);
      pVCpu = NULL;
    }
  }

  return pVCpu;
}

void CPUDestroyVirtualCPU(S_KernelThread* pThread)
{
  S_VirtualCPU* pVCpu;

  pVCpu = pThread->pVCpu;

  if (pVCpu->fxDataRegionNonAligned != 0)
  {
    KFreeUser((void*)pVCpu->fxDataRegionNonAligned, pThread->pProcess->pHeap);
  }
  KFreeUser(pThread->pVCpu, pThread->pProcess->pHeap);
}

uint32_t CPUGetContextInterruptNumber(const S_KernelThread* kpThread)
{
  const S_VirtualCPU* pVCpu;
  S_InterruptContext* pIntContext;

  pVCpu = kpThread->pVCpu;

  pIntContext = (S_InterruptContext*)(pVCpu->context + sizeof(S_CPUState));

  return (uint32_t)(pIntContext->intId & 0xFFULL);
}

uintptr_t CPUGetContextIP(const S_KernelThread* kpThread)
{
  const S_VirtualCPU* pVCpu;
  S_InterruptContext* pIntContext;

  pVCpu = kpThread->pVCpu;

  pIntContext = (S_InterruptContext*)(pVCpu->context + sizeof(S_CPUState));

  return pIntContext->rip;
}

const S_CPUInterruptConfiguration* CPUGetInterruptConfig(void)
{
  return &ksInterruptConfig;
}

void CPUUpdateMemoryConfig(S_KernelThread* pThread)
{
  uintptr_t                cr3Value;
  S_ProcessMemoryMetadata* pMemProcInfo;
  S_CPULocalData*          pLocalStorage;

  pLocalStorage = CPUGetLocalStorage();

  /* The process contains the pointer to the page directory */
  pMemProcInfo = pThread->pProcess->pMemoryData;

  /* Check if we need to change */
  __asm__ __volatile__ ("mov %%cr3, %%rax\n\t"
                        "mov %%rax, %0\n\t"
                        : "=m" (cr3Value)
                        : /* no input */
                        : "%rax");
  if (cr3Value != pMemProcInfo->PDPhysAddress)
  {
    CPUSetPageDirectory(pMemProcInfo->PDPhysAddress);
  }

  if (pThread->type == THREAD_TYPE_USER)
  {
    /* Update the TSS */
    spCPUConfiguration[pLocalStorage->cpuId]->tss.rsp0 =
      ALIGN_DOWN(pThread->kernelStackEnd - ALIGN_16_BYTES, ALIGN_16_BYTES);
  }

  /* Update the thread local storage */
  __asm__ __volatile__("wrmsr\n\t"
                       :
                       :"a"((uintptr_t)pThread->pUserThreadData & 0xFFFFFFFFU),
                        "d"((uintptr_t)pThread->pUserThreadData >> 32),
                        "c"(0xC0000100U)
                       : "memory");

  /* Update the CPU local storage */
  pLocalStorage->pCurrentThread  = pThread;
  pLocalStorage->pCurrentProcess = pThread->pProcess;
  pLocalStorage->cpuReservedData = pThread->pVCpu;
}

void CPUSendIPI(const uint32_t kFlags, const S_IPIParameters* kpParams)
{
  uint8_t         i;
  uint8_t         destCpuId;
  uint8_t         srcCpuId;
  uint32_t        intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  if (_bootedCPUCount > 1)
  {
    srcCpuId = CPUGetId();

    /* Check if we should only send to one CPU */
    if ((kFlags & CPU_IPI_BROADCAST_TO_OTHER) == 0 &&
        (kFlags & CPU_IPI_BROADCAST_TO_ALL) == 0)
    {
      /* Get the CPU to send to */
      destCpuId = kFlags & CPU_IPI_SEND_TO_CPU_MASK;

      /* Check if in bounds */
      if (destCpuId < _bootedCPUCount)
      {
        FQueuePush(spIPIRequestQueue[destCpuId][srcCpuId], kpParams);
        LAPICSendIPI(spCPUIds[destCpuId], ksInterruptConfig.ipiInterruptLine);
      }
    }
    else if ((kFlags & CPU_IPI_BROADCAST_TO_ALL) == CPU_IPI_BROADCAST_TO_ALL)
    {
      /* Send to all */
      for (i = 0; i < _bootedCPUCount; ++i)
      {
        FQueuePush(spIPIRequestQueue[i][srcCpuId], kpParams);
        LAPICSendIPI(spCPUIds[i], ksInterruptConfig.ipiInterruptLine);
      }
    }
    else if ((kFlags & CPU_IPI_BROADCAST_TO_OTHER) == CPU_IPI_BROADCAST_TO_OTHER)
    {
      /* Send to all excepted the caller */
      for (i = 0; i < _bootedCPUCount; ++i)
      {
        if (i != srcCpuId)
        {
          FQueuePush(spIPIRequestQueue[i][srcCpuId], kpParams);
          LAPICSendIPI(spCPUIds[i], ksInterruptConfig.ipiInterruptLine);
        }
      }
    }
  }

  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

uint8_t CPUGetPhysicalAddressWidth(void)
{
  return spCPUConfiguration[0]->physAddressWidth;
}

uint8_t CPUGetVirtualAddressWidth(void)
{
  return spCPUConfiguration[0]->virtAddressWidth;
}

bool CPUGet1GBPageSupport(void)
{
  return spCPUConfiguration[0]->cpu1GBPageSupport;
}

bool CPUValidateCPUMask(const S_CPUMask* kpMask)
{
  uint32_t cpuCount;
  uint32_t i;
  uint32_t j;
  uint32_t total;
  bool     valid;

  cpuCount = CPUGetCount();
  valid    = true;
  total    = 0;
  for (i = 0; i < CPU_MASK_TABLE_SIZE && valid == true; ++i)
  {
    for (j = 0; j < 64; ++j)
    {
      /* Check that we did not select a invalid CPU */
      if ((kpMask->mask[i] & (1ULL << j)) != 0)
      {
        ++total;
        if (j + i * 64 >= cpuCount)
        {
          valid = false;
          break;
        }
      }
    }
  }
  if (total == 0)
  {
    valid = false;
  }
  return valid;
}

static void* _ProcFSOpen(void*       pDriverData,
                         const char* kpPath,
                         int32_t     flags,
                         int32_t     mode)
{
  size_t* pHandle;

  (void)pDriverData;
  (void)mode;
  if (flags == O_RDONLY && kpPath != NULL && *kpPath == 0)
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
  int32_t                 retCode;
  size_t*                 pOffset;
  const S_CPUInformation* kpInfo;
  char*                   pInfoBuffer;
  size_t                  infoSize;
  size_t                  currentOffset;
  size_t                  bufferOffset;
  size_t                  startPos;
  size_t                  copyStart;
  size_t                  copySize;
  size_t                  copied;
  uint32_t                i;

  (void)pDriverData;

  if (pBuffer == NULL && count > 0U)
  {
    return -EINVAL;
  }

  if (count == 0U)
  {
    return 0;
  }

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    pInfoBuffer = KMallocUser(CPUINFO_BUFFER_SIZE, NULL);
    if (pInfoBuffer != NULL)
    {
      pOffset = (size_t*)pFileHandle;
      /* Generate CPUID data for each processor */
      currentOffset = 0;
      bufferOffset  = 0;
      copied        = 0;
      retCode       = 0;
      startPos      = *pOffset;
      for (i = 0; i < sNumberOfCPUs && count > 0U; ++i)
      {
        kpInfo   = &spCPUConfiguration[i]->cpuInfo;
        infoSize = CPUINFO_BUFFER_SIZE;
        _GenerateCPUInfoString(kpInfo, pInfoBuffer, &infoSize);

        /* Skip if we already read that part */
        if (startPos >= currentOffset + infoSize)
        {
          currentOffset += infoSize;
          continue;
        }

        /* Get the start position */
        copyStart = startPos - currentOffset;
        copySize = MIN(count, infoSize - copyStart);

        /* Copy */
        memcpy(pBuffer + bufferOffset, pInfoBuffer + copyStart, copySize);

        /* Update pointers */
        count         -= copySize;
        bufferOffset  += copySize;
        currentOffset += infoSize;
        startPos      = currentOffset;
        copied        += copySize;
      }

      *pOffset += copied;
      retCode  += copied;

      KFreeUser(pInfoBuffer, NULL);
    }
    else
    {
      retCode = -ENOMEM;
    }
  }
  else
  {
    retCode = -EBADF;
  }

  return retCode;
}

static E_Return _CreateProcFSEntry(void)
{
  E_Return retCode;

  /* Create the entry */
  retCode = ProcFSCreateEntry(CPUS_PROCFS_DIR_PATH,
                              0444,
                              NULL,
                              &sProcFSOps,
                              NULL,
                              &spProcFSEntry);
  return retCode;
}

static void _GenerateCPUInfoString(const S_CPUInformation* kpInfo,
                                   char*                   pInfoBuffer,
                                   size_t*                 pInfoSize)
{
  size_t          maxSize;
  size_t          offset;
  S_CPUCacheInfo* pCacheInfo;
  S_CPUTLBInfo*   pTlbInfo;
  const char*     cacheStr;
  const char*     tlbStr;
  size_t          written;

  maxSize = *pInfoSize;

  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "processor: %u\n", kpInfo->id);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "vendor_id: %s\n", kpInfo->pVendor);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "cpu family: %d\n", kpInfo->family);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "model: %d\n", kpInfo->model);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "model name: %s\n", kpInfo->pName);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "stepping: %d\n", kpInfo->stepping);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "microcode: 0x%X\n", kpInfo->microcode);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "cpuHz: %llu\n", kpInfo->frequencyHz);

  pCacheInfo = kpInfo->pCaches;
  while (pCacheInfo != NULL)
  {
    switch(pCacheInfo->type)
    {
      case CACHE_DATA:
        cacheStr = "Data";
        break;
      case CACHE_INSTRUCTION:
        cacheStr = "Instruction";
        break;
      case CACHE_UNIFIED:
        cacheStr = "Unified";
        break;
      default:
        cacheStr = "Unknown";
    }
    APPEND_INFO(written,
                pInfoBuffer,
                maxSize,
                pInfoSize,
                "L%u %s cache:\n"
                "\tSize: %luKB\n"
                "\tWays: %u\n"
                "\tPartitions: %u\n"
                "\tSets: %u\n"
                "\tLine size: %uB\n",
                pCacheInfo->level + 1,
                cacheStr,
                (uint64_t)(pCacheInfo->size / 1024),
                pCacheInfo->ways,
                pCacheInfo->parts,
                pCacheInfo->sets,
                pCacheInfo->lineSize);
    pCacheInfo = pCacheInfo->pNext;
  }

  pTlbInfo = kpInfo->pTLBs;
  while (pTlbInfo != NULL)
  {
    switch(pTlbInfo->type)
    {
      case TLB_DATA:
        cacheStr = "Data";
        break;
      case TLB_INSTRUCTIONS:
        cacheStr = "Instruction";
        break;
      case TLB_UNIFIED:
        cacheStr = "Unified";
        break;
      default:
        cacheStr = "Unknown";
    }
    switch(pTlbInfo->size)
    {
      case TLB_4K:
        tlbStr = "4K";
        break;
      case TLB_2MB_4MB:
        tlbStr = "2MB/4MB";
        break;
      case TLB_1G:
        tlbStr = "1GB";
        break;
      default:
        tlbStr = "Unknown";
    }
    APPEND_INFO(written,
                pInfoBuffer,
                maxSize,
                pInfoSize,
                "TLB %d %s %s:\n"
                "\tWays: %d\n"
                "\tSets: %d\n"
                "\tEntries: %dB\n",
                pTlbInfo->level + 1,
                cacheStr,
                tlbStr,
                pTlbInfo->ways,
                pTlbInfo->sets,
                pTlbInfo->nbEntries);
    pTlbInfo = pTlbInfo->pNext;
  }

  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "physical id: %u\n", kpInfo->physicalId);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "siblings: %u\n", kpInfo->siblings);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "core id: %u\n", kpInfo->coreId);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "cpu cores: %u\n", kpInfo->cpuCores);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "apicid: %u\n", kpInfo->apicId);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "initial apicid: %u\n", kpInfo->initialApicId);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "fpu: %s\n", kpInfo->fpu ? "yes" : "no");
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "cpuid level: 0x%X\n", kpInfo->cpuIdLevel);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "wp: %s\n", kpInfo->wp ? "yes" : "no");
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "fx save size: %uB\n", kpInfo->fxStateSize);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "page sizes: 4KB, 2MB%s\n", kpInfo->flags.page1gb ? ", 1GB" : "");
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "flags: ");

  offset = CPUIDGetFlagsString(pInfoBuffer, maxSize, &kpInfo->flags);
  if (offset >= maxSize)
  {
    *pInfoSize = *pInfoSize - (maxSize > 0U ? 1U : 0U);
    return;
  }

  pInfoBuffer += offset;
  maxSize -= offset;

  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "\n");
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "bogomips: %u\n", kpInfo->bogoMips);
  APPEND_INFO(written, pInfoBuffer, maxSize, pInfoSize, "clflush size: %d\n", kpInfo->clFlushSize);
  APPEND_INFO(written,
              pInfoBuffer,
              maxSize,
              pInfoSize,
              "address sizes: %u bits physical, %u bits virtual\n\n",
              kpInfo->physAddressWidth,
              kpInfo->virtAddressWidth);

  /* Update size */
  *pInfoSize = *pInfoSize - maxSize;
}

void CPUGetMaskString(const S_CPUMask* kpMask, S_CPUMaskString maskString)
{
  uint32_t i;
  size_t   offset;
  char*    pBuffer;

  offset  = 0;
  pBuffer = maskString;
  for (i = 0; i < CPU_MASK_TABLE_SIZE; ++i)
  {
    snprintf(pBuffer + offset,
             17,
             "%016llX",
             kpMask->mask[i]);
    offset += 16;
  }
  *((char*)(pBuffer + offset)) = '\0';
}

E_Return CPUCreateTLS(S_KernelThread* pThread)
{
  size_t        align;
  size_t        size;
  size_t        offset;
  size_t        tlsOffset;
  size_t        initSize;
  size_t        totalTlsSize;
  E_Return      error;
  E_Return      intError;
  uintptr_t     tlsPhys;
  uintptr_t     userBase;
  size_t        userDataAlign;
  uint32_t      tlsFlags;
  void*         pTmpData;
  S_UserThread* pUserThread;
  size_t        copyStart;
  size_t        copyEnd;

  if (pThread->type != THREAD_TYPE_KERNEL)
  {
    /* Compute the memory size with alignement */
    align = MAX(pThread->pProcess->mainTlsAlign, __alignof__(S_UserThread));
    /* We do not support more than a page alignement and require power of 2 */
    if (align <= KERNEL_PAGE_SIZE && (align & (align - 1U)) == 0U)
    {
      userDataAlign = ALIGN_UP(pThread->pProcess->mainTlsSize, align);

      size = ALIGN_UP(userDataAlign + sizeof(S_UserThread), KERNEL_PAGE_SIZE);

      /* Runtime thread TLS data and S_UserThread must be writable */
      tlsFlags = (uint32_t)(pThread->pProcess->mainTlsMappingFlags |
                            MEMMGR_MAP_USER |
                            MEMMGR_MAP_RW) & ~MEMMGR_MAP_RO;

      pThread->pUserThreadData = MemoryUserAllocate(size,
                                                    tlsFlags,
                                                    pThread->pProcess,
                                                    &error);
      if (error == NO_ERROR)
      {
        userBase     = (uintptr_t)pThread->pUserThreadData;
        totalTlsSize = pThread->pProcess->mainTlsSize;
        initSize     = pThread->pProcess->mainTlsInitDataSize;
        tlsOffset    = userDataAlign - totalTlsSize;

        /* Initialize page by page (user pages are not guaranteed contiguous) */
        for (offset = 0; offset < size; offset += KERNEL_PAGE_SIZE)
        {
          tlsPhys = MemoryMgrGetPhysAddr(userBase + offset,
                                         pThread->pProcess,
                                         NULL);
          CPU_ASSERT(tlsPhys != MEMMGR_PHYS_ADDR_ERROR,
                     "Failed to get mapped physical address",
                     ERR_INVALID_VALUE);

          pTmpData = MemoryKernelMap((void*)tlsPhys,
                                     KERNEL_PAGE_SIZE,
                                     MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
                                     &error);
          if (error != NO_ERROR)
          {
            break;
          }
          memset(pTmpData, 0, KERNEL_PAGE_SIZE);

          /* Copy any .tdata bytes that fall into this page */
          if (initSize > 0 &&
              offset < tlsOffset + initSize &&
              offset + KERNEL_PAGE_SIZE > tlsOffset)
          {
            copyStart = MAX(offset, tlsOffset);
            copyEnd   = MIN(offset + KERNEL_PAGE_SIZE, tlsOffset + initSize);
            memcpy((uint8_t*)pTmpData + (copyStart - offset),
                   (const uint8_t*)pThread->pProcess->pMainTlsData +
                       (copyStart - tlsOffset),
                   copyEnd - copyStart);
          }

          /* Populate S_UserThread when reaching its page (sizeof <= page) */
          if (userDataAlign >= offset &&
              userDataAlign + sizeof(S_UserThread) <= offset + KERNEL_PAGE_SIZE)
          {
            pUserThread = (S_UserThread*)((uintptr_t)pTmpData +
                                          (userDataAlign - offset));
            pUserThread->pSelfPointer = (void*)(userBase + userDataAlign);
            pUserThread->pid          = pThread->pProcess->pid;
            pUserThread->tid          = pThread->tid;
            pUserThread->priority     = pThread->priority;
          }

          intError = MemoryKernelUnmap(pTmpData, KERNEL_PAGE_SIZE);
          CPU_ASSERT(intError == NO_ERROR,
                     "Failed to unmap mapped memory",
                     intError);
        }

        if (error == NO_ERROR)
        {
          /* Setup the user data pointer */
          pThread->pUserThreadData = (void*)(userBase + userDataAlign);
        }
        else
        {
          intError = MemoryUserFree((void*)userBase,
                                    size,
                                    pThread->pProcess);
          CPU_ASSERT(intError == NO_ERROR,
                     "Failed to free allocated memory",
                     intError);
          pThread->pUserThreadData = NULL;
        }
      }
    }
    else
    {
      error = ERR_NOT_SUPPORTED;
    }
  }
  else
  {
    /* Kernel thread do not have thread local storage */
    pThread->pUserThreadData = NULL;
    error = NO_ERROR;
  }

  return error;
}

void CPUDestroyTLS(S_KernelThread* pThread)
{
  size_t    align;
  size_t    size;
  uintptr_t tls;
  E_Return  error;

  if (pThread->type != THREAD_TYPE_KERNEL)
  {
    /* Compute the memory size with alignement */
    align = MAX(pThread->pProcess->mainTlsAlign, __alignof__(S_UserThread));
    /* We do not support more than a page alignement */
    CPU_ASSERT(align <= KERNEL_PAGE_SIZE,
               "Invalid TLS alignement",
               ERR_NOT_SUPPORTED);

    size = ALIGN_UP(pThread->pProcess->mainTlsSize, align) +
                    sizeof(S_UserThread);
    /* Align to page size */
    size = ALIGN_UP(size, KERNEL_PAGE_SIZE);

    /* Get the TLS */
    tls = (uintptr_t)pThread->pUserThreadData -
          ALIGN_UP(pThread->pProcess->mainTlsSize, align);

    error = MemoryUserFree((void*)tls, size, pThread->pProcess);
    CPU_ASSERT(error == NO_ERROR,
               "Failed to release thread local storage.",
               error);
  }
}

void CPUThreadSignalFromInt(S_KernelThread* pThread,
                            const uintptr_t handler,
                            const uint32_t  kSignal)
{
  S_VirtualCPU*              pVCpu;
  size_t                     signalContextSize;
  S_InterruptContext*        pIntContext;
  S_CPUState*                pCPUState;
  S_SignalInterruptContext*  pSignalContext;

  /* Get the thread's context */
  pVCpu = pThread->pVCpu;
  pIntContext = (S_InterruptContext*)(pVCpu->context + sizeof(S_CPUState));
  pCPUState = (S_CPUState*)pVCpu->context;

  /* Create the signal user context on the user stack */
  signalContextSize = sizeof(S_SignalInterruptContext);
  if (pIntContext->rsp <= signalContextSize + 24U)
  {
    KillCurrentThread();
    return;
  }

  pSignalContext = (S_SignalInterruptContext*)ALIGN_DOWN(
                     pIntContext->rsp - signalContextSize,
                     ALIGN_16_BYTES);
  if (MemoryIsMappedWithFlags((void*)((uintptr_t)pSignalContext - 8U),
                              signalContextSize + 8U,
                              MEMMGR_MAP_USER | MEMMGR_MAP_RW) == true)
  {
    pSignalContext->isFromSyscall = SIGNAL_FROM_INTERRUPT_MAGIC;

    /* Copy the user context */
    pSignalContext->rip    = pIntContext->rip;
    pSignalContext->rflags = pIntContext->rflags;
    pSignalContext->rsp    = pIntContext->rsp;
    pSignalContext->rbp    = pCPUState->rbp;
    pSignalContext->gsbase = pCPUState->gsbase;
    pSignalContext->r8     = pCPUState->r8;
    pSignalContext->r9     = pCPUState->r9;
    pSignalContext->r10    = pCPUState->r10;
    pSignalContext->r11    = pCPUState->r11;
    pSignalContext->r12    = pCPUState->r12;
    pSignalContext->r13    = pCPUState->r13;
    pSignalContext->r14    = pCPUState->r14;
    pSignalContext->r15    = pCPUState->r15;
    pSignalContext->rdi    = pCPUState->rdi;
    pSignalContext->rsi    = pCPUState->rsi;
    pSignalContext->rdx    = pCPUState->rdx;
    pSignalContext->rcx    = pCPUState->rcx;
    pSignalContext->rbx    = pCPUState->rbx;
    pSignalContext->rax    = pCPUState->rax;

    /* Update the interrupt context to execute the signal handler */
    pIntContext->rip = handler;
    pIntContext->rsp = (uintptr_t)pSignalContext - 8U;
    pCPUState->rdi   = kSignal;
    pCPUState->rsi   = (uintptr_t)pSignalContext;
  }
  else
  {
    /* Not enough stack space, kill the current thread */
    KillCurrentThread();
  }
}

void CPUThreadSignalFromSyscall(S_KernelThread* pThread,
                                const uintptr_t handler,
                                const uint32_t  kSignal)
{
  S_VirtualCPU*           pVCpu;
  size_t                  signalContextSize;
  S_SignalSyscallContext* pSignalContext;
  S_SyscallContext*       pSyscallContext;

  /* Get the thread's context */
  pVCpu = pThread->pVCpu;

  /* Create the signal user context on the user stack */
  signalContextSize = sizeof(S_SignalSyscallContext);
  if (pVCpu->userStack <= signalContextSize + 24U)
  {
    KillCurrentThread();
    return;
  }

  pSignalContext = (S_SignalSyscallContext*)ALIGN_DOWN(
                     pVCpu->userStack - signalContextSize,
                     ALIGN_16_BYTES);
  if (MemoryIsMappedWithFlags((void*)((uintptr_t)pSignalContext - 8U),
                              signalContextSize + 8U,
                              MEMMGR_MAP_USER | MEMMGR_MAP_RW) == true)
  {
    pSyscallContext = (S_SyscallContext*)(pVCpu->kernelStack -
                                          sizeof(S_SyscallContext));

    pSignalContext->isFromSyscall = SIGNAL_FROM_SYSCALL_MAGIC;

    /* Copy the user context */
    pSignalContext->rsp = pVCpu->userStack;
    pSignalContext->rbp = pSyscallContext->rbp;
    pSignalContext->r11 = pSyscallContext->r11;
    pSignalContext->rdi = pSyscallContext->rdi;
    pSignalContext->rsi = pSyscallContext->rsi;
    pSignalContext->rdx = pSyscallContext->rdx;
    pSignalContext->rcx = pSyscallContext->rcx;
    pSignalContext->rax = pSyscallContext->rax;
    pSignalContext->r15 = pSyscallContext->r15;
    pSignalContext->r14 = pSyscallContext->r14;
    pSignalContext->r13 = pSyscallContext->r13;
    pSignalContext->r12 = pSyscallContext->r12;
    pSignalContext->rbx = pSyscallContext->rbx;

    /* Update the context to execute the signal handler */
    pSyscallContext->rcx = handler;
    pSyscallContext->rdi = kSignal;
    pSyscallContext->rsi = (uintptr_t)pSignalContext;

    /* Update user stack */
    pVCpu->userStack = (uintptr_t)pSignalContext - 8U;
  }
  else
  {
    /* Not enough stack space, kill the current thread */
    KillCurrentThread();
  }
}

void CPUThreadSignalReturn(void* pUserContext)
{
  uint64_t* isFromSyscall;
  uintptr_t userContext;

  if (pUserContext == NULL ||
      MemoryIsMappedWithFlags(pUserContext,
                              sizeof(uint64_t),
                              MEMMGR_MAP_USER) == false)
  {
    KillCurrentThread();
    return;
  }

  /* Skip the origin flag */
  userContext   = (uintptr_t)pUserContext + 8;
  isFromSyscall = (uint64_t*)pUserContext;
  if (*isFromSyscall == SIGNAL_FROM_INTERRUPT_MAGIC)
  {
    if (MemoryIsMappedWithFlags((void*)userContext,
                                sizeof(S_SignalInterruptContext) - sizeof(uint64_t),
                                MEMMGR_MAP_USER) == false)
    {
      KillCurrentThread();
      return;
    }
    CPURestoreContextFromInterruptSignal(userContext);
  }
  else if (*isFromSyscall == SIGNAL_FROM_SYSCALL_MAGIC)
  {
    if (MemoryIsMappedWithFlags((void*)userContext,
                                sizeof(S_SignalSyscallContext) - sizeof(uint64_t),
                                MEMMGR_MAP_USER) == false)
    {
      KillCurrentThread();
      return;
    }
    CPURestoreContextFromSyscallSignal(userContext);
  }
  else
  {
    KillCurrentThread();
  }
}

bool CPUIsReturningToUser(const S_KernelThread* kpThread)
{
  const S_VirtualCPU*       kpVCpu;
  const S_InterruptContext* kpIntContext;
  bool                      isReturning;

  kpVCpu       = kpThread->pVCpu;
  kpIntContext = (S_InterruptContext*)(kpVCpu->context + sizeof(S_CPUState));

  isReturning = ((kpIntContext->cs & 0xFFFC) == USER_CS_64);

  return isReturning;
}

void CPUSetupLocalStorage(const uint32_t kCPUId)
{
  S_CPULocalData* pLocalStorage;
  uint32_t        i;

  if (kCPUId == 0)
  {
    pLocalStorage = KMallocNoFree(sizeof(S_CPULocalData) * (sNumberOfCPUs + 1));
    CPU_ASSERT(pLocalStorage != NULL,
               "Failed to allocate CPU local storage",
               ERR_NO_MEMORY);

    pLocalStorage = (S_CPULocalData*)ALIGN_UP((uintptr_t)pLocalStorage,
                                               sizeof(S_CPULocalData));
    spCPULocalData = pLocalStorage;

    /* Setup the CPU local data */
    for (i = 0; i < sNumberOfCPUs; ++i)
    {
      spCPULocalData[i].cpuId = i;
      spCPULocalData[i].pSelf = pLocalStorage + i;
    }
  }
  else
  {
    pLocalStorage = spCPULocalData + kCPUId;
  }

  /* Updates the kernel GS base in user for kernel (since we have swapgs) */
  __asm__ __volatile__("wrmsr\n\t"
                       :
                       :"a"((uintptr_t)pLocalStorage & 0xFFFFFFFFU),
                        "d"((uintptr_t)pLocalStorage >> 32),
                        "c"(0xC0000101U)
                       :"memory");
}

uint32_t CPUGetId(void)
{
  S_CPULocalData* pLocalStorage;
  uint32_t        cpuId;

  pLocalStorage = CPUGetLocalStorage();
  cpuId = pLocalStorage->cpuId;

  return cpuId;
}

void SpinlockAcquire(T_Spinlock* pSpinlock)
{
  S_KernelThread* pThread;

  if (sSchedulerInit == true)
  {
    pThread = GetCurrentThread();
    ++pThread->preemptionCount;
    CPUMemoryFenceAcquire();
    SpinlockAcquireISR(pSpinlock);
  }
  else
  {
    SpinlockAcquireISR(pSpinlock);
  }
}

void SpinlockRelease(T_Spinlock* pSpinlock)
{
  S_KernelThread* pThread;

  if (sSchedulerInit == true)
  {

    pThread = GetCurrentThread();
    CPU_ASSERT(pThread->preemptionCount > 0,
                "Preemption count is already zero",
                ERR_INVALID_VALUE);
    CPUMemoryFenceRelease();
    SpinlockReleaseISR(pSpinlock);
    --pThread->preemptionCount;
    if (pThread->preemptionCount == 0 && pThread->needReschedule == true)
    {
      CPUSaveContextAndSchedule(pThread->pVCpu);
    }
  }
  else
  {
    CPUMemoryFenceRelease();
    SpinlockReleaseISR(pSpinlock);
  }
}

/* Stack protection support */
#ifdef _STACK_PROT
#define STACK_CHK_GUARD 0x595e9fbd94fda766ULL
uintptr_t __stack_chk_guard = STACK_CHK_GUARD;
__attribute__((noreturn)) void __stack_chk_fail(void);
__attribute__((noreturn)) void __stack_chk_fail(void)
{
  while (true)
  {
    CPUInterruptDisable();
    CPUHalt();
  }
}
#endif

/************************************ EOF *************************************/