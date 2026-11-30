#!/usr/bin/env python3
# Tests of the startupPortal switch rule of features_base.py (startup_portal_errors, used by check_targets.py;
# op. 2026-11-02: a public image has the registration off and its code not compiled in).
# Run: python3 scripts/build/test_startup_portal_switch.py

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import features_base  # noqa: E402


class StartupPortalSwitchTest(unittest.TestCase):
    """One requirement per test."""

    def test_base_table_passes_without_flag(self):
        """The shared table with no env setting the flag has no error."""
        self.assertEqual(features_base.startup_portal_errors(features_base.BASE_FEATURES, {"a": "-DX=1"}), [])

    def test_flag_on_in_ini_rejected(self):
        """An env that sets the flag to 1 is rejected by name."""
        errors = features_base.startup_portal_errors(features_base.BASE_FEATURES,
                                                     {"a": "-DX=1", "b": "-DPLATFORM_STARTUP_PORTAL=1"})
        self.assertEqual(len(errors), 1)
        self.assertTrue(errors[0].startswith("b: sets -DPLATFORM_STARTUP_PORTAL in a tracked ini file"))

    def test_flag_without_value_rejected(self):
        """A bare -D of the flag (value 1 for the compiler) is rejected."""
        self.assertEqual(len(features_base.startup_portal_errors(features_base.BASE_FEATURES,
                                                                 {"b": "-DPLATFORM_STARTUP_PORTAL\n-DX=1"})), 1)

    def test_flag_zero_allowed(self):
        """An explicit 0 keeps the registration off and passes."""
        self.assertEqual(features_base.startup_portal_errors(features_base.BASE_FEATURES,
                                                             {"b": "-DPLATFORM_STARTUP_PORTAL=0"}), [])

    def test_entry_missing_rejected(self):
        """A table without the entry fails."""
        self.assertEqual(features_base.startup_portal_errors({}, {}),
                         ["features.py: entry startup_portal must require exactly build.PLATFORM_STARTUP_PORTAL"])

    def test_entry_wrong_requires_rejected(self):
        """An entry that requires anything else fails."""
        table = {"startup_portal": {"requires": ["wifi"], "dirs": [], "libs": [], "planned": set()}}
        self.assertEqual(len(features_base.startup_portal_errors(table, {})), 1)

    def test_entry_off_without_flag(self):
        """The entry is off (its sources left out) when the flags do not set the macro, on when they do."""
        entry = features_base.BASE_FEATURES["startup_portal"]
        self.assertFalse(features_base.active(entry, {"build.PLATFORM_STARTUP_PORTAL": False}))
        self.assertTrue(features_base.active(entry, {"build.PLATFORM_STARTUP_PORTAL": True}))
        dirs, libs = features_base.excluded({}, {"startup_portal": entry})
        self.assertEqual(dirs, sorted(entry["dirs"]))
        self.assertEqual(libs, [])


if __name__ == "__main__":
    unittest.main()
