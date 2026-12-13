/*******************************************************************************
 * @file kernelshell.c
 *
 * @see kernelshell.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 16/06/2024
 *
 * @version 1.0
 *
 * @brief Kernel's shell definition.
 *
 * @details Kernel's shell definition. This shell is the entry point of the
 * kernel for the user. It has kernel rights and can be extended by the user
 * for different purposes.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <DNS.h>
#include <IOCTL.h>
#include <Panic.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <Memory.h>
#include <Console.h>
#include <Critical.h>
#include <VirtualFS.h>
#include <Scheduler.h>
#include <SystemBSP.h>
#include <NetManager.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <TimerManager.h>
#include <NetBuffer.h>
#include <ICMP.h>
#include <UDP.h>
#include <DHCP.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <KernelShell.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Defines the kernel shell version */
#define SHELL_VERSION "0.1"

/** @brief Defines the size of the input buffer for the kernel shell. */
#define SHELL_INPUT_BUFFER_SIZE 128

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines a command structure for the kernel shell. */
typedef struct
{
  /** @brief Pointer to the command name */
  const char* pCommandName;
  /** @brief Pointer to the command description */
  const char* pDescription;
  /** @brief Pointer to the command function */
  void (*pFunc)(const char*);
} S_ShellCommand;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
static void _ShellTimeTest(const char* args);
static void _ShellDisplayThreads(const char* args);
static void _ShellHelp(const char* args);
static void _ShellList(const char* args);
static void _ShellCat(const char* args);
static void _ShellMount(const char* args);
static void _ShellTest(const char* args);
static void _ShellNetRX(const char* args);
static void _ShellNetTX(const char* args);
static void _ShellDHCP(const char* args);
static void _ShellDNS(const char* args);
static void _ShellPanic(const char* args);
static void _ShellSleep(const char* args);
static void _ShellGetMapping(const char* args);
static void _ShellDrawTest(const char* args);
static void _ShellReadDisk(const char* args);
static void _ShellPing(const char* args);
static void _ShellSystemShutdown(const char* args);
static void _ShellExecuteCommand(void);
static void _ShellGetCommand(void);

/**
 * @brief Entry point for the kernel shell thread.
 *
 * @details Entry point for the kernel shell thread. This function is executed
 * in a separate thread and handles the shell input and command execution.
 *
 * @param[in] args Pointer to the arguments passed to the shell thread, usually
 * NULL.
 *
 * @return This function does not return. It runs indefinitely until the shell
 * terminates the thread.
 */
static void* _ShellEntry(void* args);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Input buffer for the shell. */
static char sInputBuffer[SHELL_INPUT_BUFFER_SIZE + 1];
/** @brief Cursor position in the input buffer. */
static size_t sInputBufferCursor;
/** @brief Array of available shell commands. */
static const S_ShellCommand sCommands[] =
{
  {"tasks", "Display the current threads", _ShellDisplayThreads},
  {"timePrec", "Timer precision test", _ShellTimeTest},
  {"ls", "List files in a path", _ShellList},
  {"mount", "Mount a device", _ShellMount},
  {"cat", "Cat a file", _ShellCat},
  {"test", "Current dev test for testing purpose", _ShellTest},
  {"netrx", "Network receive test", _ShellNetRX},
  {"nettx", "Network transmit test", _ShellNetTX},
  {"panic", "Generates a kernel panic", _ShellPanic},
  {"sleep", "Sleeps for ns time", _ShellSleep},
  {"map", "Get a thread memory mapping", _ShellGetMapping},
  {"draw", "Draw a test pattern", _ShellDrawTest},
  {"rdisk", "Read a disk", _ShellReadDisk},
  {"shutdown", "Shutdown the system", _ShellSystemShutdown},
  {"dhcp", "Test DHCP functionality", _ShellDHCP},
  {"dns", "Test DNS functionality", _ShellDNS},
  {"ping", "Test ICMP ping functionality", _ShellPing},
  {"help", "Display this help", _ShellHelp},
  {NULL, NULL, NULL}
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _ShellSleep(const char* args)
{
  uint64_t time;
  E_Return error;

  time = strtoul(args, NULL, 10);
  error = SleepNs(time, NULL);

  if (error != NO_ERROR)
  {
    KPrintf("Error: %d\n", error);
  }
}

static void _ShellPanic(const char* args)
{
  (void)args;
  PANIC(NO_ERROR, "KERNEL_Shell", "Kernel Shell Panic Generator", false, false);
}

static void _ReadDisk(const char* pPath)
{
  int32_t fd;
  char    buffer[100];
  ssize_t ret;

  fd = VFSOpen(pPath, O_RDONLY, 0);
  if (fd < 0)
  {
    KPrintf("Failed to open %s\n", pPath);
    return;
  }

  ret = VFSRead(fd, buffer, 99);
  if (ret > 0)
  {
    buffer[ret] = 0;
    KPrintf("Read from %s: %s\n", pPath, buffer);
  }
  else
  {
    KPrintf("Failed to read from %s\n", pPath);
    return;
  }

  ret = VFSClose(fd);
  if (ret != 0)
  {
    KPrintf("Error closing file: %s\n", pPath);
  }
}

static uint8_t bigPacket[2048];


static void _ShellTest(const char* args)
{
  (void)args;
  int32_t  fd;
  ssize_t  ret;
  uint64_t macAddress;
  bool     linkStatus;

  fd = VFSOpen("/dev/net/enp0s4", O_RDWR, 0);
  if (fd < 0)
  {
    fd = VFSOpen("/dev/net/enp0s3", O_RDWR, 0);

    if (fd < 0)
    {
      KPrintf("Failed to open /dev/net/enp0s3 and /dev/net/enp0s4s\n");
      return;
    }
  }

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_LINK_STATUS, &linkStatus);
  if (ret != 0)
  {
    KPrintf("Failed to get link status for /dev/net/enp0s3\n");
  }
  else
  {
    KPrintf("Link status for /dev/net/enp0s4: %s\n", linkStatus ? "up" : "down");
  }

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_DOWN, NULL);
  if (ret != 0)
  {
    KPrintf("Failed to bring down interface /dev/net/enp0s4\n");
  }
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_UP, NULL);
  if (ret != 0)
  {
    KPrintf("Failed to bring up interface /dev/net/enp0s4\n");
  }

  SleepNs(2000000000, NULL);

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_LINK_STATUS, &linkStatus);
  if (ret != 0)
  {
    KPrintf("Failed to get link status for /dev/net/enp0s4\n");
  }
  else
  {
    KPrintf("Link status for /dev/net/enp0s4: %s\n", linkStatus ? "up" : "down");
  }

  macAddress = 0;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF);

  // for (uint32_t i = 0; i < 5; ++i)
  // {
  //   uint64_t addData = TimeGetUptime();
  //   uint64_t endTime;
  //   S_NetBuffer* replyBuffer = NULL;
  //   ssize_t      ret;

  //   KPrintf("Sending ICMP ping at %llu ns\n", addData);
  //   ret = ICMPPing(NULL, 0x0300A8C0, 0x0200A8C0, 1, i + 1, (uint8_t*)&addData, sizeof(addData), &replyBuffer);
  //   endTime = TimeGetUptime();
  //   KPrintf("ICMP Ping result: %zd\n", ret);
  //   if (replyBuffer != NULL)
  //   {
  //     KPrintf("Received ICMP reply with length: %u\n", replyBuffer->length);
  //     for (uint32_t j = 0; j < replyBuffer->length; ++j)
  //     {
  //       KPrintf("%02X ", replyBuffer->pData[j]);
  //     }
  //     KPrintf("\n");
  //     endTime = endTime - *(uint64_t*)(replyBuffer->pData + 4);
  //     KPrintf("Sent timestamp: %llu ns\n", *(uint64_t*)(replyBuffer->pData + 4));
  //     KPrintf("Round-trip time: %llu ns\n", endTime);
  //     NetBufferFree(replyBuffer);
  //   }
  // }
