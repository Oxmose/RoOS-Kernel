/*******************************************************************************
 * @file KernelShell.c
 *
 * @see KernelShell.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 16/06/2024
 *
 * @version 2.0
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
#include <UDP.h>
#include <DHCP.h>
#include <ICMP.h>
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
#include <NetBuffer.h>
#include <NetManager.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <KernelOutput.h>
#include <TimerManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <KernelShell.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Defines the kernel shell module name. */
#define MODULE_NAME "KSHELL"

/** @brief Defines the any IPv4 address. */
#define IPV4_ADDR_ANY 0

/** @brief Defines the kernel shell version. */
#define SHELL_VERSION "0.2"

/** @brief Defines the size of the input buffer for the kernel shell. */
#define SHELL_INPUT_BUFFER_SIZE 128U

/** @brief Defines the maximum number of parsed command arguments. */
#define SHELL_MAX_ARGS 14U

/** @brief Defines the size of the shared packet scratch buffer. */
#define SHELL_PACKET_BUFFER_SIZE 2048U

/** @brief Defines the kernel shell thread stack size in bytes. */
#define SHELL_THREAD_STACK_SIZE 0x2000U

/** @brief Defines the maximum number of page mappings displayed by map. */
#define SHELL_MAX_MAP_PAGES 32U

/** @brief Defines the number of worker threads for multi-queue net tests. */
#define SHELL_NET_WORKERS 2U

/** @brief Defines the thread priority for network benchmark workers. */
#define SHELL_NET_WORKER_PRIORITY 1U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Defines a command structure for the kernel shell. */
typedef struct
{
  /** @brief Pointer to the command name. */
  const char* pCommandName;
  /** @brief Pointer to the command description. */
  const char* pDescription;
  /** @brief Pointer to the command function. */
  void (*pFunc)(const char* kpArgs);
} S_ShellCommand;

/** @brief Defines the parsed parameters for the ping command. */
typedef struct
{
  /** @brief Number of ICMP echo requests to send. */
  uint32_t count;
  /** @brief Interval between packets in nanoseconds. */
  uint64_t intervalNs;
  /** @brief Payload size in bytes. */
  size_t size;
  /** @brief Packet time-to-live value. */
  uint32_t ttl;
  /** @brief Reply timeout in milliseconds. */
  uint64_t timeoutMs;
  /** @brief Target hostname or IPv4 address string. */
  const char* pTarget;
} S_PingParams;

/** @brief Defines per-worker context for multi-threaded UDP RX/TX benchmarks. */
typedef struct
{
  /** @brief Worker index (0 or 1). */
  uint32_t workerId;
  /** @brief Target network device. */
  S_NetworkDevice* pDevice;
  /** @brief UDP port bound by this worker. */
  uint16_t localPort;
  /** @brief Remote UDP port targeted by this worker. */
  uint16_t remotePort;
  /** @brief Total packets processed by this worker. */
  uint64_t packetsProcessed;
  /** @brief Total payload bytes processed by this worker. */
  uint64_t bytesProcessed;
  /** @brief Elapsed time in nanoseconds for this worker. */
  uint64_t elapsedNs;
  /** @brief Atomic completion flag set when the worker finishes. */
  T_U32Atomic done;
} S_NetBenchWorkerCtx;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Tokenizes a whitespace-delimited argument string into an argument array.
 *
 * @param[in] kpArgs The raw argument string.
 * @param[out] pOutArgs The output array of null-terminated tokens.
 * @param[in] maxArgs The maximum number of tokens to parse.
 * @param[out] pOverflow Set to true if extra tokens remained beyond maxArgs.
 *
 * @return The number of parsed tokens is returned.
 */
static uint32_t _TokenizeArgs(const char* kpArgs,
                              char        pOutArgs[][SHELL_INPUT_BUFFER_SIZE + 1],
                              uint32_t    maxArgs,
                              bool*       pOverflow);

/**
 * @brief Reads and prints the initial bytes of a block device node.
 *
 * @param[in] kpPath The VFS path to the storage device.
 */
static void _ReadDisk(const char* kpPath);

/**
 * @brief Parses command-line options for the ping command.
 *
 * @param[in] kpArgs The tokenized argument array.
 * @param[in] argCount The number of tokens in kpArgs.
 * @param[out] pPingParams The populated ping configuration structure.
 *
 * @return 0 on success, or -1 if an invalid option is encountered.
 */
static int32_t _PingParamsParse(const char    kpArgs[][SHELL_INPUT_BUFFER_SIZE + 1],
                                uint32_t      argCount,
                                S_PingParams* pPingParams);

/** @brief Worker thread routine for multi-threaded UDP TX benchmark. */
static void* _NetTXWorker(void* pArgs);
/** @brief Worker thread routine for multi-threaded UDP RX benchmark. */
static void* _NetRXWorker(void* pArgs);

/** @brief Executes the timer precision benchmark command. */
static void _ShellTimeTest(const char* kpArgs);
/** @brief Displays active kernel and user threads. */
static void _ShellDisplayThreads(const char* kpArgs);
/** @brief Displays the list of available shell commands. */
static void _ShellHelp(const char* kpArgs);
/** @brief Lists directory entries at the requested path. */
static void _ShellList(const char* kpArgs);
/** @brief Prints the contents of a file to the console. */
static void _ShellCat(const char* kpArgs);
/** @brief Mounts a device onto a VFS directory. */
static void _ShellMount(const char* kpArgs);
/** @brief Runs the network interface self-test command. */
static void _ShellTest(const char* kpArgs);
/** @brief Runs the UDP packet receive throughput benchmark. */
static void _ShellNetRX(const char* kpArgs);
/** @brief Runs the UDP packet transmit throughput benchmark. */
static void _ShellNetTX(const char* kpArgs);
/** @brief Starts or stops the DHCP client on the primary interface. */
static void _ShellDHCP(const char* kpArgs);
/** @brief Flushes the DNS cache or resolves a hostname. */
static void _ShellDNS(const char* kpArgs);
/** @brief Triggers a deliberate kernel panic for testing. */
static void _ShellPanic(const char* kpArgs);
/** @brief Sleeps for the specified number of nanoseconds. */
static void _ShellSleep(const char* kpArgs);
/** @brief Displays virtual-to-physical page mappings for a thread ID. */
static void _ShellGetMapping(const char* kpArgs);
/** @brief Draws a test gradient pattern on the VESA framebuffer device. */
static void _ShellDrawTest(const char* kpArgs);
/** @brief Reads initial sectors from detected storage partitions. */
static void _ShellReadDisk(const char* kpArgs);
/** @brief Sends ICMP echo requests to a target host. */
static void _ShellPing(const char* kpArgs);
/** @brief Shuts down the system cleanly. */
static void _ShellSystemShutdown(const char* kpArgs);
/** @brief Parses and dispatches the command currently in sInputBuffer. */
static void _ShellExecuteCommand(void);
/** @brief Reads an interactive command line from the console. */
static void _ShellGetCommand(void);

