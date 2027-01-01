/*******************************************************************************
 * @file ACPI.c
 *
 * @see ACPI.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 04/06/2024
 *
 * @version 2.1
 *
 * @brief Kernel ACPI driver.
 *
 * @details Kernel ACPI driver, detects and parse the ACPI for the kernel.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <MMIO.h>
#include <errno.h>
#include <Panic.h>
#include <X64Cpu.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <ProcFS.h>
#include <Memory.h>
#include <SystemBSP.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <ACPI.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief ACPI Procfs directory path */
#define ACPI_PROCFS_DIR_PATH "acpi"
/** @brief Length of the PROCFS string */
#define PROCFS_STRING_LENGTH 1024U

/** @brief Module name */
#define MODULE_NAME "X86 ACPI"

/** @brief ACPI base address */
#define ACPI_BASE_ADDRESS  0x000E0000ULL
/** @brief ACPI base memory size */
#define ACPI_BASE_MEM_SIZE 0x20000ULL
/** @brief ACPI EBDA pointer address */
#define ACPI_EBDA_ADDRESS  0x0000040EULL
/** @brief ACPI EBDA memory size */
#define ACPI_EBDA_MEM_SIZE 0x00000400ULL

/** @brief ACPI table: Root System Description Pointer */
#define ACPI_RSDP_SIG 0x2052545020445352ULL /* "RSD PTR " (64-bit signature) */
/** @brief ACPI table: Root System Description Table */
#define ACPI_RSDT_SIG 0x54445352U /* "RSDT" */
/** @brief ACPI table: Extended System Description Table */
#define ACPI_XSDT_SIG 0x54445358U /* "XSDT" */
/** @brief ACPI table: Fixed ACPI Description Table */
#define ACPI_FADT_SIG 0x50434146U /* "FACP" */
/** @brief ACPI table: Firmware ACPI Control Structure */
#define ACPI_FACS_SIG 0x53434146U /* "FACS" */
/** @brief ACPI table: Differentiated System Description Table */
#define ACPI_DSDT_SIG 0x54445344U /* "DSDT" */
/** @brief ACPI table: Secondary System Description Table */
#define ACPI_SSDT_SIG 0x54445353U /* "SSDT" */
/** @brief ACPI table: Multiple APIC Description Table */
#define ACPI_MADT_SIG 0x43495041U /* "APIC" */
/** @brief ACPI table: Smart Battery Specification Table */
#define ACPI_SBST_SIG 0x54534253U /* "SBST" */
/** @brief ACPI table: System Resource Affinity Table */
#define ACPI_SRAT_SIG 0x54415253U /* "SRAT" */
/** @brief ACPI table: System Locality Distance Information Table */
#define ACPI_SLIT_SIG 0x54494C53U /* "SLIT" */
/** @brief ACPI table: Memory Power State Table */
#define ACPI_MPST_SIG 0x5453504DU /* "MPST" */
/** @brief ACPI table: NVDIMM Firmware Interface Table */
#define ACPI_NFIT_SIG 0x5449464EU /* "NFIT" */
/** @brief ACPI table: Heterogeneous Memory Attribute Table */
#define ACPI_HMAT_SIG 0x54414D48U /* "HMAT" */
/** @brief ACPI table: Processor Properties Topology Table */
#define ACPI_PPTT_SIG 0x54545050U /* "PPTT" */
/** @brief ACPI table: Platform Health Performance Monitoring Table */
#define ACPI_PHAT_SIG 0x54414850U /* "PHAT" */
/** @brief ACPI table: Cache Coherency Interconnect Topology Table */
#define ACPI_CCIT_SIG 0x54494343U /* "CCIT" */
/** @brief ACPI table: Component Measurement Log Table */
#define ACPI_CMLT_SIG 0x544C4D43U /* "CMLT" */
/** @brief ACPI table: Boot Error Record Table */
#define ACPI_BERT_SIG 0x54524542U /* "BERT" */
/** @brief ACPI table: Error Injection Table */
#define ACPI_EINJ_SIG 0x4A4E4945U /* "EINJ" */
/** @brief ACPI table: Error Record Serialization Table */
#define ACPI_ERST_SIG 0x54535245U /* "ERST" */
/** @brief ACPI table: Hardware Error Source Table */
#define ACPI_HEST_SIG 0x54534548U /* "HEST" */
/** @brief ACPI table: Platform Communications Channel Table */
#define ACPI_PCCT_SIG 0x54434350U /* "PCCT" */
/** @brief ACPI table: Boot Graphics Resource Table */
#define ACPI_BGRT_SIG 0x54524742U /* "BGRT" */
/** @brief ACPI table: Corrected Platform Error Polling Table */
#define ACPI_CPEP_SIG 0x50455043U /* "CPEP" */
/** @brief ACPI table: CSR Descriptor Table */
#define ACPI_CSRT_SIG 0x54525343U /* "CSRT" */
/** @brief ACPI table: Debug Port Table 2 */
#define ACPI_DBG2_SIG 0x32474244U /* "DBG2" */
/** @brief ACPI table: Debug Port Table 1 */
#define ACPI_DBGP_SIG 0x50474244U /* "DBGP" */
/** @brief ACPI table: Data Management Table */
#define ACPI_DMAR_SIG 0x52414D44U /* "DMAR" */
/** @brief ACPI table: Direct Memory Access Remapping Table */
#define ACPI_DRTM_SIG 0x4D545244U /* "DRTM" */
/** @brief ACPI table: Embedded Controller Boot Resources Table */
#define ACPI_ECDT_SIG 0x54444345U /* "ECDT" */
/** @brief ACPI table: Firmware Performance Data Table */
#define ACPI_FPDT_SIG 0x54445046U /* "FPDT" */
/** @brief ACPI table: Generic Timer Description Table */
#define ACPI_GTDT_SIG 0x54445447U /* "GTDT" */
/** @brief ACPI table: Memory Map Resource Allocation Table */
#define ACPI_MCFG_SIG 0x4746434DU /* "MCFG" */
/** @brief ACPI table: Maximum System Characteristics Table */
#define ACPI_MSCT_SIG 0x5443534DU /* "MSCT" */
/** @brief ACPI table: PCI Root Bridge Digital Properties Table */
#define ACPI_PRMT_SIG 0x544D5250U /* "PRMT" */
/** @brief ACPI table: RAS Extensibility Architecture Table */
#define ACPI_RAST_SIG 0x54534152U /* "RAST" */
/** @brief ACPI table: Serial Port Console Redirection Table */
#define ACPI_SPCR_SIG 0x52435053U /* "SPCR" */
/** @brief ACPI table: Watchdog Action Table */
#define ACPI_WDAT_SIG 0x54414457U /* "WDAT" */
/** @brief ACPI table: Windows SMM Security Mitigations Table */
#define ACPI_WSMT_SIG 0x544D5357U /* "WSMT" */
/** @brief ACPI table: High Precision Event Timer Table */
#define ACPI_HPET_SIG 0x54455048U /* "HPET" */
/** @brief ACPI table: Trusted Platform Module 2 Table */
#define ACPI_TPM2_SIG 0x324D5054U /* "TPM2" */
/** @brief ACPI table: CXL Early Discovery Table */
#define ACPI_CEDT_SIG 0x54444543U /* "CEDT" */
/** @brief ACPI table: I/O Virtualization Table (ACPI 6.6 New addition) */
#define ACPI_IOVT_SIG 0x54564F49U /* "IOVT" */
/** @brief ACPI table: Software Licensing Table (ACPI 6.6 New addition) */
#define ACPI_SWFT_SIG 0x54465753U /* "SWFT" */
/** @brief ACPI table: Keypad Configuration Table (ACPI 6.6 New addition) */
#define ACPI_KEYP_SIG 0x5059454BU /* "KEYP" */

/** @brief APIC type: local APIC. */
#define APIC_TYPE_LOCAL_APIC 0x0U
/** @brief APIC type: IO APIC. */
#define APIC_TYPE_IO_APIC 0x1U
/** @brief APIC type: interrupt override. */
#define APIC_TYPE_INTERRUPT_OVERRIDE 0x2U
/** @brief APIC type: NMI. */
#define APIC_TYPE_NMI 0x4U
/** @brief APIC type: Local APIC address override (64-bit). */
#define APIC_TYPE_LOCAL_APIC_OVERRIDE 0x5U
/** @brief APIC type: Processor Local x2APIC (32-bit APIC ID). */
#define APIC_TYPE_LOCAL_X2APIC 0x9U
/** @brief APIC type: Local x2APIC NMI. */
#define APIC_TYPE_LOCAL_X2APIC_NMI 0xAU

/** @brief HPET Flags HW Revision mask */
#define HPET_FLAGS_HW_REV_MASK 0x00FFU
/** @brief HPET Flags comparator count mask */
#define HPET_FLAGS_CC_MASK 0x1F00U
/** @brief HPET Flags counter size mask */
#define HPET_FLAGS_CS_MASK 0x2000U
/** @brief HPET Flags legacy replacement IRQ mask */
#define HPET_FLAGS_IRQ_MASK 0x8000U

/** @brief HPET Flags HW Revision shift */
#define HPET_FLAGS_HW_REV_SHIFT 0U
/** @brief HPET Flags comparator count shift */
#define HPET_FLAGS_CC_SHIFT 8U
/** @brief HPET Flags counter size shift */
#define HPET_FLAGS_CS_SHIFT 13U
/** @brief HPET Flags legacy replacement IRQ shift */
#define HPET_FLAGS_IRQ_SHIFT 15U

/** @brief S5 package name */
#define S5_PACKAGE_NAME 0x5F35535FU
/** @brief _PRT package name */
#define PRT_PACKAGE_NAME 0x5452505FU

/** @brief Address space: System Memory */
#define ADDR_SPACE_SYSTEM_MEMORY 0U
/** @brief Address space: System I/O */
#define ADDR_SPACE_SYSTEM_IO 1U

/** @brief APIC LAPIC enabled flag */
#define APIC_LAPIC_ENABLED 0x1U
/** @brief APIC LAPIC online capable flag (ACPI 6.3+) */
#define APIC_LAPIC_ONLINE_CAPABLE 0x2U

/** @brief ACPI RSDP alignment */
#define ACPI_RSDP_ALIGN 16U

/** @brief AML opcodes: Zero */
#define AML_ZERO_OP 0x00U
/** @brief AML opcodes: One */
#define AML_ONE_OP 0x01U
/** @brief AML opcodes: Name */
#define AML_NAME_OP 0x08U
/** @brief AML opcodes: Root */
#define AML_ROOT_CHAR 0x5CU
/** @brief AML opcodes: Byte */
#define AML_BYTE_PREFIX 0x0AU
/** @brief AML opcodes: Word */
#define AML_WORD_PREFIX 0x0BU
/** @brief AML opcodes: DWord */
#define AML_DWORD_PREFIX 0x0CU
/** @brief AML opcodes: Package */
#define AML_PACKAGE_OP 0x12U

