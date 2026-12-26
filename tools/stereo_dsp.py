#!/usr/bin/env python3
"""Emit one original-Opera FORM/3INS instrument, never an M2 instrument.

This is one bounded packet sampler, not an assembler. Each FIFO lane contains
count N (1..4094), N signed16 PCM words, then one zero pad word iff N is even.
Counts/padding never reach the output and consume no extra audible frame.
Both FIFOs are checked before PCM consumption. Remaining/Pad and per-lane
HeaderLeft/HeaderRight state retain independently acquired positive headers
across asymmetric CPU startup zeros. DINI resets all state and both outputs at
StartInstrument. A zero header clears both outputs rather than holding stale
PCM; it never consumes an already-retained positive header from the other lane.
CPU validates paired counts/extents before aligned DMA queueing. No PCM heap,
resampling, interpolation or filtering is added.

ABI authority: portfolio_os/src/audio/audiofolio/dspp.h:36-98;
dspp_loader.c:115-118,261-289,359-443,511-516,1229-1358;
audio_instr.c:1009-1017,1311-1315 requires a positive DHDR FunctionID when
there is no ARIA patch. JZP3 identifies this project's packet sampler, not a
stock sampler or a claim of historical 3DO registration.
ISA authority: portfolio_os_m2/ws_root/src/folios/audio/dsp/dspp_asm.fth:
846-919,960-997,1073-1125,1212-1229,1280-1286,1589-1605. Only the unchanged
instruction definitions are used: that file's M2 object writer is NOT used.
Original control opcodes also appear in dspp_loader.c:278 and dspp_touch.h:101-103.
Cross-checks: original fixedmonosample.ins:61-69 and fixedstereosample.ins:74-88,
actual SDK fixedmono/fixedstereo object code, and opera_dsp.c:86-115,704-824,
1157-1184,1260-1267. Source paths and asset digest are reported by the CLI.

128 ticks are a conservative UNMEASURED reservation for 84 code words. This is
not an instruction-cycle guarantee. Native DSP timing admission and high-water
measurement remain the caller's responsibility. Last-sample/pad consumption in
one frame relies on both words sharing an aligned four-byte DMA unit. Do not
infer hardware FIFO depth or ARM clocks from this structural validator.
"""

import argparse
import hashlib
import json
import os
import struct
from pathlib import Path


ASSET_NAME = "fixeddualmono.dsp"
FIXEDMONO_SHA256 = "383fec4e768e53435ac962b94c7591220f15023857fa306857d26f0f4f32bdae"
N_MEM, EI_MEM, I_MEM, IN_FIFO, TICKS = 0, 1, 2, 6, 8
FIFO_NORMAL, FIFO_STATUS = 0, 1
RELOC_ADD, RELOC_LIST = 1, 2
ADDRESS_BITS = 10
ADDRESS_MASK = (1 << ADDRESS_BITS) - 1
ADDRESS_OPERAND = 4 << 13
IMMEDIATE_OPERAND = 6 << 13
BEQ, BNE, BLT, JUMP = 0xB400, 0xD400, 0xE000, 0x8400
SLEEP, NOP = 0x8380, 0x8000
SILICON_RED = 2
# A project-owned positive identity: never impersonate fixedmono's stock ID 16.
FUNCTION_ID = int.from_bytes(b"JZP3", "big")
TICK_RESERVATION = 128
MAX_OBJECT_BYTES = 4096
CHUNK_ORDER = (b"DHDR", b"DCOD", b"DRSC", b"DRLC", b"DNMS", b"DKNB")
SOURCE_ANCHORS = (
    "portfolio_os/src/audio/audiofolio/dspp.h:36-98",
    "portfolio_os/src/audio/audiofolio/dspp_loader.c:261-289,359-443,511-516,1229-1358",
    "portfolio_os/src/audio/audiofolio/audio_instr.c:1396-1404 (counted NAME, not DNMS)",
    "portfolio_os/src/audio/audiofolio/audio_instr.c:1009-1017,1311-1315 (positive DHDR FunctionID admission)",
    "portfolio_os/src/audio/audiofolio/dspp_loader.c:115-118 (DHDR FunctionID import)",
    "portfolio_os/src/audio/audiofolio/includes/audio.h:170-171,270-280",
    "portfolio_os/src/audio/audiofolio/dspp_touch.h:101-103",
    "portfolio_os_m2/ws_root/src/folios/audio/dsp/dspp_asm.fth:846-919,960-997,1073-1125,1212-1229,1280-1286,1589-1605 (ISA only; NOT its M2 writer)",
    "3do-dsp/instruments/ins/fixedmonosample.ins:61-69",
    "3do-dsp/instruments/ins/fixedstereosample.ins:74-88",
    "portfolio_os_m2/ws_root/src/folios/audio/dsp/dspp_asm.doc:124-127 (ticks require measurement)",
    "opera-libretro/libopera/opera_dsp.c:86-115,704-824,1157-1184,1260-1267",
    "portfolio_os/src/audio/audiofolio/dspp_instr.c:634 (DINI at StartInstrument)",
    "portfolio_os/src/audio/musiclib/soundspooler.c:2062-2070 (four-byte DMA alignment)",
)


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _alu(operands, multiply, mux_a, mux_b, operation):
    """Encode fields only for the source-evidenced forms used below."""
    return ((operands << 13) | (multiply << 12) | (mux_a << 10) |
            (mux_b << 8) | (operation << 4))


