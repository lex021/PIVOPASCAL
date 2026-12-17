"""Generate (or check) the README environment tables from the two registries."""

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
START = "<!-- BEGIN GENERATED ENVIRONMENT TABLES -->"
END = "<!-- END GENERATED ENVIRONMENT TABLES -->"

# Source tokens that are translation keys, test fixtures, cache-key fixtures,
# HLSL build defines, or a stale launcher example, not environment inputs.
NOT_SETTINGS = set("""
LARP_A LARP_B LARP_CONTACT LARP_DLC LARP_FOO LARP_FOO_BAR
LARP_INPUT_SCRIPT_2 LARP_KEPT LARP_LOG_FILE LARP_OPEN_SETTINGS
LARP_PAUSE_SETTINGS LARP_PRELOADX LARP_RT_COUNTS LARP_NO_RT_SHADOWS
LARP_VIEW_HEAP_SIZE LARP_SHARE LARP_TEST LARP_UMA LARP_X LARP_X1
""".split())
PASCAL = """
LARP_RESOLUTION LARP_UPSCALER LARP_UPSCALER_SCALE LARP_TEXTURE_DETAIL
LARP_MESH_CORNER LARP_MESH_SPLIT LARP_MESH_PADDED LARP_ASYNC_COMPUTE
LARP_MESH_AB LARP_MESH_COUNTS LARP_CARD_TIMES LARP_PRELOAD_THREADS
LARP_PRELOAD_THREADS_MENU LARP_DEFER_LISTS LARP_THIN_THREADS
LARP_DSTORAGE_WORKERS LARP_DSTORAGE_STAGING_MB LARP_DSTORAGE_CACHE_GB
LARP_PIPELINE_BLOBS LARP_ALIAS_SHARE LARP_RESIDENCY_ALIAS_POOL
""".split()


@dataclass(frozen=True)
class Row:
    name: str
    values: str
    default: str
    description: str
    impact: str

    def markdown(self):
        return f"| `{self.name}` | {self.values} | {self.default} | {self.description} | {self.impact} |"


def split_row(line):
    return [cell.strip() for cell in re.split(r"(?<!\\)\|", line)[1:-1]]


def sections(path, impacts=None):
    """Read settings rows without interpreting non-setting Markdown tables."""
    groups = {}
    heading = ""
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("### "):
            heading = line[4:]
        if not re.match(r"^\| `[A-Za-z_][A-Za-z0-9_]*` \|", line):
            continue
        key, *columns = split_row(line)
        name = key.strip("`")
        if impacts is not None:
            if not name.startswith("LARP_"):
                continue
            if len(columns) != 3:
                raise ValueError(f"{path.name}: expected 4 cells for {name}")
            row = Row(name, *columns, impacts[name])
        elif heading == "Darner compatibility aliases":
            continue
        else:
            if len(columns) != 4:
                raise ValueError(f"{path.name}: expected 5 cells for {name}")
            row = Row(name, *columns)
        groups.setdefault(heading, []).append(row)
    return groups


def from_sources():
    docs = ROOT / "docs"
    impact_file = ROOT / "tools/docs/environment-impact.tsv"
    impacts = dict(line.split("\t", 1) for line in impact_file.read_text(encoding="utf-8").splitlines()
                   if line and not line.startswith("#"))
    groups = sections(docs / "environment-variables.md", impacts)
    canonical = {r.name for rows in groups.values() for r in rows}
    if canonical != impacts.keys():
        raise ValueError("Performance notes do not match the main environment registry")
    groups.update(sections(docs / "environment-extra.md"))
    catalog = {}
    for heading, rows in groups.items():
        unique = {}
        for row in rows:
            if row.name in catalog and catalog[row.name] != row:
                raise ValueError(f"Conflicting rows for {row.name}")
            catalog[row.name] = unique[row.name] = row
        groups[heading] = list(unique.values())
    aliases = []
    for line in (docs / "environment-extra.md").read_text(encoding="utf-8").splitlines():
        if not line.startswith("| `DARNER_"):
            continue
        old, new, precedence = split_row(line)
        base = catalog[new.strip("`")]
        row = Row(old.strip("`"), base.values, "Unset", f"Legacy name for {new}. {precedence}", base.impact)
        if row.name in catalog:
            raise ValueError(f"Duplicate alias: {row.name}")
        aliases.append(row)
        catalog[row.name] = row
    groups["Darner compatibility aliases"] = aliases
    return groups, catalog


