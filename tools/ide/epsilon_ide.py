"""Epsilon IDE: a small desktop front end for the real Epsilon lexer and parser.

It never re-implements either program. Every run calls lexer.exe / parser.exe
as a subprocess, reads the files they write (Symbol Table.txt, Parse Tree.txt),
and shows the exact command line plus raw output in the Output tab.

Run:  python epsilon_ide.py        (stdlib only: tkinter)
      or double-click "Epsilon IDE.exe" (built with build_exe.bat)
Keys: Ctrl+O open, Ctrl+S save, F5 run all, F6 lexer, F7 parser
"""
import ctypes
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import tkinter as tk
import tkinter.font as tkfont
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

# As a PyInstaller exe, __file__ points into a temp unpack folder, so look next to the .exe instead.
FROZEN = getattr(sys, "frozen", False)
HERE = Path(sys.executable).parent if FROZEN else Path(__file__).resolve().parent
REPO_ROOT = HERE if FROZEN else HERE.parent.parent
ICON = Path(getattr(sys, "_MEIPASS", HERE)) / "epsilon.ico"


def _find_tool(name):
    exe = f"{name}.exe" if os.name == "nt" else name
    for directory in (REPO_ROOT / "build", REPO_ROOT / "build" / "Release", REPO_ROOT / "build" / "Debug", HERE):
        candidate = directory / exe
        if candidate.exists():
            return candidate
    return REPO_ROOT / "build" / exe


LEXER = _find_tool("epsilon-lexer")
PARSER = _find_tool("epsilon-parser")
SAMPLES = REPO_ROOT / "examples"

# Colour tokens: light, Apple-style neutrals with one accent.
BG, SURFACE, GUTTER = "#F5F5F7", "#FFFFFF", "#FAFAFC"
LINE, LINE_STRONG, TRACK = "#E5E5EA", "#D2D2D7", "#EBEBEF"
TEXT, TEXT2, TEXT3 = "#1D1D1F", "#6E6E73", "#AEAEB2"
ACCENT, ACCENT_HOVER, ACCENT_PRESS = "#0071E3", "#0077ED", "#0062C4"
GREEN, GREEN_BG = "#1E7F38", "#E7F6EC"
RED, RED_BG = "#C9001A", "#FDECEE"
ORANGE, ORANGE_BG = "#A65300", "#FFF3E3"
SEL, ROW_ALT, ERRLINE, CURLINE, FLASH = "#D6E6FB", "#FAFAFC", "#FFF0F0", "#F6F8FC", "#FFF1B8"
NONTERM, TERM, STRING = "#6E3FC9", "#0058B9", "#B4451F"

LEX_ERR = re.compile(r"lexical error \(line (\d+), col (\d+)\): (.*)")
SYN_ERR = re.compile(r"Syntax error on line (\d+): (.*)")
VERDICT = re.compile(r".*The program is (accepted|rejected)\.")
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
QUIET_TOKENS = {"NEWLINE", "LINE_COMMENT", "BLOCK_COMMENT", "EOF"}

S = 1.0  # DPI scale, set once Tk exists

# ---------------------------------------------------------------------------
# Trace recording: run a debug build of the UNCHANGED parser source under gdb
# and record every function call (C line + live variables) for one statement.
# ---------------------------------------------------------------------------
PARSER_SRC = REPO_ROOT / "src" / "parser" / "parser.c"
PARSER_MAIN_SRC = REPO_ROOT / "src" / "parser" / "parser_main.c"
TOKEN_SRC = REPO_ROOT / "src" / "common" / "token.c"
INCLUDE_DIR = REPO_ROOT / "include"
CACHE = Path(os.environ.get("LOCALAPPDATA") or tempfile.gettempdir()) / "EpsilonIDE"
TRACE_STOPS = ["collectStatement", "addToStatement", "parseCollectedStatement",
               "matchToken", "syntaxError", "recoverFromError"]

GDB_SCRIPT = r'''
import gdb, json, os  # gdb's embedded Python has no struct/traceback
A = json.load(open(os.environ["EPS_TRACE_ARGS"], encoding="utf-8"))
result = {}
try:
    gdb.execute("set pagination off"); gdb.execute("set confirm off")
    inf = None
    def ev(e): return gdb.parse_and_eval(e)
    def addr(e): return int(ev("(unsigned long long)&" + e))
    def ints(e, n):
        b = bytes(inf.read_memory(addr(e), 4 * n)) if n > 0 else b""
        return [int.from_bytes(b[i:i + 4], "little", signed=True) for i in range(0, len(b), 4)]
    def strs(e, n, w):
        if n <= 0: return []
        b = bytes(inf.read_memory(addr(e), n * w))
        return [b[i * w:(i + 1) * w].split(b"\0", 1)[0].decode("utf-8", "replace") for i in range(n)]
    def alive(): return inf is not None and inf.pid != 0
    def cont():
        gdb.execute("continue", to_string=True)
    def start():
        global inf
        gdb.execute('run "Symbol Table.txt" > NUL', to_string=True)
        inf = gdb.selected_inferior()

    # Pass 1: stop where collectStatement returns; note each statement's line range.
    bps = [gdb.Breakpoint("parser.c:%d" % n, internal=True) for n in A["returns"]]
    start()
    names = [ev("epsilon_token_names[%d]" % i).string() for i in range(int(ev("sizeof(epsilon_token_names)/sizeof(epsilon_token_names[0])")))]
    def tname(t): return names[t] if 0 <= t < len(names) else str(t)
    LEX = int(ev("sizeof(statementLexeme[0])")); LABEL = int(ev("sizeof(nodeLabel[0])"))
    stmts = []
    while alive():
        n = int(ev("statementLength"))
        types, lines = ints("statementType", n), ints("statementLine", n)
        if not types or tname(types[0]) == "EOF": break
        stmts.append((min(lines), max(lines)))
        cont()
    for b in bps: b.delete()
    result["count"] = len(stmts)
    if not stmts:
        result.update(index=0, lines=[0, 0], steps=[])
        raise StopIteration
    if A["index"]:
        k = A["index"]
    else:
        L = A["line"]
        k = next((i for i, (a, b) in enumerate(stmts, 1) if a <= L <= b), None) \
            or next((i for i, (a, b) in enumerate(stmts, 1) if a > L), len(stmts))
    k = max(1, min(k, len(stmts)))
    result.update(index=k, lines=list(stmts[k - 1]))

    # Pass 2: skip to statement k's collect, then stop everywhere until statement k+1 starts.
    gdb.execute("kill")
    first = gdb.Breakpoint("collectStatement", internal=True)
    first.ignore_count = k - 1
    start()
    first.delete()
    returns = set(A["returns"])
    for name in A["stops"]: gdb.Breakpoint(name, internal=True)
    for n in returns: gdb.Breakpoint("parser.c:%d" % n, internal=True)
    steps, parsing = [], False
    errors_before = int(ev("errorCount"))
    MSG = int(ev("sizeof(errorText[0])"))
    gdb.Breakpoint("sortErrorsByLine", internal=True)  # main() reaches this after the last statement

    def snap(fn, line, kind, stack, args):
        n = int(ev("statementLength"))
        stmt = [list(x) for x in zip(map(tname, ints("statementType", n)), strs("statementLexeme", n, LEX),
                                     ints("statementLine", n))]
        tree = []
        if parsing:
            nc = int(ev("nodeCount"))
            labels, child, sib = strs("nodeLabel", nc, LABEL), ints("nodeFirstChild", nc), ints("nodeNextSibling", nc)
            parent = [-1] * nc
            for p in range(nc):
                c = child[p]
                while 0 <= c < nc:
                    parent[c] = p; c = sib[c]
            tree = [[labels[i], parent[i]] for i in range(nc)]
        ec = int(ev("errorCount"))
        return {"fn": fn, "line": line, "kind": kind, "stack": stack, "args": args, "stmt": stmt, "tree": tree,
                "errors": [[l, m] for l, m in zip(ints("errorLine", ec)[errors_before:],
                                                   strs("errorText", ec, MSG)[errors_before:])],
                "vars": {
                    "tokenType": tname(int(ev("tokenType"))), "lexeme": strs("lexeme", 1, LEX)[0],
                    "tokenLine": int(ev("tokenLine")), "statementPosition": int(ev("statementPosition")),
                    "statementLength": n, "groupDepth": int(ev("groupDepth")),
                    "panicMode": int(ev("panicMode")), "errorCount": ec,
                    "readType": tname(int(ev("readType"))), "readLexeme": strs("readLexeme", 1, LEX)[0],
                    "readLine": int(ev("readLine"))}}

    while alive() and len(steps) < 4000:
        fr = gdb.selected_frame(); fn = fr.name(); line = fr.find_sal().line
        kind = "return" if fn == "collectStatement" and line in returns else "enter"
        if (fn == "collectStatement" and kind == "enter" and steps) or fn == "sortErrorsByLine":
            steps.append(snap("done", 0, "done", [], {}))  # statement finished: final tree + its errors
            break
        if fn == "parse_statement": parsing = True
        stack, f = [], fr
        while f is not None and f.name() not in (None, "main"):
            stack.append(f.name()); f = f.older()
        args = {}
        try:
            for sym in fr.block():
                if not sym.is_argument: continue
                val = sym.value(fr)
                if val.type.strip_typedefs().code == gdb.TYPE_CODE_PTR:
                    args[sym.name] = val.string(length=60)  # const char * (keyword, name, format)
                else:
                    args[sym.name] = int(val)
        except Exception:
            pass
        steps.append(snap(fn, line, kind, stack[::-1], args))
        cont()
    result["steps"] = steps
except StopIteration:
    pass
except Exception as e:
    result = {"error": "%s: %s" % (type(e).__name__, e)}
try:
    gdb.execute("kill")
except Exception:
    pass
json.dump(result, open(A["out"], "w", encoding="utf-8"))
'''


def find_toolchain():
    gcc, gdb = shutil.which("gcc"), shutil.which("gdb")
    return (gcc, gdb) if gcc and gdb else None


def c_functions(lines):
    """{name: (first_line, last_line)} for every top-level C function (1-based)."""
    found, current = {}, None
    for i, text in enumerate(lines, 1):
        m = re.match(r"^[A-Za-z][\w \*]*?\b(\w+)\([^;]*\)\s*\{\s*$", text)
        if m:
            current = m.group(1)
            found[current] = [i, i]
        elif current and text.startswith("}"):
            found[current][1] = i
            current = None
    return {k: tuple(v) for k, v in found.items()}


