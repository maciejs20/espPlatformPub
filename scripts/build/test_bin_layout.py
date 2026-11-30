# Unit tests of platform/scripts/build/bin_layout.py (stdlib unittest): semantic version order (0.5.9 < 0.5.10), the
# variant of an env from its board spec (read from the project tree), the current/highest resolution with a missing,
# broken or stale `current` link, and update_current never moving back to an older version. Version sets are empty
# directories in a temporary bin/ tree. CommitGuardTests: the Z-855 overwrite decision and the `commit` file round trip.
# CustomPathTests: the custom_bin_path option of an env (its set directory below bin/<variant>/) in a temporary project.
# RetentionTests: build output retention (3 newest, current, keep.txt, PLATFORM_BIN_KEEP_ALL).
# ElfArchiveTests: the ELF archive bin/elf/ outside the retention (path, copy with commit, another commit kept).
# Run: python3 platform/scripts/build/test_bin_layout.py
"""Tests of bin_layout."""

import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bin_layout  # noqa: E402
from bin_layout import LayoutError  # noqa: E402
import project_config  # noqa: E402
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR
SAMPLES = project_config.LAYOUT_SAMPLES


class VersionOrderTests(unittest.TestCase):
    """Versions compare as integer tuples, never as strings."""

    def test_numeric_not_string_order(self):
        """0.5.9 < 0.5.10 < 0.6.0 < 1.0.0, although "0.5.10" < "0.5.9" as strings."""
        ordered = ["0.5.9", "0.5.10", "0.6.0", "1.0.0"]
        self.assertEqual(sorted(reversed(ordered), key=bin_layout.version_key), ordered)
        self.assertLess(bin_layout.version_key("0.5.9"), bin_layout.version_key("0.5.10"))

    def test_suffix_before_release(self):
        """A version with a suffix (0.6.0-rc1) sorts before the same version without one."""
        self.assertLess(bin_layout.version_key("0.6.0-rc1"), bin_layout.version_key("0.6.0"))
        self.assertLess(bin_layout.version_key("0.5.10"), bin_layout.version_key("0.6.0-rc1"))

    def test_not_a_version(self):
        """Names like current or CURRENT.txt are not versions; version_key refuses them."""
        self.assertFalse(bin_layout.is_version("current"))
        self.assertFalse(bin_layout.is_version("CURRENT.txt"))
        self.assertTrue(bin_layout.is_version("0.5.10"))
        with self.assertRaises(LayoutError):
            bin_layout.version_key("current")


class VariantTests(unittest.TestCase):
    """Variant from the firmware class of the env's module variant in the board spec, never from the env name."""

    def test_variant_of_project_envs(self):
        """The firmware class of the project's own sample envs (project_config.LAYOUT_SAMPLES)."""
        for env, firmware in SAMPLES["envs"].items():
            self.assertEqual(bin_layout.variant_of_env(ROOT, env), firmware)

    def test_variant_of_board_per_class(self):
        """The class of each sample module variant (project_config.LAYOUT_SAMPLES); an unknown variant is refused."""
        for board, variant, firmware in SAMPLES["boards"]:
            self.assertEqual(bin_layout.variant_of_board(ROOT, board, variant), firmware)
        with self.assertRaises(bin_layout.LayoutError):
            bin_layout.variant_of_board(ROOT, *SAMPLES["unknown_variant"])
        with self.assertRaises(bin_layout.LayoutError):
            bin_layout.variant_of_board(ROOT, "no_such_board", "n4")

    def test_class_paths(self):
        """An env of every sample firmware class lands in bin/<class>/<env>/."""
        for env, firmware in SAMPLES["envs"].items():
            self.assertIn(firmware, bin_layout.VARIANTS)
            self.assertEqual(bin_layout.version_dir("/p", env, "0.5.19", firmware),
                             os.path.join("/p", "bin", firmware, env, "0.5.19"))

    def test_unknown_env(self):
        """An env missing from the ini files is an error, not a guess."""
        with self.assertRaises(LayoutError):
            bin_layout.variant_of_env(ROOT, "no-such-env")

    def test_paths(self):
        """env_root and version_dir compose bin/<variant>/<env>[/<version>] under the given root."""
        for env, firmware in SAMPLES["envs"].items():
            self.assertEqual(bin_layout.env_root("/p", env, firmware), os.path.join("/p", "bin", firmware, env))
            self.assertEqual(bin_layout.version_dir(ROOT, env, "0.5.10"),
                             os.path.join(ROOT, "bin", firmware, env, "0.5.10"))


