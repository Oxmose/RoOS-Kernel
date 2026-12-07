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
 * @return The function returns 0 on success and -1 on error;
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
 * @return The function returns the number of bytes written or -1 on error;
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
 * @return The function returns the number of bytes read or -1 on error;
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
 * @return The function returns 0 on success and -1 on error;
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

  if (pNetDevice != NULL &&
     ((*kpPath == VFS_PATH_DELIMITER && *(kpPath + 1) == 0) || *kpPath == 0) &&
      (flags & O_RDWR) == O_RDWR)
  {
    pDesc = pNetDevice;
  }
  else
  {
    pDesc = (void*)-1;
  }

  return pDesc;
}

static int32_t _VFSClose(void* pNetDevice, void* pHandle)
{
  int32_t retVal;

  (void)pNetDevice;

  if (pHandle != NULL && pHandle != (void*)-1)
  {
    retVal = 0;
  }
  else
  {
    retVal = -1;
  }

  return retVal;
}

static ssize_t _VFSWrite(void*       pNetDevice,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count)
{
  ssize_t      retVal;
  S_NetBuffer* pNetBuffer;
  S_NetworkDevice* pNetDeviceInstance;

  (void)pHandle;

  /* TODO: Update that function with is last */

  pNetDeviceInstance = (S_NetworkDevice*)pNetDevice;
  pNetBuffer = NetBufferAllocate(pNetDeviceInstance, count);
  if (pNetBuffer != NULL)
  {
    pNetBuffer->length = count;
    memcpy(pNetBuffer->pHead, kpBuffer, count);
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "VFS write queued %zu bytes",
                 count);
    retVal = pNetDeviceInstance->operations.pSend(pNetDeviceInstance,
                                                  pNetBuffer,
                                                  true,
                                                  true);
  }
  else
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "VFS write failed: cannot allocate %zu-byte buffer",
                 count);
    retVal = -ENOMEM;
  }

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

  retVal = -1;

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

  if (pHandle != NULL && pHandle != (void*)-1)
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
          retVal = -1;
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
          retVal = -1;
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
    retVal = -1;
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
      hasPendingTask = AtomicExchange32(&pNode->pDevice->hasPendingTask, 0);
      if (hasPendingTask != 0)
      {
        SpinlockRelease(&spDeviceQueueLock[cpuId]);
        /* Execute the task */
        pNode->pDevice->operations.pInterrupt(pNode->pDevice->pDriverData);
        SpinlockAcquire(&spDeviceQueueLock[cpuId]);
      }
      pNode = pNode->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[cpuId]);

    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquire(&spDeviceQueueLock[cpuId]);

    /* Check if there are any devices in the queue */
    pNode = spDeviceQueue[cpuId];
    while (pNode != NULL)
    {
      hasPendingTask = AtomicLoad32(&pNode->pDevice->hasPendingTask);
      if (hasPendingTask != 0)
      {
        break;
      }
      pNode = pNode->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[cpuId]);

    if (pNode == NULL)
    {
      /* No more work to do, sleep */
      SetCurrentThreadToWaiting(NULL, true);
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
    /* Get the task */
    taskAvailable = FQueuePop(spPeriodicTaskQueue[cpuId], &task);

    if (taskAvailable == false)
    {
      /* No more work to do, sleep */
      SetCurrentThreadToWaiting(NULL, true);
      CPUSaveContextAndSchedule(pVCPU);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
    }
    else
    {
      KERNEL_EXIT_CRITICAL_LOCAL(intState);
      /* Execute the task */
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
  FQueuePush(spPeriodicTaskQueue[coreId], &newTask);
  SetThreadToReady(spKernelPeriodicNetThreads[coreId]);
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

  /* Initialize the ARP protocol */
  ARPInit();

  /* Initialize the IPv4 protocol */
  IPV4Init();

  /* Initialize the UDP protocol */
  UDPInit();

  /* Initialize the DHCP */
  DHCPInit();

  /* Initialize the DNS */
  DNSInit();

  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Initialized network protocols");

  /* Spawn kernel worker threads */
  cpuCount = CPUGetCount();
  spKernelNetThreads = KMalloc(sizeof(S_KernelThread*) * cpuCount,
                               KMALLOC_NO_FREE_POOL);
  spKernelPeriodicNetThreads = KMalloc(sizeof(S_KernelThread*) * cpuCount,
                               KMALLOC_NO_FREE_POOL);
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
  /* Initialize the device queue */
  spDeviceQueue = KMalloc(sizeof(S_DevQueueNode*) * cpuCount,
                          KMALLOC_NO_FREE_POOL);
  spDeviceQueueLock = KMalloc(sizeof(T_Spinlock) * cpuCount,
                              KMALLOC_NO_FREE_POOL);
  spPeriodicTaskQueue = KMalloc(sizeof(S_FastQueue*) * cpuCount,
                                KMALLOC_NO_FREE_POOL);
  for (i = 0; i < cpuCount; ++i)
  {
    spDeviceQueue[i] = NULL;
    spPeriodicTaskQueue[i] = FQueueCreate(NET_MGR_TASK_QUEUE_SIZE,
                                          sizeof(S_KernelNetworkWorkerTask));
    SPINLOCK_INIT(spDeviceQueueLock[i]);
  }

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

  /* Make sure to have a power of 2 buffer count */
  buffersToAllocate = kBufferCount * 2 - 1;
  buffersToAllocate = _GetNextPowerOfTwo(buffersToAllocate);

  /* Calculate the total memory size needed for the buffer pool */
  bufferAlignedSize = (kBufferSize + kAlignment - 1) & ~(kAlignment - 1);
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

  FQueueDestroy(pDevice->pFreeBufferQueue);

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
    pDevice->hasPendingTask        = 0U;
    pDevice->supportTxOffload      = kSupportTxOffload;
    pDevice->supportRxOffload      = kSupportRxOffload;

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
      pDevNode = KMalloc(sizeof(S_DevQueueNode), KMALLOC_FREE_POOL);
      pDevNode->pDevice = pDevice;

      /* Set the device's parameters */
      pDevice->isLoopback       = false;
      pDevice->ipv4Address      = IPV4_ADDR_ANY;//0x0300A8C0;
      pDevice->ipv4Netmask      = IPV4_ADDR_ANY;//0x00FFFFFF;
      pDevice->ipv4Gateway      = IPV4_ADDR_ANY;//0x0200A8C0;
      pDevice->ipv4DnsPrimary   = IPV4_ADDR_ANY;
      pDevice->ipv4DnsSecondary = IPV4_ADDR_ANY;
      memset(pDevice->ipv6Address, 0, sizeof(pDevice->ipv6Address));
      pDevice->netMTU           = ETH_MTU;


      /* Add the device to the manager thread */
      SpinlockAcquire(&spDeviceQueueLock[kAllocatedCore]);
      pDevNode->pNext = spDeviceQueue[kAllocatedCore];
      spDeviceQueue[kAllocatedCore] = pDevNode;
      SpinlockRelease(&spDeviceQueueLock[kAllocatedCore]);

      pDevice->txLock = SPINLOCK_INIT_VALUE;
      pDevice->pTxWaitingQueue = KQueueCreate(NULL);
      KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                   MODULE_NAME,
                   "Registered network device %s on CPU %u",
                   pDevice->pName,
                   kAllocatedCore);
      retCode = NO_ERROR;
    }
    else
    {
      FQueueDestroy(pDevice->pFreeBufferQueue);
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

  pFragmentList = KMalloc(sizeof(S_NetworkFragmentList), KMALLOC_FREE_POOL);
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Allocated receive fragment list: %p",
               pFragmentList);

  return pFragmentList;
}
#if 0
#include <KernelOutput.h>
uint64_t timeStart;
uint64_t timeEnd;
uint64_t packets = 0;

