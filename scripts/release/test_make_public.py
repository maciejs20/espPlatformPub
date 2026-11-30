#!/usr/bin/env python3
# Tests of make_public.py (public tree exporter) on small fixture repositories made in a temp directory with neutral
# values: exclude patterns, submodule URL and gitlink rewrite, a deny-list hit leaving the target untouched, a second
# run adding one commit, the author string, the checks and the usage errors.
# Run: python3 scripts/release/test_make_public.py

import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_public  # noqa: E402

# Neutral environment of a fixture repository commit (never the machine's identity).
_GIT_ENV = dict(os.environ, GIT_AUTHOR_NAME="Fixture", GIT_AUTHOR_EMAIL="fixture@example.com",
                GIT_COMMITTER_NAME="Fixture", GIT_COMMITTER_EMAIL="fixture@example.com")
_LICENSE = "Required Notice: Copyright 2026 Example\n\nlicence text\n"


def git(cwd, *args):
    """Output (text) of `git <args>` in `cwd`; fails the test run on a git error."""
    return subprocess.run(["git"] + list(args), cwd=cwd, env=_GIT_ENV, check=True, capture_output=True,
                          text=True).stdout


def write(root, rel, text):
    """Writes `text` to root/rel, creating its directory."""
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def make_repo(root, files):
    """Creates a git repository at `root` with `files` {rel: text} committed; returns `root`."""
    os.makedirs(root)
    git(root, "init", "-q", "-b", "main")
    for rel, text in files.items():
        write(root, rel, text)
    git(root, "add", ".")
    git(root, "commit", "-q", "-m", "fixture")
    return root


