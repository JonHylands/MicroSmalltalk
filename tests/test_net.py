#!/usr/bin/env python3
"""Test the classes in net/: tests/test_net.py. Sockets are real, and talk to each other and to
servers and clients in Python. WiFi, ESP-NOW and Bluetooth are pretended: see src/radio_linux.c."""
import datetime
import http.server
import json
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

LF, CR = "(String with: 10 asCharacter)", "(String with: 13 asCharacter)"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def answer(self, status, body, **headers):
        self.send_response(status)
        for name, value in headers.items():
            self.send_header(name.replace("_", "-"), value)
        if "Content_Length" not in headers and "Transfer_Encoding" not in headers and "open" not in self.path:
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/chunked":
            self.answer(200, b"4\r\nWiki\r\n5;x=1\r\npedia\r\n0\r\nTrailer: x\r\n\r\n", Transfer_Encoding="chunked")
        elif self.path == "/bad-chunk":
            self.answer(200, b"zz\r\nWiki\r\n", Transfer_Encoding="chunked")
        elif self.path == "/open":
            self.answer(200, b"until the end")
        elif self.path == "/short":
            self.answer(200, b"abc", Content_Length="10")
        elif self.path == "/huge":
            self.answer(200, b"", Content_Length="999999999")
        elif self.path == "/dir/old?a=/b":
            self.answer(302, b"", Location="new#there")
        elif self.path == "/away":
            self.answer(302, b"", Location=f"http://127.0.0.1:{self.server.server_port}/headers")
        elif self.path == "/headers":
            self.answer(200, (self.headers.get("Authorization") or "none").encode())
        elif self.path == "/slow":
            time.sleep(1)
        else:
            self.answer(200, self.path.encode())

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        if self.path == "/moved":
            self.answer(303, b"", Location="/after")
        else:
            self.answer(200, self.headers["Content-Type"].encode() + b"|" + body)

    def do_HEAD(self):
        self.answer(200, b"", Content_Length="1000")


