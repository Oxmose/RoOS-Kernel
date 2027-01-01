/*******************************************************************************
 * @file KernelHeap.c
 *
 * @see KernelHeap.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 28/06/2026
 *
 * @version 2.0
 *
 * @brief Kernel's heap allocator.
 *
 * @details Kernel's heap allocator. Allow to dynamically allocate and dealocate
 * memory on the kernel's heap.
 *
 * @warning This allocator is not suited to allocate memory for the process, you
 * should only use it for the kernel.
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
#include <string.h>
#include <stddef.h>
#include <Memory.h>
#include <stdbool.h>
#include <Critical.h>
#include <CtrlBlock.h>
#include <Scheduler.h>
#include <KernelError.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <KernelHeap.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Module name */
#define MODULE_NAME "KHEAP"

/** @brief Memory chunk alignement. */
#define KHEAP_ALIGN 16ULL
/** @brief Minimum block size. */
#define KHEAP_MIN_BLOCK_SIZE 32ULL

/** @brief Default size for dynamically mapped arenas (256 KB). */
#define KHEAP_ARENA_GROW_SIZE 0x40000ULL

/** @brief Magic numbers for the heap block: used */
#define KHEAP_MAGIC_USED 0x5553U
/** @brief Magic numbers for the heap block: free */
#define KHEAP_MAGIC_FREE 0x4652U

/** @brief Flags for the heap block: None */
#define KHEAP_FLAG_NONE 0x00U
/** @brief Flags for the heap block: Used */
#define KHEAP_FLAG_USED 0x01U
/** @brief Flags for the heap block: Previous block used */
#define KHEAP_FLAG_PREV_USED 0x02U


/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines the information for a kernel heap. */
typedef struct
{
  /** @brief Magic number for the heap block. */
  uint16_t magic;
  /** @brief Flags for the heap block. */
  uint16_t flags;
  /** @brief Size of the heap block. */
  uint32_t size;
} S_HeapBlock;

/** @brief Defines the information for a free heap block. */
typedef struct S_HeapFreeBlock
{
  /** @brief Pointer to the next free block in the free list. */
  struct S_HeapFreeBlock* pNext;
  /** @brief Pointer to the previous free block in the free list. */
  struct S_HeapFreeBlock* pPrev;
} S_HeapFreeBlock;

typedef struct S_HeapArena
{
  /** @brief Pointer to the next arena in the list. */
  struct S_HeapArena* pNext;
  /** @brief Size of the arena. */
  size_t size;
} S_HeapArena;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/**
 * @brief Assert macro used by the driver manager to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the driver manager to ensure correctness of
 * execution. Due to the critical nature of the driver manager, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 * @param[in] IS_PROCESS Tells if the panic comes form a process.
 */
#define KHEAP_ASSERT(COND, MSG, ERROR, IS_PROCESS) {    \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, IS_PROCESS);  \
  }                                                     \
}
/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Get the bin index for inserting a free block of the given size.
 *
 * @details Get the bin index for inserting a free block of the given size.
 * The bin index is used to determine which free list to insert the block into.
 *
 * @param[in] kSize The size of the free block.
 *
 * @return The bin index for inserting the free block.
 */
static inline uint32_t _GetInsertBin(const size_t kSize);

/**
 * @brief Get the bin index for searching a free block of the given size.
 *
 * @details Get the bin index for searching a free block of the given size.
 * The bin index is used to determine which free list to search for a suitable
 * block.
 *
 * @param[in] kReqSize The requested size of the free block.
 *
 * @return The bin index for searching the free block.
 */
static inline uint32_t _GetSearchBin(const size_t kReqSize);

/**
 * @brief Write the footer for a free block.
 *
 * @details Write the footer for a free block. The footer is used to store the
 * size of the block and is located at the end of the block.
 *
 * @param[in] pBlock Pointer to the free block.
 */
static inline void _WriteFreeFooter(S_HeapBlock* pBlock);

/**
 * @brief Insert a free block into the appropriate free list.
 *
 * @details Insert a free block into the appropriate free list based on its size.
 * The block is inserted at the head of the list for its size class.
 *
 * @param[in] pBlock Pointer to the free block to insert.
 * @param[in] pHeap Pointer to the kernel heap.
 */
