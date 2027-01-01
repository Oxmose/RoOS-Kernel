/*******************************************************************************
 * @file NetBuffer.c
 *
 * @see NetBuffer.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 19/11/2026
 *
 * @version 1.0
 *
 * @brief Network buffer.
 *
 * @details Network buffer. The functions of this module allows
 * to abtract the use of the network buffers and their management. The network
 * buffer provides a simple interface to manage the network buffers.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <Panic.h>
#include <stdint.h>
#include <stddef.h>
#include <Memory.h>
#include <Critical.h>
#include <NetManager.h>
#include <KernelError.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <NetBuffer.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "NET BUFFER"

/** @brief Maximum capacity of a network buffer */
#define NET_BUFFER_MAX_CAPACITY 2048
/** @brief Minimum headroom of a network buffer */
#define NET_BUFFER_MIN_HEADROOM 128
/** @brief Minimum tailroom of a network buffer */
#define NET_BUFFER_MIN_TAILROOM 64
/** @brief Maximum payload capacity of a network buffer */
#define NET_BUFFER_MAX_PAYLOAD_CAPACITY (NET_BUFFER_MAX_CAPACITY - \
                                         NET_BUFFER_MIN_HEADROOM - \
                                         NET_BUFFER_MIN_TAILROOM)
/** @brief Size of the buffer pool */
#define NET_BUFFER_POOL_SIZE 2048
/** @brief Size of the buffer data pool */
#define NET_BUFFER_DATA_POOL_SIZE (NET_BUFFER_POOL_SIZE * \
                                   NET_BUFFER_MAX_CAPACITY)

/** @brief Number of blocks in the buffer data pool */
#define NET_BUFFER_DATA_POOL_BITMAP_SIZE (NET_BUFFER_POOL_SIZE / 64U)

