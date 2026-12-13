/*******************************************************************************
 * @file pic.c
 *
 * @see pic.h
 *
 * @author Alexy Torres Aurora Dugo
 *
 * @date 23/05/2024
 *
 * @version 2.0
 *
 * @brief PIC (programmable interrupt controller) driver.
 *
 * @details PIC (programmable interrupt controller) driver. Allows to remap
 * the PIC IRQ, set the IRQs mask and manage EoI for the X86 PIC.
 *
 * @copyright Alexy Torres Aurora Dugo
 ******************************************************************************/

/*******************************************************************************
 * INCLUDES
 ******************************************************************************/

/* Included headers */
#include <X64Cpu.h>
#include <stdint.h>
#include <Critical.h>
#include <DriverManager.h>

/* Configuration files */
#include <config.h>

/* Unit test header */
/* No unit test: this module is tested in real-world conditions. */

/* Header file */
#include <PIC.h>

/*******************************************************************************
 * CONSTANTS
 ******************************************************************************/
/** @brief Current module name */
#define MODULE_NAME "X86 PIC"

/** @brief PIC End of Interrupt command. */
#define PIC_EOI 0x20

/** @brief PIC ICW4 needed flag. */
#define PIC_ICW1_ICW4      0x01U
/** @brief PIC initialization flag. */
#define PIC_ICW1_INIT      0x10U
/** @brief PIC 8086/88 (MCS-80/85) mode flag. */
#define PIC_ICW4_8086        0x01U

/** @brief Master PIC Base interrupt line for the lowest IRQ. */
#define PIC0_BASE_INTERRUPT_LINE (0x20U)
/** @brief Slave PIC Base interrupt line for the lowest IRQ. */
#define PIC1_BASE_INTERRUPT_LINE (PIC0_BASE_INTERRUPT_LINE + 8U)

/** @brief PIC's master command ports. */
#define PIC_MASTER_COMM_PORT 0x20U
/** @brief PIC's master data ports. */
#define PIC_MASTER_DATA_PORT 0x21U
/** @brief PIC's slave command ports. */
#define PIC_SLAVE_COMM_PORT  0xA0U
/** @brief PIC's slave data ports. */
#define PIC_SLAVE_DATA_PORT  0xA1U

/** @brief Unused legacy POST diagnostic port used for 8259A I/O recovery delay. */
#define PIC_IO_WAIT_PORT 0x80U

/*******************************************************************************
 * STRUCTURES AND TYPES
 ******************************************************************************/
/* None */

/*******************************************************************************
 * MACROS
 ******************************************************************************/
/* None */

/*******************************************************************************
 * STATIC FUNCTIONS DECLARATIONS
 ******************************************************************************/
/**
 * @brief Attaches the PIC driver to the system.
 *
 * @details Attaches the PIC driver to the system. This function will
 * initialize the PIC hardware and retrieve the PIC parameters.
 *
 *
 * @return The success state or the error code.
 */
static E_Return _Attach(void);

/*******************************************************************************
 * GLOBAL VARIABLES
 ******************************************************************************/

/************************* Imported global variables **************************/
/* None */

/************************* Exported global variables **************************/
/* None */

/************************** Static global variables ***************************/
/** @brief PIC driver instance. */
static S_LayerDriver  sX86PICDriver =
{
  .pName         = "X86 PIC Driver",
  .pDescription  = "X86 Programmable Interrupt Controller Driver for roOs",
  .pVersion      = "2.0",
  .layer         = 0,
  .pDriverAttach = _Attach
};

/*******************************************************************************
 * FUNCTIONS
 ******************************************************************************/
static E_Return _Attach(void)
{
  uint32_t intState;

  KERNEL_ENTER_CRITICAL_LOCAL(intState);

  /* Initialize the master, remap IRQs */
  CPUPortWriteByte(PIC_ICW1_ICW4 | PIC_ICW1_INIT, PIC_MASTER_COMM_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(PIC0_BASE_INTERRUPT_LINE, PIC_MASTER_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(0x4, PIC_MASTER_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(PIC_ICW4_8086, PIC_MASTER_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  /* Set EOI */
  CPUPortWriteByte(PIC_EOI, PIC_MASTER_COMM_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  /* Disable all IRQs */
  CPUPortWriteByte(0xFF, PIC_MASTER_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);

  /* Initialize the slave, remap IRQs */
  CPUPortWriteByte(PIC_ICW1_ICW4 | PIC_ICW1_INIT, PIC_SLAVE_COMM_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(PIC1_BASE_INTERRUPT_LINE, PIC_SLAVE_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(0x2, PIC_SLAVE_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  CPUPortWriteByte(PIC_ICW4_8086, PIC_SLAVE_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  /* Set EOI */
  CPUPortWriteByte(PIC_EOI, PIC_SLAVE_COMM_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);
  /* Disable all IRQs */
  CPUPortWriteByte(0xFF, PIC_SLAVE_DATA_PORT);
  CPUPortWriteByte(0x00, PIC_IO_WAIT_PORT);

  KERNEL_EXIT_CRITICAL_LOCAL(intState);

  return NO_ERROR;
}

/***************************** DRIVER REGISTRATION ****************************/
DRIVERMGR_REG_LAYER(sX86PICDriver);

/************************************ EOF *************************************/