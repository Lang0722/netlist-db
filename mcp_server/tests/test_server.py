"""The MCP tools, called in process."""

import asyncio
import json
import pathlib
import sys
import tempfile

import netlist_db
from netlist_mcp import server

TESTS = pathlib.Path(__file__).resolve().parents[2] / "tests"
sys.path.append(str(TESTS))
from hspice import unpack

# two rows of registers, a RAM and a regulator
SIGNALS = TESTS / "decks" / "signals.sp"
# (a deck of tests/hspice/ is DECKS/NAME/deck.sp)
FOLDER = tempfile.TemporaryDirectory()
DECKS = pathlib.Path(FOLDER.name)
unpack(DECKS)


def call(tool: str, /, **args) -> dict:
    result = asyncio.run(server.mcp.call_tool(tool, args))
    assert not result.is_error, result
    return json.loads(result.content[0].text)


def load(name: str, **args) -> dict:
    return call("load_netlist", path=str(DECKS / name / "deck.sp"), **args)


def test_load_then_list():
    r = load("hier_counts")
    h = r["handle"]
    assert h.startswith("n")
    assert r["summary"]["expanded_instances"] == 24
    rows = call("list_subckts", handle=h, sort="copies")
    assert [x["name"] for x in rows["items"]][:1] == ["leaf"]
    assert call("subckt_info", handle=h, name="leaf")["copies"] == 17
    t = call("subckt_text", handle=h, name="mid", limit=2)
    assert t["first_line"] == 9
    assert t["lines"]["items"] == [".subckt mid a b", "rmk_mid a b 2k"]
    assert t["lines"]["total"] == 10
    t2 = call("subckt_text", handle=h, name="mid", cursor=t["lines"]["next_cursor"])
    assert t2["first_line"] == 11 and t2["lines"]["items"][-1] == ".ends"
    n = call("net_info", handle=h, scope_path="", net="x1.xm1.n1")
    assert (n["scope"], n["net"]) == ("x1.xm1", "n1")
    pins = call("element_info", handle=h, path="x1.xm1")["pins"]
    assert [p["role"] for p in pins] == ["a", "b"]


def test_handle_reuse():
    a = load("hier_counts")
    # another spelling of the same file
    other = str(DECKS / "hier_counts" / ".." / "hier_counts" / "deck.sp")
    b = call("load_netlist", path=other)
    assert (b["handle"], b["reused"]) == (a["handle"], True)
    # other options: another netlist
    c = load("hier_counts", title_line="yes")
    assert c["handle"] != a["handle"]
    # reload keeps the handle
    d = load("hier_counts", reload=True)
    assert (d["handle"], d["reused"]) == (a["handle"], False)


def test_unknown_handle_error():
    e = call("summary", handle="n999999")
    assert e["error"]["kind"] == "unknown_handle"
    h = load("parhier_local")["handle"]
    assert call("unload_netlist", handle=h) == {"unloaded": h}
    assert call("net_info", handle=h, scope_path="", net="1")["error"]["kind"] == "unknown_handle"
    assert call("unload_netlist", handle=h)["error"]["kind"] == "unknown_handle"
    # a load error and a query error are errors too, not exceptions
    assert call("load_netlist", path=str(DECKS / "nope.sp"))["error"]["kind"] == "load_failed"
    h = load("hier_counts")["handle"]
    q = call("subckt_info", handle=h, name="lef")
    assert q["error"]["kind"] == "not_found" and "leaf" in q["error"]["suggestions"]
    bad = call("load_netlist", path=str(DECKS / "hier_counts" / "deck.sp"), lib_override=[["a", "b"]])
    assert bad["error"]["kind"] == "bad_argument"


def test_resolve_tool_matches_library():
    h = load("parhier_global")["handle"]
    lib = netlist_db.load(DECKS / "parhier_global" / "deck.sp")
    assert call("resolve_element", handle=h, path="x1.r1") == lib.resolve_element("x1.r1")
    assert call("resolve_param", handle=h, scope_path="x1", name="whowins") == lib.resolve_param(
        "x1", "whowins"
    )
    h = load("dspf_included")["handle"]
    lib = netlist_db.load(DECKS / "dspf_included" / "deck.sp")
    for view in ("logical", "physical"):
        assert call("net_info", handle=h, scope_path="xi", net="A", view=view) == lib.net_info(
            "xi", "A", view=view
        )
    assert call("trace_net", handle=h, scope_path="", net="in", direction="both") == lib.trace_net(
        "", "in", direction="both"
    )


