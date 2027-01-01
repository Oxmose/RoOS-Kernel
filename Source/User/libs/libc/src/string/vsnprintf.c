/*******************************************************************************
 * @file vsnprintf.c
 *
 * @see stdlib.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 21/07/2024
 *
 * @version 1.0
 *
 * @brief vsnprintf function. To be used with stdlib.h header.
 *
 * @details vsnprintf function. To be used with stdlib.h header.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <stdbool.h>

/* Header file */
#include <stdlib.h>

/*******************************************************************************
 * CONSTANTS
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
 * @brief Get a sequence value argument for integers.
 *
 * @details Get a sequence value argument for integers. The function will read
 * the next argument from the variable argument list and store it in the value
 * parameter. The function will read the argument according to the length
 * modifier and will extend the value if necessary.
 *
 * @param[out] VAL The value to store the argument.
 * @param[in] ARGS The variable argument list.
 * @param[in] LENGTH_MOD The length modifier for the argument.
 * @param[in] EXTEND Whether to extend the value if necessary.
 */
#define GET_SEQ_VAL(VAL, ARGS, LENGTH_MOD, EXTEND)             \
{                                                              \
  /* Harmonize length */                                       \
  if (LENGTH_MOD > 8)                                          \
  {                                                            \
    LENGTH_MOD = 8;                                            \
  }                                                            \
                                                               \
  switch (LENGTH_MOD)                                          \
  {                                                            \
    case 1:                                                    \
      VAL = (__builtin_va_arg(ARGS, uint32_t) & 0xFF);         \
      if (((uint64_t)VAL & 0x80) != 0 && EXTEND == true)       \
      {                                                        \
          VAL |= 0xFFFFFFFFFFFFFF00;                           \
      }                                                        \
      break;                                                   \
    case 2:                                                    \
      VAL = (__builtin_va_arg(ARGS, uint32_t) & 0xFFFF);       \
      if (((uint64_t)VAL & 0x8000) != 0 && EXTEND == true)     \
      {                                                        \
          VAL |= 0xFFFFFFFFFFFF0000;                           \
      }                                                        \
      break;                                                   \
    case 4:                                                    \
      VAL = __builtin_va_arg(ARGS, uint32_t);                  \
      if (((uint64_t)VAL & 0x80000000) != 0 && EXTEND == true) \
      {                                                        \
          VAL |= 0xFFFFFFFF00000000;                           \
      }                                                        \
      break;                                                   \
    case 8:                                                    \
      VAL = __builtin_va_arg(ARGS, uint64_t);                  \
      break;                                                   \
    default:                                                   \
      VAL = __builtin_va_arg(ARGS, uint32_t);                  \
      if (((uint64_t)VAL & 0x80000000) != 0 && EXTEND == true) \
      {                                                        \
          VAL |= 0xFFFFFFFF00000000;                           \
      }                                                        \
  }                                                            \
}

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
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/

/**
 * @brief Converts a string to upper case characters.
 *
 * @details Transforms all lowercase character of a NULL terminated string to
 * uppercase characters.
 *
 * @param[in, out] pString The string to tranform.
 */
static inline void _ToUpper(char* pString);

/**
 * @brief Converts a string to upper case characters.
 *
 * @details Transforms all uppercase character of a NULL terminated string to
 * lowercase characters.
 *
 * @param[in, out] pString The string to tranform.
 */
static inline void _ToLower(char* pString);

/**
 * @brief Copies a character to the buffer.
 *
 * @details Copies a character to the buffer. The offset of  the buffer is
 * updated in the function and the function does not copy more than the size
 * of the buffer.
 *
 * @param[out] pBuffer The buffer to fill.
 * @param[in, out] pOffset The pointer to the buffer offset. It is updated by
 * the copy.
 * @param[in] kSize The maximal size of the buffer.
 * @param[in] kChar The character to copy.
 */
static inline void _ToBufferChar(char*        pBuffer,
                                 size_t*      pOffset,
                                 const size_t kSize,
                                 const char   kChar);

