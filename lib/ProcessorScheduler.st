ProcessorScheduler comment: 'Processor is the only instance.'!

!ProcessorScheduler methodsFor: 'priorities'!
userBackgroundPriority
    ^30!

userSchedulingPriority
    "What fork uses at the prompt, which itself has 50."
    ^40!

userInterruptPriority
    ^60!

timingPriority
    ^80! !

!ProcessorScheduler methodsFor: 'stopping'!
terminateOthers
    "Stop everything but the process that asks, such as the prompt."
    self processes do: [:each | each == self activeProcess ifFalse: [each terminate]]! !
