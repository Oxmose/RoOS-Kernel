/*******************************************************************************
 * @file Keyboard.c
 *
 * @see Keyboard.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 03/07/2024
 *
 * @version 2.0
 *
 * @brief Keyboard driver (PS2/USB) for the kernel.
 *
 * @details Keyboard driver (PS2/USB) for the kernel. Enables the user inputs
 * through the keyboard.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/

/* Included headers */
#include <Panic.h>
#include <errno.h>
#include <X64Cpu.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <IOAPIC.h>
#include <VirtualFS.h>
#include <Interrupts.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <TimerManager.h>
#include <DriverManager.h>
#include <KernelSemaphore.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <Keyboard.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/

/** @brief Current module name */
#define MODULE_NAME "X86 Keyboard"

/** @brief Defines the maximal size of the keyboard input buffer */
#define KBD_INPUT_BUFFER_SIZE 128U

/** @brief Defines the read available status on the keyboard */
#define KBD_INT_STATUS_DATA_AVAILABLE 0x01U
/** @brief Defines the input buffer full status bit on the keyboard */
#define KBD_INT_STATUS_INPUT_FULL 0x02U
/** @brief Bounded spin timeout for PS/2 controller status polling */
#define KBD_POLL_TIMEOUT 100000U

/** @brief PS/2 extended scancode prefix */
#define KBD_SCANCODE_EXTENDED 0xE0U
/** @brief PS/2 key release bit mask */
#define KBD_SCANCODE_RELEASE_MASK 0x80U

/** @brief Keyboard specific key code: backspace. */
#define KEY_BACKSPACE '\b'
/** @brief Keyboard specific key code: tab. */
#define KEY_TAB '\t'
/** @brief Keyboard specific key code: return. */
#define KEY_RETURN '\n'
/** @brief Keyboard specific key code: left shift. */
#define KEY_LSHIFT 0x0400U
/** @brief Keyboard specific key code: right shift. */
#define KEY_RSHIFT 0x0500U
/** @brief Internal state flag: Left Shift is pressed */
#define KBD_FLAG_LSHIFT (1U << 0)
/** @brief Internal state flag: Right Shift is pressed */
#define KBD_FLAG_RSHIFT (1U << 1)
/** @brief Internal state flag: Previous scancode was 0xE0 prefix */
#define KBD_FLAG_EXTENDED (1U << 2)

/** @brief The IRQ number for the keyboard. */
#define KEYBOARD_IRQ_NUMBER 1U
/** @brief The keyboard command port. */
#define KEYBOARD_COMMAND_PORT 0x64U
/** @brief The keyboard data port. */
#define KEYBOARD_DATA_PORT 0x60U

/** @brief The VFS path for the keyboard. */
#define KEYBOARD_VFS_PATH "/dev/kbd"

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/** @brief Keyboard code to key mapping. */
typedef struct
{
  /** @brief Regular mapping. */
  uint16_t regular[128U];
  /** @brief Maj mapping. */
  uint16_t shifted[128U];
} S_KeyMapper;


/** @brief x86 Keyboard driver controller. */
typedef struct
{
  /** @brief The IRQ number of the keyboard interrupt. */
  uint32_t irqNumber;
  /** @brief Current start keyboard input buffer cursor */
  size_t inputBufferStartCursor;
  /** @brief Current end keyboard input buffer cursor */
  size_t inputBufferEndCursor;
  /** @brief Input buffer */
  uint8_t pInputBuffer[KBD_INPUT_BUFFER_SIZE];
  /** @brief Input buffer semaphore */
  S_KernelSemaphore inputBufferSem;
  /** @brief Keyboard state flags */
  uint32_t flags;
  /** @brief Stores the VFS driver */
  T_VFSDriver vfsDriver;
  /** @brief Buffer lock */
  T_Spinlock bufferLock;
} S_KeyboardController;

/*******************************************************************************
 * MACROS
 ******************************************************************************/

