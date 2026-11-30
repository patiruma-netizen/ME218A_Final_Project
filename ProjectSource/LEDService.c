/****************************************************************************
 Module
   LEDService.c

 Revision
   1.1.0

 Description
   LED Service for the Krabby Patty game. Drives the 4-module MAX7219 dot-matrix
   display as a scrolling character display, using a 2-state machine
   (Idle / Updating) tracked by the UpdatingDisplay flag. Drawn in
   Documentation/state_diagrams_v2.html, LED tab (L00-L07):

   Idle:
     ES_CHAR_ARRIVED -> scroll the buffer FONT_CHAR_WIDTH (6) columns left
                        (skipped for the first character), add the new
                        character at the right-most position, send row 0,
                        post ES_DISPLAY_CHAR to self, go to Updating
     ES_COLUMN_ARRIVED -> (smooth scrolling) scroll 1 column left, add one
                        column of a character at the right edge, then the
                        same as ES_CHAR_ARRIVED
     ES_CLEAR_DISPLAY -> blank the buffer, treat the next character as the
                        first one again, send row 0, post ES_DISPLAY_CHAR
                        to self, go to Updating
   Updating:
     ES_DISPLAY_CHAR -> send the next row; if rows remain, post
                        ES_DISPLAY_CHAR to self again, otherwise post
                        ES_DISPLAY_DONE to self
     ES_DISPLAY_DONE -> go to Idle and recall any deferred events
     ES_CHAR_ARRIVED,
     ES_COLUMN_ARRIVED,
     ES_CLEAR_DISPLAY -> defer the event until the update is done. Recall
                        re-posts them with ES_PostToServiceLIFO, so if two
                        or more are waiting they run newest first.

 Notes
   The display is updated one row per event (non-blocking) so that the
   framework can run other services between rows.

 History
 When           Who       What/Why
 -------------- ---       --------
 10/31/26       patiruma  converted from TestHarnessService0 template to the
                          Lab 3 Part 4.2 LED Service; renamed to LEDService
****************************************************************************/
/*----------------------------- Include Files -----------------------------*/
// This module
#include "../ProjectHeaders/LEDService.h"

// Hardware
#include <xc.h>

// Event & Services Framework
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "ES_DeferRecall.h"
#include "terminal.h"
#include "dbprintf.h"

// Display HAL
#include "DM_Display.h"
#include "FontStuff.h"

/*----------------------------- Module Defines ----------------------------*/

/*---------------------------- Module Functions ---------------------------*/

/*---------------------------- Module Variables ---------------------------*/
// with the introduction of Gen2, we need a module level Priority variable
static uint8_t MyPriority;
// add a deferral queue for up to 3 pending deferrals +1 to allow for overhead
static ES_Event_t DeferralQueue[3 + 1];

static bool FirstLetter = true; // flag to indicate if the first letter has been typed
static bool UpdatingDisplay = false; // flag to indicate if the display is currently being updated

/*------------------------------ Module Code ------------------------------*/
/****************************************************************************
 Function
     InitLEDService

 Parameters
     uint8_t : the priorty of this service

 Returns
     bool, false if error in initialization, true otherwise

 Description
     Saves away the priority, prints a start-up banner, initializes the
     deferral queue, and posts ES_INIT to this service
 Notes
     The display hardware itself is initialized in main() before the
     framework starts running

 Author
     patiruma, 10/31/26 (based on template by J. Edward Carryer)
****************************************************************************/
bool InitLEDService(uint8_t Priority)
{
  ES_Event_t ThisEvent;

  MyPriority = Priority;

  // When doing testing, it is useful to announce just which program
  // is running.
  clrScrn();
  // One boot banner: shows the terminal is connected and which build runs
  DB_printf("Krabby Patty game, built %s %s\r\n", __DATE__, __TIME__);
  ES_InitDeferralQueueWith(DeferralQueue, ARRAY_SIZE(DeferralQueue)); // Initialize deferral queue
  // post the initial transition event
  ThisEvent.EventType = ES_INIT;
  if (PostLEDService(ThisEvent) == true)
  {
    return true;
  }
  else
  {
    return false;
  }
}

/****************************************************************************
 Function
     PostLEDService

 Parameters
     ES_Event ThisEvent ,the event to post to the queue

 Returns
     bool false if the Enqueue operation failed, true otherwise

 Description
     Posts an event to this state machine's queue
 Notes

 Author
     J. Edward Carryer, 10/23/11, 19:25
****************************************************************************/
bool PostLEDService(ES_Event_t ThisEvent)
{
  return ES_PostToService(MyPriority, ThisEvent);
}

