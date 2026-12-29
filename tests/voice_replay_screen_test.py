"""JVM screen tests for the Full test-only replay. Does not open an asset or a model.

Use a reviewed JDK, a new scratch directory, the approved local Kotlin 2.2.21
runtime, and the existing pinned ASR-only AAR in android/app/libs.
python -I -B tests/voice_replay_screen_test.py JAVA OUTPUT KOTLIN_STDLIB_JAR
"""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import zipfile


APP = Path(__file__).resolve().parents[1] / 'android/app'
MAIN = APP / 'src/main/java/org/wangshu/ime'
REPLAY = APP / 'src/androidTestFull/java/org/wangshu/ime/VoiceProfileReplay.java'
AAR = APP / 'libs/sherpa-onnx-asr-only-1.13.6.aar'
AAR_SHA = 'e8a00003c6115928640e582b05b33d8c4c1850576fe928a1de05625f2472d619'
API_SHA = 'b6df872b28c2bdda146361be664ea42ad4ad70987f0d37ce6ec8115519f410ec'
KOTLIN_SHA = '6558a3d233da56a20934b32159f9db5f86ed5816ef098f78a2c223dc6abb79dd'

BUNDLE = '''package android.os;
public final class Bundle {
    private final java.util.Map<String,Object> data=new java.util.HashMap<>();
    public void putString(String k,String s){ data.put(k,s); }
    public void putInt(String k,int i){ data.put(k,i); }
    public void putLong(String k,long i){ data.put(k,i); }
    public void putBoolean(String k,boolean b){ data.put(k,b); }
    public int getInt(String k){ return (Integer)data.get(k); }
    public String getString(String k){ return (String)data.get(k); }
}
'''
ASSETS = '''package android.content.res;
public final class AssetManager {
    public static final int ACCESS_STREAMING=2;
    public java.io.InputStream open(String p,int mode) throws java.io.IOException {
        throw new AssertionError("No asset access in screen tests");
    }
}
'''
CLOCK = '''package android.os;
public final class SystemClock {
    public static long elapsedRealtime(){ throw new AssertionError("Decoder reached"); }
}
'''
CASES = r'''package org.wangshu.ime;
import android.os.Bundle;
import android.content.res.AssetManager;
import java.util.List;

final class ReplayScreenChecks {
    static int checks;

    static Bundle assess(String fixture, String raw, int position, String first, String last) {
        Bundle row=new Bundle();
        row.putString("fixture",fixture);
        row.putString("raw",raw);
        row.putString("firstPreview",first);
        row.putString("lastPreview",last);
        row.putInt("firstPreviewFrame",position);
        VoiceProfileReplay.assessReplay(row);
        if (!raw.equals(row.getString("raw")) || !first.equals(row.getString("firstPreview"))
                || !last.equals(row.getString("lastPreview")) || position!=row.getInt("firstPreviewFrame")
                || !"NOT_RUN".equals(row.getString("accuracy"))) throw new AssertionError("Modified inputs");
        return row;
    }

    static void check(String fixture, String kind, String state, String raw, boolean preview) {
        Bundle row=assess(fixture,raw,preview?1600:-1,preview?"A":"","");
        if (!state.equals(row.getString("status")) || !kind.equals(row.getString("screen")))
            throw new AssertionError(fixture+" "+state);
        ++checks;
    }

    public static void main(String[] args) {
        for (String fixture:List.of("silence-1s","synthetic-pulse","synthetic-tone")) {
            check(fixture,"negative-empty","PASS","",false);
            check(fixture,"negative-empty","FAIL","A",false);
            check(fixture,"negative-empty","FAIL"," ",false);
            check(fixture,"negative-empty","FAIL","",true); // preview retracted before finish
        }
        for (String fixture:List.of("public-zh","public-en","public-mixed")) {
            check(fixture,"speech-present","PASS","x",false);
            check(fixture,"speech-present","PASS","文",true);
            for (String empty:List.of(""," ","\u3000","\u00a0","\u0085"))
                check(fixture,"speech-present","FAIL",empty,true);
        }
        Bundle unknown=VoiceProfileReplay.run(new AssetManager(),"production","stream","unknown");
        if (!"BLOCKED".equals(unknown.getString("status"))) throw new AssertionError("Unknown fixture");
        System.out.println("PASS replay screens "+checks+" and blocked unknown fixture");
    }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('java', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('kotlin', type=Path)
    args = parser.parse_args()
    java = args.java.resolve(strict=True)
    kotlin = args.kotlin.resolve(strict=True)
    for path, expected in ((AAR, AAR_SHA), (kotlin, KOTLIN_SHA)):
        with path.open('rb') as source:
            if hashlib.file_digest(source, 'sha256').hexdigest() != expected:
                raise SystemExit('Unexpected pinned JVM dependency')
    with zipfile.ZipFile(AAR) as archive:
        api = archive.read('classes.jar')
    if hashlib.sha256(api).hexdigest() != API_SHA:
        raise SystemExit('Unexpected ASR API')
    work = args.output.absolute()
    if work.resolve() != work or work.exists() or not work.parent.is_dir():
        raise SystemExit('Require a fresh directory under an existing scratch path')
    work.mkdir()
    jar = work / 'classes.jar'
    with jar.open('xb') as target:
        target.write(api)
    sources = []
    for name, text in [('AssetManager', ASSETS), ('SystemClock', CLOCK),
                       ('Bundle', BUNDLE), ('ReplayScreenChecks', CASES)]:
        path = work / (name + '.java')
        with path.open('x', encoding='utf-8') as output:
            output.write(text)
        sources.append(path)
    jvm = [java, '-XX:-UsePerfData', '-Xmx96m', '-Dfile.encoding=UTF-8']
    cp = os.pathsep.join(map(str, (jar, kotlin)))
    subprocess.run([*jvm, 'com.sun.tools.javac.Main', '-proc:none', '-encoding', 'UTF-8',
                    '-cp', cp, '-d', work, *sources, REPLAY, MAIN / 'NativeBridge.java',
                    MAIN / 'VoiceNumberFormat.java'], cwd=work, check=True)
    result = subprocess.run([*jvm, '-cp', str(work) + os.pathsep + cp,
                             'org.wangshu.ime.ReplayScreenChecks'], cwd=work,
                            check=True, stdout=subprocess.PIPE)
    if result.stdout.decode('utf-8').strip() != 'PASS replay screens 33 and blocked unknown fixture':
        raise SystemExit('Unexpected screen checks')
    print(result.stdout.decode('utf-8').strip())


if __name__ == '__main__':
    main()