def _chunk(tag, data):
    return tag + struct.pack(">I", len(data)) + data + bytes(len(data) & 1)


def _children(blob, start, end):
    result = []
    while start < end:
        _require(start + 8 <= end, "truncated chunk header")
        tag, size = struct.unpack_from(">4sI", blob, start)
        start += 8
        stop = start + size
        padded = stop + (size & 1)
        _require(padded <= end, "chunk exceeds owner")
        _require(not (size & 1) or blob[stop] == 0, "nonzero chunk padding")
        result.append((tag, blob[start:stop]))
        start = padded
    return result


def _records(data, format_):
    size = struct.calcsize(format_)
    _require(len(data) % size == 0, "partial ABI record")
    return tuple(struct.iter_unpack(format_, data))


def _cstring(data):
    _require(data.endswith(b"\0") and b"\0" not in data[:-1], "invalid name")
    try:
        name = data[:-1].decode("ascii")
    except UnicodeDecodeError as error:
        raise ValueError("non-ASCII name") from error
    _require(0 < len(name) < 32, "name exceeds original ABI")
    return name


def decode(blob):
    """Strict bounded original ABI decoder, independent of the emitter."""
    _require(12 <= len(blob) <= MAX_OBJECT_BYTES, "invalid object extent")
    _require(blob[:4] == b"FORM" and blob[8:12] == b"3INS", "not original FORM/3INS")
    _require(struct.unpack_from(">I", blob, 4)[0] == len(blob) - 8, "FORM extent mismatch")
    outer = _children(blob, 12, len(blob))
    _require(tuple(tag for tag, _ in outer) == (b"NAME", b"FORM"), "unknown outer structure")
    # NAME is a counted IFF string, unlike DNMS/knob C strings. The immutable
    # SDK asset excludes the NUL from its size; the zero after it is IFF padding.
    # Original audio_instr.c:1396-1404 would append name[ChunkSize] itself.
    name_terminated = outer[0][1].endswith(b"\0")
    name = _cstring(outer[0][1] + (b"" if name_terminated else b"\0"))
    dsp = outer[1][1]
    _require(dsp[:4] == b"DSPP", "not original DSPP form")
    chunks = _children(dsp, 4, len(dsp))
    _require(tuple(tag for tag, _ in chunks) in (CHUNK_ORDER, CHUNK_ORDER + (b"DINI",)),
             "unknown DSPP chunk structure")
    data = dict(chunks)
    _require(len(data[b"DHDR"]) == 16, "bad DSPPHeader size")
    header = struct.unpack(">4i", data[b"DHDR"])
    _require(header[0] > 0 and header[1:] == (SILICON_RED, 0, 0),
             "missing positive FunctionID or unknown DSPP header")
    cod = data[b"DCOD"]
    _require(len(cod) >= 12, "truncated code header")
    type_, offset, count = struct.unpack_from(">3i", cod)
    _require(type_ == 0 and offset == 12 and len(cod) == 12 + count * 2,
             "unknown code layout")
    code = tuple(value[0] for value in _records(cod[12:], ">H"))
    resources = _records(data[b"DRSC"], ">4i")
    relocations = _records(data[b"DRLC"], ">4B3i")
    raw_names = data[b"DNMS"]
    _require(raw_names.endswith(b"\0"), "unterminated resource names")
    names = tuple(_cstring(part + b"\0") for part in raw_names[:-1].split(b"\0"))
    knob = data[b"DKNB"]
    _require(len(knob) == 68, "unknown knob layout")
    name_end = knob.find(b"\0", 20, 52)
    _require(name_end >= 0 and not any(knob[name_end:52]), "invalid knob name padding")
    knob_name = _cstring(knob[20:name_end + 1])
    model = {"name": name, "name_terminated": name_terminated, "header": header, "code": code,
             "resources": resources, "relocations": relocations, "names": names,
             "knob": (struct.unpack_from(">5i", knob), knob_name,
                      struct.unpack_from(">4i", knob, 52)),
             "initializers": _records(data.get(b"DINI", b""), ">5i")}
    _require(b"DINI" not in data or model["initializers"], "empty initializer chunk")
    _validate_abi(model)
    return model


