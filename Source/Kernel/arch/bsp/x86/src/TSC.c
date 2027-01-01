/*******************************************************************************
 * @file tsc.c
 *
 * @see tsc.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 04/06/2024
 *
 * @version 1.0
 *
 * @brief TSC (Timestamp Counter) driver.
 *
 * @details TSC (Timestamp Counter) driver. Used as the tick timer
 * source in the kernel. This driver provides basic access to the TSC.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <Panic.h>
#include <CPUID.h>
#include <string.h>
#include <stdint.h>
#include <Memory.h>
#include <Critical.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <TimerManager.h>
#include <KernelOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <TSC.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Defines the calibration time in nanoseconds for the TSC. */
#define TSC_CALIBRATION_DELAY 100000000ULL
/** @brief Maximum iterations to wait for auxiliary timer progress. */
#define TSC_CALIBRATION_MAX_SPINS 100000000ULL
/** @brief Number of bracketed reads per calibration endpoint. */
#define TSC_BRACKET_SAMPLES 10U
/** @brief Nanoseconds per second. */
#define NSEC_PER_SEC 1000000000ULL

/** @brief CPUID Leaf 0x01 ECX Hypervisor Present bit. */
#define CPUID_FEAT_ECX_HYPERVISOR (1U << 31)
/** @brief Hypervisor CPUID base leaf. */
#define CPUID_HYPERVISOR_BASE 0x40000000U
/** @brief Maximum Hypervisor CPUID base leaf to scan. */
#define CPUID_HYPERVISOR_MAX  0x40001000U
/** @brief Generic Hypervisor TSC/Bus timing leaf (KVM/VMware/QEMU). */
#define CPUID_HYPERVISOR_TIMING 0x40000010U
/** @brief KVM paravirtual clocksource v2 feature bit (CPUID 0x40000001 EAX). */
#define KVM_FEATURE_CLOCKSOURCE2 (1U << 3)
/** @brief KVM paravirtual clocksource legacy feature bit. */
#define KVM_FEATURE_CLOCKSOURCE  (1U << 0)
/** @brief KVM system time MSR (clocksource2). */
#define MSR_KVM_SYSTEM_TIME_NEW  0x4B564D01U
/** @brief KVM system time MSR (legacy clocksource). */
#define MSR_KVM_SYSTEM_TIME      0x00000012U

/** @brief AMD COFVID Status MSR (P0 Core Frequency multiplier/divisor). */
#define MSR_AMD_COFVID_STATUS 0xC0010071U

/** @brief AMD Vendor ID string in CPUID leaf 0. */
#define CPUID_AMD_VENDOR_EBX 0x68747541U
/** @brief AMD Vendor ID string in CPUID leaf 0. */
#define CPUID_AMD_VENDOR_ECX 0x444D4163U
/** @brief AMD Vendor ID string in CPUID leaf 0. */
#define CPUID_AMD_VENDOR_EDX 0x69746E65U

/** @brief KVM Vendor ID string in CPUID leaf 0. */
#define CPUID_KVM_VENDOR_EBX 0x4B4D564BU
/** @brief KVM Vendor ID string in CPUID leaf 0. */
#define CPUID_KVM_VENDOR_ECX 0x564B4D56U
/** @brief KVM Vendor ID string in CPUID leaf 0. */
#define CPUID_KVM_VENDOR_EDX 0x0000004DU

/** @brief CPUID leaf 0x15: TSC / Core Crystal Clock */
#define CPUID_LEAF_TSC_CORE_CRYSTAL 0x15U
/** @brief CPUID leaf 0x16: Processor Base Frequency (in MHz) */
#define CPUID_LEAF_PROC_BASE_FREQ 0x16U

/** @brief Current module name */
#define MODULE_NAME "X86 TSC"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief x86 TSC driver controller. */
typedef struct
{
  /** @brief Counter frequency. */
  uint64_t frequency;
} S_TSCController;

/** @brief Bracketed TSC + auxiliary timer sample pair. */
typedef struct
{
  /** @brief Midpoint TSC tick between pre- and post-aux reads. */
  uint64_t tscTick;
  /** @brief Auxiliary timer reading in nanoseconds. */
  uint64_t auxTimeNs;
  /** @brief Bracket width in TSC ticks (measures I/O + VMEXIT latency). */
  uint64_t bracketWidth;
} S_TSCBracketSample;