static void _InsertFreeBlock(S_HeapBlock* pBlock, S_KernelHeap* pHeap);

/**
 * @brief Remove a free block from the appropriate free list.
 *
 * @details Remove a free block from the appropriate free list based on its size.
 * The block is removed from the list and its pointers are updated accordingly.
 *
 * @param[in] pBlock Pointer to the free block to remove.
 * @param[in] pHeap Pointer to the kernel heap.
 */
static void _RemoveFreeBlock(S_HeapBlock* pBlock, S_KernelHeap* pHeap);

/**
 * @brief Add a new arena to the kernel heap.
 *
 * @details Add a new arena to the kernel heap. The arena is added to the list
 * of arenas and its size is updated in the heap structure.
 *
 * @param[in] kArenaStart The start address of the new arena.
 * @param[in] kArenaSize The size of the new arena.
 * @param[in] pHeap Pointer to the kernel heap.
 */
static void _AddArena(const uintptr_t kArenaStart,
                      const size_t    kArenaSize,
                      S_KernelHeap*   pHeap);

/**
 * @brief Allocate memory from the kernel heap.
 *
 * @details Allocate a chunk of memory from the kernel heap and return the
 * start address of the chunk. The allocated memory can be freed later.
 *
 * @param[in] kSize The number of bytes to allocate.
 * @param[in] pHeap Pointer to the kernel heap.
 *
 * @return A pointer to the start address of the allocated memory is returned.
 */
static void* _HeapAlloc(const size_t kSize, S_KernelHeap* pHeap);

/**
 * @brief Free allocated memory from the kernel heap.
 *
 * @details Release allocated memory. If the pointer is NULL or has not been
 * allocated previously from the heap, nothing is done.
 *
 * @param[in, out] ptr The start address of the memory area to free.
 * @param[in] pHeap Pointer to the kernel heap.
 */
static void _HeapFree(void* ptr, S_KernelHeap* pHeap);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Start address of the kernel's heap. */
extern uint8_t _KERNEL_HEAP_BASE[];
/** @brief End address of the kernel's heap. */
extern uint8_t _KERNEL_HEAP_SIZE;
/** @brief Start address of the kernel's non free heap. */
extern uint8_t _KERNEL_NON_FREE_HEAP_BASE[];
/** @brief End address of the kernel's non free heap. */
extern uint8_t _KERNEL_NON_FREE_HEAP_SIZE;

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Kernel's heap. */
static S_KernelHeap sKernelHeap;
/** @brief Stores the head pointer of the non-free heap. */
static uintptr_t sNonFreeHeapHead;
/** @brief Stores the end pointer of the non-free heap. */
static uintptr_t sNonFreeHeapEnd;
/** @brief Non free Heap lock */
static T_Spinlock sLock;

/**
 * @brief 25 block size classes (powers of two + 96 & 192).
 *        Bin 0 = 32B block (16B-24B payload) up to Bin 24 = 32MB + 16B block.
 */
