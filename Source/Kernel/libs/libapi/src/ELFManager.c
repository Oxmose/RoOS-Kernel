/*******************************************************************************
 * @file ELFManager.c
 *
 * @see ELFManager.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 18/10/2024
 *
 * @version 1.0
 *
 * @brief ELF file manager.
 *
 * @details ELF file manager. This file provides the interface to manage ELF
 * file, load ELF and populate memory with an ELF file.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <Panic.h>
#include <IOCTL.h>
#include <stdint.h>
#include <Memory.h>
#include <VirtualFS.h>
#include <CtrlBlock.h>
#include <Scheduler.h>
#include <KernelHeap.h>
#include <KernelError.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <ELFManager.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "ELFMGR"

#ifdef ARCH_64_BITS
/** @brief Sets the ELF architecutre to 64 bits */
#define ELF_64_BITS
#else
/** @brief Sets the ELF architecutre to 32 bits */
#define ELF_32_BITS
#endif

#if defined(ARCH_X86_64)
/** @brief Set the ELF machine support to AMD64 */
#define ELF_MACHINE_SUPPORT 0x3EU
#elif defined(ARCH_I386)
/** @brief Set the ELF machine support to x86 */
#define ELF_MACHINE_SUPPORT 0x03U
#else
#error "Invalid ELF architecture machine support"
#endif

/** @brief ELF file class: 32 bits */
#define ELF_CLASS_32 1U
/** @brief ELF file class: 64 bits */
#define ELF_CLASS_64 2U
/** @brief ELF endianess: Little Endian */
#define ELF_ENDIANESS_LITTLE 1U
/** @brief ELF endianess: Big Endian */
#define ELF_ENDIANESS_BIG 2U
/** @brief ELF current version */
#define ELF_VERSION_CURRENT 1U

/** @brief ELF object type: unknown */
#define ELF_TYPE_NONE 0x0000U
/** @brief ELF object type: relocatable file */
#define ELF_TYPE_RELOC 0x0001U
/** @brief ELF object type: executable file */
#define ELF_TYPE_EXEC 0x0002U
/** @brief ELF object type: shared object */
#define ELF_TYPE_DYN 0x0003U
/** @brief ELF object type: code file */
#define ELF_TYPE_CORE 0x0004U
/** @brief ELF object type: low OS */
#define ELF_TYPE_LOOS 0xFE00U
/** @brief ELF object type: high OS */
#define ELF_TYPE_HIOS 0xFEFFU
/** @brief ELF object type: low processor */
#define ELF_TYPE_LOPROC 0xFF00U
/** @brief ELF object type: high processor */
#define ELF_TYPE_HIPROC 0xFFFFU

/** @brief ELF segment type: unused */
#define ELF_SEG_TYPE_NULL 0x00000000U
/** @brief ELF segment type: loadable */
#define ELF_SEG_TYPE_LOAD 0x00000001U
/** @brief ELF segment type: dynamic linking */
#define ELF_SEG_TYPE_DYNAMIC 0x00000002U
/** @brief ELF segment type: interpreter info */
#define ELF_SEG_TYPE_INTERP 0x00000003U
/** @brief ELF segment type: note info */
#define ELF_SEG_TYPE_NOTE 0x00000004U
/** @brief ELF segment type: shared library */
#define ELF_SEG_TYPE_SHLIB 0x00000005U
/** @brief ELF segment type: contains the program header itself */
#define ELF_SEG_TYPE_PHDR 0x00000006U
/** @brief ELF segment type: thread local storage template */
#define ELF_SEG_TYPE_TLS 0x00000007U
/** @brief ELF segment type: low OS */
#define ELF_SEG_TYPE_LOOS 0x60000000U
/** @brief ELF segment type: high OS */
#define ELF_SEG_TYPE_HIOS 0x6FFFFFFFU
/** @brief ELF segment type: low processor */
#define ELF_SEG_TYPE_LOPROC 0x70000000U
/** @brief ELF segment type: high processor */
#define ELF_SEG_TYPE_HIPROC 0x7FFFFFFFU
/** @brief ELF segment type: GNU read-only after relocation */
#define ELF_SEG_TYPE_GNU_RELRO 0x6474E552U

/** @brief ELF segment flag: executable */
#define ELF_SEG_FLAG_X 0x1U
/** @brief ELF segment flag: writeable */
#define ELF_SEG_FLAG_W 0x2U
/** @brief ELF segment flag: readeable */
#define ELF_SEG_FLAG_R 0x4U

