/****************************************************************************
 Module
     PIC32_SPI_HAL.c
 Description
     Source file for the PIC32 SPI Hardware Abstraction Layer used in ME218
 Notes
     This is the prototype. Students will re-create this functionality
 History
 When           Who     What/Why
 -------------- ---     --------
  10/14/25 00:00 klg    added SPIOperate_HasSS1_Risen code
  10/03/21 12:32 jec    started coding
*****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
#include <xc.h>
#include <stdbool.h>
#include "PIC32_SPI_HAL.h"

/*--------------------------- External Variables --------------------------*/

/*----------------------------- Module Defines ----------------------------*/
// this is based on a 13 bit (max=8191) BRG register and 20MHz (50ns) PBCLK
// sample usage would look like this: RPB3R = MAP_SDO1;
#define MAX_SPI_PERIOD ((8191 + 1) * 2 * 50)
#define MAP_SS1 0b0011  // SP1 Slave Select
#define MAP_SS2 0b0100  // SP2 Slave Select
#define MAP_SDO1 0b0011 // SP1 Data Out
#define MAP_SDO2 0b0100 // SP2 Data Out
// SCK pins are fixed (not remappable): SCK1 is on RB14, SCK2 is on RB15
#define SCK1_PIN SPI_RPB14
#define SCK2_PIN SPI_RPB15

/*------------------------------ Module Types -----------------------------*/

/*---------------------------- Module Functions ---------------------------*/
static void selectModuleRegisters(SPI_Module_t WhichModule);
static bool isSPI_ModuleLegal(SPI_Module_t WhichModule);
static bool isSS_OutputPinLegal(SPI_Module_t WhichModule,
                                SPI_PinMap_t WhichPin);
static bool isSDOPinLegal(SPI_PinMap_t WhichPin);
static SPI_PinMap_t getSCKPin(SPI_Module_t WhichModule);
static void haltUnimplemented(void);

/*---------------------------- Module Variables ---------------------------*/
// these will allow us to reference both SPI1 & SPI2 through these pointers
static volatile __SPI1CONbits_t *pSPICON;
static volatile __SPI1CON2bits_t *pSPICON2;
static volatile uint32_t *pSPIBRG;
static volatile uint32_t *pSPIBUF;
static volatile __SPI1STATbits_t *pSPISTAT;

// these are the output mapping registers indexed by the SPI_PinMap_t value
static volatile uint32_t *const outputMapRegisters[] = {&RPA0R, &RPA1R,
                                                        &RPA2R, &RPA3R, &RPA4R,
                                                        &RPB0R, &RPB1R, &RPB2R, &RPB3R, &RPB4R, &RPB5R,
                                                        &RPB6R, &RPB7R, &RPB8R, &RPB9R, &RPB10R, &RPB11R, &RPB12R,
                                                        &RPB13R, &RPB14R, &RPB15R};

// these are the TRISxSET registers indexed by the SPI_PinMap_t value
static volatile uint32_t *const setTRISRegisters[] = {&TRISASET, &TRISASET,
                                                      &TRISASET, &TRISASET, &TRISASET,
                                                      &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET,
                                                      &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET,
                                                      &TRISBSET, &TRISBSET, &TRISBSET, &TRISBSET};

// these are the TRISxCLR registers indexed by the SPI_PinMap_t value
static volatile uint32_t *const clrTRISRegisters[] = {&TRISACLR, &TRISACLR,
                                                      &TRISACLR, &TRISACLR, &TRISACLR,
                                                      &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR,
                                                      &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR,
                                                      &TRISBCLR, &TRISBCLR, &TRISBCLR, &TRISBCLR};

// these are the ANSELxCLR registers indexed by the SPI_PinMap_t value
// this is an array of immutable pointers to the ANSELxCLR registers
// ANSELCLR values are masks with a 1 in the bit position of the pin to be cleared
// Usage: *clrANSELRegisters[SPI_RPB14] = mapPinMap2BitPosn[SPI_RPB14]
// RHS creates a mask for the pin that corresponds to all 0s except for the the bit position of the pin to be cleared
// LHS dereferences the pointer to the ANSELxCLR register for the pin to be cleared and writes the mask to it, clearing the ANSEL bit for that pin
static volatile uint32_t *const clrANSELRegisters[] = {&ANSELACLR, &ANSELACLR,
                                                       &ANSELACLR, &ANSELACLR, &ANSELACLR,
                                                       &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR,
                                                       &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR,
                                                       &ANSELBCLR, &ANSELBCLR, &ANSELBCLR, &ANSELBCLR};

