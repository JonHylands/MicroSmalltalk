Semaphore comment: 'Each signal lets one wait go on, in the order in which they came.'!

!Semaphore class methodsFor: 'instance creation'!
forMutualExclusion
    "For critical:, with nobody inside."
    ^self new signal; yourself! !

!Semaphore methodsFor: 'mutual exclusion'!
critical: aBlock
    "Only one process at a time gets in. The release block is made first, so that
    nothing can go wrong between wait and ensure:."
    | release |
    release := [self signal].
    self wait.
    ^aBlock ensure: release! !
