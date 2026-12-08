"""Automated regression tests for Epsilon lexer, parser, and unified CLI."""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
EXAMPLES = REPO_ROOT / "examples"


def exe_path(build_dir: Path, name: str) -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    path = build_dir / f"{name}{suffix}"
    assert path.exists(), f"Expected built executable at {path}"
    return path


def run_cmd(cmd, cwd: Path):
    return subprocess.run(
        [str(c) for c in cmd],
        cwd=str(cwd),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )


def copy_sample(name: str, dest_dir: Path) -> Path:
    dst = dest_dir / name
    shutil.copyfile(EXAMPLES / name, dst)
    return dst


def test_lexer(build_dir: Path):
    lexer = exe_path(build_dir, "epsilon-lexer")

    # 1. Valid program
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        res = run_cmd([lexer, sample], tmp_path)
        assert res.returncode == 0, f"Expected exit 0, got {res.returncode}\n{res.stdout}\n{res.stderr}"
        assert "No lexical error found." in res.stdout, res.stdout
        symtab = tmp_path / "Symbol Table.txt"
        assert symtab.exists(), "Symbol Table.txt was not created"
        content = symtab.read_text(encoding="utf-8")
        assert "KW_INTEGER" in content and "EOF" in content

    # 2. Lexical errors
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleLexicalErrors.epl", tmp_path)
        res = run_cmd([lexer, sample], tmp_path)
        assert res.returncode == 1, f"Expected exit 1, got {res.returncode}"
        assert "lexical error(s) found." in res.stdout, res.stdout
        assert (tmp_path / "Symbol Table.txt").exists()

    # 3. Invalid extension rejected
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        bad = tmp_path / "not_epsilon.txt"
        bad.write_text("integer x = 1\n", encoding="utf-8")
        res = run_cmd([lexer, bad], tmp_path)
        assert res.returncode == 1
        assert "Invalid file type" in res.stderr
        assert not (tmp_path / "Symbol Table.txt").exists()

    print("lexer suite ok")


def test_parser(build_dir: Path):
    lexer = exe_path(build_dir, "epsilon-lexer")
    parser = exe_path(build_dir, "epsilon-parser")

    # 1. Valid program accepted
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        lex_res = run_cmd([lexer, sample], tmp_path)
        assert lex_res.returncode == 0
        symtab = tmp_path / "Symbol Table.txt"
        res = run_cmd([parser, symtab], tmp_path)
        assert res.returncode == 0, f"Expected exit 0, got {res.returncode}\n{res.stdout}"
        assert "No syntax error found. The program is accepted." in res.stdout
        tree = tmp_path / "Parse Tree.txt"
        assert tree.exists(), "Parse Tree.txt was not created"
        assert "<program>" in tree.read_text(encoding="utf-8")

    # 2. Syntax errors rejected
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSyntaxErrors.epl", tmp_path)
        run_cmd([lexer, sample], tmp_path)
        symtab = tmp_path / "Symbol Table.txt"
        res = run_cmd([parser, symtab], tmp_path)
        assert res.returncode == 1, f"Expected exit 1, got {res.returncode}"
        assert "The program is rejected." in res.stdout
        assert (tmp_path / "Parse Tree.txt").exists()

    # 3. Missing symbol table fails cleanly
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        res = run_cmd([parser, tmp_path / "missing.txt"], tmp_path)
        assert res.returncode == 1
        assert "Error: cannot open" in res.stdout

    print("parser suite ok")


def test_cli(build_dir: Path):
    cli = exe_path(build_dir, "epsilon")

    # Help and version
    help_res = run_cmd([cli, "--help"], build_dir)
    assert help_res.returncode == 0 and "Usage:" in help_res.stdout
    ver_res = run_cmd([cli, "--version"], build_dir)
    assert ver_res.returncode == 0 and "epsilon " in ver_res.stdout

    # Individual subcommands: lex then parse
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        r_lex = run_cmd([cli, "lex", sample], tmp_path)
        assert r_lex.returncode == 0
        assert (tmp_path / "Symbol Table.txt").exists()
        assert not (tmp_path / "Parse Tree.txt").exists(), "epsilon lex should not run parser"

        r_parse = run_cmd([cli, "parse", tmp_path / "Symbol Table.txt"], tmp_path)
        assert r_parse.returncode == 0
        assert (tmp_path / "Parse Tree.txt").exists()

    # Pipeline subcommand: check on valid program
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        r_check = run_cmd([cli, "check", sample], tmp_path)
        assert r_check.returncode == 0, r_check.stdout
        assert "No lexical error found." in r_check.stdout
        assert "The program is accepted." in r_check.stdout
        assert (tmp_path / "Symbol Table.txt").exists()
        assert (tmp_path / "Parse Tree.txt").exists()

    # Pipeline subcommand: check on syntax error program fails with exit 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSyntaxErrors.epl", tmp_path)
        r_check = run_cmd([cli, "check", sample], tmp_path)
        assert r_check.returncode == 1
        assert "The program is rejected." in r_check.stdout

    # Pipeline subcommand: check on lexical error program fails with exit 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleLexicalErrors.epl", tmp_path)
        r_check = run_cmd([cli, "check", sample], tmp_path)
        assert r_check.returncode == 1
        assert "lexical error(s) found." in r_check.stdout

    # Pipeline subcommand: analyze on valid program
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        r_analyze = run_cmd([cli, "analyze", sample], tmp_path)
        assert r_analyze.returncode == 0, r_analyze.stdout
        assert "0 semantic error(s)" in r_analyze.stdout
        assert (tmp_path / "Semantic Output.txt").exists()

    # Reserved future stage exits 2 cleanly
    res = run_cmd([cli, "run", EXAMPLES / "sampleValidProgram.epl"], build_dir)
    assert res.returncode == 2, f"Expected exit 2 for run, got {res.returncode}"
    assert "not implemented yet" in res.stderr.lower()

    print("cli suite ok")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--suite", choices=("lexer", "parser", "cli", "all"), default="all")
    ap.add_argument("--build-dir", type=Path, default=REPO_ROOT / "build")
    args = ap.parse_args()

    suites = {
        "lexer": test_lexer,
        "parser": test_parser,
        "cli": test_cli,
    }
    if args.suite == "all":
        for fn in suites.values():
            fn(args.build_dir)
    else:
        suites[args.suite](args.build_dir)


if __name__ == "__main__":
    main()
