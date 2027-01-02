// What a name tells (src/signal/names.h): the devices of design kits, sizes, pins and supplies.
#include "signal/names.h"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

using namespace spice;
using namespace spice::signal;
using std::string;
using Texts = std::vector<std::string>;

namespace {

// `mosfet n`, `mosfet n?` if it is not sure, `bjt p`, `resistor`; `none`
string device(const string& name) {
    const DeviceName found = device_in(name);
    const string type = found.type == 0 ? "" : string(" ") + found.type;
    switch (found.line) {
    case RecordKind::Mosfet: return "mosfet" + type + (found.is_sure ? "" : "?");
    case RecordKind::Bjt: return "bjt" + type;
    case RecordKind::Resistor: return "resistor" + type;
    case RecordKind::Capacitor: return "capacitor" + type;
    case RecordKind::Inductor: return "inductor" + type;
    case RecordKind::Diode: return "diode" + type;
    default: return found.is_known() ? "another line" : "none";
    }
}

// Each name with what it is, as in `expected`
template <class F>
void expect_each(const std::map<string, Texts>& expected, F what) {
    for (const auto& [answer, names] : expected) {
        for (const string& name : names) EXPECT_EQ(what(name), answer) << name;
    }
}

} // namespace

// Names as the kits of several foundries, open ones among them, and the library of Virtuoso have
// them
TEST(SignalNames, TheDevicesOfDesignKits) {
    expect_each(
        {
            {"mosfet n",
             {"nmos", "nmos4", "NMOS_RF", "nch", "nch_mac", "nch_lvt_mac", "nch_25od33_mac", "nfet",
              "nfet_03v3", "sky130_fd_pr__nfet_01v8_lvt", "sg13_lv_nmos", "nmos_rf_dnwell",
              "nmosfet_5v", "nch.3"}},
            {"mosfet p",
             {"pmos", "pmos4", "PCH_HVT_MAC", "pfet_06v0", "sky130_fd_pr__pfet_g5v0d10v5",
              "sg13_hv_pmos", "pmosfet_5v"}},
            // (other cells could be called so as well)
            {"mosfet n?",
             {"n18", "n_18_mm", "n12ll_ckt", "N_33_G2", "nlvt", "nsvt_ckt", "nhvt18", "lvtnfet",
              "dnfet", "mn", "mn_lv", "n", "io_n", "hvn20", "g45n1svt", "fet_n"}},
            {"mosfet p?",
             {"p18", "p_18_mm", "P_18_G2", "plvt_ckt", "pulvtll", "io_p", "core_p_18", "mp",
              "hvp"}},
            {"bjt n", {"npn", "npn10_mac", "npn_10p00x10p00", "vnpn", "npn13G2"}},
            {"bjt p", {"pnp", "pnp5_mac", "sky130_fd_pr__pnp_05v5_W3p40L3p40", "pnp_5"}},
            {"resistor", {"resistor",    "res",      "rppoly",     "rppolywo_m",
                          "rnodwo",      "rhim",     "rhiresp_mm", "rm1",
                          "rm1_m",       "rupolym",  "opppcres",   "RNPPO_MM",
                          "ppolyf_u_1k", "npolyf_u", "nwell_res",  "sky130_fd_pr__res_high_po_0p35",
                          "rhigh",       "rppd",     "rsil",       "pplus_u"}},
            {"capacitor",
             {"capacitor", "cap", "mimcap", "mimcap_2p0_sin", "mimcapa", "crtmom", "cfmom",
              "cfmom2t", "cap_mim_2f0_m4m5_noshield", "sky130_fd_pr__cap_mim_m3_1", "cap_cmim",
              "nmoscap_18", "ncap_25", "nmosvar", "moscap_rf", "varactor", "xjvar", "decap"}},
            {"diode",
             {"diode", "dio", "ndio_mac", "pdio_18", "photodiode", "diode_nd2ps_03v3", "dnwpsub",
              "dpwdnw"}},
            {"inductor", {"ind", "ind_sym", "inductor", "spiral_std_mu_z", "sym_spiral"}},
        },
        device);
}

// What only begins or ends like a device
TEST(SignalNames, OtherCells) {
    expect_each({{"none", {"",           "nand2",    "nor3_x4",   "por",           "port_mux",
                           "ptap",       "ntap1",    "ndiff",     "njfet",         "inv",
                           "buf",        "bandgap",  "ldo",       "opamp",         "reset_sync",
                           "capture_ff", "radio_tx", "audio_amp", "variable_gain", "respond",
                           "bjt_core",   "clk_gate"}}},
                device);
}

