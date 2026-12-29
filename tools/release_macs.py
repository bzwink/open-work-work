#!/usr/bin/env python3
"""Release files that only a Mac builds, added to a GitHub release once they are
built (.github/workflows/macs.yml). GitHub's hosted macOS arm64 runners are often
unavailable for hours and drop jobs before their first step, so Release publishes
without them. Until they arrive, the top of the release page notes that the macOS
app is still being built and links the last release that has it.

    python3 tools/release_macs.py note vX.Y.Z notes.md   # prepend the pending-Mac notice
    python3 tools/release_macs.py add vX.Y.Z dist        # upload missing Mac files, update SHA256SUMS.txt & notes

`add` waits until the release is published, uploads whichever Mac files it lacks,
verifies GitHub's recorded SHA-256 digests against the local files, brings
SHA256SUMS.txt in step, and removes the pending notice once every Mac file is
present. With BUILT set to the commit SHA the files were built from, it refuses
to upload if the tag has moved since.
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import time

REPO = "saschb2b/open-work-work"
SUMS = "SHA256SUMS.txt"
START, END = "<!-- macs -->", "<!-- /macs -->"
WAIT = 90 * 60  # Release takes ~10 min, a rerun up to 90 min
LOOK = 30


def version_key(version):
    return tuple(int(part) for part in version.split("."))


def mac_files(tag):
    """Map each Apple release filename for tag vX.Y.Z to its human label."""
    v = tag[1:]
    return {
        f"Open-Work-Work-{v}-macos-arm64.dmg": "the macOS app",
        f"open-work-work-{v}-macos-arm64.zip": "the macOS app",
        f"Open-Work-Work-{v}-ipad-arm64.ipa": "the iPad app",
    }


class Failed(Exception):
    """GitHub did not complete a request after retries."""


def gh(*args):
    for pause in (5, 30, 0):
        out = subprocess.run(["gh", *args], capture_output=True, text=True, encoding="utf-8")
        if out.returncode == 0:
            return out.stdout
        if "not found" in out.stderr or not pause:
            break
        time.sleep(pause)
    raise Failed(f"gh {' '.join(args[:3])}: {out.stderr.strip()}")


class GitHub:
    """Thin gh wrapper, injectable in tests."""

    def release(self, tag):
        """Return published release body and uploaded asset digests/sizes, or None if absent/draft."""
        try:
            data = json.loads(gh("release", "view", tag, "--repo", REPO, "--json", "isDraft,body,assets"))
        except Failed as exc:
            if "release not found" in str(exc):
                return None
            raise
        if data["isDraft"]:
            return None
        return {
            "notes": data["body"],
            "files": {
                asset["name"]: {
                    "sha256": (asset.get("digest") or "").removeprefix("sha256:"),
                    "size": asset["size"],
                }
                for asset in data["assets"]
                if asset["state"] == "uploaded"
            },
        }

    def releases(self):
        """Newest published non-prerelease releases as (tag, set_of_asset_names)."""
        found = json.loads(gh("api", f"repos/{REPO}/releases?per_page=30"))
        return [
            (r["tag_name"], {a["name"] for a in r["assets"]})
            for r in found
            if not r["draft"] and not r["prerelease"]
        ]

    def commit(self, tag):
        return gh("api", f"repos/{REPO}/commits/refs/tags/{tag}", "--jq", ".sha").strip()

    def read(self, tag, name):
        return gh("release", "download", tag, "--repo", REPO, "--pattern", name, "--output", "-")

    def upload(self, tag, paths):
        gh("release", "upload", tag, *paths, "--repo", REPO, "--clobber")

    def write_notes(self, tag, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "NOTES.md")
            with open(path, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(text)
            gh("release", "edit", tag, "--repo", REPO, "--notes-file", path)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for block in iter(lambda: fh.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_sums(text):
    """Parse SHA256SUMS.txt into filename -> sha256."""
    return {m.group(2): m.group(1) for m in re.finditer(r"^([0-9a-f]{64}) [ *](\S.*)$", text, re.M)}


def last_with_macs(github, tag):
    """Newest published release before tag that has all its Mac files, or None."""
    candidates = [
        (other, files)
        for other, files in github.releases()
        if re.fullmatch(r"v\d+\.\d+\.\d+", other) and version_key(other[1:]) < version_key(tag[1:])
    ]
    candidates.sort(key=lambda item: version_key(item[0][1:]), reverse=True)
    for other, files in candidates:
        if set(mac_files(other)) <= files:
            return other
    return None


def note(tag, missing, last=None):
    """Banner placed at the top of the release notes while Mac files are missing; '' when complete."""
    if not missing:
        return ""
    catalog = mac_files(tag)
    names = list(dict.fromkeys(what for name, what in catalog.items() if name in missing))
    one = len(names) == 1
    what = names[0] if one else ", ".join(names[:-1]) + " and " + names[-1]
    text = f"**Still being built:** {what}. " + ("It comes here on its own." if one else "They come here on their own.")
    if last:
        text += (
            f" Until then, [{last[1:]}](https://github.com/{REPO}/releases/tag/{last}) has the last "
            + ("one." if one else "ones.")
        )
    return f"{START}\n> [!NOTE]\n> {text}\n{END}\n\n"


def with_note(notes, said):
    """Replace any existing pending-Mac notice at the top of notes with said."""
    stripped = re.sub(re.escape(START) + r".*?" + re.escape(END) + r"\s*", "", notes, flags=re.S)
    return said + stripped


def published(github, tag, wait=WAIT, sleep=time.sleep):
    """Wait until tag is published (non-draft) on GitHub."""
    waited = 0
    while True:
        try:
            release = github.release(tag)
        except Failed as exc:
            print(exc, flush=True)
            release = None
        if release:
            return release
        if waited >= wait:
            sys.exit(f"{tag}: not published after {wait // 60} minutes, nothing added")
        if not waited:
            print(f"{tag}: not published yet, waiting for it", flush=True)
        sleep(LOOK)
        waited += LOOK


def in_step(github, tag, release):
    """Bring SHA256SUMS.txt and the release notes banner in step with what the release holds."""
    files = release["files"]
    expected = mac_files(tag)
    with tempfile.TemporaryDirectory() as tmp:
        sums = (
            read_sums(github.read(tag, SUMS))
            if SUMS in files
            else {name: meta["sha256"] for name, meta in files.items() if name != SUMS}
        )
        now = {**sums, **{name: files[name]["sha256"] for name in expected if name in files}}
        if now != sums or SUMS not in files:
            sums_path = os.path.join(tmp, SUMS)
            with open(sums_path, "w", encoding="utf-8", newline="\n") as fh:
                fh.writelines(f"{digest}  {name}\n" for name, digest in now.items())
            github.upload(tag, [sums_path])
            print(f"{tag}: {SUMS} brought in step")
    missing = {name for name in expected if name not in files}
    last = last_with_macs(github, tag) if missing else None
    notes = with_note(release["notes"], note(tag, missing, last))
    if notes != release["notes"]:
        github.write_notes(tag, notes)
        print(
            f"{tag}: release notes say "
            + (f"{len(missing)} of {len(expected)} Mac files are still being built" if missing else "nothing is missing")
        )
    return missing


def add(github, tag, folder, built="", wait=WAIT, sleep=time.sleep):
    """Upload Mac files from folder that the published release lacks; return still-missing filenames."""
    release = published(github, tag, wait, sleep)
    if built and github.commit(tag) != built:
        sys.exit(f"{tag}: the tag has moved since these files were built from {built}, nothing added")
    expected = mac_files(tag)
    new = {
        name: os.path.join(folder, name)
        for name in expected
        if name not in release["files"] and os.path.isfile(os.path.join(folder, name))
    }
    if new:
        github.upload(tag, list(new.values()))
        release = github.release(tag)
        broken = [name for name, path in new.items() if release["files"].get(name, {}).get("sha256") != sha256(path)]
        if broken:
            sys.exit(f"{tag}: {', '.join(broken)} did not arrive whole")
    print(f"{tag}: " + (", ".join(new) + " added" if new else "nothing new to add"))
    missing = in_step(github, tag, release)
    print(f"{tag}: " + ("still without " + ", ".join(n for n in expected if n in missing) if missing else "every Mac file is there"))
    return missing


def main(argv=None):
    args = sys.argv[1:] if argv is None else argv
    if "-h" in args or "--help" in args:
        print(__doc__)
        return
    if len(args) != 3 or args[0] not in ("note", "add") or not re.fullmatch(r"v\d+\.\d+\.\d+", args[1]):
        sys.exit(__doc__)
    what, tag, path = args
    github = GitHub()
    if what == "add":
        add(github, tag, path, os.environ.get("BUILT", ""))
        return
    try:
        last = last_with_macs(github, tag)
    except Failed as exc:  # release still publishes without the fallback link
        print(exc, file=sys.stderr)
        last = None
    with open(path, encoding="utf-8") as fh:
        notes = fh.read()
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(with_note(notes, note(tag, set(mac_files(tag)), last)))


if __name__ == "__main__":
    try:
        main()
    except Failed as exc:
        sys.exit(str(exc))