/**
 * @brief Entry point for the kernel shell thread.
 *
 * @details Entry point for the kernel shell thread. This function is executed
 * in a separate thread and handles the shell input and command execution.
 *
 * @param[in] pArgs Pointer to the arguments passed to the shell thread, usually
 * NULL.
 *
 * @return This function does not return. It runs indefinitely until the shell
 * terminates the thread.
 */
static void* _ShellEntry(void* pArgs);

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
static size_t sInputBufferCursor = 0;

/** @brief Shared scratch packet buffer for network commands. */
static uint8_t sPacketBuffer[SHELL_PACKET_BUFFER_SIZE];

/** @brief Array of available shell commands. */
static const S_ShellCommand sCommands[] =
{
  {"tasks",    "Display the current threads",          _ShellDisplayThreads},
  {"timePrec", "Timer precision test",                 _ShellTimeTest},
  {"ls",       "List files in a path",                 _ShellList},
  {"mount",    "Mount a device",                       _ShellMount},
  {"cat",      "Cat a file",                           _ShellCat},
  {"test",     "Run network interface test",           _ShellTest},
  {"netrx",    "Network receive test",                 _ShellNetRX},
  {"nettx",    "Network transmit test",                _ShellNetTX},
  {"panic",    "Generate a kernel panic",              _ShellPanic},
  {"sleep",    "Sleep for ns time",                    _ShellSleep},
  {"map",      "Get a thread memory mapping",          _ShellGetMapping},
  {"draw",     "Draw a test pattern",                  _ShellDrawTest},
  {"rdisk",    "Read storage partitions",              _ShellReadDisk},
  {"shutdown", "Shutdown the system",                  _ShellSystemShutdown},
  {"dhcp",     "Test DHCP functionality",              _ShellDHCP},
  {"dns",      "Test DNS functionality",               _ShellDNS},
  {"ping",     "Test ICMP ping functionality",         _ShellPing},
  {"help",     "Display this help",                    _ShellHelp},
  {NULL,       NULL,                                   NULL}
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static uint32_t _TokenizeArgs(const char* kpArgs,
                              char        pOutArgs[][SHELL_INPUT_BUFFER_SIZE + 1],
                              uint32_t    maxArgs,
                              bool*       pOverflow)
{
  uint32_t argCount;
  size_t   length;
  size_t   i;
  size_t   tokenStart;

  argCount = 0;
  if (pOverflow != NULL)
  {
    *pOverflow = false;
  }

  if (kpArgs == NULL || maxArgs == 0)
  {
    return 0;
  }

  length = strnlen(kpArgs, SHELL_INPUT_BUFFER_SIZE);
  i      = 0;

  while (i < length)
  {
    while (i < length && kpArgs[i] == ' ')
    {
      ++i;
    }
    if (i >= length)
    {
      break;
    }

    if (argCount >= maxArgs)
    {
      if (pOverflow != NULL)
      {
        *pOverflow = true;
      }
      break;
    }

    tokenStart = i;
    while (i < length && kpArgs[i] != ' ')
    {
      ++i;
    }

    memcpy(pOutArgs[argCount], kpArgs + tokenStart, i - tokenStart);
    pOutArgs[argCount][i - tokenStart] = 0;
    ++argCount;
  }

  return argCount;
}

static void _ReadDisk(const char* kpPath)
{
  int32_t fd;
  char    buffer[100];
  ssize_t ret;

  fd = VFSOpen(kpPath, O_RDONLY, 0);
  if (fd < 0)
  {
    KPrintf("Failed to open %s (err: %d)\n", kpPath, fd);
    return;
  }

  ret = VFSRead(fd, buffer, sizeof(buffer) - 1);
  if (ret > 0)
  {
    buffer[ret] = 0;
    KPrintf("Read from %s: %s\n", kpPath, buffer);
  }
  else
  {
    KPrintf("Failed to read from %s (err: %zd)\n", kpPath, ret);
  }

  if (VFSClose(fd) != 0)
  {
    KPrintf("Error closing file: %s\n", kpPath);
  }
}

static void _ShellSleep(const char* kpArgs)
{
  uint64_t timeNs;
  E_Return error;

  if (kpArgs == NULL || *kpArgs == 0)
  {
    KPrintf("Error: sleep <nanoseconds>\n");
    return;
  }

  timeNs = strtoul(kpArgs, NULL, 10);
  error  = SleepNs(timeNs, NULL);
  if (error != NO_ERROR)
  {
    KPrintf("Error: %d\n", error);
  }
}

static void _ShellPanic(const char* kpArgs)
{
  (void)kpArgs;
  PANIC(NO_ERROR, MODULE_NAME, "Kernel Shell Panic Generator", false, false);
}

static void _ShellTest(const char* kpArgs)
{
  const char* kpDevName;
  int32_t     fd;
  ssize_t     ret;
  uint64_t    macAddress;
  bool        linkStatus;

  (void)kpArgs;

  kpDevName = "/dev/net/enp0s4";
  fd = VFSOpen(kpDevName, O_RDWR, 0);
  if (fd < 0)
  {
    kpDevName = "/dev/net/enp0s3";
    fd = VFSOpen(kpDevName, O_RDWR, 0);
    if (fd < 0)
    {
      KPrintf("Failed to open /dev/net/enp0s3 and /dev/net/enp0s4\n");
      return;
    }
  }

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_LINK_STATUS, &linkStatus);
  if (ret != 0)
  {
    KPrintf("Failed to get link status for %s\n", kpDevName);
  }
  else
  {
    KPrintf("Link status for %s: %s\n", kpDevName, linkStatus ? "up" : "down");
  }

  if (VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_DOWN, NULL) != 0)
  {
    KPrintf("Failed to bring down interface %s\n", kpDevName);
  }
  if (VFSIOCTL(fd, VFS_IOCTL_NET_IFACE_UP, NULL) != 0)
  {
    KPrintf("Failed to bring up interface %s\n", kpDevName);
  }

  SleepNs(2000000000ULL, NULL);

  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_LINK_STATUS, &linkStatus);
  if (ret != 0)
  {
    KPrintf("Failed to get link status for %s\n", kpDevName);
  }
  else
  {
    KPrintf("Link status for %s: %s\n", kpDevName, linkStatus ? "up" : "down");
  }

  macAddress = 0;
  ret = VFSIOCTL(fd, VFS_IOCTL_NET_GET_MAC_ADDRESS, &macAddress);
  if (ret == 8)
  {
    KPrintf("MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
            (uint32_t)(macAddress & 0xFFU),
            (uint32_t)((macAddress >> 8) & 0xFFU),
            (uint32_t)((macAddress >> 16) & 0xFFU),
            (uint32_t)((macAddress >> 24) & 0xFFU),
            (uint32_t)((macAddress >> 32) & 0xFFU),
            (uint32_t)((macAddress >> 40) & 0xFFU));
  }
  else
  {
    KPrintf("Failed to get MAC address for %s\n", kpDevName);
  }

  VFSClose(fd);
  KPrintf("Kernel Shell Test Command Executed\n");
}