// The model of an M line can only be a transistor: also `nand` is a name for one there
TEST(SignalNames, TheTypeOfAModel) {
    expect_each({{"n", {"nch", "nand", "core_n", "modn1", "lvtnfet", "n"}},
                 {"p", {"pch", "por", "PMOS_3p3", "io_p"}},
                 {"", {"", "modx", "core", "lvt", "18", "switch"}}},
                [](const string& name) {
                    const char type = transistor_type(name);
                    return type == 0 ? string() : string(1, type);
                });
}

TEST(SignalNames, ABinIsNoPartOfTheName) {
    EXPECT_EQ(without_bin("nch.12"), "nch");
    for (const char* name : {"nch", "nch.", "nch.x", ".3", "a.b3"}) {
        EXPECT_EQ(without_bin(name), name);
    }
}

TEST(SignalNames, TheSizesOfATransistor) {
    expect_each({{"width", {"w", "W", "wr", "wf", "wtot", "width"}},
                 {"length", {"l", "lr", "LG", "length"}},
                 {"fingers", {"nf", "nr", "ng", "fingers", "nfinger"}},
                 {"fins", {"nfin", "nfins", "fins"}},
                 {"times", {"m", "multi", "mult", "mf"}},
                 {"", {"", "ww", "area", "nfx", "layout", "r", "c", "model"}}},
                [](const string& name) -> string {
                    switch (size_in(name)) {
                    case DeviceSize::Width: return "width";
                    case DeviceSize::Length: return "length";
                    case DeviceSize::Fingers: return "fingers";
                    case DeviceSize::Fins: return "fins";
                    case DeviceSize::Times: return "times";
                    case DeviceSize::None: break;
                    }
                    return "";
                });
}

TEST(SignalNames, WhatFollowsFromTheLayout) {
    for (const char* name : {"ad", "AS", "pd", "nrd", "sa", "sa1", "sca", "spa2", "sodx1", "geo"}) {
        EXPECT_TRUE(is_layout(name)) << name;
    }
    for (const char* name : {"", "w", "l", "nf", "m", "area", "1", "add"}) {
        EXPECT_FALSE(is_layout(name)) << name;
    }
}

TEST(SignalNames, ThePinsOfDevices) {
    const auto pins = [](RecordKind device) {
        string names;
        for (std::size_t k = 0; k < 6; ++k) {
            const auto name = usual_pin(device, k);
            if (!name.empty()) names += (names.empty() ? "" : " ") + string(name);
        }
        return names;
    };
    EXPECT_EQ(pins(RecordKind::Mosfet), "d g s b");
    EXPECT_EQ(pins(RecordKind::Jfet), "d g s b");
    EXPECT_EQ(pins(RecordKind::Bjt), "c b e s");
    EXPECT_EQ(pins(RecordKind::Diode), "p n");
    EXPECT_EQ(pins(RecordKind::Resistor), "1 2");
    EXPECT_EQ(pins(RecordKind::VoltageSource), "1 2");
    EXPECT_EQ(pins(RecordKind::SubcktCall), "");
    EXPECT_EQ(pins(RecordKind::ControlledSource), "");

    for (const char* name : {"s", "S", "source", "ns"}) {
        EXPECT_EQ(place_of_pin(RecordKind::Mosfet, name), 2u) << name;
    }
    EXPECT_EQ(place_of_pin(RecordKind::Bjt, "s"), 3u);
    EXPECT_EQ(place_of_pin(RecordKind::Diode, "cathode"), 1u);
    EXPECT_EQ(place_of_pin(RecordKind::Mosfet, "out"), kNoPlace);
    // (it does not matter which one comes first)
    EXPECT_EQ(place_of_pin(RecordKind::Resistor, "1"), kNoPlace);
}

TEST(SignalNames, Supplies) {
    expect_each(
        {{"p",
          {"vdd", "VDD", "vdd!", "avdd", "vddio", "dvdd18", "vdd_core", "vcc", "vccq", "vpwr",
           "vpp", "vbat", "vbatt", "pwr", "vdd#3", "n_vdd_m3_s"}},
         {"n",
          {"0", "gnd", "gnd!", "ground", "vss", "AVSS", "vssio", "agnd", "vgnd", "dgnd_1", "vee",
           "avee", "n_avss_m3_s"}},
         // signals about a supply, and other nets
         {"", {"",         "vdd_ok",  "en_vddio", "vdd_on", "vdd_off", "vdd_dn", "vdd18_sel<2>",
               "vdd_good", "pwr_rdy", "n_vdd_ok", "vddvss", "vin",     "vout",   "vref",
               "vreg",     "vb",      "out",      "1",      "net12",   "bias",   "n_out_m3_d"}}},
        [](const string& name) {
            const char type = supply_type(name);
            return type == 0 ? string() : string(1, type);
        });
}
