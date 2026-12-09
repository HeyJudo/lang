"""Test cases for the Stage 4 interpreter (used by tests/run_tests.py).

Each case is (name, source, stdin, expected stdout, expected exit code,
expected stderr fragment). The expected stdout is the program's own output
only (the "--- running ---" banner printed by `epsilon run` is removed first).
"""

CASES = [
    (
        "arithmetic and result types",
        """integer a = 7
integer b = 2
print(a / b)
print(a // b)
print(-7 // 2)
print(-5 % 7)
print(5 % -7)
print(7.5 // 2)
print(7.5 % 2)
print(2 ^ 10)
print(2 ^ 3 ^ 2)
print(2.0 ^ 0.5)
print(a + 0.5)
print(10 / 4 * 2)
print(0.1 + 0.2)
print(1 / 3)
print(100.0)
print(a - 10)
""",
        "",
        "3.5\n3\n-4\n2\n-2\n3.0\n1.5\n1024\n512\n1.4142135623731\n7.5\n5.0\n0.3\n0.333333333333333\n100.0\n-3\n",
        0,
        "",
    ),
    (
        "control flow and loops",
        """integer i = 1
integer sum = 0
while i <= 10 {
    sum += i
    i += 1
}
print("sum: ", sum)
if sum > 100 {
    print("big")
} elif sum == 55 {
    print("fifty-five")
} elif sum > 0 {
    print("never")
} else {
    print("none")
}
integer r = 0
while r < 2 {
    integer c = 0
    while c < 2 {
        print(r, c)
        c += 1
    }
    r += 1
}
""",
        "",
        "sum: 55\nfifty-five\n00\n01\n10\n11\n",
        0,
        "",
    ),
    (
        "vectors: broadcast, index, slice, statistics",
        """vector v = [4, 1, 3, 3, 9]
print(v)
v += 1
print(v)
v *= 2
print(v[0], " ", v[4])
print(v[1:3])
print(v[])
v ^= 2
print(v[0])
v = [2, 4, 4, 4, 5, 5, 7, 9]
print(mean(v), " ", variance(v), " ", median(v), " ", mode(v))
vector w = [3, 1, 2]
print(median(w))
vector e = []
print(e)
print(v == [2, 4, 4, 4, 5, 5, 7, 9])
v /= 2
print(v[7])
v = v[2:4]
print(v)
""",
        "",
        "[4.0, 1.0, 3.0, 3.0, 9.0]\n[5.0, 2.0, 4.0, 4.0, 10.0]\n10.0 20.0\n[4.0, 8.0]\n[10.0, 4.0, 8.0, 8.0, 20.0]\n100.0\n5.0 4.0 4.5 4.0\n2.0\n[]\ntrue\n4.5\n[2.0, 2.0]\n",
        0,
        "",
    ),
    (
        "strings, characters, booleans",
        """string s = "hello world"
character c = 'x'
boolean t = true
boolean f
print(s)
print(c, t, f)
print(s == "hello world", " ", s not= "other")
print(c == 'x' and not f)
if t and 1 < 2 {
    print("yes")
}
string empty
print("[", empty, "]")
character blank
print("[", blank, "]")
""",
        "",
        "hello world\nxtruefalse\ntrue true\ntrue\nyes\n[]\n[ ]\n",
        0,
        "",
    ),
    (
        "short-circuit evaluation and chained comparison",
        """integer x = 0
if x not= 0 and 10 / x > 1 {
    print("no")
} else {
    print("guarded")
}
if x == 0 or 10 / x > 1 {
    print("or-guarded")
}
integer y = 50
if 0 <= y <= 100 {
    print("in range")
}
if 0 <= y <= 10 {
    print("never")
} else {
    print("out of range")
}
""",
        "",
        "guarded\nor-guarded\nin range\nout of range\n",
        0,
        "",
    ),
    (
        "declarations: defaults and a skipped declaration",
        """integer a
decimal b
if false {
    integer q = 5
}
print(a, " ", b, " ", q)
integer n = 0
while n < 2 {
    integer t
    t += 5
    print(t)
    n += 1
}
""",
        "",
        "0 0.0 0\n5\n5\n",
        0,
        "",
    ),
    (
        "input of every type",
        """integer i
decimal d
character c
boolean b
string s
input(i)
input(d)
input(c)
input(b)
input(s)
print(i + 1, " ", d * 2, " ", c, " ", b, " ", s)
""",
        "41\n 2.25 \nz\ntrue\nhello there\n",
        "42 4.5 z true hello there\n",
        0,
        "",
    ),
    (
        "unary and precedence",
        """integer a = 3
print(-a ^ 2)
print(- -a)
print(not false)
print(2 + 3 * 4 - 6 / 3)
print((2 + 3) * 4)
print(7 - 2 - 1)
print(2 * 3 % 4)
""",
        "",
        "-9\n3\ntrue\n12.0\n20\n4\n2\n",
        0,
        "",
    ),
    # ---------------- runtime errors ----------------
    (
        "error: division by a zero variable",
        """integer z = 0
print("before")
print(10 / z)
print("after")
""",
        "",
        "before\n",
        1,
        "Runtime error on line 3: division by zero.",
    ),
    (
        "error: modulo and floor division by zero (also compound)",
        """integer z = 0
integer a = 5
a %= z
""",
        "",
        "",
        1,
        "Runtime error on line 3: division by zero.",
    ),
    (
        "error: vector index out of range",
        """vector v = [1, 2, 3]
print(v[2])
print(v[3])
""",
        "",
        "3.0\n",
        1,
        "Runtime error on line 3: vector index 3 is out of range (the vector has 3 numbers).",
    ),
    (
        "error: negative vector index",
        """vector v = [1, 2, 3]
integer i = 0 - 1
print(v[i])
""",
        "",
        "",
        1,
        "Runtime error on line 3: vector index -1 is out of range",
    ),
    (
        "error: slice out of range",
        """vector v = [1, 2, 3]
print(v[1:4])
""",
        "",
        "",
        1,
        "Runtime error on line 2: vector slice 1:4 is out of range",
    ),
    (
        "error: backwards slice",
        """vector v = [1, 2, 3]
print(v[2:1])
""",
        "",
        "",
        1,
        "Runtime error on line 2: vector slice 2:1 is out of range",
    ),
    (
        "error: integer overflow on +=",
        """integer big = 9223372036854775807
big += 1
""",
        "",
        "",
        1,
        "Runtime error on line 2: integer overflow.",
    ),
    (
        "error: integer overflow on power and multiply",
        """integer a = 2
print(a ^ 62)
print(a ^ 63)
""",
        "",
        "4611686018427387904\n",
        1,
        "Runtime error on line 3: integer overflow.",
    ),
    (
        "error: integer multiply overflow",
        """integer a = 4611686018427387904
print(a * 2)
""",
        "",
        "",
        1,
        "Runtime error on line 2: integer overflow.",
    ),
    (
        "error: negative integer exponent",
        """integer a = 2
integer e = 0 - 1
print(a ^ e)
""",
        "",
        "",
        1,
        "Runtime error on line 3: an integer cannot be raised to a negative power",
    ),
    (
        "error: mean of an empty vector",
        """vector e = []
print(mean(e))
""",
        "",
        "",
        1,
        "Runtime error on line 2: mean of an empty vector.",
    ),
    (
        "error: decimal overflow",
        """decimal d = 10.0
d ^= 400
""",
        "",
        "",
        1,
        "Runtime error on line 2: decimal result is too large.",
    ),
    (
        "error: result is not a number",
        """decimal d = -8.0
print(d ^ 0.5)
""",
        "",
        "",
        1,
        "Runtime error on line 2: the result is not a number.",
    ),
    (
        "error: bad integer input",
        """integer n
print("start")
input(n)
print("never")
""",
        "12abc\n",
        "start\n",
        1,
        "Runtime error on line 3: '12abc' is not an integer.",
    ),
    (
        "error: integer input out of range",
        """integer n
input(n)
""",
        "99999999999999999999\n",
        "",
        1,
        "does not fit in a 64-bit integer",
    ),
    (
        "error: decimal input that is a word",
        """decimal d
input(d)
""",
        "nan\n",
        "",
        1,
        "is not a decimal number",
    ),
    (
        "error: boolean input",
        """boolean b
input(b)
""",
        "yes\n",
        "",
        1,
        "is not a boolean",
    ),
    (
        "error: character input of two characters",
        """character c
input(c)
""",
        "ab\n",
        "",
        1,
        "is not a single character",
    ),
    (
        "error: no input available",
        """integer n
input(n)
""",
        "",
        "",
        1,
        "Runtime error on line 2: no input is available.",
    ),
]