static void _ShellNetRX(const char* kpArgs)
{
  S_NetworkDevice*    pDevice;
  S_KernelThread*     pThreads[SHELL_NET_WORKERS];
  S_NetBenchWorkerCtx ctx[SHELL_NET_WORKERS];
  S_CPUMask           cpuMask;
  char                name[32];
  uint32_t            cpuCount;
  uint32_t            w;
  uint64_t            totalPackets;
  uint64_t            totalBytes;
  uint64_t            maxElapsedNs;
  uint64_t            elapsedUs;
  uint64_t            totalKib;
  E_Return            err;

  (void)kpArgs;

  pDevice = IPV4GetRouteDevice(0x0200A8C0U);
  if (pDevice == NULL)
  {
    KPrintf("Error: No route to 192.168.0.2\n");
    return;
  }

  cpuCount = CPUGetCount();
  memset(ctx, 0, sizeof(ctx));

  KPrintf("Starting %u-thread UDP RX benchmark on ports 12345 & 12346\n",
          SHELL_NET_WORKERS);

  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    ctx[w].workerId   = w;
    ctx[w].pDevice    = pDevice;
    ctx[w].localPort  = (uint16_t)(12345U + w);
    ctx[w].remotePort = (uint16_t)(12345U + w);
    ctx[w].done       = 0U;

    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, w % cpuCount);
    snprintf(name, sizeof(name), "netrx-%u", w);

    err = CreateThread(&pThreads[w],
                       true,
                       SHELL_NET_WORKER_PRIORITY,
                       name,
                       SHELL_THREAD_STACK_SIZE,
                       cpuMask,
                       _NetRXWorker,
                       &ctx[w],
                       NULL);
    if (err != NO_ERROR)
    {
      KPrintf("Error: Failed to spawn RX worker %u (%d)\n", w, err);
      AtomicExchange32(&ctx[w].done, 1U);
    }
  }

  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    while (AtomicLoad32(&ctx[w].done) == 0U)
    {
      SleepNs(10000000ULL, NULL);
    }
  }

  totalPackets = 0;
  totalBytes   = 0;
  maxElapsedNs = 1ULL;
  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    KPrintf("[RX-%u] packets=%llu, elapsed=%llu ns\n",
            w,
            ctx[w].packetsProcessed,
            ctx[w].elapsedNs);
    totalPackets += ctx[w].packetsProcessed;
    totalBytes   += ctx[w].bytesProcessed;
    if (ctx[w].elapsedNs > maxElapsedNs)
    {
      maxElapsedNs = ctx[w].elapsedNs;
    }
  }

  KPrintf("Received %llu UDP packets across %u threads in %llu ns\n",
          totalPackets,
          SHELL_NET_WORKERS,
          maxElapsedNs);
  if (totalPackets > 0ULL)
  {
    totalKib  = totalBytes / 1024ULL;
    elapsedUs = (maxElapsedNs > 1000ULL) ? (maxElapsedNs / 1000ULL) : 1ULL;
    KPrintf("Average time per packet: %llu ns\n", maxElapsedNs / totalPackets);
    KPrintf("Average speed: %llu Mbps\n",
            (totalKib * 8ULL * 1000000ULL) / (elapsedUs * 1024ULL));
  }
  KPrintf("Total bytes received: %llu\n", totalBytes);
}