// these are the bit positions indexed by the SPI_PinMap_t value
static uint32_t const mapPinMap2BitPosn[] = {1 << 0, 1 << 1,
                                             1 << 2, 1 << 3, 1 << 4,
                                             1 << 0, 1 << 1, 1 << 2, 1 << 3, 1 << 4, 1 << 5,
                                             1 << 6, 1 << 7, 1 << 8, 1 << 9, 1 << 10, 1 << 11,
                                             1 << 12, 1 << 13, 1 << 14, 1 << 15};

// these are the INT pin mapping constants indexed by the SPI_PinMap_t value
static uint32_t const mapPinMap2INTConst[] = {
    0b0000 /*RA0*/, 0b0000 /*RA1*/,
    0b0000 /*RA2*/, 0b0000 /*RA3*/, 0b0010 /*RA4*/,
    0b0010 /*RB0*/, 0b0010 /*RB1*/, 0b0100 /*RB2*/, 0b0001 /*RB3*/,
    0b0010 /*RB4*/, 0b0001 /*RB5*/, 0b0001 /*RB6*/, 0b0100 /*RB7*/,
    0b0100 /*RB8*/, 0b0100 /*RB9*/, 0b0011 /*RB10*/, 0b0011 /*RB11*/,
    0 /*RB12*/, 0b0011 /*RB13*/, 0b0001 /*RB14*/, 0b0011 /*RB15*/
};

static SPI_PinMap_t const LegalSSOutPins[][5] = {{SPI_RPA0, SPI_RPB3, SPI_RPB4,
                                                  SPI_RPB7, SPI_RPB15},
                                                 {SPI_RPA3, SPI_RPB0, SPI_RPB9,
                                                  SPI_RPB10, SPI_RPB14}};

static SPI_PinMap_t const LegalSDOxPins[] = {SPI_NO_PIN, SPI_RPA1, SPI_RPA2,
                                             SPI_RPA4, SPI_RPB1, SPI_RPB2,
                                             SPI_RPB5, SPI_RPB6, SPI_RPB8,
                                             SPI_RPB11, SPI_RPB13};

/*------------------------------ Module Code ------------------------------*/

/****************************************************************************
 Function
    SPISetup_BasicConfig

 Description
   Should be the first function called when setting up an SPI module.
   1) Disables the selected SPI Module
   2) Configures the SPI clock to be based on PBCLK
   3) Disables the Framed mode
   4) Disables the Audio mode
   Further function calls from the SPI HAL will be necessary to complete
   the module setup.
****************************************************************************/
bool SPISetup_BasicConfig(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;

  // Make sure that we have a legal module specified
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else // Legal module so set it up
  {
    selectModuleRegisters(WhichModule);

    SPISetup_DisableSPI(WhichModule); // Disable the selected SPI Module
    pSPICON->MCLKSEL = 0;             // Configure the SPI clock to be based on PBCLK
    pSPICON->FRMEN = 0;               // Disable the Framed mode
    pSPICON2->AUDEN = 0;              // Disable the Audio mode
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetup_SetFollower

 Description
   Sets the selected SPI Module to Follower mode and configures the SPI CLK
   pin as an input. NOTE:
   1) Either this function or the SPISetup_SetLeader function
   should be called immediately after the call to SPISetup_BasicConfig.
   2) the PIC32 documentation refers to this mode as slave mode.
****************************************************************************/
bool SPISetup_SetFollower(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  {
    selectModuleRegisters(WhichModule);
    SPISetup_DisableSPI(WhichModule);                       // Disable the selected SPI Module
    SPI_PinMap_t ClkPin = getSCKPin(WhichModule);           // RB14 for SPI1, RB15 for SPI2
    *clrANSELRegisters[ClkPin] = mapPinMap2BitPosn[ClkPin]; // disable analog on the CLK pin to make it a digital input
    *setTRISRegisters[ClkPin] = mapPinMap2BitPosn[ClkPin];  // set the CLK pin as an input
    pSPICON->MSTEN = 0;                                     // Configure the module as a Follower
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetup_SetLeader

 Description
   Sets the selected SPI Module to leader mode, configures the SPI CLK
   pin as an output, and sets the input sample phase.
   NOTE: 1) Either this function or the SPISetup_SetFollower function should
   be called immediately after the call to SPISetup_BasicConfig.
   2) the PIC32 documentation refers to this mode as master mode.
