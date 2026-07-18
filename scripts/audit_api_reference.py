#!/usr/bin/env python3
"""Compare FishyDsLib public C declarations with its MDX API reference.

This is intentionally a lightweight declaration scanner rather than a C parser.
It understands the formatting used by this project: declarations may span
multiple lines, end with a semicolon, and use ordinary ``dc_*`` symbol names.
"""

from __future__ import annotations

import argparse
import json
import re
from dataclasses import dataclass
from pathlib import Path


PUBLIC_HEADER_DIRS = ("client", "core", "gw", "http", "json", "model")
INTERNAL_HEADERS = {Path("core/dc_platform.h")}


@dataclass(frozen=True)
class Declaration:
    header: str
    line: int
    name: str
    signature: str


@dataclass(frozen=True)
class SourceDefinition:
    source: str
    line: int
    name: str


def strip_comments(source: str) -> str:
    """Remove C comments while retaining newlines for useful line numbers."""

    def replace_block(match: re.Match[str]) -> str:
        return "\n" * match.group(0).count("\n")

    source = re.sub(r"/\*.*?\*/", replace_block, source, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", source)


def declarations_from_header(root: Path, header: Path) -> list[Declaration]:
    source = strip_comments(header.read_text(encoding="utf-8"))
    source = re.sub(r"^[ \t]*#[^\n]*(?:\\\n[^\n]*)*", "", source, flags=re.MULTILINE)
    declarations: list[Declaration] = []
    statement_start = 0

    for match in re.finditer(r";", source):
        statement = source[statement_start : match.end()]
        statement_start = match.end()

        compact = " ".join(statement.split())
        if not compact or "typedef" in compact:
            continue

        names = re.findall(r"\b(dc_[A-Za-z0-9_]+)\s*\(", compact)
        if not names:
            continue

        # A function body in a static-inline definition can contain calls to
        # other dc_* functions. Only the first name is the declared function.
        name = names[0]
        name_offset = statement.find(name)
        line = source.count("\n", 0, match.start() - len(statement) + name_offset + 1) + 1
        compact_name_offset = compact.find(name)
        boundary = max(
            compact.rfind("{", 0, compact_name_offset),
            compact.rfind("}", 0, compact_name_offset),
        )
        candidate = compact[boundary + 1 :].strip()
        prefix = candidate[: candidate.find(name)].strip()
        if not prefix or "=" in prefix or prefix.startswith("return"):
            continue
        declaration = candidate.split("{", 1)[0].strip()
        if not declaration.endswith(";"):
            declaration += ";"
        declarations.append(
            Declaration(
                header=str(header.relative_to(root)),
                line=line,
                name=name,
                signature=declaration,
            )
        )

    return declarations


def collect_declarations(root: Path, include_internal: bool) -> list[Declaration]:
    declarations: list[Declaration] = []
    for directory in PUBLIC_HEADER_DIRS:
        for header in sorted((root / directory).glob("*.h")):
            relative = header.relative_to(root)
            if not include_internal and relative in INTERNAL_HEADERS:
                continue
            declarations.extend(declarations_from_header(root, header))
    return sorted(declarations, key=lambda item: (item.header, item.line, item.name))


def collect_source_definitions(root: Path) -> list[SourceDefinition]:
    """Collect the project's non-static, line-leading dc_* C definitions."""

    pattern = re.compile(
        r"^(?!static\b)(?:[A-Za-z_][A-Za-z0-9_]*[ \t*]+)+"
        r"(?P<name>dc_[A-Za-z0-9_]+)\s*\("
    )
    definitions: list[SourceDefinition] = []
    for directory in PUBLIC_HEADER_DIRS:
        for source in sorted((root / directory).glob("*.c")):
            for line, text in enumerate(
                source.read_text(encoding="utf-8").splitlines(), start=1
            ):
                match = pattern.match(text)
                if match:
                    definitions.append(
                        SourceDefinition(
                            source=str(source.relative_to(root)),
                            line=line,
                            name=match.group("name"),
                        )
                    )
    return definitions


def canonical_call(text: str, name: str) -> str:
    """Return a whitespace-insensitive ``name(parameters)`` signature."""

    start = text.find(name)
    opening = text.find("(", start + len(name))
    if start < 0 or opening < 0:
        return ""
    depth = 0
    end = -1
    for index in range(opening, len(text)):
        if text[index] == "(":
            depth += 1
        elif text[index] == ")":
            depth -= 1
            if depth == 0:
                end = index
                break
    if end < 0:
        return ""
    return re.sub(r"\s+", "", text[start : end + 1])


def declaration_return_type(declaration: Declaration) -> str:
    prefix = declaration.signature[: declaration.signature.find(declaration.name)].strip()
    prefix = re.sub(r"^(?:static\s+)?inline\s+", "", prefix)
    return re.sub(r"\s+", "", prefix)


def documented_table_signatures(
    documentation: str,
) -> list[tuple[int, str, str, str | None]]:
    """Extract full function signatures from the first column of MDX tables."""

    signatures: list[tuple[int, str, str, str | None]] = []
    for line_number, line in enumerate(documentation.splitlines(), start=1):
        if not line.startswith("|"):
            continue
        columns = line.split("|")
        first_column = columns[1]
        documented_return = None
        if len(columns) >= 5:
            return_match = re.search(r"`([^`]+)`", columns[3])
            if return_match:
                documented_return = return_match.group(1)
        for code_span in re.findall(r"`([^`]+)`", first_column):
            match = re.fullmatch(r"(dc_[A-Za-z0-9_]+)\s*\(.*\)", code_span)
            if match and "..." not in code_span:
                signatures.append(
                    (line_number, match.group(1), code_span, documented_return)
                )
    return signatures


def documented_table_names(documentation: str) -> set[str]:
    """Return dc_* symbols catalogued in the first column of MDX tables."""

    names: set[str] = set()
    for line in documentation.splitlines():
        if line.startswith("|"):
            names.update(re.findall(r"\bdc_[A-Za-z0-9_]+\b", line.split("|", 2)[1]))
    return names


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="repository root (default: parent of this script directory)",
    )
    parser.add_argument(
        "--reference",
        type=Path,
        help="MDX reference path (default: <root>/FishyDsLib-API-Reference.mdx)",
    )
    parser.add_argument(
        "--include-internal",
        action="store_true",
        help="include declarations from explicitly internal headers",
    )
    parser.add_argument("--json", action="store_true", help="emit JSON")
    args = parser.parse_args()

    root = args.root.resolve()
    reference = (args.reference or root / "FishyDsLib-API-Reference.mdx").resolve()
    documentation = reference.read_text(encoding="utf-8")
    declarations = collect_declarations(root, args.include_internal)
    all_declarations = collect_declarations(root, True)
    source_definitions = collect_source_definitions(root)
    documented_names = documented_table_names(documentation)
    declaration_names = {declaration.name for declaration in declarations}
    all_declaration_names = {declaration.name for declaration in all_declarations}
    internal_names = all_declaration_names - declaration_names
    source_definition_names = {definition.name for definition in source_definitions}
    declarations_by_name: dict[str, Declaration] = {}
    for declaration in declarations:
        declarations_by_name.setdefault(declaration.name, declaration)
    missing = [item for item in declarations if item.name not in documented_names]
    source_without_header = [
        definition
        for definition in source_definitions
        if definition.name not in declaration_names and definition.name not in internal_names
    ]
    non_inline_declaration_names = {
        declaration.name
        for declaration in declarations
        if not declaration.signature.startswith("static inline ")
    }
    declarations_without_source = sorted(
        non_inline_declaration_names - source_definition_names
    )

    # Only call-like code spans are treated as documented functions here;
    # ordinary dc_* mentions also include types, fields, and examples.
    documented_calls = set(
        re.findall(r"`(dc_[A-Za-z0-9_]+)\s*\(", documentation)
    )
    stale = sorted(documented_calls - declaration_names)
    signature_mismatches = []
    return_mismatches = []
    for line, name, documented, documented_return in documented_table_signatures(documentation):
        declaration = declarations_by_name.get(name)
        if declaration is None:
            continue
        if canonical_call(documented, name) != canonical_call(declaration.signature, name):
            signature_mismatches.append(
                {
                    "line": line,
                    "name": name,
                    "documented": documented,
                    "declared": declaration.signature,
                }
            )
        if documented_return is not None:
            actual_return = declaration_return_type(declaration)
            if re.sub(r"\s+", "", documented_return) != actual_return:
                return_mismatches.append(
                    {
                        "line": line,
                        "name": name,
                        "documented": documented_return,
                        "declared": actual_return,
                    }
                )

    if args.json:
        print(
            json.dumps(
                {
                    "declaration_count": len(declarations),
                    "documented_declaration_count": len(declarations) - len(missing),
                    "missing": [item.__dict__ for item in missing],
                    "source_definition_count": len(source_definitions),
                    "source_without_public_header": [
                        item.__dict__ for item in source_without_header
                    ],
                    "public_declarations_without_source": declarations_without_source,
                    "stale_documented_calls": stale,
                    "signature_mismatches": signature_mismatches,
                    "return_mismatches": return_mismatches,
                },
                indent=2,
            )
        )
        return 1 if (
            missing
            or source_without_header
            or declarations_without_source
            or stale
            or signature_mismatches
            or return_mismatches
        ) else 0

    print(f"Public function declarations: {len(declarations)}")
    print(f"Documented by symbol name:    {len(declarations) - len(missing)}")
    print(f"Undocumented declarations:    {len(missing)}")
    if missing:
        current_header = ""
        for item in missing:
            if item.header != current_header:
                current_header = item.header
                print(f"\n{current_header}")
            print(f"  {item.line:4}: {item.signature}")

    public_source_count = sum(
        definition.name in declaration_names for definition in source_definitions
    )
    excluded_internal_count = sum(
        definition.name in internal_names for definition in source_definitions
    )
    print(f"\nPublic C source definitions: {public_source_count}")
    print(f"Excluded internal definitions: {excluded_internal_count}")
    print(f"Source definitions without public headers: {len(source_without_header)}")
    for item in source_without_header:
        print(f"  {item.source}:{item.line}: {item.name}")
    print(f"Public declarations without C definitions: {len(declarations_without_source)}")
    for name in declarations_without_source:
        print(f"  {name}")

    print(f"\nStale documented calls:       {len(stale)}")
    for name in stale:
        print(f"  {name}")

    print(f"\nExplicit signature mismatches: {len(signature_mismatches)}")
    for mismatch in signature_mismatches:
        print(f"  MDX line {mismatch['line']}: {mismatch['documented']}")
        print(f"    header: {mismatch['declared']}")

    print(f"\nExplicit return-type mismatches: {len(return_mismatches)}")
    for mismatch in return_mismatches:
        print(
            f"  MDX line {mismatch['line']}: {mismatch['name']} documents "
            f"{mismatch['documented']}; header declares {mismatch['declared']}"
        )
    return 1 if (
        missing
        or source_without_header
        or declarations_without_source
        or stale
        or signature_mismatches
        or return_mismatches
    ) else 0


if __name__ == "__main__":
    raise SystemExit(main())
