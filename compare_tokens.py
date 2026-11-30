#!/usr/bin/env python3
"""Compare file size, line count, and approximate LLM token count across formats."""

import re
from pathlib import Path


def approx_llm_tokens(text: str) -> int:
    # Approximate BPE-style token count (words, numbers, punctuation chunks, whitespace)
    tokens = re.findall(r"[A-Za-z_][A-Za-z0-9_]*|[0-9]+|[^\sA-Za-z0-9_]+|\s+", text)
    return len(tokens)


def main() -> None:
    base = Path(__file__).parent / "examples"
    files = [
        ("1. Standard Python (primes_1000.py)", base / "primes_1000.py"),
        ("2. AILang JSON AST (primes_1000.ail.json)", base / "primes_1000.ail.json"),
        ("3. AILang Compact S-expr (primes_1000.compact.ail)", base / "primes_1000.compact.ail"),
    ]
    print(f"{'Format':<52} | {'Bytes':>7} | {'Lines':>5} | {'Approx Tokens':>13}")
    print("-" * 86)
    for label, path in files:
        text = path.read_text(encoding="utf-8")
        b = len(text.encode("utf-8"))
        lines = text.count("\n") + 1
        toks = approx_llm_tokens(text)
        print(f"{label:<52} | {b:>7} | {lines:>5} | {toks:>13}")


if __name__ == "__main__":
    main()