/** @brief ELF section type: unused */
#define ELF_SECTION_TYPE_NULL 0x00000000U
/** @brief ELF section type: program data */
#define ELF_SECTION_TYPE_PROGBITS 0x00000001U
/** @brief ELF section type: symbol table */
#define ELF_SECTION_TYPE_SYSTAB 0x00000002U
/** @brief ELF section type: string table */
#define ELF_SECTION_TYPE_STRTAB 0x00000003U
/** @brief ELF section type: relocation entries */
#define ELF_SECTION_TYPE_RELA 0x00000004U
/** @brief ELF section type: symbols hash table */
#define ELF_SECTION_TYPE_HASH 0x00000005U
/** @brief ELF section type: dynamic linking */
#define ELF_SECTION_TYPE_DYNAMIC 0x00000006U
/** @brief ELF section type: note info */
#define ELF_SECTION_TYPE_NOTE 0x00000007U
/** @brief ELF section type: program space with no data */
#define ELF_SECTION_TYPE_NOBITS 0x00000008U
/** @brief ELF section type: relocation entries */
#define ELF_SECTION_TYPE_REL 0x00000009U
/** @brief ELF section type: shared library */
#define ELF_SECTION_TYPE_SHLIB 0x0000000AU
/** @brief ELF section type: dynamic linker symbol table */
#define ELF_SECTION_TYPE_DYNSYM 0x0000000BU
/** @brief ELF section type: constructors array */
#define ELF_SECTION_TYPE_INIT_ARRAY 0x0000000EU
/** @brief ELF section type: destructors array */
#define ELF_SECTION_TYPE_FINI_ARRAY 0x0000000FU
/** @brief ELF section type: pre-contructors array */
#define ELF_SECTION_TYPE_PREINIT_ARRAY 0x00000010U
/** @brief ELF section type: section group */
#define ELF_SECTION_TYPE_GROUP 0x00000011U
/** @brief ELF section type: extended section indicies */
#define ELF_SECTION_TYPE_SYMTAB_SHNDX 0x00000012U
/** @brief ELF section type: number of defined types */
#define ELF_SECTION_TYPE_NUM 0x00000013U
/** @brief ELF section type: low OS */
#define ELF_SECTION_TYPE_LOOS 0x60000000U
/** @brief ELF section type: high OS */
#define ELF_SECTION_TYPE_HIOS 0x6FFFFFFFU
/** @brief ELF section type: low processor */
#define ELF_SECTION_TYPE_LOPROC 0x70000000U
/** @brief ELF section type: high processor */
#define ELF_SECTION_TYPE_HIPROC 0x7FFFFFFFU

/** @brief ELF section flag: writeable */
#define ELF_SECTION_FLAG_WRITE 0x00000001U
/** @brief ELF section flag: occupies memory during execution */
#define ELF_SECTION_FLAG_ALLOC 0x00000002U
/** @brief ELF section flag: executable */
#define ELF_SECTION_FLAG_EXECINSTR 0x00000004U
/** @brief ELF section flag: can be merged */
#define ELF_SECTION_FLAG_MERGE 0x00000010U
/** @brief ELF section flag: contains null terminated strings */
#define ELF_SECTION_FLAG_STRINGS 0x00000020U
/** @brief ELF section flag: shInfo contains SHT index */
#define ELF_SECTION_FLAG_INFO_LINK 0x00000040U
/** @brief ELF section flag: preserve order after combining */
#define ELF_SECTION_FLAG_LINK_ORDER 0x00000080U
/** @brief ELF section flag: OS specific handling */
#define ELF_SECTION_FLAG_OS_NONCONFORMING 0x00000100U
/** @brief ELF section flag: section is member of a group */
#define ELF_SECTION_FLAG_GROUP 0x00000200U
/** @brief ELF section flag: section holds thread local data */
#define ELF_SECTION_FLAG_TLS 0x00000400U
/** @brief ELF section flag: OS specific */
#define ELF_SECTION_FLAG_MASKOS 0x0FF00000U
/** @brief ELF section flag: processor specific */
#define ELF_SECTION_FLAG_MASKPROC 0xF0000000U
/** @brief ELF section flag: special ordering requirements */
#define ELF_SECTION_FLAG_ORDERED 0x40000000U
/** @brief ELF section flag: exclude unless referenced or allocated */
#define ELF_SECTION_FLAG_EXCLUDE 0x80000000U

/** @brief System V ABI identifier */
#define ELF_SYSTEMV_ABI 0U
/** @brief System V ABI version */
#define ELF_ABI_VERSION 0U
/** @brief Maximum supported program header count */
#define ELF_MAX_PHNUM 1024U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief The ELF header format in memory */
typedef struct
{
  /** @brief ELF magic */
  uint8_t eiMag[4];
  /** @brief File class (32 bites or 64 bits) */
  uint8_t eiClass;
  /** @brief The ELF endianess */
  uint8_t eiData;
  /** @brief The ELF version */
  uint8_t eiVersion;
  /** @brief The ELF OS ABI */
  uint8_t eiABI;
  /** @brief The ELF OS ABI Version */
  uint8_t eiABIVersion;
  /** @brief Padding */
  uint8_t eiPad[7];
  /** @brief Identifies the object file type. */
  uint16_t eType;
  /** @brief Identifies the ISA used */
  uint16_t eMachine;
  /** @brief The ELF version */
  uint32_t eVersion;
  /** @brief The entry point virtual address */
  uintptr_t eEntry;
  /** @brief The program header table offset in the file */
  uintptr_t ePhOff;
  /** @brief The section header table offset in the file */
  uintptr_t eShOff;
  /** @brief The ELF flags */
  uint32_t eFlags;
  /** @brief Size of the ELF header in bytes */
  uint16_t eEhSize;
  /** @brief Size of a program header entry in bytes */
  uint16_t ePhEntSize;
  /** @brief Number of entries in the program headers table. */
  uint16_t ePhNum;
  /** @brief Size of a section header entry in bytes */
  uint16_t eShEntSize;
  /** @brief Number of entries in the section headers table. */
  uint16_t eShNum;
  /**
   * @brief The index of the section header that contains the section names
   * in the section header tables.
   */
  uint16_t eShStrNdx;
} __attribute__ ((packed)) S_ELFHeader;

