/*******************************************************************************
 * @file NetManager.c
 *
 * @see NetManager.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 18/10/2026
 *
 * @version 1.0
 *
 * @brief Network manager.
 *
 * @details Network manager. The functions of this module allows
 * to abtract the use of the network devices and their drivers. The network
 * manager provides a simple interface to send and receive data through the
 * network devices.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <DNS.h>
#include <ARP.h>
#include <UDP.h>
#include <IPv4.h>
#include <DHCP.h>
#include <IOCTL.h>
#include <errno.h>
#include <Panic.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <Memory.h>
#include <Ethernet.h>
#include <NetBuffer.h>
#include <FastQueue.h>
#include <VirtualFS.h>
#include <Scheduler.h>
#include <KernelError.h>
#include <TimerManager.h>
#include <KernelSemaphore.h>
#include <KernelOutput.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <NetManager.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "NET MGR"

/** @brief Prefix for network interface paths. */
#define NET_MGR_IFACE_PATH_PREFIX "/dev/net/"
/** @brief Maximum length of a network interface path. */
#define NET_MGR_IFACE_PATH_MAX_LENGTH 32

/** @brief Priority for the kernel worker threads. */
#define KNETD_THREAD_PRIORITY 1
/** @brief Priority for the kernel periodicworker threads. */
#define KNETD_PERIODIC_THREAD_PRIORITY 30
/** @brief Stack size for the kernel worker threads. */
#define KNETD_THREAD_STACK_SIZE 8192
/** @brief Size of the task queue. */
#define NET_MGR_TASK_QUEUE_SIZE 255

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Structure representing a kernel network worker task. */
typedef struct
{
  /** @brief Pointer to the task function. */
  T_NetManagerTask pTask;
  /** @brief Pointer to the argument for the task function. */
  void* pArg;
} S_KernelNetworkWorkerTask;

/** @brief Structure representing a kernel network worker periodic task. */
typedef struct
{
  /** @brief Handle for the timer associated with the periodic task. */
  T_TimerHandle timerHandle;
  /** @brief Pointer to the task function. */
  T_TimerPeriodicTask pTask;
  /** @brief Pointer to the argument for the task function. */
  void* pArg;
} S_KernelNetworkWorkerPeriodicTask;

/** @brief Structure representing a node in the device queue. */
typedef struct S_DevQueueNode
{
  /** @brief Pointer to the network device. */
  S_NetworkDevice* pDevice;
  /** @brief Hardware queue index handled by this node. */
  uint32_t queueIdx;
  /** @brief Core ID executing this node. */
  uint32_t coreId;
  /** @brief True if this is queue 0 (primary node for device/route lookups). */
  bool isPrimary;
  /** @brief Atomic pending task flag for this queue. */
  T_U32Atomic hasPendingTask;
  /** @brief Pointer to the next node in the queue. */
  struct S_DevQueueNode* pNext;
} S_DevQueueNode;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the network manager to ensure correctness of
 * execution.
 *
 * @details Assert macro used by the network manager to ensure correctness of
 * execution. Due to the critical nature of the network manager, any error
 * generates a kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define NETMGR_ASSERT(COND, MSG, ERROR) {                \
  if ((COND) == false)                                   \
  {                                                      \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);        \
  }                                                      \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Get the next power of two for a given value.
 *
 * @param[in] kValue The value for which to get the next power of two.
 *
 * @return The next power of two.
 */
static size_t _GetNextPowerOfTwo(const size_t kValue);

/**
 * @brief Network VFS open hook.
 *
 * @details Network VFS open hook. This function returns a handle to control
 * the VFS network nodes.
 *
 * @param[in, out] pNetDevice The Network VFS driver.
 * @param[in] kpPath The path in the VFS mount point table.
 * @param[in] flags The open flags.
 * @param[in] mode Unused.
 *
 * @return The function returns an internal handle used by the driver during
 * file operations.
 */
static void* _VFSOpen(void*       pNetDevice,
                      const char* kpPath,
                      int         flags,
                      int         mode);

/**
 * @brief Network VFS close hook.
 *
 * @details Network VFS close hook. This function closes a handle that was
 * created when calling the open function.
 *
 * @param[in, out] pNetDevice The Network VFS driver.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static int32_t _VFSClose(void* pNetDevice, void* pHandle);

/**
 * @brief Network VFS write hook.
 *
 * @details Network VFS write hook.
 *
 * @param[in, out] pNetDevice The Network VFS driver.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] kpBuffer The buffer that contains the string to write.
 * @param[in] count The number of bytes of the string to write.
 *
 * @return The function returns the number of bytes written or a negative error
 * code on error.
 */
static ssize_t _VFSWrite(void*       pNetDevice,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count);

/**
 * @brief Network VFS write hook.
 *
 * @details Network VFS write hook.
 *
 * @param[in, out] pNetDevice The Network VFS driver.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] pBuffer The buffer that receives the string to read.
 * @param[in] count The number of bytes of the string to read.
 *
 * @return The function returns the number of bytes read or a negative error
 * code on error.
 */
static ssize_t _VFSRead(void*  pNetDevice,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count);

/**
 * @brief Network VFS IOCTL hook.
 *
 * @details Network VFS IOCTL hook. This function performs the IOCTL for the
 * Network driver.
 *
 * @param[in, out] pNetDevice The Network VFS driver.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] operation The operation to perform.
 * @param[in, out] pArgs The arguments for the IOCTL operation.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static ssize_t _VFSIOCTL(void*    pNetDevice,
                         void*    pHandle,
                         uint32_t operation,
                         void*    pArgs);

/**
 * @brief Kernel net worker thread routine.
 *
 * @details Kernel net worker thread routine. This function is executed in a
 * separate thread and handles the execution of tasks submitted to the kernel
 * worker.
 *
 * @param[in] pArgs Pointer to the arguments passed to the kernel worker thread,
 * usually NULL.
 *
 * @return This function does not return. It runs indefinitely until the kernel
 * worker thread is terminated.
 */
