#!/usr/bin/env python3
"""Fails when a recipe's class names could collide with the component library's.

A recipe is pasted into a game's UI next to the library, so a recipe that calls its own health bar `.bar`
picks up the library's `.bar` rules, and the library's rules pick up the recipe's. The convention that
prevents it: every class a recipe makes up starts with the recipe's file name, underscores as hyphens
(`stamina_wheel.rml` owns `stamina-wheel` and `stamina-wheel-*`). The rules checked, per recipe:

- Every class in its markup, its `data-class-*` attributes and its `<style>` is the recipe's own, the
  library's (rcss/lib, rcss/themes, folio.rcss), or one Folio sets from code (`folio-*`, and literal
  `SetClass("...")` names in Source/).
- A `<style>` rule that styles a library class does so inside one of the recipe's own (`.bindings-bind .pg`),
  never bare and never as a modifier on the recipe's own element (`.bindings-over.on`): both change what
  the library class means for the whole screen.
- A `data-class-*` attribute switches the recipe's own class, a library `is-*` state, or a library class the
  library styles on its own (`c-accent`), not one it only styles inside a component (`.pg-dpad u.on`).
- The recipe's prefix is not one the library already uses.

  recipe_classes.py [--repo <dir>] [recipe.rml ...]
"""

from __future__ import annotations

import argparse
import html
import pathlib
import re
import sys

CLASS = re.compile(r"\.(-?[A-Za-z_][\w-]*)")
COMBINATOR = re.compile(r"\s*[>+~]\s*|\s+")


def strip_comments(css: str) -> str:
    return re.sub(r"/\*.*?\*/", "", css, flags=re.S)


def rules(css: str) -> list[str]:
    """Every selector in a stylesheet, outside @-rule headers, one per comma-separated entry."""
    selectors: list[str] = []
    for match in re.finditer(r"([^{}]+)\{", strip_comments(css)):
        text = match.group(1).strip()
        if not text or text.startswith("@") or re.match(r"^(from|to|\d+(\.\d+)?%)", text):
            continue
        selectors += [part.strip() for part in text.split(",") if part.strip()]
    return selectors


def library_classes(repo: pathlib.Path) -> tuple[set[str], set[str]]:
    """Every class the library styles, and the ones it styles on their own rather than inside a component."""
    sheets = [*(repo / "rcss/lib").glob("*.rcss"), *(repo / "rcss/themes").glob("*.rcss"), repo / "rcss/folio.rcss"]
    found: set[str] = set()
    standalone: set[str] = set()
    for sheet in sheets:
        for selector in rules(sheet.read_text(encoding="utf-8")):
            found |= set(CLASS.findall(selector))
            for part in COMBINATOR.split(selector):
                bare = re.fullmatch(r"\.(-?[A-Za-z_][\w-]*)(:[\w-]+)*", part)
                if bare:
                    standalone.add(bare.group(1))
    return found, standalone


# Classes a built-in element writes on the children it generates, which no `SetClass` call names:
# `<scale>`'s ticks and numbers (Source/FolioCore/Public/FolioCore/FolioScale.h).
GENERATED_CLASSES = {"minor", "major", "label"}


def system_classes(repo: pathlib.Path) -> set[str]:
    found: set[str] = set(GENERATED_CLASSES)
    for source in [*(repo / "Source/Folio").rglob("*.cpp"), *(repo / "Source/Folio").rglob("*.h"),
                   *(repo / "Source/FolioCore").rglob("*.h"), *(repo / "Source/FolioCore").rglob("*.cpp")]:
        found |= set(re.findall(r'SetClass\("([\w-]+)"', source.read_text(encoding="utf-8", errors="ignore")))
    return found


