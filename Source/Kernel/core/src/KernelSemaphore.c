/*******************************************************************************
 * @file KernelSemaphore.c
 *
 * @see KernelSemaphore.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 17/08/2026
 *
 * @version 4.0
 *
 * @brief Kernel semaphore synchronization primitive.
 *
 * @details Kernel's semaphore API. This module implements the semaphore
 * management. The semaphore are used to synchronyse the threads. The semaphore
 * waiting list is a FIFO with no regards of the waiting threads priority.
 *
 * @warning Semaphores can only be used when the current system is running and
 * the scheduler initialized.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <stdint.h>
#include <Critical.h>
#include <CtrlBlock.h>
#include <Scheduler.h>
#include <KernelQueue.h>
#include <KernelError.h>
#include <TimerManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <KernelSemaphore.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "KSEMAPHORE"

/** @brief Defines the maximal semaphore wake value */
#define SEMAPHORE_MAX_LEVEL 0x7FFFFFFF

/** @brief Mask of all valid low-16-bit semaphore flags. */
#define KSEMAPHORE_VALID_FLAGS_MASK (KSEMAPHORE_FLAG_QUEUING_FIFO | \
                                     KSEMAPHORE_FLAG_QUEUING_PRIO | \
                                     KSEMAPHORE_FLAG_BINARY)

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Semaphore metadata structure. */
typedef struct
{
  /** @brief Pointer to the thread node in the waiting list */
  S_KernelQueueNode* pThreadNode;
  /** @brief Pointer to the semaphore */
  S_KernelSemaphore* pSemaphore;
  /** @brief Flag indicating if the thread timed out */
  bool timedOut;
  /** @brief Flag indicating if the timeout handler has finished executing */
  volatile bool handlerDone;
} S_SemaphoreMetadata;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Timeout handler for the semaphore wait.
 *
 * @details Timeout handler for the semaphore wait. This function is called when
 * the timeout expires for a thread waiting on a semaphore. It removes the
 * thread from the semaphore's waiting list and sets it to ready state.
 *
 * @param[in] pArg Pointer to the semaphore metadata structure.
 */