def _relocation_sites(code, relocation):
    attribute, flags, width, bit, code_index, resource, offset = relocation
    _require(attribute in (FIFO_NORMAL, FIFO_STATUS) and flags in (0, RELOC_ADD, RELOC_LIST),
             "unsupported relocation attribute/flags")
    _require(width == ADDRESS_BITS and bit == 0 and code_index == 0,
             "unsupported relocation field")
    visited = set()
    while True:
        _require(0 <= offset < len(code) and offset not in visited, "bad relocation chain")
        visited.add(offset)
        yield offset
        if flags != RELOC_LIST:
            return
        offset = code[offset] & ADDRESS_MASK
        if offset == 0:
            return


def _validate_abi(model):
    resources, names, code = model["resources"], model["names"], model["code"]
    _require(len(resources) == len(names) and len(set(names)) == len(names),
             "resource name count/uniqueness mismatch")
    _require(0 < len(code) <= 512 and code[-2:] == (SLEEP, NOP), "missing loader link slot")
    for type_, many, allocated, references in resources:
        _require(type_ in (N_MEM, EI_MEM, I_MEM, IN_FIFO, TICKS) and many > 0 and
                 allocated == references == 0, "unknown resource structure")
    _require(sum(type_ == N_MEM for type_, *_ in resources) == 1, "need one code allocation")
    _require(next(many for type_, many, *_ in resources if type_ == N_MEM) == len(code),
             "code allocation mismatch")
    fields, knob_name, target = model["knob"]
    _require(fields == (0, 0, 0x7FFF, 0x7FFF, 1) and knob_name == "Amplitude" and
             target[1:] == (0, 0, 0), "unknown amplitude knob ABI")
    _require(0 <= target[0] < len(resources) and resources[target[0]][:2] == (EI_MEM, 1)
             and names[target[0]] == knob_name, "invalid amplitude knob resource")
    initialized = set()
    for many, flags, resource, reserved, value in model.get("initializers", ()):
        _require(many == 1 and flags == 2 and reserved == value == 0 and
                 0 <= resource < len(resources) and resources[resource][:2] == (I_MEM, 1)
                 and resource not in initialized, "unknown start initializer")
        initialized.add(resource)
    touched = set()
    for relocation in model["relocations"]:
        resource = relocation[5]
        _require(0 <= resource < len(resources), "invalid relocation resource")
        _require(relocation[0] == 0 or resources[resource][0] == IN_FIFO,
                 "status attribute on non-FIFO")
        for site in _relocation_sites(code, relocation):
            _require(site not in touched, "overlapping relocations")
            touched.add(site)
            if relocation[1] == RELOC_ADD:
                _require(resources[resource][0] == N_MEM and
                         (code[site] & ADDRESS_MASK) < len(code), "bad branch relocation")
            else:
                _require((code[site] & ~ADDRESS_MASK) in (ADDRESS_OPERAND, ADDRESS_OPERAND | 0x800),
                         "relocation is not an address operand")


