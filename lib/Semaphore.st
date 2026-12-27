Semaphore comment: 'Each signal lets one wait go on, in the order in which they came.'!

!Semaphore class methodsFor: 'instance creation'!
forMutualExclusion
    "For critical:, with nobody inside."
    ^self new signal; yourself! !

!Semaphore methodsFor: 'mutual exclusion'!
critical: aBlock
    "Only one process at a time gets in. There is no ensure: yet, so a block that
    is left by ^ or by an error keeps the others out."
    | result |
    self wait.
    result := aBlock value.
    self signal.
    ^result! !