class ResolveTests(unittest.TestCase):
    """current/highest resolution and the update of current/CURRENT.txt in a temporary env directory."""

    def setUp(self):
        """Creates an empty env directory bin/full/env-x/ in a temporary tree."""
        self.tmp = tempfile.TemporaryDirectory()
        self.env_dir = os.path.join(self.tmp.name, "bin", "full", "env-x")
        os.makedirs(self.env_dir)

    def tearDown(self):
        """Removes the temporary tree."""
        self.tmp.cleanup()

    def _make(self, *versions):
        """Creates the version directories `versions` in the env directory."""
        for v in versions:
            os.makedirs(os.path.join(self.env_dir, v))

    def _current_txt(self):
        """Text of CURRENT.txt of the env directory."""
        with open(os.path.join(self.env_dir, bin_layout.CURRENT_TXT), encoding="utf-8") as f:
            return f.read()

    def test_empty(self):
        """No version directory: highest is None and resolution fails; update_current writes nothing."""
        self.assertIsNone(bin_layout.highest_version(self.env_dir))
        self.assertIsNone(bin_layout.update_current(self.env_dir))
        self.assertFalse(os.path.lexists(os.path.join(self.env_dir, bin_layout.CURRENT_LINK)))
        with self.assertRaises(LayoutError):
            bin_layout.resolve_version(self.env_dir)

    def test_highest_semantic(self):
        """Highest of 0.5.9, 0.5.10 and 0.5.2 is 0.5.10; other entries (files, current) are ignored."""
        self._make("0.5.9", "0.5.10", "0.5.2")
        with open(os.path.join(self.env_dir, "0.9.9"), "w", encoding="utf-8") as f:
            f.write("not a directory")
        self.assertEqual(bin_layout.versions(self.env_dir), ["0.5.2", "0.5.9", "0.5.10"])
        self.assertEqual(bin_layout.highest_version(self.env_dir), "0.5.10")

    def test_update_current_link_and_text(self):
        """update_current makes a relative link current -> 0.5.10 and CURRENT.txt "0.5.10\\n"."""
        self._make("0.5.9", "0.5.10")
        self.assertEqual(bin_layout.update_current(self.env_dir), "0.5.10")
        link = os.path.join(self.env_dir, bin_layout.CURRENT_LINK)
        self.assertTrue(os.path.islink(link))
        self.assertEqual(os.readlink(link), "0.5.10")
        self.assertEqual(self._current_txt(), "0.5.10\n")

    def test_older_rebuild_does_not_move_back(self):
        """Writing (rebuilding) 0.5.9 after 0.5.10 leaves current and CURRENT.txt at 0.5.10."""
        self._make("0.5.10")
        bin_layout.update_current(self.env_dir)
        self._make("0.5.9")
        self.assertEqual(bin_layout.update_current(self.env_dir), "0.5.10")
        self.assertEqual(os.readlink(os.path.join(self.env_dir, bin_layout.CURRENT_LINK)), "0.5.10")
        self.assertEqual(self._current_txt(), "0.5.10\n")

    def test_newer_version_moves_forward(self):
        """A new 0.5.11 moves current from 0.5.10 to 0.5.11."""
        self._make("0.5.10")
        bin_layout.update_current(self.env_dir)
        self._make("0.5.11")
        bin_layout.update_current(self.env_dir)
        self.assertEqual(bin_layout.current_version(self.env_dir), "0.5.11")

    def test_resolve_explicit(self):
        """An explicit version wins over current; a missing explicit version is an error."""
        self._make("0.5.9", "0.5.10")
        bin_layout.update_current(self.env_dir)
        self.assertEqual(bin_layout.resolve_version(self.env_dir, "0.5.9"), "0.5.9")
        with self.assertRaises(LayoutError):
            bin_layout.resolve_version(self.env_dir, "0.5.8")

    def test_resolve_current_over_highest(self):
        """Without a version the current link is used even when a higher directory exists (copied in by hand)."""
        self._make("0.5.9")
        bin_layout.update_current(self.env_dir)
        self._make("0.5.10")
        self.assertEqual(bin_layout.resolve_version(self.env_dir), "0.5.9")

    def test_missing_link_falls_back_to_highest(self):
        """No current link (share without symlinks, set copied by hand): the highest version present."""
        self._make("0.5.9", "0.5.10")
        self.assertIsNone(bin_layout.current_version(self.env_dir))
        self.assertEqual(bin_layout.resolve_version(self.env_dir), "0.5.10")

    def test_broken_link_falls_back_to_highest(self):
        """A current link to a removed version is ignored: the highest version present."""
        self._make("0.5.9")
        os.symlink("0.5.10", os.path.join(self.env_dir, bin_layout.CURRENT_LINK))
        self.assertIsNone(bin_layout.current_version(self.env_dir))
        self.assertEqual(bin_layout.resolve_version(self.env_dir), "0.5.9")

    def test_all_envs(self):
        """all_envs lists (variant, env, dir) of every env directory under bin/<variant>/."""
        expected = []
        for firmware in bin_layout.VARIANTS:
            env = "env-x" if firmware == "full" else "env-" + firmware
            os.makedirs(os.path.join(self.tmp.name, "bin", firmware, env), exist_ok=True)
            expected.append((firmware, env))
        found = [(v, e) for v, e, _ in bin_layout.all_envs(self.tmp.name)]
        self.assertEqual(found, expected)