/** @brief KVM paravirtual vCPU time info structure. */
typedef struct
{
  /** @brief Version of the structure. */
  uint32_t version;
  /** @brief Flags indicating the state of the vCPU time info. */
  uint32_t pad0;
  /** @brief TSC timestamp of the last update. */
  uint64_t tscTimestamp;
  /** @brief System time in nanoseconds. */
  uint64_t systemTime;
  /** @brief Multiplier to convert TSC ticks to system time. */
  uint32_t tscToSystemMul;
  /** @brief Shift value for TSC to system time conversion. */
  int8_t   tscShift;
  /** @brief Padding for alignment. */
  uint8_t  flags;
  /** @brief Padding for alignment. */
  uint8_t  pad[2];
}  __attribute__((packed)) S_KVMVCPUTimeInfo;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the TSC to ensure correctness of execution.
 *
 * @details Assert macro used by the TSC to ensure correctness of execution.
 * Due to the critical nature of the TSC, any error generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define TSC_ASSERT(COND, MSG, ERROR) {                    \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);         \
  }                                                       \
}

/** @brief Cast a pointer to a TSC driver controller */
#define GET_CONTROLLER(PTR) ((S_TSCController*)PTR)

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Reads the TSC value in a serialized manner.
 *
 * @details Reads the TSC value in a serialized manner. This function will
 * read the TSC value and ensure that all previous instructions have been
 * executed before reading the TSC value.
 *
 * @return The TSC value is returned.
 */
static inline uint64_t _ReadTSCSerialized(void);

/**
 * @brief Reads the MSR value.
 *
 * @details Reads the MSR value. This function will read the MSR value and
 * return it.
 *
 * @param[in] kMSR The MSR to read.
 *
 * @return The MSR value is returned.
 */
static inline uint64_t _ReadMSR(const uint32_t kMSR);

/**
 * @brief Writes a value to an MSR.
 *
 * @details Writes a value to an MSR. This function will write the specified
 * value to the specified MSR.
 *
 * @param[in] kMSR The MSR to write to.
 * @param[in] kValue The value to write.
 */
static inline void _WriteMSR(const uint32_t kMSR, const uint64_t kValue);

/**
 * @brief Detects the frequency of the TSC using the KVM clock.
 *
 * @details Detects the frequency of the TSC using the KVM clock. This function
 * will detect the frequency of the TSC by reading the KVM clock.
 *
 * @param[in] khvBase The base value of the hypervisor.
 * @param[in] kMaxHvLeaf The maximum hypervisor leaf.
 *
 * @return The detected frequency is returned.
 */
static uint64_t _DetectFrequencyKVMClock(const uint32_t khvBase,
                                         const uint32_t kMaxHvLeaf);

/** @brief Detects the frequency of the TSC using the hypervisor.
 *
 * @details Detects the frequency of the TSC using the hypervisor. This function
 * will detect the frequency of the TSC by reading the hypervisor's TSC
 * frequency.
 *
 * @param[in] kECXLeaf1 The value of the ECX register from CPUID leaf 1.
 *
 * @return The detected frequency is returned.
 */
static uint64_t _DetectFrequencyHypervisor(const uint32_t kECXLeaf1);

/** @brief Detects the frequency of the TSC using the CPUID instruction.
 *
 * @details Detects the frequency of the TSC using the CPUID instruction. This
 * function will detect the frequency of the TSC by reading the CPUID leaf 0x15
 * and calculating the frequency based on the values returned.
 *
 * @param[in] kMaxLeaf The maximum CPUID leaf supported by the CPU.
 *
 * @return The detected frequency is returned.
 */
static uint64_t _DetectFrequencyIntelCPUID(const uint32_t kMaxLeaf);

/**
 * @brief Detects the frequency of the TSC using the AMD MSR.
 *
 * @details Detects the frequency of the TSC using the AMD MSR. This function
 * will detect the frequency of the TSC by reading the AMD MSR and calculating
 * the frequency based on the values returned.
 *
 * @param[in] kMaxLeaf The maximum CPUID leaf supported by the CPU.
 * @param[in] kEbxLeaf0 The value of the EBX register from CPUID leaf 0.
 * @param[in] kEcxLeaf0 The value of the ECX register from CPUID leaf 0.
 * @param[in] kEdxLeaf0 The value of the EDX register from CPUID leaf 0.
 * @param[in] kEcxLeaf1 The value of the ECX register from CPUID leaf 1.
 *
 * @return The detected frequency is returned.
 */
