#!/usr/bin/env python3
"""Amalgamate agent-sdk-cpp into single-file headers.

Outputs:
  agent_sdk.hpp             SDK code only; copy directly and include alongside
                            <nlohmann/json.hpp> and <httplib.h>.
  agent_sdk.h               Backward-compatible copy of agent_sdk.hpp.
  agent_sdk_standalone.hpp  SDK code plus pinned copies of the vendored
                            dependencies; copy directly with zero header deps.

The script is deterministic and supports --check so CI can detect drift between
the modular headers and the published single-file headers.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INCLUDE_DIR = ROOT / "include"
UMBRELLA = INCLUDE_DIR / "agent_sdk" / "agent_sdk.hpp"
OUTPUT_DIR = ROOT
SDK_OUTPUT = OUTPUT_DIR / "agent_sdk.hpp"
LEGACY_OUTPUT = OUTPUT_DIR / "agent_sdk.h"
STANDALONE_OUTPUT = OUTPUT_DIR / "agent_sdk_standalone.hpp"

# Pinned vendored dependencies, in the order they must appear.
DEPENDENCIES = [
    ("nlohmann/json.hpp", ROOT / "third_party" / "nlohmann" / "json.hpp"),
    ("httplib.h", ROOT / "third_party" / "httplib.h"),
]

DEPENDENCY_SHIMS = {
    "agent_sdk/detail/json_include.hpp": DEPENDENCIES[0],
    "agent_sdk/detail/httplib_include.hpp": DEPENDENCIES[1],
}

LOCAL_INCLUDE = re.compile(r'^\s*#\s*include\s+"(agent_sdk/(?!third_party/)[^"]+)"\s*$')
SYSTEM_INCLUDE = re.compile(r"^\s*#\s*include\s*<([^>]+)>\s*$")
PRAGMA_ONCE = re.compile(r"^\s*#\s*pragma\s+once\s*$")
UMBRELLA_GUARD_LINES = (
    re.compile(r"^\s*#\s*ifndef\s+AGENT_SDK_INCLUDED\s*$"),
    re.compile(r"^\s*#\s*define\s+AGENT_SDK_INCLUDED\s+1\s*$"),
    re.compile(r"^\s*#\s*endif\s*//\s*AGENT_SDK_INCLUDED\s*$"),
)

GENERATED_BANNER = """\
/*
 * agent-sdk-cpp - single-file distribution
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * GENERATED FILE - do not edit.
 * Regenerate with: python3 tools/amalgamate.py
 */