#endif
void NetManagerProcessReceivedPacket(S_NetworkFragmentList* pFragmentList,
                                     S_NetworkDevice*       pDevice)
{
  S_NetBuffer* pBuffer;
#if 0
  /* Go through each fragment and process it */
  for (uint32_t i = 0; i < pFragmentList->fragmentCount; i++)
  {
    KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
                 MODULE_NAME,
                 "Received packet fragment %d/%d, size: %zu bytes",
                 i + 1,
                 pFragmentList->fragmentCount,
                 pFragmentList->pFragments[i].size);
  }

  if (packets == 0)
  {
    timeStart = TimeGetUptime();
  }
  packets++;
  if (packets == 10000)
  {
    timeEnd = TimeGetUptime();
    KPrintf("Received 10000 packets in %llu ns\n", timeEnd - timeStart);
    KPrintf("Average time per packet: %llu ns\n", (timeEnd - timeStart) / 10000);
    KPrintf("Average speed: %llu Mbps\n", (1000000000 / ((timeEnd - timeStart) / 10000)) * 1500 * 8 / 1024 / 1024);
    packets = 0;
  }
#endif

  /* Allocate the buffer */
  pBuffer = NetBufferFromRX(pDevice, pFragmentList);
  if (pBuffer != NULL)
  {
    /* Manage RX checksum offload */
    if (pFragmentList->fragmentCount == 1)
    {
      pBuffer->checksumFlags |= pFragmentList->pFragments[0].checksumFlags;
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

  /* Add back the free buffers for the network device */
  for (i = 0; i < pFragmentList->fragmentCount; ++i)
  {
    /* Release the fragment */
    FQueuePush(pDevice->pFreeBufferQueue, &pFragmentList->pFragments[i].buffer);
  }

  /* Free the fragment list */
  KFree(pFragmentList);
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Freed receive fragment list");
}

void NetManagerSubmitTask(S_NetworkDevice* pDevice)
{
  KERNEL_DEBUG(NET_MGR_DEBUG_ENABLED,
               MODULE_NAME,
               "Submitting network interrupt task");

  /* Set the task to be submitted on the current core */
  AtomicOr32(&pDevice->hasPendingTask, 1U);
  SetThreadToReady(spKernelNetThreads[pDevice->allocatedCore]);
}

T_NetManagerTaskHandle NetManagerAddPeriodicTask(T_NetManagerTask task,
                                                 void*            pArg,
                                                 const uint32_t   kPeriodNs,
                                                 const uint32_t   kCpuId)
{
  S_TimerPeriodicTask*               pTaskHandle;
  S_KernelNetworkWorkerPeriodicTask* pPeriodicTask;

  pPeriodicTask = KMalloc(sizeof(S_KernelNetworkWorkerPeriodicTask),
                           KMALLOC_FREE_POOL);
  pPeriodicTask->pTask = task;
  pPeriodicTask->pArg = pArg;

  /* Create the task */
  pTaskHandle = KMalloc(sizeof(S_TimerPeriodicTask), KMALLOC_FREE_POOL);
  pTaskHandle->pTask = _NetManagerPeriodicTaskHandler;
  pTaskHandle->pArg = pPeriodicTask;

  /* Add the task to the periodic task list */
  pPeriodicTask->timerHandle = TimeManagerAddTask(pTaskHandle,
                                                  kPeriodNs,
                                                  kCpuId);

  return pTaskHandle;
}

void NetManagerRemovePeriodicTask(T_NetManagerTaskHandle taskHandle)
{
  S_TimerPeriodicTask*               pTaskHandle;
  S_KernelNetworkWorkerPeriodicTask* pPeriodicTask;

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

  if (pBuffer != NULL)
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
    retVal = -1;
  }

  return retVal;
}

