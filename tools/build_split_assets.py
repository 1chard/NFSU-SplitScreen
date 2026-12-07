"""Build an Ultimate ASI Loader update folder from the user's PC 1.4 resources."""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def quadrant_hud(top, seat, codec):
    """Clone the top HUD and place its root objects on the 640x480 FE canvas."""
    name = f"4PHudP{seat + 1:02d}.fng".encode()
    x_offset = -160 if seat % 2 == 0 else 160
    y_offset = 240 if seat >= 2 else 0

    # Scale the vertical offsets of related elements around a common backing.
    # A group already scales its children's local coordinates.
    vertical_anchors = {
        b"LapText": b"LapCounterBacking_1",
        b"LapNumber": b"LapCounterBacking_1",
        b"NumberLaps": b"LapCounterBacking_1",
        b"POSITION": b"PositionBacking",
        b"CurrentLapTimeText": b"LapCounterBacking_2",
        b"CurrentLapTime": b"LapCounterBacking_2",
        b"LeaderText_1": b"LBBacking_1",
        b"LBData_1": b"LBBacking_1",
        b"SP_DRIFT_TOTAL": b"PositionBacking",
        b"Style_TotalDrift_Title": b"PositionBacking",
        b"Style_Point_Backing": b"PositionBacking",
        b"Style_Point_Backing_02": b"PositionBacking",
        b"3rdPersonSpeed": b"rpm_fill",
        b"3rdPersonGear": b"rpm_fill",
        b"3rdPersonSpeedUnits": b"rpm_fill",
    }
    anchor_names = set(vertical_anchors.values())
    objects = dict(codec.chunks(top[8:]))[b"Obj\xcc"]
    anchors_y = {}
    for tag, obj in codec.chunks(objects):
        if tag == b"FOb\xea":
            desc = dict(codec.fields(dict(codec.chunks(obj))[b"ObjD"]))
            label = desc[b"On"].rstrip(b"\0")
            if label in anchor_names:
                anchors_y[label] = struct.unpack_from("<f", desc[b"SA"], 32)[0]

    def transform_object(obj):
        sections = list(codec.chunks(obj))
        descriptor = dict(codec.fields(dict(sections)[b"ObjD"]))
        if b"PA" in descriptor:
            return obj  # Child positions and animation derive from their group.
        label = descriptor[b"On"].rstrip(b"\0")
        anchor = anchors_y[vertical_anchors[label]] if label in vertical_anchors else None
        marker = label == b"track_map_placeholder"
        result = []
        for tag, body in sections:
            if tag in (b"ObjD", b"Scrp"):
                fields = []
                target = None
                for key, value in codec.fields(body):
                    if key == b"To":
                        target = struct.unpack_from("<I", value)[0]
                    if key == b"SA":
                        value = bytearray(value)
                        x, y = struct.unpack_from("<ff", value, 28)
                        if marker:
                            x, y = -240, -44
                        elif anchor is not None:
                            y = anchor + (y - anchor) * 0.5
                        struct.pack_into("<ff", value, 28, x * 0.5 + x_offset, y + y_offset)
                        width, height = struct.unpack_from("<ff", value, 56)
                        struct.pack_into("<ff", value, 56, width * 0.5, height * 0.5)
                    elif key == b"Kd" and target in (7, 14):
                        # Each 16-byte key is time + XYZ. The first value is
                        # absolute; the remaining keys are relative to it.
                        value = bytearray(value)
                        for i in range(0, len(value), 16):
                            x, y = struct.unpack_from("<ff", value, i + 4)
                            if target == 7:
                                x = x * 0.5 + (x_offset if i == 0 else 0)
                                if anchor is not None:
                                    y = (anchor + y) * 0.5 if i == 0 else y * 0.5
                                y += y_offset if i == 0 else 0
                            else:
                                x, y = x * 0.5, y * 0.5
                            struct.pack_into("<ff", value, i + 4, x, y)
                    fields.append(codec.field(key, value))
                body = b"".join(fields)
            result.append(codec.chunk(tag, body))
        return b"".join(result)

    sections = []
    for tag, body in codec.chunks(top[8:]):
        if tag == b"PkHd":
            if body.count(b"2PHudTop.fng") != 2:
                raise ValueError("Unsupported top HUD package header")
            body = body.replace(b"2PHudTop.fng", name)
        elif tag == b"Obj\xcc":
            body = b"".join(codec.chunk(k, transform_object(v) if k == b"FOb\xea" else v)
                            for k, v in codec.chunks(body))
        sections.append(codec.chunk(tag, body))
    package = codec.chunk(top[:4], b"".join(sections))
    # Append an offset table after the FEn package's declared end. At load
    # time use FEng's actual projection width to center the HUD, including
    # on ultrawide displays and when Widescreen Fix is disabled.
    anchors = []
    def contents(chunks, start, header):
        for kind, value in chunks:
            start += header
            yield kind, value, start
            start += len(value)
    for tag, body, section in contents(codec.chunks(package[8:]), 8, 8):
        if tag != b"Obj\xcc":
            continue
        for k, obj, offset in contents(codec.chunks(body), section, 8):
            if k != b"FOb\xea":
                continue
            desc = dict(codec.fields(dict(codec.chunks(obj))[b"ObjD"]))
            if b"PA" in desc:
                continue
            # Keep the native drift objects addressable in every mode.
            # PositionHud moves their roots offscreen outside Drift.
            drift = desc[b"On"].startswith((b"Drift_", b"SP_", b"Style_"))
            for tag, data, block in contents(codec.chunks(obj), offset, 8):
                if tag not in (b"ObjD", b"Scrp"):
                    continue
                target = None
                for field, value, field_offset in contents(codec.fields(data), block, 4):
                    if field == b"To":
                        target = struct.unpack_from("<I", value)[0]
                    if field == b"SA" or (field == b"Kd" and target == 7):
                        i = field_offset + (28 if field == b"SA" else 4)
                        anchors.append(struct.pack("<I", i) + package[i:i+4])
                        if drift:
                            anchors.append(struct.pack("<I", (i + 4) | 0x80000000) + package[i+4:i+8])
    metadata = codec.chunk(b"QPos", b"".join(anchors))
    return codec.chunk(struct.pack("<I", 0x30203), package + metadata)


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
        if name == b"2PHudTop.fng":
            for seat in range(4):
                clone = quadrant_hud(patched, seat, codec)
                rebuilt[index] += clone + codec.chunk(bytes(4), bytes((-len(clone) - 8) % 128))
    destination.write_bytes(codec.literal_jdlz(b"".join(rebuilt)))