****************************************************************************/
bool SPISetup_SetLeader(SPI_Module_t WhichModule, SPI_SamplePhase_t WhichPhase)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function

  // check if the sample phase is legal by checking if it is either 0 or 1
  // if either check fails, set the return value to false and return
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else if ((WhichPhase != SPI_SMP_MID) && (WhichPhase != SPI_SMP_END)) // SPI_SMP_MID = 0, SPI_SMP_END = 1 -- provided in source code
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // make sure the module is disabled before changing its configuration
    SPISetup_DisableSPI(WhichModule);
    // get the fixed CLK pin for this module (RB14 for SPI1, RB15 for SPI2)
    SPI_PinMap_t ClkPin = getSCKPin(WhichModule);
    // not really concerned with ANSEL here since it's an output, but clear it anyway
    *clrANSELRegisters[ClkPin] = mapPinMap2BitPosn[ClkPin];
    // use the tris registers to set the CLK pin as an output
    *clrTRISRegisters[ClkPin] = mapPinMap2BitPosn[ClkPin];
    // set the SPICON MSTEN bit to 1 to configure the module as a leader
    pSPICON->MSTEN = 1;
    // set the SPICON SMP bit to the requested sample phase
    pSPICON->SMP = WhichPhase;
  }
  // return the return value
  return ReturnVal;
}
/****************************************************************************
 Function
    SPISetup_SetBitTime

 Description
   Based on a 20MHz PBCLK, calculates and programs the SPIBRG register for the
   specified SPI module to achieve the requested bit time.
****************************************************************************/
bool SPISetup_SetBitTime(SPI_Module_t WhichModule, uint32_t SPI_ClkPeriodIn_ns)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  // the shortest legal period is 100ns (SPIBRG = 0), and anything longer than
  // MAX_SPI_PERIOD won't fit in the 13 bit SPIBRG register
  else if ((SPI_ClkPeriodIn_ns < 100) || (SPI_ClkPeriodIn_ns > MAX_SPI_PERIOD))
  {
    ReturnVal = false;
  }
  else
  {
    // SPIBRG = PBCLK / (2 * F_SCK) - 1, and with a 20MHz PBCLK (50ns) and
    // F_SCK = 1/period this simplifies to period_ns / 100 - 1
    // NOTE: the actual period can only be a multiple of 100ns, so we ROUND UP
    // (adding 99 before the integer divide) so the resulting clock is never
    // faster than requested, e.g. 250ns -> SPIBRG = 2 -> 300ns actual period.
    // Exact multiples of 100ns are unaffected, e.g. 1000ns -> SPIBRG = 9.
    uint32_t SPIBRG_value = ((SPI_ClkPeriodIn_ns + 99) / 100) - 1;
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // set *pSPIBRG to the calculated SPIBRG value
    *pSPIBRG = SPIBRG_value;
  }

  // return the return value
  return ReturnVal;
}
/****************************************************************************
 Function
    SPISetup_MapSSInput

 Description
   Sets the designated pin to be the SS input if the selected SPI Module
   is configured in Follower mode.
   Legal port pins for the SS1 input are:
   SPI_RPA0, SPI_RPB3, SPI_RPB4, SPI_RPB7,SPI_RPB15.
   Legal port pins for the SS2 input are:
   SPI_RPA3, SPI_RPB0, SPI_RPB9, SPI_RPB10,SPI_RPB14.
****************************************************************************/
bool SPISetup_MapSSInput(SPI_Module_t WhichModule, SPI_PinMap_t WhichPin)
{
  // not needed for ME218a Labs
  haltUnimplemented();
  return false;
}