/** @brief The ELF program header format in memory */
typedef struct
{
  /** @brief The segment type */
  uint32_t pType;
#ifdef ELF_64_BITS
  /** @brief The segment flags */
  uint32_t pFlags;
#endif
  /** @brief Offset of the segment in the file */
  uintptr_t pOffset;
  /** @brief Virtual address of the segment in memory */
  uintptr_t pVAddr;
  /** @brief Physical address of the segment in memory */
  uintptr_t pPAddr;
  /** @brief Size of the segment in the file in bytes */
  uintptr_t pFileSz;
  /** @brief Size of the segment in the memory in bytes */
  uintptr_t pMemSz;
#ifdef ELF_32_BITS
  /** @brief The segment flags */
  uint32_t pFlags;
#endif
  /** @brief Alignement in memory */
  uintptr_t pAlign;
} __attribute__ ((packed)) S_ELFProgramHeader;

/** @brief The ELF section header format in memory */
typedef struct
{
  /** @brief The offset of the section name in the string section */
  uint32_t shName;
  /** @brief The section type */
  uint32_t shType;
  /** @brief The section flags */
  uintptr_t shFlags;
  /** @brief Virtual address of the section in memory */
  uintptr_t shAddr;
  /** @brief Offset of the section in the file */
  uintptr_t shOffset;
  /** @brief Size of the section in the file in bytes */
  uintptr_t shSize;
  /** @brief Contains the section index of an associated section */
  uint32_t shLink;
  /** @brief Contains extra information about the section */
  uint32_t shInfo;
  /** @brief Contains the required alignment of the section */
  uintptr_t shAddrAlig;
  /**
   * @brief Contains the size, in bytes, of each entry, for sections that
   * contain fixed-size entries.
   */
  uintptr_t shEntSize;
} __attribute__ ((packed)) S_ELFSectionHeader;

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
#define ELFMGR_ASSERT(COND, MSG, ERROR) {                 \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}


/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Checks a file to validate the ELF format.
 *
 * @details Checks a file to validate the ELF format. This function will load
 * the required parts of the ELF. The function returns an error if the file is
 * not valid.
 *
 * @param[in] kpHeader The ELF header to check.
 *
 * @return The function return NO_ERROR if the file is valid or an error
 * otherwise.
 */
static E_Return _CheckFile(const S_ELFHeader* kpHeader);

/**
 * @brief Loads the thread local storage segment in the process.
 *
 * @details Loads the thread local storage segment in the process. This will
 * create the main TLS for the process. The size and alignement as well as the
 * data are saved to the process structure.
 *
 * @param[in] kFileFd The ELF file descriptor.
 * @param[in] kpHeader The TLS segment program header.
 * @param[out] pProcess The process to update.
 *
 * @return The function return the success or error status.
 */
static E_Return _GetTLSData(const int32_t             kFileFd,
                            const S_ELFProgramHeader* kpHeader,
                            S_KernelProcess*          pProcess);

/**
 * @brief Loads the program header.
 *
 * @details Loads the program header. This function will load the program
 * header and validate the ELF file.
 *
 * @param[in] kFileFd The ELF file descriptor.
 * @param[in] kpHeader The ELF header.
 * @param[out] ppProgHeader The program header.
 *
 * @return The function return the success or error status.
 */
static E_Return _LoadProgramHeader(const int32_t        kFileFd,
                                   const S_ELFHeader*   kpHeader,
                                   S_ELFProgramHeader** ppProgHeader);

/**
 * @brief The function validates the program headers.
 *
 * @details The function validates the program headers. This function will
 * validate the program headers and check their integrity.
 *
 * @param[in] kpHeader The ELF header.
 * @param[in] pProgHeader The program header.
 *
 * @return The function return the success or error status.
 */
static E_Return _ValidateProgramHeaders(const S_ELFHeader*  kpElfHeader,
                                        S_ELFProgramHeader* pProgHeader);

/**
 * @brief Loads a relocatable ELF.
 *
 * @details Loads a relocatable ELF. The function loads the ELF and
 * allocates the required memory regions in the process memory space.
 *
 * @param[in] kFileFd The ELF file descriptor.
 * @param[in] kpHeader The ELF header.
 *
 * @return The function return the success or error status.
 */
static E_Return _LoadELFReloc(const int32_t      kFileFd,
                              const S_ELFHeader* kpHeader);

/**
 * @brief Loads an executable ELF.
 *
 * @details Loads an executable ELF and replaces the process memory space with
 * the ELF data. This function assumes that the process user memory space is
 * empty. The function loads the ELF and allocates the required memory regions
 * in the process memory space.
 *
 * @param[in] kFileFd The ELF file descriptor.
 * @param[in] kpHeader The ELF header.
 * @param[in] pProcess The process in which to load the ELF file.
 *
 * @return The function return the success or error status.
 */
static E_Return _LoadELFExec(const int32_t      kFileFd,
                             const S_ELFHeader* kpHeader,
                             S_KernelProcess*   pProcess);

