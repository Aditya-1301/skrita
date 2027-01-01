#!/usr/bin/env python3
"""Verify the starter inventory against shipped bundle bytes (standard library only)."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import xml.etree.ElementTree as ET
import zipfile
import zlib


def preset_xml(data):
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('Preset is not PNG/KPP')
    offset = 8
    while offset < len(data):
        length = struct.unpack('>I', data[offset:offset + 4])[0]
        kind = data[offset + 4:offset + 8]
        payload = data[offset + 8:offset + 8 + length]
        offset += length + 12
        if kind == b'zTXt' and payload.startswith(b'preset\0'):
            return ET.fromstring(zlib.decompress(payload.split(b'\0', 1)[1][1:]))
    raise ValueError('No preset XML found')


def verify(root, inventory):
    assert inventory['schema_version'] == 1
    assert [p['role'] for p in inventory['presets']] == [
        'graphite_pencil', 'hard_ink_pen', 'pressure_ink_pen', 'opaque_round_paint',
        'soft_airbrush', 'smudge', 'broad_marker', 'soft_eraser']
    assert [p['initial_size_px'] for p in inventory['presets']] == [8, 6, 10, 24, 80, 32, 32, 40]
    bundle = root / inventory['bundle']['path']
    assert hashlib.sha256(bundle.read_bytes()).hexdigest() == inventory['bundle']['sha256'], 'Bundle changed'
    with zipfile.ZipFile(bundle) as archive:
        manifest = ET.fromstring(archive.read('META-INF/manifest.xml'))
        ns = '{urn:oasis:names:tc:opendocument:xmlns:manifest:1.0}'
        entries = {e.get(ns + 'full-path'): e.get(ns + 'md5sum') for e in manifest}
        for preset in inventory['presets']:
            data = archive.read(preset['bundle_member'])
            for algorithm in ('md5', 'sha256'):
                assert hashlib.new(algorithm, data).hexdigest() == preset[algorithm], preset['role']
            assert entries[preset['bundle_member']].lower() == preset['md5']
            xml = preset_xml(data)
            assert xml.get('name') == preset['resource_name']
            assert xml.get('paintopid') == preset['paintop_id']
            assert Path(preset['bundle_member']).name == preset['filename']
            params = {e.get('name'): e.text for e in xml}
            for key, value in preset['verified_parameters'].items():
                assert params.get(key) == value, (preset['role'], key)
            for dependency in preset['declared_dependencies']:
                contents = archive.read(dependency['bundle_member'])
                assert hashlib.sha256(contents).hexdigest() == dependency['sha256']
            print('OK', preset['role'], preset['resource_name'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args()
    inventory = json.loads((Path(__file__).parent / 'presets.json').read_text())
    verify(args.root, inventory)
    print('Verified 8 starter presets, manifest MD5s, SHA-256s, XML identities and declared dependencies.')


if __name__ == '__main__':
    main()