def run(argv, environ=None):
    """(exit code, console text) of make_public.main(argv)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = make_public.main(argv, environ if environ is not None else {})
    return code, out.getvalue()


class ExportTest(unittest.TestCase):
    """One requirement per test on fixture repositories."""

    # Fresh temp dir with a deny-list holding one neutral word.
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="test-make-public-")
        self.deny = os.path.join(self.tmp, "deny.txt")
        write(self.tmp, "deny.txt", "# fixture\nexamplenet\nprotoword\n")

    # Removes the temp dir and everything below it.
    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def base_args(self, src, out, *extra):
        """Arguments of one export of `src` (ref main) into `out` with the fixture deny-list."""
        return ["--src", src, "--ref", "main", "--out", out, "--message", "Release 1.0.0",
                "--denylist", self.deny] + list(extra)

    def simple_src(self, extra=None):
        """A source repository with a licence, a kept file, an excluded dir and an exclude file."""
        files = {"LICENSE": _LICENSE, "src/a.c": "int a;\n", "private/x.txt": "secret notes\n",
                 "public-exclude.txt": "private/\npublic-exclude.txt\n"}
        files.update(extra or {})
        return make_repo(os.path.join(self.tmp, "src"), files)

    def test_exclude_patterns_and_tracked_only(self):
        src = self.simple_src()
        write(src, "untracked.txt", "not tracked\n")
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(src, out, "--exclude-file", os.path.join(src, "public-exclude.txt")))
        self.assertEqual(code, 0, text)
        self.assertEqual(git(out, "ls-files").split(), ["LICENSE", "src/a.c"])
        self.assertTrue(os.path.isfile(os.path.join(out, ".git", make_public.MARKER)))

    def test_author_and_committer_default(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out))[0], 0)
        self.assertEqual(git(out, "log", "-1", "--format=%an <%ae>|%cn <%ce>|%s").strip(),
                         "%s|%s|Release 1.0.0" % (make_public.DEFAULT_AUTHOR, make_public.DEFAULT_AUTHOR))

    def test_author_option(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out, "--author", "A B <ab@example.org>"))[0], 0)
        self.assertEqual(git(out, "log", "-1", "--format=%an <%ae>").strip(), "A B <ab@example.org>")

    def test_second_run_adds_one_commit_and_replaces_tree(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out))[0], 0)
        git(src, "rm", "-q", "src/a.c")
        write(src, "src/b.c", "int b;\n")
        git(src, "add", ".")
        git(src, "commit", "-q", "-m", "next")
        code, text = run(self.base_args(src, out) + ["--message", "Release 1.1.0"])
        self.assertEqual(code, 0, text)
        self.assertEqual(git(out, "log", "--format=%s").split("\n")[:2], ["Release 1.1.0", "Release 1.0.0"])
        self.assertEqual(git(out, "rev-list", "--count", "HEAD").strip(), "2")
        self.assertNotIn("src/a.c", git(out, "ls-files").split())
        self.assertIn("src/b.c", git(out, "ls-files").split())

    def test_unchanged_tree_no_commit(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        run(self.base_args(src, out))
        code, text = run(self.base_args(src, out))
        self.assertEqual(code, 0)
        self.assertIn("nothing changed", text)
        self.assertEqual(git(out, "rev-list", "--count", "HEAD").strip(), "1")

    def test_denylist_hit_leaves_target_untouched(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        run(self.base_args(src, out))
        head = git(out, "rev-parse", "HEAD")
        write(src, "docs/n.md", "host ExampleNet here\n")
        git(src, "add", ".")
        git(src, "commit", "-q", "-m", "leak")
        code, text = run(self.base_args(src, out))
        self.assertEqual(code, 1)
        self.assertIn("FAIL docs/n.md:1: listed value 'Ex***'", text)
        self.assertEqual(git(out, "rev-parse", "HEAD"), head)
        self.assertFalse(os.path.exists(os.path.join(out, "docs")))

    def test_allow_word(self):
        src = self.simple_src({"docs/p.md": "protoword compatibility\n"})
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out))[0], 1)
        self.assertEqual(run(self.base_args(src, out, "--allow-word", "ProtoWord"))[0], 0)

    def test_allow_text_passes_only_that_text(self):
        src = self.simple_src({"docs/c.md": "write to Info@ExampleNet.org\nhost examplenet\n"})
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(src, out, "--allow-text", "info@examplenet.org", "--dry-run"))
        self.assertEqual(code, 1)
        self.assertNotIn("FAIL docs/c.md:1:", text)
        self.assertIn("FAIL docs/c.md:2: listed value 'ex***'", text)

    def test_allow_text_masks_the_user_name(self):
        user = make_public.scan_release.getpass.getuser()
        src = self.simple_src({"docs/u.md": "contact me@%s.example\n" % user})
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out, "--dry-run"))[0], 1)
        self.assertEqual(run(self.base_args(src, out, "--allow-text", "me@%s.example" % user, "--dry-run"))[0], 0)

    def test_allow_text_covers_the_strict_patterns(self):
        src = self.simple_src({"src/w.js": "skip = ['@eaDir'];\nother = @eaDir;\n"})
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(src, out, "--strict", "--allow-text", "'@eaDir'", "--dry-run"))
        self.assertEqual(code, 1)
        self.assertNotIn("FAIL src/w.js:1:", text)
        self.assertIn("FAIL src/w.js:2: nas metadata", text)

    def test_private_address_pattern_warns(self):
        # Joined from parts so the tree's own address rule (check_platform_clean.py) stays green.
        src = self.simple_src({"docs/ip.md": "address %s\n" % ".".join(["10", "1", "2", "3"])})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 0)
        self.assertIn("WARN docs/ip.md:1: private address '10***'", text)

    def test_listed_value_whole_token_only(self):
        src = self.simple_src({"src/c.c": "int kProtoWordMax; int examplenetx;\n"})
        self.assertEqual(run(self.base_args(src, os.path.join(self.tmp, "pub")))[0], 0)

    def test_author_name_words_allowed(self):
        src = self.simple_src({"docs/a.md": "written by Protoword\n"})
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out, "--author", "Ann Protoword <a@example.org>"))[0], 0)

    def test_license_notice_line_not_scanned(self):
        src = make_repo(os.path.join(self.tmp, "src"),
                        {"LICENSE": "Required Notice: Copyright 2026 Protoword\n\nby protoword\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 1)
        self.assertIn("FAIL LICENSE:3: listed value 'pr***'", text)
        self.assertNotIn("LICENSE:1:", text)

    def test_submodule_rewrite(self):
        lib = self.simple_src()
        lib_pub = os.path.join(self.tmp, "libpub")
        self.assertEqual(run(self.base_args(lib, lib_pub))[0], 0)
        prod = make_repo(os.path.join(self.tmp, "prod"), {"LICENSE": _LICENSE, "main.c": "int m;\n"})
        git(prod, "-c", "protocol.file.allow=always", "submodule", "add", "-q", lib, "platform")
        git(prod, "commit", "-q", "-m", "sub")
        out = os.path.join(self.tmp, "prodpub")
        code, text = run(self.base_args(prod, out, "--submodule",
                                        "platform=https://example.com/libpub.git@" + lib_pub))
        self.assertEqual(code, 0, text)
        self.assertEqual(git(out, "config", "-f", ".gitmodules", "submodule.platform.url").strip(),
                         "https://example.com/libpub.git")
        self.assertEqual(git(out, "ls-tree", "HEAD", "platform").split()[:3],
                         ["160000", "commit", git(lib_pub, "rev-parse", "HEAD").strip()])

    def test_unmapped_submodule_fails(self):
        lib = self.simple_src()
        prod = make_repo(os.path.join(self.tmp, "prod"), {"LICENSE": _LICENSE})
        git(prod, "-c", "protocol.file.allow=always", "submodule", "add", "-q", lib, "platform")
        git(prod, "commit", "-q", "-m", "sub")
        code, text = run(self.base_args(prod, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 1)
        self.assertIn("FAIL submodule platform: no --submodule mapping", text)

    def test_excluded_submodule_dropped(self):
        lib = self.simple_src()
        prod = make_repo(os.path.join(self.tmp, "prod"), {"LICENSE": _LICENSE, "main.c": "int m;\n",
                                                          "public-exclude.txt": "docs/rules/\n"})
        git(prod, "-c", "protocol.file.allow=always", "submodule", "add", "-q", lib, "docs/rules")
        git(prod, "commit", "-q", "-m", "sub")
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(prod, out, "--exclude-file", os.path.join(prod, "public-exclude.txt")))
        self.assertEqual(code, 0, text)
        self.assertFalse(os.path.exists(os.path.join(out, ".gitmodules")))
        self.assertEqual(git(out, "ls-tree", "HEAD", "docs/rules"), "")

    def test_excluded_submodule_keeps_mapped_one(self):
        lib = self.simple_src()
        lib_pub = os.path.join(self.tmp, "libpub")
        self.assertEqual(run(self.base_args(lib, lib_pub))[0], 0)
        prod = make_repo(os.path.join(self.tmp, "prod"), {"LICENSE": _LICENSE, "ex.txt": "docs/rules/\n"})
        for path in ("platform", "docs/rules"):
            git(prod, "-c", "protocol.file.allow=always", "submodule", "add", "-q", lib, path)
        git(prod, "commit", "-q", "-m", "subs")
        out = os.path.join(self.tmp, "prodpub")
        code, text = run(self.base_args(prod, out, "--exclude-file", os.path.join(prod, "ex.txt"), "--submodule",
                                        "platform=https://example.com/libpub.git@" + lib_pub))
        self.assertEqual(code, 0, text)
        self.assertEqual(git(out, "config", "-f", ".gitmodules", "--get-regexp", r"\.path$").split(),
                         ["submodule.platform.path", "platform"])

    def test_license_required_notice(self):
        src = make_repo(os.path.join(self.tmp, "src"), {"LICENSE": "MIT\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 1)
        self.assertIn("FAIL LICENSE: first line", text)

    def test_license_missing(self):
        src = make_repo(os.path.join(self.tmp, "src"), {"a.txt": "x\n"})
        self.assertIn("FAIL LICENSE: missing", run(self.base_args(src, os.path.join(self.tmp, "pub")))[1])

    def test_agent_paths_fail(self):
        src = self.simple_src({"CLAUDE.md": "x\n", "todo/t.md": "x\n", "a/.claude/s.md": "x\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 1)
        for rel in ("CLAUDE.md", "todo/t.md", "a/.claude/s.md"):
            self.assertIn("FAIL %s: agent or supervisor file" % rel, text)

    def test_zip_archive_allowed(self):
        src = self.simple_src()
        with open(os.path.join(src, "fixture.zip"), "wb") as f:
            f.write(b"PK\x03\x04\0\0")
        git(src, "add", ".")
        git(src, "commit", "-q", "-m", "zip")
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub"), "--dry-run"))
        self.assertEqual(code, 0)
        self.assertIn("BINARY fixture.zip", text)

    def test_binary_extension_and_size(self):
        src = self.simple_src()
        with open(os.path.join(src, "img.png"), "wb") as f:
            f.write(b"\x89PNG\0\0")
        with open(os.path.join(src, "blob.dat"), "wb") as f:
            f.write(b"\0" * (make_public.MAX_FILE_BYTES + 1))
        git(src, "add", ".")
        git(src, "commit", "-q", "-m", "bin")
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 1)
        self.assertIn("BINARY img.png", text)
        self.assertIn("FAIL blob.dat: binary file with an extension not allowed", text)
        self.assertIn("FAIL blob.dat: %d bytes, above" % (make_public.MAX_FILE_BYTES + 1), text)
        self.assertNotIn("FAIL img.png", text)

    def test_absolute_path_is_warning(self):
        src = self.simple_src({"docs/w.md": "see /mnt/devel/x\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub")))
        self.assertEqual(code, 0)
        self.assertIn("WARN docs/w.md:1: absolute path '/m***'", text)

    def test_strict_absolute_path_and_nas_metadata_fail(self):
        """--strict: absolute paths and NAS metadata fail, also @eaDir in a path (0.34.0)."""
        src = self.simple_src({"docs/w.md": "see /mnt/devel/x\n", "docs/@eaDir/m.md": "@eaDir\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub"), "--strict"))
        self.assertEqual(code, 1)
        self.assertIn("FAIL docs/w.md:1: absolute path '/m***'", text)
        self.assertIn("FAIL docs/@eaDir/m.md: nas metadata in the path", text)
        self.assertIn("FAIL docs/@eaDir/m.md:1: nas metadata '@e***'", text)

    def test_strict_private_address_fails_outside_fixtures(self):
        addr = ".".join(["192", "168", "1", "9"])
        src = self.simple_src({"src/b.c": "// %s\n" % addr, "test/fixtures/f.json": '{"ip": "%s"}\n' % addr})
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(src, out, "--strict", "--fixture-glob", "test/*"))
        self.assertEqual(code, 1)
        self.assertIn("FAIL src/b.c:1: private address '19***'", text)
        self.assertIn("WARN test/fixtures/f.json:1: private address '19***'", text)

    def test_strict_fixture_glob_only_for_private_addresses(self):
        src = self.simple_src({"test/t.md": "see /mnt/devel/x\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub"), "--strict", "--fixture-glob", "test/*"))
        self.assertEqual(code, 1)
        self.assertIn("FAIL test/t.md:1: absolute path '/m***'", text)

    def test_strict_nas_metadata_in_ignore_rules_is_warning(self):
        """--strict: an ignore rule naming NAS metadata keeps it out, so in .gitignore and in the exclude file it warns
        (0.53.1); elsewhere it still fails."""
        src = self.simple_src({".gitignore": "@eaDir/\n", "sub/.gitignore": "@eaDir/\n", "docs/n.md": "@eaDir\n",
                               "public-exclude.txt": "private/\n@eaDir/\n"})
        args = self.base_args(src, os.path.join(self.tmp, "pub"), "--strict", "--exclude-file",
                              os.path.join(src, "public-exclude.txt"), "--dry-run")
        code, text = run(args)
        self.assertEqual(code, 1)
        self.assertIn("WARN .gitignore:1: nas metadata '@e***'", text)
        self.assertIn("WARN sub/.gitignore:1: nas metadata '@e***'", text)
        self.assertIn("WARN public-exclude.txt:2: nas metadata '@e***'", text)
        self.assertIn("FAIL docs/n.md:1: nas metadata '@e***'", text)
        self.assertEqual(text.count("FAIL "), 1, text)

    def test_strict_home_host_still_warning(self):
        src = self.simple_src({"docs/h.md": "nas.lan\n"})
        code, text = run(self.base_args(src, os.path.join(self.tmp, "pub"), "--strict"))
        self.assertEqual(code, 0, text)
        self.assertIn("WARN docs/h.md:1: home host 'na***'", text)

    def test_dry_run_writes_nothing(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        code, text = run(self.base_args(src, out, "--dry-run"))
        self.assertEqual(code, 0)
        self.assertIn("KEEP src/a.c", text)
        self.assertFalse(os.path.exists(out))

    def test_foreign_out_dir_refused(self):
        src = self.simple_src()
        out = make_repo(os.path.join(self.tmp, "other"), {"x.txt": "x\n"})
        self.assertEqual(run(self.base_args(src, out))[0], 2)
        self.assertEqual(git(out, "rev-list", "--count", "HEAD").strip(), "1")

    def test_missing_denylist_exit_2(self):
        src = self.simple_src()
        args = self.base_args(src, os.path.join(self.tmp, "pub"))
        args[args.index("--denylist") + 1] = os.path.join(self.tmp, "none.txt")
        self.assertEqual(run(args)[0], 2)

    def test_denylist_from_environment(self):
        self.assertEqual(make_public.resolve_denylist(None, {"ESP_RELEASE_DENYLIST": "/x/d"}, "/a/b/src"), "/x/d")
        self.assertEqual(make_public.resolve_denylist(None, {}, "/a/b/src"), "/a/b/esp-release-denylist.txt")
        self.assertEqual(make_public.resolve_denylist("/o", {"ESP_RELEASE_DENYLIST": "/x/d"}, "/a"), "/o")

    def test_bad_author_and_submodule_exit_2(self):
        src = self.simple_src()
        out = os.path.join(self.tmp, "pub")
        self.assertEqual(run(self.base_args(src, out, "--author", "no mail"))[0], 2)
        self.assertEqual(run(self.base_args(src, out, "--submodule", "platform"))[0], 2)

    def test_missing_argument_exit_2(self):
        with contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as ctx:
                make_public.main(["--src", self.tmp])
        self.assertEqual(ctx.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
