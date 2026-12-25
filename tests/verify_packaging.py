#!/usr/bin/env python3
"""
Automated static, packaging, Debian control/script, udev, CI/CD, hygiene, and redline
compliance verifier for Roboparty/roboparty_ego (RL-01 through RL-31).

Runs cross-platform (Windows + Linux) and is invoked by both local pre-commit checks
and CI Stage 1 (lint).
"""

import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
EXPECTED_UDEV_SHA256 = "d16d3dfc56d1c3eac5b0d3e667685af1c5b85448c027391f6c10db3ed0431730"
EXPECTED_VENDOR_TAR = "OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz"
EXPECTED_VENDOR_SHA256 = "dcb17ed110d02d4aba09c5494273b26693def39c331c7b8bd9b313b18bdefadc"

failures = []


def check(condition: bool, msg: str) -> None:
    if not condition:
        failures.append(msg)
        print(f"[FAIL] {msg}", file=sys.stderr)
    else:
        print(f"[PASS] {msg}")


def read_text(rel_path: str) -> str:
    return (REPO_ROOT / rel_path).read_text(encoding="utf-8")


def check_required_files() -> None:
    required = [
        ".gitignore",
        ".gitattributes",
        "CMakeLists.txt",
        "README.md",
        "include/roboparty/ego/types.hpp",
        "include/roboparty/ego/json_util.hpp",
        "include/roboparty/ego/sdk_backend.hpp",
        "include/roboparty/ego/ego_sdk.hpp",
        "include/roboparty/ego/ota_manager.hpp",
        "include/roboparty/ego/mcap_meta.hpp",
        "src/sdk/ego_sdk.cpp",
        "src/sdk/orbbec_backend.cpp",
        "src/sdk/mock_backend.cpp",
        "src/sdk/ota_manager.cpp",
        "src/sdk/mcap_meta.cpp",
        "src/cli/main.cpp",
        "examples/pkg_config_smoke.cpp",
        "tests/test_ego_core.cpp",
        "tests/verify_packaging.py",
        "udev/90-roboparty-ego.rules",
        "packaging/roboparty-ego.pc.in",
        "packaging/roboparty-ego.sh",
        "packaging/90-roboparty-ego.conf",
        "packaging/roboparty-ego-ld.conf",
        "packaging/orbbec-sdk-usb-only.xml",
        "packaging/ego-cli.1",
        "debian/source/format",
        "debian/control",
        "debian/changelog",
        "debian/copyright",
        "debian/rules",
        "debian/roboparty-ego-sdk.install",
        "debian/roboparty-ego-sdk.lintian-overrides",
        "debian/roboparty-ego-sdk.postinst",
        "debian/roboparty-ego-sdk.postrm",
        "debian/roboparty-ego-udev.install",
        "debian/roboparty-ego-udev.postinst",
        "debian/roboparty-ego-udev.postrm",
        "debian/roboparty-ego-tools.install",
        "debian/roboparty-ego-tools.dirs",
        "debian/roboparty-ego-tools.lintian-overrides",
        "debian/roboparty-ego-tools.manpages",
        "debian/roboparty-ego-tools.postinst",
        "debian/roboparty-ego-tools.prerm",
        "debian/roboparty-ego-tools.postrm",
        "scripts/input_check.sh",
        "scripts/repo_hygiene_check.sh",
        "scripts/lint_check.sh",
        "scripts/linkage_check.sh",
        "scripts/idempotency_smoke.sh",
        "scripts/device_test.sh",
        "scripts/publish_apt.sh",
        "scripts/build_deb.sh",
        "vendor/ego-sdk/README.md",
        "vendor/ego-sdk/SHA256SUMS",
        ".github/workflows/ci.yml",
    ]
    missing = [p for p in required if not (REPO_ROOT / p).is_file()]
    check(not missing, f"All {len(required)} required project/packaging/CI files exist"
          + (f" (missing: {missing})" if missing else ""))


