#!/usr/bin/env python3
"""Compare Json with Python's: texts at random, and with damage. make test, or tests/test_json.py SEED"""
import json
import os
import random
import re
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
TEXTS = 4000
PER_LINE = 20
LARGEST = 1 << 30

random.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 1)


class Refused(Exception):
    pass


def an_object(pairs):
    if len(dict(pairs)) != len(pairs):
        raise Refused("a key twice")
    return dict(pairs)


def an_integer(text):
    if not -LARGEST <= int(text) < LARGEST:
        raise Refused("too large")
    return int(text)


def a_float(text):
    if abs(float(text)) >= 3.4e38:
        raise Refused("too large")
    return float(text)


def a_constant(text):
    raise Refused(text)


def whole(value, depth=0):
    """Refuse what is nested too deeply, and half characters"""
    if isinstance(value, (dict, list)):
        if depth == 20:
            raise Refused("too deep")
        for each in value.values() if isinstance(value, dict) else value:
            whole(each, depth + 1)
        if isinstance(value, dict):
            for key in value:
                key.encode()
    elif isinstance(value, str):
        value.encode()


def expected(text):
    """The value, or Refused"""
    try:
        value = json.loads(text, object_pairs_hook=an_object, parse_int=an_integer, parse_float=a_float, parse_constant=a_constant)
        whole(value)
        return value
    except (ValueError, Refused):  # UnicodeEncodeError is a ValueError
        return Refused


def same(a, b):
    if isinstance(a, float) and isinstance(b, float):
        # 22 bits. Reading rounds to 24 bits and then to 22, so it is off by up to 5/8 of the last one, and so is printing.
        return abs(a - b) <= abs(a) * 1.25 * 2**-21 + 1e-37
    if type(a) is not type(b):
        return False
    if isinstance(a, dict):
        return list(a) == list(b) and all(same(a[k], b[k]) for k in a)  # in the same order too
    if isinstance(a, list):
        return len(a) == len(b) and all(map(same, a, b))
    return a == b


def a_string():
    return "".join(random.choice('ab "\\/\n\t\x01\x1f\x7fé€😀{}[],:0') for _ in range(random.choice((0, 1, 3, 12))))


def a_value(depth):
    kind = random.randrange(10 if depth else 7)
    if kind < 2:
        return random.choice((0, 1, -1, 40, LARGEST - 1, -LARGEST, random.randrange(-99999, 99999)))
    if kind == 2:
        return random.choice((0.5, -0.25, 1e30, 1.5e-7, random.uniform(-1000, 1000)))
    if kind == 3:
        return random.choice((True, False, None))
    if kind < 7:
        return a_string()
    if kind == 7:
        return [a_value(depth - 1) for _ in range(random.choice((0, 1, 3, 9)))]
    return {a_string(): a_value(depth - 1) for _ in range(random.choice((0, 1, 3, 12)))}


def a_text():
    text = json.dumps(a_value(4), ensure_ascii=random.random() < 0.5, indent=random.choice((None, None, 2, "\t")))
    for _ in range(random.choice((0, 0, 1, 1, 2))):
        at = random.randrange(len(text) + 1)
        text = random.choice((
            text[:at] + text[at + 1:],
            text[:at] + random.choice('{}[],:"\\0123456789.-+eEutfn \n\r\t\'/') + text[at:],
            text[:at],
            text[:at] + random.choice(("1E3", "-0", "1e+2", "007", "\\ud83d", "\\u00e9", "true", "1e99", "9999999999", "NaN", ".5", "5.")) + text[at:],
        ))
    return text[:700]


FIXED = ["", " ", "1", "-", "-0", "0.0", "01", "1.", ".1", "1e5", "1E+5", "1e-5", "1e", "1e+", "1e+-1", "1e-+1", "1e--1", "-1.5e-3", "- 1", "+1", "1073741823", "1073741824", "-1073741824", "-1073741825",
         "1e400", "1e-400", '"', '"\\', '"\\u', '"\\u12', '"\\u12G4"', '"\\ud83d\\ude00"', '"\\ud83dx"', '"\\ud83d\\n"', '"\\ude00"', '"\\u0000"', '"\\u07ff\\u0800\\uffff"',
         "[" * 20 + "]" * 20, "[" * 21 + "]" * 21, "[" * 700, '{"a":' * 20 + "1" + "}" * 20, "[1,]", "[,1]", "[1 2]", '{"a" 1}', '{"a":1,}', "{'a':1}", "{a:1}", '{"a":1,"a":2}',
         "tru", "true", "truex", "nul", "[true,false,null]", "\t[ 1 , 2 ]\r\n", "1 2", "// no\n1", "\x0c1", '"a\nb"', "[]]", "{}", "[]"]


def main():
    texts = FIXED + [a_text() for _ in range(TEXTS - len(FIXED))]
    source = ["ask := [:bytes | | t | t := String new: bytes size. 1 to: bytes size do: [:i | t at: i put: (bytes at: i) asCharacter]. "
              "Transcript show: (String with: 1 asCharacter) , ([ | v | v := Json read: t. (Json write: v) , (String with: 2 asCharacter) , (Json writeLine: v)] on: Error do: [:e | '!' , e description]) , (String with: 0 asCharacter)]. 0"]
    for i in range(0, len(texts), PER_LINE):
        source.append(" ".join("ask value: #[" + " ".join(map(str, t.encode())) + "]." for t in texts[i:i + PER_LINE]) + " 0")
    run = subprocess.run([os.path.join(ROOT, "build/mst")], input="\n".join(source).encode() + b"\n", capture_output=True, timeout=100)
    answers = [a.decode(errors="replace").partition("\1")[2] for a in run.stdout.split(b"\0")]
    failures = refused = 0
    if len(answers) != len(texts) + 1:
        failures += 1
        print("FAIL number of answers", len(answers), run.stdout[-300:], run.stderr[-300:])
    for text, answer in zip(texts, answers):
        want = expected(text)
        refused += want is Refused
        if answer.startswith("!"):
            good = want is Refused and answer.startswith("!line ")
        else:
            try:
                long, _, short = answer.partition("\2")
                good = want is not Refused and all(same(want, json.loads(a, object_pairs_hook=an_object)) for a in (long, short))
                # Only inside a string can there be a space
                good = good and "\n" not in short and " " not in re.sub(r'"(\\.|[^"\\])*"', "", short)
            except ValueError:  # that is no JSON
                good = False
        if not good:
            failures += 1
            if failures < 8:
                print(f"FAIL {text!r}\n     expected: {want!r}\n     got: {answer[:300]!r}")
    print(f"json: {len(texts)} texts, {refused} of them wrong, {failures} failures")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
