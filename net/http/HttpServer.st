"A small web server:

    server := HttpServer port: 80.
    server on: 'GET' path: '/' do: [:request | '<h1>Hello</h1>'].
    server on: 'GET' path: '/battery' do: [:request | battery volts].
    server on: 'POST' path: '/lamp' do: [:request | lamp level: (request at: 'level') asNumber. nil].
    server start.

A path can end with *, for all that begin like this. What a block answers is sent: see HttpResponse for:.
An error in it is sent as a 500 with its text, and shown in the Transcript. Each connection has a process of its own.
Anybody in the network can ask, and nothing is encrypted.

Instance variables:
    port          The port to listen on.
    routes        An Array with {method. path. block} for each on:path:do:.
    listener      The ServerSocket, or nil if the server does not run.
    process       The Process that waits for connections.
    room          A Semaphore with a signal for each connection that is still possible.
    limit         The most bytes that a request can have in its body."!

Object subclass: #HttpServer
    instanceVariableNames: 'port routes listener process room limit'!

!HttpServer class methodsFor: 'instance creation'!
port: aNumber
    "Answer a server that does not run yet."

    ^self new initialize: aNumber; yourself.! !

!HttpServer methodsFor: 'initialization'!
initialize: aNumber

    port := aNumber.
    routes := #().
    limit := 65536.! !

!HttpServer methodsFor: 'accessing'!
port
    "Answer the port. If it was made with 0, that is only known once it runs."

    ^listener isNil ifTrue: [port] ifFalse: [listener port].!

limit: count
    "Set how many bytes the body of a request can have."

    limit := count.!

on: method path: path do: aBlock
    "Evaluate aBlock with the HttpRequest when somebody asks for path. The first that fits is taken."

    routes := routes , {{method. path. aBlock}}.! !

!HttpServer methodsFor: 'testing'!
isRunning

    ^listener notNil.! !

!HttpServer methodsFor: 'running'!
start
    "Begin to answer requests."

    self stop.
    listener := ServerSocket port: port.
    room := Semaphore new.
    self mostConnections timesRepeat: [room signal].
    process := [self run] newProcess.
    process
        name: 'web server';
        resume.!

stop
    "End that. Requests that have begun are still answered."

    listener isNil ifTrue: [^self].
    process terminate.
    listener close.
    listener := nil.! !

!HttpServer methodsFor: 'private'!
readRestOf: client
    "Read what else comes from somebody whose request was refused, for up to two seconds. If a connection is
    closed before all is read, the other end may never see the answer."

    | start |
    client timeout: 1 seconds.
    start := Smalltalk milliseconds.
    [client atEnd or: [(Smalltalk millisecondsSince: start) > 2000]] whileFalse: [client read].!

mostConnections
    "Answer how many can be served at the same time. The others wait."

    ^6.!

run

    | client |
    [true] whileTrue: [
        room wait.
        client := [listener accept] on: DeviceError do: [:problem | Smalltalk wait: 100. nil].
        client isNil ifTrue: [room signal] ifFalse: [self serve: client]].!

serve: client
    "Answer one request, in a process of its own. A connection that breaks is nothing to worry about."

    | freeRoom |
    freeRoom := room.
    [[client timeout: 10 seconds.
    [ | response |
    response := self responseTo: client.
    response writeTo: client.
    response status = 400 ifTrue: [self readRestOf: client]] on: DeviceError do: [:problem | nil]]
        ensure: [
            client close.
            freeRoom signal]] newProcess
        name: 'web request';
        resume.!

responseTo: client
    "Read a request, and answer the HttpResponse to it."

    | request |
    request := [HttpRequest readFrom: client upTo: limit]
        on: DeviceError
        do: [:problem | ^HttpResponse status: 400 body: problem messageText].
    ^[self responseFor: request] on: Error do: [:problem |
        Transcript show: request path , ': ' , problem description; cr.
        HttpResponse status: 500 body: problem description].!

responseFor: request

    | isKnown |
    isKnown := false.
    routes do: [:each |
        (self does: request path match: (each at: 2)) ifTrue: [
            (each at: 1) = request method ifTrue: [^HttpResponse for: ((each at: 3) cull: request)].
            isKnown := true]].
    ^isKnown
        ifTrue: [HttpResponse status: 405 body: 'this page does not do ' , request method]
        ifFalse: [HttpResponse status: 404 body: 'there is no such page'].!

does: path match: pattern

    | size |
    (pattern notEmpty and: [pattern last = $*]) ifFalse: [^path = pattern].
    size := pattern size - 1.
    ^path size >= size and: [(path copyFrom: 1 to: size) = (pattern copyFrom: 1 to: size)].! !