def _short_path(p):
    buf = ctypes.create_unicode_buffer(1024)
    n = ctypes.windll.kernel32.GetShortPathNameW(str(p), buf, 1024)
    return buf.value if n else str(p)


def build_trace_parser():
    """Compile the parser source with debug info (cached until sources change)."""
    CACHE.mkdir(parents=True, exist_ok=True)
    exe = CACHE / "parser_trace.exe"
    deps = [PARSER_SRC, PARSER_MAIN_SRC, TOKEN_SRC, INCLUDE_DIR / "epsilon" / "token.h", INCLUDE_DIR / "epsilon" / "parser.h"]
    newest = max(p.stat().st_mtime for p in deps)
    if exe.exists() and exe.stat().st_mtime >= newest:
        return exe
    gcc = find_toolchain()[0]
    lib = _short_path(Path(gcc).parent.parent).replace("\\", "/") + "/x86_64-w64-mingw32/lib/"
    r = subprocess.run([gcc, "-g", "-O0", f"-B{lib}", f"-I{INCLUDE_DIR}", "-o", str(exe),
                        str(PARSER_SRC), str(PARSER_MAIN_SRC), str(TOKEN_SRC)], cwd=CACHE,
                       capture_output=True, timeout=120, creationflags=NO_WINDOW)
    if r.returncode != 0:
        raise RuntimeError("Could not compile the trace build of the parser:\n"
                           + r.stderr.decode("utf-8", "replace")[-1500:])
    return exe


def record_trace(symtab, line=None, index=None):
    """Trace one statement (the one covering `line`, or the `index`-th, 1-based) of the real parser."""
    exe, gdb = build_trace_parser(), find_toolchain()[1]
    work = CACHE / "run"  # a private copy, so the user's Parse Tree.txt is never touched
    work.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(symtab, work / "Symbol Table.txt")
    src = PARSER_SRC.read_text(encoding="utf-8", errors="replace").splitlines()
    fns = c_functions(src)
    first, last = fns["collectStatement"]
    out, args_file, script = work / "trace.json", work / "args.json", work / "trace_gdb.py"
    out.unlink(missing_ok=True)
    args_file.write_text(json.dumps({
        "line": line, "index": index, "out": str(out),
        "returns": [i for i in range(first, last + 1) if src[i - 1].strip().startswith("return")],
        "stops": TRACE_STOPS + sorted(n for n in fns if n.startswith("parse_"))}), encoding="utf-8")
    script.write_text(GDB_SCRIPT, encoding="utf-8")
    r = subprocess.run([gdb, "-nx", "-q", "--batch", "-x", str(script), str(exe)], cwd=work,
                       env=dict(os.environ, EPS_TRACE_ARGS=str(args_file)), capture_output=True,
                       timeout=180, creationflags=NO_WINDOW)
    if not out.exists():
        raise RuntimeError("gdb did not produce a trace:\n" + (r.stdout + r.stderr).decode("utf-8", "replace")[-1500:])
    data = json.loads(out.read_text(encoding="utf-8"))
    if "error" in data:
        raise RuntimeError(data["error"])
    return data


def px(n):
    return int(round(n * S))


class Btn(tk.Label):
    """Flat button: feedback on press, commits on release only if still inside."""

    STYLES = {
        "plain": dict(bg=SURFACE, fg=TEXT, hover="#F2F2F4", press="#E4E4E9", border=LINE_STRONG),
        "primary": dict(bg=ACCENT, fg="#FFFFFF", hover=ACCENT_HOVER, press=ACCENT_PRESS, border=ACCENT),
    }

    def __init__(self, parent, text, command, font, kind="plain"):
        super().__init__(parent, text=text, font=font, padx=px(14), pady=px(5), bd=0, highlightthickness=1)
        self.s, self.command, self.enabled, self.hover = self.STYLES[kind], command, True, False
        self.bind("<Enter>", lambda e: self._set_hover(True))
        self.bind("<Leave>", lambda e: self._set_hover(False))
        self.bind("<ButtonPress-1>", lambda e: self.enabled and self._paint(pressed=True))
        self.bind("<ButtonRelease-1>", self._release)
        self._paint()

    def _set_hover(self, on):
        self.hover = on
        self._paint()

    def _release(self, e):
        self._paint()
        if self.enabled and 0 <= e.x < self.winfo_width() and 0 <= e.y < self.winfo_height():
            self.command()

    def set_enabled(self, on):
        self.enabled = on
        self._paint()

    def _paint(self, pressed=False):
        s = self.s
        if not self.enabled:
            bg, fg, border = s["bg"], TEXT3, LINE
        else:
            bg = s["press"] if pressed else s["hover"] if self.hover else s["bg"]
            fg, border = s["fg"], s["border"]
        self.config(bg=bg, fg=fg, highlightbackground=border, highlightcolor=border,
                    cursor="hand2" if self.enabled else "arrow")


class Segmented(tk.Frame):
    """macOS-style segmented control. Selects on press for instant response."""

    def __init__(self, parent, items, on_change, font):
        super().__init__(parent, bg=TRACK, padx=px(2), pady=px(2))
        self.segs = {}
        for key, label in items:
            seg = tk.Label(self, text=label, font=font, padx=px(12), pady=px(3), cursor="hand2",
                           highlightthickness=1, bd=0)
            seg.pack(side="left", padx=(0, px(2)))
            seg.bind("<ButtonPress-1>", lambda e, k=key: on_change(k))
            self.segs[key] = seg

    def select(self, key):
        for k, seg in self.segs.items():
            on = k == key
            seg.config(bg=SURFACE if on else TRACK, fg=TEXT if on else TEXT2,
                       highlightbackground="#DCDCE1" if on else TRACK, highlightcolor="#DCDCE1" if on else TRACK)

    def set_label(self, key, text):
        self.segs[key].config(text=text)


def card(parent):
    return tk.Frame(parent, bg=SURFACE, bd=0, highlightthickness=1, highlightbackground=LINE, highlightcolor=LINE)


TREE_PATTERNS = ((r"[│├└─]+", "box"), (r"<[a-z_]+>", "nonterm"), (r"\b[A-Z][A-Z0-9_]+\b", "term"), (r"'[^']*'", "str"))


def color_tree_line(t, n, line):
    """Colour one parse-tree line of Text widget t (tags: box, nonterm, term, str)."""
    for pattern, tag in TREE_PATTERNS:
        for m in re.finditer(pattern, line):
            t.tag_add(tag, f"{n}.{m.start()}", f"{n}.{m.end()}")


def pick_font(*families):
    have = set(tkfont.families())
    return next((f for f in families if f in have), "TkDefaultFont")


