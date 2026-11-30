# PlatformIO pre script: checks the SDK package of the env against its sha256 pin before anything is compiled
# (docs/contract.md, section 1).  PlatformIO itself checks no sum of a package URL, so a release asset uploaded again
# under the same tag, or a changed download, would be linked into every image unseen.
#   - The package URL is the framework-arduinoespressif32-libs entry of the env's platform_packages; an env without one
#     (stock SDK) is not checked.
#   - The pin is the env's custom_sdk_sha256, else custom_sdk_sha256 of [platform_common] (platformio_common.ini, the
#     one source of the pin of both products).
#   - The installed package must come from that URL (its .piopm), and the URL's content must have the pinned sum: the
#     archive is downloaded once and hashed; a pass leaves a marker named after URL and sum beside the package dir, so
#     later builds do not download again, and a changed URL or sum checks again.
# A failed check stops the build.  Not checked: the unpacked files of the installed package against the archive.
# Pure functions are tested by test_verify_sdk.py (python3 platform/scripts/build/test_verify_sdk.py).

import hashlib
import json
import os
import re
import shutil
import tempfile
import urllib.request

# The package name of the SDK libraries in platform_packages.
LIBS_PACKAGE = "framework-arduinoespressif32-libs"
# The archive is about 100 MB: a slow line still finishes, a stalled one does not hold the build for ever [s].
DOWNLOAD_TIMEOUT_S = 1800
_SHA256 = re.compile(r"^[0-9a-f]{64}$")


def option_text(value):
    """An option value of PlatformIO as one text: a multi-line option (platform_packages) comes as a list of its
    lines, joined here by newlines; None is ""."""
    if value is None:
        return ""
    if isinstance(value, (list, tuple)):
        return "\n".join(str(v) for v in value)
    return str(value)


def package_url(platform_packages):
    """URL of the SDK libraries package in platform_packages (text or PlatformIO's list of lines), or "" when the env
    uses the stock one."""
    match = re.search(re.escape(LIBS_PACKAGE) + r"@(\S+)", option_text(platform_packages))
    return match.group(1) if match else ""


def pin_error(sha256):
    """None when `sha256` is a full lower-case sha256, else the reason."""
    if not sha256:
        return "no custom_sdk_sha256 pin for the SDK package"
    if not _SHA256.match(sha256):
        return "custom_sdk_sha256 is not a full lower-case sha256: %r" % sha256
    return None


def installed_from(piopm_path, url):
    """True when the installed package's .piopm ({"spec": {"uri": ...}}) names `url` as its origin, or when no package
    is installed yet; False for an unreadable file."""
    if not os.path.isfile(piopm_path):
        return True
    try:
        with open(piopm_path, encoding="utf-8") as f:
            return json.load(f)["spec"]["uri"] == url
    except (OSError, ValueError, KeyError, TypeError):
        return False


def marker_path(marker_dir, url, sha256):
    """Path of the pass marker of `url` with `sha256` in `marker_dir`."""
    key = hashlib.sha256(("%s %s" % (url, sha256)).encode()).hexdigest()
    return os.path.join(marker_dir, "sdk-verified-" + key)


def file_sha256(path):
    """sha256 hex digest of the file `path`."""
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url, dest, timeout=DOWNLOAD_TIMEOUT_S):
    """Downloads `url` to the file `dest`; raises OSError on a failure."""
    with urllib.request.urlopen(url, timeout=timeout) as resp, open(dest, "wb") as out:
        shutil.copyfileobj(resp, out, 1 << 20)


def verify(url, sha256, piopm_path, marker_dir, fetch=download):
    """Checks the package `url` against `sha256`; returns (ok, message).  `fetch(url, dest)` downloads (a test
    passes its own)."""
    error = pin_error(sha256)
    if error:
        return False, error
    if not installed_from(piopm_path, url):
        return False, "the installed SDK package did not come from %s" % url
    marker = marker_path(marker_dir, url, sha256)
    if os.path.isfile(marker):
        return True, "SDK package already verified (sha256 %s...)" % sha256[:8]
    os.makedirs(marker_dir, exist_ok=True)
    work = tempfile.mkdtemp(prefix="sdk-verify.", dir=marker_dir)
    try:
        archive = os.path.join(work, "package")
        try:
            fetch(url, archive)
        except (OSError, ValueError) as e:
            return False, "SDK package download failed, not verified: %s" % e
        actual = file_sha256(archive)
        if actual != sha256:
            return False, "SDK package sha256 %s, pinned %s (%s)" % (actual, sha256, url)
        with open(marker, "w", encoding="utf-8") as f:
            f.write("%s %s\n" % (url, sha256))
        return True, "SDK package sha256 matches the pin (%s...)" % sha256[:8]
    finally:
        shutil.rmtree(work, ignore_errors=True)


def _scons_main(env):
    """Pre-script body: checks the env's SDK package; stops the build on a failed check."""
    url = package_url(env.GetProjectOption("platform_packages", ""))
    if not url:
        print("[sdk] stock SDK package, no pin to check")
        return
    sha256 = option_text(env.GetProjectOption("custom_sdk_sha256", "")).strip() or option_text(
        env.GetProjectConfig().get("platform_common", "custom_sdk_sha256", "")).strip()
    package_dir = env.PioPlatform().get_package_dir(LIBS_PACKAGE) or ""
    marker_dir = os.path.dirname(env.subst("$PROJECT_PACKAGES_DIR"))
    ok, message = verify(url, sha256, os.path.join(package_dir, ".piopm"), marker_dir)
    print("[sdk] " + message)
    if not ok:
        env.Exit(1)


try:
    _IMPORT = Import  # noqa: F821 – provided by PlatformIO (SCons) only when run as an extra script
except NameError:
    _IMPORT = None

if _IMPORT is not None:
    _IMPORT("env")
    _scons_main(env)  # noqa: F821