/****************************************************************************
 Function
    SPISetup_MapSSOutput

 Description
   Sets the designated pin to be the SS output if the selected SPI Module
   is configured in Leader mode. Clears TRIS and ANSEL to make pin an output.
   Also configures INT4/INT1 to monitor for rising edges on the SS output pin.
   Legal port pins for the SS1 output are:
   SPI_NO_PIN, SPI_RPA0, SPI_RPB3, SPI_RPB4, SPI_RPB7,SPI_RPB15.
   Legal port pins for the SS2 output are:
   SPI_NO_PIN, SPI_RPA3, SPI_RPB0, SPI_RPB9, SPI_RPB10,SPI_RPB14.
****************************************************************************/
bool SPISetup_MapSSOutput(SPI_Module_t WhichModule, SPI_PinMap_t WhichPin)
{
  bool ReturnVal = true;

  // Make sure that we have a legal module specified
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  { // Legal module so set up the module registers
    selectModuleRegisters(WhichModule);
    if (SPI_NO_PIN == WhichPin)
    {
      if (1 == pSPICON->MSTEN) // configured in Leader mode?
      {
        pSPICON->MSSEN = 0; // no SS pin requested, so disable SS
      }
      else // not in Leader mode
      {
        ReturnVal = false; // then we can't config an SS output
      }
    }
    else if (false == isSS_OutputPinLegal(WhichModule, WhichPin))
    {
      ReturnVal = false; // not a legal SS output pin for this module
    }
    else if (1 == pSPICON->MSTEN) // configured in Leader mode?
    {                             // there is a legal SS pin so map it
      pSPICON->MSSEN = 1;         // enable SS
      // clear the TRIS bit to make it an output
      *clrTRISRegisters[WhichPin] = mapPinMap2BitPosn[WhichPin];
      // clear the ANSEL bit to disable analog on the pin
      *clrANSELRegisters[WhichPin] = mapPinMap2BitPosn[WhichPin];

      if (SPI_SPI1 == WhichModule)
      {
        // writing the binary value associated with MAP_SS1 to the output mapping register for
        *outputMapRegisters[WhichPin] = MAP_SS1; // Map SS to chosen pin
        // set up to use INT4 to capture the rising edge of SS
        INTCONbits.INT4EP = 1;                // set for rising edge sensitivity
        IFS0CLR = _IFS0_INT4IF_MASK;          // clear any pending flag
        INT4R = mapPinMap2INTConst[WhichPin]; // map INT4 to SS as well
      }
      else
      {                                          // must be SPI2 so set up INT1
        *outputMapRegisters[WhichPin] = MAP_SS2; // Map SS to chosen pin
        // set up to use INT1 to capture the rising edge of SS
        INTCONbits.INT1EP = 1;                // set for rising edge sensitivity
        IFS0CLR = _IFS0_INT1IF_MASK;          // clear any pending flag
        INT1R = mapPinMap2INTConst[WhichPin]; // map INT1 to SS as well
      }
    }
    else // not in Leader mode
    {
      ReturnVal = false; // then we can't config an SS output
    }
  }
  return ReturnVal;
}
/****************************************************************************
 Function
    SPISetup_MapSDInput

 Description
   Sets the designated pin to be the SD input.
   Legal port pins for the SDI1 input are:
   SPI_NO_PIN, SPI_RPA1, SPI_RPB1, SPI_RPB5, SPI_RPB8,SPI_RPB11.
   Legal port pins for the SDI2 input are:
   SPI_NO_PIN, SPI_RPA2, SPI_RPA4, SPI_RPB2, SPI_RPB6,SPI_RPB13.
****************************************************************************/
bool SPISetup_MapSDInput(SPI_Module_t WhichModule, SPI_PinMap_t WhichPin)
{
  // not needed for ME218a Labs
  haltUnimplemented();
  return false;
}