#if 0
  macAddress = 0;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_SET_MAC_ADDRESS, &macAddress);
  KPrintf("Set MAC Address to: %02X:%02X:%02X:%02X:%02X:%02X, Result: %d\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF,
          ret);
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF);


  macAddress = 0xFFFFFFFFFFFF;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_SET_MAC_ADDRESS, &macAddress);
  KPrintf("Set MAC Address to: %02X:%02X:%02X:%02X:%02X:%02X, Result: %d\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF,
          ret);
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF);

  macAddress = 0x123456789ABF;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_SET_MAC_ADDRESS, &macAddress);
  KPrintf("Set MAC Address to: %02X:%02X:%02X:%02X:%02X:%02X, Result: %d\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF,
          ret);
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF);

  macAddress = 0x123456789AB8;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_SET_MAC_ADDRESS, &macAddress);
  KPrintf("Set MAC Address to: %02X:%02X:%02X:%02X:%02X:%02X, Result: %d\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF,
          ret);
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
          macAddress & 0xFF,
          (macAddress >> 8) & 0xFF,
          (macAddress >> 16) & 0xFF,
          (macAddress >> 24) & 0xFF,
          (macAddress >> 32) & 0xFF,
          (macAddress >> 40) & 0xFF);

  for (int i = 0; i < 2; ++i)
  {
    SleepNs(1000000000, NULL);
    ret = VFSWrite(fd, "Hello, Network!", 15);
    KPrintf("Wrote %d bytes to /dev/net/enp0s4\n", ret);

  }

  SleepNs(5000000000, NULL);

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_STATS, &stats);
  if (ret != sizeof(S_NetworkStatistics))
  {
    KPrintf("Failed to get network statistics\n");
  }
  else
  {
    KPrintf("Network Statistics:\n");
    KPrintf("  RX Packets: %llu\n", (unsigned long long)stats.rxPackets);
    KPrintf("  TX Packets: %llu\n", (unsigned long long)stats.txPackets);
    KPrintf("  RX Bytes: %llu\n", (unsigned long long)stats.rxBytes);
    KPrintf("  TX Bytes: %llu\n", (unsigned long long)stats.txBytes);
    KPrintf("  Multicast: %llu\n", (unsigned long long)stats.multicast);
    KPrintf("  Collisions: %llu\n", (unsigned long long)stats.collisions);
    KPrintf("  RX Errors: %llu\n", (unsigned long long)stats.rxErrors);
    KPrintf("  TX Errors: %llu\n", (unsigned long long)stats.txErrors);
    KPrintf("  RX Dropped: %llu\n", (unsigned long long)stats.rxDropped);
    KPrintf("  TX Dropped: %llu\n", (unsigned long long)stats.txDropped);
    KPrintf("  RX Length Errors: %llu\n", (unsigned long long)stats.rxLengthErrors);
    KPrintf("  RX Over Errors: %llu\n", (unsigned long long)stats.rxOverErrors);
    KPrintf("  RX CRC Errors: %llu\n", (unsigned long long)stats.rxCrcErrors);
    KPrintf("  RX Frame Errors: %llu\n", (unsigned long long)stats.rxFrameErrors);
    KPrintf("  RX FIFO Errors: %llu\n", (unsigned long long)stats.rxFifoErrors);
    KPrintf("  RX Missed Errors: %llu\n", (unsigned long long)stats.rxMissedErrors);
    KPrintf("  TX Aborted Errors: %llu\n", (unsigned long long)stats.txAbortedErrors);
    KPrintf("  TX Carrier Errors: %llu\n", (unsigned long long)stats.txCarrierErrors);
    KPrintf("  TX FIFO Errors: %llu\n", (unsigned long long)stats.txFifoErrors);
    KPrintf("  TX Heartbeat Errors: %llu\n", (unsigned long long)stats.txHeartbeatErrors);
    KPrintf("  TX Window Errors: %llu\n", (unsigned long long)stats.txWindowErrors);
    KPrintf("  RX Compressed: %llu\n", (unsigned long long)stats.rxCompressed);
    KPrintf("  TX Compressed: %llu\n", (unsigned long long)stats.txCompressed);
    KPrintf("  RX No Handler: %llu\n", (unsigned long long)stats.rxNoHandler);
  }

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_RESET_STATS, NULL);
  if (ret != 0)
  {
    KPrintf("Failed to get network statistics\n");
  }

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_STATS, &stats);
  if (ret != sizeof(S_NetworkStatistics))
  {
    KPrintf("Failed to get network statistics\n");
  }
  else
  {
    KPrintf("Network Statistics:\n");
    KPrintf("  RX Packets: %llu\n", (unsigned long long)stats.rxPackets);
    KPrintf("  TX Packets: %llu\n", (unsigned long long)stats.txPackets);
    KPrintf("  RX Bytes: %llu\n", (unsigned long long)stats.rxBytes);
    KPrintf("  TX Bytes: %llu\n", (unsigned long long)stats.txBytes);
    KPrintf("  Multicast: %llu\n", (unsigned long long)stats.multicast);
    KPrintf("  Collisions: %llu\n", (unsigned long long)stats.collisions);
    KPrintf("  RX Errors: %llu\n", (unsigned long long)stats.rxErrors);
    KPrintf("  TX Errors: %llu\n", (unsigned long long)stats.txErrors);
    KPrintf("  RX Dropped: %llu\n", (unsigned long long)stats.rxDropped);
    KPrintf("  TX Dropped: %llu\n", (unsigned long long)stats.txDropped);
    KPrintf("  RX Length Errors: %llu\n", (unsigned long long)stats.rxLengthErrors);
    KPrintf("  RX Over Errors: %llu\n", (unsigned long long)stats.rxOverErrors);
    KPrintf("  RX CRC Errors: %llu\n", (unsigned long long)stats.rxCrcErrors);
    KPrintf("  RX Frame Errors: %llu\n", (unsigned long long)stats.rxFrameErrors);
    KPrintf("  RX FIFO Errors: %llu\n", (unsigned long long)stats.rxFifoErrors);
    KPrintf("  RX Missed Errors: %llu\n", (unsigned long long)stats.rxMissedErrors);
    KPrintf("  TX Aborted Errors: %llu\n", (unsigned long long)stats.txAbortedErrors);
    KPrintf("  TX Carrier Errors: %llu\n", (unsigned long long)stats.txCarrierErrors);
    KPrintf("  TX FIFO Errors: %llu\n", (unsigned long long)stats.txFifoErrors);
    KPrintf("  TX Heartbeat Errors: %llu\n", (unsigned long long)stats.txHeartbeatErrors);
    KPrintf("  TX Window Errors: %llu\n", (unsigned long long)stats.txWindowErrors);
    KPrintf("  RX Compressed: %llu\n", (unsigned long long)stats.rxCompressed);
    KPrintf("  TX Compressed: %llu\n", (unsigned long long)stats.txCompressed);
    KPrintf("  RX No Handler: %llu\n", (unsigned long long)stats.rxNoHandler);
  }

  // ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_DOWN, NULL);
  // if (ret != 0)
  // {
  //   KPrintf("Failed to bring down interface /dev/net/enp0s4\n");
  // }
  // ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_DOWN, NULL);
  // if (ret != 0)
  // {
  //   KPrintf("Failed to bring down interface /dev/net/enp0s4\n");
  // }

  // SleepNs(1000000000, NULL);

  // ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_UP, NULL);
  // if (ret != 0)
  // {
  //   KPrintf("Failed to bring up interface /dev/net/enp0s4\n");
  // }
  // ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_UP, NULL);
  // if (ret != 0)
  // {
  //   KPrintf("Failed to bring up interface /dev/net/enp0s4\n");
  // }

  // for (int i = 0; i < 2; ++i)
  // {
  //   SleepNs(1000000000, NULL);
  //   memcpy(sPacketBuffer, "Hello, Network!", 15);
  //   ret = VFSWrite(fd, sPacketBuffer, 15);
  //   KPrintf("Wrote %d bytes to /dev/net/enp0s4\n", ret);

  // }

  // for (int i = 0; i < 10; ++i)
  // {
  //   SleepNs(1000000000, NULL);
  //    ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_LINK_STATUS, &linkStatus);
  //   if (ret != 0)
  //   {
  //     KPrintf("Failed to get link status for /dev/net/enp0s4\n");
  //   }
  //   else
  //   {
  //     KPrintf("Link status for /dev/net/enp0s4: %s\n", linkStatus ? "up" : "down");
  //   }
  // }

  // ret = VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_DOWN, NULL);
  // if (ret != 0)
  // {
  //   KPrintf("Failed to bring down interface /dev/net/enp0s4\n");
  // }