def check_lf_line_endings() -> None:
    linux_paths = [
        "udev/90-roboparty-ego.rules",
        "packaging/roboparty-ego.sh",
        "packaging/90-roboparty-ego.conf",
        "packaging/roboparty-ego-ld.conf",
        "packaging/roboparty-ego.pc.in",
        "packaging/orbbec-sdk-usb-only.xml",
        "packaging/ego-cli.1",
        "packaging/apt/install_apt_source.sh",
        "packaging/apt/roboparty-ego.list.in",
        ".github/workflows/ci.yml",
        "vendor/ego-sdk/SHA256SUMS",
    ]
    debhelper_transient_dirs = {
        "tmp",
        "tmp-vendor",
        ".debhelper",
        "roboparty-ego",
        "roboparty-ego-sdk",
        "roboparty-ego-udev",
        "roboparty-ego-tools",
    }
    for sub in ("debian", "scripts"):
        for p in (REPO_ROOT / sub).rglob("*"):
            if not p.is_file():
                continue
            rel_parts = p.relative_to(REPO_ROOT).parts
            if sub == "debian" and len(rel_parts) >= 2:
                if rel_parts[1] in debhelper_transient_dirs:
                    continue
                if rel_parts[1] in ("files", "debhelper-build-stamp") or rel_parts[1].endswith(
                    (".debhelper.log", ".substvars")
                ):
                    continue
            linux_paths.append(p.relative_to(REPO_ROOT).as_posix())

    crlf_files = []
    for rel in sorted(set(linux_paths)):
        raw = (REPO_ROOT / rel).read_bytes()
        if b"\r\n" in raw:
            crlf_files.append(rel)
    check(not crlf_files, f"All Linux scripts, debian/, udev/, and CI files use LF line endings"
          + (f" (CRLF found in: {crlf_files})" if crlf_files else ""))


def check_debian_control_and_version() -> None:
    control = read_text("debian/control")
    stanzas = [s.strip() for s in re.split(r"\n\s*\n", control.strip()) if s.strip()]
    check(len(stanzas) == 5, f"debian/control has 1 Source + 4 Package stanzas (got {len(stanzas)})")

    check("debhelper-compat (= 12)" in stanzas[0],
          "debian/control uses debhelper-compat (= 12) compatible with Ubuntu 20.04 & 22.04")

    pkg_map = {}
    for stanza in stanzas[1:]:
        m = re.search(r"^Package:\s*(\S+)", stanza, re.M)
        if m:
            pkg_map[m.group(1)] = stanza

    expected_pkgs = {
        "roboparty-ego-sdk",
        "roboparty-ego-udev",
        "roboparty-ego-tools",
        "roboparty-ego",
    }
    check(set(pkg_map.keys()) == expected_pkgs,
          f"RL-24 four-package split exact match: {sorted(pkg_map.keys())}")

    for name, stanza in pkg_map.items():
        arch_m = re.search(r"^Architecture:\s*(\S+)", stanza, re.M)
        arch = arch_m.group(1) if arch_m else ""
        check(arch == "arm64", f"RL-03 {name} Architecture strictly locked to arm64 (got '{arch}')")

    sdk_stanza = pkg_map.get("roboparty-ego-sdk", "")
    for dep in ("libusb-1.0-0", "libudev1", "libstdc++6"):
        check(dep in sdk_stanza, f"RL-09 roboparty-ego-sdk Depends includes {dep}")

    udev_stanza = pkg_map.get("roboparty-ego-udev", "")
    check(re.search(r"\budev\b", udev_stanza) is not None,
          "RL-24 roboparty-ego-udev Depends includes udev")

    tools_stanza = pkg_map.get("roboparty-ego-tools", "")
    check("roboparty-ego-sdk (= ${binary:Version})" in tools_stanza,
          "RL-24 roboparty-ego-tools enforces exact version lock on roboparty-ego-sdk")

    meta_stanza = pkg_map.get("roboparty-ego", "")
    for child in ("roboparty-ego-sdk", "roboparty-ego-udev", "roboparty-ego-tools"):
        check(f"{child} (= ${{binary:Version}})" in meta_stanza,
              f"RL-24 roboparty-ego metapackage enforces exact version lock on {child}")

    # RL-25: changelog version matches CMakeLists.txt <upstream>-<rev>
    changelog = read_text("debian/changelog")
    cl_m = re.match(r"^roboparty-ego\s+\(([^)]+)\)\s+(stable|testing);", changelog)
    check(cl_m is not None, "RL-25 debian/changelog header has valid package, version, and suite")
    if cl_m:
        deb_ver = cl_m.group(1)
        check(re.match(r"^2\.9\.0-[0-9]+$", deb_ver) is not None,
              f"RL-25 DEB version follows <upstream>-<rev> (got '{deb_ver}')")
        cmake = read_text("CMakeLists.txt")
        up_m = re.search(r'ROBOPARTY_EGO_UPSTREAM_SDK_VERSION\s+"([^"]+)"', cmake)
        rev_m = re.search(r'ROBOPARTY_EGO_PACKAGE_REVISION\s+"([^"]+)"', cmake)
        cmake_ver = f"{up_m.group(1)}-{rev_m.group(1)}" if (up_m and rev_m) else ""
        check(deb_ver == cmake_ver,
              f"debian/changelog version ({deb_ver}) matches CMakeLists.txt ({cmake_ver})")