/* Check that the buffer pool size is a multiple of uint64_t */
#if NET_BUFFER_POOL_SIZE % 64U != 0
#error "NET_BUFFER_POOL_SIZE must be a multiple of sizeof(uint64_t)"
#endif

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the network buffer to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the network buffer to ensure correctness of
 * execution. Due to the critical nature of the network buffer, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define NETBUFFER_ASSERT(COND, MSG, ERROR) {             \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Allocate network buffer data from the buffer data pool.
 *
 * @details This function allocates network buffer data from the buffer data
 * pool. It searches for a contiguous run of free blocks in the allocation
 * bitmap and marks them as used. If successful, it returns a pointer to the
 * allocated buffer data. If the allocation fails, it returns NULL.
 *
 * @param[in] kSize The size of the buffer data to allocate.
 *
 * @return A pointer to the allocated buffer data, or NULL if the allocation
 * fails.
 */
static void* _AllocateNetBufferData(const size_t kSize);

/**
 * @brief Free network buffer data back to the buffer data pool.
 *
 * @details This function frees network buffer data back to the buffer data
 * pool. It calculates the corresponding blocks in the allocation bitmap and
 * marks them as free.
 *
 * @param[in] pData Pointer to the buffer data to free.
 * @param[in] kSize The size of the buffer data to free.
 */
static void _FreeNetBufferData(void* pData, const size_t kSize);

/**
 * @brief Fold a 64-bit checksum into a 16-bit checksum.
 *
 * @details This function folds a 64-bit checksum into a 16-bit checksum by
 * adding the upper and lower 32 bits, and then adding the carry if any. The
 * result is then folded again to ensure it fits into 16 bits.
 *
 * @param[in] sum The 64-bit checksum to fold.
 *
 * @return The folded 16-bit checksum.
 */
static inline uint16_t _FoldChecksum64(uint64_t sum);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Backing array of network buffer descriptors. */
static S_NetBuffer* spBufferPool;
/** @brief Per-CPU free lists of network buffer descriptors. */
static S_NetBuffer** spPerCpuBufferPool;
/** @brief Per-CPU locks protecting spPerCpuBufferPool. */
static T_Spinlock* spPerCpuBufferPoolLock;
/** @brief Number of CPUs configured for per-CPU buffer pools. */
static uint32_t sBufferCpuCount;
/** @brief The pool of available network buffer data. */
static uint8_t* spBufferDataPool;
/** @brief Lock for synchronizing access to the buffer data pool. */
static T_Spinlock sBufferDataPoolLock;
/** @brief Allocation bitmap for the buffer data pool. */
static uint64_t sBufferDataPoolBitmap[NET_BUFFER_DATA_POOL_BITMAP_SIZE];

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void* _AllocateNetBufferData(const size_t kSize)
{
  void*    pData;
  size_t   allocCount;
  size_t   runStart;
  size_t   runLen;
  size_t   i;
  size_t   j;
  size_t   k;
  size_t   blockIdx;
  size_t   bitmapIdx;
  size_t   bitIdx;
  uint32_t intState;

  if (kSize != 0)
  {
    allocCount = (kSize + NET_BUFFER_MAX_CAPACITY - 1) /
                 NET_BUFFER_MAX_CAPACITY;

    pData = NULL;

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sBufferDataPoolLock);

    if (allocCount == 1)
    {
      /* Allocate a single block */
      for (i = 0; i < NET_BUFFER_DATA_POOL_BITMAP_SIZE; ++i)
      {
        if (sBufferDataPoolBitmap[i] != 0)
        {
          /* Found a free block */
          j = CPUGetFirstBitToOne(sBufferDataPoolBitmap[i]);
          sBufferDataPoolBitmap[i] &= ~((uint64_t)1ULL << j);
          pData = (void*)((uintptr_t)spBufferDataPool +
                          (i * 64ULL + j) * NET_BUFFER_MAX_CAPACITY);
          break;
        }
      }
    }
    else
    {
      runLen   = 0;
      runStart = 0;

      for (i = 0; i < NET_BUFFER_DATA_POOL_BITMAP_SIZE; ++i)
      {
        /* Skip completely used blocks */
        if (sBufferDataPoolBitmap[i] == 0)
        {
          runLen = 0;
          continue;
        }

        for (j = 0; j < 64U; ++j)
        {
          if ((sBufferDataPoolBitmap[i] & ((uint64_t)1ULL << j)) != 0)
          {
            /* Found a free block */
            if (runLen == 0)
            {
              runStart = i * 64U + j;
            }
            ++runLen;
          }
          else
          {
            /* Found a used block */
            runLen = 0;
          }

          if (runLen == allocCount)
          {
            /* Found a contiguous run of free blocks */
            for (k = 0; k < allocCount; ++k)
            {
              blockIdx  = runStart + k;
              bitmapIdx = blockIdx / 64U;
              bitIdx    = blockIdx % 64U;
              sBufferDataPoolBitmap[bitmapIdx] &= ~((uint64_t)1ULL << bitIdx);
            }
            pData = (void*)((uintptr_t)spBufferDataPool +
                            runStart * NET_BUFFER_MAX_CAPACITY);
            break;
          }
        }
        if (pData != NULL)
        {
          break;
        }
      }
    }

    SpinlockReleaseISR(&sBufferDataPoolLock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
  else
  {
    pData = NULL;
  }

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Network buffer data allocation: size=%zu, result=%p",
               kSize,
               pData);

  return pData;
}

static void _FreeNetBufferData(void* pData, const size_t kSize)
{
  size_t   allocCount;
  size_t   blockIdx;
  size_t   bitmapIdx;
  size_t   bitIdx;
  size_t   i;
  uint32_t intState;

  allocCount = (kSize + NET_BUFFER_MAX_CAPACITY - 1) / NET_BUFFER_MAX_CAPACITY;


  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sBufferDataPoolLock);

  blockIdx  = ((uintptr_t)pData - (uintptr_t)spBufferDataPool) /
              NET_BUFFER_MAX_CAPACITY;
  for (i = 0; i < allocCount; ++i)
  {
    bitmapIdx = blockIdx / 64U;
    bitIdx    = blockIdx % 64U;

    NETBUFFER_ASSERT(bitmapIdx < NET_BUFFER_DATA_POOL_BITMAP_SIZE,
                     "Buffer data pool bitmap index out of bounds.",
                      ERR_INVALID_PARAMETER);
    NETBUFFER_ASSERT((sBufferDataPoolBitmap[bitmapIdx] &
                      ((uint64_t)1ULL << bitIdx)) == 0,
                     "Buffer data pool already free.",
                      ERR_INVALID_PARAMETER);
    sBufferDataPoolBitmap[bitmapIdx] |= ((uint64_t)1ULL << bitIdx);

    ++blockIdx;
  }

  SpinlockReleaseISR(&sBufferDataPoolLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

static inline uint16_t _FoldChecksum64(uint64_t sum)
{
  /* Fold 64-bit accumulator down to 32 bits, then 16 bits */
  sum = (sum & 0xFFFFFFFFULL) + (sum >> 32);
  sum = (sum & 0xFFFFFFFFULL) + (sum >> 32);
  sum = (sum & 0xFFFFULL) + (sum >> 16);
  sum = (sum & 0xFFFFULL) + (sum >> 16);
  return (uint16_t)(~sum);
}

void NetBufferInit(void)
{
  size_t       allocSize;
  E_Return     error;
  S_NetBuffer* pBuf;
  uint32_t     cpuCount;
  uint32_t     cpuId;
  uint32_t     i;

  /* Initialize the locks */
  sBufferDataPoolLock = SPINLOCK_INIT_VALUE;
  cpuCount            = CPUGetCount();
  if (cpuCount == 0U)
  {
    cpuCount = 1U;
  }
  sBufferCpuCount = cpuCount;

  spPerCpuBufferPool = KMallocNoFree(sizeof(S_NetBuffer*) * cpuCount);
  NETBUFFER_ASSERT(spPerCpuBufferPool != NULL,
                   "Failed to allocate per-CPU buffer pool heads.",
                   ERR_NO_MEMORY);

  spPerCpuBufferPoolLock = KMallocNoFree(sizeof(T_Spinlock) * cpuCount);
  NETBUFFER_ASSERT(spPerCpuBufferPoolLock != NULL,
                   "Failed to allocate per-CPU buffer pool locks.",
                   ERR_NO_MEMORY);

  for (i = 0U; i < cpuCount; ++i)
  {
    spPerCpuBufferPool[i]     = NULL;
    spPerCpuBufferPoolLock[i] = SPINLOCK_INIT_VALUE;
  }

  /* Allocate the buffer pool */
  allocSize = ALIGN_UP(NET_BUFFER_POOL_SIZE * sizeof(S_NetBuffer),
                       KERNEL_PAGE_SIZE);
  spBufferPool = MemoryKernelAllocate(allocSize,
                                      MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL,
                                      &error);
  NETBUFFER_ASSERT(error == NO_ERROR, "Failed to allocate buffer pool.", error);

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Allocated buffer pool at %p, size: %zu bytes",
               spBufferPool,
               allocSize);

  /* Alllocate the data pool */
  allocSize = ALIGN_UP(NET_BUFFER_DATA_POOL_SIZE, KERNEL_PAGE_SIZE);
  spBufferDataPool = MemoryKernelAllocate(allocSize,
                                          MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL,
                                          &error);
  NETBUFFER_ASSERT(error == NO_ERROR,
                   "Failed to allocate buffer data pool.",
                   error);

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Allocated buffer data pool at %p, size: %zu bytes",
               spBufferDataPool,
               allocSize);

  /* Distribute buffer descriptors evenly across per-CPU free lists */
  for (allocSize = 0; allocSize < NET_BUFFER_POOL_SIZE; ++allocSize)
  {
    pBuf = &spBufferPool[allocSize];
    pBuf->pHead = NULL;
    pBuf->pData = NULL;
    pBuf->length = 0;
    pBuf->capacity = 0;
    pBuf->pDevice = NULL;
    pBuf->protocol = 0;
    pBuf->ipHeaderLength = 0;
    pBuf->pRxFragments = NULL;
    pBuf->checksumFlags = NET_BUFFER_CHECKSUM_NONE;
    pBuf->ipHeaderOffset = 0;
    pBuf->l4HeaderOffset = 0;
    cpuId = (uint32_t)(allocSize % cpuCount);
    pBuf->pNext = spPerCpuBufferPool[cpuId];
    spPerCpuBufferPool[cpuId] = pBuf;
  }

  /* Initialize the buffer data pool */
  for (allocSize = 0;
       allocSize < NET_BUFFER_DATA_POOL_BITMAP_SIZE;
        ++allocSize)
  {
    sBufferDataPoolBitmap[allocSize] = 0xFFFFFFFFFFFFFFFF;
  }
}