#endif
  KPrintf("Kernel Shell Test Command Executed\n");
}

static void _ShellNetRX(const char* args)
{
  (void)args;
  S_NetworkDevice* pDevice = IPV4GetRouteDevice(0x0200A8C0);
  ssize_t ret;
  T_UDPHandle handle;
  uint64_t startTime;
  uint64_t endTime;
  handle = UDPCreate();
  ret = UDPBind(handle, pDevice, 0x2900A8C0, 12345);
  KPrintf("Bound to 0x2900A8C0:12345, ret=%zd\n", ret);

  KPrintf("Starting Receiving UDP packets from 0x0200A8C0:12345\n");
  uint64_t totalBytesReceived = 0;
  uint32_t srcIp = 0x0200A8C0;
  uint16_t srcPort = 12345;

  for (uint32_t i = 0; i < 5000000; ++i)
  {
    if (i != 0 &&i % 50000 == 0)
    {
      KPrintf("%d%%\n", i / 5000);
      endTime = TimeGetUptime();
      KPrintf("Speed: %llu Mbps\n", (1000000000 / ((endTime - startTime) / i)) * 1472 * 8 / 1024 / 1024);
    }
    ret = UDPReceiveFrom(handle, (uint8_t*)bigPacket, 1472, &srcIp, &srcPort, true, 100000ULL);
    if (i == 0)
    {
      startTime = TimeGetUptime();
    }
    totalBytesReceived += ret;
  }
  endTime = TimeGetUptime();
  KPrintf("Received 5000000 UDP packets in %llu ns\n", endTime - startTime);
  KPrintf("Average time per packet: %llu ns\n", (endTime - startTime) / 5000000);
  KPrintf("Average speed: %llu Mbps\n", (1000000000 / ((endTime - startTime) / 5000000)) * 1472 * 8 / 1024 / 1024);
  KPrintf("Total bytes received: %llu\n", totalBytesReceived);
  KPrintf("Finished receiving UDP packets\n");

  UDPClose(handle);
}

