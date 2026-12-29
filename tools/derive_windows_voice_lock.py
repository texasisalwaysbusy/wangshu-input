#!/usr/bin/env python3
"""Derive a Windows voice companion from pinned local archives. Metadata only.

No staged-directory input, extraction, network, process, DLL loading or registration.
Use the matching checkout and independent handoff hashes. See WINDOWS-VOICE-INPUTS.md.
"""
import argparse
import bz2
import hashlib
import io
import json
import os
from pathlib import Path
import stat
import sys
import tarfile
import zipfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_windows_package import SHA256, digest, validate_names, verify
from verify_windows_voice_bundle import (
    HELPER, LIBRARIES, MODELS, PRODUCTION, PROVIDER, ROOTS, X86_LOCK_SHA256,
    check_build, checked_manifest, expected_files, windows_dependencies,
)
from windows_receipts import PROJECT, read_json, require, source_inputs, verify_pe_stream


MIB = 1 << 20
BLOCK = 64 << 10
DEPENDENCIES = '7b8a4219e5cf5544162a3ec2bea7f37d085ea84881cc3154e27a5880791573e4'
# This model manifest has no forced working-tree line ending. Pin both exact
# checkouts. The companion must record the digest of the bytes actually used.
MODEL_LOCKS = {
    '876d7bd0b533ef025416ca049c4effa61fbc409c83cbea4602ad0fd5ba24a137',  # LF
    '396bff209296dfbe113dd96065dd2de2b64ce74d5ea3a0bb33b38a6de710dd9d',  # CRLF
}
# The reviewed rebuilt ZIP differs from the historical local_voice_pack.
MODEL_PACK = (176343655, '72a9ce9934c65b737d9e54b19c51541735f2d34bcea78e92b3927a7f41c8a65c')
NOTICE = (11664, '81e23ab63369129f3fa981c2d78b48109eabd69c8118ec4edc1d0bf6624ecf36')
X86_RECEIPT = 'voice-helper-source-attestation.json'
TARGETS = LIBRARIES | {PROVIDER}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def local_path(path):
    path = Path(path)
    require((not path.anchor or path.is_absolute()) and not path.drive.startswith('\\\\')
            and '..' not in path.parts, 'Use a local path with no implicit drive')
    return path.absolute()


def ordinary(path, directory=False):
    path = local_path(path)
    for component in (*reversed(path.parents), path):
        info = component.lstat()
        want_dir = directory or component != path
        require(not (getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)
                and (stat.S_ISDIR(info.st_mode) if want_dir else stat.S_ISREG(info.st_mode)),
                'Redirected or unexpected input type: ' + component.name)
    require(path.resolve(strict=True) == path, 'Redirected input path')
    if not directory:
        validate_names([path.name])
        require(info.st_nlink == 1, 'Aliased input file: ' + path.name)
    return path


def pin(path, expected, limit, exact=None):
    path = ordinary(path)
    size = path.stat().st_size
    require(0 < size <= limit and (exact is None or size == exact), 'Input size mismatch: ' + path.name)
    require(isinstance(expected, str) and SHA256.fullmatch(expected) and digest(path) == expected,
            'Independent SHA-256 mismatch: ' + path.name)
    return path


def zip_members(package, max_entries, max_total, max_one):
    entries = package.infolist()
    require(0 < len(entries) <= max_entries and sum(i.file_size for i in entries) <= max_total,
            'ZIP member count or output size outside limits')
    for i in entries:
        require(i.orig_filename == i.filename and len(i.filename) <= 512 and not i.is_dir()
                and stat.S_IFMT(i.external_attr >> 16) in (0, stat.S_IFREG)
                and not (i.external_attr & 0x410) and not (i.flag_bits & 1)
                and i.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)
                and i.file_size <= max_one, 'Unsupported ZIP member')
    return validate_names(i.filename for i in entries)


def unique_object(pairs):
    obj = dict(pairs)
    require(len(pairs) == len(obj), 'Duplicate build receipt key')
    return obj