/** @brief ACPI PM1 Control register SCI_EN bit */
#define ACPI_PM1_CNT_SCI_EN 0x0001U
/** @brief ACPI PM1 Control register SLP_TYP mask */
#define ACPI_PM1_CNT_SLP_MASK 0x1C00U
/** @brief ACPI PM1 Control register SLP_EN bit */
#define ACPI_PM1_CNT_SLP_EN 0x2000U
/** @brief ACPI PM1 Control register SLP_TYP shift */
#define ACPI_PM1_CNT_SLP_SHIFT 10U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief ACPI structure header.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief Header signature */
  char pSignature[4];
  /** @brief Structure length */
  uint32_t length;
  /** @brief Structure revision version */
  uint8_t revision;
  /** @brief Structure checksum */
  uint8_t checksum;
  /** @brief OEM identifier */
  char pOEM[6];
  /** @brief OEM talbe identifier */
  char pOEMTableId[8];
  /** @brief OEM revision version */
  uint32_t oemRevision;
  /** @brief Creator identifier */
  uint32_t creatorId;
  /** @brief Creator revision version */
  uint32_t creatorRevision;
} __attribute__((__packed__)) S_ACPIHeader;

/** @brief ACPI RSDP descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief RSDP Signature */
  char pSignature[8];
  /** @brief RSDP checksum */
  uint8_t checksum;
  /** @brief RSDP OEM identifiter */
  char oemid[6];
  /** @brief RSDP ACPI resivion version */
  uint8_t revision;
  /** @brief RSDT pointer address */
  uint32_t rsdtAddress;
} __attribute__ ((packed)) S_RSDPDescriptor;

/** @brief ACPI extended RSDP descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief RSDP base part (non extended) */
  S_RSDPDescriptor rsdpBasePart;
  /** @brief RSDP extension length */
  uint32_t length;
  /** @brief XSDT pointer address */
  uint64_t xsdtAddress;
  /** @brief RSDP extended checksum */
  uint8_t extendedChecksum;
  /** @brief Reserved memory */
  uint8_t reserved[3];
} __attribute__ ((packed)) S_RSDPDescriptorExtended;

/** @brief ACPI RSDT descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief RSDT header */
  S_ACPIHeader header;
  /** @brief Array of pointers to the ACPI DTs. */
  uint32_t pDtPointers[];
} __attribute__ ((packed)) S_RSDTDescriptor;

/** @brief ACPI XSDT descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief XSDT header */
  S_ACPIHeader header;
  /** @brief Array of pointers to the ACPI DTs. */
  uint64_t pDtPointers[];
} __attribute__ ((packed)) S_XSDTDescriptor;

/** @brief ACPI address descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief Address space identifier */
  uint8_t addressSpace;
  /** @brief Bit width */
  uint8_t bitWidth;
  /** @brief Bit offset */
  uint8_t bitOffset;
  /** @brief Access size */
  uint8_t accessSize;
  /** @brief Plain address */
  uint64_t address;
} __attribute__((__packed__)) S_GAddress;

/** @brief ACPI FADT descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief FADT header */
  S_ACPIHeader header;
  /** @brief Firmware control */
  uint32_t firmwareControl;
  /** @brief DSDT pointer address*/
  uint32_t dsdt;
  /** @brief Reserved */
  uint8_t reserved0;
  /** @brief Prefered PM profile */
  uint8_t preferredPMProfile;
  /** @brief SCI interrupt */
  uint16_t sciInterrupt;
  /** @brief SMI command port */
  uint32_t smiCommandPort;
  /** @brief ACPI enable */
  uint8_t acpiEnable;
  /** @brief ACPI disable */
  uint8_t acpiDisable;
  /** @brief S4 BIOS request */
  uint8_t s4BIOSReq;
  /** @brief PSTATE control */
  uint8_t pstateControl;
  /** @brief PM1 A Event block */
  uint32_t pm1aEventBlock;
  /** @brief PM1 B Event block */
  uint32_t pm1bEventBlock;
  /** @brief PM1 A Control block */
  uint32_t pm1aControlBlock;
  /** @brief PM1 B Control block */
  uint32_t pm1bControlBlock;
  /** @brief PM2 Control block */
  uint32_t pm2ControlBlock;
  /** @brief PM Timer block */
  uint32_t pmTimerBlock;
  /** @brief GPE0 Block */
  uint32_t gpe0Block;
  /** @brief GPE1 Block */
  uint32_t gpe1Block;
  /** @brief PM1 Event length */
  uint8_t pm1EventLength;
  /** @brief PM1 Control length */
  uint8_t pm1ControlLength;
  /** @brief PM1 Control length */
  uint8_t pm2ControlLength;
  /** @brief PM Timer length*/
  uint8_t pmTimerLength;
  /** @brief GPE0 length */
  uint8_t gpe0Length;
  /** @brief GPE1 length */
  uint8_t gpe1Length;
  /** @brief GPE1 balse */
  uint8_t gpe1Base;
  /** @brief CState control */
  uint8_t cStateControl;
  /** @brief Worst C2 latency */
  uint16_t worstC2Latency;
  /** @brief Worst C3 latency */
  uint16_t worstC3Latency;
  /** @brief Flush size */
  uint16_t flushSize;
  /** @brief Flush stride */
  uint16_t flush_stride;
  /** @brief Duty offset */
  uint8_t dutyOffset;
  /** @brief Duty width */
  uint8_t dutyWidth;
  /** @brief Day alarm */
  uint8_t dayAlarm;
  /** @brief Month alarm */
  uint8_t monthAlarm;
  /** @brief Century */
  uint8_t century;
  /** @brief Boot architecture flags */
  uint16_t bootArchitectureFlags;
  /** @brief Reserved */
  uint8_t reserved1;
  /** @brief Flags */
  uint32_t flags;
  /** @brief Reset registers */
  S_GAddress resetReg;
  /** @brief Reset value */
  uint8_t resetValue;
  /** @brief Reserved */
  uint8_t reserved2[3];
  /** @brief Extended firmware control */
  uint64_t xFirmwareControl;
  /** @brief Extended DSDT */
  uint64_t xDsdt;
  /** @brief Extended PM1 A Event block  */
  S_GAddress xPM1aEventBlock;
  /** @brief Extended PM1 B Event block */
  S_GAddress xPM1bEventBlock;
  /** @brief Extended PM1 A Control block */
  S_GAddress xPM1aControlBlock;
  /** @brief Extended PM1 B Control block */
  S_GAddress xPM1bControlBlock;
  /** @brief Extended PM2 Control block */
  S_GAddress xPM2ControlBlock;
  /** @brief Extended PM Timer block */
  S_GAddress xPMTimerBlock;
  /** @brief Extended GPE0 block  */
  S_GAddress xGPE0Block;
  /** @brief Extended GPE1 block */
  S_GAddress xGPE1Block;
} __attribute__((__packed__)) S_FADT;

/** @brief ACPI DSDT descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief DSDT header */
  S_ACPIHeader header;
  /** @brief DSDT AML code */
  uint8_t aml[];
}  __attribute__((__packed__)) S_DSDT;

/** @brief ACPI MADT descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief DSDT header */
  S_ACPIHeader header;
  /** @brief Local APIC ACPI address */
  uint32_t localApicAddr;
  /** @brief Local APIC flags */
  uint32_t flags;
} __attribute__((__packed__)) S_MADT;

/** @brief ACPI HPET descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_ACPIHeader header;
  /** @brief HPET flags
   * @details [0:7] hardware revision ID
   *          [8:12] Comparator count
   *          [13] Counter size
   *          [14] Reserved
   *          [15] Legacy Replacement IRQ routine table
   */
  uint16_t flags;
  /** @brief PCI vendor ID */
  uint16_t pciVendorId;
  /** @brief HPET base adderss */
  S_GAddress address;
  /** @brief HPET sequence number */
  uint8_t hpetNumber;
  /** @brief Minimum number of ticks supported in periodic mode */
  uint16_t minimumTick;
  /** @brief Page protection attribute */
  uint8_t pageProtection;
} __attribute__((__packed__)) S_ACPIHPETDescriptor;

typedef struct
{
  /** @brief Base address of the enhanced configuration space */
  uint64_t baseAddress;
  /** @brief PCI segment group number */
  uint16_t pciSegmentGroupNumber;
  /** @brief Start bus number */
  uint8_t startBusNumber;
  /** @brief End bus number */
  uint8_t endBusNumber;
  /** @brief Reserved field */
  uint32_t reserved;
} __attribute__((__packed__)) S_MCFGDescriptorConfigSpace;

/** @brief ACPI MCFG descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief MCFG header */
  S_ACPIHeader header;
  /** @brief Reserved field */
  uint64_t reserved;
  /** @brief Array of configuration spaces */
  S_MCFGDescriptorConfigSpace configSpaces[];
} __attribute__((__packed__)) S_MCFGDescriptor;

/**
 * @brief ACPI APIC descriptor header.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief The APIC descriptor type. */
  uint8_t type;
  /** @brief The APIC descriptor length. */
  uint8_t length;
} __attribute__((__packed__)) S_APICHeader;

/**
 * @brief ACPI IO APIC descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_APICHeader header;
  /** @brief Stores the IO-APIC identifier. */
  uint8_t ioApicId;
  /** @brief Reserved field. */
  uint8_t reserved;
  /** @brief Stores the IO-APIC MMIO address. */
  uint32_t ioApicAddr;
  /** @brief Stores the IO-APIC GSI base address. */
  uint32_t globalSystemInterruptBase;
} __attribute__((__packed__)) S_IOAPIC;

/**
 * @brief ACPI LAPIC descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_APICHeader header;
  /** @brief Stores the LAPIC CPU identifier. */
  uint8_t cpuId;
  /** @brief Stores the LAPIC identifier.  */
  uint8_t lapicId;
  /** @brief Stores the LAPIC configuration flags. */
  uint32_t flags;
} __attribute__((__packed__)) S_LAPIC;

/**
 * @brief ACPI Local APIC Address Override descriptor (MADT Type 5).
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_APICHeader header;
  /** @brief Reserved field. */
  uint16_t reserved;
  /** @brief 64-bit physical address of the Local APIC. */
  uint64_t localApicAddr;
} __attribute__((__packed__)) S_LAPICAddrOverride;