/****************************************************************************
 Function
    RunLEDService

 Parameters
   ES_Event : the event to process

 Returns
   ES_Event, ES_NO_EVENT if no error ES_ERROR otherwise

 Description
   Implements the Idle / Updating state machine described in the module
   header. ES_CHAR_ARRIVED's EventParam is the character to add.
 Notes
   Never loops on DM_TakeDisplayUpdateStep(); each call sends one row and
   the service posts to itself to send the next one.

 Author
   patiruma, 10/31/26 (based on template by J. Edward Carryer)
****************************************************************************/
ES_Event_t RunLEDService(ES_Event_t ThisEvent)
{
  ES_Event_t ReturnEvent;
  ReturnEvent.EventType = ES_NO_EVENT; // assume no errors

  switch (ThisEvent.EventType)
  {
    case ES_INIT:
    {
    }
    break;
    case ES_CHAR_ARRIVED:
    {
      if (!UpdatingDisplay) { // only update the display if it's not currently being updated
        if (FirstLetter){ // don't scroll if it IS the first letter
          FirstLetter = false; // every later letter is not the first, so it will scroll
          // this will only run on the first call
        } else {
          DM_ScrollDisplayBuffer(FONT_CHAR_WIDTH); // scroll the display buffer 1 character to the left
        }
        DM_AddChar2DisplayBuffer((unsigned char)ThisEvent.EventParam);
        if (!DM_TakeDisplayUpdateStep())
        {
          UpdatingDisplay = true; // set the flag to indicate that the display is currently being updated
          ES_Event_t NewEvent;
          NewEvent.EventType = ES_DISPLAY_CHAR;
          NewEvent.EventParam = ThisEvent.EventParam; 
          PostLEDService(NewEvent);
        }
      } else {
        // if the display is currently being updated, we can defer the event
        if (!ES_DeferEvent(DeferralQueue, ThisEvent)){
          // add debug statements if needed
        }
      }
    }
    break;
    // Smooth scrolling (MessageService SMOOTH_SCROLL 1): shift the whole
    // buffer 1 column left, add one column of a character at the right
    // edge, then redraw exactly like ES_CHAR_ARRIVED. EventParam: low byte
    // = character, high byte = its column (0 = left, FONT_CHAR_WIDTH-1 =
    // gap). No first-letter special case: shifting a blank buffer is
    // harmless, and the text slides in from the right edge.
    case ES_COLUMN_ARRIVED:
    {
      if (!UpdatingDisplay)
      {
        DM_ScrollDisplayBuffer(1);
        DM_AddColumn2DisplayBuffer((unsigned char)(ThisEvent.EventParam & 0xFF),
                                   (uint8_t)(ThisEvent.EventParam >> 8));
        if (!DM_TakeDisplayUpdateStep())
        {
          UpdatingDisplay = true;
          ES_Event_t NewEvent;
          NewEvent.EventType = ES_DISPLAY_CHAR;
          NewEvent.EventParam = 0;
          PostLEDService(NewEvent);
        }
      }
      else
      {
        // previous redraw still going: hold this column until it finishes
        if (!ES_DeferEvent(DeferralQueue, ThisEvent))
        {
          DB_printf("\rES_COLUMN_ARRIVED could not be deferred (deferral queue full)\r\n");
        }
      }
    }
    break;
    case ES_CLEAR_DISPLAY:
    {
      if (!UpdatingDisplay)
      {
        DM_ClearDisplayBuffer();
        FirstLetter = true; // next character goes in without scrolling
        // push the blank buffer out to the display, one row per event
        if (!DM_TakeDisplayUpdateStep())
        {
          UpdatingDisplay = true;
          ES_Event_t NewEvent;
          NewEvent.EventType = ES_DISPLAY_CHAR;
          NewEvent.EventParam = 0;
          PostLEDService(NewEvent);
        }
      }
      else
      {
        // finish the update in progress first, then clear
        if (!ES_DeferEvent(DeferralQueue, ThisEvent))
        {
          DB_printf("\rES_CLEAR_DISPLAY could not be deferred (deferral queue full)\r\n");
        }
      }
    }
    break;
    case ES_DISPLAY_CHAR:
    {
      if (!DM_TakeDisplayUpdateStep())
      {
        UpdatingDisplay = true; // set the flag to indicate that the display is currently being updated
        ES_Event_t NewEvent;
        NewEvent.EventType = ES_DISPLAY_CHAR;
        NewEvent.EventParam = ThisEvent.EventParam;
        PostLEDService(NewEvent);
      } else {
        ES_Event_t NewEvent;
        NewEvent.EventType = ES_DISPLAY_DONE;
        NewEvent.EventParam = ThisEvent.EventParam;
        PostLEDService(NewEvent);
      }
    }
    break;
    case ES_DISPLAY_DONE:
    {
      UpdatingDisplay = false; // clear the flag to indicate that the display is no longer being updated
      if (!ES_RecallEvents(MyPriority, DeferralQueue)){
        // add debug statements if needed
      }
    }
    break;
    default:
    {}
     break;
  }

  return ReturnEvent;
}