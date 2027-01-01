/*******************************************************************************
 * @file KernelEntry.c
 *
 * @see KernelEntry.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 28/06/2026
 *
 * @version 1.0
 *
 * @brief Kernel's main boot sequence.
 *
 * @warning At this point interrupts should be disabled.
 *
 * @details Kernel's booting sequence. Initializes the rest of the kernel and
 * performs GDT, IDT and TSS initialization. Initializes the hardware and
 * software core of the kernel before calling the scheduler.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <Panic.h>
#include <ProcFS.h>
#include <Memory.h>
#include <Console.h>
#include <UserInit.h>
#include <Scheduler.h>
#include <VirtualFS.h>
#include <KernelHeap.h>
#include <DeviceTree.h>
#include <NetManager.h>
#include <DiskManager.h>
#include <DebugOutput.h>
#include <KernelShell.h>
#include <KernelWorker.h>
#include <TimerManager.h>
#include <KernelOutput.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <KernelEntry.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "KICKSTART"

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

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
#define KICKSTART_ASSERT(COND, MSG, ERROR) {            \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);       \
  }                                                     \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/** @brief Kernel device tree loading virtual address in memory */
extern uintptr_t _KERNEL_DEV_TREE_BASE;

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/* None */

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
void X64KernelEntry(uint32_t mb2Magic, uint32_t mb2InfoAddr)
{
  /* Start testing framework */
  TEST_FRAMEWORK_START();

#if OUTPUT_DEBUG_ENABLE
  /* Enable the debug output port */
  DebugOutputInit();
#endif

  KERNEL_INFO("MB2 Magic: 0x%X\n", mb2Magic);
  KERNEL_INFO("MB2 Info Addr: 0x%X\n", mb2InfoAddr);

  KERNEL_INFO("Starting kernel...\n");

  /* Initialize the kernel heap */
  KernelHeapInit();
  KERNEL_SUCCESS("Kernel heap initialized.\n");

  /* Initialize the device tree */
  DeviceTreeInit((uintptr_t)&_KERNEL_DEV_TREE_BASE);
  KERNEL_SUCCESS("Device tree initialized.\n");

  /* Initializes interrupts */
  InterruptInit();
  CPURegisterExceptions();
  KERNEL_SUCCESS("Interrupts initialized.\n");

  /* Initialize the CPU */
  CPUInit();
  KERNEL_SUCCESS("CPU initialized.\n");

  /* Initialize the memory manager */
  MemoryInit();
  KERNEL_SUCCESS("Memory manager initialized.\n");

  /* Initialize the virtual filesystem */
  VirtualFileSystemInit();
  KERNEL_SUCCESS("VFS initialized.\n");

  /* Initialize the ProcFS */
  ProcFSInit();
  KERNEL_SUCCESS("ProcFS initialized.\n");

  /* Initialize the pre-init drivers */
  DriverManagerInit(true);
  KERNEL_SUCCESS("Drivers Pre Init initialized.\n");

  /* Initialize the scheduler */
  SchedulerInit();
  KERNEL_SUCCESS("Scheduler initialized.\n");

  /* Initialize the kernel worker */
  KWorkerInit();
  KERNEL_SUCCESS("Kernel worker initialized.\n");

  /* Initialize the disk manager*/
  DiskManagerInit();
  KERNEL_SUCCESS("Disk manager initialized.\n");

  /* Initialize the time manager */
  TimeManagerInit();
  KERNEL_SUCCESS("Time manager initialized.\n");

  /* Initialize the network manager */
  NetManagerInit();
  KERNEL_SUCCESS("Network manager initialized.\n");

  /* Initialize the drivers */
  DriverManagerInit(false);
  KERNEL_SUCCESS("Drivers initialized.\n");

  /* Initialize the console */
  ConsoleInit();
  KERNEL_SUCCESS("Console initialized.\n");

  /* Now that devices are configured, start the CPU manager, in charge of
   * starting other CPUs if needed. After calling this function all the
   * running CPUs excepted this one have their interrupt enabled.
   */
  CPUStartSMP();
  KERNEL_SUCCESS("All processors initialized.\n");

  KERNEL_INFO("Kernel started successfully.\n");

  /* Add library and core tests here */
  TEST_POINT_FUNCTION(PanicTest, TEST_PANIC_ENABLED);
  TEST_POINT_FUNCTION(CriticalTest, TEST_CRITICAL_ENABLED);
  TEST_POINT_FUNCTION(KernelHeapTest, TEST_KHEAP_ENABLED);
  TEST_POINT_FUNCTION(KQueuesTest, TEST_OS_KQUEUE_ENABLED);
  TEST_POINT_FUNCTION(FastQueuesTest, TEST_OS_FAST_QUEUES_ENABLED);
  TEST_POINT_FUNCTION(UHashtableTest, TEST_OS_UHASHTABLE_ENABLED);
  TEST_POINT_FUNCTION(VectorTest, TEST_OS_VECTOR_ENABLED);
  TEST_POINT_FUNCTION(InterruptsTest, TEST_INTERRUPT_ENABLED);
  TEST_POINT_FUNCTION(DeviceTreeTest, TEST_DEVTREE_ENABLED);
  TEST_POINT_FUNCTION(VirtualFSTest, TEST_VFS_ENABLED);
  TEST_POINT_FUNCTION(ProcFSTest, TEST_PROCFS_ENABLED);
  TEST_POINT_FUNCTION(RAMDiskTest, TEST_RAMDISK_ENABLED);
  TEST_POINT_FUNCTION(USTARFSTest, TEST_USTARFS_ENABLED);
  TEST_POINT_FUNCTION(ARPTest, TEST_ARP_ENABLED);
  TEST_POINT_FUNCTION(EthernetTest, TEST_ETHERNET_ENABLED);
  TEST_POINT_FUNCTION(ICMPTest, TEST_ICMP_ENABLED);
  TEST_POINT_FUNCTION(IPv4Test, TEST_IPV4_ENABLED);
  TEST_POINT_FUNCTION(NetBufferTest, TEST_NETBUFFER_ENABLED);
  TEST_POINT_FUNCTION(NetManagerTest, TEST_NETMANAGER_ENABLED);
  TEST_POINT_FUNCTION(UDPTest, TEST_UDP_ENABLED);
  TEST_POINT_FUNCTION(DNSTest, TEST_DNS_ENABLED);
  TEST_POINT_FUNCTION(DHCPTest, TEST_DHCP_ENABLED);
  TEST_POINT_FUNCTION(StorageTest, TEST_STORAGE_ENABLED);
  TEST_POINT_FUNCTION(KernelWorkerTest, TEST_KWORKER_ENABLED);
  TEST_POINT_FUNCTION(CPUIDTest, TEST_CPUID_ENABLED);
  TEST_POINT_FUNCTION(TimeManagerTest, TEST_TIME_ENABLED);
  TEST_POINT_FUNCTION(ELFManagerTest, TEST_ELFMANAGER_ENABLED);
  TEST_POINT_FUNCTION(LibcTest, TEST_LIBC_ENABLED);
  TEST_POINT_FUNCTION(KernelMutexTest, TEST_OS_KMUTEX_ENABLED);
  TEST_POINT_FUNCTION(KernelSemaphoreTest, TEST_OS_KSEMAPHORE_ENABLED);
#ifndef _TESTING_FRAMEWORK_ENABLED
  KERNEL_INFO("Starting user space...\n");
  /* Initialize the user space */
  UserInit();
  KERNEL_SUCCESS("User space initialized.\n");

  /* Initialize the kernel shell */
  KernelShellInit();
#endif

  /* Perform first schedule */
  SchedulerSchedule();

  /* Once the scheduler is started, we should never come back here. */
  PANIC(ERR_UNAUTHORIZED_ACTION, MODULE_NAME, "Entry returned.", false, false);
}

/************************************ EOF *************************************/