S_NetBuffer* NetBufferAllocate(S_NetworkDevice* pDevice,
                               const size_t     kPayloadCapacity)
{
  S_NetBuffer* pBuf;
  size_t       allocSize;
  uint32_t     intState;
  uint32_t     cpuId;
  uint32_t     probe;
  uint32_t     targetCpu;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  cpuId = CPUGetId() % sBufferCpuCount;
  pBuf  = NULL;

  for (probe = 0U; probe < sBufferCpuCount; ++probe)
  {
    targetCpu = (cpuId + probe) % sBufferCpuCount;
    SpinlockAcquireISR(&spPerCpuBufferPoolLock[targetCpu]);
    if (spPerCpuBufferPool[targetCpu] != NULL)
    {
      pBuf = spPerCpuBufferPool[targetCpu];
      spPerCpuBufferPool[targetCpu] = pBuf->pNext;
      pBuf->pNext = NULL;
      SpinlockReleaseISR(&spPerCpuBufferPoolLock[targetCpu]);
      break;
    }
    SpinlockReleaseISR(&spPerCpuBufferPoolLock[targetCpu]);

  }

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  if (pBuf != NULL)
  {
    allocSize = kPayloadCapacity +
                NET_BUFFER_MIN_HEADROOM +
                NET_BUFFER_MIN_TAILROOM;
    pBuf->pHead = _AllocateNetBufferData(allocSize);
    if (pBuf->pHead != NULL)
    {
      pBuf->pData          = pBuf->pHead + NET_BUFFER_MIN_HEADROOM;
      pBuf->length         = 0;
      pBuf->capacity       = allocSize;
      pBuf->pDevice        = pDevice;
      pBuf->protocol       = 0;
      pBuf->pRxFragments   = NULL;
      pBuf->ipHeaderLength = 0;
      pBuf->checksumFlags  = NET_BUFFER_CHECKSUM_NONE;
      pBuf->ipHeaderOffset = 0;
      pBuf->l4HeaderOffset = 0;
    }
    else
    {
      /* Failed to allocate buffer data, return the buffer to the pool */
      KERNEL_ENTER_CRITICAL_LOCAL(intState);
      cpuId = CPUGetId() % sBufferCpuCount;
      SpinlockAcquireISR(&spPerCpuBufferPoolLock[cpuId]);
      pBuf->pNext = spPerCpuBufferPool[cpuId];
      spPerCpuBufferPool[cpuId] = pBuf;
      SpinlockReleaseISR(&spPerCpuBufferPoolLock[cpuId]);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);

      KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
                   MODULE_NAME,
                   "NetBufferAllocate failed: data pool exhausted (allocSize=%zu)",
                   allocSize);

      pBuf = NULL;
    }
  }
  else
  {
    KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
                MODULE_NAME,
                 "NetBufferAllocate failed: buffer pool exhausted");
  }

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Allocated network buffer %p for payload %zu bytes",
               pBuf,
               kPayloadCapacity);

  return pBuf;
}

