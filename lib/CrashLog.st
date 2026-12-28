"What made the board restart by itself: crashes of the firmware, and the Watchdog. It is in the flash
of the board, so it is still there after the power was off. An error in a program is not a crash, and
is not in here. Putting another program or board table on the board empties it."!

Object subclass: #CrashLog
    instanceVariableNames: ''!

!CrashLog class methodsFor: 'accessing'!
size
    "Answer how many crashes there were."

    | count |
    count := 0.
    [(Smalltalk crashAt: count + 1) notNil] whileTrue: [count := count + 1].
    ^count.!

last
    "Answer a String about the latest crash, or nil if there was none."

    ^Smalltalk crashAt: self size.! !

!CrashLog class methodsFor: 'showing'!
show
    "Show all crashes in the Transcript, the oldest first."

    1 to: self size do: [:number |
        Transcript show: number printString , ': ' , (Smalltalk crashAt: number); cr].! !