S_NetworkDevice* IPV4GetRouteDevice(const uint32_t kDstIPAddress)
{
  S_DevQueueNode*  pCurr;
  S_NetworkDevice* pDev;
  S_NetworkDevice* pDefaultDevice;
  S_NetworkDevice* pMatchedDevice;
  uint32_t         cpuCount;
  uint32_t         i;

  pDefaultDevice = NULL;
  pMatchedDevice = NULL;

  cpuCount = CPUGetCount();

  for (i = 0; i < cpuCount; ++i)
  {
    SpinlockAcquire(&spDeviceQueueLock[i]);
    pCurr = spDeviceQueue[i];
    while (pCurr != NULL)
    {
      pDev = pCurr->pDevice;
      if (pDev->ipv4Address != IPV4_ADDR_ANY &&
          pDev->ipv4Netmask != IPV4_ADDR_ANY)
      {
        if ((kDstIPAddress & pDev->ipv4Netmask) ==
            (pDev->ipv4Address & pDev->ipv4Netmask))
        {
          pMatchedDevice = pDev;
          break;
        }

        if (pDefaultDevice == NULL && pDev->ipv4Gateway != IPV4_ADDR_ANY)
        {
          pDefaultDevice = pDev;
        }
      }
      pCurr = pCurr->pNext;
    }
    SpinlockRelease(&spDeviceQueueLock[i]);

    if (pMatchedDevice != NULL)
    {
      break;
    }
  }

  return (pMatchedDevice != NULL) ? pMatchedDevice : pDefaultDevice;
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
    pDnsIps = KMalloc(sizeof(uint32_t) * dnsCount, KMALLOC_FREE_POOL);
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
/************************************ EOF *************************************/