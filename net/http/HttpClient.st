"Asks web servers, with http or https:

    response := HttpClient get: 'https://example.com/weather?city=Ghent'.
    response isSuccess ifTrue: [response body].
    (HttpClient post: 'http://192.168.1.20/lamp' json: aDictionary) json

HttpMessage encode: is for what goes into a query. The answer has to fit into memory, and by default
into 256 KB. For more control make a client, change it, and send it send.

Instance variables:
    request        An HttpMessage with the headers and the body to send.
    method         A String such as 'GET'.
    isSecure       Whether the url starts with https.
    host           A String.
    port           A number.
    path           A String, with the query.
    timeout        How many milliseconds to wait for each step of the server.
    limit          The most bytes that the answer can have."!

Object subclass: #HttpClient
    instanceVariableNames: 'request method isSecure host port path timeout limit'!

!HttpClient class methodsFor: 'asking'!
get: url
    "Answer the HttpResponse for a url. It is a DeviceError if there is no connection, but not if the server
    has no such page."

    ^(self method: 'GET' url: url) send.!

post: url json: anObject
    "Send anObject as JSON, and answer the HttpResponse."

    | client |
    client := self method: 'POST' url: url.
    client request json: anObject.
    ^client send.!

post: url body: aString type: contentType
    "Send aString, and answer the HttpResponse. contentType says what it is, such as 'text/plain'."

    | client |
    client := self method: 'POST' url: url.
    client request
        header: 'Content-Type' put: contentType;
        body: aString.
    ^client send.! !

!HttpClient class methodsFor: 'instance creation'!
method: aString url: url
    "Answer a client that has not asked anything yet. aString is 'GET', 'PUT', 'DELETE' and so on."

    ^self new initialize: aString url: url; yourself.! !

!HttpClient methodsFor: 'initialization'!
initialize: aString url: url

    method := aString.
    request := HttpMessage new.
    timeout := 15 seconds.
    limit := 262144.
    self url: url.! !

!HttpClient methodsFor: 'accessing'!
request
    "Answer the message that will be sent, to change its headers and its body."

    ^request.!

timeout: milliseconds

    timeout := milliseconds.!

limit: count
    "Set how many bytes the answer can have. More is a DeviceError."

    limit := count.!

url: url
    "Set what to ask. It is an error if this is no address for the web."

    | start end colon |
    isSecure := self does: url startWith: 'https://'.
    (isSecure or: [self does: url startWith: 'http://']) ifFalse: [
        ^self error: 'a url starts with http:// or https://'].
    start := isSecure ifTrue: [9] ifFalse: [8].
    end := start.
    [end <= url size and: [('/?#' includes: (url at: end)) not]] whileTrue: [end := end + 1].
    host := url copyFrom: start to: end - 1.
    path := self withoutFragment: (url copyFrom: end to: url size).
    (path isEmpty or: [path first ~= $/]) ifTrue: [path := '/' , path].
    port := isSecure ifTrue: [443] ifFalse: [80].
    colon := host indexOf: $:.
    colon = 0 ifFalse: [
        port := (host copyFrom: colon + 1 to: host size) asNumber.
        host := host copyFrom: 1 to: colon - 1].
    (host isEmpty or: [(port isKindOf: Integer) not]) ifTrue: [^self error: 'this url has no proper host'].! !

!HttpClient methodsFor: 'asking'!
send
    "Ask the server, and answer its HttpResponse. If the page is somewhere else, ask there, up to five times."

    | response |
    5 timesRepeat: [
        response := self sendOnce.
        response isRedirect ifFalse: [^response].
        self follow: response].
    ^DeviceError signal: 'the page is always somewhere else'.! !

!HttpClient methodsFor: 'private'!
sendOnce

    | socket |
    socket := isSecure
        ifTrue: [Socket connectSecurelyTo: host port: port]
        ifFalse: [Socket connectTo: host port: port].
    ^[socket timeout: timeout.
    request
        header: 'Host' put: self hostAndPort;
        writeTo: socket startingWith: method , ' ' , path , ' HTTP/1.1'.
    HttpResponse readFrom: socket upTo: limit hasBody: method ~= 'HEAD'] ensure: [socket close].!

hostAndPort

    ^port = (isSecure ifTrue: [443] ifFalse: [80])
        ifTrue: [host]
        ifFalse: [host , ':' , port printString].!

follow: response
    "Go where the response says. Only 307 and 308 send the same again; otherwise it becomes a GET. What
    proves who is asking stays with the host that it was meant for."

    | location oldHost oldPort wasSecure |
    location := response header: 'location'.
    oldHost := host.
    oldPort := port.
    wasSecure := isSecure.
    (self does: location startWith: 'http')
        ifTrue: [self url: location]
        ifFalse: [
            (self does: location startWith: '//')
                ifTrue: [self url: (isSecure ifTrue: ['https:'] ifFalse: ['http:']) , location]
                ifFalse: [path := self pathFor: location]].
    (host = oldHost and: [port = oldPort and: [isSecure = wasSecure]]) ifFalse: [
        #('authorization' 'cookie') do: [:name |
            (request header: name) isNil ifFalse: [request headers removeKey: name]]].
    (response status >= 307 or: [method = 'HEAD']) ifFalse: [
        method := 'GET'.
        request body: ''.
        (request header: 'content-type') isNil ifFalse: [request headers removeKey: 'content-type']].!

pathFor: location
    "Answer the path that location means, which can be relative to the one before."

    | end |
    (self does: location startWith: '/') ifTrue: [^self withoutFragment: location].
    end := path indexOf: $?.
    end = 0 ifTrue: [end := path size + 1].
    [end := end - 1.
    (path at: end) = $/] whileFalse.
    ^self withoutFragment: (path copyFrom: 1 to: end) , location.!

withoutFragment: aString
    "Answer aString up to a #. Only browsers need what is there."

    | mark |
    mark := aString indexOf: $#.
    ^mark = 0 ifTrue: [aString] ifFalse: [aString copyFrom: 1 to: mark - 1].!

does: aString startWith: start

    ^aString size >= start size and: [(aString copyFrom: 1 to: start size) = start].! !