# platformio.ini of the temporary project of CustomPathTests: an env without the option, two hardware revisions of one board
# placed under its name (the second extends the first and overrides the path) and an env whose own directory also
# holds another env's path.
CUSTOM_INI = """[env:plain]
build_src_flags = -DX=1

[env:board-rev-a]
custom_bin_path = board/rev-a

[env:board-rev-b]
extends = env:board-rev-a
custom_bin_path = board/rev-b

[env:own]

[env:own-sub]
custom_bin_path = own/sub
"""


class CustomPathTests(unittest.TestCase):
    """custom_bin_path of an env's board.ini: the set directory below bin/<variant>/ instead of the env name."""

    def setUp(self):
        """Writes the temporary project's platformio.ini (CUSTOM_INI)."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self._ini(CUSTOM_INI)

    def tearDown(self):
        """Removes the temporary project."""
        self.tmp.cleanup()

    def _ini(self, text):
        """Replaces the temporary project's platformio.ini with `text`."""
        with open(os.path.join(self.root, "platformio.ini"), "w", encoding="utf-8") as f:
            f.write(text)

    def _dirs(self, *paths):
        """Creates the directories `paths` below bin/full/ of the temporary project."""
        for path in paths:
            os.makedirs(os.path.join(self.root, "bin", "full", *path.split("/")))

    def test_env_without_option_keeps_its_name(self):
        """An env without custom_bin_path (and an unknown env) uses its own name."""
        self.assertEqual(bin_layout.env_path(self.root, "plain"), "plain")
        self.assertEqual(bin_layout.env_path(self.root, "missing"), "missing")

    def test_option_names_the_directory(self):
        """custom_bin_path places the env's sets; an extending env overrides it."""
        self.assertEqual(bin_layout.env_path(self.root, "board-rev-a"), "board/rev-a")
        self.assertEqual(bin_layout.env_path(self.root, "board-rev-b"), "board/rev-b")

    def test_shared_path_refused(self):
        """An env that inherits another's path by `extends` without its own makes both share it: refused."""
        self._ini(CUSTOM_INI + "\n[env:inherit]\nextends = env:board-rev-a\n")
        self.assertEqual(bin_layout.env_path(self.root, "inherit"), "board/rev-a")
        with self.assertRaises(LayoutError):
            bin_layout.env_root(self.root, "inherit", "full")
        with self.assertRaises(LayoutError):
            bin_layout.env_root(self.root, "board-rev-a", "full")
        with self.assertRaises(LayoutError):
            bin_layout.all_envs(self.root)
        self.assertEqual(bin_layout.env_root(self.root, "plain", "full"),
                         os.path.join(self.root, "bin", "full", "plain"))

    def test_env_root_and_version_dir_use_the_path(self):
        """env_root and version_dir compose bin/<variant>/<custom_bin_path>[/<version>]."""
        self.assertEqual(bin_layout.env_root(self.root, "board-rev-b", "full"),
                         os.path.join(self.root, "bin", "full", "board", "rev-b"))
        self.assertEqual(bin_layout.version_dir(self.root, "board-rev-a", "1.2.3", "full"),
                         os.path.join(self.root, "bin", "full", "board", "rev-a", "1.2.3"))
        self.assertEqual(bin_layout.env_root(self.root, "plain", "full"),
                         os.path.join(self.root, "bin", "full", "plain"))

    def test_bad_paths_refused(self):
        """A path with an empty, dot, version, current or CURRENT.txt part, a space or a backslash is refused."""
        for bad in ("/abs", "a//b", "a/", "../x", "a/./b", "a/1.2.3", "a/current", "a/CURRENT.txt", "a b", "a\\b"):
            with self.subTest(path=bad):
                self._ini("[env:e]\ncustom_bin_path = %s\n" % bad)
                with self.assertRaises(LayoutError):
                    bin_layout.env_path(self.root, "e")
                with self.assertRaises(LayoutError):
                    bin_layout.env_root(self.root, "e", "full")

    def test_all_envs_lists_placed_envs_by_name(self):
        """all_envs names a placed directory by its env, leaves out the directory that only holds placed ones, keeps
        an env's own directory that also holds another env's path and every other directory."""
        self._dirs("board/rev-a", "board/rev-b", "plain", "old-env", "own/sub")
        found = [(v, e, os.path.relpath(d, self.root)) for v, e, d in bin_layout.all_envs(self.root)]
        full = os.path.join("bin", "full")
        self.assertEqual(found, [
            ("full", "board-rev-a", os.path.join(full, "board", "rev-a")),
            ("full", "board-rev-b", os.path.join(full, "board", "rev-b")),
            ("full", "old-env", os.path.join(full, "old-env")),
            ("full", "own", os.path.join(full, "own")),
            ("full", "own-sub", os.path.join(full, "own", "sub")),
            ("full", "plain", os.path.join(full, "plain")),
        ])

    def test_all_envs_skips_missing_placed_directory(self):
        """A placed env without its directory is not listed."""
        self._dirs("board/rev-a")
        found = [e for _, e, _ in bin_layout.all_envs(self.root)]
        self.assertEqual(found, ["board-rev-a"])