static uint64_t _DetectFrequencyAMDMSR(const uint32_t kMaxLeaf,
                                       const uint32_t kEbxLeaf0,
                                       const uint32_t kEcxLeaf0,
                                       const uint32_t kEdxLeaf0,
                                       const uint32_t kEcxLeaf1);

/**
 * @brief Detects the frequency of the TSC using the auxiliary timer.
 *
 * @details Detects the frequency of the TSC using the auxiliary timer. This
 * function will detect the frequency of the TSC by measuring the time elapsed
 * using the auxiliary timer and calculating the frequency based on the values
 * returned.
 *
 * @return The detected frequency is returned.
 */
static void _TakeBestBracketSample(S_TSCBracketSample* pBest);

/**
 * @brief Calibrates the TSC frequency using the auxiliary timer.
 *
 * @details Calibrates the TSC frequency using the auxiliary timer. This
 * function will calibrate the TSC frequency by measuring the time elapsed
 * using the auxiliary timer and calculating the frequency based on the values
 * returned.
 *
 * @return The calibrated frequency is returned.
 */
static uint64_t _CalibrateFrequencyFallback(void);

/**
 * @brief Attaches the TSC driver to the system.
 *
 * @details Attaches the TSC driver to the system. This function will
 * initialize the TSC hardware and retreive the TSC parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Returns the TSC count frequency in Hz.
 *
 * @details Returns the TSC count frequency in Hz.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The TSC count frequency in Hz.
 */
static uint64_t _GetFrequency(void* pDrvCtrl);

/**
 * @brief Returns the time elasped since the last timer's reset in ns.
 *
 * @details Returns the time elasped since the last timer's reset in ns. The
 * timer can be set with the pSetTimeNs function.
 *
 * @param[in, out] pDrvCtrl The driver controller used by the registered
 * driver.
 *
 * @return The time in nanosecond since the last timer reset is returned.
 */
static uint64_t _GetTimeNs(void* pDrvCtrl);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief TSC driver instance. */
static S_LayerDriver  sX86TSCDriver =
{
  .pName         = "X86 TSC Driver",
  .pDescription  = "X86 Timestamp Counter for roOs",
  .pVersion      = "1.0",
  .layer         = 2,
  .pDriverAttach = _Attach
};

/** @brief TSC driver controller instance */
static S_TSCController sController;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static inline uint64_t _ReadTSCSerialized(void)
{
  uint32_t lowPart;
  uint32_t highPart;

  __asm__ __volatile__ ("lfence\n\t"
                        "rdtsc"
                        : "=a"(lowPart), "=d"(highPart)
                        :
                        : "memory");

  return ((uint64_t)highPart << 32) | (uint64_t)lowPart;
}

static inline uint64_t _ReadMSR(const uint32_t kMSR)
{
  uint32_t lowPart;
  uint32_t highPart;

  __asm__ __volatile__ ("rdmsr"
                        : "=a"(lowPart), "=d"(highPart)
                        : "c"(kMSR));

  return ((uint64_t)highPart << 32) | (uint64_t)lowPart;
}

static inline void _WriteMSR(const uint32_t kMSR, const uint64_t kValue)
{
  uint32_t lowPart;
  uint32_t highPart;

  lowPart  = (uint32_t)(kValue & 0xFFFFFFFFULL);
  highPart = (uint32_t)(kValue >> 32);

  __asm__ __volatile__ ("wrmsr"
                        :
                        : "c"(kMSR), "a"(lowPart), "d"(highPart)
                        : "memory");
}