/**
 * @brief Unmaps a range of user-space pages and releases their physical frames.
 *
 * @param[in] kVirtAddr The page-aligned starting virtual address.
 * @param[in] kSize The page-aligned size in bytes to unmap.
 * @param[in] pProcess The process owning the virtual address space.
 *
 * @return The function returns the success or error status.
 */
static E_Return _UnmapSegmentRange(const uintptr_t  kVirtAddr,
                                   const size_t     kSize,
                                   S_KernelProcess* pProcess);

/**
 * @brief Downgrades mapped PT_GNU_RELRO pages to read-only permissions.
 *
 * @param[in] kpHeader The ELF header.
 * @param[in] kpProgHeader The validated program header table.
 * @param[in] pProcess The process owning the virtual address space.
 *
 * @return The function returns the success or error status.
 */
static E_Return _ApplyRelroSegments(const S_ELFHeader*        kpHeader,
                                    const S_ELFProgramHeader* kpProgHeader,
                                    S_KernelProcess*          pProcess);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief The ELF magic */
static const uint8_t sElfMagic[] = {0x7F, 0x45, 0x4C, 0x46};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static E_Return _CheckFile(const S_ELFHeader* kpHeader)
{
  uint8_t i;
  E_Return error;

  error = NO_ERROR;

  /* Check the magic */
  for (i = 0; i < ARRAY_SIZE(sElfMagic); ++i)
  {
    if (kpHeader->eiMag[i] != sElfMagic[i])
    {
      error = ERR_INVALID_VALUE;
      break;
    }
  }

  if (error == NO_ERROR)
  {
    /* Check the CPU support */
  #ifdef ELF_64_BITS
    if (kpHeader->eiClass != ELF_CLASS_64)
    {
      error = ERR_NOT_SUPPORTED;
    }
  #else
    if (kpHeader->eiClass != ELF_CLASS_32)
    {
      error = ERR_NOT_SUPPORTED;
    }
  #endif
  }

  if (error == NO_ERROR)
  {
  #ifdef ARCH_LITTLE_ENDIAN
    if (kpHeader->eiData != ELF_ENDIANESS_LITTLE)
    {
      error = ERR_NOT_SUPPORTED;
    }
  #else
    if (kpHeader->eiData != ELF_ENDIANESS_BIG)
    {
      error = ERR_NOT_SUPPORTED;
    }
  #endif
  }

  if (error == NO_ERROR)
  {
    /* Check the ABI and machine support */
    if (kpHeader->eiVersion != ELF_VERSION_CURRENT ||
       kpHeader->eiABI != ELF_SYSTEMV_ABI         ||
       kpHeader->eiABIVersion != ELF_ABI_VERSION  ||
       kpHeader->eMachine != ELF_MACHINE_SUPPORT  ||
       kpHeader->eVersion != ELF_VERSION_CURRENT)
    {
      error = ERR_NOT_SUPPORTED;
    }
  }

  if (error == NO_ERROR)
  {
    /* Check the type support */
    if (kpHeader->eType != ELF_TYPE_EXEC && kpHeader->eType != ELF_TYPE_RELOC)
    {
      error = ERR_INVALID_VALUE;
    }
  }

  if (error == NO_ERROR)
  {
    /* Check the integrity */
    if (kpHeader->ePhNum == 0 ||
        kpHeader->ePhNum > ELF_MAX_PHNUM ||
        kpHeader->ePhEntSize != sizeof(S_ELFProgramHeader) ||
        (kpHeader->eShOff != 0 &&
         kpHeader->eShEntSize != sizeof(S_ELFSectionHeader)))
    {
      error = ERR_INVALID_VALUE;
    }
  }

  return error;
}

