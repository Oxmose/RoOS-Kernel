/*******************************************************************************
 * @file PCIExpress.c
 *
 * @see PCIExpress.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 08/10/2026
 *
 * @version 1.0
 *
 * @brief Peripheral Component Interconnect Express (PCIe) driver.
 *
 * @details PCIe (Peripheral Component Interconnect Express) driver. This driver
 * provides basic access to the PCIe bus and its features.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <ACPI.h>
#include <Panic.h>
#include <X64Cpu.h>
#include <MMIO.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <Memory.h>
#include <Interrupts.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <PCIExpress.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Size of the PCIe bus space */
#define PCIE_BUS_SIZE 0x100000U
/** @brief Maximum number of devices per PCIe bus */
#define PCIE_MAX_DEVICES_PER_BUS 32U
/** @brief Maximum number of functions per PCIe device */
#define PCIE_MAX_FUNCTIONS_PER_DEVICE 8U

/** @brief Size of the PCIe class code table */
#define PCIE_CLASS_TABLE_SIZE 0x14U
/** @brief Class code for co-processor */
#define PCIE_CLASS_CO_PROCESSOR 0x40U

/** @brief Size of the PCIe class 0 table */
#define PCIE_CLASS0_TABLE_SIZE 2U
/** @brief Size of the PCIe class 1 table */
#define PCIE_CLASS1_TABLE_SIZE 9U
/** @brief Size of the PCIe class 2 table */
#define PCIE_CLASS2_TABLE_SIZE 9U
/** @brief Size of the PCIe class 3 table */
#define PCIE_CLASS3_TABLE_SIZE 3U
/** @brief Size of the PCIe class 4 table */
#define PCIE_CLASS4_TABLE_SIZE 4U
/** @brief Size of the PCIe class 5 table */
#define PCIE_CLASS5_TABLE_SIZE 2U
/** @brief Size of the PCIe class 6 table */
#define PCIE_CLASS6_TABLE_SIZE 11U
/** @brief Size of the PCIe class 7 table */
#define PCIE_CLASS7_TABLE_SIZE 6U
/** @brief Size of the PCIe class 8 table */
#define PCIE_CLASS8_TABLE_SIZE 7U
/** @brief Size of the PCIe class 9 table */
#define PCIE_CLASS9_TABLE_SIZE 5U
/** @brief Size of the PCIe class A table */
#define PCIE_CLASSA_TABLE_SIZE 1U
/** @brief Size of the PCIe class B table */
#define PCIE_CLASSB_TABLE_SIZE 65U
/** @brief Size of the PCIe class C table */
#define PCIE_CLASSC_TABLE_SIZE 10U
/** @brief Size of the PCIe class D table */
#define PCIE_CLASSD_TABLE_SIZE 34U
/** @brief Size of the PCIe class E table */
#define PCIE_CLASSE_TABLE_SIZE 1U
/** @brief Size of the PCIe class F table */
#define PCIE_CLASSF_TABLE_SIZE 4U
/** @brief Size of the PCIe class 10 table */
#define PCIE_CLASS10_TABLE_SIZE 17U
/** @brief Size of the PCIe class 11 table */
#define PCIE_CLASS11_TABLE_SIZE 33U

/** @brief Bit mask for the I/O space enable bit in the PCI command */
#define PCI_COMMAND_IO_SPACE_ENABLE 0x0001U
/** @brief Bit mask for the memory space enable bit in the PCI command */
#define PCI_COMMAND_MEMORY_SPACE_ENABLE 0x0002U
/** @brief Bit mask for the bus master enable bit in the PCI command */
#define PCI_COMMAND_BUS_MASTER_ENABLE 0x0004U
/** @brief Bit mask for the legacy interrupt disable bit in the PCI command */
#define PCI_COMMAND_LEGACY_INTERRUPT_DISABLE 0x0400U

/** @brief Maximum number of capabilities to visit */
#define PCI_MAX_CAP_VISIT 48U
/** @brief Starting offset for extended capabilities */
#define PCI_EXT_CAP_START_OFFSET 0x100U
/** @brief Maximum number of extended capabilities to visit */
#define PCI_EXT_MAX_CAP_VISIT 480U

/** @brief PCI configuration status register */
#define PCI_REG_STATUS 0x06U
/** @brief PCI configuration capabilities list pointer register */
#define PCI_STATUS_CAP_LIST 0x10U
/** @brief PCI configuration capabilities pointer register */
#define PCI_REG_CAP_PTR 0x34U

/** @brief MSI control bit for enabling MSI */
#define PCIE_MSI_CONTROL_ENABLE 0x00010000U
/** @brief MSI Multiple Message Enable mask (bits 22:20 of cap DWORD) */
#define PCIE_MSI_CONTROL_MME_MASK 0x00700000U
/** @brief MSI control bit for 64-bit address support */
#define PCIE_MSI_CONTROL_64BIT 0x00800000U
/** @brief MSI control bit for Per-Vector Masking support */
#define PCIE_MSI_CONTROL_PVM 0x01000000U
/** @brief MSI-X control bit for enabling MSI-X */
#define PCIE_MSIX_CONTROL_ENABLE 0x80000000U
/** @brief MSI-X control bit for masking MSI-X */
#define PCIE_MSIX_CONTROL_MASK 0x40000000U
/** @brief MSI-X table size mask (bits 10:0 of Message Control, encoded as N - 1) */
#define PCIE_MSIX_TABLE_SIZE_MASK 0x07FFU
/** @brief MSI-X table entry control vector mask bit */
#define PCIE_MSIX_ENTRY_MASKED 0x00000001U
/** @brief MSI/MSI-X x86 LAPIC message address base */
#define PCIE_MSI_LAPIC_ADDR_BASE 0xFEE00000U
/** @brief MSI/MSI-X destination APIC ID shift */
#define PCIE_MSI_DEST_ID_SHIFT 12U
/** @brief Minimum external hardware interrupt vector (0x00..0x1F are CPU exceptions) */
#define PCIE_MIN_INT_VECTOR 0x20U
/** @brief Maximum external hardware interrupt vector (0xFF is spurious) */
#define PCIE_MAX_INT_VECTOR 0xFEU

/** @brief PCI Header Type mask (bits 6:0, bit 7 is multi-function flag) */
#define PCI_HEADER_TYPE_MASK 0x7FU

/** @brief Maximum number of PCIe BARS */
#define PCI_MAX_BARS 6U