SHA_A = "a" * 40
SHA_B = "b" * 40


class CommitGuardTests(unittest.TestCase):
    def setUp(self):
        """Fresh temporary version directory."""
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        """Removes the temporary directory."""
        self.tmp.cleanup()

    def test_equal_commit_allows(self):
        """The same clean commit may overwrite its own set."""
        self.assertTrue(bin_layout.overwrite_allowed(SHA_A, SHA_A))

    def test_equal_dirty_commit_allows(self):
        """Both dirty on the same sha may overwrite."""
        self.assertTrue(bin_layout.overwrite_allowed(SHA_A + "-dirty", SHA_A + "-dirty"))

    def test_different_sha_refuses(self):
        """Another sha refuses."""
        self.assertFalse(bin_layout.overwrite_allowed(SHA_A, SHA_B))

    def test_dirty_vs_clean_refuses(self):
        """Dirty and clean of the same sha differ: refused both ways."""
        self.assertFalse(bin_layout.overwrite_allowed(SHA_A + "-dirty", SHA_A))
        self.assertFalse(bin_layout.overwrite_allowed(SHA_A, SHA_A + "-dirty"))

    def test_missing_file_allows(self):
        """A set without a commit record (before Z-855) may be overwritten."""
        self.assertTrue(bin_layout.overwrite_allowed(None, SHA_A))

    def test_empty_or_garbled_refuses(self):
        """An empty or garbled record refuses, also when it equals the new value."""
        self.assertFalse(bin_layout.overwrite_allowed("", SHA_A))
        self.assertFalse(bin_layout.overwrite_allowed("garbage", SHA_A))
        self.assertFalse(bin_layout.overwrite_allowed("garbage", "garbage"))

    def test_commit_file_round_trip(self):
        """write_commit then read_commit returns the record; no file reads as None; no temp file left."""
        self.assertIsNone(bin_layout.read_commit(self.tmp.name))
        bin_layout.write_commit(self.tmp.name, SHA_A + "-dirty")
        self.assertEqual(bin_layout.read_commit(self.tmp.name), SHA_A + "-dirty")
        self.assertEqual(os.listdir(self.tmp.name), ["commit"])

    def test_source_commit_of_project(self):
        """source_commit of this repository is a valid record."""
        self.assertTrue(bin_layout.overwrite_allowed(bin_layout.source_commit(ROOT), bin_layout.source_commit(ROOT)))

    def _repo(self):
        """A git repository in the temp dir with one committed source file; returns its path."""
        repo = os.path.join(self.tmp.name, "repo")
        os.makedirs(os.path.join(repo, "src"))
        with open(os.path.join(repo, "src", "a.cpp"), "w") as f:
            f.write("int a;\n")
        for args in (["init", "-q"], ["add", "src"],
                     ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "init"]):
            subprocess.run(["git", "-C", repo] + args, check=True, capture_output=True)
        return repo

    def _write(self, repo, rel, text):
        """Writes `text` into file `rel` of `repo`."""
        with open(os.path.join(repo, rel), "w") as f:
            f.write(text)

    def test_clean_tree_record_is_sha(self):
        """A clean tree records the bare sha."""
        self.assertRegex(bin_layout.source_commit(self._repo()), r"^[0-9a-f]{40}$")

    def test_same_dirty_state_allows(self):
        """The same uncommitted diff gives the same record, which may overwrite (R10-10)."""
        repo = self._repo()
        self._write(repo, "src/a.cpp", "int a = 1;\n")
        first = bin_layout.source_commit(repo)
        self.assertRegex(first, r"^[0-9a-f]{40}-dirty-[0-9a-f]{12}$")
        self.assertTrue(bin_layout.overwrite_allowed(first, bin_layout.source_commit(repo)))

    def test_other_dirty_state_refuses(self):
        """Another uncommitted diff on the same sha gives another record, refused (R10-10)."""
        repo = self._repo()
        self._write(repo, "src/a.cpp", "int a = 1;\n")
        first = bin_layout.source_commit(repo)
        self._write(repo, "src/a.cpp", "int a = 2;\n")
        self.assertFalse(bin_layout.overwrite_allowed(first, bin_layout.source_commit(repo)))

    def test_untracked_source_is_dirty(self):
        """A new untracked file under a source dir makes the tree dirty; one outside the source dirs does not."""
        repo = self._repo()
        clean = bin_layout.source_commit(repo)
        self._write(repo, "notes.txt", "x\n")
        self.assertEqual(bin_layout.source_commit(repo), clean)
        self._write(repo, "src/b.cpp", "int b;\n")
        dirty = bin_layout.source_commit(repo)
        self.assertEqual(dirty[:41], clean + "-")
        self.assertFalse(bin_layout.overwrite_allowed(clean, dirty))

    def test_bare_dirty_record_refuses_new(self):
        """A pre-0.10.6 bare "-dirty" record never equals a new dirty record."""
        self.assertFalse(bin_layout.overwrite_allowed(SHA_A + "-dirty", SHA_A + "-dirty-0123456789ab"))

    def test_source_commit_without_repo_raises(self):
        """A directory outside any repository raises LayoutError."""
        with self.assertRaises(LayoutError):
            bin_layout.source_commit(self.tmp.name)