static uint64_t _DetectFrequencyKVMClock(const uint32_t kHVBase,
                                         const uint32_t kMaxHvLeaf)
{
  uint32_t           eax;
  uint32_t           ebx;
  uint32_t           ecx;
  uint32_t           edx;
  uint32_t           msr;
  uint32_t           ver1;
  uint32_t           ver2;
  uint32_t           mul;
  int8_t             shift;
  uint32_t           spins;
  uint64_t           physAddr;
  uint64_t           numerator;
  uint64_t           freqHz;
  uint64_t           q;
  uint64_t           r;
  S_KVMVCPUTimeInfo* pTimeInfo;
  uintptr_t          alignedAddr;
  S_KVMVCPUTimeInfo* pAligned;

  if (kMaxHvLeaf < (kHVBase + 0x01U))
  {
    return 0ULL;
  }

  CPUID(kHVBase + 0x01U, 0U, &eax, &ebx, &ecx, &edx);
  if ((eax & KVM_FEATURE_CLOCKSOURCE2) != 0U)
  {
    msr = MSR_KVM_SYSTEM_TIME_NEW;
  }
  else if ((eax & KVM_FEATURE_CLOCKSOURCE) != 0U)
  {
    msr = MSR_KVM_SYSTEM_TIME;
  }
  else
  {
    return 0ULL;
  }

  /* Allocate 64-byte aligned structure for KVM pvclock handshake */
  pTimeInfo = KMalloc(sizeof(S_KVMVCPUTimeInfo) + 64U);
  TSC_ASSERT(pTimeInfo != NULL,
             "Failed to allocate memory for KVM pvclock handshake",
             ERR_NO_MEMORY);

  alignedAddr = ((uintptr_t)pTimeInfo + 63U) & ~(uintptr_t)63U;
  pAligned = (S_KVMVCPUTimeInfo*)alignedAddr;
  memset(pAligned, 0, sizeof(S_KVMVCPUTimeInfo));

  /* Convert virtual address to physical address for KVM MSR */
  physAddr = (uint64_t)MemoryMgrGetPhysAddr((uintptr_t)pAligned, NULL, NULL);

  /* Enable kvmclock temporarily (bit 0 = enable), read params, then disable */
  _WriteMSR(msr, physAddr | 1ULL);

  mul   = 0U;
  shift = 0;
  spins = 10000U;
  do
  {
    ver1 = AtomicLoad32(&pAligned->version);
    __asm__ __volatile__ ("lfence" ::: "memory");
    mul   = pAligned->tscToSystemMul;
    shift = pAligned->tscShift;
    __asm__ __volatile__ ("lfence" ::: "memory");
    ver2 = AtomicLoad32(&pAligned->version);
  } while (((ver1 & 1U) != 0U || ver1 != ver2 || mul == 0U) && --spins > 0U);

  /* Disable kvmclock before freeing memory so KVM stops writing to it */
  _WriteMSR(msr, 0ULL);
  KFree(pTimeInfo);

  if (spins == 0U || mul == 0U || shift > 32 || shift < -31)
  {
    return 0ULL;
  }

  if (shift >= 0)
  {
    numerator = NSEC_PER_SEC << (32 - shift);
    freqHz    = (numerator + (mul / 2ULL)) / mul;
  }
  else
  {
    q = (NSEC_PER_SEC << 32) / mul;
    r = (NSEC_PER_SEC << 32) % mul;
    freqHz     = (q << (-shift)) + (((r << (-shift)) + (mul / 2ULL)) / mul);
  }

  KERNEL_INFO("KVM pvclock MSR 0x%x: TSC Frequency: %lluHz\n", msr, freqHz);
  return freqHz;
}

