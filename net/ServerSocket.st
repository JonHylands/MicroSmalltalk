"Waits for others to connect to a port of this board:

    server := ServerSocket port: 5000.
    [true] whileTrue: [
        client := server accept.
        [client write: 'hello'] ensure: [client close]]"!

NetworkSocket subclass: #ServerSocket
    instanceVariableNames: ''!

!ServerSocket class methodsFor: 'instance creation'!
port: port
    "Begin to listen on a port, or on any that is free if it is 0."

    ^self new initialize: {0. nil. port}; yourself.! !

!ServerSocket methodsFor: 'connecting'!
accept
    "Answer a Socket for the next one who connects, and wait for that."

    | start socket |
    start := Smalltalk milliseconds.
    [(socket := Socket acceptedBy: self number) isNil] whileTrue: [self wait: readable since: start].
    ^socket.! !