class PlatformCommitTests(unittest.TestCase):
    """The record of the shared tree's commit in a version set and the overwrite rule with it."""

    def setUp(self):
        """Fresh temporary version directory."""
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        """Removes the temporary directory."""
        self.tmp.cleanup()

    def test_round_trip(self):
        """Written, then read back stripped; absent before the write; no temp file left."""
        self.assertIsNone(bin_layout.read_platform_commit(self.tmp.name))
        bin_layout.write_platform_commit(self.tmp.name, SHA_A)
        self.assertEqual(bin_layout.read_platform_commit(self.tmp.name), SHA_A)
        self.assertEqual(os.listdir(self.tmp.name), [bin_layout.PLATFORM_COMMIT_FILE])

    def test_empty_dir_may_be_written(self):
        """No record at all: allowed."""
        self.assertIsNone(bin_layout.overwrite_problem(self.tmp.name, SHA_A, SHA_B))

    def test_set_without_a_platform_record_has_only_the_commit_rule(self):
        """A set of the same commit from before the record: allowed."""
        bin_layout.write_commit(self.tmp.name, SHA_A)
        self.assertIsNone(bin_layout.overwrite_problem(self.tmp.name, SHA_A, SHA_B))

    def test_same_records_allow(self):
        """Own commit and own platform commit: allowed."""
        bin_layout.write_commit(self.tmp.name, SHA_A)
        bin_layout.write_platform_commit(self.tmp.name, SHA_B)
        self.assertIsNone(bin_layout.overwrite_problem(self.tmp.name, SHA_A, SHA_B))

    def test_other_platform_commit_refuses(self):
        """Same product commit, another tree commit: the exact refusal."""
        bin_layout.write_commit(self.tmp.name, SHA_A)
        bin_layout.write_platform_commit(self.tmp.name, SHA_B)
        self.assertEqual(bin_layout.overwrite_problem(self.tmp.name, SHA_A, SHA_A),
                         "%s holds images of platform %s, this build has %s; bump the version or remove the dir"
                         % (self.tmp.name, SHA_B, SHA_A))

    def test_other_commit_refuses(self):
        """Another product commit: the exact refusal, before the tree's record is read."""
        bin_layout.write_commit(self.tmp.name, SHA_A)
        self.assertEqual(bin_layout.overwrite_problem(self.tmp.name, SHA_B, SHA_A),
                         "%s holds images of %s, this build is %s; bump the version or remove the dir"
                         % (self.tmp.name, SHA_A, SHA_B))

    def test_platform_commit_of_this_tree(self):
        """40 hex digits of the tree holding the script."""
        self.assertRegex(bin_layout.platform_commit(), r"^[0-9a-f]{40}$")

    def test_platform_commit_outside_a_repository(self):
        """A directory without git: LayoutError."""
        with self.assertRaises(LayoutError):
            bin_layout.platform_commit(self.tmp.name)