S_NetBuffer* NetBufferFromRX(S_NetworkDevice*       pDevice,
                             S_NetworkFragmentList* pFragments)
{
  S_NetBuffer* pBuf;
  size_t       allocSize;
  size_t       i;
  size_t       toCopy;
  size_t       copySize;
  size_t       offset;
  uint32_t     intState;
  uint8_t      fragCount;
  uint32_t     cpuId;
  uint32_t     probe;
  uint32_t     targetCpu;

  fragCount = (pFragments != NULL) ? pFragments->fragmentCount : 0U;

  if (pDevice != NULL &&
      pFragments != NULL &&
      pFragments->fragmentCount > 0 &&
      pFragments->fragmentCount <= NET_MGR_MAX_FRAGMENT_COUNT)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    cpuId = CPUGetId() % sBufferCpuCount;
    pBuf  = NULL;

    for (probe = 0U; probe < sBufferCpuCount; ++probe)
    {
      targetCpu = (cpuId + probe) % sBufferCpuCount;
      SpinlockAcquireISR(&spPerCpuBufferPoolLock[targetCpu]);
      if (spPerCpuBufferPool[targetCpu] != NULL)
      {
        pBuf = spPerCpuBufferPool[targetCpu];
        spPerCpuBufferPool[targetCpu] = pBuf->pNext;
        pBuf->pNext = NULL;
        SpinlockReleaseISR(&spPerCpuBufferPoolLock[targetCpu]);
        break;
      }
      SpinlockReleaseISR(&spPerCpuBufferPoolLock[targetCpu]);
    }

    KERNEL_EXIT_CRITICAL_LOCAL(intState);

    if (pBuf != NULL)
    {
      allocSize = pDevice->bufferSize * pFragments->fragmentCount;

      /* Get the number of bytes to allocate */
      if (allocSize > NET_BUFFER_MAX_CAPACITY || pFragments->fragmentCount > 1)
      {
        pBuf->pHead = _AllocateNetBufferData(allocSize);
        if (pBuf->pHead != NULL)
        {
          pBuf->pData          = pBuf->pHead;
          pBuf->length         = 0;
          pBuf->capacity       = allocSize;
          pBuf->pDevice        = pDevice;
          pBuf->protocol       = 0;
          pBuf->pRxFragments   = NULL;
          pBuf->ipHeaderLength = 0;
          pBuf->checksumFlags  = NET_BUFFER_CHECKSUM_NONE;
          pBuf->ipHeaderOffset = 0;
          pBuf->l4HeaderOffset = 0;

          /* Linearize because there are multiple fragments */
          for (i = 0; i < pFragments->fragmentCount; ++i)
          {
            offset = 0;
            toCopy = (pFragments->pFragments[i].size > pDevice->bufferSize) ?
                      pDevice->bufferSize : pFragments->pFragments[i].size;
            while (toCopy > 0)
            {
              copySize = (toCopy > NET_BUFFER_MAX_CAPACITY) ?
                          NET_BUFFER_MAX_CAPACITY : toCopy;
              memcpy(pBuf->pData + pBuf->length,
                     (uint8_t*)pFragments->pFragments[i].buffer.virtAddr +
                      offset,
                     copySize);
              pBuf->length += copySize;
              toCopy -= copySize;
              offset += copySize;
            }
          }

          /* Now we can free the received fragments */
          NetManagerFreeFragmentList(pFragments, pDevice);

        }
        else
        {
          /* Failed to allocate buffer data, return the buffer to the pool */
          KERNEL_ENTER_CRITICAL_LOCAL(intState);
          cpuId = CPUGetId() % sBufferCpuCount;
          SpinlockAcquireISR(&spPerCpuBufferPoolLock[cpuId]);
          pBuf->pNext = spPerCpuBufferPool[cpuId];
          spPerCpuBufferPool[cpuId] = pBuf;
          SpinlockReleaseISR(&spPerCpuBufferPoolLock[cpuId]);
          KERNEL_EXIT_CRITICAL_LOCAL(intState);

          NetManagerFreeFragmentList(pFragments, pDevice);

          pBuf = NULL;
        }
      }
      else
      {
        /* Single fragment, no need to linearize */
        pBuf->pHead          = (void*)pFragments->pFragments[0].buffer.virtAddr;
        pBuf->pData          = pBuf->pHead;
        pBuf->length         = (pFragments->pFragments[0].size > pDevice->bufferSize) ?
                                pDevice->bufferSize :
                                pFragments->pFragments[0].size;
        pBuf->capacity       = pDevice->bufferSize;
        pBuf->pDevice        = pDevice;
        pBuf->protocol       = 0;
        pBuf->pRxFragments   = pFragments;
        pBuf->checksumFlags  = NET_BUFFER_CHECKSUM_NONE;
        pBuf->ipHeaderLength = 0;
        pBuf->ipHeaderOffset = 0;
        pBuf->l4HeaderOffset = 0;
      }
    }
    else
    {
      NetManagerFreeFragmentList(pFragments, pDevice);
    }
  }
  else
  {
    if (pDevice != NULL && pFragments != NULL)
    {
      NetManagerFreeFragmentList(pFragments, pDevice);
    }
    pBuf = NULL;
  }

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Created receive network buffer %p from %u fragments",
               pBuf,
               fragCount);

  return pBuf;
}

