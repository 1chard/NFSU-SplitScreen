"""Build an Ultimate ASI Loader update folder from the user's PC 1.4 resources."""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def build_countdown_asset(source, destination, codec):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != "f871be818690112d638f64d325ff5c448b19bb361b6772f5b9295f30dd476209":
        raise ValueError(f"Unsupported original HUD: {source}")
    blocks = list(codec.chunks(codec.decompress(data)))
    packages = {}
    for index, (tag, payload) in enumerate(blocks):
        if tag == struct.pack("<I", 0x30210) and payload[4:8] == b"JDLZ":
            package = codec.decompress(payload[4:])
            packages[package[40:104].split(b"\0", 1)[0]] = index, package

    objects_tag = b"Obj\xcc"
    object_tag = b"FOb\xea"
    _, single = packages[b"HUD_SingleRace.fng"]
    single_sections = dict(codec.chunks(single[8:]))
    for tag, template in codec.chunks(single_sections[objects_tag]):
        if tag == object_tag:
            description = dict(codec.fields(dict(codec.chunks(template))[b"ObjD"]))
            if description[b"On"].rstrip(b"\0") == b"321_Go":
                break
    else:
        raise ValueError("Missing single-player countdown object")

    def resources(sections):
        return dict(codec.chunks(sections[b"Res\xcc"]))[b"RsNm"].rstrip(b"\0").split(b"\0")

    source_font = resources(single_sections)[struct.unpack_from("<I", description[b"OP"], 12)[0]]
    rebuilt = [codec.chunk(tag, payload) for tag, payload in blocks]
    # FEng uses a centered 640x480 canvas. Keep the single-player countdown
    # slightly above center in each 240-unit-high half.
    for name, center_y in ((b"2PHudTop.fng", -120), (b"2PHudBot.fng", 120)):
        index, package = packages[name]
        sections = list(codec.chunks(package[8:]))
        font = resources(dict(sections)).index(source_font)
        descriptor = []
        for field, value in codec.fields(dict(codec.chunks(template))[b"ObjD"]):
            value = bytearray(value)
            if field == b"OP":
                struct.pack_into("<I", value, 12, font)
            elif field == b"SA":
                y = struct.unpack_from("<f", value, 32)[0]
                struct.pack_into("<f", value, 32, center_y + y / 2)
            descriptor.append(codec.field(field, value))
        clone = b"".join(codec.chunk(tag, b"".join(descriptor) if tag == b"ObjD" else payload)
                         for tag, payload in codec.chunks(template))
        for i, (tag, payload) in enumerate(sections):
            if tag == objects_tag:
                objects = list(codec.chunks(payload))
                for kind, obj in objects:
                    if kind == object_tag:
                        existing = dict(codec.fields(dict(codec.chunks(obj))[b"ObjD"]))
                        if existing[b"OP"][:4] == description[b"OP"][:4] or existing[b"On"] == description[b"On"]:
                            raise ValueError(f"Duplicate countdown object in {name!r}")
                # As in the single-player package, this is the first object
                # following the button-count header. Its script has no targets.
                objects.insert(1, (object_tag, clone))
                sections[i] = tag, b"".join(codec.chunk(*obj) for obj in objects)
        patched = codec.chunk(package[:4], b"".join(codec.chunk(*section) for section in sections))
        tag, payload = blocks[index]
        compressed = codec.literal_jdlz(patched)
        block = codec.chunk(tag, payload[:4] + compressed + bytes(-len(compressed) % 4))
        rebuilt[index] = block + codec.chunk(bytes(4), bytes((len(payload) - len(block)) % 128))
    destination.write_bytes(codec.literal_jdlz(b"".join(rebuilt)))


def build_menu_asset(source, destination, codec):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != "76f368d5e5e30f96a8182bf457dba4491395e075c3f336d86a32012b56e16f90":
        raise ValueError(f"Unsupported original menu: {source}")
    blocks = []
    replaced = 0
    for tag, payload in codec.chunks(codec.decompress(data)):
        block = codec.chunk(tag, payload)
        if tag == struct.pack("<I", 0x30210) and payload[4:8] == b"JDLZ":
            package = codec.decompress(payload[4:])
            if package[40:104].split(b"\0", 1)[0] == b"MU_Main_PC.fng":
                menu = codec.add_row(package, options=False)
                compressed = codec.literal_jdlz(menu)
                if codec.decompress(compressed) != menu:
                    raise ValueError("Invalid compressed main menu")
                block = codec.chunk(tag, payload[:4] + compressed + bytes(-len(compressed) % 4))
                block += codec.chunk(bytes(4), bytes((len(payload) - len(block)) % 128))
                replaced += 1
        blocks.append(block)
    if replaced != 1:
        raise ValueError(f"Expected one MU_Main_PC.fng, found {replaced}")
    destination.write_bytes(codec.literal_jdlz(b"".join(blocks)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("output", type=Path, help="empty staging directory or build output")
    parser.add_argument("reference", type=Path, help="pinned nfs-underground-splitscreen source")
    args = parser.parse_args()
    if args.game.resolve() == args.output.resolve():
        parser.error("Use a separate output directory to preserve the installed resources")
    sys.path.insert(0, str((args.reference / "src").resolve()))
    import build_lights
    import build_menu

    args.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.output) as temp:
        staged = Path(temp)
        (staged / "FrontEnd").mkdir()
        (staged / "Global").mkdir()
        (staged / "fx").mkdir()
        resource = Path("FrontEnd/FrontB.lzc")
        build_menu_asset(args.game / resource, staged / resource, build_menu)
        hud = Path("Global/InGameB.lzc")
        build_countdown_asset(args.game / hud, staged / hud, build_menu)
        for name, digest in build_lights.SOURCES.items():
            build_lights.build_shader(name, digest, args.game, staged)
        for file in staged.glob("*/*"):
            destination = args.output / file.relative_to(staged)
            destination.parent.mkdir(exist_ok=True)
            file.replace(destination)


if __name__ == "__main__":
    main()
