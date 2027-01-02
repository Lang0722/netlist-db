#!/usr/bin/env python3
"""Checks what the tools tell their user: the messages on stderr and the exit status.

expected.py checks what the tools print on stdout for every deck of the
repository. This script checks the rest on small decks made here, most of
them with `spice_models`: that a problem of the netlist is shown with its
file and line, that a count that can be too low says so, the exit status of
each case, and that a reader that stops early ends the tool quietly. Every
tool refuses an option that it does not know.

    python3 tests/tools_cli.py
"""
import os
import select
import signal
import subprocess
import sys
import tempfile

from repo import tool

TOOL = tool("spice_models")
MODEL = "top\n.option parhier=local\n.model n nmos level=54\n"
MODES = [("", []), ("_summary", ["--summary"])]

FOLDER = tempfile.TemporaryDirectory()
FAILED = []


def run(name, options, deck):
    """`spice_models OPTIONS DECK` with the text `deck` in a file of its
    own: the exit status, stdout and stderr."""
    path = os.path.join(FOLDER.name, f"tools_cli_{name}.sp")
    with open(path, "wb") as out:
        out.write(deck if isinstance(deck, bytes) else deck.encode())
    result = subprocess.run([TOOL, *options, path], capture_output=True, timeout=120)
    return (result.returncode, result.stdout.decode("utf-8", "replace"),
            result.stderr.decode("utf-8", "replace"))


def check(case, condition, shown):
    """Notes the case `case` as failed, with the text `shown`, unless `condition` holds."""
    if not condition:
        FAILED.append(f"--- {case}\n{shown.rstrip()}")


def clean_deck():
    status, stdout, stderr = run("clean", [], f"{MODEL}M1 d g s b n l=1u w=1u\n.end\n")
    check("a clean deck exits with 0", status == 0 and "error" not in stderr, stderr)
    check("a clean deck has its row", "M1\tn\t" in stdout, stdout)


def text_error():
    # (the definition with no end takes M2: the user sees why, on which line,
    # and the rows that the tool could read)
    deck = f"{MODEL}M1 d g s b n l=1u w=1u\n.subckt a b\nM2 d g s b n l=1u w=1u\n.end\n"
    for mode, options in MODES:
        status, stdout, stderr = run(f"text{mode}", options, deck)
        case = f"an error of the text{mode}"
        check(case, status == 1, stderr)
        check(case, "`.subckt a` has no `.ends`" in stderr, stderr)
        check(case, f"tools_cli_text{mode}.sp:5:" in stderr, stderr)
        check(case, "the netlist has errors" in stderr, stderr)
        check(case, "error" not in stdout, stdout)
        if not options:
            check(case, "M1\tn\t" in stdout, stdout)


def x_line_with_no_definition():
    deck = f"{MODEL}M1 d g s b n l=1u w=1u\nX1 a b nope\n.end\n"
    for mode, options in MODES:
        status, _, stderr = run(f"x{mode}", options, deck)
        check(f"an X line with no definition{mode}",
              status == 1 and "no visible definition of subckt `nope`" in stderr, stderr)


def mosfet_with_no_model():
    deck = f"{MODEL}M1 d g s b nope l=1u w=1u\n.end\n"
    for mode, options in MODES:
        status, stdout, _ = run(f"no_model{mode}", options, deck)
        check(f"a MOSFET with no model{mode}", status == 1 and "error" in stdout, stdout)


def warning():
    deck = f"{MODEL}* caf".encode() + b"\xe9\nM1 d g s b n l=1u w=1u\n.end\n"
    status, _, stderr = run("warning", [], deck)
    check("a warning is shown and is no error", status == 0 and "not valid UTF-8" in stderr, stderr)


