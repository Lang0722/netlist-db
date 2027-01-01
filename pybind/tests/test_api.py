"""The Python API, on the decks that HSPICE ran."""

import os
import pathlib
import sys
import tempfile

import pytest

import netlist_db

sys.path.append(str(pathlib.Path(__file__).resolve().parents[2] / "tests"))
from hspice import unpack

# (a deck of tests/hspice/ is DECKS/NAME/deck.sp)
FOLDER = tempfile.TemporaryDirectory()
DECKS = pathlib.Path(FOLDER.name)
unpack(DECKS)


def load_deck(name: str) -> netlist_db.Netlist:
    return netlist_db.load(DECKS / name / "deck.sp")


def test_load_and_summary():
    s = load_deck("hier_counts").summary()
    assert s["root"] == "top-level"
    assert s["parhier"] == "global"
    assert s["expanded_instances"] == 24
    assert s["expanded_devices"] == {"resistor": 48, "capacitor": 5, "mosfet": 17, "vsource": 1}
    assert s["errors"] == 0
    # a pathlib path and a str path load the same deck
    assert netlist_db.load(str(DECKS / "hier_counts" / "deck.sp")).summary() == s


def test_the_copies_of_each_subckt():
    net = load_deck("hier_counts")
    rows = net.list_subckts(limit=500)
    copies = {r["name"]: r["copies"] for r in rows["items"]}
    assert copies == {"blk": 2, "mid": 5, "leaf": 17, "unused": 0}
    by_copies = net.list_subckts(sort="copies")["items"]
    assert by_copies[0]["name"] == "leaf"
    info = net.subckt_info("leaf")
    assert info["copies"] == 17
    assert net.instances_of("blk")["total"] == 2
    t = net.subckt_text("leaf")
    assert t["first_line"] == t["loc"]["line"] == 5
    assert t["lines"]["items"] == [
        ".subckt leaf a b", "rmk_leaf a b 1k", "mn a a b b nch w=1u l=1u", ".ends",
    ]
    assert t["caveats"] == []


def test_every_port_and_pin_is_given(tmp_path):
    # the top cell of a chip: 1300 ports, and an `X` line with as many pins
    n = 1300
    deck = tmp_path / "many_ports.sp"
    deck.write_text(
        "* t\n.subckt big "
        + " ".join(f"p{k}" for k in range(n))
        + "\nr1 p0 p1 1k\n.ends\nx1 "
        + " ".join(f"n{k}" for k in range(n))
        + " big\n"
    )
    net = netlist_db.load(deck)
    assert net.subckt_info("big")["ports"] == [f"p{k}" for k in range(n)]
    pins = net.element_info("x1")["pins"]
    assert [(p["role"], p["net"]) for p in pins] == [(f"p{k}", f"n{k}") for k in range(n)]
    # a page holds as many items as it is asked for
    on_p0 = net.net_info("x1", "p0", limit=10**30)["connections"]
    assert (len(on_p0["items"]), on_p0["next_cursor"]) == (1, None)


def test_resolve_param_chain():
    net = load_deck("parhier_global")
    p = net.resolve_param("x1", "whowins")
    assert p["value"] == 4.0
    assert p["chain"][-1]["kind"] == "GlobalParam"
    ep = net.resolve_element("x1.r1")
    r = next(x for x in ep["params"] if x["name"] == "r")
    assert r["value"] == 4.0
    assert net.element_info("x1.r1")["kind"] == "resistor"


def test_devices(tmp_path):
    deck = tmp_path / "deck.sp"
    deck.write_text(
        "* t\n.model nch nmos level=54\n.subckt inv A y w=2u\nMn y A 0 0 nch w=w l=1u m=2\n"
        ".ends\nX1 IN out inv w=4u m=3\nXq in out 0 0 pdk_nfet W=1\nR1 out 0 '1+v(out)'\n.end\n"
    )
    net = netlist_db.load(deck)
    answer = net.devices()
    assert [d["path"] for d in answer["devices"]["items"]] == ["r1", "xq", "x1.mn"]
    r1, xq, mn = answer["devices"]["items"]
    assert (mn["kind"], mn["model"], mn["model_type"], mn["m"]) == ("mosfet", "nch", "nmos", 6)
    assert mn["nodes"] == ["out", "in", "0", "0"]
    assert mn["params"] == {"l": 1e-6, "w": 4e-6, "nf": 1}
    assert (xq["kind"], xq["model"], xq["params"]) == ("instance", "pdk_nfet", {"w": 1})
    assert r1["params"] == {"r": "1+v(out)"}
    assert net.devices("x1", kind="mosfet")["devices"]["items"] == [mn]
    page = net.devices(limit=2)["devices"]
    assert (page["total"], page["next_cursor"]) == (3, "2")
    assert net.devices(cursor="2")["devices"]["items"] == [mn]
    assert net.devices(kind="transistor")["error"]["kind"] == "bad_argument"