static void _ShellNetTX(const char* args)
{
  (void)args;
  ssize_t ret;
  S_NetworkDevice* pDevice = IPV4GetRouteDevice(0x0200A8C0);

  T_UDPHandle handle;
  uint64_t startTime;
  uint64_t endTime;
  handle = UDPCreate();
  ret = UDPBind(handle, pDevice, 0x0300A8C0, 12345);
  KPrintf("Bound to 0x0300A8C0:12345, ret=%zd\n", ret);

  KPrintf("Starting Sending UDP packets to 0x0200A8C0:12345\n");
  startTime = TimeGetUptime();
  for (uint32_t i = 0; i < 500000; ++i)
  {
    if (i % 5000 == 0)
    {
      KPrintf("%d%%\n", i / 5000);
    }
    ret = UDPSendTo(handle, pDevice, (uint8_t*)bigPacket, 1472, 0x0200A8C0, 12345, true);
  }
  endTime = TimeGetUptime();
  KPrintf("Sent 500000 UDP packets in %llu ns\n", endTime - startTime);
  KPrintf("Average time per packet: %llu ns\n", (endTime - startTime) / 500000);
  KPrintf("Average speed: %llu Mbps\n", (1000000000 / ((endTime - startTime) / 500000)) * 1472 * 8 / 1024 / 1024);
  KPrintf("Finished sending UDP packets\n");

  S_UDPBatchPacket packets[64];

  for (uint32_t i = 0; i < 64; ++i)
  {
    packets[i].pBuffer = (uint8_t*)bigPacket;
    packets[i].toSend = 1472;
    packets[i].dstIp = 0x0200A8C0;
    packets[i].dstPort = 12345;
  }
  KPrintf("Starting Sending UDP packets to 0x0200A8C0:12345\n");
  startTime = TimeGetUptime();
  for (uint32_t i = 0; i < 10000; ++i)
  {
    if (i % 200 == 0)
    {
      KPrintf("%d%%\n", i / 100);
    }
    ret = UDPSendBatchTo(handle, pDevice, packets, 64, true);
  }
  endTime = TimeGetUptime();
  KPrintf("Sent 640000 UDP packets in %llu ns\n", endTime - startTime);
  KPrintf("Average time per packet: %llu ns\n", (endTime - startTime) / 640000);
  KPrintf("Average speed: %llu Mbps\n", (1000000000 / ((endTime - startTime) / 640000)) * 1472 * 8 / 1024 / 1024);
  KPrintf("Finished sending UDP packets\n");

  UDPClose(handle);
}

static void _ShellDHCP(const char* args)
{
  (void)args;
  int32_t retVal;
  S_NetworkDevice* pDevice;
  uint8_t  copyIndex;
  uint32_t i;
  size_t   length;
  uint32_t lastCpy;
  char     argsVal[1][128];

  KPrintf("Starting DHCP test with args: %s\n", args);

  lastCpy   = 0;
  copyIndex = 0;
  length    = strnlen(args, SHELL_INPUT_BUFFER_SIZE);
  for (i = 0; i < length && copyIndex < 1; ++i)
  {
    if (args[i] == ' ')
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy);
      argsVal[copyIndex][i - lastCpy] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
    else if (i == length - 1)
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy + 1);
      argsVal[copyIndex][i - lastCpy + 1] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
  }

  if (copyIndex != 1)
  {
    KPrintf("Error: dhcp [start | stop]\n");
    return;
  }

  pDevice = NetManagerGetDevice("enp0s4");
  if (pDevice == NULL)
  {
    KPrintf("Error: Network device enp0s4 not found\n");
    return;
  }

  if (strcmp(argsVal[0], "start") == 0)
  {
    KPrintf("Starting DHCP test on device: %s\n", pDevice->pName);
    retVal = DHCPAcquireAddress(pDevice, 5000ULL);
    KPrintf("Finished DHCP test on device: %s %d\n", pDevice->pName, retVal);
    KPrintf("IP Address: %u.%u.%u.%u\n",
      pDevice->ipv4Address & 0xFF,
      (pDevice->ipv4Address >> 8) & 0xFF,
      (pDevice->ipv4Address >> 16) & 0xFF,
      (pDevice->ipv4Address >> 24) & 0xFF);
    KPrintf("Subnet Mask: %u.%u.%u.%u\n",
      pDevice->ipv4Netmask & 0xFF,
      (pDevice->ipv4Netmask >> 8) & 0xFF,
      (pDevice->ipv4Netmask >> 16) & 0xFF,
      (pDevice->ipv4Netmask >> 24) & 0xFF);
    KPrintf("Gateway: %u.%u.%u.%u\n",
      pDevice->ipv4Gateway & 0xFF,
      (pDevice->ipv4Gateway >> 8) & 0xFF,
      (pDevice->ipv4Gateway >> 16) & 0xFF,
      (pDevice->ipv4Gateway >> 24) & 0xFF);
    KPrintf("DNS Server: %u.%u.%u.%u | %u.%u.%u.%u\n",
      pDevice->ipv4DnsPrimary & 0xFF,
      (pDevice->ipv4DnsPrimary >> 8) & 0xFF,
      (pDevice->ipv4DnsPrimary >> 16) & 0xFF,
      (pDevice->ipv4DnsPrimary >> 24) & 0xFF,
      pDevice->ipv4DnsSecondary & 0xFF,
      (pDevice->ipv4DnsSecondary >> 8) & 0xFF,
      (pDevice->ipv4DnsSecondary >> 16) & 0xFF,
      (pDevice->ipv4DnsSecondary >> 24) & 0xFF);

  }
  else if (strcmp(argsVal[0], "stop") == 0)
  {
    KPrintf("Stopping DHCP client\n");
    retVal = DHCPRelease(pDevice);
    if (retVal != NO_ERROR)
    {
      KPrintf("Failed to stop DHCP client: %d\n", retVal);
      return;
    }
  }
  else
  {
    KPrintf("Error: dhcp [start | stop]\n");
    return;
  }
}