def base_members(archive, receipt, expected):
    # Bound the container before invoking the existing full member/CRC/PE verifier.
    with zipfile.ZipFile(archive) as package:
        names = zip_members(package, 512, 512 * MIB, 128 * MIB)
        require(PRODUCTION in names and 0 < package.getinfo(PRODUCTION).file_size <= 2 * MIB,
                'Missing or oversize production evidence')
    status = verify(archive, receipt, expected)
    require(status['package_kind'] == 'binary', 'Binary development base required')
    record = read_json(receipt)
    members = record['members_sha256']
    require(record.get('voice_models_or_engine_included') is False
            and record.get('source_stable_and_full_input_membership') == 'PASS'
            and record.get('runtime_sha256') == members['evidence/runtime.json'], 'Incomplete base evidence')
    with zipfile.ZipFile(archive) as package:
        data = package.read(PRODUCTION)
    require(sha(data) == members[PRODUCTION], 'Production receipt changed')
    production = json.loads(data.decode('utf-8'), object_pairs_hook=unique_object)
    require(isinstance(production, dict), 'Invalid production evidence')
    return members, production


def helper_build(record, inputs, arch, root=None):
    scope = 'production' if arch == 'x64' else 'voice-helper-only'
    outputs = check_build(record, scope, inputs)
    require(record['project_root'] == str(PROJECT), 'Different source checkout')
    output = Path(record['output_root'])
    require(output.is_absolute() and (root is None or str(root) == record['output_root']),
            'Wrong original build directory')
    compilers = record['compilers']
    require(set(compilers) == ({'x86', 'x64'} if arch == 'x64' else {'x86'}), 'Wrong compiler set')
    compiler = compilers[arch]
    require(Path(compiler['path']).is_absolute() and SHA256.fullmatch(compiler['sha256']),
            'Compiler identity missing')
    entries = record['commands']
    require(len(entries) == len(outputs) and {e['output'] for e in entries} == set(outputs)
            and all(type(e.get('exit_code')) is int and e['exit_code'] == 0 for e in entries),
            'Invalid, missing or failed build commands')
    command = next(e['command'] for e in entries if e['output'] == HELPER)
    require(command == [compiler['path'], '-std=c++17', '-O2', '-Wall', '-Wextra', '-Wl,--no-insert-timestamp',
                        '-municode', '-static', 'windows/voice_helper.cpp', '-o', str(output / HELPER),
                        '-lwinmm', '-lbcrypt'], 'Unexpected helper build command')
    return outputs[HELPER]


def model_members(path, model, license_text):
    # Check the exact source references and attribution used by package_voice.py.
    notice = ('Wangshu optional offline bilingual voice model\nApache-2.0\nSource: ' + model['source']
              + '\nModel card: ' + model['model_card'] + '\n\n' + license_text).encode('utf-8')
    require((len(notice), sha(notice)) == NOTICE, 'Expected model NOTICE changed')
    selected = model['selected_files']
    require(selected.keys() == MODELS, 'Unexpected model set')
    result = {}
    with zipfile.ZipFile(path) as package:
        require(zip_members(package, 5, 224 * MIB, 192 * MIB) == MODELS | {'NOTICE.txt'},
                'Wrong model ZIP membership')
        for name, meta in sorted(selected.items()):
            info = package.getinfo(name)
            require(0 < info.file_size == meta['bytes'], 'Unexpected model file length')
            with package.open(info) as source:
                result[name] = hashlib.file_digest(source, 'sha256').hexdigest()
            require(result[name] == meta['sha256'], 'Model file mismatch: ' + name)
        require(package.getinfo('NOTICE.txt').file_size == NOTICE[0]
                and package.read('NOTICE.txt') == notice, 'Incorrect model attribution')
        result['NOTICE.txt'] = NOTICE[1]
    return result