def test_analyses():
    h = load("sweep_op")["handle"]
    lib = netlist_db.load(DECKS / "sweep_op" / "deck.sp")
    lines = call("analyses", handle=h)
    assert lines == lib.analyses()
    assert call("summary", handle=h)["analyses"] == {"dc": 1, "op": 1, "tran": 1}
    assert {output["command"] for output in lines["outputs"]["items"]} == {"print"}
    # two loops in one page, then the other line
    page = call("analyses", handle=h, limit=2)["analyses"]
    assert len(page["items"]) == 2 and page["next_cursor"] == "2"
    rest = call("analyses", handle=h, cursor=page["next_cursor"])["analyses"]["items"]
    assert page["items"] + rest == lines["analyses"]["items"]


def test_devices():
    h = load("hier_counts")["handle"]
    lib = netlist_db.load(DECKS / "hier_counts" / "deck.sp")
    assert call("devices", handle=h, path="x1", kind="resistor") == lib.devices("x1", "resistor")
    page = call("devices", handle=h, limit=3)["devices"]
    assert (len(page["items"]), page["next_cursor"]) == (3, "3")
    rest = call("devices", handle=h, limit=20, cursor="3")["devices"]["items"]
    assert page["items"] + rest == lib.devices(limit=23)["devices"]["items"]


def test_the_questions_that_follow_a_signal():
    h = call("load_netlist", path=str(SIGNALS))["handle"]
    lib = netlist_db.load(SIGNALS)
    back = call("trace_signal", handle=h, scope_path="", net="out[2]")
    assert back == lib.trace_signal("", "out[2]")
    assert {end["end"]: end["count"] for end in back["ends"]} == {"register": 8, "source": 1}
    # an empty text is the default
    given = {"direction": "", "to": "", "registers": "", "cursor": ""}
    assert call("trace_signal", handle=h, scope_path="", net="out[2]", **given) == back
    path = call("trace_signal", handle=h, scope_path="", net="ck", to="out[1]")
    assert path["found"] and path == lib.trace_signal("", "ck", to="out[1]")
    args = {"direction": "forward", "depth": 4, "registers": "through", "limit": 2}
    page = call("trace_signal", handle=h, scope_path="", net="ck", **args)
    assert page == lib.trace_signal("", "ck", **args)
    assert (len(page["steps"]["items"]), page["steps"]["next_cursor"]) == (2, "2")
    bad = call("trace_signal", handle=h, scope_path="", net="ck", direction="down")
    assert bad["error"]["kind"] == "bad_argument"


def test_a_level_a_large_net_and_the_devices_on_nets():
    h = call("load_netlist", path=str(SIGNALS))["handle"]
    lib = netlist_db.load(SIGNALS)
    assert call("level_info", handle=h) == lib.level_info()
    assert call("level_info", handle=h, path="xram", limit=1) == lib.level_info("xram", limit=1)
    vdd = call("net_summary", handle=h, scope_path="", net="vdd", limit=2)
    assert vdd == lib.net_summary("", "vdd", limit=2)
    assert vdd["parts"]["next_cursor"] == "2"
    on_ck = call("devices", handle=h, nets=["g=ck"])
    assert on_ck == lib.devices(nets=["g=ck"]) and on_ck["devices"]["total"] == 4
    # no names of nets, or empty ones: all the devices
    for nets in ([], ["", " "]):
        assert call("devices", handle=h, nets=nets) == lib.devices()


def test_tools_have_docs():
    tools = asyncio.run(server.mcp.list_tools())
    names = {t.name for t in tools}
    assert names == {
        "load_netlist", "unload_netlist", "summary", "diagnostics", "analyses", "list_subckts",
        "subckt_info", "subckt_text", "instances_of", "devices", "element_info",
        "resolve_param", "resolve_element", "resolve_model", "net_info", "trace_net",
        "trace_signal", "net_summary", "level_info", "more",
    }
    for t in tools:
        assert t.description and len(t.description) > 40, t.name
        if t.name != "load_netlist":
            assert "handle" in t.input_schema["properties"], t.name


# The lists of `long_lists`, each longer than an answer shows
PORTS, DEFAULTS, PARAMS, MODELS, CONNECTS = 1300, 520, 510, 60, 600