/**
 * @brief Copies a string to the buffer.
 *
 * @details Copies a string to the buffer. The offset of  the buffer is
 * updated in the function and the function does not copy more than the size
 * of the buffer.
 *
 * @param[out] pBuffer The buffer to fill.
 * @param[in, out] pOffset The pointer to the buffer offset. It is updated by
 * the copy.
 * @param[in] kSize The maximal size of the buffer.
 * @param[in] kStr The string to copy.
 */
static inline void _ToBufferString(char*        pBuffer,
                                   size_t*      pOffset,
                                   const size_t kSize,
                                   const char*  kStr);

/**
 * @brief Formats a string to a buffer in memory.
 *
 * @details Formats a string to a buffer in memory. The buffer is not filled
 * more than its size.
 *
 * @param[out] pBuffer The buffer to fill.
 * @param[in] kSize The maximal size of the buffer.
 * @param[in] kFmt The format string to use.
 * @param[in] args Additional parameters for the format.
 */
static size_t _FormatArgs(char*             pBuffer,
                          const size_t      kSize,
                          const char*       kpFmt,
                          __builtin_va_list args);

/**
 * @brief Copies a string to the buffer with a maximal length.
 *
 * @details Copies a string to the buffer with a maximal length. The offset of
 *  the buffer is updated in the function and the function does not copy more
 * than the size of the buffer.
 *
 * @param[out] pBuffer The buffer to fill.
 * @param[in, out] pOffset The pointer to the buffer offset. It is updated by
 * the copy.
 * @param[in] kSize The maximal size of the buffer.
 * @param[in] kStr The string to copy.
 * @param[in] kMaxLen The maximal length of the string to copy.
 */
static inline void _ToBufferStringN(char*        pBuffer,
                                    size_t*      pOffset,
                                    const size_t kSize,
                                    const char*  kStr,
                                    const size_t kMaxLen);

/**
 * @brief Emits a formatted integer to the buffer.
 *
 * @details Emits a formatted integer to the buffer. The integer is formatted
 * according to the parameters given as input.
 *
 * @param[out] pBuffer The buffer to fill.
 * @param[in, out] pBufferPos The pointer to the buffer offset. It is updated by
 * the copy.
 * @param[in] kSize The maximal size of the buffer.
 * @param[in] kpDigits The digits to use for the integer representation.
 * @param[in] kpPrefix The prefix to use for the integer representation.
 * @param[in] kWidth The width of the integer representation.
 * @param[in] kPrecision The precision of the integer representation.
 * @param[in] kHasPrecision Whether the precision is set or not.
 * @param[in] kLeftAlign Whether the integer should be left aligned or not.
 * @param[in] kPadChar The character to use for padding.
 */
static void _EmitFormattedInt(char*        pBuffer,
                              size_t*      pBufferPos,
                              const size_t kSize,
                              const char*  kpDigits,
                              const char*  kpPrefix,
                              const size_t kWidth,
                              const size_t kPrecision,
                              const bool   kHasPrecision,
                              const bool   kLeftAlign,
                              const char   kPadChar);
/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

static inline void _ToUpper(char* pString)
{
  /* For each character of the string */
  while (*pString != 0)
  {
    /* If the character is lowercase, makes it uppercase */
    if (*pString > 96 && *pString < 123)
    {
      *pString = *pString - 32;
    }
    ++pString;
  }
}

static inline void _ToLower(char* pString)
{
  /* For each character of the string */
  while (*pString != 0)
  {
    /* If the character is uppercase, makes it lowercase */
    if (*pString > 64 && *pString < 91)
    {
      *pString = *pString + 32;
    }
    ++pString;
  }
}

static inline void _ToBufferChar(char*        pBuffer,
                                 size_t*      pOffset,
                                 const size_t kSize,
                                 const char   kChar)
{
  if (pBuffer != NULL && kSize > 0U && *pOffset < kSize - 1U)
  {
    pBuffer[*pOffset] = kChar;
  }
  *pOffset += 1;
}

