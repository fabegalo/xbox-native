"""The console's disc drive: its state for the guest and its host requests."""
import os
from pathlib import Path
import queue
import subprocess as sp
import sys
import threading
import time

EMPTY, OPEN, LOADED = 0x40, 0x10, 0x60  # SMC tray states
SWAP_SECONDS = 2  # the guest polls the tray, so it must see it open


class Drive:
    def __init__(self, path, env):
        self.path = Path(path)
        self.images = {}
        env["XBOX_NATIVE_DRIVE"] = str(self.path)
        self.publish(EMPTY)

    def publish(self, state, sectors=0, media=""):
        fresh = self.path.with_name(self.path.name + ".new")
        fresh.write_text(f"{state:x} {sectors}\n{media}\n", encoding="utf8", newline="\n")
        for attempt in range(50):
            try:
                return os.replace(fresh, self.path)
            except PermissionError:  # another program is reading it
                if attempt == 49:
                    raise
                time.sleep(0.02)

    def insert(self, images, media, sectors):
        self.images = images
        self.publish(LOADED, sectors, Path(media).resolve())
        print("Drive: loaded", flush=True)

    def eject(self):
        self.images = {}
        self.publish(OPEN)
        print("Drive: open", flush=True)


def requests():
    """Lines typed, or sent by the launcher, while a system session runs."""
    lines = queue.Queue()

    def read():
        pending = b""
        try:
            while data := os.read(0, 4096):
                *complete, pending = (pending + data).split(b"\n")
                for line in complete:
                    lines.put(line.decode("utf8", "replace").strip())
        except OSError:
            pass  # no standard input

    threading.Thread(target=read, daemon=True).start()
    return lines


def close(child):
    """Ask the title's window to close before ending the process."""
    if sys.platform == "win32":
        sp.run(["taskkill", "/PID", str(child.pid)], stdout=sp.DEVNULL, stderr=sp.DEVNULL,
               creationflags=sp.CREATE_NO_WINDOW)
        try:
            return child.wait(timeout=5)
        except sp.TimeoutExpired:
            pass
    child.terminate()
    child.wait(timeout=60)


def attend(child, drive, lines, load, title_running):
    """Serve the drive until the guest exits. True if a running title lost its disc."""
    while child.poll() is None:
        try:
            verb, _, value = lines.get(timeout=0.1).partition(" ")
        except queue.Empty:
            continue
        disc = None
        if verb == "insert":
            try:
                disc = load(Path(value.strip('"')))
            except (OSError, ValueError, KeyError) as error:
                print(f"Disc not inserted: {error}", flush=True)
                continue
        elif verb != "eject":
            print("Drive commands: insert <disc session>, eject", flush=True)
            continue
        swapped = bool(drive.images)
        if swapped or not disc:
            drive.eject()
        if title_running:
            # Opening the tray under a running title resets the console.
            close(child)
        elif swapped and disc:
            time.sleep(SWAP_SECONDS)
        if disc:
            drive.insert(*disc)
        if title_running:
            return True
    return False
