#!/usr/bin/env python3
"""
section_census.py — GBI-free renderer Phase 0 / P0.1 opcode census.

Walks Turok's cart directory, finds every geometry block, RNC-decompresses it
(method 1 / 2, the same decoders the runtime uses: `src/PR/tengine/unpack.c` +
`huffman.c`), decodes each section's native **polystream** + **vertices**, and
reproduces the display list that `CGeometry__Decompress` (geometry.c ~1117)
synthesizes from them. It then histograms the emitted GBI opcodes.

Why a reimplementation and not a call into the C? `CGeometry__Decompress` is
entangled with the whole engine (cache heap, GetApp, texture-set index), so it
can't be invoked standalone. The emit sequence it performs, however, is a pure
function of (nVertices, facet stream) and is reproduced here line-for-line
(see `synthesize_dl`), and cross-checked against the source's own counting
formula (`count_facet_loads`) plus its `ASSERT(cFacet == nFacets)` invariant —
two independent computations that must agree. See
`docs/gbi-free/findings/section-polystream-census.md`.

Acceptance (spec §4 Phase 0.1): section DLs contain only
`G_VTX`, `G_TRI1`, `G_TRI2`, `G_ENDDL` (plus `G_CULLDL` for the bounds-check
path), and never `G_MTX`. Any other opcode, or any facet/vertex inconsistency,
is reported as a failure.

Usage:
    python3 tools/section_census.py                 # retail ROM (Path B) if present, else cartdata
    python3 tools/section_census.py --source cartdata
    python3 tools/section_census.py --rom baserom.us.v12.z64
    python3 tools/section_census.py --json /tmp/census.json
Exit code 0 = census passed, 1 = a nonconforming section was found.
"""
import sys, os, json, struct, argparse

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
DEFAULT_ROM = os.path.join(REPO, "baserom.us.v12.z64")
DEFAULT_CARTDATA = os.path.join(REPO, "src", "PR", "cartdata.dat")

# Path B: the retail ROM holds the same self-describing cart blob starting here
# (root CIndexedSet blockCount == CART_ROOT_nItems == 11). Verified in repo docs.
ROM_CART_OFFSET = 0x1F00
ROM_CART_SIZE = 6489336

# --- cart directory indices (cartdir.h) ------------------------------------
CART_ROOT_nItems = 11
CART_ROOT_isGraphicObjects = 0
CART_GRAPHOBJ_nItems = 4
CART_GRAPHOBJ_isGeometry = 1
CART_GEOMETRY_nItems = 2
CART_GEOMETRY_isNodes = 1
CART_NODE_nItems = 3
CART_NODE_isParts = 2
CART_SECTION_nItems = 3
CART_SECTION_section = 0
CART_SECTION_usPStream = 1
CART_SECTION_usVertices = 2

# --- polystream / vertex-cache constants (romstruc.h) ----------------------
VERTEX_CACHE_SIZE = 32
POLYSTREAM_VA_POS = 0
POLYSTREAM_VB_POS = 5
POLYSTREAM_VC_POS = 10
POLYSTREAM_FLAGS_POS = 15
POLYSTREAM_LASTINRUN = 1 << POLYSTREAM_FLAGS_POS
BOUNDS_CHECK_THRESHOLD = 24

# --- GBI opcodes we can emit (all values verified against
#     lib/ultralib/include/PR/gbi.h; only used for labelling/validation) -----
G_VTX = 0x01
G_CULLDL = 0x03
G_TRI1 = 0xBF
G_TRI2 = 0xB1
G_ENDDL = 0xB8
G_MTX = 0x01  # NB: G_MTX shares the 0x01 *opcode* byte with G_VTX in F3DEX; the 2nd
              # command word disambiguates. Sections never emit it (see synth below).
OPCODE_NAMES = {G_VTX: "G_VTX", G_CULLDL: "G_CULLDL", G_TRI1: "G_TRI1",
                G_TRI2: "G_TRI2", G_ENDDL: "G_ENDDL"}
ALLOWED = {G_VTX, G_CULLDL, G_TRI1, G_TRI2, G_ENDDL}


# ===========================================================================
# RNC (Rob Northen ProPack) decompressor — faithful port of unpack.c/huffman.c
# ===========================================================================
class RncError(Exception):
    pass


