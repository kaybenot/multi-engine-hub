#!/usr/bin/env python3
"""Tests of release.py (python3 scripts/release/test_release.py). Run by CI."""
import os
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release  # noqa: E402


class Versions(unittest.TestCase):
    def test_bump(self):
        self.assertEqual(release.bump("0.3.0", "minor"), "0.4.0")
        self.assertEqual(release.bump("0.3.1", "patch"), "0.3.2")
        self.assertEqual(release.bump("0.3.1", "major"), "1.0.0")
        self.assertRaises(ValueError, release.bump, "0.3", "minor")

    def test_bump_level(self):
        self.assertEqual(release.bump_level([]), "minor")
        self.assertEqual(release.bump_level(["bug", "release:patch"]), "patch")
        self.assertEqual(release.bump_level(["release:patch", "release:major"]), "major")

    def test_version_pattern(self):
        self.assertEqual(release.cmake_version("project(MultiEngineHub VERSION 1.2.3 LANGUAGES C CXX)"), "1.2.3")
        self.assertRaises(SystemExit, release.cmake_version, "project(MultiEngine VERSION 1.2.3)")
        release.parse_version(release.cmake_version())  # the repository's own

    def test_changelog_has_the_current_version(self):
        text = release.CHANGELOG.read_text(encoding="utf-8")
        self.assertIsNotNone(release.read_section(text, release.cmake_version()))


class Changelog(unittest.TestCase):
    INTRO = "# Changelog\n\nIntro.\n\n"
    OLD = "## [0.3.0] - 2026-12-21\n\n- First.\n"

    def test_insert_above_newest(self):
        section = release.changelog_section("0.4.0", "2027-01-02", [{"title": " Faster start ", "number": 7}])
        text = release.insert_section(self.INTRO + self.OLD, section)
        self.assertEqual(text, self.INTRO + "## [0.4.0] - 2027-01-02\n\n- Faster start (#7)\n\n" + self.OLD)
        self.assertEqual(release.read_section(text, "0.4.0"), "- Faster start (#7)")
        self.assertEqual(release.read_section(text, "0.3.0"), "- First.")
        self.assertIsNone(release.read_section(text, "0.2.0"))

    def test_insert_into_empty(self):
        text = release.insert_section("# Changelog\n", release.changelog_section("0.4.0", "2027-01-02", []))
        self.assertIn("## [0.4.0] - 2027-01-02\n\n- Maintenance release.\n", text)


class GitHubUrls(unittest.TestCase):
    def test_urls(self):
        env = {"GITHUB_TOKEN": "t", "GITHUB_REPOSITORY": "o/r", "GITHUB_API_URL": "https://api.github.com"}
        with mock.patch.dict(os.environ, env):
            gh = release.GitHub()
        self.assertEqual(gh.url(""), "https://api.github.com/repos/o/r")
        self.assertEqual(gh.url("pulls"), "https://api.github.com/repos/o/r/pulls")


if __name__ == "__main__":
    unittest.main()
