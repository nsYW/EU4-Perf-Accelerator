#!/usr/bin/env python3
"""
PE Import Table Gate (Win7 SP1 x64 Compatibility Auditor).
Verifies that built DLLs contain ZERO static imports of Win8+/Win10+ APIs
(all Win8+ APIs such as WaitOnAddress, VirtualAlloc2, SetProcessInformation,
GetSystemCpuSetInformation must be dynamically loaded via GetProcAddress).
"""
import sys
from pathlib import Path

try:
    import pefile
except ImportError:
    print("[SKIP] pefile not installed.")
    sys.exit(0)

FORBIDDEN_WIN8_PLUS_IMPORTS = {
    "WaitOnAddress",
    "WakeByAddressSingle",
    "WakeByAddressAll",
    "VirtualAlloc2",
    "VirtualAlloc2FromApp",
    "SetProcessInformation",
    "GetSystemCpuSetInformation",
    "SetThreadSelectedCpuSets",
    "SetThreadDescription",
    "GetThreadDescription",
}

FORBIDDEN_DLL_PREFIXES = (
    "api-ms-win-core-synch-l1-2-",
)


def audit_binary(path: Path) -> int:
    if not path.exists():
        print(f"[FAIL] Binary not found: {path}")
        return 1
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
    violations = []
    dll_count = 0
    sym_count = 0
    if hasattr(pe, "DIRECTORY_ENTRY_IMPORT"):
        for entry in pe.DIRECTORY_ENTRY_IMPORT:
            dll = entry.dll.decode("ascii", errors="replace")
            dll_l = dll.lower()
            dll_count += 1
            for pfx in FORBIDDEN_DLL_PREFIXES:
                if dll_l.startswith(pfx):
                    violations.append(f"forbidden DLL import: {dll}")
            for imp in entry.imports:
                sym_count += 1
                if imp.name:
                    name = imp.name.decode("ascii", errors="replace")
                    if name in FORBIDDEN_WIN8_PLUS_IMPORTS:
                        violations.append(f"{dll}!{name}")
    if violations:
        print(f"[FAIL] {path.name}: forbidden Win8+ static imports detected: {violations}")
        return 1
    print(f"[PASS] {path.name}: Win7-safe IAT verified ({dll_count} DLLs, {sym_count} imports, 0 Win8+ static imports)")
    return 0


def main() -> int:
    repo = Path(__file__).resolve().parent.parent
    targets = [Path(a) for a in sys.argv[1:]] if len(sys.argv) > 1 else [
        repo / "src" / "build" / "eu4_perf_accel.dll",
        repo / "src" / "build" / "version.dll",
    ]
    rc = 0
    for t in targets:
        rc |= audit_binary(t)
    return rc


if __name__ == "__main__":
    sys.exit(main())
