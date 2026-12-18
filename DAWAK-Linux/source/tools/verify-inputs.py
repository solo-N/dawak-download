#!/usr/bin/env python3
"""Verify the build inputs against build-inputs.lock.

The lock is only worth something if it can be used on its own: this reads the
lock and nothing else, fetches every input the lock names, and checks the
checksums. Anything missing, anything that does not match, and any module the
build needs that the lock does not name is a failure.

Modes
  structure  Check the lock's own consistency and module coverage. No files.
  cache      Also verify every input against the archives already in --cache.
             A missing archive is a failure: this is the mode the build uses, so
             a build cannot run without its inputs present and matching.
  fetch      Also download every input into --cache and verify it there.

Usage
  verify-inputs.py --lock build-inputs.lock --modules Core,Gui,Widgets
                   [--mode cache] [--cache DIR] [--report FILE]

Exit codes: 0 verified, 1 verification failed, 2 the lock or the arguments are
unusable.
"""

import argparse
import hashlib
import json
import os
import sys
import urllib.request


def canonical_manifest_hash(patches):
    return hashlib.sha256(json.dumps(patches, separators=(",", ":"), sort_keys=True).encode("utf-8")).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fail(errors, message):
    errors.append(message)


def check_structure(lock, required_modules, errors):
    for key in ("lock_version", "qt", "patches", "toolchain", "configurations"):
        if key not in lock:
            fail(errors, "lock is missing the '%s' section" % key)
    if errors:
        return

    qt = lock["qt"]
    if not qt.get("tag"):
        fail(errors, "qt.tag is empty")
    sources = qt.get("sources") or []
    if not sources:
        fail(errors, "qt.sources is empty: the lock names no source archive")

    provided = {}
    for source in sources:
        name = source.get("module") or "<unnamed>"
        for field in ("repository", "commit", "url", "sha256", "bytes"):
            if not source.get(field):
                fail(errors, "source '%s' has no %s" % (name, field))
        digest = source.get("sha256") or ""
        if len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest):
            fail(errors, "source '%s' has a malformed sha256: %r" % (name, digest))
        commit = source.get("commit") or ""
        if len(commit) != 40 or any(c not in "0123456789abcdef" for c in commit):
            fail(errors, "source '%s' has a malformed commit: %r" % (name, commit))
        for module in source.get("provides") or []:
            if module in provided:
                fail(errors, "module '%s' is provided by both '%s' and '%s'" % (module, provided[module], name))
            provided[module] = name

    # Every module the build needs must be named by the lock, and the lock must
    # not claim a module the build never asked for.
    for module in required_modules:
        if module not in provided:
            fail(errors, "the build needs module '%s' but the lock names no source that provides it" % module)
    for module in provided:
        if module not in required_modules:
            fail(errors, "the lock names module '%s' but the build does not use it" % module)

    patches = lock["patches"]
    if "manifest" not in patches or "manifest_sha256" not in patches:
        fail(errors, "patches section must carry manifest and manifest_sha256")
    else:
        expected = canonical_manifest_hash(patches["manifest"])
        if expected != patches["manifest_sha256"]:
            fail(errors, "patch manifest hash does not match its contents: lock says %s, the manifest hashes to %s"
                 % (patches["manifest_sha256"], expected))

    toolchain = lock["toolchain"]
    for field in ("compiler", "toolset", "msvc_version"):
        if not toolchain.get(field):
            fail(errors, "toolchain.%s is empty" % field)

    configurations = lock["configurations"]
    if not configurations:
        fail(errors, "configurations is empty")
    for configuration in configurations:
        for field in ("id", "architecture", "cmake_platform"):
            if not configuration.get(field):
                fail(errors, "a configuration has no %s" % field)