/****************************************************************************
 Function
    SPISetup_MapSDOutput

 Description
   Sets the designated pin to be the SD output.
****************************************************************************/
bool SPISetup_MapSDOutput(SPI_Module_t WhichModule, SPI_PinMap_t WhichPin)
{
  bool ReturnVal = true;
  // check the module and check if the SDOPin is legal using the isSDOPinLegal function
  if ((false == isSPI_ModuleLegal(WhichModule)) ||
      (false == isSDOPinLegal(WhichPin)))
  {
    ReturnVal = false;
  }
  else if (SPI_NO_PIN == WhichPin)
  {
    // legal, but there is no pin to map (and SPI_NO_PIN is past the end of outputMapRegisters)
  }
  else
  {
    // clear the TRIS bit to make it an output
    *clrTRISRegisters[WhichPin] = mapPinMap2BitPosn[WhichPin];
    // clear the ANSEL bit to disable analog on the pin
    *clrANSELRegisters[WhichPin] = mapPinMap2BitPosn[WhichPin];
    if (SPI_SPI1 == WhichModule)
    {
      *outputMapRegisters[WhichPin] = MAP_SDO1; // Map SD to chosen pin
    }
    else
    {                                           // must be SPI2
      *outputMapRegisters[WhichPin] = MAP_SDO2; // Map SD to chosen pin
    }
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetup_SetClockIdleState

 Description
   Sets the idle state of the SPI clock.
****************************************************************************/
bool SPISetup_SetClockIdleState(SPI_Module_t WhichModule,
                                SPI_Clock_t WhichState)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  // check that clock level is either SPI_CLK_HI or SPI_CLK_LO
  else if ((WhichState != SPI_CLK_HI) && (WhichState != SPI_CLK_LO))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // make sure the module is disabled before changing its configuration
    SPISetup_DisableSPI(WhichModule);
    // set the CKP bit of the SPICON register to the requested clock level
    pSPICON->CKP = WhichState;
  }
  return ReturnVal;
}
/****************************************************************************
 Function
    SPISetup_SetActiveEdge

 Description
   Sets the active edge of the SPI clock.
****************************************************************************/
bool SPISetup_SetActiveEdge(SPI_Module_t WhichModule,
                            SPI_ActiveEdge_t WhichEdge)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  // check that clock level is either SPI_FIRST_EDGE or SPI_SECOND_EDGE
  else if ((WhichEdge != SPI_FIRST_EDGE) && (WhichEdge != SPI_SECOND_EDGE))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // make sure the module is disabled before changing its configuration
    SPISetup_DisableSPI(WhichModule);
    // set the CKE bit of the SPICON register to the requested active edge
    pSPICON->CKE = WhichEdge;
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetup_SetXferWidth

 Description
   Sets the width of the transfers that the SPI module will perform.
****************************************************************************/
bool SPISetup_SetXferWidth(SPI_Module_t WhichModule,
                           SPI_XferWidth_t DataWidth)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  // check that the data width is SPI_8BIT, SPI_16BIT or SPI_32BIT
  else if ((DataWidth != SPI_8BIT) && (DataWidth != SPI_16BIT) &&
           (DataWidth != SPI_32BIT))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // make sure the module is disabled before changing its configuration
    SPISetup_DisableSPI(WhichModule);
    // set MODE32:MODE16 based on the requested width (00 = 8, 01 = 16, 10 = 32)
    if (SPI_8BIT == DataWidth)
    {
      pSPICON->MODE32 = 0;
      pSPICON->MODE16 = 0;
    }
    else if (SPI_16BIT == DataWidth)
    {
      pSPICON->MODE32 = 0;
      pSPICON->MODE16 = 1;
    }
    else // must be SPI_32BIT
    {
      pSPICON->MODE32 = 1;
      pSPICON->MODE16 = 0;
    }
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetEnhancedBuffer

 Description
   Enables/disables the enhanced buffer on a module based on the second param
****************************************************************************/
bool SPISetEnhancedBuffer(SPI_Module_t WhichModule, bool IsEnhanced)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // make sure the module is disabled before changing its configuration
    SPISetup_DisableSPI(WhichModule);
    // set the ENHBUF bit to the requested value (1 for enable, 0 for disable)
    pSPICON->ENHBUF = IsEnhanced;
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPISetup_DisableSPI

 Description
   Disables the selected SPI Module