def time_server():
    """Two answers get lost, or are none."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))

    def run():
        s.recvfrom(100)
        _, who = s.recvfrom(100)
        s.sendto(b"nonsense", who)
        while True:
            _, who = s.recvfrom(100)
            s.sendto(bytes([0x1C, 2, 0, 0]) + bytes(36) + struct.pack(">II", TIME[0], 1 << 31), who)

    threading.Thread(target=run, daemon=True).start()
    return s.getsockname()[1]


TIME = [int((datetime.datetime(2027, 1, 15, 14, 5, 9) - datetime.datetime(1900, 1, 1)).total_seconds())]


def tests(web, clock):
    u = f"'http://localhost:{web}"
    problem = lambda what: f"[{what}] on: DeviceError do: [:e | e messageText]"
    here = "Bluetooth"
    return [
        # Sockets
        ("server := ServerSocket port: 0. client := Socket connectTo: 'localhost' port: server port. other := server accept. {client port = other otherPort. other otherAddress}", "(true '127.0.0.1')"),
        (f"client write: 'one', {CR}, {LF}, {LF}, 'two', {CR}. client close. {{other nextLine. other nextLine. other next: 2. other next. other atEnd. other read size}}", "('one' '' #[116 119] 111 false 1)"),
        (f"{{other atEnd. {problem('other next')}. {problem('other nextLine')}}}", "(true 'the other end has closed the connection' 'the other end has closed the connection')"),
        (f"other close; close. {{other isClosed. {problem('other next')}}}", "(true 'this socket is closed')"),
        # More than fits into any buffer, with somebody who reads slowly
        ("client := Socket connectTo: 'localhost' port: server port. other := server accept. big := String new: 100000. big at: 99999 put: $z. p := [100 timesRepeat: [client write: big]. client close] newProcess resume. size := 0. [other atEnd] whileFalse: [last := other read. size := size + last size]. big := nil. {size. last at: last size - 1}", "(10000000 122)"),
        ("other close. client := Socket connectTo: 'localhost' port: server port. client timeout: 30. other := server accept. client readNow", "nil"),
        (problem("client next"), "'the other end did not answer in time'"),
        (f"other write: (String new: 9000). {problem('client nextLine')}", "'this line is too long'"),
        # Closing wakes up whoever waits
        (f"other close. client close. client := Socket connectTo: 'localhost' port: server port. client timeout: nil. said := nil. p := [said := {problem('client next')}] newProcess resume. Smalltalk wait: 10. client close. Smalltalk wait: 10. said", "'this socket is closed'"),
        ("server close. [Socket connectTo: 'localhost' port: 1] on: DeviceError do: [:e | e messageText]", "~refuses the connection"),
        ("[Socket connectTo: 'nowhere.invalid' port: 1] on: DeviceError do: [:e | e messageText]", "~there is no host of this name"),
        ("[Socket connectSecurelyTo: 'localhost' port: %d] on: DeviceError do: [:e | e messageText]" % web, "~no encryption"),
        ("Socket addressOf: 'localhost'", "'127.0.0.1'"),
        ("all := #(). said := nil. 40 timesRepeat: [said isNil ifTrue: [[all := all , {UdpSocket new}] on: DeviceError do: [:e | said := e messageText]]]. all do: [:s | s close]. {all size. said}", "~no more than 16 sockets"),
        ("Smalltalk wait: 20. 100 timesRepeat: [UdpSocket new close. Smalltalk wait: 1]. 0", "0"),
        ("a := UdpSocket port: 0. b := UdpSocket new. b send: 'hey' to: '127.0.0.1' port: a port. p := a receive. {p asString. p address. p port = b port. p bytes. a receiveNow}", "('hey' '127.0.0.1' true #[104 101 121] nil)"),
        ("[b send: 'x' to: 'localhost' port: 5] on: Error do: [:e | e messageText]", "~not an address"),
        ("a close. b close. a := UdpSocket group: '239.1.2.3' port: 0. a isClosed", "false"),
        ("a close. [Smalltalk socket: 99 read: 1] on: Error do: [:e | e messageText]", "~not open"),
        # The web client
        (f"r := HttpClient get: {u}'. {{r status. r isSuccess. r body}}", "(200 true '/')"),
        (f"(HttpClient get: {u}?x=1#y') body", "'/?x=1'"),
        (f"(HttpClient get: {u}/chunked') body", "'Wikipedia'"),
        (f"(HttpClient get: {u}/open') body", "'until the end'"),
        (f"(HttpClient get: {u}/dir/old?a=/b') body", "'/dir/new'"),
        (f"(HttpClient post: {u}/moved' body: 'x' type: 'text/plain') body", "'/after'"),
        (f"(HttpClient post: {u}/' body: 'x=1' type: 'text/plain') body", "'text/plain|x=1'"),
        (f"(HttpClient post: {u}/' json: #(1 nil)) body", "~application/json|[1, null]"),
        (f"r := (HttpClient method: 'HEAD' url: {u}/') send. {{r body. r header: 'Content-LENGTH'}}", "('' '1000')"),
        # A secret stays with the host that it is for: localhost and 127.0.0.1 are two
        (f"c := HttpClient method: 'GET' url: {u}/headers'. c request header: 'Authorization' put: 'me'. c send body", "'me'"),
        (f"c := HttpClient method: 'GET' url: {u}/away'. c request header: 'Authorization' put: 'me'. c send body", "'none'"),
        (problem(f"HttpClient get: {u}/short'"), "'the other end has closed the connection'"),
        (problem(f"HttpClient get: {u}/huge'"), "'the body is too long'"),
        (problem(f"HttpClient get: {u}/bad-chunk'"), "'this is not proper HTTP'"),
        (f"c := HttpClient method: 'GET' url: {u}/slow'. c timeout: 50. {problem('c send')}", "'the other end did not answer in time'"),
        (f"c := HttpClient method: 'GET' url: {u}/'. c request header: 'X' put: 'a', {LF}, 'b: c'. c send", "!a single line"),
        ("HttpClient get: 'ftp://x'", "!starts with http"),
        ("HttpClient get: 'http://:80'", "!no proper host"),
        ("HttpMessage decode: (HttpMessage encode: 'a b&c=%+/~z')", "'a b&c=%+/~z'"),
        ("{HttpMessage encode: 'a b&~'. HttpMessage decode: 'a+b%2'. HttpMessage decode: '%zz%41'}", "('a%20b%26~' 'a b%2' '%zzA')"),
        # The clock
        (f"c := NetworkClock new. [c asString] on: Error do: [:e | e messageText]", "'this clock has not been synchronized'"),
        (f"c synchronizeWith: 'localhost' port: {clock}. {{c asString. c date. c weekday. c isSynchronized}}", "('2027-01-15 14:05:09' (2027 1 15) 5 true)"),
        ("c offset: -900. {c date. c time first}", "((2027 1 14) 23)"),
        ("c offset: 0. #(59 424 425 36583 36584 46386 71000) collect: [:d | c dateOf: d]", str([tuple((datetime.date(1900, 1, 1) + datetime.timedelta(d)).timetuple()[:3]) for d in (59, 424, 425, 36583, 36584, 46386, 71000)]).replace(",", "").replace("[", "(").replace("]", ")")),
        # After the count of seconds has begun again in 2036
        ("t := (ByteArray new: 48) at: 44 put: 100; yourself. c takeTime: t askedAt: Smalltalk milliseconds. c asString", "'2036-02-07 06:29:56'"),
        # WiFi
        ("w := WiFi new. {w state. w address. w isConnected. w macAddress}", "(#off nil false nil)"),
        ("[w leave. EspNow new] on: DeviceError do: [:e | e messageText]", "~the WiFi is off"),
        ("w networks first printString", "~''home'' (-50 dBm, channel 6)"),
        ("[w startToJoin: 'home' password: 'wrong-one'. w waitUntilConnected: 50] on: DeviceError do: [:e | e messageText]", "'no connection: the password is wrong'"),
        ("[w join: 'home' password: 'short'] on: Error do: [:e | e messageText]", "~8 to 63"),
        ("seen := #(). p := w whenChanged: [seen := seen , {w state}]. w join: 'home' password: 'password1'. Smalltalk wait: 5. {w address. w strength. w channel. w gateway. seen}", "('127.0.0.1' -50 6 '127.0.0.1' (#connected))"),
        ("p terminate. w host: 'x' password: nil. {w hostAddress. w clients}. w leave. w state", "#idle"),
        ("w address: '1.2.3.4' mask: '255.0.0.0' gateway: '1.1.1.1' nameServer: '1.1.1.1'. 0", "0"),
        # ESP-NOW
        ("e := EspNow new. e sendToAll: 'hi'. m := e receive. {m asString. m sender = w macAddress. m strength. m isForAll. e receiveNow}", "('hi' true -40 true nil)"),
        ("[e send: 'x' to: #[1 2 3 4 5 6]] on: DeviceError do: [:x | x messageText]", "~has to be added first"),
        ("e addBoard: #[1 2 3 4 5 6]; addBoard: w macAddress. {e send: 'x' to: #[1 2 3 4 5 6]. e send: 'y' to: w macAddress. e receive isForAll}", "(false true false)"),
        ("20 timesRepeat: [e sendToAll: 'x']. 4 timesRepeat: [e receive]. e lostCount", "16"),
        ("[e sendToAll: (String new: 251)] on: Error do: [:x | x messageText]", "~1 to 250"),
        ("e close. w off. w state", "#off"),
        # Bluetooth, with itself
        ("{BluetoothId asString: (BluetoothId from: '6e400001-B5A3-F393-E0A9-E50E24DCCA9E'). BluetoothId asString: (BluetoothId from: 16r180F)}", "('6E400001-B5A3-F393-E0A9-E50E24DCCA9E' '180F')"),
        ("[BluetoothId from: '12'] on: Error do: [:x | x messageText]", "~no Bluetooth id"),
        ("""b := Bluetooth named: 'robot'. s := BluetoothService id: 16r180F. l := s add: 16r2A19 for: #(read write notify). l value: #[90]. log := #(). l whenWritten: [:v | log := log , {v}]. b addService: s.
            u := BluetoothService id: '6E400001-B5A3-F393-E0A9-E50E24DCCA9E'. u add: 1 for: #(read). u add: 2 for: #(indicate). b addService: u; whenConnected: [log := log , #(in)]; whenDisconnected: [log := log , #(out)]; start. b devicesWithin: 10""".replace("\n", " "), "()"),
        ("b advertise. d := (b devicesWithin: 10) first. {d name. d strength. d isConnectable. d offers: 16r180F. d offers: 16r1810. d offers: '6E400001-B5A3-F393-E0A9-E50E24DCCA9E'}", "('robot' -45 true true false true)"),
        ("c := b connectTo: d. r := c characteristic: 16r2A19 in: 16r180F. {c isOurs. b connections size. c characteristics size. r read. r canBe: #write. r canBe: #indicate}", "(true 2 3 #[90] true false)"),
        ("r write: 'abc'. Smalltalk wait: 5. {l value. log}", "(#[97 98 99] (#in #[97 98 99]))"),
        ("log := #(). r whenNotified: [:v | log := log , {v}]. 1 to: 7 do: [:i | l value: (ByteArray with: i)]. Smalltalk wait: 40. r whenNotified: nil. Smalltalk wait: 5. l value: #[8]. {log. l hasSubscribers}", "((#[1] #[2] #[3] #[4] #[5] #[6] #[7]) false)"),
        # A block can use the connection itself, and an error in it only shows
        ("l whenWritten: [:v | log := r read. log foo]. r write: 'q'. Smalltalk wait: 10. log", "~bluetooth: ByteArray doesNotUnderstand: #foo\n#[113]"),
        ("[c characteristic: 16r2A20 in: 16r180F] on: DeviceError do: [:e | e messageText]", "'the device has no such value'"),
        ("log := #(). c close. Smalltalk wait: 10. {c isOpen. b connections size. log. [r read] on: DeviceError do: [:e | e messageText]}", "(false 0 (#out #out) 'this connection has ended')"),
        ("[b connectTo: (BluetoothDevice address: #[1 2 3 4 5 6 0])] on: DeviceError do: [:e | e messageText]", "'the device does not answer'"),
        ("(b deviceWith: [:x | x name = 'robot'] within: 100) name", "'robot'"),
        ("b advertiseData: #[255 255 7]. d := (b devicesWithin: 10) first. {d makerData. d isConnectable}", "(#[255 255 7] false)"),
        ("[b advertiseData: (ByteArray new: 27)] on: Error do: [:e | e messageText]", "~no room for so much"),
        ("5 timesRepeat: [b stop; start]. b stop; stop. [b advertise] on: DeviceError do: [:e | e messageText]", "~has not been started"),
        ("z := BluetoothSerial named: 'uart'. n := '6E40000%-B5A3-F393-E0A9-E50E24DCCA9E'. id := [:k | (n copyFrom: 1 to: 7) , k , (n copyFrom: 9 to: n size)]. c := z bluetooth connectTo: (z bluetooth devicesWithin: 10) first. i := c characteristic: (id value: '2') in: (id value: '1'). o := c characteristic: (id value: '3') in: (id value: '1'). got := #[]. o whenNotified: [:v | got := got , v]. "
         f"i writeWithoutAnswer: 'one', {LF}, 'tw'. {{z nextLine. z isConnected. z available. z next: 1. z read}}", "('one' true 2 #[116] #[119])"),
        ("z write: 'a long text that does not fit into a single packet at all'. Smalltalk wait: 60. (String new: got size) replaceFrom: 1 to: got size with: got startingAt: 1; yourself", "'a long text that does not fit into a single packet at all'"),
        ("z close. 0", "0"),
        # The web server, for Python below
        ("""v := HttpServer port: 0. v on: 'GET' path: '/' do: [:q | '<h1>Hi</h1>']; on: 'GET' path: '/json/*' do: [:q | {q path. q at: 'a b'. q address}]; on: 'POST' path: '/echo' do: [:q | q body]; on: 'GET' path: '/bad' do: [:q | 1/0];
            on: 'POST' path: '/form' do: [:q | q at: 'x']; on: 'GET' path: '/nothing' do: [:q | nil]; on: 'GET' path: '/go' do: [:q | HttpResponse redirectTo: '/']; start. v port""".replace("\n", " "), "?"),
    ]