static uint64_t _DetectFrequencyHypervisor(const uint32_t kECXLeaf1)
{
  uint32_t base;
  uint32_t maxHvLeaf;
  uint32_t eax;
  uint32_t ebx;
  uint32_t ecx;
  uint32_t edx;
  uint32_t vendorEbx;
  uint32_t vendorEcx;
  uint32_t vendorEdx;
  uint64_t freqHz;

  freqHz = 0ULL;

  if ((kECXLeaf1 & CPUID_FEAT_ECX_HYPERVISOR) != 0U)
  {
    for (base = CPUID_HYPERVISOR_BASE;
         base <= CPUID_HYPERVISOR_MAX && freqHz == 0ULL;
         base += 0x100U)
    {
      CPUID(base, 0U, &maxHvLeaf, &vendorEbx, &vendorEcx, &vendorEdx);
      if (maxHvLeaf < base || maxHvLeaf > (base + 0xFFU))
      {
        KERNEL_INFO("Hypervisor CPUID 0x%x: Invalid max leaf: 0x%x\n",
                    base,
                    maxHvLeaf);
        continue;
      }

      /* Try generic hypervisor timing leaf (base + 0x10) */
      if (maxHvLeaf >= (base + 0x10U))
      {
        CPUID(base + 0x10U, 0U, &eax, &ebx, &ecx, &edx);
        if (eax != 0U)
        {
          freqHz = (uint64_t)eax * 1000ULL;
          KERNEL_INFO("Hypervisor CPUID 0x%x: TSC Frequency: %lluHz\n",
                      base + 0x10U,
                      freqHz);
        }
      }

      /* Try KVM paravirtual clocksource ("KVMKVMKVM\0\0\0") */
      if (freqHz == 0ULL &&
          vendorEbx == CPUID_KVM_VENDOR_EBX &&
          vendorEcx == CPUID_KVM_VENDOR_ECX &&
          vendorEdx == CPUID_KVM_VENDOR_EDX)
      {
        freqHz = _DetectFrequencyKVMClock(base, maxHvLeaf);
      }
    }

    if (freqHz == 0ULL)
    {
      KERNEL_INFO("Hypervisor CPUID 0x40000000: Hypervisor does not provide TSC frequency\n");
    }
  }
  else
  {
    KERNEL_INFO("Hypervisor CPUID 0x1: Hypervisor bit not set, not running under a hypervisor\n");
  }

  return freqHz;
}

static uint64_t _DetectFrequencyIntelCPUID(const uint32_t kMaxLeaf)
{
  uint32_t eax;
  uint32_t ebx;
  uint32_t ecx;
  uint32_t edx;
  uint64_t freqHz;

  freqHz = 0ULL;

  /* Architectural Leaf 0x15: TSC / Core Crystal Clock */
  if (kMaxLeaf >= CPUID_LEAF_TSC_CORE_CRYSTAL)
  {
    CPUID(CPUID_LEAF_TSC_CORE_CRYSTAL, 0U, &eax, &ebx, &ecx, &edx);
    if (eax != 0U && ebx != 0U && ecx != 0U)
    {
      freqHz = ((uint64_t)ecx * (uint64_t)ebx) / (uint64_t)eax;
      KERNEL_INFO("CPUID leaf 0x15: TSC Frequency: %lluHz\n", freqHz);
    }
    else
    {
      KERNEL_INFO("CPUID leaf 0x15: TSC Frequency not provided\n");
    }
  }
  else
  {
    KERNEL_INFO("CPUID leaf 0x15: Not supported by CPU\n");
  }

  /* Architectural Leaf 0x16: Processor Base Frequency (in MHz) */
  if (freqHz == 0ULL && kMaxLeaf >= CPUID_LEAF_PROC_BASE_FREQ)
  {
    CPUID(CPUID_LEAF_PROC_BASE_FREQ, 0U, &eax, &ebx, &ecx, &edx);
    if ((eax & 0xFFFFU) != 0U)
    {
      freqHz = (uint64_t)(eax & 0xFFFFU) * 1000000ULL;
      KERNEL_INFO("CPUID leaf 0x16: TSC Frequency: %lluHz\n", freqHz);
    }
    else
    {
      KERNEL_INFO("CPUID leaf 0x16: TSC Frequency not provided\n");
    }
  }
  else if (freqHz == 0ULL)
  {
    KERNEL_INFO("CPUID leaf 0x16: Not supported by CPU\n");
  }

  return freqHz;
}