def long_lists(tmp_path) -> str:
    """The handle of a deck with long lists: the ports, header defaults,
    `.param` lines and resistor models of `big`, the pins and overrides
    of its `X` line, and the `.connect` lines of the top level."""
    lines = ["* long lists"]
    lines += [".subckt big " + " ".join(f"p{k}" for k in range(PORTS))]
    lines += [f"+ d{k}={k}" for k in range(DEFAULTS)]
    lines += [f".param q{k}={k}" for k in range(PARAMS)]
    lines += [f"r{k} p0 p1 m{k} 1k" for k in range(MODELS)]
    lines += [".ends"]
    lines += [f".model m{k} r" for k in range(MODELS)]
    lines += ["x1 " + " ".join(f"n{k}" for k in range(PORTS)) + " big"]
    lines += [f"+ d{k}={k + 1}" for k in range(DEFAULTS)]
    lines += [f".connect c0 c{k + 1}" for k in range(CONNECTS)]
    deck = tmp_path / "long_lists.sp"
    deck.write_text("\n".join(lines) + "\n")
    return call("load_netlist", path=str(deck))["handle"]


def whole_list(h: str, answer: dict, pointer: str, limit: int = 500) -> list:
    """Every item of the list at `pointer` of `answer`: those shown, then
    the pages of `more`."""
    (cut,) = [c for c in answer["more"] if c["list"] == pointer]
    items = answer
    for key in pointer.strip("/").split("/"):
        items = items[int(key)] if isinstance(items, list) else items[key]
    items = list(items)
    assert cut["shown"] == len(items)
    cursor = cut["cursor"]
    while cursor is not None:
        page = call("more", handle=h, cursor=cursor, limit=limit)
        assert (page["list"], page["total"]) == (pointer, cut["total"])
        assert 0 < len(page["items"]) <= limit
        items += page["items"]
        cursor = page["next_cursor"]
    assert len(items) == cut["total"]
    return items


def test_more_gives_the_rest_of_every_list(tmp_path):
    h = long_lists(tmp_path)
    net = netlist_db.load(tmp_path / "long_lists.sp")

    info = call("subckt_info", handle=h, name="big")
    assert sorted(c["list"] for c in info["more"]) == [
        "/defaults", "/devices_by_type/0/models", "/params", "/ports",
    ]
    assert (len(info["params"]), len(info["devices_by_type"][0]["models"])) == (500, 50)
    # the parts together are the whole answer of the library
    whole = net.subckt_info("big")
    assert whole_list(h, info, "/ports") == whole["ports"]
    assert whole_list(h, info, "/defaults", 7) == whole["defaults"]
    assert whole_list(h, info, "/params") == whole["params"]
    models = whole_list(h, info, "/devices_by_type/0/models", 9)
    assert models == [f"m{k}" for k in range(MODELS)]

    x1 = call("element_info", handle=h, path="x1")
    assert whole_list(h, x1, "/pins") == net.element_info("x1")["pins"]
    assert [p["name"] for p in whole_list(h, x1, "/params")] == [f"d{k}" for k in range(DEFAULTS)]
    # a list inside an item of a page
    calls = call("instances_of", handle=h, name="big")
    assert len(whole_list(h, calls, "/items/0/overrides")) == DEFAULTS
    values = whole_list(h, call("resolve_element", handle=h, path="x1"), "/params")
    assert [v["value"] for v in values] == [float(k + 1) for k in range(DEFAULTS)]
    top = call("summary", handle=h)
    assert len(whole_list(h, top, "/top_level_connects")) == CONNECTS
    # the summary of `load_netlist` is the answer of the tool `summary`
    assert call("load_netlist", path=str(tmp_path / "long_lists.sp"))["summary"] == top

    # an answer that holds its lists whole has no `more`
    assert "more" not in call("element_info", handle=h, path="x1.r1")


def whole_pins(h: str, answer: dict, pointer: str, limit: int = 500) -> list:
    """Every pin of the object at `pointer` of `answer` with its net: those
    shown, then the pages of `more`."""
    (cut,) = [c for c in answer["more"] if c["list"] == pointer]
    shown = answer
    for key in pointer.strip("/").split("/"):
        shown = shown[int(key)] if isinstance(shown, list) else shown[key]
    pins = list(shown.items())
    assert cut["shown"] == len(pins)
    cursor = cut["cursor"]
    while cursor is not None:
        page = call("more", handle=h, cursor=cursor, limit=limit)
        assert (page["list"], page["total"]) == (pointer, cut["total"])
        pins += page["items"].items()
        cursor = page["next_cursor"]
    assert len(pins) == cut["total"]
    return pins


