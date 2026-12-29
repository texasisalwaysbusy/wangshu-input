"""Read-only verification of the two pinned voice profiles.

python -I -B tools/check_voice_profiles.py
python -I -B tools/check_voice_profiles.py --profile production --package <reviewed.zip>

The default check reads repository metadata and source declarations only. An
explicit package check reads one local ZIP, never extracts or runs its model.
No paths from the package or its metadata are trusted as filesystem paths.
"""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
import zipfile


ROOT = Path(__file__).resolve().parents[1]
# Explicit review is required for any new model, license, recipe or default.
MANIFEST_LF_SHA256 = '82acb0759bf72ff05024ba0fcad79acd54a0b27c5ce51c7181e4a219b78725ec'
MODEL_SOURCE_LF_SHA256 = '876d7bd0b533ef025416ca049c4effa61fbc409c83cbea4602ad0fd5ba24a137'
FILES = ('encoder.onnx', 'decoder.onnx', 'joiner.onnx', 'tokens.txt')
NAMES = ('production', 'xasr-dev')
JAVA = 'android/app/src/main/java/org/wangshu/ime/'
REPLAY = 'android/app/src/androidTestFull/java/org/wangshu/ime/VoiceProfileReplay.java'
PROBE = 'tools/speech_profile_probe.cpp'


def require(value, reason):
    if not value:
        raise ValueError(reason)


def local_file(path):
    path = Path(path)
    require((not path.anchor or path.is_absolute()) and '..' not in path.parts
            and not path.drive.startswith('\\\\') and not str(path).startswith('//'),
            'Require a plain local file path')
    path = path.absolute()
    for part in (*reversed(path.parents), path):
        require(':' not in part.name and not part.name.endswith((' ', '.')),
                'Ambiguous local path')
        info = part.lstat()
        require(not getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
                'Reparse point refused')
        kind = stat.S_ISREG if part == path else stat.S_ISDIR
        require(kind(info.st_mode), 'Non-regular path refused')
    return path


def sha(data):
    return hashlib.sha256(data).hexdigest()


def text_bytes(path):
    return local_file(ROOT / path).read_bytes().replace(b'\r\n', b'\n')


def pinned_json(data, expected):
    require(sha(data) == expected, 'Reviewed manifest or dependency hash differs')
    return json.loads(data.decode('utf-8'))


def notice(profile, license_text):
    """Reconstruct the archived statement independently of the candidate ZIP."""
    source = profile['source']
    if profile['usage'] == 'production':
        prefix = ('Wangshu optional offline bilingual voice model\nApache-2.0\n'
                  'Source: ' + source['url'] + '\nModel card: ' + source['model_card'] + '\n\n')
    else:
        require(profile['usage'] == 'development-only', 'Unknown distribution scope')
        prefix = ('Wangshu research voice model ' + profile['version'] + '. Development testing only.\n'
                  'X-ASR by GilgameshWind (Gilgamesh-J), Apache License 2.0. Upstream card: '
                  + source['model_card'] + '\nINT8 export by sherpa-onnx, source: '
                  + source['url'] + '\nThe four model files have unchanged bytes; '
                  'encoder/joiner are renamed.\n\n')
    return prefix.encode('utf-8') + license_text