static void* _KernelNetThreadRoutine(void* pArgs);

/**
 * @brief Kernel net worker periodic task handler.
 *
 * @details Kernel net worker periodic task handler. This function is executed
 * in a timer ISR and handles the execution of periodic tasks submitted
 * to the kernel worker by submitting them to the kernel worker task queue.
 *
 * @param[in] pArg Pointer to the arguments passed to the periodic task, usually
 * NULL.
 *
 * @return This function does not return. It runs indefinitely until the kernel
 * worker thread is terminated.
 */
static void _NetManagerPeriodicTaskHandler(void* pArg);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Device queue lock */
static T_Spinlock* spDeviceQueueLock;
/** @brief Array of device queues for each core. */
static S_DevQueueNode** spDeviceQueue;
/** @brief Network task threads. */
static S_KernelThread** spKernelNetThreads;
/** @brief Network periodic task threads. */
static S_KernelThread** spKernelPeriodicNetThreads;
/** @brief Pointer to the task queue for the kernel worker. */
static S_FastQueue** spPeriodicTaskQueue;
/** @brief Locks protecting periodic task queues and worker wakeups. */
static T_Spinlock* spPeriodicTaskQueueLock;
/** @brief Lock serializing multi-queue registration metadata updates. */
static T_Spinlock sQueueRegLock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static size_t _GetNextPowerOfTwo(const size_t kValue)
{
  size_t power = 1;

  while (power < kValue)
  {
    power <<= 1;
  }

  return power;
}

static void* _VFSOpen(void*       pNetDevice,
                      const char* kpPath,
                      int         flags,
                      int         mode)
{
  void* pDesc;

  (void)mode;
  (void)flags;

  if (pNetDevice != NULL &&
      kpPath != NULL &&
      ((*kpPath == VFS_PATH_DELIMITER && *(kpPath + 1) == 0) || *kpPath == 0))
  {
    pDesc = pNetDevice;
  }
  else
  {
    pDesc = (void*)-EINVAL;
  }

  return pDesc;
}

static int32_t _VFSClose(void* pNetDevice, void* pHandle)
{
  int32_t retVal;

  (void)pNetDevice;

  if ((uintptr_t)pHandle > 0 && (uintptr_t)pHandle < (uintptr_t)-4095)
  {
    retVal = 0;
  }
  else
  {
    retVal = -EBADF;
  }

  return retVal;
}

static ssize_t _VFSWrite(void*       pNetDevice,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count)
{
  ssize_t retVal;

  (void)pNetDevice;
  (void)pHandle;
  (void)kpBuffer;
  (void)count;

  retVal = -ENOSYS;

  return retVal;
}

static ssize_t _VFSRead(void*  pNetDevice,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count)
{
  ssize_t retVal;

  (void)pNetDevice;
  (void)pHandle;
  (void)pBuffer;
  (void)count;

  retVal = -ENOSYS;

  return retVal;
}

static ssize_t _VFSIOCTL(void*    pNetDevice,
                         void*    pHandle,
                         uint32_t operation,
                         void*    pArgs)
{
  ssize_t          retVal;
  S_NetworkDevice* pNetDeviceInstance;

  (void)pArgs;

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pNetDevice != NULL)
  {
    pNetDeviceInstance = (S_NetworkDevice*)pNetDevice;
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "VFS ioctl operation=0x%08X",
                 operation);
    switch (operation)
    {
      case VFS_IOCTL_NET_IFACE_UP:
        retVal = pNetDeviceInstance->operations.pUplink(pNetDevice);
        if (retVal != NO_ERROR)
        {
          retVal = -EINVAL;
        }
        else
        {
          retVal = 0;
        }
        break;
      case VFS_IOCTL_NET_IFACE_DOWN:
        retVal = pNetDeviceInstance->operations.pDownlink(pNetDevice);
        if (retVal != NO_ERROR)
        {
          retVal = -EINVAL;
        }
        else
        {
          retVal = 0;
        }
        break;
      default:
        retVal = pNetDeviceInstance->operations.pControl(pNetDevice,
                                                         operation,
                                                         pArgs);
        break;
    }
  }
  else
  {
    retVal = -EINVAL;
  }

  return retVal;
}

static void* _KernelNetThreadRoutine(void* pArgs)
{
  S_DevQueueNode* pNode;
  uint32_t        intState;
  uint32_t        cpuId;
  void*           pVCPU;
  uint32_t        hasPendingTask;

  cpuId = (uint32_t)(uintptr_t)pArgs;
  pVCPU = GetCurrentThread()->pVCpu;

  while (true)
  {
    SpinlockAcquire(&spDeviceQueueLock[cpuId]);
    pNode = spDeviceQueue[cpuId];
    while (pNode != NULL)
    {
      hasPendingTask = AtomicExchange32(&pNode->hasPendingTask, 0);
      if (hasPendingTask != 0)
      {
        SpinlockRelease(&spDeviceQueueLock[cpuId]);
        /* Execute the task */
        pNode->pDevice->operations.pInterrupt(pNode->pDevice->pDriverData,
                                              pNode->queueIdx);
        SpinlockAcquire(&spDeviceQueueLock[cpuId]);
      }
      pNode = pNode->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[cpuId]);

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    /* Submitters may run in interrupt context, so recheck pending work after
     * marking the worker waiting instead of requiring them to take this lock. */
    SetCurrentThreadToWaiting(NULL, true);
    SpinlockAcquireISR(&spDeviceQueueLock[cpuId]);

    pNode = spDeviceQueue[cpuId];
    while (pNode != NULL)
    {
      hasPendingTask = AtomicLoad32(&pNode->hasPendingTask);
      if (hasPendingTask != 0)
      {
        break;
      }
      pNode = pNode->pNext;
    }

    SpinlockReleaseISR(&spDeviceQueueLock[cpuId]);

    if (pNode == NULL)
    {
      CPUSaveContextAndSchedule(pVCPU);
    }
    else
    {
      SetThreadToReady(GetCurrentThread());
      CPUSaveContextAndSchedule(pVCPU);
    }
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }

  /* Kernel worker thread is not allowed to return */
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Kernel net worker thread returned",
        false,
        false);

  return NULL;
}

