/*******************************************************************************
 * @file KernelOutput.c
 *
 * @see KernelOutput.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 30/03/2023
 *
 * @version 2.1
 *
 * @brief Kernel's output methods.
 *
 * @details Simple output functions to print messages to screen. These are
 * really basic output too allow early kernel boot output and debug.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <CPU.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <Console.h>
#include <Critical.h>
#include <Scheduler.h>
#include <TimerManager.h>

/* Configuration files */
#include <config.h>

/* Header file */
#include <KernelOutput.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Defines the maximal size of the buffer before sending for a print. */
#define KPRINTF_BUFFER_SIZE 1024ULL

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/** @brief Output descriptor, used to define the handlers that manage outputs */
typedef struct
{
  /** @brief The handler used to print character. */
  void (*pPutc)(const char);
  /** @brief The handler used to print string. */
  void (*pPuts)(const char*);
  /** @brief The handler used to flush the output. */
  void (*pFlush)(void);
} S_KOutputDescriptor;

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Prints the tag for kernel output functions.
 *
 * @details Prints the tag for kernel output functions.
 *
 * @param[in] kpStr The formated string to print.
 * @param[in] ... The associated arguments to the formated string.
 */
static void _TagPrintf(const char* kpStr, ...);

/**
 * @brief Prints a formated string to the screen.
 *
 * @details Prints the desired string to the screen. This uses the generic
 * graphic driver to output data. This function is not thread safe and must be
 * called with interrupts disabled.
 *
 * @param[in] kpFmt The format string to output.
 * @param[in] args format's parameters.
 */
static void _VPrintfLocked(const char* kpFmt, __builtin_va_list args);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Stores the current output type. */
static S_KOutputDescriptor sCurrentOutput =
{
  .pPutc  = ConsolePutChar,
  .pPuts  = ConsolePutString,
  .pFlush = ConsoleFlush
};

/** @brief Stores the current buffer size */
static size_t sBufferSize = 0;

/** @brief Stores the current buffer size */
static char spBuffer[KPRINTF_BUFFER_SIZE];

/** @brief Spinlock used to protect the output functions. */
static T_Spinlock sOutputSpinlock = SPINLOCK_INIT_VALUE;

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _VPrintfLocked(const char* kpFmt, __builtin_va_list args)
{
  int written;

  written = vsnprintf(spBuffer + sBufferSize,
                      KPRINTF_BUFFER_SIZE - sBufferSize,
                      kpFmt,
                      args);
  if (written > 0)
  {
    if ((size_t)written >= KPRINTF_BUFFER_SIZE - sBufferSize)
    {
      sBufferSize = KPRINTF_BUFFER_SIZE - 1;
    }
    else
    {
      sBufferSize += (size_t)written;
    }
  }

  spBuffer[sBufferSize] = 0;
  sCurrentOutput.pPuts(spBuffer);
  sBufferSize = 0;
}

static void _TagPrintf(const char* kpFmt, ...)
{
  __builtin_va_list args;

  if (kpFmt != NULL)
  {
    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);
  }
}

