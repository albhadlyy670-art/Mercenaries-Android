#!/usr/bin/env python3
"""Usage: previews_manifest.py <assets/previews> <out.c>"""
import hashlib
import pathlib
import sys


def main():
    src, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    rows = []
    for png in sorted(src.glob("*.png")):
        data = png.read_bytes()
        rows.append(f'    {{ "{png.name}", {len(data)}u, "{hashlib.sha256(data).hexdigest()}" }},')
    text = "\n".join([
        '#include "platform/previewsync.h"',
        "",
        "const NwPreviewFile nw_preview_files[] = {",
        *rows,
        "};",
        f"const size_t nw_preview_files_count = {len(rows)};",
        "",
    ])
    out.parent.mkdir(parents=True, exist_ok=True)
    if not out.exists() or out.read_text(encoding="utf-8") != text:
        out.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    main()