"""


@dataclass(frozen=True)
class Header:
    path: Path
    name: str


def resolve_local_includes(header: Header) -> list[Header]:
    headers: list[Header] = []
    for line in header.path.read_text(encoding="utf-8").splitlines():
        match = LOCAL_INCLUDE.match(line)
        if not match:
            continue
        relative = match.group(1)
        path = INCLUDE_DIR / relative
        if not path.exists():
            raise SystemExit(f"{header.name}: unresolved local include {relative!r}")
        headers.append(Header(path=path, name=relative))
    return headers


def collect_headers() -> list[Header]:
    """Return the transitive include graph in dependency-first order."""

    ordered: list[Header] = []
    state: dict[Path, str] = {}

    def visit(header: Header) -> None:
        current = state.get(header.path)
        if current == "visited":
            return
        if current == "visiting":
            raise SystemExit(f"include cycle detected at {header.name}")

        state[header.path] = "visiting"
        for dependency in resolve_local_includes(header):
            visit(dependency)
        state[header.path] = "visited"
        ordered.append(header)

    visit(Header(path=UMBRELLA, name="agent_sdk/agent_sdk.hpp"))
    return ordered


def strip_local_includes(text: str) -> str:
    kept: list[str] = []
    for line in text.splitlines():
        if PRAGMA_ONCE.match(line):
            continue
        if LOCAL_INCLUDE.match(line):
            continue
        kept.append(line)
    return "\n".join(kept).strip("\n")


def strip_umbrella_guard(text: str) -> str:
    kept: list[str] = []
    for line in text.splitlines():
        if any(pattern.match(line) for pattern in UMBRELLA_GUARD_LINES):
            continue
        kept.append(line)
    return "\n".join(kept).strip("\n")


def strip_license_blocks(text: str) -> str:
    """Keep a single license banner at the top of the amalgamated file."""
    lines = text.splitlines()
    if not lines or not lines[0].startswith("/*"):
        return text

    end = 0
    while end < len(lines) and "*/" not in lines[end]:
        end += 1
    if end >= len(lines):
        return text

    closing = lines[end]
    if closing.strip() != "*/":
        return text

    return "\n".join(lines[end + 1:]).lstrip("\n")


def embed_dependency(expected_name: str, path: Path) -> str:
    if not path.exists():
        raise SystemExit(f"missing vendored dependency: {path}")
    body = path.read_text(encoding="utf-8")
    return (
        f"/* ---- begin vendored {expected_name} ---- */\n"
        f"{body.rstrip()}\n"
        f"/* ---- end vendored {expected_name} ---- */"
    )


def embed_dependencies() -> str:
    chunks: list[str] = []
    for expected_name, path in DEPENDENCIES:
        chunks.append(embed_dependency(expected_name, path))
    return "\n\n".join(chunks)


def build_sdk_only(headers: list[Header]) -> str:
    parts: list[str] = [GENERATED_BANNER.rstrip(), "#pragma once", ""]
    parts.append("#ifndef AGENT_SDK_INCLUDED")
    parts.append("#define AGENT_SDK_INCLUDED 1")
    parts.append("")
    parts.append("#ifndef AGENT_SDK_SINGLE_HEADER_HPP")
    parts.append("#define AGENT_SDK_SINGLE_HEADER_HPP")
    parts.append("#endif")
    parts.append("")
    parts.append("#ifndef AGENT_SDK_AMALGAMATED")
    parts.append("#define AGENT_SDK_AMALGAMATED 1")
    parts.append("#endif")
    parts.append("")

    for header in headers:
        body = strip_license_blocks(strip_local_includes(header.path.read_text(encoding="utf-8")))
        if header.path == UMBRELLA:
            body = strip_umbrella_guard(body)
        parts.append(f"// ---------------------------------------------------------------------------")
        parts.append(f"// {header.name}")
        parts.append(f"// ---------------------------------------------------------------------------")
        parts.append(body)
        parts.append("")

    parts.append("#endif // AGENT_SDK_INCLUDED")
    return "\n".join(parts).rstrip() + "\n"


def build_standalone(headers: list[Header]) -> str:
    parts: list[str] = [GENERATED_BANNER.rstrip(), "#pragma once", ""]
    parts.append("#ifndef AGENT_SDK_INCLUDED")
    parts.append("#define AGENT_SDK_INCLUDED 1")
    parts.append("")
    parts.append("#ifndef AGENT_SDK_SINGLE_HEADER_STANDALONE_HPP")
    parts.append("#define AGENT_SDK_SINGLE_HEADER_STANDALONE_HPP")
    parts.append("#endif")
    parts.append("#ifndef AGENT_SDK_SINGLE_HEADER_HPP")
    parts.append("#define AGENT_SDK_SINGLE_HEADER_HPP")
    parts.append("#endif")
    parts.append("")
    parts.append("#ifndef AGENT_SDK_AMALGAMATED")
    parts.append("#define AGENT_SDK_AMALGAMATED 1")
    parts.append("#endif")
    parts.append("#ifndef AGENT_SDK_STANDALONE")
    parts.append("#define AGENT_SDK_STANDALONE 1")
    parts.append("#endif")
    parts.append("")
    parts.append(
        "/* This header embeds pinned, MIT-licensed copies of nlohmann/json\n"
        " * and cpp-httplib. No external include path is required. */"
    )
    parts.append("")

    embedded_deps: set[str] = set()
    for header in headers:
        if header.name in DEPENDENCY_SHIMS:
            dep_name, dep_path = DEPENDENCY_SHIMS[header.name]
            if dep_name not in embedded_deps:
                parts.append("// ---------------------------------------------------------------------------")
                parts.append(f"// {header.name} (embedded {dep_name})")
                parts.append("// ---------------------------------------------------------------------------")
                parts.append(embed_dependency(dep_name, dep_path))
                parts.append("")
                embedded_deps.add(dep_name)
            continue

        text = header.path.read_text(encoding="utf-8")
        stripped = strip_license_blocks(strip_local_includes(text))
        if header.path == UMBRELLA:
            stripped = strip_umbrella_guard(stripped)
        body_lines: list[str] = []
        for line in stripped.splitlines():
            match = SYSTEM_INCLUDE.match(line)
            if match and match.group(1) in {name for name, _ in DEPENDENCIES}:
                dep_name = match.group(1)
                if dep_name not in embedded_deps:
                    dep_path = dict(DEPENDENCIES)[dep_name]
                    body_lines.append(embed_dependency(dep_name, dep_path))
                    embedded_deps.add(dep_name)
                continue
            body_lines.append(line)

        parts.append("// ---------------------------------------------------------------------------")
        parts.append(f"// {header.name}")
        parts.append("// ---------------------------------------------------------------------------")
        parts.append("\n".join(body_lines))
        parts.append("")

    missing = {name for name, _ in DEPENDENCIES} - embedded_deps
    if missing:
        raise SystemExit(f"missing embedded dependencies: {sorted(missing)}")

    parts.append("#endif // AGENT_SDK_INCLUDED")
    return "\n".join(parts).rstrip() + "\n"


def write_or_check(path: Path, content: str, check: bool) -> bool:
    if check:
        if not path.exists():
            print(f"missing generated header: {path.relative_to(ROOT)}", file=sys.stderr)
            return False
        existing = path.read_text(encoding="utf-8")
        if existing != content:
            print(f"out of date: {path.relative_to(ROOT)}", file=sys.stderr)
            return False
        return True

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")
    print(f"wrote {path.relative_to(ROOT)}")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="verify the generated headers are current instead of writing them",
    )
    args = parser.parse_args()

    headers = collect_headers()
    sdk = build_sdk_only(headers)
    standalone = build_standalone(headers)

    ok = write_or_check(SDK_OUTPUT, sdk, args.check)
    ok = write_or_check(LEGACY_OUTPUT, sdk, args.check) and ok
    ok = write_or_check(STANDALONE_OUTPUT, standalone, args.check) and ok

    if args.check and ok:
        print("single-file headers are up to date")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
