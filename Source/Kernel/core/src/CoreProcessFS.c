/*******************************************************************************
 * @file CoreProcessFS.c
 *
 * @see CoreProcessFS.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 24/08/2026
 *
 * @version 1.0
 *
 * @brief Kernel's processes PROCFS entries manager.
 *
 * @details Kernel's processes PROCFS entries manager. This module manages the
 * PROCFS entries for the kernel's processes. It allows to read the information
 * from the kernel's processes and write it to the buffer given as parameter.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <Panic.h>
#include <errno.h>
#include <stdlib.h>
#include <ProcFS.h>
#include <Memory.h>
#include <Critical.h>
#include <CtrlBlock.h>
#include <Scheduler.h>
#include <KernelError.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <CoreProcessFS.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "COREPROCESSFS"

/** @brief Length of the buffer used to store process status information */
#define PROCESS_STATUS_LENGTH 1024U

/** @brief Maximum length of a PROCFS entry name */
#define PROC_FS_ENTRY_NAME_MAX_LENGTH 32U

/** @brief Buffer length for memory map and file descriptor outputs */
#define PROCESS_EXT_INFO_LENGTH 2048U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Structure representing a process file handle */
typedef struct
{
  /** @brief The process for which the entry is opened */
  S_KernelProcess* pProcess;
  /** @brief The offset of the cursor in the file */
  size_t offset;
} S_ProcessFileHandle;

/** @brief Structure representing a thread file handle */
typedef struct
{
  /** @brief The thread for which the entry is opened */
  S_KernelThread* pThread;
  /** @brief The offset of the cursor in the file */
  size_t offset;
} S_ThreadFileHandle;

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
#define COREPROCESSFS_ASSERT(COND, MSG, ERROR) {         \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Opens the ProcFS process entry.
 *
 * @details Opens the ProcFS process entry. This function will open the
 * ProcFS process entry and return a pointer to the file handle. The file
 * handle will be used to read the information from the kernel.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] kpPath The path to the ProcFS entry.
 * @param[in] flags The flags for opening the file.
 * @param[in] mode The mode for opening the file.
 *
 * @return The pointer to the file handle or -1 in case of error.
 */
static void* _ProcFSGenericOpen(void*       pExtraData,
                                const char* kpPath,
                                int32_t     flags,
                                int32_t     mode);

/**
 * @brief Closes the ProcFS process entry.
 *
 * @details Closes the ProcFS process entry. This function will close the
 * ProcFS process entry and free the resources used by the entry.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 *
 * @return The success state or the error code.
 */
static int32_t _ProcFSGenericClose(void* pExtraData, void* pFileHandle);

/**
 * @brief Read the ProcFS process status entry.
 *
 * @details Read the ProcFS process status entry. This function will read the
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSStatusRead(void*  pExtraData,
                                 void*  pFileHandle,
                                 void*  pBuffer,
                                 size_t count);

/**
 * @brief Read the ProcFS scheduling statistics entry.
 *
 * @details Read the ProcFS scheduling statistics entry. This function will read
 * the information from the kernel and write it to the buffer given as
 * parameter. The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSSchedStatsRead(void*  pExtraData,
                                     void*  pFileHandle,
                                     void*  pBuffer,
                                     size_t count);

/**
 * @brief Read the ProcFS memory map entry.
 *
 * @details Read the ProcFS memory map entry. This function will read the
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSMemoryMapRead(void*  pExtraData,
                                    void*  pFileHandle,
                                    void*  pBuffer,
                                    size_t count);

/**
 * @brief Read the ProcFS file descriptor entry.
 *
 * @details Read the ProcFS file descriptor entry. This function will read the
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSFileDescriptorsRead(void*  pExtraData,
                                          void*  pFileHandle,
                                          void*  pBuffer,
                                          size_t count);

/**
 * @brief Opens the ProcFS thread entry.
 *
 * @details Opens the ProcFS thread entry. This function will open the
 * ProcFS thread entry and return a pointer to the file handle. The file
 * handle will be used to read the information from the kernel.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] kpPath The path to the ProcFS entry.
 * @param[in] flags The flags for opening the file.
 * @param[in] mode The mode for opening the file.
 *
 * @return The pointer to the file handle or -1 in case of error.
 */
static void* _ProcFSThreadGenericOpen(void*       pExtraData,
                                     const char* kpPath,
                                     int32_t     flags,
                                     int32_t     mode);

/**
 * @brief Closes the ProcFS thread entry.
 *
 * @details Closes the ProcFS thread entry. This function will close the
 * ProcFS thread entry and free the resources used by the entry.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 *
 * @return The success state or the error code.
 */