class RetentionTests(unittest.TestCase):
    """Build output retention: 3 newest plain versions, current and keep.txt entries stay; nothing else touched."""

    def setUp(self):
        """Fresh empty env directory per test."""
        self._tmp = tempfile.TemporaryDirectory()
        self.env_dir = self._tmp.name

    def tearDown(self):
        """Removes the temporary env directory."""
        self._tmp.cleanup()

    def _make(self, *names):
        """Creates version directories `names` in the env directory."""
        for n in names:
            os.makedirs(os.path.join(self.env_dir, n))

    def _left(self):
        """Entries left in the env directory, sorted."""
        return sorted(os.listdir(self.env_dir))

    def test_zero_versions(self):
        """No version: nothing to remove."""
        self.assertEqual(bin_layout.versions_to_remove([], None, set()), [])

    def test_three_versions_kept(self):
        """Exactly KEEP_VERSIONS versions: none removed."""
        self.assertEqual(bin_layout.versions_to_remove(["1.0.0", "1.0.1", "1.0.2"], None, set()), [])

    def test_four_versions_oldest_removed(self):
        """One above the limit: only the oldest goes."""
        self.assertEqual(bin_layout.versions_to_remove(["1.0.3", "1.0.0", "1.0.1", "1.0.2"], None, set()),
                         ["1.0.0"])

    def test_numeric_order(self):
        """0.9.9 < 0.10.0 < 1.2.0 < 1.10.0: the numerically oldest goes, not the textually first."""
        self.assertEqual(bin_layout.versions_to_remove(["1.10.0", "0.10.0", "1.2.0", "0.9.9"], None, set()),
                         ["0.9.9"])

    def test_current_older_kept(self):
        """A current version older than the 3 newest stays."""
        names = ["0.1.0", "0.2.0", "0.3.0", "0.4.0", "0.5.0"]
        self.assertEqual(bin_layout.versions_to_remove(names, "0.1.0", set()), ["0.2.0"])

    def test_protected_kept(self):
        """Versions in the protected set (keep.txt) stay."""
        names = ["0.1.0", "0.2.0", "0.3.0", "0.4.0", "0.5.0"]
        self.assertEqual(bin_layout.versions_to_remove(names, None, {"0.2.0"}), ["0.1.0"])

    def test_non_version_names_untouched(self):
        """current, CURRENT.txt, keep.txt, suffixed and test names are never candidates."""
        names = ["current", "CURRENT.txt", "keep.txt", "0.0.1-rc1", "0.0.1-dirty", "test", "1.0.0", "1.0.1",
                 "1.0.2", "1.0.3"]
        self.assertEqual(bin_layout.versions_to_remove(names, None, set()), ["1.0.0"])

    def test_read_keep(self):
        """keep.txt: one version per line, comments and blank lines ignored; missing file is empty."""
        self.assertEqual(bin_layout.read_keep(self.env_dir), set())
        with open(os.path.join(self.env_dir, bin_layout.KEEP_FILE), "w", encoding="utf-8") as f:
            f.write("# on the house board\n0.2.0  # kitchen\n\n0.3.0\n")
        self.assertEqual(bin_layout.read_keep(self.env_dir), {"0.2.0", "0.3.0"})

    def test_prune_removes_and_keeps(self):
        """prune() removes old dirs, keeps current, keep.txt entries, the 3 newest and other files."""
        self._make("0.1.0", "0.2.0", "0.3.0", "0.4.0", "0.5.0", "0.6.0", "0.0.9-rc1", "scratch")
        with open(os.path.join(self.env_dir, bin_layout.KEEP_FILE), "w", encoding="utf-8") as f:
            f.write("0.2.0\n")
        os.symlink("0.1.0", os.path.join(self.env_dir, bin_layout.CURRENT_LINK))
        removed, warnings = bin_layout.prune(self.env_dir, environ={})
        self.assertEqual(removed, [os.path.join(self.env_dir, "0.3.0")])
        self.assertEqual(warnings, [])
        self.assertEqual(self._left(), ["0.0.9-rc1", "0.1.0", "0.2.0", "0.4.0", "0.5.0", "0.6.0", "current",
                                        "keep.txt", "scratch"])

    def test_keep_all_override(self):
        """PLATFORM_BIN_KEEP_ALL=1 skips the removal; other values do not."""
        self._make("0.1.0", "0.2.0", "0.3.0", "0.4.0")
        self.assertEqual(bin_layout.prune(self.env_dir, environ={bin_layout.KEEP_ALL_ENV: "1"}), ([], []))
        self.assertEqual(len(self._left()), 4)
        self.assertFalse(bin_layout.keep_all({bin_layout.KEEP_ALL_ENV: "0"}))
        removed, _ = bin_layout.prune(self.env_dir, environ={bin_layout.KEEP_ALL_ENV: "0"})
        self.assertEqual(removed, [os.path.join(self.env_dir, "0.1.0")])

    def test_removal_failure_is_warning(self):
        """A directory that cannot be removed gives a warning, no exception, and stays."""
        self._make("0.1.0", "0.2.0", "0.3.0", "0.4.0")
        real = bin_layout.shutil.rmtree

        def failing(path, *args, **kwargs):
            """Stands in for rmtree and always fails."""
            raise PermissionError(13, "denied", path)

        bin_layout.shutil.rmtree = failing
        try:
            removed, warnings = bin_layout.prune(self.env_dir, environ={})
        finally:
            bin_layout.shutil.rmtree = real
        self.assertEqual(removed, [])
        self.assertEqual(len(warnings), 1)
        self.assertIn("0.1.0 not removed", warnings[0])
        self.assertIn("0.1.0", self._left())

    def test_missing_env_dir(self):
        """A missing env directory: nothing removed, no warning."""
        self.assertEqual(bin_layout.prune(os.path.join(self.env_dir, "none"), environ={}), ([], []))


