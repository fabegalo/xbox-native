"""Synthetic tests for the optional Windows host. No SDK, BIOS or game required."""
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/aot"))
import audio_mmio
import handoff
import disc
import discover
import prepare
import portable


def sequence(address, pointer, posted):
    def word(value):
        return struct.pack("<I", value)
    slot = word(address)
    return (b"\x8b\x3d" + slot + b"\x0f\x84" + word(90) + b"\x8b\x87" + word(pointer)
            + bytes.fromhex("8b 08 8b 47 18 8b d0 2b d1 8b c8 2b ce 3b ca 0f 83")
            + word(50) + b"\x8b\x97" + word(pointer) + b"\x8b\x7f\x18"
            + b"\x8b\x35" + slot + b"\x6a\x02\xe8" + word(16)
            + b"\x8b\x86" + word(128) + b"\x8b\x8e" + word(posted)
            + bytes.fromhex("2b c8 83 f9 02 72 11"))


def resolve(code, writable=True):
    return discover.bindings(code, [
        dict(name="D3D", executable=True, writable=False, raw_addr="0", raw_size=len(code)),
        dict(name=".data", writable=writable, virtual_addr="0x2000", virtual_size=1024),
    ])


class Preparation(unittest.TestCase):
    @unittest.skipUnless(importlib.util.find_spec("capstone"), "optional AOT decoder")
    def test_split_frame_recovery(self):
        # The second byte of FLD ST(2) also decodes as RET imm16.
        def recover(tail, middle=4, callers=(), executable=True):
            code = bytes.fromhex("55 8b ec d9 c2 " + tail)
            sections = [dict(executable=executable, virtual_addr="0x4000",
                             raw_addr="0x2", raw_size=len(code))]
            rows = [dict(start="0x4000", end="0x4005", size=5, has_prologue=True),
                    dict(start=hex(0x4000 + middle), detection_method="call_target",
                         called_by=callers),
                    dict(start=hex(0x4000 + len(code)))]
            count = discover.complete_frames(b"xx" + code, sections, rows)
            self.assertEqual(rows[0]["size"], len(code) if count else 5)
            self.assertEqual(int(rows[0]["end"], 0), 0x4000 + rows[0]["size"])
            self.assertEqual(rows[1]["start"], hex(0x4000 + middle))
            return count

        body = "dd d8 74 01 90 c9 c2 0c 00"
        self.assertEqual(recover(body), 1)
        self.assertEqual(recover(body, middle=3), 0)
        self.assertEqual(recover(body, callers=["0x5000"]), 0)
        self.assertEqual(recover(body, executable=False), 0)
        self.assertEqual(recover("dd d8 74 7f c9 c3"), 0)
        self.assertEqual(recover("dd d8 c3 90 c9 c3"), 0)
        self.assertEqual(recover("dd d8 c9 c2 0c"), 0)
        self.assertEqual(recover("dd d8 e8 00 00 00 00 c9 c3"), 0)
        self.assertEqual(recover("dd d8 e8 02 00 00 00 c9 c3"), 1)

    def test_existing_tools_require_no_setup(self):
        with patch.object(portable, "development_environment", return_value={"PATH": "system"}), \
                patch.object(portable, "request_build_tools") as request, patch.dict("os.environ"):
            portable.configure()
            request.assert_not_called()
            self.assertEqual(portable.os.environ["PATH"].split(portable.os.pathsep)[:2],
                             [str(portable.TOOLS / "llvm/bin"), str(portable.TOOLS)])

    def test_missing_tools_are_rechecked(self):
        with patch.object(portable, "development_environment", side_effect=[None, None]), \
                patch.object(portable, "request_build_tools") as request:
            with self.assertRaises(RuntimeError):
                portable.configure()
            request.assert_called_once_with()

    def test_private_sdk_hash_mismatch(self):
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(prepare, "ROOT", Path(folder) / "aot"):
                sdk = Path(folder) / "tools" / ("xboxrecomp-" + prepare.SDK_REV)
                sdk.mkdir(parents=True)
                (sdk / "extra.py").touch()
                with self.assertRaisesRegex(ValueError, "sources changed"):
                    prepare.toolchain(sdk)

    def test_relocated_device_and_members(self):
        for slot, ptr, posted in [(0x2000, 44, 88), (0x2028, 48, 80)]:
            code = sequence(slot, ptr, posted)
            self.assertEqual(resolve(code), (slot, 24, ptr, posted, 128))

    def test_invalid_layouts(self):
        valid = sequence(0x2000, 44, 88)
        for bad in [valid[:-5], valid + sequence(0x2010, 48, 80),
                    sequence(0x1000, 44, 88), sequence(0x2010, 44, 128),
                    sequence(0x2010, 47, 88), valid.replace(b"\x8b\x97", b"\x90\x90")]:
            with self.assertRaises(ValueError):
                resolve(bad)
        with self.assertRaises(ValueError):
            resolve(valid, False)

    def test_unsupported_call_does_not_skip_guest_code(self):
        code = "void sub_f(void) { RECOMP_STUB_HIT(0x1234u); g_esp += 4; }"
        actual = discover.strict_stubs(code)
        self.assertIn('recomp_unimpl("unresolved AOT target", 0x1234u)', actual)
        with self.assertRaises(ValueError):
            discover.strict_stubs(code.replace("void sub_f", "int sub_f"))

    def test_semaphore_requires_matching_issuer(self):
        issue = bytes.fromhex("8b 7e 18 70 1d 04 00 89 78 04")
        wait = bytes.fromhex("56 8b 35 28 20 00 00 57 8b f8 8b 46 1c 8b 08 8b 46 18 "
                             "8b d0 2b d1 8b c8 2b cf 3b ca 0f 83 00 00 00 00 3b f8 75 07 6a 00 e8")
        self.assertEqual(resolve(issue + wait), (0x2028, 24, 28, 0, 0))
        for code in [wait, issue.replace(b"\x18", b"\x14") + wait]:
            with self.assertRaises(ValueError):
                resolve(code)

    def test_frame_counter_tracks_device_and_fields(self):
        def accessor(offset):
            return (b"\xa1" + struct.pack("<I", 0x2040) + b"\x8b\x90" + struct.pack("<I", offset)
                    + bytes.fromhex("8b 4c 24 04 89 51 04 f7 80") + struct.pack("<I", offset - 12)
                    + bytes.fromhex("00 00 20 01 74 15 56 8b b0") + struct.pack("<I", offset + 16))
        code = accessor(96) + accessor(128)
        sections = [dict(name="D3D", executable=True, raw_addr="0", raw_size=len(code))]
        self.assertEqual(discover.frame_counter(accessor(96), sections, 0x2040), 96)
        self.assertEqual(discover.frame_counter(code, sections, 0x2030), 0)
        with self.assertRaises(ValueError):
            discover.frame_counter(code, sections, 0x2040)

    def test_disc_names(self):
        self.assertEqual(disc.component("sound bank"), "sound bank")
        self.assertEqual(disc.component("COM10.xbe"), "COM10.xbe")
        for name in ("", ".", "..", "x.. ", "/root", "C:system", "x\\y", "nul.bin",
                     "Lpt1.xbe", "CON", "file.", "a\0"):
            with self.assertRaises(ValueError):
                disc.component(name)

    def test_handoff_is_closed_over_prepared_images(self):
        images = {"next.xbe": ()}

        def page(name):
            return (bytes(8) + name + b"\0").ljust(4096, b"\0")

        self.assertEqual(handoff.requested(page(rb"\Device\CdRom0;NEXT.xbe"), images), "next.xbe")
        for bad in (bytes(9), bytes(4096), page(rb"\Device\CdRom0;unprepared.xbe"),
                    page(rb"\Device\CdRom0;..\next.xbe"), page(rb"C:\next.xbe")):
            with self.assertRaises(ValueError):
                handoff.requested(bad, images)

    def test_supervisor_only_follows_guest_requests(self):
        with tempfile.TemporaryDirectory() as folder:
            bundle = Path(folder)
            (bundle / "state").mkdir()
            images = {"system.xbe": ("a", "x"), "default.xbe": ("b", "y")}
            events = []
            paths = [rb"\Device\CdRom0;default.xbe", rb"\Device\Harddisk0\Partition2;system.xbe"]

            def child(command, cwd, env):
                self.assertEqual(cwd, bundle)
                if events:
                    self.assertEqual(Path(env["XBOX_NATIVE_IN"]).read_bytes(), events[-1][1])
                if len(events) < len(paths):
                    page = (bytes(8) + paths[len(events)]).ljust(4096, b"\0")
                    Path(env["XBOX_NATIVE_OUT"]).write_bytes(page)
                else:
                    page = None
                events.append((command[0], page))
                return 0

            with patch.object(handoff.sp, "call", child):
                self.assertEqual(handoff.launch(bundle, images, "system.xbe", {}, "system.xbe"), 0)
            self.assertEqual([x for x, _ in events], ["a", "b", "a"])
            self.assertEqual(list((bundle / "state").iterdir()), [])

    def test_ac97_control_stores(self):
        for channel in range(8):
            address = 0xFEC0010B + channel * 16
            code = f"MEM8(ecx + {address - 2**32}) = 2;"
            actual = audio_mmio.lower_audio(code)
            self.assertIn("native_ac97_write(ecx + ", actual)
            self.assertEqual(audio_mmio.lower_audio(actual), actual)
        for code in ("MEM8(ecx + -4) = 2;", "MEM8(0xFEC0010A) = 2;",
                     "MEM8(0xFEC0018B) = 2;", "eax = MEM8(0xFEC0010B);"):
            self.assertEqual(audio_mmio.lower_audio(code), code)

    def test_table_leaf_requires_two_known_neighbors(self):
        from types import SimpleNamespace
        import callbacks

        def decode(code, address, count):
            if code.startswith(b"\x0c\xff\xc3"):
                return [SimpleNamespace(mnemonic=op) for op in ("or", "ret")]
            return []

        for base in (0x1000, 0x2040):
            data = bytes.fromhex("90 0c ff c3 90") + struct.pack("<III", base, base + 1, base + 4)
            sections = [dict(name=".text", raw_addr="0", raw_size=5, virtual_addr=hex(base),
                             executable=True), dict(name=".rdata", raw_addr="5", raw_size=12)]
            known = {base, base + 4}
            self.assertEqual(callbacks.recover(data, sections, known, decode), {base + 1})
            self.assertFalse(callbacks.recover(data, sections, {base}, decode))
            self.assertFalse(callbacks.recover(bytes(5) + data[5:], sections, known, decode))

    def test_root_modules(self):
        files = ["default.xbe", "Next.XBE", "other.xbe", "textures/a.xbe", "track.wav"]
        self.assertEqual(disc.modules("DEFAULT.XBE", files, []), ["Next.XBE", "other.xbe"])
        self.assertEqual(disc.modules("default.xbe", files, ["next.xbe"]), ["Next.XBE"])
        self.assertEqual(disc.modules("system.xbe", files, []), [])
        with self.assertRaises(ValueError):
            disc.modules("default.xbe", files, ["../next.xbe"])

    def test_environment(self):
        with patch.dict("os.environ", {"RECOMP_PAD_SCRIPT": "1:a", "RECOMP_FB_DUMP": "out"}):
            self.assertNotIn("RECOMP_PAD_SCRIPT", prepare.settings(True))
            self.assertNotIn("RECOMP_FB_DUMP", prepare.settings(True))
            self.assertNotIn("RECOMP_FB_WINDOW", prepare.settings(False))
            self.assertEqual(prepare.settings(True)["RECOMP_FB_WINDOW"], "1")

    def test_invalidation_and_state(self):
        with tempfile.TemporaryDirectory() as folder:
            bundle = Path(folder)
            (bundle / "media").mkdir()
            (bundle / "state").mkdir()
            files = [bundle / "source.xbe", bundle / prepare.HOST, bundle / "media/font"]
            for path in files:
                path.write_bytes(b"original")
            expected = prepare.identities(bundle)
            (bundle / "receipt.json").write_text(json.dumps({"identity": expected}))
            (bundle / "state/user").write_bytes(b"save")
            self.assertEqual(prepare.identities(bundle), expected)
            for path in files:
                path.write_bytes(b"changed")
                with self.assertRaises(ValueError):
                    prepare.run(bundle)
                path.write_bytes(b"original")


if __name__ == "__main__":
    unittest.main()