def test_more_gives_the_rest_of_the_pins(tmp_path):
    # 125 inputs with names that do not fold into a bus
    names = [a + b + c for a in "abcde" for b in "abcde" for c in "abcde"]
    deck = tmp_path / "many_pins.sp"
    deck.write_text(
        "* t\n.model n nmos\n.model p pmos\n"
        + f".subckt many {' '.join(names)} vdd\n"
        + "".join(
            f"mn{n} y{n} {n} 0 0 n w=1u l=1u\nmp{n} y{n} {n} vdd vdd p w=1u l=1u\n" for n in names
        )
        + f".ends\nx1 {' '.join('n_' + n for n in names)} vdd many\nv1 vdd 0 1\n"
    )
    h = call("load_netlist", path=str(deck))["handle"]
    net = netlist_db.load(deck)
    # of a block in the level a few, of the instance that was asked more
    top = call("level_info", handle=h)
    assert [(c["list"], c["shown"]) for c in top["more"]] == [("/lines/items/0/in", 6)]
    line = net.level_info()["lines"]["items"][0]
    assert whole_pins(h, top, "/lines/items/0/in", 50) == list(line["in"].items())
    x1 = call("level_info", handle=h, path="x1")
    assert [(c["list"], c["shown"]) for c in x1["more"]] == [("/ports/in", 50)]
    assert whole_pins(h, x1, "/ports/in") == [(n, "n_" + n) for n in names]


def test_more_of_a_list_in_an_item_of_more(tmp_path):
    # 520 parameters of one line, each a sum of 60 swept names: the page of
    # `more` shortens the caveats of its items, and gives cursors to them
    names = [f"s{k}" for k in range(60)]
    deck = tmp_path / "nested.sp"
    deck.write_text(
        "* t\nv1 1 0 1\n"
        + "".join(f".param {s}=1\n.dc {s} 0 1 0.5\n" for s in names)
        + ".subckt cell a"
        + "".join(f"\n+ d{k}=1" for k in range(520))
        + "\nr1 a 0 1\n.ends\nx1 1 cell"
        + "".join(f"\n+ d{k}='{'+'.join(names)}'" for k in range(520))
        + "\n"
    )
    h = call("load_netlist", path=str(deck))["handle"]
    answer = call("resolve_element", handle=h, path="x1")
    lists = {c["list"]: c for c in answer["more"]}
    assert lists["/params"]["total"] == 520
    assert (lists["/params/0/caveats"]["shown"], lists["/params/0/caveats"]["total"]) == (50, 60)
    page = call("more", handle=h, cursor=lists["/params"]["cursor"])
    assert len(page["items"]) == 20 and page["next_cursor"] is None
    assert len(page["items"][0]["caveats"]) == 50
    inner = {c["list"]: c for c in page["more"]}
    assert len(inner) == 20
    rest = call("more", handle=h, cursor=inner["/params/519/caveats"]["cursor"])
    assert (len(rest["items"]), rest["total"], rest["next_cursor"]) == (10, 60, None)
    assert all("is swept" in c for c in rest["items"])


def test_more_refuses_what_is_no_cursor(tmp_path):
    h = long_lists(tmp_path)
    info = call("subckt_info", handle=h, name="big")
    (cut,) = [c for c in info["more"] if c["list"] == "/params"]
    assert call("more", handle=h, cursor=cut["cursor"], limit=0)["items"] == []
    assert len(call("more", handle=h, cursor=cut["cursor"], limit=10**9)["items"]) == 10
    for text in ["", "7", "/params", "e30=", cut["cursor"][:-9]]:
        assert call("more", handle=h, cursor=text)["error"]["kind"] == "bad_argument", text
    assert call("more", handle=h, cursor=cut["cursor"], limit=-1)["error"]["kind"] == "bad_argument"
    assert call("more", handle="n999", cursor=cut["cursor"])["error"]["kind"] == "unknown_handle"
    # the cursor of another netlist: the error of the query itself
    other = load("hier_counts")["handle"]
    assert call("more", handle=other, cursor=cut["cursor"])["error"]["kind"] == "not_found"


def test_a_page_has_at_most_500_items(tmp_path):
    deck = tmp_path / "many.sp"
    deck.write_text("* t\n" + "".join(f"r{k} a 0 1\n" for k in range(700)))
    h = call("load_netlist", path=str(deck))["handle"]
    first = call("net_info", handle=h, scope_path="", net="a", limit=10_000)["connections"]
    assert (len(first["items"]), first["total"], first["next_cursor"]) == (500, 700, "500")
    # the library gives the page that is asked for
    whole = netlist_db.load(deck).net_info("", "a", limit=10_000)["connections"]
    assert (len(whole["items"]), whole["next_cursor"]) == (700, None)