def expression_classes(expression: str) -> tuple[set[str], set[str]]:
    """The classes a `data-attr-class` expression names, and the prefixes it finishes with a value.

    Only its string literals hold class text: identifiers and operators are the data. In `'pg pg-' + Shape`
    the literal names `pg`, and `pg-` is a prefix the value completes. A fragment a value starts is not
    checked, since what it joins comes from the data.
    """
    expression = html.unescape(expression)
    names: set[str] = set()
    prefixes: set[str] = set()
    for match in re.finditer(r"'([^']*)'", expression):
        literal = match.group(1)
        tokens = literal.split()
        if not tokens:
            continue
        joined_before = not literal[0].isspace() and re.search(r"\+\s*$", expression[:match.start()])
        joined_after = not literal[-1].isspace() and re.match(r"\s*\+", expression[match.end():])
        for index, token in enumerate(tokens):
            if index == 0 and joined_before:
                continue
            if index == len(tokens) - 1 and joined_after:
                prefixes.add(token)
            else:
                names.add(token)
    return names, prefixes


def check(recipe: pathlib.Path, library: set[str], standalone: set[str], system: set[str]) -> list[str]:
    prefix = recipe.stem.replace("_", "-")
    text = recipe.read_text(encoding="utf-8")
    problems: list[str] = []

    def own(name: str) -> bool:
        return name == prefix or name.startswith(prefix + "-")

    def known(name: str) -> bool:
        return own(name) or name in library or name in system or name.startswith("folio-")

    if any(name == prefix or name.startswith(prefix + "-") for name in library):
        problems.append(f"the prefix '{prefix}' is already a library class name; rename the recipe")

    markup = set()
    for attribute in re.findall(r'(?<![\w-])class="([^"]*)"', text):
        markup |= set(attribute.split())
    fragments: set[str] = set()
    for expression in re.findall(r'\bdata-attr-class="([^"]*)"', text):
        names, prefixes = expression_classes(expression)
        markup |= names
        fragments |= prefixes
    for name in sorted(markup):
        if not known(name):
            problems.append(f"class '{name}' is neither the library's nor prefixed '{prefix}-'")
    for fragment in sorted(fragments):
        if not own(fragment) and not any(name.startswith(fragment) for name in library):
            problems.append(f"'{fragment}' + a value names classes that are neither the library's nor prefixed '{prefix}-'")

    for name in sorted(set(re.findall(r"data-class-([\w-]+)=", text))):
        if not own(name) and not (name in library and (name.startswith("is-") or name in standalone)):
            problems.append(f"data-class-{name} switches a class that is not prefixed '{prefix}-'")

    styles = "".join(re.findall(r"<style>(.*?)</style>", text, flags=re.S))
    for selector in rules(styles):
        compounds = [part for part in COMBINATOR.split(selector) if part]
        scoped = any(own(name) for part in compounds for name in CLASS.findall(part))
        for part in compounds:
            names = CLASS.findall(part)
            for name in names:
                if not known(name):
                    problems.append(f"'{selector}': class '{name}' is neither the library's nor prefixed '{prefix}-'")
                elif name in library and any(own(other) for other in names):
                    problems.append(f"'{selector}': the library's '{name}' used as a modifier of the recipe's own element")
                elif name in library and not scoped:
                    problems.append(f"'{selector}': restyles the library's '{name}' for the whole screen; "
                                    f"scope it inside one of the recipe's own elements ('.{prefix}-...')")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", default=str(pathlib.Path(__file__).resolve().parents[2]))
    parser.add_argument("recipes", nargs="*")
    args = parser.parse_args()

    repo = pathlib.Path(args.repo)
    recipes = [pathlib.Path(path) for path in args.recipes] or sorted((repo / "rcss/recipes").glob("*.rml"))
    library, standalone = library_classes(repo)
    system = system_classes(repo)

    failed = 0
    for recipe in recipes:
        problems = check(recipe, library, standalone, system)
        if problems:
            failed += 1
            print(f"FAIL {recipe.name} [class names]")
            for problem in problems:
                print(f"  {problem}")

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
