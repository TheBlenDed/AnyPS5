import argparse
import ctypes
import ctypes.util
import mmap
import os
import struct
import subprocess
import tempfile
from collections import Counter, defaultdict
from pathlib import Path


def load_xxh3():
    configured = os.environ.get("ANYPS5_XXHASH_DLL")
    if configured:
        library_path = str(Path(configured).resolve(strict=True))
    elif os.name == "nt":
        bundled = Path(__file__).resolve().parents[1] / "build-windows" / "precache-tool" / "xxhash.dll"
        library_path = str(bundled) if bundled.is_file() else ctypes.util.find_library("xxhash")
        if not library_path:
            raise OSError("xxhash.dll was not found. Set ANYPS5_XXHASH_DLL to the built x64 xxHash library.")
    else:
        library_path = ctypes.util.find_library("xxhash") or "libxxhash.so.0"
    function = ctypes.CDLL(library_path).XXH3_64bits
    function.argtypes = (ctypes.c_void_p, ctypes.c_size_t)
    function.restype = ctypes.c_uint64
    return function


def code_index(path):
    records = {}
    with path.open("rb") as stream:
        size = os.fstat(stream.fileno()).st_size
        if stream.read(8) != struct.pack("<Q", 0x3145444F4359544B):
            raise ValueError("unsupported code store")
        while header := stream.read(16):
            if len(header) != 16:
                raise ValueError("truncated code record")
            digest, words, compressed = struct.unpack("<QII", header)
            if not words or not compressed or compressed > size - stream.tell():
                raise ValueError("invalid code length")
            stream.seek(compressed, os.SEEK_CUR)
            if digest and records.setdefault(digest, words) != words:
                raise ValueError("inconsistent code length")
    return records


def read_recipe(data, header, header_size):
    end = header + header_size
    registers = header + 32 + struct.unpack_from("<q", data, header + 32)[0]
    specials = header + 40 + struct.unpack_from("<q", data, header + 40)[0]
    count = data[header + 92]
    if not header + 96 <= registers <= end - 8 * count or not header + 96 <= specials <= end - 20:
        return None
    values = dict(struct.iter_unpack("<II", data[registers:registers + 8 * count]))
    required = (0x207, 0x208, 0x209, 0x212, 0x213)
    if not all(key in values for key in required) or values.get(0x20C) != 0 or values.get(0x20D, 1) & 0xff:
        return None
    group = tuple(values[key] for key in required[:3])
    if not all(group) or group[0] * group[1] * group[2] > 1024:
        return None
    scratch = struct.unpack_from("<H", data, header + 84)[0]
    modifier = struct.unpack_from("<I", data, specials + 16)[0]
    return (*group, values[0x212], values[0x213], modifier, scratch)


HEADER_MAGIC = struct.pack("<II", 0x34333231, 24)


def header_offsets(data):
    cursor = 0
    while (header := data.find(HEADER_MAGIC, cursor)) >= 0:
        yield header, None
        cursor = header + len(HEADER_MAGIC)


def shader_record(data, header, code, hash_code):
    if not 0 <= header <= len(data) - 96 or data[header:header + 8] != HEADER_MAGIC:
        return None
    header_size, size = struct.unpack_from("<II", data, header + 64)
    if header_size < 96 or header + header_size > len(data) or size < 48:
        return None
    if code is None:
        code = header + header_size
    if not 0 <= code <= len(data) - size:
        return None
    footer = code + size - 48
    if data[footer:footer + 8] != b"barefoot":
        return None
    version, length, constants, metadata = struct.unpack_from("<4I", data, footer + 16)
    words_size = ((length + 15) & ~15) + constants
    if version != 1 or not length or words_size % 4:
        return None
    if ((words_size + 15) & ~15) + ((metadata + 15) & ~15) != size - 48:
        return None
    payload = data[code:code + words_size]
    return hash_code(payload, words_size), data[header + 90], header_size, payload


def scan(path, index, hash_code, stages, recipes, pairs=None, discovered=None):
    with path.open("rb") as file:
        if not os.fstat(file.fileno()).st_size:
            if pairs:
                raise ValueError("binding map references an empty file")
            return
        with mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
            for header, code in header_offsets(data) if pairs is None else pairs:
                record = shader_record(data, header, code, hash_code)
                if record is None:
                    if pairs is not None:
                        raise ValueError(f"invalid shader binding at header offset {header:#x}")
                    continue
                digest, stage, header_size, payload = record
                words = index.get(digest)
                if words is not None and words != len(payload) // 4:
                    raise ValueError("inconsistent code length")
                if words is None and (discovered is None or stage != 0):
                    continue
                recipe = read_recipe(data, header, header_size) if stage == 0 else None
                if words is None:
                    if recipe is None:
                        continue
                    if discovered.setdefault(digest, payload) != payload:
                        raise ValueError("inconsistent discovered code")
                stages[digest].add(stage)
                if recipe is not None:
                    recipes.add((digest, *recipe))