static void* _KernelNetPeriodicTaskRoutine(void* pArgs)
{
  S_KernelNetworkWorkerTask task;
  bool                      taskAvailable;
  uint32_t                  cpuId;
  uint32_t                  intState;
  void*                     pVCPU;

  cpuId = (uint32_t)(uintptr_t)pArgs;
  pVCPU = GetCurrentThread()->pVCpu;

  while (true)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&spPeriodicTaskQueueLock[cpuId]);
    /* Get the task */
    taskAvailable = FQueuePop(spPeriodicTaskQueue[cpuId], &task);

    if (taskAvailable == false)
    {
      /* Pair the empty check and waiting transition with task submission. */
      SetCurrentThreadToWaiting(NULL, true);
    }
    SpinlockReleaseISR(&spPeriodicTaskQueueLock[cpuId]);

    if (taskAvailable == false)
    {
      CPUSaveContextAndSchedule(pVCPU);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
    }
    else
    {
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
      task.pTask(task.pArg);
    }
  }

  /* Kernel worker thread is not allowed to return */
  PANIC(ERR_UNAUTHORIZED_ACTION,
        MODULE_NAME,
        "Kernel net worker thread returned",
        false,
        false);

  return NULL;
}

static void _NetManagerPeriodicTaskHandler(void* pArg)
{
  S_KernelNetworkWorkerPeriodicTask* pPeriodicTask;
  S_KernelNetworkWorkerTask          newTask;
  uint32_t                           coreId;

  pPeriodicTask = (S_KernelNetworkWorkerPeriodicTask*)pArg;

  /* Create the task structure */
  newTask.pTask = pPeriodicTask->pTask;
  newTask.pArg  = pPeriodicTask->pArg;

  coreId = CPUGetId();

  /* Enqueue the task */
  SpinlockAcquire(&spPeriodicTaskQueueLock[coreId]);
  FQueuePush(spPeriodicTaskQueue[coreId], &newTask);
  SetThreadToReady(spKernelPeriodicNetThreads[coreId]);
  SpinlockRelease(&spPeriodicTaskQueueLock[coreId]);
}

void NetManagerInit(void)
{
  E_Return  retCode;
  uint32_t  cpuCount;
  uint32_t  i;
  char      name[THREAD_NAME_MAX_LENGTH];
  S_CPUMask cpuMask;

  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Initializing network manager");

  /* Initialize the network buffer system */
  NetBufferInit();

  cpuCount = CPUGetCount();

  /* Initialize the device and periodic task queues before protocol init
   * and thread creation so timers/workers never see NULL queues. */
  spDeviceQueue = KMallocNoFree(sizeof(S_DevQueueNode*) * cpuCount);
  NETMGR_ASSERT(spDeviceQueue != NULL,
                "Failed to allocate memory for device queue.",
                ERR_NO_MEMORY);

  spDeviceQueueLock = KMallocNoFree(sizeof(T_Spinlock) * cpuCount);
  NETMGR_ASSERT(spDeviceQueueLock != NULL,
                "Failed to allocate memory for device queue lock.",
                ERR_NO_MEMORY);

  spPeriodicTaskQueue = KMallocNoFree(sizeof(S_FastQueue*) * cpuCount);
  NETMGR_ASSERT(spPeriodicTaskQueue != NULL,
                "Failed to allocate memory for periodic task queue.",
                ERR_NO_MEMORY);

  spPeriodicTaskQueueLock = KMallocNoFree(sizeof(T_Spinlock) * cpuCount);
  NETMGR_ASSERT(spPeriodicTaskQueueLock != NULL,
                "Failed to allocate memory for periodic task queue lock.",
                ERR_NO_MEMORY);

  spKernelNetThreads = KMalloc(sizeof(S_KernelThread*) * cpuCount);
  NETMGR_ASSERT(spKernelNetThreads != NULL,
                "Failed to allocate memory for kernel net threads.",
                ERR_NO_MEMORY);

  spKernelPeriodicNetThreads = KMalloc(sizeof(S_KernelThread*) * cpuCount);
  NETMGR_ASSERT(spKernelPeriodicNetThreads != NULL,
                "Failed to allocate memory for kernel periodic net threads.",
                ERR_NO_MEMORY);

  for (i = 0; i < cpuCount; ++i)
  {
    spDeviceQueue[i] = NULL;
    spPeriodicTaskQueue[i] = FQueueCreate(NET_MGR_TASK_QUEUE_SIZE,
                                          sizeof(S_KernelNetworkWorkerTask));
    NETMGR_ASSERT(spPeriodicTaskQueue[i] != NULL,
                  "Failed to create periodic task queue.",
                  ERR_NO_MEMORY);
    SPINLOCK_INIT(spDeviceQueueLock[i]);
    SPINLOCK_INIT(spPeriodicTaskQueueLock[i]);
  }

  /* Spawn worker threads before initializing protocols that arm timers */
  for (i = 0; i < cpuCount; ++i)
  {
    snprintf(name, THREAD_NAME_MAX_LENGTH, "knetd-%u", i);
    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, i);
    /* Create the kernel worker thread */
    retCode = CreateThread(&spKernelNetThreads[i],
                           true,
                           KNETD_THREAD_PRIORITY,
                           name,
                           KNETD_THREAD_STACK_SIZE,
                           cpuMask,
                           _KernelNetThreadRoutine,
                           (void*)(uintptr_t)i,
                           NULL);
    NETMGR_ASSERT(retCode == NO_ERROR,
                   "Failed to create kernel net worker thread.",
                   retCode);
    /* Create the kernel periodic worker thread */
    snprintf(name, THREAD_NAME_MAX_LENGTH, "knetpd-%u", i);
    retCode = CreateThread(&spKernelPeriodicNetThreads[i],
                           true,
                           KNETD_PERIODIC_THREAD_PRIORITY,
                           name,
                           KNETD_THREAD_STACK_SIZE,
                           cpuMask,
                           _KernelNetPeriodicTaskRoutine,
                           (void*)(uintptr_t)i,
                           NULL);
    NETMGR_ASSERT(retCode == NO_ERROR,
                   "Failed to create kernel net worker thread.",
                   retCode);
  }

  /* Initialize network protocols now that queues and threads are ready */
  ARPInit();
  IPV4Init();
  UDPInit();
  DHCPInit();
  DNSInit();

  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Initialized network protocols");

  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Initialized network manager with %u CPU workers",
               cpuCount);
}