def add_tab_arrows(package, options, codec):
    source = dict(codec.chunks(options[8:]))
    resources = dict(codec.chunks(source[b"Res\xcc"]))
    templates = {}
    for kind, obj in codec.chunks(source[b"Obj\xcc"]):
        if kind == b"FOb\xea":
            desc = dict(codec.fields(dict(codec.chunks(obj))[b"ObjD"]))
            templates[desc[b"On"].rstrip(b"\0")] = obj

    sections = dict(codec.chunks(package[8:]))
    target = dict(codec.chunks(sections[b"Res\xcc"]))
    count, = struct.unpack_from("<I", target[b"RsRq"])
    request = bytearray(target[b"RsRq"])
    names = target[b"RsNm"].rstrip(b"\0") + b"\0"
    left = dict(codec.chunks(templates[b"option1_arrow_L"]))
    left_desc = dict(codec.fields(left[b"ObjD"]))
    source_index, = struct.unpack_from("<I", left_desc[b"OP"], 12)
    entry_offset = 4 + 24 * source_index
    entry = bytearray(resources[b"RsRq"][entry_offset:entry_offset + 24])
    texture = resources[b"RsNm"][struct.unpack_from("<I", entry, 4)[0]:].split(b"\0", 1)[0]
    if not texture.endswith(b"\\scrolling_arrow.tga"):
        raise ValueError("Unexpected native arrow texture")
    struct.pack_into("<I", entry, 4, len(names))
    names += texture + b"\0"
    target[b"RsNm"] = names + bytes(-len(names) % 4)
    struct.pack_into("<I", request, 0, count + 1)
    target[b"RsRq"] = request + entry
    sections[b"Res\xcc"] = b"".join(codec.chunk(k, v) for k, v in target.items())
    header = bytearray(sections[b"PkHd"])
    root_count, = struct.unpack_from("<I", header, 12)
    struct.pack_into("<II", header, 8, count + 1, root_count + 2)
    sections[b"PkHd"] = header

    clones = []
    for index, (side, name, x) in enumerate(((b"L", "TabPageLeft", -319),
                                              (b"R", "TabPageRight", 267))):
        chunks = list(codec.chunks(templates[b"option1_arrow_" + side]))
        desc = dict(codec.fields(dict(chunks)[b"ObjD"]))
        desc[b"On"] = codec.string(name)
        # Start hidden until the active page has a destination. The FE image
        # keeps the sprite orientation from the source's transform.
        desc[b"OP"] = struct.pack("<IIII", 0xf0100 + index, codec.name_hash(name),
                                  0x40000001, count)
        state = bytearray(desc[b"SA"])
        struct.pack_into("<ff", state, 28, x, -132)
        struct.pack_into("<ff", state, 56, 22, 22)
        desc[b"SA"] = state
        obj = codec.chunk(b"ObjD", b"".join(codec.field(k, v) for k, v in desc.items()))
        # The stock appear/press tracks resize the original menu button.
        # This indicator only needs an Init script and its static rest pose.
        init = next(dict(codec.fields(body)) for tag, body in chunks
                    if tag == b"Scrp" and dict(codec.fields(body))[b"Sn"].rstrip(b"\0") == b"Init")
        obj += codec.chunk(b"Scrp", codec.field(b"Sn", init[b"Sn"]) +
                          codec.field(b"Sh", init[b"Sh"][:12] + bytes(4)))
        clones.append(codec.chunk(b"FOb\xea", obj))
    objects = list(codec.chunks(sections[b"Obj\xcc"]))
    sections[b"Obj\xcc"] = codec.chunk(*objects[0]) + b"".join(clones) + b"".join(
        codec.chunk(*obj) for obj in objects[1:])
    return codec.chunk(package[:4], b"".join(codec.chunk(k, v) for k, v in sections.items()))