def test_full_node_name():
    net = load_deck("hier_counts")
    i = net.net_info("", "x1.xm1.n1")
    assert (i["scope"], i["net"], i["def"]) == ("x1.xm1", "n1", "mid")
    assert "full node name" in i["caveats"][0]
    t = net.trace_net("", "x1.xm1.xl1.a", direction="up", depth=3)
    assert t["scope"] == "x1.xm1.xl1" and t["hops"]["total"] == 3

    # a net name with a `.`, and nets that HSPICE joins (decks `node_dotted_*`)
    i = load_deck("node_dotted_in_subckt").net_info("", "x1.n.1")
    assert (i["scope"], i["net"]) == ("x1", "n.1")
    j = load_deck("node_dotted_collision").net_info("x1", "n")
    assert "HSPICE joins" in j["caveats"][0]


def test_rcl_reading_and_protected_subckt():
    e = load_deck("rcl_param_tc").element_info("r1")
    assert e["model"] is None
    assert [(p["name"], p["text"]) for p in e["params"]] == [("r", "rval"), ("tc1", "0.004")]
    s = load_deck("prot_subckt").summary()
    assert s["errors"] == 0


def test_error_is_dict():
    net = load_deck("hier_counts")
    e = net.subckt_info("lef")
    assert set(e) == {"error"}
    assert e["error"]["kind"] == "not_found"
    assert "leaf" in e["error"]["suggestions"]
    assert "lef" in e["error"]["message"]
    for bad in (
        net.list_subckts(sort="size"),
        net.net_info("", "n1", view="flat"),
        net.trace_net("", "n1", direction="sideways"),
        net.diagnostics(level="fatal"),
        net.diagnostics(limit=-1),
        net.trace_net("", "n1", depth=-1),
        net.diagnostics(cursor="x"),
    ):
        assert bad["error"]["kind"] == "bad_argument", bad
    with pytest.raises(OSError):
        netlist_db.load(DECKS / "no_such_case" / "deck.sp")
    with pytest.raises(ValueError):
        netlist_db.load(DECKS / "hier_counts" / "deck.sp", title_line="maybe")
    with pytest.raises(ValueError):
        netlist_db.load(DECKS / "hier_counts" / "deck.sp", top="nosuch")


def test_a_wrong_type_raises():
    net = load_deck("hier_counts")
    for ask in (
        lambda: net.element_info(3),
        lambda: net.subckt_info(None),
        lambda: net.resolve_param("", None),
        lambda: net.diagnostics(level=3),
        lambda: net.diagnostics(limit="5"),
        lambda: net.net_info("", "n1", cursor=5),
        lambda: net.net_info("", "n1", view=None),
        lambda: net.resolve_model("x1.xl0.mn", names=5),
        lambda: netlist_db.load(5),
        lambda: netlist_db.load(DECKS / "hier_counts" / "deck.sp", top=5),
        lambda: netlist_db.load(DECKS / "hier_counts" / "deck.sp", lib_override=[("a", 1, "b")]),
    ):
        with pytest.raises(TypeError):
            ask()


def test_paths_and_words(tmp_path):
    deck = tmp_path / "d\u00e9ck.sp"
    deck.write_text("r1 a 0 1\nr2 a 0 2\n")
    elements = lambda **options: netlist_db.load(deck, **options).net_info("", "a")["total"]
    assert elements(title_line="yes") == 1
    assert elements(title_line=" No ") == 2
    # bytes are the name that the file system has
    assert netlist_db.load(os.fsencode(deck)).net_info("", "a")["total"] == 1
    with pytest.raises(ValueError):
        netlist_db.load(str(deck) + "\0")


def test_analyses(tmp_path):
    deck = tmp_path / "deck.sp"
    deck.write_text("* t\n.param vmax=2\nv1 a 0 1\nr1 a 0 1\n.temp 25 75\n"
                    ".dc v1 0 vmax 0.5\n.tran 1n 10n uic\n.end\n")
    answer = netlist_db.load(deck).analyses()
    assert answer["temperatures"] == [25, 75] and answer["caveats"] == []
    dc, tran = answer["analyses"]["items"]
    assert dc["loops"] == [{
        "kind": "step", "changes": [{"kind": "source", "name": "v1"}],
        "points": 5, "first": [0], "last": [2],
    }]
    assert (tran["intervals"], tran["uic"]) == ([{"step": 1e-9, "stop": 1e-8}], True)
    assert netlist_db.load(deck).analyses(limit=1)["analyses"]["next_cursor"] == "1"