E_Return NetManagerCreateBufferPool(const size_t     kBufferSize,
                                    const size_t     kBufferCount,
                                    const uint32_t   kAlignment,
                                    S_NetworkDevice* pDevice)
{
  E_Return              retCode;
  size_t                totalMemorySize;
  size_t                bufferAlignedSize;
  size_t                buffersToAllocate;
  void*                 pBuffer;
  uint32_t              i;
  S_NetworkPacketBuffer packetBuffer;

  if (pDevice == NULL ||
      kBufferSize == 0U ||
      kBufferCount <= 1U ||
      kBufferCount > (SIZE_MAX / 2U) ||
      kAlignment == 0U ||
      (kAlignment & (kAlignment - 1U)) != 0U)
  {
    return ERR_INVALID_PARAMETER;
  }
  if (kBufferSize > (SIZE_MAX - (kAlignment - 1U)))
  {
    return ERR_INVALID_PARAMETER;
  }

  /* Make sure to have a power of 2 buffer count */
  buffersToAllocate = kBufferCount * 2 - 1;
  buffersToAllocate = _GetNextPowerOfTwo(buffersToAllocate);

  /* Calculate the total memory size needed for the buffer pool */
  bufferAlignedSize = (kBufferSize + kAlignment - 1) & ~(kAlignment - 1);
  if (buffersToAllocate > (SIZE_MAX / bufferAlignedSize))
  {
    return ERR_INVALID_PARAMETER;
  }
  totalMemorySize   = buffersToAllocate * bufferAlignedSize;
  totalMemorySize   = ALIGN_UP(totalMemorySize , KERNEL_PAGE_SIZE);

  /* Allocate the buffer memory */
  pBuffer = MemoryKernelAllocate(totalMemorySize,
                                 MEMMGR_MAP_KERNEL |
                                 MEMMGR_MAP_RW,
                                 &retCode);
  if (retCode == NO_ERROR)
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Allocated buffer pool: bufferSize=%zu, bufferCount=%zu, "
                 "totalSize=%zu",
                 kBufferSize,
                 kBufferCount,
                 totalMemorySize);

    /* Setup the memory pool for the driver */
    pDevice->pMemoryPool    = pBuffer;
    pDevice->memoryPoolSize = totalMemorySize;
    pDevice->bufferSize     = bufferAlignedSize;

    /* Setup the buffers for the driver */
    pDevice->pBufferPool    = pBuffer;
    pDevice->bufferPoolSize = bufferAlignedSize * kBufferCount;
    pDevice->bufferCount    = kBufferCount;

    /* Setup the buffer for the manager */
    pBuffer = (void*)((uintptr_t)pBuffer + pDevice->bufferPoolSize);
    pDevice->pReservedBufferPool    = pBuffer;
    pDevice->reservedBufferPoolSize = bufferAlignedSize * (kBufferCount - 1);
    pDevice->reservedBufferCount    = kBufferCount - 1;

    /* Initialize the free buffer queue */
    pDevice->pFreeBufferQueue = FQueueCreate(pDevice->reservedBufferCount,
                                             sizeof(S_NetworkPacketBuffer));
    if (pDevice->pFreeBufferQueue == NULL)
    {
      retCode = MemoryKernelFree(pDevice->pMemoryPool, pDevice->memoryPoolSize);
      NETMGR_ASSERT(retCode == NO_ERROR,
                    "Failed to free buffer pool memory",
                    retCode);

      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to create free buffer queue: size=%zu",
                   pDevice->reservedBufferCount);
      return ERR_NO_MEMORY;
    }

    SPINLOCK_INIT(pDevice->freeBufferQueueLock);

    for (i = 0; i < pDevice->reservedBufferCount; ++i)
    {
      packetBuffer.virtAddr = (uintptr_t)pDevice->pReservedBufferPool +
                                         i * pDevice->bufferSize;
      packetBuffer.physAddr = MemoryMgrGetPhysAddr(packetBuffer.virtAddr,
                                                   NULL,
                                                   NULL);
      FQueuePush(pDevice->pFreeBufferQueue, &packetBuffer);
    }
  }
  else
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to allocate buffer pool: size=%zu, count=%zu",
                 kBufferSize,
                 kBufferCount);
  }

  return retCode;
}

E_Return NetManagerReleaseBufferPool(S_NetworkDevice* pDevice)
{
  E_Return retCode;

  if (pDevice == NULL || pDevice->pMemoryPool == NULL)
  {
    return ERR_INVALID_PARAMETER;
  }

  /* Reclaim all buffers (free and in-use) and free the memory allocated for the
   * buffer pool.
   */
  retCode = MemoryKernelFree(pDevice->pMemoryPool, pDevice->memoryPoolSize);
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Released buffer pool: size=%zu, error=%d",
               pDevice->memoryPoolSize,
               retCode);
  NETMGR_ASSERT(retCode == NO_ERROR,
                "Failed to free buffer pool memory",
                retCode);

  if (pDevice->pFreeBufferQueue != NULL)
  {
    FQueueDestroy(pDevice->pFreeBufferQueue);
    pDevice->pFreeBufferQueue = NULL;
  }

  pDevice->pMemoryPool = NULL;

  return retCode;
}

