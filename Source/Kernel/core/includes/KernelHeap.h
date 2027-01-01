/*******************************************************************************
 * @file KernelHeap.h
 *
 * @see KernelHeap.c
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

#ifndef CORE_KHEAP_H_
#define CORE_KHEAP_H_

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
#include <stdint.h>
#include <stddef.h>
#include <Critical.h>
#include <KernelError.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Number of free-list size bins. */
#define KHEAP_NUM_BINS 25U
/** @brief Maximum allocation size. */
#define KHEAP_MAX_ALLOC_SIZE 0x2000000ULL

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines the information for a process heap. */
typedef struct
{
  /** @brief Linked list of mapped heap arenas. */
  void* pFirstArena;
  /** @brief Free block lists indexed by size class. */
  void* pFreeBins[KHEAP_NUM_BINS];

  /** @brief Quantity of free memory in the kernel's heap. */
  size_t memFree;
  /** @brief Quantity of used memory in the kernel's heap. */
  size_t memUsed;
  /** @brief Quantity of metadata memory in the heap. */
  size_t memMeta;

  /** @brief Tells if the heap can dynamically map new arenas. */
  bool canExpand;
  /** @brief Re-entrancy guard while requesting pages from VMM. */
  bool isExpanding;

  /** @brief Kernel's heap spinlock. */
  T_Spinlock lock;
} S_KernelHeap;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/* None */

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
/**
 * @brief Initializes the kernel's heap.
 *
 * @details Setups kernel heap management. It will also allign kernel heap start
 * and initialize the basic heap parameters such as its size.
 */
void KernelHeapInit(void);

/**
 * @brief Enables dynamic heap expansion via the kernel memory manager.
 *
 * @details Must be called once the kernel memory manager is initialized and
 * ready to serve MemoryKernelAllocate requests.
 */
void KernelHeapEnableExpansion(void);

/**
 * @brief Create a Process Heap for the provided process.
 *
 * @details Create a Process Heap for the provided process. This will initialize
 * the heap and allocate it from free memory. The heap will be mapped to the
 * process address space.
 *
 * @param ppHeap[out] The process heap pointer.
 *
 * @return The success or error status is returned.
 */
E_Return CreateProcessHeap(S_KernelHeap** ppHeap);

/**
 * @brief Destroys a process heap.
 *
 * @details Destroys a process heap. This will release the allocated memory
 * back to the kernel space.
 *
 * @param[in, out] pHeap The heap to destroy.
 */
void DestroyProcessHeap(S_KernelHeap* pHeap);

/**
 * @brief Allocate memory from the heap that cannot be freed.
 *
 * @details Allocate a chunk of memory form the kernel heap and returns the
 * start address of the chunk. The allocated memory cannot be freed.
 *
 * @param[in] kSize The number of byte to allocate.
 *
 * @return A pointer to the start address of the allocated memory is returned.
 */
void* KMallocNoFree(const size_t kSize);

/**
 * @brief Allocate memory from the kernel heap.
 *
 * @details Allocate a chunk of memory form the kernel heap and returns the
 * start address of the chunk.
 *
 * @param[in] kSize The number of byte to allocate.
 *
 * @return A pointer to the start address of the allocated memory is returned.
 */
void* KMalloc(const size_t kSize);

/**
 * @brief Free allocated memory from the kernel heap.
 *
 * @details Releases allocated memory. If the pointer is NULL or has not been
 * allocated previously from the heap, nothing is done.
 *
 * @param[in, out] ptr The start address of the memory area to free.
 */
void KFree(void* ptr);

/**
 * @brief Allocate memory from the user heap.
 *
 * @details Allocate a chunk of memory form the user heap and returns the
 * start address of the chunk.
 *
 * @param[in] kSize The number of byte to allocate.
 * @param[in] pHeap The heap to use for the allocation. Can be set to NULL if
 * the current process heap is to be used.
 *
 * @return A pointer to the start address of the allocated memory is returned.
 */
void* KMallocUser(const size_t kSize,  S_KernelHeap* pHeap);

/**
 * @brief Free allocated memory from the user heap.
 *
 * @details Releases allocated memory. If the pointer is NULL or has not been
 * allocated previously from the heap, nothing is done.
 *
 * @param[in, out] ptr The start address of the memory area to free.
 * @param[in] pHeap The heap to use for the allocation. Can be set to NULL if
 * the current process heap is to be used.
 */
void KFreeUser(void* ptr, S_KernelHeap* pHeap);

#endif /* #ifndef CORE_KHEAP_H_ */

/************************************ EOF *************************************/