void KPrintf(const char* kpFmt, ...)
{
  __builtin_va_list args;
  uint32_t          intState;

  if (kpFmt != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sOutputSpinlock);
    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);
    SpinlockReleaseISR(&sOutputSpinlock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void KPrintfError(const char* kpFmt, ...)
{
  __builtin_va_list args;
  S_ColorScheme     buffer;
  S_ColorScheme     newScheme;
  uint32_t          intState;

  if (kpFmt != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sOutputSpinlock);

    newScheme.foreground = FG_RED;
    newScheme.background = BG_BLACK;
    buffer.foreground    = FG_WHITE;
    buffer.background    = BG_BLACK;

    /* No need to test return value */
    ConsoleGetColorScheme(&buffer);

    /* Set REG on BLACK color scheme */
    ConsoleSetColorScheme(&newScheme);

    /* Print tag */
    _TagPrintf("[ERROR] ");

    /* Restore original screen color scheme */
    ConsoleSetColorScheme(&buffer);

    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);

    SpinlockReleaseISR(&sOutputSpinlock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void KPrintfSuccess(const char* kpFmt, ...)
{
  __builtin_va_list args;
  S_ColorScheme     buffer;
  S_ColorScheme     newScheme;
  uint32_t          intState;

  if (kpFmt != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sOutputSpinlock);
    newScheme.foreground = FG_GREEN;
    newScheme.background = BG_BLACK;
    buffer.foreground    = FG_WHITE;
    buffer.background    = BG_BLACK;

    /* No need to test return value */
    ConsoleGetColorScheme(&buffer);

    /* Set REG on BLACK color scheme */
    ConsoleSetColorScheme(&newScheme);

    /* Print tag */
    _TagPrintf("[OK] ");

    /* Restore original screen color scheme */
    ConsoleSetColorScheme(&buffer);

    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);

    SpinlockReleaseISR(&sOutputSpinlock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void KPrintfInfo(const char* kpFmt, ...)
{
  __builtin_va_list args;
  S_ColorScheme     buffer;
  S_ColorScheme     newScheme;
  uint32_t          intState;

  if (kpFmt != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sOutputSpinlock);

    newScheme.foreground = FG_CYAN;
    newScheme.background = BG_BLACK;
    buffer.foreground    = FG_WHITE;
    buffer.background    = BG_BLACK;

    /* No need to test return value */
    ConsoleGetColorScheme(&buffer);

    /* Set REG on BLACK color scheme */
    ConsoleSetColorScheme(&newScheme);

    /* Print tag */
    _TagPrintf("[INFO] ");

    /* Restore original screen color scheme */
    ConsoleSetColorScheme(&buffer);

    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);

    SpinlockReleaseISR(&sOutputSpinlock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void KPrintfDebug(const char* kpFmt, ...)
{
  __builtin_va_list args;
  S_ColorScheme     buffer;
  S_ColorScheme     newScheme;
  uint64_t          uptime;
  uint32_t          cpuId;
  uint32_t          intState;

  if (kpFmt != NULL)
  {
    KERNEL_ENTER_CRITICAL_LOCAL(intState);
    SpinlockAcquireISR(&sOutputSpinlock);

    newScheme.foreground = FG_YELLOW;
    newScheme.background = BG_BLACK;
    buffer.foreground    = FG_WHITE;
    buffer.background    = BG_BLACK;

    /* No need to test return value */
    ConsoleGetColorScheme(&buffer);

    /* Set REG on BLACK color scheme */
    ConsoleSetColorScheme(&newScheme);

    /* Print tag */
    if (SchedulerIsInitialized() == true)
    {
      cpuId = CPUGetId();
    }
    else
    {
      cpuId = 0;
    }
    uptime = TimeGetUptime();
    _TagPrintf("[DEBUG %u | %02llu.%03llu.%03llu.%03llu]",
                cpuId,
                uptime / 1000000000ULL,
                (uptime / 1000000ULL) % 1000ULL,
                (uptime / 1000ULL) % 1000ULL,
                uptime % 1000ULL);

    /* Restore original screen color scheme */
    ConsoleSetColorScheme(&buffer);

    /* Format the string */
    __builtin_va_start(args, kpFmt);
    _VPrintfLocked(kpFmt, args);
    __builtin_va_end(args);

    SpinlockReleaseISR(&sOutputSpinlock);
    KERNEL_EXIT_CRITICAL_LOCAL(intState);
  }
}

void KPrintfFlush(void)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);
  SpinlockAcquireISR(&sOutputSpinlock);

  spBuffer[sBufferSize] = 0;
  sCurrentOutput.pPuts(spBuffer);
  sCurrentOutput.pFlush();
  sBufferSize = 0;

  SpinlockReleaseISR(&sOutputSpinlock);
  KERNEL_EXIT_CRITICAL_LOCAL(intState);
}

/************************************ EOF *************************************/