static void _ShellDNS(const char* args)
{
  (void)args;
  int32_t retVal;
  S_NetworkDevice* pDevice;
  uint8_t  copyIndex;
  uint32_t i;
  size_t   length;
  uint32_t lastCpy;
  char     argsVal[1][128];
  uint8_t  ip[16];

  KPrintf("Starting DNS test with args: %s\n", args);

  lastCpy   = 0;
  copyIndex = 0;
  length    = strnlen(args, SHELL_INPUT_BUFFER_SIZE);
  for (i = 0; i < length && copyIndex < 1; ++i)
  {
    if (args[i] == ' ')
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy);
      argsVal[copyIndex][i - lastCpy] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
    else if (i == length - 1)
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy + 1);
      argsVal[copyIndex][i - lastCpy + 1] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
  }

  if (copyIndex != 1)
  {
    KPrintf("Error: dns [flush | hostname]\n");
    return;
  }

  pDevice = NetManagerGetDevice("enp0s4");
  if (pDevice == NULL)
  {
    KPrintf("Error: Network device enp0s4 not found\n");
    return;
  }

  if (strcmp(argsVal[0], "flush") == 0)
  {
    KPrintf("Flushing DNS cache\n");
    DNSFlushCache();
  }
  else
  {
    KPrintf("Resolving DNS for hostname: %s\n", argsVal[0]);
    retVal = DNSResolve(argsVal[0], (uint32_t*)ip);
    if (retVal != NO_ERROR)
    {
      KPrintf("Failed to resolve DNS for hostname: %s, error: %d\n", argsVal[0], retVal);
      return;
    }
    KPrintf("Resolved DNS for hostname: %s to IP: %u.%u.%u.%u\n",
            argsVal[0],
            ip[0], ip[1], ip[2], ip[3]);
    retVal = DNSResolveIPv6(argsVal[0], ip);
    if (retVal != NO_ERROR)
    {
      KPrintf("Failed to resolve DNS for hostname: %s, error: %d\n", argsVal[0], retVal);
      return;
    }
    KPrintf("Resolved DNS for hostname: %s to IPV6: %02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X\n",
            argsVal[0],
            ip[0], ip[1], ip[2], ip[3], ip[4], ip[5], ip[6], ip[7]);
  }
}

static void _ShellReadDisk(const char* args)
{
  (void)args;
  _ReadDisk("/dev/storage/sda1");
  _ReadDisk("/dev/storage/sda2");
  _ReadDisk("/dev/storage/sda4");
  _ReadDisk("/dev/storage/sdb1");
  _ReadDisk("/dev/storage/sdb2");
  _ReadDisk("/dev/storage/sdb4");
  _ReadDisk("/dev/storage/sdb5");
  _ReadDisk("/dev/storage/sdb6");
  _ReadDisk("/dev/storage/sdb7");

  KPrintf("Kernel Shell Read Disk Command Executed\n");
}

static void _ShellCat(const char* args)
{
  int32_t fd;
  int32_t ret;
  char    buffer[100];

  fd = VFSOpen(args, O_RDONLY, 0);
  if (fd >= 0)
  {
    while ((ret = VFSRead(fd, buffer, 99)) > 0)
    {
      buffer[ret] = 0;
      KPrintf("%s", buffer);
    }
    if (ret == -1)
    {
      KPrintf("\nError reading file: %s\n", args);
    }
    else
    {
      KPrintf("\n");
    }

    ret = VFSClose(fd);
    if (ret != 0)
    {
      KPrintf("Error closing file: %s\n", args);
    }
  }
  else
  {
    KPrintf("Failed to open %s\n", args);
  }
}

static void _ShellMount(const char* args)
{
  E_Return retVal;
  uint32_t i;
  uint32_t lastCpy;
  size_t   length;
  uint8_t  copyIndex;
  char     argsVal[3][128];

  lastCpy   = 0;
  copyIndex = 0;
  length    = strnlen(args, SHELL_INPUT_BUFFER_SIZE);
  for (i = 0; i < length; ++i)
  {
    if (args[i] == ' ')
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy);
      argsVal[copyIndex][i - lastCpy] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
    else if (i == length - 1)
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy + 1);
      argsVal[copyIndex][i - lastCpy + 1] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
  }

  if (copyIndex != 3)
  {
    KPrintf("Error: mount <dev_path> <dir_path> <fs_name>\n");
    return;
  }

  KPrintf("Mouting %s to %s (fs: %s)\n", argsVal[0], argsVal[1], argsVal[2]);

  retVal = VFSMount(argsVal[1], argsVal[0], argsVal[2]);
  if (retVal != NO_ERROR)
  {
    KPrintf("Failed to mount: %d\n", retVal);
  }
}

static void _ShellList(const char* args)
{
  int32_t          fd;
  S_DirectoryEntry dirEnt;
  int32_t          ret;

  fd = VFSOpen(args, O_RDONLY, 0);
  if (fd < 0)
  {
    KPrintf("Failed to open %s\n", args);
    return;
  }

  while (VFSReaddir(fd, &dirEnt) >= 0)
  {
    KPrintf("%s\n", dirEnt.pName);
  }

  ret = VFSClose(fd);
  if (ret != 0)
  {
    KPrintf("Error closing file: %s\n", args);
  }
}

static void _ShellHelp(const char* args)
{
  (void)args;
  size_t i;

  for (i = 0; sCommands[i].pCommandName != NULL; ++i)
  {
    KPrintf("%s - %s\n", sCommands[i].pCommandName, sCommands[i].pDescription);
  }
}

