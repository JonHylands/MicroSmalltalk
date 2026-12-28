"Evaluates a block over and over, or once, after some time. Ticks come at fixed times, however long
the block takes. Those that are over before it is done are left out.

Instance variables:
    block       What to evaluate. It can take the timer as its argument.
    period      The time between ticks, in milliseconds.
    repeats     Whether there is more than one tick.
    priority    The priority of the process.
    process     The Process that waits for the ticks and evaluates the block, or nil if the timer
                was stopped or is done."!

Object subclass: #Timer
    instanceVariableNames: 'block period repeats priority process'!

!Timer class methodsFor: 'instance creation'!
every: milliseconds do: aBlock
    "Start a timer that evaluates aBlock again and again, and answer it. The first time is after
    that many milliseconds, not at once. aBlock can take the timer as its argument, for example to
    stop it."

    ^self new
        initialize: milliseconds repeats: true block: aBlock;
        start;
        yourself.!

after: milliseconds do: aBlock
    "Start a timer that evaluates aBlock once, after that many milliseconds, and answer it. restart
    makes it wait from the beginning again."

    ^self new
        initialize: milliseconds repeats: false block: aBlock;
        start;
        yourself.! !

!Timer methodsFor: 'initialization'!
initialize: milliseconds repeats: aBoolean block: aBlock

    self period: milliseconds.
    repeats := aBoolean.
    block := aBlock.
    priority := Processor userInterruptPriority.! !

!Timer methodsFor: 'accessing'!
period
    "Answer the time between ticks, in milliseconds."

    ^period.!

period: milliseconds
    "Set the time between ticks. It counts from the next tick on."

    milliseconds rounded < 1 ifTrue: [^self error: 'the time must be 1 ms or more'].
    period := milliseconds rounded.!

priority: aNumber
    "Set the priority of the process that evaluates the block. It is 60 at first: above the prompt,
    so a block that never waits holds that up."

    process == nil ifFalse: [process priority: aNumber].
    priority := aNumber.!

error
    "Answer the error in the block that stopped this timer, or nil if there was none."

    ^process == nil ifFalse: [process error].! !

!Timer methodsFor: 'testing'!
isRunning
    "Answer whether there will be more ticks. There are none after an error in the block."

    ^process ~~ nil and: [process isTerminated not and: [process error == nil]].! !

!Timer methodsFor: 'running'!
start
    "Begin to count the time from now. This also starts the timer again after stop or an error."

    | begin |
    self stop.
    begin := Smalltalk milliseconds.
    process := [self runFrom: begin] newProcess.
    process
        name: 'timer';
        priority: priority;
        resume.!

restart
    "Count the time from the beginning again."

    self start.!

stop
    "End the ticks. If the block does this itself, it still runs to its end. Otherwise it is
    terminated if it is waiting for something."

    | old |
    old := process.
    process := nil.
    (old == nil or: [old == Processor activeProcess]) ifFalse: [old terminate].! !

!Timer methodsFor: 'private'!
runFrom: begin
    "Wait for each tick and evaluate the block. This is what the process of the timer does. It ends
    when stop or start has put something else into process."

    | me due |
    me := Processor activeProcess.
    due := begin.
    [due := Smalltalk waitForTick: period after: due.
    block cull: self.
    repeats and: [process == me]] whileTrue.
    process == me ifTrue: [process := nil].! !