class BoundedTar:
    """One complete bzip2 stream with a hard cap on all output, including metadata."""

    def __init__(self, source):
        self.source = source
        self.decoder = bz2.BZ2Decompressor()
        self.total = self.last_nonzero = 0

    def read(self, size):
        while not self.decoder.eof:
            data = b''
            if self.decoder.needs_input:
                data = self.source.read(BLOCK)
                require(data, 'Truncated bzip2 input')
            chunk = self.decoder.decompress(data, max_length=min(size, BLOCK))
            if end := len(chunk.rstrip(b'\0')):
                self.last_nonzero = self.total + end
            self.total += len(chunk)
            require(self.total <= 256 * MIB, 'Excessive tar expansion')
            if chunk:
                return chunk
        require(not self.decoder.unused_data and not self.source.read(1), 'Trailing compressed data')
        return b''


def dll_hash(source, member, architecture):
    # A streaming tar member cannot seek. Keep only its bounded PE prefix.
    head = source.read(min(member.size, BLOCK))
    verify_pe_stream(io.BytesIO(head), member.size, member.name, architecture, True)
    size = len(head)
    h = hashlib.sha256(head)
    while chunk := source.read(BLOCK):
        size += len(chunk)
        h.update(chunk)
    require(size == member.size, 'Truncated DLL')
    return h.hexdigest()


HEADER = 'include/sherpa-onnx/c-api/c-api.h'


def normalized_header(data):
    require(0 < len(data) <= MIB and b'\x00' not in data, 'Invalid C API header')
    return b'\n'.join(line.rstrip(b' \t') for line in data.replace(b'\r\n', b'\n').split(b'\n'))


def header_evidence(spec):
    path = ordinary(PROJECT / 'third_party/sherpa/c-api.h')
    require(spec['source_archive'] == 'sherpa-windows-asr' and spec['member'] == HEADER
            and path.stat().st_size <= MIB, 'Unexpected C API header source')
    raw = path.read_bytes()
    expected = spec['local_sha256']
    require(sha(normalized_header(raw)) == expected, 'Vendored C API header differs from lock')
    return dict(checked_out_sha256=sha(raw), normalized_sha256=expected)


def runtime_members(source, dep, arch, header=None):
    root = dep['archive'].removesuffix('.tar.bz2')
    require(arch in ROOTS and root + '.tar.bz2' == dep['archive']
            and '-win-' + arch + '-' in root, 'Unexpected runtime release')
    found, seen, prefixes = {}, set(), {}
    reader = BoundedTar(source)
    with tarfile.open(fileobj=reader, mode='r|', bufsize=BLOCK) as package:
        for item in package:
            name = item.name
            require(len(seen) < 4096 and name.isascii() and len(name) <= 512 and name.count('/') <= 16
                    and item.type in (tarfile.DIRTYPE, tarfile.REGTYPE, tarfile.AREGTYPE)
                    and not item.issparse() and not item.linkname and 0 <= item.size <= 96 * MIB
                    and (not item.isdir() or not item.size), 'Unsupported runtime member')
            validate_names([name])
            parts = name.split('/')
            require(parts[0] == root and (len(parts) > 1 or item.isdir()) and name not in seen,
                    'Duplicate or foreign runtime path')
            seen.add(name)
            for i in range(1, len(parts) + 1):
                path = '/'.join(parts[:i])
                identity = (path, i != len(parts) or item.isdir())
                require(prefixes.setdefault(path.casefold(), identity) == identity,
                        'Case collision or conflicting directory')
            if header is not None and name == root + '/' + HEADER:
                require(arch == 'x64' and item.isfile() and 0 < item.size <= MIB,
                        'Invalid upstream C API header')
                with package.extractfile(item) as stream:
                    raw = stream.read(MIB + 1)
                require(len(raw) == item.size and sha(normalized_header(raw)) == header['normalized_sha256'],
                        'Upstream C API header differs from vendored declarations')
                header.update(member=name, bytes=item.size, archive_member_sha256=sha(raw))
            leaf = parts[-1]
            if leaf.casefold() not in TARGETS:
                continue
            require(leaf in TARGETS and leaf not in found and len(parts) == 3 and parts[1] in ('bin', 'lib')
                    and item.isfile() and item.offset_data - item.offset == 512,
                    'Ambiguous or misplaced runtime DLL')
            with package.extractfile(item) as stream:
                found[leaf] = dict(member=name, bytes=item.size, sha256=dll_hash(stream, item, arch))
        # Consume padding and the bzip2 trailer. Reject a second hidden archive.
        require(package.fileobj.read(512) == bytes(512), 'Missing tar end blocks')
        while tail := package.fileobj.read(BLOCK):
            require(not any(tail) and len(tail) % 512 == 0, 'Unexpected tar trailer')
        require(reader.last_nonzero <= package.offset and reader.total >= package.offset + 1024,
                'Invalid tar end marker')
    if header is not None:
        require(root + '/' + HEADER in seen and 'member' in header, 'Missing upstream C API header')
    require(found.keys() >= LIBRARIES, 'Missing runtime DLL: ' + arch)
    return found


