#!/usr/bin/env python3
"""Stage one local Windows binary base and both offline voice trees.

Does not download, install, register, load code, change settings or remove files.
Use --verify-only first. A partial build has no valid external READY receipt.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys
import tarfile
import zipfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
import derive_windows_voice_lock as inputs
import verify_windows_voice_bundle as bundle
from windows_receipts import require


def binding(voice_lock, voice_sha256, source):
    # The caller pins a separate, pre-reviewed derivation. Recomputing it
    # from the actual archives prevents an edited source map redirecting a DLL.
    lock = inputs.derive(**source)
    path = inputs.pin(voice_lock, voice_sha256, inputs.BLOCK)
    data = path.read_bytes()
    require(inputs.sha(data) == voice_sha256 and
            data == (json.dumps(lock, indent=2, sort_keys=True, allow_nan=False) + '\n').encode('utf-8'),
            'The supplied companion differs from the current archive derivation')
    return lock


def layout(lock, source):
    names = dict(lock['members_sha256'])
    sizes = {}
    with zipfile.ZipFile(source['archive']) as archive:
        regular = inputs.zip_members(archive, 512, 512 * inputs.MIB, 128 * inputs.MIB)
        receipt = bundle.checked_manifest(source['receipt'], source['receipt_sha256'])
        base = receipt['members_sha256']
        require(regular == set(base) and not regular.intersection(names), 'Incorrect base layout')
        names.update(base)
        for item in archive.infolist():
            sizes[item.filename] = item.file_size
        sizes['voice/' + bundle.HELPER] = sizes[bundle.HELPER]
    sizes['voice/voice-x86/' + bundle.HELPER] = (source['x86_build'].parent / bundle.HELPER).stat().st_size
    with zipfile.ZipFile(source['models_zip']) as archive:
        require(inputs.zip_members(archive, 5, 224 * inputs.MIB, 192 * inputs.MIB)
                == bundle.MODELS | {'NOTICE.txt'}, 'Unexpected model selection')
        for arch, prefix in bundle.ROOTS.items():
            for item in archive.infolist():
                sizes[prefix + 'models/' + item.filename] = item.file_size
            for name, item in lock['sources']['runtimes'][arch]['files'].items():
                sizes[prefix + name] = item['bytes']
    inputs.validate_names(names)
    require(sizes.keys() == names.keys() and all(0 < n <= 192 * inputs.MIB for n in sizes.values())
            and sum(sizes.values()) <= 1536 * inputs.MIB, 'Invalid staged member sizes')
    return names, sizes


def copy_member(stream, directory, name, sizes, names, written):
    # Names come only from the independently checked plan, never a raw tar path.
    require(name in names and name not in written, 'Unplanned or repeated member')
    parent = inputs.ordinary(directory, directory=True)
    parts = name.split('/')
    for component in parts[:-1]:
        parent = parent / component
        if not os.path.lexists(parent):
            parent.mkdir()
        inputs.ordinary(parent, directory=True)
    target = parent / parts[-1]
    require(not os.path.lexists(target) and target.is_relative_to(directory), 'Destination collision')
    remaining = sizes[name]
    h = hashlib.sha256()
    with target.open('xb') as output:
        while remaining:
            block = stream.read(min(remaining, inputs.BLOCK))
            require(block and len(block) <= remaining, 'Truncated member: ' + name)
            require(output.write(block) == len(block), 'Short write: ' + name)
            remaining -= len(block)
            h.update(block)
        require(not stream.read(1) and h.hexdigest() == names[name], 'Changed member: ' + name)
    inputs.pin(target, names[name], sizes[name], sizes[name])
    written.add(name)


def copy_runtime(archive, arch, lock, emit):
    runtime = lock['sources']['runtimes'][arch]
    chosen = {row['member']: (name, row['bytes']) for name, row in runtime['files'].items()}
    inputs.pin(archive, lock['archives'][arch], 32 * inputs.MIB, runtime['bytes'])
    with archive.open('rb') as raw:
        reader = inputs.BoundedTar(raw)
        with tarfile.open(fileobj=reader, mode='r|', bufsize=inputs.BLOCK) as contents:
            for item in contents:
                if item.name not in chosen:
                    continue
                name, count = chosen.pop(item.name)
                require(item.type in (tarfile.REGTYPE, tarfile.AREGTYPE) and item.size == count
                        and not item.issparse() and not item.linkname, 'Changed DLL metadata')
                with contents.extractfile(item) as stream:
                    emit(stream, bundle.ROOTS[arch] + name)
    require(not chosen, 'Incomplete runtime set')


def inspect_tree(root, names, sizes, ready):
    """Reject extra directories and aliases as well as changed regular files."""
    folders = {'': {'payload': True}}
    if ready:
        folders['']['READY.json'] = False
    for name in names:
        folder = 'payload'
        parts = name.split('/')
        for i, part in enumerate(parts):
            as_dir = i < len(parts) - 1
            require(folders.setdefault(folder, {}).setdefault(part, as_dir) == as_dir,
                    'Conflicting staged path')
            folder += '/' + part
    for prefix, expected in folders.items():
        parent = inputs.ordinary(root / prefix, directory=True)
        actual = set()
        with os.scandir(parent) as entries:
            for item in entries:
                require(item.name in expected and item.name not in actual, 'Unexpected staged entry')
                actual.add(item.name)
                path = inputs.ordinary(parent / item.name, directory=expected[item.name])
                if not expected[item.name] and prefix:
                    name = path.relative_to(root / 'payload').as_posix()
                    require(path.stat().st_size == sizes[name], 'Staged file mismatch: ' + name)
        require(actual == set(expected), 'Incomplete staged directory')


def confirm(root, lock, source, voice_lock, voice_sha256, names, sizes, report, ready_sha256=None):
    existing = ready_sha256 is not None
    receipt = root / 'READY.json'
    inspect_tree(root, names, sizes, existing)
    if existing:
        inputs.pin(receipt, ready_sha256, inputs.MIB)
    check = bundle.verify_bundle(source['archive'], source['receipt'], source['sha256'],
                                 root / 'payload', voice_lock, voice_sha256, source['x86_build'])
    require(check['state'] == 'PASS' and check['files'] == len(names), 'Final verification failed')
    require(binding(voice_lock, voice_sha256, source) == lock, 'Input changed while verifying')
    report = dict(report, state='STAGED_FILES_VERIFIED', payload='payload', checks=check,
                  members_sha256=names)
    encoded = (json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + '\n').encode('utf-8')
    require(len(encoded) <= inputs.MIB, 'Oversize staging receipt')
    inspect_tree(root, names, sizes, existing)
    if existing:
        require(inputs.sha(encoded) == ready_sha256, 'Staging receipt does not match the rederived report')
    else:
        with receipt.open('xb') as output:
            require(output.write(encoded) == len(encoded), 'Short receipt write')
    inputs.pin(receipt, inputs.sha(encoded), len(encoded), len(encoded))
    return {k: v for k, v in report.items() if k != 'members_sha256'} | {'receipt_sha256': inputs.sha(encoded)}


def stage(destination=None, *, voice_lock, voice_sha256, check_staged=None, ready_sha256=None, **source):
    require((check_staged is None) == (ready_sha256 is None) and
            (destination is None or check_staged is None), 'Check a receipt-pinned root or create a fresh one')
    paths = [inputs.local_path(p) for p in (*source.values(), voice_lock) if isinstance(p, Path)]
    target = check_staged if check_staged is not None else destination
    if target is not None:
        destination = inputs.local_path(target)
        inputs.ordinary(destination.parent, directory=True)
        inputs.validate_names([destination.name])
        if check_staged is None:
            require(not os.path.lexists(destination), 'Choose a new staging root')
        else:
            inputs.ordinary(destination, directory=True)
            inputs.pin(destination / 'READY.json', ready_sha256, inputs.MIB)
        protected = {inputs.PROJECT, *(p.parent for p in paths)}
        require(not any(destination.is_relative_to(root) for root in protected),
                'Use a staging root separate from the sources and receipts')
    lock = binding(voice_lock, voice_sha256, source)
    names, sizes = layout(lock, source)
    report = dict(schema_version=1, state='VERIFIED_NOT_STAGED', members=len(names),
                  bytes=sum(sizes.values()), base_sha256=source['sha256'],
                  base_receipt_sha256=source['receipt_sha256'], voice_sha256=voice_sha256,
                  x86_build_sha256=source['x86_sha256'], runtime='NOT_RUN', signature='NOT_RUN',
                  registration='NOT_RUN', installation='NOT_RUN')
    if destination is None:
        require(binding(voice_lock, voice_sha256, source) == lock, 'Input changed during preflight')
        return report
    if check_staged is not None:
        return confirm(destination, lock, source, voice_lock, voice_sha256, names, sizes, report, ready_sha256)
    inputs.ordinary(destination.parent, directory=True)
    destination.mkdir()
    inputs.ordinary(destination, directory=True)
    directory = destination / 'payload'
    directory.mkdir()
    written = set()

    def emit(stream, name):
        copy_member(stream, directory, name, sizes, names, written)

    with zipfile.ZipFile(source['archive']) as archive:
        for name in sorted(names.keys() - lock['members_sha256'].keys()):
            with archive.open(name) as stream:
                emit(stream, name)
        with archive.open(bundle.HELPER) as stream:
            emit(stream, bundle.ROOTS['x64'] + bundle.HELPER)
    helper = source['x86_build'].parent / bundle.HELPER
    dest = bundle.ROOTS['x86'] + bundle.HELPER
    with inputs.pin(helper, names[dest], sizes[dest], sizes[dest]).open('rb') as stream:
        emit(stream, dest)
    for arch in bundle.ROOTS:
        copy_runtime(source[arch + '_archive'], arch, lock, emit)
    with zipfile.ZipFile(source['models_zip']) as archive:
        for name in sorted(bundle.MODELS | {'NOTICE.txt'}):
            for prefix in bundle.ROOTS.values():
                with archive.open(name) as stream:
                    emit(stream, prefix + 'models/' + name)
    require(written == set(names), 'Incomplete staging')
    return confirm(destination, lock, source, voice_lock, voice_sha256, names, sizes, report)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('archive', type=Path)
    for field in ('receipt', 'x86-build', 'x64-archive', 'x86-archive', 'models-zip', 'voice-lock'):
        parser.add_argument('--' + field, type=Path, required=True)
    for field in ('sha256', 'receipt-sha256', 'x86-sha256', 'voice-sha256'):
        parser.add_argument('--' + field, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--verify-only', action='store_true')
    mode.add_argument('--destination', type=Path)
    mode.add_argument('--check-staged', type=Path)
    parser.add_argument('--ready-sha256')
    values = vars(parser.parse_args(argv))
    values.pop('verify_only')
    try:
        print(json.dumps(stage(**values), indent=2))
        return 0
    except (OSError, ValueError, TypeError, KeyError, AttributeError, EOFError, RuntimeError,
            tarfile.TarError, zipfile.BadZipFile, zlib.error) as error:
        missing = isinstance(error, FileNotFoundError)
        print(json.dumps(dict(state='BLOCKED' if missing else 'FAIL', reason=str(error))), file=sys.stderr)
        return 3 if missing else 2


if __name__ == '__main__':
    raise SystemExit(main())
