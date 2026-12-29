#!/usr/bin/env python3
"""Exercise tools/release_macs.py and the decoupled Macs workflows without contacting GitHub."""

import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import release_macs


def digest_bytes(data):
    return hashlib.sha256(data).hexdigest()


class FakeGitHub:
    def __init__(self, *, tag="v0.24.2", published_after=0, sha="a" * 40, notes="Release notes.\n",
                 files=None, history=None, corrupt=None):
        self.tag = tag
        self.published_after = published_after
        self.release_calls = 0
        self.sha = sha
        self.notes = notes
        self.files = dict(files or {})
        self.blobs = {}
        self.history = list(history or [])
        self.corrupt = set(corrupt or ())
        self.uploads = []
        self.note_writes = []

    def seed_file(self, name, data):
        self.blobs[name] = data
        self.files[name] = {"sha256": digest_bytes(data), "size": len(data)}

    def release(self, tag):
        assert tag == self.tag
        self.release_calls += 1
        if self.release_calls <= self.published_after:
            return None
        return {"notes": self.notes, "files": {k: dict(v) for k, v in self.files.items()}}

    def releases(self):
        return list(self.history)

    def commit(self, tag):
        assert tag == self.tag
        return self.sha

    def read(self, tag, name):
        assert tag == self.tag
        return self.blobs[name].decode("utf-8")

    def upload(self, tag, paths):
        assert tag == self.tag
        names = []
        for p in paths:
            name = os.path.basename(p)
            data = Path(p).read_bytes()
            names.append(name)
            self.blobs[name] = data
            sha = "0" * 64 if name in self.corrupt else digest_bytes(data)
            self.files[name] = {"sha256": sha, "size": len(data)}
        self.uploads.append(names)

    def write_notes(self, tag, text):
        assert tag == self.tag
        self.notes = text
        self.note_writes.append(text)