/** @brief Current module name */
#define MODULE_NAME "X86 PCIE"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the PCIE to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the PCIE to ensure correctness of
 * execution. Due to the critical nature of the PCIE, any error generates
 * a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define PCIE_ASSERT(COND, MSG, ERROR) {                   \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/**
 * @brief Gets the address of the PCIe configuration space for a given bus,
 * device, and function.
 *
 * @details This macro calculates the address of the PCIe configuration space
 * for a given bus, device, and function.
 * The address is calculated based on the base address of the PCIe configuration
 * space and the bus, device, and function numbers.
 *
 * @param[in] START_BUS The starting bus number.
 * @param[in] BUS The bus number.
 * @param[in] DEVICE The device number.
 * @param[in] FUNCTION The function number.
 * @param[in] BASE_ADDRESS The base address of the PCIe configuration space.
 *
 * @return The address of the PCIe configuration space for the given bus,
 * device, and function.
 */
#define GET_FUNCTIONS_SPACE(START_BUS, BUS, DEVICE, FUNCTION, BASE_ADDRESS) \
  ((uintptr_t)BASE_ADDRESS +                                                \
   ((uintptr_t)(BUS - START_BUS) << 20) +                                   \
   ((uintptr_t)DEVICE << 15) +                                              \
   ((uintptr_t)FUNCTION << 12))


/**
 * @brief Extracts the capability ID from the capability header
 *
 * @details Extracts the capability ID from the capability header. The
 * capability ID is the lower 16 bits of the capability header.
 *
 * @param[in] HEADER The capability header.
 *
 * @return The capability ID.
 */
#define PCI_EXT_CAP_ID(HEADER) (uint16_t)((HEADER) & 0xFFFF)

/**
 * @brief Extracts the next capability pointer from the capability header.
 *
 * @details Extracts the next capability pointer from the capability header. The
 * next capability pointer is the upper 12 bits of the capability header,
 * shifted right by 20 bits.
 *
 * @param[in] HEADER The capability header.
 *
 * @return The next capability pointer.
 */
#define PCI_EXT_CAP_NEXT(HEADER) ((uint16_t)(((HEADER) >> 20) & 0xFFC))

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Gets the full class code string for a given class code, subclass, and
 * programming interface.
 *
 * @details This function retrieves the full class code string for a given class
 * code, subclass, and programming interface. It uses the class code and
 * subclass to determine the appropriate string to return.
 *
 * @param[in] kClassCode The class code of the PCIe device.
 * @param[in] kSubclass The subclass of the PCIe device.
 * @param[in] kProgIF The programming interface of the PCIe device.
 * @param[out] pDeviceDesc The PCIe device descriptor to populate with the full
 * class code string.
 */
static void _GetFullClassCodeString(const uint8_t kClassCode,
                                    const uint8_t kSubclass,
                                    const uint8_t kProgIF,
                                    S_PCIDevice*  pDeviceDesc);

/**
 * @brief Gets the full programming interface string for a given class code,
 * subclass, and programming interface.
 *
 * @details This function retrieves the full programming interface string for a
 * given class code, subclass, and programming interface. It uses the class code
 * and subclass to determine the appropriate string to return.
 *
 * @param[in] kClassCode The class code of the PCIe device.
 * @param[in] kSubclass The subclass of the PCIe device.
 * @param[in] kProgIF The programming interface of the PCIe device.
 * @param[out] pDeviceDesc The PCIe device descriptor to populate with the full
 * programming interface string.
 */
static void _GetFullProgIFString(const uint8_t kClassCode,
                                 const uint8_t kSubclass,
                                 const uint8_t kProgIF,
                                 S_PCIDevice*  pDeviceDesc);

/**
 * @brief Probes the PCIe devices.
 *
 * @details This function probes the PCIe devices. It iterates through the list
 * of PCI configuration nodes and initializes the corresponding info drivers for
 * each PCI device found.
 *
 * @param[in] kpPCIConfigList The list of PCI configuration nodes.
 *
 * @return The function returns an E_Return value indicating the success or
 * failure of the operation.
 */
static E_Return _ProbeDevices(const S_PCIConfigNode* kpPCIConfigList);

/**
 * @brief Attaches the PCIE driver to the system.
 *
 * @details Attaches the PCIE driver to the system. This function will
 * initialize the PCIE hardware and retreive the PCIE parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Start address of the registered kernel PCI drivers table */
extern const uintptr_t _START_PCI_TABLE_ADDR[];
extern const uintptr_t _END_PCI_TABLE_ADDR[];

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief PCIE driver instance. */
static S_LayerDriver  sX86PCIEDriver =
{
  .pName         = "X86 PCIE Driver",
  .pDescription  = "X86 PCI Express driver for roOs.",
  .pVersion      = "1.0",
  .layer         = 4,
  .pDriverAttach = _Attach
};

/** @brief Pointer to the list of PCIe devices */
static S_PCIDevice* spDevices = NULL;

/** @brief PCIe class code strings */
const char* skpPCIEClassCodeStrings[PCIE_CLASS_TABLE_SIZE] =
{
  "Unclassified",
  "Mass Storage Controller",
  "Network Controller",
  "Display Controller",
  "Multimedia Controller",
  "Memory Controller",
  "Bridge Device",
  "Simple Communication Controller",
  "Base System Peripheral",
  "Input Device Controller",
  "Docking Station",
  "Processor",
  "Serial Bus Controller",
  "Wireless Controller",
  "Intelligent I/O Controller",
  "Satellite Communication Controller",
  "Encryption/Decryption Controller",
  "Data Acquisition and Signal Processing Controller",
  "Processing Accelerator",
  "Non-Essential Instrumentation",
};

/** @brief PCIe Subclass 0 code strings */
const char* skpPCIESubClass0CodeStrings[PCIE_CLASS0_TABLE_SIZE] =
{
  "Non-VGA-Compatible Device",
  "VGA-Compatible Device"
};

/** @brief PCIe Subclass 1 code strings */
const char* skpPCIESubClass1CodeStrings[PCIE_CLASS1_TABLE_SIZE] =
{
  "SCSI Bus Controller",
  "IDE Controller",
  "Floppy Disk Controller",
  "IPI Bus Controller",
  "RAID Controller",
  "ATA Controller",
  "Serial ATA Controller",
  "Serial Attached SCSI Controller",
  "Non-Volatile Memory Controller"
};

/** @brief PCIe Subclass 2 code strings */
const char* skpPCIESubClass2CodeStrings[PCIE_CLASS2_TABLE_SIZE] =
{
  "Ethernet Controller",
  "Token Ring Controller",
  "FDDI Controller",
  "ATM Controller",
  "ISDN Controller",
  "WorldFip Controller",
  "PICMG 2.14 Multi Computing",
  "Infiniband Controller",
  "Fabric Controller"
};

/** @brief PCIe Subclass 3 code strings */
const char* skpPCIESubClass3CodeStrings[PCIE_CLASS3_TABLE_SIZE] =
{
  "VGA-Compatible Controller",
  "XGA Controller",
  "3D Controller"
};

/** @brief PCIe Subclass 4 code strings */
const char* skpPCIESubClass4CodeStrings[PCIE_CLASS4_TABLE_SIZE] =
{
  "Multimedia Video Controller",
  "Multimedia Audio Controller",
  "Computer Telephony Device",
  "Audio Device"
};

/** @brief PCIe Subclass 5 code strings */
const char* skpPCIESubClass5CodeStrings[PCIE_CLASS5_TABLE_SIZE] =
{
  "RAM Controller",
  "Flash Controller"
};

/** @brief PCIe Subclass 6 code strings */
const char* skpPCIESubClass6CodeStrings[PCIE_CLASS6_TABLE_SIZE] =
{
  "Host Bridge",
  "ISA Bridge",
  "EISA Bridge",
  "MCA Bridge",
  "PCI-to-PCI Bridge",
  "PCMCIA Bridge",
  "NuBus Bridge",
  "CardBus Bridge",
  "RACEway Bridge",
  "Semi-transparent PCI-to-PCI Bridge",
  "InfiniBand-to-PCI Host Bridge"
};

/** @brief PCIe Subclass 7 code strings */
const char* skpPCIESubClass7CodeStrings[PCIE_CLASS7_TABLE_SIZE] =
{
  "Serial Controller",
  "Parallel Controller",
  "Multiport Serial Controller",
  "Modem",
  "IEEE 488.1/2 (GPIB) Controller",
  "Smart Card Controller"
};

/** @brief PCIe Subclass 8 code strings */
const char* skpPCIESubClass8CodeStrings[PCIE_CLASS8_TABLE_SIZE] =
{
  "PIC",
  "DMA Controller",
  "Timer",
  "RTC Controller",
  "PCI Hot-Plug Controller",
  "SD Host controller",
  "IOMMU"
};

/** @brief PCIe Subclass 9 code strings */
const char* skpPCIESubClass9CodeStrings[PCIE_CLASS9_TABLE_SIZE] =
{
  "Keyboard Controller",
  "Digitizer Pen",
  "Mouse Controller",
  "Scanner Controller",
  "Gameport Controller"
};

/** @brief PCIe Subclass A code strings */
const char* skpPCIESubClassACodeStrings[PCIE_CLASSA_TABLE_SIZE] =
{
  "Generic Docking Station"
};

/** @brief PCIe Subclass B code strings */
const char* skpPCIESubClassBCodeStrings[PCIE_CLASSB_TABLE_SIZE] =
{
  "386 Processor",
  "486 Processor",
  "Pentium Processor",
  "Pentium Pro Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Alpha Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "PowerPC Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "MIPS Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Unknown Processor",
  "Co-Processor"
};

/** @brief PCIe Subclass C code strings */
const char* skpPCIESubClassCCodeStrings[PCIE_CLASSC_TABLE_SIZE] =
{
  "FireWire (IEEE 1394) Controller",
  "ACCESS Bus Controller",
  "SSA Controller",
  "USB Controller",
  "Fibre Channel Controller",
  "SMBus Controller",
  "InfiniBand Controller",
  "IPMI Interface",
  "SERCOS Interface",
  "CANbus Controller"
};

/** @brief PCIe Subclass D code strings */
const char* skpPCIESubClassDCodeStrings[PCIE_CLASSD_TABLE_SIZE] =
{
  "iRDA Compatible Controller",
  "Consumer IR Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "RF Controller",
  "Bluetooth Controller",
  "Broadband Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Ethernet Controller (802.1a)",
  "Ethernet Controller (802.1b)"
};

/** @brief PCIe Subclass E code strings */
const char* skpPCIESubClassECodeStrings[PCIE_CLASSE_TABLE_SIZE] =
{
  "I2O"
};

/** @brief PCIe Subclass F code strings */
const char* skpPCIESubClassFCodeStrings[PCIE_CLASSF_TABLE_SIZE] =
{
  "Satellite TV Controller",
  "Satellite Audio Controller",
  "Satellite Voice Controller",
  "Satellite Data Controller"
};

/** @brief PCIe Subclass 10 code strings */
const char* skpPCIESubClass10CodeStrings[PCIE_CLASS10_TABLE_SIZE] =
{
  "Network and Computing Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Unknown Encryption/Decryption",
  "Entertainment Encryption/Decryption"
};

/** @brief PCIe Subclass 11 code strings */
const char* skpPCIESubClass11CodeStrings[PCIE_CLASS11_TABLE_SIZE] =
{
  "DPIO Modules",
  "Performance Counters",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Communication Synchronizer",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Unknown Controller",
  "Signal Processing Management"
};

/** @brief Array of PCIe Subclass code strings */
static const char** const skpPCIESubClassCodeStrings[PCIE_CLASS_TABLE_SIZE] =
{
  skpPCIESubClass0CodeStrings,
  skpPCIESubClass1CodeStrings,
  skpPCIESubClass2CodeStrings,
  skpPCIESubClass3CodeStrings,
  skpPCIESubClass4CodeStrings,
  skpPCIESubClass5CodeStrings,
  skpPCIESubClass6CodeStrings,
  skpPCIESubClass7CodeStrings,
  skpPCIESubClass8CodeStrings,
  skpPCIESubClass9CodeStrings,
  skpPCIESubClassACodeStrings,
  skpPCIESubClassBCodeStrings,
  skpPCIESubClassCCodeStrings,
  skpPCIESubClassDCodeStrings,
  skpPCIESubClassECodeStrings,
  skpPCIESubClassFCodeStrings,
  skpPCIESubClass10CodeStrings,
  skpPCIESubClass11CodeStrings,
  NULL,
  NULL
};

/** @brief Array of PCIe Subclass code sizes */
static const uint32_t skpPCIESubClassCodeSizes[PCIE_CLASS_TABLE_SIZE] =
{
  PCIE_CLASS0_TABLE_SIZE,
  PCIE_CLASS1_TABLE_SIZE,
  PCIE_CLASS2_TABLE_SIZE,
  PCIE_CLASS3_TABLE_SIZE,
  PCIE_CLASS4_TABLE_SIZE,
  PCIE_CLASS5_TABLE_SIZE,
  PCIE_CLASS6_TABLE_SIZE,
  PCIE_CLASS7_TABLE_SIZE,
  PCIE_CLASS8_TABLE_SIZE,
  PCIE_CLASS9_TABLE_SIZE,
  PCIE_CLASSA_TABLE_SIZE,
  PCIE_CLASSB_TABLE_SIZE,
  PCIE_CLASSC_TABLE_SIZE,
  PCIE_CLASSD_TABLE_SIZE,
  PCIE_CLASSE_TABLE_SIZE,
  PCIE_CLASSF_TABLE_SIZE,
  PCIE_CLASS10_TABLE_SIZE,
  PCIE_CLASS11_TABLE_SIZE,
  0,
  0
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _GetFullProgIFString(const uint8_t kClassCode,
                                 const uint8_t kSubclass,
                                 const uint8_t kProgIF,
                                 S_PCIDevice*  pDeviceDesc)
{
  pDeviceDesc->pProgIFName = "Unknown";
  switch (kClassCode)
  {
    case 1: /* Mass Storage Controller */
      switch (kSubclass)
      {
        case 1: /* IDE Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "ISA Compatibility Mode 0";
              break;
            case 0x05:
              pDeviceDesc->pProgIFName = "PCI Native Mode 5";
              break;
            case 0xA:
              pDeviceDesc->pProgIFName = "ISA Compatibility Mode A";
              break;
            case 0xF:
              pDeviceDesc->pProgIFName = "PCI Native Mode F";
              break;
            case 0x80:
              pDeviceDesc->pProgIFName = "ISA Compatibility Mode 80";
              break;
            case 0x85:
              pDeviceDesc->pProgIFName = "PCI Native Mode 85";
              break;
            case 0x8A:
              pDeviceDesc->pProgIFName = "ISA Compatibility Mode 8A";
              break;
            case 0x8F:
              pDeviceDesc->pProgIFName = "PCI Native Mode 8F";
              break;
            default:
              break;
          }
          break;
        case 5: /* ATA Disk Controller */
          switch (kProgIF)
          {
            case 0x20:
              pDeviceDesc->pProgIFName = "Single DMA";
              break;
            case 0x30:
              pDeviceDesc->pProgIFName = "Chained DMA";
              break;
            default:
              break;
          }
          break;
        case 6: /* Serial ATA Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Vendor Specific Interface";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "AHCI 1.0 Interface";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "Serial Storage Bus Interface";
              break;
            default:
              break;
          }
          break;
        case 7: /* Serial Attached SCSI Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "SAS";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Serial Storage Bus Interface";
              break;
            default:
              break;
          }
          break;
        case 8: /* Non-Volatile Memory Controller */
          switch (kProgIF)
          {
            case 0x01:
              pDeviceDesc->pProgIFName = "NVMHCI";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "NVM Express";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 3: /* Display Controller */
      switch (kSubclass)
      {
        case 0: /* VGA-Compatible Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "VGA Controller";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "8514-Compatible Controller";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 6: /* Bridge Device */
      switch (kSubclass)
      {
        case 4: /* PCI-to-PCI Bridge */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Normal Decode";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Subtractive Decode";
              break;
            default:
              break;
          }
          break;
        case 8: /* InfiniBand-to-PCI Host Bridge */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Transparent Mode";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Endpoint Mode";
              break;
            default:
              break;
          }
          break;
        case 9: /* PCI-to-PCI Bridge (Semi-transparent) */
          switch (kProgIF)
          {
            case 0x40:
              pDeviceDesc->pProgIFName = "Semi-Transparent, Primary";
              break;
            case 0x80:
              pDeviceDesc->pProgIFName = "Semi-Transparent, Secondary";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 7: /* Simple Communication Controller */
      switch (kSubclass)
      {
        case 0: /* Serial Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "8250-Compatible";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "16450-Compatible";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "16550-Compatible";
              break;
            case 0x03:
              pDeviceDesc->pProgIFName = "16650-Compatible";
              break;
            case 0x04:
              pDeviceDesc->pProgIFName = "16750-Compatible";
              break;
            case 0x05:
              pDeviceDesc->pProgIFName = "16850-Compatible";
              break;
            case 0x06:
              pDeviceDesc->pProgIFName = "16950-Compatible";
              break;
            default:
              break;
          }
          break;
        case 1: /* Parallel Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Standard Parallel Port";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Bi-Directional Parallel Port";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "ECP 1.X Compliant Parallel Port";
              break;
            case 0x03:
              pDeviceDesc->pProgIFName = "IEEE 1284 Controller";
              break;
            case 0xFE:
              pDeviceDesc->pProgIFName = "IEEE 1284 Target Device";
              break;
            default:
              break;
          }
          break;
        case 3: /* Multiport Serial Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Generic Modem";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Hayes 16450-Compatible Interface";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "Hayes 16550-Compatible Interface";
              break;
            case 0x03:
              pDeviceDesc->pProgIFName = "Hayes 16650-Compatible Interface";
              break;
            case 0x04:
              pDeviceDesc->pProgIFName = "Hayes 16750-Compatible Interface";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 8: /* Base System Peripheral */
      switch (kSubclass)
      {
        case 0: /* PIC */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "8259-Compatible PIC";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "ISA-Compatible PIC";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "EISA-Compatible PIC";
              break;
            case 0x10:
              pDeviceDesc->pProgIFName = "I/O APIC Interrupt Controller";
              break;
            case 0x20:
              pDeviceDesc->pProgIFName = "I/O xAPIC Interrupt Controller";
              break;
            default:
              break;
          }
          break;
        case 1: /* DMA Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "8237-Compatible DMA Controller";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "ISA-Compatible DMA Controller";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "EISA-Compatible DMA Controller";
              break;
            default:
              break;
          }
          break;
        case 2: /* Timer */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "8254-Compatible Timer";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "ISA-Compatible Timer";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "EISA-Compatible Timer";
              break;
            case 0x03:
              pDeviceDesc->pProgIFName = "HPET";
              break;
            default:
              break;
          }
          break;
        case 3: /* RTC Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "RTC Controller";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "ISA Compatible RTC Controller";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 9: /* Input Device Controller */
      switch (kSubclass)
      {
        case 4: /* Gameport Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Generic Gameport Controller";
              break;
            case 0x10:
              pDeviceDesc->pProgIFName = "Extended Gameport Controller";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    case 0xC: /* Serial Bus Controller */
      switch (kSubclass)
      {
        case 0: /* FireWire (IEEE 1394) Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "Generic";
              break;
            case 0x10:
              pDeviceDesc->pProgIFName = "OHCI";
              break;
            default:
              break;
          }
          break;
        case 3: /* USB Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "UHCI";
              break;
            case 0x10:
              pDeviceDesc->pProgIFName = "OHCI";
              break;
            case 0x20:
              pDeviceDesc->pProgIFName = "EHCI";
              break;
            case 0x30:
              pDeviceDesc->pProgIFName = "XHCI";
              break;
            case 0x80:
              pDeviceDesc->pProgIFName = "Unspecified";
              break;
            case 0xFE:
              pDeviceDesc->pProgIFName = "USB Device (Not a Host Controller)";
              break;
            default:
              break;
          }
          break;
        case 7: /* IPMI Controller */
          switch (kProgIF)
          {
            case 0x00:
              pDeviceDesc->pProgIFName = "SMIC";
              break;
            case 0x01:
              pDeviceDesc->pProgIFName = "Keyboard Controller Style";
              break;
            case 0x02:
              pDeviceDesc->pProgIFName = "Block Transfer";
              break;
            default:
              break;
          }
          break;
        default:
          break;
      }
      break;
    default:
      break;
  }

  KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
               MODULE_NAME,
               "        Programming Interface: %s",
               pDeviceDesc->pProgIFName);
}

static void _GetFullClassCodeString(const uint8_t kClassCode,
                                    const uint8_t kSubclass,
                                    const uint8_t kProgIF,
                                    S_PCIDevice*  pDeviceDesc)
{
  pDeviceDesc->pSubClassName = "Unknown";
  pDeviceDesc->pProgIFName   = "Unknown";

  if (kClassCode < PCIE_CLASS_TABLE_SIZE)
  {
    KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "        Class: %s",
                skpPCIEClassCodeStrings[kClassCode]);

    pDeviceDesc->pClassName = skpPCIEClassCodeStrings[kClassCode];
    if (skpPCIESubClassCodeStrings[kClassCode] != NULL)
    {
      if (kSubclass < skpPCIESubClassCodeSizes[kClassCode])
      {
        KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                     MODULE_NAME,
                     "        Subclass: %s",
                     skpPCIESubClassCodeStrings[kClassCode][kSubclass]);

        pDeviceDesc->pSubClassName =
          skpPCIESubClassCodeStrings[kClassCode][kSubclass];
        _GetFullProgIFString(kClassCode, kSubclass, kProgIF, pDeviceDesc);
      }
      else
      {

        KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                     MODULE_NAME,
                     "        Subclass: Unknown");

        pDeviceDesc->pSubClassName = (kSubclass == 0x80U) ? "Other" : "Unknown";
        pDeviceDesc->pProgIFName   = "Unknown";
      }
    }
    else if (kSubclass == 0x80U)
    {
      pDeviceDesc->pSubClassName = "Other";
    }
  }
  else if (kClassCode == PCIE_CLASS_CO_PROCESSOR)
  {
    KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "        Class: Co-Processor");

    pDeviceDesc->pClassName = "Co-Processor";
  }
  else
  {
    KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "        Class: Unknown");

   pDeviceDesc->pClassName = "Unknown";
  }
}

