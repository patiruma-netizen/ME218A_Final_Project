Things to Keep Track of: 
- Eventually want to move the SPI setup to a separate module (it should still happen in the main function, but the SPI setup can be abstracted away here)
- Keep & modify message service and keep LED service (likely can be kept almost same)
- Need to add several event checker functions 
- Add a heat service
- Update all events in events ES.configure
- Need to see how to use the buzzer so it doesn't become blocking code
    - Might need a service just for the buzzer
    - SERVICE NOT NECESSARY
    - Start PWM at 50% & set the frequency using the library to control the pitch 
    - PWM controls volume, frequency controls pitch
- Need to add all the timers involved
    - Game Timeout 20 second timer
    - Ingredient 20 second timers (patty, seasoning, cheese, veggies, bun) -- 5 second
    - Heat-level checking timer 
    - Heat timers --> 
    - PWM on and off timers for each of the 4 servos and the buzzer
- Figure out the priority of the timers 
- Figure out the priority of the event checkers 
- Figure out the priority of the services   
- Configure the PWM in the main.c
- Configure all of the pins in main.c
- Helper functions

**Are the timers used for PWM auto-configured or do they need to be manually configured?**
**Are there enough timers and if not, how do we mitigate that? (reusing timers?)**

- Need to see where the servos fit in the state diagram
    - Overall timer servo just needs to move along with the overall game timer
        - Maximum Game Time is 180 degrees
        - Start Game Time is 0 degrees
    - Dispense Servo
        - Only associated with result state
    - Heat Set Point Servo
        - Create a temperature scale to angle relationship
    - Heat Actual Servo
        - Create a temperature to 
    - Check if the servos are positional or RC


- Need to translate the raw potentiometer positition / voltage to some heat/temperature reading
    - First check if the analog output is reading anything

- Add in the servo actions into the state diagrams
- Confirm that the timers and events are configured correctly in ES_Configure   
    - Take extra caution to see where the event priority might matter 

- Create the event checkers

- Get it to build

- Test the user inputs and outputs separately first

- It's okay if some of the outputs are not set up yet, but more important to have the inputs either taken care of by key stroke or by actually setting up

- Start out by outputting state changes to the UART (but keep the messages short to prevent blocking code)

- Ask claude for other strategies to check specific inputs and outputs

- Initial Testing: 
    - Wired up overall game timer servo 
    - Wired up Veggie & Bun LEDs first
    - Only Patty and Veggie Sensors are currently wired
        - Sensor is output low when obstacle detected
        - Does the SN74ACT244N invert the outputs and does the code logic account for that?
    - 

- Initial Test Observations:
    - Buzzer needs to be a little louder and lower pitched
    - Turning of the heat knob needs to be interpreted as a user input such that it doesn't go into inactivity reset
    - The PWM is causing the servo to vibrate even when there is no movement—don't send a PWM signal UNLESS there is a change so that there is no vibration
        - Also direct me to the place in my code that would be causing this issue

I want to better understand how the servo service currently works so I can understand causes of the jitter: 
- So on initialization, the servo positions are reset, but the run service doesn't actually do anything with ES_INIT, so there should be no additional calls to PWMOperate_SetPulseWidthOnChannel while in the welcome state, correct?

Initial Hardware Check was success, next steps: 
- Including the rest of the flying fish sensors 
- Including the rest of the servos 
- Including the rest of the LEDs

- Tuning servos and checking their behavior 
    - What pulse lengths actually result in what angles?

- Some hardware issues:
1)
Adding all 4 servos caused the whole circuit to tweak:
- Initially only wired overall game timer servo and it worked fine
- Then wired up all the sensors and servos and couldn’t get SNAP to even program when all were connected
- All i did was disconnect 3 servos, reprogram and then replug the servos and it seemed to work, but then tweaked once the 3rd or 4th servo started moving
- Then unplugged 2 servos, leaving only the overall timer and current temp servos and they both seemed to work fine
- Still need to verify the temp set servo
- By tweaking, I mean that the display was spazzing, and the sensor LEDs were blinking, and the UART stopped working properly, BUT I've verified that the code and logic itself works
- My guess is some current draw issue, but not sure

2) The seasoning switch flip is consistently detected when I plug the oscilloscope probe onto the input PIC pin getting the Seasoning Switch Input, but when I take the oscilloscope probe off, it only works sometimes

3) Less pressing, but I need to make my connections a little cleaner and stronger so they can actually fit cleanly with the rest of the mechanical hardware


Final Day Tasks: 
- Wire up the LEDs & run the code as is to check that everything is still intact

- Fix the button issue and stop UART debug mode to actually power on all LEDs

- Change display font and increase the speed of all of the scrolling

- Pot must be 0 when temperature detection is off, and if it is not, should have a buzzer sound and display "Turn off heat!" — timer associated with this can be 5 seconds
    - Temperature Set servo should always be listening to the potentiometer, even when temperature detection is off

- For each step you want Claude to do, do the following:
    - Start with the high level idea of what you want to make happen
    - Ask Claude what are the exact coding changes that would be necessary to implement this idea & tell it to ask you for any specific clarifications rather than making assumptions about anything
    - Ask Claude about any potential side effects of this modification to the code (e.g., reducing the number of chars that can be displayed at a time, changing the state diagram as exists in the code)
    - Evaluate whether any of these potential side effects are actually harmful and decide whether to proceed
    - If you proceed, have Claude tell you  exactly what coding changes it had to make, why, and how that should impact the game play
    - 


Improvements to Game after final check:
- Events that are not being looked for (wrong ingredient or seasoning should be penalized with a strike)
- Increase overall game time to 90 
- Within cooking zone have there be some fluctuation
- Try to look for multiple seasoning inputs


Improvements from User Play:
- Users are not clear about when the game is done
- Display prompt is kind of redundant with shape
- Text needs to scroll even faster
- Users need to know that the seasoning button is a button press & servos need a "don't touch"
- We need to penalize users for inserting wrong item 
    - shouldn't be able to insert the wrong item in the wrong opening
    - shouldn't be allowed to insert at the wrong time
- Heat shrink needs to be made cleaner
- "Keep cooking" is kind of silly, if they finish early, have the heat randomly vary to keep the user interacting
- "Cook Patty" state is a bit too long
- Shouldn't allow users to insert bun without fully lowering heat
- Users are launching tokens too far

- Servo should reset, when start button is pushed, don't start unless the temperature is 

Final Touches: 
- Speeding up the text
- Penalizing wrong ingredient insertion
- Adding display prompts for ingredient insertion timeouts 
- Decreasing duration of cooking time to 7 seconds
- Result message more clearly tells the user that the game is done
- Force user to turn off heat before inserting buns with a new state between veggies and buns
- Don't exit welcome state unless heat is at 0
- Allowed strikes raised to 5