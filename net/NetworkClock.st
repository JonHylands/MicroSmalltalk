"Knows the date and the time of day, which it gets from a server on the internet (NTP):

    clock := NetworkClock new.
    clock synchronize.
    clock asString    -> '2027-01-15 14:05:09'

Synchronize it at least once in ten days. A clock on a board is off by some seconds a day.

Instance variables:
    day        The day when it was synchronized, counted from 1 January 1900, or nil if it was not.
    second     The second of that day.
    start      What Smalltalk milliseconds was at the beginning of that second.
    offset     How many minutes the local time is ahead of UTC."!

Object subclass: #NetworkClock
    instanceVariableNames: 'day second start offset'!

!NetworkClock class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!NetworkClock methodsFor: 'initialization'!
initialize

    offset := 0.
    start := 0.! !

!NetworkClock methodsFor: 'accessing'!
offset: minutes
    "Set how many minutes the local time is ahead of UTC. It does not know about summer time."

    offset := minutes.! !

!NetworkClock methodsFor: 'synchronizing'!
synchronize
    "Get the time from pool.ntp.org. It is a DeviceError if there is no answer."

    self synchronizeWith: 'pool.ntp.org' port: 123.!

synchronizeWith: host port: port
    "Get the time from a server. It is asked up to three times, since packets may get lost."

    | address |
    address := Socket addressOf: host.
    3 timesRepeat: [(self ask: address port: port) ifTrue: [^self]].
    ^DeviceError signal: 'the time server does not answer'.! !

!NetworkClock methodsFor: 'testing'!
isSynchronized

    ^day notNil.! !

!NetworkClock methodsFor: 'asking'!
date
    "Answer an Array with the year, the month and the day of the month."

    ^self dateOf: self now first.!

time
    "Answer an Array with the hour, the minute and the second."

    | seconds |
    seconds := self now last.
    ^{seconds // 3600. seconds // 60 \\ 60. seconds \\ 60}.!

weekday
    "Answer the day of the week, from 1 for Monday to 7 for Sunday."

    ^self now first \\ 7 + 1.!

asString
    "Answer the date and the time, such as '2027-01-15 14:05:09'."

    | now date seconds |
    now := self now.
    date := self dateOf: now first.
    seconds := now last.
    ^(date at: 1) printString , '-' , (self twoDigits: (date at: 2)) , '-' , (self twoDigits: (date at: 3)) , ' '
        , (self twoDigits: seconds // 3600) , ':' , (self twoDigits: seconds // 60 \\ 60) , ':'
        , (self twoDigits: seconds \\ 60).! !

!NetworkClock methodsFor: 'private'!
ask: address port: port
    "Ask a server for the time. Answer whether it did answer within two seconds."

    | socket request packet begin bytes |
    socket := UdpSocket new.
    socket timeout: 2 seconds.
    request := ByteArray new: 48.
    request at: 1 put: 16r1B. "version 3, from a client"
    ^[begin := Smalltalk milliseconds.
    socket send: request to: address port: port.
    packet := [socket receive] on: DeviceError do: [:problem | nil].
    bytes := packet isNil ifTrue: [#[]] ifFalse: [packet bytes].
    (bytes size >= 48 and: [((bytes at: 1) bitAnd: 7) = 4 and: [(bytes at: 2) between: 1 and: 15]])
        ifTrue: [self takeTime: bytes askedAt: begin. true]
        ifFalse: [false]] ensure: [socket close].!

takeTime: bytes askedAt: begin
    "Set the clock from the answer of a server. The seconds since 1900 have 32 bits, too many for a
    SmallInteger, so this divides them by 128 first: a day has 675 times that. They began again at 0
    in 2036. The answer took half of the time that has passed since begin."

    | high low units milliseconds travelled |
    high := (bytes at: 41) * 256 + (bytes at: 42).
    low := (bytes at: 43) * 256 + (bytes at: 44).
    units := high * 512 + (low // 128).
    day := units // 675.
    second := units \\ 675 * 128 + (low \\ 128).
    high < 32768 ifTrue: [
        day := day + 49710.
        second := second + 23296].
    milliseconds := (bytes at: 45) * 1000 // 256.
    travelled := (Smalltalk millisecondsSince: begin) // 2.
    start := Smalltalk milliseconds - milliseconds - travelled bitAnd: 1073741823.!

now
    "Answer an Array with the local day, counted from 1900, and the second of that day."

    | seconds |
    day isNil ifTrue: [^self error: 'this clock has not been synchronized'].
    seconds := second + ((Smalltalk millisecondsSince: start) // 1000) + (offset * 60).
    ^{day + (seconds // 86400). seconds \\ 86400}.!

dateOf: aDay
    "Answer an Array with the year, the month and the day of the month. The count begins in March, so
    that a leap day is the last day of a year. It is right from March 1900 to February 2100."

    | days year month |
    days := aDay - 59.
    year := days * 4 + 3 // 1461.
    days := days - (year * 1461 // 4).
    month := days * 5 + 2 // 153.
    days := days - (month * 153 + 2 // 5) + 1.
    ^month < 10
        ifTrue: [{1900 + year. month + 3. days}]
        ifFalse: [{1901 + year. month - 9. days}].!

twoDigits: anInteger

    ^(anInteger < 10 ifTrue: ['0'] ifFalse: ['']) , anInteger printString.! !
