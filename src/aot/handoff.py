"""Checked launch-page handoff between already translated local XBEs."""
import subprocess as sp
import tempfile
import time
from pathlib import Path

from disc import component
from drive import Drive, attend

LAUNCH_DASHBOARD = 1
SYSTEM = "\\Device\\Harddisk0\\Partition2\\"
DISC = "\\Device\\CdRom0\\"


class Unprepared(ValueError):
    """A well-formed request for an image this session does not have."""


def address(device, name):
    """Console path of a file named relative to a mounted device."""
    return device + "\\".join(component(x) for x in name.split("/"))


def requested(page, images, system=None):
    # Keys are lowercase console paths, so equal names on the hard disk and
    # the disc never alias. The system key is the dashboard, when mounted.
    if not page:
        # A reboot without a launch page follows the console kernel's boot
        # order: the disc in the drive, then the dashboard.
        disc = (DISC + "default.xbe").lower()
        return disc if disc in images else system
    if len(page) != 4096:
        raise ValueError("incomplete launch page")
    field = page[8:528]
    if b"\0" not in field:
        raise ValueError("unterminated launch path")
    path = field.split(b"\0", 1)[0].decode("ascii").replace(";", "\\").replace("/", "\\")
    if not path and int.from_bytes(page[:4], "little") == LAUNCH_DASHBOARD:
        # XLaunchNewImage(NULL) names no image. The kernel opens its dashboard,
        # which reads the reason from the same page. A disc alone has none.
        return system
    for device in (SYSTEM, DISC):
        if path.lower().startswith(device.lower()):
            key = address(device, path[len(device):].replace("\\", "/")).lower()
            if key not in images:
                raise Unprepared(f"no prepared module for {key}")
            return key
    raise ValueError("unsupported launch device")


def launch(bundle, images, entry, env, system=None, *, disc=None, lines=None, load=None):
    """Follow the guest's reboots. disc is (images, media, sectors), mounted at start."""
    with tempfile.TemporaryDirectory(dir=bundle / "state") as folder:
        output = Path(folder) / "out"
        previous = Path(folder) / "in"
        env["XBOX_NATIVE_OUT"] = str(output)
        drive = Drive(Path(folder) / "drive", env)
        if disc:
            drive.insert(*disc)
        resets = 0
        while True:
            started = time.monotonic()
            exe, source, image = (images | drive.images)[entry]
            env["XBOX_NATIVE_SOURCE"] = str(source)
            env["XBOX_NATIVE_IMAGE"] = image
            print("Console image:", image, flush=True)
            # Guest threads share one core. Ahead of ordinary background work, a
            # busy computer does not make them miss the vertical blanks.
            priority = getattr(sp, "ABOVE_NORMAL_PRIORITY_CLASS", 0)
            with sp.Popen([str(exe)], cwd=bundle, env=env, creationflags=priority) as child:
                if system and lines and attend(child, drive, lines, load, image.startswith(DISC)):
                    output.unlink(missing_ok=True)
                    env.pop("XBOX_NATIVE_IN", None)
                    entry, resets = system, 0
                    continue
                status = child.wait()
            if status or not output.exists():
                return status
            page = output.read_bytes()
            try:
                following = requested(page, images | drive.images, system)
            except Unprepared as error:
                # Dashboards also offer modules that a system disk may lack.
                # Say so and open the dashboard again instead of ending there.
                if entry != system:
                    raise
                print(f"Returning to the dashboard: {error}", flush=True)
                following, page = system, b""
            # A title that cannot start may reset the console forever.
            resets = resets + 1 if following == entry and time.monotonic() - started < 10 else 0
            if resets == 3:
                raise RuntimeError(f"{image} keeps restarting the console")
            entry = following
            if entry is None:
                print("The game returned to the dashboard. Mount the disc on a system session to continue there.")
                return 0
            output.replace(previous)
            env.pop("XBOX_NATIVE_IN", None)
            if page:
                env["XBOX_NATIVE_IN"] = str(previous)
