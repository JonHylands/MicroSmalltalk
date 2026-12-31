"What somebody asks an HttpServer.

Instance variables:
    method        A String such as 'GET' or 'POST'.
    path          A String such as '/lamp', without what is behind a question mark.
    query         A String with that, still encoded, or an empty one.
    parameters    A Dictionary with what is in query and in a form that was sent, or nil until somebody asks.
    address       The address of whoever asks, as a String."!

HttpMessage subclass: #HttpRequest
    instanceVariableNames: 'method path query parameters address'!

!HttpRequest class methodsFor: 'instance creation'!
readFrom: aSocket upTo: limit
    "Read a request. Its body can have up to limit bytes."

    ^self new readFrom: aSocket upTo: limit; yourself.! !

!HttpRequest methodsFor: 'accessing'!
method

    ^method.!

path

    ^path.!

query

    ^query.!

address

    ^address.!

at: name
    "Answer the String that the query or the form has for name, or nil: 'dark' for /lamp?level=dark at:
    'level'."

    ^self parameters at: name ifAbsent: [nil].!

parameters
    "Answer a Dictionary with all that the query and the form have."

    parameters isNil ifTrue: [
        parameters := Dictionary new.
        self addParameters: query.
        self isForm ifTrue: [self addParameters: body]].
    ^parameters.! !

!HttpRequest methodsFor: 'testing'!
isForm
    "Answer whether the body is what somebody has filled in on a web page."

    | type start |
    start := 'application/x-www-form-urlencoded'.
    type := self contentType.
    ^type notNil and: [type size >= start size and: [(type copyFrom: 1 to: start size) = start]].! !

!HttpRequest methodsFor: 'private'!
readFrom: aSocket upTo: limit
    "The first line is like: GET /lamp?level=dark HTTP/1.1"

    | line first second target mark |
    address := aSocket otherAddress.
    line := aSocket nextLine.
    first := line indexOf: $ .
    first > 1 ifFalse: [^self failBroken].
    second := first + 1.
    [second <= line size and: [(line at: second) ~= $ ]] whileTrue: [second := second + 1].
    (second < line size and: [(line at: first + 1) = $/]) ifFalse: [^self failBroken].
    method := line copyFrom: 1 to: first - 1.
    target := line copyFrom: first + 1 to: second - 1.
    mark := target indexOf: $?.
    mark = 0 ifTrue: [mark := target size + 1].
    path := HttpMessage decode: (target copyFrom: 1 to: mark - 1).
    query := mark > target size ifTrue: [''] ifFalse: [target copyFrom: mark + 1 to: target size].
    self readHeadersFrom: aSocket.
    (self header: 'expect') isNil ifFalse: [
        aSocket write: 'HTTP/1.1 100 Continue' , HttpMessage lineEnd , HttpMessage lineEnd].
    self readBodyFrom: aSocket upTo: limit.!

addParameters: aString
    "aString is like: level=dark&color=red"

    | start end part equals |
    start := 1.
    [start <= aString size] whileTrue: [
        end := start.
        [end <= aString size and: [(aString at: end) ~= $&]] whileTrue: [end := end + 1].
        part := aString copyFrom: start to: end - 1.
        equals := part indexOf: $=.
        equals = 0 ifTrue: [equals := part size + 1].
        part isEmpty ifFalse: [
            parameters
                at: (HttpMessage decode: (part copyFrom: 1 to: equals - 1))
                put: (equals > part size ifTrue: [''] ifFalse: [
                    HttpMessage decode: (part copyFrom: equals + 1 to: part size)])].
        start := end + 1].! !