E_Return NetManagerRegisterDevice(T_NetUpLink      pUplink,
                                  T_NetDownLink    pDownlink,
                                  T_NetSend        pSend,
                                  T_NetControl     pCtrl,
                                  T_NetInterrupt   pInterrupt,
                                  const uint8_t    kBus,
                                  const uint8_t    kDevice,
                                  const uint8_t    kFunction,
                                  void*            pDriverData,
                                  S_NetworkDevice* pDevice,
                                  const uint32_t   kAllocatedCore,
                                  const bool       kSupportTxOffload,
                                  const bool       kSupportRxOffload)
{
  E_Return        retCode;
  S_DevQueueNode* pDevNode;
  char            name[NET_MGR_IFACE_NAME_MAX_LENGTH +
                       NET_MGR_IFACE_PATH_MAX_LENGTH];

  if (pUplink != NULL &&
      pDownlink != NULL &&
      pSend != NULL &&
      pCtrl != NULL &&
      pInterrupt != NULL &&
      kAllocatedCore < CPUGetCount() &&
      pDevice != NULL)
  {
    pDevice->pDriverData           = pDriverData;
    pDevice->operations.pUplink    = pUplink;
    pDevice->operations.pDownlink  = pDownlink;
    pDevice->operations.pSend      = pSend;
    pDevice->operations.pControl   = pCtrl;
    pDevice->operations.pInterrupt = pInterrupt;
    pDevice->pFreeBufferQueue      = NULL;
    pDevice->allocatedCore         = kAllocatedCore;
    pDevice->numQueues             = 1U;
    memset(pDevice->pQueueNodes, 0, sizeof(pDevice->pQueueNodes));
    pDevice->supportTxOffload      = kSupportTxOffload;
    pDevice->supportRxOffload      = kSupportRxOffload;
    pDevice->txLock                = SPINLOCK_INIT_VALUE;
    pDevice->freeBufferQueueLock   = SPINLOCK_INIT_VALUE;

    /* Setup the device name */
    if (kFunction == 0xFF)
    {
      snprintf(pDevice->pName,
               NET_MGR_IFACE_NAME_MAX_LENGTH,
               "enp%ds%d",
               kBus,
               kDevice);
    }
    else
    {
      snprintf(pDevice->pName,
               NET_MGR_IFACE_NAME_MAX_LENGTH,
               "enp%ds%df%d",
               kBus,
               kDevice,
               kFunction);
    }
    snprintf(name,
             NET_MGR_IFACE_NAME_MAX_LENGTH + NET_MGR_IFACE_PATH_MAX_LENGTH,
             NET_MGR_IFACE_PATH_PREFIX "%s",
             pDevice->pName);

    pDevNode = KMalloc(sizeof(S_DevQueueNode));
    if (pDevNode == NULL)
    {
      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to register network device %s: cannot allocate "
                   "memory for device queue node",
                   pDevice->pName);
      return ERR_NO_MEMORY;
    }
    pDevice->pTxWaitingQueue = KQueueCreate(NULL);
    if (pDevice->pTxWaitingQueue == NULL)
    {
      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to register network device %s: cannot allocate "
                   "memory for TX waiting queue",
                   pDevice->pName);
      KFree(pDevNode);
      return ERR_NO_MEMORY;
    }

    /* Create the device entry in the network manager */
    pDevice->fsDriver = RegisterVFSDriver(name,
                                          pDevice,
                                          _VFSOpen,
                                          _VFSClose,
                                          _VFSRead,
                                          _VFSWrite,
                                          NULL,
                                          _VFSIOCTL);

    if (pDevice->fsDriver != VFS_DRIVER_INVALID)
    {
      pDevNode->pDevice        = pDevice;
      pDevNode->queueIdx       = 0U;
      pDevNode->coreId         = kAllocatedCore;
      pDevNode->isPrimary      = true;
      pDevNode->hasPendingTask = 0U;

      /* Set the device's parameters */
      pDevice->isLoopback       = false;
      pDevice->ipv4Address      = IPV4_ADDR_ANY;
      pDevice->ipv4Netmask      = IPV4_ADDR_ANY;
      pDevice->ipv4Gateway      = IPV4_ADDR_ANY;
      pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
      pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;
      memset(pDevice->ipv6Address, 0, sizeof(pDevice->ipv6Address));
      pDevice->netMTU           = ETH_MTU;


      /* Add the device to the manager thread */
      SpinlockAcquire(&spDeviceQueueLock[kAllocatedCore]);
      pDevNode->pNext = spDeviceQueue[kAllocatedCore];
      spDeviceQueue[kAllocatedCore] = pDevNode;
      pDevice->pQueueNodes[0] = pDevNode;
      SpinlockRelease(&spDeviceQueueLock[kAllocatedCore]);

      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                  MODULE_NAME,
                  "Registered network device %s on CPU %u",
                  pDevice->pName,
                  kAllocatedCore);
      retCode = NO_ERROR;
    }
    else
    {
      KQueueDestroy(&pDevice->pTxWaitingQueue);
      KFree(pDevNode);
      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to register network device %s",
                   pDevice->pName);
      retCode = ERR_UNAUTHORIZED_ACTION;
    }
  }
  else
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Rejected network device registration: invalid parameter");
    retCode = ERR_INVALID_PARAMETER;
  }

  return retCode;
}