class App:
    def __init__(self, root):
        self.root = root
        self.path = None          # Path of the .epl being edited
        self.crlf = False         # keep the file's original line endings on save
        self.dirty = False
        self.loading = False
        self.symtab = None        # Path to Symbol Table.txt from the last lexer run (None = parser disabled)
        self.sym_rows, self.problems, self.err_lines = [], {}, set()
        self.lex_errors, self.syn_errors = [], []
        self.trace_win, self.tracing = None, False

        self._fonts()
        self._style()
        self._build()
        self._bind_keys()
        root.protocol("WM_DELETE_WINDOW", self.quit)

        sample = SAMPLES / "sampleValidProgram.epl"
        if sample.exists():
            self.open_file(sample)
        else:
            self._reset_results()
            self._update_title()

    # ---------- setup ----------
    def _fonts(self):
        ui = pick_font("Segoe UI Variable Text", "Segoe UI")
        disp = pick_font("Segoe UI Variable Display", "Segoe UI")
        mono = pick_font("Cascadia Mono", "Consolas", "Courier New")
        self.f_ui, self.f_ui_b = (ui, 10), (ui, 10, "bold")
        self.f_small, self.f_small_b = (ui, 9), (ui, 9, "bold")
        self.f_title, self.f_logo = (disp, 12, "bold"), (disp, 20, "bold")
        self.mono = tkfont.Font(family=mono, size=10)
        self.mono_s = tkfont.Font(family=mono, size=9)
        self.ui_font = tkfont.Font(family=ui, size=10)

    def _style(self):
        st = ttk.Style(self.root)
        st.theme_use("clam")
        for orient, sticky in (("Vertical", "ns"), ("Horizontal", "ew")):
            name = f"Slim.{orient}.TScrollbar"
            st.layout(name, [(f"{orient}.Scrollbar.trough", {"sticky": sticky, "children": [
                (f"{orient}.Scrollbar.thumb", {"expand": "1", "sticky": "nswe"})]})])
            st.configure(name, troughcolor=SURFACE, background="#D1D1D6", bordercolor=SURFACE,
                         lightcolor="#D1D1D6", darkcolor="#D1D1D6", gripcount=0, arrowsize=px(9))
            st.map(name, background=[("active", "#B8B8BE")])
        st.configure("Treeview.Heading", background=SURFACE, foreground=TEXT2, relief="flat",
                     borderwidth=0, font=self.f_small_b, padding=(px(8), px(6)))
        st.map("Treeview.Heading", background=[("active", SURFACE)])
        for name, font in (("Sym.Treeview", self.mono_s), ("Prob.Treeview", self.ui_font)):
            st.layout(name, [("Treeview.treearea", {"sticky": "nswe"})])
            st.configure(name, background=SURFACE, fieldbackground=SURFACE, foreground=TEXT, borderwidth=0,
                         font=font, rowheight=font.metrics("linespace") + px(10))
            st.map(name, background=[("selected", SEL)], foreground=[("selected", TEXT)])

    def _build(self):
        r = self.root
        r.configure(bg=BG)

        # Header: identity on the left, actions on the right (in run order).
        hdr = tk.Frame(r, bg=SURFACE, padx=px(16), pady=px(10))
        hdr.pack(fill="x")
        tk.Frame(r, bg=LINE, height=1).pack(fill="x")
        # Tools are packed first so a long file path can never push them off-screen.
        tools = tk.Frame(hdr, bg=SURFACE)
        tools.pack(side="right")
        tk.Label(hdr, text="ε", font=self.f_logo, fg=ACCENT, bg=SURFACE).pack(side="left")
        names = tk.Frame(hdr, bg=SURFACE)
        names.pack(side="left", padx=(px(10), px(16)), fill="x", expand=True)
        top = tk.Frame(names, bg=SURFACE)
        top.pack(anchor="w")
        self.name_lbl = tk.Label(top, font=self.f_title, fg=TEXT, bg=SURFACE)
        self.name_lbl.pack(side="left")
        self.edited_lbl = tk.Label(top, font=self.f_small, fg=TEXT3, bg=SURFACE)
        self.edited_lbl.pack(side="left", padx=(px(6), 0))
        self.path_lbl = tk.Label(names, font=self.f_small, fg=TEXT2, bg=SURFACE, anchor="w")
        self.path_lbl.pack(anchor="w")

        Btn(tools, "Open", self.open_file, self.f_ui).pack(side="left")
        Btn(tools, "Save", self.save, self.f_ui).pack(side="left", padx=(px(6), 0))
        tk.Frame(tools, bg=LINE, width=1, height=px(24)).pack(side="left", padx=px(12))
        self.b_lex = Btn(tools, "1 · Run Lexer", self.run_lexer, self.f_ui)
        self.b_lex.pack(side="left")
        self.b_par = Btn(tools, "2 · Run Parser", self.run_parser, self.f_ui)
        self.b_par.pack(side="left", padx=(px(6), 0))
        self.b_all = Btn(tools, "▶  Run All", self.run_all, self.f_ui_b, kind="primary")
        self.b_all.pack(side="left", padx=(px(6), 0))
        tk.Frame(tools, bg=LINE, width=1, height=px(24)).pack(side="left", padx=px(12))
        self.b_trace = Btn(tools, "◎  Trace", self.start_trace, self.f_ui)
        self.b_trace.pack(side="left")

        # Status bar (packed before the body so it keeps its strip at the bottom).
        status = tk.Frame(r, bg=BG, padx=px(16), pady=px(5))
        status.pack(side="bottom", fill="x")
        tk.Label(status, text=f"Runs the real {LEXER.name} and {PARSER.name} from build/", font=self.f_small,
                 fg=TEXT3, bg=BG).pack(side="left")
        tk.Label(status, text="Ctrl+O Open   ·   Ctrl+S Save   ·   F5 Run All   ·   F6 Lexer   ·   F7 Parser   ·   F8 Trace the statement at the cursor",
                 font=self.f_small, fg=TEXT3, bg=BG).pack(side="right")

        body = tk.Frame(r, bg=BG, padx=px(12), pady=px(12))
        body.pack(fill="both", expand=True)
        pane_opts = dict(bg=BG, bd=0, sashwidth=px(10), sashrelief="flat", opaqueresize=True)
        self.vpane = tk.PanedWindow(body, orient="vertical", **pane_opts)
        self.vpane.pack(fill="both", expand=True)
        self.hpane = tk.PanedWindow(self.vpane, orient="horizontal", **pane_opts)
        self.vpane.add(self.hpane, stretch="always", minsize=px(240))

        self.hpane.add(self._build_editor(self.hpane), stretch="always", minsize=px(320))
        self.hpane.add(self._build_results(self.hpane), stretch="always", minsize=px(320))
        self.vpane.add(self._build_problems(self.vpane), stretch="never", minsize=px(130))

    def _card_header(self, parent):
        h = tk.Frame(parent, bg=SURFACE, height=px(44), padx=px(12))
        h.pack(fill="x")
        h.pack_propagate(False)
        tk.Frame(parent, bg=LINE, height=1).pack(fill="x")
        return h

    def _scrolled(self, parent, widget, horizontal=True):
        parent.grid_rowconfigure(0, weight=1)
        parent.grid_columnconfigure(0, weight=1)
        widget.grid(row=0, column=0, sticky="nsew")
        vs = ttk.Scrollbar(parent, orient="vertical", style="Slim.Vertical.TScrollbar", command=widget.yview)
        vs.grid(row=0, column=1, sticky="ns")
        widget.configure(yscrollcommand=vs.set)
        if horizontal:
            hs = ttk.Scrollbar(parent, orient="horizontal", style="Slim.Horizontal.TScrollbar", command=widget.xview)
            hs.grid(row=1, column=0, sticky="ew")
            widget.configure(xscrollcommand=hs.set)
        return vs

    def _readonly_text(self, parent, font):
        return tk.Text(parent, wrap="none", font=font, bg=SURFACE, fg=TEXT, relief="flat", bd=0,
                       highlightthickness=0, padx=px(12), pady=px(10), selectbackground=SEL,
                       inactiveselectbackground=SEL, selectforeground=TEXT, cursor="arrow", state="disabled")

    def _build_editor(self, parent):
        c = card(parent)
        h = self._card_header(c)
        tk.Label(h, text="Source", font=self.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        self.pos_lbl = tk.Label(h, text="Ln 1, Col 1", font=self.f_small, fg=TEXT2, bg=SURFACE)
        self.pos_lbl.pack(side="right")
        self.stale_lbl = tk.Label(h, font=self.f_small, fg=ORANGE, bg=SURFACE)
        self.stale_lbl.pack(side="right", padx=(0, px(12)))

        area = tk.Frame(c, bg=SURFACE)
        area.pack(fill="both", expand=True)
        area.grid_rowconfigure(0, weight=1)
        area.grid_columnconfigure(1, weight=1)
        self.gutter = tk.Canvas(area, bg=GUTTER, bd=0, highlightthickness=0, width=px(48))
        self.gutter.grid(row=0, column=0, sticky="ns")
        t = self.text = tk.Text(
            area, wrap="none", undo=True, maxundo=-1, font=self.mono, bg=SURFACE, fg=TEXT,
            insertbackground=ACCENT, insertwidth=2, selectbackground=SEL, inactiveselectbackground=SEL,
            selectforeground=TEXT, relief="flat", bd=0, highlightthickness=0, padx=px(12), pady=px(10),
            spacing1=px(2), spacing3=px(2), tabs=(self.mono.measure("    "),))
        t.grid(row=0, column=1, sticky="nsew")
        vs = ttk.Scrollbar(area, orient="vertical", style="Slim.Vertical.TScrollbar", command=t.yview)
        vs.grid(row=0, column=2, sticky="ns")
        hs = ttk.Scrollbar(area, orient="horizontal", style="Slim.Horizontal.TScrollbar", command=t.xview)
        hs.grid(row=1, column=1, sticky="ew")
        t.configure(yscrollcommand=lambda *a: (vs.set(*a), self.redraw_gutter()), xscrollcommand=hs.set)

        t.tag_configure("curline", background=CURLINE)
        t.tag_configure("errline", background=ERRLINE)
        t.tag_configure("flash", background=FLASH)
        t.tag_lower("curline")
        t.tag_raise("sel")

        t.bind("<<Modified>>", self._on_modified)
        t.bind("<KeyRelease>", self.update_cursor)
        t.bind("<ButtonRelease-1>", self.update_cursor)
        t.bind("<Configure>", self.redraw_gutter)
        t.bind("<Tab>", lambda e: (t.insert("insert", "    "), "break")[1])
        t.bind("<Return>", self._newline_keep_indent)
        self.gutter.bind("<MouseWheel>", lambda e: t.yview_scroll(int(-e.delta / 40), "units"))
        return c

    def _build_results(self, parent):
        c = card(parent)
        h = self._card_header(c)
        self.tabs = Segmented(h, [("sym", "Symbol Table"), ("tree", "Parse Tree"), ("out", "Output")],
                              self.show_tab, self.f_small_b)
        self.tabs.pack(side="left", pady=px(8))
        self.src_lbl = tk.Label(h, font=self.f_small, fg=TEXT3, bg=SURFACE)
        self.src_lbl.pack(side="right")

        stack = tk.Frame(c, bg=SURFACE)
        stack.pack(fill="both", expand=True)
        stack.grid_rowconfigure(0, weight=1)
        stack.grid_columnconfigure(0, weight=1)
        self.pages, self.placeholders = {}, {}

        # Symbol table
        p = tk.Frame(stack, bg=SURFACE)
        cols = ("n", "line", "col", "token", "lexeme")
        self.sym = ttk.Treeview(p, columns=cols, show="headings", style="Sym.Treeview", selectmode="browse")
        for key, title, w, anchor, stretch in (("n", "#", 56, "center", False), ("line", "LINE", 60, "center", False),
                                               ("col", "COL", 60, "center", False), ("token", "TOKEN", 170, "w", False),
                                               ("lexeme", "LEXEME", 260, "w", True)):
            self.sym.heading(key, text=title, anchor=anchor)
            self.sym.column(key, width=px(w), minwidth=px(40), anchor=anchor, stretch=stretch)
        self.sym.tag_configure("alt", background=ROW_ALT)
        self.sym.tag_configure("quiet", foreground=TEXT3)
        self.sym.tag_configure("err", foreground=RED, background=ERRLINE)
        self._scrolled(p, self.sym)
        self.sym.bind("<<TreeviewSelect>>", self._on_sym_select)
        self._add_page("sym", p, stack, "Run the lexer to see every token it found.")

        # Parse tree
        p = tk.Frame(stack, bg=SURFACE)
        self.tree_txt = self._readonly_text(p, self.mono_s)
        for tag, fg in (("box", TEXT3), ("nonterm", NONTERM), ("term", TERM), ("str", STRING)):
            self.tree_txt.tag_configure(tag, foreground=fg)
        self.tree_txt.tag_configure("err", foreground=RED)
        self.tree_txt.tag_configure("verdict", font=(self.mono_s.actual("family"), 9, "bold"))
        self._scrolled(p, self.tree_txt)
        self._add_page("tree", p, stack, "Run the parser to build the parse tree.")

        # Output log
        p = tk.Frame(stack, bg=SURFACE)
        self.out_txt = self._readonly_text(p, self.mono_s)
        self.out_txt.tag_configure("cmd", foreground=ACCENT, font=(self.mono_s.actual("family"), 9, "bold"))
        self.out_txt.tag_configure("meta", foreground=TEXT2)
        self.out_txt.tag_configure("err", foreground=RED)
        self._scrolled(p, self.out_txt)
        self._add_page("out", p, stack, "Each run shows the exact command and the program's raw output here.")

        self.show_tab("sym")
        return c

    def _add_page(self, key, page, stack, empty_msg):
        page.grid(row=0, column=0, sticky="nsew", in_=stack)
        ph = tk.Label(page, text=empty_msg, font=self.f_ui, fg=TEXT3, bg=SURFACE)
        self.pages[key], self.placeholders[key] = page, ph

    def _build_problems(self, parent):
        c = card(parent)
        h = self._card_header(c)
        tk.Label(h, text="Problems", font=self.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        self.count_lbl = tk.Label(h, font=self.f_small, fg=TEXT2, bg=SURFACE)
        self.count_lbl.pack(side="left", padx=(px(8), 0))

        self.banner = tk.Frame(c, padx=px(12), pady=px(6))
        self.banner.pack(fill="x", padx=px(12), pady=(px(8), px(2)))
        self.banner_icon = tk.Label(self.banner, font=self.f_ui_b)
        self.banner_icon.pack(side="left")
        self.banner_txt = tk.Label(self.banner, font=self.f_ui, anchor="w", justify="left")
        self.banner_txt.pack(side="left", padx=(px(8), 0), fill="x")

        p = tk.Frame(c, bg=SURFACE)
        p.pack(fill="both", expand=True, padx=(px(4), 0))
        self.prob = ttk.Treeview(p, columns=("loc", "msg"), show="tree headings", style="Prob.Treeview",
                                 selectmode="browse")
        for key, title, w, stretch in (("#0", "STAGE", 120, False), ("loc", "LINE", 80, False),
                                       ("msg", "MESSAGE", 500, True)):
            self.prob.heading(key, text=title, anchor="w")
            self.prob.column(key, width=px(w), anchor="w", stretch=stretch)
        # Colour lives in a small dot, so the message text stays calm and readable.
        self.dots = {"lex": self._dot(ORANGE), "syn": self._dot(RED)}
        self._scrolled(p, self.prob, horizontal=False)
        self.prob.bind("<<TreeviewSelect>>", self._on_problem_select)
        return c

    def _dot(self, color):
        d = px(14)
        img = tk.PhotoImage(width=d, height=d)
        c, r = (d - 1) / 2, px(4)
        for y in range(d):
            for x in range(d):
                if (x - c) ** 2 + (y - c) ** 2 <= r * r:
                    img.put(color, to=(x, y, x + 1, y + 1))
        return img

    def _bind_keys(self):
        keys = {"<Control-o>": self.open_file, "<Control-s>": self.save, "<Control-S>": lambda: self.save(ask=True),
                "<F5>": self.run_all, "<F6>": self.run_lexer, "<F7>": self.run_parser,
                "<F8>": self.start_trace}
        for seq, fn in keys.items():
            self.root.bind(seq, lambda e, fn=fn: fn())
            # Text's own class binds Ctrl+O to "open line"; stop it there.
            self.text.bind(seq, lambda e, fn=fn: (fn(), "break")[1])

    def place_sashes(self):
        self.root.update_idletasks()
        self.hpane.sash_place(0, int(self.hpane.winfo_width() * 0.5), 0)
        self.vpane.sash_place(0, 0, max(px(240), int(self.vpane.winfo_height() * 0.64)))

    # ---------- editor ----------
    def redraw_gutter(self, *_):
        g, t = self.gutter, self.text
        g.delete("all")
        lines = int(t.index("end-1c").split(".")[0])
        width = self.mono.measure("0" * max(3, len(str(lines)))) + px(30)
        if int(g["width"]) != width:
            g.config(width=width)
        ascent = self.mono.metrics("ascent")
        cur = int(t.index("insert").split(".")[0])
        i = t.index("@0,0 linestart")
        while True:
            d = t.dlineinfo(i)
            if d is None:
                break
            ln = int(i.split(".")[0])
            y = d[1] + d[4] - ascent  # top of glyphs, aligned to the text baseline
            err = ln in self.err_lines
            if err:
                cy, r = y + ascent * 0.62, px(3)
                g.create_oval(px(8) - r, cy - r, px(8) + r, cy + r, fill=RED, outline="")
            g.create_text(width - px(12), y, anchor="ne", text=str(ln), font=self.mono,
                          fill=RED if err else TEXT if ln == cur else TEXT3)
            nxt = t.index(f"{i}+1line")
            if nxt == i:
                break
            i = nxt
        g.create_line(width - 1, 0, width - 1, g.winfo_height(), fill=LINE)

    def update_cursor(self, *_):
        t = self.text
        ln, col = t.index("insert").split(".")
        self.pos_lbl.config(text=f"Ln {ln}, Col {int(col) + 1}")
        t.tag_remove("curline", "1.0", "end")
        t.tag_add("curline", "insert linestart", "insert lineend+1c")
        self.redraw_gutter()

    def _newline_keep_indent(self, _):
        line = self.text.get("insert linestart", "insert")
        indent = line[: len(line) - len(line.lstrip(" \t"))]
        self.text.insert("insert", "\n" + indent)
        self.text.see("insert")
        self.update_cursor()
        return "break"

    def _on_modified(self, _):
        if not self.text.edit_modified():
            return
        self.text.edit_modified(False)
        if self.loading:
            return
        if not self.dirty:
            self.dirty = True
            self._update_title()
        if self.symtab or self.err_lines:  # results now describe older code
            self.symtab = None
            self.err_lines = set()
            for tag in ("errline", "flash"):
                self.text.tag_remove(tag, "1.0", "end")
            self.stale_lbl.config(text="Edited since last run")
            self.set_banner("neutral", "The code changed after the last run. Press Run All (F5) to check it again.")
            self._refresh_buttons()

    def goto(self, line, col=None, length=0):
        t = self.text
        idx = f"{line}.{max(col - 1, 0) if col else 0}"
        t.tag_remove("flash", "1.0", "end")
        t.tag_add("flash", idx, f"{idx}+{length}c" if length else f"{idx} lineend")
        t.mark_set("insert", idx)
        t.see(idx)
        self.update_cursor()

    # ---------- files ----------
    def _update_title(self):
        name = self.path.name if self.path else "Untitled.epl"
        self.name_lbl.config(text=name)
        self.edited_lbl.config(text="Edited" if self.dirty else "")
        folder = "Not saved yet"
        if self.path:
            try:
                folder = self.path.parent.relative_to(HERE).as_posix()
            except ValueError:
                folder = str(self.path.parent)
            if len(folder) > 70:  # keep the header calm; the full path is in the Output tab
                folder = "…" + folder[-69:]
        self.path_lbl.config(text=folder)
        self.root.title(f"{name}{' (edited)' if self.dirty else ''} · Epsilon IDE")

    def _confirm_discard(self):
        if not self.dirty:
            return True
        name = self.path.name if self.path else "Untitled.epl"
        answer = messagebox.askyesnocancel("Save changes?", f"Do you want to save the changes you made to {name}?")
        return False if answer is None else (self.save() if answer else True)

    def open_file(self, path=None):
        if not self._confirm_discard():
            return
        if path is None:
            path = filedialog.askopenfilename(
                title="Open Epsilon program", initialdir=self.path.parent if self.path else SAMPLES,
                filetypes=[("Epsilon source", "*.epl"), ("All files", "*.*")])
            if not path:
                return
        path = Path(path)
        try:
            raw = path.read_bytes()
        except OSError as e:
            messagebox.showerror("Couldn't open file", str(e))
            return
        try:
            content = raw.decode("utf-8")
        except UnicodeDecodeError:
            content = raw.decode("latin-1")
        self.crlf = b"\r\n" in raw
        self.loading = True
        self.text.delete("1.0", "end")
        self.text.insert("1.0", content.replace("\r\n", "\n"))
        self.text.edit_reset()
        self.text.edit_modified(False)
        self.loading = False
        self.path, self.dirty = path, False
        self.text.mark_set("insert", "1.0")
        self.text.see("1.0")
        self._reset_results()
        self._update_title()
        self.update_cursor()

    def save(self, ask=False):
        if ask or not self.path:
            p = filedialog.asksaveasfilename(
                title="Save Epsilon program", defaultextension=".epl",
                initialdir=self.path.parent if self.path else SAMPLES,
                initialfile=self.path.name if self.path else "Untitled.epl",
                filetypes=[("Epsilon source", "*.epl")])
            if not p:
                return False
            self.path = Path(p)
        elif not self.dirty:
            return True
        try:
            with open(self.path, "w", encoding="utf-8", newline="\r\n" if self.crlf else "\n") as f:
                f.write(self.text.get("1.0", "end-1c"))
        except OSError as e:
            messagebox.showerror("Couldn't save file", str(e))
            return False
        self.dirty = False
        self._update_title()
        return True

    def quit(self):
        if self._confirm_discard():
            self.root.destroy()

    # ---------- results ----------
    def show_tab(self, key):
        self.current_tab = key
        self.tabs.select(key)
        self.pages[key].tkraise()
        self._update_src_label()

    def _update_src_label(self):
        names = {"sym": "Symbol Table.txt", "tree": "Parse Tree.txt"}
        key = getattr(self, "current_tab", "sym")
        shown = key in names and not self.placeholders[key].winfo_ismapped()
        self.src_lbl.config(text=f"from {names[key]}" if shown else "")

    def _placeholder(self, key, show):
        ph = self.placeholders[key]
        if show:
            ph.place(relx=0.5, rely=0.45, anchor="center")
            ph.lift()
        else:
            ph.place_forget()

    def _set_readonly(self, widget, content=""):
        widget.config(state="normal")
        widget.delete("1.0", "end")
        widget.insert("1.0", content)
        widget.config(state="disabled")

    def set_banner(self, kind, msg):
        bg, fg, icon = {"neutral": (BG, TEXT2, "•"), "info": (BG, TEXT, "✓"), "ok": (GREEN_BG, GREEN, "✓"),
                        "warn": (ORANGE_BG, ORANGE, "!"), "bad": (RED_BG, RED, "✕")}[kind]
        self.banner.config(bg=bg)
        self.banner_icon.config(bg=bg, fg=fg, text=icon)
        self.banner_txt.config(bg=bg, fg=fg if kind != "info" else TEXT, text=msg)

    def _reset_results(self):
        self.symtab, self.sym_rows, self.err_lines = None, [], set()
        self.lex_errors, self.syn_errors = [], []
        self.sym.delete(*self.sym.get_children())
        self._set_readonly(self.tree_txt)
        self._set_readonly(self.out_txt)
        for key in self.placeholders:
            self._placeholder(key, True)
        self.tabs.set_label("sym", "Symbol Table")
        self.stale_lbl.config(text="")
        self._fill_problems()
        self.set_banner("neutral", "Not checked yet. Press Run All (F5) to lex and parse this program.")
        self._refresh_buttons()
        self._update_src_label()

    def _refresh_buttons(self, busy=False):
        self.b_lex.set_enabled(not busy)
        self.b_all.set_enabled(not busy)
        self.b_par.set_enabled(not busy and self.symtab is not None)

    def _fill_problems(self):
        self.prob.delete(*self.prob.get_children())
        self.problems = {}
        items = [(ln, 0, "lex", "Lexical", f"{ln}:{col}", msg, col) for ln, col, msg in self.lex_errors]
        items += [(ln, 1, "syn", "Syntax", str(ln), msg, None) for ln, msg in self.syn_errors]
        for i, (ln, _, tag, stage, loc, msg, col) in enumerate(sorted(items)):
            iid = self.prob.insert("", "end", text=f" {stage}", image=self.dots[tag], values=(loc, msg))
            self.problems[iid] = (ln, col)
        n = len(items)
        self.count_lbl.config(text="" if not n else f"{n} issue{'s' if n != 1 else ''}")
        self.err_lines = {ln for ln, *_ in items}
        self.text.tag_remove("errline", "1.0", "end")
        for ln in self.err_lines:
            self.text.tag_add("errline", f"{ln}.0", f"{ln}.0 lineend+1c")
        self.redraw_gutter()

    def _on_problem_select(self, _):
        sel = self.prob.selection()
        if sel and sel[0] in self.problems:
            self.goto(*self.problems[sel[0]])

    def _on_sym_select(self, _):
        sel = self.sym.selection()
        if not sel:
            return
        line, col, tok, lex = self.sym_rows[int(sel[0])]
        exact = tok not in QUIET_TOKENS and "\\n" not in lex
        self.goto(line, col, len(lex) if exact and lex else 0)

    # ---------- running the real programs ----------
    def _log(self, text, tag=None):
        self.out_txt.config(state="normal")
        self.out_txt.insert("end", text, (tag,) if tag else ())
        self.out_txt.config(state="disabled")
        self.out_txt.see("end")
        self._placeholder("out", False)

    def _exec(self, label, exe, arg):
        if not exe.exists():
            messagebox.showerror(f"{exe.name} not found",
                                 f"Expected it at:\n{exe}\n\nBuild the project first with: cmake -B build && cmake --build build")
            return None
        cmd = [str(exe), str(arg)]
        self._log(f"── {time.strftime('%H:%M:%S')}  {label} " + "─" * 40 + "\n", "meta")
        self._log(f"$ {subprocess.list2cmdline(cmd)}\n", "cmd")
        try:
            r = subprocess.run(cmd, cwd=Path(arg).parent, capture_output=True, timeout=30, creationflags=NO_WINDOW)
        except (OSError, subprocess.TimeoutExpired) as e:
            self._log(f"Failed to run: {e}\n\n", "err")
            messagebox.showerror(f"{label} failed", str(e))
            return None
        out = r.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
        err = r.stderr.decode("utf-8", "replace").replace("\r\n", "\n")
        self._log(out if out.endswith("\n") or not out else out + "\n")
        if err:
            self._log(err, "err")
        self._log(f"exit code {r.returncode}\n\n", "meta")
        return out

    def _busy(self, on, label=""):
        self._refresh_buttons(busy=on)
        self.root.config(cursor="watch" if on else "")
        if on:
            self.set_banner("neutral", f"Running {label}…")
            self.root.update_idletasks()

    def run_lexer(self):
        if not self.save():
            return False
        self._busy(True, LEXER.name)
        try:
            out = self._exec("Lexer", LEXER, self.path)
            if out is None:
                self.set_banner("bad", "The lexer could not be run. See the Output tab.")
                return False
            symtab = self.path.parent / "Symbol Table.txt"
            if not symtab.exists():
                self.set_banner("bad", "The lexer did not write Symbol Table.txt. See the Output tab.")
                self.show_tab("out")
                return False
            self._load_symtab(symtab.read_text(encoding="utf-8", errors="replace"))
            self.lex_errors = [(int(l), int(c), m) for l, c, m in LEX_ERR.findall(out)]
            self.syn_errors = []
            self.symtab = symtab
            self.stale_lbl.config(text="")
            self._set_readonly(self.tree_txt)
            self._placeholder("tree", True)
            self._fill_problems()
            n = len(self.lex_errors)
            if n:
                self.set_banner("warn", f"{n} lexical error{'s' if n != 1 else ''} found. Next step: Run Parser.")
            else:
                self.set_banner("info", f"Lexer finished: {len(self.sym_rows)} tokens, no lexical errors. "
                                        "Next step: Run Parser.")
            self.show_tab("sym")
            return True
        finally:
            self._busy(False)

    def _load_symtab(self, content):
        self.sym.delete(*self.sym.get_children())
        self.sym_rows = []
        for row in content.splitlines():
            p = row.split("|", 3)  # LINE | COL | TOKEN | LEXEME  (lexeme is last, may contain '|')
            if len(p) == 4 and p[0].strip().isdigit():
                lex = p[3][1:] if p[3].startswith(" ") else p[3]
                self.sym_rows.append((int(p[0]), int(p[1]), p[2].strip(), lex))
        for i, (line, col, tok, lex) in enumerate(self.sym_rows):
            tags = ["err"] if tok == "ERROR" else (["quiet"] if tok in QUIET_TOKENS else [])
            if i % 2:
                tags.append("alt")
            self.sym.insert("", "end", iid=str(i), values=(i + 1, line, col, tok, lex), tags=tags)
        self.tabs.set_label("sym", f"Symbol Table  {len(self.sym_rows)}")
        self._placeholder("sym", not self.sym_rows)

    def run_parser(self):
        if self.symtab is None:
            return False
        self._busy(True, PARSER.name)
        try:
            out = self._exec("Parser", PARSER, self.symtab)
            if out is None:
                self.set_banner("bad", "The parser could not be run. See the Output tab.")
                return False
            self.syn_errors = [(int(l), m) for l, m in SYN_ERR.findall(out)]
            verdict = next((ln for ln in reversed(out.splitlines()) if VERDICT.match(ln)), None)
            tree_file = self.symtab.parent / "Parse Tree.txt"
            tree = tree_file.read_text(encoding="utf-8", errors="replace") if tree_file.exists() else out
            self._show_tree(tree)
            self._fill_problems()
            if verdict is None:
                self.set_banner("bad", "The parser finished without a verdict. See the Output tab.")
                self.show_tab("out")
                return False
            accepted = "accepted" in verdict
            note = ""
            if self.lex_errors:
                n = len(self.lex_errors)
                note = f"   ·   The lexer reported {n} lexical error{'s' if n != 1 else ''}."
            self.set_banner("ok" if accepted else "bad", verdict.strip() + note)
            self.show_tab("tree")
            return True
        finally:
            self._busy(False)

    def _show_tree(self, content):
        t = self.tree_txt
        self._set_readonly(t, content.replace("\r\n", "\n"))
        t.config(state="normal")
        for n, line in enumerate(content.splitlines(), start=1):
            if line.startswith("Syntax error") or "<syntax error" in line:
                t.tag_add("err", f"{n}.0", f"{n}.end")
                continue
            if VERDICT.match(line):
                t.tag_add("verdict", f"{n}.0", f"{n}.end")
                continue
            color_tree_line(t, n, line)
        t.config(state="disabled")
        self._placeholder("tree", False)

    def run_all(self):
        if self.run_lexer():
            self.run_parser()

    # ---------- trace mode ----------
    def start_trace(self, line=None, index=None):
        """Record one statement of the real parser under gdb (worker thread), then show it."""
        if self.tracing:
            return
        if not find_toolchain():
            messagebox.showinfo("Trace mode needs gcc and gdb",
                                "Trace mode compiles a debug copy of the parser and runs it under gdb, "
                                "but gcc or gdb was not found on this computer's PATH.\n\n"
                                "Everything else in the IDE works without them.")
            return
        if index is None:
            line = int(self.text.index("insert").split(".")[0])
        if index is None or self.symtab is None or self.dirty:  # trace exactly what is in the editor
            if not self.run_lexer():
                return
        self.tracing = True
        self.b_trace.set_enabled(False)
        self.root.config(cursor="watch")
        self.set_banner("neutral", "Recording the trace with gdb…")
        if self.trace_win:
            self.trace_win.set_busy(True)
        box = {}

        def work():
            try:
                box["trace"] = record_trace(self.symtab, line=line, index=index)
            except Exception as e:  # shown to the user below, on the UI thread
                box["error"] = e

        worker = threading.Thread(target=work, daemon=True)
        worker.start()

        def poll():
            if worker.is_alive():
                self.root.after(100, poll)
                return
            self.tracing = False
            self.b_trace.set_enabled(True)
            self.root.config(cursor="")
            if "error" in box:
                self.set_banner("bad", "The trace could not be recorded.")
                if self.trace_win:
                    self.trace_win.set_busy(False)
                messagebox.showerror("Trace failed", str(box["error"])[:1500])
                return
            tr = box["trace"]
            self.set_banner("info", f"Trace ready: statement {tr['index']} of {tr['count']}, "
                                    f"{len(tr['steps'])} steps. Use → to step through it.")
            if self.trace_win is None:
                self.trace_win = TraceWindow(self)
            self.trace_win.load(tr, self.text.get("1.0", "end-1c"), self.path.name)

        poll()


# ---------------------------------------------------------------------------
# Trace window
# ---------------------------------------------------------------------------
YELLOW, TINT, PARSE_BG = "#FFE58A", "#EEF4FF", "#E8F1FD"
COLLECT, COLLECT_LIGHT, PARSE_LIGHT = "#F0A23B", "#FBE3C2", "#C9DDF7"

STEP_HELP = {
    "collectStatement": "Phase 1 begins: read rows from the symbol table, one token at a time, "
                        "until this statement ends.",
    "collectStatement/return": "The statement ends here, so collectStatement returns. "
                               "Its {n} tokens are now ready to be parsed.",
    "addToStatement": "The token just read from the symbol table ({readType} '{readLexeme}') "
                      "is added to the statement buffer.",
    "parseCollectedStatement": "Phase 2 begins: getToken() loads the first collected token, "
                               "then parse_statement() runs.",
    "parse_statement": "Looks at the first token ({tokenType}) to decide which kind of statement this is.",
    "parse_declaration": "Declaration: a data type, one or more variables separated by commas, "
                         "then the end of the line.",
    "parse_data_type": "Matches the data type keyword ({tokenType}).",
    "parse_declarator": "One declared variable: its name, optionally followed by '=' and an expression.",
    "parse_assignment": "Assignment: a variable, an assignment operator, an expression, then the end of the line.",
    "parse_assign_op": "Checks for an assignment operator (=, +=, -=, …).",
    "parse_input": "Input statement: input ( variable ).",
    "parse_output_stmt": "Print statement: print ( … ).",
    "parse_output_content": "Decides which form the content inside print( ) has.",
    "parse_output_list": "print content: expressions separated by commas.",
    "parse_string_output": "print content: one string.",
    "parse_variable_output": "print content: one variable.",
    "parse_mixed_output": "print content: a string, a comma, then a variable.",
    "parse_if": "If statement: a condition and a block, then any elif / else parts.",
    "parse_while": "While loop: a condition, then a block.",
    "parse_condition": "The condition after if / elif / while: an expression.",
    "parse_block": "A { } block: each statement inside it is parsed by calling parse_statement() again.",
    "parse_expression": "An expression. Each function below handles one precedence level, lowest first.",
    "parse_or_expr": "Precedence level 1 (lowest): 'or'.",
    "parse_and_expr": "Precedence level 2: 'and'.",
    "parse_rel_expr": "Precedence level 3: comparisons (<, >, <=, >=, …).",
    "parse_add_expr": "Precedence level 4: + and -.",
    "parse_mul_expr": "Precedence level 5: multiplication, division and modulo.",
    "parse_unary": "Precedence level 6: 'not' and unary minus.",
    "parse_power": "Precedence level 7: ^ (power).",
    "parse_primary": "The smallest piece: a literal, a variable, a function call, a vector, or ( expression ).",
    "parse_index": "A vector index: [ expression ].",
    "parse_vector_lit": "A vector literal: [ a, b, c ].",
    "parse_func_call": "A built-in function call: name ( expression ).",
    "parse_terminator": "Is the statement over? A newline (or the end of the file) must come right here.",
    "matchToken": "The expected token is here: add {tokenType} '{lexeme}' to the tree, "
                  "then getToken() moves to the next token.",
    "syntaxError": "Unexpected token: record a syntax error and turn on panic mode.",
    "recoverFromError": "Panic mode: skip tokens up to the end of the statement, then carry on.",
}


def step_phase(s):
    if s["fn"] == "done":
        return "done"
    return "collect" if s["fn"] in ("collectStatement", "addToStatement") else "parse"


def shorten(text, n):
    return text if len(text) <= n else text[: n - 1] + "…"


def round_rect(c, x1, y1, x2, y2, r, **kw):
    pts = [x1 + r, y1, x2 - r, y1, x2, y1, x2, y1 + r, x2, y2 - r, x2, y2,
           x2 - r, y2, x1 + r, y2, x1, y2, x1, y2 - r, x1, y1 + r, x1, y1]
    return c.create_polygon(pts, smooth=True, **kw)


class TraceWindow(tk.Toplevel):
    """Replays a recorded trace: one step = one function call of the real parser."""

    VARS = ("tokenType", "lexeme", "tokenLine", "statementPosition", "statementLength",
            "readType", "readLexeme", "groupDepth", "panicMode", "errorCount")
    EPL_PFX, C_PFX = 6, 7  # width of the line-number prefix in each code pane

    def __init__(self, app):
        super().__init__(app.root)
        self.app = app
        self.steps, self.i, self.trace, self.parse_start = [], 0, None, 0
        self.playing, self.speed, self._job = False, 600, None
        self.c_src = PARSER_SRC.read_text(encoding="utf-8", errors="replace").splitlines()
        self.c_fns = c_functions(self.c_src)
        mono, ui = app.mono.actual("family"), app.ui_font.actual("family")
        self.f_code = tkfont.Font(family=mono, size=11)
        self.f_code_b = tkfont.Font(family=mono, size=11, weight="bold")
        self.f_fn = tkfont.Font(family=mono, size=15, weight="bold")
        self.f_chip_s = tkfont.Font(family=ui, size=8)
        self.f_desc = (ui, 12)
        self.title("Trace · Epsilon IDE")
        self.configure(bg=BG)
        self.minsize(px(1100), px(680))
        self.state("zoomed")  # maximized: made for a projector
        self._build()
        for key, fn in (("<Right>", lambda: self.step(1)), ("<Left>", lambda: self.step(-1)),
                        ("<space>", self.toggle_play), ("<Home>", lambda: self.jump(0)),
                        ("<End>", lambda: self.jump(len(self.steps) - 1)), ("<Escape>", self.close)):
            self.bind(key, lambda e, fn=fn: (fn(), "break")[1])
        self.protocol("WM_DELETE_WINDOW", self.close)

    # ----- layout -----
    def _build(self):
        a = self.app
        hdr = tk.Frame(self, bg=SURFACE, padx=px(16), pady=px(10))
        hdr.pack(fill="x")
        tk.Frame(self, bg=LINE, height=1).pack(fill="x")
        tools = tk.Frame(hdr, bg=SURFACE)
        tools.pack(side="right")
        left = tk.Frame(hdr, bg=SURFACE)
        left.pack(side="left")
        tk.Label(left, text="Trace", font=a.f_title, fg=TEXT, bg=SURFACE).pack(anchor="w")
        self.sub_lbl = tk.Label(left, font=a.f_small, fg=TEXT2, bg=SURFACE)
        self.sub_lbl.pack(anchor="w")

        def sep():
            tk.Frame(tools, bg=LINE, width=1, height=px(24)).pack(side="left", padx=px(10))

        self.b_prev_stmt = Btn(tools, "◀◀  Statement", lambda: self._goto_statement(-1), a.f_ui)
        self.b_prev_stmt.pack(side="left")
        sep()
        self.b_back = Btn(tools, "◀  Back", lambda: self.step(-1), a.f_ui)
        self.b_back.pack(side="left")
        self.b_play = Btn(tools, "▶  Play", self.toggle_play, a.f_ui_b, kind="primary")
        self.b_play.config(width=8)
        self.b_play.pack(side="left", padx=(px(6), 0))
        self.b_next = Btn(tools, "Next  ▶", lambda: self.step(1), a.f_ui)
        self.b_next.pack(side="left", padx=(px(6), 0))
        sep()
        self.b_next_stmt = Btn(tools, "Statement  ▶▶", lambda: self._goto_statement(1), a.f_ui)
        self.b_next_stmt.pack(side="left")
        sep()
        self.speed_ctl = Segmented(tools, [("slow", "Slow"), ("normal", "Normal"), ("fast", "Fast")],
                                   self._set_speed, a.f_small_b)
        self.speed_ctl.pack(side="left")
        self.speed_ctl.select("normal")

        # Progress: orange = phase 1 (collect), blue = phase 2 (parse). Click or drag to scrub.
        bar = tk.Frame(self, bg=BG, padx=px(16), pady=px(8))
        bar.pack(fill="x")
        self.step_lbl = tk.Label(bar, font=a.f_ui_b, fg=TEXT, bg=BG, width=13, anchor="w")
        self.step_lbl.pack(side="left")
        for text, color in (("Parsing", ACCENT), ("Collecting", COLLECT)):
            tk.Label(bar, text=text, font=a.f_small, fg=TEXT2, bg=BG).pack(side="right", padx=(0, px(10)))
            tk.Label(bar, text="●", font=a.f_small, fg=color, bg=BG).pack(side="right")
        self.prog = tk.Canvas(bar, height=px(22), bg=BG, highlightthickness=0, cursor="hand2")
        self.prog.pack(side="left", fill="x", expand=True, padx=(0, px(16)))
        self.prog.bind("<Configure>", lambda e: self._draw_progress())
        self.prog.bind("<Button-1>", self._scrub)
        self.prog.bind("<B1-Motion>", self._scrub)

        body = tk.Frame(self, bg=BG, padx=px(12))
        body.pack(fill="both", expand=True, pady=(0, px(12)))
        opts = dict(bg=BG, bd=0, sashwidth=px(10), sashrelief="flat", opaqueresize=True)
        hp = tk.PanedWindow(body, orient="horizontal", **opts)
        hp.pack(fill="both", expand=True)
        lv = tk.PanedWindow(hp, orient="vertical", **opts)
        hp.add(lv, stretch="always", minsize=px(420))

        c = card(lv)
        h = self._header(c)
        self.epl_title = tk.Label(h, font=a.f_ui_b, fg=TEXT, bg=SURFACE)
        self.epl_title.pack(side="left")
        tk.Label(h, text="yellow = current token", font=a.f_small, fg=TEXT3, bg=SURFACE).pack(side="right")
        self.epl = self._code_pane(c)
        lv.add(c, stretch="never", minsize=px(110), height=px(215))

        tc = card(lv)
        h = self._header(tc)
        tk.Label(h, text="Statement tokens", font=a.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        self.tok_caption = tk.Label(h, font=a.f_small, fg=TEXT2, bg=SURFACE)
        self.tok_caption.pack(side="right")
        self.strip = tk.Canvas(tc, bg=SURFACE, highlightthickness=0, height=px(60))
        self.strip.pack(fill="both", expand=True)
        self.strip.bind("<Configure>", lambda e: self.steps and self._strip(self.steps[self.i]))
        self.strip.bind("<MouseWheel>", lambda e: self.strip.yview_scroll(int(-e.delta / 120), "units"))
        lv.add(tc, stretch="never", minsize=px(100), height=px(160))

        c = card(lv)
        h = self._header(c)
        tk.Label(h, text=PARSER_SRC.name, font=a.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        self.c_info = tk.Label(h, font=a.f_small, fg=TEXT2, bg=SURFACE)
        self.c_info.pack(side="right")
        self.ctext = self._code_pane(c)
        lv.add(c, stretch="always", minsize=px(200))
        self._fill_code(self.ctext, self.c_src, self.C_PFX)

        right = tk.Frame(hp, bg=BG)
        hp.add(right, stretch="always", minsize=px(480))
        self.after(50, lambda: hp.sash_place(0, int(hp.winfo_width() * 0.47), 0))

        # Now running
        now = card(right)
        now.pack(fill="x")
        inner = tk.Frame(now, bg=SURFACE, padx=px(16), pady=px(10))
        inner.pack(fill="x")
        top = tk.Frame(inner, bg=SURFACE)
        top.pack(fill="x")
        self.phase_lbl = tk.Label(top, font=a.f_small_b, padx=px(8), pady=px(2))
        self.phase_lbl.pack(side="left")
        self.cline_lbl = tk.Label(top, font=a.f_small, fg=TEXT2, bg=SURFACE)
        self.cline_lbl.pack(side="right")
        self.fn_lbl = tk.Label(inner, font=self.f_fn, fg=TEXT, bg=SURFACE, anchor="w", justify="left")
        self.fn_lbl.pack(fill="x", pady=(px(8), px(2)))
        self.desc_lbl = tk.Label(inner, font=self.f_desc, fg=TEXT2, bg=SURFACE, anchor="w", justify="left")
        self.desc_lbl.pack(fill="x")
        inner.bind("<Configure>", lambda e: [w.config(wraplength=max(e.width - px(40), px(200)))
                                             for w in (self.fn_lbl, self.desc_lbl)])

        # Variables
        vc = card(right)
        vc.pack(fill="x", pady=(px(10), 0))
        h = self._header(vc)
        tk.Label(h, text="Variables", font=a.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        tk.Label(h, text="yellow = changed in this step", font=a.f_small, fg=TEXT3, bg=SURFACE).pack(side="right")
        grid = tk.Frame(vc, bg=SURFACE, padx=px(10), pady=px(8))
        grid.pack(fill="x")
        self.tiles = {}
        for k, name in enumerate(self.VARS):
            f = tk.Frame(grid, bg=SURFACE, highlightthickness=1, highlightbackground=LINE, padx=px(5), pady=px(3))
            f.grid(row=k // 5, column=k % 5, sticky="nsew", padx=px(2), pady=px(2))
            n = tk.Label(f, text=name, font=a.f_small, fg=TEXT2, bg=SURFACE, anchor="w")
            n.pack(fill="x")
            v = tk.Label(f, font=self.f_code_b, fg=TEXT, bg=SURFACE, anchor="w")
            v.pack(fill="x")
            self.tiles[name] = (f, n, v)
        for col in range(5):
            grid.grid_columnconfigure(col, weight=1, uniform="tile")

        # Bottom row: call stack | parse tree (takes all remaining height)
        row = tk.Frame(right, bg=BG)
        row.pack(fill="both", expand=True, pady=(px(10), 0))
        row.grid_rowconfigure(0, weight=1)
        row.grid_columnconfigure(0, weight=2, uniform="row")
        row.grid_columnconfigure(1, weight=5, uniform="row")
        sc = card(row)
        sc.grid(row=0, column=0, sticky="nsew", padx=(0, px(10)))
        h = self._header(sc)
        tk.Label(h, text="Call stack", font=a.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        self.stack = tk.Text(sc, height=4, font=a.mono_s, bg=SURFACE, fg=TEXT2, relief="flat", bd=0,
                             highlightthickness=0, padx=px(12), pady=px(8), wrap="none", cursor="arrow",
                             takefocus=0, state="disabled")
        self.stack.pack(fill="both", expand=True)
        self.stack.tag_configure("cur", foreground=ACCENT, font=(a.mono_s.actual("family"), 9, "bold"))

        trc = card(row)
        trc.grid(row=0, column=1, sticky="nsew")
        h = self._header(trc)
        tk.Label(h, text="Parse tree", font=a.f_ui_b, fg=TEXT, bg=SURFACE).pack(side="left")
        tk.Label(h, text="yellow = newest node", font=a.f_small, fg=TEXT3, bg=SURFACE).pack(side="right")
        area = tk.Frame(trc, bg=SURFACE)
        area.pack(fill="both", expand=True)
        self.tree = a._readonly_text(area, self.f_code)
        self.tree.config(takefocus=0, height=4)
        a._scrolled(area, self.tree)
        for tag, fg in (("box", TEXT3), ("nonterm", NONTERM), ("term", TERM), ("str", STRING), ("err", RED),
                        ("hint", TEXT3)):
            self.tree.tag_configure(tag, foreground=fg)
        self.tree.tag_configure("new", background=YELLOW)
        self.tree.tag_raise("new")

    def _header(self, parent):
        h = tk.Frame(parent, bg=SURFACE, height=px(36), padx=px(12))
        h.pack(fill="x")
        h.pack_propagate(False)
        tk.Frame(parent, bg=LINE, height=1).pack(fill="x")
        return h

    def _code_pane(self, parent):
        area = tk.Frame(parent, bg=SURFACE)
        area.pack(fill="both", expand=True)
        t = self.app._readonly_text(area, self.f_code)
        t.config(takefocus=0, spacing1=px(1), spacing3=px(1), height=4)  # panes, not text, decide size
        self.app._scrolled(area, t)
        t.tag_configure("ln", foreground=TEXT3)
        t.tag_configure("tint", background=TINT)
        t.tag_configure("fn", background=TINT)
        t.tag_configure("cur", background=YELLOW)
        t.tag_configure("curln", foreground=ACCENT, font=self.f_code_b)
        t.tag_configure("tok", background=YELLOW, font=self.f_code_b)
        for tag in ("cur", "curln", "tok"):
            t.tag_raise(tag)
        return t

    def _fill_code(self, t, lines, pfx):
        t.config(state="normal")
        t.delete("1.0", "end")
        t.insert("1.0", "\n".join(f"{n:>{pfx - 2}}  {line}" for n, line in enumerate(lines, 1)))
        for n in range(1, len(lines) + 1):
            t.tag_add("ln", f"{n}.0", f"{n}.{pfx}")
        t.config(state="disabled")

    # ----- loading and navigation -----
    def load(self, trace, epl_text, name):
        self._stop_play()
        self.trace, self.steps = trace, trace["steps"]
        self.parse_start = next((k for k, s in enumerate(self.steps) if step_phase(s) != "collect"), len(self.steps))
        a, b = trace["lines"]
        where = f"line {a}" if a == b else f"lines {a}–{b}"
        self.sub_lbl.config(text=f"Statement {trace['index']} of {trace['count']}   ·   {where}   ·   "
                                 f"{len(self.steps)} steps   ·   ← → step   ·   Space play")
        self.epl_title.config(text=name)
        self._fill_code(self.epl, epl_text.split("\n"), self.EPL_PFX)
        self.epl.tag_add("tint", f"{a}.0", f"{b}.end+1c")
        self.set_busy(False)
        self.lift()
        self.focus_force()
        if self.steps:
            self.after(60, lambda: self.show(0))  # after layout, so centring uses real sizes

    def set_busy(self, on):
        if self.trace is None:
            return
        self.b_prev_stmt.set_enabled(not on and self.trace["index"] > 1)
        self.b_next_stmt.set_enabled(not on and self.trace["index"] < self.trace["count"])
        if on:
            self._stop_play()
            self.sub_lbl.config(text="Recording the next statement with gdb…")

    def _goto_statement(self, delta):
        if self.trace:
            self.app.start_trace(index=self.trace["index"] + delta)

    def step(self, delta):
        self._stop_play()
        self.show(self.i + delta)

    def jump(self, i):
        self._stop_play()
        self.show(i)

    def _set_speed(self, key):
        self.speed_ctl.select(key)
        self.speed = {"slow": 1200, "normal": 600, "fast": 200}[key]

    def toggle_play(self):
        if self.playing:
            self._stop_play()
            return
        if not self.steps:
            return
        if self.i >= len(self.steps) - 1:
            self.show(0)
        self.playing = True
        self.b_play.config(text="❚❚  Pause")
        self._job = self.after(self.speed, self._tick)

    def _tick(self):
        if not self.playing:
            return
        if self.i >= len(self.steps) - 1:
            self._stop_play()
            return
        self.show(self.i + 1)
        self._job = self.after(self.speed, self._tick)

    def _stop_play(self):
        self.playing = False
        if self._job:
            self.after_cancel(self._job)
            self._job = None
        self.b_play.config(text="▶  Play")

    def close(self):
        self._stop_play()
        self.app.trace_win = None
        self.destroy()

    # ----- drawing one step -----
    def show(self, i):
        if not self.steps:
            return
        i = max(0, min(i, len(self.steps) - 1))
        self.i, s = i, self.steps[i]
        prev = self.steps[i - 1] if i > 0 else None
        self.step_lbl.config(text=f"Step {i + 1} / {len(self.steps)}")
        self.b_back.set_enabled(i > 0)
        self.b_next.set_enabled(i < len(self.steps) - 1)
        self._draw_progress()
        self._now(s)
        self._vars(s, prev)
        self._stack(s)
        self._strip(s)
        self._tree(s, prev)
        self._code(s)
        self._epl(s)

    def _x(self, k):
        x0, x1 = px(10), self.prog.winfo_width() - px(10)
        return x0 + (x1 - x0) * (k / max(1, len(self.steps) - 1))

    def _draw_progress(self):
        c = self.prog
        c.delete("all")
        if not self.steps:
            return
        cy, wd = int(c["height"]) / 2, px(6)
        x0, xb, x1, cur = self._x(0), self._x(self.parse_start), self._x(len(self.steps) - 1), self._x(self.i)
        c.create_line(x0, cy, xb, cy, fill=COLLECT_LIGHT, width=wd, capstyle="round")
        c.create_line(xb, cy, x1, cy, fill=PARSE_LIGHT, width=wd, capstyle="round")
        c.create_line(x0, cy, min(cur, xb), cy, fill=COLLECT, width=wd, capstyle="round")
        if cur > xb:
            c.create_line(xb, cy, cur, cy, fill=ACCENT, width=wd, capstyle="round")
        r = px(7)
        c.create_oval(cur - r, cy - r, cur + r, cy + r, fill=SURFACE, outline=COLLECT if self.i < self.parse_start
                      else ACCENT, width=px(3))

    def _scrub(self, e):
        if not self.steps:
            return
        x0, x1 = px(10), self.prog.winfo_width() - px(10)
        frac = min(max((e.x - x0) / max(1, x1 - x0), 0), 1)
        self.jump(round(frac * (len(self.steps) - 1)))

    def _now(self, s):
        ph, errs = step_phase(s), s.get("errors") or []
        if ph == "collect":
            text, bg, fg = "1 · COLLECTING THE STATEMENT", ORANGE_BG, ORANGE
        elif ph == "parse":
            text, bg, fg = "2 · PARSING THE STATEMENT", PARSE_BG, ACCENT
        elif errs:
            text, bg, fg = f"✕ FINISHED WITH {len(errs)} SYNTAX ERROR{'S' if len(errs) > 1 else ''}", RED_BG, RED
        else:
            text, bg, fg = "✓ STATEMENT FINISHED", GREEN_BG, GREEN
        self.phase_lbl.config(text=text, bg=bg, fg=fg)
        if ph == "done":
            self.fn_lbl.config(text="Statement finished")
            self.cline_lbl.config(text="")
            self.desc_lbl.config(text="\n".join(f"Syntax error on line {ln}: {msg}" for ln, msg in errs)
                                 or "No syntax errors in this statement. Its complete parse tree is shown below.")
            return
        args = ", ".join(f'{k} = "{v}"' if isinstance(v, str) else f"{k} = {v}" for k, v in s["args"].items())
        ret = s["kind"] == "return"
        self.fn_lbl.config(text=f"{s['fn']}({args})" + ("   →  return" if ret else ""))
        self.cline_lbl.config(text=f"{PARSER_SRC.name}  ·  line {s['line']}")
        help_text = STEP_HELP.get("collectStatement/return" if ret else s["fn"], "")
        self.desc_lbl.config(text=help_text.format_map(dict(s["vars"], n=len(s["stmt"]))))

    def _vars(self, s, prev):
        for name, (f, n, v) in self.tiles.items():
            val = s["vars"].get(name, "")
            changed = prev is not None and prev["vars"].get(name) != val
            text = f"'{val}'" if name in ("lexeme", "readLexeme") else str(val)
            bg = YELLOW if changed else SURFACE
            for w in (f, n, v):
                w.config(bg=bg)
            f.config(highlightbackground="#E3C04D" if changed else LINE)
            v.config(text=shorten(text, 15))

    def _stack(self, s):
        t = self.stack
        t.config(state="normal")
        t.delete("1.0", "end")
        frames = ["main"] + s["stack"] if s["fn"] != "done" else ["main"]
        for depth, name in enumerate(frames):
            line = ("" if depth == 0 else "└ ") + name + "()"  # flat: deep stacks stay readable
            t.insert("end", line + ("\n" if depth < len(frames) - 1 else ""),
                     "cur" if depth == len(frames) - 1 else ())
        t.config(state="disabled")
        t.see("end")
        t.xview_moveto(0)

    def _current_token(self, s):
        """(type, lexeme, line, tokens before it in the statement), or None."""
        v, stmt = s["vars"], s["stmt"]
        if s["fn"] == "addToStatement":
            return v["readType"], v["readLexeme"], v["readLine"], stmt
        if s["kind"] == "return" and stmt:
            return (*stmt[-1], stmt[:-1])
        pos = v["statementPosition"]
        if step_phase(s) == "parse" and 0 < pos <= len(stmt) and not (v["tokenType"] == "EOF" and pos == len(stmt)
                                                                      and stmt[-1][0] != "EOF"):
            return (*stmt[pos - 1], stmt[: pos - 1])
        return None

    def _strip(self, s):
        c = self.strip
        c.delete("all")
        ph, v = step_phase(s), s["vars"]
        toks = [list(t) for t in s["stmt"]]
        cur = self._current_token(s)
        pos = v["statementPosition"]
        states = []
        for k in range(len(toks)):
            if ph == "done":
                states.append("used")
            elif ph == "parse":
                states.append("cur" if cur and k == pos - 1 else "used" if k < pos - 1 or not cur else "todo")
            else:
                states.append("end" if s["kind"] == "return" and k == len(toks) - 1 else "todo")
        if s["fn"] == "addToStatement":
            toks.append([v["readType"], v["readLexeme"], v["readLine"]])
            states.append("incoming")
        # caption
        if s["fn"] == "collectStatement" and s["kind"] == "enter":
            cap = "Reading rows from Symbol Table.txt…"
        elif s["fn"] == "addToStatement":
            cap = f"Adding {v['readType']} from line {v['readLine']}   ·   {len(s['stmt'])} collected so far"
        elif s["kind"] == "return":
            cap = f"Statement complete: {len(toks)} tokens"
        elif ph == "parse":
            cap = f"statementPosition = {pos}" + (f"   →   current token {cur[0]}" if cur else "")
        else:
            cap = f"All {len(toks)} tokens parsed"
        self.tok_caption.config(text=cap)

        styles = {"todo": (SURFACE, LINE_STRONG, TEXT, TEXT2), "used": ("#F4F4F6", LINE, TEXT3, TEXT3),
                  "cur": (ACCENT, ACCENT, "#FFFFFF", "#DCEBFF"), "incoming": (YELLOW, "#D9A800", TEXT, TEXT2),
                  "end": (ORANGE_BG, ORANGE, ORANGE, ORANGE)}
        W = max(c.winfo_width(), px(200))
        if not toks:
            c.create_text(px(14), px(26), anchor="w", text="The statement buffer is empty.", fill=TEXT3,
                          font=self.app.f_ui)
            c.config(scrollregion=(0, 0, W, px(52)))
            return
        pad, gap = px(10), px(6)
        chip_h = self.f_code_b.metrics("linespace") + self.f_chip_s.metrics("linespace") + px(10)
        x, y, focus_y = px(12), px(10), 0
        for (typ, lex, _line), st in zip(toks, states):
            label = shorten("⏎" if typ == "NEWLINE" else "EOF" if typ == "EOF" else lex, 18)
            w = max(self.f_code_b.measure(label), self.f_chip_s.measure(typ)) + 2 * pad
            if x + w > W - px(12) and x > px(12):
                x, y = px(12), y + chip_h + gap
            fill, outline, fg, fg2 = styles[st]
            round_rect(c, x, y, x + w, y + chip_h, px(8), fill=fill, outline=outline,
                       width=2 if st in ("cur", "incoming", "end") else 1)
            c.create_text(x + w / 2, y + px(5), text=label, anchor="n", font=self.f_code_b, fill=fg)
            c.create_text(x + w / 2, y + chip_h - px(4), text=typ, anchor="s", font=self.f_chip_s, fill=fg2)
            if st in ("cur", "incoming", "end"):
                focus_y = y
            x += w + gap
        total = y + chip_h + px(10)
        c.config(scrollregion=(0, 0, W, total))
        if total > c.winfo_height():  # keep the highlighted chip in view
            c.yview_moveto(max(0, focus_y - px(10)) / total)
        else:
            c.yview_moveto(0)

    def _tree(self, s, prev):
        t, nodes = self.tree, s["tree"]
        t.config(state="normal")
        t.delete("1.0", "end")
        if not nodes:
            t.insert("1.0", "The parse tree is built in phase 2.\n"
                            "In phase 1 the parser only collects the statement's tokens.", "hint")
            t.config(state="disabled")
            return
        kids = {}
        for idx, (_label, parent) in enumerate(nodes):
            kids.setdefault(parent, []).append(idx)
        out = []

        def walk(idx, prefix, last, top):
            out.append((prefix + ("" if top else "└─ " if last else "├─ ") + nodes[idx][0], idx))
            children = kids.get(idx, [])
            inner = "" if top else prefix + ("   " if last else "│  ")
            for j, ch in enumerate(children):
                walk(ch, inner, j == len(children) - 1, False)

        for r in kids.get(-1, []):
            walk(r, "", True, True)
        newest = len(nodes) - 1
        grew = prev is None or len(prev["tree"]) < len(nodes)
        focus = 1
        for n, (line, idx) in enumerate(out, 1):
            t.insert("end", line + "\n")
            if "<syntax error" in line:
                t.tag_add("err", f"{n}.0", f"{n}.end")
            else:
                color_tree_line(t, n, line)
            if idx == newest and grew:
                start = len(line) - len(nodes[idx][0])
                t.tag_add("new", f"{n}.{start}", f"{n}.end")
                focus = n
        t.config(state="disabled")
        if s["fn"] == "done":  # the finished tree reads best from its root
            t.yview_moveto(0)
            t.xview_moveto(0)
            return
        t.see(f"{focus}.end")  # newest node fully in view, also horizontally
        t.see(f"{focus}.0" if focus == 1 else f"{focus}.{max(0, len(out[focus - 1][0]) - len(nodes[out[focus - 1][1]][0]) - 6)}")

    def _code(self, s):
        t = self.ctext
        for tag in ("cur", "curln", "fn"):
            t.tag_remove(tag, "1.0", "end")
        if s["fn"] == "done":
            self.c_info.config(text="")
            return
        ln = s["line"]
        if s["fn"] in self.c_fns:
            first, last = self.c_fns[s["fn"]]
            t.tag_add("fn", f"{first}.0", f"{last}.end+1c")
        t.tag_add("cur", f"{ln}.0", f"{ln}.end+1c")
        t.tag_add("curln", f"{ln}.0", f"{ln}.{self.C_PFX}")
        self.c_info.config(text=f"{s['fn']}()   ·   line {ln}")
        self._keep_visible(t, ln, len(self.c_src))

    def _epl(self, s):
        t = self.epl
        t.tag_remove("tok", "1.0", "end")
        cur = self._current_token(s)
        if not cur:
            self._keep_visible(t, self.trace["lines"][0], int(t.index("end-1c").split(".")[0]))
            return
        typ, lex, line, before = cur
        if typ == "NEWLINE":
            t.tag_add("tok", f"{line}.end", f"{line}.end+1c")  # the line break itself
        elif typ != "EOF" and lex:
            text = t.get(f"{line}.{self.EPL_PFX}", f"{line}.end")
            k = sum(1 for b in before if b[2] == line and b[1] == lex)  # k-th time this lexeme appears here
            col = -1
            for _ in range(k + 1):
                col = text.find(lex, col + 1)
                if col < 0:
                    break
            if col >= 0:
                start = f"{line}.{self.EPL_PFX + col}"
                t.tag_add("tok", start, f"{start}+{len(lex)}c")
            else:  # lexeme not found verbatim (escapes): mark the whole line
                t.tag_add("tok", f"{line}.{self.EPL_PFX}", f"{line}.end")
        self._keep_visible(t, line, int(t.index("end-1c").split(".")[0]))

    def _keep_visible(self, t, line, total):
        """Scroll only when the line leaves the comfortable middle of the pane, so stepping feels calm."""
        info = t.dlineinfo(f"{line}.0")
        h = t.winfo_height()
        if info is None or info[1] < h * 0.15 or info[1] > h * 0.8:
            visible = max(1, h // max(1, self.f_code.metrics("linespace") + px(2)))
            t.yview_moveto(max(0, line - 1 - visible // 3) / max(1, total))


def main():
    global S
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)  # crisp text on scaled displays
    except (AttributeError, OSError):
        pass
    try:  # own taskbar entry + icon instead of grouping under python.exe
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("Epsilon.IDE")
    except (AttributeError, OSError):
        pass
    root = tk.Tk()
    if ICON.exists():
        root.iconbitmap(default=str(ICON))
    S = root.winfo_fpixels("1i") / 96
    sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
    w, h = int(min(sw * 0.85, px(1440))), int(min(sh * 0.85, px(900)))
    root.geometry(f"{w}x{h}+{(sw - w) // 2}+{max((sh - h) // 3, 0)}")
    root.minsize(px(960), px(600))
    app = App(root)
    root.after(30, app.place_sashes)
    root.mainloop()


if __name__ == "__main__":
    main()
