#!/usr/bin/env python3
"""dosmem_test.py: emulated DOS memory is little-endian on every host. A struct laid over at() is
allowed only when each of its fields is a byte or a little-endian type (base.h's Le16, Le32, DCell),
so the compiler sends every access through base.h's accessors. A native multi-byte field read the
bytes in the host's order: on a big-endian host (m68k) the linker crashed and floats read as 0."""

import re
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"

# `(Line *)at(a)`: a pointer type laid over DOS memory
VIEW = re.compile(r"\(\s*(?:const\s+)?(\w+)\s*\*\s*\)\s*at\(")
# `memcpy(&x, at(a), ...)` or `memcpy(at(a), &x, ...)`: a host object's bytes in DOS memory
COPY = re.compile(r"mem(?:cpy|move)\(\s*(?:&[^,]+,\s*at\(|at\([^;]*?,\s*&)")

BYTES = {"uint8_t", "int8_t", "char", "bool", "Le16", "Le32"}
LE = {"Le16", "Le32", "DCell"}


def sources():
    return sorted(SRC.rglob("*.[ch]"))


def strip_comments(text):
    """The text without comments, its line numbers kept."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", lambda m: "\n" * m.group().count("\n"), text, flags=re.S)


def typedefs(text):
    """Each `typedef struct/union {...} Name;` body, and the byte-sized enums."""
    bodies, enums = {}, set()
    for m in re.finditer(r"typedef\s+enum\s*:\s*(?:uint8_t|int8_t)\s*\{[^}]*\}\s*(\w+)\s*;", text):
        enums.add(m.group(1))
    for m in re.finditer(r"typedef\s+(?:struct|union)\b[^{;]*\{", text):
        depth, i = 1, m.end()
        while depth:
            depth += {"{": 1, "}": -1}.get(text[i], 0)
            i += 1
        name = re.match(r"\s*(\w+)\s*;", text[i:])
        if name:
            bodies[name.group(1)] = text[m.end() : i - 1]
    return bodies, enums


def members(body):
    """The member types of a struct body, nested anonymous structs and unions flattened."""
    out, depth, cur = [], 0, ""
    for ch in body:
        if ch == "{":
            depth += 1
            if depth == 1:
                cur = ""
                continue
        elif ch == "}":
            depth -= 1
            if depth == 0:
                out += members(cur)
                cur = ""
                continue
        if ch == ";" and depth == 0:
            decl = re.sub(r"\bconst\b|\[\[[^\]]*\]\]|\bPACKED\b", "", cur).strip()
            if decl:
                out.append(re.match(r"(\w+)", decl).group(1) + ("*" if "*" in decl else ""))
            cur = ""
            continue
        cur += ch
    return out


def le_members(text):
    """The member names some struct declares little-endian."""
    return {m.group(2) for m in re.finditer(r"\b(Le16|Le32|DCell)\s+(\w+)", text)}


def native_fields(name, bodies, enums, seen=()):
    """The fields of type name read in the host's byte order; None: not a struct we know."""
    if name in BYTES or name in enums:
        return []
    if name not in bodies or name in seen:
        return None
    bad = []
    for t in members(bodies[name]):
        sub = None if t.endswith("*") else native_fields(t, bodies, enums, seen + (name,))
        bad += [f"{name}.{t}"] if sub is None else sub
    return bad


def views():
    text = "\n".join(strip_comments(p.read_text(errors="replace")) for p in sources())
    bodies, enums = typedefs(text)
    # `memcpy(&a->count[0], counts, ...)`: host integers copied into little-endian fields
    fields = "|".join(sorted(le_members(text)))
    le_copy = re.compile(rf"mem(?:cpy|move)\(\s*([^,]+),\s*([^,]+),")
    member = re.compile(rf"&\s*[\w>.\[\]-]*(?:->|\.)(?:{fields})\[")
    found = []
    for path in sources():
        for n, line in enumerate(path.read_text(errors="replace").splitlines(), 1):
            m = VIEW.search(line)
            bad = [] if not m or m.group(1) in BYTES else native_fields(m.group(1), bodies, enums)
            c = le_copy.search(line)
            mixed = c and bool(member.search(c.group(1))) != bool(member.search(c.group(2)))
            if bad is None or bad or COPY.search(line) or mixed:
                why = ("a host copy" if not mixed else "host and LE copied") if not m or not (bad is None or bad) else (
                    f"{m.group(1)}: " + (", ".join(bad) if bad else "not a struct"))
                found.append(f"{path.relative_to(SRC.parent)}:{n}: {why}: {line.strip()}")
    return found


# `x->le`: an Le16/Le32/DCell's word read in the host's order. base.h's accessors alone touch it.
RAW = re.compile(r"(?:\.|->)le\b")


def raw_reads():
    base = SRC / "core/base.h"
    return [f"{p.relative_to(SRC.parent)}:{n}: {line.strip()}" for p in sources() if p != base
            for n, line in enumerate(strip_comments(p.read_text(errors="replace")).splitlines(), 1) if RAW.search(line)]


def test_le_words_are_read_through_base_h_alone():
    found = raw_reads()
    assert not found, f"{len(found)} LE words read natively:\n" + "\n".join(found)


def test_dos_memory_has_no_native_views():
    found = views()
    assert not found, f"{len(found)} native views of DOS memory:\n" + "\n".join(found)


def test_a_host_copy_into_le_fields_is_found():
    member = re.compile(rf"&\s*[\w>.\[\]-]*(?:->|\.)(?:{'|'.join(le_members('Le32 count[4];'))})\[")
    assert member.search("&a->count[0]") and not member.search("ay->counts") and not member.search("a->count")


def test_a_native_field_is_found():
    bodies, enums = typedefs("typedef struct { Le32 a; uint16_t b; } T; typedef struct { T t; } U;")
    assert native_fields("U", bodies, enums) == ["T.uint16_t"]


if __name__ == "__main__":
    test_a_native_field_is_found()
    test_a_host_copy_into_le_fields_is_found()
    test_dos_memory_has_no_native_views()
    test_le_words_are_read_through_base_h_alone()
    print("ok")