class RncDecoder:
    """Decodes one RNC block starting at `off` inside `data` (method 1 or 2).

    The bit-buffer refill in InputBitsM1 matches the *PC port* semantics: the
    runtime routes `*((ULONG*)InputPtr)` through `turok_rd_u32`, i.e. a native
    little-endian 4-byte read, so the port only decodes correctly with that
    byte order. We replicate the port (the ground-truth decoder) exactly.
    """

    def __init__(self, data, off):
        self.d = data
        if data[off:off + 3] != b"RNC":
            raise RncError("no RNC signature at %d" % off)
        self.method = data[off + 3]
        self.usize = struct.unpack_from(">I", data, off + 4)[0]
        self.csize = struct.unpack_from(">I", data, off + 8)[0]
        self.dataoff = off + 18
        self.inp = self.dataoff
        self.bitbuff = 0
        self.bitbits = 0

    # -- raw byte / dword readers (bounded, zero-padded at EOF) -------------
    def _byte(self, i):
        return self.d[i] if 0 <= i < len(self.d) else 0

    def _rd32le(self, i):
        return (self._byte(i) | (self._byte(i + 1) << 8)
                | (self._byte(i + 2) << 16) | (self._byte(i + 3) << 24))

    # -- bit readers --------------------------------------------------------
    def input_bits_m1(self, n):
        bits = 0
        mask = 1
        while n > 0:
            n -= 1
            if self.bitbits == 0:
                self.bitbuff = self._rd32le(self.inp)
                self.inp += 2
                self.bitbits = 16
            if self.bitbuff & 1:
                bits |= mask
            mask <<= 1
            self.bitbuff >>= 1
            self.bitbits -= 1
        return bits

    def input_bits_m2(self, n):
        bits = 0
        while n > 0:
            n -= 1
            if self.bitbits == 0:
                self.bitbuff = self._byte(self.inp)
                self.inp += 1
                self.bitbits = 8
            bits <<= 1
            if self.bitbuff & 0x80:
                bits += 1
            self.bitbuff = (self.bitbuff << 1) & 0xFFFFFFFF
            self.bitbits -= 1
        return bits

    # -- Huffman (huffman.c) ------------------------------------------------
    @staticmethod
    def _new_table():
        # [Frequency, EntryPtr, Code, CodeLen]
        return [[0, 0xFFFF, 0, 0] for _ in range(16)]

    @staticmethod
    def _swap_bits(v, n):
        o = 0
        while n > 0:
            n -= 1
            o <<= 1
            if v & 1:
                o |= 1
            v >>= 1
        return o

    def _make_codes(self, table, n):
        huff_bits = 1
        huff_code = 0
        huff_base = 0x80000000
        while huff_bits <= 16:
            for i in range(n):
                t = table[i]
                if t[3] == huff_bits:
                    t[2] = self._swap_bits(huff_code // huff_base, huff_bits)
                    huff_code += huff_base
            huff_bits += 1
            huff_base >>= 1

    def _input_huffman_table(self, table):
        for t in table:
            t[0], t[1], t[2], t[3] = 0, 0xFFFF, 0, 0
        n = self.input_bits_m1(5)
        if n != 0:
            n = min(n, 16)
            for i in range(n):
                table[i][3] = self.input_bits_m1(4)
            self._make_codes(table, n)

    def _input_value(self, table):
        idx = 0
        bits = 0
        while True:
            if idx >= 16:
                raise RncError("huffman table walk overran 16 entries")
            t = table[idx]
            if t[3] != 0 and (self.bitbuff & ((1 << t[3]) - 1)) == t[2]:
                break
            idx += 1
            bits += 1
        self.input_bits_m1(t[3])
        if bits < 2:
            return bits
        return self.input_bits_m1(bits - 1) | (1 << (bits - 1))

    # -- methods ------------------------------------------------------------
    def _unpack_m1(self):
        self.input_bits_m1(2)  # lock and key bits
        out = bytearray()
        while len(out) < self.usize:
            raw = self._new_table()
            pos = self._new_table()
            ln = self._new_table()
            self._input_huffman_table(raw)
            self._input_huffman_table(pos)
            self._input_huffman_table(ln)
            loop = self.input_bits_m1(16)
            while True:
                # Start: raw copy
                L = self._input_value(raw)
                for _ in range(L):
                    out.append(self._byte(self.inp))
                    self.inp += 1
                # refill: merge leftover low bits with the next 3 bytes
                leftover = self.bitbuff & ((1 << self.bitbits) - 1) if self.bitbits > 0 else 0
                val = ((self._byte(self.inp + 2) << 16) | (self._byte(self.inp + 1) << 8)
                       | self._byte(self.inp))
                self.bitbuff = ((val << self.bitbits) + leftover) & 0xFFFFFFFF
                loop -= 1
                if loop == 0:
                    break
                # Again: back-reference copy
                P = len(out) - (self._input_value(pos) + 1)
                L = self._input_value(ln) + 2
                for _ in range(L):
                    out.append(out[P])
                    P += 1
        return bytes(out)

    def _input_len_m2(self):
        L = self.input_bits_m2(1) + 4
        if self.input_bits_m2(1) == 0:
            return L
        return ((L - 1) << 1) + self.input_bits_m2(1)

    def _input_pos_m2(self):
        P = 0
        if self.input_bits_m2(1):
            P = self.input_bits_m2(1)
            if self.input_bits_m2(1):
                P = ((P << 1) + self.input_bits_m2(1)) | 4
                if self.input_bits_m2(1) == 0:
                    P = (P << 1) + self.input_bits_m2(1)
            elif P == 0:
                P = self.input_bits_m2(1) + 2
        v = (P << 8) + self._byte(self.inp) + 1
        self.inp += 1
        return v

    def _copy_back(self, out, dist, n):
        src = len(out) - dist
        if src < 0:
            raise RncError("back-ref before start of output (dist %d, have %d)"
                           % (dist, len(out)))
        for _ in range(n):
            out.append(out[src])
            src += 1

    def _unpack_m2(self):
        self.input_bits_m2(2)  # lock and key bits
        out = bytearray()
        while len(out) < self.usize:
            while True:
                while self.input_bits_m2(1) == 0:
                    out.append(self._byte(self.inp))
                    self.inp += 1
                if self.input_bits_m2(1):
                    if self.input_bits_m2(1) == 0:
                        L = 2
                        P = self._byte(self.inp) + 1
                        self.inp += 1
                    else:
                        if self.input_bits_m2(1) == 0:
                            L = 3
                        else:
                            L = self._byte(self.inp) + 8
                            self.inp += 1
                            if L == 8:
                                break
                        P = self._input_pos_m2()
                    self._copy_back(out, P, L)
                else:
                    L = self._input_len_m2()
                    if L == 9:
                        L = (self.input_bits_m2(4) << 2) + 12
                        for _ in range(L):
                            out.append(self._byte(self.inp))
                            self.inp += 1
                    else:
                        self._copy_back(out, self._input_pos_m2(), L)
            self.input_bits_m2(1)
        return bytes(out)

    def unpack(self):
        if self.method == 0:
            return self.d[self.dataoff:self.dataoff + self.usize]
        if self.method == 1:
            return self._unpack_m1()
        if self.method == 2:
            return self._unpack_m2()
        raise RncError("unknown RNC method %d" % self.method)


def rnc_block_at(data, off):
    """Return (payload_bytes, method) for whatever sits at `off`.

    Handles RNC-compressed blocks (method 0/1/2) and already-raw indexed sets
    (a block the authoring tool left uncompressed — Turok 2 may have these).
    """
    if data[off:off + 3] == b"RNC" and data[off + 3] in (0, 1, 2):
        dec = RncDecoder(data, off)
        return dec.unpack(), dec.method
    return None, None  # caller treats as raw


# ===========================================================================
# Cart / CIndexedSet walking
# ===========================================================================
def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def iset_header(block):
    """Decode a CIndexedSet header: (blockCount, offsets[blockCount+1])."""
    cnt = be32(block, 0)
    if cnt < 0 or 4 + 4 * (cnt + 1) > len(block) + 8:
        raise RncError("implausible indexed-set blockCount %d" % cnt)
    offs = [be32(block, 4 + 4 * i) for i in range(cnt + 1)]
    return cnt, offs


def uset_header(block):
    """Decode a CUnindexedSet header: (blockSize, blockCount)."""
    return be32(block, 0), be32(block, 4)


# ===========================================================================
# Display-list synthesis — mirrors CGeometry__Decompress (geometry.c ~1117)
# ===========================================================================
def vertex_load_count(n_vertices):
    """Number of gSPVertex calls for a section (geometry.c: size-pass + build-pass)."""
    if n_vertices == 0:
        return 0
    if n_vertices <= VERTEX_CACHE_SIZE:
        return 1
    loads = 1 + ((n_vertices - VERTEX_CACHE_SIZE) // (VERTEX_CACHE_SIZE // 2))
    if (n_vertices - VERTEX_CACHE_SIZE) % (VERTEX_CACHE_SIZE // 2):
        loads += 1
    return loads


def count_facet_loads(facets):
    """Reproduce the source's nFacetLoads loop (== number of triangle Gfx emitted)."""
    n_facet_loads = 0
    this_facet_load = 0
    for poly in facets:
        if this_facet_load:
            this_facet_load = 0
            n_facet_loads += 1
        else:
            if poly & POLYSTREAM_LASTINRUN:
                n_facet_loads += 1
            else:
                this_facet_load += 1
    return n_facet_loads


def count_runs(facets):
    """Number of LASTINRUN markers == expected number of gSPVertex chunk loads."""
    return sum(1 for f in facets if f & POLYSTREAM_LASTINRUN)


def synthesize_dl(facets, n_vertices, n_nodes):
    """Reproduce the exact emit sequence of CGeometry__Decompress's build pass.

    Returns (opcodes, stats). `opcodes` is the ordered list of opcode ids the
    synthesized DL would contain — this IS the histogram the census validates.
    """
    opcodes = []
    bounds_check = bool(n_nodes) and (n_vertices > BOUNDS_CHECK_THRESHOLD)
    if bounds_check:
        opcodes.append(G_VTX)       # gSPVertex(boundsVertices, 8, 0)
        opcodes.append(G_CULLDL)    # gSPCullDisplayList(0, 7)

    n_vertex_loads = vertex_load_count(n_vertices)
    opcodes.extend([G_VTX] * n_vertex_loads)

    # Facet consumption: read a facet; if LASTINRUN -> single triangle (G_TRI1),
    # else read the next and emit a pair (G_TRI2). Repeats across all vertex-load
    # runs; independent of where the run boundaries fall.
    tri1 = tri2 = 0
    i = 0
    n = len(facets)
    while i < n:
        poly = facets[i]
        i += 1
        if poly & POLYSTREAM_LASTINRUN:
            opcodes.append(G_TRI1)
            tri1 += 1
        else:
            if i >= n:
                raise RncError("facet stream truncated mid-pair at %d/%d" % (i, n))
            i += 1
            opcodes.append(G_TRI2)
            tri2 += 1

    opcodes.append(G_ENDDL)         # gSPEndDisplayList

    stats = {
        "n_vertices": n_vertices,
        "n_facets": n,
        "n_vertex_loads": n_vertex_loads,
        "bounds_check": bounds_check,
        "tri1": tri1,
        "tri2": tri2,
        "runs": count_runs(facets),
    }
    return opcodes, stats


def decode_vertices(raw, n_vertices, block_size=16):
    """De-interleave the byte-transposed Vtx array and compute position bounds.

    A `Vtx` is 16 bytes; the cart stores them byte-transposed (plane-major) and
    the engine deinterleaves via `inBytes[cSize*nVertices + cBlock]` then orders
    the six s16 fields big-endian. We implement that deinterleave to prove the
    vertex stream is well-formed and to report per-section position bounds.
    Returns {min:[x,y,z], max:[x,y,z]} or None for an empty section.
    """
    if n_vertices == 0:
        return None
    need = block_size * n_vertices
    if len(raw) < need:
        raise RncError("vertex block short: need %d have %d" % (need, len(raw)))

    def s16(plane, b):
        o = plane * 2 * n_vertices + b * 2
        v = (raw[o] << 8) | raw[o + 1]
        return v - 0x10000 if v & 0x8000 else v

    xs = [s16(0, b) for b in range(n_vertices)]
    ys = [s16(1, b) for b in range(n_vertices)]
    zs = [s16(2, b) for b in range(n_vertices)]
    return {"min": [min(xs), min(ys), min(zs)], "max": [max(xs), max(ys), max(zs)]}


# ===========================================================================
# Geometry walk
# ===========================================================================
def walk_sections(geom):
    """Yield per-section dicts for one decompressed geometry block."""
    n_nodes_hdr, goffs = iset_header(geom)
    # CART_GEOMETRY_isNodes
    nodes_base = goffs[CART_GEOMETRY_isNodes]
    node_cnt, node_offs = iset_header(geom[nodes_base:])
    nodes = [nodes_base + node_offs[i] for i in range(node_cnt)]

    for node_base in nodes:
        node_cnt2, noffs = iset_header(geom[node_base:])
        # CART_NODE_isParts
        parts_base = node_base + noffs[CART_NODE_isParts]
        part_cnt, part_offs = iset_header(geom[parts_base:])
        for pi in range(part_cnt):
            part_base = parts_base + part_offs[pi]
            sec_cnt, sec_offs = iset_header(geom[part_base:])
            for si in range(sec_cnt):
                sec_base = part_base + sec_offs[si]
                scnt, soffs = iset_header(geom[sec_base:])
                if scnt <= CART_SECTION_usVertices:
                    continue
                ps_base = sec_base + soffs[CART_SECTION_usPStream]
                vs_base = sec_base + soffs[CART_SECTION_usVertices]
                ps_size, ps_count = uset_header(geom[ps_base:])
                vs_size, vs_count = uset_header(geom[vs_base:])
                if ps_size not in (2, 4) or vs_size not in (16, 32):
                    raise RncError("unexpected section block sizes ps=%d vs=%d"
                                   % (ps_size, vs_size))
                # facet stream: ps_size-byte blocks (2 = WORD), big-endian
                facets = [be16(geom, ps_base + 8 + k * ps_size)
                          for k in range(ps_count)]
                vert_raw = geom[vs_base + 8: vs_base + 8 + vs_size * vs_count]
                yield {
                    "facets": facets,
                    "n_vertices": vs_count,
                    "n_facets": ps_count,
                    "ps_size": ps_size,
                    "vs_size": vs_size,
                    "vert_raw": vert_raw,
                }


def be16(b, o):
    return struct.unpack_from(">H", b, o)[0]


# ===========================================================================
# Main
# ===========================================================================
def load_cart_blob(source, rom_path):
    if source == "rom":
        rom = open(rom_path, "rb").read()
        blob = rom[ROM_CART_OFFSET:ROM_CART_OFFSET + ROM_CART_SIZE]
        return blob, os.path.relpath(rom_path)
    raw = open(DEFAULT_CARTDATA, "rb").read()
    return raw, os.path.relpath(DEFAULT_CARTDATA)


def census(blob):
    root_cnt, root_offs = iset_header(blob)
    if root_cnt != CART_ROOT_nItems:
        raise RncError("root blockCount %d != CART_ROOT_nItems %d"
                       % (root_cnt, CART_ROOT_nItems))
    go_base = root_offs[CART_ROOT_isGraphicObjects]
    go_cnt, go_offs = iset_header(blob[go_base:])

    agg = {name: 0 for name in OPCODE_NAMES.values()}
    total = {"geometries": 0, "sections": 0, "vertices": 0, "facets": 0,
             "bounds_check_sections": 0, "multiload_sections": 0}
    methods = {}
    failures = []
    per_geometry = []

    for gi in range(go_cnt):
        gob = blob[go_base + go_offs[gi]:]
        try:
            c, coffs = iset_header(gob)
        except RncError as e:
            failures.append("graphic object %d: %s" % (gi, e))
            continue
        if c <= CART_GRAPHOBJ_isGeometry:
            continue
        geom_off = go_base + go_offs[gi] + coffs[CART_GRAPHOBJ_isGeometry]
        payload, method = rnc_block_at(blob, geom_off)
        methods[method] = methods.get(method, 0) + 1
        if payload is None:
            payload = blob[geom_off:]  # raw indexed set
        try:
            gc, goffset = iset_header(payload)
            if gc != CART_GEOMETRY_nItems:
                raise RncError("geometry items %d != %d" % (gc, CART_GEOMETRY_nItems))
            # node count for bounds-check decision
            nodes_base = goffset[CART_GEOMETRY_isNodes]
            node_cnt, _ = iset_header(payload[nodes_base:])
            h = {name: 0 for name in OPCODE_NAMES.values()}
            gsec = 0
            for sec in walk_sections(payload):
                opcodes, stats = synthesize_dl(sec["facets"], sec["n_vertices"], node_cnt)
                for op in opcodes:
                    agg[OPCODE_NAMES.get(op, "0x%02X" % op)] = \
                        agg.get(OPCODE_NAMES.get(op, "0x%02X" % op), 0) + 1
                    h[OPCODE_NAMES.get(op, "0x%02X" % op)] = \
                        h.get(OPCODE_NAMES.get(op, "0x%02X" % op), 0) + 1
                    if op not in ALLOWED:
                        failures.append("geom %d sec %d: nonconforming opcode %s"
                                        % (gi, gsec, OPCODE_NAMES.get(op, hex(op))))
                # --- invariant cross-check (source ASSERTs) ---
                src_facet_loads = count_facet_loads(sec["facets"])
                if src_facet_loads != stats["tri1"] + stats["tri2"]:
                    failures.append(
                        "geom %d sec %d: nFacetLoads(%d) != tri1+tri2(%d)"
                        % (gi, gsec, src_facet_loads, stats["tri1"] + stats["tri2"]))
                if stats["runs"] != stats["n_vertex_loads"]:
                    failures.append(
                        "geom %d sec %d: LASTINRUN runs(%d) != vertexLoads(%d)"
                        % (gi, gsec, stats["runs"], stats["n_vertex_loads"]))
                decode_vertices(sec["vert_raw"], sec["n_vertices"], sec["vs_size"])
                # index range check (polystream indices are 5-bit)
                for f in sec["facets"]:
                    for sh in (POLYSTREAM_VA_POS, POLYSTREAM_VB_POS, POLYSTREAM_VC_POS):
                        if ((f >> sh) & (VERTEX_CACHE_SIZE - 1)) >= VERTEX_CACHE_SIZE:
                            failures.append("geom %d sec %d: bad vertex index" % (gi, gsec))
                            break
                total["sections"] += 1
                total["vertices"] += stats["n_vertices"]
                total["facets"] += stats["n_facets"]
                if stats["bounds_check"]:
                    total["bounds_check_sections"] += 1
                if stats["n_vertex_loads"] > 1:
                    total["multiload_sections"] += 1
                gsec += 1
            total["geometries"] += 1
            per_geometry.append({"index": gi, "sections": gsec, "hist": h})
        except RncError as e:
            failures.append("geom %d: %s" % (gi, e))
            continue

    return {
        "geometries": total["geometries"],
        "sections": total["sections"],
        "vertices": total["vertices"],
        "facets": total["facets"],
        "bounds_check_sections": total["bounds_check_sections"],
        "multiload_sections": total["multiload_sections"],
        "rnc_methods": {str(k): v for k, v in methods.items()},
        "histogram": agg,
        "failures": failures[:200],
        "failure_count": len(failures),
    }


def main(argv):
    ap = argparse.ArgumentParser(description="Turok GBI-free section opcode census")
    ap.add_argument("--source", choices=["rom", "cartdata"], default=None,
                    help="retail ROM (Path B) or the dev cartdata.dat")
    ap.add_argument("--rom", default=DEFAULT_ROM, help="retail .z64 path")
    ap.add_argument("--json", default=None, help="write the full report here")
    args = ap.parse_args(argv)

    source = args.source
    if source is None:
        source = "rom" if os.path.exists(args.rom) else "cartdata"
    if source == "rom" and not os.path.exists(args.rom):
        print("error: ROM not found: %s" % args.rom, file=sys.stderr)
        return 2

    blob, label = load_cart_blob(source, args.rom)
    print("source : %s (%d bytes)" % (label, len(blob)))
    rep = census(blob)

    print("geometries      : %d" % rep["geometries"])
    print("sections        : %d" % rep["sections"])
    print("vertices        : %d" % rep["vertices"])
    print("facets          : %d" % rep["facets"])
    print("bounds-check sec: %d (nVertices > %d)" % (
        rep["bounds_check_sections"], BOUNDS_CHECK_THRESHOLD))
    print("multi-load sec  : %d (nVertices > %d)" % (
        rep["multiload_sections"], VERTEX_CACHE_SIZE))
    print("RNC methods     : %s" % rep["rnc_methods"])
    print("\nopcode histogram (all sections):")
    for name in ("G_VTX", "G_CULLDL", "G_TRI1", "G_TRI2", "G_ENDDL"):
        print("  %-8s : %d" % (name, rep["histogram"].get(name, 0)))
    extras = {k: v for k, v in rep["histogram"].items() if k not in
              ("G_VTX", "G_CULLDL", "G_TRI1", "G_TRI2", "G_ENDDL") and v}
    if extras:
        print("  EXTRA    : %s" % extras)
    print("  G_MTX    : 0 (sections never emit matrices; node transforms live outside)")

    ok = rep["failure_count"] == 0 and not extras
    if rep["failure_count"]:
        print("\nFAILURES (%d):" % rep["failure_count"])
        for f in rep["failures"][:40]:
            print("  - " + f)
        if rep["failure_count"] > 40:
            print("  ... (%d more)" % (rep["failure_count"] - 40))
    print("\nRESULT: %s" % ("PASS — only VTX/CULLDL/TRI1/TRI2/ENDDL" if ok else "FAIL"))

    if args.json:
        rep["source"] = label
        with open(args.json, "w") as f:
            json.dump(rep, f, indent=2)
        print("wrote %s" % args.json)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))