/**
 * @brief ACPI Processor Local x2APIC descriptor (MADT Type 9).
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_APICHeader header;
  /** @brief Reserved field. */
  uint16_t reserved;
  /** @brief 32-bit x2APIC identifier. */
  uint32_t x2ApicId;
  /** @brief LAPIC configuration flags. */
  uint32_t flags;
  /** @brief ACPI Processor UID. */
  uint32_t acpiUid;
} __attribute__((__packed__)) S_LocalX2APIC;

/** @brief ACPI Interrupt override descriptor.
 * Please check the ACPI standard for more information.
 */
typedef struct
{
  /** @brief The APIC header field. */
  S_APICHeader header;
  /** @brief Interrupt override bus */
  uint8_t bus;
  /** @brief Interrupt override source */
  uint8_t source;
  /** @brief Interrupt override destination */
  uint32_t interrupt;
  /** @brief Interrupt override flags */
  uint16_t flags;
} __attribute__((__packed__)) S_APICInterruptOverride;

/** @brief x86 ACPI driver controller. */
typedef struct
{
  /** @brief Detected CPU count. */
  uint32_t detectedCPUCount;
  /** @brief Detected IO APIC count. */
  uint8_t detectedIOAPICCount;
  /** @brief Detected interrupt override count */
  uint8_t detectedIntOverrideCount;
  /** @brief Detected HPET count */
  uint8_t detectedHpetCount;
  /** @brief Parsed local APIC address. */
  uintptr_t localApicAddress;
  /** @brief List of detected LAPIC. */
  S_LAPICNode* pLAPICList;
  /** @brief List of detected IO APIC. */
  S_IOAPICNode* pIoApicList;
  /** @brief List of detected interrupt override */
  S_InterruptOverrideNode* pIntOverrideList;
  /** @brief List of detected HPET devices */
  S_HPETNode* pHpetList;
  /** @brief List of the detected PCI configuration spaces. */
  S_PCIConfigNode* pPCIConfigList;
  /** @brief ACPI version */
  uint32_t version;
  /** @brief ACPI base address */
  uintptr_t baseAddress;
  /** @brief Copy of the FADT structure. */
  S_FADT fadt;
  /** @brief Shutdown register values */
  uint16_t shutdownRegValue[2];
  /** @brief Shutdown register addresses */
  volatile uint16_t* pPm1aMMIO;
  /** @brief Shutdown register addresses */
  volatile uint16_t* pPm1bMMIO;
  /** @brief Flag indicating if the S5 values have been found. */
  bool hasS5Values;
} S_ACPIController;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the ACPI to ensure correctness of execution.
 *
 * @details Assert macro used by the ACPI to ensure correctness of execution.
 * Due to the critical nature of the ACPI, any error generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define ACPI_ASSERT(COND, MSG, ERROR) {                 \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);       \
  }                                                     \
}

/**
 * @brief Adds a node to a list using a cursor.
 *
 * @param[out] LIST The list to update.
 * @param[out] CURSOR The cursor to use.
 * @param[out] NODE The node to add.
*/
#define ADD_TO_LIST(LIST, CURSOR, NODE) {     \
  NODE->pNext = NULL;                         \
  CURSOR = LIST;                              \
  if (CURSOR != NULL)                         \
  {                                           \
    while (CURSOR->pNext != NULL)             \
    {                                         \
      CURSOR = CURSOR->pNext;                 \
    }                                         \
    CURSOR->pNext = NODE;                     \
  }                                           \
  else                                        \
  {                                           \
    LIST = NODE;                              \
  }                                           \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Maps a physical memory region to the virtual address space.
 *
 * @details Maps a physical memory region to the virtual address space. The
 * function will map the physical memory region given as parameter to the
 * virtual address space. The function will also return the mapped size and
 * the mapped base address.
 *
 * @param[in] kPhysAddr The physical address to map.
 * @param[in] kSize The size of the physical memory region to map.
 * @param[in] kFlags The flags to use for the mapping.
 * @param[out] pMappedSize The mapped size of the physical memory region.
 * @param[out] pMappedBase The mapped base address of the physical memory
 * region.
 * @param[out] pErrCode The error code in case of failure.
 *
 * @return The virtual address of the mapped physical memory region or NULL in
 * case of failure.
 */
static uintptr_t _MapPhysRegion(const uintptr_t kPhysAddr,
                                const size_t    kSize,
                                const uint32_t  kFlags,
                                size_t*         pMappedSize,
                                uintptr_t*      pMappedBase,
                                E_Return*       pErrCode);

/**
 * @brief Unmaps a physical memory region from the virtual address space.
 *
 * @details Unmaps a physical memory region from the virtual address space. The
 * function will unmap the physical memory region given as parameter from the
 * virtual address space.
 *
 * @param[in] kVirtAddr The virtual address to unmap.
 * @param[in] kSize The size of the virtual memory region to unmap.
 * @param[out] pErrCode The error code in case of failure.
 *
 * @return The success state or the error code.
 */
static bool _VerifyChecksum(const void* kpData, const size_t kLength);

/**
 * @brief Reads an AML integer from the AML code.
 *
 * @details Reads an AML integer from the AML code. The function will read the
 * AML integer from the AML code given as parameter and return the value read.
 *
 * @param[in] kpAml The AML code to read from.
 * @param[in] kAmlLen The length of the AML code.
 * @param[in,out] pPos The position in the AML code to read from. The position
 * will be updated after reading the integer.
 * @param[out] pValue The value read from the AML code.
 *
 * @return The success state or the error code.
 */
static bool _ReadAMLInteger(const uint8_t* kpAml,
                            const size_t   kAmlLen,
                            size_t*        pPos,
                            uint16_t*      pValue);
/**
 * @brief Attaches the ACPI driver to the system.
 *
 * @details Attaches the ACPI driver to the system. This function will parse the
 * ACPI tables and initialize the ACPI hardware.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Use the APIC RSDP to parse the ACPI infomation.
 *
 * @details Use the APIC RSDP to parse the ACPI infomation. The function will
 * detect the RSDT or XSDT pointed and parse them.
 *
 * @param[in] kpRsdpDesc The RSDP to walk.
 * @param[in] kRsdpSize The size of the RSDP.
 *
 * @return The success state or the error code.
 */
static bool  _ParseRSDP(const S_RSDPDescriptor* kpRsdpDesc,
                        const size_t            kRsdpSize);

/**
 * @brief Use the APIC RSDP to parse the ACPI infomation.
 *
 * @details Use the APIC RSDP to parse the ACPI infomation. The function will
 * detect the RSDT or XSDT pointed and parse them.
 *
 * @param[in] kpRsdpDesc The RSDP to walk.
 */
static void _ParseRSDPRevision0(const S_RSDPDescriptor* kpRsdpDesc);

/**
 * @brief Use the APIC RSDP to parse the ACPI infomation.
 *
 * @details Use the APIC RSDP to parse the ACPI infomation. The function will
 * detect the RSDT or XSDT pointed and parse them.
 *
 * @param[in] kpRsdpDesc The RSDP to walk.
 * @param[in] kRsdpSize The size of the RSDP.
 *
 * @return The success state or the error code.
 */
static bool _ParseRSDPRevision2(const S_RSDPDescriptor* kpRsdpDesc,
                                const size_t            kRsdpSize);

/**
 * @brief Parse the APIC RSDT table.
 *
 * @details Parse the APIC RSDT table. The function will detect the read each
 * entries of the RSDT and call the corresponding functions to parse the entries
 * correctly.
 *
 * @param[in] kpRsdtPtr The address of the RSDT entry to parse.
 */
static void _ParseRSDT(const S_RSDTDescriptor* kpRsdtPtr);

#ifdef ARCH_64_BITS
/**
 * @brief Parse the APIC XSDT table.
 *
 * @details The function will detect the read each entries of the XSDT and call
 * the corresponding functions to parse the entries correctly.
 *
 * @param[in] kpXsdtPtr The address of the XSDT entry to parse.
 */
static void _ParseXSDT(const S_XSDTDescriptor* kpXsdtPtr);
#endif

/**
 * @brief Parse the APIC SDT table.
 *
 * @details Parse the APIC SDT table. The function will detect the SDT given as
 * parameter thanks to the information contained in the header. Then, if the
 * entry is correctly detected and supported, the parsing function corresponding
 * will be called.
 *
 * @param[in] kpHeader The virtual address of the SDT entry to parse.
 * @param[in] kPhysAddr The physical address of the SDT entry.
 */
static void _ParseDT(const S_ACPIHeader* kpHeader,
                         const uintptr_t     kPhysAddr);

/**
 * @brief Parse the APIC FADT table.
 *
 * @details Parse the APIC FADT table. The function will save the FADT table
 * address in for further use.
 *
 * @param[in] kpFadtPtr The address of the FADT entry to parse.
 */
static void _ParseFADT(const S_FADT* kpFadtPtr);

/**
 * @brief Parses the APIC entries of the MADT table.
 *
 * @details Parse the APIC entries of the MADT table.The function will parse
 * each entry and detect three of the possible entry kind: the LAPIC entries,
 * which also determine the cpu count, the IO-APIC entries will detect the
 * different available IO-APIC of the system, the interrupt override will also
 * be detected.
 *
 * @param[in] kpApicPtr The address of the MADT entry to parse.
 */
static void _ParseMADT(const S_MADT* kpApicPtr);

/**
 * @brief Parses the APIC entries of the HPET table.
 *
 * @details Parse the APIC entries of the HPET table.The function will parse
 * each entry and add the HPET node to the list of detected HPET entries.
 *
 * @param[in] kpHpetPtr The address of the HPET entry to parse.
 */
static void _ParseHPET(const S_ACPIHPETDescriptor* kpHpetPtr);

/**
 * @brief Parses the APIC entries of the MCFG table.
 *
 * @details Parse the APIC entries of the MCFG table.The function will parse
 * each entry and add the MCFG node to the list of detected MCFG entries.
 *
 * @param[in] kpMcfgPtr The address of the MCFG entry to parse.
 */
static void _ParseMCFG(const S_MCFGDescriptor* kpMcfgPtr);

/**
 * @brief Parses the APIC entries of the DSDT table.
 *
 * @details Parse the APIC entries of the DSDT table.The function will parse
 * each entry and add the DSDT node to the list of detected DSDT entries.
 *
 * @param[in] kpDsdtPtr The address of the DSDT entry to parse.
 */
static void _ParseDSDT(const S_DSDT* kpDsdtPtr);

/**
 * @brief Opens the ACPI ProcFS main entry.
 *
 * @details Opens the ACPI ProcFS main entry. This function will open the ACPI
 * ProcFS main entry and return a pointer to the file handle. The file handle
 * will be used to read the ACPI information from the kernel.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] kpPath The path to the ProcFS entry.
 * @param[in] flags The flags for opening the file.
 * @param[in] mode The mode for opening the file.
 *
 * @return The pointer to the file handle or a negative value in case of error.
 */
