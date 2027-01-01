#!/usr/bin/env python3
"""reLynch: what an Xbox 360 XEX2 file says about itself, read from its headers only (nothing is decrypted).

    python3 tools/xex-info.py /path/to/default.xex [more.xex ...]

Prints the title ID, media ID, version, disc number, entry point, load address, image size, whether the image is
encrypted and how it is compressed, and the system libraries it imports. Used by setup.sh to check a dump before
the long recompile, and to tell a base-disc XEX from one with a title update applied (its version is higher).
Exit status 2 when a file is not an XEX2.
"""
import struct
import sys

# optional header keys (Xenia's xex2_header_keys)
KEY_EXECUTION_INFO = 0x00040006
KEY_FILE_FORMAT_INFO = 0x000003FF
KEY_ORIGINAL_PE_NAME = 0x000183FF
KEY_IMPORT_LIBRARIES = 0x000103FF
KEY_ENTRY_POINT = 0x00010100
KEY_IMAGE_BASE_ADDRESS = 0x00010201
KEY_DEFAULT_STACK_SIZE = 0x00020200
KEY_SYSTEM_FLAGS = 0x00030000

ENCRYPTION = {0: "none", 1: "normal (AES)"}
COMPRESSION = {0: "none", 1: "basic (zero-filled blocks)", 2: "normal (LZX)", 3: "delta (a patch, not a full image)"}
MODULE_FLAGS = [(0x01, "title"), (0x02, "exports to title"), (0x04, "system debugger"), (0x08, "DLL"),
                (0x10, "module patch"), (0x20, "full patch"), (0x40, "delta patch"), (0x80, "user mode")]


def u32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def read(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 24 or data[:4] != b"XEX2":
        return None
    flags, pe_offset, _, security_offset, count = struct.unpack_from(">IIIII", data, 4)
    headers = {}
    for i in range(count):
        key, value = struct.unpack_from(">II", data, 24 + i * 8)
        headers[key] = value
    info = {"module_flags": flags, "pe_offset": pe_offset, "file_size": len(data)}

    def blob(key):
        """The bytes an optional header points at (its size per the key's low byte, as Xenia reads it)."""
        if key not in headers:
            return None
        low = key & 0xFF
        offset = headers[key]
        if low in (0x00, 0x01):
            return struct.pack(">I", offset)
        size = u32(data, offset) if low == 0xFF else low * 4
        return data[offset:offset + size]

    b = blob(KEY_EXECUTION_INFO)
    if b and len(b) >= 24:
        media, version, base_version, title = struct.unpack_from(">IIII", b, 0)
        platform, exe_type, disc, discs = struct.unpack_from(">BBBB", b, 16)
        info.update(media_id=media, version=version, base_version=base_version, title_id=title, disc=disc,
                    discs=discs)
    b = blob(KEY_FILE_FORMAT_INFO)
    if b and len(b) >= 8:
        info["encryption"], info["compression"] = struct.unpack_from(">HH", b, 4)
    b = blob(KEY_ORIGINAL_PE_NAME)
    if b and len(b) > 4:
        info["pe_name"] = b[4:].split(b"\0", 1)[0].decode("ascii", "replace")
    if KEY_ENTRY_POINT in headers:
        info["entry_point"] = headers[KEY_ENTRY_POINT]
    if KEY_IMAGE_BASE_ADDRESS in headers:
        info["image_base"] = headers[KEY_IMAGE_BASE_ADDRESS]
    if KEY_DEFAULT_STACK_SIZE in headers:
        info["stack_size"] = headers[KEY_DEFAULT_STACK_SIZE]
    b = blob(KEY_IMPORT_LIBRARIES)
    if b and len(b) >= 12:
        table_size, table_count = struct.unpack_from(">II", b, 4)
        names = [n.decode("ascii", "replace") for n in b[12:12 + table_size].split(b"\0") if n]
        info["imports"] = names[:table_count]
    if security_offset + 8 <= len(data):
        info["image_size"] = u32(data, security_offset + 4)
        # the load address follows the header size, image size, the 256-byte RSA signature, a length and flags
        if security_offset + 0x110 + 4 <= len(data):
            info.setdefault("image_base", u32(data, security_offset + 0x110))
    return info


def version_string(v):
    return f"{v >> 28}.{(v >> 24) & 0xF}.{(v >> 8) & 0xFFFF}.{v & 0xFF}"


def main(paths):
    status = 0
    for path in paths:
        info = read(path)
        print(path)
        if info is None:
            print("  not an Xbox 360 XEX2 file")
            status = 2
            continue
        flags = ", ".join(name for bit, name in MODULE_FLAGS if info["module_flags"] & bit) or "none"
        print(f"  module:        {flags}")
        if "pe_name" in info:
            print(f"  built as:      {info['pe_name']}")
        if "title_id" in info:
            t = info["title_id"]
            prefix = bytes([(t >> 24) & 0xFF, (t >> 16) & 0xFF])
            letters = prefix.decode("ascii") if all(0x20 < c < 0x7F for c in prefix) else "??"
            print(f"  title ID:      {t:08X} ({letters}-{t & 0xFFFF})")
            print(f"  media ID:      {info['media_id']:08X}")
            print(f"  version:       {version_string(info['version'])} (base {version_string(info['base_version'])})")
            if info["discs"]:
                print(f"  disc:          {info['disc']} of {info['discs']}")
        if "encryption" in info:
            print(f"  encryption:    {ENCRYPTION.get(info['encryption'], info['encryption'])}")
            print(f"  compression:   {COMPRESSION.get(info['compression'], info['compression'])}")
            if info["compression"] == 3:
                print("  WARNING: a delta patch (title update), not a game image: use the patched default.xex")
                status = 2
        if "image_base" in info:
            print(f"  load address:  {info['image_base']:08X}")
        if "entry_point" in info:
            print(f"  entry point:   {info['entry_point']:08X}")
        if "image_size" in info:
            print(f"  image size:    {info['image_size'] / 1048576:.1f} MB (file {info['file_size'] / 1048576:.1f} MB)")
        if "imports" in info:
            print(f"  imports from:  {', '.join(info['imports'])}")
    return status


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__.strip().splitlines()[2].strip())
        sys.exit(1)
    sys.exit(main(sys.argv[1:]))