def check_server(port, check):
    def ask(path, data=None, **headers):
        try:
            with urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{port}{path}", data, headers), timeout=10) as r:
                return r.status, r.headers["Content-Type"], r.read()
        except urllib.error.HTTPError as e:
            return e.code, None, e.read()

    def raw(data, close=True):
        with socket.create_connection(("127.0.0.1", port), 5) as s:
            s.sendall(data)
            if close:
                s.shutdown(socket.SHUT_WR)
            answer = b""
            while more := s.recv(4096):
                answer += more
            return answer

    check(ask("/") == (200, "text/html; charset=utf-8", b"<h1>Hi</h1>"), "a page")
    check(ask("/go")[2] == b"<h1>Hi</h1>", "another place")
    status, kind, body = ask("/json/q?a+b=%C3%A9%26&c")
    check(kind == "application/json" and json.loads(body) == ["/json/q", "é&", "127.0.0.1"], "JSON", body)
    text = bytes(range(256)) * 200
    check(ask("/echo", text)[2] == text, "a large body, with all bytes")
    check(ask("/form", b"y=2&x=a+b")[2] == b"a b", "a form")
    check(ask("/nothing")[0] == 204, "nothing")
    status, _, body = ask("/bad")
    check(status == 500 and b"division by zero" in body, "an error in a block", body)
    check((ask("/none")[0], ask("/echo")[0]) == (404, 405), "wrong pages")
    check(ask("/echo", bytes(70000))[0] == 400, "too large a body")
    check(b"100 Continue" in raw(b"POST /echo HTTP/1.1\r\nExpect: 100-continue\r\nContent-Length: 2\r\n\r\nab"), "a client that asks first")
    for bad in (b"\r\n\r\n", b"GET\r\n\r\n", b"GET / HTTP/1.1\r\n" + b"a: b\r\n" * 101 + b"\r\n", b"GET /" + b"x" * 9000, b"POST /echo HTTP/1.1\r\nContent-Length: -1\r\n\r\n", b"POST /echo HTTP/1.1\r\nContent-Length: 1e9\r\n\r\n", b"\xff\x00\xfe" * 100 + b"\n\n"):
        check(raw(bad).startswith(b"HTTP/1.1 400"), "what is not HTTP: " + repr(bad[:20]))
    found = []
    idle = [socket.create_connection(("127.0.0.1", port), 5) for _ in range(3)]  # who say nothing
    many = [threading.Thread(target=lambda: found.append(ask("/")[0])) for _ in range(40)]
    for t in many:
        t.start()
    for t in many:
        t.join()
    check(found == [200] * 40, "many at once", found)
    for s in idle:
        s.close()