static void* _ProcFSOpen(void*       pDriverData,
                         const char* kpPath,
                         int32_t     flags,
                         int32_t     mode);

/**
 * @brief Closes the ACPI ProcFS main entry.
 *
 * @details Closes the ACPI ProcFS main entry. This function will close the ACPI
 * ProcFS main entry and free the resources used by the entry.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 *
 * @return The success state or the error code.
 */
static int32_t _ProcFSClose(void* pDriverData, void* pFileHandle);

/**
 * @brief Read the ACPI ProcFS main entry.
 *
 * @details Read the ACPI ProcFS main entry. This function will read the ACPI
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pDriverData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the ACPI information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSRead(void*  pDriverData,
                           void*  pFileHandle,
                           void*  pBuffer,
                           size_t count);

/**
 * @brief Creates the ProcFS entry for the ACPI driver.
 *
 * @details Creates the ProcFS entry for the ACPI driver. This function will
 * create the ProcFS entry for the ACPI driver and register it in the ProcFS.
 * The entry will be used to read the ACPI information from the kernel. The
 * entry will be created in the /proc/acpi directory.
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
/** @brief ACPI driver instance. */
static S_LayerDriver sX86ACPIDriver =
{
  .pName         = "X86 ACPI Driver",
  .pDescription  = "X86 ACPI Driver for roOs",
  .pVersion      = "2.1",
  .layer         = 0,
  .pDriverAttach = _Attach
};

/** @brief ACPI driver controller instance */
static S_ACPIController sDrvCtrl =
{
  .detectedCPUCount         = 0U,
  .detectedIOAPICCount      = 0U,
  .detectedIntOverrideCount = 0U,
  .detectedHpetCount        = 0U,
  .pIoApicList              = NULL,
  .pLAPICList               = NULL,
  .pIntOverrideList         = NULL,
  .pHpetList                = NULL,
  .pPCIConfigList           = NULL,
  .version                  = 0,
  .baseAddress              = 0ULL,
  .pPm1aMMIO                = NULL,
  .pPm1bMMIO                = NULL,
  .hasS5Values              = false
};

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
static size_t sProcFSStringLength = 0ULL;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static uintptr_t _MapPhysRegion(const uintptr_t kPhysAddr,
                                const size_t    kSize,
                                const uint32_t  kFlags,
                                size_t*         pMappedSize,
                                uintptr_t*      pMappedBase,
                                E_Return*       pErrCode)
{
  uintptr_t alignedPhys;
  uintptr_t offset;
  size_t    toMap;
  void*     pMapBase;

  if (kSize == 0)
  {
    *pMappedSize = 0;
    *pMappedBase = (uintptr_t)NULL;
    *pErrCode = ERR_INVALID_PARAMETER;
    return (uintptr_t)NULL;
  }

  alignedPhys = kPhysAddr & ~PAGE_SIZE_MASK;
  offset      = kPhysAddr & PAGE_SIZE_MASK;
  toMap       = (offset + kSize + PAGE_SIZE_MASK) & ~PAGE_SIZE_MASK;

  pMapBase = MemoryKernelMap((void*)alignedPhys, toMap, kFlags, pErrCode);
  if (*pErrCode != NO_ERROR || pMapBase == NULL)
  {
    *pMappedSize = 0;
    *pMappedBase = (uintptr_t)NULL;
    return (uintptr_t)NULL;
  }

  *pMappedSize = toMap;
  *pMappedBase = (uintptr_t)pMapBase;
  return (uintptr_t)pMapBase + offset;
}

static bool _VerifyChecksum(const void* kpData, const size_t kLength)
{
  uint8_t        sum;
  const uint8_t* kpBytes;
  size_t         i;

  sum     = 0;
  kpBytes = (const uint8_t*)kpData;

  for (i = 0; i < kLength; ++i)
  {
    sum += kpBytes[i];
  }
  return (sum == 0);
}

static bool _ReadAMLInteger(const uint8_t* kpAml,
                            const size_t   kAmlLen,
                            size_t*        pPos,
                            uint16_t*      pValue)
{
  size_t pos;

  pos = *pPos;
  if (pos >= kAmlLen)
  {
    return false;
  }

  switch (kpAml[pos])
  {
    case AML_ZERO_OP:
      *pValue = 0;
      *pPos = pos + 1;
      return true;
    case AML_ONE_OP:
      *pValue = 1;
      *pPos = pos + 1;
      return true;
    case AML_BYTE_PREFIX:
      if (pos + 1 >= kAmlLen)
      {
        return false;
      }
      *pValue = (uint16_t)kpAml[pos + 1];
      *pPos = pos + 2;
      return true;
    case AML_WORD_PREFIX:
      if (pos + 3 > kAmlLen)
      {
        return false;
      }
      *pValue = (uint16_t)kpAml[pos + 1] | ((uint16_t)kpAml[pos + 2] << 8);
      *pPos = pos + 3;
      return true;
    case AML_DWORD_PREFIX:
      if (pos + 5 > kAmlLen)
      {
        return false;
      }
      *pValue = (uint16_t)(kpAml[pos + 1] | ((uint16_t)kpAml[pos + 2] << 8));
      *pPos = pos + 5;
      return true;
    default:
      return false;
  }
}

static E_Return _Attach(void)
{
  E_Return  retCode;
  uintptr_t virtBase;
  uintptr_t searchRangeStart;
  uintptr_t searchRangeEnd;
  size_t    mapSize;
  size_t    mappedSize;
  uintptr_t mapBase;
  uintptr_t mapPhys;
  uint64_t  signature;
  uint8_t   i;
  uint16_t  ebdaSeg;
  bool      found;

  /* Map the memory */
  virtBase = _MapPhysRegion(0,
                            KERNEL_PAGE_SIZE,
                            MEMMGR_MAP_HARDWARE |
                            MEMMGR_MAP_KERNEL   |
                            MEMMGR_MAP_RO,
                            &mappedSize,
                            &mapBase,
                            &retCode);
  ACPI_ASSERT(retCode == NO_ERROR && virtBase != (uintptr_t)NULL,
              "Failed to map BDA",
              retCode);
  ebdaSeg = *(const uint16_t*)(virtBase + ACPI_EBDA_ADDRESS);
  retCode = MemoryKernelUnmap((void*)mapBase, mappedSize);
  ACPI_ASSERT(retCode == NO_ERROR, "Failed to unmap BDA", retCode);

  mapPhys = (ebdaSeg >= 0x0080U && ebdaSeg < 0xA000U)
              ? ((uintptr_t)ebdaSeg << 4)
              : 0;
  mapSize = ACPI_EBDA_MEM_SIZE;
  found   = false;

  for (i = 0; i < 2; ++i)
  {
    if (i == 1)
    {
      mapPhys = ACPI_BASE_ADDRESS;
      mapSize = ACPI_BASE_MEM_SIZE;
    }

    if (mapPhys != 0)
    {
      virtBase = _MapPhysRegion(mapPhys,
                                mapSize,
                                MEMMGR_MAP_HARDWARE |
                                MEMMGR_MAP_KERNEL   |
                                MEMMGR_MAP_RO,
                                &mappedSize,
                                &mapBase,
                                &retCode);
      ACPI_ASSERT(retCode == NO_ERROR && virtBase != (uintptr_t)NULL,
                  "Failed to map ACPI",
                  retCode);

      /* Search for the ACPI table */
      searchRangeStart = virtBase;
      searchRangeEnd   = virtBase + mapSize;
      while (searchRangeStart + sizeof(S_RSDPDescriptor) <= searchRangeEnd)
      {
        signature = *(uint64_t*)searchRangeStart;

        /* Checking the RSDP signature */
        if (signature == ACPI_RSDP_SIG)
        {
          if (_ParseRSDP((const S_RSDPDescriptor*)searchRangeStart,
                        searchRangeEnd - searchRangeStart) == true)
          {
            found                = true;
            sDrvCtrl.baseAddress = mapPhys + (searchRangeStart - virtBase);
            KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                        MODULE_NAME,
                        "ACPI RSDP found at phys 0x%p",
                        sDrvCtrl.baseAddress);
            break;
          }
        }

        searchRangeStart += ACPI_RSDP_ALIGN;
      }

      /* Unmap the memory */
      retCode = MemoryKernelUnmap((void*)mapBase, mappedSize);
      ACPI_ASSERT(retCode == NO_ERROR, "Failed to unmap ACPI", retCode);
    }

    if (found == true)
    {
      break;
    }
  }

  ACPI_ASSERT(found, "ACPI not found", ERR_NOT_SUPPORTED);

  /* Update the CPU count */
  CPUSetCount(ACPIGetLAPICCount());

  /* Register the PROCFS entries */
  retCode = _CreateProcFSEntry();
  ACPI_ASSERT(retCode == NO_ERROR, "Failed to create ProcFS entries", retCode);

  return NO_ERROR;
}

static void _ParseRSDPRevision0(const S_RSDPDescriptor* kpRsdpDesc)
{
  uintptr_t           tablePhys;
  uintptr_t           descBase;
  uintptr_t           descVirt;
  size_t              mappedSize;
  size_t              tableLen;
  const S_ACPIHeader* kpHdr;
  E_Return            errCode;

  tablePhys = (uintptr_t)kpRsdpDesc->rsdtAddress;
  ACPI_ASSERT(tablePhys != 0, "NULL RSDT address", ERR_INVALID_VALUE);

  /* Map header first to obtain full table length */
  descVirt = _MapPhysRegion(tablePhys,
                            sizeof(S_ACPIHeader),
                            MEMMGR_MAP_HARDWARE |
                            MEMMGR_MAP_KERNEL   |
                            MEMMGR_MAP_RO,
                            &mappedSize,
                            &descBase,
                            &errCode);
  ACPI_ASSERT(errCode == NO_ERROR && descVirt != (uintptr_t)NULL,
              "Failed to map RSDT header",
              errCode);

  kpHdr    = (const S_ACPIHeader*)descVirt;
  tableLen = kpHdr->length;

  errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
  ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap RSDT header", errCode);

  ACPI_ASSERT(tableLen >= sizeof(S_ACPIHeader),
              "Invalid RSDT length",
              ERR_INVALID_VALUE);

  /* Map full RSDT */
  descVirt = _MapPhysRegion(tablePhys,
                            tableLen,
                            MEMMGR_MAP_HARDWARE |
                            MEMMGR_MAP_KERNEL   |
                            MEMMGR_MAP_RO,
                            &mappedSize,
                            &descBase,
                            &errCode);
  ACPI_ASSERT(errCode == NO_ERROR && descVirt != (uintptr_t)NULL,
              "Failed to map RSDT",
              errCode);
  _ParseRSDT((const S_RSDTDescriptor*)descVirt);

  /* Unmap */
  errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
  ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap RSDT", errCode);
}