def param_without_value():
    deck = f"{MODEL}.param a w=2u\nM1 d g s b n l=1u w=w\n.end\n"
    message = ("`.param a` has no value: the parameter is not defined. "
               "HSPICE rejects the deck (a syntax error)")
    for mode, options in MODES:
        status, stdout, stderr = run(f"param_no_value{mode}", options, deck)
        case = f"a `.param` item with no value{mode}"
        check(case, status == 0 and message in stderr, stderr)
        check(case, "the netlist has errors" not in stderr, stderr)
        if not options:
            check(case, "M1\tn\t1e-6\t2e-6" in stdout, stdout)


def far_read():
    # (a read past 31 levels is shown once)
    deck = f"{MODEL}.param p=1u\n.subckt s0 d g\nM1 d g 0 0 n l=p w=1u\n.ends\n"
    for k in range(1, 41):
        deck += f".subckt s{k} d g\nx d g s{k - 1}\n.ends\n"
    status, _, stderr = run("far_read", [], deck + "x0 a b s40\n.end\n")
    check("a far read is shown once", status == 0 and stderr.count("warning: ") == 1, stderr)


def lines_left_out():
    # (an X line that makes no instance and an `.if` condition that cannot
    # be computed leave MOSFETs out: the reason is shown, and both modes
    # count the others)
    leaf = ".subckt s0 d g\nM1 d g 0 0 n l=1u w=1u\n.ends\n"
    deep = leaf + "".join(f".subckt s{k} d g\nx d g s{k - 1}\n.ends\n" for k in range(1, 300))
    decks = [
        ("nodes", f"{leaf}X1 a b c s0\n", 1, "makes no instance"),
        ("recursive", ".subckt r d\nM1 d d 0 0 n l=1u w=1u\nX1 d r\n.ends\nX1 a r\n", 2,
         "makes no instance"),
        ("deep", f"{deep}X1 a b s299\n", 1, "makes no instance"),
        ("cond", ".subckt c d\n.if (nosuch)\nM1 d d 0 0 n l=1u w=1u\n.endif\n.ends\nX1 a c\n", 1,
         "cannot be computed"),
    ]
    for name, body, mosfets, reason in decks:
        deck = f"{MODEL}M9 d g s b n l=1u w=1u\n{body}.end\n"
        for mode, options in MODES:
            status, _, stderr = run(f"left_out_{name}{mode}", options, deck)
            case = f"lines left out: {name}{mode}"
            check(case, status == 1 and reason in stderr, stderr)
            check(case, f"{mosfets} MOSFET(s), 0 without a model;" in stderr, stderr)


def missing_endif():
    # (the message names the line of `.end`, where the block ends)
    status, _, stderr = run("missing_endif", [], f"{MODEL}.if (1)\nM1 d g s b n l=1u w=1u\n.end\n")
    check("an `.if` block with no `.endif`",
          status == 1 and "tools_cli_missing_endif.sp:6:" in stderr, stderr)


def bad_arguments():
    deck = os.path.join(FOLDER.name, "tools_cli_args.sp")
    with open(deck, "w", encoding="utf-8") as out:
        out.write("* t\n.end\n")
    for arguments in [[], ["--summary"], ["--subckt"], [deck, "--subckt"]]:
        result = subprocess.run([TOOL, *arguments], capture_output=True, timeout=120)
        stderr = result.stderr.decode()
        check(f"the arguments {arguments}", result.returncode == 2
              and stderr.startswith("usage: spice_models ") and not result.stdout, stderr)


def unknown_option():
    # (a word that starts with `-` is no deck)
    deck = os.path.join(FOLDER.name, "tools_cli_args.sp")
    for name in ["spice_dump", "spice_eval", "spice_models", "spice_elab", "spice_query",
                 "spice_bench"]:
        for arguments in [["--help"], ["--sumary", deck], [deck, "-x"]]:
            result = subprocess.run([tool(name), *arguments], stdin=subprocess.DEVNULL,
                                    capture_output=True, timeout=120)
            stderr = result.stderr.decode()
            check(f"{name} {' '.join(arguments[:1])}", result.returncode == 2
                  and stderr.startswith(f"usage: {name} ") and not result.stdout, stderr)


