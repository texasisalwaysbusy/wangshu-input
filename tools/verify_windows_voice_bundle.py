#!/usr/bin/env python3
"""Verify the staged Windows base and both optional voice trees. Never load a DLL.

Requires the original project sources, independently pinned base ZIP and
companion release receipt. Verifies an assembled tree, not signatures, runtime,
provenance of the publisher, or the safety of untrusted binaries.
"""
import argparse
import hashlib
import json
import sys
import zipfile
from pathlib import Path

from verify_windows_package import (
    ARCHITECTURES, SHA256, digest, inventory, validate_names, verify,
)
from windows_receipts import (
    PROJECT, existing_file, read_json, require, source_inputs, verify_pe_stream,
)

HELPER = 'wangshu-voice-helper.exe'
PRODUCTION = 'evidence/source-attestation.json'
ROOTS = {'x64': 'voice/', 'x86': 'voice/voice-x86/'}
MODELS = {'encoder.onnx', 'decoder.onnx', 'joiner.onnx', 'tokens.txt'}
LIBRARIES = {'onnxruntime.dll', 'sherpa-onnx-c-api.dll'}
PROVIDER = 'onnxruntime_providers_shared.dll'


def checked_manifest(path, expected):
    path = existing_file(path)
    require(isinstance(expected, str) and SHA256.fullmatch(expected)
            and digest(path) == expected, 'Receipt identity mismatch')
    data = read_json(path)
    require(digest(path) == expected, 'Receipt changed during read')
    return data


# Android's AAR binds the exact shared source-lock bytes. Keep the Windows
# supplement independently pinned, and pair it only with its reviewed base.
X86_LOCK_SHA256 = '4acd36ad831e88429d8cbbfd530ae0b50e55fc23e6e445dc22bf2b3d698924ed'


def windows_dependencies(expected):
    shared = checked_manifest(PROJECT / 'docs/speech-dependencies.json', expected)
    extra = checked_manifest(PROJECT / 'docs/windows-speech-x86.json', X86_LOCK_SHA256)
    require(type(extra.get('schema_version')) is int and extra['schema_version'] == 1
            and extra.get('dependencies_sha256') == expected
            and extra.get('version') == shared.get('version'), 'Mismatched Windows supplement')
    key = 'sherpa-windows-asr-x86'
    require(key not in shared, 'Conflicting Windows archive sources')
    return {**shared, key: extra[key]}


def check_build(build, scope, inputs):
    require(type(build.get('schema_version')) is int and build['schema_version'] == 2 and build.get('tests_build') is False
            and build.get('build_scope') == scope and type(build.get('exit_code')) is int
            and build['exit_code'] == 0 and build.get('source_stable') is True
            and build.get('compilers_stable') is True and build.get('changed_during_build') == []
            and build.get('compilers_changed') == [], 'Not a stable ' + scope + ' build')
    require(bool(inputs) and 'windows/voice_helper.cpp' in inputs
            and build.get('inputs_sha256') == inputs, 'Mismatched source set for ' + scope)
    outputs = build.get('outputs')
    require(isinstance(outputs, dict) and HELPER in outputs, 'No helper output')
    return outputs


