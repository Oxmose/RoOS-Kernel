
/*******************************************************************************
 * @file KernelHeapTest.c
 *
 * @see TestFramework.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 23/05/2024
 *
 * @version 1.0
 *
 * @brief Testing framework kernel heap testing.
 *
 * @details Testing framework kernel heap testing.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_KHEAP_ENABLED

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <stdbool.h>
#include <KernelHeap.h>
#include <KernelError.h>

/* Configuration files */
#include <config.h>

/* Header file */
#include <TestFramework.h>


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
/* None */

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
extern uint8_t _KERNEL_NON_FREE_HEAP_BASE;
extern uint8_t _KERNEL_NON_FREE_HEAP_SIZE;

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
static void _TestKHeapNoFree(void);
static void _TestKHeapFree(void);
static void _TestKHeapProcess(void);

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static void _TestKHeapNoFree(void)
{
  uintptr_t allocated;
  uintptr_t previousAlloc;
  uintptr_t upBound;
  uintptr_t downBound;
  uintptr_t expected;
  uint32_t  i;

  downBound = (uintptr_t)&_KERNEL_NON_FREE_HEAP_BASE;
  upBound = downBound + (uintptr_t)&_KERNEL_NON_FREE_HEAP_SIZE;

  allocated = (uintptr_t)KMallocNoFree(0);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALLOC(20),
                            allocated == 0,
                            0,
                            allocated,
                            TEST_KHEAP_ENABLED);
  allocated = (uintptr_t)KMallocNoFree(KHEAP_MAX_ALLOC_SIZE + 1ULL);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALLOC(21),
                            allocated == 0,
                            0,
                            allocated,
                            TEST_KHEAP_ENABLED);

  previousAlloc = 0;
  for (i = 0; i < 20; ++i)
  {
    allocated = (uintptr_t)KMallocNoFree(1);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALIGN(i),
                              allocated != 0 && (allocated & 0xFULL) == 0,
                              1,
                              allocated != 0 && (allocated & 0xFULL) == 0,
                              TEST_KHEAP_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_RANGE(i),
                              allocated >= downBound &&
                              allocated < upBound &&
                              1 <= upBound - allocated,
                              1,
                              allocated >= downBound &&
                              allocated < upBound &&
                              1 <= upBound - allocated,
                              TEST_KHEAP_ENABLED);
    if (i > 0)
    {
      TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALLOC(i),
                                previousAlloc + 16 == allocated,
                                previousAlloc + 16,
                                allocated,
                                TEST_KHEAP_ENABLED);
    }
    previousAlloc = allocated;
  }

  allocated = (uintptr_t)KMallocNoFree(17);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALIGN(20),
                            allocated != 0 && (allocated & 0xFULL) == 0,
                            1,
                            allocated != 0 && (allocated & 0xFULL) == 0,
                            TEST_KHEAP_ENABLED);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_RANGE(20),
                            allocated >= downBound &&
                            allocated < upBound &&
                            17 <= upBound - allocated,
                            1,
                            allocated >= downBound &&
                            allocated < upBound &&
                            17 <= upBound - allocated,
                            TEST_KHEAP_ENABLED);

  previousAlloc = allocated;
  expected = (previousAlloc + 17 + 15) & ~(uintptr_t)0xFULL;
  allocated = (uintptr_t)KMallocNoFree(1);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_ALLOC(22),
                            expected == allocated,
                            expected,
                            allocated,
                            TEST_KHEAP_ENABLED);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_NO_FREE_RANGE(22),
                            allocated >= downBound &&
                            allocated < upBound &&
                            1 <= upBound - allocated,
                            1,
                            allocated >= downBound &&
                            allocated < upBound &&
                            1 <= upBound - allocated,
                            TEST_KHEAP_ENABLED);
}