static void* _NetTXWorker(void* pArgs)
{
  S_NetBenchWorkerCtx* pCtx;
  T_UDPHandle          handle;
  ssize_t              ret;
  uint64_t             startTime;
  uint64_t             endTime;
  uint32_t             i;
  S_UDPBatchPacket     packets[64];
  const uint32_t       kSinglePacketsPerWorker = 250000U;
  const uint32_t       kBatchesPerWorker       = 5000U;

  pCtx = (S_NetBenchWorkerCtx*)pArgs;

  handle = UDPCreate();
  if (handle == 0)
  {
    KPrintf("[TX-%u] Error: Failed to create UDP socket\n", pCtx->workerId);
    AtomicExchange32(&pCtx->done, 1U);
    return NULL;
  }

  ret = UDPBind(handle, pCtx->pDevice, 0x2900A8C0U, pCtx->localPort);
  KPrintf("[TX-%u] Bound to 192.168.0.41:%u, ret=%zd\n",
          pCtx->workerId,
          pCtx->localPort,
          ret);
  if (ret < 0)
  {
    UDPClose(handle);
    AtomicExchange32(&pCtx->done, 1U);
    return NULL;
  }

  startTime = TimeGetUptime();
  for (i = 0; i < kSinglePacketsPerWorker; ++i)
  {
    ret = UDPSendTo(handle,
                    pCtx->pDevice,
                    sPacketBuffer,
                    1472U,
                    0x0200A8C0U,
                    pCtx->remotePort,
                    true);
    if (ret < 0)
    {
      KPrintf("[TX-%u] UDPSendTo failed at packet %u (err: %zd)\n",
              pCtx->workerId,
              i,
              ret);
    }
  }
  endTime                = TimeGetUptime();
  pCtx->elapsedNs        = (endTime > startTime) ? (endTime - startTime) : 1ULL;
  pCtx->packetsProcessed = kSinglePacketsPerWorker;
  pCtx->bytesProcessed   = (uint64_t)kSinglePacketsPerWorker * 1472ULL;

  for (i = 0; i < 64U; ++i)
  {
    packets[i].pBuffer = sPacketBuffer;
    packets[i].toSend  = 1472U;
    packets[i].dstIp   = 0x0200A8C0U;
    packets[i].dstPort = pCtx->remotePort;
  }

  startTime = TimeGetUptime();
  for (i = 0; i < kBatchesPerWorker; ++i)
  {
    ret = UDPSendBatchTo(handle, pCtx->pDevice, packets, 64U, true);
    if (ret < 0)
    {
      KPrintf("[TX-%u] UDPSendBatchTo failed at batch %u (err: %zd)\n",
              pCtx->workerId,
              i,
              ret);
    }
  }
  endTime                 = TimeGetUptime();
  pCtx->elapsedNs        += (endTime > startTime) ? (endTime - startTime) : 1ULL;
  pCtx->packetsProcessed += (uint64_t)kBatchesPerWorker * 64ULL;
  pCtx->bytesProcessed   += (uint64_t)kBatchesPerWorker * 64ULL * 1472ULL;

  UDPClose(handle);
  AtomicExchange32(&pCtx->done, 1U);
  return NULL;
}

static void* _NetRXWorker(void* pArgs)
{
  S_NetBenchWorkerCtx* pCtx;
  uint8_t*             pRxBuf;
  T_UDPHandle          handle;
  ssize_t              ret;
  uint64_t             startTime;
  uint64_t             endTime;
  uint64_t             elapsedNs;
  uint32_t             i;
  const uint32_t       kPacketsPerWorker = 2500000U;

  pCtx   = (S_NetBenchWorkerCtx*)pArgs;
  pRxBuf = KMalloc(SHELL_PACKET_BUFFER_SIZE);
  if (pRxBuf == NULL)
  {
    KPrintf("[RX-%u] Error: Failed to allocate RX buffer\n", pCtx->workerId);
    AtomicExchange32(&pCtx->done, 1U);
    return NULL;
  }

  handle = UDPCreate();
  if (handle == 0)
  {
    KPrintf("[RX-%u] Error: Failed to create UDP socket\n", pCtx->workerId);
    KFree(pRxBuf);
    AtomicExchange32(&pCtx->done, 1U);
    return NULL;
  }

  ret = UDPBind(handle, pCtx->pDevice, IPV4_ADDR_ANY, pCtx->localPort);
  KPrintf("[RX-%u] Bound to port %u, ret=%zd\n",
          pCtx->workerId,
          pCtx->localPort,
          ret);
  if (ret < 0)
  {
    UDPClose(handle);
    KFree(pRxBuf);
    AtomicExchange32(&pCtx->done, 1U);
    return NULL;
  }

  startTime = TimeGetUptime();

  for (i = 0; i < kPacketsPerWorker; ++i)
  {
    if (i != 0U && (i % 50000U) == 0U)
    {
      endTime   = TimeGetUptime();
      elapsedNs = (endTime > startTime) ? (endTime - startTime) : 1ULL;
      KPrintf("[RX-%u] %u%% - Speed: %llu Mbps\n",
              pCtx->workerId,
              (i * 100U) / kPacketsPerWorker,
              ((pCtx->bytesProcessed / 1024ULL) * 8ULL * 1000000000ULL) /
              (elapsedNs * 1024ULL));
    }

    ret = UDPReceiveFrom(handle,
                         pRxBuf,
                         1472U,
                         NULL,
                         NULL,
                         true,
                         10000ULL);
    if (i == 0U)
    {
      startTime = TimeGetUptime();
    }
    if (ret < 0)
    {
      KPrintf("[RX-%u] UDPReceiveFrom failed at packet %u (err: %zd)\n",
              pCtx->workerId,
              i,
              ret);
      break;
    }
    pCtx->bytesProcessed += (uint64_t)ret;
    ++pCtx->packetsProcessed;
  }

  endTime         = TimeGetUptime();
  pCtx->elapsedNs = (endTime > startTime) ? (endTime - startTime) : 1ULL;

  UDPClose(handle);
  KFree(pRxBuf);
  AtomicExchange32(&pCtx->done, 1U);
  return NULL;
}