def expected_files(base, primary, helper, lock, inputs, dependencies, models):
    # The independently pinned lock binds the archives, DLLs and companion
    # executable. An observed DLL from an old test is never an implicit pin.
    require(type(lock.get('schema_version')) is int and lock['schema_version'] == 1
            and lock.get('kind') == 'wangshu-windows-dual-voice', 'Wrong voice lock')
    require(all(not k.casefold().startswith('voice/') for k in base), 'Overlapping base')
    output = check_build(primary, 'production', inputs)
    require(set(output) == set(ARCHITECTURES) and all(base.get(k) == h for k, h in output.items()),
            'Base executable set differs from production build')
    x86 = check_build(helper, 'voice-helper-only', inputs)
    require(set(x86) == {HELPER}, 'Mixed x86 build scope')
    supplied = lock.get('members_sha256')
    require(isinstance(supplied, dict) and all(isinstance(v, str) and SHA256.fullmatch(v)
                                               for v in supplied.values()), 'Invalid companion hashes')
    require(set(models['selected_files']) == MODELS, 'Unknown model members')
    require(lock.get('version') == dependencies['version'], 'Speech version mismatch')
    require(isinstance(lock.get("archives"), dict) and set(lock["archives"]) == set(ROOTS),
            'Both upstream archive identities required')
    keys = set()
    executable = {}
    for arch, prefix in ROOTS.items():
        # x86 needs its own reviewed upstream identity. A version string, the
        # x64 archive or a folder name cannot substitute for that evidence.
        dep = dependencies.get('sherpa-windows-asr' + ('' if arch == 'x64' else '-x86'))
        require(isinstance(dep, dict) and isinstance(dep.get('sha256'), str)
                and SHA256.fullmatch(dep['sha256']) and lock['archives'][arch] == dep['sha256'],
                'Missing or mismatched upstream archive for ' + arch)
        require(supplied.get(prefix + HELPER) == (output if arch == 'x64' else x86)[HELPER],
                'Wrong helper ' + arch)
        for name, meta in models['selected_files'].items():
            member = prefix + 'models/' + name
            require(supplied.get(member) == meta['sha256'], 'Wrong model ' + member)
            keys.add(member)
        keys.add(prefix + 'models/NOTICE.txt')
        libraries = set(LIBRARIES)
        if prefix + PROVIDER in supplied:
            libraries.add(PROVIDER)
        for name in libraries | {HELPER}:
            keys.add(prefix + name)
            executable[prefix + name] = (arch, name != HELPER)
    require(lock['archives']['x64'] != lock['archives']['x86'], 'Reused runtime archive')
    require(set(supplied) == keys, 'Missing or unexpected voice file')
    require(supplied['voice/models/NOTICE.txt'] == supplied['voice/voice-x86/models/NOTICE.txt'],
            'Different model notices')
    require(all(base.get(k) == v for k, v in inputs.items() if k.startswith('data/')),
            'Base data differs from build inputs')
    validate_names([*base, *supplied])
    return base | supplied, executable


def verify_files(files, expected, executable):
    require(set(files) == set(expected), 'Incomplete or unexpected assembled membership')
    for name, path in files.items():
        require(path.stat().st_size > 0 and digest(path) == expected[name], 'Staged file mismatch: ' + name)
        if name in executable:
            with path.open('rb') as source:
                verify_pe_stream(source, path.stat().st_size, name, *executable[name])


def verify_bundle(archive, receipt, expected, extracted, voice_lock, voice_sha256, x86_build):
    base_status = verify(archive, receipt, expected)
    require(base_status['package_kind'] == 'binary', 'Binary base required')
    # Re-read membership from the already pinned ZIP itself, avoiding a second
    # unauthenticated receipt read between base and assembled verification.
    with zipfile.ZipFile(archive) as package:
        members = validate_names(entry.orig_filename for entry in package.infolist())
        base = {}
        for name in members:
            with package.open(name) as stream:
                base[name] = hashlib.file_digest(stream, 'sha256').hexdigest()
    lock = checked_manifest(voice_lock, voice_sha256)
    require(lock['base_sha256'] == base_status['archive_sha256'], 'Wrong companion for base ZIP')
    files = inventory(extracted)
    require(PRODUCTION in files, 'Missing production evidence')
    primary = checked_manifest(files[PRODUCTION], base[PRODUCTION])
    x86 = checked_manifest(x86_build, lock['helper_receipt_sha256'])
    dependencies = windows_dependencies(lock['dependencies_sha256'])
    models = checked_manifest(PROJECT / 'docs/voice-model-source.json', lock['model_manifest_sha256'])
    inputs = source_inputs(PROJECT)
    complete, pe = expected_files(base, primary, x86, lock, inputs, dependencies, models)
    verify_files(files, complete, pe)
    require(inputs == source_inputs(PROJECT) and digest(archive) == base_status['archive_sha256']
            and inventory(extracted) == files, 'Source or staging changed during checks')
    return dict(state='PASS', scope='assembled file identities and PE headers',
                base_sha256=base_status['archive_sha256'], voice_sha256=voice_sha256,
                files=len(complete), signature='NOT_RUN', registration='NOT_RUN', runtime='NOT_RUN')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    for arg in ['receipt', 'extracted', 'voice-lock', 'x86-build']:
        parser.add_argument('--' + arg, type=Path, required=True)
    parser.add_argument('--sha256', dest='expected', required=True)
    parser.add_argument('--voice-sha256', required=True)
    print(json.dumps(verify_bundle(**vars(parser.parse_args())), indent=2))


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, RuntimeError, zipfile.BadZipFile) as error:
        print('REFUSED: ' + str(error), file=sys.stderr)
        sys.exit(2)