/**
 * @brief Assert macro used by the keyboard to ensure correctness of execution.
 *
 * @details Assert macro used by the keyboard to ensure correctness of
 * execution. Due to the critical nature of the keyboard, any error generates a
 * kernel panic.
 *
 * @param[in] COND The condition that should be true.
 * @param[in] MSG The message to display in case of kernel panic.
 * @param[in] ERROR The error code to use in case of kernel panic.
 */
#define KBD_ASSERT(COND, MSG, ERROR) {                    \
  if ((COND) == false)                                    \
  {                                                       \
    PANIC(ERROR, MODULE_NAME, MSG, true, false);          \
  }                                                       \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Attaches the keyboard driver to the system.
 *
 * @details Attaches the keyboard driver to the system. This function will
 * the keyboard command and data ports to initialize the keyboard hardware and
 * retreive the keyboard parameters.
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/**
 * @brief Handles a keyboard interrupt.
 *
 * @details Handles a keyboard interrupt. Fills the input buffer with the input
 * data and unblock a thread if it is blocked on the input.
 *
 * @return Returns if the scheduler must be called on return.
 */
static bool _KeyboardInterruptHandler(void);

/**
 * @brief Reads data from the keyboard input buffer.
 *
 * @details Reads data from the keyboard input buffer. The function returns the
 * number of bytes read. If the buffer is empty, the function is blocking until
 * the buffer is filled with the required number of bytes.
 *
 * @param[in] pDrvCtrl The driver to be used.
 * @param[out] pBuffer The buffer used to receive data.
 * @param[in] kBufferSize The number of bytes to read.
 *
 * @return The function returns the number of bytes read or a negative error
 * code on error.
 */
static ssize_t _KeyboardRead(void*        pDrvCtrl,
                             char*        pBuffer,
                             const size_t kBufferSize);

/**
 * @brief Parses a keyboard keycode.
 *
 * @details Parses the keycode given as parameter and execute the corresponding
 * action.
 *
 * @param[in] kKey The keycode to parse.
 *
 * @return When the keycode corresponds to a character, the chacater is
 * returned, otherwise, the NULL character is returned.
 */
static char _ManageKeycode(const uint8_t kKey);

/**
 * @brief Keyboard VFS open hook.
 *
 * @details Keyboard VFS open hook. This function returns a handle to control the
 * keyboard driver through VFS.
 *
 * @param[in, out] pDrvCtrl The keyboard driver that was registered in the VFS.
 * @param[in] kpPath The path in the keyboard driver mount point.
 * @param[in] flags The open flags, must be O_RDONLY.
 * @param[in] mode Unused.
 *
 * @return The function returns an internal handle used by the driver during
 * file operations.
 */
static void* _KeyboardVFSOpen(void*       pDrvCtrl,
                              const char* kpPath,
                              int         flags,
                              int         mode);

/**
 * @brief Keyboard VFS close hook.
 *
 * @details Keyboard VFS close hook. This function closes a handle that was
 * created when calling the open function.
 *
 * @param[in, out] pDrvCtrl The keyboard driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static int32_t _KeyboardVFSClose(void* pDrvCtrl, void* pHandle);

/**
 * @brief Keyboard VFS read hook.
 *
 * @details Keyboard VFS read hook. This function reads a string from the
 * keyboard.
 *
 * @param[in, out] pDrvCtrl The keyboard driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[out] pBuffer The buffer that receives the string to read.
 * @param[in] count The number of bytes of the string to read.
 *
 * @return The function returns the number of bytes read or a negative error
 * code on error.
 */
static ssize_t _KeyboardVFSRead(void*  pDrvCtrl,
                                void*  pHandle,
                                void*  pBuffer,
                                size_t count);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief Keyboard driver instance. */
static S_LayerDriver  sX86KeyboardDriver =
{
  .pName         = "X86 Keyboard Driver",
  .pDescription  = "X86 Keyboard Driver for roOs",
  .pVersion      = "2.0",
  .layer         = 2,
  .pDriverAttach = _Attach
};

/** @brief Tells if a keyboard is initialized. */
static bool sKeyboardInitialized = false;

/** @brief Stores the keyboard used for input, only one can be used */
static S_KeyboardController sInputCtrl;