def derive(archive, receipt, sha256, receipt_sha256, x86_build, x86_sha256,
           x64_archive, x86_archive, models_zip):
    for path in (archive, receipt, x86_build, x64_archive, x86_archive, models_zip):
        local_path(path)
    paths = {'x64': x64_archive, 'x86': x86_archive}
    for name in ('speech-dependencies.json', 'windows-speech-x86.json', 'voice-model-source.json'):
        require(ordinary(PROJECT / 'docs' / name).stat().st_size <= MIB, 'Oversize source lock')
    deps = windows_dependencies(DEPENDENCIES)
    missing = [a for a, p in paths.items() if not os.path.lexists(p)]
    if missing:
        raise FileNotFoundError('Missing pinned release archive(s): ' + ', '.join(missing))
    manifest = ordinary(PROJECT / 'docs/voice-model-source.json')
    model_sha = digest(manifest)
    require(model_sha in MODEL_LOCKS, 'Unreviewed model source lock')
    models = checked_manifest(manifest, model_sha)
    license_file = ordinary(PROJECT / 'data/SHERPA-ONNX-LICENSE.txt')
    hashes = {}

    def check(path, identity, limit, size=None):
        path = pin(path, identity, limit, size)
        require(path not in hashes, 'Reused input')
        hashes[path] = identity
        return path

    for arch, path in paths.items():
        dep = deps['sherpa-windows-asr' + ('-x86' if arch == 'x86' else '')]
        require(path.name == dep['archive'], 'Wrong official archive name')
        check(path, dep['sha256'], 32 * MIB, dep['bytes'])
    require(archive.name == 'wangshu-ime-windows-personal-dev.zip' and receipt.name == 'artifact.json'
            and x86_build.name == X86_RECEIPT and models_zip.name == 'wangshu-voice-zh-en-v1.zip',
            'Use original package, receipt and helper names')
    archive = check(archive, sha256, 256 * MIB)
    receipt = check(receipt, receipt_sha256, 2 * MIB)
    x86_build = check(x86_build, x86_sha256, 2 * MIB)
    check(models_zip, MODEL_PACK[1], 192 * MIB, MODEL_PACK[0])
    inputs = source_inputs(PROJECT)
    base, production = base_members(archive, receipt, sha256)
    helper = read_json(x86_build)
    x64 = helper_build(production, inputs, 'x64')
    x86 = helper_build(helper, inputs, 'x86', x86_build.parent)
    require(x64 == base[HELPER] and production['compilers']['x86']['sha256'] == helper['compilers']['x86']['sha256'],
            'Different x64 helper or x86 compiler')
    exe = check(x86_build.parent / HELPER, x86, 64 * MIB)
    with exe.open('rb') as stream:
        verify_pe_stream(stream, exe.stat().st_size, HELPER, 'x86', False)

    model_hashes = model_members(models_zip, models, license_file.read_text(encoding='utf-8'))
    members, runtimes = {}, {}
    header = header_evidence(deps['vendored_c_api_header'])
    for arch, prefix in ROOTS.items():
        path = paths[arch]
        dep = deps['sherpa-windows-asr' + ('-x86' if arch == 'x86' else '')]
        with path.open('rb') as source:
            found = runtime_members(source, dep, arch, header if arch == 'x64' else None)
        runtimes[arch] = dict(archive=path.name, bytes=dep['bytes'], files=found)
        members[prefix + HELPER] = x64 if arch == 'x64' else x86
        members.update({prefix + name: value['sha256'] for name, value in found.items()})
        members.update({prefix + 'models/' + name: value for name, value in model_hashes.items()})

    lock = dict(schema_version=1, kind='wangshu-windows-dual-voice', base_sha256=sha256,
                helper_receipt_sha256=x86_sha256, dependencies_sha256=DEPENDENCIES,
                model_manifest_sha256=model_sha, version=deps['version'],
                archives={arch: hashes[path.absolute()] for arch, path in paths.items()},
                members_sha256=members,
                sources=dict(base_receipt_sha256=receipt_sha256, x86_lock_sha256=X86_LOCK_SHA256,
                             model_zip_sha256=MODEL_PACK[1], model_zip_bytes=MODEL_PACK[0],
                             notice_sha256=NOTICE[1], notice_bytes=NOTICE[0], header=header, runtimes=runtimes))
    expected_files(base, production, helper, lock, inputs, deps, models)
    for path, expected in hashes.items():
        require(digest(ordinary(path)) == expected, 'Input changed while deriving lock: ' + path.name)
    require(windows_dependencies(DEPENDENCIES) == deps and digest(manifest) == model_sha
            and source_inputs(PROJECT) == inputs, 'Source changed while deriving lock')
    return lock


