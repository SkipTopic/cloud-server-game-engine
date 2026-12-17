#!/usr/bin/env python3
"""Package, debug-sign, and statically validate the CSE arm64-v8a APK.

This script performs host-side packaging and static validation only. It does
not install or launch the APK on a phone or emulator, and it does not claim
that the demo ran on a physical Redmi K90 Ultra (K90).

Pipeline (all temporary work happens under --work-dir):
  1. aapt2 compile/link Android resources + bundle resources/ as assets/.
  2. javac NativeLoader.java (+ generated R.java), then d8 -> classes.dex.
  3. Add classes.dex and ONLY lib/arm64-v8a/libmain.so to the APK.
  4. zipalign (4-byte, -p 4), apksigner debug signature (v2 + v3, no v1).
  5. Verify the resulting file itself: badging, permissions, ABI, assets,
     DEX/ELF headers, exported symbols, NEEDED libraries, signature schemes,
     signer certificate vs. keystore, zipalign and zip CRC integrity.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SIGNING_BLOCK_MAGIC = b"APK Sig Block 42"
APK_SIG_BLOCK_V2_ID = 0x7109871A
APK_SIG_BLOCK_V3_ID = 0xF05368C0
APK_SIG_BLOCK_V31_ID = 0x1B93AD61

REQUIRED_NATIVE_SYMBOLS = ("ANativeActivity_onCreate", "android_main", "__wrap_fopen")
REQUIRED_NATIVE_NEEDED = ("libEGL.so", "libGLESv2.so", "libOpenSLES.so")

# Critical bundled content: if any of these disappears the demo is incomplete.
REQUIRED_ENTRIES = [
    "AndroidManifest.xml",
    "classes.dex",
    "resources.arsc",
    "assets/resources/data/demo_scene.json",
    "assets/resources/data/demo_dialogue.json",
    "assets/resources/fonts/NotoSansSC-VF.ttf",
    "assets/resources/fonts/ZCOOLKuaiLe-Regular.ttf",
    "assets/resources/fonts/NotoSansSC-OFL.txt",
    "assets/resources/fonts/ZCOOLKuaiLe-OFL.txt",
    "assets/resources/audio/theme_loop.wav",
    "assets/resources/audio/attack.wav",
    "assets/resources/audio/ui_click.wav",
    "assets/resources/audio/save.wav",
    "assets/resources/audio/selftest.wav",
]


def run(cmd, cwd: Path | None = None, env: dict | None = None, timeout: int = 600) -> tuple[int, str, str]:
    """Run a child process and capture decoded stdout/stderr."""
    try:
        proc = subprocess.run(
            [str(c) for c in cmd],
            cwd=str(cwd) if cwd else None,
            env=env,
            capture_output=True,
            timeout=timeout,
        )
    except FileNotFoundError as exc:
        return 127, "", f"executable not found: {exc}"
    except subprocess.TimeoutExpired:
        return 124, "", f"timed out after {timeout}s: {cmd[0]}"
    out = proc.stdout.decode("utf-8", errors="replace")
    err = proc.stderr.decode("utf-8", errors="replace")
    return proc.returncode, out, err


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def iso_utc(timestamp: float) -> str:
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(timestamp))


def check(checks: list[dict], ident: str, condition: bool, detail: str) -> bool:
    passed = bool(condition)
    checks.append({"id": ident, "pass": passed, "detail": detail})
    print(f"[{'PASS' if passed else 'FAIL'}] {ident}: {detail}")
    return passed


def parse_schemes(verify_text: str) -> dict[str, bool]:
    """Map scheme name -> verified? from `apksigner verify --verbose` output."""
    schemes: dict[str, bool] = {}
    for m in re.finditer(
        r"Verified using (v[0-9.]+) scheme \(APK Signature Scheme v[0-9.]+\): (true|false)",
        verify_text,
    ):
        schemes[m.group(1)] = m.group(2) == "true"
    return schemes


def parse_verify_output(verify_text: str) -> dict:
    """Extract signer certificate details from `apksigner verify --print-certs`."""
    dn = re.search(r"Signer #1 certificate DN: (.+)", verify_text)
    sha256 = re.search(r"Signer #1 certificate SHA-256 digest: ([0-9a-fA-F]+)", verify_text)
    sha1 = re.search(r"Signer #1 certificate SHA-1 digest: ([0-9a-fA-F]+)", verify_text)
    return {
        "verified": re.search(r"^Verifies\s*$", verify_text, re.M) is not None,
        "certificate_dn": dn.group(1).strip() if dn else "",
        "certificate_sha256": sha256.group(1).lower() if sha256 else "",
        "certificate_sha1": sha1.group(1).lower() if sha1 else "",
    }


def read_signing_block_ids(apk: Path) -> list[int]:
    """Return the IDs stored in the APK Signing Block right before the central directory."""
    data = apk.read_bytes()
    eocd = data.rfind(b"PK\x05\x06")
    if eocd < 0 or eocd + 22 > len(data):
        return []
    cd_offset = struct.unpack_from("<I", data, eocd + 16)[0]
    if cd_offset < 24 or cd_offset > len(data) or data[cd_offset - 16:cd_offset] != SIGNING_BLOCK_MAGIC:
        return []
    size_footer = struct.unpack_from("<Q", data, cd_offset - 24)[0]
    if size_footer < 24 or size_footer > cd_offset - 8:
        return []
    start = cd_offset - size_footer - 8
    if start < 0 or struct.unpack_from("<Q", data, start)[0] != size_footer:
        return []
    ids: list[int] = []
    pos = start + 8
    end = cd_offset - 24
    while pos + 12 <= end:
        pair_len = struct.unpack_from("<Q", data, pos)[0]
        if pair_len < 4 or pos + 8 + pair_len > end:
            break
        ids.append(struct.unpack_from("<I", data, pos + 8)[0])
        pos += 8 + pair_len
    return ids


def newest_native_build_input(source: Path) -> Path | None:
    """Newest file that feeds libmain.so (engine + raylib sources + CMake glue)."""
    files: list[Path] = []
    for rel in ("engine/src", "src", "cmake"):
        base = source / rel
        if base.is_dir():
            files.extend(p for p in base.rglob("*") if p.is_file())
    for rel in ("engine/CMakeLists.txt", "CMakeLists.txt", "CMakeOptions.txt"):
        p = source / rel
        if p.is_file():
            files.append(p)
    if not files:
        return None
    return max(files, key=lambda p: p.stat().st_mtime)


def keystore_cert_sha256(jdk: Path, keystore: Path) -> tuple[int, str, str]:
    """Read alias androiddebugkey's certificate SHA-256 straight from the keystore."""
    keytool = jdk / "bin" / ("keytool.exe" if os.name == "nt" else "keytool")
    env = dict(os.environ)
    env["JAVA_TOOL_OPTIONS"] = "-Duser.language=en -Duser.country=US"
    rc, out, err = run(
        [keytool, "-list", "-v", "-keystore", keystore, "-storepass", "android", "-alias", "androiddebugkey"],
        env=env,
    )
    m = re.search(r"SHA256:\s*((?:[0-9A-Fa-f]{2}:){31}[0-9A-Fa-f]{2})", out)
    sha = m.group(1).replace(":", "").lower() if m else ""
    detail = (err.strip() or out.strip())[-240:]
    return rc, sha, detail


