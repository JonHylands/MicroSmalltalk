ProcessorScheduler comment: 'Decides which process runs: of those that do not wait, one with the highest priority. Processor is the only instance.'!

!ProcessorScheduler methodsFor: 'priorities'!
userBackgroundPriority
    "Answer the priority for what can wait until there is nothing else to do."

    ^30.!

userSchedulingPriority
    "Answer the priority that fork uses at the prompt, which itself has 50."

    ^40.!

userInterruptPriority
    "Answer the priority for what has to happen in time, such as timers and serial buses."

    ^60.!

timingPriority
    "Answer the priority for what must come before all others."

    ^80.! !

!ProcessorScheduler methodsFor: 'stopping'!
terminateOthers
    "Terminate every process but the one that sends this, such as the prompt."

    self processes do: [:each |
        each == self activeProcess ifFalse: [each terminate]].! !