def encode(model):
    """Losslessly encode the supported original ABI, including SDK fixedmono."""
    _validate_abi(model)
    fields, knob_name, target = model["knob"]
    knob = (struct.pack(">5i", *fields) + knob_name.encode("ascii").ljust(32, b"\0") +
            struct.pack(">4i", *target))
    payloads = (
        struct.pack(">4i", *model["header"]),
        struct.pack(">3i", 0, 12, len(model["code"])) +
        struct.pack(">" + "H" * len(model["code"]), *model["code"]),
        b"".join(struct.pack(">4i", *row) for row in model["resources"]),
        b"".join(struct.pack(">4B3i", *row) for row in model["relocations"]),
        b"".join(name.encode("ascii") + b"\0" for name in model["names"]), knob)
    dsp = b"DSPP" + b"".join(_chunk(tag, data) for tag, data in zip(CHUNK_ORDER, payloads))
    if model.get("initializers"):
        dsp += _chunk(b"DINI", b"".join(struct.pack(">5i", *row)
                                      for row in model["initializers"]))
    name_bytes = model["name"].encode("ascii") + (b"\0" if model.get("name_terminated", True) else b"")
    body = (b"3INS" + _chunk(b"NAME", name_bytes) +
            _chunk(b"FORM", dsp))
    return _chunk(b"FORM", body)


def fixedmono_roundtrip(path):
    """Require the actual immutable SDK asset; never embed or stage its payload."""
    blob = Path(path).read_bytes()
    _require(hashlib.sha256(blob).hexdigest() == FIXEDMONO_SHA256,
             "unknown SDK fixedmonosample SHA-256")
    model = decode(blob)
    _require(model["name"] == "fixedmonosample.dsp" and model["header"] == (16, 2, 0, 0)
             and model["names"] == ("Output", "InFIFO", "Amplitude", "Entry", "Ticks"),
             "unexpected SDK fixedmono identity")
    expected = (_alu(3, 1, 3, 0, 8), ADDRESS_OPERAND, ADDRESS_OPERAND,
                ADDRESS_OPERAND, SLEEP, NOP)
    _require(model["code"] == expected and model["resources"] ==
             ((I_MEM, 1, 0, 0), (IN_FIFO, 1, 0, 0), (EI_MEM, 1, 0, 0),
              (N_MEM, 6, 0, 0), (TICKS, 6, 0, 0)), "unexpected SDK fixedmono program")
    _require(model["relocations"] == tuple((0, RELOC_LIST, 10, 0, 0, resource, offset)
             for resource, offset in ((0, 3), (1, 1), (2, 2))), "unexpected SDK fixedmono relocations")
    _require(encode(model) == blob, "SDK fixedmono ABI roundtrip mismatch")
    return FIXEDMONO_SHA256