static void _ShellTimeTest(const char* args)
{
  (void)args;

  uint32_t i;
  uint64_t time;
  uint64_t s;
  uint64_t ms;
  uint64_t us;
  uint64_t ns;
  uint64_t oldTime = TimeGetUptime();
  uint64_t tmp;
  for (i = 0; i < 1000; ++i)
  {
    tmp = TimeGetUptime();
    time = tmp - oldTime;
    oldTime = tmp;
    s = time / 1000000000;
    ms = (time % 1000000000) / 1000000;
    us = (time % 1000000) / 1000;
    ns = (time % 1000);
    KPrintf("Time: %llu | %llu.%llu.%llu.%llu\n", time, s, ms, us, ns);
  }
}

#if 0
static void _ShellDisplayThreads(const char* args)
{
  (void)args;
  size_t       threadCount;
  size_t       i;
  uint32_t     j;
  size_t       prio;
  int32_t*     pThreadTable;
  S_ThreadInfo threadInfo;

  threadCount  = SchedulerGetThreadCount();
  pThreadTable = KMalloc(sizeof(int32_t) * threadCount,
                         KMALLOC_FREE_POOL,
                         ALIGN_4_BYTES);
  if (pThreadTable == NULL)
  {
    KPrintf("Unable to allocate thread table memory.\n");
    return;
  }

  threadCount = SchedulerGetThreadsIds(pThreadTable, threadCount);
  KPrintf("#---------------------------------------------------------------------------------------------------------#\n");
  KPrintf("|  PID  |  TID  | NAME                           | TYPE   | PRIO | STATE    | CPU | STACKS                |\n");
  KPrintf("#---------------------------------------------------------------------------------------------------------#\n");
  for (prio = KERNEL_HIGHEST_PRIORITY; prio <= KERNEL_LOWEST_PRIORITY; ++prio)
  {
    for (i = 0; i < threadCount; ++i)
    {
      if (SchedulerGetThreadInfo(&threadInfo, pThreadTable[i]) != NO_ERROR)
      {
        continue;
      }
      if (threadInfo.priority != prio)
      {
        continue;
      }
      KPrintf("| % 5d | % 5d | %s",
              threadInfo.pid,
              threadInfo.tid,
              threadInfo.pName);
      for (j = 0; j < THREAD_NAME_MAX_LENGTH - strnlen(threadInfo.pName, THREAD_NAME_MAX_LENGTH) - 1; ++j)
      {
        KPrintf(" ");
      }
      switch(threadInfo.type)
      {
        case THREAD_TYPE_KERNEL:
          KPrintf("| KERNEL |");
          break;
        case THREAD_TYPE_USER:
          KPrintf("| USER   |");
          break;
        default:
          KPrintf("| NONE   |");
          break;
      }
      KPrintf("  % 3d |", threadInfo.priority);
      switch(threadInfo.currentState)
      {
        case THREAD_STATE_RUNNING:
          KPrintf(" RUNNING  |");
          break;
        case THREAD_STATE_READY:
          KPrintf(" READY    |");
          break;
        case THREAD_STATE_SLEEPING:
          KPrintf(" SLEEPING |");
          break;
        case THREAD_STATE_ZOMBIE:
          KPrintf(" ZOMBIE   |");
          break;
        case THREAD_STATE_JOINING:
          KPrintf(" JOINING  |");
          break;
        case THREAD_STATE_WAITING:
          KPrintf(" WAITING  |");
          break;
        default:
          KPrintf(" UNKNOWN  |");
          break;
      }
      if (threadInfo.currentState == THREAD_STATE_RUNNING)
      {
        KPrintf(" % 3d |", threadInfo.schedCpu);
      }
      else
      {
        KPrintf("   * |", threadInfo.schedCpu);
      }
      KPrintf(" K: 0x%P |\n", threadInfo.kStack);
      if (threadInfo.uStack != (uintptr_t)NULL)
      {
        KPrintf("|       |       |                                |        |      |          |     | U: 0x%P |\n", threadInfo.uStack);
      }
      KPrintf("#---------------------------------------------------------------------------------------------------------#\n");
    }
  }

  KFree(pThreadTable, KMALLOC_FREE_POOL);
}
#else
static void _ShellDisplayThreads(const char* args)
{
  (void)args;

  KPrintf("Command 'tasks' is disabled in this build.\n");
}
#endif

static void _ShellGetMapping(const char* args)
{
#if 0
  int32_t          tid;
  size_t           infoSize;
  size_t           i;
  S_MemoryPageInfo infos[20];
  S_KernelThread*  pThread;

  infoSize = 20;

  tid = strtol(args, NULL, 10);
  pThread = SchedulerGetThread(tid);
  if (pThread == NULL)
  {
    KPrintf("Cannot find thread with ID %d.\n", tid);
    return;
  }

  KPrintf("Thread ID: %d | Name: %s\n", pThread->tid, pThread->pName);

  /* Get the thread mapping */
  MemoryGetPagesInfo(pThread, infos, &infoSize);
  KPrintf("#--------------------------------------------------------------#\n");
  KPrintf("|      Physical      |      Virtual       |       Flags        |\n");
  KPrintf("#--------------------------------------------------------------#\n");

  for (i = 0; i < infoSize; ++i)
  {
      KPrintf("| 0x%p | 0x%p | 0x%p |\n",
              infos[i].physAddress,
              infos[i].virtAddress,
              infos[i].flags);
  }
  KPrintf("#--------------------------------------------------------------#\n");
#else
  (void)args;
  KPrintf("Command 'map' is disabled in this build.\n");
#endif
}

