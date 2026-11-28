#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""IEEE 802.11-99/107 (.doc) -> its 24 tables as JSON {n: {"caption", "cells"}} for check/annex_check.py.

    python -I check/annex_tables.py 91077a-Annex-E-proposed-text.doc annex_tables.json
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from doc2txt import doc_text  # noqa: E402


def main():
    t = doc_text(sys.argv[1]).replace("\r", "\n").replace("\x07", "\t")
    t = re.sub(r"\x13[^\x14\x15]*\x14", "", t).replace("\x15", "")       # Word field codes (SEQ, REF)
    tables = {}
    for line in t.split("\n"):
        m = re.search(r"Table\s*(\d+):\s*(.*)$", line)
        if m and "\t" in line[:m.start()]:
            cells = [c.strip() for c in line[:m.start()].split("\t") if c.strip() != ""]
            tables[int(m.group(1))] = {"caption": m.group(2).strip(), "cells": cells}
    json.dump(tables, open(sys.argv[2], "w"), indent=0)
    print("%d tables" % len(tables))


if __name__ == "__main__":
    main()