static void _ShellNetTX(const char* kpArgs)
{
  S_NetworkDevice*    pDevice;
  S_KernelThread*     pThreads[SHELL_NET_WORKERS];
  S_NetBenchWorkerCtx ctx[SHELL_NET_WORKERS];
  S_CPUMask           cpuMask;
  char                name[32];
  uint32_t            cpuCount;
  uint32_t            w;
  uint64_t            totalPackets;
  uint64_t            totalBytes;
  uint64_t            maxElapsedNs;
  E_Return            err;

  (void)kpArgs;

  pDevice = IPV4GetRouteDevice(0x0200A8C0U);
  if (pDevice == NULL)
  {
    KPrintf("Error: No route to 192.168.0.2\n");
    return;
  }

  cpuCount = CPUGetCount();
  memset(ctx, 0, sizeof(ctx));

  KPrintf("Starting %u-thread UDP TX benchmark to 192.168.0.2\n",
          SHELL_NET_WORKERS);

  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    ctx[w].workerId   = w;
    ctx[w].pDevice    = pDevice;
    ctx[w].localPort  = (uint16_t)(12345U + w);
    ctx[w].remotePort = (uint16_t)(12345U + w);
    ctx[w].done       = 0U;

    CPU_MASK_RESET(cpuMask);
    CPU_MASK_SET(cpuMask, w % cpuCount);
    snprintf(name, sizeof(name), "nettx-%u", w);

    err = CreateThread(&pThreads[w],
                       true,
                       SHELL_NET_WORKER_PRIORITY,
                       name,
                       SHELL_THREAD_STACK_SIZE,
                       cpuMask,
                       _NetTXWorker,
                       &ctx[w],
                       NULL);
    if (err != NO_ERROR)
    {
      KPrintf("Error: Failed to spawn TX worker %u (%d)\n", w, err);
      AtomicExchange32(&ctx[w].done, 1U);
    }
  }

  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    while (AtomicLoad32(&ctx[w].done) == 0U)
    {
      SleepNs(10000000ULL, NULL);
    }
  }

  totalPackets = 0;
  totalBytes   = 0;
  maxElapsedNs = 1ULL;
  for (w = 0; w < SHELL_NET_WORKERS; ++w)
  {
    totalPackets += ctx[w].packetsProcessed;
    totalBytes   += ctx[w].bytesProcessed;
    if (ctx[w].elapsedNs > maxElapsedNs)
    {
      maxElapsedNs = ctx[w].elapsedNs;
    }
  }

  KPrintf("Sent %llu UDP packets across %u threads in %llu ns\n",
          totalPackets,
          SHELL_NET_WORKERS,
          maxElapsedNs);
  if (totalPackets > 0ULL)
  {
    KPrintf("Average time per packet: %llu ns\n", maxElapsedNs / totalPackets);
    KPrintf("Average speed: %llu Mbps\n",
            ((totalBytes / 1024ULL) * 8ULL * 1000000ULL) /
            ((maxElapsedNs / 1000ULL) * 1024ULL));
  }
}

static void _ShellDHCP(const char* kpArgs)
{
  int32_t          retVal;
  S_NetworkDevice* pDevice;
  uint32_t         argCount;
  bool             overflow;
  char             argsVal[1][SHELL_INPUT_BUFFER_SIZE + 1];

  argCount = _TokenizeArgs(kpArgs, argsVal, 1U, &overflow);
  if (argCount != 1U || overflow == true)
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
    KPrintf("Starting DHCP on device: %s\n", pDevice->pName);
    retVal = DHCPAcquireAddress(pDevice, 5000ULL);
    KPrintf("Finished DHCP on device: %s (status: %d)\n",
            pDevice->pName,
            retVal);
    KPrintf("IP Address: %u.%u.%u.%u\n",
            pDevice->ipv4Address & 0xFFU,
            (pDevice->ipv4Address >> 8) & 0xFFU,
            (pDevice->ipv4Address >> 16) & 0xFFU,
            (pDevice->ipv4Address >> 24) & 0xFFU);
    KPrintf("Subnet Mask: %u.%u.%u.%u\n",
            pDevice->ipv4Netmask & 0xFFU,
            (pDevice->ipv4Netmask >> 8) & 0xFFU,
            (pDevice->ipv4Netmask >> 16) & 0xFFU,
            (pDevice->ipv4Netmask >> 24) & 0xFFU);
    KPrintf("Gateway: %u.%u.%u.%u\n",
            pDevice->ipv4Gateway & 0xFFU,
            (pDevice->ipv4Gateway >> 8) & 0xFFU,
            (pDevice->ipv4Gateway >> 16) & 0xFFU,
            (pDevice->ipv4Gateway >> 24) & 0xFFU);
    KPrintf("DNS Server: %u.%u.%u.%u | %u.%u.%u.%u\n",
            pDevice->ipv4DnsPrimary & 0xFFU,
            (pDevice->ipv4DnsPrimary >> 8) & 0xFFU,
            (pDevice->ipv4DnsPrimary >> 16) & 0xFFU,
            (pDevice->ipv4DnsPrimary >> 24) & 0xFFU,
            pDevice->ipv4DnsSecondary & 0xFFU,
            (pDevice->ipv4DnsSecondary >> 8) & 0xFFU,
            (pDevice->ipv4DnsSecondary >> 16) & 0xFFU,
            (pDevice->ipv4DnsSecondary >> 24) & 0xFFU);
  }
  else if (strcmp(argsVal[0], "stop") == 0)
  {
    KPrintf("Stopping DHCP client\n");
    retVal = DHCPRelease(pDevice);
    if (retVal != NO_ERROR)
    {
      KPrintf("Failed to stop DHCP client: %d\n", retVal);
    }
  }
  else
  {
    KPrintf("Error: dhcp [start | stop]\n");
  }
}

static void _ShellDNS(const char* kpArgs)
{
  int32_t  retVal;
  uint32_t argCount;
  bool     overflow;
  char     argsVal[1][SHELL_INPUT_BUFFER_SIZE + 1];
  uint8_t  ip[16];

  argCount = _TokenizeArgs(kpArgs, argsVal, 1U, &overflow);
  if (argCount != 1U || overflow == true)
  {
    KPrintf("Error: dns [flush | hostname]\n");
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
      KPrintf("Failed to resolve IPv4 for %s (error: %d)\n",
              argsVal[0],
              retVal);
      return;
    }
    KPrintf("Resolved IPv4 for %s: %u.%u.%u.%u\n",
            argsVal[0],
            ip[0], ip[1], ip[2], ip[3]);

    retVal = DNSResolveIPv6(argsVal[0], ip);
    if (retVal != NO_ERROR)
    {
      KPrintf("Failed to resolve IPv6 for %s (error: %d)\n",
              argsVal[0],
              retVal);
      return;
    }
    KPrintf("Resolved IPv6 for %s: %02X%02X:%02X%02X:%02X%02X:%02X%02X:"
            "%02X%02X:%02X%02X:%02X%02X:%02X%02X\n",
            argsVal[0],
            ip[0], ip[1], ip[2], ip[3], ip[4], ip[5], ip[6], ip[7],
            ip[8], ip[9], ip[10], ip[11], ip[12], ip[13], ip[14], ip[15]);
  }
}