static const size_t kBinSizes[KHEAP_NUM_BINS] =
{
  32ULL,        48ULL,        64ULL,        96ULL,
  128ULL,       192ULL,       256ULL,       512ULL,
  1024ULL,      2048ULL,      4096ULL,      8192ULL,
  16384ULL,     32768ULL,     65536ULL,     131072ULL,
  262144ULL,    524288ULL,    1048576ULL,   2097152ULL,
  4194304ULL,   8388608ULL,   16777216ULL,  33554432ULL,
  33554448ULL
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static inline uint32_t _GetInsertBin(const size_t kSize)
{
  uint32_t index;

  if (kSize < 48ULL)
  {
    return 0;
  }
  if (kSize < 64ULL)
  {
    return 1;
  }
  if (kSize < 96ULL)
  {
    return 2;
  }
  if (kSize < 128ULL)
  {
    return 3;
  }
  if (kSize < 192ULL)
  {
    return 4;
  }
  if (kSize < 256ULL)
  {
    return 5;
  }
  if (kSize >= kBinSizes[KHEAP_NUM_BINS - 1U])
  {
    return KHEAP_NUM_BINS - 1U;
  }

  /** Calculate the bin index for larger block sizes. */
  index = CPUGetLastBitToOne((uint64_t)kSize) - 2U;
  if (index >= KHEAP_NUM_BINS)
  {
    index = KHEAP_NUM_BINS - 1U;
  }

  return index;
}

static inline uint32_t _GetSearchBin(const size_t kReqSize)
{
  uint32_t bin;

  bin = _GetInsertBin(kReqSize);
  if (kReqSize > kBinSizes[bin] && (bin + 1U) < KHEAP_NUM_BINS)
  {
    ++bin;
  }

  return bin;
}

static inline void _WriteFreeFooter(S_HeapBlock* pBlock)
{
  size_t* pFooter;

  pFooter  = (size_t*)((uint8_t*)pBlock + pBlock->size - sizeof(size_t));
  *pFooter = (size_t)pBlock->size;
}

static void _InsertFreeBlock(S_HeapBlock* pBlock, S_KernelHeap* pHeap)
{
  uint32_t         bin;
  S_HeapFreeBlock* pFreeBlock;
  S_HeapFreeBlock* pNextFreeBlock;

  /* Find the bin for the free block */
  bin = _GetInsertBin(pBlock->size);
  pFreeBlock = (S_HeapFreeBlock*)((uint8_t*)pBlock + sizeof(S_HeapBlock));
  pNextFreeBlock = (S_HeapFreeBlock*)pHeap->pFreeBins[bin];

  /* Setuup the free block */
  pBlock->magic = KHEAP_MAGIC_FREE;
  pBlock->flags &= ~KHEAP_FLAG_USED;
  _WriteFreeFooter(pBlock);

  pFreeBlock->pNext = pNextFreeBlock;
  pFreeBlock->pPrev = NULL;

  if (pNextFreeBlock != NULL)
  {
    pNextFreeBlock->pPrev = pFreeBlock;
  }

  pHeap->pFreeBins[bin] = pFreeBlock;
  pHeap->memFree += pBlock->size - sizeof(S_HeapBlock);
}

static void _RemoveFreeBlock(S_HeapBlock* pBlock, S_KernelHeap* pHeap)
{
  uint32_t         bin;
  S_HeapFreeBlock* pFreeBlock;
  S_HeapFreeBlock* pNextFreeBlock;
  S_HeapFreeBlock* pPrevFreeBlock;

  /* Find the bin for the free block */
  bin = _GetInsertBin(pBlock->size);
  pFreeBlock = (S_HeapFreeBlock*)((uint8_t*)pBlock + sizeof(S_HeapBlock));
  pNextFreeBlock = pFreeBlock->pNext;
  pPrevFreeBlock = pFreeBlock->pPrev;

  if (pPrevFreeBlock != NULL)
  {
    pPrevFreeBlock->pNext = pNextFreeBlock;
  }
  else
  {
    pHeap->pFreeBins[bin] = pNextFreeBlock;
  }

  if (pNextFreeBlock != NULL)
  {
    pNextFreeBlock->pPrev = pPrevFreeBlock;
  }

  pHeap->memFree -= pBlock->size - sizeof(S_HeapBlock);
}

static void _AddArena(const uintptr_t kArenaStart,
                      const size_t    kArenaSize,
                      S_KernelHeap*   pHeap)
{
  uintptr_t    alignedStart;
  uintptr_t    alignedEnd;
  S_HeapArena* pArena;
  S_HeapBlock* pHeadSentinel;
  S_HeapBlock* pFirstFree;
  S_HeapBlock* pTailSentinel;
  size_t       usableBytes;

  /* Align the start address */
  alignedStart = ALIGN_UP(kArenaStart, KHEAP_ALIGN);
  alignedEnd   = (kArenaStart + kArenaSize) & ~(KHEAP_ALIGN - 1ULL);

  KHEAP_ASSERT(alignedEnd > alignedStart &&
               (alignedEnd - alignedStart) >=
               (sizeof(S_HeapArena) + (2ULL * sizeof(S_HeapBlock)) + KHEAP_MIN_BLOCK_SIZE),
               "Heap arena too small.",
               ERR_INVALID_PARAMETER,
               pHeap != &sKernelHeap);

  /* Setup the arena */
  pArena             = (S_HeapArena*)alignedStart;
  pArena->size       = kArenaSize;
  pArena->pNext      = (S_HeapArena*)pHeap->pFirstArena;
  pHeap->pFirstArena = pArena;

  pHeadSentinel = (S_HeapBlock*)((uint8_t*)pArena + sizeof(S_HeapArena));
  pTailSentinel = (S_HeapBlock*)(alignedEnd - sizeof(S_HeapBlock));
  pFirstFree    = (S_HeapBlock*)((uint8_t*)pHeadSentinel + sizeof(S_HeapBlock));

  pHeadSentinel->magic = KHEAP_MAGIC_USED;
  pHeadSentinel->flags = KHEAP_FLAG_USED | KHEAP_FLAG_PREV_USED;
  pHeadSentinel->size  = (uint32_t)sizeof(S_HeapBlock);

  pTailSentinel->magic = KHEAP_MAGIC_USED;
  pTailSentinel->flags = KHEAP_FLAG_USED;
  pTailSentinel->size  = (uint32_t)sizeof(S_HeapBlock);

  pFirstFree->magic = KHEAP_MAGIC_FREE;
  pFirstFree->flags = KHEAP_FLAG_PREV_USED;
  usableBytes       = (uintptr_t)pTailSentinel - (uintptr_t)pFirstFree;
  pFirstFree->size  = (uint32_t)usableBytes;

  pHeap->memMeta += sizeof(S_HeapArena) + (sizeof(S_HeapBlock) * 3ULL);

  _InsertFreeBlock(pFirstFree, pHeap);
}

static void* _HeapAlloc(const size_t kSize, S_KernelHeap* pHeap)
{
  uint32_t         bin;
  uint32_t         insertBin;
  size_t           blockSize;
  uint32_t         intState;
  void*            allocated;
  uint8_t          retry;
  S_HeapBlock*     pBlock;
  S_HeapBlock*     pCandidate;
  S_HeapBlock*     pRemainder;
  S_HeapBlock*     pNextBlock;
  S_HeapFreeBlock* pNode;
  E_Return         err;
  size_t           remSize;
  size_t           overhead;
  size_t           expandSize;
  size_t           targetBlockSize;
  void*            pNewRegion;

  /* Check the allocation size */
  if (kSize == 0 || kSize > KHEAP_MAX_ALLOC_SIZE)
  {
    return NULL;
  }

  /* Get the block size */
  blockSize = ALIGN_UP(kSize + sizeof(S_HeapBlock), KHEAP_ALIGN);
  if (blockSize < KHEAP_MIN_BLOCK_SIZE)
  {
    blockSize = KHEAP_MIN_BLOCK_SIZE;
  }

  allocated = NULL;
  pBlock = NULL;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pHeap->lock);

  for (retry = 0; retry < 2U; ++retry)
  {
    /* First check the exact insert bin in case a sufficiently large block exists */
    insertBin = _GetInsertBin(blockSize);
    pNode = (S_HeapFreeBlock*)pHeap->pFreeBins[insertBin];
    while (pNode != NULL)
    {
      pCandidate = (S_HeapBlock*)((uint8_t*)pNode - sizeof(S_HeapBlock));
      if (pCandidate->size >= blockSize)
      {
        pBlock = pCandidate;
        break;
      }
      pNode = pNode->pNext;
    }

    if (pBlock != NULL)
    {
      break;
    }

    /* Get the bin for the request */
    bin = _GetSearchBin(blockSize);
    if (bin <= insertBin && (bin + 1U) < KHEAP_NUM_BINS)
    {
      bin = insertBin + 1U;
    }

    for (; bin < KHEAP_NUM_BINS; ++bin)
    {
      pNode = (S_HeapFreeBlock*)pHeap->pFreeBins[bin];
      if (bin < KHEAP_NUM_BINS - 1U)
      {
        if (pNode != NULL)
        {
          pBlock = (S_HeapBlock*)((uint8_t*)pNode - sizeof(S_HeapBlock));
          break;
        }
      }
      else
      {
        while (pNode != NULL)
        {
          pCandidate = (S_HeapBlock*)((uint8_t*)pNode - sizeof(S_HeapBlock));
          if (pCandidate->size >= blockSize)
          {
            pBlock = pCandidate;
            break;
          }
          pNode = pNode->pNext;
        }

        if (pBlock != NULL)
        {
          break;
        }
      }
    }

    if (pBlock != NULL)
    {
      break;
    }

    /* Check if we should expand */
    if (retry == 0 && pHeap->canExpand == true && pHeap->isExpanding == false)
    {
      bin = _GetSearchBin(blockSize);
      targetBlockSize = blockSize;
      if (bin < (KHEAP_NUM_BINS - 1U) && kBinSizes[bin] > targetBlockSize)
      {
        targetBlockSize = kBinSizes[bin];
      }

      /* Get the expand block size */
      overhead = sizeof(S_HeapArena) + (3ULL * sizeof(S_HeapBlock)) + KHEAP_ALIGN;
      expandSize = overhead + targetBlockSize;

      if (expandSize < KHEAP_ARENA_GROW_SIZE)
      {
        expandSize = KHEAP_ARENA_GROW_SIZE;
      }
      /* Align the expand block */
      expandSize = ALIGN_UP(expandSize, KERNEL_PAGE_SIZE);

      /* Set as expanding an release the lock */
      pHeap->isExpanding = true;
      SpinlockReleaseISR(&pHeap->lock);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);

      /* Allocate the memory */
      pNewRegion = MemoryKernelAllocate(expandSize,
                                        MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL,
                                        &err);

      KERNEL_ENTER_CRITICAL_LOCAL(intState);
      SpinlockAcquireISR(&pHeap->lock);

      pHeap->isExpanding = false;

      /* Add new arena */
      if (err == NO_ERROR)
      {
        _AddArena((uintptr_t)pNewRegion, expandSize, pHeap);
      }
      else
      {
        break;
      }
    }
    else if (retry == 0 && pHeap->isExpanding == true)
    {
      while (pHeap->isExpanding == true)
      {
        SpinlockReleaseISR(&pHeap->lock);
        KERNEL_EXIT_CRITICAL_LOCAL(intState);
        CPUPause();
        KERNEL_ENTER_CRITICAL_LOCAL(intState);
        SpinlockAcquireISR(&pHeap->lock);
      }
    }
    else
    {
      break;
    }
  }

  /* We found an available block */
  if (pBlock != NULL)
  {
    KHEAP_ASSERT(pBlock->magic == KHEAP_MAGIC_FREE,
                 "Corrupted heap block.",
                 ERR_INVALID_VALUE,
                 pHeap != &sKernelHeap);

    /* Get the block */
    _RemoveFreeBlock(pBlock, pHeap);

    /* Update the block */
    remSize = pBlock->size - blockSize;
    if (remSize >= KHEAP_MIN_BLOCK_SIZE)
    {
      pRemainder = (S_HeapBlock*)((uint8_t*)pBlock + blockSize);
      pRemainder->size = (uint32_t)remSize;
      pRemainder->flags = KHEAP_FLAG_PREV_USED;

      pBlock->size = (uint32_t)blockSize;

      /* Insert the fragmented block */
      pHeap->memMeta += sizeof(S_HeapBlock);
      _InsertFreeBlock(pRemainder, pHeap);
    }
    else
    {
      /* Just take the whole block and mark the next as prev used */
      pNextBlock = (S_HeapBlock*)((uint8_t*)pBlock + pBlock->size);
      pNextBlock->flags |= KHEAP_FLAG_PREV_USED;
    }

    /* Update the used block */
    pBlock->flags |= KHEAP_FLAG_USED;
    pBlock->magic = KHEAP_MAGIC_USED;
    pHeap->memUsed += ((size_t)pBlock->size - sizeof(S_HeapBlock));

    allocated = (uint8_t*)pBlock + sizeof(S_HeapBlock);
  }


  SpinlockReleaseISR(&pHeap->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return allocated;
}