static E_Return _ProbeDevices(const S_PCIConfigNode* kpPCIConfigList)
{
  E_Return               retCode;
  const S_PCIConfigNode* kpNode;
  void*                  mapped;
  size_t                 toMap;
  uint32_t               i;
  uint32_t               j;
  uint32_t               k;
  S_PCIFunction*         pFunction;
  S_PCIDevice*           pDevice;
  uint16_t               vendorID;
  uint16_t               deviceID;
  uint16_t               subsystemID;
  uint16_t               subsystemVendorID;
  uint8_t                classCode;
  uint8_t                subclass;
  uint8_t                progIF;
  uint8_t                headerType;
  uint32_t               registerValue;
  bool                   isMultiFunction;
  uintptr_t              startBusAddr;

  if (kpPCIConfigList != NULL)
  {
    kpNode = kpPCIConfigList;
    while (kpNode != NULL)
    {
      PCIE_ASSERT(kpNode->pciConfig.endBusNumber >= kpNode->pciConfig.startBusNumber,
                  "Invalid MCFG bus range (endBus < startBus)",
                  ERR_INVALID_VALUE);
      KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                    MODULE_NAME,
                    "    PCIe Base Address: 0x%llx\n"
                    "    PCIe Segment Group Number: %u\n"
                    "    PCIe Start Bus Number: %u\n"
                    "    PCIe End Bus Number: %u",
                    kpNode->pciConfig.baseAddress,
                    kpNode->pciConfig.pciSegmentGroupNumber,
                    kpNode->pciConfig.startBusNumber,
                    kpNode->pciConfig.endBusNumber);

      /* Map the bus */
      startBusAddr = (uintptr_t)kpNode->pciConfig.baseAddress +
                               ((uintptr_t)kpNode->pciConfig.startBusNumber << 20);
      toMap = (kpNode->pciConfig.endBusNumber -
               kpNode->pciConfig.startBusNumber + 1U) * PCIE_BUS_SIZE;
      mapped = MemoryKernelMap((void*)startBusAddr,
                               toMap,
                               MEMMGR_MAP_HARDWARE |
                               MEMMGR_MAP_KERNEL   |
                               MEMMGR_MAP_RW,
                               &retCode);
      if (mapped != NULL && retCode == NO_ERROR)
      {
        for (i = kpNode->pciConfig.startBusNumber;
             i <= kpNode->pciConfig.endBusNumber;
             ++i)
        {
          for (j = 0; j < PCIE_MAX_DEVICES_PER_BUS; ++j)
          {
            isMultiFunction = false;
            for (k = 0; k < PCIE_MAX_FUNCTIONS_PER_DEVICE; ++k)
            {
              pFunction = (S_PCIFunction*)GET_FUNCTIONS_SPACE(
                                          kpNode->pciConfig.startBusNumber,
                                          i,
                                          j,
                                          k,
                                          mapped);
              /* Read the vendor ID first to avoid probing absent slots */
              registerValue = _MMIORead32(&pFunction->vendorID);
              vendorID = registerValue & 0xFFFFU;
              deviceID = registerValue >> 16;
              if (vendorID == 0xFFFFU)
              {
                if (k == 0)
                {
                  break;
                }
                continue;
              }

              if (k == 0)
              {
                /* Check if this is a multi-function device */
                registerValue = _MMIORead32(&pFunction->cacheLineSize);
                headerType = (registerValue >> 16) & 0xFFU;
                if ((headerType & 0x80U) != 0)
                {
                  isMultiFunction = true;
                }
              }


              registerValue = _MMIORead32(&pFunction->subsystemVendorID);
              subsystemVendorID = registerValue & 0xFFFFU;
              subsystemID = registerValue >> 16;
              pDevice = KMallocNoFree(sizeof(S_PCIDevice));
              PCIE_ASSERT(pDevice != NULL,
                          "Failed to allocate memory for PCIe device descriptor",
                          ERR_NO_MEMORY);

              memset(pDevice, 0, sizeof(S_PCIDevice));
              KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                            MODULE_NAME,
                            "    PCIe Device: Bus/Dev/Fun: %u/%u/%u",
                            i,
                            j,
                            k);
              KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                            MODULE_NAME,
                            "        \\VEN_%04x&\\DEV_%04x&\\SUBSYS_%04x&\\"
                            "SUBSYS_VEN_%04x",
                            vendorID,
                            deviceID,
                            subsystemID,
                            subsystemVendorID);

              /* Initialize the PCIe device descriptor */
              registerValue = _MMIORead32(&pFunction->revisionID);
              progIF = registerValue >> 8;
              subclass = registerValue >> 16;
              classCode = registerValue >> 24;

              pDevice->pFunction       = pFunction;
              pDevice->bus             = i;
              pDevice->slot            = j;
              pDevice->function        = k;
              pDevice->msiBaseAddr     = 0U;
              pDevice->msiXBaseAddr    = 0U;
              pDevice->isMSIEnabled    = false;
              pDevice->isMSIXEnabled   = false;
              pDevice->pDriver         = NULL;
              pDevice->isMultiFunction = isMultiFunction;
              _GetFullClassCodeString(classCode, subclass, progIF, pDevice);

              pDevice->pNext = spDevices;
              spDevices = pDevice;


              if (isMultiFunction == false)
              {
                break;
              }
            }
          }
        }
      }
      else
      {
        KERNEL_ERROR("Failed to map PCIe bus %u-%u at 0x%llx with error %u",
                      kpNode->pciConfig.startBusNumber,
                      kpNode->pciConfig.endBusNumber,
                      kpNode->pciConfig.baseAddress,
                      retCode);
      }

      kpNode = kpNode->pNext;
    }
    retCode = NO_ERROR;
  }
  else
  {
    retCode = ERR_INVALID_VALUE;
  }

  return retCode;
}