def generate(output=None, **inputs):
    if output is not None:
        output = local_path(output)
        parent = ordinary(output.parent, directory=True)
        validate_names([output.name])
        require(output.suffix == '.json' and not os.path.lexists(output), 'Choose a new .json output file')
        protected = {PROJECT} | {p.absolute().parent for p in inputs.values() if isinstance(p, Path)}
        require(all(not parent.is_relative_to(root) for root in protected), 'Use a separate output directory')
    lock = derive(**inputs)
    data = (json.dumps(lock, indent=2, sort_keys=True, allow_nan=False) + '\n').encode('utf-8')
    require(len(data) < BLOCK, 'Metadata outside limits')
    if output is not None:
        ordinary(output.parent, directory=True)
        with output.open('xb') as target:
            target.write(data)
        pin(output, sha(data), BLOCK, len(data))
    return dict(state='PASS', scope='local companion input identities and PE headers',
                voice_sha256=sha(data), bytes=len(data), members=len(lock['members_sha256']),
                written=output is not None, assembled='NOT_RUN', signatures='NOT_RUN',
                registration='NOT_RUN', runtime='NOT_RUN')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('archive', type=Path)
    for name in ('receipt', 'x86-build', 'x64-archive', 'x86-archive', 'models-zip'):
        parser.add_argument('--' + name, type=Path, required=True)
    for name in ('sha256', 'receipt-sha256', 'x86-sha256'):
        parser.add_argument('--' + name, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--output', type=Path)
    mode.add_argument('--verify-only', action='store_true', help='Derive the digest without writing any file')
    args = vars(parser.parse_args(argv))
    args.pop('verify_only')
    try:
        print(json.dumps(generate(**args), indent=2))
        return 0
    except FileNotFoundError as error:
        print(json.dumps(dict(state='BLOCKED', reason=str(error))), file=sys.stderr)
        return 3
    except (OSError, ValueError, TypeError, KeyError, AttributeError, EOFError, RuntimeError,
            tarfile.TarError, zipfile.BadZipFile, zlib.error) as error:
        print(json.dumps(dict(state='FAIL', reason=str(error))), file=sys.stderr)
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
