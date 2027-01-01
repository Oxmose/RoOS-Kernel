/*******************************************************************************
 * @file USTARFS.c
 *
 * @see USTARFS.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 29/07/2024
 *
 * @version 2.0
 *
 * @brief Kernel's USTAR filesystem driver.
 *
 * @details Kernel's USTAR filesystem driver. Defines the functions and
 * structures used by the kernel to manage USTAR partitions.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <IOCTL.h>
#include <Panic.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <Memory.h>
#include <VirtualFS.h>
#include <KernelHeap.h>
#include <KernelError.h>
#include <KernelMutex.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
#include <TestFramework.h>

/* Header file */
#include <USTARFS.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Module name */
#define MODULE_NAME "USTAR"

/** @brief USTAR magic value for GNU tar. */
#define USTAR_MAGIC_GNU "ustar "
/** @brief USTAR magic value for POSIX. */
#define USTAR_MAGIC_POSIX "ustar"
/** @brief USTAR version. */
#define USTAR_VERSION "00"
/** @brief USTAR maximal filename length. */
#define USTAR_FILENAME_MAX_LENGTH 100U
/** @brief USTAR block size. */
#define USTAR_BLOCK_SIZE 512U
/** @brief USTAR file size maximal length. */
#define USTAR_FSIZE_FIELD_LENGTH 12U
/** @brief USTAR last edit maximal length. */
#define USTAR_LEDIT_FIELD_LENGTH 12U
/** @brief USTAR file user ID maximal length. */
#define USTAR_UID_FIELD_LENGTH 8U
/** @brief USTAR file mode maximal length. */
#define USTAR_MODE_FIELD_LENGTH 8U
/** @brief USTAR file prefix maximal length. */
#define USTAR_PREFIX_NAME_LENGTH 155U
/** @brief Maximum symlink/hardlink resolution hops to prevent loops. */
#define USTAR_MAX_LINK_DEPTH 8U

/** @brief USTAR User read permission bitmask. */
#define T_UREAD  0x100U
/** @brief USTAR User write permission bitmask. */
#define T_UWRITE 0x080U
/** @brief USTAR User execute permission bitmask. */
#define T_UEXEC  0x040U

/** @brief USTAR Group read permission bitmask. */
#define T_GREAD  0x020U
/** @brief USTAR Group write permission bitmask. */
#define T_GWRITE 0x010U
/** @brief USTAR Group execute permission bitmask. */
#define T_GEXEC  0x008U

/** @brief USTAR Other read permission bitmask. */
#define T_OREAD  0x004U
/** @brief USTAR Other write permission bitmask. */
#define T_OWRITE 0x002U
/** @brief USTAR Other execute permission bitmask. */
#define T_OEXEC  0x001U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/

/**
 * @brief USTAR header block definition as per USTAR standard.
 */
typedef struct
{
  /** @brief USTAR file name */
  char fileName[USTAR_FILENAME_MAX_LENGTH];
  /** @brief USTAR file mode */
  char mode[8];
  /** @brief USTAR owner user id */
  char useId[8];
  /** @brief USTAR owner group id */
  char groupId[8];
  /** @brief Length of the file in bytes */
  char size[USTAR_FSIZE_FIELD_LENGTH];
  /** @brief Modify time of file */
  char lastEdited[12];
  /** @brief Checksum for header */
  char checksum[8];
  /** @brief Type of file */
  char type;
  /** @brief Name of linked file */
  char linkedFileName[USTAR_FILENAME_MAX_LENGTH];
  /** @brief USTAR magic value */
  char magic[6];
  /** @brief USTAR version */
  char ustarVersion[2];
  /** @brief Owner user name */
  char userName[32];
  /** @brief Owner group name */
  char groupName[32];
  /** @brief Device major number */
  char devMajor[8];
  /** @brief Device minor number */
  char devMinor[8];
  /** @brief Prefix for file name */
  char prefix[USTAR_PREFIX_NAME_LENGTH];
  /** @brief Unused padding */
  char padding[12];
} S_USTARBlock;

/** @brief USTAR mount driver data */
typedef struct
{
  /** @brief Device file descriptor */
  int32_t devFd;
  /** @brief Mount lock */
  S_KernelMutex lock;
} S_USTARMountData;

/** @brief USTAR file types */
typedef enum
{
  /** @brief Normal file */
  FILE = 0,
  /** @brief Hard link */
  HARD_LINK = 1,
  /** @brief Symbolic link */
  SYM_LINK = 2,
  /** @brief Character device */
  CHAR_DEV = 3,
  /** @brief Block device */
  BLOCK_DEV = 4,
  /** @brief Directory */
  DIRECTORY = 5,
  /** @brief Named pipe (FIFO) */
  NAMED_PIPE = 6
} E_USTARFileType;

/** @brief USTAR internal file descriptor */
typedef struct
{
  /** @brief Current offset in the file */
  ssize_t offset;
  /** @brief File start offset in the device */
  ssize_t devFdOffset;
  /** @brief Size of the file */
  size_t fileSize;
  /** @brief Type of file */
  E_USTARFileType type;
  /** @brief File name */
  char name[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];
} S_USTARFileDescriptor;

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
#define USTAR_ASSERT(COND, MSG, ERROR) {                \
  if ((COND) == false)                                  \
  {                                                     \
    PANIC(ERROR, MODULE_NAME, MSG, false, false);       \
  }                                                     \
}

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Mount function for the filesystem.
 *
 * @details Mount function for the filesystem. This function will link a
 * directory to the associated device and use the filesystem to access it.
 *
 * @param[in] kpPath The path of the directory to mount to.
 * @param[in] kpDevPath The path of the device to mount.
 * @param[in, out] pDriverMountData Data generated by the driver when during
 * the mount operation.
 *
 * @return The function returns the success or error status.
 */
static E_Return _Mount(const char* kpPath,
                       const char* kpDevPath,
                       void**      pDriverMountData);

/**
 * @brief Unmount function for the filesystem.
 *
 * @details Unmount function for the filesystem. This function will unlink a
 * directory to the associated device.
 *
 * @param[in, out] pDriverMountData The driver data generated when mounting
 * the filesystem.
 *
 * @return The function returns the success or error status.
 */