def main():
    servers = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=servers.serve_forever, daemon=True).start()
    all_tests = tests(servers.server_port, time_server())
    counts = [0, 0]

    def check(good, what, got=""):
        counts[0] += 1
        if not good:
            counts[1] += 1
            print(f"FAIL {what}: {got}")

    vm = subprocess.Popen(["build/mst", "build/net_test.img"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    alarm = threading.Timer(60, vm.kill)
    alarm.daemon = True
    alarm.start()
    port = None
    for line, want in all_tests:
        vm.stdin.write(line + "\nTranscript show: '----'; cr\n")
        vm.stdin.flush()
        answer = ""
        while not answer.endswith("----\na TranscriptStream\n"):
            more = vm.stdout.readline()
            if not more:
                check(False, "it ended at " + line, answer)
                sys.exit(1)
            answer += more
        answer = answer[:-len("----\na TranscriptStream\n")].strip("\n")
        if want == "?":
            port = int(answer)
        elif want[0] == "~":
            check(want[1:] in answer and not answer.startswith("Error"), line, answer)
        elif want[0] == "!":
            check(answer.startswith("Error") and want[1:] in answer, line, answer)
        else:
            check(answer == want, line, answer)
    check_server(port, check)
    vm.stdin.write("v stop. v isRunning\n")
    vm.stdin.close()
    check(vm.stdout.read().strip().endswith("false"), "it stops")
    check(vm.wait(10) in (0, 1), "it ends well", vm.returncode)  # 1: there were errors, as there should be
    print(f"net: {counts[0]} checks, {counts[1]} failures")
    sys.exit(counts[1] > 0)


if __name__ == "__main__":
    main()
