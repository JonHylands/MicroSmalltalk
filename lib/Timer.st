Timer comment: 'Evaluates a block over and over, or once, after some time. Ticks come at fixed times, however long the block takes. Those that are over before it is done are left out.'!

Object subclass: #Timer
    instanceVariableNames: 'block period repeats priority process'!

!Timer class methodsFor: 'instance creation'!
every: milliseconds do: aBlock
    "Timer every: 10 ms do: [...]. The first time is after the first 10 ms. The block
    can take the timer as its argument."
    ^self new setPeriod: milliseconds repeats: true block: aBlock; start!

after: milliseconds do: aBlock
    "Once. restart makes it wait from the beginning again."
    ^self new setPeriod: milliseconds repeats: false block: aBlock; start! !

!Timer methodsFor: 'initialization'!
setPeriod: milliseconds repeats: aBoolean block: aBlock
    self period: milliseconds.
    repeats := aBoolean.
    block := aBlock.
    priority := Processor userInterruptPriority! !

!Timer methodsFor: 'accessing'!
period
    ^period!

period: milliseconds
    "Counts from the next tick on."
    milliseconds rounded < 1 ifTrue: [^self error: 'the time must be 1 ms or more'].
    period := milliseconds rounded!

priority: aNumber
    "It is 60 at first: above the prompt, so a block that never waits holds that up."
    process == nil ifFalse: [process priority: aNumber].
    priority := aNumber!

error
    "What stopped it, or nil."
    ^process == nil ifFalse: [process error]! !

!Timer methodsFor: 'testing'!
isRunning
    "No more after an error in the block."
    ^process ~~ nil and: [process isTerminated not and: [process error == nil]]! !

!Timer methodsFor: 'running'!
start
    "Also starts it again after stop or an error."
    | begin |
    self stop.
    begin := Smalltalk milliseconds.
    process := [self runFrom: begin] newProcess.
    process name: 'timer'; priority: priority; resume!

restart
    self start!

stop
    "In its own block, that still runs to its end. Otherwise the block is terminated if
    it is waiting for something."
    | old |
    old := process.
    process := nil.
    (old == nil or: [old == Processor activeProcess]) ifFalse: [old terminate]! !

!Timer methodsFor: 'private'!
runFrom: begin
    | me due |
    me := Processor activeProcess.
    due := begin.
    [due := Smalltalk waitForTick: period after: due.
     block cull: self.
     repeats and: [process == me]] whileTrue.
    process == me ifTrue: [process := nil]! !