def extend_garage_header(package, codec):
    objects_tag = b"Obj\xcc"
    object_tag = b"FOb\xea"
    blue_panel = 0x126AE
    replaced_panels = {0x126AF, 0xCD24C, 0xCD24D, 0x126BD, 0x126BE}

    def update_panel(obj):
        sections = dict(codec.chunks(obj))
        fields = dict(codec.fields(sections[b"ObjD"]))
        object_id, = struct.unpack_from("<I", fields[b"OP"])
        if object_id == blue_panel:
            # The parent is centered at x=-34 and rotated 180 degrees.
            state = bytearray(fields[b"SA"])
            struct.pack_into("<f", state, 28, -34)
            struct.pack_into("<f", state, 56, 640)
            fields[b"SA"] = state
        elif object_id in replaced_panels:
            flags = bytearray(fields[b"OP"])
            struct.pack_into("<I", flags, 8, struct.unpack_from("<I", flags, 8)[0] | 1)
            fields[b"OP"] = flags
        else:
            return obj
        sections[b"ObjD"] = b"".join(codec.field(k, v) for k, v in fields.items())
        return b"".join(codec.chunk(k, v) for k, v in sections.items())

    sections = dict(codec.chunks(package[8:]))
    sections[objects_tag] = b"".join(
        codec.chunk(kind, update_panel(obj) if kind == object_tag else obj)
        for kind, obj in codec.chunks(sections[objects_tag])
    )
    return codec.chunk(package[:4], b"".join(codec.chunk(k, v) for k, v in sections.items()))


def build_menu_asset(source, destination, codec):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != "76f368d5e5e30f96a8182bf457dba4491395e075c3f336d86a32012b56e16f90":
        raise ValueError(f"Unsupported original menu: {source}")
    original = list(codec.chunks(codec.decompress(data)))
    packages = {}
    for index, (tag, payload) in enumerate(original):
        if tag == struct.pack("<I", 0x30210) and payload[4:8] == b"JDLZ":
            package = codec.decompress(payload[4:])
            packages[package[40:104].split(b"\0", 1)[0]] = index, package
    blocks = [codec.chunk(*item) for item in original]
    options = packages[b"MU_QuickRaceOptions_PC.fng"][1]
    for name in (b"MU_Main_PC.fng", b"GarageMain_2P.fng", b"PC_keyboard_config.fng",
                 b"PC_joypad_config.fng", b"PC_wheel_config.fng"):
        index, package = packages[name]
        if name == b"MU_Main_PC.fng":
            menu = codec.add_row(package, options=False)
        elif name == b"GarageMain_2P.fng":
            menu = extend_garage_header(package, codec)
        else:
            menu = add_tab_arrows(package, options, codec)
        compressed = codec.literal_jdlz(menu)
        if codec.decompress(compressed) != menu:
            raise ValueError(f"Invalid compressed menu {name!r}")
        tag, payload = original[index]
        block = codec.chunk(tag, payload[:4] + compressed + bytes(-len(compressed) % 4))
        blocks[index] = block + codec.chunk(bytes(4), bytes((len(payload) - len(block)) % 128))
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