static E_Return _Attach(void)
{
  E_Return     retCode;
  uintptr_t    driverTableCursor;
  S_PCIDriver* pDriver;
  S_PCIDevice* pDevice;
  uint16_t     vendorID;
  uint16_t     deviceID;
  uint8_t      classCode;
  uint8_t      subclass;
  uint8_t      devProgIf;
  uint32_t     registerValue;

  /* Get all devices*/
  retCode = _ProbeDevices(ACPIGetPCIConfigList());

  if (retCode == NO_ERROR)
  {
    /* Attach the drivers */
    pDevice = spDevices;
    while (pDevice != NULL)
    {
      /* Get the head of the registered drivers section */
      driverTableCursor = (uintptr_t)_START_PCI_TABLE_ADDR;
      pDriver = *(S_PCIDriver**)driverTableCursor;

      /* Compare with the list of registered drivers */
      while (driverTableCursor < (uintptr_t)_END_PCI_TABLE_ADDR)
      {
        registerValue = _MMIORead32(&pDevice->pFunction->vendorID);
        vendorID      = registerValue & 0xFFFFU;
        deviceID      = registerValue >> 16;
        registerValue = _MMIORead32(&pDevice->pFunction->revisionID);
        devProgIf     = registerValue >> 8;
        subclass      = registerValue >> 16;
        classCode     = registerValue >> 24;

        if (pDriver->devClass == classCode &&
            (pDriver->devSubClass == subclass ||
              pDriver->devSubClass == 0xFFU) &&
            (pDriver->devProgIf == devProgIf ||
              pDriver->devProgIf == 0xFFU))
        {
          KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                      MODULE_NAME,
                      "Attaching %s to device \\%04x\\%04x",
                      pDriver->pName,
                      vendorID,
                      deviceID);

          pDevice->pDriver = pDriver;
          retCode = pDriver->pDriverAttach(pDevice);
          if (retCode != NO_ERROR)
          {
            pDevice->pDriver = NULL;
            KERNEL_ERROR("%s failed to attach to device \\%04x\\%04x with"
                        " error %u\n",
                          pDriver->pName,
                          vendorID,
                          deviceID,
                          retCode);
          }
          else
          {
            KERNEL_INFO("%s attached to device \\%04x\\%04x\n",
                        pDriver->pName,
                        vendorID,
                        deviceID);
            break;
          }
        }
        driverTableCursor += sizeof(uintptr_t);
        pDriver = *(S_PCIDriver**)driverTableCursor;
      }
      pDevice = pDevice->pNext;
    }

    retCode = NO_ERROR;
  }

  return retCode;
}

