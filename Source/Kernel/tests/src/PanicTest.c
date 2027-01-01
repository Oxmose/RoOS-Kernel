

/*******************************************************************************
 * @file PanicTest.c
 *
 * @see TestFramework.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 23/05/2024
 *
 * @version 1.0
 *
 * @brief Testing framework panic testing.
 *
 * @details Testing framework panic testing.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/
#include <TestList.h>
#if defined(_TESTING_FRAMEWORK_ENABLED) && TEST_PANIC_ENABLED

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/
/* Included headers */
#include <Panic.h>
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
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/

void PanicTest(void)
{
  KernelPanic(0, "PANIC_TEST", "Test panic", __FILE__, __LINE__, false, false);

  /* We should never reach this point */
  TEST_POINT_ASSERT_RCODE(PANIC_TEST_SUCCESS_ID,
                          true,
                          NO_ERROR,
                          ERR_UNAUTHORIZED_ACTION,
                          TEST_PANIC_ENABLED);
  TEST_FRAMEWORK_END();
}

#endif /* TEST_PANIC_ENABLED */

/************************************ EOF *************************************/