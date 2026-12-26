#!/usr/bin/env python3
"""Original-Opera dual-FIFO object/behavior regressions (no native proof).

Run: python3 tools/tests/test_stereo_dsp.py
The SDK fixedmono asset is required, never copied into this repository.
"""
import copy
from collections import deque
import importlib.util
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("stereo_dsp", ROOT / "tools/stereo_dsp.py")
DSP = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(DSP)


def relocate(model, allocations):
    """Independent implementation of original loader DRLC (not emitter helper)."""
    words = list(model["code"])
    for attribute, flags, width, bit, subcode, resource, start in model["relocations"]:
        if (width, bit, subcode) != (10, 0, 0):
            raise ValueError("unexpected relocation")
        name = model["names"][resource]
        value = allocations[name]
        if model["resources"][resource][0] == 6:
            value += (0xF0, 0xD0)[attribute]
        site = start
        while True:
            old = words[site] & 0x3FF
            words[site] = (words[site] & ~0x3FF) | (value + old if flags & 1 else value)
            if flags != 2 or old == 0:
                break
            site = old
    return words


class Machine:
    """Independent bounded core-field interpreter; NOT timing/hardware proof."""
    def __init__(self, model, allocations, left=(), right=(), amplitude=32767):
        self.model, self.allocations = model, allocations
        self.words = relocate(model, allocations)
        self.queues = (deque(left), deque(right))
        self.memory = {allocations["Amplitude"]: amplitude,
                       allocations["LeftOutput"]: 1234, allocations["RightOutput"]: -4321}
        self.start()

    def start(self):
        for many, flags, resource, reserved, value in self.model["initializers"]:
            assert (many, flags, reserved) == (1, 2, 0)
            self.memory[self.allocations[self.model["names"][resource]]] = value

    @staticmethod
    def signed(value):
        value &= 0xFFFF
        return value - 65536 if value & 0x8000 else value

    def frame(self, statuses=None):
        reads, outputs = [], []
        self.pcm_writes = []
        a = self.allocations
        fifo_addresses = (0xF0 + a["LeftInFIFO"], 0xF0 + a["RightInFIFO"])
        status_addresses = (0xD0 + a["LeftInFIFO"], 0xD0 + a["RightInFIFO"])

        def read_address(address):
            if address in status_addresses:
                lane = status_addresses.index(address)
                return statuses[lane] if statuses is not None else 0x8000 | min(len(self.queues[lane]), 8)
            if address in fifo_addresses:
                lane = fifo_addresses.index(address)
                assert self.queues[lane], "unguarded FIFO underflow"
                value = self.queues[lane].popleft()
                reads.append((lane, value))
                return value & 0xFFFF
            return self.memory[address] & 0xFFFF

        pc, accumulator, negative, overflow = 0, 0, False, False
        for _ in range(64):
            instruction = self.words[pc]
            pc += 1
            if instruction == 0x8380:
                return ((self.memory[a["LeftOutput"]], self.memory[a["RightOutput"]]),
                        reads, outputs)
            control = instruction & 0xFC00
            if control in (0x8400, 0xB400, 0xD400, 0xE000):
                take = (control == 0x8400 or
                        (control == 0xB400 and accumulator == 0) or
                        (control == 0xD400 and accumulator != 0) or
                        (control == 0xE000 and negative != overflow))
                if take:
                    pc = (instruction & 0x3FF) - a["Entry"]
                continue
            assert not instruction & 0x8000
            count = (instruction >> 13) & 3
            multiply = bool(instruction & 0x1000)
            mux_a, mux_b = (instruction >> 10) & 3, (instruction >> 8) & 3
            operation = (instruction >> 4) & 15
            assert instruction & 15 == 0
            values, writeback, last_address = [], None, None
            for operand in self.words[pc:pc + count]:
                if operand & 0xE000 == 0xC000:
                    values.append(operand & 0x1FFF)
                    last_address = None
                else:
                    assert operand & ~0x3FF in (0x8000, 0x8800)
                    last_address = operand & 0x3FF
                    values.append(read_address(last_address))
                    if operand & 0x800:
                        writeback = last_address
            pc += count
            requests = ({mux_a, mux_b} & {1, 2})
            needed = len(requests) + (2 if 3 in (mux_a, mux_b) else 0)
            if count > needed and writeback is None:
                writeback = last_address
            product = 0
            index = 0
            if multiply:
                product = (self.signed(values[0]) * self.signed(values[1]) * 2) & 0xFFFFFFFF
                index = 2
            alu_values = {0: accumulator, 3: product}
            for request in (1, 2):
                if request in requests:
                    alu_values[request] = values[index] << 16
                    index += 1
            left, right = alu_values[mux_a], alu_values[mux_b]
            overflow = False
            if operation in (0, 8):
                accumulator = left
            elif operation == 9:
                accumulator = left ^ 0xFFFFFFFF
            elif operation == 10:
                accumulator = left & right
            elif operation == 4:
                accumulator = (left - right) & 0xFFFFFFFF
                overflow = bool(((left ^ right) & (left ^ accumulator)) & 0x80000000)
            else:
                raise AssertionError("unsupported arithmetic")
            negative = bool(accumulator & 0x80000000)
            if writeback is not None:
                self.memory[writeback] = self.signed(accumulator >> 16)
                if writeback in (a["LeftOutput"], a["RightOutput"]):
                    outputs.append(writeback)
                    if multiply:
                        self.pcm_writes.append(self.memory[writeback])
        raise AssertionError("program did not terminate")