def errors_of_eval():
    path = os.path.join(FOLDER.name, "tools_cli_eval.sp")
    for text, status, error in [("* t\n.param a=1\n", 0, ""),
                                ("* t\n.param a=1\n.endif\n", 1, "tools_cli_eval.sp:3: ")]:
        with open(path, "w", encoding="utf-8") as out:
            out.write(text)
        result = subprocess.run([tool("spice_eval"), path], capture_output=True, timeout=120)
        stderr = result.stderr.decode()
        check("spice_eval shows the errors", result.returncode == status and error in stderr
              and b"\na = 1e0\n" in result.stdout, stderr)


def pins_of_a_node():
    path = os.path.join(FOLDER.name, "tools_cli_node.sp")
    with open(path, "w", encoding="utf-8") as out:
        out.write("* t\n.subckt s p\nR1 p n 1\nR2 n 0 1\n.ends\nV1 a 0 1\nX1 a s\n.end\n")
    for name, status, rows, error in [("x1.N", 0, "2\tX1.n\nX1.R1\t2\nX1.R2\t1\n", ""),
                                      ("x1.p", 0, "1\ta\nV1\t1\nX1.R1\t1\n", ""),
                                      ("x1.q", 1, "", "no node `x1.q`\n")]:
        result = subprocess.run([tool("spice_elab"), "--node", name, path], capture_output=True,
                                timeout=120)
        check(f"the pins of {name}", result.returncode == status
              and result.stdout.decode() == rows and error in result.stderr.decode(),
              result.stdout.decode() + result.stderr.decode())


def one_question():
    """A program that waits for an answer of `spice_query` before it asks on."""
    path = os.path.join(FOLDER.name, "tools_cli_question.sp")
    with open(path, "w", encoding="utf-8") as out:
        out.write("top\n.param p=3\nr1 a 0 p\n.end\n")
    query = subprocess.Popen([tool("spice_query"), path], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE)
    query.stdin.write(b"resolve_param\t\tp\n")
    query.stdin.flush()
    ready, _, _ = select.select([query.stdout], [], [], 5)
    check("one question has its answer", bool(ready), "no answer while stdin is open")
    query.stdin.close()
    check("the answer", b'"value":3e0' in query.stdout.read(), "another answer")
    query.wait()


def numbers_of_a_question():
    """A LIMIT or a DEPTH that is no number of its type is an error, not another number."""
    path = os.path.join(FOLDER.name, "tools_cli_numbers.sp")
    with open(path, "w", encoding="utf-8") as out:
        out.write("top\nr1 a 0 1\nr2 a 0 1\n.end\n")
    for question, wanted in [
        ("devices\t\t\t1\t", '"next_cursor":"1"'),
        ("devices\t\t\t18446744073709551615\t", '"next_cursor":null'),
        ("devices\t\t\t18446744073709551617\t", "limit `18446744073709551617` is not a number"),
        ("devices\t\t\t\t", "limit `` is not a number"),
        ("devices\t\t\t-1\t", "limit `-1` is not a number"),
        ("trace_net\t\ta\tdown\t4294967295\t9\t", '"net":"a"'),
        ("trace_net\t\ta\tdown\t4294967296\t9\t", "depth `4294967296` is not a number"),
        ("trace_net\t\ta\tdown\t\t9\t", "depth `` is not a number"),
        ("trace_net\t\ta\tdown\t1x\t9\t", "depth `1x` is not a number"),
        ("trace_signal\t\ta\tback\t\t1x\t\t9\t", "depth `1x` is not a number"),
        ("trace_signal\t\ta\tback\t\t\t\t9\t", '"net":"a"'),
        ("net_summary\t\ta\t1x\t", "limit `1x` is not a number"),
        ("level_info\t\t\t", "limit `` is not a number"),
    ]:
        result = subprocess.run([tool("spice_query"), path], input=question.encode(),
                                capture_output=True, timeout=120)
        answer = result.stdout.decode()
        check(question.replace("\t", " "), wanted in answer, answer)


