"""Exercise production DataFiles with an APK-backed asset double and a host JNI library."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import zipfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[2] / "android/app/src/main/java/org/wangshu/ime"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("java", "jni-dir", "json-classes", "apk", "output"):
        parser.add_argument("--" + arg, required=True, type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    classes, store, temp = out / "classes", out / "synthetic", out / "temp"
    for directory in (classes, store, temp):
        directory.mkdir()
    env = dict(os.environ, TEMP=str(temp), TMP=str(temp), TMPDIR=str(temp))
    java = [str(args.java.resolve()), "-Dstdout.encoding=UTF-8", "-Dfile.encoding=UTF-8", "-Djava.io.tmpdir="+str(temp)]
    classpath = os.pathsep.join((str(classes), str(args.json_classes.resolve())))
    apk = args.apk.resolve()
    with zipfile.ZipFile(apk) as archive:
        assets = {name: archive.read("assets/"+name) for name in ("pinyin.tsv", "symbols.tsv", "version.json")}
    manifest = json.loads(assets["version.json"])
    for name in ("pinyin", "symbols"):
        assert hashlib.sha256(assets[name+".tsv"]).hexdigest() == manifest[name+"_sha256"]
    def run(label, command):
        with (out/(label+".log")).open("xb") as log:
            subprocess.run(java+command, cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
    run("compile", ["-m", "jdk.compiler/com.sun.tools.javac.Main", "-encoding", "UTF-8",
                    "-cp", str(args.json_classes.resolve()), "-d", str(classes),
                    *map(str, sorted((HERE/"stubs").glob("*.java"))), str(HERE/"RecoveryProbe.java"),
                    str(SOURCE/"DataFiles.java"), str(SOURCE/"NativeBridge.java")])
    def reopen(label, mode="ok"):
        run(label, ["-Xcheck:jni", "-Djava.library.path="+str(args.jni_dir.resolve()), "-cp", classpath,
                    "org.wangshu.ime.RecoveryProbe", str(apk), str(store), mode, str(manifest["entries"])])
        for name, raw in assets.items():
            assert (store/"ime-data"/name).read_bytes() == raw
    reopen("fresh")
    cache = store/"ime-data"
    sentinel = store/"sentinel"
    sentinel.write_bytes(b"synthetic control")
    stamps = {name: (cache/name).stat().st_mtime_ns for name in assets}
    reopen("intact-restart")
    assert all((cache/name).stat().st_mtime_ns == stamps[name] for name in assets)
    words = cache/"pinyin.tsv"
    truncated = b"\n".join([row for row in words.read_bytes().splitlines() if row and not row.startswith(b"#")][:12])+b"\n"
    words.write_bytes(truncated)
    reopen("truncated-restart")
    edited = assets["pinyin.tsv"].replace("你好".encode(), "您好".encode(), 1)
    assert edited != assets["pinyin.tsv"] and len(edited) == len(assets["pinyin.tsv"])
    words.write_bytes(edited)
    reopen("same-size")
    (cache/"symbols.tsv").write_bytes(b"alpha\tx\tgreek\talpha\n")
    reopen("damaged-symbols")
    (cache/"symbols.tsv").unlink()
    reopen("missing-symbols")
    words.write_bytes(truncated)
    reopen("failed-source-and-retry", "retry")
    assert sentinel.read_bytes() == b"synthetic control" and not list(cache.glob("*.part"))


if __name__ == "__main__":
    main()