static bool _ParseRSDPRevision2(const S_RSDPDescriptor* kpRsdpDesc,
                                const size_t            kRsdpSize)
{
  uintptr_t                       tablePhys;
  uintptr_t                       descBase;
  uintptr_t                       descVirt;
  size_t                          mappedSize;
  size_t                          tableLen;
  const S_RSDPDescriptorExtended* kpExtendedRsdp;
  const S_ACPIHeader*             kpHdr;
  E_Return                        errCode;

  if (kRsdpSize < sizeof(S_RSDPDescriptorExtended))
  {
    return false;
  }

  kpExtendedRsdp = (const S_RSDPDescriptorExtended*)kpRsdpDesc;
  if (kpExtendedRsdp->length < sizeof(S_RSDPDescriptorExtended) ||
      kpExtendedRsdp->length > kRsdpSize)
  {
    return false;
  }

  if (_VerifyChecksum(kpExtendedRsdp, kpExtendedRsdp->length) == false)
  {
    return false;
  }

#ifdef ARCH_64_BITS
  if (kpExtendedRsdp->xsdtAddress != 0)
  {
    tablePhys = (uintptr_t)kpExtendedRsdp->xsdtAddress;

    /* Map header first to obtain full table length */
    descVirt = _MapPhysRegion(tablePhys,
                              sizeof(S_ACPIHeader),
                              MEMMGR_MAP_HARDWARE |
                              MEMMGR_MAP_KERNEL   |
                              MEMMGR_MAP_RO,
                              &mappedSize,
                              &descBase,
                              &errCode);
    ACPI_ASSERT(errCode == NO_ERROR && descVirt != (uintptr_t)NULL,
                "Failed to map XSDT header",
                errCode);

    kpHdr    = (const S_ACPIHeader*)descVirt;
    tableLen = kpHdr->length;

    errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
    ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap XSDT header", errCode);

    ACPI_ASSERT(tableLen >= sizeof(S_ACPIHeader),
                "Invalid XSDT length",
                ERR_INVALID_VALUE);

    /* Map full XSDT */
    descVirt = _MapPhysRegion(tablePhys,
                              tableLen,
                              MEMMGR_MAP_HARDWARE |
                              MEMMGR_MAP_KERNEL   |
                              MEMMGR_MAP_RO,
                              &mappedSize,
                              &descBase,
                              &errCode);
    ACPI_ASSERT(errCode == NO_ERROR && descVirt != (uintptr_t)NULL,
                "Failed to map XSDT",
                errCode);

    _ParseXSDT((const S_XSDTDescriptor*)descVirt);

    errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
    ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap XSDT", errCode);
  }
  else
#endif
  {
    _ParseRSDPRevision0(kpRsdpDesc);
  }

  return true;
}

static bool _ParseRSDP(const S_RSDPDescriptor* kpRsdpDesc,
                       const size_t            kRsdpSize)
{
  if (kpRsdpDesc == NULL || kRsdpSize < sizeof(S_RSDPDescriptor))
  {
    return false;
  }

  /* Verify base checksum (ignore false-positive signature matches) */
  if (_VerifyChecksum(kpRsdpDesc, sizeof(S_RSDPDescriptor)) == false)
  {
    return false;
  }

  /* ACPI version check */
  if (kpRsdpDesc->revision < 2)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "ACPI Revision %u Detected",
                 kpRsdpDesc->revision);
    _ParseRSDPRevision0(kpRsdpDesc);

    sDrvCtrl.version = kpRsdpDesc->revision;
    return true;
  }
  else if (kpRsdpDesc->revision >= 2)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "ACPI Revision %u Detected",
                 kpRsdpDesc->revision);
    if (_ParseRSDPRevision2(kpRsdpDesc, kRsdpSize) == false)
    {
      return false;
    }

    sDrvCtrl.version = kpRsdpDesc->revision;
    return true;
  }

  ACPI_ASSERT(false, "Unsupported ACPI revision", ERR_NOT_SUPPORTED);
  return false;
}