def main() -> int:
    ap = argparse.ArgumentParser(description="Package, debug-sign and statically validate the CSE arm64-v8a APK.")
    ap.add_argument("--source", required=True, help="ASCII staging copy of the repository")
    ap.add_argument("--library", required=True, help="Path to freshly compiled libmain.so")
    ap.add_argument("--work-dir", required=True, help="ASCII packaging work directory (recreated on every run)")
    ap.add_argument("--sdk", default=r"C:\Android\android-sdk")
    ap.add_argument("--jdk", default=r"C:\Android\jdk-17")
    ap.add_argument("--build-tools", default="35.0.0")
    ap.add_argument("--platform", default="android-35")
    ap.add_argument("--ndk", required=True)
    ap.add_argument("--keystore", required=True)
    ap.add_argument("--out", required=True, help="Output APK path")
    ap.add_argument("--report", required=True, help="Validation JSON report path")
    args = ap.parse_args()

    source = Path(args.source).resolve()
    library = Path(args.library).resolve()
    work = Path(args.work_dir).resolve()
    sdk = Path(args.sdk).resolve()
    jdk = Path(args.jdk).resolve()
    bt = sdk / "build-tools" / args.build_tools
    android_jar = sdk / "platforms" / args.platform / "android.jar"
    aapt2 = bt / "aapt2.exe"
    aapt = bt / "aapt.exe"
    zipalign = bt / "zipalign.exe"
    apksigner_jar = bt / "lib" / "apksigner.jar"
    d8_jar = bt / "lib" / "d8.jar"
    java = jdk / "bin" / "java.exe"
    javac = jdk / "bin" / "javac.exe"
    ndk_bin = Path(args.ndk).resolve() / "toolchains" / "llvm" / "prebuilt" / "windows-x86_64" / "bin"
    nm = ndk_bin / "llvm-nm.exe"
    readelf = ndk_bin / "llvm-readelf.exe"
    keystore = Path(args.keystore).resolve()
    apk_out = Path(args.out).resolve()
    report_path = Path(args.report).resolve()
    checks: list[dict] = []

    report: dict = {
        "schema": "cse.android_apk_validation.v1",
        "timestamp_utc": iso_utc(time.time()),
        "apk": apk_out.name,
        "apk_size_bytes": 0,
        "apk_sha256": "",
        "package": "",
        "version_name": "",
        "version_code": "",
        "min_sdk": None,
        "target_sdk": None,
        "application_label": "",
        "launchable_activity": "",
        "abis": [],
        "permissions": [],
        "signature_schemes": {},
        "signature_verification": {},
        "signer_certificate_sha256": "",
        "signer_certificate_sha1": "",
        "signer_certificate_dn": "",
        "keystore_certificate_sha256": "",
        "keystore_sha256": "",
        "keystore_alias": "androiddebugkey",
        "signing": (
            "debug key (alias androiddebugkey, PKCS12, locally generated; NOT for Play/release distribution). "
            "Signed with APK Signature Scheme v2 + v3 blocks, v1 (JAR) signing disabled."
        ),
        "native_library": {},
        "checks": [],
        "passed_checks": 0,
        "total_checks": 0,
        "pass": False,
        "device_runtime_tested": False,
        "emulator_runtime_tested": False,
        "k90_physical_device_tested": False,
        "runtime_validation_status": "HOST_ONLY_NOT_RUN_ON_DEVICE",
        "physical_device_note": (
            "HOST-SIDE ONLY. No Android phone or emulator was connected or launched. "
            "The APK was built, signed and statically validated on this Windows host; it was NOT installed, "
            "NOT started, and touch input, in-app self-test/screenshots and frame rate on the Redmi K90 Ultra "
            "(K90) physical device remain UNTESTED and must be verified manually."
        ),
        "physical_device_note_zh": (
            "仅主机侧构建/打包/静态校验。未连接或启动任何 Android 真机或模拟器；"
            "Redmi K90 Ultra（K90）真机上的安装、启动、触控、应用内自检/截图与性能均未测试，需人工验证。"
        ),
    }

    def finalize(abort_reason: str | None = None) -> int:
        if abort_reason:
            checks.append({"id": "pipeline_aborted", "pass": False, "detail": abort_reason})
        report["checks"] = checks
        report["passed_checks"] = sum(1 for c in checks if c["pass"])
        report["total_checks"] = len(checks)
        report["pass"] = bool(checks) and all(c["pass"] for c in checks) and abort_reason is None
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(
            f"APK validation: {'PASS' if report['pass'] else 'FAIL'} "
            f"({report['passed_checks']}/{report['total_checks']}), size={report['apk_size_bytes']} bytes, "
            f"sha256={report['apk_sha256']}"
        )
        print(f"APK: {apk_out}")
        print(f"Report: {report_path}")
        return 0 if report["pass"] else 1

    # ------------------------------------------------------------------ preflight
    if work == source or work == ROOT or work == Path(work.anchor) or not str(work):
        print(f"Refusing unsafe --work-dir: {work}", file=sys.stderr)
        return 2
    required_inputs = {
        "AndroidManifest.xml": source / "android" / "AndroidManifest.xml",
        "android/res": source / "android" / "res",
        "android/src/com/cloudocean/cse/NativeLoader.java": source / "android" / "src" / "com" / "cloudocean" / "cse" / "NativeLoader.java",
        "resources/": source / "resources",
        "engine/src/cse_app_android.c": source / "engine" / "src" / "cse_app_android.c",
        "libmain.so": library,
        "keystore": keystore,
    }
    missing_inputs = [label for label, path in required_inputs.items() if not path.exists()]
    tool_paths = {
        "aapt2": aapt2,
        "aapt": aapt,
        "zipalign": zipalign,
        "apksigner.jar": apksigner_jar,
        "d8.jar": d8_jar,
        "java": java,
        "javac": javac,
        "android.jar": android_jar,
        "llvm-nm": nm,
        "llvm-readelf": readelf,
    }
    missing_tools = [label for label, path in tool_paths.items() if not path.exists()]
    if missing_inputs or missing_tools:
        details = []
        if missing_inputs:
            details.append("missing inputs: " + ", ".join(missing_inputs))
        if missing_tools:
            details.append("missing tools: " + ", ".join(f"{k}={v}" for k, v in tool_paths.items() if k in missing_tools))
        return finalize("preflight failed: " + "; ".join(details))

    # ------------------------------------------------------- stage inputs in work
    if work.exists():
        shutil.rmtree(work)
    for sub in ("res", "gen", "obj", "bin", "assets", "lib/arm64-v8a", "src/com/cloudocean/cse"):
        (work / sub).mkdir(parents=True, exist_ok=True)
    shutil.copytree(source / "android" / "res", work / "res", dirs_exist_ok=True)
    shutil.copy2(source / "android" / "AndroidManifest.xml", work / "AndroidManifest.xml")
    shutil.copytree(source / "resources", work / "assets" / "resources", dirs_exist_ok=True)
    shutil.copy2(
        source / "android" / "src" / "com" / "cloudocean" / "cse" / "NativeLoader.java",
        work / "src" / "com" / "cloudocean" / "cse" / "NativeLoader.java",
    )
    shutil.copy2(library, work / "lib" / "arm64-v8a" / "libmain.so")

    # ----------------------------------------- build provenance / staleness gate
    input_lib_sha = sha256_file(library)
    app_src = source / "engine" / "src" / "cse_app_android.c"
    newest_input = newest_native_build_input(source)
    lib_mtime = library.stat().st_mtime
    app_src_sha = sha256_file(app_src)
    newest_rel = newest_input.relative_to(source).as_posix() if newest_input else ""
    newest_mtime = newest_input.stat().st_mtime if newest_input else 0.0
    fresh = newest_input is not None and lib_mtime >= newest_mtime and lib_mtime >= app_src.stat().st_mtime
    check(
        checks,
        "native_library_newer_than_sources",
        fresh,
        (
            f"libmain.so mtime {iso_utc(lib_mtime)} is not older than newest native build input "
            f"'{newest_rel}' ({iso_utc(newest_mtime)}); cse_app_android.c sha256={app_src_sha}; "
            f"libmain.so sha256={input_lib_sha}"
        ),
    )

    # ----------------------------------------------------- 1) resources + assets
    rc, out, err = run([aapt2, "compile", "--dir", "res", "-o", "compiled_res.zip"], cwd=work)
    ok = rc == 0 and (work / "compiled_res.zip").exists()
    check(checks, "aapt2_compile", ok, (err or out).strip()[-240:] or "resources compiled")
    if not ok:
        return finalize("aapt2 compile failed")

    rc, out, err = run(
        [
            aapt2, "link", "-o", "app-unsigned-raw.apk", "-I", android_jar,
            "--manifest", "AndroidManifest.xml", "-R", "compiled_res.zip",
            "--java", "gen", "--auto-add-overlay", "-A", "assets",
        ],
        cwd=work,
    )
    ok = rc == 0 and (work / "app-unsigned-raw.apk").exists()
    check(checks, "aapt2_link", ok, (err or out).strip()[-240:] or "resources + assets linked")
    if not ok:
        return finalize("aapt2 link failed")

    # ----------------------------------------------------- 2) Java wrapper -> DEX
    java_sources = [str(work / "src" / "com" / "cloudocean" / "cse" / "NativeLoader.java")]
    java_sources.extend(str(p) for p in sorted((work / "gen").rglob("*.java")))
    rc, out, err = run(
        [
            javac, "-encoding", "UTF-8", "-source", "8", "-target", "8", "-Xlint:-options",
            "-classpath", android_jar, "-d", str(work / "obj"),
        ] + java_sources,
        cwd=work,
    )
    ok = rc == 0 and any((work / "obj").rglob("*.class"))
    check(checks, "javac", ok, (err or out).strip()[-240:] or "NativeLoader + generated R compiled")
    if not ok:
        return finalize("javac failed")
    class_files = sorted(str(p) for p in (work / "obj").rglob("*.class"))
    rc, out, err = run(
        [java, "-cp", str(d8_jar), "com.android.tools.r8.D8", "--release", "--lib", str(android_jar),
         "--min-api", "29", "--output", str(work / "bin")] + class_files,
        cwd=work,
    )
    ok = rc == 0 and (work / "bin" / "classes.dex").exists() and (work / "bin" / "classes.dex").stat().st_size > 0
    check(checks, "d8_dex", ok, (err or out).strip()[-240:] or f"classes.dex generated ({len(class_files)} class files)")
    if not ok:
        return finalize("d8 failed")

    # ------------------------------- 3) add DEX + only arm64-v8a lib, then align
    unsigned_apk = work / "app-unsigned.apk"
    try:
        with zipfile.ZipFile(work / "app-unsigned-raw.apk", "r") as zin, zipfile.ZipFile(
            unsigned_apk, "w", zipfile.ZIP_DEFLATED, compresslevel=6
        ) as zout:
            for item in zin.infolist():
                zout.writestr(item, zin.read(item.filename))
            zout.write(work / "bin" / "classes.dex", "classes.dex")
            zout.write(work / "lib" / "arm64-v8a" / "libmain.so", "lib/arm64-v8a/libmain.so")
    except Exception as exc:  # pragma: no cover - only hit on a broken aapt2 output
        return finalize(f"failed to assemble unsigned APK: {exc}")

    rc, out, err = run([zipalign, "-f", "-p", "4", unsigned_apk, work / "app-aligned.apk"], cwd=work)
    ok = rc == 0 and (work / "app-aligned.apk").exists()
    check(checks, "zipalign_pre_sign", ok, (err or out).strip()[-200:] or "4-byte aligned before signing")
    if not ok:
        return finalize("zipalign pre-sign failed")

    # --------------------------------------- 4) debug sign (v2 + v3, no v1/JAR)
    apk_out.parent.mkdir(parents=True, exist_ok=True)
    rc, out, err = run(
        [
            java, "-jar", apksigner_jar, "sign", "--ks", keystore,
            "--ks-pass", "pass:android", "--key-pass", "pass:android", "--ks-key-alias", "androiddebugkey",
            "--v1-signing-enabled", "false", "--v2-signing-enabled", "true", "--v3-signing-enabled", "true",
            "--out", apk_out, work / "app-aligned.apk",
        ],
        cwd=work,
    )
    ok = rc == 0 and apk_out.exists() and apk_out.stat().st_size > 0
    check(checks, "apksigner_sign", ok, (err or out).strip()[-240:] or "signed with debug key (v2 + v3, v1 disabled)")
    if not ok:
        return finalize("apksigner sign failed")

    # Verify an ASCII-path copy: older aapt.exe cannot open non-ASCII paths (GBK argv).
    verify_apk = work / "verify-copy.apk"
    shutil.copy2(apk_out, verify_apk)
    apk_sha = sha256_file(verify_apk)
    apk_size = verify_apk.stat().st_size
    report["apk_sha256"] = apk_sha
    report["apk_size_bytes"] = apk_size

    # ------------------------------------------------ 5) host-side verification
    rc, verify_out, verify_err = run([java, "-jar", apksigner_jar, "verify", "--verbose", "--print-certs", verify_apk], cwd=work)
    default_info = parse_verify_output(verify_out)
    default_schemes = parse_schemes(verify_out)

    # minSdk 29 makes apksigner verify v3 on the manifest SDK range; v2 is exercised separately.
    rc_ext, verify_ext_out, verify_ext_err = run(
        [java, "-jar", apksigner_jar, "verify", "--verbose", "--min-sdk-version", "24", "--max-sdk-version", "35", verify_apk],
        cwd=work,
    )
    ext_info = parse_verify_output(verify_ext_out)
    ext_schemes = parse_schemes(verify_ext_out)

    check(
        checks,
        "apksigner_verify",
        rc == 0 and default_info["verified"] and default_schemes.get("v3", False),
        (
            "manifest sdk range 29-35: Verifies; "
            + ", ".join(f"{k}={v}" for k, v in default_schemes.items())
        ),
    )
    check(
        checks,
        "apksigner_verify_extended_range",
        rc_ext == 0 and ext_info["verified"] and ext_schemes.get("v2", False) and ext_schemes.get("v3", False),
        (
            "apksigner verify --min-sdk-version 24 --max-sdk-version 35: Verifies; "
            + ", ".join(f"{k}={v}" for k, v in ext_schemes.items())
        )
        if rc_ext == 0
        else (verify_ext_err or verify_ext_out).strip()[-240:],
    )

    block_ids = read_signing_block_ids(verify_apk)
    hex_block_ids = [f"0x{i:08x}" for i in block_ids]
    has_v2_block = APK_SIG_BLOCK_V2_ID in block_ids
    has_v3_block = APK_SIG_BLOCK_V3_ID in block_ids
    check(
        checks,
        "signature_schemes_v2_v3",
        bool(has_v2_block and has_v3_block and default_schemes.get("v3") and ext_schemes.get("v2") and ext_schemes.get("v3")),
        (
            f"APK Signing Block IDs={hex_block_ids}; v3 verified over manifest range 29-35, "
            f"v2 verified over legacy range 24-35 (v2 block is retained even though minSdk 29 selects v3 on devices)"
        ),
    )

    signer_sha = default_info["certificate_sha256"]
    signer_sha1 = default_info["certificate_sha1"]
    signer_dn = default_info["certificate_dn"]
    report["signer_certificate_sha256"] = signer_sha
    report["signer_certificate_sha1"] = signer_sha1
    report["signer_certificate_dn"] = signer_dn
    # `signature_schemes` records schemes that are actually present and verified;
    # the manifest-range `apksigner verify` output only reports v3 because minSdk is 29.
    report["signature_schemes"] = {
        "v1": ext_schemes.get("v1", False),
        "v2": ext_schemes.get("v2", False),
        "v3": default_schemes.get("v3", False),
        "v3.1": ext_schemes.get("v3.1", False),
        "v4": ext_schemes.get("v4", False),
    }
    report["signature_verification"] = {
        "manifest_sdk_range": {
            "min_sdk": 29,
            "max_sdk": 35,
            "verified": rc == 0 and default_info["verified"],
            "schemes": default_schemes,
            "note": "Default apksigner range from the manifest; minSdk 29 selects v3 on devices, so apksigner reports v2=false for this range even though a valid v2 block is present.",
        },
        "extended_sdk_range": {
            "min_sdk": 24,
            "max_sdk": 35,
            "verified": rc_ext == 0 and ext_info["verified"],
            "schemes": ext_schemes,
            "note": "Extended range forces apksigner to validate the v2 block that is also embedded in the APK Signing Block.",
        },
        "signing_block_ids": hex_block_ids,
        "v2_block_present": has_v2_block,
        "v3_block_present": has_v3_block,
    }

    ks_rc, ks_sha, ks_detail = keystore_cert_sha256(jdk, keystore)
    report["keystore_certificate_sha256"] = ks_sha
    report["keystore_sha256"] = sha256_file(keystore) if keystore.is_file() else ""
    check(
        checks,
        "signer_matches_keystore",
        bool(ks_rc == 0 and signer_sha and ks_sha and signer_sha == ks_sha),
        (
            f"APK signer cert SHA-256 {signer_sha or '?'} matches keystore alias androiddebugkey cert SHA-256 {ks_sha or '?'}; DN={signer_dn}"
            if ks_rc == 0
            else f"keytool failed: {ks_detail}"
        ),
    )

    rc, out, err = run([zipalign, "-c", "-p", "4", verify_apk], cwd=work)
    check(checks, "zipalign_verify", rc == 0, (err or out).strip()[-160:] or "zip alignment and 4 KiB native-lib alignment verified")

    # ---- badging + manifest XML checks
    rc, badging, badging_err = run([aapt, "dump", "badging", verify_apk], cwd=work)
    package = re.search(r"package: name='([^']+)' versionCode='([^']+)' versionName='([^']+)'", badging)
    sdk_min = re.search(r"sdkVersion:'([^']+)'", badging)
    sdk_target = re.search(r"targetSdkVersion:'([^']+)'", badging)
    label = re.search(r"application-label:'([^']*)'", badging)
    launch = re.search(r"launchable-activity: name='([^']+)'", badging)
    abis = re.findall(r"native-code: (.*)", badging)
    abi_tokens = re.findall(r"'([^']+)'", abis[0]) if abis else []
    permissions = [line.strip() for line in badging.splitlines() if line.strip().startswith("uses-permission")]

    report["package"] = package.group(1) if package else ""
    report["version_name"] = package.group(3) if package else ""
    report["version_code"] = package.group(2) if package else ""
    report["min_sdk"] = int(sdk_min.group(1)) if sdk_min else None
    report["target_sdk"] = int(sdk_target.group(1)) if sdk_target else None
    report["application_label"] = label.group(1) if label else ""
    report["launchable_activity"] = launch.group(1) if launch else ""
    report["abis"] = abi_tokens
    report["permissions"] = permissions

    check(
        checks,
        "manifest_package",
        bool(package) and package.group(1) == "com.cloudocean.cse" and package.group(2) == "1" and package.group(3) == "0.1.0",
        package.group(0) if package else f"badging parse failed: {(badging_err or badging).strip()[-200:]}",
    )
    check(
        checks,
        "manifest_sdk",
        bool(sdk_min and sdk_target) and sdk_min.group(1) == "29" and sdk_target.group(1) == "35",
        f"minSdk={sdk_min.group(1) if sdk_min else '?'}, targetSdk={sdk_target.group(1) if sdk_target else '?'}",
    )
    check(
        checks,
        "manifest_label",
        bool(label) and "破裂的世界" in label.group(1) and "CSE" in label.group(1),
        label.group(1) if label else "missing application-label",
    )
    check(
        checks,
        "launchable_native_activity",
        bool(launch) and launch.group(1) == "com.cloudocean.cse.NativeLoader",
        launch.group(1) if launch else "missing launchable activity",
    )
    check(checks, "arm64_only_badging", abi_tokens == ["arm64-v8a"], f"native-code={abi_tokens}")
    check(checks, "gles2_feature", "uses-gl-es: '0x20000'" in badging, "GLES 2.0 uses-feature declared required")
    check(
        checks,
        "no_permissions",
        len(permissions) == 0 and rc == 0,
        f"permissions requested: {permissions}" if permissions else "no Android permissions requested (offline, no network/storage access)",
    )

    rc_tree, tree, tree_err = run([aapt, "dump", "xmltree", verify_apk, "AndroidManifest.xml"], cwd=work)
    lib_name_ok = bool(
        rc_tree == 0
        and re.search(r'android:name\([^)]*\)="android\.app\.lib_name"', tree)
        and re.search(r'android:value\([^)]*\)="main"', tree)
    )
    check(
        checks,
        "manifest_native_lib_name",
        lib_name_ok,
        "activity meta-data android.app.lib_name='main' matches System.loadLibrary(\"main\") and libmain.so" if lib_name_ok else "android.app.lib_name='main' metadata missing",
    )
    extract_ok = bool(rc_tree == 0 and re.search(r"android:extractNativeLibs\([^)]*\)=\(type 0x12\)0xffffffff", tree))
    check(
        checks,
        "manifest_extract_native_libs",
        extract_ok,
        "android:extractNativeLibs=true (required for the compressed, page-aligned libmain.so in the APK)" if extract_ok else "android:extractNativeLibs=true missing",
    )

    # ---- zip-level checks against the actual signed APK
    with zipfile.ZipFile(verify_apk, "r") as z:
        bad = z.testzip()
        names = z.namelist()
        native_entries = sorted(n for n in names if n.startswith("lib/"))
        check(checks, "zip_integrity", bad is None, f"{len(names)} entries, CRC check passed" if bad is None else f"corrupt entry {bad}")
        check(checks, "arm64_only_entries", native_entries == ["lib/arm64-v8a/libmain.so"], f"native entries={native_entries}")

        jar_sig_entries = [
            n for n in names
            if n.upper().startswith("META-INF/") and n.upper().endswith(("MANIFEST.MF", ".SF", ".RSA", ".DSA", ".EC"))
        ]
        check(
            checks,
            "v1_signing_absent",
            not jar_sig_entries and default_schemes.get("v1", False) is False and ext_schemes.get("v1", False) is False,
            f"no JAR/v1 signature entries ({jar_sig_entries}) and apksigner reports v1=false; only the v2/v3 APK Signing Block is used"
            if not jar_sig_entries
            else f"unexpected v1 signature entries: {jar_sig_entries}",
        )

        missing = [p for p in REQUIRED_ENTRIES if p not in names]
        check(checks, "required_entries", not missing, f"missing={missing}" if missing else f"{len(REQUIRED_ENTRIES)} required entries present")

        source_assets = {}
        for file in (source / "resources").rglob("*"):
            if file.is_file():
                source_assets["assets/resources/" + file.relative_to(source / "resources").as_posix()] = file
        asset_entries = sorted(n for n in names if n.startswith("assets/"))
        expected_assets = sorted(source_assets)
        extra_assets = [n for n in asset_entries if n not in source_assets]
        missing_assets = [n for n in expected_assets if n not in asset_entries]
        check(
            checks,
            "asset_entries_exact",
            not extra_assets and not missing_assets,
            f"{len(expected_assets)} asset entries exactly match resources/ (no extras, none missing)"
            if not extra_assets and not missing_assets
            else f"missing={missing_assets} extra={extra_assets}",
        )

        mismatched_assets = []
        for entry, file in source_assets.items():
            if entry not in names or sha256_bytes(z.read(entry)) != sha256_file(file):
                mismatched_assets.append(entry)
        check(
            checks,
            "asset_bytes_match",
            not mismatched_assets,
            f"{len(source_assets)} resource files in APK are byte-identical (SHA-256) to workspace resources/"
            if not mismatched_assets
            else f"mismatch={mismatched_assets}",
        )

        dex = z.read("classes.dex")
        dex_ok = len(dex) > 112 and dex[:4] == b"dex\n" and dex[7:8] == b"\x00"
        dex_version = dex[4:7].decode("ascii", errors="replace") if len(dex) > 8 else "?"
        check(checks, "dex_magic", dex_ok, f"DEX magic {dex[:8]!r}, version {dex_version}, {len(dex)} bytes" if dex_ok else f"bad DEX header {dex[:8]!r}")

        so = z.read("lib/arm64-v8a/libmain.so")
        packaged_lib_sha = sha256_bytes(so)
        check(
            checks,
            "packaged_library_matches_build_input",
            packaged_lib_sha == input_lib_sha and len(so) == library.stat().st_size,
            (
                f"APK lib/arm64-v8a/libmain.so sha256={packaged_lib_sha}, size={len(so)}; "
                f"byte-identical to built libmain.so sha256={input_lib_sha}"
            ),
        )

        elf_ok = (
            len(so) > 64
            and so[:4] == b"\x7fELF"
            and so[4] == 2  # ELFCLASS64
            and so[5] == 1  # ELFDATA2LSB
            and struct.unpack_from("<H", so, 16)[0] == 3  # ET_DYN
            and struct.unpack_from("<H", so, 18)[0] == 183  # EM_AARCH64
        )
        check(checks, "elf_aarch64_shared_object", elf_ok, "ELF64 little-endian, ET_DYN, e_machine=AArch64 (183), packaged bytes")

    # ---- native symbols / dependencies, read from the same libmain.so staged for packaging
    so_path = work / "lib" / "arm64-v8a" / "libmain.so"
    rc, nm_out, nm_err = run([nm, "-D", "--defined-only", so_path], cwd=work)
    defined: dict[str, str] = {}
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and re.fullmatch(r"[0-9a-fA-F]+", parts[0]):
            defined[parts[2]] = parts[1]
    missing_syms = [s for s in REQUIRED_NATIVE_SYMBOLS if s not in defined]
    symbols_ok = rc == 0 and not missing_syms
    exported = {s: defined.get(s, "missing") for s in REQUIRED_NATIVE_SYMBOLS}
    check(
        checks,
        "native_entry_symbols",
        symbols_ok,
        (
            "defined dynamic symbols: " + ", ".join(f"{k}({v})" for k, v in exported.items())
            if symbols_ok
            else f"missing defined dynamic symbols {missing_syms}; nm rc={rc}: {(nm_err or nm_out).strip()[-200:]}"
        ),
    )
    rc, re_out, re_err = run([readelf, "-d", so_path], cwd=work)
    needed = re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", re_out) or re.findall(r"Shared library: \[([^\]]+)\]", re_out)
    missing_needed = [lib for lib in REQUIRED_NATIVE_NEEDED if lib not in needed]
    check(checks, "native_shared_libraries", rc == 0 and not missing_needed, f"NEEDED={needed}" if not missing_needed else f"missing NEEDED {missing_needed}; got {needed}")
    rc, re_out, re_err = run([readelf, "-h", so_path], cwd=work)
    header_ok = rc == 0 and "AArch64" in re_out and "DYN (Shared object file)" in re_out
    check(checks, "native_elf_header", header_ok, "llvm-readelf -h: AArch64, DYN (Shared object file)" if header_ok else f"unexpected ELF header: {(re_err or re_out).strip()[-200:]}")

    report["native_library"] = {
        "apk_path": "lib/arm64-v8a/libmain.so",
        "sha256": packaged_lib_sha,
        "size_bytes": len(so),
        "build_input_sha256": input_lib_sha,
        "build_input_matches_packaged": packaged_lib_sha == input_lib_sha and len(so) == library.stat().st_size,
        "android_app_source_sha256": app_src_sha,
        "built_utc": iso_utc(lib_mtime),
        "newest_native_build_input": {"path": newest_rel, "mtime_utc": iso_utc(newest_mtime)},
        "exported_dynamic_symbols": exported,
        "needed": needed,
        "elf": "ELF64 little-endian, ET_DYN, e_machine=AArch64",
    }

    return finalize()


if __name__ == "__main__":
    raise SystemExit(main())