def check_records(manifest):
    runtime = manifest['runtimes']['product']
    locks = {name: pinned_json(local_file(ROOT / name).read_bytes(), digest)
             for name, digest in runtime['dependency_locks'].items()}
    deps = locks['docs/speech-dependencies.json']
    companion = locks['docs/windows-speech-x86.json']
    version = 'sherpa-onnx v{}, ONNX Runtime {}'.format(runtime['sherpa_onnx'], runtime['onnxruntime'])
    require(deps['version'] == companion['version'] == version and
            companion['dependencies_sha256'] == runtime['dependency_locks']['docs/speech-dependencies.json'],
            'Target dependency mismatch')
    require(sha(text_bytes('third_party/sherpa/c-api.h')) == deps['vendored_c_api_header']['local_sha256'],
            'Vendored C API header mismatch')
    require("fullImplementation files('libs/" + runtime['android_aar'] + "')" in
            text_bytes('android/app/build.gradle').decode(), 'Full AAR declaration differs')
    source = pinned_json(text_bytes('docs/voice-model-source.json'), MODEL_SOURCE_LF_SHA256)
    model = manifest['profiles']['production']
    require(model['selected_files'] == source['selected_files']
            and model['source']['url'] == source['source']
            and all(model['source'][k] == source[k] for k in ('model_card', 'sha256', 'bytes')),
            'Production source or selected members differ')
    # The old local_voice_pack receipt predates the rebuilt production archive.
    # Read only literal identities, never import or execute the packaging script.
    tree = ast.parse(text_bytes('tools/derive_windows_voice_lock.py'))
    identities = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and len(node.targets) == 1:
            name = getattr(node.targets[0], 'id', '')
            if name in ('MODEL_PACK', 'NOTICE'):
                require(name not in identities, 'Duplicate Windows archive pin')
                identities[name] = ast.literal_eval(node.value)
    pack = model['package']
    require(identities == {'MODEL_PACK': (pack['bytes'], pack['sha256']),
                           'NOTICE': (pack['notice']['bytes'], pack['notice']['sha256'])},
            'Production Windows pack or NOTICE differs')
    license_text = text_bytes('third_party/sherpa/LICENSE')
    require(license_text == text_bytes('data/SHERPA-ONNX-LICENSE.txt'), 'License copies differ')
    for profile in manifest['profiles'].values():
        statement = notice(profile, license_text)
        require(profile['package']['notice'] == dict(name='NOTICE.txt', bytes=len(statement),
                                                      sha256=sha(statement)), 'NOTICE origin mismatch')


# Static declaration guards. Runtime behavior needs JNI and native host tests.
_TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/|\s+', re.S)


def compact(text):
    return _TOKEN.sub(lambda m: m[0] if m[0][0] == '"' else '', text)


def expect(source, *snippets):
    for snippet in snippets:
        require(source.count(snippet) == 1, 'Missing or ambiguous declaration: ' + snippet[:55])


def check_android_isolation(manifest, source):
    ordinary, lab = [manifest['profiles'][name] for name in NAMES]
    java = compact(source(JAVA + 'VoiceModels.java'))
    gradle = compact(source('android/app/build.gradle'))
    expect(gradle, "deflabArgument=gradle.startParameter.projectProperties['wangshuDevXasr']",
           "defdevXasr=labArgument=='1'", "if(variant.name!='fullDebug')variant.enable=false",
           "layout.buildDirectory.set(layout.projectDirectory.dir('build/xasr-lab'))",
           "if(devXasr)buildStagingDirectoryfile('.cxx/xasr-lab')",
           "buildConfigField'boolean','DEV_XASR',devXasr.toString()",
           "buildConfigField'boolean','DEV_XASR','false'",
           "if(devXasr){applicationIdSuffix'.xasrlab'versionNameSuffix'-xasr-dev'}",
           "if(devXasr)res.srcDir('src/xasrLab/res')")
    require('WANGSHU_DEV_XASR' not in gradle, 'No implicit environment selection')
    settings = compact(source(JAVA + 'SettingsActivity.java'))
    expect(settings, '!BuildConfig.DEV_XASR&&Build.VERSION.SDK_INT>=31&&android.speech.'
           'SpeechRecognizer.isOnDeviceRecognitionAvailable(this)',
           'VoiceModels.install(this,getContentResolver().openInputStream(data.getData()));')
    for page in (settings, java):
        require(not any(token in page for token in ('OfflineVoice', 'OnlineRecognizer', 'AudioRecord')),
                'Import must not initialize a recognizer or microphone')
    instrumentation = compact(source('android/app/src/androidTest/java/org/wangshu/ime/ImeInstrumentation.java'))
    expect(instrumentation, 'if(BuildConfig.DEV_XASR||replayRequested){finishReplay();return;}',
           '!"xasr-dev".equals(replayProfile)', '!"org.wangshu.ime.xasrlab".equals(BuildConfig.APPLICATION_ID)',
           '!"org.wangshu.ime.xasrlab.test".equals(getContext().getPackageName())')
    select = 'BuildConfig.DEV_XASR?'

    def version(field):
        return select + json.dumps(lab[field]) + ':' + json.dumps(ordinary[field])

    def table(field, item_type, java_literal):
        def declaration(profile):
            entries = profile['selected_files']
            return 'new' + item_type + '[]{' + ','.join(java_literal(entries[n][field]) for n in FILES) + '}'
        return select + declaration(lab) + ':' + declaration(ordinary)

    expect(java, 'VERSION=' + version('version') + ';',
           'SIZES=' + table('bytes', 'long', lambda v: str(v) + 'L') + ';',
           'HASHES=' + table('sha256', 'String', json.dumps) + ';',
           '"org.wangshu.ime.xasrlab".equals(c.getPackageName())',
           'source.finish(buffer);', 'if(!noticeSeen)thrownewIOException(')
    for prefix, item in [('ZIP', lab['package']), ('NOTICE', lab['package']['notice'])]:
        expect(java, prefix + '_SIZE=' + str(item['bytes']) + 'L;',
               prefix + '_SHA=' + select + json.dumps(item['sha256']) + ':"";')
    return version('model_type')


