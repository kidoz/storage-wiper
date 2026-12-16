"""Generate GVariant constructors and borrowed read formats for the helper."""
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

SCALARS = {
    "s": "const char*", "b": "gboolean", "d": "gdouble", "i": "gint32",
    "u": "guint32", "x": "gint64", "t": "guint64",
}


def constant(name, value):
    return f"inline constexpr char {name}[] = {json.dumps(value)};"


def message(kind, args):
    types = []
    formats = []
    params = []
    names = []
    for arg in args:
        code = arg.attrib["type"]
        name = arg.attrib["name"]
        if code in SCALARS:
            cpp = SCALARS[code]
        elif code == "aa{sv}" or re.fullmatch(r"a\([sbdiuxt]+\)", code):
            cpp = "GVariantBuilder*"
            yield constant(f"{name}_type", code)
            if code.startswith("a("):
                yield constant("record", code[1:])
                yield constant("record_parse", code[1:].replace("s", "&s"))
        elif code == "a{sv}" or re.fullmatch(r"\([sbdiuxt]+\)", code):
            cpp = "GVariant*"
            yield constant(f"{name}_type", code)
        else:
            raise ValueError(f"Unsupported D-Bus type {code} for {name}")
        types.append(code)
        formats.append(("@" if cpp == "GVariant*" else "") + code)
        params.append(f"{cpp} {name}")
        names.append(name)

    signature = "(" + "".join(types) + ")"
    yield constant(kind + "_type", signature)
    if all(code in SCALARS for code in types):
        yield constant(kind + "_parse", signature.replace("s", "&s"))
    fmt = "(" + "".join(formats) + ")"
    values = ", ".join([json.dumps(fmt), *names])
    yield f"inline auto {kind}({', '.join(params)}) -> GVariant* {{ return g_variant_new({values}); }}"


def generate(node):
    interface, = node.findall("interface")
    yield "// Generated from the helper interface. Do not edit."
    yield "#pragma once"
    yield "#include <gio/gio.h>"
    yield "namespace dbus_protocol {"
    yield constant("INTERFACE", interface.attrib["name"])
    yield constant("PATH", node.attrib["name"])
    yield constant("XML", ET.tostring(node, encoding="unicode"))
    for member in interface:
        name = member.attrib["name"]
        yield f"namespace {name} {{"
        yield constant("name", name)
        args = member.findall("arg")
        if member.tag == "method":
            groups = {"in": [], "out": []}
            for arg in args:
                groups[arg.attrib["direction"]].append(arg)
            yield from message("request", groups["in"])
            yield from message("reply", groups["out"])
        elif member.tag == "signal":
            yield from message("payload", args)
        else:
            raise ValueError(f"Unsupported interface member {member.tag}")
        yield "}"
    yield "}"


if __name__ == "__main__":
    source, output = sys.argv[1:]
    Path(output).write_text("\n".join(generate(ET.parse(source).getroot())) + "\n", encoding="utf-8")