static void _ShellDrawTest(const char* args)
{
  int      graphicCardFd;
  uint32_t x;
  uint32_t i;
  S_IOCTLDrawRectangleArguments rectArgs;
  S_IOCTLDrawLineArguments lineArgs;

  graphicCardFd = VFSOpen("/dev/vesa", O_RDWR, 0);
  if (graphicCardFd < 0)
  {
    KPrintf("Failed to open graphic card device.\n");
    return;
  }

  (void)args;

  lineArgs.color = 0xFF3300FF;
  for (i = 0; i < 20; ++i)
  {
    rectArgs.height = 768;
    rectArgs.width = 24;
    rectArgs.x = 1000;
    rectArgs.y = 0;
    rectArgs.color = 0x00000000;
    //VFSIOCTL(graphicCardFd, VFS_IOCTL_GRAPH_DRAWRECT, &rectArgs);
    (void)rectArgs;
    for (x = 0; x < 768; ++x)
    {
      lineArgs.x = 500;
      lineArgs.y = x;
      lineArgs.width = 524;
      VFSIOCTL(graphicCardFd, VFS_IOCTL_GRAPH_DRAWLINE, &lineArgs);
      lineArgs.color -= 5;
      SleepNs(1000000, NULL);
    }
  }

  VFSClose(graphicCardFd);
}

static void _ShellSystemShutdown(const char* args)
{
  (void)args;
  KPrintf("Shutting down the system...\n");
  SystemShutdown();
}


static void _ShellExecuteCommand(void)
{
  size_t cursor;
  size_t i;
  char   command[SHELL_INPUT_BUFFER_SIZE + 1];
  char*  args;

  if (sInputBufferCursor == 0)
  {
    return;
  }

  for (cursor = 0; cursor < sInputBufferCursor; ++cursor)
  {
    if (sInputBuffer[cursor] == ' ')
    {
      break;
    }
    else
    {
      command[cursor] = sInputBuffer[cursor];
    }
  }

  command[cursor] = 0;
  if (cursor == sInputBufferCursor)
  {
    args = "\0";
  }
  else
  {
    args = &sInputBuffer[cursor + 1];
  }

  for (i = 0; sCommands[i].pCommandName != NULL; ++i)
  {
    if (strcmp(command, sCommands[i].pCommandName) == 0)
    {
      sCommands[i].pFunc(args);
      break;
    }
  }

  if (sCommands[i].pCommandName == NULL)
  {
    KPrintf("Unknown command: %s\n", command);
  }
}

static void _ShellGetCommand(void)
{
  ssize_t       readCount;
  char          readChar;
  S_ColorScheme saveScheme;
  S_ColorScheme promptScheme;

  sInputBufferCursor = 0;
  promptScheme.background = BG_BLACK;
  promptScheme.foreground = FG_CYAN;
  ConsoleGetColorScheme(&saveScheme);
  ConsoleSetColorScheme(&promptScheme);
  KPrintf(">");
  KPrintfFlush();
  ConsoleSetColorScheme(&saveScheme);
  KPrintf(" ");
  KPrintfFlush();
  while (true)
  {
    readCount = ConsoleRead(&readChar, 1);
    if (readCount > 0)
    {
      if (readChar == 0xD || readChar == 0xA)
      {
        KPrintf("\n");
        break;
      }
      else if (readChar == 0x7F || readChar == '\b')
      {
        if (sInputBufferCursor > 0)
        {
          --sInputBufferCursor;
          KPrintf("\b \b");
          KPrintfFlush();
        }
      }
      else if (sInputBufferCursor < SHELL_INPUT_BUFFER_SIZE)
      {
        sInputBuffer[sInputBufferCursor] = readChar;
        ++sInputBufferCursor;
        KPrintf("%c", readChar);
        KPrintfFlush();
      }
    }
  }
  sInputBuffer[sInputBufferCursor] = 0;
}

static void* _ShellEntry(void* args)
{
  (void)args;

  /* Wait for all the system to be up */
  SleepNs(100000, NULL);

  KPrintf("\n==== ROOS Kernel Shell ==== Version %s\n", SHELL_VERSION);

  while (true)
  {
    _ShellGetCommand();
    _ShellExecuteCommand();
  }

  return (void*)0;
}

void KernelShellInit(void)
{
  E_Return        error;
  S_KernelThread* pShellThread;
  S_CPUMask       cpuMask;
  char            name[32] = "Kernel Shell\0";
  uint32_t        coreCount;

  CPU_MASK_RESET(cpuMask);
  for (coreCount = 0; coreCount < CPUGetCount(); ++coreCount)
  {
    CPU_MASK_SET(cpuMask, coreCount);
  }


  /* We don't keep the kernel shell thread handle, it the child of the main
   * kernel thread (IDLE) and will be fully destroyed on exit, without need
   * of join.
   */
  error = CreateThread(&pShellThread,
                       true,
                       0,
                       name,
                       0x2000,
                       cpuMask,
                       _ShellEntry,
                       NULL,
                       NULL);
  if (error != NO_ERROR)
  {
    KERNEL_ERROR("Failed to create kernel shell thread. Error: %d\n", error);
  }
}

/* TODO: Kept for future implementation */
typedef struct
{
  uint32_t count;
  uint64_t intervalNs;
  size_t   size;
  uint32_t ttl;
  uint64_t timeout;
  const char* target;
} S_PingParams;

static int32_t _PingParamsParse(const char args[14][128], const uint32_t argCount, S_PingParams* pingParams)
{
  uint32_t i;

  for (i = 0; i < argCount; ++i)
  {
    if (strcmp(args[i], "-c") == 0 && i + 1 < argCount)
    {
      pingParams->count = strtoul(args[i + 1], NULL, 10);
      ++i;
    }
    else if (strcmp(args[i], "-i") == 0 && i + 1 < argCount)
    {
      pingParams->intervalNs = strtoul(args[i + 1], NULL, 10) * 1000000;
      ++i;
    }
    else if (strcmp(args[i], "-s") == 0 && i + 1 < argCount)
    {
      pingParams->size = strtoul(args[i + 1], NULL, 10);
      ++i;
    }
    else if (strcmp(args[i], "-t") == 0 && i + 1 < argCount)
    {
      pingParams->ttl = strtoul(args[i + 1], NULL, 10);
      ++i;
    }
    else if (strcmp(args[i], "-W") == 0 && i + 1 < argCount)
    {
      pingParams->timeout = strtoul(args[i + 1], NULL, 10);
      ++i;
    }
    else if (args[i][0] != '-' && pingParams->target == NULL)
    {
      pingParams->target = args[i];
    }
    else
    {
      KPrintf("Error: Invalid argument: %s\n", args[i]);
      return -1; // Invalid argument
    }
  }

  return 0;
}