static void _HeapFree(void* ptr, S_KernelHeap* pHeap)
{
  S_HeapBlock* pBlock;
  S_HeapBlock* pNext;
  S_HeapBlock* pPrev;
  size_t       prevSize;
  uint32_t     intState;

  if (ptr == NULL)
  {
    return;
  }

  KHEAP_ASSERT((((uintptr_t)ptr) & (KHEAP_ALIGN - 1ULL)) == 0ULL,
               "Invalid free unaligned memory.",
               ERR_INVALID_PARAMETER,
               pHeap != &sKernelHeap);

  pBlock = ((S_HeapBlock*)((uint8_t*)ptr - sizeof(S_HeapBlock)));

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pHeap->lock);

  KHEAP_ASSERT(pBlock->magic == KHEAP_MAGIC_USED,
               "Invalid free corrupted or non allocated memory.",
               ERR_INVALID_VALUE,
               pHeap != &sKernelHeap);

  /* Update memory usage and merge blocks */
  pHeap->memUsed -= ((size_t)pBlock->size - sizeof(S_HeapBlock));
  pNext = (S_HeapBlock*)((uint8_t*)pBlock + pBlock->size);
  if ((pNext->flags & KHEAP_FLAG_USED) == 0U)
  {
    KHEAP_ASSERT(pNext->magic == KHEAP_MAGIC_FREE,
                 "Corrupted heap block.",
                 ERR_INVALID_VALUE,
                 pHeap != &sKernelHeap);

    /* Perform the merge */
    _RemoveFreeBlock(pNext, pHeap);
    pBlock->size += pNext->size;
    pHeap->memMeta -= sizeof(S_HeapBlock);
  }
  if ((pBlock->flags & KHEAP_FLAG_PREV_USED) == 0U)
  {
    prevSize = *(const size_t*)((const uint8_t*)pBlock - sizeof(size_t));
    pPrev    = (S_HeapBlock*)((uint8_t*)pBlock - prevSize);

    KHEAP_ASSERT(pPrev->magic == KHEAP_MAGIC_FREE &&
                 (size_t)pPrev->size == prevSize,
                 "Corrupted heap block.",
                 ERR_INVALID_VALUE,
                 pHeap != &sKernelHeap);

    /* Perform the merge */
    _RemoveFreeBlock(pPrev, pHeap);
    pPrev->size += pBlock->size;
    pBlock = pPrev;
    pHeap->memMeta -= sizeof(S_HeapBlock);
  }

  /* Insert the new block */
  pNext = (S_HeapBlock*)((uint8_t*)pBlock + pBlock->size);
  pNext->flags &= ~KHEAP_FLAG_PREV_USED;

  _InsertFreeBlock(pBlock, pHeap);

  SpinlockReleaseISR(&pHeap->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void KernelHeapInit(void)
{
  /* Initialize the no-free pools */
  sNonFreeHeapHead = (uintptr_t)_KERNEL_NON_FREE_HEAP_BASE;
  sNonFreeHeapEnd  = sNonFreeHeapHead + (uintptr_t)&_KERNEL_NON_FREE_HEAP_SIZE;
  SPINLOCK_INIT(sLock);

  /* Initialize the kernel heap */
  memset(&sKernelHeap, 0, sizeof(S_KernelHeap));
  sKernelHeap.pFirstArena = NULL;
  sKernelHeap.memFree    = 0;
  sKernelHeap.memUsed    = 0;
  sKernelHeap.memMeta    = 0;
  sKernelHeap.canExpand   = false;
  sKernelHeap.isExpanding = false;
  SPINLOCK_INIT(sKernelHeap.lock);

  /* Add the initial heap arena */
  _AddArena((uintptr_t)_KERNEL_HEAP_BASE,
            (size_t)&_KERNEL_HEAP_SIZE,
            &sKernelHeap);
}

void KernelHeapEnableExpansion(void)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sKernelHeap.lock);

  sKernelHeap.canExpand = true;

  SpinlockReleaseISR(&sKernelHeap.lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

E_Return CreateProcessHeap(S_KernelHeap** ppHeap)
{
  E_Return      error;
  uintptr_t     baseAddr;
  uintptr_t     arenaStart;
  S_KernelHeap* pHeap;
  size_t        headerBytes;
  size_t        initialArenaBytes;

  headerBytes = ALIGN_UP(sizeof(S_KernelHeap), KHEAP_ALIGN);
  if (KERNEL_PROCESS_HEAP_SIZE <=
      (headerBytes + sizeof(S_HeapArena) + (2ULL * sizeof(S_HeapBlock)) + KHEAP_MIN_BLOCK_SIZE))
  {
    return ERR_INVALID_PARAMETER;
  }

  /* Map the initial process heap region in kernel space */
  baseAddr = (uintptr_t)MemoryKernelAllocate(KERNEL_PROCESS_HEAP_SIZE,
                                             MEMMGR_MAP_RW | MEMMGR_MAP_KERNEL,
                                             &error);
  if (error != NO_ERROR)
  {
    return error;
  }

  /* Place S_KernelHeap descriptor at the start of the mapped region */
  pHeap = (S_KernelHeap*)baseAddr;
  memset(pHeap, 0, sizeof(S_KernelHeap));

  pHeap->canExpand   = true;
  pHeap->isExpanding = false;
  SPINLOCK_INIT(pHeap->lock);

  /* Remaining space in the initial mapping becomes Arena 0 */
  arenaStart        = baseAddr + headerBytes;
  initialArenaBytes = KERNEL_PROCESS_HEAP_SIZE - headerBytes;
  _AddArena(arenaStart, initialArenaBytes, pHeap);

  *ppHeap = pHeap;

  return NO_ERROR;
}


void DestroyProcessHeap(S_KernelHeap* pHeap)
{
  E_Return     error;
  S_HeapArena* pArena;
  S_HeapArena* pNextArena;
  uintptr_t    heapBase;
  uintptr_t    heapInitialEnd;

  heapBase       = (uintptr_t)pHeap;
  heapInitialEnd = heapBase + KERNEL_PROCESS_HEAP_SIZE;

  /* Walk all arenas and free any dynamically expanded arenas first */
  pArena = (S_HeapArena*)pHeap->pFirstArena;
  while (pArena != NULL)
  {
    pNextArena = pArena->pNext;

    /* Arena 0 lives inside [heapBase, heapInitialEnd) and is freed with pHeap below */
    if ((uintptr_t)pArena < heapBase || (uintptr_t)pArena >= heapInitialEnd)
    {
      error = MemoryKernelFree(pArena, pArena->size);
      KHEAP_ASSERT(error == NO_ERROR,
                   "Failed to unmap expanded process heap arena.",
                   error,
                   false);
    }

    pArena = pNextArena;
  }

  /* Finally unmap the initial region containing S_KernelHeap + Arena 0 */
  error = MemoryKernelFree(pHeap, KERNEL_PROCESS_HEAP_SIZE);
  KHEAP_ASSERT(error == NO_ERROR,
               "Failed to unmap initial process heap.",
               error,
               false);
}

void* KMallocNoFree(const size_t kSize)
{
  void*     allocated;
  uintptr_t allocAlign;
  uint32_t  intState;

  if (kSize == 0 || kSize > KHEAP_MAX_ALLOC_SIZE)
  {
    return NULL;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sLock);

  allocAlign = ALIGN_UP(sNonFreeHeapHead, KHEAP_ALIGN);
  if (allocAlign <= sNonFreeHeapEnd && kSize <= (sNonFreeHeapEnd - allocAlign))
  {
    allocated = (void*)allocAlign;
    sNonFreeHeapHead = kSize + allocAlign;
  }
  else
  {
    allocated = NULL;
  }

  SpinlockReleaseISR(&sLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return allocated;
}

void* KMalloc(const size_t kSize)
{
  return _HeapAlloc(kSize, &sKernelHeap);
}

void KFree(void* ptr)
{
  _HeapFree(ptr, &sKernelHeap);
}

void* KMallocUser(const size_t kSize, S_KernelHeap* pHeap)
{
  /* Get the current process heap if none is specified */
  if (pHeap == NULL)
  {
    pHeap = GetCurrentProcess()->pHeap;
  }

  return _HeapAlloc(kSize, pHeap);
}

void KFreeUser(void* ptr, S_KernelHeap* pHeap)
{
  /* Get the current process heap if none is specified */
  if (pHeap == NULL)
  {
    pHeap = GetCurrentProcess()->pHeap;
  }

  _HeapFree(ptr, pHeap);
}

/************************************ EOF *************************************/