def instrument():
    """Author only the bounded packet-state program from source-backed fields."""
    names = ("LeftOutput", "RightOutput", "LeftInFIFO", "RightInFIFO",
             "Amplitude", "Entry", "Ticks", "Remaining", "Pad", "HeaderLeft", "HeaderRight")
    code, relocations, branches, labels = [], [], [], {}

    def reference(resource, attribute=FIFO_NORMAL, writeback=False):
        relocations.append((attribute, 0, ADDRESS_BITS, 0, 0, resource, len(code)))
        code.append(ADDRESS_OPERAND | (0x800 if writeback else 0))

    def branch(opcode, label):
        branches.append((len(code), label))
        code.append(opcode)

    def barrier(minimum, fifos=(2, 3), unavailable="Done"):
        for fifo in fifos:
            code.append(_alu(2, 0, 1, 2, 10))
            reference(fifo, FIFO_STATUS)
            code.append(IMMEDIATE_OPERAND | 15)
            if minimum == 2:
                code.extend((_alu(1, 0, 0, 1, 4), IMMEDIATE_OPERAND | 2))
            branch(BLT if minimum == 2 else BEQ, unavailable)

    code.append(_alu(1, 0, 1, 0, 0))  # Remaining _TRA
    reference(7)
    branch(BEQ, "Header")
    labels["Ready"] = len(code)
    barrier(1)
    branch(JUMP, "Play")
    labels["Header"] = len(code)
    for fifo, retained, label in ((2, 9, "HaveLeft"), (3, 10, "HaveRight")):
        code.append(_alu(1, 0, 1, 0, 0))
        reference(retained)
        branch(BNE, label)  # never consume a positive header twice
        barrier(2, (fifo,), label)
        code.append(_alu(2, 0, 1, 0, 0))
        reference(fifo)
        reference(retained)
        labels[label] = len(code)
    for retained in (9, 10):
        code.append(_alu(1, 0, 1, 0, 0))
        reference(retained)
        branch(BEQ, "ZeroHeader")
    code.append(_alu(2, 0, 1, 0, 0))
    reference(9)
    reference(7)  # Remaining = validated paired count; retain N in ACC
    code.append(_alu(0, 0, 0, 0, 9))  # NOT ACC
    code.extend((_alu(2, 0, 0, 1, 10), IMMEDIATE_OPERAND | 1))
    reference(8)  # Pad = (~N) & 1, using ACC to avoid a memory dependency
    for retained in (9, 10):
        code.extend((_alu(2, 0, 1, 0, 0), IMMEDIATE_OPERAND))
        reference(retained)
    branch(JUMP, "Ready")  # common BOTH-PCM-ready barrier, still in this frame
    labels["Play"] = len(code)
    for fifo, output in ((2, 0), (3, 1)):
        code.append(_alu(3, 1, 3, 0, 8))  # exact original fixedmono Q15 multiply
        reference(fifo)
        reference(4)
        reference(output)
    code.append(_alu(2, 0, 1, 2, 4))
    reference(7, writeback=True)
    code.append(IMMEDIATE_OPERAND | 1)
    branch(BNE, "Done")
    code.append(_alu(1, 0, 1, 0, 0))
    reference(8)
    branch(BEQ, "Done")
    for fifo in (2, 3):  # final PCM and pad share a four-byte DMA unit
        code.append(_alu(1, 0, 1, 0, 0))
        reference(fifo)
    branch(JUMP, "Done")
    labels["ZeroHeader"] = len(code)
    for output in (0, 1):  # SDK silence DMA/startup zeros must not hold stale DC
        code.extend((_alu(2, 0, 1, 0, 0), IMMEDIATE_OPERAND))
        reference(output)
    labels["Done"] = len(code)
    code.extend((SLEEP, NOP))
    for offset, label in branches:
        code[offset] |= labels[label]
        relocations.append((0, RELOC_ADD, ADDRESS_BITS, 0, 0, 5, offset))
    resources = tuple((type_, many, 0, 0) for type_, many in
                      ((I_MEM, 1), (I_MEM, 1), (IN_FIFO, 1), (IN_FIFO, 1),
                       (EI_MEM, 1), (N_MEM, len(code)), (TICKS, TICK_RESERVATION),
                       (I_MEM, 1), (I_MEM, 1), (I_MEM, 1), (I_MEM, 1)))
    return {"name": ASSET_NAME, "header": (FUNCTION_ID, SILICON_RED, 0, 0), "code": tuple(code),
            "names": names, "resources": resources, "relocations": tuple(relocations),
            "knob": ((0, 0, 0x7FFF, 0x7FFF, 1), "Amplitude", (4, 0, 0, 0)),
            "initializers": ((1, 2, 7, 0, 0), (1, 2, 8, 0, 0),
                             (1, 2, 9, 0, 0), (1, 2, 10, 0, 0),
                             (1, 2, 0, 0, 0), (1, 2, 1, 0, 0))}