size_t PCIGetBARSize(const S_PCIFunction* kpFunction, const uint8_t kBARIndex)
{
  size_t       size;
  uint32_t*    pBarValue;
  uint32_t     valueSave;
  uint32_t     valueSaveSecond;
  uint16_t*    pCommandReg;
  uint16_t     commandReg;
  uint8_t      headerType;
  uint8_t      maxBars;
  uint64_t     rawSize;
  E_PCIBARType type;

  headerType = (uint8_t)((_MMIORead32(&kpFunction->cacheLineSize) >> 16) &
                         PCI_HEADER_TYPE_MASK);
  maxBars    = (headerType == 0x00U) ? PCI_MAX_BARS :
               ((headerType == 0x01U) ? 2U : 0U);

  if (kBARIndex >= maxBars)
  {
    return 0U;
  }

  pCommandReg = (uint16_t*)&kpFunction->command;
  commandReg  = _MMIORead16(pCommandReg);
  _MMIOWrite16(pCommandReg,
               (commandReg &  ~(uint16_t)(PCI_COMMAND_IO_SPACE_ENABLE |
                                          PCI_COMMAND_MEMORY_SPACE_ENABLE)));

  pBarValue = (uint32_t*)&kpFunction->bar0 + kBARIndex;
  valueSave = _MMIORead32(pBarValue);
  type      = PCIGetBARType(valueSave);

  if (type == PCI_BAR_TYPE_IO)
  {
    _MMIOWrite32(pBarValue, 0xFFFFFFFFU);
    rawSize = (uint64_t)(_MMIORead32(pBarValue) & 0xFFFFFFFCU);
    _MMIOWrite32(pBarValue, valueSave);

    if (rawSize != 0ULL)
    {
      rawSize = (~rawSize + 1ULL) & 0xFFFFFFFFULL;
    }
    size = (size_t)rawSize;
  }
  else if (type == PCI_BAR_TYPE_MEM32)
  {
    _MMIOWrite32(pBarValue, 0xFFFFFFFFU);
    rawSize = (uint64_t)(_MMIORead32(pBarValue) & 0xFFFFFFF0U);
    _MMIOWrite32(pBarValue, valueSave);

    if (rawSize != 0ULL)
    {
      rawSize = (~rawSize + 1ULL) & 0xFFFFFFFFULL;
    }
    size = (size_t)rawSize;
  }
  else if (type == PCI_BAR_TYPE_MEM64 && kBARIndex < (maxBars - 1U))
  {
    valueSaveSecond = _MMIORead32(pBarValue + 1U);

    _MMIOWrite32(pBarValue, 0xFFFFFFFFU);
    _MMIOWrite32(pBarValue + 1U, 0xFFFFFFFFU);

    rawSize  = (uint64_t)(_MMIORead32(pBarValue));
    rawSize |= ((uint64_t)(_MMIORead32(pBarValue + 1U))) << 32;

    _MMIOWrite32(pBarValue, valueSave);
    _MMIOWrite32(pBarValue + 1U, valueSaveSecond);

    rawSize &= 0xFFFFFFFFFFFFFFF0ULL;
    if (rawSize != 0ULL)
    {
      rawSize = ~rawSize + 1ULL;
    }
    size = (size_t)rawSize;
  }
  else
  {
    size = 0U;
  }

  _MMIOWrite16(pCommandReg, commandReg);

  return size;
}

