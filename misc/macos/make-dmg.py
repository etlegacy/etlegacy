#!/usr/bin/env python3
"""Builds the macOS installer disk image with only the tools macOS ships.

The image opens in Finder as a fixed window: a background picture, the game
folder and a link to /Applications at given positions, and the volume icon.
Everything except the window layout comes from hdiutil, ditto, tiffutil and
SetFile. Finder keeps the layout in the volume's .DS_Store file, which this
script writes itself (a buddy-allocated B-tree of records, with a classic
alias record pointing at the background picture), so the build downloads
nothing and needs no Finder or AppleScript.

    make-dmg.py --volname "ET Legacy v2.86.2" \\
        --background bg.jpg --background-2x bg@2x.jpg --icon etl.icns \\
        --window 640x390 --item ETLegacy:192,250 --link /Applications:456,250 \\
        etlegacy-v2.86.2.dmg

The image is HFS+ and zlib compressed (UDZO), so it opens on OS X 10.10.
"""
import argparse
import ctypes
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time

# Seconds between the HFS epoch (1904-01-01) and the Unix epoch, both UTC.
HFS_EPOCH_OFFSET = 2082844800

# Finder's window bounds include the title bar, the given window size doesn't.
TITLE_BAR_HEIGHT = 22


def run(*args, capture=False, quiet=False):
    """Runs a command; capture returns its output, quiet shows it only if it fails."""
    pipe = subprocess.PIPE
    result = subprocess.run(
        args, stdout=pipe if capture or quiet else None, stderr=pipe if quiet else None
    )
    if result.returncode != 0:
        if quiet:
            sys.stderr.write((result.stdout + result.stderr).decode(errors="replace"))
        raise subprocess.CalledProcessError(result.returncode, args)
    return result.stdout


# .DS_Store


class Buddy:
    """The buddy allocator of a .DS_Store file. Offsets are relative to the
    allocator header (file offset 4); every block is a power of two, at least
    32 bytes, and aligned to its size."""

    def __init__(self):
        self.free = {i: [] for i in range(32)}
        self.free[31] = [0]

    def alloc(self, size):
        width = max(5, (size - 1).bit_length())
        level = width
        while not self.free[level]:
            level += 1
        self.free[level].sort()
        offset = self.free[level].pop(0)
        while level > width:
            level -= 1
            self.free[level].append(offset + (1 << level))
        return offset, width


def ds_record(name, code, kind, value):
    data = struct.pack(">I", len(name.encode("utf-16-be")) // 2) + name.encode(
        "utf-16-be"
    )
    data += code.encode("ascii") + kind.encode("ascii")
    if kind == "long":
        data += struct.pack(">I", value)
    elif kind == "blob":
        data += struct.pack(">I", len(value)) + value
    else:
        raise ValueError(kind)
    return data


def ds_store(records):
    """Serializes (name, code, kind, value) records into a .DS_Store file
    with a single leaf node."""
    # Finder compares file names case-insensitively, then the record codes.
    records = sorted(records, key=lambda r: (r[0].casefold(), r[1]))
    page_size = 4096

    buddy = Buddy()
    header = buddy.alloc(32)
    assert header == (0, 5)
    root = buddy.alloc(2048)
    superblock = buddy.alloc(32)
    node = buddy.alloc(page_size)
    blocks = [root, superblock, node]
    space = bytearray(max(offset + (1 << width) for offset, width in blocks))

    def put(block, data):
        offset, width = block
        assert len(data) <= 1 << width, "block overflow"
        space[offset : offset + len(data)] = data

    node_data = struct.pack(">II", 0, len(records))
    node_data += b"".join(ds_record(*r) for r in records)
    put(node, node_data)

    # The B-tree: root node block, internal levels, records, nodes, page size
    put(superblock, struct.pack(">IIIII", 2, 0, len(records), 1, page_size))

    addresses = [offset | width for offset, width in blocks]
    root_data = struct.pack(">II", len(addresses), 0)
    root_data += struct.pack(">256I", *(addresses + [0] * (256 - len(addresses))))
    root_data += struct.pack(">I", 1) + bytes([4]) + b"DSDB" + struct.pack(">I", 1)
    for level in range(32):
        offsets = sorted(buddy.free[level])
        root_data += struct.pack(">I%dI" % len(offsets), len(offsets), *offsets)
    put(root, root_data)

    space[0:32] = (
        b"Bud1"
        + struct.pack(">III", root[0], 1 << root[1], root[0])
        + b"\x00\x00\x10\x0c"
        + bytes(12)
    )
    return b"\x00\x00\x00\x01" + bytes(space)