def check_debian_install_and_maintscripts() -> None:
    sdk_inst = read_text("debian/roboparty-ego-sdk.install")
    udev_inst = read_text("debian/roboparty-ego-udev.install")
    tools_inst = read_text("debian/roboparty-ego-tools.install")

    check("opt/roboparty/ego/sdk" in sdk_inst, "RL-24 roboparty-ego-sdk installs /opt/roboparty/ego/sdk")
    check("etc/roboparty/ego/orbbec_sdk_usb_only.xml" in sdk_inst,
          "RL-28 roboparty-ego-sdk installs /etc/roboparty/ego/orbbec_sdk_usb_only.xml")
    check("lib/udev/rules.d/90-roboparty-ego.rules" in udev_inst,
          "RL-11/RL-24 roboparty-ego-udev installs /lib/udev/rules.d/90-roboparty-ego.rules")
    for req in (
        "usr/bin/ego-cli",
        "pkgconfig/roboparty-ego.pc",
        "etc/profile.d/roboparty-ego.sh",
        "etc/environment.d/90-roboparty-ego.conf",
        "etc/ld.so.conf.d/roboparty-ego.conf",
    ):
        check(req in tools_inst, f"RL-24 roboparty-ego-tools installs {req}")

    tools_manpages = read_text("debian/roboparty-ego-tools.manpages")
    manpage_lines = [
        line.strip()
        for line in tools_manpages.splitlines()
        if line.strip() and not line.strip().startswith("#")
    ]
    check(
        manpage_lines == ["packaging/ego-cli.1"] and "docs/" not in tools_manpages,
        f"RL-24 debian/roboparty-ego-tools.manpages points strictly to packaging/ego-cli.1 without docs/ (got {manpage_lines})",
    )

    # RL-11 / RL-30: udev postinst/postrm safely invoke udevadm
    udev_postinst = read_text("debian/roboparty-ego-udev.postinst")
    udev_postrm = read_text("debian/roboparty-ego-udev.postrm")
    check("udevadm control --reload-rules" in udev_postinst and "udevadm trigger" in udev_postinst,
          "RL-11 udev postinst executes udevadm control --reload-rules and udevadm trigger")
    check("/run/udev" in udev_postinst and "|| true" in udev_postinst,
          "RL-30 udev postinst guards udevadm for device-less containers")
    check("udevadm control --reload-rules" in udev_postrm and "/run/udev" in udev_postrm,
          "RL-11/RL-30 udev postrm reloads rules safely on removal")

    # RL-19: ZERO rm/unlink commands targeting /var/lib/roboparty/ego in any maintainer script
    for p in (REPO_ROOT / "debian").glob("roboparty-ego*.*"):
        if p.suffix in (".postinst", ".prerm", ".postrm", ".preinst"):
            content = p.read_text(encoding="utf-8")
            bad_rm = re.search(r"\brm\b[^\n]*(/var/lib/roboparty/ego|STATE_DIR)", content)
            check(bad_rm is None, f"RL-19 {p.name} never deletes /var/lib/roboparty/ego")


