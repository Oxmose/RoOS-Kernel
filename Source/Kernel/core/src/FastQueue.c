/*******************************************************************************
 * @file FastQueue.c
 *
 * @see FastQueue.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 27/05/2023
 *
 * @version 1.5
 *
 * @brief Fast, race condition free queues.
 *
 * @details Fast, race condition free queues. Those queues can be read and
 * written without race condition at the same time and without using locks.
 * Those queues can only have one reader and one writer.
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
#include <KernelHeap.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <FastQueue.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "FQUEUE"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the kernel queues to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the kernel queues to ensure correctness of
 * execution. Due to the critical nature of the kernel queues, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define FQUEUE_ASSERT(COND, MSG, ERROR) {                \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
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
S_FastQueue* FQueueCreate(const size_t kElementCount, const size_t kElementSize)
{
  S_FastQueue* pNewQueue;
  size_t       maxSize;
  size_t       bufferBytes;

  FQUEUE_ASSERT(kElementCount >= 1U && kElementCount < SIZE_MAX,
                "Invalid element count for FastQueue",
                ERR_INVALID_PARAMETER);

  FQUEUE_ASSERT(kElementSize >= 1U,
                "Invalid element size for FastQueue",
                ERR_INVALID_PARAMETER);

  maxSize = kElementCount + 1U;

  FQUEUE_ASSERT((maxSize & (maxSize - 1U)) == 0U,
                "FAST Queues must have a size of 2^n - 1",
                ERR_INVALID_PARAMETER);
  FQUEUE_ASSERT(maxSize <= (SIZE_MAX / kElementSize),
                "FastQueue buffer size overflow",
                ERR_INVALID_PARAMETER);

  bufferBytes = maxSize * kElementSize;

  /* Create new queue */
  pNewQueue = KMalloc(sizeof(S_FastQueue));
  if (pNewQueue == NULL)
  {
    return NULL;
  }

  pNewQueue->pBuffer = KMalloc(bufferBytes);
  if (pNewQueue->pBuffer == NULL)
  {
    KFree(pNewQueue);
    return NULL;
  }

  /* Init the structure */
  pNewQueue->head        = 0U;
  pNewQueue->tail        = 0U;
  pNewQueue->maxSize     = maxSize;
  pNewQueue->elementSize = kElementSize;

  return pNewQueue;
}

void FQueueDestroy(S_FastQueue* pQueue)
{
  FQUEUE_ASSERT(pQueue != NULL,
                "Tried to delete a NULL queue",
                ERR_INVALID_PARAMETER);

  /* Free the memory */
  KFree(pQueue->pBuffer);
  KFree(pQueue);
}

void FQueuePush(S_FastQueue* pQueue, const void* kpData)
{
  size_t nextIdx;
  size_t head;
  size_t tail;

  head = pQueue->head;
  tail = pQueue->tail;
  CPUMemoryFenceAcquire();

  /* Get the next write index */
  nextIdx = (head + 1U) & (pQueue->maxSize - 1U);

  FQUEUE_ASSERT(nextIdx != tail, "Full Fast Queue", ERR_UNAUTHORIZED_ACTION);

  /* Copy the data */
  memcpy((uint8_t*)pQueue->pBuffer + (head * pQueue->elementSize),
         kpData,
         pQueue->elementSize);

  /* Ensure the copy is made and update the write index */
  CPUMemoryFenceRelease();
  pQueue->head = nextIdx;
}

bool FQueuePop(S_FastQueue* pQueue, void* pData)
{
  bool   available;
  size_t head;
  size_t tail;

  tail = pQueue->tail;
  head = pQueue->head;

  /* Check if available */
  if (tail != head)
  {
    /* Pair with producer's release fence before reading slot */
    CPUMemoryFenceAcquire();

    /* Copy the data */
    memcpy(pData,
           (const uint8_t*)pQueue->pBuffer + (tail * pQueue->elementSize),
           pQueue->elementSize);

    /* Ensure slot read completes before publishing updated tail */
    CPUMemoryFenceRelease();

    /* Get the next read index */
    pQueue->tail = (tail + 1U) & (pQueue->maxSize - 1U);

    available = true;
  }
  else
  {
    available = false;
  }

  return available;
}

/************************************ EOF *************************************/