****************************************************************************/
bool SPISetup_DisableSPI(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON set to the right register for the selected module
    selectModuleRegisters(WhichModule);
    // disable the module by setting the ON bit to 0
    pSPICON->ON = 0;
  }
  return ReturnVal;
}
/****************************************************************************
 Function
    SPISetup_EnableSPI

 Description
   Enables the selected SPI Module
****************************************************************************/
bool SPISetup_EnableSPI(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON set to the right register for the selected module
    selectModuleRegisters(WhichModule);
    // enable the module by setting the ON bit to 1
    pSPICON->ON = 1;
  }
  return ReturnVal;
}
/****************************************************************************
 Function
    SPIOperate_SPI1_Send8

 Description
   Writes the 8-bit data to the selected SPI Module data register
  Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send8(uint8_t TheData)
{
  // not needed for ME218a Labs
  haltUnimplemented();
}

/****************************************************************************
 Function
    SPIOperate_SPI1_Send16

 Description
   Writes the 16-bit data to the SPI1 Module data register
  Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send16(uint16_t TheData)
{
  SPI1BUF = TheData;
}
/****************************************************************************
 Function
    SPIOperate_SPI1_Send32

 Description
   Writes the 32-bit data to the selected SPI Module data register
  Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send32(uint32_t TheData)
{
  // not needed for ME218a Labs
  haltUnimplemented();
}

/****************************************************************************
 Function
    SPIOperate_SPI1_Send8Wait

 Description
   Writes the 8-bit data to the selected SPI Module data register and waits
   for the SS line to rise. NOTE: this is blocking code and should only be
   used when the bit-time on the SPI is sufficiently fast so as need to wait
   less than 200 micro-seconds to complete.
   Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send8Wait(uint8_t TheData)
{
  // not needed for ME218a Labs
  haltUnimplemented();
}

/****************************************************************************
  Function
    SPIOperate_SPI1_Send16Wait

  Description
    Writes the 16-bit data to the SPI1 Module data register and waits
    for the SS1 line to rise. NOTE: this is blocking code and should only be
    used when the bit-time on the SPI is sufficiently fast so as need to wait
    less than 200 micro-seconds to complete.
    Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send16Wait(uint16_t TheData)
{
  IFS0CLR = _IFS0_INT4IF_MASK; // clear any stale SS1 rising edge flag
  SPI1BUF = TheData;           // write the data
  while (false == SPIOperate_HasSS1_Risen())
  {
  } // wait for the SS1 line to rise
}
/****************************************************************************
 Function
    SPIOperate_SPI1_Send32Wait

 Description
   Writes the 32-bit data to the selected SPI Module data register and waits
   for the SS line to rise. NOTE: this is blocking code and should only be
   used when the bit-time on the SPI is sufficiently fast so as need to wait
   less than 200 micro-seconds to complete.
  Does not check if there is room in the buffer.
  Note: separate functions provided for SPI1 & SPI2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
void SPIOperate_SPI1_Send32Wait(uint32_t TheData)
{
  // not needed for ME218a Labs
  haltUnimplemented();
}
/****************************************************************************
 Function
    SPIOperate_ReadData

 Description
   Reads the data register for the selected SPI Module. Note: If the selected
   module is in 8-bit or 16-bit mode, then you should cast the result of this
   function to a uint8_t or uint16_t before assignment to a result variable.
****************************************************************************/
uint32_t SPIOperate_ReadData(SPI_Module_t WhichModule)
{
  // not needed for ME218a Labs
  haltUnimplemented();
  return 0;
}
/****************************************************************************
 Function
    SPIOperate_HasSS1_Risen
 Description
   Tests if the SS1 line has risen since the last time this
   function was called.
   Note: This is an event checking function, not a state test. If the SS line
   is found to have risen, then the hardware will be reset until the next time
   that data is written to the SPI module. After a call to this function
   returns true, subsequent calls will return false until new data is written
   and another rising edge on the SS line is detected.
  Note: separate functions provided for SS1 & SS2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
bool SPIOperate_HasSS1_Risen(void)
{
  bool ReturnVal = true;
  if (IFS0bits.INT4IF == true)
  {                              // INT4IF is asserted at end of a transmission
    IFS0CLR = _IFS0_INT4IF_MASK; // clear INT4IF with special syntax
  }
  else
  {
    ReturnVal = false;
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    SPIOperate_HasSS2_Risen
 Description
   Tests if the SS2 line has gone low then back high since the last time this
   function was called.
   Note: This is an event checking function, not a state test. If the SS line
   is found to have risen, then the hardware will be reset until the next time
   that data is written to the SPI module. After a call to this function
   returns true, subsequent calls will return false until new data is written
   and another rising edge on the SS line is detected.
  Note: separate functions provided for SS1 & SS2 in order to speed operation
  and allow the SPI to be run at higher bit rates
****************************************************************************/
bool SPIOperate_HasSS2_Risen(void)
{
  // not needed for ME218a
  haltUnimplemented();
  return false;
}