def scan_source():
    """Catch missing literal project names and direct environment reads.

    Textual guard, not a Rust parser. Dynamic reads and ambiguous literals
    are checked against the maintained table and NOT_SETTINGS list.
    """
    args = ["git", "ls-files", "-z", "--", "crates", "apps", "linux", "docs/launchers"]
    paths = subprocess.check_output(args, cwd=ROOT, text=True).split("\0")
    bare = re.compile(r"(?<!\w)LARP_[A-Z0-9_]*[A-Z0-9](?![A-Za-z0-9_*])")
    direct = re.compile(r'\b(?:var|var_os|env!|option_env!)\("([A-Za-z][A-Za-z0-9_]*)"')
    names = set()
    for name in paths:
        path = ROOT / name
        if path.suffix not in (".rs", ".sh", ".bat", ".env") or path.name == "switch_registry.rs":
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        if path.suffix == ".rs":
            # Strip line comments before walking project literals and readers.
            code = "\n".join(line.split("//", 1)[0] for line in lines)
            names.update(
                "LARP_" + key.upper() if key.startswith("panel_") else key
                for key in direct.findall(code)
            )
        else:
            code = "\n".join(line for line in lines if not line.lstrip().startswith("#"))
        names.update(bare.findall(code))
        if path.suffix == ".sh":
            names.update(re.findall(r"^\s*export ([A-Za-z_][A-Za-z0-9_]*)=", code, re.M))
    pascal_tools = ROOT / "tools/pascal-corner"
    launcher = (pascal_tools / "Start-Pascal.ps1").read_text(encoding="utf-8")
    names.update(re.findall(r"\b(LARP_[A-Z0-9_]+)\s*=", launcher))
    for path in (pascal_tools / "proxy").rglob("*"):
        if path.suffix in (".h", ".cpp"):
            names.update(re.findall(r'GetEnvironmentVariableA\("(LARP_[A-Z0-9_]+)"',
                                    path.read_text(encoding="utf-8")))
    return names - NOT_SETTINGS


def render(groups, catalog):
    header = "| Variable | Values | Default | What it does | Performance impact |"
    line = "|---|---|---|---|---|"
    yield START
    yield ""
    yield f"The tables below cover **{len(catalog)} variables and compatibility aliases**. Defaults are the reader's defaults, not launcher presets. Exact behavior can depend on the driver, hardware, title build, features and saved settings."
    yield ""
    yield "**For A/B tests:** keep image quality, output and internal resolution, cache state, driver and runtime fixed. Disable capture/validation and do not count generated frames as title FPS. “No isolated result” is not a measurement of zero cost. See [setting precedence](docs/environment-variables.md#2-environment-variables-larp_) and the [supplemental registry](docs/environment-extra.md)."
    yield ""
    yield "### Pascal and frame-time controls"
    yield ""
    yield header
    yield line
    for name in PASCAL:
        row = catalog[name]
        # The complete description is below; keep the frequently used view compact.
        what = row.description.split(". ", 1)[0].rstrip(".") + "."
        yield Row(row.name, row.values, row.default, what, row.impact).markdown()
    yield ""
    yield "### Complete reference by subsystem"
    for heading, rows in groups.items():
        yield ""
        yield "<details>"
        yield f"<summary>{heading.replace('&', '&amp;')} ({len(rows)})</summary>"
        yield ""
        yield header
        yield line
        for row in rows:
            yield row.markdown()
        yield ""
        yield "</details>"
    yield ""
    yield "Shader compiler defines, localization keys, and fixture-only strings are not launch settings. The old Linux example mentions a UMA variable without a runtime reader in this branch; it is not a supported tuning switch."
    yield ""
    yield "Maintain this section with `python3 tools/docs/render_environment.py`; use `--check` to validate source-name coverage and catch stale tables."
    yield ""
    yield END


def relocate_links(text):
    """Registry links are relative to docs; README links are repo-relative."""
    def to_root(match):
        prefix, dest = match.groups()
        if dest.startswith(("https://", "http://", "#", "docs/")):
            return match.group()
        if dest.startswith("../"):
            return prefix + dest[3:] + ")"
        return prefix + "docs/" + dest + ")"
    # Only actual Markdown links; inline code or plain parentheses stay intact.
    return re.sub(r"(\]\()([^ )]+)\)", to_root, text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail if README or source coverage has drifted")
    args = parser.parse_args()
    groups, catalog = from_sources()
    missing = scan_source() - catalog.keys()
    if missing:
        print("Review source names not covered in the table: " + ", ".join(sorted(missing)), file=sys.stderr)
        return 1
    readme = ROOT / "README.md"
    content = readme.read_text(encoding="utf-8")
    before, remainder = content.split(START, 1)
    _, after = remainder.split(END, 1)
    table = relocate_links("\n".join(render(groups, catalog)))
    wanted = before + table + after
    if args.check:
        if content != wanted:
            print("README environment tables are stale; run tools/docs/render_environment.py", file=sys.stderr)
            return 1
    else:
        readme.write_text(wanted, encoding="utf-8")
    print(f"Checked {len(catalog)} environment rows.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