static void _TestKHeapFree(void)
{
  static const size_t kSizes[] =
  {
    1, 15, 16, 17, 23, 24, 25, 31, 32, 33, 47, 48, 49,
    63, 64, 65, 95, 96, 127, 128, 191, 192, 255, 256,
    488, 489, 1000, 1001, 2024, 2025, 4072, 4073, 4096
  };
  void*     allocations[sizeof(kSizes) / sizeof(kSizes[0])];
  uintptr_t allocated;
  size_t    i;
  size_t    j;
  bool      dataValid;
  bool      rangesDisjoint;

  allocated = (uintptr_t)KMalloc(0);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(1200),
                            allocated == 0,
                            0,
                            allocated,
                            TEST_KHEAP_ENABLED);
  allocated = (uintptr_t)KMalloc(KHEAP_MAX_ALLOC_SIZE + 1ULL);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(1201),
                            allocated == 0,
                            0,
                            allocated,
                            TEST_KHEAP_ENABLED);

  KFree(NULL);

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); ++i)
  {
    allocations[i] = KMalloc(kSizes[i]);
    allocated = (uintptr_t)allocations[i];

    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(1202 + i * 4),
                              allocated != 0,
                              1,
                              allocated != 0,
                              TEST_KHEAP_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALIGN(i),
                              allocated != 0 && (allocated & 0xFULL) == 0,
                              0,
                              allocated & 0xFULL,
                              TEST_KHEAP_ENABLED);

    if (allocations[i] != NULL)
    {
      for (j = 0; j < kSizes[i]; ++j)
      {
        ((uint8_t*)allocations[i])[j] = (uint8_t)(i + j);
      }
    }
  }

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); ++i)
  {
    dataValid = allocations[i] != NULL;
    if (dataValid)
    {
      for (j = 0; j < kSizes[i]; ++j)
      {
        if (((uint8_t*)allocations[i])[j] != (uint8_t)(i + j))
        {
          dataValid = false;
          break;
        }
      }
    }
    TEST_POINT_ASSERT_UINT(TEST_KHEAP_FREE_RANGE(i),
                           dataValid,
                           1,
                           dataValid,
                           TEST_KHEAP_ENABLED);

    for (j = 0; j < i; ++j)
    {
      if (allocations[i] != NULL && allocations[j] != NULL)
      {
        uintptr_t currentStart;
        uintptr_t previousStart;

        currentStart = (uintptr_t)allocations[i];
        previousStart = (uintptr_t)allocations[j];
        rangesDisjoint =
            currentStart + kSizes[i] <= previousStart ||
            previousStart + kSizes[j] <= currentStart;
      }
      else
      {
        rangesDisjoint = true;
      }

      TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(1400 + i * 40 + j),
                                rangesDisjoint,
                                1,
                                rangesDisjoint,
                                TEST_KHEAP_ENABLED);
    }
  }

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); i += 2)
  {
    KFree(allocations[i]);
    allocations[i] = NULL;
  }
  for (i = (sizeof(kSizes) / sizeof(kSizes[0])); i > 0; --i)
  {
    if ((i - 1) % 2 != 0)
    {
      KFree(allocations[i - 1]);
      allocations[i - 1] = NULL;
    }
  }

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); ++i)
  {
    allocations[i] = KMalloc(kSizes[i]);
    allocated = (uintptr_t)allocations[i];
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(3000 + i * 2),
                              allocated != 0,
                              1,
                              allocated != 0,
                              TEST_KHEAP_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALIGN(1000 + i),
                              allocated != 0 && (allocated & 0xFULL) == 0,
                              0,
                              allocated & 0xFULL,
                              TEST_KHEAP_ENABLED);
    if (allocations[i] != NULL)
    {
      for (j = 0; j < kSizes[i]; ++j)
      {
        ((uint8_t*)allocations[i])[j] = (uint8_t)(i + j + 0x5AU);
      }
    }
  }

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); ++i)
  {
    dataValid = allocations[i] != NULL;
    if (dataValid)
    {
      for (j = 0; j < kSizes[i]; ++j)
      {
        if (((uint8_t*)allocations[i])[j] != (uint8_t)(i + j + 0x5AU))
        {
          dataValid = false;
          break;
        }
      }
    }
    TEST_POINT_ASSERT_UINT(TEST_KHEAP_FREE_RANGE(100 + i),
                           dataValid,
                           1,
                           dataValid,
                           TEST_KHEAP_ENABLED);
  }

  for (i = 0; i < (sizeof(kSizes) / sizeof(kSizes[0])); ++i)
  {
    KFree(allocations[i]);
  }
}