uintptr_t PCIGetBARAddress(const S_PCIFunction* kpFunction,
                           const uint8_t        kBARIndex)
{
  uintptr_t    address;
  uint32_t     barValue[2];
  uint32_t*    pBarValue;
  uint8_t      headerType;
  uint8_t      maxBars;
  E_PCIBARType type;

  headerType = (uint8_t)((_MMIORead32(&kpFunction->cacheLineSize) >> 16) &
                         PCI_HEADER_TYPE_MASK);
  maxBars    = (headerType == 0x00U) ? PCI_MAX_BARS :
               ((headerType == 0x01U) ? 2U : 0U);

  if (kBARIndex < maxBars)
  {
    pBarValue = (uint32_t*)&kpFunction->bar0 + kBARIndex;
    type = PCIGetBARType(_MMIORead32(pBarValue));

    if (type == PCI_BAR_TYPE_MEM64 && kBARIndex < (maxBars - 1U))
    {
      barValue[0] = _MMIORead32(pBarValue);
      barValue[1] = _MMIORead32(pBarValue + 1U);
      address = ((uintptr_t)barValue[1] << 32) | (barValue[0] & 0xFFFFFFF0U);
    }
    else if (type == PCI_BAR_TYPE_MEM32)
    {
      address = (uintptr_t)_MMIORead32(pBarValue) & 0xFFFFFFF0U;
    }
    else if (type == PCI_BAR_TYPE_IO)
    {
      address = (uintptr_t)(_MMIORead32(pBarValue) & 0xFFFFFFFCU);
    }
    else
    {
      address = 0;
    }
  }
  else
  {
    address = 0;
  }

  return address;
}

E_PCIBARType PCIGetBARType(const uint32_t kBarValue)
{
  E_PCIBARType type;

  if (kBarValue & 0x1)
  {
    type = PCI_BAR_TYPE_IO;
  }
  else if ((kBarValue & 0x6U) == 0)
  {
    type = PCI_BAR_TYPE_MEM32;
  }
  else if ((kBarValue & 0x6U) == 0x4U)
  {
    type = PCI_BAR_TYPE_MEM64;
  }
  else
  {
    type = PCI_BAR_TYPE_UNKNOWN;
  }

  return type;
}

E_Return PCISetupInterruptMSI(S_PCIDevice*   pDevice,
                              const uint32_t kInterruptLine,
                              const uint32_t kCoreId,
                              const bool     kIsEnabled)
{
  E_Return retCode;
  uint32_t cpuMainLapicId;
  uint32_t msgCtrl;
  uint32_t msgAddr;
  uint32_t msgData;

  if (pDevice->isMSIXEnabled != true)
  {
    /* Check if MSI is supported */
    if (pDevice->msiBaseAddr != 0)
    {
      msgCtrl = _MMIORead32((void*)(pDevice->msiBaseAddr));

      if (kIsEnabled == true)
      {
        if (kInterruptLine < PCIE_MIN_INT_VECTOR ||
            kInterruptLine > PCIE_MAX_INT_VECTOR)
        {
          return ERR_INVALID_VALUE;
        }

        /* Enable MSI */
        cpuMainLapicId = CPUGetLAPICIdByCore(kCoreId);
        if (cpuMainLapicId >= 0xFFU)
        {
          return ERR_INVALID_VALUE;
        }

        pDevice->isMSIEnabled = true;
        msgCtrl &= ~PCIE_MSI_CONTROL_MME_MASK;
        msgCtrl |= PCIE_MSI_CONTROL_ENABLE;
        msgAddr = PCIE_MSI_LAPIC_ADDR_BASE | (cpuMainLapicId << PCIE_MSI_DEST_ID_SHIFT);
        msgData = kInterruptLine;
      }
      else
      {
        pDevice->isMSIEnabled = false;

        /* Disable MSI */
        msgCtrl &= ~PCIE_MSI_CONTROL_ENABLE;
        msgAddr = 0U;
        msgData = 0U;
      }

      _MMIOWrite32((void*)(pDevice->msiBaseAddr + 4U), msgAddr);
      if ((msgCtrl & PCIE_MSI_CONTROL_64BIT) != 0)
      {
        _MMIOWrite32((void*)(pDevice->msiBaseAddr + 8U), 0U);
        _MMIOWrite32((void*)(pDevice->msiBaseAddr + 12U), msgData);
        if ((msgCtrl & PCIE_MSI_CONTROL_PVM) != 0U)
        {
          _MMIOWrite32((void*)(pDevice->msiBaseAddr + 16U), kIsEnabled ? 0U : 1U);
        }
      }
      else
      {
        _MMIOWrite32((void*)(pDevice->msiBaseAddr + 8U), msgData);
        if ((msgCtrl & PCIE_MSI_CONTROL_PVM) != 0U)
        {
          _MMIOWrite32((void*)(pDevice->msiBaseAddr + 12U), kIsEnabled ? 0U : 1U);
        }
      }
      _MMIOWrite16((void*)(pDevice->msiBaseAddr + 2U), (uint16_t)(msgCtrl >> 16));
      KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                    MODULE_NAME,
                    "MSI %s for device at %p",
                    kIsEnabled ? "enabled" : "disabled",
                    pDevice->pFunction);

      retCode = NO_ERROR;
    }
    else
    {
      retCode = ERR_NOT_SUPPORTED;
    }
  }
  else
  {
    retCode = ERR_UNAUTHORIZED_ACTION;
  }

  return retCode;
}