static void _ParseRSDT(const S_RSDTDescriptor* kpRrsdtPtr)
{
  uintptr_t rangeBegin;
  uintptr_t rangeEnd;
  uintptr_t descBase;
  uintptr_t descAddr;
  size_t    mappedSize;
  E_Return  errCode;
  uint32_t  dtPhys;

  ACPI_ASSERT(kpRrsdtPtr != NULL,
              "Tried to parse a NULL RSDT",
              ERR_INVALID_PARAMETER);

  ACPI_ASSERT(kpRrsdtPtr->header.length >= sizeof(S_ACPIHeader),
              "Invalid RSDT length",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(_VerifyChecksum(kpRrsdtPtr, kpRrsdtPtr->header.length),
              "RSDT Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpRrsdtPtr->header.pSignature) == ACPI_RSDT_SIG,
               "Wrong RSDT Signature",
               ERR_INVALID_VALUE);

  rangeBegin = (uintptr_t)kpRrsdtPtr->pDtPointers;
  rangeEnd   = ((uintptr_t)kpRrsdtPtr + kpRrsdtPtr->header.length);

  /* Parse each SDT of the RSDT */
  while (rangeBegin + sizeof(uint32_t) <= rangeEnd)
  {
    memcpy(&dtPhys, (const void*)rangeBegin, sizeof(uint32_t));
    rangeBegin += sizeof(uint32_t);

    if (dtPhys == 0)
    {
      continue;
    }

    descAddr = _MapPhysRegion((uintptr_t)dtPhys,
                              sizeof(S_ACPIHeader),
                              MEMMGR_MAP_HARDWARE |
                              MEMMGR_MAP_KERNEL   |
                              MEMMGR_MAP_RO,
                              &mappedSize,
                              &descBase,
                              &errCode);
    ACPI_ASSERT(errCode == NO_ERROR && descAddr != (uintptr_t)NULL,
                "Failed to map DT",
                errCode);

    _ParseDT((const S_ACPIHeader*)descAddr, (uintptr_t)dtPhys);

    /* Unmap */
    errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
    ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DT", errCode);
  }
}

#ifdef ARCH_64_BITS
static void _ParseXSDT(const S_XSDTDescriptor* kpXsdtPtr)
{
  uintptr_t rangeBegin;
  uintptr_t rangeEnd;
  uintptr_t descBase;
  uintptr_t descAddr;
  size_t    mappedSize;
  E_Return  errCode;
  uint64_t  dtPhys;

  ACPI_ASSERT(kpXsdtPtr != NULL,
              "Tried to parse a NULL XSDT",
              ERR_INVALID_PARAMETER);
  ACPI_ASSERT(kpXsdtPtr->header.length >= sizeof(S_ACPIHeader),
              "Invalid XSDT length",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(_VerifyChecksum(kpXsdtPtr, kpXsdtPtr->header.length),
              "XSDT Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpXsdtPtr->header.pSignature) == ACPI_XSDT_SIG,
              "Wrong XSDT Signature",
              ERR_INVALID_VALUE);

  rangeBegin = (uintptr_t)kpXsdtPtr->pDtPointers;
  rangeEnd   = ((uintptr_t)kpXsdtPtr + kpXsdtPtr->header.length);

  /* Parse each SDT of the RSDT */
  while (rangeBegin + sizeof(uint64_t) <= rangeEnd)
  {
    memcpy(&dtPhys, (const void*)rangeBegin, sizeof(uint64_t));
    rangeBegin += sizeof(uint64_t);

    if (dtPhys == 0)
    {
      continue;
    }

    descAddr = _MapPhysRegion((uintptr_t)dtPhys,
                              sizeof(S_ACPIHeader),
                              MEMMGR_MAP_HARDWARE |
                              MEMMGR_MAP_KERNEL   |
                              MEMMGR_MAP_RO,
                              &mappedSize,
                              &descBase,
                              &errCode);
    ACPI_ASSERT(errCode == NO_ERROR && descAddr != (uintptr_t)NULL,
                "Failed to map DT x64",
                errCode);
    _ParseDT((const S_ACPIHeader*)descAddr, (uintptr_t)dtPhys);

    /* Unmap */
    errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
    ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DT", errCode);
  }

}
#endif

static void _ParseDT(const S_ACPIHeader* kpHeader, const uintptr_t kPhysAddr)
{
  uintptr_t descBase;
  uintptr_t descPtr;
  size_t    mappedSize;
  uint32_t  signature;
  E_Return  errCode;

  ACPI_ASSERT(kpHeader != NULL,
              "Tried to parse a NULL DT",
              ERR_INVALID_PARAMETER);

  if (kpHeader->length < sizeof(S_ACPIHeader))
  {
    return;
  }

  descPtr = _MapPhysRegion(kPhysAddr,
                           kpHeader->length,
                           MEMMGR_MAP_HARDWARE |
                           MEMMGR_MAP_KERNEL   |
                           MEMMGR_MAP_RO,
                           &mappedSize,
                           &descBase,
                           &errCode);
  ACPI_ASSERT(errCode == NO_ERROR && descPtr != (uintptr_t)NULL,
              "Failed to remap DT",
              errCode);

  signature = *((const uint32_t*)kpHeader->pSignature);
  if (signature != ACPI_FACS_SIG &&
      _VerifyChecksum((const void*)descPtr, kpHeader->length) == false)
  {
    KERNEL_ERROR("ACPI table 0x%08x failed checksum\n", signature);
    errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
    ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DT", errCode);
    return;
  }

  if (*((uint32_t*)kpHeader->pSignature) == ACPI_FADT_SIG)
  {
    _ParseFADT((S_FADT*)descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_FACS_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "FACS found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SSDT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SSDT found at 0x%p",
                 descPtr);
    if (sDrvCtrl.hasS5Values == false)
    {
      _ParseDSDT((const S_DSDT*)descPtr);
    }
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_MADT_SIG)
  {
    _ParseMADT((S_MADT*)descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SBST_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SBST found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SRAT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SRAT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SLIT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SLIT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_MPST_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "MPST found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_NFIT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "NFIT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_HMAT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "HMAT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_PPTT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "PPTT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_PHAT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "PHAT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_CCIT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "CCIT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_CMLT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "CMLT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_BERT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "BERT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_EINJ_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "EINJ found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_ERST_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "ERST found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_HEST_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "HEST found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_PCCT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "PCCT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_BGRT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "BGRT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_CPEP_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "CPEP found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_CSRT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "CSRT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_DBG2_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "DBG2 found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_DBGP_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "DBGP found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_DMAR_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "DMAR found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_DRTM_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "DRTM found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_ECDT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "ECDT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_FPDT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "FPDT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_GTDT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "GTDT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_MCFG_SIG)
  {
    _ParseMCFG((S_MCFGDescriptor*)descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_MSCT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "MSCT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_PRMT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "PRMT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_RAST_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "RAST found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SPCR_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SPCR found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_WDAT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "WDAT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_WSMT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "WSMT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_HPET_SIG)
  {
    _ParseHPET((S_ACPIHPETDescriptor*)descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_TPM2_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "TPM2 found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_CEDT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "CEDT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_IOVT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "IOVT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_SWFT_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "SWFT found at 0x%p",
                 descPtr);
  }
  else if (*((uint32_t*)kpHeader->pSignature) == ACPI_KEYP_SIG)
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "KEYP found at 0x%p",
                 descPtr);
  }
  else
  {
    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Unknown table detected at 0x%p: 0x%08x",
                 descPtr,
                 *((uint32_t*)kpHeader->pSignature));
  }

  /* Unmap memory */
  errCode = MemoryKernelUnmap((void*)descBase, mappedSize);
  ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DT", errCode);
}

static void _ParseFADT(const S_FADT* kpFadtPtr)
{
  uintptr_t           dsdtAddr;
  uintptr_t           dsdtBase;
  uintptr_t           dsdtVirt;
  uintptr_t           mmioBase;
  size_t              mappedSize;
  size_t              dsdtLen;
  const S_ACPIHeader* kpDsdtHdr;
  E_Return            errCode;
  uint16_t            pm1a;
  uint32_t            timeout;


  ACPI_ASSERT(kpFadtPtr != NULL,
              "Tried to parse a NULL FADT",
              ERR_INVALID_PARAMETER);

  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "ACPI FADT at 0x%p",
               kpFadtPtr);

  ACPI_ASSERT(_VerifyChecksum(kpFadtPtr, kpFadtPtr->header.length),
              "FADT Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpFadtPtr->header.pSignature) == ACPI_FADT_SIG,
              "FADT Signature comparison failed",
              ERR_INVALID_VALUE);

  /* Save the FADT data */
  memset(&sDrvCtrl.fadt, 0, sizeof(S_FADT));
  memcpy(&sDrvCtrl.fadt,
         kpFadtPtr,
         MIN(kpFadtPtr->header.length, sizeof(S_FADT)));

  /* Prefer legacy 32-bit I/O port if populated; otherwise use 64-bit X_PM1a */
  if (sDrvCtrl.fadt.pm1aControlBlock == 0 &&
      sDrvCtrl.fadt.header.length >=
      (__builtin_offsetof(S_FADT, xPM1aControlBlock) + sizeof(S_GAddress)) &&
      sDrvCtrl.fadt.xPM1aControlBlock.address != 0)
  {
    if (sDrvCtrl.fadt.xPM1aControlBlock.addressSpace == ADDR_SPACE_SYSTEM_MEMORY)
    {
      sDrvCtrl.pPm1aMMIO = (volatile uint16_t*)_MapPhysRegion(
        (uintptr_t)sDrvCtrl.fadt.xPM1aControlBlock.address,
        sizeof(uint16_t),
        MEMMGR_MAP_HARDWARE | MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
        &mappedSize,
        &mmioBase,
        &errCode);
      ACPI_ASSERT(errCode == NO_ERROR && sDrvCtrl.pPm1aMMIO != NULL,
                  "Failed to map xPM1aControlBlock",
                  errCode);
    }
    else if (sDrvCtrl.fadt.xPM1aControlBlock.addressSpace == ADDR_SPACE_SYSTEM_IO)
    {
      sDrvCtrl.fadt.pm1aControlBlock =
        (uint32_t)sDrvCtrl.fadt.xPM1aControlBlock.address;
    }
  }

  if (sDrvCtrl.fadt.pm1bControlBlock == 0 &&
      sDrvCtrl.fadt.header.length >=
      (__builtin_offsetof(S_FADT, xPM1bControlBlock) + sizeof(S_GAddress)) &&
      sDrvCtrl.fadt.xPM1bControlBlock.address != 0)
  {
    if (sDrvCtrl.fadt.xPM1bControlBlock.addressSpace == ADDR_SPACE_SYSTEM_MEMORY)
    {
      sDrvCtrl.pPm1bMMIO = (volatile uint16_t*)_MapPhysRegion(
        (uintptr_t)sDrvCtrl.fadt.xPM1bControlBlock.address,
        sizeof(uint16_t),
        MEMMGR_MAP_HARDWARE | MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
        &mappedSize,
        &mmioBase,
        &errCode);
      ACPI_ASSERT(errCode == NO_ERROR && sDrvCtrl.pPm1bMMIO != NULL,
                  "Failed to map xPM1bControlBlock",
                  errCode);
    }
    else if (sDrvCtrl.fadt.xPM1bControlBlock.addressSpace == ADDR_SPACE_SYSTEM_IO)
    {
      sDrvCtrl.fadt.pm1bControlBlock =
        (uint32_t)sDrvCtrl.fadt.xPM1bControlBlock.address;
    }
  }

  /* Enable ACPI mode if firmware has not already done so */
  if (sDrvCtrl.fadt.smiCommandPort != 0 &&
      sDrvCtrl.fadt.acpiEnable != 0 &&
      (sDrvCtrl.pPm1aMMIO != NULL || sDrvCtrl.fadt.pm1aControlBlock != 0))
  {
    pm1a = (sDrvCtrl.pPm1aMMIO != NULL)
                      ? _MMIORead16(sDrvCtrl.pPm1aMMIO)
                      : CPUPortReadHalf((uint16_t)sDrvCtrl.fadt.pm1aControlBlock);
    if ((pm1a & ACPI_PM1_CNT_SCI_EN) == 0)
    {
      CPUPortWriteByte(sDrvCtrl.fadt.acpiEnable,
                       (uint16_t)sDrvCtrl.fadt.smiCommandPort);
      timeout = 1000000U;
      while (timeout > 0U)
      {
        pm1a = (sDrvCtrl.pPm1aMMIO != NULL)
                 ? _MMIORead16(sDrvCtrl.pPm1aMMIO)
                 : CPUPortReadHalf((uint16_t)sDrvCtrl.fadt.pm1aControlBlock);
        if ((pm1a & ACPI_PM1_CNT_SCI_EN) != 0)
        {
          break;
        }
        --timeout;
      }
      if (timeout == 0U)
      {
        KERNEL_ERROR("Failed to enable ACPI mode\n");

      }
    }
  }

  /* Parse the DSDT */
  if (kpFadtPtr->header.length >=
      __builtin_offsetof(S_FADT, xDsdt) + sizeof(uint64_t))
  {
    dsdtAddr = sDrvCtrl.fadt.xDsdt;
    if (dsdtAddr == 0)
    {
      dsdtAddr = (uintptr_t)sDrvCtrl.fadt.dsdt;
    }
  }
  else
  {
    dsdtAddr = (uintptr_t)sDrvCtrl.fadt.dsdt;
  }

  if (dsdtAddr == 0)
  {
    return;
  }


  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "    FADT DSDT address is 0x%p",
               dsdtAddr);
  dsdtVirt = _MapPhysRegion(dsdtAddr,
                            sizeof(S_ACPIHeader),
                            MEMMGR_MAP_HARDWARE |
                            MEMMGR_MAP_KERNEL   |
                            MEMMGR_MAP_RO,
                            &mappedSize,
                            &dsdtBase,
                            &errCode);
  ACPI_ASSERT(errCode == NO_ERROR && dsdtVirt != (uintptr_t)NULL,
              "Failed to map DSDT header",
              errCode);
  kpDsdtHdr = (const S_ACPIHeader*)dsdtVirt;
  dsdtLen   = kpDsdtHdr->length;

  errCode = MemoryKernelUnmap((void*)dsdtBase, mappedSize);
  ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DSDT header", errCode);

  if (dsdtLen < sizeof(S_ACPIHeader))
  {
    return;
  }
  dsdtVirt = _MapPhysRegion(dsdtAddr,
                            dsdtLen,
                            MEMMGR_MAP_HARDWARE |
                            MEMMGR_MAP_KERNEL   |
                            MEMMGR_MAP_RO,
                            &mappedSize,
                            &dsdtBase,
                            &errCode);
  ACPI_ASSERT(errCode == NO_ERROR && dsdtVirt != (uintptr_t)NULL,
              "Failed to map DSDT",
              errCode);

  _ParseDSDT((const S_DSDT*)dsdtVirt);

  errCode = MemoryKernelUnmap((void*)dsdtBase, mappedSize);
  ACPI_ASSERT(errCode == NO_ERROR, "Failed to unmap DSDT", errCode);
}