static inline void _ToBufferString(char*        pBuffer,
                                   size_t*      pOffset,
                                   const size_t kSize,
                                   const char*  kStr)
{
  while (*kStr != 0)
  {
    _ToBufferChar(pBuffer, pOffset, kSize, *kStr);
    ++kStr;
  }
}

static size_t _FormatArgs(char*             pBuffer,
                          const size_t      kSize,
                          const char*       kpFmt,
                          __builtin_va_list args)
{
  size_t      pos;
  size_t      strLength;
  uint64_t    seqVal;
  size_t      strSize;
  uint8_t     modifier;
  uint8_t     lengthMod;
  size_t      paddingMod;
  size_t      precisionMod;
  bool        hasPrecision;
  bool        inPrecision;
  bool        leftAlignMod;
  bool        altFormMod;
  bool        upperMod;
  char        padCharMod;
  char        tmpSeq[128];
  char*       pArgsValue;
  size_t      bufferPos;
  const char* pSeqStart;
  const char* pPrefix;

  bufferPos    = 0;
  modifier     = 0;
  lengthMod    = 4;
  paddingMod   = 0;
  precisionMod = 0;
  hasPrecision = false;
  inPrecision  = false;
  leftAlignMod = false;
  altFormMod   = false;
  upperMod     = false;
  padCharMod   = ' ';
  strLength    = strlen(kpFmt);

  for (pos = 0; pos < strLength; ++pos)
  {
    if (kpFmt[pos] == '%')
    {
        /* If we encouter this character in a modifier sequence, it was
         * just an escape one.
         */
        modifier = !modifier;
        if (modifier)
        {
          continue;
        }
        else
        {
          _ToBufferChar(pBuffer, &bufferPos, kSize, kpFmt[pos]);
        }
    }
    else if (modifier)
    {
      switch (kpFmt[pos])
      {
        /* Flag mods */
        case '-':
          leftAlignMod = true;
          continue;
        case '#':
          altFormMod = true;
          continue;
        case '.':
          hasPrecision = true;
          inPrecision  = true;
          precisionMod = 0;
          continue;
        case '*':
          if (inPrecision == true)
          {
            int precArg = __builtin_va_arg(args, int);
            if (precArg >= 0)
            {
              precisionMod = (size_t)precArg;
            }
            else
            {
              hasPrecision = false;
              precisionMod = 0;
            }
            inPrecision = false;
          }
          else
          {
            int widthArg = __builtin_va_arg(args, int);
            if (widthArg < 0)
            {
              leftAlignMod = true;
              paddingMod   = (size_t)(-(int64_t)widthArg);
            }
            else
            {
              paddingMod = (size_t)widthArg;
            }
          }
          continue;

        /* Length mods */
        case 'h':
          if (lengthMod > 1U)
          {
            lengthMod /= 2U;
          }
          continue;
        case 'l':
          if (lengthMod < 8U)
          {
            lengthMod *= 2U;
          }
          continue;
        case 'z':
        case 't':
          lengthMod = sizeof(size_t);
          continue;

        /* Specifier mods */
        case 's':
          pArgsValue = __builtin_va_arg(args, char*);
          if (pArgsValue == NULL)
          {
            pArgsValue = "(null)";
          }
          if (hasPrecision == true)
          {
            strSize = 0;
            while (strSize < precisionMod && pArgsValue[strSize] != 0)
            {
              ++strSize;
            }
          }
          else
          {
            strSize = strlen(pArgsValue);
          }
          if (leftAlignMod == false)
          {
            while (paddingMod > strSize)
            {
              _ToBufferChar(pBuffer, &bufferPos, kSize, ' ');
              --paddingMod;
            }
          }
          _ToBufferStringN(pBuffer, &bufferPos, kSize, pArgsValue, strSize);
          if (leftAlignMod == true)
          {
            while (paddingMod > strSize)
            {
              _ToBufferChar(pBuffer, &bufferPos, kSize, ' ');
              --paddingMod;
            }
          }

          break;
        case 'd':
        case 'i':
          GET_SEQ_VAL(seqVal, args, lengthMod, true);
          memset(tmpSeq, 0, sizeof(tmpSeq));
          itoa(seqVal, tmpSeq, 10);
          pSeqStart = tmpSeq;
          pPrefix   = "";
          if (pSeqStart[0] == '-')
          {
            pPrefix = "-";
            ++pSeqStart;
          }
          _EmitFormattedInt(pBuffer, &bufferPos, kSize, pSeqStart, pPrefix,
                            paddingMod, precisionMod, hasPrecision,
                            leftAlignMod, padCharMod);
          break;
        case 'u':
          GET_SEQ_VAL(seqVal, args, lengthMod, false);
          memset(tmpSeq, 0, sizeof(tmpSeq));
          uitoa(seqVal, tmpSeq, 10);
          pSeqStart = tmpSeq;
          _EmitFormattedInt(pBuffer, &bufferPos, kSize, tmpSeq, "",
                            paddingMod, precisionMod, hasPrecision,
                            leftAlignMod, padCharMod);
          break;
        case 'X':
          upperMod = true;
          __attribute__ ((fallthrough));
        case 'x':
          GET_SEQ_VAL(seqVal, args, lengthMod, false);
          memset(tmpSeq, 0, sizeof(tmpSeq));
          uitoa(seqVal, tmpSeq, 16);
          if (upperMod == true)
          {
            _ToUpper(tmpSeq);
            pPrefix = (altFormMod == true && seqVal != 0U) ? "0X" : "";
          }
          else
          {
            _ToLower(tmpSeq);
            pPrefix = (altFormMod == true && seqVal != 0U) ? "0X" : "";
          }
          _EmitFormattedInt(pBuffer, &bufferPos, kSize, tmpSeq, pPrefix,
                            paddingMod, precisionMod, hasPrecision,
                            leftAlignMod, padCharMod);
          break;
        case 'P':
          upperMod = true;
          __attribute__ ((fallthrough));
        case 'p':
          lengthMod = sizeof(uintptr_t);
          GET_SEQ_VAL(seqVal, args, lengthMod, false);
          memset(tmpSeq, 0, sizeof(tmpSeq));
          uitoa(seqVal, tmpSeq, 16);
          if (upperMod == true)
          {
            _ToUpper(tmpSeq);
          }
          else
          {
            _ToLower(tmpSeq);
          }
          _EmitFormattedInt(pBuffer, &bufferPos, kSize, tmpSeq,
                            (altFormMod == true) ? "0x" : "",
                            paddingMod, 2U * sizeof(uintptr_t), true,
                            leftAlignMod, '0');
          break;
        case 'c':
          lengthMod = sizeof(char);
          GET_SEQ_VAL(seqVal, args, lengthMod, false);
          if (leftAlignMod == false)
          {
            while (paddingMod > 1U)
            {
              _ToBufferChar(pBuffer, &bufferPos, kSize, ' ');
              --paddingMod;
            }
          }
          _ToBufferChar(pBuffer, &bufferPos, kSize, (char)seqVal);
          if (leftAlignMod == true)
          {
            while (paddingMod > 1U)
            {
              _ToBufferChar(pBuffer, &bufferPos, kSize, ' ');
              --paddingMod;
            }
          }
          break;

        /* Padding mods */
        case '0':
          if (inPrecision == true)
          {
            if (precisionMod <= (SIZE_MAX - 9U) / 10U)
            {
              precisionMod *= 10U;
            }
          }
          else if (paddingMod == 0)
          {
            padCharMod = '0';
          }
          else if (paddingMod <= (SIZE_MAX - 9U) / 10U)
          {
            paddingMod *= 10;
          }
          continue;
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
          if (inPrecision == true)
          {
            if (precisionMod <= (SIZE_MAX - 9U) / 10U)
            {
              precisionMod = precisionMod * 10U + (size_t)(kpFmt[pos] - '0');
            }
          }
          else if (paddingMod <= (SIZE_MAX - 9U) / 10U)
          {
            paddingMod = paddingMod * 10U + (size_t)(kpFmt[pos] - '0');
          }
          continue;
        default:
          _ToBufferChar(pBuffer, &bufferPos, kSize, '%');
          _ToBufferChar(pBuffer, &bufferPos, kSize, kpFmt[pos]);
          break;
      }
    }
    else
    {
      _ToBufferChar(pBuffer, &bufferPos, kSize, kpFmt[pos]);
    }

    /* Reinit mods */
    lengthMod    = 4;
    paddingMod   = 0;
    precisionMod = 0;
    hasPrecision = false;
    inPrecision  = false;
    leftAlignMod = false;
    altFormMod   = false;
    upperMod     = false;
    padCharMod   = ' ';
    modifier     = 0;
  }

  if (modifier != 0)
  {
    _ToBufferChar(pBuffer, &bufferPos, kSize, '%');
  }

  if (pBuffer != NULL && kSize > 0U)
  {
    pBuffer[bufferPos < kSize ? bufferPos : (kSize - 1U)] = 0;
  }

  return bufferPos;
}