E_Return PCISetupInterruptMSIX(S_PCIDevice*   pDevice,
                               const uint32_t kInterruptLine,
                               const uint8_t  kVector,
                               const uint32_t kCoreId,
                               const bool     kIsEnabled)
{
  E_Return  retCode;
  uint32_t  cpuMainLapicId;
  uint32_t  msgCtrl;
  uint32_t  msgAddr;
  uint32_t  msgData;
  uint32_t  vector;
  uint16_t  tableSize;
  uint32_t  entryCtrl;

  if (pDevice->isMSIEnabled != true)
  {
    if (pDevice->msiXBaseAddr != 0 && pDevice->pMSIXTable != NULL)
    {
      msgCtrl = _MMIORead32((void*)(pDevice->msiXBaseAddr));
      tableSize = (uint16_t)(((msgCtrl >> 16) & PCIE_MSIX_TABLE_SIZE_MASK) + 1U);
      if (kVector >= tableSize)
      {
        return ERR_INVALID_VALUE;
      }

      entryCtrl = _MMIORead32(&pDevice->pMSIXTable[kVector].vectorControl);

      if (kIsEnabled == true)
      {
        if (kInterruptLine < PCIE_MIN_INT_VECTOR ||
            kInterruptLine > PCIE_MAX_INT_VECTOR)
        {
          return ERR_INVALID_VALUE;
        }

        /* Enable MSI-X */
        cpuMainLapicId = CPUGetLAPICIdByCore(kCoreId);

        if (cpuMainLapicId >= 0xFFU)
        {
          return ERR_INVALID_VALUE;
        }

        if ((entryCtrl & PCIE_MSIX_ENTRY_MASKED) != 0U)
        {
          ++pDevice->msixActiveVectors;
        }

        pDevice->isMSIXEnabled = true;
        msgCtrl |= PCIE_MSIX_CONTROL_ENABLE;
        msgCtrl &= ~PCIE_MSIX_CONTROL_MASK;
        msgAddr = PCIE_MSI_LAPIC_ADDR_BASE | (cpuMainLapicId << PCIE_MSI_DEST_ID_SHIFT);
        msgData = kInterruptLine;
        vector  = 0U;
      }
      else
      {
        if (pDevice->isMSIXEnabled == false ||
            (entryCtrl & PCIE_MSIX_ENTRY_MASKED) != 0U)
        {
          return NO_ERROR;
        }

        if (pDevice->msixActiveVectors > 0U)
        {
          --pDevice->msixActiveVectors;
        }

        /* Disable MSI-X */
        msgAddr = 0U;
        msgData = 0U;
        vector  = PCIE_MSIX_ENTRY_MASKED;

        if (pDevice->msixActiveVectors == 0U)
        {
          pDevice->isMSIXEnabled = false;
          msgCtrl &= ~PCIE_MSIX_CONTROL_ENABLE;
        }
      }

      /* Set global Function Mask while updating the table entry */
      _MMIOWrite16((void*)(pDevice->msiXBaseAddr + 2U),
                   (uint16_t)((msgCtrl | PCIE_MSIX_CONTROL_ENABLE |
                               PCIE_MSIX_CONTROL_MASK) >> 16));

      /* Write the MSI-X table entries */
      _MMIOWrite32(&pDevice->pMSIXTable[kVector].msgAddrLow, msgAddr);
      _MMIOWrite32(&pDevice->pMSIXTable[kVector].msgAddrHigh, 0U);
      _MMIOWrite32(&pDevice->pMSIXTable[kVector].msgData, msgData);
      _MMIOWrite32(&pDevice->pMSIXTable[kVector].vectorControl, vector);

      /* Restore final MSI-X control register state */
      _MMIOWrite16((void*)(pDevice->msiXBaseAddr + 2U), (uint16_t)(msgCtrl >> 16));

      KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                    MODULE_NAME,
                    "MSIX %s for device at %p",
                    kIsEnabled ? "enabled" : "disabled",
                    pDevice->pFunction);
      retCode = NO_ERROR;
    }
    else
    {
      retCode = ERR_NOT_SUPPORTED;
    }
  }
  else
  {
    retCode = ERR_UNAUTHORIZED_ACTION;
  }

  return retCode;
}

E_Return PrepareDeviceMSIInterrupt(S_PCIDevice* pDevice)
{
  uint8_t   capOffset;
  uint16_t  commandReg;
  uint8_t   bir;
  uint32_t  tableInfo;
  uintptr_t barPhysAddr;
  size_t    barSize;
  uintptr_t tablePhysAddr;
  uintptr_t alignedPhys;
  uintptr_t pageOffset;
  size_t    toMap;
  void*     pMapped;
  E_Return  retCode;
  uint32_t  msgCtrl;
  uint16_t  tableSize;
  uint16_t  i;

  pDevice->isMSIEnabled      = false;
  pDevice->isMSIXEnabled     = false;
  pDevice->msixActiveVectors = 0U;
  pDevice->pMSIXTable        = NULL;

  /* Update the Command register */
  commandReg  = PCIReadConfig16(pDevice, 0x04U);
  commandReg |= PCI_COMMAND_BUS_MASTER_ENABLE |
                PCI_COMMAND_MEMORY_SPACE_ENABLE |
                PCI_COMMAND_LEGACY_INTERRUPT_DISABLE;
  PCIWriteConfig16(pDevice, 0x04U, commandReg);

  /* Check for MSI and MSI-X support */
  pDevice->msiBaseAddr  = 0U;
  pDevice->msiXBaseAddr = 0U;
  capOffset = PCIFindCapability(pDevice, PCI_CAPABILITY_ID_MSI);
  if (capOffset != 0U)
  {
    pDevice->msiBaseAddr = (uintptr_t)pDevice->pFunction + capOffset;
  }
  capOffset = PCIFindCapability(pDevice, PCI_CAPABILITY_ID_MSIX);
  if (capOffset != 0U)
  {
    pDevice->msiXBaseAddr = (uintptr_t)pDevice->pFunction + capOffset;
  }

  /* Now get the BAR MSI-X Table*/
  if (pDevice->msiXBaseAddr != 0)
  {
    /* Get the BAR that the MSI-X is associated with */
    tableInfo = _MMIORead32((void*)(pDevice->msiXBaseAddr + 4U));
    bir       = tableInfo & 0x7U;
    tableInfo = tableInfo & 0xFFFFFFF8U;

    msgCtrl   = _MMIORead32((void*)(pDevice->msiXBaseAddr));
    tableSize = (uint16_t)(((msgCtrl >> 16) & PCIE_MSIX_TABLE_SIZE_MASK) + 1U);

    barPhysAddr = PCIGetBARAddress(pDevice->pFunction, bir);
    barSize     = PCIGetBARSize(pDevice->pFunction, bir);

    if (barPhysAddr != 0 && barSize != 0 &&
        ((uint64_t)tableInfo +
         ((uint64_t)tableSize * sizeof(S_MSIXTableEntry))) <= (uint64_t)barSize)
    {
      tablePhysAddr = barPhysAddr + tableInfo;
      alignedPhys   = tablePhysAddr & ~PAGE_SIZE_MASK;
      pageOffset    = tablePhysAddr & PAGE_SIZE_MASK;
      toMap         = ((barSize - tableInfo) + pageOffset + PAGE_SIZE_MASK) &
                      ~PAGE_SIZE_MASK;

      /* Map the MSI-X table */
      pMapped = MemoryKernelMap((void*)alignedPhys,
                                toMap,
                                MEMMGR_MAP_HARDWARE |
                                MEMMGR_MAP_KERNEL   |
                                MEMMGR_MAP_RW,
                                &retCode);
      if (retCode == NO_ERROR && pMapped != NULL)
      {
        /* Add the offset of the table */
        pDevice->pMSIXTable = (S_MSIXTableEntry*)
                              ((uintptr_t)pMapped + pageOffset);

        /* Ensure every MSI-X vector starts masked before MSI-X is enabled */
        _MMIOWrite16((void*)(pDevice->msiXBaseAddr + 2U),
                     (uint16_t)((msgCtrl & ~PCIE_MSIX_CONTROL_ENABLE) >> 16));
        for (i = 0U; i < tableSize; ++i)
        {
          _MMIOWrite32(&pDevice->pMSIXTable[i].vectorControl, PCIE_MSIX_ENTRY_MASKED);
          _MMIOWrite32(&pDevice->pMSIXTable[i].msgAddrLow, 0U);
          _MMIOWrite32(&pDevice->pMSIXTable[i].msgAddrHigh, 0U);
          _MMIOWrite32(&pDevice->pMSIXTable[i].msgData, 0U);
        }
      }
      else
      {
        pDevice->msiXBaseAddr = 0U;
      }
    }
    else
    {
      pDevice->msiXBaseAddr = 0U;
    }
  }

  if (pDevice->msiXBaseAddr == 0 && pDevice->msiBaseAddr == 0)
  {
    retCode = ERR_NOT_SUPPORTED;
    KERNEL_DEBUG(PCIE_DRIVER_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Device %04X:%04X:%04X does not support MSI or MSI-X",
                 pDevice->bus,
                 pDevice->slot,
                 pDevice->function);
  }
  else
  {
    retCode = NO_ERROR;
  }

  return retCode;
}

