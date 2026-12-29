"""Synthetic tests for the optional Windows host. No SDK, BIOS or game required."""
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/aot"))
import audio_mmio
import callbacks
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
    def test_callback_selector(self):
        from capstone import Cs, CS_ARCH_X86, CS_MODE_32
        cs = Cs(CS_ARCH_X86, CS_MODE_32)
        cs.detail = True
        for base in (0x1000, 0x180000):
            left, right = base + 32, base + 48
            code = bytearray(b"\xcc" * 64)
            code[:16] = (b"\x85\xc0\x74\x06\xb8" + struct.pack("<I", left)
                         + b"\xc3\xb8" + struct.pack("<I", right) + b"\xc3")
            code[32:37] = code[48:53] = b"\x8b\x44\x24\x04\xc3"

            def found(known):
                return set(callbacks.returned_methods(bytes(code), base, known, cs.disasm))

            self.assertEqual(found({base, left}), {right})
            self.assertFalse(found({base}))
            code[51] = 8
            self.assertFalse(found({base, left}))
            code[51] = 4
            code[3] = 5
            self.assertFalse(found({base, left}))

    @unittest.skipUnless(importlib.util.find_spec("capstone"), "optional AOT decoder")
    def test_callback_tables(self):
        from capstone import Cs, CS_ARCH_X86, CS_MODE_32
        cs = Cs(CS_ARCH_X86, CS_MODE_32)
        cs.detail = True
        base, table = 0x2000, 0x4000
        left, right, thunk, leaf = [base + i for i in (64, 80, 96, 120)]
        known = {base, left, right}
        sections = [
            dict(name=".text", executable=True, raw_addr="0", raw_size=128, virtual_addr=hex(base)),
            dict(name=".rdata", raw_addr="128", raw_size=12),
            dict(name=".data", raw_addr="140", raw_size=0, virtual_addr=hex(table),
                 writable=True, virtual_size=64),
        ]

        def resolve(target=left, neighbor=right, repeated=True, leaf_code=b"\x0c\xff\xc3"):
            # A table populated by a constructor and a read-only method table.
            code = bytearray(b"\xcc" * 128)
            init = (b"\xb9" + struct.pack("<I", thunk)
                    + b"\xc7\x05" + struct.pack("<II", table, left)
                    + b"\x89\x0d" + struct.pack("<I", table + 4)
                    + b"\xc7\x05" + struct.pack("<II", table + 8, neighbor))
            if repeated:
                init += b"\x89\x0d" + struct.pack("<I", table + 12)
            code[:len(init)+1] = init + b"\xc3"
            code[96:103] = b"\x8b\x01\xe9" + struct.pack("<i", target - thunk - 7)
            code[120:123] = leaf_code
            code += struct.pack("<III", left, leaf, right)
            return callbacks.recover(bytes(code), sections, known, cs.disasm)

        self.assertEqual(resolve(), {leaf, thunk})
        self.assertEqual(resolve(leaf_code=b"\xeb\x01\xc3"), {thunk})
        self.assertEqual(resolve(repeated=False), {leaf})
        self.assertEqual(resolve(target=left + 1), {leaf})
        self.assertEqual(resolve(neighbor=0), {leaf})
        sections[-1]["writable"] = False
        self.assertEqual(resolve(), {leaf})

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

    def test_discovery_forwards_page_only_to_requested_module(self):
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            bundle = work / "session"
            (bundle / "media").mkdir(parents=True)
            media = {"Other.xbe": "abc", "Next.xbe": "def"}
            for name in media:
                (bundle / "media" / name).touch()
            exe = work / "host"
            exe.touch()
            page = work / "page"
            page.write_bytes((bytes(8) + rb"\Device\CdRom0;NEXT.xbe").ljust(4096, b"\0"))
            with patch.object(prepare, "compile_xbe", return_value=(exe, [])) as compile:
                prepare.compile_modules(None, None, work, bundle, media, list(media), page)
                self.assertEqual([c.kwargs["page"] for c in compile.call_args_list], [None, page])
                page.write_bytes(b"partial")
                with self.assertRaises(ValueError):
                    prepare.compile_modules(None, None, work, bundle, media, list(media), page)

    def test_cache_extension_is_bounded_and_only_for_loaders(self):
        with tempfile.TemporaryDirectory() as folder:
            session = Path(folder)
            cache = session / "state/Cache"
            cache.mkdir(parents=True)
            page = session / "page"

            def polls(output):
                with patch.object(prepare.sp, "Popen") as process, \
                        patch.object(prepare.time, "monotonic", side_effect=[0, 6, 181]), \
                        patch.object(prepare, "print"):
                    child = process.return_value.__enter__.return_value
                    child.poll.return_value = None
                    prepare.observe("host", session, session / "log", 5, output=output)
                    child.terminate.assert_called_once()
                    child.wait.assert_called_once()
                    return child.poll.call_count

            self.assertEqual(polls(page), 2)
            (cache / "data").write_bytes(b"x")
            self.assertEqual(polls(None), 2)
            self.assertEqual(polls(page), 3)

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

    def test_discovery_window_visibility(self):
        style = "WS_OVERLAPPEDWINDOW | WS_VISIBLE,"
        src = style + "\n" + style
        result = discover.window_source(src)
        self.assertEqual(result.count('getenv("RECOMP_FB_WINDOW") ? WS_VISIBLE : 0'), 2)
        with self.assertRaises(ValueError):
            discover.window_source(style)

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

    def test_decoder_matches_installed_distribution(self):
        root = Path(__file__).resolve().parent
        module = Mock(__file__=str(root / "capstone/__init__.py"), __version__="5.0.7")
        package = Mock(version=prepare.CAPSTONE_VERSION)
        package.locate_file.side_effect = root.joinpath
        with patch.dict(sys.modules, {"capstone": module}), \
                patch("importlib.metadata.distribution", return_value=package):
            self.assertEqual(prepare.decoder_root(), root)
            package.version = "5.0.6"
            with self.assertRaises(ValueError):
                prepare.decoder_root()
            package.version = prepare.CAPSTONE_VERSION
            module.__file__ = str(root / "other/capstone/__init__.py")
            with self.assertRaises(ValueError):
                prepare.decoder_root()

    def test_environment(self):
        with patch.dict("os.environ", {"RECOMP_PAD_SCRIPT": "1:a", "RECOMP_FB_DUMP": "out"}):
            self.assertNotIn("RECOMP_PAD_SCRIPT", prepare.settings(True))
            self.assertNotIn("RECOMP_FB_DUMP", prepare.settings(True))
            self.assertNotIn("RECOMP_FB_WINDOW", prepare.settings(False))
            self.assertEqual(prepare.settings(True)["RECOMP_FB_WINDOW"], "1")
            for window in (True, False):
                settings = prepare.settings(window)
                self.assertEqual(settings["RECOMP_PB_BACKEND"], "d3d11")
                self.assertEqual(settings["RECOMP_VBLANK"], "paced")
                self.assertEqual(settings["RECOMP_TITLE_KEVENTS"], "1")
                self.assertEqual(settings["RECOMP_STORAGE_RAM_CACHE"], "0")
                self.assertEqual(settings["RECOMP_GUEST_CPUS"], "one")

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

    def test_build_options_invalidate_prepared_code(self):
        with tempfile.TemporaryDirectory() as folder:
            bundle = Path(folder)
            (bundle / prepare.HOST).touch()
            (bundle / "source.xbe").touch()
            with patch.object(prepare, "ROOT", bundle):
                for name in prepare.CONTRACT:
                    (bundle / name).touch()
                previous = prepare.identities(bundle)
                (bundle / "receipt.json").write_text(json.dumps({"identity": previous}))
                (bundle / "CMakeLists.txt").write_text("# new compile options")
                with self.assertRaisesRegex(ValueError, "runtime changed"):
                    prepare.verified(bundle)


if __name__ == "__main__":
    unittest.main()