def check_probe_runtimes(runtimes, windows):
    # Keep the architecture, pointer width and both DLL pins in the same
    # preprocessor branch. Seeing two valid hashes somewhere is insufficient.
    branches = []
    for arch, condition, width in [
            ('x64', '#ifdefined(__x86_64__)||defined(_M_X64)', 8),
            ('x86', '#elifdefined(__i386__)||defined(_M_IX86)', 4)]:
        spec = runtimes['windows_' + arch + '_probe']
        require((spec['sherpa_onnx'], spec['onnxruntime']) == ('1.13.4', '1.27.0'),
                'Unexpected development probe versions')
        files = spec['files']
        branches.extend((condition, 'static_assert(sizeof(void*)==' + str(width) + ');',
                         'constexprchararchitecture[]=' + json.dumps(arch) + ';'))
        for name, variable in [('sherpa-onnx-c-api.dll', 'sherpaHash'), ('onnxruntime.dll', 'ortHash')]:
            branches.append('constexprchar' + variable + '[]=' + json.dumps(files[name]['sha256']) + ';')
    expect(windows, ''.join(branches) + '#else#error',
           'verify(sherpa,sherpaHash);verify(ort,ortHash);module=LoadLibraryExW(',
           'std::string(version)!="1.13.4"',
           r'<<"LOAD3\t"<<profile.label', r"<<digest<<'\t'<<architecture<<'\n';")


def check_live_frontend(common, stream):
    """Check requested PCM, actual recorder output and recognizer features separately."""
    rate = str(common['sample_rate'])
    mono = 'AudioFormat.CHANNEL_IN_MONO'
    pcm = 'AudioFormat.ENCODING_PCM_16BIT'
    require(common['channels'] == 1, 'Live voice input must be mono')
    request = ','.join([rate, mono, pcm])
    expect(stream,
           'FeatureConfigfeatures=config.getFeatConfig();'
           'if(features.getSampleRate()!=' + rate
           + '||features.getFeatureDim()!=' + str(common['feature_dim'])
           + '||features.getDither()!=' + str(common['dither']) + ')thrownewAudioProfileMismatch();',
           'AudioRecord.getMinBufferSize(' + request + ');',
           'newAudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION,' + request + ',',
           'if(audio.getSampleRate()!=' + rate + '||audio.getChannelCount()!=' + str(common['channels'])
           + '||audio.getAudioFormat()!=' + pcm + ')thrownewAudioProfileMismatch();',
           'audio.validate();', 'short[]pcm=newshort[' + str(common['block_samples_16k']) + '];',
           'stream.acceptWaveform(samples,' + rate + ');')


