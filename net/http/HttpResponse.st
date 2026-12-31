"What a server answers.

Instance variables:
    status    A number, such as 200 if all is well, and 404 if there is no such page."!

HttpMessage subclass: #HttpResponse
    instanceVariableNames: 'status'!

!HttpResponse class methodsFor: 'instance creation'!
status: aNumber body: aString
    "Answer a response with a text."

    ^self new
        status: aNumber;
        header: 'Content-Type' put: 'text/plain; charset=utf-8';
        body: aString;
        yourself.!

html: aString
    "Answer a response with a web page."

    ^self new
        header: 'Content-Type' put: 'text/html; charset=utf-8';
        body: aString;
        yourself.!

json: anObject
    "Answer a response that describes anObject as JSON."

    ^self new json: anObject; yourself.!

redirectTo: url
    "Answer a response that sends the browser to another page."

    ^self new
        status: 303;
        header: 'Location' put: url;
        yourself.!

for: anObject
    "Answer anObject if it is a response. A String that starts with < is a web page, another String is a text,
    and nil is nothing. Everything else is described as JSON."

    (anObject isKindOf: HttpResponse) ifTrue: [^anObject].
    anObject isNil ifTrue: [^self new status: 204; yourself].
    (anObject isKindOf: String) ifFalse: [^self json: anObject].
    ^(anObject notEmpty and: [anObject first = $<])
        ifTrue: [self html: anObject]
        ifFalse: [self status: 200 body: anObject].!

readFrom: aSocket upTo: limit hasBody: aBoolean
    "Read what a server answers. The body can have up to limit bytes."

    ^self new readFrom: aSocket upTo: limit hasBody: aBoolean; yourself.! !

!HttpResponse methodsFor: 'initialization'!
initialize

    super initialize.
    status := 200.! !

!HttpResponse methodsFor: 'accessing'!
status

    ^status.!

status: aNumber

    status := aNumber.! !

!HttpResponse methodsFor: 'testing'!
isSuccess
    "Answer whether the server has done what it was asked."

    ^status between: 200 and: 299.!

isRedirect
    "Answer whether the page is somewhere else."

    ^(#(301 302 303 307 308) includes: status) and: [(self header: 'location') notNil].! !

!HttpResponse methodsFor: 'writing'!
writeTo: aSocket

    self writeTo: aSocket startingWith: 'HTTP/1.1 ' , status printString , ' ' , self reason.! !

!HttpResponse methodsFor: 'private'!
readFrom: aSocket upTo: limit hasBody: aBoolean

    [self readStatusFrom: aSocket nextLine.
    self readHeadersFrom: aSocket.
    status between: 100 and: 199] whileTrue: [headers := Dictionary new].
    (aBoolean and: [status ~= 204 and: [status ~= 304]]) ifTrue: [self readBodyFrom: aSocket upTo: limit].!

readStatusFrom: line
    "The line is like: HTTP/1.1 200 OK"

    | space |
    space := line indexOf: $ .
    (space > 5 and: [line size >= (space + 3) and: [(line copyFrom: 1 to: 5) = 'HTTP/']]) ifFalse: [^self failBroken].
    status := (line copyFrom: space + 1 to: space + 3) asNumber.
    (status isKindOf: Integer) ifFalse: [^self failBroken].!

readUnmeasuredFrom: aSocket upTo: limit
    "The body goes on until the server closes the connection."

    | bytes |
    body := ''.
    [(bytes := aSocket read) isEmpty] whileFalse: [
        body size + bytes size > limit ifTrue: [^self failTooLong].
        body := body , (self stringFrom: bytes)].!

reason
    "Answer a few words for people. Programs look only at the number."

    status = 200 ifTrue: [^'OK'].
    status = 204 ifTrue: [^'No Content'].
    status = 303 ifTrue: [^'See Other'].
    status = 400 ifTrue: [^'Bad Request'].
    status = 404 ifTrue: [^'Not Found'].
    status = 405 ifTrue: [^'Method Not Allowed'].
    status = 500 ifTrue: [^'Internal Server Error'].
    ^'See Number'.! !
