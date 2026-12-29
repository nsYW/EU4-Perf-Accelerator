#!/usr/bin/env python3
"""
Capstone x64 instruction-boundary auditor for all HookSpec entries in src/eu4_rvas.h.
Verifies every `near_len` (>=5) lands on an exact instruction boundary with ZERO
RIP-relative operands and ZERO relative branch/call instructions.
"""
import re
import sys
from pathlib import Path
from steam_rvas import steam_source

try:
    import pefile
    import capstone
except ImportError:
    print("[SKIP] pefile or capstone not installed.")
    sys.exit(0)


def main():
    eu4_path = Path(r"E:\SteamLibrary\steamapps\common\Europa Universalis IV\eu4.exe")
    if len(sys.argv) > 1:
        eu4_path = Path(sys.argv[1])
    if not eu4_path.exists():
        print(f"[SKIP] {eu4_path} not found.")
        return 0

    pe = pefile.PE(str(eu4_path), fast_load=True)
    data = pe.__data__
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)

    repo_root = Path(__file__).resolve().parent.parent
    candidates = [
        repo_root / "src" / "games" / "eu4" / "abi" / "eu4_rvas.h",
        repo_root / "src" / "core" / "eu4_rvas.h",
    ]
    rvas_h = next((p for p in candidates if p.exists()), candidates[-1])
    src = steam_source(rvas_h)
    pat = re.compile(
        r'(?:constexpr|inline)\s+(?:[\w:]+::)?HookSpec\s+(\w+)\s*=\s*\{\s*"([^"]+)"\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,'
    )

    img_sz = pe.OPTIONAL_HEADER.SizeOfImage
    ts = pe.FILE_HEADER.TimeDateStamp
    gog_overrides = {}
    storefront = "Steam 1.37.5.0"
    if img_sz == 0x25C3000 and ts == 0x6915E11F:
        storefront = "GOG 1.37.5.2 (86512)"
        gog_inl = (rvas_h.parent / "eu4_rvas_gog.inl").read_text(encoding="utf-8").split("ApplySteam13750Rvas")[0]
        for gm in re.finditer(r'(\w+)\.rva\s*=\s*(0x[0-9A-Fa-f]+)\s*;', gog_inl):
            gog_overrides[gm.group(1)] = int(gm.group(2), 16)

    bad = 0
    total = 0
    for m in pat.finditer(src):
        total += 1
        var, name, rva_s, full_len, near_len = (
            m.group(1), m.group(2), m.group(3), int(m.group(4)), int(m.group(5))
        )
        rva = gog_overrides.get(var, int(rva_s, 16))
        off = pe.get_offset_from_rva(rva)
        insns = list(md.disasm(data[off:off + 32], rva))
        bounds = set()
        cur = 0
        rip_br = []
        for ins in insns:
            if cur < near_len and ("rip" in ins.op_str or ins.mnemonic.startswith("j") or ins.mnemonic == "call"):
                rip_br.append(f"{ins.mnemonic} {ins.op_str}")
            cur += ins.size
            bounds.add(cur)
        if near_len not in bounds or near_len < 5 or rip_br:
            bad += 1
            print(f"[FAIL] {var} ({name}) @ 0x{rva:X}: near_len={near_len}, bounds={sorted(b for b in bounds if b <= 20)}, rip_br={rip_br}")

    if total < 135:
        print(f"[FAIL] Expected >= 135 HookSpecs in {rvas_h}, found only {total} (regex/path mismatch)!")
        return 1
    if bad:
        print(f"[FAIL] {bad}/{total} HookSpecs have invalid near_len on {storefront}!")
        return 1
    print(f"[PASS] Audited all {total}/{total} HookSpecs on {storefront}: 0 misaligned near_len, 0 RIP-rel/branch hazards!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