def check_udev_rules() -> None:
    rule_path = REPO_ROOT / "udev/90-roboparty-ego.rules"
    sha = hashlib.sha256(rule_path.read_bytes()).hexdigest()
    check(sha == EXPECTED_UDEV_SHA256,
          f"RL-11 udev/90-roboparty-ego.rules SHA256 matches verbatim upstream ({sha[:16]}...)")

    text = rule_path.read_text(encoding="utf-8")
    for vid, pid, desc in (
        ("2bc5", "1201", "Ego"),
        ("1b20", "0300", "SigmaStar ROM recovery"),
        ("1b20", "0301", "SigmaStar U-Boot recovery"),
    ):
        found = re.search(rf'idVendor.*"{vid}".*idProduct.*"{pid}"|idProduct.*"{pid}".*idVendor.*"{vid}"', text)
        check(found is not None, f"RL-11/RL-18 udev rules include {vid}:{pid} ({desc})")

    # RL-30: validate syntax of every active rule line
    token_re = re.compile(
        r'^(SUBSYSTEMS?|ATTRS?\{[^}]+\}|MODE|OWNER|GROUP|SYMLINK|TAG|ENV\{[^}]+\}|ACTION)[+:!=]="[^"]*"$'
    )
    bad_lines = []
    for lineno, raw_line in enumerate(text.splitlines(), 1):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = [part.strip() for part in line.split(",")]
        if not all(token_re.match(part) for part in parts):
            bad_lines.append(lineno)
    check(not bad_lines, f"RL-30 all udev rule lines pass syntax validation (invalid lines: {bad_lines})")


def check_ci_workflow() -> None:
    ci_text = read_text(".github/workflows/ci.yml")

    # Optional full YAML parse if PyYAML is available
    try:
        import yaml  # type: ignore
        parsed = yaml.safe_load(ci_text)
        check(isinstance(parsed, dict) and "jobs" in parsed,
              "CI workflow YAML parses cleanly via PyYAML")
        jobs = set(parsed["jobs"].keys())
    except ImportError:
        jobs = set(re.findall(r"^  ([a-z][a-z0-9_-]*):\s*$", ci_text, re.M))

    expected_stages = {
        "lint",
        "input-check",
        "build",
        "package",
        "install-smoke",
        "device-test",
        "publish",
    }
    check(expected_stages.issubset(jobs),
          f"RL-26 CI workflow defines all 7 stages: {sorted(expected_stages)}")

    for snippet, label in (
        ("ubuntu:22.04", "Ubuntu 22.04 matrix"),
        ("ubuntu:20.04", "Ubuntu 20.04 matrix"),
        ("debian:12-slim", "RL-30 device-less debian:12-slim container"),
        ("arch: amd64", "RL-03 amd64 compile+unit-test only matrix row"),
        ("startsWith(github.ref, 'refs/tags/v')", "RL-25/RL-26 tag-only publish trigger"),
        ("ALLOW_PUBLIC_SDK_REDIST", "RL-15 EGO-SW-04 compliance gate in publish"),
        ("'false'", "RL-15 safe default ALLOW_PUBLIC_SDK_REDIST=false"),
        ("device_test.sh", "RL-30 hardware device-test & OTA dry-run"),
    ):
        check(snippet in ci_text, f"CI workflow includes {label}")


