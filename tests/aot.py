"""Synthetic tests for the optional Windows host. No SDK, BIOS or game required."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/aot"))
import discover
import prepare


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