class ElfArchiveTests(unittest.TestCase):
    """The ELF archive: bin/elf/<set path below bin/>/ gets firmware.elf and commit; another commit's ELF stays."""

    SHA_A = "a" * 40
    SHA_B = "b" * 40

    def setUp(self):
        """Fresh project root with one version set bin/full/env1/rev-b/1.2.3 holding an ELF and its commit."""
        self._tmp = tempfile.TemporaryDirectory()
        self.root = self._tmp.name
        self.out_dir = os.path.join(self.root, "bin", "full", "env1", "rev-b", "1.2.3")
        os.makedirs(self.out_dir)
        self._set(b"elf-a", self.SHA_A)

    def tearDown(self):
        """Removes the temporary project root."""
        self._tmp.cleanup()

    def _set(self, content, sha):
        """Writes the set's firmware.elf with `content` and its commit `sha`."""
        with open(os.path.join(self.out_dir, "firmware.elf"), "wb") as f:
            f.write(content)
        bin_layout.write_commit(self.out_dir, sha)

    def _archived(self):
        """(ELF bytes, commit) in the archive directory of the set."""
        dst = bin_layout.elf_archive_dir(self.root, self.out_dir)
        with open(os.path.join(dst, "firmware.elf"), "rb") as f:
            return f.read(), bin_layout.read_commit(dst)

    def test_archive_path_mirrors_the_set(self):
        """The archive of bin/full/env1/rev-b/1.2.3 is bin/elf/full/env1/rev-b/1.2.3."""
        self.assertEqual(bin_layout.elf_archive_dir(self.root, self.out_dir),
                         os.path.join(self.root, "bin", "elf", "full", "env1", "rev-b", "1.2.3"))

    def test_copies_elf_and_commit(self):
        """A first archive copies the ELF and the commit and gives no warning."""
        dst, warning = bin_layout.archive_elf(self.root, self.out_dir)
        self.assertIsNone(warning)
        self.assertEqual(dst, bin_layout.elf_archive_dir(self.root, self.out_dir))
        self.assertEqual(self._archived(), (b"elf-a", self.SHA_A))

    def test_same_commit_rebuild_overwrites(self):
        """A rebuild of the same commit replaces the archived ELF."""
        bin_layout.archive_elf(self.root, self.out_dir)
        self._set(b"elf-a2", self.SHA_A)
        self.assertIsNone(bin_layout.archive_elf(self.root, self.out_dir)[1])
        self.assertEqual(self._archived(), (b"elf-a2", self.SHA_A))

    def test_other_commit_keeps_the_first_elf(self):
        """A set of another commit under the same version leaves the archived ELF and warns."""
        bin_layout.archive_elf(self.root, self.out_dir)
        self._set(b"elf-b", self.SHA_B)
        dst, warning = bin_layout.archive_elf(self.root, self.out_dir)
        self.assertIsNone(dst)
        self.assertIn(self.SHA_A, warning)
        self.assertEqual(self._archived(), (b"elf-a", self.SHA_A))

    def test_missing_elf_warns(self):
        """A set without firmware.elf archives nothing and warns."""
        os.remove(os.path.join(self.out_dir, "firmware.elf"))
        dst, warning = bin_layout.archive_elf(self.root, self.out_dir)
        self.assertIsNone(dst)
        self.assertIn("missing", warning)
        self.assertFalse(os.path.exists(bin_layout.elf_archive_dir(self.root, self.out_dir)))

    def test_retention_leaves_the_archive(self):
        """Pruning the env directory removes old sets, never their archived ELF."""
        bin_layout.archive_elf(self.root, self.out_dir)
        env_dir = os.path.dirname(self.out_dir)
        for v in ("1.2.4", "1.2.5", "1.2.6"):
            os.makedirs(os.path.join(env_dir, v))
        removed, _ = bin_layout.prune(env_dir, environ={})
        self.assertEqual(removed, [self.out_dir])
        self.assertEqual(self._archived(), (b"elf-a", self.SHA_A))


if __name__ == "__main__":
    unittest.main()