def check_static_source_redlines() -> None:
    # RL-27: No direct libusb_open or V4L2 device bypass in src/ or include/
    bypass_re = re.compile(r"\b(libusb_open|libusb_open_device_with_vid_pid|VIDIOC_)\b|/dev/video")
    bypass_hits = []
    for folder in ("src", "include"):
        for p in (REPO_ROOT / folder).rglob("*"):
            if p.is_file() and p.suffix in (".hpp", ".h", ".cpp", ".cc"):
                txt = p.read_text(encoding="utf-8")
                if bypass_re.search(txt):
                    bypass_hits.append(p.relative_to(REPO_ROOT).as_posix())
    check(not bypass_hits, f"RL-27 zero raw libusb/V4L2 bypasses in SDK/CLI source (hits: {bypass_hits})")

    # RL-20: No host clock assignment to device_timestamp_us in src/sdk/
    ts_overwrite_re = re.compile(r"device_timestamp_us\s*=\s*[^\n]*(steady_clock|system_clock|clock_gettime|gettimeofday)")
    ts_hits = []
    for p in (REPO_ROOT / "src/sdk").rglob("*.cpp"):
        if ts_overwrite_re.search(p.read_text(encoding="utf-8")):
            ts_hits.append(p.relative_to(REPO_ROOT).as_posix())
    check(not ts_hits, f"RL-20 zero host-clock overwrites of device_timestamp_us in src/sdk/ (hits: {ts_hits})")

    # RL-08: Fail-closed SHA256SUMS + zero cross-repo fetch in build/CI/packaging
    sums = read_text("vendor/ego-sdk/SHA256SUMS")
    check("OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz" in sums,
          "RL-08 vendor/ego-sdk/SHA256SUMS references locked V1.0 v2.9.0 arm64 tarball")

    # RL-14: Zero credentials/tokens across repo
    secret_re = re.compile(
        r"(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|-----BEGIN (?:RSA |OPENSSH |EC |PGP )?PRIVATE KEY-----)"
    )
    secret_hits = []
    for p in REPO_ROOT.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(REPO_ROOT).as_posix()
        if rel.startswith(
            (
                ".git/",
                ".zcode/",
                ".embedded-flow/",
                "build/",
                "build-",
                "out/",
                "obj-",
                "downloaded-debs/",
                "apt-public/",
                "apt-internal/",
                "debian/tmp/",
                "debian/tmp-vendor/",
                "debian/.debhelper/",
                "debian/roboparty-ego/",
                "debian/roboparty-ego-sdk/",
                "debian/roboparty-ego-udev/",
                "debian/roboparty-ego-tools/",
                "vendor/ego-sdk/extracted/",
            )
        ) or rel in (
            "scripts/repo_hygiene_check.sh",
            "tests/verify_packaging.py",
        ):
            continue
        try:
            content = p.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue
        if secret_re.search(content):
            secret_hits.append(rel)
    check(not secret_hits, f"RL-14 zero hardcoded tokens or private keys in repository (hits: {secret_hits})")