bool TransmitBufferFull(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;
  // check if the module is legal using the isSPI_ModuleLegal function
  if (false == isSPI_ModuleLegal(WhichModule))
  {
    ReturnVal = false;
  }
  else
  {
    // use the selectModuleRegisters function to get pSPICON and pSPICON2 set to the right registers for the selected module
    selectModuleRegisters(WhichModule);
    // check the SPITBF bit of the SPICON register to see if the transmit buffer is full
    if (0 == pSPISTAT->SPITBF)
    {
      ReturnVal = false; // transmit buffer is not full
    }
    else
    {
      ReturnVal = true; // transmit buffer is full
    }
  }
  return ReturnVal;
}

//*********************************
// private functions
//*********************************
/****************************************************************************
 Function
    selectModuleRegisters

 Description
   based in the requested module, initializes the pointers to the various
   SPI module registers.
****************************************************************************/
static void selectModuleRegisters(SPI_Module_t WhichModule)
{
  if (SPI_SPI1 == WhichModule)
  {
    pSPICON = (__SPI1CONbits_t *)&SPI1CON;
    pSPICON2 = (__SPI1CON2bits_t *)&SPI1CON2;
    pSPIBRG = &SPI1BRG;
    pSPIBUF = &SPI1BUF;
    pSPISTAT = (__SPI1STATbits_t *)&SPI1STAT;
  }
  else if (SPI_SPI2 == WhichModule)
  {
    pSPICON = (__SPI1CONbits_t *)&SPI2CON;
    pSPICON2 = (__SPI1CON2bits_t *)&SPI2CON2;
    pSPIBRG = &SPI2BRG;
    pSPIBUF = &SPI2BUF;
    pSPISTAT = (__SPI1STATbits_t *)&SPI2STAT;
  }
}

/****************************************************************************
 Function
    isSPI_ModuleLegal

 Description
   Compares the requested module to the legal modules.

****************************************************************************/
static bool isSPI_ModuleLegal(SPI_Module_t WhichModule)
{
  bool ReturnVal = true;
  if ((SPI_SPI1 != WhichModule) && (SPI_SPI2 != WhichModule))
  {
    ReturnVal = false;
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    isSS_OutputPinLegal

 Description
   Loops through the LegalSSOutPins array comparing the requested pin to each
   of the entries in the array. If a match is found, sets RetrnVal to true and
   breaks out of the loop.
****************************************************************************/
static bool isSS_OutputPinLegal(SPI_Module_t WhichModule, SPI_PinMap_t WhichPin)
{
  bool ReturnVal = false;
  uint8_t index;

  for (index = 0;
       index <= ((sizeof(LegalSSOutPins[0]) / sizeof(LegalSSOutPins[0][0])) - 1);
       index++)
  {
    if (LegalSSOutPins[WhichModule][index] == WhichPin)
    {
      ReturnVal = true;
      break;
    }
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    isSDOPinLegal

 Description
   Loops through the LegalSDOxPins array comparing the requested pin to each
   of the entries in the array. If a match is found, sets RetrnVal to true and
   breaks out of the loop.
****************************************************************************/
static bool isSDOPinLegal(SPI_PinMap_t WhichPin)
{
  bool ReturnVal = false;
  uint8_t index;
  uint8_t pinCount = sizeof(LegalSDOxPins) / sizeof(LegalSDOxPins[0]); // divide the total size of the array by the size of one element to get number of elements
  for (index = 0; index < pinCount; index++)
  {
    if (LegalSDOxPins[index] == WhichPin)
    {
      ReturnVal = true;
      break;
    }
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    getSCKPin

 Description
   Returns the fixed SCK pin for the requested module (SCK1 = RB14,
   SCK2 = RB15). Assumes the module has already been checked for legality.
****************************************************************************/
static SPI_PinMap_t getSCKPin(SPI_Module_t WhichModule)
{
  SPI_PinMap_t ReturnVal = SCK1_PIN;
  if (SPI_SPI2 == WhichModule)
  {
    ReturnVal = SCK2_PIN;
  }
  return ReturnVal;
}

/****************************************************************************
 Function
    haltUnimplemented

 Description
   Called by the stub functions that are not implemented for ME218a. Only
   triggers if one of those functions is actually called: breaks into the
   debugger (if attached) and then halts here so the error can't be missed.
   Check the call stack to see which unimplemented function was called.
****************************************************************************/
static void haltUnimplemented(void)
{
  __builtin_software_breakpoint(); // ERROR: unimplemented SPI HAL function called
  while (1)
  {
    // halt here forever
  }
}