static void _TimeoutHandler(void* pArg);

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
static void _TimeoutHandler(void* pArg)
{
  S_SemaphoreMetadata* pMetadata;
  S_KernelSemaphore*   pSemaphore;
  S_KernelQueueNode*   pThreadNode;
  uint32_t             intState;

  pMetadata = (S_SemaphoreMetadata*)pArg;
  pSemaphore = pMetadata->pSemaphore;
  pThreadNode = pMetadata->pThreadNode;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  if (pThreadNode->pQueuePtr != NULL)
  {
    pMetadata->timedOut = true;
    KQueueRemove(pSemaphore->pWaitingList, pThreadNode);
    SetThreadToReady(pThreadNode->pData);
  }

  CPUMemoryFenceRelease();

  pMetadata->handlerDone = true;

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

E_Return KernelSemaphoreInit(S_KernelSemaphore* pSemaphore,
                             const uint32_t     kFlags,
                             const int32_t      kInitialValue)
{
  E_Return error;

  if ((kFlags & ~KSEMAPHORE_VALID_FLAGS_MASK) == 0U &&
      (((kFlags & (KSEMAPHORE_FLAG_QUEUING_FIFO | KSEMAPHORE_FLAG_QUEUING_PRIO)) ==
        KSEMAPHORE_FLAG_QUEUING_FIFO) ||
       ((kFlags & (KSEMAPHORE_FLAG_QUEUING_FIFO | KSEMAPHORE_FLAG_QUEUING_PRIO)) ==
        KSEMAPHORE_FLAG_QUEUING_PRIO)) &&
       kInitialValue >= 0 &&
       kInitialValue <= SEMAPHORE_MAX_LEVEL)
  {
    if ((kFlags & KSEMAPHORE_FLAG_BINARY) == KSEMAPHORE_FLAG_BINARY)
    {
      pSemaphore->lockState = kInitialValue == 0 ? 0 : 1;
    }
    else
    {
      pSemaphore->lockState = kInitialValue;
    }

    pSemaphore->pWaitingList = KQueueCreate(NULL);
    if (pSemaphore->pWaitingList != NULL)
    {
      pSemaphore->flags = kFlags;
      SPINLOCK_INIT(pSemaphore->lock);

      error = NO_ERROR;
    }
    else
    {
      error = ERR_NO_MEMORY;
    }
  }
  else
  {
    error = ERR_INVALID_PARAMETER;
  }

  return error;
}

E_Return KernelSemaphoreDestroy(S_KernelSemaphore* pSemaphore)
{
  E_Return error;
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  if (pSemaphore->pWaitingList != NULL &&
      KQueueSize(pSemaphore->pWaitingList) == 0)
  {
    /* Destroy the waiting queue */
    KQueueDestroy(&pSemaphore->pWaitingList);
    error = NO_ERROR;
  }
  else
  {
    error = ERR_UNAUTHORIZED_ACTION;
  }

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

E_Return KernelSemaphoreWait(S_KernelSemaphore* pSemaphore,
                             const uint64_t     kTimeoutNs)
{
  E_Return            error;
  E_Return            timerError;
  S_KernelThread*     pCurThread;
  uint32_t            intState;
  S_SemaphoreMetadata metadata;
  T_TimerHandle       timerHandle;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  pCurThread = GetCurrentThread();

  if (pSemaphore->lockState == 0)
  {
    if (kTimeoutNs == 0ULL)
    {
      SpinlockReleaseISR(&pSemaphore->lock);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
      return ERR_TIMEOUT;
    }

    error = NO_ERROR;
    /* Enlist thread first while holding pSemaphore->lock */
    if ((pSemaphore->flags & KSEMAPHORE_FLAG_QUEUING_FIFO) ==
        KSEMAPHORE_FLAG_QUEUING_FIFO)
    {
      SetCurrentThreadToWaiting(pSemaphore->pWaitingList, false);
    }
    else
    {
      SetCurrentThreadToWaitingWithPriority(pSemaphore->pWaitingList,
                                            pCurThread->priority,
                                            false);
    }

    if (kTimeoutNs != INFINITE_TIME_VALUE)
    {
      metadata.pThreadNode = pCurThread->pThreadNode;
      metadata.pSemaphore  = pSemaphore;
      metadata.timedOut    = false;
      metadata.handlerDone = false;
      timerHandle = TimerManagerAddTimeout(_TimeoutHandler,
                                           &metadata,
                                           kTimeoutNs,
                                           pCurThread->mappedCPU);

      if (timerHandle == NULL)
      {
        KQueueRemove(pSemaphore->pWaitingList, pCurThread->pThreadNode);
        SetThreadToReady(pCurThread);
        error = ERR_NO_MEMORY;
      }
    }
    else
    {
      timerHandle = NULL;
    }

    if (error == NO_ERROR)
    {
      do
      {
        /* Unlock semaphore and schedule */
        SpinlockReleaseISR(&pSemaphore->lock);

        CPUSaveContextAndSchedule(pCurThread->pVCpu);

        SpinlockAcquireISR(&pSemaphore->lock);

        if (kTimeoutNs != INFINITE_TIME_VALUE && metadata.timedOut == true)
        {
          error = ERR_TIMEOUT;
        }
      } while (pCurThread->pThreadNode->pQueuePtr != NULL);

      if (kTimeoutNs != INFINITE_TIME_VALUE)
      {
        timerError = TimerManagerRemoveTimeout(timerHandle);
        if (timerError != NO_ERROR)
        {
          /* Timer already fired on another CPU: wait until _TimeoutHandler finishes */
          while (!metadata.handlerDone)
          {
            SpinlockReleaseISR(&pSemaphore->lock);
            CPUPause();
            SpinlockAcquireISR(&pSemaphore->lock);
          }
          CPUMemoryFenceAcquire();
        }
      }
    }
  }
  else
  {
    /* Acquire one value */
    --pSemaphore->lockState;
    error = NO_ERROR;
  }

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);


  return error;
}

E_Return KernelSemaphorePost(S_KernelSemaphore* pSemaphore)
{
  S_KernelQueueNode* pNode;
  S_KernelThread*    pReleasedThread;
  E_Return           error;
  uint32_t           intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  if (pSemaphore->lockState == 0)
  {
    /* Check if there are waiting threads */
    pNode = KQueuePop(pSemaphore->pWaitingList);
    if (pNode != NULL)
    {
      /* Get the thread */
      pReleasedThread = pNode->pData;

      /* Release the thread */
      SetThreadToReady(pReleasedThread);
    }
    else
    {
      /* Simply release the semaphore */
      pSemaphore->lockState = 1;
    }

    error = NO_ERROR;
  }
  else if (pSemaphore->lockState < SEMAPHORE_MAX_LEVEL)
  {
    if ((pSemaphore->flags & KSEMAPHORE_FLAG_BINARY) == KSEMAPHORE_FLAG_BINARY)
    {
      pSemaphore->lockState = 1;
    }
    else
    {
      ++pSemaphore->lockState;
    }
    error = NO_ERROR;
  }
  else
  {
    error = ERR_EXCEEDED_LIMIT;
  }

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

E_Return KernelSemaphorePostAll(S_KernelSemaphore* pSemaphore)
{
  S_KernelQueueNode* pNode;
  S_KernelThread*    pReleasedThread;
  E_Return           error;
  uint32_t           intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  if (pSemaphore->lockState == 0)
  {
    do
    {
      /* Check if there are waiting threads */
      pNode = KQueuePop(pSemaphore->pWaitingList);
      if (pNode != NULL)
      {
        /* Get the thread */
        pReleasedThread = pNode->pData;

        /* Release the thread */
        SetThreadToReady(pReleasedThread);
      }
      else
      {
        /* Simply release the semaphore */
        pSemaphore->lockState = 1;
      }
    } while (pSemaphore->pWaitingList->size > 0);

    error = NO_ERROR;
  }
  else if (pSemaphore->lockState < SEMAPHORE_MAX_LEVEL)
  {
    if ((pSemaphore->flags & KSEMAPHORE_FLAG_BINARY) == KSEMAPHORE_FLAG_BINARY)
    {
      pSemaphore->lockState = 1;
    }
    else
    {
      ++pSemaphore->lockState;
    }
    error = NO_ERROR;
  }
  else
  {
    error = ERR_EXCEEDED_LIMIT;
  }

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

E_Return KernelSemaphoreTryWait(S_KernelSemaphore* pSemaphore, int32_t* pLockState)
{
  E_Return error;
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pSemaphore->lock);

  if (pLockState != NULL)
  {
    *pLockState = pSemaphore->lockState;
  }
  if (pSemaphore->lockState > 0)
  {
    /* Acquire one value */
    --pSemaphore->lockState;
    error = NO_ERROR;
  }
  else
  {
    error = ERR_UNAUTHORIZED_ACTION;
  }

  SpinlockReleaseISR(&pSemaphore->lock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return error;
}

/************************************ EOF *************************************/