static E_Return _Unmount(void* pDriverMountData);

/**
 * @brief USTAR VFS open hook.
 *
 * @details USTAR VFS open hook. This function returns a handle to control the
 * ustar driver through VFS.
 *
 * @param[in, out] pDrvCtrl The ustar driver that was registered in the VFS.
 * @param[in] kpPath The path in the ustar driver mount point.
 * @param[in] flags The open flags.
 * @param[in] mode File open mode.
 *
 * @return The function returns an internal handle used by the driver during
 * file operations.
 */
static void* _VFSOpen(void*       pDrvCtrl,
                      const char* kpPath,
                      int         flags,
                      int         mode);

/**
 * @brief USTAR VFS close hook.
 *
 * @details USTAR VFS close hook. This function closes a handle that was
 * created when calling the open function.
 *
 * @param[in, out] pDrvCtrl The ustar driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static int32_t _VFSClose(void* pDrvCtrl, void* pHandle);

/**
 * @brief USTAR VFS read hook.
 *
 * @details USTAR VFS read hook. This function reads from a USTAR file.
 *
 * @param[in, out] pDrvCtrl The USTAR driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[out] pBuffer The buffer that receives the string to read.
 * @param[in] count The number of bytes of the string to read.
 *
 * @return The function returns the number of bytes read or a negative error
 * code on error.
 */
static ssize_t _VFSRead(void*  pDrvCtrl,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count);

/**
 * @brief USTAR VFS write hook.
 *
 * @details USTAR VFS write hook. This functio writes a file in the USTAR
 * partition.
 *
 * @param[in, out] pDrvCtrl The USTAR driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] kpBuffer The buffer that contains the string to write.
 * @param[in] count The number of bytes of the string to write.
 *
 * @return The function returns the number of bytes written or a negative error
 * code on error.
 */
static ssize_t _VFSWrite(void*       pDrvCtrl,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count);

/**
 * @brief USTAR VFS IOCTL hook.
 *
 * @details USTAR VFS IOCTL hook. This function performs the IOCTL for the USTAR
 * driver.
 *
 * @param[in, out] pDrvCtrl The USTAR driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in] operation The operation to perform.
 * @param[in, out] pArgs The arguments for the IOCTL operation.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static ssize_t _VFSIOCTL(void*    pDriverData,
                         void*    pHandle,
                         uint32_t operation,
                         void*    pArgs);

/**
 * @brief USTAR VFS ReadDir hook.
 *
 * @details USTAR VFS ReadDir hook. This function performs the ReadDir for the
 * USTAR driver.
 *
 * @param[in, out] pDrvCtrl The ustar VFS driver.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[out] pDirEntry The directory entry to fill by the driver.
 *
 * @return The function returns 0 on success and a negative error code on error.
 */
static int32_t _VFSReadDir(void*             pDriverData,
                           void*             pHandle,
                           S_DirectoryEntry* pDirEntry);

/**
 * @brief USTAR VFS seek hook.
 *
 * @details USTAR VFS seek hook. This function performs a seek for the
 * USTAR driver.
 *
 * @param[in, out] pDrvCtrl The USTAR driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in, out] pArgs The arguments for the seek operation.
 *
 * @return The function returns the new offset from the beginning of the file on
 * success and a negative error code on error.
 */
static ssize_t _VFSSeek(void*                 pDriverData,
                        void*                 pHandle,
                        S_SeekIOCTLArguments* pArgs);

/**
 * @brief USTAR VFS tell hook.
 *
 * @details USTAR VFS tell hook. This function performs a tell for the
 * USTAR driver.
 *
 * @param[in, out] pDrvCtrl The USTAR driver that was registered in the VFS.
 * @param[in] pHandle The handle that was created when calling the open
 * function.
 * @param[in, out] pArgs The arguments for the tell operation.
 *
 * @return The function returns the offset from the beginning of the file on
 * success and a negative error code on error.
 */
static ssize_t _VFSTell(void* pDriverData, void* pHandle, void* pArgs);

/**
 * @brief Fills the USTAR block with the next file in the partition.
 *
 * @details Fills the USTAR block with the next file in the partition. This
 * file might not be in the same folder as the previous file.
 *
 * @param[in] devFd The USTAR partition file descriptor.
 * @param[in,out] pBlock The filer header's block to use to get the next header.
 * This will be filled with the next header once the operation completed.
 * @param[in,out] pBlockId The block ID of the current file. This will be filled
 * with the block ID of the next file in the partition.
 */
static void _GetNextFile(int32_t       devFd,
                         S_USTARBlock* pBlock,
                         uint64_t*     pBlockId);

/**
 * @brief Checks if a USTAR header block is valid.
 *
 * @details Checks if a USTAR header block is valid. The integrity of the header
 * is validated with the checksum, magix and other values contained in the
 * header block.
 *
 * @param[in] kpBlock The header block to check.
 *
 * @return NO_ERROR is retuned is the block is valid. Otherwise, an error is
 * returned.
 */
static E_Return _CheckBlock(const S_USTARBlock* kpBlock);

/**
 * @brief Translates the octal value giben as parameter to its decimal value.
 *
 * @details Translates the octal value giben as parameter to its decimal value.
 *
 * @param[in] kpOct The octal value to translated.
 * @param[in] size The size of the buffer that contains the octal value.
 *
 * @return The decimal value of the octal value stored in the string is
 * returned.
 */
static uint64_t _Oct2uint(const char* kpOct, size_t size);

/**
 * @brief Builds the full path of a file in the USTAR partition.
 *
 * @details Builds the full path of a file in the USTAR partition. The full path
 * is built using the prefix and filename fields of the USTAR header block.
 *
 * @param[in] kpBlock The USTAR header block to use to build the full path.
 * @param[out] pOutPath The buffer that will receive the full path.
 * @param[in] outMax The size of the buffer that will receive the full path.
 *
 * @return The function returns the length of the full path or -1 on error.
 */
static size_t _BuildFullPath(const S_USTARBlock* kpBlock,
                             char*               pOutPath,
                             size_t              outMax);