static void _ShellReadDisk(const char* kpArgs)
{
  (void)kpArgs;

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

static void _ShellCat(const char* kpArgs)
{
  int32_t fd;
  ssize_t ret;
  char    buffer[100];

  if (kpArgs == NULL || *kpArgs == 0)
  {
    KPrintf("Error: cat <file_path>\n");
    return;
  }

  fd = VFSOpen(kpArgs, O_RDONLY, 0);
  if (fd >= 0)
  {
    while ((ret = VFSRead(fd, buffer, sizeof(buffer) - 1)) > 0)
    {
      buffer[ret] = 0;
      KPrintf("%s", buffer);
    }
    if (ret < 0)
    {
      KPrintf("\nError reading file: %s (err: %zd)\n", kpArgs, ret);
    }
    else
    {
      KPrintf("\n");
    }

    if (VFSClose(fd) != 0)
    {
      KPrintf("Error closing file: %s\n", kpArgs);
    }
  }
  else
  {
    KPrintf("Failed to open %s (err: %d)\n", kpArgs, fd);
  }
}

static void _ShellMount(const char* kpArgs)
{
  E_Return retVal;
  uint32_t argCount;
  bool     overflow;
  char     argsVal[3][SHELL_INPUT_BUFFER_SIZE + 1];

  argCount = _TokenizeArgs(kpArgs, argsVal, 3U, &overflow);
  if (argCount != 3U || overflow == true)
  {
    KPrintf("Error: mount <dev_path> <dir_path> <fs_name>\n");
    return;
  }

  KPrintf("Mounting %s to %s (fs: %s)\n", argsVal[0], argsVal[1], argsVal[2]);

  retVal = VFSMount(argsVal[1], argsVal[0], argsVal[2]);
  if (retVal != NO_ERROR)
  {
    KPrintf("Failed to mount: %d\n", retVal);
  }
}

static void _ShellList(const char* kpArgs)
{
  int32_t          fd;
  S_DirectoryEntry dirEnt;
  int32_t          ret;

  if (kpArgs == NULL || *kpArgs == 0)
  {
    KPrintf("Error: ls <dir_path>\n");
    return;
  }

  fd = VFSOpen(kpArgs, O_RDONLY, 0);
  if (fd < 0)
  {
    KPrintf("Failed to open %s (err: %d)\n", kpArgs, fd);
    return;
  }

  while ((ret = VFSReaddir(fd, &dirEnt)) > 0)
  {
    KPrintf("%s\n", dirEnt.pName);
  }
  if (ret < 0)
  {
    KPrintf("Error reading directory %s (err: %d)\n", kpArgs, ret);
  }

  if (VFSClose(fd) != 0)
  {
    KPrintf("Error closing directory: %s\n", kpArgs);
  }
}

static void _ShellHelp(const char* kpArgs)
{
  size_t i;

  (void)kpArgs;

  for (i = 0; sCommands[i].pCommandName != NULL; ++i)
  {
    KPrintf("%-10s - %s\n",
            sCommands[i].pCommandName,
            sCommands[i].pDescription);
  }
}

static void _ShellTimeTest(const char* kpArgs)
{
  uint32_t i;
  uint64_t time;
  uint64_t s;
  uint64_t ms;
  uint64_t us;
  uint64_t ns;
  uint64_t oldTime;
  uint64_t tmp;

  (void)kpArgs;

  oldTime = TimeGetUptime();
  for (i = 0; i < 1000U; ++i)
  {
    tmp     = TimeGetUptime();
    time    = tmp - oldTime;
    oldTime = tmp;
    s       = time / 1000000000ULL;
    ms      = (time % 1000000000ULL) / 1000000ULL;
    us      = (time % 1000000ULL) / 1000ULL;
    ns      = time % 1000ULL;
    KPrintf("Time: %llu | %llu.%03llu.%03llu.%03llu\n", time, s, ms, us, ns);
  }
}

static void _ShellDisplayThreads(const char* kpArgs)
{
#if 0
  size_t       threadCount;
  size_t       i;
  size_t       j;
  size_t       nameLen;
  uint32_t     prio;
  int32_t*     pThreadTable;
  S_ThreadInfo threadInfo;

  (void)kpArgs;

  threadCount = SchedulerGetThreadCount();
  if (threadCount == 0U)
  {
    KPrintf("No active threads.\n");
    return;
  }

  pThreadTable = KMalloc(sizeof(int32_t) * threadCount);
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

      KPrintf("| %5d | %5d | %s",
              threadInfo.pid,
              threadInfo.tid,
              threadInfo.pName);

      nameLen = strnlen(threadInfo.pName, THREAD_NAME_MAX_LENGTH);
      for (j = nameLen; j < 31U; ++j)
      {
        KPrintf(" ");
      }

      switch (threadInfo.type)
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

      KPrintf("  %3u |", threadInfo.priority);

      switch (threadInfo.currentState)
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
        KPrintf(" %3u |", threadInfo.schedCpu);
      }
      else
      {
        KPrintf("   * |");
      }

      KPrintf(" K: 0x%016llX |\n", (unsigned long long)threadInfo.kStack);
      if (threadInfo.uStack != (uintptr_t)NULL)
      {
        KPrintf("|       |       |                                |        |      |          |     | U: 0x%016llX |\n",
                (unsigned long long)threadInfo.uStack);
      }

      KPrintf("#---------------------------------------------------------------------------------------------------------#\n");
    }
  }

  KFree(pThreadTable);
#endif
  (void)kpArgs;
  KPrintf("Kernel Shell Display Threads Command Executed\n");
}