S_NetworkFragmentList* NetManagerAllocateFragmentList(void)
{
  S_NetworkFragmentList* pFragmentList;

  pFragmentList = KMalloc(sizeof(S_NetworkFragmentList));
  if (pFragmentList == NULL)
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to allocate memory for network fragment list");
    return NULL;
  }
  else
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                MODULE_NAME,
                "Allocated receive fragment list: %p",
                pFragmentList);
  }

  return pFragmentList;
}

void NetManagerProcessReceivedPacket(S_NetworkFragmentList* pFragmentList,
                                     S_NetworkDevice*       pDevice)
{
  S_NetBuffer* pBuffer;
  bool         isSingleFragment;
  uint8_t      singleFragChecksumFlags;

  if (pFragmentList == NULL ||
      pDevice == NULL ||
      pDevice->pFreeBufferQueue == NULL)
  {
    if (pFragmentList != NULL && pDevice != NULL && pDevice->pFreeBufferQueue == NULL)
    {
      KFree(pFragmentList);
    }

    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping receive packet: invalid parameter");
    return;
  }

  /* Snapshot metadata before NetBufferFromRX, which may free pFragmentList */
  isSingleFragment        = (pFragmentList->fragmentCount == 1U);
  singleFragChecksumFlags = isSingleFragment ?
                            pFragmentList->pFragments[0].checksumFlags :
                            NET_BUFFER_CHECKSUM_NONE;

  /* Allocate the buffer */
  pBuffer = NetBufferFromRX(pDevice, pFragmentList);
  if (pBuffer != NULL)
  {
    /* Manage RX checksum offload */
    if (isSingleFragment == true)
    {
      pBuffer->checksumFlags |= singleFragChecksumFlags;
    }
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Forwarding received packet to Ethernet: length=%zu",
                 pBuffer->length);
    /* Send to upper stack layers */
    EthernetReceiveFrame(pBuffer);
  }
  else
  {
    /* NetBufferFromRX already released pFragmentList on failure */
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Dropping receive packet: cannot create network buffer");
  }
}

void NetManagerNotifyTXComplete(S_NetBuffer* pBuffer,
                                const bool   kIsLocked)
{
  S_KernelQueueNode* pNode;
  S_NetworkDevice*   pDevice;
  S_KernelThread*    pThread;
  uint32_t           intState;

  if (pBuffer == NULL || pBuffer->pDevice == NULL)
  {
    return;
  }

  pDevice = pBuffer->pDevice;
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Transmit complete for buffer %p",
               pBuffer);

  /* Notify the the waiting thread */
  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  if (kIsLocked == false)
  {
    SpinlockAcquireISR(&pDevice->txLock);
  }
  do
  {
    pNode = KQueuePop(pBuffer->pDevice->pTxWaitingQueue);
    if (pNode != NULL)
    {
      pThread = pNode->pData;
      SetThreadToReady(pThread);
    }
  } while (pNode != NULL);


  NetBufferFree(pBuffer);
  if (kIsLocked == false)
  {
    SpinlockReleaseISR(&pDevice->txLock);
  }
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

void NetManagerFreeFragmentList(S_NetworkFragmentList* pFragmentList,
                                S_NetworkDevice*       pDevice)
{
  uint32_t i;
  uint32_t intState;

  if (pFragmentList == NULL ||
      pDevice == NULL ||
      pDevice->pFreeBufferQueue == NULL)
  {
    return;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pDevice->freeBufferQueueLock);

  /* Add back the free buffers for the network device */
  for (i = 0; i < pFragmentList->fragmentCount; ++i)
  {
    /* Release the fragment */
    FQueuePush(pDevice->pFreeBufferQueue, &pFragmentList->pFragments[i].buffer);
  }

  SpinlockReleaseISR(&pDevice->freeBufferQueueLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  /* Free the fragment list */
  KFree(pFragmentList);
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Freed receive fragment list");
}

bool NetManagerPopFreeBuffer(S_NetworkDevice*       pDevice,
                             S_NetworkPacketBuffer* pBuffer)
{
  bool     retVal;
  uint32_t intState;

  if (pDevice == NULL || pDevice->pFreeBufferQueue == NULL || pBuffer == NULL)
  {
    return false;
  }

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&pDevice->freeBufferQueueLock);
  retVal = FQueuePop(pDevice->pFreeBufferQueue, pBuffer);
  SpinlockReleaseISR(&pDevice->freeBufferQueueLock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return retVal;
}

void NetManagerSubmitTask(S_NetworkDevice* pDevice)
{
  NetManagerSubmitQueueTask(pDevice, 0U);
}

T_NetManagerTaskHandle NetManagerAddPeriodicTask(T_NetManagerTask task,
                                                 void*            pArg,
                                                 const uint32_t   kPeriodNs,
                                                 const uint32_t   kCpuId)
{
  S_TimerPeriodicTask*               pTaskHandle;
  S_KernelNetworkWorkerPeriodicTask* pPeriodicTask;

  if (task == NULL || kCpuId >= CPUGetCount())
  {
    return NET_MGR_TASK_HANDLE_INVALID;
  }

  pPeriodicTask = KMalloc(sizeof(S_KernelNetworkWorkerPeriodicTask));
  if (pPeriodicTask == NULL)
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to allocate memory for periodic task");
    return NET_MGR_TASK_HANDLE_INVALID;
  }

  pPeriodicTask->pTask = task;
  pPeriodicTask->pArg = pArg;

  /* Create the task */
  pTaskHandle = KMalloc(sizeof(S_TimerPeriodicTask));
  if (pTaskHandle == NULL)
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Failed to allocate memory for periodic task handle");
    KFree(pPeriodicTask);
    return NET_MGR_TASK_HANDLE_INVALID;
  }

  pTaskHandle->pTask = _NetManagerPeriodicTaskHandler;
  pTaskHandle->pArg = pPeriodicTask;

  /* Add the task to the periodic task list */
  pPeriodicTask->timerHandle = TimeManagerAddTask(pTaskHandle,
                                                  kPeriodNs,
                                                  kCpuId);
  if (pPeriodicTask->timerHandle == NULL)
  {
    KFree(pTaskHandle);
    KFree(pPeriodicTask);
    return NET_MGR_TASK_HANDLE_INVALID;
  }

  return pTaskHandle;
}