static uint64_t _DetectFrequencyAMDMSR(const uint32_t kMaxLeaf,
                                       const uint32_t kEbxLeaf0,
                                       const uint32_t kEcxLeaf0,
                                       const uint32_t kEdxLeaf0,
                                       const uint32_t kEcxLeaf1)
{
  uint32_t eax;
  uint32_t ebx;
  uint32_t ecx;
  uint32_t edx;
  uint32_t baseFamily;
  uint32_t extFamily;
  uint32_t family;
  uint64_t cofvid;
  uint64_t freqHz;
  uint64_t cpuFid;
  uint64_t cpuDfsId;

  freqHz = 0ULL;

  /* Only read bare-metal AMD MSRs when not running under a hypervisor */
  if ((kEcxLeaf1 & CPUID_FEAT_ECX_HYPERVISOR) == 0U &&
      kMaxLeaf >= 1U &&
      kEbxLeaf0 == CPUID_AMD_VENDOR_EBX &&
      kEdxLeaf0 == CPUID_AMD_VENDOR_EDX &&
      kEcxLeaf0 == CPUID_AMD_VENDOR_ECX)
  {
    CPUID(1U, 0U, &eax, &ebx, &ecx, &edx);
    baseFamily = (eax >> 8) & 0x0FU;
    extFamily  = (eax >> 20) & 0xFFU;
    family     = (baseFamily == 0x0FU) ? (baseFamily + extFamily) : baseFamily;

    if (family == 0x17U || family == 0x19U)
    {
      /* AMD Zen 1-4: P0 frequency = (200 MHz * CpuFid[7:0]) / CpuDfsId[13:8] */
      cofvid = _ReadMSR(MSR_AMD_COFVID_STATUS);
      cpuFid   = cofvid & 0xFFULL;
      cpuDfsId = (cofvid >> 8) & 0x3FULL;

      if (cpuFid != 0ULL && cpuDfsId != 0ULL)
      {
        freqHz = (200000000ULL * cpuFid) / cpuDfsId;
        KERNEL_INFO("AMD MSR 0xC0010071 (Fam 0x%x): TSC Frequency: %lluHz\n",
                    family,
                    freqHz);
      }
    }
    else if (family == 0x1AU)
    {
      /* AMD Zen 5 (Ryzen 9000): P0 frequency = 5 MHz * CpuFid[11:0] */
      cofvid = _ReadMSR(MSR_AMD_COFVID_STATUS);
      cpuFid = cofvid & 0xFFFULL;

      if (cpuFid != 0ULL)
      {
        freqHz = 5000000ULL * cpuFid;
        KERNEL_INFO("AMD MSR 0xC0010071 (Zen 5): TSC Frequency: %lluHz\n",
                    freqHz);
      }
    }
    else
    {
      KERNEL_INFO("AMD MSR 0xC0010071: Unsupported CPU family 0x%x\n", family);
    }
  }
  else if ((kEcxLeaf1 & CPUID_FEAT_ECX_HYPERVISOR) != 0U)
  {
    KERNEL_INFO("AMD MSR 0xC0010071: Hypervisor bit set, not reading MSR\n");
  }
  else
  {
    KERNEL_INFO("AMD MSR 0xC0010071: Not an AMD CPU, not reading MSR\n");
  }

  return freqHz;
}

static void _TakeBestBracketSample(S_TSCBracketSample* pBest)
{
  uint32_t idx;
  uint32_t intState;
  uint64_t t0;
  uint64_t t1;
  uint64_t auxTime;
  uint64_t width;

  pBest->bracketWidth = UINT64_MAX;
  pBest->tscTick      = 0ULL;
  pBest->auxTimeNs    = 0ULL;

  for (idx = 0U; idx < TSC_BRACKET_SAMPLES; ++idx)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    t0      = _ReadTSCSerialized();
    auxTime = TimeGetAuxTimeNs(0);
    t1      = _ReadTSCSerialized();
    KERNEL_EXIT_CRITICAL_LOCAL(intState);

    width = t1 - t0;
    if (width < pBest->bracketWidth)
    {
      pBest->bracketWidth = width;
      pBest->tscTick      = t0 + (width / 2ULL);
      pBest->auxTimeNs    = auxTime;
    }
  }
}

static uint64_t _CalibrateFrequencyFallback(void)
{
  S_TSCBracketSample startSample;
  S_TSCBracketSample endSample;
  uint64_t           spins;
  uint64_t           period;
  uint64_t           tickCount;
  uint64_t           q;
  uint64_t           r;

  _TakeBestBracketSample(&startSample);

  spins = TSC_CALIBRATION_MAX_SPINS;
  do
  {
    endSample.auxTimeNs = TimeGetAuxTimeNs(0);
  } while (endSample.auxTimeNs < (startSample.auxTimeNs + TSC_CALIBRATION_DELAY) &&
           --spins > 0ULL);

  TSC_ASSERT(spins > 0ULL,
             "Auxiliary timer stalled during TSC calibration.",
             ERR_EXCEEDED_LIMIT);

  _TakeBestBracketSample(&endSample);

  TSC_ASSERT(endSample.auxTimeNs > startSample.auxTimeNs &&
             endSample.tscTick > startSample.tscTick,
             "TSC calibration failed.",
             ERR_EXCEEDED_LIMIT);

  period    = endSample.auxTimeNs - startSample.auxTimeNs;
  tickCount = endSample.tscTick - startSample.tscTick;

  q = tickCount / period;
  r = tickCount % period;

  return q * NSEC_PER_SEC + (r * NSEC_PER_SEC + (period / 2ULL)) / period;
}