def check_sources(manifest, source):
    mobile_type = check_android_isolation(manifest, source)
    android, windows = compact(source(REPLAY)), compact(source(PROBE))
    java = compact(source(JAVA + 'VoiceModels.java'))
    stream = compact(source(JAVA + 'OfflineVoice.java'))
    helper = compact(source('windows/voice_helper.cpp'))
    common = manifest['decoder']
    check_live_frontend(common, stream)
    names = ','.join(map(json.dumps, FILES))
    expect(android, 'FILES={' + names + '};')
    expect(java, 'NAMES={' + names + '};')
    expect(helper, 'names[]={' + names + '};')
    for key, letter, symbol in [('production', 'P', 'production'), ('xasr-dev', 'X', 'development')]:
        spec = manifest['profiles'][key]
        members = [spec['selected_files'][k] for k in FILES]
        sizes = [str(t['bytes']) for t in members]
        hashes = ','.join(json.dumps(t['sha256']) for t in members)
        head = ','.join(map(json.dumps, (key, spec['model_type'], spec['tail_samples_16k'])))
        expect(android, letter + '(' + head + ',newint[]{' + ','.join(sizes) + '},' + hashes + ')')
        expect(windows, 'constexprProfile' + symbol + '{' + head + ',{' + hashes + '}};')
        if key == 'production':
            expect(helper, 'hashes[]={' + hashes + '};', 'verify(path,hashes[i])',
                   'std::vector<float>silence(sampleRate/2);')
            expect(stream, 'VoiceModels.verifyForLoad(c);', 'newfloat[tailSamples(16000)],16000',
                   'newfloat[tailSamples(sampleRate)],sampleRate',
                   'if(!BuildConfig.DEV_XASR)returnrate/2;', 'return(int)((long)rate*1920/1000);')
    rate, dimension = str(common['sample_rate']), str(common['feature_dim'])
    expect(compact(source('core/voice_tone.h')), 'constexprintSampleRate=' + rate + ';')
    expect(android, 'RATE=' + rate + ',BLOCK=' + str(common['block_samples_16k']) + ';',
           'getSampleRate()!=RATE', 'getFeatureDim()!=' + dimension,
           'getDither()!=' + str(common['dither']), 'newfloat[tail],RATE', 'profile.verify(assets);')
    for index, name in enumerate(FILES):
        word = name.split('.')[0]
        field = 'transducer.' + word if index < 3 else word
        setter = ('.getTransducer()' if index < 3 else '') + '.set' + word.title()
        expect(android, 'selected' + setter + '(profile.path(' + str(index) + '));')
        expect(stream, 'model' + setter + '(newFile(folder,"' + name + '").getPath());')
        expect(windows, 'config.model_config.' + field + '=files[' + str(index) + '].c_str();')
        expect(helper, 'c.model_config.' + field + '=paths[' + str(index) + '].c_str();')
    check_probe_runtimes(manifest['runtimes'], windows)
    expect(windows, 'verify(path,profile.hashes[i]);', 'std::vector<float>tail(profile.tail);',
           'constexprintrate=wangshu::voice::SampleRate;', 'constexprintblock=rate/10;')
    kind = json.dumps(manifest['profiles']['production']['model_type'])
    cpu = json.dumps(common['provider'])
    threads = str(common['num_threads'])
    decoder = json.dumps(common['decoding_method'])
    paths = str(common['max_active_paths'])
    for code, variable, model in ((android, 'selected', 'profile.type'), (stream, 'model', mobile_type)):
        expect(code, variable + '.setModelType(' + model + ');',
               variable + '.setProvider(' + cpu + ');', variable + '.setNumThreads(' + threads + ');',
               'config.setEnableEndpoint(false);', 'config.setDecodingMethod(' + decoder + ');',
               'config.setMaxActivePaths(' + paths + ');')
    for code, prefix, model, sampling in ((windows, 'config', 'profile.type', 'rate'), (helper, 'c', kind, rate)):
        expect(code, 'SherpaOnnxOnlineRecognizerConfig' + prefix + '{};',
               prefix + '.feat_config.sample_rate=' + sampling + ';',
               prefix + '.feat_config.feature_dim=' + dimension + ';',
               prefix + '.model_config.provider=' + cpu + ';',
               prefix + '.model_config.num_threads=' + threads + ';',
               prefix + '.model_config.model_type=' + model + ';',
               prefix + '.decoding_method=' + decoder + ';', prefix + '.max_active_paths=' + paths + ';')
        require(prefix + '.enable_endpoint=' not in code, 'Unexpected endpoint override')


