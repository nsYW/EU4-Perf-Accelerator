"""Read the Steam desktop profile for offline tools. Does not use GOG data."""
import re
from pathlib import Path


def steam_source(header):
    header = Path(header)
    src = header.read_text(encoding="utf-8")
    if '#include "eu4_rvas_steam.inl"' not in src:
        return src
    table = header.with_name("eu4_rvas_steam.inl").read_text(encoding="utf-8")
    slots = dict(re.findall(r"\b(\w+(?:\.\w+|\[\d+\])?)\s*=\s*(0x[\da-fA-F]+);", table))

    def fill(m):
        prefix, kind, name, body = m.groups()
        if name == "kCompoundEffSlots":
            body = "{" + ", ".join(slots[f"{name}[{i}]"] for i in range(8)) + "}"
        elif kind == "uintptr_t":
            body = slots.get(name, body)
        else:
            fields = [".rva"] if kind == "HookSpec" else [".slot_rva", ".fn_rva"]
            if name + fields[0] in slots:
                values = iter(slots[name + field] for field in fields)
                label, sep, rest = body.rpartition('"')
                body = label + sep + re.sub(r"\b0\b", lambda _: next(values), rest, count=len(fields))
        return prefix + body + ";"

    return re.sub(r"(inline (uintptr_t|HookSpec|VTableHookSpec)\s+(\w+)(?:\[8\])?\s*=\s*)(.*?);",
                  fill, src, flags=re.S)