def check_repo_doc_hygiene() -> None:
    transient_prefixes = (
        ".git/",
        ".zcode/",
        ".embedded-flow/",
        "build/",
        "build-",
        "out/",
        "obj-",
        "downloaded-debs/",
        "apt-public/",
        "apt-internal/",
        "debian/tmp/",
        "debian/tmp-vendor/",
        "debian/.debhelper/",
        "debian/roboparty-ego/",
        "debian/roboparty-ego-sdk/",
        "debian/roboparty-ego-udev/",
        "debian/roboparty-ego-tools/",
        "vendor/ego-sdk/extracted/",
    )

    in_git_repo = False
    git_bin = shutil.which("git")
    if git_bin:
        probe = subprocess.run(
            [git_bin, "-C", str(REPO_ROOT), "rev-parse", "--is-inside-work-tree"],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        in_git_repo = probe.returncode == 0 and probe.stdout.strip() == "true"

    tracked_files = []
    repo_files = []
    if in_git_repo and git_bin:
        cached = subprocess.run(
            [git_bin, "-C", str(REPO_ROOT), "-c", "core.quotepath=false", "ls-files", "--cached"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=True,
        )
        others = subprocess.run(
            [
                git_bin,
                "-C",
                str(REPO_ROOT),
                "-c",
                "core.quotepath=false",
                "ls-files",
                "--others",
                "--exclude-standard",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=True,
        )
        tracked_files = sorted(
            {line.strip().replace("\\", "/") for line in cached.stdout.splitlines() if line.strip()}
        )
        untracked_files = sorted(
            {line.strip().replace("\\", "/") for line in others.stdout.splitlines() if line.strip()}
        )
        repo_files = sorted(set(tracked_files) | set(untracked_files))

        tracked_workflow_hits = [
            p
            for p in tracked_files
            if p in (".zcode", ".embedded-flow") or p.startswith((".zcode/", ".embedded-flow/"))
        ]
        check(
            not tracked_workflow_hits,
            f"RL-01/RL-25 zero tracked .zcode/ or .embedded-flow/ files in git (hits: {tracked_workflow_hits})",
        )

        tracked_key_hits = [
            p
            for p in tracked_files
            if re.search(r"(^|/)(roboparty-apt-keys/|PRIVATE_DO_NOT_COMMIT\.asc$)", p)
        ]
        check(
            not tracked_key_hits,
            f"RL-14 zero tracked APT GPG key dirs or PRIVATE_DO_NOT_COMMIT.asc (hits: {tracked_key_hits})",
        )
    else:
        for p in REPO_ROOT.rglob("*"):
            if not p.is_file():
                continue
            rel = p.relative_to(REPO_ROOT).as_posix()
            if rel.startswith(transient_prefixes):
                continue
            repo_files.append(rel)
        repo_files.sort()

        workflow_dir_hits = [d for d in (".zcode", ".embedded-flow") if (REPO_ROOT / d).exists()]
        check(
            not workflow_dir_hits,
            f"RL-01/RL-25 zero .zcode/ or .embedded-flow/ dirs in exported tree (hits: {workflow_dir_hits})",
        )

    forbidden_ws_dirs = [d for d in ("参考文件", "需求输入") if (REPO_ROOT / d).exists()]
    forbidden_ws_paths = [p for p in repo_files if re.search(r"(^|/)(参考文件|需求输入)(/|$)", p)]
    check(
        not forbidden_ws_dirs and not forbidden_ws_paths,
        f"RL-01/RL-25 zero forbidden workspace dirs (dirs: {forbidden_ws_dirs}, paths: {forbidden_ws_paths})",
    )

    forbidden_doc_dirs = [d for d in ("doc", "docs") if (REPO_ROOT / d).exists()]
    forbidden_doc_paths = [p for p in repo_files if re.search(r"(^|/)docs?/", p)]
    check(
        not forbidden_doc_dirs and not forbidden_doc_paths,
        f"Doc hygiene: zero doc/ or docs/ directories or paths (dirs: {forbidden_doc_dirs}, paths: {forbidden_doc_paths})",
    )

    doc_pattern_re = re.compile(
        r"^(?:.*_(?:PLAN|REPORT|SETUP|GUIDE|NOTES|CHECKLIST|SUMMARY|HANDOFF)\.md|TEST_.*\.md|TODO.*\.md|CHANGELOG.*\.md)$",
        re.IGNORECASE,
    )
    pattern_hits = [p for p in repo_files if doc_pattern_re.match(Path(p).name)]
    check(
        not pattern_hits,
        f"Doc hygiene: zero forbidden process/test/plan/handoff markdown files (hits: {pattern_hits})",
    )

    cjk_re = re.compile(r"[\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff]")
    cjk_doc_hits = [
        p for p in repo_files if p.lower().endswith((".md", ".txt")) and cjk_re.search(p)
    ]
    check(
        not cjk_doc_hits,
        f"Doc hygiene: zero Chinese-named .md/.txt files in repository (hits: {cjk_doc_hits})",
    )

    allowed_markdown = {"README.md", "vendor/ego-sdk/README.md"}
    disallowed_md = [
        p for p in repo_files if p.lower().endswith(".md") and p not in allowed_markdown
    ]
    check(
        not disallowed_md,
        f"Doc hygiene: all repository Markdown files match strict whitelist {sorted(allowed_markdown)} (disallowed: {disallowed_md})",
    )


def check_shell_syntax_and_idempotency() -> None:
    sh_bin = shutil.which("sh")
    bash_bin = shutil.which("bash")
    if not sh_bin or not bash_bin:
        print("[WARN] sh/bash not found in PATH; skipping shell syntax checks")
        return

    posix_scripts = [
        "packaging/roboparty-ego.sh",
        "debian/roboparty-ego-udev.postinst",
        "debian/roboparty-ego-udev.postrm",
        "debian/roboparty-ego-tools.postinst",
        "debian/roboparty-ego-tools.prerm",
        "debian/roboparty-ego-tools.postrm",
        "debian/roboparty-ego-sdk.postinst",
        "debian/roboparty-ego-sdk.postrm",
    ]
    bash_scripts = sorted(p.relative_to(REPO_ROOT).as_posix() for p in (REPO_ROOT / "scripts").glob("*.sh"))
    bash_scripts.append("packaging/apt/install_apt_source.sh")

    bad_syntax = []
    for rel in posix_scripts:
        res = subprocess.run([sh_bin, "-n", str(REPO_ROOT / rel)], capture_output=True, text=True)
        if res.returncode != 0:
            bad_syntax.append(f"{rel}: {res.stderr.strip()}")
    for rel in bash_scripts:
        res = subprocess.run([bash_bin, "-n", str(REPO_ROOT / rel)], capture_output=True, text=True)
        if res.returncode != 0:
            bad_syntax.append(f"{rel}: {res.stderr.strip()}")
    check(not bad_syntax, f"All {len(posix_scripts) + len(bash_scripts)} POSIX/bash scripts pass syntax check"
          + (f" ({bad_syntax})" if bad_syntax else ""))

    if os.name == "posix":
        exec_targets = ["debian/rules"] + bash_scripts
        non_exec = [rel for rel in exec_targets if not os.access(REPO_ROOT / rel, os.X_OK)]
        check(not non_exec, f"All {len(exec_targets)} CI scripts and debian/rules have +x executable bit (missing: {non_exec})")

    # RL-12: Verify packaging/roboparty-ego.sh 3x sourcing idempotency!
    env = os.environ.copy()
    env.pop("EGO_SDK_ROOT", None)
    env["LD_LIBRARY_PATH"] = "/usr/local/lib"
    profile_script = (REPO_ROOT / "packaging/roboparty-ego.sh").as_posix()
    cmd = '. "$1"; . "$1"; . "$1"; printf "%s|%s" "$EGO_SDK_ROOT" "$LD_LIBRARY_PATH"'
    res = subprocess.run([sh_bin, "-c", cmd, "_", profile_script], capture_output=True, text=True, env=env)
    check(res.returncode == 0, f"RL-12 sourcing packaging/roboparty-ego.sh 3x succeeds (rc={res.returncode})")
    if res.returncode == 0:
        sdk_root, ld_path = res.stdout.split("|", 1)
        entries = [e for e in ld_path.split(":") if e]
        count = entries.count("/opt/roboparty/ego/sdk/lib")
        check(sdk_root == "/opt/roboparty/ego/sdk" and count == 1,
              f"RL-12 3x source idempotent: EGO_SDK_ROOT='{sdk_root}', lib count={count} in '{ld_path}'")

    # RL-08 / T04: Verify locked V1.0 vendor tarball exists and matches authoritative SHA256SUMS!
    vendor_tar = REPO_ROOT / "vendor/ego-sdk" / EXPECTED_VENDOR_TAR
    check(vendor_tar.is_file(), f"RL-08/T04 locked vendor tarball present: {EXPECTED_VENDOR_TAR}")
    if vendor_tar.is_file():
        actual_sha = hashlib.sha256(vendor_tar.read_bytes()).hexdigest()
        check(actual_sha == EXPECTED_VENDOR_SHA256,
              f"RL-08/T04 vendor tarball SHA256 matches authoritative sdk_manifest.json ({actual_sha[:16]}...)")

    # Run scripts/input_check.sh (MUST PASS FOR REAL now that SUP-01/SUP-02 are landed!)
    ic_ok = subprocess.run(
        [bash_bin, str(REPO_ROOT / "scripts/input_check.sh")],
        capture_output=True,
        text=True,
    )
    check(ic_ok.returncode == 0,
          f"RL-08/RL-11/T04 scripts/input_check.sh passes ({ic_ok.stdout.strip() or ic_ok.stderr.strip()})")

    # Run scripts/repo_hygiene_check.sh
    hyg = subprocess.run(
        [bash_bin, str(REPO_ROOT / "scripts/repo_hygiene_check.sh")],
        capture_output=True,
        text=True,
    )
    check(hyg.returncode == 0, f"scripts/repo_hygiene_check.sh passes ({hyg.stdout.strip() or hyg.stderr.strip()})")


def main() -> int:
    check_required_files()
    check_lf_line_endings()
    check_debian_control_and_version()
    check_debian_install_and_maintscripts()
    check_udev_rules()
    check_ci_workflow()
    check_static_source_redlines()
    check_repo_doc_hygiene()
    check_shell_syntax_and_idempotency()

    if failures:
        print(f"\nverify_packaging FAILED with {len(failures)} error(s).", file=sys.stderr)
        return 1
    print("\nALL packaging, Debian, udev, CI/CD, hygiene, and static redline checks PASSED!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