static void _ShellGetMapping(const char* kpArgs)
{
# if 0
  int32_t          tid;
  size_t           infoSize;
  size_t           i;
  S_MemoryPageInfo infos[SHELL_MAX_MAP_PAGES];
  S_KernelThread*  pThread;

  if (kpArgs == NULL || *kpArgs == 0)
  {
    KPrintf("Error: map <tid>\n");
    return;
  }

  tid     = (int32_t)strtol(kpArgs, NULL, 10);
  pThread = SchedulerGetThread(tid);
  if (pThread == NULL)
  {
    KPrintf("Cannot find thread with ID %d.\n", tid);
    return;
  }

  KPrintf("Thread ID: %d | Name: %s\n", pThread->tid, pThread->pName);

  infoSize = SHELL_MAX_MAP_PAGES;
  MemoryGetPagesInfo(pThread, infos, &infoSize);

  KPrintf("#--------------------------------------------------------------#\n");
  KPrintf("|      Physical      |      Virtual       |       Flags        |\n");
  KPrintf("#--------------------------------------------------------------#\n");

  for (i = 0; i < infoSize; ++i)
  {
    KPrintf("| 0x%016llX | 0x%016llX | 0x%016llX |\n",
            (unsigned long long)infos[i].physAddress,
            (unsigned long long)infos[i].virtAddress,
            (unsigned long long)infos[i].flags);
  }
  KPrintf("#--------------------------------------------------------------#\n");
#endif
  (void)kpArgs;
  KPrintf("Kernel Shell Get Mapping Command Executed\n");
}

static void _ShellSystemShutdown(const char* kpArgs)
{
  (void)kpArgs;
  KPrintf("Shutting down the system...\n");
  SystemShutdown();
}

static int32_t _PingParamsParse(const char    kpArgs[][SHELL_INPUT_BUFFER_SIZE + 1],
                                uint32_t      argCount,
                                S_PingParams* pPingParams)
{
  uint32_t i;

  for (i = 0; i < argCount; ++i)
  {
    if (strcmp(kpArgs[i], "-c") == 0 && (i + 1U) < argCount)
    {
      pPingParams->count = (uint32_t)strtoul(kpArgs[i + 1U], NULL, 10);
      ++i;
    }
    else if (strcmp(kpArgs[i], "-i") == 0 && (i + 1U) < argCount)
    {
      pPingParams->intervalNs = strtoul(kpArgs[i + 1U], NULL, 10) * 1000000ULL;
      ++i;
    }
    else if (strcmp(kpArgs[i], "-s") == 0 && (i + 1U) < argCount)
    {
      pPingParams->size = (size_t)strtoul(kpArgs[i + 1U], NULL, 10);
      ++i;
    }
    else if (strcmp(kpArgs[i], "-t") == 0 && (i + 1U) < argCount)
    {
      pPingParams->ttl = (uint32_t)strtoul(kpArgs[i + 1U], NULL, 10);
      ++i;
    }
    else if (strcmp(kpArgs[i], "-W") == 0 && (i + 1U) < argCount)
    {
      pPingParams->timeoutMs = strtoul(kpArgs[i + 1U], NULL, 10);
      ++i;
    }
    else if (kpArgs[i][0] != '-' && pPingParams->pTarget == NULL)
    {
      pPingParams->pTarget = kpArgs[i];
    }
    else
    {
      KPrintf("Error: Invalid argument: %s\n", kpArgs[i]);
      return -1;
    }
  }

  return 0;
}

static void _ShellPing(const char* kpArgs)
{
  S_PingParams     pingParams;
  char             argsVal[SHELL_MAX_ARGS][SHELL_INPUT_BUFFER_SIZE + 1];
  uint32_t         argCount;
  bool             overflow;
  uint32_t         ipV4Resolved;
  int32_t          retVal;
  S_NetworkDevice* pDevice;
  uint64_t         sendTimestamp;
  uint64_t         timeNow;
  S_NetBuffer*     pReplyBuffer;
  uint64_t         lostPackets;
  uint64_t         totalPackets;
  uint64_t         startTime;
  uint32_t         i;

  pingParams.count      = 4U;
  pingParams.intervalNs = 1000000000ULL;
  pingParams.size       = 56U;
  pingParams.ttl        = 64U;
  pingParams.timeoutMs  = 10000ULL;
  pingParams.pTarget    = NULL;

  argCount = _TokenizeArgs(kpArgs, argsVal, SHELL_MAX_ARGS, &overflow);
  if (overflow == true ||
      _PingParamsParse(argsVal, argCount, &pingParams) != 0 ||
      pingParams.pTarget == NULL)
  {
    KPrintf("Error: ping <host> -c [count] -i [interval_ms] -s [size] -t [ttl] -W [timeout_ms]\n");
    return;
  }

  if (pingParams.count == 0U)
  {
    KPrintf("Error: ping count must be greater than 0\n");
    return;
  }

  if (pingParams.size < sizeof(uint64_t) ||
      pingParams.size > SHELL_PACKET_BUFFER_SIZE)
  {
    KPrintf("Error: ping payload size must be between %zu and %u bytes\n",
            sizeof(uint64_t),
            SHELL_PACKET_BUFFER_SIZE);
    return;
  }

  retVal = DNSResolve(pingParams.pTarget, &ipV4Resolved);
  if (retVal != NO_ERROR)
  {
    KPrintf("Failed to resolve DNS for hostname: %s (error: %d)\n",
            pingParams.pTarget,
            retVal);
    return;
  }

  KPrintf("PING %s (%u.%u.%u.%u) with %zu bytes of data:\n",
          pingParams.pTarget,
          ipV4Resolved & 0xFFU,
          (ipV4Resolved >> 8) & 0xFFU,
          (ipV4Resolved >> 16) & 0xFFU,
          (ipV4Resolved >> 24) & 0xFFU,
          pingParams.size);

  pDevice = IPV4GetRouteDevice(ipV4Resolved);
  if (pDevice == NULL)
  {
    KPrintf("Error: No route to host %s (%u.%u.%u.%u)\n",
            pingParams.pTarget,
            ipV4Resolved & 0xFFU,
            (ipV4Resolved >> 8) & 0xFFU,
            (ipV4Resolved >> 16) & 0xFFU,
            (ipV4Resolved >> 24) & 0xFFU);
    return;
  }

  for (i = sizeof(uint64_t); i < pingParams.size; ++i)
  {
    sPacketBuffer[i] = (uint8_t)(i & 0xFFU);
  }

  lostPackets  = 0;
  totalPackets = pingParams.count;
  startTime    = TimeGetUptime();

  for (i = 0; i < pingParams.count; ++i)
  {
    pReplyBuffer  = NULL;
    sendTimestamp = TimeGetUptime();
    memcpy(sPacketBuffer, &sendTimestamp, sizeof(sendTimestamp));

    retVal = ICMPPing(pDevice,
                      pDevice->ipv4Address,
                      ipV4Resolved,
                      (uint8_t)pingParams.ttl,
                      (uint16_t)(i + 1U),
                      sPacketBuffer,
                      pingParams.size,
                      pingParams.timeoutMs,
                      &pReplyBuffer);
    timeNow = TimeGetUptime();

    if (pReplyBuffer != NULL)
    {
      NetBufferFree(pReplyBuffer);
    }

    if (retVal < 0)
    {
      KPrintf("Request timeout for icmp_seq %u\n", i + 1U);
      ++lostPackets;
    }
    else
    {
      KPrintf("%zu bytes from %s (%u.%u.%u.%u): icmp_seq=%u ttl=%u time=%llu ns\n",
              pingParams.size,
              pingParams.pTarget,
              ipV4Resolved & 0xFFU,
              (ipV4Resolved >> 8) & 0xFFU,
              (ipV4Resolved >> 16) & 0xFFU,
              (ipV4Resolved >> 24) & 0xFFU,
              i + 1U,
              pingParams.ttl,
              timeNow - sendTimestamp);
    }

    if ((i + 1U) < pingParams.count && pingParams.intervalNs > 0ULL)
    {
      SleepNs(pingParams.intervalNs, NULL);
    }
  }

  KPrintf("--- %s ping statistics ---\n", pingParams.pTarget);
  KPrintf("%llu packets transmitted, %llu packets received, %llu%% packet loss, time %llu ms\n",
          totalPackets,
          totalPackets - lostPackets,
          (lostPackets * 100ULL) / totalPackets,
          (TimeGetUptime() - startTime) / 1000000ULL);
}

