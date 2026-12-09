#!/usr/bin/env python3
"""Checks Markdown and LaTeX prose against the Simple English (Plain mode) rules.

Usage from the repository root:
    python thesis/scripts/check_simple_english.py thesis/README.md thesis/OUTLINE.md thesis/chapters/*.tex
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys

BANNED_MODALS = re.compile(r"\b(should|would|may|might|could)\b", re.IGNORECASE)
CONTRACTIONS = re.compile(
    r"\b(don't|doesn't|didn't|can't|won't|isn't|aren't|wasn't|weren't|hasn't|haven't|hadn't|it's|that's|there's|you're|we're|they're|you'll|we'll|i'm|let's)\b",
    re.IGNORECASE,
)
PRESENT_PERFECT = re.compile(r"\b(has|have)\s+(been|[a-z]+ed|done|made|built|run|written|found|shown|given|taken)\b", re.IGNORECASE)
ING_AFTER_COMMA = re.compile(r",\s+[a-z]+ing\b", re.IGNORECASE)
INCONSISTENT_TERMS = re.compile(
    r"\b(verify|confirm|validate|ensure|config|settings|options|however|therefore|furthermore|moreover|utilize|leverage|facilitate|robust|powerful|comprehensive|performant|crucial|crucially|vital|pivotal|paramount|seamless|seamlessly|simply|effortlessly|delve|plethora|myriad|boasts|holistic|paradigm|meticulous|meticulously|groundbreaking|cutting-edge|state-of-the-art|innovative|unprecedented|transformative|game-changer|revolutionize|showcase|underscore|emphasize|foster|empower|bolster|harness|enhance|elevate)\b",
    re.IGNORECASE,
)
LATIN_ABBREV = re.compile(r"\b(e\.g\.|i\.e\.|etc\.)", re.IGNORECASE)
SLOP_PHRASES = re.compile(
    r"(in order to|it is worth noting|it is important to|in conclusion|in summary|prior to|due to the fact that|in the event that|when it comes to|out of the box|under the hood|and/or)",
    re.IGNORECASE,
)


def strip_non_prose_markdown(text: str) -> list[tuple[int, str]]:
    lines_out: list[tuple[int, str]] = []
    in_code = False
    for idx, raw in enumerate(text.splitlines(), 1):
        stripped = raw.strip()
        if stripped.startswith("```"):
            in_code = not in_code
            continue
        if in_code:
            continue
        if stripped.startswith("|") and stripped.endswith("|"):
            continue
        if stripped.startswith("<!--") and stripped.endswith("-->"):
            continue
        lines_out.append((idx, raw))
    return lines_out


def strip_non_prose_tex(text: str) -> list[tuple[int, str]]:
    lines_out: list[tuple[int, str]] = []
    skip_envs = {"tabular", "tikzpicture", "axis", "lstlisting", "verbatim", "equation", "align"}
    env_depth = 0
    for idx, raw in enumerate(text.splitlines(), 1):
        # Remove LaTeX comments (unescaped %)
        line = re.sub(r"(?<!\\)%.*$", "", raw)
        stripped = line.strip()
        m_begin = re.search(r"\\begin\{([a-zA-Z*]+)\}", stripped)
        m_end = re.search(r"\\end\{([a-zA-Z*]+)\}", stripped)
        if m_begin and m_begin.group(1).rstrip("*") in skip_envs:
            env_depth += 1
            continue
        if m_end and m_end.group(1).rstrip("*") in skip_envs:
            env_depth = max(0, env_depth - 1)
            continue
        if env_depth > 0:
            continue
        if not stripped:
            continue
        # Skip pure macro/preamble lines
        if re.match(r"^\\(documentclass|usepackage|input|include|label|ref|bibliography|bibliographystyle|chapter|section|subsection|subsubsection|maketitle|tableofcontents|listoffigures|listoftables|frontmatter|mainmatter|backmatter|appendix|definecolor|pgfplotsset|lstset|hypersetup|newcommand|renewcommand|geometry|pagestyle|clearpage|cleardoublepage|todo|begin|end)\b", stripped):
            continue
        lines_out.append((idx, line))
    return lines_out


def clean_inline_code_for_wordcount(text: str, is_tex: bool) -> str:
    # Backtick spans and LaTeX inline commands count as one word per ASD-STE100 Rule 8.6.
    cleaned = re.sub(r"`[^`]+`", " CODE ", text)
    if is_tex:
        cleaned = re.sub(r"\\(texttt|code|path|cite|ref|cref|Cref|todo|label)\{[^}]*\}", " TOKEN ", cleaned)
        cleaned = re.sub(r"\$[^$]+\$", " MATH ", cleaned)
        cleaned = re.sub(r"\\[a-zA-Z]+\*?(\[[^\]]*\])?", " ", cleaned)
        cleaned = cleaned.replace("{", " ").replace("}", " ")
    else:
        cleaned = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", cleaned)
    # Remove parentheticals as 1 token per Rule 8.5
    cleaned = re.sub(r"\([^)]*\)", " PAREN ", cleaned)
    return cleaned


def check_file(path: pathlib.Path, max_words: int) -> list[str]:
    text = path.read_text(encoding="utf-8")
    is_tex = path.suffix.lower() == ".tex"
    prose_lines = strip_non_prose_tex(text) if is_tex else strip_non_prose_markdown(text)
    issues: list[str] = []

    for lineno, line in prose_lines:
        # Remove inline code / math before punctuation checks
        masked = re.sub(r"`[^`]+`", " CODE ", line)
        if is_tex:
            masked = re.sub(r"\\(texttt|code|path|cite|ref|cref|Cref|label|url|href)\{[^}]*\}", " TOKEN ", masked)
            masked = re.sub(r"\$[^$]+\$", " MATH ", masked)

        if "—" in masked or " -- " in masked or (is_tex and "---" in masked):
            issues.append(f"{path}:{lineno}: em-dash found")
        if ";" in masked and not is_tex:
            issues.append(f"{path}:{lineno}: semicolon found")
        if is_tex and ";" in re.sub(r"&[a-z]+;", "", masked):
            issues.append(f"{path}:{lineno}: semicolon found")
        if not is_tex and "**" in line and not line.strip().startswith("#"):
            issues.append(f"{path}:{lineno}: bold markup (**) found")
        if is_tex and r"\textbf{" in line:
            issues.append(f"{path}:{lineno}: bold markup (\\textbf) found")

        for label, rx in [
            ("banned modal", BANNED_MODALS),
            ("contraction", CONTRACTIONS),
            ("present perfect", PRESENT_PERFECT),
            ("comma + -ing", ING_AFTER_COMMA),
            ("slop or non-standard word", INCONSISTENT_TERMS),
            ("Latin abbreviation", LATIN_ABBREV),
            ("slop phrase", SLOP_PHRASES),
        ]:
            for match in rx.finditer(masked):
                issues.append(f"{path}:{lineno}: {label} '{match.group(0)}'")

    # Sentence length check (paragraph-aware)
    para_lines: list[tuple[int, str]] = []

    def flush_para() -> None:
        if not para_lines:
            return
        start_line = para_lines[0][0]
        joined = " ".join(l.strip() for _, l in para_lines)
        para_lines.clear()
        if joined.startswith("#"):
            return
        # List item lead-in cleanup
        joined = re.sub(r"^(\d+\.|-|\*|\s*\\item)\s+", "", joined)
        cleaned = clean_inline_code_for_wordcount(joined, is_tex)
        # Split into sentences on . ? ! or colon lead-in
        sentences = [s.strip() for s in re.split(r"[.!?]+(?:\s+|$)", cleaned) if s.strip()]
        for sent in sentences:
            # Handle colon lead-ins as sentence break per Rule 8.4
            sub_parts = [p.strip() for p in sent.split(":") if p.strip()]
            for part in sub_parts:
                words = [w for w in re.split(r"\s+", part) if re.search(r"[A-Za-z0-9]", w)]
                if len(words) > max_words:
                    preview = " ".join(words[:10])
                    issues.append(
                        f"{path}:{start_line}: sentence has {len(words)} words (limit {max_words}): '{preview}...'"
                    )

    prev_lineno = -10
    for lineno, line in prose_lines:
        s = line.strip()
        is_list_item = bool(re.match(r"^(\d+\.|-|\*|\\item)\s+", s))
        if not s or s.startswith("#") or is_list_item or lineno > prev_lineno + 1:
            flush_para()
        if s and not s.startswith("#"):
            para_lines.append((lineno, line))
        prev_lineno = lineno
    flush_para()

    return issues


def main() -> int:
    parser = argparse.ArgumentParser(description="Check Markdown and LaTeX files against Simple English rules.")
    parser.add_argument("files", nargs="+", type=pathlib.Path)
    parser.add_argument("--max-words", type=int, default=25, help="Maximum words per sentence (default 25).")
    args = parser.parse_args()

    all_issues: list[str] = []
    for path in args.files:
        if not path.exists():
            print(f"File not found: {path}", file=sys.stderr)
            return 1
        all_issues.extend(check_file(path, args.max_words))

    if all_issues:
        for item in all_issues:
            print(item)
        print(f"Found {len(all_issues)} Simple English issue(s).", file=sys.stderr)
        return 1

    print(f"Simple English check passed for {len(args.files)} file(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