static void _TestKHeapProcess(void)
{
  E_Return      error;
  S_KernelHeap* pHeap;
  void*         pFirst;
  void*         pSecond;
  void*         pGuard;
  void*         pMerged;
  void*         pInvalid;
  uintptr_t     firstAddress;
  uint32_t      i;
  bool          payloadValid;

  pHeap = NULL;
  error = CreateProcessHeap(&pHeap);
  TEST_POINT_ASSERT_RCODE(TEST_KHEAP_FREE_ALLOC(5000),
                          error == NO_ERROR && pHeap != NULL,
                          NO_ERROR,
                          error,
                          TEST_KHEAP_ENABLED);
  if (error != NO_ERROR || pHeap == NULL)
  {
    return;
  }

  pInvalid = KMallocUser(0, pHeap);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5001),
                            pInvalid == NULL,
                            (uintptr_t)NULL,
                            (uintptr_t)pInvalid,
                            TEST_KHEAP_ENABLED);
  pInvalid = KMallocUser(KHEAP_MAX_ALLOC_SIZE + 1ULL, pHeap);
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5002),
                            pInvalid == NULL,
                            (uintptr_t)NULL,
                            (uintptr_t)pInvalid,
                            TEST_KHEAP_ENABLED);

  pFirst = KMallocUser(64, pHeap);
  pSecond = KMallocUser(64, pHeap);
  pGuard = KMallocUser(64, pHeap);
  pMerged = NULL;
  TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5003),
                            pFirst != NULL && pSecond != NULL && pGuard != NULL,
                            1,
                            pFirst != NULL && pSecond != NULL && pGuard != NULL,
                            TEST_KHEAP_ENABLED);

  if (pFirst != NULL && pSecond != NULL && pGuard != NULL)
  {
    firstAddress = (uintptr_t)pFirst;
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5004),
                              (firstAddress & 0xFULL) == 0,
                              0,
                              firstAddress & 0xFULL,
                              TEST_KHEAP_ENABLED);
    /* A 64-byte request occupies an 80-byte aligned block on this heap. */
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5005),
                              (uintptr_t)pSecond == (uintptr_t)pFirst + 80,
                              (uintptr_t)pFirst + 80,
                              (uintptr_t)pSecond,
                              TEST_KHEAP_ENABLED);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5006),
                              (uintptr_t)pGuard == (uintptr_t)pSecond + 80,
                              (uintptr_t)pSecond + 80,
                              (uintptr_t)pGuard,
                              TEST_KHEAP_ENABLED);

    KFreeUser(pFirst, pHeap);
    pFirst = NULL;
    KFreeUser(pSecond, pHeap);
    pSecond = NULL;

    pMerged = KMallocUser(120, pHeap);
    TEST_POINT_ASSERT_POINTER(TEST_KHEAP_FREE_ALLOC(5007),
                              pMerged != NULL &&
                              (uintptr_t)pMerged == firstAddress,
                              firstAddress,
                              (uintptr_t)pMerged,
                              TEST_KHEAP_ENABLED);
    if (pMerged != NULL)
    {
      for (i = 0; i < 120; ++i)
      {
        ((uint8_t*)pMerged)[i] = (uint8_t)i;
      }
      payloadValid = true;
      for (i = 0; i < 120; ++i)
      {
        if (((uint8_t*)pMerged)[i] != (uint8_t)i)
        {
          payloadValid = false;
          break;
        }
      }
      TEST_POINT_ASSERT_UINT(TEST_KHEAP_FREE_ALLOC(5008),
                             payloadValid,
                             1,
                             payloadValid,
                             TEST_KHEAP_ENABLED);
    }
  }

  KFreeUser(pMerged, pHeap);
  KFreeUser(pFirst, pHeap);
  KFreeUser(pSecond, pHeap);
  KFreeUser(pGuard, pHeap);
  KFreeUser(NULL, pHeap);
  DestroyProcessHeap(pHeap);
}

void KernelHeapTest(void)
{
  _TestKHeapNoFree();
  _TestKHeapFree();
  _TestKHeapProcess();

  TEST_FRAMEWORK_END();
}

#endif /* TEST_KHEAP_ENABLED */

/************************************ EOF *************************************/