def test_outputs_and_measures(tmp_path):
    deck = tmp_path / "deck.sp"
    deck.write_text("* t\n.param vdd=2\nv1 a 0 1\nr1 a 0 1\n.tran 1n 10n\n"
                    ".print v(a) y=par('v(a)*vdd')\n.meas m1 max v(a) from=1n\n"
                    ".meas m2 when v(a)='vdd/4' rise=last\n.meas m3 param='m1*vdd'\n.end\n")
    answer = netlist_db.load(deck).analyses(limit=2)
    (output,) = answer["outputs"]["items"]
    assert (output["command"], output["analysis"]) == ("print", "tran")
    assert output["variables"] == ["v(a)", "y=par('v(a)*2')"] and output["loc"]["line"] == 6
    m1, m2 = answer["measures"]["items"]
    assert m1["parts"] == [{"kind": "max", "variables": ["v(a)"], "values": {"from": 1e-9}}]
    assert m2["parts"][0]["values"] == {"val": 0.5, "rise": -1}
    assert answer["measures"]["next_cursor"] == "2"
    rest = netlist_db.load(deck).analyses(cursor="2")
    assert rest["outputs"]["items"] == []
    assert rest["measures"]["items"][0]["parts"][0]["values"] == {"param": "m1*2"}


def test_net_info_paging(tmp_path):
    lines = ["* fanout", "v1 hub 0 1"] + [f"r{k} hub n{k} 1k" for k in range(120)]
    deck = tmp_path / "fanout.sp"
    deck.write_text("\n".join(lines) + "\n")
    net = netlist_db.load(deck)
    p1 = net.net_info("", "hub")
    assert p1["total"] == 121
    assert len(p1["connections"]["items"]) == 50
    seen = [c["element"] for c in p1["connections"]["items"]]
    cursor = p1["connections"]["next_cursor"]
    while cursor is not None:
        p = net.net_info("", "hub", limit=50, cursor=cursor)
        seen += [c["element"] for c in p["connections"]["items"]]
        cursor = p["connections"]["next_cursor"]
    assert seen == ["v1"] + [f"r{k}" for k in range(120)]
    t = net.trace_net("", "hub", direction="both", depth=2)
    assert t["hops"]["total"] == 0


def test_dspf_and_views():
    net = load_deck("dspf_included")
    a = net.net_info("xi", "A")
    assert [c["pin_role"] for c in a["connections"]["items"]] == ["g", "g"]
    assert a["parasitics"]["r_count"] == 3
    phys = net.net_info("xi", "A", view="physical", limit=0)
    assert phys["total"] == 10
    assert net.summary()["dspf"][0]["mode"] == "included"
    up = net.trace_net("xi", "a", direction="up", depth=1)
    assert up["hops"]["items"][0]["to_net"] == "in"


def test_lib_override(tmp_path):
    (tmp_path / "models.lib").write_text(
        ".lib tt\n.param rv=1k\n.endl tt\n.lib ff\n.param rv=2k\n.endl ff\n"
    )
    (tmp_path / "main.sp").write_text(
        "* t\n.lib 'models.lib' tt\nv1 1 0 1\nr1 1 0 rv\n.end\n"
    )
    base = netlist_db.load(tmp_path / "main.sp")
    assert base.resolve_param("", "rv")["value"] == 1000.0
    ff = netlist_db.load(
        tmp_path / "main.sp", lib_override=[(tmp_path / "models.lib", "tt", "ff")]
    )
    assert ff.resolve_param("", "rv")["value"] == 2000.0


# A PDK library in the macro-model style (corners, a wrapper subckt with
# binned cards inside it), and a circuit that uses it
PDK = """* pdk
.lib tt
.param dvth_g=0
.lib 'pdk.lib' core
.endl tt
.lib ff
.param dvth_g=-0.03
.lib 'pdk.lib' core
.endl ff
.lib core
.subckt nch_mac d g s b l=100n w=1u nf=1
.param dvth_l='5e-9/l'
.model nch.1 nmos level=54 lmin=20n lmax=200n wmin=0.1u wmax=5u vth0='0.35+dvth_g+dvth_l' tox=1.2n
.model nch.2 nmos level=54 lmin=200n lmax=2u wmin=0.1u wmax=5u vth0='0.40+dvth_g' tox=1.2n
M0 d g s b nch l=l w=w nf=nf
.ends nch_mac
.endl core
"""