def closed_stdout():
    # (`spice_models deck.sp | head`: the tool ends, or the system ends it
    # at its next write, and neither is a crash)
    path = os.path.join(FOLDER.name, "tools_cli_closed.sp")
    with open(path, "w", encoding="utf-8") as out:
        out.write(MODEL + "".join(f"M{k} d g s b n l=1u w=1u\n" for k in range(20000)))
    for _, options in MODES:
        child = subprocess.Popen(
            [TOOL, *options, path], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.stdout.close()
        stderr = child.stderr.read().decode("utf-8", "replace")
        status = child.wait(timeout=120)
        check(f"a closed stdout {options}", status in (0, -signal.SIGPIPE), stderr)


def parhier_note():
    # (the note says what the tool computes; a bare `.option parhier`
    # means `local`, HSPICE deck `oph_flag`: X1.M1 takes L from its subckt)
    body = (".model n nmos level=54\n.param p=1u\n"
            ".subckt s d p=2u\nM1 d d 0 0 n l=p w=1u\n.ends\nX1 a s\n.end\n")
    for name, option, mode, length in [
        ("parhier_bare", ".option parhier\n", "local", "2e-6"),
        ("parhier_none", "", "global", "1e-6"),
    ]:
        status, stdout, stderr = run(name, [], f"* t\n{option}{body}")
        check(name, status == 0 and f"X1.M1\tn\t{length}\t" in stdout, stdout + stderr)
        check(name, f"parhier={mode}" in stderr and stderr.count("parhier=") == 1, stderr)
    # (in an active `.if` branch: the tool computes in local mode, so no
    # note says global)
    deck = f"* t\n.if (1)\n.option parhier=local\n.endif\n{body}"
    status, stdout, stderr = run("parhier_if", [], deck)
    check("parhier_if", status == 0 and "X1.M1\tn\t2e-6\t" in stdout, stdout + stderr)
    check("parhier_if", "parhier=global" not in stderr, stderr)


def connect_changes_no_choice():
    # (the choice of a model reads no nodes)
    body = (".model b.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-3\n"
            ".model b.2 nmos level=54 lmin=1e-6 lmax=1e-3 wmin=1e-8 wmax=1e-3\n"
            ".subckt s d g w=1u\nCONNECT_SUB\nM1 d g 0 0 b l=0.5u w=w\nM2 d g n 0 b l=2u w=w\n"
            ".ends\n.param p=1\n.if (p>0)\nCONNECT_IF\nX1 d g s w=2u\n.endif\nCONNECT_TOP\n"
            "M3 d g 0 0 b l=1.5u w=1u\n.end\n")
    places = {"CONNECT_SUB": ".connect n d", "CONNECT_IF": ".connect g e",
              "CONNECT_TOP": ".connect 0 d"}
    plain, connected = "top\n" + body, "top\n" + body
    for place, line in places.items():
        plain = plain.replace(place + "\n", "")
        connected = connected.replace(place, line)
    for mode, options in MODES:
        status_a, rows_a, stderr_a = run(f"connect{mode}_plain", options, plain)
        status_b, rows_b, stderr_b = run(f"connect{mode}_with", options, connected)
        case = f"`.connect` lines{mode}"
        check(case, status_a == 0 and status_b == 0, stderr_a + stderr_b)
        check(case, "b.1" in rows_a and "b.2" in rows_a, rows_a)
        check(case, rows_a == rows_b, rows_a + rows_b)


def main():
    cases = [clean_deck, text_error, x_line_with_no_definition, mosfet_with_no_model, warning,
             param_without_value, far_read, lines_left_out, missing_endif, bad_arguments,
             unknown_option, errors_of_eval, pins_of_a_node, one_question,
             numbers_of_a_question, closed_stdout, parhier_note, connect_changes_no_choice]
    for case in cases:
        case()
    for failure in FAILED:
        print(failure)
    print(f"tools_cli: {len(cases)} cases, {len(FAILED)} checks failed")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
