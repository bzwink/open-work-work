#!/usr/bin/env python3
"""tools/ipad/bundle.py EOS bundling regressions; no Xcode or real SDK required."""

import importlib.util
from pathlib import Path
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("ipad_bundle", ROOT / "tools/ipad/bundle.py")
bundle = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bundle)


class IPadEOSBundleTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.repo = self.root / "repo"
        self.target = self.root / "Warcraft3.app"
        self.eos_fw = self.root / "EOSSDK.framework"
        self.repo.mkdir()
        (self.repo / "EULA.txt").write_text("eula fixture")
        (self.target / "Frameworks").mkdir(parents=True)
        (self.target / "share/warcraft-3").mkdir(parents=True)
        (self.eos_fw / "Headers").mkdir(parents=True)
        (self.eos_fw / "Modules").mkdir(parents=True)
        (self.eos_fw / "EOSSDK").write_bytes(b"macho fixture")
        (self.eos_fw / "Info.plist").write_text("<plist/>")
        (self.eos_fw / "PrivacyInfo.xcprivacy").write_text("<plist/>")
        (self.eos_fw / "Headers/eos_sdk.h").write_text("header")
        (self.eos_fw / "Modules/module.modulemap").write_text("module")
        self.notice = self.root / "ThirdPartySoftwareNotice.txt"
        self.notice.write_text("notice fixture")
        self.config = self.root / "eos.cfg"
        self.config.write_text("OWW_EOS_PRODUCT_ID=fixture\n")

    def test_eos_bundle_embeds_framework_without_headers_plus_config_and_licenses(self):
        bundle.bundle_eos(self.repo, self.target, self.eos_fw, self.config, self.notice)
        fw = self.target / "Frameworks/EOSSDK.framework"
        self.assertEqual((fw / "EOSSDK").read_bytes(), b"macho fixture")
        self.assertEqual((fw / "Info.plist").read_text(), "<plist/>")
        self.assertEqual((fw / "PrivacyInfo.xcprivacy").read_text(), "<plist/>")
        self.assertFalse((fw / "Headers").exists())
        self.assertFalse((fw / "Modules").exists())
        self.assertEqual((self.target / "share/warcraft-3/eos.cfg").read_text(), "OWW_EOS_PRODUCT_ID=fixture\n")
        self.assertEqual((self.target / "licenses/EULA.txt").read_text(), "eula fixture")
        self.assertEqual((self.target / "licenses/EOS/ThirdPartySoftwareNotice.txt").read_text(), "notice fixture")

    def test_eos_bundle_refuses_missing_notice_eula_or_config(self):
        with self.assertRaisesRegex(SystemExit, "ThirdPartySoftwareNotice"):
            bundle.bundle_eos(self.repo, self.target, self.eos_fw, self.config, self.root / "missing.txt")
        (self.repo / "EULA.txt").unlink()
        with self.assertRaisesRegex(SystemExit, "EULA"):
            bundle.bundle_eos(self.repo, self.target, self.eos_fw, self.config, self.notice)
        (self.repo / "EULA.txt").write_text("eula")
        with self.assertRaisesRegex(SystemExit, "EOS config"):
            bundle.bundle_eos(self.repo, self.target, self.eos_fw, self.root / "missing.cfg", self.notice)

    def test_sdk_free_bundle_refuses_leaked_config_or_framework(self):
        bundle.bundle_eos(self.repo, self.target)
        self.assertFalse((self.target / "licenses").exists())
        (self.target / "share/warcraft-3/eos.cfg").write_text("secret")
        with self.assertRaisesRegex(SystemExit, "SDK-free"):
            bundle.bundle_eos(self.repo, self.target)

    def test_framework_plist_uses_version_argument(self):
        plist = bundle.framework_plist("shared", "com.openwarcraft3.warcraft3", "16.0", "0.25.0")
        self.assertEqual(plist["CFBundleShortVersionString"], "0.25.0")
        self.assertEqual(plist["CFBundleVersion"], "0.25.0")
        default_plist = bundle.framework_plist("shared", "com.openwarcraft3.warcraft3", "16.0")
        self.assertEqual(default_plist["CFBundleShortVersionString"], "1.0")
        self.assertEqual(default_plist["CFBundleVersion"], "1")


if __name__ == "__main__":
    unittest.main()