/** @brief Keyboard map. */
static const S_KeyMapper ksQwertyMap =
{
    .regular =
    {
        0,
        0,   // ESCAPE
        '1',
        '2',
        '3',
        '4',
        '5',
        '6',
        '7',
        '8',
        '9',                      // 10
        '0',
        '-',
        '=',
        KEY_BACKSPACE,   // BACKSPACE
        KEY_TAB,   // TAB
        'q',
        'w',
        'e',
        'r',
        't',                    // 20
        'y',
        'u',
        'i',
        'o',
        'p',
        0,   // MOD ^
        0,   // MOD ¸
        KEY_RETURN,   // ENTER
        0,   // VER MAJ
        'a',                    // 30
        's',
        'd',
        'f',
        'g',
        'h',
        'j',
        'k',
        'l',
        ';',
        0,   // MOD `           // 40
        0,
        KEY_LSHIFT,   // LEFT SHIFT
        '<',
        'z',
        'x',
        'c',
        'v',
        'b',
        'n',
        'm',                    // 50
        ',',
        '.',
        0, // é
        KEY_RSHIFT,    // RIGHT SHIFT
        0,
        0,     // ALT left / right
        ' ',
        0,
        0,     // F1
        0,     // F2               // 60
        0,     // F3
        0,     // F4
        0,     // F5
        0,     // F6
        0,     // F7
        0,     // F8
        0,     // F9
        0,     // SCROLL LOCK
        0,     // PAUSE
        0,                     // 70
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,                  // 80
        0,
        0
    },

    .shifted =
    {
        0,
        0,   // ESCAPE
        '!',
        '"',
        '/',
        '$',
        '%',
        '?',
        '&',
        '*',
        '(',                      // 10
        ')',
        '_',
        '+',
        KEY_BACKSPACE,   // BACKSPACE
        KEY_TAB,         // TAB
        'Q',
        'W',
        'E',
        'R',
        'T',                    // 20
        'Y',
        'U',
        'I',
        'O',
        'P',
        0,   // MOD ^
        0,   // MOD ¨
        KEY_RETURN,   // ENTER
        0,   // VER MAJ
        'A',                    // 30
        'S',
        'D',
        'F',
        'G',
        'H',
        'J',
        'K',
        'L',
        ':',
        0,   // MOD `           // 40
        0,
        KEY_LSHIFT,   // LEFT SHIFT
        '>',
        'Z',
        'X',
        'C',
        'V',
        'B',
        'N',
        'M',                    // 50
        '\'',
        '.',
        0, // É
        KEY_RSHIFT,    // RIGHT SHIFT
        0,
        0,     // ALT left / right
        ' ',
        0,
        0,     // F1
        0,     // F2               // 60
        0,     // F3
        0,     // F4
        0,     // F5
        0,     // F6
        0,     // F7
        0,     // F8
        0,     // F9
        0,     // SCROLL LOCK
        0,     // PAUSE
        0,                     // 70
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,                  // 80
        0,
        0
    }
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static E_Return _Attach(void)
{
  E_Return retCode;
  E_Return error;
  int32_t  interruptLine;
  uint32_t timeout;

  if (sKeyboardInitialized == false)
  {
    /* Init structures */
    memset(&sInputCtrl, 0, sizeof(S_KeyboardController));

    /* Initialize the lock */
    SPINLOCK_INIT(sInputCtrl.bufferLock);

    /* Init buffer */
    sInputCtrl.inputBufferStartCursor = 0;
    sInputCtrl.inputBufferEndCursor   = 0;

    /* Flush any stale bytes from the PS/2 output buffer */
    timeout = KBD_POLL_TIMEOUT;
    while (((CPUPortReadByte(KEYBOARD_COMMAND_PORT) &
            KBD_INT_STATUS_DATA_AVAILABLE) != 0) && (timeout > 0U))
    {
      (void)CPUPortReadByte(KEYBOARD_DATA_PORT);
      --timeout;
    }

    /* Set typematic settings (value first, then port) */
    timeout = KBD_POLL_TIMEOUT;
    while (((CPUPortReadByte(KEYBOARD_COMMAND_PORT) &
            KBD_INT_STATUS_INPUT_FULL) != 0) && (timeout > 0U))
    {
      --timeout;
    }
    CPUPortWriteByte(0xF3, KEYBOARD_DATA_PORT);

    timeout = KBD_POLL_TIMEOUT;
    while (((CPUPortReadByte(KEYBOARD_COMMAND_PORT) &
            KBD_INT_STATUS_INPUT_FULL) != 0) && (timeout > 0U))
    {
      --timeout;
    }
    CPUPortWriteByte(0x20, KEYBOARD_DATA_PORT);

    timeout = KBD_POLL_TIMEOUT;
    while (((CPUPortReadByte(KEYBOARD_COMMAND_PORT) &
            KBD_INT_STATUS_DATA_AVAILABLE) == 0) && (timeout > 0U))
    {
      --timeout;
    }
    if (timeout > 0U)
    {
      (void)CPUPortReadByte(KEYBOARD_DATA_PORT);
    }

    /* Init semaphore */
    retCode = KernelSemaphoreInit(&sInputCtrl.inputBufferSem,
                                  KSEMAPHORE_FLAG_QUEUING_PRIO |
                                  KSEMAPHORE_FLAG_BINARY,
                                  0);
    if (retCode == NO_ERROR)
    {
      interruptLine = AllocateInterruptLine();
      if (interruptLine >= 0)
      {
        sInputCtrl.irqNumber = interruptLine;
        /* Register the interrupt */
        retCode = InterruptRegister(interruptLine, _KeyboardInterruptHandler);

        /* If we are already registered, error */
        if (retCode == NO_ERROR)
        {
          /* Register the driver */
          sInputCtrl.vfsDriver = RegisterVFSDriver(KEYBOARD_VFS_PATH,
                                                    &sInputCtrl,
                                                    _KeyboardVFSOpen,
                                                    _KeyboardVFSClose,
                                                    _KeyboardVFSRead,
                                                    NULL,
                                                    NULL,
                                                    NULL);
          if (sInputCtrl.vfsDriver != VFS_DRIVER_INVALID)
          {
            sKeyboardInitialized = true;
            IOAPICSetupIRQ(KEYBOARD_IRQ_NUMBER,
                           interruptLine,
                           0,
                           IOAPIC_TRIGGER_MODE_EDGE,
                           IOAPIC_POLARITY_HIGH);
          }
          else
          {

            error = InterruptRemove(interruptLine);
            KBD_ASSERT(error == NO_ERROR,
                       "Failed to unregister keyboard interrupt",
                       error);

            FreeInterruptLine(interruptLine);
            error = KernelSemaphoreDestroy(&sInputCtrl.inputBufferSem);
            KBD_ASSERT(error == NO_ERROR,
                      "Failed to destroy keyboard semaphore",
                      error);

            retCode = ERR_UNAUTHORIZED_ACTION;
          }
        }
        else
        {
          FreeInterruptLine(interruptLine);
          error = KernelSemaphoreDestroy(&sInputCtrl.inputBufferSem);
          KBD_ASSERT(error == NO_ERROR,
                    "Failed to destroy keyboard semaphore",
                    error);
        }
      }
      else
      {
        error = KernelSemaphoreDestroy(&sInputCtrl.inputBufferSem);
        KBD_ASSERT(error == NO_ERROR,
                  "Failed to destroy keyboard semaphore",
                  error);
        retCode = ERR_EXCEEDED_LIMIT;
      }
    }
  }
  else
  {
    retCode = ERR_UNAUTHORIZED_ACTION;
  }

  return retCode;
}

static bool _KeyboardInterruptHandler(void)
{
  uint8_t  data;
  E_Return error;
  size_t   availableSpace;
  bool     schedule;
  bool     enqueued;

  if (sKeyboardInitialized == true)
  {
    /* Read data from hardware BEFORE sending EOI */
    if ((CPUPortReadByte(KEYBOARD_COMMAND_PORT) &
         KBD_INT_STATUS_DATA_AVAILABLE) != 0)
    {
      data = CPUPortReadByte(KEYBOARD_DATA_PORT);
      data = (uint8_t)_ManageKeycode(data);
    }
    else
    {
      data = 0;
    }
    InterruptSetEOI(sInputCtrl.irqNumber);

    if (data != 0)
    {
      enqueued = false;

      /* Try to add the new data to the buffer */
      SpinlockAcquireISR(&sInputCtrl.bufferLock);

      if (sInputCtrl.inputBufferEndCursor >=
          sInputCtrl.inputBufferStartCursor)
      {
        availableSpace = KBD_INPUT_BUFFER_SIZE -
                          sInputCtrl.inputBufferEndCursor +
                          sInputCtrl.inputBufferStartCursor;
      }
      else
      {
        availableSpace = sInputCtrl.inputBufferStartCursor -
                          sInputCtrl.inputBufferEndCursor;
      }

      if (availableSpace > 1)
      {
        /* Read the data */
        sInputCtrl.pInputBuffer[sInputCtrl.inputBufferEndCursor] = data;

        sInputCtrl.inputBufferEndCursor =
            (sInputCtrl.inputBufferEndCursor + 1) %
            KBD_INPUT_BUFFER_SIZE;

        enqueued = true;
      }

      SpinlockReleaseISR(&sInputCtrl.bufferLock);

      if (enqueued == true)
      {
        /* Post the semaphore */
        error = KernelSemaphorePost(&sInputCtrl.inputBufferSem);
        KBD_ASSERT(error == NO_ERROR,
                  "Failed to post keyboard semaphore",
                  error);
      }

      schedule = true;
    }
    else
    {
      schedule = false;
    }
  }
  else
  {
    schedule = false;
  }

  return schedule;
}

static ssize_t _KeyboardRead(void*        pDrvCtrl,
                             char*        pBuffer,
                             const size_t kBufferSize)
{
  E_Return error;
  size_t   toRead;
  size_t   bytesToRead;
  size_t   usedSpace;
  size_t   i;
  uint32_t intState;
  ssize_t  readBytes;

  (void)pDrvCtrl;

  if (pBuffer == NULL && kBufferSize > 0U)
  {
    return -EINVAL;
  }

  if (sKeyboardInitialized == true)
  {
    readBytes = 0;
    toRead    = kBufferSize;
    while (toRead != 0)
    {
      /* Copy if we can */
      error = KernelSemaphoreWait(&sInputCtrl.inputBufferSem,
                                  INFINITE_TIME_VALUE);
      KBD_ASSERT(error == NO_ERROR,
                  "Failed to wait keyboard semaphore",
                  error);

      KERNEL_ENTER_CRITICAL_LOCAL(intState);
      SpinlockAcquireISR(&sInputCtrl.bufferLock);

      if (sInputCtrl.inputBufferEndCursor >=
          sInputCtrl.inputBufferStartCursor)
      {
        usedSpace = sInputCtrl.inputBufferEndCursor -
                    sInputCtrl.inputBufferStartCursor;
      }
      else
      {
        usedSpace = KBD_INPUT_BUFFER_SIZE -
                    sInputCtrl.inputBufferStartCursor +
                    sInputCtrl.inputBufferEndCursor;
      }

      /* Get what we can read */
      bytesToRead = MIN(toRead, usedSpace);

      /* Copy */
      for (i = 0; i < bytesToRead; ++i)
      {
        *pBuffer = sInputCtrl.pInputBuffer[sInputCtrl.inputBufferStartCursor];
        ++pBuffer;
        sInputCtrl.inputBufferStartCursor =
            (sInputCtrl.inputBufferStartCursor + 1) %
            KBD_INPUT_BUFFER_SIZE;
      }

      readBytes += bytesToRead;
      toRead -= bytesToRead;
      usedSpace -= bytesToRead;

      SpinlockReleaseISR(&sInputCtrl.bufferLock);
      KERNEL_EXIT_CRITICAL_LOCAL(intState);

      /* If we can still read data, post the semaphore, we read what we had to
       * since we used
       * bytesToRead = MIN(toRead, sInputCtrl.inputBufferCursor)
       */
      if (usedSpace > 0)
      {
        error = KernelSemaphorePost(&sInputCtrl.inputBufferSem);
        KBD_ASSERT(error == NO_ERROR,
                    "Failed to post keyboard semaphore",
                    error);
      }
    }
  }
  else
  {
    readBytes = -ENODEV;
  }

  return readBytes;
}

static char _ManageKeycode(const uint8_t kKey)
{
  char    retChar;
  bool    mod;
  bool    shifted;
  uint8_t scancode;

  retChar = 0;

  if (kKey == KBD_SCANCODE_EXTENDED)
  {
    sInputCtrl.flags |= KBD_FLAG_EXTENDED;
    return 0;
  }

  if ((sInputCtrl.flags & KBD_FLAG_EXTENDED) != 0U)
  {
    sInputCtrl.flags &= ~KBD_FLAG_EXTENDED;
    return 0;
  }

  scancode = kKey & ~KBD_SCANCODE_RELEASE_MASK;

  /* Manage press or release */
  if ((kKey & KBD_SCANCODE_RELEASE_MASK) == 0U)
  {
    mod = false;

    /* Manage modifiers */
    switch(ksQwertyMap.regular[scancode])
    {
      case KEY_LSHIFT:
        sInputCtrl.flags |= KBD_FLAG_LSHIFT;
        mod = true;
        break;
      case KEY_RSHIFT:
        sInputCtrl.flags |= KBD_FLAG_RSHIFT;
        mod = true;
        break;
      default:
          break;
    }

    /* Manage only set characters */
    if (mod == false &&
        (ksQwertyMap.regular[scancode] != 0 || ksQwertyMap.shifted[scancode] != 0))
    {
      shifted = ((sInputCtrl.flags & KBD_FLAG_LSHIFT) != 0U) ||
                ((sInputCtrl.flags & KBD_FLAG_RSHIFT) != 0U);
      retChar = (shifted == true) ?
                  (char)ksQwertyMap.shifted[scancode] :
                  (char)ksQwertyMap.regular[scancode];
    }
  }
  else
  {
    /* Manage modifiers */
    switch(ksQwertyMap.shifted[scancode])
    {
      case KEY_LSHIFT:
        sInputCtrl.flags &= ~KBD_FLAG_LSHIFT;
        break;
      case KEY_RSHIFT:
        sInputCtrl.flags &= ~KBD_FLAG_RSHIFT;
        break;
      default:
        break;
    }
  }

  return retChar;
}

static void* _KeyboardVFSOpen(void*       pDrvCtrl,
                              const char* kpPath,
                              int         flags,
                              int         mode)
{
  void* pRetHandle;

  (void)pDrvCtrl;
  (void)mode;

  if (kpPath == NULL || *kpPath != '\0')
  {
    /* The path must be empty */
    pRetHandle = (void*)-EINVAL;
  }
  else if (flags != O_RDONLY)
  {
    /* The flags must be O_RDONLY */
    pRetHandle = (void*)-EPERM;
  }
  else
  {
    /* We don't need a handle, return NULL */
    pRetHandle = (void*)NULL;
  }
  return pRetHandle;
}

static int32_t _KeyboardVFSClose(void* pDrvCtrl, void* pHandle)
{
  int32_t retCode;
  (void)pDrvCtrl;

  if (pHandle == NULL)
  {
    retCode = 0;
  }
  else
  {
    retCode = -EBADF;
  }

  return retCode;
}

static ssize_t _KeyboardVFSRead(void*  pDrvCtrl,
                                void*  pHandle,
                                void*  pBuffer,
                                size_t count)
{
  ssize_t retVal;

  if (pHandle != NULL)
  {
    return -EBADF;
  }

  if (pBuffer != NULL)
  {
    retVal = _KeyboardRead(pDrvCtrl, pBuffer, count);
  }
  else
  {
    retVal = -EINVAL;
  }
  return retVal;
}

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86KeyboardDriver);

/************************************ EOF *************************************/