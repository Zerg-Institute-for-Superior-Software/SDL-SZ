#!/usr/bin/env python3
"""Pin external GitHub Actions in .github/workflows and .github/actions to full commit SHAs.

Usage:
  python build-scripts/pin-github-actions.py           # resolve and pin all external actions in-place
  python build-scripts/pin-github-actions.py --check   # verify all external actions are pinned to 40-hex SHAs
"""

import argparse
import json
import pathlib
import re
import subprocess
import sys

USES_RE = re.compile(
    r"""^(\s*(?:-\s*)?uses:\s*)(['"]?)([A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+(?:/[^\s@#'"]+)?)@([^\s#'"]+)\2(.*)$"""
)
SHA40_RE = re.compile(r'^[0-9a-f]{40}$')


def collect_yaml_files(root: pathlib.Path):
    files = []
    wf_dir = root / ".github" / "workflows"
    if wf_dir.is_dir():
        files.extend(sorted(wf_dir.glob("*.yml")))
        files.extend(sorted(wf_dir.glob("*.yaml")))
    act_dir = root / ".github" / "actions"
    if act_dir.is_dir():
        files.extend(sorted(act_dir.glob("*/action.yml")))
        files.extend(sorted(act_dir.glob("*/action.yaml")))
    return files


def gh_api_json(endpoint: str):
    out = subprocess.check_output(["gh", "api", endpoint], text=True, encoding="utf-8")
    return json.loads(out)


def resolve_ref_to_sha(repo: str, ref: str, cache: dict) -> str:
    key = (repo, ref)
    if key in cache:
        return cache[key]
    if SHA40_RE.match(ref):
        cache[key] = ref
        return ref

    # Try tag ref first, then branch ref, then generic commit lookup
    for kind in ("tags", "heads"):
        try:
            data = gh_api_json(f"repos/{repo}/git/ref/{kind}/{ref}")
            obj = data.get("object", {})
            sha = obj.get("sha")
            obj_type = obj.get("type")
            while obj_type == "tag" and sha:
                tag_obj = gh_api_json(f"repos/{repo}/git/tags/{sha}")
                obj = tag_obj.get("object", {})
                sha = obj.get("sha")
                obj_type = obj.get("type")
            if sha and SHA40_RE.match(sha):
                cache[key] = sha
                return sha
        except subprocess.CalledProcessError:
            pass

    commit = gh_api_json(f"repos/{repo}/commits/{ref}")
    sha = commit["sha"]
    if not SHA40_RE.match(sha):
        raise RuntimeError(f"Failed to resolve {repo}@{ref} to 40-char SHA: got {sha!r}")
    cache[key] = sha
    return sha


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Verify all external actions are pinned to SHAs")
    parser.add_argument("--update", action="store_true", help="Re-resolve version comments (# vX) to latest SHAs")
    args = parser.parse_args()

    root = pathlib.Path(__file__).resolve().parent.parent
    files = collect_yaml_files(root)
    cache = {}
    unpinned = []
    changed_files = 0

    for path in files:
        orig_text = path.read_text(encoding="utf-8")
        new_lines = []
        file_changed = False

        for lineno, line in enumerate(orig_text.splitlines(keepends=True), start=1):
            m = USES_RE.match(line.rstrip("\r\n"))
            if not m:
                new_lines.append(line)
                continue

            prefix, quote, action, ref, trailing = m.groups()
            parts = action.split("/")
            repo = f"{parts[0]}/{parts[1]}"
            eol = "\r\n" if line.endswith("\r\n") else ("\n" if line.endswith("\n") else "")

            if args.check:
                if not SHA40_RE.match(ref):
                    unpinned.append(f"{path.relative_to(root)}:{lineno}: {action}@{ref}")
                new_lines.append(line)
                continue

            comment_ref = None
            cm = re.search(r'#\s*(\S+)', trailing)
            if cm:
                comment_ref = cm.group(1)

            if SHA40_RE.match(ref):
                if args.update and comment_ref:
                    sha = resolve_ref_to_sha(repo, comment_ref, cache)
                    new_line = f"{prefix}{quote}{action}@{sha}{quote} # {comment_ref}{eol}"
                    if new_line != line:
                        file_changed = True
                    new_lines.append(new_line)
                else:
                    new_lines.append(line)
            else:
                sha = resolve_ref_to_sha(repo, ref, cache)
                new_line = f"{prefix}{quote}{action}@{sha}{quote} # {ref}{eol}"
                if new_line != line:
                    file_changed = True
                new_lines.append(new_line)

        if file_changed:
            path.write_text("".join(new_lines), encoding="utf-8")
            changed_files += 1
            print(f"Updated {path.relative_to(root)}")

    if args.check:
        if unpinned:
            print("Unpinned GitHub Actions found:", file=sys.stderr)
            for item in unpinned:
                print(f"  {item}", file=sys.stderr)
            return 1
        print(f"All external GitHub Actions across {len(files)} files are pinned to 40-char SHAs.")
        return 0

    print(f"Pinned {len(cache)} unique action refs across {changed_files} modified files.")
    for (repo, ref), sha in sorted(cache.items()):
        print(f"  {repo}@{ref} -> {sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