void NetManagerRemovePeriodicTask(T_NetManagerTaskHandle taskHandle)
{
  S_TimerPeriodicTask*               pTaskHandle;
  S_KernelNetworkWorkerPeriodicTask* pPeriodicTask;

  if (taskHandle == NET_MGR_TASK_HANDLE_INVALID)
  {
    return;
  }

  pTaskHandle = (S_TimerPeriodicTask*)taskHandle;
  pPeriodicTask = (S_KernelNetworkWorkerPeriodicTask*)pTaskHandle->pArg;

  /* Remove the task from the periodic task list */
  TimeManagerRemoveTask(pPeriodicTask->timerHandle);

  /* Free the task handle */
  KFree(pPeriodicTask);
  KFree(pTaskHandle);
}

ssize_t NetManagerTransmitPacket(S_NetBuffer* pBuffer,
                                 const bool   kIsLastOfBurst,
                                 const bool   kIsBlocking)
{
  ssize_t          retVal;
  S_NetworkDevice* pDevice;
  uint32_t         intState;
  S_KernelThread*  pCurThread;

  if (pBuffer != NULL && pBuffer->pDevice != NULL)
  {
    pDevice = pBuffer->pDevice;
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Transmitting packet: buffer=%p, length=%zu, "
                 "lastOfBurst=%u, blocking=%u",
                 pBuffer,
                 pBuffer->length,
                 kIsLastOfBurst,
                 kIsBlocking);

    do
    {
      /* Block the thread and retry */
      KERNEL_ENTER_CRITICAL_LOCAL(intState);
      SpinlockAcquireISR(&pDevice->txLock);

      if (pDevice->pTxWaitingQueue->size == 0)
      {
        retVal = pDevice->operations.pSend(pDevice,
                                           pBuffer,
                                           kIsLastOfBurst,
                                           kIsBlocking);
      }
      else
      {
        retVal = -EAGAIN;
      }


      if (kIsBlocking == true && retVal == -EAGAIN)
      {
        KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                     MODULE_NAME,
                     "Transmit blocked by pending TX");
        /* Set the current thread to waiting */
        SetCurrentThreadToWaiting(pDevice->pTxWaitingQueue, false);
        SpinlockReleaseISR(&pDevice->txLock);

        /* Schedule */
        pCurThread = GetCurrentThread();
        CPUSaveContextAndSchedule(pCurThread->pVCpu);

        KERNEL_EXIT_CRITICAL_LOCAL(intState);
      }
      else
      {
        SpinlockReleaseISR(&pDevice->txLock);
        KERNEL_EXIT_CRITICAL_LOCAL(intState);
        break;
      }
    } while (true);
  }
  else
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Transmit rejected: null buffer");
    retVal = -EINVAL;
  }

  return retVal;
}

S_NetworkDevice* IPV4GetRouteDevice(const uint32_t kDstIPAddress)
{
  S_DevQueueNode*  pCurr;
  S_NetworkDevice* pDev;
  S_NetworkDevice* pDefaultDevice;
  S_NetworkDevice* pMatchedDevice;
  S_NetworkDevice* pFallbackDevice;
  uint32_t         cpuCount;
  uint32_t         i;
  uint32_t         bestNetmask;

  pDefaultDevice  = NULL;
  pMatchedDevice  = NULL;
  pFallbackDevice = NULL;
  bestNetmask     = 0U;

  cpuCount = CPUGetCount();

  for (i = 0; i < cpuCount; ++i)
  {
    SpinlockAcquire(&spDeviceQueueLock[i]);
    pCurr = spDeviceQueue[i];
    while (pCurr != NULL)
    {
      if (pCurr->isPrimary == false)
      {
        pCurr = pCurr->pNext;
        continue;
      }

      pDev = pCurr->pDevice;
      if (pDev->ipv4Address != IPV4_ADDR_ANY &&
          pDev->ipv4Netmask != IPV4_ADDR_ANY)
      {
        if ((kDstIPAddress & pDev->ipv4Netmask) ==
            (pDev->ipv4Address & pDev->ipv4Netmask))
        {
          if (pMatchedDevice == NULL ||
              NTOHL(pDev->ipv4Netmask) > NTOHL(bestNetmask))
          {
            pMatchedDevice = pDev;
            bestNetmask    = pDev->ipv4Netmask;
          }
        }

        if (pFallbackDevice == NULL && pDev->isLoopback == false)
        {
          pFallbackDevice = pDev;
        }

        if (pDefaultDevice == NULL &&
            pDev->isLoopback == false &&
            pDev->ipv4Gateway != IPV4_ADDR_ANY)
        {
          pDefaultDevice = pDev;
        }
      }
      pCurr = pCurr->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[i]);
  }

  if (pMatchedDevice != NULL)
  {
    return pMatchedDevice;
  }
  if (pDefaultDevice != NULL)
  {
    return pDefaultDevice;
  }
  if (kDstIPAddress == IPV4_ADDR_BROADCAST || (kDstIPAddress & 0xF0U) == 0xE0U)
  {
    return pFallbackDevice;
  }
  return NULL;
}