static E_Return _GetTLSData(const int32_t             kFileFd,
                            const S_ELFProgramHeader* kpHeader,
                            S_KernelProcess*          pProcess)
{
  E_Return             error;
  ssize_t              opResult;
  S_SeekIOCTLArguments seekArgs;

  /* Reject duplicate PT_TLS segments */
  if (pProcess->pMainTlsData != NULL || pProcess->mainTlsSize != 0)
  {
    return ERR_INVALID_VALUE;
  }

  /* Validate TLS segment sizes */
  if (kpHeader->pFileSz > kpHeader->pMemSz)
  {
    return ERR_INVALID_VALUE;
  }

  /* Validate TLS alignment is 0 or a power of two */
  if (kpHeader->pAlign != 0U &&
      (kpHeader->pAlign & (kpHeader->pAlign - 1U)) != 0U)
  {
    return ERR_INVALID_VALUE;
  }

  /* Reject TLS alignments exceeding page size */
  if (kpHeader->pAlign > KERNEL_PAGE_SIZE)
  {
    return ERR_NOT_SUPPORTED;
  }

  pProcess->mainTlsMappingFlags = MEMMGR_MAP_USER;
  if ((kpHeader->pFlags & ELF_SEG_FLAG_R) == ELF_SEG_FLAG_R)
  {
    if ((kpHeader->pFlags & ELF_SEG_FLAG_W) == ELF_SEG_FLAG_W)
    {
      pProcess->mainTlsMappingFlags |= MEMMGR_MAP_RW;
    }
    else
    {
      pProcess->mainTlsMappingFlags |= MEMMGR_MAP_RO;
    }
  }
  else
  {
    pProcess->mainTlsMappingFlags |= MEMMGR_MAP_RO;
  }
  if ((kpHeader->pFlags & ELF_SEG_FLAG_X) == ELF_SEG_FLAG_X)
  {
    pProcess->mainTlsMappingFlags |= MEMMGR_MAP_EXEC;
  }

  pProcess->mainTlsSize         = kpHeader->pMemSz;
  pProcess->mainTlsInitDataSize = kpHeader->pFileSz;
  pProcess->mainTlsAlign        = kpHeader->pAlign;

  /* Allocate the master TLS data and copy from ELF */
  if (kpHeader->pMemSz > 0)
  {
    pProcess->pMainTlsData = KMallocUser(kpHeader->pMemSz, pProcess->pHeap);
    if (pProcess->pMainTlsData != NULL)
    {
      error = NO_ERROR;

      if (kpHeader->pFileSz > 0)
      {
        /* Set file position */
        seekArgs.direction = SEEK_SET;
        seekArgs.offset    = kpHeader->pOffset;
        opResult = VFSIOCTL(kFileFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
        if (opResult == (ssize_t)kpHeader->pOffset)
        {
          /* Copy the initial data from the ELF file */
          opResult = VFSRead(kFileFd, pProcess->pMainTlsData, kpHeader->pFileSz);
          if (opResult != (ssize_t)kpHeader->pFileSz)
          {
            error = ERR_INVALID_VALUE;
          }
        }
        else
        {
          error = ERR_INVALID_VALUE;
        }
      }

      if (error == NO_ERROR)
      {
        /* Zero-initialize trailing .tbss bytes */
        if (kpHeader->pMemSz > kpHeader->pFileSz)
        {
          memset((uint8_t*)pProcess->pMainTlsData + kpHeader->pFileSz,
                 0,
                 kpHeader->pMemSz - kpHeader->pFileSz);
        }
      }
      else
      {
        KFreeUser(pProcess->pMainTlsData, pProcess->pHeap);
        pProcess->pMainTlsData        = NULL;
        pProcess->mainTlsSize         = 0;
        pProcess->mainTlsInitDataSize = 0;
        pProcess->mainTlsAlign        = 0;
      }
    }
    else
    {
      error = ERR_NO_MEMORY;
    }
  }
  else
  {
    pProcess->pMainTlsData = NULL;
    error = NO_ERROR;
  }

  return error;
}

static E_Return _LoadELFReloc(const int32_t      kFileFd,
                              const S_ELFHeader* kpHeader)
{
  /* TODO: Implement relocation */
  (void)kFileFd;
  (void)kpHeader;
  return ERR_NOT_SUPPORTED;
}

static E_Return _ValidateProgramHeaders(const S_ELFHeader*  kpHeader,
                                        S_ELFProgramHeader* pProgHeader)
{
  uint32_t  i;
  uint32_t  j;
  uintptr_t userStartVirtAddr;
  uintptr_t userEndVirtAddr;
  E_Return  error;
  uintptr_t segStartI;
  uintptr_t segEndI;
  uintptr_t segStartJ;
  uintptr_t segEndJ;
  bool      entryValid;

  /* Get the user memory bounds */
  userStartVirtAddr = MemoryGetUserStartAddr();
  userEndVirtAddr   = MemoryGetUserEndAddr();

  /* Validate all segments */
  error = NO_ERROR;
  entryValid = false;
  for (i = 0; i < kpHeader->ePhNum; ++i)
  {
    /* Only check the loadable segments */
    if (pProgHeader[i].pType != ELF_SEG_TYPE_LOAD &&
        pProgHeader[i].pType != ELF_SEG_TYPE_GNU_RELRO)
    {
      continue;
    }

    /* Check size validity */
    if (pProgHeader[i].pFileSz > pProgHeader[i].pMemSz)
    {
      error = ERR_INVALID_VALUE;
      break;
    }

    /* Check that everything can be mapped */
    if (pProgHeader[i].pVAddr < userStartVirtAddr ||
        pProgHeader[i].pVAddr >= userEndVirtAddr  ||
        pProgHeader[i].pMemSz > userEndVirtAddr - pProgHeader[i].pVAddr)
    {
      error = ERR_EXCEEDED_LIMIT;
      break;
    }

    /* Only PT_LOAD segments require page-alignment and overlap checks */
    if (pProgHeader[i].pType != ELF_SEG_TYPE_LOAD)
    {
      continue;
    }

    /* Check alignement */
    if (pProgHeader[i].pAlign > KERNEL_PAGE_SIZE)
    {
      /*
       * At the moment we do not support allocating memory with different
       * alignements
       */
      error = ERR_NOT_SUPPORTED;
      break;
    }

    /* Check for overlapping PT_LOAD segments (at page granularity) */
    if (pProgHeader[i].pMemSz > 0)
    {
      segStartI = ALIGN_DOWN(pProgHeader[i].pVAddr, KERNEL_PAGE_SIZE);
      segEndI   = ALIGN_UP(pProgHeader[i].pVAddr + pProgHeader[i].pMemSz,
                           KERNEL_PAGE_SIZE);

      for (j = 0; j < i; ++j)
      {
        if (pProgHeader[j].pType != ELF_SEG_TYPE_LOAD ||
            pProgHeader[j].pMemSz == 0)
        {
          continue;
        }

        segStartJ = ALIGN_DOWN(pProgHeader[j].pVAddr, KERNEL_PAGE_SIZE);
        segEndJ   = ALIGN_UP(pProgHeader[j].pVAddr + pProgHeader[j].pMemSz,
                             KERNEL_PAGE_SIZE);

        if (segStartI < segEndJ && segStartJ < segEndI)
        {
          error = ERR_INVALID_VALUE;
          break;
        }
      }

      if (error != NO_ERROR)
      {
        break;
      }

      /* Check if entry point falls within this executable PT_LOAD segment */
      if ((pProgHeader[i].pFlags & ELF_SEG_FLAG_X) == ELF_SEG_FLAG_X &&
          kpHeader->eEntry >= pProgHeader[i].pVAddr &&
          kpHeader->eEntry < pProgHeader[i].pVAddr + pProgHeader[i].pMemSz)
      {
        entryValid = true;
      }
    }
  }

  if (error == NO_ERROR && entryValid == false)
  {
    error = ERR_INVALID_VALUE;
  }

  return error;
}

static E_Return _LoadProgramHeader(const int32_t        kFileFd,
                                   const S_ELFHeader*   kpHeader,
                                   S_ELFProgramHeader** ppProgHeader)
{
  S_SeekIOCTLArguments seekArgs;
  E_Return             error;
  ssize_t              opResult;
  ssize_t              readSize;

  /* Set file position */
  seekArgs.direction = SEEK_SET;
  seekArgs.offset    = kpHeader->ePhOff;
  opResult = VFSIOCTL(kFileFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
  if (opResult == (ssize_t)kpHeader->ePhOff)
  {
    /* Load all segments headers */
    *ppProgHeader = KMalloc(sizeof(S_ELFProgramHeader) * kpHeader->ePhNum);
    if (*ppProgHeader != NULL)
    {
      readSize = VFSRead(kFileFd,
                         *ppProgHeader,
                         sizeof(S_ELFProgramHeader) * kpHeader->ePhNum);
      if (readSize != (ssize_t)sizeof(S_ELFProgramHeader) * kpHeader->ePhNum)
      {
        KFree(*ppProgHeader);
        *ppProgHeader = NULL;
        error = ERR_INVALID_VALUE;
      }
      else
      {
        error = NO_ERROR;
      }
    }
    else
    {
      error = ERR_NO_MEMORY;
    }
  }
  else
  {
    error = ERR_INVALID_VALUE;
  }

  return error;
}

static E_Return _LoadELFExec(const int32_t      kFileFd,
                             const S_ELFHeader* kpHeader,
                             S_KernelProcess*   pProcess)
{
  uint32_t             i;
  S_ELFProgramHeader*  pProgHeader;
  S_SeekIOCTLArguments seekArgs;
  E_Return             error;
  ssize_t              opResult;
  ssize_t              readSize;
  uint32_t             mappingFlags;
  uintptr_t            segVirtBase;
  size_t               pageOffset;
  size_t               copyOffset;
  size_t               pageSpace;
  size_t               toMap;
  size_t               toCopy;
  size_t               copied;
  size_t               mapped;
  uintptr_t            newFrame;
  uint8_t*             tmpAddr;
  uint8_t*             pDataBuffer;
  E_Return             unmapErr;

  pProgHeader = NULL;
  pDataBuffer = NULL;

  pProcess->pMainTlsData = NULL;
  pProcess->mainTlsSize = 0;
  pProcess->mainTlsInitDataSize = 0;
  pProcess->mainTlsAlign = 0;

  error = _LoadProgramHeader(kFileFd, kpHeader, &pProgHeader);
  if (error == NO_ERROR)
  {
    error = _ValidateProgramHeaders(kpHeader, pProgHeader);
    if (error == NO_ERROR)
    {
      /* Allocate the buffer memory */
      pDataBuffer = KMalloc(KERNEL_PAGE_SIZE);
      if (pDataBuffer != NULL)
      {
        /* Load all segments */
        for (i = 0; i < kpHeader->ePhNum; ++i)
        {
          if (pProgHeader[i].pType == ELF_SEG_TYPE_TLS)
          {
            error = _GetTLSData(kFileFd, &pProgHeader[i], pProcess);
            if (error != NO_ERROR)
            {
              break;
            }
          }

          /* Only check the loadable segments */
          if (pProgHeader[i].pType != ELF_SEG_TYPE_LOAD)
          {
            continue;
          }

          if (pProgHeader[i].pMemSz == 0)
          {
            continue;
          }

          /* Get the mapping flags */
          mappingFlags = MEMMGR_MAP_USER;
          if ((pProgHeader[i].pFlags & ELF_SEG_FLAG_R) == ELF_SEG_FLAG_R)
          {
            if ((pProgHeader[i].pFlags & ELF_SEG_FLAG_W) == ELF_SEG_FLAG_W)
            {
              mappingFlags |= MEMMGR_MAP_RW;
            }
            else
            {
              mappingFlags |= MEMMGR_MAP_RO;
            }
          }
          else
          {
            mappingFlags |= MEMMGR_MAP_RO;
          }

          if ((pProgHeader[i].pFlags & ELF_SEG_FLAG_X) == ELF_SEG_FLAG_X)
          {
            mappingFlags |= MEMMGR_MAP_EXEC;
          }

          /* Page-align base virtual address and total mapped size */
          segVirtBase = ALIGN_DOWN(pProgHeader[i].pVAddr, KERNEL_PAGE_SIZE);
          pageOffset  = pProgHeader[i].pVAddr - segVirtBase;
          toMap       = ALIGN_UP(pProgHeader[i].pMemSz + pageOffset,
                                 KERNEL_PAGE_SIZE);

          /* Set file position */
          seekArgs.direction = SEEK_SET;
          seekArgs.offset    = pProgHeader[i].pOffset;
          opResult = VFSIOCTL(kFileFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
          if (opResult != (ssize_t)pProgHeader[i].pOffset)
          {
            error = ERR_INVALID_VALUE;
            break;
          }

          /*
            * Map the temporary memory and copy, at the same time, map to the
            * user land.
            */
          copied = 0;
          for (mapped = 0; mapped < toMap; mapped += KERNEL_PAGE_SIZE)
          {
            copyOffset = (mapped == 0) ? pageOffset : 0;
            pageSpace  = KERNEL_PAGE_SIZE - copyOffset;

            /* Read the data */
            toCopy = MIN(pageSpace, pProgHeader[i].pFileSz - copied);
            if (toCopy > 0)
            {
              readSize = VFSRead(kFileFd, pDataBuffer, toCopy);
              if (readSize != (ssize_t)toCopy)
              {
                error = ERR_INVALID_VALUE;
                break;
              }
            }

            newFrame = MemoryAllocFrames(1);
            if (newFrame == (uintptr_t)NULL)
            {
              error = ERR_NO_MEMORY;
              break;
            }

            /* Map the temporary frame */
            tmpAddr = MemoryKernelMap((void*)newFrame,
                                      KERNEL_PAGE_SIZE,
                                      MEMMGR_MAP_KERNEL | MEMMGR_MAP_RW,
                                      &error);
            if (error != NO_ERROR)
            {
              MemoryReleaseFrame(newFrame, 1);
              break;
            }

            /* Zeroize leading intra-page offset if present */
            if (copyOffset > 0)
            {
              memset(tmpAddr, 0, copyOffset);
            }

            /* Copy the data */
            if (toCopy > 0)
            {
              memcpy(tmpAddr + copyOffset, pDataBuffer, toCopy);
              copied += toCopy;
            }

            /* Zeroize the rest */
            if (copyOffset + toCopy < KERNEL_PAGE_SIZE)
            {
              memset(tmpAddr + copyOffset + toCopy,
                     0,
                     KERNEL_PAGE_SIZE - (copyOffset + toCopy));
            }

            /* Unmap the temporary frame */
            error = MemoryKernelUnmap(tmpAddr, KERNEL_PAGE_SIZE);
            ELFMGR_ASSERT(error == NO_ERROR,
                          "Failed to unmap allocated memory",
                          error);

            /* Map the frame to the user space */
            error = MemoryUserMapDirect((void*)newFrame,
                                        (void*)(segVirtBase + mapped),
                                        KERNEL_PAGE_SIZE,
                                        mappingFlags,
                                        true,
                                        pProcess);
            if (error != NO_ERROR)
            {
              MemoryReleaseFrame(newFrame, 1);
              break;
            }
          }

          /* On error release memory */
          if (error != NO_ERROR)
          {
            unmapErr = _UnmapSegmentRange(segVirtBase, mapped, pProcess);
            ELFMGR_ASSERT(unmapErr == NO_ERROR,
                          "Failed to unmap mapped memory",
                          unmapErr);
            break;
          }
        }

        /* Downgrade PT_GNU_RELRO pages to read-only after loading */
        if (error == NO_ERROR)
        {
          error = _ApplyRelroSegments(kpHeader, pProgHeader, pProcess);
        }

        /* On error release all previously loaded segments */
        if (error != NO_ERROR)
        {
          while (i > 0)
          {
            --i;
            /* Only check the loadable segments */
            if (pProgHeader[i].pType == ELF_SEG_TYPE_LOAD &&
                pProgHeader[i].pMemSz > 0)
            {
              segVirtBase = ALIGN_DOWN(pProgHeader[i].pVAddr, KERNEL_PAGE_SIZE);
              pageOffset  = pProgHeader[i].pVAddr - segVirtBase;
              mapped      = ALIGN_UP(pProgHeader[i].pMemSz + pageOffset,
                                     KERNEL_PAGE_SIZE);

              unmapErr = _UnmapSegmentRange(segVirtBase, mapped, pProcess);
              ELFMGR_ASSERT(unmapErr == NO_ERROR,
                            "Failed to unmap mapped memory",
                            unmapErr);
            }
          }

          if (pProcess->pMainTlsData != NULL)
          {
            /* Free thread local storage data */
            KFreeUser(pProcess->pMainTlsData, pProcess->pHeap);
            pProcess->mainTlsAlign        = 0;
            pProcess->mainTlsInitDataSize = 0;
            pProcess->mainTlsSize         = 0;
            pProcess->pMainTlsData        = NULL;
          }
        }
      }
      else
      {
        error = ERR_NO_MEMORY;
      }
    }
  }

  if (pProgHeader != NULL)
  {
    KFree(pProgHeader);
  }
  if (pDataBuffer != NULL)
  {
    KFree(pDataBuffer);
  }

  return error;
}

static E_Return _UnmapSegmentRange(const uintptr_t  kVirtAddr,
                                   const size_t     kSize,
                                   S_KernelProcess* pProcess)
{
  size_t    toUnmap;
  uintptr_t physFrame;

  if (kSize == 0)
  {
    return NO_ERROR;
  }

  for (toUnmap = 0; toUnmap < kSize; toUnmap += KERNEL_PAGE_SIZE)
  {
    physFrame = MemoryMgrGetPhysAddr(kVirtAddr + toUnmap, pProcess, NULL);
    if (physFrame != MEMMGR_PHYS_ADDR_ERROR)
    {
      MemoryReleaseFrame(physFrame, 1);
    }
  }

  return MemoryUserUnmap((void*)kVirtAddr, kSize, true, pProcess);
}

static E_Return _ApplyRelroSegments(const S_ELFHeader*        kpHeader,
                                    const S_ELFProgramHeader* kpProgHeader,
                                    S_KernelProcess*          pProcess)
{
  uint32_t  i;
  uintptr_t relroStart;
  uintptr_t relroEnd;
  uintptr_t pageAddr;
  uintptr_t physFrame;
  uint32_t  currFlags;
  E_Return  error;

  error = NO_ERROR;

  for (i = 0; i < kpHeader->ePhNum; ++i)
  {
    if (kpProgHeader[i].pType != ELF_SEG_TYPE_GNU_RELRO ||
        kpProgHeader[i].pMemSz == 0)
    {
      continue;
    }

    /* Only downgrade full pages completely covered by PT_GNU_RELRO */
    relroStart = ALIGN_UP(kpProgHeader[i].pVAddr, KERNEL_PAGE_SIZE);
    relroEnd   = ALIGN_DOWN(kpProgHeader[i].pVAddr + kpProgHeader[i].pMemSz,
                            KERNEL_PAGE_SIZE);

    for (pageAddr = relroStart; pageAddr < relroEnd; pageAddr += KERNEL_PAGE_SIZE)
    {
      physFrame = MemoryMgrGetPhysAddr(pageAddr, pProcess, &currFlags);
      if (physFrame == MEMMGR_PHYS_ADDR_ERROR)
      {
        error = ERR_INVALID_VALUE;
        break;
      }

      /* Skip if already mapped read-only */
      if ((currFlags & MEMMGR_MAP_RW) == 0)
      {
        continue;
      }

      error = MemoryUserUnmap((void*)pageAddr,
                              KERNEL_PAGE_SIZE,
                              false,
                              pProcess);
      if (error != NO_ERROR)
      {
        break;
      }

      error = MemoryUserMapDirect((void*)physFrame,
                                  (void*)pageAddr,
                                  KERNEL_PAGE_SIZE,
                                  MEMMGR_MAP_USER | MEMMGR_MAP_RO |
                                  (currFlags & MEMMGR_MAP_EXEC),
                                  false,
                                  pProcess);
      if (error != NO_ERROR)
      {
        MemoryReleaseFrame(physFrame, 1);
        break;
      }
    }

    if (error != NO_ERROR)
    {
      break;
    }
  }

  return error;
}

E_Return ELFManagerLoadElf(const char*      kpELFPath,
                           uintptr_t*       pEntryPoint,
                           S_KernelProcess* pProcess)
{
  int32_t     fileFd;
  E_Return    error;
  S_ELFHeader header;
  ssize_t     readBytes;

  if (kpELFPath == NULL || pEntryPoint == NULL || pProcess == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  /* Open the file */
  fileFd = VFSOpen(kpELFPath, O_RDONLY, 0);
  if (fileFd >= 0)
  {
    /* Get the header */
    readBytes = VFSRead(fileFd, &header, sizeof(S_ELFHeader));
    if (readBytes == sizeof(S_ELFHeader))
    {
      /* Check the ELF */
      error = _CheckFile(&header);
      if (error == NO_ERROR)
      {
        /* Verify entry point lies within user address space */
        if (header.eEntry < MemoryGetUserStartAddr() ||
            header.eEntry >= MemoryGetUserEndAddr())
        {
          error = ERR_EXCEEDED_LIMIT;
        }
        else if (header.eType == ELF_TYPE_RELOC)
        {
          error = _LoadELFReloc(fileFd, &header);
        }
        else if (header.eType == ELF_TYPE_EXEC)
        {
          error = _LoadELFExec(fileFd, &header, pProcess);
        }
        else
        {
          error = ERR_NOT_SUPPORTED;
        }

        if (error == NO_ERROR)
        {
          /* Set the entry point */
          *pEntryPoint = header.eEntry;
        }
      }
    }
    else
    {
      error = ERR_INVALID_VALUE;
    }

    /* Close the file */
    fileFd = VFSClose(fileFd);
    ELFMGR_ASSERT(fileFd == 0, "Failed to close ELF file", fileFd);
  }
  else
  {
    error = ERR_INVALID_VALUE;
  }

  return error;
}

/************************************ EOF *************************************/