def digest(stream, size):
    seen = 0
    checksum = hashlib.sha256()
    while True:
        data = stream.read(min(size + 1 - seen, 128 * 1024))
        if not data:
            break
        seen += len(data)
        require(seen <= size, 'Input exceeds its approved size')
        checksum.update(data)
    require(seen == size, 'Input shorter than its approved size')
    return checksum.hexdigest()


def verify_bytes(stream, profile):
    pack = profile['package']
    stream.seek(0)
    require(digest(stream, pack['bytes']) == pack['sha256'], 'Package SHA-256 mismatch')
    stream.seek(0)
    entries = {**profile['selected_files'], 'NOTICE.txt': pack['notice']}
    with zipfile.ZipFile(stream) as bundle:
        files = bundle.infolist()
        require([x.orig_filename for x in files] == list(FILES) + ['NOTICE.txt'],
                'Expected four model files and exactly one NOTICE in the reviewed order')
        for info in files:
            expected = entries[info.orig_filename]
            require(not info.is_dir() and info.filename == info.orig_filename
                    and info.file_size == expected['bytes'] and not info.flag_bits & 1
                    and info.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED),
                    'ZIP member or size differs')
            with bundle.open(info) as item:
                require(digest(item, expected['bytes']) == expected['sha256'],
                        'ZIP member SHA-256 mismatch')
    return dict(status='PASS', members=len(files), bytes=pack['bytes'], sha256=pack['sha256'])


def verify_package(path, profile):
    path = local_file(path)
    before = path.stat()
    require(before.st_size == profile['package']['bytes'], 'Package length mismatch')
    with path.open('rb') as stream:
        require(os.path.samestat(before, os.fstat(stream.fileno())), 'Package changed before opening')
        report = verify_bytes(stream, profile)
        after = path.stat()
        require(os.path.samestat(before, after) and before.st_mtime_ns == after.st_mtime_ns
                and before.st_size == after.st_size, 'Package changed during verification')
    return report


def check_static():
    manifest = pinned_json(text_bytes('docs/voice-profiles.json'), MANIFEST_LF_SHA256)
    check_records(manifest)
    check_sources(manifest, lambda name: text_bytes(name).decode('utf-8'))
    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description='Check voice profile declarations or one explicit local package.')
    parser.add_argument('--profile', choices=NAMES)
    parser.add_argument('--package', type=Path)
    args = parser.parse_args(argv)
    if (args.profile is None) != (args.package is None):
        parser.error('Supply both --profile and --package, or neither')
    report = dict(source='NOT_RUN', package='NOT_RUN', runtime='NOT_RUN', distribution='NOT_AUTHORIZED')
    try:
        manifest = check_static()
        report.update(source='PASS', default=manifest['default'], profiles=list(manifest['profiles']),
                      manifest_lf_sha256=MANIFEST_LF_SHA256)
        if args.profile:
            report['profile'] = args.profile
            report['package'] = verify_package(args.package, manifest['profiles'][args.profile])
    except OSError:
        report['package' if report['source'] == 'PASS' else 'source'] = 'BLOCKED'
        report['error'] = 'Required local input is missing or inaccessible'
        print(json.dumps(report))
        return 2
    except (ValueError, KeyError, SyntaxError, zipfile.BadZipFile, NotImplementedError) as error:
        report['package' if report['source'] == 'PASS' else 'source'] = 'FAIL'
        report['error'] = str(error) if type(error) is ValueError else 'Invalid declaration or ZIP'
        print(json.dumps(report))
        return 1
    print(json.dumps(report))
    return 0


if __name__ == '__main__':
    sys.exit(main())