# Alias record


class AttrList(ctypes.Structure):
    _fields_ = [
        ("bitmapcount", ctypes.c_ushort),
        ("reserved", ctypes.c_uint16),
        ("commonattr", ctypes.c_uint32),
        ("volattr", ctypes.c_uint32),
        ("dirattr", ctypes.c_uint32),
        ("fileattr", ctypes.c_uint32),
        ("forkattr", ctypes.c_uint32),
    ]


def volume_creation_time(mount_point):
    """The creation time of the volume, as the Alias Manager matches it."""
    ATTR_BIT_MAP_COUNT = 5
    ATTR_CMN_CRTIME = 0x00000200
    ATTR_VOL_INFO = 0x80000000
    libc = ctypes.CDLL("/usr/lib/libc.dylib", use_errno=True)
    attrs = AttrList(ATTR_BIT_MAP_COUNT, 0, ATTR_CMN_CRTIME, ATTR_VOL_INFO, 0, 0, 0)
    buf = ctypes.create_string_buffer(64)
    if (
        libc.getattrlist(
            os.fsencode(mount_point), ctypes.byref(attrs), buf, len(buf), 0
        )
        != 0
    ):
        err = ctypes.get_errno()
        raise OSError(err, "getattrlist: " + os.strerror(err), mount_point)
    # u_int32_t length, then struct timespec
    (tv_sec,) = struct.unpack_from("=q", buf.raw, 4)
    return tv_sec


def hfs_date(unix_time):
    return int(unix_time) + HFS_EPOCH_OFFSET


def pascal(text, size):
    data = text.encode("utf-8")[:size]
    return bytes([len(data)]) + data.ljust(size, b"\x00")