static void _ShellPing(const char* args)
{
  S_PingParams pingParams;
  char     argsVal[14][128];
  uint32_t ipV4Resolved;
  int32_t  retVal;
  S_NetworkDevice* pDevice;
  uint64_t addData;
  uint64_t timeNow;
  S_NetBuffer* replyBuffer;
  uint64_t     lostPackets;
  uint64_t     totalPackets;
  uint64_t     startTime;

  uint32_t i;
  uint32_t lastCpy   = 0;
  uint32_t copyIndex = 0;
  uint32_t length    = strnlen(args, SHELL_INPUT_BUFFER_SIZE);

  pingParams.count = 4;
  pingParams.intervalNs = 1000000000;
  pingParams.size = 56;
  pingParams.ttl = 64;
  pingParams.timeout = 10000;
  pingParams.target = NULL;

  for (i = 0; i < length && copyIndex < 14; ++i)
  {
    if (args[i] == ' ')
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy);
      argsVal[copyIndex][i - lastCpy] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
    else if (i == length - 1)
    {
      memcpy(argsVal[copyIndex], args + lastCpy, i - lastCpy + 1);
      argsVal[copyIndex][i - lastCpy + 1] = 0;
      ++copyIndex;
      lastCpy = i + 1;
    }
  }

  if (copyIndex == 14 && i < length)
  {
    KPrintf("Error: ping <ip_address> -c [count] -i [interval_ms] -s [size] -t [ttl] -W [timeout_ms]\n");
    return;
  }

  if (_PingParamsParse(argsVal, copyIndex, &pingParams) != 0)
  {
    KPrintf("Error: ping <ip_address> -c [count] -i [interval_ms] -s [size] -t [ttl] -W [timeout_ms]\n");
    return;
  }

  if (pingParams.target == NULL)
  {
    KPrintf("Error: ping <ip_address> -c [count] -i [interval_ms] -s [size] -t [ttl] -W [timeout_ms]\n");
    return;
  }

  retVal = DNSResolve(pingParams.target, &ipV4Resolved);
  if (retVal != 0)
  {
    KPrintf("Failed to resolve DNS for hostname: %s, error: %d\n", pingParams.target, retVal);
    return;
  }

  KPrintf("PING %s (%u.%u.%u.%u) with %d bytes of data:\n",
          pingParams.target,
          ipV4Resolved & 0xFF,
          (ipV4Resolved >> 8) & 0xFF,
          (ipV4Resolved >> 16) & 0xFF,
          (ipV4Resolved >> 24) & 0xFF,
          pingParams.size);

  pDevice = IPV4GetRouteDevice(ipV4Resolved);
  if (pDevice == NULL)
  {
    KPrintf("Error: No route to host %s (%u.%u.%u.%u)\n",
            pingParams.target,
            ipV4Resolved & 0xFF,
            (ipV4Resolved >> 8) & 0xFF,
            (ipV4Resolved >> 16) & 0xFF,
            (ipV4Resolved >> 24) & 0xFF);
    return;
  }

  lostPackets = 0;
  totalPackets = pingParams.count;
  startTime = TimeGetUptime();
  for (i = 0; i < pingParams.count; ++i)
  {
    addData = TimeGetUptime();
    retVal = ICMPPing(pDevice, pDevice->ipv4Address, ipV4Resolved, 1, i + 1, (uint8_t*)&addData, sizeof(addData), pingParams.timeout, &replyBuffer);
    timeNow = TimeGetUptime();
    if (retVal < 0)
    {
      KPrintf("Request timeout for icmp_seq %d\n", i + 1);
      ++lostPackets;
      continue;
    }
    KPrintf("%u bytes from %s (%u.%u.%u.%u): icmp_seq=%d ttl=%d time=%llu ns\n",
            pingParams.size,
            pingParams.target,
            ipV4Resolved & 0xFF,
            (ipV4Resolved >> 8) & 0xFF,
            (ipV4Resolved >> 16) & 0xFF,
            (ipV4Resolved >> 24) & 0xFF,
            i + 1,
            pingParams.ttl,
            (uint64_t)((timeNow - addData)));
    SleepNs(pingParams.intervalNs, NULL);
  }

  KPrintf("--- %s ping statistics ---\n", pingParams.target);
  KPrintf("%llu packets transmitted, %llu packets received, %llu%% packet loss, time %llu ms\n",
          totalPackets,
          totalPackets - lostPackets,
          (lostPackets * 100) / totalPackets,
          (uint64_t)(TimeGetUptime() - startTime) / 1000000);



  //   uint64_t endTime;
  //   S_NetBuffer* replyBuffer = NULL;
  //   ssize_t      ret;

  //   KPrintf("Sending ICMP ping at %llu ns\n", addData);
  //   ret = ICMPPing(NULL, 0x0300A8C0, 0x0200A8C0, 1, i + 1, (uint8_t*)&addData, sizeof(addData), &replyBuffer);
  //   endTime = TimeGetUptime();
  //   KPrintf("ICMP Ping result: %zd\n", ret);
  //   if (replyBuffer != NULL)
  //   {
  //     KPrintf("Received ICMP reply with length: %u\n", replyBuffer->length);
  //     for (uint32_t j = 0; j < replyBuffer->length; ++j)
  //     {
  //       KPrintf("%02X ", replyBuffer->pData[j]);
  //     }
  //     KPrintf("\n");
  //     endTime = endTime - *(uint64_t*)(replyBuffer->pData + 4);
  //     KPrintf("Sent timestamp: %llu ns\n", *(uint64_t*)(replyBuffer->pData + 4));
  //     KPrintf("Round-trip time: %llu ns\n", endTime);
  //     NetBufferFree(replyBuffer);
  //   }
}

/************************************ EOF *************************************/