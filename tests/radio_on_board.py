#!/usr/bin/env python3
"""Test the network of an ESP32-S3 board without anything else: tests/radio_on_board.py PORT.
The board needs the classes in net/: build/net_test.img, which make test makes, as its application."""
import sys

from run_on_board import Board

tests = [
    ("w := WiFi new. n := w networks. n allSatisfy: [:x | (x strength between: -120 and: 0) and: [x channel between: 1 and: 14]]", "true"),
    ("w host: 'mst-test' password: 'smalltalk9' channel: 3. {w hostAddress. w clients. w state. w macAddress size}", "('192.168.4.1' 0 #idle 6)"),
    ("[w join: 'there is no such network' password: nil] on: DeviceError do: [:e | e messageText]", "'no connection: there is no network of this name'"),
    ("w leave. w state", "#idle"),
    # The board talks to itself
    ("v := HttpServer port: 80. v on: 'GET' path: '/' do: [:r | 'Hi']; on: 'POST' path: '/echo' do: [:r | r body]; start. (HttpClient get: 'http://192.168.4.1/') body", "'Hi'"),
    ("x := String new: 40000. x at: 39999 put: $z. (HttpClient post: 'http://192.168.4.1/echo' body: x type: 'text/plain') body = x", "true"),
    ("30 timesRepeat: [HttpClient get: 'http://127.0.0.1/']. v stop. v isRunning", "false"),
    ("[HttpClient get: 'http://192.168.4.1/'] on: DeviceError do: [:e | e messageText]", "~refuses the connection"),
    ("[Socket addressOf: 'nowhere.invalid'] on: DeviceError do: [:e | e messageText]", "~no host of this name"),
    ("a := UdpSocket port: 5000. b := UdpSocket new. b send: 'hey' to: '192.168.4.1' port: 5000. a timeout: 1000. p := a receive. a close. b close. {p asString. p address}", "('hey' '192.168.4.1')"),
    # Without another board only what is sent can be tried
    ("e := EspNow new. e sendToAll: 'hi'. e addBoard: #[2 0 0 0 0 7]. e send: 'hi' to: #[2 0 0 0 0 7]", "false"),
    ("50 timesRepeat: [e sendToAll: (ByteArray new: 250)]. e lostCount", "0"),
    # Bluetooth next to it
    ("b := Bluetooth named: 'mst-test'. s := BluetoothService id: 16r180F. l := s add: 16r2A19 for: #(read notify). b addService: s; start; advertise. {b address size. (b devicesWithin: 1000) allSatisfy: [:d | d strength < 0]. b lostCount}", "(7 true 0)"),
    ("b connectTo: (BluetoothDevice address: #[2 1 2 3 4 5 0])", "!does not answer"),
    ("3 timesRepeat: [b stop; start; advertise]. b stop. b := BluetoothSerial named: 'mst-test'. b isConnected", "false"),
    ("b close. e close. w off. w state", "#off"),
    ("w networks size >= 0. w off. w state", "#off"),
]

if __name__ == "__main__":
    b = Board(sys.argv[1])
    failures = 0
    for line, want in tests:
        got = b.ask(line, 40).strip()
        good = want[1:] in got and got.startswith("Error") if want[0] == "!" else want[1:] in got if want[0] == "~" else got == want
        if not good:
            failures += 1
            print(f"FAIL {line}\n   {got}\n   wanted {want}")
    print(f"radio on the board: {len(tests)} checks, {failures} failures")
    sys.exit(failures > 0)
