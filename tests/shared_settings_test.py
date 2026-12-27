#!/usr/bin/env python3
"""Regression checks for the shared GUI/TUI startup configuration contract.

These source-level checks supplement serialization tests: neither frontend may
reapply the legacy settings store after shared initialization.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SharedSettingsStartupTest(unittest.TestCase):
    def test_legacy_load_precedes_shared_store(self):
        source = (ROOT / 'src/util.c').read_text()
        start = source.index('void vs_init(')
        body = source[start:]
        legacy = re.search(r'\bvs_load_config\s*\(', body)
        shared = re.search(r'\bvs_global_config_load\s*\(', body)
        self.assertIsNotNone(legacy, 'legacy migration defaults must still load')
        self.assertIsNotNone(shared, 'shared preferences must load at startup')
        self.assertLess(legacy.start(), shared.start(),
                        'shared GUI/TUI preferences must override legacy defaults')

    def test_gui_does_not_reload_legacy_store(self):
        source = (ROOT / 'src/gui.c').read_text()
        # Strip comments so explanations of the old bug do not count as calls.
        source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
        self.assertNotRegex(source, r'\bvs_load_config\s*\(',
                            'GUI must use the same initialized preferences as TUI')

    def test_tui_only_reloads_explicit_config(self):
        source = (ROOT / 'src/tui.c').read_text()
        source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
        self.assertNotRegex(source, r'\bvs_load_config\s*\(\s*&c\s*,\s*NULL\s*\)',
                            'TUI must not overwrite shared preferences with legacy defaults')
        self.assertRegex(source,
                         r'if\s*\(config_path\)\s*vs_load_config\s*\(\s*&c\s*,\s*config_path\s*\)',
                         'preserve explicit command-line config handling')


if __name__ == '__main__':
    unittest.main()