static int32_t _ProcFSThreadGenericClose(void* pExtraData, void* pFileHandle);

/**
 * @brief Read the ProcFS thread status entry.
 *
 * @details Read the ProcFS thread status entry. This function will read the
 * information from the kernel and write it to the buffer given as parameter.
 * The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSThreadStatusRead(void*  pExtraData,
                                       void*  pFileHandle,
                                       void*  pBuffer,
                                       size_t count);

/**
 * @brief Read the ProcFS thread scheduling statistics entry.
 *
 * @details Read the ProcFS thread scheduling statistics entry. This function
 * will read the information from the kernel and write it to the buffer given as
 * parameter. The function will return the number of bytes read or an error code.
 *
 * @param[in] pExtraData The driver data pointer.
 * @param[in] pFileHandle The file handle pointer.
 * @param[out] pBuffer The buffer to write the information to.
 * @param[in] count The size of the buffer given as parameter.
 *
 * @return The number of bytes read or an error code.
 */
static ssize_t _ProcFSThreadSchedStatsRead(void*  pExtraData,
                                           void*  pFileHandle,
                                           void*  pBuffer,
                                           size_t count);

/**
 * @brief Computes the aggregate state of a process from its threads.
 *
 * @param[in] kpProcess The process whose state should be computed.
 *
 * @return The aggregate E_ThreadState for the process.
 */
static E_ThreadState _ComputeProcessState(const S_KernelProcess* kpProcess);

/**
 * @brief Copies a formatted temporary buffer slice into a user/kernel read
 * buffer.
 *
 * @details Copies a formatted temporary buffer slice into a user/kernel read
 * buffer.
 *
 * @param[in] kpSrc The source buffer to copy from.
 * @param[in] srcLen The length of the source buffer.
 * @param[in,out] pOffset The offset into the source buffer.
 * @param[out] pDst The destination buffer to copy to.
 * @param[in] count The number of bytes to copy.
 *
 * @return The number of bytes copied or an error code.
 */
static ssize_t _CopySliceToBuffer(const char* kpSrc,
                                  size_t      srcLen,
                                  size_t*     pOffset,
                                  void*       pDst,
                                  size_t      count);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief PROCFS status operations */
