#!/usr/bin/env python3
"""
EU4-Perf-Accelerator v3.0.0 Dynamic Signature Descriptor Generator.

STRICT ZERO-CHEAT GUARANTEE:
  Reads ONLY `eu4_rvas.h + eu4_rvas_steam.inl` and Steam 1.37.5.0 `eu4.exe`.
  NEVER reads GOG `eu4.exe` or `eu4_rvas_gog.inl`.

Emits compact `.rdata` descriptor tables into `src/core/eu4_sigs_table.inl`.
"""
import argparse
import bisect
import os
from steam_rvas import steam_source
import re
import struct
import sys
from collections import defaultdict
import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT  = os.path.dirname(SCRIPT_DIR)
DEFAULT_RVAS_H   = os.path.join(REPO_ROOT, "src", "games", "eu4", "abi", "eu4_rvas.h")
DEFAULT_OUT_INL  = os.path.join(REPO_ROOT, "src", "games", "eu4", "abi", "eu4_sigs_table.inl")
DEFAULT_STEAM_EXE = r"E:\SteamLibrary\steamapps\common\Europa Universalis IV\eu4.exe"

md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = True


class PeCtx:
    def __init__(self, path: str):
        self.path = path
        self.pe = pefile.PE(path, fast_load=True)
        self.pe.parse_data_directories(
            directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]]
        )
        self.ib = self.pe.OPTIONAL_HEADER.ImageBase
        self.size_of_image = self.pe.OPTIONAL_HEADER.SizeOfImage
        self.timestamp = self.pe.FILE_HEADER.TimeDateStamp
        self.secs = {}
        for s in self.pe.sections:
            nm = s.Name.rstrip(b"\x00").decode("latin-1")
            self.secs[nm] = (s.VirtualAddress, s.Misc_VirtualSize, s.get_data())
        self.t_va, self.t_vsz, self.t_buf = self.secs[".text"]
        self.r_va, self.r_vsz, self.r_buf = self.secs[".rdata"]
        self.d_va, self.d_vsz, self.d_buf = self.secs[".data"]

        p_va, p_vsz, p_buf = self.secs[".pdata"]
        self.p_starts, self.p_ends = [], []
        for i in range(len(p_buf) // 12):
            b, e, _ = struct.unpack_from("<III", p_buf, i * 12)
            if b == 0 and e == 0:
                break
            self.p_starts.append(b)
            self.p_ends.append(e)
        self.p_start_set = set(self.p_starts)

    def lookup_fn(self, rva: int):
        i = bisect.bisect_right(self.p_starts, rva) - 1
        if i >= 0 and self.p_starts[i] <= rva < self.p_ends[i]:
            return (self.p_starts[i], self.p_ends[i])
        return None

    def is_text(self, rva: int) -> bool:
        return self.t_va <= rva < self.t_va + len(self.t_buf)

    def read_u64_rdata(self, rva: int) -> int:
        return struct.unpack_from("<Q", self.r_buf, rva - self.r_va)[0]

    def find_qword_in_section(self, sec_name: str, qval: int):
        va, _, buf = self.secs[sec_name]
        needle = struct.pack("<Q", qval)
        hits = []
        pos = 0
        while True:
            idx = buf.find(needle, pos)
            if idx == -1:
                break
            if (idx & 7) == 0:
                hits.append(va + idx)
            pos = idx + 8
        return hits


def parse_steam_rvas(rvas_h_path: str):
    txt = steam_source(rvas_h_path)
    # Strip #include "...eu4_rvas_gog.inl" and everything after it so we NEVER touch GOG definitions.
    txt = re.split(r'#include\s+"[^"]*eu4_rvas_gog\.inl"', txt, maxsplit=1)[0]

    rvas = [
        (n, int(v, 16))
        for n, v in re.findall(
            r"(?:constexpr|inline)\s+uintptr_t\s+(RVA_\w+)\s*=\s*(0x[0-9A-Fa-f]+)", txt
        )
    ]
    hooks = [
        (var, nm, int(rva, 16), int(ln), int(nln))
        for var, nm, rva, ln, nln, _ in re.findall(
            r'(?:constexpr|inline)\s+(?:[\w:]+::)?HookSpec\s+(k\w+)\s*=\s*\{\s*"([^"]+)",\s*(0x[0-9A-Fa-f]+),\s*(\d+),\s*(\d+),\s*\{([^}]+)\}',
            txt,
        )
    ]
    vhooks = [
        (var, nm, int(sl, 16), int(fn, 16))
        for var, nm, sl, fn in re.findall(
            r'(?:constexpr|inline)\s+(?:[\w:]+::)?VTableHookSpec\s+(k\w+)\s*=\s*\{\s*"([^"]+)",\s*(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\s*\}',
            txt,
        )
    ]
    assert len(hooks) >= 135, f"Expected >= 135 HookSpecs, got {len(hooks)}"
    assert len(vhooks) >= 47, f"Expected >= 47 VTableHookSpecs, got {len(vhooks)}"
    idler_offs = [
        (nm, int(v, 16))
        for nm, v in re.findall(
            r"inline\s+size_t\s+(OFF_Idler_\w+)\s*=\s*(0x[0-9A-Fa-f]+)", txt
        )
    ]
    m_comp = re.search(r"kCompoundEffSlots\[8\]\s*=\s*\{([^}]+)\}", txt)
    comp_slots = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", m_comp.group(1))]
    comp_fn = int(
        re.search(r"kCompoundEffFnRva\s*=\s*(0x[0-9A-Fa-f]+)", txt).group(1), 16
    )

    syms = {}
    sym_order = []

    def add_sym(key, rva, kind, cpp_var):
        assert key not in syms, f"Duplicate symbol {key}"
        syms[key] = (rva, kind, cpp_var)
        sym_order.append(key)

    for n, sv in rvas:
        add_sym(n, sv, "rva", n)
    for var, nm, sr, ln, nln in hooks:
        add_sym(var, sr, "hook", var)
    for var, nm, ss, sf in vhooks:
        add_sym(var + ".slot", ss, "vhook_slot", var)
        add_sym(var + ".fn", sf, "vhook_fn", var)
    add_sym("kCompoundEffFnRva", comp_fn, "comp_fn", "kCompoundEffFnRva")
    for i in range(8):
        add_sym(f"kCompoundEffSlots[{i}]", comp_slots[i], f"comp_slot_{i}", "kCompoundEffSlots")

    return syms, sym_order, hooks, vhooks, idler_offs


def make_masked_aob(pe: PeCtx, rva: int, max_bytes=48, max_ins=16, mask_stack=True, mask_struct_disp=False):
    off = rva - pe.t_va
    pat, msk = bytearray(), bytearray()
    cnt = 0
    for ins in md.disasm(pe.t_buf[off : off + max_bytes + 32], pe.ib + rva):
        b = bytearray(ins.bytes)
        m = bytearray([0xFF] * len(b))
        # ALWAYS wildcard all 4 bytes of RIP-relative disp32 (works around Capstone 0x66 SSE disp_size=2 bug!)
        is_rip_rel = any(op.type == 3 and op.mem.base == 41 for op in ins.operands)
        if ins.disp_offset > 0 and is_rip_rel:
            for k in range(ins.disp_offset, min(len(m), ins.disp_offset + 4)):
                m[k] = 0
        elif ins.disp_offset > 0 and ins.disp_size == 4:
            if mask_struct_disp or any(
                op.type == 3 and abs(op.mem.disp) >= 0x10000 for op in ins.operands
            ):
                for k in range(ins.disp_offset, min(len(m), ins.disp_offset + 4)):
                    m[k] = 0
        elif ins.disp_offset > 0 and ins.disp_size == 1 and mask_struct_disp:
            if any(
                op.type == 3 and ins.reg_name(op.mem.base) not in ("rsp", "rbp", "rip")
                for op in ins.operands
            ):
                m[ins.disp_offset] = 0

        if ins.imm_offset > 0 and ins.imm_size == 4 and ins.mnemonic in (
            "call", "jmp", "je", "jne", "jg", "jge", "jl", "jle",
            "ja", "jae", "jb", "jbe", "js", "jns", "jo", "jno",
        ):
            for k in range(ins.imm_offset, min(len(m), ins.imm_offset + 4)):
                m[k] = 0

        if mask_stack:
            if (
                ins.mnemonic == "sub"
                and ins.imm_offset > 0
                and ins.imm_size == 4
                and ins.operands
                and ins.reg_name(ins.operands[0].reg) == "rsp"
            ):
                for k in range(ins.imm_offset, min(len(m), ins.imm_offset + 4)):
                    m[k] = 0
            if ins.disp_offset > 0 and ins.disp_size in (1, 4):
                if any(
                    op.type == 3 and ins.reg_name(op.mem.base) in ("rbp", "rsp")
                    for op in ins.operands
                ):
                    disp_val = next(
                        op.mem.disp
                        for op in ins.operands
                        if op.type == 3 and ins.reg_name(op.mem.base) in ("rbp", "rsp")
                    )
                    if abs(disp_val) > 0x20 or ins.disp_size == 4:
                        for k in range(
                            ins.disp_offset, min(len(m), ins.disp_offset + ins.disp_size)
                        ):
                            m[k] = 0

        pat.extend(b)
        msk.extend(m)
        cnt += 1
        if cnt >= max_ins or len(pat) >= max_bytes:
            break
    return bytes(pat), bytes(msk)


def match_aob_at(buf, off, pat, msk):
    if off < 0 or off + len(pat) > len(buf):
        return False
    for i in range(len(pat)):
        if msk[i] and buf[off + i] != pat[i]:
            return False
    return True


def best_anchor(pat: bytes, msk: bytes):
    bs = bl = cs = cl = 0
    for i, mv in enumerate(msk):
        if mv:
            if cl == 0:
                cs = i
            cl += 1
            if cl > bl:
                bs, bl = cs, cl
        else:
            cl = 0
    return bs, bl


def scan_scoped_aob(pe: PeCtx, parent_rva: int, pat: bytes, msk: bytes):
    bounds = pe.lookup_fn(parent_rva)
    if not bounds:
        return []
    beg, end = bounds
    t_va, t_buf = pe.t_va, pe.t_buf
    bs, bl = best_anchor(pat, msk)
    if bl == 0:
        return []
    anchor = pat[bs : bs + bl]
    lo, hi = beg - t_va, end - t_va
    hits = []
    pos = lo
    while True:
        idx = t_buf.find(anchor, pos, hi)
        if idx == -1:
            break
        cand = idx - bs
        if cand >= lo and cand + len(pat) <= hi and match_aob_at(t_buf, cand, pat, msk):
            hits.append(t_va + cand)
        pos = idx + 1
    return hits


def load_static_tokens(pe: PeCtx):
    d_buf = pe.d_buf
    idx = d_buf.find(b"set_variable\x00")
    assert idx != -1, "set_variable not found in .data"
    tid = struct.unpack_from("<I", d_buf, idx - 4)[0]
    nidx = d_buf.find(struct.pack("<I", tid + 1), idx, idx + 1024)
    stride = nidx - (idx - 4)
    start = idx - 4
    while start >= stride:
        prev_id = struct.unpack_from("<I", d_buf, start - stride)[0]
        s = d_buf[start - stride + 4 : start - stride + 36].split(b"\x00", 1)[0]
        if 0 < prev_id < 0x20000 and len(s) >= 1 and all(32 <= b < 127 for b in s):
            start -= stride
        else:
            break
    end = idx - 4
    while end + stride <= len(d_buf):
        cur_id = struct.unpack_from("<I", d_buf, end)[0]
        s = d_buf[end + 4 : end + 64].split(b"\x00", 1)[0]
        if 0 < cur_id < 0x20000 and len(s) >= 1 and all(32 <= b < 127 for b in s):
            end += stride
        else:
            break
    nm2ids = defaultdict(list)
    for off in range(start, end, stride):
        tv = struct.unpack_from("<I", d_buf, off)[0]
        nm = d_buf[off + 4 : off + stride].split(b"\x00", 1)[0].decode("ascii", errors="ignore")
        nm2ids[nm].append(tv)
    return nm2ids


def ctfi_eval(pe: PeCtx, fn_rva: int, token_reg_name: str, token_id: int):
    t_va, t_buf = pe.t_va, pe.t_buf
    r_va, r_buf = pe.r_va, pe.r_buf
    ib = pe.ib
    t_len = len(t_buf)
    r_end = r_va + len(r_buf)

    regs = {k: 0 for k in ("rax","rbx","rcx","rdx","rsi","rdi","rbp","rsp","r8","r9","r10","r11","r12","r13","r14","r15")}
    reg32 = {"eax":"rax","ebx":"rbx","ecx":"rcx","edx":"rdx","esi":"rsi","edi":"rdi","ebp":"rbp","esp":"rsp",
             "r8d":"r8","r9d":"r9","r10d":"r10","r11d":"r11","r12d":"r12","r13d":"r13","r14d":"r14","r15d":"r15"}

    def get_r(n):
        if n in regs: return regs[n], 64
        if n in reg32: return regs[reg32[n]] & 0xFFFFFFFF, 32
        return None, 0

    def set_r(n, v):
        if n in regs: regs[n] = v & 0xFFFFFFFFFFFFFFFF
        elif n in reg32: regs[reg32[n]] = v & 0xFFFFFFFF

    set_r(token_reg_name, token_id)

    def extract_vtbl(start_rva, depth=0):
        if depth > 2: return None
        insns = list(md.disasm(t_buf[start_rva - t_va : start_rva - t_va + 220], ib + start_rva))
        vtbls, calls = [], []
        for ins in insns[:45]:
            mn = ins.mnemonic
            if mn in ("ret", "int3", "jmp"): break
            if mn == "lea" and ins.disp_offset > 0 and any(op.type == 3 and op.mem.base == 41 for op in ins.operands):
                tgt = (ins.address + ins.size + ins.disp) - ib
                if r_va <= tgt < r_end - 8:
                    q0 = struct.unpack_from("<Q", r_buf, tgt - r_va)[0]
                    if ib + t_va <= q0 < ib + t_va + t_len: vtbls.append(tgt)
            elif mn == "call" and ins.operands and ins.operands[0].type == 2:
                calls.append(ins.operands[0].imm - ib)
        if vtbls: return vtbls[0]
        for c in calls:
            if t_va <= c < t_va + t_len:
                v = extract_vtbl(c, depth + 1)
                if v is not None: return v
        return None

    pc = fn_rva
    zf = sf = of = cf = False

    def set_sub(a, b, bits):
        nonlocal zf, sf, of, cf
        mask = (1 << bits) - 1; sign = 1 << (bits - 1)
        a &= mask; b &= mask; res = (a - b) & mask
        zf = (res == 0); sf = bool(res & sign); cf = (a < b); of = bool(((a ^ b) & (a ^ res)) & sign)
        return res

    for _ in range(120):
        if not (t_va <= pc < t_va + t_len): return None
        il = list(md.disasm(t_buf[pc - t_va : pc - t_va + 15], ib + pc, count=1))
        if not il: return None
        ins = il[0]; mn = ins.mnemonic; npc = pc + ins.size
        if mn in ("push", "pop", "nop"): pc = npc; continue
        if mn in ("ret", "int3"): return None
        if mn == "call": return extract_vtbl(pc)
        if mn == "lea":
            ops = ins.operands; dst = ins.reg_name(ops[0].reg); m = ops[1].mem
            bn = ins.reg_name(m.base) if m.base else None
            ix = ins.reg_name(m.index) if m.index else None
            if bn == "rip":
                val = (ins.address + ins.size + m.disp) & 0xFFFFFFFFFFFFFFFF
                tgt = val - ib
                if r_va <= tgt < r_end - 8:
                    q0 = struct.unpack_from("<Q", r_buf, tgt - r_va)[0]
                    if ib + t_va <= q0 < ib + t_va + t_len: return tgt
                set_r(dst, val)
            elif bn in ("rsp", "rbp"):
                if dst == "rcx" and bn == "rbp": return extract_vtbl(pc)
            else:
                v = m.disp + ((get_r(bn)[0] or 0) if bn else 0) + ((get_r(ix)[0] or 0) * m.scale if ix else 0)
                set_r(dst, v)
            pc = npc; continue
        if mn == "mov":
            ops = ins.operands
            if ops[0].type == 1 and ops[1].type == 1:
                v, _ = get_r(ins.reg_name(ops[1].reg))
                if v is not None: set_r(ins.reg_name(ops[0].reg), v)
            elif ops[0].type == 1 and ops[1].type == 2:
                dst = ins.reg_name(ops[0].reg)
                if dst == "ecx" and ops[1].imm > 0: return extract_vtbl(pc)
                set_r(dst, ops[1].imm)
            elif ops[0].type == 1 and ops[1].type == 3:
                dst = ins.reg_name(ops[0].reg); m = ops[1].mem; addr = m.disp
                if m.base: addr += (get_r(ins.reg_name(m.base))[0] or 0)
                if m.index: addr += (get_r(ins.reg_name(m.index))[0] or 0) * m.scale
                rva = addr - ib
                if t_va <= rva < t_va + t_len - 4: set_r(dst, struct.unpack_from("<I", t_buf, rva - t_va)[0])
                elif r_va <= rva < r_end - 4: set_r(dst, struct.unpack_from("<I", r_buf, rva - r_va)[0])
            pc = npc; continue
        if mn == "movzx":
            ops = ins.operands; dst = ins.reg_name(ops[0].reg); m = ops[1].mem; addr = m.disp
            if m.base: addr += (get_r(ins.reg_name(m.base))[0] or 0)
            if m.index: addr += (get_r(ins.reg_name(m.index))[0] or 0) * m.scale
            rva = addr - ib
            if t_va <= rva < t_va + t_len:
                set_r(dst, t_buf[rva - t_va] if ops[1].size == 1 else struct.unpack_from("<H", t_buf, rva - t_va)[0])
            elif r_va <= rva < r_end:
                set_r(dst, r_buf[rva - r_va] if ops[1].size == 1 else struct.unpack_from("<H", r_buf, rva - r_va)[0])
            pc = npc; continue
        if mn == "movsxd":
            ops = ins.operands; v, _ = get_r(ins.reg_name(ops[1].reg))
            if v & 0x80000000: v |= 0xFFFFFFFF00000000
            set_r(ins.reg_name(ops[0].reg), v); pc = npc; continue
        if mn == "cdqe":
            v = regs["rax"] & 0xFFFFFFFF
            if v & 0x80000000: v |= 0xFFFFFFFF00000000
            regs["rax"] = v; pc = npc; continue
        if mn == "xor":
            ops = ins.operands
            if ops[0].type == 1 and ops[1].type == 1 and ops[0].reg == ops[1].reg:
                set_r(ins.reg_name(ops[0].reg), 0)
            pc = npc; continue
        if mn == "dec":
            ops = ins.operands; dst = ins.reg_name(ops[0].reg); v, bits = get_r(dst)
            if v is not None: set_r(dst, set_sub(v, 1, bits))
            pc = npc; continue
        if mn == "sub":
            ops = ins.operands; dst = ins.reg_name(ops[0].reg)
            if dst != "rsp" and ops[1].type == 2:
                v, bits = get_r(dst)
                if v is not None: set_r(dst, set_sub(v, ops[1].imm, bits))
            pc = npc; continue
        if mn == "add":
            ops = ins.operands; dst = ins.reg_name(ops[0].reg)
            if dst != "rsp":
                v, bits = get_r(dst)
                if ops[1].type == 2:
                    imm = ops[1].imm; mask = (1 << bits) - 1; sign = 1 << (bits - 1)
                    res = (v + imm) & mask; set_r(dst, res)
                    zf = (res == 0); sf = bool(res & sign); cf = ((v + (imm & mask)) > mask)
                    of = bool((~(v ^ (imm & mask)) & (v ^ res)) & sign)
                elif ops[1].type == 1:
                    set_r(dst, v + (get_r(ins.reg_name(ops[1].reg))[0] or 0))
            pc = npc; continue
        if mn == "cmp":
            ops = ins.operands
            if ops[0].type == 1 and ops[1].type == 2:
                v, bits = get_r(ins.reg_name(ops[0].reg))
                if v is not None: set_sub(v, ops[1].imm, bits)
            pc = npc; continue
        if mn == "test":
            ops = ins.operands
            if ops[0].type == 1 and ops[1].type == 1 and ops[0].reg == ops[1].reg:
                v, bits = get_r(ins.reg_name(ops[0].reg))
                if v is not None: zf = (v == 0); sf = bool(v & (1 << (bits - 1))); cf = False; of = False
            pc = npc; continue
        if mn == "jmp":
            ops = ins.operands
            if ops[0].type == 2: pc = ops[0].imm - ib
            elif ops[0].type == 1: pc = get_r(ins.reg_name(ops[0].reg))[0] - ib
            else: return None
            continue
        if mn in ("je","jne","jg","jge","jl","jle","ja","jae","jb","jbe"):
            take = (zf if mn=="je" else (not zf) if mn=="jne" else ((not zf) and (sf==of)) if mn=="jg"
                    else (sf==of) if mn=="jge" else (sf!=of) if mn=="jl" else (zf or sf!=of) if mn=="jle"
                    else ((not cf) and (not zf)) if mn=="ja" else (not cf) if mn=="jae" else cf if mn=="jb" else (cf or zf))
            pc = (ins.operands[0].imm - ib) if take else npc; continue
        return extract_vtbl(pc)
    return None


def fnv1a64(data: bytes) -> int:
    h = 14695981039346656037
    for b in data:
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rvas-h", default=DEFAULT_RVAS_H)
    ap.add_argument("--steam-exe", default=DEFAULT_STEAM_EXE)
    ap.add_argument("--out", default=DEFAULT_OUT_INL)
    args = ap.parse_args()

    print(f"[gen_sig_descriptors] Reading Steam RVAs from {args.rvas_h}")
    syms, sym_order, hooks, vhooks, idler_offs = parse_steam_rvas(args.rvas_h)
    print(f"  Parsed {len(sym_order)} symbols ({len(hooks)} HookSpecs, {len(vhooks)} VTableHookSpecs, {len(idler_offs)} OFF_Idler_* offsets)")

    print(f"[gen_sig_descriptors] Loading Steam 1.37.5.0 ONLY: {args.steam_exe}")
    st = PeCtx(args.steam_exe)

    sym_to_id = {nm: i for i, nm in enumerate(sym_order)}
    off_to_id = {nm: i for i, (nm, _) in enumerate(idler_offs)}

    # Tier 0: IAT + Unique .rdata strings
    iat_descs = {
        "RVA_Iat_HeapFree":    ("kernel32.dll", "HeapFree"),
        "RVA_Iat_HeapAlloc":   ("kernel32.dll", "HeapAlloc"),
        "RVA_Iat_HeapReAlloc": ("kernel32.dll", "HeapReAlloc"),
        "RVA_Iat_HeapSize":    ("kernel32.dll", "HeapSize"),
    }
    str_descs = {
        "RVA_Str_GovMechBg":  b"government_mechanics_bg\x00",
        "RVA_Str_CountryCpp": b"C:\\mnt\\gsg\\eu4\\eu4\\eu4\\source\\country.cpp\x00",
    }

    # Tier 1: CTFI (CreateEffect = 0x5DEC50, CreateTrigger = 0xB8BA90 on Steam)
    FN_CREATE_EFFECT  = 0x5DEC50
    FN_CREATE_TRIGGER = 0xB8BA90
    st_nm2ids = load_static_tokens(st)
    st_eff_v2kw, st_trig_v2kw = {}, {}
    print("  [Tier-1 CTFI] Discovering token->VTable mappings on Steam...")
    for kw, tids in st_nm2ids.items():
        for occ, tid in enumerate(tids):
            v = ctfi_eval(st, FN_CREATE_EFFECT, "r8d", tid)
            if v is not None and v not in st_eff_v2kw:
                st_eff_v2kw[v] = (kw, occ)
            v2 = ctfi_eval(st, FN_CREATE_TRIGGER, "edx", tid)
            if v2 is not None and v2 not in st_trig_v2kw:
                st_trig_v2kw[v2] = (kw, occ)

    ctfi_descs = {} # sym_nm -> (is_trig, (kw, occ), vtbl_off, deref_fn)
    ctfi_kw_set = set()
    for nm in sym_order:
        sv, _, _ = syms[nm]
        if nm.startswith("RVA_Vtbl_"):
            if sv in st_eff_v2kw:
                ctfi_descs[nm] = (0, st_eff_v2kw[sv], 0, 0)
                ctfi_kw_set.add((0, st_eff_v2kw[sv]))
            elif sv in st_trig_v2kw:
                ctfi_descs[nm] = (1, st_trig_v2kw[sv], 0, 0)
                ctfi_kw_set.add((1, st_trig_v2kw[sv]))

    st_eff_fn2kw  = {st.read_u64_rdata(v + 0x78) - st.ib: kwo for v, kwo in st_eff_v2kw.items()}
    st_trig_fn2kw = {st.read_u64_rdata(v + 0x30) - st.ib: kwo for v, kwo in st_trig_v2kw.items()}
    for nm in sym_order:
        if nm in ctfi_descs:
            continue
        sv, _, _ = syms[nm]
        if nm.endswith(".slot"):
            if (sv - 0x78) in st_eff_v2kw:
                ctfi_descs[nm] = (0, st_eff_v2kw[sv - 0x78], 0x78, 0)
                ctfi_kw_set.add((0, st_eff_v2kw[sv - 0x78]))
            elif (sv - 0x30) in st_trig_v2kw:
                ctfi_descs[nm] = (1, st_trig_v2kw[sv - 0x30], 0x30, 0)
                ctfi_kw_set.add((1, st_trig_v2kw[sv - 0x30]))
        elif nm.endswith(".fn"):
            base_nm = nm[:-3] + ".slot"
            if base_nm in ctfi_descs:
                is_t, kwo, off, _ = ctfi_descs[base_nm]
                ctfi_descs[nm] = (is_t, kwo, off, 1)
        elif nm == "kCompoundEffFnRva":
            ctfi_descs[nm] = (0, ("hidden_effect", 0), 0x78, 1)
            ctfi_kw_set.add((0, ("hidden_effect", 0)))
        elif st.is_text(sv):
            if sv in st_eff_fn2kw:
                ctfi_descs[nm] = (0, st_eff_fn2kw[sv], 0x78, 1)
                ctfi_kw_set.add((0, st_eff_fn2kw[sv]))
            elif sv in st_trig_fn2kw:
                ctfi_descs[nm] = (1, st_trig_fn2kw[sv], 0x30, 1)
                ctfi_kw_set.add((1, st_trig_fn2kw[sv]))

    print(f"  [Tier-1 CTFI] Covers {len(ctfi_descs)} symbols via {len(ctfi_kw_set)} keywords")

    resolved_steam = (
        set(iat_descs)
        | set(str_descs)
        | set(ctfi_descs)
        | {f"kCompoundEffSlots[{i}]" for i in range(8)}
    )

    # CalcMod 120-slot table AND ProvCalc36 36-slot table!
    st_cm_tbl = syms["RVA_CalcMod_SlotTable120"][0]
    cm_slot_by_fn, cm_slot_fns = {}, []
    for idx in range(120):
        fn = st.read_u64_rdata(st_cm_tbl + idx * 8) - st.ib
        cm_slot_by_fn[fn] = idx
        cm_slot_fns.append(fn)

    st_pc36_tbl = syms["RVA_Tbl_ProvCalc36"][0]
    pc36_slot_by_fn, pc36_slot_fns = {}, []
    for idx in range(36):
        fn = st.read_u64_rdata(st_pc36_tbl + idx * 8) - st.ib
        pc36_slot_by_fn[fn] = idx
        pc36_slot_fns.append(fn)

    calcmod_slot_descs = {}
    provcalc36_slot_descs = {}
    for nm in sym_order:
        if nm in resolved_steam:
            continue
        sv = syms[nm][0]
        if sv in cm_slot_by_fn:
            calcmod_slot_descs[nm] = cm_slot_by_fn[sv]
            resolved_steam.add(nm)
        elif sv in pc36_slot_by_fn:
            provcalc36_slot_descs[nm] = pc36_slot_by_fn[sv]
            resolved_steam.add(nm)

    # Reverse .rdata / .data pointer slots
    rev_rdata_descs, rev_data_descs = {}, {}
    for nm in sym_order:
        if nm in resolved_steam:
            continue
        if nm.endswith(".slot"):
            rev_rdata_descs[nm] = (nm[:-5] + ".fn", 0)
            resolved_steam.add(nm)
        elif nm.startswith("RVA_GfxDX9_"):
            rev_data_descs[nm] = "RVA_Fn_" + nm[4:]
            resolved_steam.add(nm)

    vhook_slot_map = {syms[nm][0]: nm for nm in sym_order if nm.endswith(".slot")}
    vtbl_from_slot_descs = {}
    for nm in sym_order:
        if nm in resolved_steam or not nm.startswith("RVA_Vtbl_"):
            continue
        sv = syms[nm][0]
        for off in (0x78, 0x30):
            if (sv + off) in vhook_slot_map:
                vtbl_from_slot_descs[nm] = (vhook_slot_map[sv + off], -off)
                resolved_steam.add(nm)
                break

    # Required parent functions: factories, UpdateGovName, CInGameIdler helpers for OFF_Idler_*
    FN_IDLER_IDLE      = syms["kHookInGameIdle"][0]   # 0x8137C0
    FN_IDLER_AUTOSAVE  = 0x81E280                     # CInGameIdler::CheckAutosave (PendingAutoSave/PendingSaveSync)
    FN_IDLER_DTOR_BASE = 0x6EA1C0                     # CEU4Idler::~CEU4Idler (PopupCount/DialogCount)
    needed_parents = {
        FN_CREATE_EFFECT, FN_CREATE_TRIGGER, 0x316430,
        FN_IDLER_IDLE, FN_IDLER_AUTOSAVE, FN_IDLER_DTOR_BASE,
    }

    # Author OFF_Idler_* struct-offset descriptors from Steam disassembly ONLY!
    # Target (parent_fn, steam_insn_rva) pairs verified on Steam 1.37.5.0:
    idler_sites = {
        "OFF_Idler_PopupCount":      (FN_IDLER_DTOR_BASE, 0x6EA323),
        "OFF_Idler_DialogCount":     (FN_IDLER_DTOR_BASE, 0x6EA369),
        "OFF_Idler_DeltaTime":       (FN_IDLER_IDLE,      0x813E75),
        "OFF_Idler_App":             (FN_IDLER_IDLE,      0x813C48),
        "OFF_Idler_PopupMgr":        (FN_IDLER_IDLE,      0x813C8B),
        "OFF_Idler_PendingAutoSave": (FN_IDLER_AUTOSAVE,  0x81E345),
        "OFF_Idler_PendingSaveSync": (FN_IDLER_AUTOSAVE,  0x81E45C),
        "OFF_Idler_GfxContext":      (FN_IDLER_IDLE,      0x814DF5),
        "OFF_Idler_LobbyChat":       (FN_IDLER_IDLE,      0x8142CC),
        "OFF_Idler_MenuConsole":     (FN_IDLER_IDLE,      0x8164AC),
        "OFF_Idler_ShownEventsBeg":  (FN_IDLER_IDLE,      0x8141D7),
    }
    struct_off_descs = {} # off_nm -> (parent_fn_rva, pat, msk, insn_delta)
    for off_nm, exp_val in idler_offs:
        pr, ir = idler_sites[off_nm]
        p_beg, p_end = st.lookup_fn(pr)
        insns = list(md.disasm(st.t_buf[p_beg - st.t_va : p_end - st.t_va], st.ib + p_beg))
        idx_ir = next(i for i, x in enumerate(insns) if x.address - st.ib == ir)
        # Verify Steam instruction actually has disp == exp_val
        assert any(op.type == 3 and op.mem.disp == exp_val for op in insns[idx_ir].operands), \
            f"Steam sanity check failed for {off_nm} at 0x{ir:X}"
        found = None
        for back_i in (0, 1, 2, 3, 4, 5):
            if idx_ir - back_i < 0:
                continue
            s_rva = insns[idx_ir - back_i].address - st.ib
            delta = ir - s_rva
            max_avail = p_end - s_rva
            for mb in (delta + 16, delta + 24, delta + 36, delta + 52):
                eff_mb = min(mb, max_avail)
                if eff_mb <= delta + 4:
                    continue
                pat, msk = make_masked_aob(
                    st, s_rva, max_bytes=eff_mb, max_ins=back_i + 12,
                    mask_stack=True, mask_struct_disp=True
                )
                if s_rva + len(pat) > p_end:
                    # Trim to instructions strictly inside [s_rva, p_end)
                    trim = 0
                    for ins in md.disasm(st.t_buf[s_rva - st.t_va : p_end - st.t_va], st.ib + s_rva):
                        if trim + ins.size > len(pat):
                            break
                        trim += ins.size
                    pat, msk = pat[:trim], msk[:trim]
                if len(pat) <= delta + 4:
                    continue
                sh = scan_scoped_aob(st, pr, pat, msk)
                if len(sh) == 1 and sh[0] == s_rva:
                    found = (pr, pat, msk, delta)
                    break
            if found:
                break
        assert found is not None, f"Failed to author StructOff descriptor for {off_nm}"
        struct_off_descs[off_nm] = found

    # Mid-function sites
    mid_site_descs = {}
    for nm in sym_order:
        if nm in resolved_steam:
            continue
        sv = syms[nm][0]
        if not st.is_text(sv):
            continue
        p = st.lookup_fn(sv)
        if p and p[0] != sv:
            needed_parents.add(p[0])
            found = None
            for mb in (16, 24, 32, 48):
                pat, msk = make_masked_aob(st, sv, max_bytes=mb, max_ins=10, mask_stack=False)
                sh = scan_scoped_aob(st, p[0], pat, msk)
                if len(sh) == 1 and sh[0] == sv:
                    found = (p[0], pat, msk)
                    break
            assert found is not None, f"Failed to author mid-site AOB for {nm} @ 0x{sv:X}"
            mid_site_descs[nm] = found
            resolved_steam.add(nm)

    # Reverse .rdata lookup for remaining RVA_Vtbl_Trig* whose slot[6] (+0x30) is unique in .rdata
    rev_vtbl_by_fn30 = {}
    for nm in sym_order:
        if nm in resolved_steam or not nm.startswith("RVA_Vtbl_Trig"):
            continue
        sv = syms[nm][0]
        fn30 = st.read_u64_rdata(sv + 0x30) - st.ib
        if st.is_text(fn30) and len(st.find_qword_in_section(".rdata", st.ib + fn30)) == 1:
            rev_vtbl_by_fn30[nm] = fn30
            resolved_steam.add(nm)
            needed_parents.add(fn30)

    # Build RIP-rel index across known functions + CalcMod120 + ProvCalc36 + CreateTrigByName (0xB89F60)
    known_fn_rvas = set(
        syms[nm][0]
        for nm in sym_order
        if st.is_text(syms[nm][0]) and (st.lookup_fn(syms[nm][0]) and st.lookup_fn(syms[nm][0])[0] == syms[nm][0])
    )
    known_fn_rvas.update(cm_slot_fns)
    known_fn_rvas.update(pc36_slot_fns)
    known_fn_rvas.update(needed_parents)
    known_fn_rvas.add(0xB89F60)

    st_rip_refs = defaultdict(list)
    for fn_rva in sorted(known_fn_rvas):
        p = st.lookup_fn(fn_rva)
        if not p or p[0] != fn_rva:
            continue
        beg, end = p
        for ins in md.disasm(st.t_buf[beg - st.t_va : end - st.t_va], st.ib + beg):
            if ins.disp_offset > 0 and any(op.type == 3 and op.mem.base == 41 for op in ins.operands):
                st_rip_refs[(ins.address + ins.size + ins.disp) - st.ib].append((beg, ins.address - st.ib))

    def find_any_parent_xref(target_rva):
        t_va, t_buf = st.t_va, st.t_buf
        for pos in range(2, len(t_buf) - 5):
            if (t_buf[pos] & 0xC7) == 0x05 and t_buf[pos - 1] in (
                0x8D, 0x8B, 0x89, 0x8A, 0x88, 0x3B, 0x39, 0x38, 0x80, 0x83,
                0xC6, 0xC7, 0xFF, 0x10, 0x11, 0x2E, 0x2F, 0x58, 0x59, 0x5C, 0x5E, 0x63
            ):
                if t_va + pos + 5 + struct.unpack_from("<i", t_buf, pos + 1)[0] == target_rva:
                    p = st.lookup_fn(t_va + pos - 2)
                    if p:
                        for back in (2, 1, 3, 4):
                            s0 = pos - back
                            il = list(md.disasm(t_buf[s0 : s0 + 15], st.ib + t_va + s0, count=1))
                            if il and il[0].size == (pos + 5 - s0) and il[0].disp_offset == (pos + 1 - s0):
                                if any(op.type == 3 and op.mem.base == 41 for op in il[0].operands):
                                    return p[0], t_va + s0
        return None, None

    rip_extract_descs = {}
    for nm in sym_order:
        if nm in resolved_steam:
            continue
        sv = syms[nm][0]
        if st.is_text(sv):
            continue
        refs = st_rip_refs.get(sv, [])
        if not refs:
            pr, ir = find_any_parent_xref(sv)
            if pr:
                refs = [(pr, ir)]
        for pr, ir in refs:
            found_sig = None
            for mb in (18, 28, 40, 56):
                pat, msk = make_masked_aob(st, ir, max_bytes=mb, max_ins=12, mask_stack=True)
                sh = scan_scoped_aob(st, pr, pat, msk)
                if len(sh) == 1 and sh[0] == ir:
                    found_sig = (pr, pat, msk, 0)
                    break
            if not found_sig:
                p_beg, p_end = st.lookup_fn(pr)
                insns = list(md.disasm(st.t_buf[p_beg - st.t_va : p_end - st.t_va], st.ib + p_beg))
                idx_ir = next((i for i, x in enumerate(insns) if x.address - st.ib == ir), None)
                if idx_ir is not None:
                    for back_i in range(1, 11):
                        if idx_ir - back_i < 0:
                            break
                        s_rva = insns[idx_ir - back_i].address - st.ib
                        delta = ir - s_rva
                        pat, msk = make_masked_aob(
                            st, s_rva, max_bytes=delta + 24, max_ins=back_i + 8, mask_stack=True
                        )
                        sh = scan_scoped_aob(st, pr, pat, msk)
                        if len(sh) == 1 and sh[0] == s_rva:
                            found_sig = (pr, pat, msk, delta)
                            break
            if found_sig:
                rip_extract_descs[nm] = found_sig
                needed_parents.add(pr)
                resolved_steam.add(nm)
                break
        assert nm in resolved_steam, f"Failed to author RIP-rel descriptor for {nm} @ 0x{sv:X}"

    # Derive RVA_Fn_Trig* from non-CTFI trigger VTables
    vtbl_deref_descs = {}
    non_ctfi_vtbl_by_fn = {}
    for nm in sym_order:
        if nm.startswith("RVA_Vtbl_Trig") and nm in rip_extract_descs:
            sv = syms[nm][0]
            fn30 = st.read_u64_rdata(sv + 0x30) - st.ib
            non_ctfi_vtbl_by_fn[fn30] = (nm, 0x30)
    for nm in sym_order:
        if nm not in resolved_steam and syms[nm][0] in non_ctfi_vtbl_by_fn:
            vtbl_deref_descs[nm] = non_ctfi_vtbl_by_fn[syms[nm][0]]
            resolved_steam.add(nm)

    # Collect all remaining text function RVAs needing resolution
    rem_fn_rvas = set(needed_parents)
    for nm in sym_order:
        sv = syms[nm][0]
        if nm not in resolved_steam and st.is_text(sv):
            rem_fn_rvas.add(sv)
    ctfi_fn_rvas = {syms[nm][0] for nm in ctfi_descs if st.is_text(syms[nm][0])}
    cm_fn_rvas   = set(cm_slot_fns)
    pc36_fn_rvas = set(pc36_slot_fns)
    vd_fn_rvas   = {syms[nm][0] for nm in vtbl_deref_descs}
    rem_fn_rvas -= (ctfi_fn_rvas | cm_fn_rvas | pc36_fn_rvas | vd_fn_rvas)

    # Call-Graph extraction
    all_fn_pool = known_fn_rvas | rem_fn_rvas
    st_callers = defaultdict(list)
    for fn_rva in sorted(all_fn_pool):
        p = st.lookup_fn(fn_rva)
        if not p or p[0] != fn_rva:
            continue
        beg, end = p
        insns = list(md.disasm(st.t_buf[beg - st.t_va : end - st.t_va], st.ib + beg))
        for idx_i, ins in enumerate(insns):
            if ins.mnemonic == "call" and ins.operands and ins.operands[0].type == 2:
                callee = ins.operands[0].imm - st.ib
                if callee in rem_fn_rvas and callee != beg:
                    st_callers[callee].append((beg, idx_i, insns))

    call_graph_descs = {}
    cg_parent = {}

    def creates_cycle(parent, child):
        cur = parent
        while cur in cg_parent:
            cur = cg_parent[cur]
            if cur == child:
                return True
        return False

    top_roots = {
        FN_CREATE_EFFECT, FN_CREATE_TRIGGER, 0xB89F60, 0x758430, 0x75BBE0, 0x75D690, 0x75E260,
        0x2F36C0, 0x769EA0, 0x93D130, 0x93FE30, 0x9F9500, 0x327DC0, 0x10A59A0,
        0x12DB0C0, 0x187AD0, 0x3AE8F0, 0x3E0C30, 0x8EA1E0,
        FN_IDLER_IDLE, FN_IDLER_AUTOSAVE, FN_IDLER_DTOR_BASE, 0x14C2D00,
    }
    for callee in sorted(rem_fn_rvas):
        if callee in top_roots:
            continue
        cands = sorted(
            st_callers.get(callee, []),
            key=lambda x: (
                0 if (x[0] in ctfi_fn_rvas or x[0] in cm_fn_rvas or x[0] in pc36_fn_rvas or x[0] in top_roots) else 1,
                x[0],
            ),
        )
        for pr, idx_i, insns in cands:
            if creates_cycle(pr, callee):
                continue
            call_ir = insns[idx_i].address - st.ib
            found = None
            for back_i in (1, 2, 0, 3, 4):
                if idx_i - back_i < 0:
                    continue
                s_rva = insns[idx_i - back_i].address - st.ib
                delta = call_ir - s_rva
                for mb in (delta + 14, delta + 24, delta + 36):
                    pat, msk = make_masked_aob(st, s_rva, max_bytes=mb, max_ins=back_i + 8, mask_stack=True)
                    sh = scan_scoped_aob(st, pr, pat, msk)
                    if len(sh) == 1 and sh[0] == s_rva:
                        found = (pr, pat, msk, delta, 0, 1)
                        break
                if found:
                    break
            if not found and idx_i >= 1:
                s_rva = insns[idx_i - 1].address - st.ib
                delta = call_ir - s_rva
                pat, msk = make_masked_aob(st, s_rva, max_bytes=delta + 20, max_ins=6, mask_stack=True)
                sh = scan_scoped_aob(st, pr, pat, msk)
                if s_rva in sh and len(sh) <= 6:
                    found = (pr, pat, msk, delta, sh.index(s_rva), len(sh))
            if found:
                call_graph_descs[callee] = found
                cg_parent[callee] = pr
                break

    # .pdata bucket index on Steam for authoring unique AOBs
    st_bkt = defaultdict(list)
    for r in st.p_starts:
        off = r - st.t_va
        if 0 <= off <= len(st.t_buf) - 2:
            st_bkt[st.t_buf[off] | (st.t_buf[off + 1] << 8)].append(r)

    def count_hits_steam(fn_rva, pat, msk):
        if fn_rva in st.p_start_set and len(pat) >= 2 and msk[0] and msk[1]:
            return [
                r
                for r in st_bkt[pat[0] | (pat[1] << 8)]
                if match_aob_at(st.t_buf, r - st.t_va, pat, msk)
            ]
        bs, bl = best_anchor(pat, msk)
        if bl == 0:
            return []
        anc = pat[bs : bs + bl]
        pos = 0
        out = []
        while True:
            idx = st.t_buf.find(anc, pos)
            if idx == -1:
                break
            c = idx - bs
            if match_aob_at(st.t_buf, c, pat, msk):
                out.append(st.t_va + c)
            pos = idx + 1
        return out

    root_aob_rvas = rem_fn_rvas - set(call_graph_descs.keys())
    for pr, *_ in (
        list(call_graph_descs.values())
        + list(rip_extract_descs.values())
        + list(mid_site_descs.values())
        + list(struct_off_descs.values())
    ):
        if (
            pr not in ctfi_fn_rvas
            and pr not in cm_fn_rvas
            and pr not in pc36_fn_rvas
            and pr not in call_graph_descs
            and pr not in vd_fn_rvas
        ):
            root_aob_rvas.add(pr)

    struct_off_parents = {pr for pr, *_ in struct_off_descs.values()}

    def author_aob(fn_rva, mask_struct_disp=False):
        p = st.lookup_fn(fn_rva)
        fn_size = (p[1] - p[0]) if (p and p[0] == fn_rva) else 64
        for mb in (32, 48, 64, 96):
            pat, msk = make_masked_aob(
                st, fn_rva, max_bytes=min(mb, max(24, fn_size)), max_ins=26,
                mask_stack=True, mask_struct_disp=mask_struct_disp
            )
            sh = count_hits_steam(fn_rva, pat, msk)
            if len(sh) == 1 and sh[0] == fn_rva:
                return ("entry", pat, msk)
        if p and p[0] == fn_rva and fn_size >= 128:
            beg, end = p
            insns = list(md.disasm(st.t_buf[beg - st.t_va : end - st.t_va], st.ib + beg))
            for idx_i in range(12, max(13, len(insns) - 8), 4):
                ir = insns[idx_i].address - st.ib
                if ir + 40 > end:
                    break
                pat, msk = make_masked_aob(
                    st, ir, max_bytes=36, max_ins=10,
                    mask_stack=True, mask_struct_disp=mask_struct_disp
                )
                bs, bl = best_anchor(pat, msk)
                if bl < 6:
                    continue
                anc = pat[bs : bs + bl]
                pos = 0
                bhits = []
                while True:
                    idx = st.t_buf.find(anc, pos)
                    if idx == -1:
                        break
                    c = idx - bs
                    if match_aob_at(st.t_buf, c, pat, msk):
                        bhits.append(st.t_va + c)
                        if len(bhits) > 1:
                            break
                    pos = idx + 1
                if len(bhits) == 1 and bhits[0] == ir:
                    return ("body", pat, msk)
        return None

    aob_descs = {}
    fallback_aob_descs = {}
    for fn_rva in sorted(root_aob_rvas):
        sig = author_aob(fn_rva, mask_struct_disp=(fn_rva in struct_off_parents))
        if sig:
            aob_descs[fn_rva] = sig
        else:
            # Find a caller in .text (either E8 call OR RIP-rel LEA for thread/callback entrypoints!)
            t_va, t_buf = st.t_va, st.t_buf
            found_via_caller = False
            for j in range(len(t_buf) - 5):
                if t_buf[j] == 0xE8 and t_va + j + 5 + struct.unpack_from("<i", t_buf, j + 1)[0] == fn_rva:
                    cp = st.lookup_fn(t_va + j)
                    if cp and cp[0] != fn_rva and (cp[1] - cp[0]) >= 48:
                        csig = author_aob(cp[0])
                        if csig:
                            insns = list(md.disasm(t_buf[cp[0] - t_va : cp[1] - t_va], st.ib + cp[0]))
                            idx_i = next((i for i, x in enumerate(insns) if x.address - st.ib == t_va + j), None)
                            if idx_i is not None and idx_i >= 1:
                                s_rva = insns[idx_i - 1].address - st.ib
                                delta = (t_va + j) - s_rva
                                spat, smsk = make_masked_aob(st, s_rva, max_bytes=delta + 20, max_ins=8, mask_stack=True)
                                if len(scan_scoped_aob(st, cp[0], spat, smsk)) == 1:
                                    aob_descs[cp[0]] = csig
                                    call_graph_descs[fn_rva] = (cp[0], spat, smsk, delta, 0, 1)
                                    found_via_caller = True
                                    break
            if not found_via_caller:
                # Try RIP-rel LEA reference (e.g., kHookThreadPoolWorker passed as callback to CreateThread / _beginthreadex!)
                pr, ir = find_any_parent_xref(fn_rva)
                if pr:
                    csig = author_aob(pr)
                    if csig:
                        p_beg, p_end = st.lookup_fn(pr)
                        insns = list(md.disasm(t_buf[p_beg - t_va : p_end - t_va], st.ib + p_beg))
                        idx_ir = next((i for i, x in enumerate(insns) if x.address - st.ib == ir), None)
                        if idx_ir is not None:
                            for back_i in range(0, 6):
                                if idx_ir - back_i < 0:
                                    break
                                s_rva = insns[idx_ir - back_i].address - st.ib
                                delta = ir - s_rva
                                spat, smsk = make_masked_aob(st, s_rva, max_bytes=delta + 24, max_ins=back_i + 8, mask_stack=True)
                                if len(scan_scoped_aob(st, pr, spat, smsk)) == 1:
                                    aob_descs[pr] = csig
                                    # Find symbol(s) bound to fn_rva and emit as rip_extract_descs!
                                    for nm in sym_order:
                                        if syms[nm][0] == fn_rva and nm not in resolved_steam:
                                            rip_extract_descs[nm] = (pr, spat, smsk, delta)
                                            resolved_steam.add(nm)
                                    found_via_caller = True
                                    break
            assert found_via_caller, f"Failed to author root AOB or caller/LEA ref for fn 0x{fn_rva:X}"

    for fn_rva in sorted(call_graph_descs.keys()):
        sig = author_aob(fn_rva)
        if sig:
            fallback_aob_descs[fn_rva] = sig

    # Assign compact FnNodeId indices for every function RVA referenced in the graph
    all_fn_nodes = set(aob_descs.keys()) | set(call_graph_descs.keys()) | set(rev_vtbl_by_fn30.values())
    all_fn_nodes.add(FN_CREATE_EFFECT)
    all_fn_nodes.add(FN_CREATE_TRIGGER)
    for pr, *_ in list(call_graph_descs.values()) + list(rip_extract_descs.values()) + list(mid_site_descs.values()) + list(struct_off_descs.values()):
        all_fn_nodes.add(pr)
    for nm in sym_order:
        sv = syms[nm][0]
        if st.is_text(sv) and (nm not in resolved_steam or sv in all_fn_nodes or nm in ctfi_descs or nm in vtbl_deref_descs):
            all_fn_nodes.add(sv)
    fn_node_list = sorted(all_fn_nodes)
    fn_to_id = {rva: i for i, rva in enumerate(fn_node_list)}

    # Pack all patterns into flat deduplicated byte + mask blobs!
    pat_blob = bytearray()
    msk_blob = bytearray()
    blob_cache = {}

    def intern_pat(pat: bytes, msk: bytes):
        key = (pat, msk)
        if key in blob_cache:
            return blob_cache[key]
        off = len(pat_blob)
        assert len(pat) == len(msk) and len(pat) <= 255
        pat_blob.extend(pat)
        msk_blob.extend(msk)
        blob_cache[key] = (off, len(pat))
        return (off, len(pat))

    # Build tables for C++ emission
    ctfi_kw_list = sorted(ctfi_kw_set)
    ctfi_kw_to_id = {k: i for i, k in enumerate(ctfi_kw_list)}

    # Prepare rows
    root_entry_rows = []
    root_body_rows = []
    for fn_rva, (mode, pat, msk) in sorted(aob_descs.items()):
        boff, blen = intern_pat(pat, msk)
        if mode == "entry":
            root_entry_rows.append((fn_to_id[fn_rva], boff, blen))
        else:
            root_body_rows.append((fn_to_id[fn_rva], boff, blen))

    fallback_rows = []
    for fn_rva, (mode, pat, msk) in sorted(fallback_aob_descs.items()):
        boff, blen = intern_pat(pat, msk)
        fallback_rows.append((fn_to_id[fn_rva], 1 if mode == "body" else 0, boff, blen))

    cg_rows = []
    for child_rva, (pr, pat, msk, delta, ord_i, exp_cnt) in sorted(call_graph_descs.items()):
        boff, blen = intern_pat(pat, msk)
        cg_rows.append((fn_to_id[child_rva], fn_to_id[pr], boff, blen, delta, ord_i, exp_cnt))

    rip_rows = []
    for nm, (pr, pat, msk, delta) in sorted(rip_extract_descs.items(), key=lambda x: sym_to_id[x[0]]):
        boff, blen = intern_pat(pat, msk)
        rip_rows.append((sym_to_id[nm], fn_to_id[pr], boff, blen, delta))

    mid_rows = []
    for nm, (pr, pat, msk) in sorted(mid_site_descs.items(), key=lambda x: sym_to_id[x[0]]):
        boff, blen = intern_pat(pat, msk)
        mid_rows.append((sym_to_id[nm], fn_to_id[pr], boff, blen))

    struct_off_rows = []
    for off_nm, (pr, pat, msk, delta) in sorted(struct_off_descs.items(), key=lambda x: off_to_id[x[0]]):
        boff, blen = intern_pat(pat, msk)
        struct_off_rows.append((off_to_id[off_nm], fn_to_id[pr], boff, blen, delta))

    # CalcMod120 & ProvCalc36 table bindings (both FnNodeId and SymId!)
    cm_binds = []
    for sidx, fn_rva in enumerate(cm_slot_fns):
        f_id = fn_to_id.get(fn_rva, 0xFFFF)
        sym_ids = [sym_to_id[nm] for nm, idx in calcmod_slot_descs.items() if idx == sidx]
        if f_id != 0xFFFF or sym_ids:
            if not sym_ids:
                cm_binds.append((sidx, f_id, 0xFFFF))
            else:
                for sid in sym_ids:
                    cm_binds.append((sidx, f_id, sid))

    pc36_binds = []
    for sidx, fn_rva in enumerate(pc36_slot_fns):
        f_id = fn_to_id.get(fn_rva, 0xFFFF)
        sym_ids = [sym_to_id[nm] for nm, idx in provcalc36_slot_descs.items() if idx == sidx]
        if f_id != 0xFFFF or sym_ids:
            if not sym_ids:
                pc36_binds.append((sidx, f_id, 0xFFFF))
            else:
                for sid in sym_ids:
                    pc36_binds.append((sidx, f_id, sid))

    # FnNode -> SymId bindings (for every text symbol resolved via FnNode graph)
    fn_to_sym_rows = []
    for nm in sym_order:
        if nm in ctfi_descs or nm in calcmod_slot_descs or nm in provcalc36_slot_descs or nm in mid_site_descs or nm in rip_extract_descs or nm in vtbl_deref_descs:
            continue
        sv = syms[nm][0]
        if st.is_text(sv) and sv in fn_to_id:
            fn_to_sym_rows.append((fn_to_id[sv], sym_to_id[nm]))

    # Compute deterministic table hash over ALL descriptor tables & metadata for RvaDiskCache
    hash_parts = [
        bytes(pat_blob),
        bytes(msk_blob),
        ("\n".join(sym_order)).encode("utf-8"),
        ("\n".join(x[0] for x in idler_offs)).encode("utf-8"),
        repr(sorted(iat_descs.items())).encode("utf-8"),
        repr(sorted(str_descs.items())).encode("utf-8"),
        repr(ctfi_kw_list).encode("utf-8"),
        repr(sorted(ctfi_descs.items())).encode("utf-8"),
        repr(root_entry_rows).encode("utf-8"),
        repr(root_body_rows).encode("utf-8"),
        repr(fallback_rows).encode("utf-8"),
        repr(cm_binds).encode("utf-8"),
        repr(pc36_binds).encode("utf-8"),
        repr(cg_rows).encode("utf-8"),
        repr(fn_to_sym_rows).encode("utf-8"),
        repr(rip_rows).encode("utf-8"),
        repr(sorted(vtbl_deref_descs.items())).encode("utf-8"),
        repr(mid_rows).encode("utf-8"),
        repr(sorted(rev_rdata_descs.items())).encode("utf-8"),
        repr(sorted(rev_vtbl_by_fn30.items())).encode("utf-8"),
        repr(sorted(rev_data_descs.items())).encode("utf-8"),
        repr(sorted(vtbl_from_slot_descs.items())).encode("utf-8"),
        repr(struct_off_rows).encode("utf-8"),
    ]
    table_hash = fnv1a64(b"|".join(hash_parts))

    def c_str(b: bytes) -> str:
        out = []
        for ch in b:
            if ch == 0:
                continue
            elif ch == ord("\\"):
                out.append("\\\\")
            elif ch == ord('"'):
                out.append('\\"')
            else:
                out.append(chr(ch))
        return '"' + "".join(out) + '"'

    def c_enum_name(sym_nm: str) -> str:
        return "SYM_" + re.sub(r"[^A-Za-z0-9_]", "_", sym_nm)

    def fmt_u8_array(name: str, data: bytes) -> str:
        lines = [f"static constexpr uint8_t {name}[{len(data)}] = {{"]
        for i in range(0, len(data), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
        return "\n".join(lines)

    out_lines = []
    out_lines.append("// AUTO-GENERATED by tools/gen_sig_descriptors.py — DO NOT EDIT BY HAND!")
    out_lines.append("// Authored strictly from Steam 1.37.5.0 eu4.exe + eu4_rvas.h + eu4_rvas_steam.inl (ZERO GOG reads!).")
    out_lines.append("#pragma once")
    out_lines.append("#include <cstdint>")
    out_lines.append("#include <cstddef>")
    out_lines.append("")
    out_lines.append("namespace eu4_sigs_tbl {")
    out_lines.append("")
    out_lines.append(f"constexpr uint64_t kSigTableHash   = 0x{table_hash:016X}ULL;")
    out_lines.append(f"constexpr uint32_t kSymCount       = {len(sym_order)}u;")
    out_lines.append(f"constexpr uint32_t kOffCount       = {len(idler_offs)}u;")
    out_lines.append(f"constexpr uint32_t kFnNodeCount    = {len(fn_node_list)}u;")
    out_lines.append(f"constexpr uint16_t kNoId           = 0xFFFFu;")
    out_lines.append(f"constexpr uint16_t kFnCreateEffect  = {fn_to_id[FN_CREATE_EFFECT]}u;")
    out_lines.append(f"constexpr uint16_t kFnCreateTrigger = {fn_to_id[FN_CREATE_TRIGGER]}u;")
    out_lines.append("")

    # SymId enum
    out_lines.append("enum SymId : uint16_t {")
    for i, nm in enumerate(sym_order):
        out_lines.append(f"    {c_enum_name(nm)} = {i},")
    out_lines.append("};")
    out_lines.append("")

    # OffId enum
    out_lines.append("enum OffId : uint16_t {")
    for i, (nm, _) in enumerate(idler_offs):
        out_lines.append(f"    OID_{nm} = {i},")
    out_lines.append("};")
    out_lines.append("")

    # Symbol names & HookSpec/VTable metadata
    out_lines.append(f"static constexpr const char* kSymNames[{len(sym_order)}] = {{")
    for nm in sym_order:
        out_lines.append(f'    "{nm}",')
    out_lines.append("};")
    out_lines.append("")
    out_lines.append(f"static constexpr const char* kOffNames[{len(idler_offs)}] = {{")
    for nm, _ in idler_offs:
        out_lines.append(f'    "{nm}",')
    out_lines.append("};")
    out_lines.append("")

    # Pattern & Mask blobs
    out_lines.append(fmt_u8_array("kPatBlob", bytes(pat_blob)))
    out_lines.append("")
    out_lines.append(fmt_u8_array("kMaskBlob", bytes(msk_blob)))
    out_lines.append("")

    # Descriptor structs
    out_lines.append("struct IatDesc       { uint16_t sym_id; const char* dll; const char* fn; };")
    out_lines.append("struct StrDesc       { uint16_t sym_id; const char* str; uint16_t len_with_nul; };")
    out_lines.append("struct CtfiKwDesc    { uint8_t is_trig; uint8_t occ; const char* keyword; };")
    out_lines.append("struct CtfiSymDesc   { uint16_t sym_id; uint16_t kw_idx; uint16_t vtbl_off; uint8_t deref_fn; uint16_t bind_fn; };")
    out_lines.append("struct AobDesc       { uint16_t fn_id; uint32_t blob_off; uint16_t len; };")
    out_lines.append("struct FallbackDesc  { uint16_t fn_id; uint8_t is_body; uint32_t blob_off; uint16_t len; };")
    out_lines.append("struct CallGraphDesc { uint16_t child_fn; uint16_t parent_fn; uint32_t blob_off; uint16_t len; uint8_t delta; uint8_t ord; uint8_t exp_cnt; };")
    out_lines.append("struct RipRelDesc    { uint16_t sym_id; uint16_t parent_fn; uint32_t blob_off; uint16_t len; uint8_t delta; };")
    out_lines.append("struct MidSiteDesc   { uint16_t sym_id; uint16_t parent_fn; uint32_t blob_off; uint16_t len; };")
    out_lines.append("struct StructOffDesc { uint16_t off_id; uint16_t parent_fn; uint32_t blob_off; uint16_t len; uint8_t delta; };")
    out_lines.append("struct TblBindDesc   { uint16_t slot_idx; uint16_t fn_id; uint16_t sym_id; };")
    out_lines.append("struct FnSymBind     { uint16_t fn_id; uint16_t sym_id; };")
    out_lines.append("struct VtblDerefDesc { uint16_t sym_id; uint16_t vtbl_sym; uint16_t off; uint16_t bind_fn; };")
    out_lines.append("struct RevPtrDesc    { uint16_t sym_id; uint16_t ref_id; int16_t delta; };")
    out_lines.append("")

    # Emit Tier-0 IAT
    out_lines.append(f"static constexpr IatDesc kIatDescs[{len(iat_descs)}] = {{")
    for nm, (dll, fn_nm) in sorted(iat_descs.items(), key=lambda x: sym_to_id[x[0]]):
        out_lines.append(f'    {{ {c_enum_name(nm)}, "{dll}", "{fn_nm}" }},')
    out_lines.append("};")
    out_lines.append("")

    # Emit Tier-0 Strings
    out_lines.append(f"static constexpr StrDesc kStrDescs[{len(str_descs)}] = {{")
    for nm, sb in sorted(str_descs.items(), key=lambda x: sym_to_id[x[0]]):
        out_lines.append(f"    {{ {c_enum_name(nm)}, {c_str(sb)}, {len(sb)}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit Tier-1 CTFI keywords & symbol bindings
    out_lines.append(f"static constexpr CtfiKwDesc kCtfiKeywords[{len(ctfi_kw_list)}] = {{")
    for is_t, (kw, occ) in ctfi_kw_list:
        out_lines.append(f'    {{ {is_t}u, {occ}u, "{kw}" }},')
    out_lines.append("};")
    out_lines.append("")

    out_lines.append(f"static constexpr CtfiSymDesc kCtfiSymDescs[{len(ctfi_descs)}] = {{")
    for nm, (is_t, kwo, voff, deref) in sorted(ctfi_descs.items(), key=lambda x: sym_to_id[x[0]]):
        sv = syms[nm][0]
        bind_fn = fn_to_id[sv] if (deref and sv in fn_to_id) else 0xFFFF
        out_lines.append(
            f"    {{ {c_enum_name(nm)}, {ctfi_kw_to_id[(is_t, kwo)]}u, {voff}u, {deref}u, {bind_fn}u }},"
        )
    out_lines.append("};")
    out_lines.append("")

    # Emit Tier-2 Root Entry & Body AOBs
    out_lines.append(f"static constexpr AobDesc kRootEntryAobs[{len(root_entry_rows)}] = {{")
    for fid, boff, blen in root_entry_rows:
        out_lines.append(f"    {{ {fid}u, {boff}u, {blen}u }},")
    out_lines.append("};")
    out_lines.append("")

    if root_body_rows:
        out_lines.append(f"static constexpr AobDesc kRootBodyAobs[{len(root_body_rows)}] = {{")
        for fid, boff, blen in root_body_rows:
            out_lines.append(f"    {{ {fid}u, {boff}u, {blen}u }},")
        out_lines.append("};")
    else:
        out_lines.append("static constexpr AobDesc kRootBodyAobs[1] = {{ 0xFFFFu, 0u, 0u }};")
    out_lines.append(f"constexpr size_t kRootBodyAobCount = {len(root_body_rows)}u;")
    out_lines.append("")

    # Emit Lazy Fallback AOBs
    out_lines.append(f"static constexpr FallbackDesc kFallbackAobs[{len(fallback_rows)}] = {{")
    for fid, is_b, boff, blen in fallback_rows:
        out_lines.append(f"    {{ {fid}u, {is_b}u, {boff}u, {blen}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit CalcMod120 & ProvCalc36 table bindings
    out_lines.append(f"static constexpr TblBindDesc kCalcMod120Binds[{len(cm_binds)}] = {{")
    for sidx, fid, sid in cm_binds:
        out_lines.append(f"    {{ {sidx}u, {fid}u, {sid}u }},")
    out_lines.append("};")
    out_lines.append("")

    out_lines.append(f"static constexpr TblBindDesc kProvCalc36Binds[{len(pc36_binds)}] = {{")
    for sidx, fid, sid in pc36_binds:
        out_lines.append(f"    {{ {sidx}u, {fid}u, {sid}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit Call-Graph descriptors
    out_lines.append(f"static constexpr CallGraphDesc kCallGraphDescs[{len(cg_rows)}] = {{")
    for cid, pid, boff, blen, delta, ord_i, exp_cnt in cg_rows:
        out_lines.append(f"    {{ {cid}u, {pid}u, {boff}u, {blen}u, {delta}u, {ord_i}u, {exp_cnt}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit FnNode -> SymId bindings
    out_lines.append(f"static constexpr FnSymBind kFnToSymBinds[{len(fn_to_sym_rows)}] = {{")
    for fid, sid in fn_to_sym_rows:
        out_lines.append(f"    {{ {fid}u, {sid}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit Scoped RIP-Rel descriptors
    out_lines.append(f"static constexpr RipRelDesc kRipRelDescs[{len(rip_rows)}] = {{")
    for sid, pid, boff, blen, delta in rip_rows:
        out_lines.append(f"    {{ {sid}u, {pid}u, {boff}u, {blen}u, {delta}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit VTable Slot Derefs
    out_lines.append(f"static constexpr VtblDerefDesc kVtblDerefDescs[{max(1, len(vtbl_deref_descs))}] = {{")
    if vtbl_deref_descs:
        for nm, (vnm, off) in sorted(vtbl_deref_descs.items(), key=lambda x: sym_to_id[x[0]]):
            sv = syms[nm][0]
            bf = fn_to_id.get(sv, 0xFFFF)
            out_lines.append(f"    {{ {c_enum_name(nm)}, {c_enum_name(vnm)}, {off}u, {bf}u }},")
    else:
        out_lines.append("    { 0xFFFFu, 0xFFFFu, 0u, 0xFFFFu },")
    out_lines.append("};")
    out_lines.append(f"constexpr size_t kVtblDerefCount = {len(vtbl_deref_descs)}u;")
    out_lines.append("")

    # Emit Mid-Function Site descriptors
    out_lines.append(f"static constexpr MidSiteDesc kMidSiteDescs[{len(mid_rows)}] = {{")
    for sid, pid, boff, blen in mid_rows:
        out_lines.append(f"    {{ {sid}u, {pid}u, {boff}u, {blen}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit Reverse .rdata / .data / Vtbl-from-slot descriptors
    out_lines.append(f"static constexpr RevPtrDesc kRevRdataDescs[{len(rev_rdata_descs)}] = {{")
    for nm, (fn_nm, off) in sorted(rev_rdata_descs.items(), key=lambda x: sym_to_id[x[0]]):
        out_lines.append(f"    {{ {c_enum_name(nm)}, {c_enum_name(fn_nm)}, {off} }},")
    out_lines.append("};")
    out_lines.append("")

    out_lines.append(f"static constexpr RevPtrDesc kRevRdataFromFnDescs[{max(1, len(rev_vtbl_by_fn30))}] = {{")
    if rev_vtbl_by_fn30:
        for nm, fn30 in sorted(rev_vtbl_by_fn30.items(), key=lambda x: sym_to_id[x[0]]):
            out_lines.append(f"    {{ {c_enum_name(nm)}, {fn_to_id[fn30]}u, -0x30 }},")
    else:
        out_lines.append("    { 0xFFFFu, 0xFFFFu, 0 },")
    out_lines.append("};")
    out_lines.append(f"constexpr size_t kRevRdataFromFnCount = {len(rev_vtbl_by_fn30)}u;")
    out_lines.append("")

    out_lines.append(f"static constexpr RevPtrDesc kRevDataDescs[{len(rev_data_descs)}] = {{")
    for nm, fn_nm in sorted(rev_data_descs.items(), key=lambda x: sym_to_id[x[0]]):
        out_lines.append(f"    {{ {c_enum_name(nm)}, {c_enum_name(fn_nm)}, 0 }},")
    out_lines.append("};")
    out_lines.append("")

    out_lines.append(f"static constexpr RevPtrDesc kVtblFromSlotDescs[{max(1, len(vtbl_from_slot_descs))}] = {{")
    if vtbl_from_slot_descs:
        for nm, (sl_nm, off) in sorted(vtbl_from_slot_descs.items(), key=lambda x: sym_to_id[x[0]]):
            out_lines.append(f"    {{ {c_enum_name(nm)}, {c_enum_name(sl_nm)}, {off} }},")
    else:
        out_lines.append("    { 0xFFFFu, 0xFFFFu, 0 },")
    out_lines.append("};")
    out_lines.append(f"constexpr size_t kVtblFromSlotCount = {len(vtbl_from_slot_descs)}u;")
    out_lines.append("")

    # Emit StructOff descriptors (OFF_Idler_*)
    out_lines.append(f"static constexpr StructOffDesc kStructOffDescs[{len(struct_off_rows)}] = {{")
    for oid, pid, boff, blen, delta in struct_off_rows:
        out_lines.append(f"    {{ {oid}u, {pid}u, {boff}u, {blen}u, {delta}u }},")
    out_lines.append("};")
    out_lines.append("")

    # Emit inline C++ binding table that populates eu4::* in-place!
    out_lines.append("// Inline binding helpers populating eu4::* globals in-place.")
    out_lines.append("inline void ApplyAllResolvedToEu4(const sig_engine::PeView& pe,")
    out_lines.append("                                  uint32_t* sym_rvas,")
    out_lines.append("                                  const uint32_t* off_vals,")
    out_lines.append("                                  const uint8_t gov_bytes[5],")
    out_lines.append("                                  uint32_t& out_total_hooks,")
    out_lines.append("                                  uint32_t& out_safe_near_hooks) {")
    out_lines.append("    out_total_hooks = 0;")
    out_lines.append("    out_safe_near_hooks = 0;")
    out_lines.append("    auto apply_hook = [&](eu4::HookSpec& hs, uint16_t sym_id) {")
    out_lines.append("        ++out_total_hooks;")
    out_lines.append("        const uint32_t rva = sym_rvas[sym_id];")
    out_lines.append("        auto zero_hook = [&]() {")
    out_lines.append("            hs.rva = 0;")
    out_lines.append("            hs.len = 0;")
    out_lines.append("            hs.near_len = 0;")
    out_lines.append("            std::memset(hs.prologue, 0, sizeof(hs.prologue));")
    out_lines.append("            sym_rvas[sym_id] = 0;")
    out_lines.append("        };")
    out_lines.append("        if (rva == 0) { zero_hook(); return; }")
    out_lines.append("        const uint8_t* code = pe.RvaToPtr(rva, 24);")
    out_lines.append("        if (!code) code = pe.RvaToPtr(rva, 5);")
    out_lines.append("        if (!code) { zero_hook(); return; }")
    out_lines.append("        const size_t avail = static_cast<size_t>(pe.size_of_image - rva);")
    out_lines.append("        const size_t nl = sig_x64::AutoComputeNearLen(code, avail < 32 ? avail : 32, 5);")
    out_lines.append("        if (nl < 5 || nl > 24 || nl > avail) { zero_hook(); return; }")
    out_lines.append("        hs.rva = rva;")
    out_lines.append("        hs.near_len = nl;")
    out_lines.append("        ++out_safe_near_hooks;")
    out_lines.append("        size_t vlen = hs.len;")
    out_lines.append("        if (vlen < nl) vlen = nl;")
    out_lines.append("        if (vlen > 24) vlen = 24;")
    out_lines.append("        if (vlen > avail) vlen = nl;")
    out_lines.append("        hs.len = vlen;")
    out_lines.append("        std::memcpy(hs.prologue, code, vlen);")
    out_lines.append("    };")

    for nm in sym_order:
        _, kind, cpp_var = syms[nm]
        eid = c_enum_name(nm)
        if kind == "rva":
            out_lines.append(f"    eu4::{cpp_var} = sym_rvas[{eid}];")
        elif kind == "hook":
            out_lines.append(f"    apply_hook(eu4::{cpp_var}, {eid});")
        elif kind == "vhook_slot":
            out_lines.append(f"    eu4::{cpp_var}.slot_rva = sym_rvas[{eid}];")
        elif kind == "vhook_fn":
            out_lines.append(f"    eu4::{cpp_var}.fn_rva = sym_rvas[{eid}];")
        elif kind == "comp_fn":
            out_lines.append(f"    eu4::kCompoundEffFnRva = sym_rvas[{eid}];")
        elif kind.startswith("comp_slot_"):
            idx = int(kind.split("_")[-1])
            out_lines.append(f"    eu4::kCompoundEffSlots[{idx}] = sym_rvas[{eid}];")

    for nm, _ in idler_offs:
        out_lines.append(f"    eu4::{nm} = off_vals[OID_{nm}];")

    out_lines.append("    if (gov_bytes[0] == 0xE8) std::memcpy(eu4::kGovNameLoopBytes, gov_bytes, 5);")
    out_lines.append("    else std::memset(eu4::kGovNameLoopBytes, 0, 5);")
    out_lines.append("}")
    out_lines.append("")
    out_lines.append("} // namespace eu4_sigs_tbl")

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out_lines) + "\n")

    print(f"[gen_sig_descriptors] SUCCESS -> {args.out}")
    print(f"  Symbols={len(sym_order)} | Offsets={len(idler_offs)} | FnNodes={len(fn_node_list)}")
    print(f"  RootEntryAOB={len(root_entry_rows)} | RootBodyAOB={len(root_body_rows)} | FallbackAOB={len(fallback_rows)} (lazy)")
    print(f"  CTFI={len(ctfi_descs)} ({len(ctfi_kw_list)} kw) | CallGraph={len(cg_rows)} | RipRel={len(rip_rows)} | MidSite={len(mid_rows)} | StructOff={len(struct_off_rows)}")
    print(f"  Packed Blob={len(pat_blob)}B pat + {len(msk_blob)}B mask ({(len(pat_blob)+len(msk_blob))/1024:.1f} KB total) | Hash=0x{table_hash:016X}")


if __name__ == "__main__":
    main()