E_Return PrepareDeviceLegacyInterrupt(S_PCIDevice* pDevice)
{
  E_Return retCode;
  uint16_t commandReg;
  uint32_t intReg;
  uint8_t  interruptPin;

  /* Get the interrupt line and clear the INT emulation disable bit */
  intReg           = _MMIORead32(&pDevice->pFunction->interruptLine);
  pDevice->irqLine = (uint8_t)(intReg & 0xFFU);
  interruptPin     = (uint8_t)((intReg >> 8) & 0xFFU);

  if (interruptPin != 0x00U && pDevice->irqLine != 0xFFU)
  {
    commandReg  = PCIReadConfig16(pDevice, 0x04U);
    commandReg |= PCI_COMMAND_BUS_MASTER_ENABLE |
                  PCI_COMMAND_MEMORY_SPACE_ENABLE;
    commandReg &= (uint16_t)~PCI_COMMAND_LEGACY_INTERRUPT_DISABLE;
    PCIWriteConfig16(pDevice, 0x04U, commandReg);

    retCode = NO_ERROR;
  }
  else
  {
    KERNEL_ERROR("Device %04X:%04X:%04X does not have a valid IRQ line",
                  pDevice->bus,
                  pDevice->slot,
                  pDevice->function);
    retCode = ERR_NOT_SUPPORTED;
  }

  return retCode;
}

uint32_t PCIReadConfig32(const S_PCIDevice* kpDevice, const uint16_t kOffset)
{
  void*    pRegister;
  uint32_t value;

  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  pRegister = (void*)((uintptr_t)kpDevice->pFunction + (kOffset & 0xFFCU));

  value = _MMIORead32(pRegister);

  return value;
}

void PCIWriteConfig32(const S_PCIDevice* kpDevice,
                      const uint16_t     kOffset,
                      const uint32_t     kValue)
{
  void* pRegister;

  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  pRegister = (void*)((uintptr_t)kpDevice->pFunction + (kOffset & 0xFFCU));

  _MMIOWrite32(pRegister, kValue);
}

uint16_t PCIReadConfig16(const S_PCIDevice* kpDevice, const uint16_t kOffset)
{
  uint32_t val32;

  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  val32 = PCIReadConfig32(kpDevice, kOffset);

  return (uint16_t)((val32 >> ((kOffset & 2U) * 8U)) & 0xFFFFU);
}

void PCIWriteConfig16(const S_PCIDevice* kpDevice,
                      const uint16_t     kOffset,
                      const uint16_t     kValue)
{

  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  _MMIOWrite16((void*)((uintptr_t)kpDevice->pFunction + (kOffset & 0xFFEU)), kValue);
}

uint8_t PCIReadConfig8(const S_PCIDevice* kpDevice, const uint16_t kOffset)
{
  uint32_t val32;

  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  val32 = PCIReadConfig32(kpDevice, kOffset);

  return (uint8_t)((val32 >> ((kOffset & 3U) * 8U)) & 0xFFU);
}

void PCIWriteConfig8(const S_PCIDevice* kpDevice,
                     const uint16_t     kOffset,
                     const uint8_t      kValue)
{
  PCIE_ASSERT(kOffset < 0x1000U,
              "PCIe configuration offset out of 4KB ECAM range",
              ERR_INVALID_VALUE);

  _MMIOWrite8((void*)((uintptr_t)kpDevice->pFunction + kOffset), kValue);
}

uint8_t PCIFindCapability(const S_PCIDevice* kpDevice, const uint8_t kCapId)
{
  uint16_t status;
  uint8_t  capOffset;
  uint8_t  currentId;
  uint8_t  i;

  /* Verify a capability list exists */
  status = PCIReadConfig16(kpDevice, PCI_REG_STATUS);
  if (status != 0xFFFF && (status & PCI_STATUS_CAP_LIST) != 0)
  {
    /* Read the initial Capabilities Pointer */
    capOffset = PCIReadConfig8(kpDevice, PCI_REG_CAP_PTR) & 0xFCU;

    /* Walk the linked list */
    for (i = 0U; i < PCI_MAX_CAP_VISIT && capOffset >= 0x40U; ++i)
    {
      currentId = PCIReadConfig8(kpDevice, capOffset);

      /* Guard against unimplemented or disconnected bus reads */
      if (currentId == 0xFFU)
      {
        break;
      }

      if (currentId == kCapId)
      {
        return capOffset;
      }

      /* Advance to the next capability pointer located at offset + 1 */
      capOffset = PCIReadConfig8(kpDevice, capOffset + 1U) & 0xFCU;
    }
  }

  return 0;
}

uint16_t PCIFindExtendedCapability(const S_PCIDevice* kpDevice,
                                   const uint16_t     kExtCapId)
{
  uint16_t offset;
  uint32_t header;
  uint16_t i;

  /* 1. Verify the device is a PCI Express device */
  if (PCIFindCapability(kpDevice, PCI_CAPABILITY_ID_PCIE) != 0)
  {
    /* Walk the 4KB extended capability linked list */
    offset = PCI_EXT_CAP_START_OFFSET;

    for (i = 0; i < PCI_EXT_MAX_CAP_VISIT; ++i)
    {
      header = PCIReadConfig32(kpDevice, offset);

      /* An all-zero or all-ones header indicates unimplemented/empty ECAM space */
      if (header == 0x00000000U || header == 0xFFFFFFFFU)
      {
        offset = 0;
        break;
      }
      else if (PCI_EXT_CAP_ID(header) == kExtCapId)
      {
        break;
      }

      offset = PCI_EXT_CAP_NEXT(header);
      if (offset < PCI_EXT_CAP_START_OFFSET)
      {
        offset = 0;
        break;
      }
    }

    if (i == PCI_EXT_MAX_CAP_VISIT)
    {
      offset = 0;
    }
  }
  else
  {
    offset = 0;
  }

  return offset;
}
/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86PCIEDriver);

/************************************ EOF *************************************/