TOP = """* circuit
.lib 'pdk.lib' tt
X1 d g 0 0 nch_mac l=60n w=2u nf=2
X2 d g 0 0 nch_mac l=500n w=1u
V1 d 0 1
.end
"""


def test_resolve_model(tmp_path):
    (tmp_path / "pdk.lib").write_text(PDK)
    (tmp_path / "top.sp").write_text(TOP)
    net = netlist_db.load(tmp_path / "top.sp")
    m = net.resolve_model("x1.m0", names=["vth0", "tox"])
    assert (m["card"]["name"], m["card"]["scope"], m["card"]["def"]) == ("nch.1", "x1", "nch_mac")
    assert m["selection"]["by"] == "bin" and m["selection"]["ranges"][1]["value"] == 1e-6
    vth0, tox = m["params"]["items"]
    assert vth0["value"] == pytest.approx(0.35 + 5e-9 / 60e-9)
    assert vth0["chain"][0]["kind"] == "ModelParam"
    assert tox["value"] == pytest.approx(1.2e-9)
    # the names of any iterable; none: all
    some = net.resolve_model("x1.m0", names=(name for name in ("tox",)))["params"]["items"]
    assert [p["name"] for p in some] == ["tox"]
    assert net.resolve_model("x1.m0", names=())["params"]["total"] == 7
    # one name as a string; the other bin; another corner
    assert net.resolve_model("x2.m0", names="vth0")["params"]["items"][0]["value"] == pytest.approx(0.4)
    ff = netlist_db.load(tmp_path / "top.sp", lib_override=[(tmp_path / "pdk.lib", "tt", "ff")])
    got = ff.resolve_model("x1.m0", names=["vth0"])["params"]["items"][0]["value"]
    assert got == pytest.approx(0.32 + 5e-9 / 60e-9)
    # all the items, in pages
    first = net.resolve_model("x1.m0", limit=2)
    assert [p["name"] for p in first["params"]["items"]] == ["level", "lmin"]
    assert first["params"]["total"] == 7
    rest = net.resolve_model("x1.m0", cursor=first["params"]["next_cursor"])
    assert rest["params"]["items"][-1]["name"] == "tox"
    # errors are dicts
    assert net.resolve_model("x1")["error"]["kind"] == "bad_argument"
    assert net.resolve_model("x9.m0")["error"]["kind"] == "not_found"
    assert net.resolve_model("x1.m0", limit=-1)["error"]["kind"] == "bad_argument"
    # a deck of tests/hspice: a top-level card with no bins
    exact = load_deck("hier_counts").resolve_model("x1.xl0.mn")
    assert exact["card"]["scope"] == "" and exact["selection"]["by"] == "exact"
    first = exact["params"]["items"][0]
    assert (first["name"], first["value"]) == ("level", 1.0)


SIGNALS = pathlib.Path(__file__).resolve().parents[2] / "tests" / "decks" / "signals.sp"


def every_item(ask, field):
    """The items of all the pages, three on each"""
    items, cursor = [], None
    while True:
        page = ask(limit=3, cursor=cursor)[field]
        items += page["items"]
        cursor = page["next_cursor"]
        if cursor is None:
            assert len(items) == page["total"]
            return items


def test_trace_signal():
    net = netlist_db.load(SIGNALS)
    back = net.trace_signal("", "out[2]")
    assert (back["net"], back["direction"], back["all_steps"]) == ("out[2]", "back", 10)
    first = back["steps"]["items"][0]
    assert first == {
        "step": 1,
        "net": "out[2]",
        "by": "xram.xs2",
        "cell": "inv",
        "pin": "y",
        "inverts": True,
        "from": {"a": "xram.blb[2]"},
    }
    last = back["steps"]["items"][-1]
    assert (last["net"], last["register"]) == ("wl[{i}]", True)
    assert (last["for"], last["count"]) == ("i=0..3", 4)
    assert [end["end"] for end in back["ends"]] == ["register", "source"]
    assert net.trace_signal("xram", "blb[2]", depth=1)["all_steps"] == 5
    everything = net.trace_signal("", "out[2]", registers="through", limit=10**9)
    assert everything["all_steps"] == 31
    ask = lambda **page: net.trace_signal("", "out[2]", registers="through", **page)
    assert every_item(ask, "steps") == everything["steps"]["items"]

    forward = net.trace_signal("", "ck", "forward")
    assert forward["direction"] == "forward"
    assert {row["net"] for row in forward["steps"]["items"]} >= {"w[{i}]", "wl[{i}]"}
    path = net.trace_signal("", "ck", to="wl[3]")
    assert (path["direction"], path["to"], path["found"]) == ("path", "wl[3]", True)
    assert [row["net"] for row in path["steps"]["items"]] == ["xl1.ckb", "xl1.cki", "wl[3]"]
    assert net.trace_signal("", "vref", to="wl[3]")["found"] is False