/**
 * @brief Decodes the type of file in the USTAR partition.
 *
 * @details Decodes the type of file in the USTAR partition. The type is
 * decoded from the type flag field of the USTAR header block.
 *
 * @param[in] typeFlag The type flag to decode.
 *
 * @return The function returns the decoded type of file.
 */
static E_USTARFileType _DecodeType(char typeFlag);

/**
 * @brief Checks if a child file has already been emitted in the directory.
 *
 * @details Checks if a child file has already been emitted in the directory.
 * This function is used to avoid emitting the same file multiple times when
 * reading a directory.
 *
 * @param[in] devFd The USTAR partition file descriptor.
 * @param[in] kpParentPrefix The prefix of the parent directory.
 * @param[in] parentLen The length of the parent prefix.
 * @param[in] kpChildName The name of the child file to check.
 * @param[in] childLen The length of the child name.
 * @param[in] stopBlockId The block ID of the current file. This is used to
 * stop the search when reaching the current file.
 *
 * @return True is returned if the child file has already been emitted. False is
 * returned otherwise.
 */
static bool _HasEmittedChild(int32_t     devFd,
                             const char* kpParentPrefix,
                             size_t      parentLen,
                             const char* kpChildName,
                             size_t      childLen,
                             uint64_t    stopBlockId);

/**
 * @brief Resolves the target of a symbolic or hard link.
 *
 * @details Resolves the target of a symbolic or hard link. This function is
 * used to resolve the target of a link when opening a file.
 *
 * @param[in] linkType The type of link to resolve.
 * @param[in] kpLinkPath The path of the link to resolve.
 * @param[in] kpTargetRaw The raw target path of the link.
 * @param[in] targetRawMax The size of the raw target path buffer.
 * @param[out] pOutPath The buffer that will receive the resolved target path.
 * @param[in] outMax The size of the buffer that will receive the resolved
 * target path.
 *
 * @return NO_ERROR is returned if the target was resolved successfully. An
 * error code is returned otherwise.
 */
static E_Return _ResolveLinkTarget(E_USTARFileType linkType,
                                   const char*     kpLinkPath,
                                   const char*     kpTargetRaw,
                                   size_t          targetRawMax,
                                   char*           pOutPath,
                                   size_t          outMax);
