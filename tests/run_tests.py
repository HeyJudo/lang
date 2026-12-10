"""Automated regression tests for the Epsilon lexer, parser, semantic analyzer,
interpreter, and unified CLI."""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
EXAMPLES = REPO_ROOT / "examples"


def exe_path(build_dir: Path, name: str) -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    path = build_dir / f"{name}{suffix}"
    assert path.exists(), f"Expected built executable at {path}"
    return path


def run_cmd(cmd, cwd: Path, stdin: str = ""):
    return subprocess.run(
        [str(c) for c in cmd],
        cwd=str(cwd),
        input=stdin,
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


def test_semantic(build_dir: Path):
    semantic = exe_path(build_dir, "epsilon-semantic")

    # 1. Valid program accepted with 0 semantic errors and expected warnings
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        res = run_cmd([semantic, sample], tmp_path)
        assert res.returncode == 0, f"Expected exit 0, got {res.returncode}\n{res.stdout}\n{res.stderr}"
        assert "0 semantic error(s)" in res.stdout, res.stdout
        assert "The program is accepted." in res.stdout, res.stdout
        out_file = tmp_path / "Semantic Output.txt"
        assert out_file.exists(), "Semantic Output.txt was not created"
        content = out_file.read_text(encoding="utf-8")
        assert "=== SEMANTIC SYMBOL TABLE ===" in content
        assert "=== SYMBOL TABLE CHANGES ===" in content
        assert "0 warning(s)" in res.stdout, res.stdout

    # Warnings are reported without rejecting the program
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = tmp_path / "warnings.epl"
        sample.write_text("integer j, z\nprint(j)\n", encoding="utf-8")
        res = run_cmd([semantic, sample], tmp_path)
        assert res.returncode == 0, res.stdout + res.stderr
        assert "Warning on line 2: variable 'j' used before being assigned a value." in res.stdout, res.stdout
        assert "Warning on line 1: variable 'z' is declared but never used." in res.stdout, res.stdout

    # 2. Comprehensive semantic error sample rejected with all expected categories
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSemanticErrors.epl", tmp_path)
        res = run_cmd([semantic, sample], tmp_path)
        assert res.returncode == 1, f"Expected exit 1, got {res.returncode}\n{res.stdout}"
        assert "The program is rejected." in res.stdout
        out_file = tmp_path / "Semantic Output.txt"
        assert out_file.exists(), "Semantic Output.txt was not created on error sample"
        content = out_file.read_text(encoding="utf-8")
        expected_lines = [
            "Semantic error on line 4: cannot initialize integer variable 'a' with string.",
            "Semantic error on line 5: cannot initialize boolean variable 'b' with integer.",
            "Semantic error on line 6: variable 'missing_init' is not declared.",
            "Semantic error on line 7: variable 'a' is already declared on line 4.",
            "Semantic error on line 15: cannot read input into vector variable 'v'.",
            "Semantic error on line 16: variable 'missing_in' is not declared.",
            "Semantic error on line 19: operator '+' cannot be applied to string and integer.",
            "Semantic error on line 20: function 'mean' expects a vector argument, got integer.",
            "Semantic error on line 21: variable 'missing_out' is not declared.",
            "Semantic error on line 24: cannot assign string to integer variable 'a'.",
            "Semantic error on line 25: cannot assign decimal to integer variable 'a'.",
            "Semantic error on line 26: cannot assign decimal to integer variable 'a'.",
            "Semantic error on line 27: cannot assign decimal to integer variable 'a'.",
            "Semantic error on line 28: operator '+=' cannot be applied to string variable 's'.",
            "Semantic error on line 29: operator '+=' requires numeric operand for vector variable 'v', got string.",
            "Semantic error on line 30: variable 'missing_assign' is not declared.",
            "Semantic error on line 33: condition in 'if' statement must be boolean, got integer.",
            "Semantic error on line 36: operator '>' cannot be applied to string and integer.",
            "Semantic error on line 39: variable 'missing_cond' is not declared.",
            "Semantic error on line 44: condition in 'while' statement must be boolean, got integer.",
            "Semantic error on line 47: variable 'missing_loop' is not declared.",
            "Semantic error on line 52: division by zero.",
            "Semantic error on line 53: division by zero.",
            "Semantic error on line 54: division by zero.",
            "Semantic error on line 55: division by zero.",
            "Semantic error on line 56: vector element must be numeric, got string.",
            "Semantic error on line 57: cannot index non-vector variable 'a' of type integer.",
            "Semantic error on line 58: vector index must be integer, got decimal.",
            "Semantic error on line 59: unary operator 'not' cannot be applied to integer.",
            "Warning on line 8: variable 'unused_var' is declared but never used.",
            "Warning on line 60: variable 'uninit_x' used before being assigned a value.",
        ]
        for msg in expected_lines:
            assert msg in content, f"Missing expected diagnostic:\n  {msg}\nFull output:\n{content}"

    # 3. Focused ADR & error-recovery edge cases
    cases = [
        (
            "widening_vectors_and_chained_relop",
            "integer x = 5\n"
            "decimal y = x / 2\n"
            "integer q = x // 2\n"
            "vector w = [1, 2.5]\n"
            "w += 3\n"
            "if 0 <= x <= 10 {\n"
            "    print(y, q, w[0], w[0:1], w[])\n"
            "}\n",
            0,
            ["0 semantic error(s), 0 warning(s) found. The program is accepted."],
            [],
        ),
        (
            "string_plus_rejected_and_poison_no_cascade",
            "integer a = \"hi\" + \"there\"\n"
            "print(a)\n",
            1,
            ["Semantic error on line 1: operator '+' cannot be applied to string and string."],
            ["cannot initialize integer variable 'a'"],
        ),
        (
            "undeclared_then_declared_no_fake_double_decl",
            "print(z)\n"
            "integer z = 1\n"
            "print(z)\n",
            1,
            ["Semantic error on line 1: variable 'z' is not declared."],
            ["already declared"],
        ),
    ]
    for name, source, expected_rc, must_contain, must_not_contain in cases:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / f"{name}.epl"
            src.write_text(source, encoding="utf-8")
            res = run_cmd([semantic, src], tmp_path)
            assert res.returncode == expected_rc, f"[{name}] expected {expected_rc}, got {res.returncode}\n{res.stdout}"
            for needle in must_contain:
                assert needle in res.stdout, f"[{name}] missing {needle!r}\n{res.stdout}"
            for forbidden in must_not_contain:
                assert forbidden not in res.stdout, f"[{name}] unexpected {forbidden!r}\n{res.stdout}"

    print("semantic suite ok")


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
        assert "0 semantic error(s)" in r_check.stdout
        assert "The program is accepted." in r_check.stdout
        assert (tmp_path / "Symbol Table.txt").exists()
        assert (tmp_path / "Parse Tree.txt").exists()
        assert (tmp_path / "Semantic Output.txt").exists()

    # Pipeline subcommand: check on syntax error program fails with exit 1 and skips semantic stage
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSyntaxErrors.epl", tmp_path)
        r_check = run_cmd([cli, "check", sample], tmp_path)
        assert r_check.returncode == 1
        assert "The program is rejected." in r_check.stdout
        assert not (tmp_path / "Semantic Output.txt").exists()

    # Pipeline subcommand: check on semantic error program fails with exit 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSemanticErrors.epl", tmp_path)
        r_check = run_cmd([cli, "check", sample], tmp_path)
        assert r_check.returncode == 1
        assert "The program is rejected." in r_check.stdout
        assert (tmp_path / "Semantic Output.txt").exists()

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

    # run: a valid program is checked and then executed
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleValidProgram.epl", tmp_path)
        res = run_cmd([cli, "run", sample], tmp_path, stdin="7\nMaria\n3\n1\n2\n3\n")
        assert res.returncode == 0, res.stdout + res.stderr
        assert "--- running" in res.stdout and "Weight study" in res.stdout and "done" in res.stdout

    # run: a program with semantic errors is not executed
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sample = copy_sample("sampleSemanticErrors.epl", tmp_path)
        res = run_cmd([cli, "run", sample], tmp_path)
        assert res.returncode == 1
        assert "--- running" not in res.stdout
        assert "was not run" in res.stderr

    # a stale Semantic Output.txt must not survive a run that stops earlier
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        prog = tmp_path / "stale.epl"
        prog.write_text("integer x = 1\n", encoding="utf-8")
        assert run_cmd([cli, "check", prog], tmp_path).returncode == 0
        assert (tmp_path / "Semantic Output.txt").exists()
        prog.write_text("integer x = @\n", encoding="utf-8")
        assert run_cmd([cli, "check", prog], tmp_path).returncode == 1
        assert not (tmp_path / "Semantic Output.txt").exists(), "stale Semantic Output.txt was left behind"

    print("cli suite ok")


def test_interpreter(build_dir: Path):
    from interpreter_cases import CASES

    cli = exe_path(build_dir, "epsilon")
    banner = "--- running "
    for name, source, stdin, want_out, want_rc, want_err in CASES:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            prog = tmp_path / "case.epl"
            prog.write_text(source, encoding="utf-8", newline="\n")
            res = run_cmd([cli, "run", prog], tmp_path, stdin=stdin)
            assert banner in res.stdout, f"[{name}] the program was not run:\n{res.stdout}\n{res.stderr}"
            got_out = res.stdout.split(banner, 1)[1].split("\n", 1)[1].replace("\r\n", "\n")
            assert got_out == want_out, f"[{name}] stdout differs:\n--- got ---\n{got_out!r}\n--- want ---\n{want_out!r}"
            assert res.returncode == want_rc, f"[{name}] exit {res.returncode}, wanted {want_rc}\n{res.stderr}"
            if want_err:
                assert want_err in res.stderr, f"[{name}] stderr lacks {want_err!r}:\n{res.stderr}"
            else:
                assert res.stderr == "", f"[{name}] unexpected stderr:\n{res.stderr}"
    print(f"interpreter suite ok ({len(CASES)} cases)")
    test_limits(cli)


def test_limits(cli: Path):
    """Size limits and nesting: each must give a clear message, never a crash or silent truncation."""
    def check(source: str, command: str = "check"):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            prog = tmp_path / "limits.epl"
            prog.write_text(source, encoding="utf-8", newline="\n")
            return run_cmd([cli, command, prog], tmp_path)

    # identifier length: 63 is the longest name; 64 is a clear lexical error
    ok = check("integer " + "a" * 63 + " = 1\nprint(" + "a" * 63 + ")\n")
    assert ok.returncode == 0, ok.stdout
    bad = check("integer " + "a" * 64 + " = 1\n")
    assert bad.returncode == 1 and "Identifier is longer than 63 characters" in bad.stdout, bad.stdout

    # integer literal range: 2^63-1 is the largest
    ok = check("integer x = 9223372036854775807\ninteger y = 0000000000000000000000007\n")
    assert ok.returncode == 0, ok.stdout
    for text in ("9223372036854775808", "99999999999999999999"):
        bad = check(f"integer x = {text}\n")
        assert bad.returncode == 1 and "Integer literal is too large" in bad.stdout, bad.stdout

    # a token longer than the shared buffer (127 characters)
    bad = check('string s = "' + "b" * 130 + '"\n')
    assert bad.returncode == 1 and "Token is longer than 127 characters" in bad.stdout, bad.stdout
    ok = check('string s = "' + "b" * 125 + '"\nprint(s)\n', "run")
    assert ok.returncode == 0 and "b" * 125 in ok.stdout

    # deep nesting is a syntax error, not a stack overflow
    ok = run_deep = check("print(" + "(" * 100 + "1" + ")" * 100 + ")\n", "run")
    assert ok.returncode == 0 and "\n1\n" in ok.stdout.replace("\r\n", "\n"), ok.stdout[-200:]
    for source in ("print(" + "(" * 3000 + "1" + ")" * 3000 + ")\n",
                   "integer x = 1\nx = " + "- " * 3000 + "x\n",
                   "integer a = 1\n" + "if a == 1 {\n" * 3000 + "}\n" * 3000):
        bad = check(source)
        assert bad.returncode == 1 and "nested too deeply" in bad.stdout, bad.stdout[-300:]

    # many variables / many statements still work
    ok = check("\n".join(f"integer v{i} = {i}" for i in range(4000)) + "\nprint(v3999)\n", "run")
    assert ok.returncode == 0 and "3999" in ok.stdout
    bad = check("\n".join(f"integer v{i} = {i}" for i in range(4100)) + "\n")
    assert bad.returncode == 1 and bad.stdout.count("symbol table capacity exceeded") == 1, "capacity error should appear once"

    # one big statement is run completely (it used to be silently cut)
    big = "vector v = [" + ", ".join(str(i) for i in range(3000)) + "]\nprint(v[2999])\n"
    ok = check(big, "run")
    assert ok.returncode == 0 and "2999.0" in ok.stdout, ok.stdout[-200:]
    print("limits ok")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--suite", choices=("lexer", "parser", "semantic", "interpreter", "cli", "all"), default="all")
    ap.add_argument("--build-dir", type=Path, default=REPO_ROOT / "build")
    args = ap.parse_args()

    suites = {
        "lexer": test_lexer,
        "parser": test_parser,
        "semantic": test_semantic,
        "interpreter": test_interpreter,
        "cli": test_cli,
    }
    if args.suite == "all":
        for fn in suites.values():
            fn(args.build_dir)
    else:
        suites[args.suite](args.build_dir)


if __name__ == "__main__":
    main()