class ReleaseMacsTests(unittest.TestCase):
    def make_dist(self, tag="v0.24.2", files=None):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        dist = Path(tmp.name)
        for name, data in (files or {}).items():
            (dist / name).write_bytes(data)
        return dist

    def test_adds_both_mac_files_updates_sums_and_clears_notice(self):
        tag = "v0.24.2"
        dmg, z = "Open-Work-Work-0.24.2-macos-arm64.dmg", "open-work-work-0.24.2-macos-arm64.zip"
        ipa = "Open-Work-Work-0.24.2-ipad-arm64.ipa"
        gh = FakeGitHub(
            tag=tag,
            notes=release_macs.with_note("# Open Work Work 0.24.2\n", release_macs.note(tag, {dmg, z, ipa}, "v0.24.1")),
        )
        linux = b"linux-appimage"
        gh.seed_file("Open-Work-Work-0.24.2-x86_64.AppImage", linux)
        gh.seed_file(
            release_macs.SUMS,
            f"{digest_bytes(linux)}  Open-Work-Work-0.24.2-x86_64.AppImage\n".encode("utf-8"),
        )
        dist = self.make_dist(tag, {dmg: b"dmg-bytes", z: b"zip-bytes", ipa: b"ipa-bytes"})

        missing = release_macs.add(gh, tag, str(dist), built="a" * 40, sleep=lambda _: None)

        self.assertEqual(missing, set())
        self.assertEqual(gh.uploads[0], [dmg, z, ipa])
        self.assertEqual(gh.uploads[1], [release_macs.SUMS])
        sums = release_macs.read_sums(gh.read(tag, release_macs.SUMS))
        self.assertEqual(sums["Open-Work-Work-0.24.2-x86_64.AppImage"], digest_bytes(linux))
        self.assertEqual(sums[dmg], digest_bytes(b"dmg-bytes"))
        self.assertEqual(sums[z], digest_bytes(b"zip-bytes"))
        self.assertEqual(sums[ipa], digest_bytes(b"ipa-bytes"))
        self.assertEqual(gh.notes, "# Open Work Work 0.24.2\n")

    def test_waits_for_published_release_and_stops_on_timeout(self):
        tag = "v0.24.2"
        dmg, z = "Open-Work-Work-0.24.2-macos-arm64.dmg", "open-work-work-0.24.2-macos-arm64.zip"
        ipa = "Open-Work-Work-0.24.2-ipad-arm64.ipa"
        gh = FakeGitHub(tag=tag, published_after=2)
        dist = self.make_dist(tag, {dmg: b"dmg", z: b"zip", ipa: b"ipa"})
        sleeps = []

        missing = release_macs.add(gh, tag, str(dist), built="a" * 40, wait=120, sleep=sleeps.append)

        self.assertEqual(missing, set())
        self.assertEqual(sleeps, [release_macs.LOOK, release_macs.LOOK])

        never = FakeGitHub(tag=tag, published_after=99)
        with self.assertRaisesRegex(SystemExit, "not published after"):
            release_macs.add(never, tag, str(dist), wait=release_macs.LOOK, sleep=lambda _: None)

    def test_refuses_moved_tag_or_corrupt_upload(self):
        tag = "v0.24.2"
        dmg, z = "Open-Work-Work-0.24.2-macos-arm64.dmg", "open-work-work-0.24.2-macos-arm64.zip"
        ipa = "Open-Work-Work-0.24.2-ipad-arm64.ipa"
        dist = self.make_dist(tag, {dmg: b"dmg", z: b"zip", ipa: b"ipa"})

        moved = FakeGitHub(tag=tag, sha="b" * 40)
        with self.assertRaisesRegex(SystemExit, "tag has moved"):
            release_macs.add(moved, tag, str(dist), built="a" * 40, sleep=lambda _: None)
        self.assertEqual(moved.uploads, [])

        corrupt = FakeGitHub(tag=tag, corrupt={dmg})
        with self.assertRaisesRegex(SystemExit, "did not arrive whole"):
            release_macs.add(corrupt, tag, str(dist), built="a" * 40, sleep=lambda _: None)

    def test_partial_arrival_keeps_notice_and_rerun_is_idempotent(self):
        tag = "v0.24.2"
        dmg, z = "Open-Work-Work-0.24.2-macos-arm64.dmg", "open-work-work-0.24.2-macos-arm64.zip"
        ipa = "Open-Work-Work-0.24.2-ipad-arm64.ipa"
        history = [
            ("v0.24.1", {
                "Open-Work-Work-0.24.1-macos-arm64.dmg",
                "open-work-work-0.24.1-macos-arm64.zip",
                "Open-Work-Work-0.24.1-ipad-arm64.ipa",
            }),
            ("v0.24.0", {"Open-Work-Work-0.24.0-macos-arm64.dmg"}),
        ]
        gh = FakeGitHub(tag=tag, notes="Body.\n", history=history)
        dist = self.make_dist(tag, {dmg: b"dmg"})

        missing = release_macs.add(gh, tag, str(dist), sleep=lambda _: None)
        self.assertEqual(missing, {z, ipa})
        self.assertIn(release_macs.START, gh.notes)
        self.assertIn("releases/tag/v0.24.1", gh.notes)

        # Second run with the remaining files finishes cleanly without re-uploading the DMG.
        (dist / z).write_bytes(b"zip")
        (dist / ipa).write_bytes(b"ipa")
        missing = release_macs.add(gh, tag, str(dist), sleep=lambda _: None)
        self.assertEqual(missing, set())
        self.assertEqual(gh.uploads[2], [z, ipa])
        self.assertEqual(gh.notes, "Body.\n")

        # Third run is a no-op.
        writes_before = len(gh.uploads), len(gh.note_writes)
        self.assertEqual(release_macs.add(gh, tag, str(dist), sleep=lambda _: None), set())
        self.assertEqual((len(gh.uploads), len(gh.note_writes)), writes_before)

    def test_last_with_macs_picks_newest_complete_older_release(self):
        gh = FakeGitHub(history=[
            ("v0.24.2", {"Open-Work-Work-0.24.2-x86_64.AppImage"}),
            ("v0.24.1", {"Open-Work-Work-0.24.1-macos-arm64.dmg"}),
            ("v0.24.0", {
                "Open-Work-Work-0.24.0-macos-arm64.dmg",
                "open-work-work-0.24.0-macos-arm64.zip",
                "Open-Work-Work-0.24.0-ipad-arm64.ipa",
            }),
            ("v0.23.0", {
                "Open-Work-Work-0.23.0-macos-arm64.dmg",
                "open-work-work-0.23.0-macos-arm64.zip",
                "Open-Work-Work-0.23.0-ipad-arm64.ipa",
            }),
        ])
        self.assertEqual(release_macs.last_with_macs(gh, "v0.24.2"), "v0.24.0")

    def test_workflows_wire_macs_retry_and_release_note(self):
        macs = (ROOT / ".github/workflows/macs.yml").read_text(encoding="utf-8")
        again = (ROOT / ".github/workflows/macs-again.yml").read_text(encoding="utf-8")
        release = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        self.assertIn("tools/release_macs.py add", macs)
        self.assertIn("queue: max", macs)
        self.assertIn("workflows: [Macs]", again)
        self.assertIn("gh run rerun", again)
        self.assertIn("tools/release_macs.py note", release)
        self.assertNotIn("macos-arm64.dmg", release)


if __name__ == "__main__":
    unittest.main()