def packet(samples):
    """Independent authored wire fixture, never an SDK payload."""
    return [len(samples), *samples] + ([0] if len(samples) % 2 == 0 else [])


class OriginalAbiTests(unittest.TestCase):
    def test_actual_hash_bound_sdk_fixedmono_roundtrip(self):
        path = DSP.default_fixedmono()
        self.assertEqual(DSP.fixedmono_roundtrip(path), DSP.FIXEDMONO_SHA256)
        blob = path.read_bytes()
        self.assertEqual(DSP.encode(DSP.decode(blob)), blob)
        model = DSP.decode(blob)
        self.assertFalse(model["name_terminated"])
        self.assertEqual(model["name"], "fixedmonosample.dsp")

    def test_native_function_identity_admission(self):
        # Original audio_instr.c:1311-1315 marks DFID_FOUND only for ID > 0;
        # :1009-1017 rejects a DSPP-only template without it as AF_ERR_BADOFX.
        # The released SDK fixedmono uses ID 16, not the old emitter's zero.
        original = DSP.emit()
        offset = original.index(b"DHDR") + 8
        identity = struct.unpack_from(">i", original, offset)[0]
        self.assertEqual(identity, int.from_bytes(b"JZP3", "big"))
        self.assertNotEqual(identity, DSP.decode(DSP.default_fixedmono().read_bytes())["header"][0])
        for rejected in (0, -1):
            blob = bytearray(original)
            struct.pack_into(">i", blob, offset, rejected)
            with self.subTest(function_id=rejected):
                with self.assertRaisesRegex(ValueError, "positive FunctionID"):
                    DSP.decode(bytes(blob))

    def test_unknown_sdk_revision_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixedmonosample.dsp"
            blob = bytearray(DSP.default_fixedmono().read_bytes())
            blob[-1] ^= 1
            path.write_bytes(blob)
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                DSP.fixedmono_roundtrip(path)

    def test_original_fixedmono_list_relocations(self):
        model = DSP.decode(DSP.default_fixedmono().read_bytes())
        allocations = {"Output": 0x108, "InFIFO": 7, "Amplitude": 8,
                       "Entry": 0x20, "Ticks": 0}
        self.assertEqual(relocate(model, allocations),
                         [0x7C80, 0x80F7, 0x8008, 0x8108, 0x8380, 0x8000])

    def test_unknown_or_malformed_structures_rejected(self):
        original = DSP.emit()
        cases = [original[:-1], original + b"\0", b"FORM" + b"\0" * 8,
                 original.replace(b"3INS", b"3IN2", 1),
                 original.replace(b"DRSC", b"XXXX", 1)]
        padding = bytearray(original)
        # Outer NAME is odd-sized; IFF's physical alignment byte must be zero.
        size = struct.unpack_from(">I", original, 16)[0]
        if size & 1:
            padding[20 + size] = 1
            cases.append(bytes(padding))
        for blob in cases:
            with self.subTest(blob=blob[:20]):
                with self.assertRaises(ValueError):
                    DSP.decode(blob)

    def test_relocation_cycles_bounds_and_overlap_rejected(self):
        for replacement in ((0, 0, 10, 0, 0, 99, 1),
                            (0, 0, 10, 0, 0, 2, 99),
                            (0, 0, 11, 0, 0, 2, 1)):
            model = copy.deepcopy(DSP.instrument())
            model["relocations"] = (replacement,) + model["relocations"][1:]
            with self.subTest(relocation=replacement):
                with self.assertRaises(ValueError):
                    DSP.encode(model)
        model = DSP.instrument()
        model["relocations"] += (model["relocations"][0],)
        with self.assertRaisesRegex(ValueError, "overlapping"):
            DSP.encode(model)
        model = DSP.decode(DSP.default_fixedmono().read_bytes())
        model["code"] = (0x7C80, 0x8001, 0x8000, 0x8000, 0x8380, 0x8000)
        with self.assertRaisesRegex(ValueError, "chain"):
            DSP.encode(model)