S_NetworkDevice* NetManagerGetDevice(const char* kpDeviceName)
{
  S_DevQueueNode*  pCurr;
  S_NetworkDevice* pDev;
  S_NetworkDevice* pFoundDev;
  uint32_t         cpuCount;
  uint32_t         i;

  cpuCount = CPUGetCount();

  pFoundDev = NULL;
  for (i = 0; i < cpuCount; ++i)
  {
    SpinlockAcquire(&spDeviceQueueLock[i]);
    pCurr = spDeviceQueue[i];
    while (pCurr != NULL)
    {
      if (pCurr->isPrimary == false)
      {
        pCurr = pCurr->pNext;
        continue;
      }

      pDev = pCurr->pDevice;
      if (strncmp(pDev->pName, kpDeviceName, NET_MGR_IFACE_NAME_MAX_LENGTH) == 0)
      {
        pFoundDev = pDev;
        break;
      }
      pCurr = pCurr->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[i]);

    if (pFoundDev != NULL)
    {
      break;
    }
  }

  return pFoundDev;
}

uint32_t* NetManagerGetAvailableDNS(uint32_t* pCount)
{
  S_DevQueueNode*  pCurr;
  S_NetworkDevice* pDev;
  uint32_t         cpuCount;
  uint32_t         i;
  uint32_t         dnsCount;
  uint32_t*        pDnsIps;

  cpuCount = CPUGetCount();

  dnsCount = 0;
  for (i = 0; i < cpuCount; ++i)
  {
    SpinlockAcquire(&spDeviceQueueLock[i]);
    pCurr = spDeviceQueue[i];
    while (pCurr != NULL)
    {
      if (pCurr->isPrimary == false)
      {
        pCurr = pCurr->pNext;
        continue;
      }

      pDev = pCurr->pDevice;
      if (pDev->ipv4DnsPrimary != IPV4_ADDR_ANY)
      {
        dnsCount++;
      }
      if (pDev->ipv4DnsSecondary != IPV4_ADDR_ANY)
      {
        dnsCount++;
      }
      pCurr = pCurr->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[i]);
  }

  *pCount = 0;
  if (dnsCount > 0)
  {
    pDnsIps = KMalloc(sizeof(uint32_t) * dnsCount);
    if (pDnsIps == NULL)
    {
      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Failed to allocate memory for DNS IPs");
      *pCount = 0;
      return NULL;
    }
    for (i = 0; i < cpuCount; ++i)
    {
      SpinlockAcquire(&spDeviceQueueLock[i]);
      pCurr = spDeviceQueue[i];
      while (pCurr != NULL)
      {
        if (*pCount >= dnsCount)
        {
          break;
        }
        if (pCurr->isPrimary == false)
        {
          pCurr = pCurr->pNext;
          continue;
        }

        pDev = pCurr->pDevice;
        if (pDev->ipv4DnsPrimary != IPV4_ADDR_ANY)
        {
          pDnsIps[*pCount] = pDev->ipv4DnsPrimary;
          (*pCount)++;
        }
        if (*pCount >= dnsCount)
        {
          break;
        }
        if (pDev->ipv4DnsSecondary != IPV4_ADDR_ANY)
        {
          pDnsIps[*pCount] = pDev->ipv4DnsSecondary;
          (*pCount)++;
        }
        pCurr = pCurr->pNext;
      }
      SpinlockRelease(&spDeviceQueueLock[i]);
    }
    if (*pCount == 0U)
    {
      KFree(pDnsIps);
      pDnsIps = NULL;
    }
  }
  else
  {
    *pCount = 0;
    pDnsIps = NULL;
  }
  return pDnsIps;
}

void NetManagerReleaseDNS(uint32_t* pDnsIps)
{
  KFree(pDnsIps);
}

E_Return NetManagerRegisterDeviceQueue(S_NetworkDevice* pDevice,
                                       const uint32_t   kQueueIdx,
                                       const uint32_t   kAllocatedCore)
{
  S_DevQueueNode* pDevNode;

  SpinlockAcquire(&sQueueRegLock);
  if (pDevice == NULL ||
      kQueueIdx == 0U ||
      kQueueIdx >= NET_MGR_MAX_QUEUES ||
      kAllocatedCore >= CPUGetCount() ||
      pDevice->pQueueNodes[kQueueIdx] != NULL)
  {
    SpinlockRelease(&sQueueRegLock);
    return ERR_INVALID_PARAMETER;
  }

  pDevNode = KMalloc(sizeof(S_DevQueueNode));
  if (pDevNode == NULL)
  {
    SpinlockRelease(&sQueueRegLock);
    return ERR_NO_MEMORY;
  }

  pDevNode->pDevice        = pDevice;
  pDevNode->queueIdx       = kQueueIdx;
  pDevNode->coreId         = kAllocatedCore;
  pDevNode->isPrimary      = false;
  pDevNode->hasPendingTask = 0U;

  SpinlockAcquire(&spDeviceQueueLock[kAllocatedCore]);
  pDevNode->pNext = spDeviceQueue[kAllocatedCore];
  spDeviceQueue[kAllocatedCore] = pDevNode;

  pDevice->pQueueNodes[kQueueIdx] = pDevNode;
  if (kQueueIdx + 1U > pDevice->numQueues)
  {
    pDevice->numQueues = kQueueIdx + 1U;
  }
  SpinlockRelease(&spDeviceQueueLock[kAllocatedCore]);
  SpinlockRelease(&sQueueRegLock);

  return NO_ERROR;
}

void NetManagerSubmitQueueTask(S_NetworkDevice* pDevice,
                               const uint32_t   kQueueIdx)
{
  S_DevQueueNode* pNode;

  if (pDevice == NULL || kQueueIdx >= NET_MGR_MAX_QUEUES)
  {
    return;
  }

  pNode = pDevice->pQueueNodes[kQueueIdx];
  if (pNode == NULL || pNode->coreId >= CPUGetCount())
  {
    return;
  }

  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Submitting network interrupt task for device %s on CPU %u",
               pDevice->pName,
               pNode->coreId);

  AtomicOr32(&pNode->hasPendingTask, 1U);
  SetThreadToReady(spKernelNetThreads[pNode->coreId]);
}
/************************************ EOF *************************************/