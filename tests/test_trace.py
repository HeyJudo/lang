"""Runnable check for Epsilon IDE trace recording: python tests/test_trace.py"""
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools" / "ide"))
from epsilon_ide import LEXER, SAMPLES, record_trace  # noqa: E402

VALID = SAMPLES / "sampleValidProgram.epl"
SYNTAX = SAMPLES / "sampleSyntaxErrors.epl"


def lex_to_temp(src_path: Path, work_dir: Path) -> Path:
    dst = work_dir / src_path.name
    shutil.copyfile(src_path, dst)
    subprocess.run([str(LEXER), str(dst)], capture_output=True, cwd=work_dir, check=False)
    return work_dir / "Symbol Table.txt"


with tempfile.TemporaryDirectory() as tmp_valid, tempfile.TemporaryDirectory() as tmp_syntax:
    valid_symtab = lex_to_temp(VALID, Path(tmp_valid))
    syntax_symtab = lex_to_temp(SYNTAX, Path(tmp_syntax))

    start = time.time()
    t = record_trace(valid_symtab, line=6)  # 'let integer count = 0'
    took = time.time() - start
    assert t["steps"][0]["fn"] == "collectStatement", t["steps"][0]
    fns = [s["fn"] for s in t["steps"]]
    assert "parse_declaration" in fns and "parse_terminator" in fns, fns
    assert any(s["fn"] == "matchToken" and s["vars"]["lexeme"] == "count" for s in t["steps"])
    assert t["lines"][0] <= 6 <= t["lines"][1], t["lines"]
    assert any(s["kind"] == "return" for s in t["steps"]), "collectStatement return not recorded"
    assert t["steps"][-1]["tree"], "tree should be built by the end"
    assert record_trace(valid_symtab, line=4)["lines"][0] > 4  # blank line -> next statement
    assert record_trace(valid_symtab, index=t["index"] + 1)["index"] == t["index"] + 1

    t2 = record_trace(syntax_symtab, line=13)
    fns2 = [s["fn"] for s in t2["steps"]]
    assert "syntaxError" in fns2 and "recoverFromError" in fns2, fns2

print(f"trace ok  ({len(t['steps'])} steps for line 6 in {took:.1f}s)")
