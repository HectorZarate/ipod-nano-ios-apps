#!/usr/bin/env python3
"""Check that each symbol an app imports is defined by the exact library it binds to.

usage: check_imports.py <dyld_shared_cache_armv6> <app binary>

The cache is the one inside the iOS image the app will run on
(/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6).

The (symbol, library) pairs come from the linked binary (`nm -m`), so a symbol
bound to the wrong library fails even if another library defines it.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path

LC_SYMTAB = 0x2
N_STAB, N_TYPE, N_EXT, N_UNDF = 0xE0, 0x0E, 0x01, 0x0


def cstr(buf, off):
    return buf[off:buf.index(b"\0", off)].decode("ascii", "replace")


def exports_by_image(buf):
    if not buf.startswith(b"dyld_v1"):
        sys.exit("not a dyld shared cache")
    map_off, map_cnt, img_off, img_cnt = struct.unpack_from("<4I", buf, 16)
    maps = [struct.unpack_from("<3Q", buf, map_off + i * 32) for i in range(map_cnt)]

    def file_off(addr):
        for base, size, off in maps:
            if base <= addr < base + size:
                return addr - base + off
        raise ValueError(hex(addr))

    result = {}
    for i in range(img_cnt):
        addr, _mtime, _inode, path_off, _pad = struct.unpack_from("<QQQII", buf, img_off + i * 32)
        head = file_off(addr)
        ncmds = struct.unpack_from("<I", buf, head + 16)[0]
        cmd_off, names = head + 28, set()
        for _ in range(ncmds):
            cmd, size = struct.unpack_from("<II", buf, cmd_off)
            if cmd == LC_SYMTAB:
                symoff, nsyms, stroff, _ = struct.unpack_from("<4I", buf, cmd_off + 8)
                for s in range(nsyms):
                    strx, ntype = struct.unpack_from("<IB", buf, symoff + s * 12)
                    if ntype & N_EXT and not ntype & N_STAB and (ntype & N_TYPE) != N_UNDF:
                        names.add(cstr(buf, stroff + strx))
            cmd_off += size
        result[cstr(buf, path_off)] = names
    return result


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout


def main():
    cache, binary = sys.argv[1:3]
    images = exports_by_image(Path(cache).read_bytes())
    linked = re.findall(r"^\t(/\S+) \(", run("otool", "-L", binary), re.M)
    # `nm -m` shortens library names: libSystem.B.dylib -> libSystem, UIKit -> UIKit
    by_short = {Path(p).name.split(".")[0]: p for p in linked}

    undefined = [l for l in run("nm", "-m", "-u", binary).splitlines() if l.strip()]
    missing = 0
    for line in undefined:
        m = re.search(r"external (?:lazy bound )?(\S+) \(from (\S+)\)", line)
        if not m:
            sys.exit(f"cannot parse nm line: {line!r}")
        sym, lib = m[1], by_short.get(m[2])
        if lib is None:
            sys.exit(f"{sym}: unknown library {m[2]!r} (linked: {linked})")
        if sym not in images.get(lib, ()):
            missing += 1
            where = [p for p, names in images.items() if sym in names]
            print(f"MISSING {sym} in {lib} (defined in: {where or 'nowhere'})")
    if not undefined:
        sys.exit("no imports found: refusing to report success")
    print(f"{len(undefined) - missing}/{len(undefined)} imports are defined by the library they bind to")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