def validate(blob):
    """Decode instructions/wiring independently, then prove the finite CFG.

    The required semantic sequence below is not produced by instrument() and
    uses neither its opcode builder nor its labels/relocation list. All exits
    converge on the loader link slot; only the two ready paths reach Play.
    """
    model = decode(blob)
    _require(model["name"] == ASSET_NAME and model["header"] == (FUNCTION_ID, 2, 0, 0),
             "unexpected authored identity")
    expected = {"LeftOutput": (2, 1, 0, 0), "RightOutput": (2, 1, 0, 0),
                "LeftInFIFO": (6, 1, 0, 0), "RightInFIFO": (6, 1, 0, 0),
                "Amplitude": (1, 1, 0, 0), "Entry": (0, 84, 0, 0), "Ticks": (8, 128, 0, 0),
                "Remaining": (2, 1, 0, 0), "Pad": (2, 1, 0, 0),
                "HeaderLeft": (2, 1, 0, 0), "HeaderRight": (2, 1, 0, 0)}
    _require(dict(zip(model["names"], model["resources"])) == expected,
             "authored resource/tick budget mismatch")
    initializers = tuple((many, flags, model["names"][resource], reserved, value)
                         for many, flags, resource, reserved, value in model["initializers"])
    _require(initializers == ((1, 2, "Remaining", 0, 0), (1, 2, "Pad", 0, 0),
                              (1, 2, "HeaderLeft", 0, 0), (1, 2, "HeaderRight", 0, 0),
                              (1, 2, "LeftOutput", 0, 0), (1, 2, "RightOutput", 0, 0)),
             "missing packet-state/output StartInstrument reset")
    code, wiring = model["code"], {}
    for relocation in model["relocations"]:
        _require(relocation[1] != RELOC_LIST, "authored relocations must be explicit")
        for site in _relocation_sites(code, relocation):
            wiring[site] = (model["names"][relocation[5]], relocation[0], relocation[1])
    decoded, used = [], set()
    pc = 0
    alu_forms = {(1, 0, 1, 0, 0, 0): "tra", (2, 0, 1, 0, 0, 0): "store",
                 (2, 0, 1, 2, 10, 0): "and", (1, 0, 0, 1, 4, 0): "subacc",
                 (0, 0, 0, 0, 9, 0): "not", (2, 0, 0, 1, 10, 0): "andstore",
                 (3, 1, 3, 0, 8, 0): "mul", (2, 0, 1, 2, 4, 0): "sub"}
    while pc < len(code):
        start, word = pc, code[pc]
        pc += 1
        if word in (0x8380, 0x8000):
            decoded.append((start, "sleep" if word == 0x8380 else "nop", ()))
            continue
        if word & 0xFC00 in (0xB400, 0xD400, 0xE000, 0x8400):
            _require(wiring.get(start) == ("Entry", 0, 1), "missing branch Entry relocation")
            used.add(start)
            decoded.append((start, {0xB400: "beq", 0xD400: "bne", 0xE000: "blt",
                                    0x8400: "jump"}[word & 0xFC00], (word & 0x3FF,)))
            continue
        _require(not word & 0x8000, "unknown control instruction")
        fields = ((word >> 13) & 3, (word >> 12) & 1, (word >> 10) & 3,
                  (word >> 8) & 3, (word >> 4) & 15, word & 15)
        _require(fields in alu_forms, "unknown packet ALU form")
        operands = []
        for _ in range(fields[0]):
            _require(pc < len(code), "truncated operand")
            operand = code[pc]
            if operand & 0xE000 == 0xC000:
                _require(pc not in wiring, "immediate must not be relocated")
                operands.append(operand & 0x1FFF)
            else:
                _require((operand & ~0x3FF) in (0x8000, 0x8800) and
                         (operand & 0x3FF) == 0 and pc in wiring and wiring[pc][2] == 0,
                         "invalid authored address wiring")
                name, attribute, _ = wiring[pc]
                operands.append(name + (".status" if attribute else "") +
                                (".wb" if operand & 0x800 else ""))
                used.add(pc)
            pc += 1
        decoded.append((start, alu_forms[fields], tuple(operands)))
    required = (
        (0, "tra", ("Remaining",)), (2, "beq", (12,)),
        (3, "and", ("LeftInFIFO.status", 15)), (6, "beq", (82,)),
        (7, "and", ("RightInFIFO.status", 15)), (10, "beq", (82,)),
        (11, "jump", (56,)),
        (12, "tra", ("HeaderLeft",)), (14, "bne", (24,)),
        (15, "and", ("LeftInFIFO.status", 15)), (18, "subacc", (2,)), (20, "blt", (24,)),
        (21, "store", ("LeftInFIFO", "HeaderLeft")),
        (24, "tra", ("HeaderRight",)), (26, "bne", (36,)),
        (27, "and", ("RightInFIFO.status", 15)), (30, "subacc", (2,)), (32, "blt", (36,)),
        (33, "store", ("RightInFIFO", "HeaderRight")),
        (36, "tra", ("HeaderLeft",)), (38, "beq", (76,)),
        (39, "tra", ("HeaderRight",)), (41, "beq", (76,)),
        (42, "store", ("HeaderLeft", "Remaining")), (45, "not", ()),
        (46, "andstore", (1, "Pad")),
        (49, "store", (0, "HeaderLeft")), (52, "store", (0, "HeaderRight")),
        (55, "jump", (3,)),
        (56, "mul", ("LeftInFIFO", "Amplitude", "LeftOutput")),
        (60, "mul", ("RightInFIFO", "Amplitude", "RightOutput")),
        (64, "sub", ("Remaining.wb", 1)), (67, "bne", (82,)),
        (68, "tra", ("Pad",)), (70, "beq", (82,)),
        (71, "tra", ("LeftInFIFO",)), (73, "tra", ("RightInFIFO",)),
        (75, "jump", (82,)), (76, "store", (0, "LeftOutput")),
        (79, "store", (0, "RightOutput")), (82, "sleep", ()), (83, "nop", ()))
    _require(tuple(decoded) == required and used == set(wiring), "packet CFG/operand wiring mismatch")
    return {"asset": ASSET_NAME, "code_words": len(code), "reserved_ticks": 128,
            "function_id": FUNCTION_ID,
            "input_fifos": 2, "output_fifos": 0, "ei_words": 1, "i_words": 6,
            "pcm_heap_bytes": 0, "frame_rate_hz": 44100, "packet_max_frames": 4094,
            "packet_layout": "count,N PCM words,zero pad iff N even; each lane four-byte aligned",
            "tick_basis": "conservative UNMEASURED reservation; native admission required",
            "sha256": hashlib.sha256(blob).hexdigest(), "bytes": len(blob)}