def test_what_is_on_a_net():
    net = netlist_db.load(SIGNALS)
    vdd = net.net_summary("", "vdd")
    assert (vdd["supply"], vdd["pins"], vdd["level"]) == ("power", 263, "")
    assert vdd["devices"][0] == {
        "kind": "mosfet",
        "model": "pch",
        "pin": "b",
        "count": 147,
        "first": "xl0.xb1.mp",
    }
    assert sum(part["pins"] * part.get("count", 1) for part in vdd["parts"]["items"]) == 263
    ask = lambda **page: net.net_summary("", "vdd", **page)
    assert every_item(ask, "parts") == vdd["parts"]["items"]
    assert "outside" not in vdd and net.net_summary("xl0", "vdd")["outside"] == 179

    on = net.devices(nets=["d=vreg", "s=vdd"])
    assert on["nets"] == ["vreg", "vdd"]
    (device,) = on["devices"]["items"]
    assert (device["path"], device["pins"]) == ("xldo.mpass", ["d", "s"])
    assert net.devices(nets="g=ck") == net.devices(nets=("g=ck",))
    assert net.devices(nets=[]) == net.devices()
    assert "nets" not in net.devices() and "pins" not in net.devices()["devices"]["items"][0]
    ask = lambda **page: net.devices("xl1", nets=["ck"], **page)
    assert [d["path"] for d in every_item(ask, "devices")] == ["xl1.xb1.mn", "xl1.xb1.mp"]


def test_level_info():
    net = netlist_db.load(SIGNALS)
    lane = net.level_info("xl1")
    assert (lane["path"], lane["cell"], lane["nets"]) == ("xl1", "lane", 6)
    assert lane["kinds"][0] == {"cell": "ff", "count": 4, "transistors": 20}
    assert lane["ports"] == {
        "in": {"d[{0..3}]": "w[{0..3}]", "ck": "ck", "en": "en"},
        "out": {"q[{0..3}]": "wl[{0..3}]"},
    }
    assert lane["lines"]["items"][0] == {
        "name": "xf{i}",
        "cell": "ff",
        "in": {"d": "n[{i}]", "ck": "cki"},
        "out": {"q": "q[{i}]"},
        "for": "i=0..3",
        "count": 4,
    }
    top = net.level_info()
    assert (top["path"], top["all_lines"]) == ("", 16)
    assert every_item(net.level_info, "lines") == top["lines"]["items"]
    vck = next(row for row in top["lines"]["items"] if row["name"] == "vck")
    assert vck["pins"] == {"1": "ck", "2": "0"}
    assert vck["params"] == {"dc": 0, "pulse": "0 1.8 1e-9 5e-11 5e-11 5e-9 1e-8"}


def test_what_the_new_questions_refuse():
    net = netlist_db.load(SIGNALS)
    for bad, kind in (
        (net.trace_signal("", "nosuch"), "not_found"),
        (net.trace_signal("", "ck", to="nosuch"), "not_found"),
        (net.trace_signal("", "ck", "sideways"), "bad_argument"),
        (net.trace_signal("", "ck", registers="maybe"), "bad_argument"),
        (net.trace_signal("", "ck", depth=-1), "bad_argument"),
        (net.trace_signal("", "vdd", "forward"), "bad_argument"),
        (net.net_summary("xz", "ck"), "not_found"),
        (net.net_summary("", "ck", cursor="x"), "bad_argument"),
        (net.level_info("vdd"), "bad_argument"),
        (net.level_info(limit=-1), "bad_argument"),
        (net.devices(nets=["nosuch"]), "not_found"),
        (net.devices(nets=["g="]), "bad_argument"),
    ):
        assert bad["error"]["kind"] == kind, bad
    for ask in (
        lambda: net.trace_signal("", None),
        lambda: net.trace_signal("", "ck", depth="2"),
        lambda: net.trace_signal("", "ck", to=5),
        lambda: net.net_summary("", 5),
        lambda: net.level_info(None),
        lambda: net.devices(nets=5),
    ):
        with pytest.raises(TypeError):
            ask()