def compress_discovered_code(code):
    if os.name == "nt":
        try:
            from compression import zstd
        except ImportError:
            pass
        else:
            return zstd.compress(code, level=3)
    return subprocess.run(["zstd", "-q", "-c", f"--stream-size={len(code)}"],
                          input=code, stdout=subprocess.PIPE, check=True).stdout


def write_discovered_store(path, discovered):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as out:
        temp = Path(out.name)
        try:
            out.write(struct.pack("<Q", 0x3145444F4359544B))
            for digest, code in sorted(discovered.items()):
                frame = compress_discovered_code(code)
                out.write(struct.pack("<QII", digest, len(code) // 4, len(frame)))
                out.write(frame)
            out.flush()
            os.fsync(out.fileno())
            out.close()
            os.replace(temp, path)
        finally:
            temp.unlink(missing_ok=True)


def write_recipes(path, recipes, per_program):
    rows = defaultdict(set)
    for digest, x, y, z, rsrc1, rsrc2, mode, scratch in recipes:
        if per_program:
            rsrc1 &= 0xff << 12
            rsrc2 &= (0x1f << 1) | (0x3f << 7) | (0x1ff << 15)
            mode &= 1 << 15
        rows[digest].add((x, y, z, rsrc1, rsrc2, mode, scratch))
    with tempfile.NamedTemporaryFile("w", dir=path.parent, delete=False, encoding="utf-8") as out:
        temp = Path(out.name)
        try:
            print(f"kyty compute recipes {2 if per_program else 1}", file=out)
            for digest, variants in sorted(rows.items()):
                states = [" ".join(map(str, state)) for state in sorted(variants)]
                if per_program:
                    print(f"{digest:016x}", " ; ".join(states), file=out)
                else:
                    for state in states:
                        print(f"{digest:016x}", state, file=out)
            out.flush()
            os.fsync(out.fileno())
            out.close()
            os.replace(temp, path)
        finally:
            temp.unlink(missing_ok=True)
    return sum(map(len, rows.values()))


def main():
    parser = argparse.ArgumentParser(description="Index verified shader creation headers by program hash")
    parser.add_argument("store", type=Path)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bindings", nargs=2, type=Path, action="append", default=[], metavar=("IMAGE", "MAP"),
                        help="read header and code file offsets from verified shader creation arguments (two integers per line)")
    parser.add_argument("--discovered-store", type=Path,
                        help="also catalog compute programs found outside the input store and save their code in a separate store")
    parser.add_argument("--per-program", action="store_true",
                        help="require headers for the whole code store and group static compute states by program")
    args = parser.parse_args()
    if args.per_program and args.discovered_store:
        parser.error("--per-program requires recipes for the input store only")
    inputs = {p.resolve() for p in [args.store, *args.files, *(p for pair in args.bindings for p in pair)]}
    outputs = [p.resolve() for p in [args.output, args.discovered_store] if p is not None]
    if any(p in inputs for p in outputs) or len(set(outputs)) != len(outputs):
        parser.error("each output must be distinct from all other paths")
    hash_code = load_xxh3()
    index = code_index(args.store)
    stages = defaultdict(set)
    recipes = set()
    discovered = {} if args.discovered_store else None
    for path in args.files:
        scan(path, index, hash_code, stages, recipes, discovered=discovered)
    for image, mapping in args.bindings:
        pairs = []
        for row in mapping.read_text(encoding="utf-8").splitlines():
            header, code = row.split()
            pairs.append((int(header, 0), int(code, 0)))
        scan(image, index, hash_code, stages, recipes, pairs, discovered)
    counts = Counter(stage for found in stages.values() for stage in found)
    compute_programs = {r[0] for r in recipes}
    if args.per_program:
        missing = len(index.keys() - stages.keys())
        incomplete = counts[0] - len(compute_programs)
        if missing or incomplete:
            parser.error(f"{missing} store programs lack creation headers, {incomplete} compute programs lack static state")
    if args.discovered_store:
        write_discovered_store(args.discovered_store, discovered)
    states = write_recipes(args.output, recipes, args.per_program)
    tail = f"{len(compute_programs)} recipes, {states} static states" if args.per_program else f"{states} recipes"
    print(f"{len(stages.keys() & index.keys())}/{len(index)} store programs with creation headers, {counts[0]} compute, "
          f"{len(compute_programs)} with complete inputs, {tail}")


if __name__ == "__main__":
    main()