static void _ShellExecuteCommand(void)
{
  size_t      cursor;
  size_t      start;
  size_t      cmdLen;
  size_t      i;
  char        command[SHELL_INPUT_BUFFER_SIZE + 1];
  const char* kpArgs;

  start = 0;
  while (start < sInputBufferCursor && sInputBuffer[start] == ' ')
  {
    ++start;
  }

  if (start >= sInputBufferCursor)
  {
    return;
  }

  cursor = start;
  cmdLen = 0;
  while (cursor < sInputBufferCursor && sInputBuffer[cursor] != ' ')
  {
    command[cmdLen++] = sInputBuffer[cursor++];
  }
  command[cmdLen] = 0;

  while (cursor < sInputBufferCursor && sInputBuffer[cursor] == ' ')
  {
    ++cursor;
  }
  kpArgs = &sInputBuffer[cursor];

  for (i = 0; sCommands[i].pCommandName != NULL; ++i)
  {
    if (strcmp(command, sCommands[i].pCommandName) == 0)
    {
      sCommands[i].pFunc(kpArgs);
      return;
    }
  }

  KPrintf("Unknown command: %s\n", command);
}

static void _ShellGetCommand(void)
{
  ssize_t       readCount;
  char          readChar;
  S_ColorScheme saveScheme;
  S_ColorScheme promptScheme;

  sInputBufferCursor      = 0;
  saveScheme.background   = BG_BLACK;
  saveScheme.foreground   = FG_WHITE;
  promptScheme.background = BG_BLACK;
  promptScheme.foreground = FG_CYAN;

  ConsoleGetColorScheme(&saveScheme);
  ConsoleSetColorScheme(&promptScheme);
  KPrintf("> ");
  KPrintfFlush();
  ConsoleSetColorScheme(&saveScheme);

  while (true)
  {
    readCount = ConsoleRead(&readChar, 1U);
    if (readCount > 0)
    {
      if (readChar == '\r' || readChar == '\n')
      {
        KPrintf("\n");
        break;
      }
      else if (readChar == 0x7F || readChar == '\b')
      {
        if (sInputBufferCursor > 0U)
        {
          --sInputBufferCursor;
          KPrintf("\b \b");
          KPrintfFlush();
        }
      }
      else if (sInputBufferCursor < SHELL_INPUT_BUFFER_SIZE)
      {
        sInputBuffer[sInputBufferCursor++] = readChar;
        KPrintf("%c", readChar);
        KPrintfFlush();
      }
    }
  }

  sInputBuffer[sInputBufferCursor] = 0;
}

static void* _ShellEntry(void* pArgs)
{
  (void)pArgs;

  /* Wait for all subsystems to finish initialization */
  SleepNs(100000ULL, NULL);

  KPrintf("\n==== ROOS Kernel Shell ==== Version %s\n", SHELL_VERSION);

  while (true)
  {
    _ShellGetCommand();
    _ShellExecuteCommand();
  }

  return NULL;
}

void KernelShellInit(void)
{
  E_Return        error;
  S_KernelThread* pShellThread;
  S_CPUMask       cpuMask;
  char            name[32] = "kshell";
  uint32_t        coreCount;

  CPU_MASK_RESET(cpuMask);
  for (coreCount = 0; coreCount < CPUGetCount(); ++coreCount)
  {
    CPU_MASK_SET(cpuMask, coreCount);
  }

  /* We don't keep the kernel shell thread handle; it is a child of the main
   * kernel thread (IDLE) and will be fully destroyed on exit without join.
   */
  error = CreateThread(&pShellThread,
                       true,
                       0,
                       name,
                       SHELL_THREAD_STACK_SIZE,
                       cpuMask,
                       _ShellEntry,
                       NULL,
                       NULL);
  if (error != NO_ERROR)
  {
    KERNEL_ERROR("Failed to create kernel shell thread. Error: %d\n", error);
  }
}

#include "DrawTest.inc"

/************************************ EOF *************************************/