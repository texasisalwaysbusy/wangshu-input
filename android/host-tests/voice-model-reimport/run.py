"""Run the Android voice installer on tiny synthetic inputs in a fresh JVM workspace."""
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import zipfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


def archive(files):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as output:
        for name, data in files.items():
            output.writestr(zipfile.ZipInfo(name), data)
    return buffer.getvalue()


def main(repo, output):
    fixture = Path(__file__).resolve().parent
    if fixture != repo / "android/host-tests/voice-model-reimport":
        raise ValueError("Unexpected fixture root")
    output.mkdir()
    profiles = json.loads((repo / "docs/voice-profiles.json").read_bytes())["profiles"]
    source = repo / "android/app/src/main/java/org/wangshu/ime/VoiceModels.java"
    template = source.read_text(encoding="utf-8")
    declarations, implementation = template.split("    private static boolean allowed(", 1)

    # Substitute only the digest and size literals before the first method. No real
    # model files, model archives, Android storage or change to executable logic.
    def adapt(spec, data):
        nonlocal declarations
        for original, replacement in (
            (str(spec["bytes"]) + "L", str(len(data)) + "L"),
            (spec["sha256"], digest(data)),
        ):
            if declarations.count(original) != 1:
                raise ValueError("Profile declaration has drifted")
            declarations = declarations.replace(original, replacement)

    for tag, key in (("P", "production"), ("X", "xasr-dev")):
        spec = profiles[key]
        data = {}
        for name, member in spec["selected_files"].items():
            data[name] = (tag + "-" + name).encode("ascii")
            adapt(member, data[name])
        data["NOTICE.txt"] = (tag + "-notice").encode("ascii")
        valid = archive(data)
        if tag == "X":
            adapt(spec["package"]["notice"], data["NOTICE.txt"])
            adapt(spec["package"], valid)
        (output / (tag + ".zip")).write_bytes(valid)
        # Correct member CRC, wrong same-length content. A ZIP-only check cannot
        # protect the production profile where identity is defined per model file.
        wrong = {**data, "tokens.txt": b"!" + data["tokens.txt"][1:]}
        (output / (tag + "-bad.zip")).write_bytes(archive(wrong))

    generated = output / source.name
    generated.write_text(declarations + "    private static boolean allowed(" + implementation,
                         encoding="utf-8")
    context = output / "Context.java"
    context.write_text(
        "package android.content;\n"
        "public abstract class Context {\n"
        "    public abstract java.io.File getFilesDir();\n"
        "    public abstract String getPackageName();\n"
        "}\n", encoding="utf-8")
    classes = output / "classes"
    classes.mkdir()
    subprocess.run(["javac", "-J-XX:-UsePerfData", "-J-Djava.io.tmpdir=" + str(output),
                    "-encoding", "UTF-8", "-proc:none", "-classpath", classes, "-d", classes,
                    context, generated, fixture / "ReimportChecks.java"], check=True, timeout=60)
    codes = []
    for tag in ("P", "X", "Preview"):
        attempt = subprocess.run(["java", "-XX:-UsePerfData", "-Djava.io.tmpdir=" + str(output),
                                  "-Dprofile=" + tag, "-cp", classes, "org.wangshu.ime.ReimportChecks",
                                  output], timeout=45)
        codes.append(attempt.returncode)
    print("JVM P X Preview", *codes)
    return int(any(codes))


if __name__ == "__main__":
    raise SystemExit(main(*(Path(s).resolve() for s in sys.argv[1:])))