/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief USTAR driver instance. */
static S_FSDriver sUSTARDriver =
{
  .pName         = "ustar",
  .pMount        = _Mount,
  .pUnmount      = _Unmount,
  .pOpen         = _VFSOpen,
  .pClose        = _VFSClose,
  .pRead         = _VFSRead,
  .pWrite        = _VFSWrite,
  .pReadDir      = _VFSReadDir,
  .pIOCTL        = _VFSIOCTL
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static E_Return _Mount(const char* kpPath,
                       const char* kpDevPath,
                       void**      pDriverMountData)
{
  (void)kpPath;

  ssize_t              readSize;
  int32_t              retCode;
  S_USTARMountData*    pData;
  S_SeekIOCTLArguments seekArgs;
  S_USTARBlock         currentBlock;
  E_Return             err;

  pData = KMalloc(sizeof(S_USTARMountData));
  if (pData != NULL)
  {
    /* Open the device file descriptor */
    pData->devFd = VFSOpen(kpDevPath, O_RDONLY, 0);
    if (pData->devFd >= 0)
    {
      /* Read the first 512 bytes (USTAR block) */
      seekArgs.direction = SEEK_SET;
      seekArgs.offset = 0;
      retCode = VFSIOCTL(pData->devFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
      if (retCode >= 0)
      {
        readSize = VFSRead(pData->devFd, &currentBlock, USTAR_BLOCK_SIZE);
        if (readSize == USTAR_BLOCK_SIZE)
        {
          /* Check if USTAR */
          err = _CheckBlock(&currentBlock);
          if (err == NO_ERROR)
          {
            err = KernelMutexInit(&pData->lock, KMUTEX_FLAG_QUEUING_PRIO);
            if (err == NO_ERROR)
            {
              *pDriverMountData = pData;
              return NO_ERROR;
            }
          }
        }
        else
        {
          err = ERR_INVALID_VALUE;
        }
      }
      else
      {
        err = ERR_INVALID_VALUE;
      }

      VFSClose(pData->devFd);
      KFree(pData);
    }
    else
    {
      return ERR_INVALID_VALUE;
    }
  }
  else
  {
    return ERR_NO_MEMORY;
  }

  return err;
}

static E_Return _Unmount(void* pDriverMountData)
{
  S_USTARMountData* pData;
  int32_t           retCode;
  E_Return          err;

  if (pDriverMountData != NULL)
  {
    pData = (S_USTARMountData*)pDriverMountData;

    /* Close the file descriptor */
    retCode = VFSClose(pData->devFd);
    if (retCode >= 0)
    {
      KernelMutexDestroy(&pData->lock);
      KFree(pData);
      err = NO_ERROR;
    }
    else
    {
      err = ERR_INVALID_VALUE;
    }
  }
  else
  {
    err = ERR_INVALID_PARAMETER;
  }

  return err;
}

static void* _VFSOpen(void*       pDrvCtrl,
                      const char* kpPath,
                      int         flags,
                      int         mode)
{
  S_USTARMountData*      pData;
  S_USTARBlock           currentBlock;
  bool                   found;
  bool                   implicitDir;
  E_Return               err;
  uint64_t               blockId;
  S_SeekIOCTLArguments   seekArgs;
  int64_t                retCode;
  ssize_t                readSize;
  S_USTARFileDescriptor* pFileDesc;
  size_t                 pathLen;
  size_t                 fileLen;
  char                   fullName[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];
  char                   searchPath[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];
  uint32_t               linkDepth;
  E_USTARFileType        entryType;

  (void)mode;

  if (pDrvCtrl != NULL && kpPath != NULL && flags == O_RDONLY)
  {
    while (*kpPath == VFS_PATH_DELIMITER ||
           (*kpPath == '.' && (*(kpPath + 1) == VFS_PATH_DELIMITER || *(kpPath + 1) == 0)))
    {
      if (*kpPath == VFS_PATH_DELIMITER)
      {
        ++kpPath;
      }
      else
      {
        kpPath += (*(kpPath + 1) == VFS_PATH_DELIMITER) ? 2 : 1;
      }
    }

    /* If we do not open the root */
    if (*kpPath != 0)
    {
      /* USTAR max path */
      if (strnlen(kpPath, VFS_PATH_MAX_LENGTH) < sizeof(fullName))
      {
        pData = (S_USTARMountData*)pDrvCtrl;

        err = KernelMutexLock(&pData->lock);
        if (err == NO_ERROR)
        {
          pathLen = strnlen(kpPath, VFS_PATH_MAX_LENGTH);
          while (pathLen > 0 && kpPath[pathLen - 1] == VFS_PATH_DELIMITER)
          {
            --pathLen;
          }
          memcpy(searchPath, kpPath, pathLen);
          searchPath[pathLen] = 0;

          found       = false;
          implicitDir = false;
          linkDepth   = 0;

          while (linkDepth <= USTAR_MAX_LINK_DEPTH)
          {
            /* Read the first 512 bytes (USTAR block) */
            seekArgs.direction = SEEK_SET;
            seekArgs.offset    = 0;
            retCode = VFSIOCTL(pData->devFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
            if (retCode < 0)
            {
              err = ERR_INVALID_VALUE;
              break;
            }

            readSize = VFSRead(pData->devFd, &currentBlock, USTAR_BLOCK_SIZE);
            if (readSize != USTAR_BLOCK_SIZE)
            {
              err = ERR_INVALID_VALUE;
              break;
            }

            err = _CheckBlock(&currentBlock);
            if (err != NO_ERROR)
            {
              break;
            }

            found       = false;
            implicitDir = false;
            blockId     = 0;

            while (currentBlock.fileName[0] != 0)
            {
              fileLen = _BuildFullPath(&currentBlock,
                                       fullName,
                                       sizeof(fullName));
              if (fileLen > 0 &&
                  fullName[fileLen - 1] == VFS_PATH_DELIMITER)
              {
                if (pathLen == fileLen - 1 &&
                    strncmp(searchPath, fullName, pathLen) == 0)
                {
                  found = true;
                  err   = _CheckBlock(&currentBlock);
                  break;
                }
              }
              else if (fileLen == pathLen &&
                       strncmp(searchPath, fullName, pathLen) == 0)
              {
                found = true;
                err   = _CheckBlock(&currentBlock);
                break;
              }
              else if (fileLen > pathLen + 1 &&
                       strncmp(searchPath, fullName, pathLen) == 0 &&
                       fullName[pathLen] == VFS_PATH_DELIMITER)
              {
                implicitDir = true;
              }
              _GetNextFile(pData->devFd, &currentBlock, &blockId);
            }

            if (found == true && err == NO_ERROR)
            {
              entryType = _DecodeType(currentBlock.type);
              if (entryType == HARD_LINK || entryType == SYM_LINK)
              {
                ++linkDepth;
                if (linkDepth > USTAR_MAX_LINK_DEPTH)
                {
                  found = false;
                  break;
                }
                err = _ResolveLinkTarget(entryType,
                                         fullName,
                                         currentBlock.linkedFileName,
                                         USTAR_FILENAME_MAX_LENGTH,
                                         searchPath,
                                         sizeof(searchPath));
                if (err != NO_ERROR)
                {
                  found = false;
                  break;
                }
                pathLen = strnlen(searchPath, sizeof(searchPath));
                if (pathLen == 0)
                {
                  /* Symlink resolved to the archive root */
                  found       = false;
                  implicitDir = true;
                  err         = NO_ERROR;
                  linkDepth   = 0;
                  break;
                }
                continue;
              }
            }
            break;
          }

          if (linkDepth > USTAR_MAX_LINK_DEPTH)
          {
            pFileDesc = (void*)-ELOOP;
          }
          else if (found == true && err == NO_ERROR &&
                   (_DecodeType(currentBlock.type) == FILE ||
                    _DecodeType(currentBlock.type) == DIRECTORY))
          {
            /* Create the file descriptor */
            pFileDesc = KMallocUser(sizeof(S_USTARFileDescriptor), NULL);
            if (pFileDesc != NULL)
            {
              /* Setup file descriptor */
              pFileDesc->offset = 0;
              pFileDesc->type = _DecodeType(currentBlock.type);
              pFileDesc->devFdOffset = VFSIOCTL(pData->devFd,
                                                VFS_IOCTL_FILE_TELL,
                                                NULL);
              if (pFileDesc->devFdOffset >= 0)
              {
                memcpy(pFileDesc->name, fullName, fileLen);
                if (pFileDesc->type == DIRECTORY &&
                    fileLen > 0 &&
                    pFileDesc->name[fileLen - 1] != VFS_PATH_DELIMITER)
                {
                  pFileDesc->name[fileLen++] = VFS_PATH_DELIMITER;
                }
                pFileDesc->name[fileLen] = 0;

                /* Get the file data */
                pFileDesc->fileSize = (pFileDesc->type == DIRECTORY)
                                        ? 0
                                        : (size_t)_Oct2uint(currentBlock.size,
                                                            USTAR_FSIZE_FIELD_LENGTH);
              }
              else
              {
                KFreeUser(pFileDesc, NULL);
                pFileDesc = (void*)-EINVAL;
              }
            }
            else
            {
              pFileDesc = (void*)-ENOMEM;
            }
          }
          else if (implicitDir == true)
          {
            pFileDesc = KMallocUser(sizeof(S_USTARFileDescriptor), NULL);
            if (pFileDesc != NULL)
            {
              pFileDesc->offset      = 0;
              pFileDesc->type        = DIRECTORY;
              pFileDesc->devFdOffset = 0;
              pFileDesc->fileSize    = 0;
              memcpy(pFileDesc->name, searchPath, pathLen);
              if (pathLen > 0)
              {
                pFileDesc->name[pathLen++] = VFS_PATH_DELIMITER;
              }
              pFileDesc->name[pathLen] = 0;
            }
            else
            {
              pFileDesc = (void*)-ENOMEM;
            }
          }
          else
          {
            pFileDesc = (void*)-ENOENT;
          }

          err = KernelMutexUnlock(&pData->lock);
          USTAR_ASSERT(err == NO_ERROR,  "Failed to unlock mutex", err);
        }
        else
        {
          pFileDesc = (void*)-EACCES;
        }
      }
      else
      {
        pFileDesc = (void*)-EINVAL;
      }
    }
    else
    {
      /* Create the file descriptor */
      pFileDesc = KMallocUser(sizeof(S_USTARFileDescriptor), NULL);
      if (pFileDesc != NULL)
      {
        /* Setup file descriptor */
        pFileDesc->offset = 0;
        pFileDesc->type = DIRECTORY;
        pFileDesc->devFdOffset = 0;
        pFileDesc->fileSize = 0;
        pFileDesc->name[0] = 0;
      }
      else
      {
        pFileDesc = (void*)-ENOMEM;
      }
    }
  }
  else
  {
    pFileDesc = (void*)-EINVAL;
  }

  return pFileDesc;
}

static int32_t _VFSClose(void* pDrvCtrl, void* pHandle)
{
  S_USTARFileDescriptor* pFileDesc;
  int32_t                retCode;

  if ((uintptr_t)pDrvCtrl > 0 &&
      (uintptr_t)pHandle > 0 &&
      (uintptr_t)pHandle < (uintptr_t)-4095)
  {
    pFileDesc = (S_USTARFileDescriptor*)pHandle;

    /* Free the descriptor */
    pFileDesc->devFdOffset = -1;
    pFileDesc->offset      = -1;
    KFreeUser(pHandle, NULL);

    retCode = 0;
  }
  else
  {
    retCode = -EBADF;
  }

  return retCode;
}

static ssize_t _VFSRead(void*  pDrvCtrl,
                        void*  pHandle,
                        void*  pBuffer,
                        size_t count)
{
  S_USTARFileDescriptor* pFileDesc;
  S_USTARBlock           currentBlock;
  ssize_t                readSize;
  ssize_t                devReadSize;
  ssize_t                dataRead;
  ssize_t                retVal;
  size_t                 blockOffset;
  S_USTARMountData*      pData;
  S_SeekIOCTLArguments   seekArgs;
  E_Return               err;

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDrvCtrl != NULL && pBuffer != NULL)
  {
    /* Check handle */
    pFileDesc = (S_USTARFileDescriptor*)pHandle;
    pData     = (S_USTARMountData*)pDrvCtrl;

    err = KernelMutexLock(&pData->lock);
    if (err == NO_ERROR)
    {
      if (pFileDesc->devFdOffset >= 0 &&
          pFileDesc->offset >= 0 &&
          (size_t)pFileDesc->offset <= pFileDesc->fileSize &&
          pFileDesc->type == FILE)
      {

        /* Get the maximal size to read */
        readSize = (ssize_t)MIN(MIN(count, (size_t)INT32_MAX),
                                pFileDesc->fileSize - (size_t)pFileDesc->offset);
        if (readSize > 0)
        {
          /* Set the device position */
          seekArgs.direction = SEEK_SET;
          seekArgs.offset    = pFileDesc->devFdOffset +
                              ((pFileDesc->offset / USTAR_BLOCK_SIZE) *
                              USTAR_BLOCK_SIZE);

          retVal = VFSIOCTL(pData->devFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
          if (retVal >= 0)
          {
            /* Read while we can */
            retVal = 0;
            while (readSize > 0)
            {
              /* Read the current block */
              devReadSize = VFSRead(pData->devFd, &currentBlock,
                                    USTAR_BLOCK_SIZE);
              if (devReadSize == USTAR_BLOCK_SIZE)
              {
                /* Get how much data we should read from the current block */
                blockOffset = pFileDesc->offset % USTAR_BLOCK_SIZE;
                if (blockOffset != 0)
                {
                  dataRead = MIN((ssize_t)(USTAR_BLOCK_SIZE - blockOffset),
                                 readSize);
                }
                else
                {
                  dataRead = MIN(USTAR_BLOCK_SIZE, readSize);
                }

                /* Copy to buffer */
                memcpy((char*)pBuffer + retVal,
                       ((uint8_t*)&currentBlock) + blockOffset,
                       dataRead);

                /* Update offsets */
                readSize -= dataRead;
                retVal   += dataRead;
                pFileDesc->offset += dataRead;
              }
              else
              {
                if (devReadSize < 0 && retVal == 0)
                {
                  retVal = -EIO;
                }
                break;
              }
            }
          }
        }
        else
        {
          retVal = 0;
        }
      }
      else
      {
        retVal = -EINVAL;
      }

      err = KernelMutexUnlock(&pData->lock);
      USTAR_ASSERT(err == NO_ERROR, "Failed to unlock acquired mutex", err);
    }
    else
    {
      retVal = -EACCES;
    }
  }
  else
  {
    retVal = -EINVAL;
  }

  return retVal;
}

static ssize_t _VFSWrite(void*       pDrvCtrl,
                         void*       pHandle,
                         const void* kpBuffer,
                         size_t      count)
{
  (void)pDrvCtrl;
  (void)pHandle;
  (void)kpBuffer;
  (void)count;

  /* Not supported */
  return -ENOSYS;
}

static ssize_t _VFSIOCTL(void*    pDriverData,
                         void*    pHandle,
                         uint32_t operation,
                         void*    pArgs)
{
  ssize_t retVal;

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDriverData == NULL)
  {
    return -EINVAL;
  }

  switch(operation)
  {
    case VFS_IOCTL_FILE_SEEK:
      retVal = _VFSSeek(pDriverData, pHandle, pArgs);
      break;
    case VFS_IOCTL_FILE_TELL:
      retVal = _VFSTell(pDriverData, pHandle, pArgs);
      break;
    default:
      retVal = -ENOSYS;
  }

  return retVal;
}

static int32_t _VFSReadDir(void*             pDriverData,
                           void*             pHandle,
                           S_DirectoryEntry* pDirEntry)
{
  S_USTARMountData*      pData;
  S_USTARBlock           currentBlock;
  uint32_t               foundCount;
  E_Return               err;
  uint64_t               blockId;
  S_SeekIOCTLArguments   seekArgs;
  int32_t                retCode;
  S_USTARFileDescriptor* pFileDesc;
  size_t                 pathSize;
  size_t                 filePathSize;
  ssize_t                readSize;
  ssize_t                firstOffset;
  bool                   isChildDir;
  char                   fullName[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDriverData != NULL && pDirEntry != NULL)
  {
    firstOffset = 0;
    pFileDesc = pHandle;
    if (pFileDesc->type == DIRECTORY && pFileDesc->offset != -1)
    {
      pData = (S_USTARMountData*)pDriverData;

      err = KernelMutexLock(&pData->lock);
      if (err == NO_ERROR)
      {
        /* Read the first 512 bytes (USTAR block) */
        seekArgs.direction = SEEK_SET;
        seekArgs.offset    = 0;
        retCode = VFSIOCTL(pData->devFd, VFS_IOCTL_FILE_SEEK, &seekArgs);
        if (retCode >= 0)
        {
          readSize = VFSRead(pData->devFd, &currentBlock, USTAR_BLOCK_SIZE);
          if (readSize == USTAR_BLOCK_SIZE)
          {
            err = _CheckBlock(&currentBlock);
            if (err == NO_ERROR)
            {
              retCode     = 0;
              foundCount  = 0;
              blockId     = 0;
              pathSize    = strnlen(pFileDesc->name, sizeof(pFileDesc->name));
              firstOffset = pFileDesc->offset;
              /* Search for the file, if first filename character is NULL, we
               * reached the end of the search
               */
              while (currentBlock.fileName[0] != 0)
              {
                err = _CheckBlock(&currentBlock);
                if (err != NO_ERROR)
                {
                  retCode = -EINVAL;
                  break;
                }

                _BuildFullPath(&currentBlock, fullName, sizeof(fullName));

                if (fullName[0] != 0)
                {
                  /* Match entries under root (pathSize == 0) or under pFileDesc->name */
                  if ((pathSize == 0 ||
                      strncmp(pFileDesc->name, fullName, pathSize) == 0) &&
                      fullName[pathSize] != 0)
                  {
                    /* Extract the immediate child segment after pathSize */
                    filePathSize = 0;
                    while (fullName[pathSize + filePathSize] != 0 &&
                          fullName[pathSize + filePathSize] != VFS_PATH_DELIMITER)
                    {
                      ++filePathSize;
                    }

                    if (filePathSize > 0 &&
                        _HasEmittedChild(pData->devFd,
                                        pFileDesc->name,
                                        pathSize,
                                        fullName + pathSize,
                                        filePathSize,
                                        blockId) == false)
                    {
                      if (foundCount == (uint32_t)pFileDesc->offset)
                      {
                        isChildDir = (fullName[pathSize + filePathSize] == VFS_PATH_DELIMITER) ||
                                    (_DecodeType(currentBlock.type) == DIRECTORY);
                        pDirEntry->type = (isChildDir == true)
                                            ? VFS_FILE_TYPE_DIR
                                            : VFS_FILE_TYPE_FILE;

                        if (filePathSize > VFS_FILENAME_MAX_LENGTH)
                        {
                          retCode = -ENAMETOOLONG;
                          break;
                        }
                        memcpy(pDirEntry->pName,
                              fullName + pathSize,
                              filePathSize);
                        pDirEntry->pName[filePathSize] = 0;
                        pDirEntry->filenameLength = (uint16_t)filePathSize;

                        ++pFileDesc->offset;
                        break;
                      }
                      else
                      {
                        ++foundCount;
                      }
                    }
                  }
                }
                _GetNextFile(pData->devFd, &currentBlock, &blockId);
              }
            }
            else
            {
              retCode = -EINVAL;
            }
          }
          else
          {
            retCode = -EIO;
          }
        }

        err = KernelMutexUnlock(&pData->lock);
        USTAR_ASSERT(err == NO_ERROR, "Failed to unlock acquired mutex", err);

        /* If we found the the same as the offset */
        if (retCode >= 0)
        {
          if (firstOffset != pFileDesc->offset)
          {
            retCode = 1;
          }
          else
          {
            pFileDesc->offset = -1;
            retCode = 0;
          }
        }
      }
      else
      {
        retCode = -EACCES;
      }
    }
    else
    {
      retCode = -EINVAL;
    }
  }
  else
  {
    retCode = -EINVAL;
  }

  return retCode;
}

static void _GetNextFile(int32_t       devFd,
                         S_USTARBlock* pBlock,
                         uint64_t*     pBlockId)
{
  E_Return             err;
  uint64_t             size;
  int32_t              retCode;
  ssize_t              readSize;
  S_SeekIOCTLArguments seekArgs;

  /* We loop over all possible empty names (removed files) */
  do
  {
    err = _CheckBlock(pBlock);
    if (err != NO_ERROR)
    {
      /* Block not found */
      pBlock->fileName[0] = 0;
      break;
    }

    /* Next block is current block + file size / block_size */
    size = _Oct2uint(pBlock->size, USTAR_FSIZE_FIELD_LENGTH) +
           USTAR_BLOCK_SIZE;

    if (size % USTAR_BLOCK_SIZE != 0)
    {
      size += USTAR_BLOCK_SIZE - (size % USTAR_BLOCK_SIZE);
    }

    *pBlockId = *pBlockId + (size / USTAR_BLOCK_SIZE);

    /* Read the first 512 bytes (USTAR block) */
    seekArgs.direction = SEEK_SET;
    seekArgs.offset = (ssize_t)((uint64_t)(*pBlockId) * USTAR_BLOCK_SIZE);
    retCode = VFSIOCTL(devFd, VFS_IOCTL_FILE_SEEK, &seekArgs);

    if (retCode < 0)
    {
      pBlock->fileName[0] = 0;
      break;
    }

    readSize = VFSRead(devFd, pBlock, USTAR_BLOCK_SIZE);
    if (readSize != USTAR_BLOCK_SIZE)
    {
      pBlock->fileName[0] = 0;
      break;
    }
  } while (pBlock->fileName[0] == 0);
}

static E_Return _CheckBlock(const S_USTARBlock* kpBlock)
{
  const uint8_t* kpBytes;
  uint32_t       calcSum;
  uint32_t       storedSum;
  size_t         i;
  bool           validMagic;

  validMagic = (strncmp(kpBlock->magic, USTAR_MAGIC_GNU, 6) == 0) ||
               (strncmp(kpBlock->magic, USTAR_MAGIC_POSIX, 5) == 0 &&
                kpBlock->magic[5] == 0);
  if (validMagic == false)
  {
    return ERR_INVALID_VALUE;
  }

  kpBytes = (const uint8_t*)kpBlock;
  calcSum = 0;
  for (i = 0; i < USTAR_BLOCK_SIZE; ++i)
  {
    if (i >= __builtin_offsetof(S_USTARBlock, checksum) &&
        i < __builtin_offsetof(S_USTARBlock, checksum) + sizeof(kpBlock->checksum))
    {
      calcSum += (uint8_t)' ';
    }
    else
    {
      calcSum += kpBytes[i];
    }
  }

  storedSum = (uint32_t)_Oct2uint(kpBlock->checksum, sizeof(kpBlock->checksum));
  if (calcSum != storedSum)
  {
    return ERR_INVALID_VALUE;
  }

  return NO_ERROR;
}

static uint64_t _Oct2uint(const char* kpOct, size_t size)
{
  uint64_t out;
  size_t   i;

  out = 0;
  i   = 0;
  while (i < size && (kpOct[i] == ' ' || kpOct[i] == '0'))
  {
    ++i;
  }
  while (i < size && kpOct[i] >= '0' && kpOct[i] <= '7')
  {
    out = (out << 3) | (uint64_t)(kpOct[i++] - '0');
  }

  return out;
}

static size_t _BuildFullPath(const S_USTARBlock* kpBlock,
                             char*               pOutPath,
                             size_t              outMax)
{
  size_t prefixLen;
  size_t nameLen;
  size_t pos;
  size_t stripIdx;

  prefixLen = strnlen(kpBlock->prefix, USTAR_PREFIX_NAME_LENGTH);
  nameLen   = strnlen(kpBlock->fileName, USTAR_FILENAME_MAX_LENGTH);
  pos       = 0;

  if (prefixLen > 0 && pos + prefixLen + 1 < outMax)
  {
    memcpy(pOutPath, kpBlock->prefix, prefixLen);
    pos += prefixLen;
    if (pOutPath[pos - 1] != VFS_PATH_DELIMITER)
    {
      pOutPath[pos++] = VFS_PATH_DELIMITER;
    }
  }

  if (nameLen > 0 && pos + nameLen < outMax)
  {
    memcpy(pOutPath + pos, kpBlock->fileName, nameLen);
    pos += nameLen;
  }

  pOutPath[pos] = 0;

  /* Strip leading "./" or "." so archive-root entries match cleanly */
  stripIdx = 0;
  while (pOutPath[stripIdx] == '.' &&
         (pOutPath[stripIdx + 1] == VFS_PATH_DELIMITER ||
          pOutPath[stripIdx + 1] == 0))
  {
    stripIdx += (pOutPath[stripIdx + 1] == VFS_PATH_DELIMITER) ? 2 : 1;
  }
  if (stripIdx > 0)
  {
    pos -= stripIdx;
    memmove(pOutPath, pOutPath + stripIdx, pos + 1);
  }
  return pos;
}

static E_USTARFileType _DecodeType(char typeFlag)
{
  if (typeFlag == 0 || typeFlag == '0')
  {
    return FILE;
  }
  return (E_USTARFileType)(typeFlag - '0');
}

static ssize_t _VFSSeek(void*                 pDriverData,
                        void*                 pHandle,
                        S_SeekIOCTLArguments* pArgs)
{
  S_USTARFileDescriptor* pFileDesc;
  S_USTARMountData*      pData;
  ssize_t                retVal;
  ssize_t                newOffset;
  E_Return               err;

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDriverData != NULL &&
      pArgs != NULL &&
      MemoryIsMappedWithFlags(pArgs,
                              sizeof(S_SeekIOCTLArguments),
                              MEMMGR_MAP_USER |
                              MEMMGR_MAP_KERNEL |
                              MEMMGR_MAP_RO) == true)
  {
    pFileDesc = pHandle;
    pData     = pDriverData;

    err = KernelMutexLock(&pData->lock);
    if (err == NO_ERROR)
    {
      if (pArgs->direction == SEEK_SET)
      {
        newOffset = pArgs->offset;
      }
      else if (pArgs->direction == SEEK_CUR)
      {
        if (pArgs->offset > 0 &&
            (size_t)pArgs->offset > pFileDesc->fileSize - (size_t)pFileDesc->offset)
        {
          newOffset = -1;
        }
        else
        {
          newOffset = pFileDesc->offset + pArgs->offset;
        }
      }
      else if (pArgs->direction == SEEK_END)
      {
        if (pArgs->offset > 0)
        {
          newOffset = -1;
        }
        else
        {
          newOffset = (ssize_t)pFileDesc->fileSize + pArgs->offset;
        }
      }
      else
      {
        newOffset = -1;
      }

      if (newOffset >= 0 && (size_t)newOffset <= pFileDesc->fileSize)
      {
        pFileDesc->offset = newOffset;
        retVal = newOffset;
      }
      else
      {
        retVal = -EINVAL;
      }

      err = KernelMutexUnlock(&pData->lock);
      USTAR_ASSERT(err == NO_ERROR, "Failed to unlock mutex", err);

    }
    else
    {
      retVal = -EBADF;
    }
  }
  else
  {
    retVal = -EINVAL;
  }

  return retVal;
}

static ssize_t _VFSTell(void* pDriverData, void* pHandle, void* pArgs)
{
  S_USTARFileDescriptor* pDesc;
  ssize_t                retVal;
  S_USTARMountData*      pData;
  E_Return               err;

  (void)pArgs;

  if ((uintptr_t)pHandle == 0 || (uintptr_t)pHandle > (uintptr_t)-4095)
  {
    return -EBADF;
  }

  if (pDriverData != NULL)
  {
    pDesc  = pHandle;
    pData  = pDriverData;

    err = KernelMutexLock(&pData->lock);
    if (err == NO_ERROR)
    {
      retVal = pDesc->offset;
      err = KernelMutexUnlock(&pData->lock);
      USTAR_ASSERT(err == NO_ERROR, "Failed to unlock mutex", err);
    }
    else
    {
      retVal = -EBADF;
    }
  }
  else
  {
    retVal = -EINVAL;
  }

  return retVal;
}

static bool _HasEmittedChild(int32_t     devFd,
                             const char* kpParentPrefix,
                             size_t      parentLen,
                             const char* kpChildName,
                             size_t      childLen,
                             uint64_t    stopBlockId)
{
  S_USTARBlock         scanBlock;
  S_SeekIOCTLArguments seekArgs;
  char                 scanFullName[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];
  uint64_t             scanBlockId;
  size_t               scanChildLen;

  seekArgs.direction = SEEK_SET;
  seekArgs.offset    = 0;
  if (VFSIOCTL(devFd, VFS_IOCTL_FILE_SEEK, &seekArgs) < 0 ||
      VFSRead(devFd, &scanBlock, USTAR_BLOCK_SIZE) != USTAR_BLOCK_SIZE)
  {
    return false;
  }

  scanBlockId = 0;
  while (scanBlock.fileName[0] != 0 && scanBlockId < stopBlockId)
  {
    if (_CheckBlock(&scanBlock) != NO_ERROR)
    {
      break;
    }

    _BuildFullPath(&scanBlock, scanFullName, sizeof(scanFullName));
    if ((parentLen == 0 || strncmp(kpParentPrefix, scanFullName, parentLen) == 0) &&
        scanFullName[parentLen] != 0)
    {
      scanChildLen = 0;
      while (scanFullName[parentLen + scanChildLen] != 0 &&
             scanFullName[parentLen + scanChildLen] != VFS_PATH_DELIMITER)
      {
        ++scanChildLen;
      }

      if (scanChildLen == childLen &&
          strncmp(kpChildName, scanFullName + parentLen, childLen) == 0)
      {
        return true;
      }
    }

    _GetNextFile(devFd, &scanBlock, &scanBlockId);
  }

  return false;
}

static E_Return _ResolveLinkTarget(E_USTARFileType linkType,
                                   const char*     kpLinkPath,
                                   const char*     kpTargetRaw,
                                   size_t          targetRawMax,
                                   char*           pOutPath,
                                   size_t          outMax)
{
  char   rawBuf[USTAR_FILENAME_MAX_LENGTH + 1];
  char   combined[USTAR_PREFIX_NAME_LENGTH + USTAR_FILENAME_MAX_LENGTH + 2];
  size_t rawLen;
  size_t baseLen;
  size_t srcIdx;
  size_t dstIdx;
  size_t segStart;
  size_t segLen;

  rawLen = strnlen(kpTargetRaw, targetRawMax);
  if (rawLen == 0)
  {
    return ERR_INVALID_VALUE;
  }
  memcpy(rawBuf, kpTargetRaw, rawLen);
  rawBuf[rawLen] = 0;

  if (linkType == HARD_LINK || rawBuf[0] == VFS_PATH_DELIMITER)
  {
    srcIdx = 0;
    while (rawBuf[srcIdx] == VFS_PATH_DELIMITER)
    {
      ++srcIdx;
    }
    if (rawLen - srcIdx >= sizeof(combined))
    {
      return ERR_INVALID_VALUE;
    }
    memcpy(combined, rawBuf + srcIdx, rawLen - srcIdx + 1);
  }
  else
  {
    baseLen = strnlen(kpLinkPath, sizeof(combined));
    while (baseLen > 0 && kpLinkPath[baseLen - 1] != VFS_PATH_DELIMITER)
    {
      --baseLen;
    }
    if (baseLen + rawLen >= sizeof(combined))
    {
      return ERR_INVALID_VALUE;
    }
    memcpy(combined, kpLinkPath, baseLen);
    memcpy(combined + baseLen, rawBuf, rawLen + 1);
  }

  /* Normalize '.' and '..' components */
  srcIdx = 0;
  dstIdx = 0;
  while (combined[srcIdx] != 0)
  {
    while (combined[srcIdx] == VFS_PATH_DELIMITER)
    {
      ++srcIdx;
    }
    if (combined[srcIdx] == 0)
    {
      break;
    }

    segStart = srcIdx;
    while (combined[srcIdx] != 0 && combined[srcIdx] != VFS_PATH_DELIMITER)
    {
      ++srcIdx;
    }
    segLen = srcIdx - segStart;

    if (segLen == 1 && combined[segStart] == '.')
    {
      continue;
    }
    else if (segLen == 2 &&
             combined[segStart] == '.' &&
             combined[segStart + 1] == '.')
    {
      if (dstIdx == 0)
      {
        /* Escapes archive root */
        return ERR_INVALID_VALUE;
      }
      while (dstIdx > 0 && pOutPath[dstIdx - 1] != VFS_PATH_DELIMITER)
      {
        --dstIdx;
      }
      if (dstIdx > 0 && pOutPath[dstIdx - 1] == VFS_PATH_DELIMITER)
      {
        --dstIdx;
      }
    }
    else
    {
      if (dstIdx > 0)
      {
        if (dstIdx + 1 >= outMax)
        {
          return ERR_INVALID_VALUE;
        }
        pOutPath[dstIdx++] = VFS_PATH_DELIMITER;
      }
      if (dstIdx + segLen >= outMax)
      {
        return ERR_INVALID_VALUE;
      }
      memcpy(pOutPath + dstIdx, combined + segStart, segLen);
      dstIdx += segLen;
    }
  }

  pOutPath[dstIdx] = 0;
  if (dstIdx == 0 && linkType == HARD_LINK)
  {
    return ERR_INVALID_VALUE;
  }
  return NO_ERROR;
}

/***************************** DRIVER REGISTRATION ****************************/
VFS_REG_FS(sUSTARDriver);

/************************************ EOF *************************************/