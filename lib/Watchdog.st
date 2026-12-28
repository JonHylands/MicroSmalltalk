"Restarts the board if the program stops working, even if the firmware itself hangs. The program
starts it, and from then on has to feed it in time, from the place that shows that all is well:

    Watchdog timeout: 2 seconds.
    Timer every: 100 ms do: [self updateEverything. Watchdog feed].

After such a restart the program does not start again by itself, and all pins are inputs. What
happened is in the CrashLog. While the debugger holds up the process that feeds it, nobody does, so
stop it first."!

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
