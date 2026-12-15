#!/usr/bin/env python3
"""Check (and optionally redact) local paths and external references in reports.

Usage:
  python tools/sanitize_report.py reports/local/dashboard.html
  python tools/sanitize_report.py --redact path/to/report.md
  python tools/sanitize_report.py --allow-urls report.md

Exit codes:
  0  all scanned files are clean (after optional redaction)
  1  findings remain (absolute user/system paths, UNC paths or external URLs)
  2  usage or I/O error

Findings never echo the matched path or URL, so the checker itself does not
leak personal data to the console.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
TEXT_SUFFIXES = {".html", ".htm", ".md", ".json", ".txt", ".js", ".css"}

WIN_ABS_RE = re.compile(r"(?<![A-Za-z0-9+.\-])(?:\\\\\?\\)?[A-Za-z]:[\\/][^\s\"'<>|)]*")
UNC_RE = re.compile(r"\\\\[^\\\s\"'<>|)]+\\[^\s\"'<>|)]+")
POSIX_HOME_RE = re.compile(r"(?<![\w.])/(?:home|Users)/[^\s\"'<>|)]+")
EXTERNAL_URL_RE = re.compile(r"https?://[^\s\"'<>]+", re.I)
PROTO_REL_RE = re.compile(r"""(?:src|href)\s*=\s*["']\s*//[^"']*["']""", re.I)
TRAILING_PUNCT = ".,;:)]}"


def safe_display(path: Path) -> str:
    try:
        return path.resolve().relative_to(REPO_ROOT.resolve()).as_posix()
    except (ValueError, OSError):
        return path.name or str(path)


def redact_token(token: str) -> str:
    suffix = ""
    while token and token[-1] in TRAILING_PUNCT:
        suffix = token[-1] + suffix
        token = token[:-1]
    cleaned = token.strip().strip("\"'")
    if cleaned.startswith("\\\\?\\"):
        cleaned = cleaned[4:]
    norm = cleaned.replace("\\", "/")
    base = norm.rstrip("/").split("/")[-1] if norm.rstrip("/") else ""
    replacement = f"<local>/{base}" if base else "<local>"
    return replacement + suffix


def redact_text(text: str) -> tuple[str, int]:
    count = 0

    def replace(match: re.Match[str]) -> str:
        nonlocal count
        count += 1
        return redact_token(match.group(0))

    for pattern in (WIN_ABS_RE, UNC_RE, POSIX_HOME_RE):
        text = pattern.sub(replace, text)
    return text, count


def scan_text(text: str, *, check_urls: bool = True) -> dict[str, list[int]]:
    findings: dict[str, list[int]] = {}

    def add(category: str, match: re.Match[str]) -> None:
        line = text.count("\n", 0, match.start()) + 1
        findings.setdefault(category, []).append(line)

    for category, pattern in (
        ("absolute Windows path", WIN_ABS_RE),
        ("UNC path", UNC_RE),
        ("absolute POSIX user path", POSIX_HOME_RE),
    ):
        for match in pattern.finditer(text):
            add(category, match)

    if check_urls:
        for match in EXTERNAL_URL_RE.finditer(text):
            add("external URL", match)
        for match in PROTO_REL_RE.finditer(text):
            add("protocol-relative external reference", match)
    return findings


def collect_files(paths: list[str]) -> tuple[list[Path], list[str]]:
    files: list[Path] = []
    errors: list[str] = []
    for raw in paths:
        path = Path(raw)
        if not path.exists():
            errors.append(f"path not found: {raw}")
            continue
        if path.is_dir():
            files.extend(
                sorted(p for p in path.rglob("*") if p.is_file() and p.suffix.lower() in TEXT_SUFFIXES)
            )
        elif path.is_file():
            files.append(path)
        else:
            errors.append(f"unsupported path: {raw}")
    return files, errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Check generated ArcGL reports for absolute paths and external URLs."
    )
    parser.add_argument("paths", nargs="+", metavar="PATH", help="File(s) or directory(ies) to check.")
    parser.add_argument(
        "--redact",
        action="store_true",
        help="Rewrite absolute path tokens as <local>/<basename> in place before reporting.",
    )
    parser.add_argument(
        "--allow-urls",
        action="store_true",
        help="Do not flag http(s) URLs (path checks still apply).",
    )
    parser.add_argument("--quiet", action="store_true", help="Only print findings and the final status.")
    args = parser.parse_args(argv)

    files, errors = collect_files(args.paths)
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if errors and not files:
        return 2

    total_findings = 0
    for path in files:
        label = safe_display(path)
        try:
            text = path.read_text(encoding="utf-8-sig", errors="replace")
        except OSError as exc:
            print(f"error: cannot read {label}: {exc.strerror or exc}", file=sys.stderr)
            total_findings += 1
            continue

        if args.redact:
            new_text, redacted_count = redact_text(text)
            if redacted_count:
                try:
                    with path.open("w", encoding="utf-8", newline="") as handle:
                        handle.write(new_text)
                except OSError as exc:
                    print(f"error: cannot write {label}: {exc.strerror or exc}", file=sys.stderr)
                    total_findings += 1
                    continue
                text = new_text
                if not args.quiet:
                    print(f"REDACTED {redacted_count} path token(s) in {label}")

        findings = scan_text(text, check_urls=not args.allow_urls)
        count = sum(len(lines) for lines in findings.values())
        if count == 0:
            if not args.quiet:
                print(f"CLEAN {label}")
            continue
        total_findings += count
        print(f"FINDINGS {label}: {count}")
        for category, lines in sorted(findings.items()):
            shown = ", ".join(str(n) for n in lines[:8])
            more = f" (+{len(lines) - 8} more)" if len(lines) > 8 else ""
            print(f"  {category}: line(s) {shown}{more}")

    if total_findings:
        print(
            f"FAIL: {total_findings} finding(s) across {len(files)} file(s). "
            "Remove absolute paths/external references or rerun with --redact for paths.",
            file=sys.stderr,
        )
        return 1
    print(f"PASS: {len(files)} file(s) clean.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
