"Restarts the board if the program stops working, even if the firmware itself hangs. The program
starts it, and from then on its main loop has to feed it in time, after the work is done:

    Watchdog timeout: 2 seconds.
    [self updateEverything. Watchdog feed. Smalltalk wait: 10] repeat.

Do not feed it from a process or Timer of its own. That would only show that processes still take
turns, while the main loop may have stopped long ago.

After such a restart the program does not start again by itself, and all pins are inputs. What
happened is in the CrashLog. While the debugger holds up a process, the watchdog is paused."!

Object subclass: #Watchdog
    instanceVariableNames: ''!

!Watchdog class methodsFor: 'controlling'!
timeout: milliseconds
    "Start watching, or change the time. The board restarts if feed is not sent for that long."

    milliseconds < 1 ifTrue: [^self error: 'the time must be at least a millisecond'].
    Smalltalk watchdog: milliseconds.!

feed
    "Tell the watchdog that the program still works."

    Smalltalk feedWatchdog.!

stop
    "Stop watching."

    Smalltalk watchdog: 0.! !