static void _ParseMADT(const S_MADT* kpMadtPtr)
{
  uintptr_t                madtEntry;
  uintptr_t                madtLimit;
  S_APICHeader*            pHeader;
  S_LAPICNode*             pLAPICNode;
  S_LAPICNode*             pLAPICListCursor;
  S_IOAPICNode*            pIOApicNode;
  S_IOAPICNode*            pIOApicListCursor;
  S_InterruptOverrideNode* pIntOverrideNode;
  S_InterruptOverrideNode* pIntOverrideListCursor;
  uint32_t                 lapicId;
  uint32_t                 acpiUid;
  uint32_t                 lapicFlags;
  bool                     isDuplicate;

  ACPI_ASSERT(kpMadtPtr != NULL,
              "Tried to parse a NULL MADT",
              ERR_INVALID_PARAMETER);
  ACPI_ASSERT(kpMadtPtr->header.length >= sizeof(S_MADT),
              "Invalid MADT length",
              ERR_INVALID_VALUE);

  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "ACPI MADT at 0x%p",
               kpMadtPtr);

  ACPI_ASSERT(_VerifyChecksum(kpMadtPtr, kpMadtPtr->header.length),
              "MADT checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpMadtPtr->header.pSignature) == ACPI_MADT_SIG,
              "Invalid MADT signature",
              ERR_INVALID_VALUE);

  madtEntry = (uintptr_t)(kpMadtPtr + 1);
  madtLimit = ((uintptr_t)kpMadtPtr) + kpMadtPtr->header.length;

  /* Get the LAPIC address */
  sDrvCtrl.localApicAddress = kpMadtPtr->localApicAddr;

  while (madtEntry + sizeof(S_APICHeader) <= madtLimit)
  {
    /* Get entry header */
    pHeader = (S_APICHeader*)madtEntry;

    /* Guard against zero-length or truncated entries */
    if (pHeader->length < sizeof(S_APICHeader) ||
        madtEntry + pHeader->length > madtLimit)
    {
      break;
    }

    /* Check entry type */
    if ((pHeader->type == APIC_TYPE_LOCAL_APIC &&
         pHeader->length >= sizeof(S_LAPIC)) ||
        (pHeader->type == APIC_TYPE_LOCAL_X2APIC &&
         pHeader->length >= sizeof(S_LocalX2APIC)))
    {
      KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                   MODULE_NAME,
                   "    Local APIC CPU %d",
                   sDrvCtrl.detectedCPUCount);
      if (pHeader->type == APIC_TYPE_LOCAL_APIC)
      {
        lapicId    = ((const S_LAPIC*)madtEntry)->lapicId;
        acpiUid    = ((const S_LAPIC*)madtEntry)->cpuId;
        lapicFlags = ((const S_LAPIC*)madtEntry)->flags;
      }
      else
      {
        lapicId    = ((const S_LocalX2APIC*)madtEntry)->x2ApicId;
        acpiUid    = ((const S_LocalX2APIC*)madtEntry)->acpiUid;
        lapicFlags = ((const S_LocalX2APIC*)madtEntry)->flags;
      }

      /* Deduplicate in case firmware emits both Type 0 and Type 9 */
      isDuplicate      = false;
      pLAPICListCursor = sDrvCtrl.pLAPICList;
      while (pLAPICListCursor != NULL)
      {
        if (pLAPICListCursor->lapic.lapicId == lapicId)
        {
          isDuplicate = true;
          break;
        }
        pLAPICListCursor = pLAPICListCursor->pNext;
      }


      if (isDuplicate == false &&
          (lapicFlags & (APIC_LAPIC_ENABLED | APIC_LAPIC_ONLINE_CAPABLE)) != 0U &&
          sDrvCtrl.detectedCPUCount < SOC_MAX_CPU_COUNT)
      {
        KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                     MODULE_NAME,
                     "    Local %s CPU %u (APIC ID: %u)",
                     (pHeader->type == APIC_TYPE_LOCAL_X2APIC) ? "x2APIC" : "APIC",
                     sDrvCtrl.detectedCPUCount,
                     lapicId);
        /* Create new LAPIC node */
        pLAPICNode = KMallocNoFree(sizeof(S_LAPICNode));
        ACPI_ASSERT(pLAPICNode != NULL,
                    "Failed to allocate LAPIC node",
                    ERR_NO_MEMORY);

        /* Fill the descriptor */
        pLAPICNode->lapic.lapicId = lapicId;
        pLAPICNode->lapic.cpuId   = acpiUid;
        pLAPICNode->lapic.flags   = lapicFlags;

        /* Link the node */
        ADD_TO_LIST(sDrvCtrl.pLAPICList, pLAPICListCursor, pLAPICNode);
        ++sDrvCtrl.detectedCPUCount;
      }
    }
    else if (pHeader->type == APIC_TYPE_LOCAL_APIC_OVERRIDE &&
             pHeader->length >= sizeof(S_LAPICAddrOverride))
    {
      sDrvCtrl.localApicAddress =
        (uintptr_t)((const S_LAPICAddrOverride*)madtEntry)->localApicAddr;
    }
    else if (pHeader->type == APIC_TYPE_IO_APIC &&
             pHeader->length >= sizeof(S_IOAPIC))
    {
      KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                   MODULE_NAME,
                   "    IO-APIC %d Detected",
                   sDrvCtrl.detectedIOAPICCount);

      /* Create new IO APIC node */
      pIOApicNode = KMallocNoFree(sizeof(S_IOAPICNode));
      ACPI_ASSERT(pIOApicNode != NULL,
                  "Failed to allocate IO APIC node",
                  ERR_NO_MEMORY);

      /* Fill the descriptor */
      pIOApicNode->ioApic.ioApicId = ((S_IOAPIC*)madtEntry)->ioApicId;
      pIOApicNode->ioApic.ioApicAddr = ((S_IOAPIC*)madtEntry)->ioApicAddr;
      pIOApicNode->ioApic.globalSystemInterruptBase =
        ((S_IOAPIC*)madtEntry)->globalSystemInterruptBase;

      /* Link the node */
      ADD_TO_LIST(sDrvCtrl.pIoApicList, pIOApicListCursor, pIOApicNode);
      ++sDrvCtrl.detectedIOAPICCount;
    }
    else if (pHeader->type == APIC_TYPE_INTERRUPT_OVERRIDE &&
             pHeader->length >= sizeof(S_APICInterruptOverride))
    {
      /* Create new IO APIC node */
      pIntOverrideNode = KMallocNoFree(sizeof(S_InterruptOverrideNode));
      ACPI_ASSERT(pIntOverrideNode != NULL,
                  "Failed to allocate interrupt override node",
                  ERR_NO_MEMORY);

      /* Fill the descriptor */
      pIntOverrideNode->intOverride.bus =
        ((S_APICInterruptOverride*)madtEntry)->bus;
      pIntOverrideNode->intOverride.source =
        ((S_APICInterruptOverride*)madtEntry)->source;
      pIntOverrideNode->intOverride.interrupt =
        ((S_APICInterruptOverride*)madtEntry)->interrupt;
      pIntOverrideNode->intOverride.flags =
        ((S_APICInterruptOverride*)madtEntry)->flags;

      /* Link the node */
      ADD_TO_LIST(sDrvCtrl.pIntOverrideList,
                  pIntOverrideListCursor,
                  pIntOverrideNode);
      ++sDrvCtrl.detectedIntOverrideCount;

      KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                   MODULE_NAME,
                   "    Interrupt Override %d => %d",
                   pIntOverrideNode->intOverride.source,
                   pIntOverrideNode->intOverride.interrupt);
    }
    madtEntry += pHeader->length;
  }
}

static void _ParseHPET(const S_ACPIHPETDescriptor* kpHpetPtr)
{
  S_HPETNode* pHpetNode;
  S_HPETNode* pHpetListCursor;

  ACPI_ASSERT(kpHpetPtr != NULL, "Parse a NULL HPET", ERR_INVALID_PARAMETER);


  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "ACPI HPET at 0x%p",
               kpHpetPtr);
  ACPI_ASSERT(kpHpetPtr->header.length >= sizeof(S_ACPIHPETDescriptor),
              "Invalid HPET length",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(_VerifyChecksum(kpHpetPtr, kpHpetPtr->header.length),
              "HPET Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpHpetPtr->header.pSignature) == ACPI_HPET_SIG,
              "HPET Signature comparison failed",
              ERR_INVALID_VALUE);

  if (kpHpetPtr->address.addressSpace != ADDR_SPACE_SYSTEM_MEMORY)
  {
    return;
  }

  /* Create the new HPET node */
  pHpetNode = KMallocNoFree(sizeof(S_HPETNode));
  ACPI_ASSERT(pHpetNode != NULL, "Failed to allocate HPET node", ERR_NO_MEMORY);

  /* Fill the descriptor */
  pHpetNode->hpet.hwRev         = (kpHpetPtr->flags & HPET_FLAGS_HW_REV_MASK) >>
                                   HPET_FLAGS_HW_REV_SHIFT;
  pHpetNode->hpet.comparatorCount = (kpHpetPtr->flags & HPET_FLAGS_CC_MASK) >>
                                      HPET_FLAGS_CC_SHIFT;
  pHpetNode->hpet.counterSize     = (kpHpetPtr->flags & HPET_FLAGS_CS_MASK) >>
                                      HPET_FLAGS_CS_SHIFT;
  pHpetNode->hpet.legacyRepIRQ    = (kpHpetPtr->flags & HPET_FLAGS_IRQ_MASK) >>
                                     HPET_FLAGS_IRQ_SHIFT;
  pHpetNode->hpet.pciVendorId     = kpHpetPtr->pciVendorId;
  pHpetNode->hpet.hpetNumber      = kpHpetPtr->hpetNumber;
  pHpetNode->hpet.minimumTick     = kpHpetPtr->minimumTick;
  pHpetNode->hpet.pageProtection  = kpHpetPtr->pageProtection;
  pHpetNode->hpet.address         = (uintptr_t)kpHpetPtr->address.address;
  pHpetNode->hpet.addressSpace    = kpHpetPtr->address.addressSpace;
  pHpetNode->hpet.bitWidth        = kpHpetPtr->address.bitWidth;
  pHpetNode->hpet.bitOffset       = kpHpetPtr->address.bitOffset;
  pHpetNode->hpet.accessSize      = kpHpetPtr->address.accessSize;

  /* Link the node */
  ADD_TO_LIST(sDrvCtrl.pHpetList, pHpetListCursor, pHpetNode);
  ++sDrvCtrl.detectedHpetCount;
}

static void _ParseMCFG(const S_MCFGDescriptor* kpMcfgPtr)
{
  uint32_t         i;
  uint32_t         toParse;
  S_PCIConfigNode* pNode;
  S_PCIConfigNode* pCursor;

  ACPI_ASSERT(kpMcfgPtr != NULL, "Parse a NULL MCFG", ERR_INVALID_PARAMETER);

  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "ACPI MCFG at 0x%p",
               kpMcfgPtr);

  ACPI_ASSERT(kpMcfgPtr->header.length >=
              (sizeof(S_ACPIHeader) + sizeof(uint64_t)),
              "Invalid MCFG length",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(_VerifyChecksum(kpMcfgPtr, kpMcfgPtr->header.length),
              "MCFG Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((uint32_t*)kpMcfgPtr->header.pSignature) == ACPI_MCFG_SIG,
              "MCFG Signature comparison failed",
              ERR_INVALID_VALUE);

  toParse = kpMcfgPtr->header.length - sizeof(S_ACPIHeader) - sizeof(uint64_t);
  toParse /= sizeof(S_MCFGDescriptorConfigSpace);
  for (i = 0; i < toParse; ++i)
  {
    /* Create the new node */
    pNode = KMallocNoFree(sizeof(S_PCIConfigNode));
    ACPI_ASSERT(pNode != NULL,
                "Failed to allocate PCI config node",
                ERR_NO_MEMORY);
    pNode->pciConfig.baseAddress = kpMcfgPtr->configSpaces[i].baseAddress;
    pNode->pciConfig.pciSegmentGroupNumber =
      kpMcfgPtr->configSpaces[i].pciSegmentGroupNumber;
    pNode->pciConfig.startBusNumber = kpMcfgPtr->configSpaces[i].startBusNumber;
    pNode->pciConfig.endBusNumber = kpMcfgPtr->configSpaces[i].endBusNumber;

    KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "    PCI Config Space %d: Base Address: 0x%p, "
                 "Segment Group: %d, Start Bus: %d, End Bus: %d",
                 i,
                 pNode->pciConfig.baseAddress,
                 pNode->pciConfig.pciSegmentGroupNumber,
                 pNode->pciConfig.startBusNumber,
                 pNode->pciConfig.endBusNumber);

    ADD_TO_LIST(sDrvCtrl.pPCIConfigList, pCursor, pNode);
  }
}