class AuthoredInstrumentTests(unittest.TestCase):
    def setUp(self):
        self.model = DSP.decode(DSP.emit())
        self.allocations = {"LeftOutput": 0x108, "RightOutput": 0x10F,
                            "LeftInFIFO": 3, "RightInFIFO": 11,
                            "Amplitude": 0x20, "Entry": 0x100, "Ticks": 0,
                            "Remaining": 0x120, "Pad": 0x121,
                            "HeaderLeft": 0x122, "HeaderRight": 0x123}

    def machine(self, left=(), right=(), amplitude=32767):
        return Machine(self.model, self.allocations, left, right, amplitude)

    def test_complete_structure_and_budget(self):
        blob = DSP.emit()
        self.assertEqual(blob, DSP.emit())
        report = DSP.validate(blob)
        self.assertLessEqual(report["code_words"], 128)
        self.assertLessEqual(report["reserved_ticks"], 128)
        self.assertLessEqual(report["code_words"], 512)
        self.assertLessEqual(report["reserved_ticks"], 565)
        self.assertEqual(report["input_fifos"], 2)
        self.assertLessEqual(report["ei_words"], 1)
        self.assertLessEqual(report["i_words"], 8)
        self.assertEqual(report["pcm_heap_bytes"], 0)
        fields, name, target = self.model["knob"]
        self.assertEqual((fields, name), ((0, 0, 32767, 32767, 1), "Amplitude"))
        self.assertEqual(self.model["names"][target[0]], "Amplitude")
        resets = {self.model["names"][row[2]] for row in self.model["initializers"]}
        self.assertEqual(resets, {"Remaining", "Pad", "HeaderLeft", "HeaderRight",
                                  "LeftOutput", "RightOutput"})

    def test_both_ready_barriers_and_exact_q15(self):
        for statuses in ((0, 0), (2, 0), (0, 2), (1, 2), (2, 1),
                         (0x8000, 0x4002), (0xFFF2, 0xFFF1)):
            machine = self.machine(packet([-32768]), packet([32767]))
            output, reads, writes = machine.frame(statuses)
            self.assertEqual(output, (0, 0))
            self.assertEqual(len(writes), 2)
            self.assertTrue(all(value == 1 for lane, value in reads), "PCM consumed before both ready")
            self.assertEqual(machine.frame()[0], (-32767, 32766))
        for amplitude in (0, 1, 0x4000, 0x7FFF):
            for left, right in ((-32768, 32767), (-1, 1), (12345, -23456), (0, 0)):
                with self.subTest(amplitude=amplitude, left=left, right=right):
                    machine = self.machine(packet([left]), packet([right]), amplitude)
                    output, reads, writes = machine.frame()
                    self.assertEqual(output, ((left * amplitude) >> 15, (right * amplitude) >> 15))
                    self.assertEqual([value for lane, value in reads if lane == 0], [1, left])
                    self.assertEqual([value for lane, value in reads if lane == 1], [1, right])
                    self.assertEqual(len(writes), 2)
                    self.assertFalse(any(machine.queues))
        machine = self.machine(packet([10, 20]), packet([-10, -20]))
        machine.frame()
        for statuses in ((0, 0), (1, 0), (0, 1), (0x8000, 0x4001)):
            self.assertEqual(machine.frame(statuses), ((9, -10), [], []))
        output, reads, writes = machine.frame()
        self.assertEqual(output, (19, -20))
        self.assertEqual(reads, [(0, 20), (1, -20), (0, 0), (1, 0)])
        self.assertEqual(len(writes), 2)

    def test_every_legal_fifo_pair_and_relocated_branches(self):
        for left in range(13):
            for right in range(13):
                if left == right:
                    continue
                allocations = dict(self.allocations, LeftInFIFO=left, RightInFIFO=right)
                machine = Machine(self.model, allocations, packet([-100]), packet([100]))
                self.assertEqual(machine.frame()[0], (-100, 99))

    def test_partial_full_packets_and_transitions_have_no_extra_frames(self):
        sizes = (1, 2, 4093, 4094, 2, 1)
        left, right, expected = [], [], []
        for packet_index, size in enumerate(sizes):
            lane_left = [((index + packet_index * 31) % 65536) - 32768 for index in range(size)]
            lane_right = [-value - 1 for value in lane_left]
            left.extend(packet(lane_left))
            right.extend(packet(lane_right))
            expected.extend(((l * 32767) >> 15, (r * 32767) >> 15)
                            for l, r in zip(lane_left, lane_right))
        machine = self.machine(left, right)
        actual = []
        for _ in expected:
            output, reads, writes = machine.frame()
            self.assertEqual(len(writes), 2, "packet header/pad inserted an audible hold frame")
            self.assertTrue(reads)
            actual.append(output)
        self.assertEqual(actual, expected)
        self.assertFalse(any(machine.queues), "count/pad was left behind")
        self.assertEqual(machine.memory[self.allocations["Remaining"]], 0)
        output, reads, writes = machine.frame()
        self.assertEqual(output, (0, 0))
        self.assertEqual(reads, [])
        self.assertEqual(len(writes), 2)

    def test_cpu_startup_zeros_and_start_state_reset(self):
        machine = self.machine([0, 0] + packet([100]), [0, 0] + packet([-100]))
        for _ in range(2):
            output, reads, writes = machine.frame()
            self.assertEqual(output, (0, 0))
            self.assertEqual(sorted(reads), [(0, 0), (1, 0)])
            self.assertEqual(len(writes), 2)
        self.assertEqual(machine.frame()[0], (99, -100))
        machine.memory[self.allocations["Remaining"]] = 4094
        machine.memory[self.allocations["Pad"]] = 1
        machine.memory[self.allocations["HeaderLeft"]] = 1
        machine.memory[self.allocations["HeaderRight"]] = 2
        machine.start()
        self.assertEqual(machine.memory[self.allocations["Remaining"]], 0)
        self.assertEqual(machine.memory[self.allocations["Pad"]], 0)
        self.assertEqual(machine.memory[self.allocations["LeftOutput"]], 0)
        self.assertEqual(machine.memory[self.allocations["RightOutput"]], 0)
        self.assertEqual(machine.memory[self.allocations["HeaderLeft"]], 0)
        self.assertEqual(machine.memory[self.allocations["HeaderRight"]], 0)
        machine.queues[0].extend(packet([200, 300]))
        machine.queues[1].extend(packet([-200, -300]))
        self.assertEqual(machine.frame()[0], (199, -200))
        self.assertEqual(machine.frame()[0], (299, -300))
        self.assertFalse(any(machine.queues))

    def test_independent_leading_zeros_preserve_all_pcm_and_packet_boundaries(self):
        left_pcm, right_pcm = [100, 200, 300, 400, 500, 600], [-101, -201, -301, -401, -501, -601]
        left_wire, right_wire = [], []
        for start, stop in ((0, 1), (1, 3), (3, 4), (4, 6)):
            left_wire.extend(packet(left_pcm[start:stop]))
            right_wire.extend(packet(right_pcm[start:stop]))
        expected = [((left * 32767) >> 15, (right * 32767) >> 15)
                    for left, right in zip(left_pcm, right_pcm)]
        for left_zero, right_zero in ((False, False), (True, False), (False, True), (True, True)):
            with self.subTest(left_zero=left_zero, right_zero=right_zero):
                machine = self.machine(([0] if left_zero else []) + left_wire,
                                       ([0] if right_zero else []) + right_wire)
                if left_zero or right_zero:
                    output, reads, writes = machine.frame()
                    self.assertEqual(output, (0, 0))
                    self.assertEqual(len(writes), 2)
                    self.assertEqual(len(reads), 2)
                    self.assertEqual(machine.memory[self.allocations["HeaderLeft"]],
                                     0 if left_zero else 1)
                    self.assertEqual(machine.memory[self.allocations["HeaderRight"]],
                                     0 if right_zero else 1)
                for pair in expected:
                    output, reads, writes = machine.frame()
                    self.assertEqual(output, pair)
                    self.assertEqual(len(writes), 2, "valid packet boundary stalled")
                self.assertFalse(any(machine.queues), "retained header or PCM was dropped")

    def test_zero_header_after_pcm_clears_stale_output_without_extra_reads(self):
        machine = self.machine(packet([100]) + [0, 0], packet([-100]) + [0, 0])
        self.assertEqual(machine.frame()[0], (99, -100))
        output, reads, writes = machine.frame()
        self.assertEqual(output, (0, 0))
        self.assertEqual(sorted(reads), [(0, 0), (1, 0)])
        self.assertEqual(len(writes), 2)
        output, reads, writes = machine.frame()
        self.assertEqual(output, (0, 0))
        self.assertEqual(reads, [])
        self.assertEqual(len(writes), 2)

    def test_actual_empty_fifos_and_asymmetric_aligned_refills_preserve_packets(self):
        # No status overrides: the VM observes the ACTUAL deques, including empty
        # lanes after independently retained headers. CPU DMA publishes two-word
        # units, so final even PCM+pad arrive together as required by the format.
        sizes = (2, 1, 64, 3, 2, 1)
        expected = []
        wire = [[], []]
        for packet_index, count in enumerate(sizes):
            left = [1200 + packet_index * 101 + i * 7 for i in range(count)]
            right = [-2300 - packet_index * 103 - i * 11 for i in range(count)]
            wire[0].extend(packet(left))
            wire[1].extend(packet(right))
            expected.extend(((l * 32767) >> 15, (r * 32767) >> 15)
                            for l, r in zip(left, right))
        machine = self.machine()
        positions = [0, 0]
        actual = []
        empty_lane_frames = 0
        for frame in range(2000):
            for lane, period in ((0, 5), (1, 7)):
                if (frame % period == lane and len(machine.queues[lane]) <= 6 and
                        positions[lane] < len(wire[lane])):
                    start = positions[lane]
                    machine.queues[lane].extend(wire[lane][start:start + 2])
                    positions[lane] += 2
            if not all(machine.queues):
                empty_lane_frames += 1
            machine.frame()
            if machine.pcm_writes:
                self.assertEqual(len(machine.pcm_writes), 2, "one lane played without its partner")
                actual.append(tuple(machine.pcm_writes))
            if len(actual) == len(expected):
                break
        self.assertGreater(empty_lane_frames, 0)
        self.assertEqual(actual, expected, "header/pad reached PCM or a sample was lost")
        self.assertEqual(positions, [len(lane) for lane in wire])
        self.assertFalse(any(machine.queues))

    def test_independent_validator_rejects_semantic_corruption(self):
        code = self.model["code"]
        status_site = next(row[6] for row in self.model["relocations"] if row[0] == 1)
        branch_site = next(row[6] for row in self.model["relocations"] if row[1] == 1)
        multiply_site = next(index for index, word in enumerate(code) if word == 0x7C80)
        writeback_site = next(row[6] for row in self.model["relocations"]
                              if code[row[6]] & ~0x3FF == 0x8800)
        for offset, replacement in ((status_site - 1, code[status_site - 1] ^ 0x40),
                                    (status_site + 1, 0xC0FF),
                                    (branch_site, (code[branch_site] & ~0x3FF) | (len(code) - 2)),
                                    (multiply_site, code[multiply_site] | 2),
                                    (writeback_site + 1, 0xC002)):
            model = copy.deepcopy(self.model)
            words = list(model["code"])
            words[offset] = replacement
            model["code"] = tuple(words)
            with self.subTest(offset=offset):
                with self.assertRaises(ValueError):
                    DSP.validate(DSP.encode(model))
        model = copy.deepcopy(self.model)
        relocs = list(model["relocations"])
        status_relocation = next(index for index, row in enumerate(relocs) if row[0] == 1)
        row = list(relocs[status_relocation])
        row[5] = model["names"].index("RightInFIFO")
        relocs[status_relocation] = tuple(row)
        model["relocations"] = tuple(relocs)
        with self.assertRaisesRegex(ValueError, "wiring"):
            DSP.validate(DSP.encode(model))
        model = copy.deepcopy(self.model)
        resources = list(model["resources"])
        tick_resource = model["names"].index("Ticks")
        resources[tick_resource] = (8, 129, 0, 0)
        model["resources"] = tuple(resources)
        with self.assertRaisesRegex(ValueError, "budget"):
            DSP.validate(DSP.encode(model))
        for initializers in ((), ((1, 2, 7, 0, 0),), ((1, 1, 7, 0, 0),),
                             ((1, 2, 7, 0, 0), (1, 2, 8, 0, 0))):
            model = copy.deepcopy(self.model)
            model["initializers"] = initializers
            with self.assertRaises(ValueError):
                DSP.validate(DSP.encode(model))

    def test_cli_determinism_and_provenance(self):
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / name for name in ("first.dsp", "second.dsp")]
            reports = []
            for path in paths:
                result = subprocess.run([sys.executable, str(ROOT / "tools/stereo_dsp.py"),
                                         "emit", str(path), "--sdk-fixedmono",
                                         str(DSP.default_fixedmono())], check=True,
                                        capture_output=True, text=True)
                reports.append(json.loads(result.stdout))
            self.assertEqual(paths[0].read_bytes(), paths[1].read_bytes())
            self.assertEqual(reports[0], reports[1])
            self.assertEqual(reports[0]["asset"], "fixeddualmono.dsp")
            self.assertEqual(reports[0]["fixedmono_sha256"], DSP.FIXEDMONO_SHA256)
            self.assertTrue(reports[0]["source_anchors"])
            result = subprocess.run([sys.executable, str(ROOT / "tools/stereo_dsp.py"),
                                     "inspect", str(paths[0])], check=True,
                                    capture_output=True, text=True)
            self.assertEqual(json.loads(result.stdout), DSP.validate(paths[0].read_bytes()))


if __name__ == "__main__":
    unittest.main()