static E_Return _Attach(void)
{
  E_Return       retCode;
  S_KernelTimer* pTimerDrv;
  uint32_t       maxLeaf;
  uint32_t       ebx0;
  uint32_t       ecx0;
  uint32_t       edx0;
  uint32_t       eax1;
  uint32_t       ebx1;
  uint32_t       ecx1;
  uint32_t       edx1;

  pTimerDrv = KMallocNoFree(sizeof(S_KernelTimer));
  TSC_ASSERT(pTimerDrv != NULL,
             "Failed to allocate memory for TSC driver.",
             ERR_NO_MEMORY);

  memset(pTimerDrv, 0, sizeof(S_KernelTimer));

  pTimerDrv->pGetFrequency  = _GetFrequency;
  pTimerDrv->pGetTimeNs     = _GetTimeNs;
  pTimerDrv->pEnable        = NULL;
  pTimerDrv->pDisable       = NULL;
  pTimerDrv->pSetHandler    = NULL;
  pTimerDrv->pRemoveHandler = NULL;
  pTimerDrv->pDriverCtrl    = &sController;

  CPUID(0U, 0U, &maxLeaf, &ebx0, &ecx0, &edx0);
  eax1 = 0U;
  ebx1 = 0U;
  ecx1 = 0U;
  edx1 = 0U;
  if (maxLeaf >= 1U)
  {
   CPUID(1U, 0U, &eax1, &ebx1, &ecx1, &edx1);
  }

  /* Try Hypervisor Timing Leaf (0x40000010) */
  sController.frequency = _DetectFrequencyHypervisor(ecx1);

  /* Try Intel Architectural CPUID Leaves (0x15 / 0x16) */
  if (sController.frequency == 0ULL)
  {
    sController.frequency = _DetectFrequencyIntelCPUID(maxLeaf);
  }
  /* Try AMD Zen P0 Core Frequency MSR (0xC0010071) */
  if (sController.frequency == 0ULL)
  {
    sController.frequency = _DetectFrequencyAMDMSR(maxLeaf, ebx0, ecx0, edx0, ecx1);
  }

  /* Fallback: Bracketed VMEXIT-filtered calibration against aux timer */
  if (sController.frequency == 0ULL)
  {
    KERNEL_INFO("No architectural TSC frequency leaf found, calibrating.\n");
    sController.frequency = _CalibrateFrequencyFallback();
  }

  retCode = TimeManagerAddTimer(pTimerDrv, LIFETIME_TIMER);
  TSC_ASSERT(retCode == NO_ERROR, "Failed to register TSC driver.", retCode);

  /* Sync calibrated TSC frequency & BogoMIPS into CPUID info */
  CPUIDUpdateFrequency(sController.frequency);

  KPrintfInfo("Detected TSC Frequency: %lluHz\n", sController.frequency);

  return NO_ERROR;
}

static uint64_t _GetFrequency(void* pDrvCtrl)
{
  S_TSCController* pTscCtrl;

  pTscCtrl = GET_CONTROLLER(pDrvCtrl);

  return pTscCtrl->frequency;
}

static uint64_t _GetTimeNs(void* pDrvCtrl)
{
  S_TSCController* pTscCtrl;
  uint64_t         time;
  uint64_t         sec;
  uint64_t         rem;

  pTscCtrl = GET_CONTROLLER(pDrvCtrl);

  /* Get time */
  time = _ReadTSCSerialized();
  sec = time / pTscCtrl->frequency;
  rem = time % pTscCtrl->frequency;
  time = sec * NSEC_PER_SEC + (rem * NSEC_PER_SEC) / pTscCtrl->frequency;

  return time;
}

uint64_t TSCGetTimeNs(void)
{
  return _GetTimeNs(&sController);
}

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86TSCDriver);

/************************************ EOF *************************************/