static void _ParseDSDT(const S_DSDT* kpDsdtPtr)
{
  size_t         i;
  size_t         amlLen;
  size_t         pos;
  uint8_t        pkgLead;
  uint8_t        pkgLenBytes;
  uint16_t       slpTypA;
  uint16_t       slpTypB;
  const uint8_t* kpAml;
  bool           hasNameOp;
  uint32_t       pkgName;

  ACPI_ASSERT(kpDsdtPtr != NULL, "Parse a NULL DSDT", ERR_INVALID_PARAMETER);
  ACPI_ASSERT(kpDsdtPtr->header.length >= sizeof(S_ACPIHeader),
              "Invalid DSDT length",
              ERR_INVALID_VALUE);

  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "ACPI DSDT at 0x%p",
               kpDsdtPtr);

  ACPI_ASSERT(_VerifyChecksum(kpDsdtPtr, kpDsdtPtr->header.length),
              "DSDT Checksum failed",
              ERR_INVALID_VALUE);
  ACPI_ASSERT(*((const uint32_t*)kpDsdtPtr->header.pSignature) == ACPI_DSDT_SIG ||
              *((const uint32_t*)kpDsdtPtr->header.pSignature) == ACPI_SSDT_SIG,
              "DSDT Signature comparison failed",
              ERR_INVALID_VALUE);

  /* Search for the S5 sequence to get the register values */
  amlLen = kpDsdtPtr->header.length - sizeof(S_ACPIHeader);
  if (amlLen < 8)
  {
    return;
  }

  kpAml = kpDsdtPtr->aml;
  for (i = 1; (i + sizeof(uint32_t) + 2) <= amlLen; ++i)
  {
    hasNameOp = (kpAml[i - 1] == AML_NAME_OP) ||
                     (i >= 2 && kpAml[i - 1] == AML_ROOT_CHAR &&
                      kpAml[i - 2] == AML_NAME_OP);

    memcpy(&pkgName, &kpAml[i], sizeof(uint32_t));
    if (pkgName == S5_PACKAGE_NAME &&
        hasNameOp &&
        kpAml[i + sizeof(uint32_t)] == AML_PACKAGE_OP)
    {
      pos = i + sizeof(uint32_t) + 1;
      if (pos >= amlLen)
      {
        continue;
      }
      pkgLead     = kpAml[pos++];
      pkgLenBytes = (pkgLead >> 6) & 0x03U;
      if (pos + pkgLenBytes + 1 > amlLen)
      {
        continue;
      }
      pos += pkgLenBytes;

      if (kpAml[pos++] < 2)
      {
        continue;
      }

      if (_ReadAMLInteger(kpAml, amlLen, &pos, &slpTypA) == true &&
          _ReadAMLInteger(kpAml, amlLen, &pos, &slpTypB) == true)
      {
        sDrvCtrl.shutdownRegValue[0] = slpTypA;
        sDrvCtrl.shutdownRegValue[1] = slpTypB;
        sDrvCtrl.hasS5Values         = true;

        KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
                     MODULE_NAME,
                     "    Found S5 Package Shutdown Values: 0x%04X, 0x%04X",
                     sDrvCtrl.shutdownRegValue[0],
                     sDrvCtrl.shutdownRegValue[1]);
        break;
      }
    }
  }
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
    retCode = -EINVAL;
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

  if ((uintptr_t)pFileHandle > 0 &&
      (uintptr_t)pFileHandle < (uintptr_t)-4095 &&
      pBuffer != NULL)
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
  E_Return                 retCode;
  uint32_t                 i;
  S_InterruptOverrideNode* pIntOverrideNode;
  int32_t                  written;

  retCode = ProcFSCreateEntry(ACPI_PROCFS_DIR_PATH,
                              0444,
                              NULL,
                              &sProcFSOps,
                              NULL,
                              &spProcFSMainEntry);
  if (retCode != NO_ERROR)
  {
    return retCode;
  }

  written = snprintf(sProcFSString,
                     PROCFS_STRING_LENGTH,
                     "Version: %d\n"
                     "Base Address: 0x%p\n"
                     "LAPIC Count: %d\n"
                     "IO-APIC Count: %d\n"
                     "HPET Count: %d\n",
                     sDrvCtrl.version,
                     sDrvCtrl.baseAddress,
                     sDrvCtrl.detectedCPUCount,
                     sDrvCtrl.detectedIOAPICCount,
                     sDrvCtrl.detectedHpetCount);
  if (written > 0)
  {
    sProcFSStringLength = MIN((size_t)written,
                              (size_t)(PROCFS_STRING_LENGTH - 1));
  }
  if (sProcFSStringLength < PROCFS_STRING_LENGTH - 1)
  {
    written = snprintf(sProcFSString + sProcFSStringLength,
                       PROCFS_STRING_LENGTH - sProcFSStringLength,
                       "Interrupt Overrides: %d\n",
                       sDrvCtrl.detectedIntOverrideCount);
    if (written > 0)
    {
      sProcFSStringLength = MIN(sProcFSStringLength + (size_t)written,
                                (size_t)(PROCFS_STRING_LENGTH - 1));
    }
  }
  pIntOverrideNode = sDrvCtrl.pIntOverrideList;
  for (i = 0;
       i < sDrvCtrl.detectedIntOverrideCount && pIntOverrideNode != NULL;
       ++i)
  {
    if (sProcFSStringLength >= PROCFS_STRING_LENGTH - 1)
    {
      break;
    }
    written = snprintf(sProcFSString + sProcFSStringLength,
                       PROCFS_STRING_LENGTH - sProcFSStringLength,
                       "  Bus: %d, Source: %d, Destination: %d, "
                       "Flags: 0x%X\n",
                       pIntOverrideNode->intOverride.bus,
                       pIntOverrideNode->intOverride.source,
                       pIntOverrideNode->intOverride.interrupt,
                       pIntOverrideNode->intOverride.flags);
    if (written > 0)
    {
      sProcFSStringLength = MIN(sProcFSStringLength + (size_t)written,
                                (size_t)(PROCFS_STRING_LENGTH - 1));
    }
    pIntOverrideNode = pIntOverrideNode->pNext;
  }

  return retCode;
}

uint32_t ACPIGetLAPICCount(void)
{
  return sDrvCtrl.detectedCPUCount;
}

const S_LAPICNode* ACPIGetLAPICList(void)
{
  return sDrvCtrl.pLAPICList;
}

uintptr_t ACPIGetLAPICBaseAddress(void)
{
  return sDrvCtrl.localApicAddress;
}

uint8_t ACPIGetIOAPICCount(void)
{
  return sDrvCtrl.detectedIOAPICCount;
}

const S_IOAPICNode* ACPIGetIOAPICList(void)
{
  return sDrvCtrl.pIoApicList;
}

const S_HPETNode* ACPIGetHPETList(void)
{
  return sDrvCtrl.pHpetList;
}

uint32_t ACPIGetRemapedIRQ(const uint32_t kIRQNumber)
{
  const S_InterruptOverrideNode* kpOverride;
  uint32_t                       retValue;

  /* Search for the override */
  retValue   = kIRQNumber;
  kpOverride = sDrvCtrl.pIntOverrideList;
  while (kpOverride != NULL)
  {
    if (kpOverride->intOverride.bus == 0 &&
        kpOverride->intOverride.source == kIRQNumber)
    {
      retValue = kpOverride->intOverride.interrupt;
      break;
    }
    kpOverride = kpOverride->pNext;
  }

  /* If we did not find the interrupt, there is no redirection. */
  return retValue;
}

uint16_t ACPIGetIRQOverrideFlags(const uint32_t kIRQNumber)
{
  const S_InterruptOverrideNode* kpOverride;

  kpOverride = sDrvCtrl.pIntOverrideList;
  while (kpOverride != NULL)
  {
    if (kpOverride->intOverride.bus == 0 &&
        kpOverride->intOverride.source == kIRQNumber)
    {
      return kpOverride->intOverride.flags;
    }
    kpOverride = kpOverride->pNext;
  }
  return 0;
}

const S_PCIConfigNode* ACPIGetPCIConfigList(void)
{
  return sDrvCtrl.pPCIConfigList;
}

void SystemShutdown(void)
{
  uint16_t slpA;
  uint16_t slpB;
  uint16_t value;

  KERNEL_DEBUG(ACPI_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "Shutting down the system via ACPI");

  if (sDrvCtrl.hasS5Values == true)
  {
    slpA = (uint16_t)((sDrvCtrl.shutdownRegValue[0] << ACPI_PM1_CNT_SLP_SHIFT) &
                      ACPI_PM1_CNT_SLP_MASK);
    if (sDrvCtrl.pPm1aMMIO != NULL)
    {
      value = (_MMIORead16(sDrvCtrl.pPm1aMMIO) &
               ~(ACPI_PM1_CNT_SLP_MASK | ACPI_PM1_CNT_SLP_EN)) |
              slpA | ACPI_PM1_CNT_SLP_EN;
      _MMIOWrite16(sDrvCtrl.pPm1aMMIO, value);
    }
    else if (sDrvCtrl.fadt.pm1aControlBlock != 0)
    {
      value = (CPUPortReadHalf((uint16_t)sDrvCtrl.fadt.pm1aControlBlock) &
               ~(ACPI_PM1_CNT_SLP_MASK | ACPI_PM1_CNT_SLP_EN)) |
              slpA | ACPI_PM1_CNT_SLP_EN;
      CPUPortWriteHalf(value, (uint16_t)sDrvCtrl.fadt.pm1aControlBlock);
    }

    slpB = (uint16_t)((sDrvCtrl.shutdownRegValue[1] << ACPI_PM1_CNT_SLP_SHIFT) &
                      ACPI_PM1_CNT_SLP_MASK);
    if (sDrvCtrl.pPm1bMMIO != NULL)
    {
      value = (_MMIORead16(sDrvCtrl.pPm1bMMIO) &
               ~(ACPI_PM1_CNT_SLP_MASK | ACPI_PM1_CNT_SLP_EN)) |
              slpB | ACPI_PM1_CNT_SLP_EN;
      _MMIOWrite16(sDrvCtrl.pPm1bMMIO, value);
    }
    else if (sDrvCtrl.fadt.pm1bControlBlock != 0)
    {
      value = (CPUPortReadHalf((uint16_t)sDrvCtrl.fadt.pm1bControlBlock) &
               ~(ACPI_PM1_CNT_SLP_MASK | ACPI_PM1_CNT_SLP_EN)) |
              slpB | ACPI_PM1_CNT_SLP_EN;
      CPUPortWriteHalf(value, (uint16_t)sDrvCtrl.fadt.pm1bControlBlock);
    }
  }

  while (1)
  {
    CPUInterruptDisable();
    CPUHalt();
  }
}


/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86ACPIDriver);

/************************************ EOF *************************************/