static inline void _ToBufferStringN(char*        pBuffer,
                                    size_t*      pOffset,
                                    const size_t kSize,
                                    const char*  kStr,
                                    const size_t kMaxLen)
{
  size_t count = 0;
  while (count < kMaxLen && *kStr != 0)
  {
    _ToBufferChar(pBuffer, pOffset, kSize, *kStr);
    ++kStr;
    ++count;
  }
}

static void _EmitFormattedInt(char*        pBuffer,
                              size_t*      pBufferPos,
                              const size_t kSize,
                              const char*  kpDigits,
                              const char*  kpPrefix,
                              const size_t kWidth,
                              const size_t kPrecision,
                              const bool   kHasPrecision,
                              const bool   kLeftAlign,
                              const char   kPadChar)
{
  size_t digitLen;
  size_t prefixLen;
  size_t zeroPad;
  size_t totalLen;
  size_t spacePad;
  char   effPad;

  digitLen  = strlen(kpDigits);
  prefixLen = strlen(kpPrefix);

  /* C99: %.0d with value 0 produces no digits */
  if (kHasPrecision == true && kPrecision == 0U &&
      digitLen == 1U && kpDigits[0] == '0')
  {
    digitLen = 0U;
  }

  zeroPad = (kHasPrecision == true && kPrecision > digitLen)
              ? (kPrecision - digitLen)
              : 0U;
  totalLen = prefixLen + zeroPad + digitLen;
  spacePad = (kWidth > totalLen) ? (kWidth - totalLen) : 0U;

  /* C99: '-' or explicit precision disables '0' width padding */
  effPad = (kLeftAlign == true || kHasPrecision == true) ? ' ' : kPadChar;

  if (kLeftAlign == false && effPad == ' ')
  {
    while (spacePad > 0U)
    {
      _ToBufferChar(pBuffer, pBufferPos, kSize, ' ');
      --spacePad;
    }
  }

  _ToBufferString(pBuffer, pBufferPos, kSize, kpPrefix);

  if (kLeftAlign == false && effPad == '0')
  {
    while (spacePad > 0U)
    {
      _ToBufferChar(pBuffer, pBufferPos, kSize, '0');
      --spacePad;
    }
  }

  while (zeroPad > 0U)
  {
    _ToBufferChar(pBuffer, pBufferPos, kSize, '0');
    --zeroPad;
  }

  _ToBufferStringN(pBuffer, pBufferPos, kSize, kpDigits, digitLen);

  if (kLeftAlign == true)
  {
    while (spacePad > 0U)
    {
      _ToBufferChar(pBuffer, pBufferPos, kSize, ' ');
      --spacePad;
    }
  }
}

int vsnprintf(char*             pBuffer,
              size_t            size,
              const char*       kpFmt,
              __builtin_va_list args)
{
  size_t written;

  if (kpFmt == NULL || (pBuffer == NULL && size > 0U))
  {
    errno = EINVAL;
    return -1;
  }
  else
  {
    written = _FormatArgs(pBuffer, size, kpFmt, args);
    if (written > (size_t)__INT_MAX__)
    {
      errno = EOVERFLOW;
      return -1;
    }
    return (int)written;
  }
}

/************************************ EOF *************************************/