def check_archive(source, cache_dir, mode, errors, report):
    name = source["module"]
    path = os.path.join(cache_dir, "%s-%s.tar.gz" % (name, source["commit"]))
    entry = {"module": name, "url": source["url"], "path": path, "expected_sha256": source["sha256"]}

    if mode == "fetch":
        if not os.path.exists(path):
            os.makedirs(cache_dir, exist_ok=True)
            tmp = path + ".part"
            try:
                with urllib.request.urlopen(source["url"], timeout=120) as response, open(tmp, "wb") as handle:
                    while True:
                        chunk = response.read(1024 * 1024)
                        if not chunk:
                            break
                        handle.write(chunk)
                os.replace(tmp, path)
                entry["fetched"] = True
            except Exception as error:  # noqa: BLE001 - any failure is a verification failure
                fail(errors, "could not fetch %s from %s: %s" % (name, source["url"], error))
                entry["error"] = str(error)
                report.append(entry)
                return
        else:
            entry["fetched"] = False

    if not os.path.exists(path):
        fail(errors, "%s is not in the cache at %s (run with --mode fetch first)" % (name, path))
        entry["error"] = "missing from cache"
        report.append(entry)
        return

    actual = sha256_file(path)
    size = os.path.getsize(path)
    entry["actual_sha256"] = actual
    entry["bytes"] = size
    if actual != source["sha256"]:
        fail(errors, "%s does not match the lock: expected %s, got %s" % (name, source["sha256"], actual))
        entry["error"] = "sha256 mismatch"
    elif source.get("bytes") and size != source["bytes"]:
        fail(errors, "%s is %d bytes, the lock says %d" % (name, size, source["bytes"]))
        entry["error"] = "size mismatch"
    report.append(entry)


def check_environment(lock, errors, notes):
    image = lock.get("build_image") or {}
    seen_image = os.environ.get("ImageVersion")
    if seen_image:
        notes.append("runner image version: %s" % seen_image)
        if image.get("version") and image["version"] != seen_image:
            fail(errors, "build image does not match the lock: lock says %s, this runner is %s"
                 % (image["version"], seen_image))
        elif not image.get("version"):
            notes.append("the lock does not pin the image version yet; pin it to %s to make this a check" % seen_image)


def main():
    parser = argparse.ArgumentParser(description="Verify the build inputs against the lock file.")
    parser.add_argument("--lock", default="build-inputs.lock")
    parser.add_argument("--modules", required=True, help="comma-separated Qt modules the build uses")
    parser.add_argument("--mode", default="structure", choices=("structure", "cache", "fetch"))
    parser.add_argument("--cache", default=".cache/qt-src")
    parser.add_argument("--report", default="")
    args = parser.parse_args()

    required_modules = [m.strip() for m in args.modules.split(",") if m.strip()]
    if not required_modules:
        print("no modules given", file=sys.stderr)
        return 2

    try:
        with open(args.lock, "r", encoding="utf-8") as handle:
            lock = json.load(handle)
    except Exception as error:  # noqa: BLE001
        print("cannot read the lock at %s: %s" % (args.lock, error), file=sys.stderr)
        return 2

    errors = []
    notes = []
    report = []

    check_structure(lock, required_modules, errors)
    if not errors and args.mode in ("cache", "fetch"):
        for source in lock["qt"]["sources"]:
            check_archive(source, args.cache, args.mode, errors, report)
    if not errors:
        check_environment(lock, errors, notes)

    status = "PASS" if not errors else "FAIL"
    print("build inputs: %s (mode %s, lock %s)" % (status, args.mode, args.lock))
    print("  qt tag: %s" % lock.get("qt", {}).get("tag", "<none>"))
    for entry in report:
        print("  %-8s %s %s" % (entry["module"], entry.get("actual_sha256", "<not read>"),
                                "fetched" if entry.get("fetched") else "from cache"))
    for line in notes:
        print("  note: %s" % line)
    for error in errors:
        print("  FAILED: %s" % error, file=sys.stderr)

    if args.report:
        with open(args.report, "w", encoding="utf-8") as handle:
            json.dump({"status": status, "mode": args.mode, "lock": args.lock, "modules": required_modules,
                       "sources": report, "notes": notes, "errors": errors}, handle, indent=2)

    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
