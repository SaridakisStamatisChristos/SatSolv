#!/usr/bin/env python3
"""Build a separate, minimally repaired copy of the pinned independent checker."""
import argparse,subprocess
from pathlib import Path
PIN="2e3b2dc0ecf938addbd779d42877b6ed69d9a985"
PATCHES=[("  if (tableSize + size >= tableAlloc) {\n//    printf (\"c table realloc %lli\\n\", tableAlloc);\n    tableAlloc = (tableAlloc * 3) >> 1;","  /* Include the final zero; a single growth may be insufficient. */\n  long long int required = (long long int) tableSize + size + 1;\n  if (size < 0 || required > INT_MAX) {\n    printf (\"c Clause table index limit exceeded\\n\"); exit (1); }\n  if (required > tableAlloc) {\n    long long int grown = tableAlloc + tableAlloc / 2;\n    if (grown < required || grown > INT_MAX) grown = required;\n    tableAlloc = grown;"),
         ("  if (res == CONFLICT) { return SUCCESS; }\n  if (res == FAILED  ) { return FAILED;  }","  if (res == CONFLICT) { return SUCCESS; }\n  if (res == FAILED  ) { return FAILED;  }\n  /* An empty lemma has no RAT pivot. Require an actual conflict. */\n  if (size == 0) return FAILED;")]
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("checkout",type=Path);p.add_argument("output",type=Path);a=p.parse_args()
    head=subprocess.check_output(["git","-C",str(a.checkout),"rev-parse","HEAD"],text=True).strip()
    if head!=PIN:raise ValueError("unexpected checker revision "+head)
    s=subprocess.check_output(["git","-C",str(a.checkout),"show",PIN+":lrat-check.c"]).decode()
    for old,new in PATCHES:
        if s.count(old)!=1:raise ValueError("pinned checker source does not match patch anchor")
        s=s.replace(old,new,1)
    a.output.write_text(s)
    print("Prepared pinned LRAT checker",head,"(clause table capacity and empty-lemma guard)")
if __name__=="__main__":main()
