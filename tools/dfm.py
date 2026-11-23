#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Parser tekstowych plików Delphi/C++Builder .dfm.

Zwraca drzewo obiektów:
  {"name": str|None, "class": str, "inherited": bool, "props": {..}, "children": [..]}

Wartości właściwości:
  str (napisy, z obsługą #nn i sklejania '+'), int, float, bool,
  {"ident": "alClient"}, {"set": [...]}, {"list": [...]},
  {"collection": [{props}, ...]}, {"binary": "<hex>"} (dane binarne pomijane jako długość)
"""
import json
import re
import sys

_TOKEN = re.compile(r"""
    (?P<ws>[ \t\r\n]+)
  | (?P<bin>\{[^}]*\})
  | (?P<str>(?:'(?:[^']|'')*'|\#\d+)+)
  | (?P<num>[-+]?\d+\.\d+(?:[eE][-+]?\d+)?|[-+]?\d+(?![\w.])|\$[0-9A-Fa-f]+)
  | (?P<ident>[A-Za-z_][\w.]*)
  | (?P<sym>[=:\[\]\(\)<>{},+])
""", re.X)


def _decode_str(tok):
    out = []
    for m in re.finditer(r"'((?:[^']|'')*)'|#(\d+)", tok):
        if m.group(1) is not None:
            out.append(m.group(1).replace("''", "'"))
        else:
            out.append(chr(int(m.group(2))))
    # #nn to jednostki UTF-16 – sklej pary surogatów (np. emoji)
    return "".join(out).encode("utf-16-le", "surrogatepass").decode("utf-16-le", "replace")


def tokenize(text):
    pos = 0
    toks = []
    while pos < len(text):
        m = _TOKEN.match(text, pos)
        if not m:
            raise SyntaxError(f"nieznany znak przy {pos}: {text[pos:pos+30]!r}")
        pos = m.end()
        kind = m.lastgroup
        if kind == "ws":
            continue
        toks.append((kind, m.group(kind)))
    return toks


class Parser:
    def __init__(self, text):
        self.t = tokenize(text)
        self.i = 0

    def peek(self, k=0):
        j = self.i + k
        return self.t[j] if j < len(self.t) else (None, None)

    def next(self):
        tok = self.t[self.i]
        self.i += 1
        return tok

    def expect(self, val):
        k, v = self.next()
        if v != val:
            raise SyntaxError(f"oczekiwano {val!r}, jest {v!r} (token {self.i})")

    def parse_object(self):
        _, kw = self.next()
        if kw not in ("object", "inherited", "inline"):
            raise SyntaxError(f"oczekiwano object, jest {kw!r}")
        name = None
        _, a = self.next()
        if self.peek()[1] == ":":
            self.next()
            name = a
            _, cls = self.next()
        else:
            cls = a
        if self.peek()[1] == "[":  # indeks kolejności: [0]
            while self.next()[1] != "]":
                pass
        obj = {"name": name, "class": cls, "inherited": kw == "inherited",
               "props": {}, "children": []}
        while True:
            k, v = self.peek()
            if v == "end":
                self.next()
                return obj
            if v in ("object", "inherited", "inline") and self.peek(1)[0] == "ident":
                obj["children"].append(self.parse_object())
                continue
            _, key = self.next()
            self.expect("=")
            obj["props"][key] = self.parse_value()

    def parse_value(self):
        k, v = self.next()
        if k == "str":
            s = _decode_str(v)
            while self.peek()[1] == "+" and self.peek(1)[0] == "str":
                self.next()
                s += _decode_str(self.next()[1])
            return s
        if k == "num":
            if v.startswith("$"):
                return int(v[1:], 16)
            return float(v) if "." in v else int(v)
        if k == "ident":
            if v in ("True", "False"):
                return v == "True"
            return {"ident": v}
        if v == "[":
            items = []
            while self.peek()[1] != "]":
                if self.peek()[1] == ",":
                    self.next()
                    continue
                items.append(self.next()[1])
            self.next()
            return {"set": items}
        if v == "(":
            items = []
            while self.peek()[1] != ")":
                items.append(self.parse_value())
            self.next()
            return {"list": items}
        if v == "<":
            items = []
            while self.peek()[1] != ">":
                _, item = self.next()  # 'item'
                props = {}
                while self.peek()[1] != "end":
                    _, key = self.next()
                    self.expect("=")
                    props[key] = self.parse_value()
                self.next()
                items.append(props)
            self.next()
            return {"collection": items}
        if k == "bin":
            h = re.sub(r"\s", "", v[1:-1])
            return {"binary": len(h) // 2, "hex": h}
        raise SyntaxError(f"nieoczekiwany token {v!r}")


def parse_file(path):
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        return Parser(f.read()).parse_object()


def walk(obj, parent=None):
    yield obj, parent
    for c in obj["children"]:
        yield from walk(c, obj)


if __name__ == "__main__":
    json.dump(parse_file(sys.argv[1]), sys.stdout, indent=1, ensure_ascii=False)