void NetBufferFree(S_NetBuffer* pBuf)
{
  void*    pData;
  size_t   allocSize;
  uint32_t intState;
  uint32_t cpuId;

  KERNEL_DEBUG(NET_BUFFER_DEBUG_ENABLED,
               MODULE_NAME,
               "Freeing network buffer %p",
               pBuf);

  if (pBuf != NULL)
  {
    NETBUFFER_ASSERT(pBuf->pNext == NULL,
                      "Network buffer is already in the free pool.",
                      ERR_INVALID_PARAMETER);

    /* Free the RX fragments if they exist */
    if (pBuf->pRxFragments != NULL)
    {
      NetManagerFreeFragmentList(pBuf->pRxFragments, pBuf->pDevice);
      pBuf->pRxFragments = NULL;
      pBuf->pData        = NULL;
      pBuf->pHead        = NULL;
      pBuf->length       = 0;
      pBuf->capacity     = 0;
      pBuf->checksumFlags = NET_BUFFER_CHECKSUM_NONE;
    }
    else if (pBuf->pHead != NULL)
    {
      pData = pBuf->pHead;
      allocSize = pBuf->capacity;

      pBuf->pData = NULL;
      pBuf->pHead = NULL;
      pBuf->length = 0;
      pBuf->capacity = 0;
      pBuf->checksumFlags = NET_BUFFER_CHECKSUM_NONE;

      /* Release the network buffer data and the buffer itself */
      _FreeNetBufferData(pData, allocSize);
    }

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    cpuId = CPUGetId() % sBufferCpuCount;
    SpinlockAcquireISR(&spPerCpuBufferPoolLock[cpuId]);
    pBuf->pNext = spPerCpuBufferPool[cpuId];
    spPerCpuBufferPool[cpuId] = pBuf;
    SpinlockReleaseISR(&spPerCpuBufferPoolLock[cpuId]);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void* NetBufferPush(S_NetBuffer* pBuf, const size_t kHeaderLen)
{
  /* Check if the buffer and header length are valid */
  if (pBuf == NULL || kHeaderLen > (size_t)(pBuf->pData - pBuf->pHead))
  {
    return NULL;
  }

  pBuf->pData -= kHeaderLen;
  pBuf->length += kHeaderLen;

  return pBuf->pData;
}

void* NetBufferPull(S_NetBuffer* pBuf, const size_t kHeaderLen)
{
  void* pHeader;

  /* Check if the buffer and header length are valid */
  if (pBuf == NULL || kHeaderLen > pBuf->length)
  {
    return NULL;
  }

  pHeader = pBuf->pData;

  pBuf->pData += kHeaderLen;
  pBuf->length -= kHeaderLen;

  return pHeader;
}

uint16_t NetChecksum(const void* kpData, const size_t kLength)
{
  uint64_t       sum;
  size_t         count;
  const uint8_t* kpBytes;
  uint64_t       word64;
  uint16_t       word16;

  sum     = 0ULL;
  count   = kLength;
  kpBytes = (const uint8_t*)kpData;

  /* Process 8 bytes per iteration with end-around carry */
  while (count >= sizeof(uint64_t))
  {
    memcpy(&word64, kpBytes, sizeof(uint64_t));
    sum += word64;
    if (sum < word64)
    {
      ++sum;
    }
    kpBytes += sizeof(uint64_t);
    count   -= sizeof(uint64_t);
  }

  /* Process remaining 16-bit words */
  while (count >= sizeof(uint16_t))
  {
    memcpy(&word16, kpBytes, sizeof(uint16_t));
    sum += word16;
    if (sum < word16)
    {
      ++sum;
    }
    kpBytes += sizeof(uint16_t);
    count   -= sizeof(uint16_t);
  }

  /* Process trailing odd byte */
  if (count > 0U)
  {
    sum += *kpBytes;
    if (sum < *kpBytes)
    {
      ++sum;
    }
  }

  return _FoldChecksum64(sum);
}

uint16_t NetPseudoHeaderChecksum(const uint32_t kSrcIP,
                                 const uint32_t kDstIP,
                                 const uint8_t  kProtocol,
                                 const uint16_t kPayloadLen,
                                 const void*    kpPayload)
{
  uint64_t       sum;
  size_t         count;
  const uint8_t* kpBytes;
  uint64_t       word64;
  uint16_t       word16;

  sum     = 0ULL;
  count   = kPayloadLen;
  kpBytes = (const uint8_t*)kpPayload;

  /* Sum the 12-byte IPv4 pseudo-header */
  sum += (uint64_t)(kSrcIP & 0xFFFFU) + (uint64_t)(kSrcIP >> 16);
  sum += (uint64_t)(kDstIP & 0xFFFFU) + (uint64_t)(kDstIP >> 16);
  sum += (uint64_t)HTONS((uint16_t)kProtocol);
  sum += (uint64_t)HTONS(kPayloadLen);

  /* Process 8 bytes per iteration with end-around carry */
  while (count >= sizeof(uint64_t))
  {
    memcpy(&word64, kpBytes, sizeof(uint64_t));
    sum += word64;
    if (sum < word64)
    {
      ++sum;
    }
    kpBytes += sizeof(uint64_t);
    count   -= sizeof(uint64_t);
  }

  /* Process remaining 16-bit words */
  while (count >= sizeof(uint16_t))
  {
    memcpy(&word16, kpBytes, sizeof(uint16_t));
    sum += word16;
    if (sum < word16)
    {
      ++sum;
    }
    kpBytes += sizeof(uint16_t);
    count   -= sizeof(uint16_t);
  }

  /* Process trailing odd byte */
  if (count == 1U)
  {
    sum += *kpBytes;
    if (sum < *kpBytes)
    {
      ++sum;
    }
  }

  return _FoldChecksum64(sum);
}
/************************************ EOF *************************************/