static S_ProcFSFileOperations sProcFSStatusOps =
{
  .pOpen    = _ProcFSGenericOpen,
  .pClose   = _ProcFSGenericClose,
  .pRead    = _ProcFSStatusRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief PROCFS scheduler statistics operations */
static S_ProcFSFileOperations sProcFSSchedStatsOps =
{
  .pOpen    = _ProcFSGenericOpen,
  .pClose   = _ProcFSGenericClose,
  .pRead    = _ProcFSSchedStatsRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief PROCFS memory map operations */
static S_ProcFSFileOperations sProcFSMemoryMapOps =
{
  .pOpen    = _ProcFSGenericOpen,
  .pClose   = _ProcFSGenericClose,
  .pRead    = _ProcFSMemoryMapRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief PROCFS file descriptors operations */
static S_ProcFSFileOperations sProcFSFileDescriptorsOps =
{
  .pOpen    = _ProcFSGenericOpen,
  .pClose   = _ProcFSGenericClose,
  .pRead    = _ProcFSFileDescriptorsRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief PROCFS thread status operations */
static S_ProcFSFileOperations sProcFSThreadStatusOps =
{
  .pOpen    = _ProcFSThreadGenericOpen,
  .pClose   = _ProcFSThreadGenericClose,
  .pRead    = _ProcFSThreadStatusRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/** @brief PROCFS thread scheduler statistics operations */
static S_ProcFSFileOperations sProcFSThreadSchedStatsOps =
{
  .pOpen    = _ProcFSThreadGenericOpen,
  .pClose   = _ProcFSThreadGenericClose,
  .pRead    = _ProcFSThreadSchedStatsRead,
  .pWrite   = NULL,
  .pReadDir = NULL,
  .pIOCTL   = NULL
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static void* _ProcFSGenericOpen(void*       pExtraData,
                                const char* kpPath,
                                int32_t     flags,
                                int32_t     mode)
{
  S_ProcessFileHandle* pHandle;

  (void)mode;
  if (pExtraData != NULL && kpPath != NULL && flags == O_RDONLY && *kpPath == 0)
  {
    pHandle = KMallocUser(sizeof(S_ProcessFileHandle), NULL);
    if (pHandle != NULL)
    {
      pHandle->pProcess = (S_KernelProcess*)pExtraData;
      pHandle->offset   = 0;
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

static int32_t _ProcFSGenericClose(void* pExtraData, void* pFileHandle)
{
  int32_t retCode;

  (void)pExtraData;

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

static ssize_t _ProcFSStatusRead(void*  pExtraData,
                                 void*  pFileHandle,
                                 void*  pBuffer,
                                 size_t count)

{
  ssize_t              retCode;
  char*                pBufferChar;
  S_KernelProcess*     pProcess;
  S_KernelThread*      pThread;
  uint32_t             kThreadCount;
  uint32_t             uThreadCount;
  size_t               allocatedMemory;
  S_KernelQueueNode*   pNode;
  S_ProcessFileHandle* pProcessFileHandle;
  E_ThreadState        threadState;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }
    pProcessFileHandle = (S_ProcessFileHandle*)pFileHandle;
    pBufferChar = KMallocUser(PROCESS_STATUS_LENGTH, NULL);
    if (pBufferChar != NULL)
    {
      pProcess = (S_KernelProcess*)pExtraData;

      SpinlockAcquire(&pProcess->lock);
      allocatedMemory = MemoryGetProcessAllocatedMemory(pProcess);
      uThreadCount = 0;
      kThreadCount = 0;
      threadState  = _ComputeProcessState(pProcess);

      pNode = pProcess->pThreads->pHead;
      while (pNode != NULL)
      {
        pThread = (S_KernelThread*)pNode->pData;
        if (pThread->type == THREAD_TYPE_KERNEL)
        {
          kThreadCount++;
        }
        else
        {
          uThreadCount++;
        }

        pNode = pNode->pNext;
      }
      retCode = snprintf(pBufferChar,
                         PROCESS_STATUS_LENGTH,
                         "Name: %s\n"
                         "PID: %d\n"
                         "Parent PID: %d\n"
                         "State: %d (%s)\n"
                         "Main Thread TID: %d\n"
                         "KThreads: %u\n"
                         "UThreads: %u\n"
                         "Memory Allocated: %zu bytes\n",
                         pProcess->pName,
                         pProcess->pid,
                         pProcess->pParent != NULL ?
                                              pProcess->pParent->pid : -1,
                         threadState,
                         SchedulerGetThreadStateString(threadState),
                         pProcess->pMainThread->tid,
                         kThreadCount,
                         uThreadCount,
                         allocatedMemory);

      SpinlockRelease(&pProcess->lock);

      if (retCode > 0 && retCode < (ssize_t)PROCESS_STATUS_LENGTH)
      {
        retCode = _CopySliceToBuffer(pBufferChar,
                                     (size_t)retCode,
                                     &pProcessFileHandle->offset,
                                     pBuffer,
                                     count);
      }
      else
      {
        retCode = -1;
      }

      KFreeUser(pBufferChar, NULL);
    }
    else
    {
      retCode = -ENOMEM;
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;
}

static ssize_t _ProcFSSchedStatsRead(void*  pExtraData,
                                     void*  pFileHandle,
                                     void*  pBuffer,
                                     size_t count)
{
  ssize_t              retCode;
  char*                pBufferChar;
  S_KernelProcess*     pProcess;
  S_KernelThread*      pThread;
  uint32_t             kThreadCount;
  uint32_t             uThreadCount;
  size_t               allocatedMemory;
  S_KernelQueueNode*   pNode;
  S_ProcessFileHandle* pProcessFileHandle;
  E_ThreadState        threadState;
  uint32_t             priotity;
  S_CPUMask            cpuMask;
  uint64_t             userTime;
  uint64_t             kernelTime;
  S_CPUMaskString      cpuMaskString;
  uint64_t             startTime;
  uintptr_t            retVal;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }

    pProcessFileHandle = (S_ProcessFileHandle*)pFileHandle;
    pBufferChar = KMallocUser(PROCESS_STATUS_LENGTH, NULL);
    if (pBufferChar != NULL)
    {
      pProcess = (S_KernelProcess*)pExtraData;

      SpinlockAcquire(&pProcess->lock);
      allocatedMemory = MemoryGetProcessAllocatedMemory(pProcess);
      uThreadCount    = 0;
      kThreadCount    = 0;
      userTime        = 0;
      kernelTime      = 0;
      priotity        = KERNEL_LOWEST_PRIORITY;
      threadState     = _ComputeProcessState(pProcess);

      pNode = pProcess->pThreads->pHead;
      CPU_MASK_RESET(cpuMask);
      while (pNode != NULL)
      {
        pThread = (S_KernelThread*)pNode->pData;
        if (pThread->type == THREAD_TYPE_KERNEL)
        {
          kThreadCount++;
        }
        else
        {
          uThreadCount++;
        }

        if (pThread->priority < priotity)
        {
          priotity = pThread->priority;
        }

        CPU_MASK_OR(cpuMask, pThread->affinity);
        userTime += pThread->execTimeUser;
        kernelTime += pThread->execTimeKernel;
        pNode = pNode->pNext;
      }

      startTime = pProcess->pMainThread->startTime;
      retVal    = (uintptr_t)pProcess->pMainThread->returnValue;

      CPUGetMaskString(&cpuMask, cpuMaskString);
      retCode = snprintf(pBufferChar,
                         PROCESS_STATUS_LENGTH,
                         "%d %s %d %d %llu %llu %u %u"
                         " %llu %zu %s %llu\n",
                         pProcess->pid,
                         pProcess->pName,
                         threadState,
                         pProcess->pParent != NULL ?
                                              pProcess->pParent->pid : -1,
                         userTime,
                         kernelTime,
                         priotity,
                         kThreadCount + uThreadCount,
                         startTime,
                         allocatedMemory,
                         cpuMaskString,
                         retVal);

      SpinlockRelease(&pProcess->lock);

      if (retCode > 0 && retCode < (ssize_t)PROCESS_STATUS_LENGTH)
      {
        retCode = _CopySliceToBuffer(pBufferChar,
                                     (size_t)retCode,
                                     &pProcessFileHandle->offset,
                                     pBuffer,
                                     count);
      }
      else
      {
        retCode = -EINVAL;
      }
      KFreeUser(pBufferChar, NULL);
    }
    else
    {
      retCode = -ENOMEM;
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;
}

static ssize_t _ProcFSMemoryMapRead(void*  pExtraData,
                                    void*  pFileHandle,
                                    void*  pBuffer,
                                    size_t count)
{
  ssize_t                  retCode;
  char*                    pBufferChar;
  S_KernelProcess*         pProcess;
  S_ProcessFileHandle*     pHandle;
  S_ProcessMemoryMetadata* pMemInfo;
  S_KernelThread*          pThread;
  S_KernelQueueNode*       pNode;
  size_t                   userStart;
  size_t                   userEnd;
  size_t                   allocatedBytes;
  size_t                   written;
  int                      len;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }
  }
  else
  {
    return -EINVAL;
  }

  pHandle     = (S_ProcessFileHandle*)pFileHandle;
  pProcess    = (S_KernelProcess*)pExtraData;
  pBufferChar = KMallocUser(PROCESS_EXT_INFO_LENGTH, NULL);
  if (pBufferChar == NULL)
  {
    return -ENOMEM;
  }

  SpinlockAcquire(&pProcess->lock);
  pMemInfo       = (S_ProcessMemoryMetadata*)pProcess->pMemoryData;
  userStart      = MemoryGetUserStartAddr();
  userEnd        = MemoryGetUserEndAddr();
  allocatedBytes = MemoryGetProcessAllocatedMemory(pProcess);

  written = 0U;
  len = snprintf(pBufferChar + written,
                 PROCESS_EXT_INFO_LENGTH - written,
                 "PD Phys: 0x%016llX | User Space: 0x%016llX - 0x%016llX | "
                 "Allocated: %zu bytes\n"
                 "TLS Base: 0x%016llX | TLS Size: %zu bytes (Init: %zu, Align: %zu)\n",
                 (uint64_t)((pMemInfo != NULL) ? pMemInfo->PDPhysAddress : 0ULL),
                 (uint64_t)userStart,
                 (uint64_t)userEnd,
                 allocatedBytes,
                 (uint64_t)(uintptr_t)pProcess->pMainTlsData,
                 pProcess->mainTlsSize,
                 pProcess->mainTlsInitDataSize,
                 pProcess->mainTlsAlign);
  if (len > 0)
  {
    written += MIN((size_t)len, PROCESS_EXT_INFO_LENGTH - written - 1U);
  }

  pNode = (pProcess->pThreads != NULL) ? pProcess->pThreads->pHead : NULL;
  while (pNode != NULL && written < (PROCESS_EXT_INFO_LENGTH - 1U))
  {
    pThread = (S_KernelThread*)pNode->pData;
    if (pThread != NULL)
    {
      len = snprintf(pBufferChar + written,
                     PROCESS_EXT_INFO_LENGTH - written,
                     "  [TID %d (%s)] KStack: 0x%016llX-0x%016llX (%zuB) | "
                     "UStack: 0x%016llX-0x%016llX (%zuB)\n",
                     pThread->tid,
                     pThread->pName,
                     (uint64_t)(pThread->kernelStackEnd - pThread->kernelStackSize),
                     (uint64_t)pThread->kernelStackEnd,
                     pThread->kernelStackSize,
                     (uint64_t)(pThread->stackEnd - pThread->stackSize),
                     (uint64_t)pThread->stackEnd,
                     pThread->stackSize);
      if (len > 0)
      {
        written += MIN((size_t)len, PROCESS_EXT_INFO_LENGTH - written - 1U);
      }
    }
    pNode = pNode->pNext;
  }
  SpinlockRelease(&pProcess->lock);

  retCode = _CopySliceToBuffer(pBufferChar,
                               written,
                               &pHandle->offset,
                               pBuffer,
                               count);
  KFreeUser(pBufferChar, NULL);

  return retCode;
}

static ssize_t _ProcFSFileDescriptorsRead(void*  pExtraData,
                                          void*  pFileHandle,
                                          void*  pBuffer,
                                          size_t count)
{
  ssize_t              retCode;
  char*                pBufferChar;
  S_KernelProcess*     pProcess;
  S_ProcessFileHandle* pHandle;
  int                  len;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }
  }
  else
  {
    return -EINVAL;
  }

  pHandle     = (S_ProcessFileHandle*)pFileHandle;
  pProcess    = (S_KernelProcess*)pExtraData;
  pBufferChar = KMallocUser(PROCESS_STATUS_LENGTH, NULL);
  if (pBufferChar == NULL)
  {
    return -ENOMEM;
  }

  SpinlockAcquire(&pProcess->lock);
  len = snprintf(pBufferChar,
                 PROCESS_STATUS_LENGTH,
                 "PID: %d | FD Table: 0x%016llX (%s)\n",
                 pProcess->pid,
                 (uint64_t)(uintptr_t)pProcess->pFileDescriptorTable,
                 (pProcess->pFileDescriptorTable != NULL) ? "active" : "none");
  SpinlockRelease(&pProcess->lock);

  if (len > 0 && len < (int)PROCESS_STATUS_LENGTH)
  {
    retCode = _CopySliceToBuffer(pBufferChar,
                                 (size_t)len,
                                 &pHandle->offset,
                                 pBuffer,
                                 count);
  }
  else
  {
    retCode = -EINVAL;
  }

  KFreeUser(pBufferChar, NULL);

  return retCode;
}

static void* _ProcFSThreadGenericOpen(void*       pExtraData,
                                      const char* kpPath,
                                      int32_t     flags,
                                      int32_t     mode)
{
  S_ThreadFileHandle* pHandle;

  (void)mode;
  if (pExtraData != NULL && kpPath != NULL && flags == O_RDONLY && *kpPath == 0)
  {
    pHandle = KMallocUser(sizeof(S_ThreadFileHandle), NULL);
    if (pHandle != NULL)
    {
      pHandle->pThread = (S_KernelThread*)pExtraData;
      pHandle->offset  = 0;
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

static int32_t _ProcFSThreadGenericClose(void* pExtraData, void* pFileHandle)
{
  int32_t retCode;

  (void)pExtraData;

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

static ssize_t _ProcFSThreadStatusRead(void*  pExtraData,
                                       void*  pFileHandle,
                                       void*  pBuffer,
                                       size_t count)
{
  ssize_t             retCode;
  char*               pBufferChar;
  S_KernelThread*     pThread;
  S_ThreadFileHandle* pHandle;
  S_CPUMaskString     cpuMaskStr;
  int                 len;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }
  }
  else
  {
    return -EINVAL;
  }

  pHandle     = (S_ThreadFileHandle*)pFileHandle;
  pThread     = (S_KernelThread*)pExtraData;
  pBufferChar = KMallocUser(PROCESS_STATUS_LENGTH, NULL);
  if (pBufferChar == NULL)
  {
    return -ENOMEM;
  }

  SpinlockAcquire(&pThread->lock);
  CPUGetMaskString(&pThread->affinity, cpuMaskStr);
  len = snprintf(pBufferChar,
                 PROCESS_STATUS_LENGTH,
                 "Name: %s\n"
                 "TID: %d\n"
                 "PID: %d\n"
                 "Type: %s\n"
                 "State: %d (%s)\n"
                 "Priority: %u\n"
                 "Mapped CPU: %u\n"
                 "Affinity: %s\n"
                 "Pending Signals: 0x%016llX\n"
                 "Blocked Signals: 0x%016llX\n",
                 pThread->pName,
                 pThread->tid,
                 (pThread->pProcess != NULL) ? pThread->pProcess->pid : -1,
                 (pThread->type == THREAD_TYPE_KERNEL) ? "KERNEL" : "USER",
                 pThread->currentState,
                 SchedulerGetThreadStateString(pThread->currentState),
                 pThread->priority,
                 pThread->mappedCPU,
                 cpuMaskStr,
                 (uint64_t)pThread->pendingSignals,
                 (uint64_t)pThread->blockedSignals);
  SpinlockRelease(&pThread->lock);

  if (len > 0 && len < (int)PROCESS_STATUS_LENGTH)
  {
    retCode = _CopySliceToBuffer(pBufferChar,
                                 (size_t)len,
                                 &pHandle->offset,
                                 pBuffer,
                                 count);
  }
  else
  {
    retCode = -EINVAL;
  }

  KFreeUser(pBufferChar, NULL);

  return retCode;
}

static ssize_t _ProcFSThreadSchedStatsRead(void*  pExtraData,
                                           void*  pFileHandle,
                                           void*  pBuffer,
                                           size_t count)
{
  ssize_t             retCode;
  char*               pBufferChar;
  S_KernelThread*     pThread;
  S_ThreadFileHandle* pHandle;
  S_CPUMaskString     cpuMaskStr;
  int                 len;

  if ((uintptr_t)pFileHandle > 0 && (uintptr_t)pFileHandle < (uintptr_t)-4095)
  {
    if (count == 0U)
    {
      return 0;
    }
    else if (pExtraData == NULL || pBuffer == NULL)
    {
      return -EINVAL;
    }
  }
  else
  {
    return -EINVAL;
  }

  pHandle     = (S_ThreadFileHandle*)pFileHandle;
  pThread     = (S_KernelThread*)pExtraData;
  pBufferChar = KMallocUser(PROCESS_STATUS_LENGTH, NULL);
  if (pBufferChar == NULL)
  {
    return -ENOMEM;
  }

  SpinlockAcquire(&pThread->lock);
  CPUGetMaskString(&pThread->affinity, cpuMaskStr);
  len = snprintf(pBufferChar,
                 PROCESS_STATUS_LENGTH,
                 "%d %s %d %d %llu %llu %u %u %llu %s %llu\n",
                 pThread->tid,
                 pThread->pName,
                 pThread->currentState,
                 (pThread->pProcess != NULL) ? pThread->pProcess->pid : -1,
                 (uint64_t)pThread->execTimeUser,
                 (uint64_t)pThread->execTimeKernel,
                 pThread->priority,
                 pThread->mappedCPU,
                 (uint64_t)pThread->startTime,
                 cpuMaskStr,
                 (uint64_t)(uintptr_t)pThread->returnValue);
  SpinlockRelease(&pThread->lock);

  if (len > 0 && len < (int)PROCESS_STATUS_LENGTH)
  {
    retCode = _CopySliceToBuffer(pBufferChar,
                                 (size_t)len,
                                 &pHandle->offset,
                                 pBuffer,
                                 count);
  }
  else
  {
    retCode = -EINVAL;
  }

  KFreeUser(pBufferChar, NULL);

  return retCode;
}

static E_ThreadState _ComputeProcessState(const S_KernelProcess* kpProcess)
{
  S_KernelQueueNode* pNode;
  S_KernelThread*    pThread;
  E_ThreadState      state;

  state = THREAD_STATE_READY;
  if (kpProcess == NULL || kpProcess->pThreads == NULL)
  {
    return state;
  }

  pNode = kpProcess->pThreads->pHead;
  while (pNode != NULL)
  {
    pThread = (S_KernelThread*)pNode->pData;
    if (pThread != NULL)
    {
      if (pThread->currentState == THREAD_STATE_RUNNING)
      {
        state = THREAD_STATE_RUNNING;
      }
      else if (pThread->currentState == THREAD_STATE_SLEEPING &&
               state != THREAD_STATE_RUNNING)
      {
        state = THREAD_STATE_SLEEPING;
      }
      else if (pThread->currentState == THREAD_STATE_JOINING &&
               state != THREAD_STATE_RUNNING &&
               state != THREAD_STATE_SLEEPING)
      {
        state = THREAD_STATE_JOINING;
      }
      else if (pThread->currentState == THREAD_STATE_ZOMBIE &&
               state != THREAD_STATE_RUNNING &&
               state != THREAD_STATE_SLEEPING &&
               state != THREAD_STATE_JOINING)
      {
        state = THREAD_STATE_ZOMBIE;
      }
      else if (pThread->currentState == THREAD_STATE_WAITING_INTERRUPTIBLE &&
               state != THREAD_STATE_RUNNING &&
               state != THREAD_STATE_SLEEPING &&
               state != THREAD_STATE_JOINING &&
               state != THREAD_STATE_ZOMBIE)
      {
        state = THREAD_STATE_WAITING_INTERRUPTIBLE;
      }
      else if (pThread->currentState == THREAD_STATE_WAITING_UNINTERRUPTIBLE &&
               state != THREAD_STATE_RUNNING &&
               state != THREAD_STATE_SLEEPING &&
               state != THREAD_STATE_JOINING &&
               state != THREAD_STATE_ZOMBIE &&
               state != THREAD_STATE_WAITING_INTERRUPTIBLE)
      {
        state = THREAD_STATE_WAITING_UNINTERRUPTIBLE;
      }
    }
    pNode = pNode->pNext;
  }

  return state;
}

static ssize_t _CopySliceToBuffer(const char* kpSrc,
                                  size_t      srcLen,
                                  size_t*     pOffset,
                                  void*       pDst,
                                  size_t      count)
{
  ssize_t toCopy;

  if (*pOffset >= srcLen)
  {
    return 0;
  }

  toCopy = (ssize_t)(srcLen - *pOffset);
  if (toCopy > (ssize_t)count)
  {
    toCopy = (ssize_t)count;
  }

  memcpy(pDst, kpSrc + *pOffset, (size_t)toCopy);
  *pOffset += (size_t)toCopy;

  return toCopy;
}

E_Return CoreProcessFSCreateEntry(S_KernelProcess* pProcess)
{
  E_Return error;
  E_Return retCode;
  int      size;
  char     procFsEntryName[PROC_FS_ENTRY_NAME_MAX_LENGTH];

  /* Init the ProcFS lock */
  SPINLOCK_INIT(pProcess->procFSLock);

  /* Create the ProcFS entry for the process */
  size = snprintf(procFsEntryName,
                  PROC_FS_ENTRY_NAME_MAX_LENGTH,
                  "%d",
                  pProcess->pid);
  if (size > 0 && size < (int)PROC_FS_ENTRY_NAME_MAX_LENGTH)
  {
    error = ProcFSCreateDir(procFsEntryName, NULL, (S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
    if (error == NO_ERROR)
    {
      /* Add the thread directory */
      error = ProcFSCreateDir("threads",
                              procFsEntryName,
                              (S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);

      if (error != NO_ERROR)
      {
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS entry.",
                             retCode);
      }
    }

    if (error == NO_ERROR)
    {
      /* Add the status entry */
      error = ProcFSCreateEntry("status",
                                0444,
                                pProcess->pProcFSEntry,
                                &sProcFSStatusOps,
                                pProcess,
                                (S_ProcFSDirEntry **)&pProcess->pProcFSStatusEntry);
      if (error != NO_ERROR)
      {
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS threads entry.",
                             retCode);
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS entry.",
                             retCode);
      }
    }

    if (error == NO_ERROR)
    {
      /* Add the scheduler statistics entry */
      error = ProcFSCreateEntry("schedstats",
                                0444,
                                pProcess->pProcFSEntry,
                                &sProcFSSchedStatsOps,
                                pProcess,
                                (S_ProcFSDirEntry **)&pProcess->pProcFSSchedulerStatsEntry);
      if (error != NO_ERROR)
      {
        retCode = ProcFSRemoveEntry("status", pProcess->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS status entry.",
                             retCode);
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS threads entry.",
                             retCode);
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS entry.",
                             retCode);
      }

      if (error == NO_ERROR)
      {
        /* Add the memory map entries */
        error = ProcFSCreateEntry("memmap",
                                  0444,
                                  pProcess->pProcFSEntry,
                                  &sProcFSMemoryMapOps,
                                  pProcess,
                                  (S_ProcFSDirEntry **)&pProcess->pProcFSMemoryMapEntry);
        if (error != NO_ERROR)
        {
          retCode = ProcFSRemoveEntry("schedstats", pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS scheduler stats entry.",
                              retCode);
          retCode = ProcFSRemoveEntry("status", pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS status entry.",
                              retCode);
          retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS threads entry.",
                              retCode);
          retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS entry.",
                              retCode);
        }
      }

      if (error == NO_ERROR)
      {
        /* Add the file descriptor entries */
        error = ProcFSCreateEntry("fd",
                                  0444,
                                  pProcess->pProcFSEntry,
                                  &sProcFSFileDescriptorsOps,
                                  pProcess,
                                  (S_ProcFSDirEntry **)&pProcess->pProcFSFileDescriptorsEntry);
        if (error != NO_ERROR)
        {
          retCode = ProcFSRemoveEntry("memmap", pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS memory map entry.",
                              retCode);
          retCode = ProcFSRemoveEntry("schedstats", pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS scheduler stats entry.",
                              retCode);
          retCode = ProcFSRemoveEntry("status", pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS status entry.",
                              retCode);
          retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS threads entry.",
                              retCode);
          retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
          COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                              "Failed to remove ProcFS entry.",
                              retCode);
        }
      }
    }
  }
  else
  {
    error = ERR_EXCEEDED_LIMIT;
  }

  return error;
}

void CoreProcessFSDeleteEntry(S_KernelProcess* pProcess)
{
  E_Return retCode;

  SpinlockAcquire(&pProcess->procFSLock);

  /* Delete the thread directory */
  retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSThreadsEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS threads entry.",
                       retCode);


  /* Delete the status entry */
  retCode = ProcFSRemoveEntry("status", pProcess->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS status entry.",
                       retCode);

  /* Delete the scheduler statistics entry */
  retCode = ProcFSRemoveEntry("schedstats", pProcess->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS scheduler stats entry.",
                       retCode);

  /* Delete the memory map entries */
  retCode = ProcFSRemoveEntry("memmap", pProcess->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS memory map entry.",
                       retCode);
  /* Delete the file descriptor entries */
  retCode = ProcFSRemoveEntry("fd", pProcess->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS file descriptors entry.",
                       retCode);

  /* Delete the ProcFS entry for the process */
  retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pProcess->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS entry.",
                       retCode);

  SpinlockRelease(&pProcess->procFSLock);
}

