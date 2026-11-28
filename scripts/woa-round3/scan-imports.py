"""Plan the WinPE DLL payload from AA64 normal and delay imports."""
import argparse
from collections import deque
from functools import cache
import json
from pathlib import Path
from struct import unpack_from

import pefile


def api_sets(system32):
    with pefile.PE(str(system32 / "apisetschema.dll"), fast_load=True) as image:
        data = next(s.get_data() for s in image.sections if s.Name.rstrip(b"\0") == b".apiset")
    version, _, _, count, entries = unpack_from("<5I", data)
    if version != 6:
        raise ValueError(f"unsupported API set schema version {version}")

    def name(offset, size):
        return data[offset:offset + size].decode("utf-16-le").lower()

    result = {}
    for index in range(count):
        _, offset, _, key_size, values, value_count = unpack_from("<6I", data, entries + 24 * index)
        hosts = {}
        for value in range(value_count):
            _, alias, alias_size, host, host_size = unpack_from("<5I", data, values + 20 * value)
            if host_size:
                hosts[name(alias, alias_size)] = name(host, host_size)
        result[name(offset, key_size)] = hosts
    return result


def scan(base, donor, roots, overrides):
    schema = api_sets(base)
    queue = deque([*roots, *overrides])
    payload = {p.name.lower(): p for p in overrides}
    delay_roots = set(roots)
    visited = set()
    edges = []
    unresolved = []

    @cache
    def exports(path):
        with pefile.PE(str(path), fast_load=True) as image:
            image.parse_data_directories(directories=[0])
            table = getattr(image, "DIRECTORY_ENTRY_EXPORT", None)
            return {key for symbol in table.symbols for key in (symbol.name, symbol.ordinal)} if table else set()

    while queue:
        path = queue.popleft()
        if path in visited:
            continue
        visited.add(path)
        with pefile.PE(str(path), fast_load=True) as image:
            if image.FILE_HEADER.Machine not in (0xAA64, 0xA64E):
                raise ValueError(f"non-ARM64 PE image: {path}")
            image.parse_data_directories(directories=[1, 13])
            for attribute, kind in (("DIRECTORY_ENTRY_IMPORT", "normal"),
                                    ("DIRECTORY_ENTRY_DELAY_IMPORT", "delay")):
                for entry in getattr(image, attribute, ()):
                    name = entry.dll.decode("ascii").lower()
                    contract = name.rsplit("-", 1)[0]
                    hosts = schema.get(contract)
                    host = hosts.get(path.name.lower(), hosts.get("")) if hosts is not None else name
                    edge = {"image": path.name, "kind": kind, "import": name, "host": host}
                    edges.append(edge)
                    if host and host not in payload and not (base / host).is_file():
                        if (kind == "normal" or path in delay_roots) and (donor / host).is_file():
                            payload[host] = donor / host
                    if host in payload:
                        queue.append(payload[host])

    for edge in edges:
        host = edge["host"]
        if not host or (host not in payload and not (base / host).is_file()):
            unresolved.append(edge)

    missing_symbols = []
    for path in visited:
        with pefile.PE(str(path), fast_load=True) as image:
            image.parse_data_directories(directories=[1])
            for entry in getattr(image, "DIRECTORY_ENTRY_IMPORT", ()):
                dll = entry.dll.decode("ascii").lower()
                hosts = schema.get(dll.rsplit("-", 1)[0], {"": dll})
                host = hosts.get(path.name.lower(), hosts.get(""))
                if not host:
                    continue
                provider = payload.get(host, base / host)
                if host == "comctl32.dll" and path.name.lower() in ("taskmgr.exe", "explorer++.exe"):
                    provider = next(base.parent.glob(
                        "WinSxS/arm64_microsoft.windows.common-controls_*_6.0.*/comctl32.dll"))
                if not provider.is_file():
                    continue
                available = exports(provider)
                for item in entry.imports:
                    key = item.name if item.name else item.ordinal
                    if key not in available:
                        missing_symbols.append({"image": path.name, "import": dll, "host": host,
                                                "symbol": key.decode("ascii") if item.name else key})
    return {
        "payload": sorted(path.name for path in payload.values()),
        "inspected": sorted(path.name for path in visited),
        "unresolved": unresolved,
        "missing_normal_symbols": missing_symbols,
        "imports": edges,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("donor", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("apps", type=Path, nargs="+")
    args = parser.parse_args()
    donor_apps = [args.donor / name for name in
                  ("Taskmgr.exe", "mmc.exe", "devmgr.dll", "mmcndmgr.dll", "mmcshext.dll")]
    graphics = [args.donor / name for name in ("d3d10warp.dll", "d3d12core.dll")]
    report = scan(args.base, args.donor, [*donor_apps, *args.apps], [*donor_apps, *graphics])
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{len(report['inspected'])} PE files scanned, {len(report['payload'])} donor files")
    for item in report["unresolved"]:
        print(f"{item['kind']}: {item['image']}: {item['import']} ({item['host']})")
    for item in report["missing_normal_symbols"]:
        print(f"export: {item['image']}: {item['host']}!{item['symbol']}")


if __name__ == "__main__":
    main()