def test_symlinked_deck_reads_includes_beside_the_link(tmp_path):
    # the library reads `.include` from the directory of the path as given
    # (as HSPICE does), so the server must not resolve symlinks
    (tmp_path / "real").mkdir()
    (tmp_path / "link").mkdir()
    (tmp_path / "real" / "deck.sp").write_text(
        "* t\n.include 'sub.sp'\nr1 1 0 rsub\nv1 1 0 1\n.op\n.end\n"
    )
    (tmp_path / "link" / "sub.sp").write_text(".param rsub=7k\n")
    (tmp_path / "link" / "deck.sp").symlink_to(tmp_path / "real" / "deck.sp")
    h = call("load_netlist", path=str(tmp_path / "link" / "deck.sp"))["handle"]
    assert call("resolve_param", handle=h, scope_path="", name="rsub")["value"] == 7000.0


def test_letter_case_and_empty_strings():
    a = load("hier_counts", top="Leaf")
    assert load("hier_counts", top="leaf")["handle"] == a["handle"]
    # "" is "not given"
    b = load("hier_counts", top="")
    assert b["summary"]["expanded_instances"] == 24
    h = b["handle"]
    assert "items" in call("diagnostics", handle=h, level="", cursor="")
    assert "items" in call("list_subckts", handle=h, filter="", cursor="")
    # an empty choice is its default, not an error
    assert call("list_subckts", handle=h, sort="") == call("list_subckts", handle=h, sort="name")
    assert call("net_info", handle=h, scope_path="", net="1", view="")["net"] == "1"
    assert call("trace_net", handle=h, scope_path="", net="1", direction="")["hops"]["total"] > 0
    # an empty or odd-case title_line is `auto`: the same handle
    assert load("hier_counts", title_line="")["handle"] == load("hier_counts")["handle"]
    assert load("hier_counts", title_line=" AUTO ")["handle"] == load("hier_counts")["handle"]
    bad = load("hier_counts", title_line="maybe")
    assert bad["error"]["kind"] == "bad_argument", bad


def test_odd_arguments_give_answers_or_errors():
    h = load("hier_counts")["handle"]
    assert len(call("list_subckts", handle=h, limit=10**20)["items"]) == 4
    assert call("trace_net", handle=h, scope_path="", net="1", depth=2**64)["hops"]["total"] == 24
    assert call("trace_net", handle=h, scope_path="", net="1", depth=-1)["error"]["kind"] == "bad_argument"
    assert call("load_netlist", path="a\x00b")["error"]["kind"] in ("bad_argument", "load_failed")


def test_resolve_model(tmp_path):
    (tmp_path / "pdk.lib").write_text(
        "* pdk\n.lib tt\n.param dv=0.01\n.lib 'pdk.lib' core\n.endl tt\n.lib core\n"
        ".subckt mac d g s b l=100n w=1u\n"
        ".model n.1 nmos level=54 lmin=0 lmax=1u wmin=0 wmax=1 vth0='0.3+dv+1e-8/l'\n"
        ".model n.2 nmos level=54 lmin=1u lmax=1 wmin=0 wmax=1 vth0='0.5+dv'\n"
        "M0 d g s b n l=l w=w\n.ends mac\n.endl core\n"
    )
    (tmp_path / "top.sp").write_text(
        "* t\n.lib 'pdk.lib' tt\nX1 d g 0 0 mac l=0.1u\nX2 d g 0 0 mac l=2u\nV1 d 0 1\n.end\n"
    )
    h = call("load_netlist", path=str(tmp_path / "top.sp"))["handle"]
    m = call("resolve_model", handle=h, path="x1.m0", names=["vth0"])
    assert (m["card"]["name"], m["card"]["scope"]) == ("n.1", "x1")
    assert abs(m["params"]["items"][0]["value"] - 0.41) < 1e-12
    m2 = call("resolve_model", handle=h, path="x2.m0", names=["vth0"], cursor="")
    assert m2["card"]["name"] == "n.2"
    assert abs(m2["params"]["items"][0]["value"] - 0.51) < 1e-12
    # an empty list of names is all the items
    assert call("resolve_model", handle=h, path="x2.m0", names=[])["params"]["total"] == 6
    assert call("resolve_model", handle=h, path="x1")["error"]["kind"] == "bad_argument"