E_Return CoreProcessFSCreateThreadEntry(S_KernelThread* pThread)
{
  E_Return error;
  E_Return retCode;
  int      size;
  char     procFsEntryName[PROC_FS_ENTRY_NAME_MAX_LENGTH];
  char     parentName[PROC_FS_ENTRY_NAME_MAX_LENGTH + 10];

  /* Create the ProcFS entry for the thread */
  size = snprintf(procFsEntryName,
                  PROC_FS_ENTRY_NAME_MAX_LENGTH,
                  "%d",
                  pThread->tid);
  if (size > 0 && size < (int)PROC_FS_ENTRY_NAME_MAX_LENGTH)
  {
    snprintf(parentName,
             PROC_FS_ENTRY_NAME_MAX_LENGTH + 10,
             "%d/threads",
             pThread->pProcess->pid);

    SpinlockAcquire(&pThread->pProcess->procFSLock);

    error = ProcFSCreateDir(procFsEntryName,
                            parentName,
                            (S_ProcFSDirEntry **)&pThread->pProcFSEntry);

    if (error == NO_ERROR)
    {
      /* Add the status entry */
      error = ProcFSCreateEntry("status",
                                0444,
                                pThread->pProcFSEntry,
                                &sProcFSThreadStatusOps,
                                pThread,
                                (S_ProcFSDirEntry **)&pThread->pProcFSStatusEntry);
      if (error != NO_ERROR)
      {
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pThread->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS entry.",
                             retCode);
      }
    }

    if (error == NO_ERROR)
    {
      /* Add the scheduler statistics entry */
      error = ProcFSCreateEntry("schedstats",
                                0444,
                                pThread->pProcFSEntry,
                                &sProcFSThreadSchedStatsOps,
                                pThread,
                                (S_ProcFSDirEntry **)&pThread->pProcFSSchedulerStatsEntry);
      if (error != NO_ERROR)
      {
        retCode = ProcFSRemoveEntry("status", pThread->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS status entry.",
                             retCode);
        retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pThread->pProcFSEntry);
        COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                             "Failed to remove ProcFS entry.",
                             retCode);
      }
    }

    SpinlockRelease(&pThread->pProcess->procFSLock);
  }
  else
  {
    error = ERR_EXCEEDED_LIMIT;
  }

  return error;
}

void CoreProcessFSDeleteThreadEntry(S_KernelThread* pThread)
{
  E_Return retCode;

  SpinlockAcquire(&pThread->pProcess->procFSLock);

  /* Delete the status entry */
  retCode = ProcFSRemoveEntry("status", pThread->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS status entry.",
                       retCode);

  /* Delete the scheduler statistics entry */
  retCode = ProcFSRemoveEntry("schedstats", pThread->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS scheduler stats entry.",
                       retCode);

  /* Delete the ProcFS entry for the thread */
  retCode = ProcFSRemoveDir((S_ProcFSDirEntry **)&pThread->pProcFSEntry);
  COREPROCESSFS_ASSERT(retCode == NO_ERROR,
                       "Failed to remove ProcFS entry.",
                       retCode);

  SpinlockRelease(&pThread->pProcess->procFSLock);
}

/************************************ EOF *************************************/