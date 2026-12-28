Semaphore comment: 'Lets processes wait for each other. wait holds up a process until another sends signal. Each signal lets one wait go on, in the order in which they came; if nobody waits yet, the next wait goes on at once.'!

!Semaphore class methodsFor: 'instance creation'!
forMutualExclusion
    "Answer a semaphore for critical:, with nobody inside."

    ^self new signal; yourself.! !

!Semaphore methodsFor: 'mutual exclusion'!
critical: aBlock
    "Evaluate aBlock while no other process is in a critical: of this semaphore, and answer its
    value. This waits until nobody else is. The release block is made first, so that nothing can go
    wrong between wait and ensure:."

    | release |
    release := [self signal].
    self wait.
    ^aBlock ensure: release.! !