def emit():
    blob = encode(instrument())
    validate(blob)
    return blob


def default_fixedmono():
    root = Path(__file__).resolve().parents[1]
    marker = root / ".devkit-path"
    devkit = os.environ.get("TDO_DEVKIT_PATH")
    if not devkit and marker.is_file():
        devkit = marker.read_text().strip()
    _require(bool(devkit), "supply --sdk-fixedmono or configure TDO_DEVKIT_PATH/.devkit-path")
    return Path(devkit) / "takeme/System/Audio/dsp/fixedmonosample.dsp"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("emit", help="write authored asset and print provenance JSON")
    build.add_argument("output", type=Path)
    build.add_argument("--sdk-fixedmono", type=Path)
    check = sub.add_parser("inspect", help="independently validate an authored asset")
    check.add_argument("input", type=Path)
    roundtrip = sub.add_parser("roundtrip", help="check the hash-bound actual SDK ABI")
    roundtrip.add_argument("input", nargs="?", type=Path)
    args = parser.parse_args()
    if args.command == "roundtrip":
        print(json.dumps({"fixedmono_sha256": fixedmono_roundtrip(args.input or default_fixedmono()),
                          "lossless_roundtrip": True}, sort_keys=True))
        return
    if args.command == "inspect":
        print(json.dumps(validate(args.input.read_bytes()), sort_keys=True))
        return
    sdk = args.sdk_fixedmono or default_fixedmono()
    digest = fixedmono_roundtrip(sdk)
    blob = emit()
    info = validate(blob)
    info.update({"fixedmono_sha256": digest, "fixedmono_path": str(sdk.resolve()),
                 "source_anchors": SOURCE_ANCHORS, "emitter_sha256":
                 hashlib.sha256(Path(__file__).read_bytes()).hexdigest()})
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(blob)
    print(json.dumps(info, sort_keys=True))


if __name__ == "__main__":
    main()