def alias_record(mount_point, volname, path):
    """A version 2 alias record for path on the mounted image, as Finder
    stores it for a window background."""
    ALIAS_KIND_FILE = 0
    ALIAS_EJECTABLE_DISK = 5
    # The attributes of an HFS+ disk image volume, as Finder records them
    VOLUME_ATTRIBUTES = 0xD02

    parent = os.path.dirname(path)
    file_stat = os.stat(path)
    parent_stat = os.stat(parent)
    name = os.path.basename(path)

    tags = [
        (0, os.path.basename(parent).encode("utf-8")),
        (1, struct.pack(">I", parent_stat.st_ino)),
        (
            14,
            struct.pack(">H", len(name.encode("utf-16-be")) // 2)
            + name.encode("utf-16-be"),
        ),
        (
            15,
            struct.pack(">H", len(volname.encode("utf-16-be")) // 2)
            + volname.encode("utf-16-be"),
        ),
        (18, ("/" + os.path.relpath(path, mount_point)).encode("utf-8")),
        (19, mount_point.encode("utf-8")),
    ]
    extra = b""
    for tag, data in tags:
        extra += struct.pack(">hH", tag, len(data)) + data + b"\x00" * (len(data) & 1)
    extra += struct.pack(">hH", -1, 0)

    body = pascal(volname, 27)
    body += struct.pack(
        ">I2sHI",
        hfs_date(volume_creation_time(mount_point)),
        b"H+",
        ALIAS_EJECTABLE_DISK,
        parent_stat.st_ino,
    )
    body += pascal(name, 63)
    body += struct.pack(
        ">II4s4shhIH",
        file_stat.st_ino,
        hfs_date(file_stat.st_birthtime),
        bytes(4),
        bytes(4),
        -1,
        -1,
        VOLUME_ATTRIBUTES,
        0,
    )
    body += bytes(10)
    size = 10 + len(body) + len(extra)
    return bytes(4) + struct.pack(">HHH", size, 2, ALIAS_KIND_FILE) + body + extra


def finder_records(mount_point, volname, background, args, positions):
    width, height = args.window
    window = {
        "ContainerShowSidebar": True,
        "ShowPathbar": False,
        "ShowSidebar": True,
        "ShowStatusBar": False,
        "ShowTabView": False,
        "ShowToolbar": False,
        "SidebarWidth": 0,
        "WindowBounds": "{{100, 100}, {%d, %d}}" % (width, height + TITLE_BAR_HEIGHT),
    }
    view = {
        "backgroundType": 2,  # picture
        "backgroundColorRed": 1.0,
        "backgroundColorGreen": 1.0,
        "backgroundColorBlue": 1.0,
        "backgroundImageAlias": alias_record(mount_point, volname, background),
        "showIconPreview": True,
        "showItemInfo": False,
        "textSize": float(args.text_size),
        "iconSize": float(args.icon_size),
        "viewOptionsVersion": 1,
        "gridSpacing": 100.0,
        "gridOffsetX": 0.0,
        "gridOffsetY": 0.0,
        "labelOnBottom": True,
        "arrangeBy": "none",
    }
    records = [
        (".", "bwsp", "blob", plistlib.dumps(window, fmt=plistlib.FMT_BINARY)),
        (".", "icvp", "blob", plistlib.dumps(view, fmt=plistlib.FMT_BINARY)),
        (".", "vSrn", "long", 1),
    ]
    for name, (x, y) in positions:
        # Icon center in window coordinates, then a fixed trailer
        records.append(
            (
                name,
                "Iloc",
                "blob",
                struct.pack(">II", x, y) + b"\xff\xff\xff\x00" + bytes(4),
            )
        )
    return records


# Disk image


def tree_size(path):
    if os.path.islink(path) or not os.path.isdir(path):
        return os.lstat(path).st_size
    total = 0
    for root, dirs, files in os.walk(path):
        for name in dirs + files:
            total += os.lstat(os.path.join(root, name)).st_size + 4096
    return total


def attach(image):
    info = plistlib.loads(
        run(
            "hdiutil",
            "attach",
            "-nobrowse",
            "-noverify",
            "-noautoopen",
            "-plist",
            image,
            capture=True,
        )
    )
    for entity in info["system-entities"]:
        if "mount-point" in entity:
            return entity["mount-point"]
    raise RuntimeError("no mounted volume in " + image)


def detach(mount_point):
    for attempt in range(10):
        if subprocess.run(["hdiutil", "detach", mount_point, "-quiet"]).returncode == 0:
            return
        time.sleep(1)
    run("hdiutil", "detach", mount_point, "-force")


def build(args):
    items = [(path, pos) for path, pos in args.item]
    links = [(target, pos) for target, pos in args.link]
    for path, _ in items:
        if not os.path.exists(path):
            sys.exit("make-dmg: missing " + path)

    work = tempfile.mkdtemp(prefix="make-dmg.")
    mount_point = None
    try:
        # Finder takes the picture's size in points from its resolution: 72 dpi
        # for the normal one, 144 for the one at twice the resolution.
        stem = os.path.splitext(os.path.basename(args.background))[0]
        background = os.path.join(work, stem + ".tiff")
        pictures = [(args.background, 72, background)]
        if args.background_2x:
            pictures = [
                (args.background, 72, os.path.join(work, "bg-1x.tiff")),
                (args.background_2x, 144, os.path.join(work, "bg-2x.tiff")),
            ]
        for source, dpi, target in pictures:
            run(
                "sips",
                "-s",
                "format",
                "tiff",
                "-s",
                "dpiWidth",
                str(dpi),
                "-s",
                "dpiHeight",
                str(dpi),
                source,
                "--out",
                target,
                quiet=True,
            )
        # -cathidpicheck would reset the second picture to 72 dpi.
        if args.background_2x:
            run(
                "tiffutil",
                "-cat",
                pictures[0][2],
                pictures[1][2],
                "-out",
                background,
                quiet=True,
            )

        contents = sum(tree_size(path) for path, _ in items)
        contents += os.path.getsize(background) + os.path.getsize(args.icon)
        size_mb = contents * 11 // 10 // (1024 * 1024) + 16

        image = os.path.join(work, "image.dmg")
        run(
            "hdiutil",
            "create",
            "-quiet",
            "-ov",
            "-fs",
            "HFS+",
            "-volname",
            args.volname,
            "-size",
            "%dm" % size_mb,
            image,
        )
        mount_point = attach(image)
        if os.path.basename(mount_point) != args.volname:
            sys.exit(
                'make-dmg: mounted at %s, unmount the other "%s" volume first'
                % (mount_point, args.volname)
            )

        positions = []
        for path, pos in items:
            name = os.path.basename(os.path.normpath(path))
            run("ditto", path, os.path.join(mount_point, name))
            positions.append((name, pos))
        for target, pos in links:
            name = os.path.basename(os.path.normpath(target))
            os.symlink(target, os.path.join(mount_point, name))
            positions.append((name, pos))

        os.mkdir(os.path.join(mount_point, ".background"))
        mounted_background = os.path.join(
            mount_point, ".background", os.path.basename(background)
        )
        shutil.copyfile(background, mounted_background)
        shutil.copyfile(args.icon, os.path.join(mount_point, ".VolumeIcon.icns"))
        run("SetFile", "-a", "C", mount_point)

        records = finder_records(
            mount_point, args.volname, mounted_background, args, positions
        )
        with open(os.path.join(mount_point, ".DS_Store"), "wb") as f:
            f.write(ds_store(records))

        shutil.rmtree(os.path.join(mount_point, ".fseventsd"), ignore_errors=True)
        detach(mount_point)
        mount_point = None

        if os.path.exists(args.output):
            os.remove(args.output)
        run(
            "hdiutil",
            "convert",
            "-quiet",
            image,
            "-format",
            "UDZO",
            "-imagekey",
            "zlib-level=9",
            "-o",
            args.output,
        )
    finally:
        if mount_point:
            detach(mount_point)
        shutil.rmtree(work, ignore_errors=True)


def position(text):
    path, sep, pos = text.rpartition(":")
    x, comma, y = pos.partition(",")
    if not sep or not comma:
        raise argparse.ArgumentTypeError("expected PATH:X,Y, got " + text)
    return path, (int(x), int(y))


def size(text):
    width, sep, height = text.partition("x")
    if not sep:
        raise argparse.ArgumentTypeError("expected WIDTHxHEIGHT, got " + text)
    return int(width), int(height)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("output", help="the disk image to write")
    parser.add_argument(
        "--volname", required=True, help="volume name, shown as the window title"
    )
    parser.add_argument("--background", required=True, help="window background picture")
    parser.add_argument(
        "--background-2x", help="the same picture at twice the resolution"
    )
    parser.add_argument("--icon", required=True, help="volume icon (.icns)")
    parser.add_argument(
        "--window", type=size, required=True, help="window content size, WIDTHxHEIGHT"
    )
    parser.add_argument(
        "--item",
        type=position,
        action="append",
        default=[],
        help="file or folder to copy in, with its icon center: PATH:X,Y",
    )
    parser.add_argument(
        "--link",
        type=position,
        action="append",
        default=[],
        help="symbolic link to add, with its icon center: TARGET:X,Y",
    )
    parser.add_argument("--icon-size", type=int, default=80)
    parser.add_argument("--text-size", type=int, default=12)
    build(parser.parse_args())


if __name__ == "__main__":
    main()
