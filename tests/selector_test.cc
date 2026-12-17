// The query engine reads each MOSFET as the model selector
// (`for_each_mosfet_model`) does: same model, L, W and card, or no card for an
// error of the same kind. No deck has an `.if`: the query engine reads all its
// branches.
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/element_info.h"
#include "query/old/load.h"
#include "query/old/params/resolve_model.h"
#include "query/resolve_element.h"
#include "query/session.h"
#include "spice/models.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
using namespace spice::query::old;
using std::string;
using std::string_view;

// A deck, by name. `* t` comes before its text, and `V1 d 0 1` and `.end`
// after it.
struct TestDeck {
    const char* name;
    const char* text;
};

const TestDeck kDecks[] = {
    {"model_word",
     ".param lv=1u wv=2u adp=1p asp=2p\n"
     ".model nch nmos level=54\n"
     "M1 d g s b nch lv wv\n"
     "M2 d g s b nch lv 'wv*2'\n"
     "M3 d g s b nch 'lv' 'wv'\n"
     "M4 d g s b nch 1u wv\n"
     "M5 d g s b nch lv 2u\n"
     "M6 d g s b nch lv wv adp asp\n"},
    {"compare_near",
     ".model n nmos level=54\n"
     ".param fin=0.016u\n"
     ".subckt mac d g tw=1u\n"
     ".param rv='(tw==0.048u)?1u:2u'\n"
     ".param low='(tw<=0.048u)?1u:2u'\n"
     "M0 d g 0 0 n l=rv w=low\n"
     ".ends\n"
     "X1 d g mac tw='fin*3'\n"},
    {"compare_product",
     ".model n nmos level=54\n"
     ".param wf=0.12u nf=3 wt='nf*wf'\n"
     "M1 d g 0 0 n l='wt>=0.36u?1u:2u' w='wt==0.36u?1u:2u'\n"},
    // the arithmetic at its limits, as HSPICE gives it in both engines
    // (decks of `scripts/hspice_kit/engines`)
    {"engine_limits",
     ".model n nmos level=54\n"
     ".param z=0\n"
     "M1 d g 0 0 n l='(1/z)*1e-34' w='(1e-30 ? 1u : 2u)'\n"
     "M2 d g 0 0 n l='exp(1000)*1e-41' w='(log(z)+65)*1u'\n"
     "M3 d g 0 0 n l='(asin(2)+acos(-2)+1)*1u' w='(pow(z,0)+pwr(z,-1)+1)*1u'\n"
     "M4 d g 0 0 n l='(db(z)+561)*1u' w='(cosh(100)/1e34)*1u'\n"
     "M5 d g 0 0 n l='(z/z+1)*1u' w='(1 < 1+1e-14 ? 1u : 2u)'\n"},
    {"passed_loop",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param k=2 c=1u\n"
     ".subckt s d g a=1u\n"
     ".param c='a*3'\n"
     "M1 d g 0 0 n l=c w=a\n"
     ".ends\n"
     "X1 d g s a='c*k'\n"},
    {"passed_loop_other",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param a=1u k=2\n"
     ".subckt c d g s b\n"
     ".param q='a*3'\n"
     "M1 d g s b n l=q w=a\n"
     ".ends\n"
     "x1 d g s b c a='q*k'\n"
     ".param q=5u\n"},
    {"passed_cross",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param a=1u b=1u\n"
     ".subckt s d g a=5u b=5u\n"
     "M1 d g 0 0 n l=a w=b\n"
     "M2 d g 0 0 n l=b w=a\n"
     ".ends\n"
     "X1 d g s a='b*2' b='a*3'\n"},
    {"passed_cross_swapped",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param a=1u b=1u\n"
     ".subckt s d g a=5u b=5u\n"
     "M1 d g 0 0 n l=a w=b\n"
     "M2 d g 0 0 n l=b w=a\n"
     ".ends\n"
     "X1 d g s b='a*3' a='b*2'\n"},
    {"body_self",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param w=2u\n"
     ".subckt c d g s b\n"
     ".param w='w*3'\n"
     "M1 d g s b n l=1u w=w\n"
     ".ends\n"
     "x1 d g s b c\n"},
    {"default_self",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".param w=2u\n"
     ".subckt c d g s b w='w*3'\n"
     "M1 d g s b n l=1u w=w\n"
     ".ends\n"
     "x1 d g s b c\n"},
    {"self_two_levels",
     ".option parhier=local\n"
     ".model n nmos level=54\n"
     ".subckt leaf d g s b\n"
     ".param w='w*3'\n"
     "M1 d g s b n l=1u w=w\n"
     ".ends\n"
     ".subckt mid d g s b\n"
     ".param w=1u\n"
     "x1 d g s b leaf\n"
     ".ends\n"
     "x1 d g s b mid\n"},
    {"option_wl",
     ".model n nmos level=54\n"
     "M1 d g 0 0 n 1u 2u\n"
     "M2 d g 0 0 n l=1u w=2u\n"
     ".subckt z a\n"
     ".option wl\n"
     ".ends\n"},
    {"option_wl_alter",
     ".model n nmos level=54\n"
     "M1 d g 0 0 n 1u 2u\n"
     ".op\n"
     ".alter\n"
     ".option wl\n"},
    {"option_wl_alter_include",
     ".model n nmos level=54\n"
     "M1 d g 0 0 n 1u 2u\n"
     ".op\n"
     ".alter\n"
     ".include 'wl.sp'\n"},
    {"option_wl_after_include",
     ".include 'wl.sp'\n"
     ".option wl=0\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n 1u 2u\n"},
    {"option_wl_before_include",
     ".include 'wl0.sp'\n"
     ".option wl\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n 1u 2u\n"},
    {"model_after_alter",
     ".param lp=1u wp=2u\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 x n lp wp\n"
     ".op\n"
     ".alter\n"
     ".include 'x.sp'\n"},
    {"parhier_in_subckt",
     ".param k=1u\n"
     ".model n nmos level=54\n"
     ".subckt z d g\n"
     ".option parhier=local\n"
     ".ends\n"
     ".subckt s d g k=2u\n"
     "M1 d g 0 0 n l=k w=1u\n"
     ".ends\n"
     "X1 d g s\n"},
    {"parhier_bare",
     ".option parhier\n"
     ".param k=1u\n"
     ".model n nmos level=54\n"
     ".subckt s d g k=2u\n"
     "M1 d g 0 0 n l=k w=1u\n"
     ".ends\n"
     "X1 d g s\n"},
    {"builtins",
     ".model n nmos level=54\n"
     ".param a='(ln(2)+trunc(2.7)+round(2.5)+fmod(5,3)+atan2(1,1)+hypot(3,4))*1u'\n"
     ".param b='(asinh(1)+acosh(2)+atanh(0.5))*1u' c=limit(1u,0.1u)\n"
     "M1 d g 0 0 n l=a w=b\n"
     "M2 d g 0 0 n l=c w=1u\n"},
    {"tnom",
     ".option tnom=50\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='(1+temper/100)*1u' w=1u\n"},
    {"tnom_in_subckt",
     ".subckt z a\n"
     ".option tnom=50\n"
     ".ends\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"temp_spelled",
     ".temperature 75\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='(1+temper/100)*1u' w=1u\n"},
    {"temp_comma",
     ".temp 50,75\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"temp_dollar",
     ".temp 50$room\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"temp_name_comma",
     ".param tp=50\n"
     ".temp tp,75\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"temp_quoted_comma",
     ".temp '50',75\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"temp_equals_comma",
     ".temp =50,75\n"
     ".model n nmos level=54\n"
     "M1 d g 0 0 n l='temper*1u' w=1u\n"},
    {"stat_shadow",
     ".model n nmos level=54\n"
     ".param unif(a,b)='(a+b)/2'\n"
     "M1 d g 0 0 n l='unif(1u,3u)' w=1u\n"},
    {"three_nodes",
     ".model n nmos level=54\n"
     ".param lp=1u\n"
     "M1 d g 0 n lp w=3u\n"},
    {"time_hertz",
     ".model n nmos level=54\n"
     ".param b='time+1u' h='hertz+2u'\n"
     "M2 d g 0 0 n l=b w=h\n"},
};

const TestDeck kBinDecks[] = {
    {"bins_top",
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6\n"
     ".model nch.2 nmos level=54 lmin=1e-6 lmax=1e-3 wmin=1e-8 wmax=1e-6\n"
     ".model nch.3 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-6 wmax=1e-3\n"
     ".model nch.4 nmos level=54 lmin=1e-6 lmax=1e-3 wmin=1e-6 wmax=1e-3\n"
     "M1 d g 0 0 nch l=0.5u w=0.5u\n"
     "M2 d g 0 0 nch l=5u w=0.5u\n"
     "M3 d g 0 0 nch l=0.5u w=5u\n"
     "M4 d g 0 0 nch l=5u w=5u\n"
     "M5 d g 0 0 nch l=1u w=1u\n"
     "M6 d g 0 0 nch l=5m w=1u\n"
     "M7 d g 0 0 nch 0.5u 5u\n"},
    {"bins_unquoted_conditional",
     ".param long=1\n"
     ".param ll = long > 0 ? 5u : 0.5u\n"
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-3\n"
     ".model nch.2 nmos level=54 lmin=1e-6 lmax=1e-3 wmin=1e-8 wmax=1e-3\n"
     ".subckt inv d g s sel=1 lx=sel>0?0.5u:5u\n"
     "M1 d g s s nch l=lx w=1u\n"
     "M2 d g s s nch l = sel < 1 ? 0.5u : 5u w=1u\n"
     "M3 d g s s nch l=(sel>0)?0.5u:5u w=1u\n"
     ".ends inv\n"
     "M0 d g 0 0 nch l=ll w=1u\n"
     "X1 d g 0 inv\n"
     "X2 d g 0 inv sel = long > 1 ? 1 : 0\n"},
    {"bins_nf",
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6\n"
     ".model nch.3 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-6 wmax=1e-3\n"
     "M1 d g 0 0 nch l=0.5u w=4u nf=8\n"
     "M2 d g 0 0 nch l=0.5u w=4u nf=8 wnflag=0\n"
     "M3 d g 0 0 nch l=0.5u w=4u nf=0.5\n"
     "M4 d g 0 0 nch l=0.5u w=4u nf=0\n"},
    {"bins_option_wnflag",
     ".option wnflag=0\n"
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6\n"
     ".model nch.3 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-6 wmax=1e-3\n"
     "M1 d g 0 0 nch l=0.5u w=4u nf=8\n"
     "M2 d g 0 0 nch l=0.5u w=4u nf=8 wnflag=1\n"},
    {"bins_scale",
     ".option scale=1e-6 scalm=1e-6\n"
     ".model nch.1 nmos level=54 lmin=0.01 lmax=1 wmin=0.01 wmax=1\n"
     ".model nch.2 nmos level=54 lmin=1 lmax=1000 wmin=0.01 wmax=1\n"
     "M1 d g 0 0 nch l=0.5 w=0.5\n"
     "M2 d g 0 0 nch l=5 w=0.5\n"},
    {"bins_defl",
     ".option defl=2u defw=0.5u\n"
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6\n"
     ".model nch.2 nmos level=54 lmin=1e-6 lmax=1e-3 wmin=1e-8 wmax=1e-6\n"
     "M1 d g 0 0 nch\n"
     "M2 d g 0 0 nch l=0.5u\n"},
    {"bins_mac_local",
     ".option parhier=local\n"
     ".subckt mac d g s lb=1e-6\n"
     ".model lo.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model lo.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     "M1 d g s s lo l=5e-7 w=1u\n"
     ".ends mac\n"
     "X1 d g 0 mac\n"
     "X2 d g 0 mac lb=1e-7\n"},
    {"bins_mac_global",
     ".option parhier=global\n"
     ".subckt mac d g s lb=1e-6\n"
     ".model lo.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model lo.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     "M1 d g s s lo l=5e-7 w=1u\n"
     ".ends mac\n"
     "X1 d g 0 mac\n"
     "X2 d g 0 mac lb=1e-7\n"},
    {"bins_mac_global_top",
     ".param lb=3e-7\n"
     ".subckt mac d g s lb=1e-6\n"
     ".model lo.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model lo.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     "M1 d g s s lo l=5e-7 w=1u\n"
     ".ends mac\n"
     "X1 d g 0 mac\n"
     "X2 d g 0 mac lb=1e-7\n"},
    {"bins_nested_local",
     ".option parhier=local\n"
     ".subckt outer d g s lb=1e-6\n"
     ".model lo.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model lo.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     ".subckt inner d g s lb=1e-7\n"
     "M1 d g s s lo l=5e-7 w=1u\n"
     ".ends inner\n"
     "X1 d g s inner\n"
     ".ends outer\n"
     "X1 d g 0 outer\n"},
    {"bins_nested_global",
     ".option parhier=global\n"
     ".subckt outer d g s lb=1e-6\n"
     ".model lo.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model lo.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     ".subckt inner d g s lb=1e-7\n"
     "M1 d g s s lo l=5e-7 w=1u\n"
     ".ends inner\n"
     "X1 d g s inner\n"
     ".ends outer\n"
     "X1 d g 0 outer\n"},
    {"bins_top_limits_local",
     ".option parhier=local\n"
     ".param lb=2e-7\n"
     ".model tg.1 nmos level=54 lmin=1e-8 lmax='lb' wmin=1e-8 wmax=1\n"
     ".model tg.2 nmos level=54 lmin='lb' lmax=1e-3 wmin=1e-8 wmax=1\n"
     ".subckt s1 d g s lb=1e-6\n"
     "M1 d g s s tg l=5e-7 w=1u\n"
     ".ends s1\n"
     ".subckt s2 d g s lb=1e-7\n"
     "M1 d g s s tg l=1.5e-7 w=1u\n"
     ".ends s2\n"
     "X1 d g 0 s1\n"
     "X2 d g 0 s2\n"},
    {"bins_local_hide",
     ".model loc.1 nmos level=54 lmin=0 lmax=1e-6 wmin=0 wmax=1\n"
     ".model loc.2 nmos level=54 lmin=1e-6 lmax=1 wmin=0 wmax=1\n"
     ".subckt hide d g s\n"
     ".model loc.1 nmos level=54 lmin=0 lmax=5e-7 wmin=0 wmax=1\n"
     "M1 d g s s loc l=8e-7 w=1u\n"
     "M2 d g s s loc l=3e-7 w=1u\n"
     "M3 d g s s loc l=2u w=1u\n"
     ".ends hide\n"
     "X1 d g 0 hide\n"},
    {"bins_dynamic",
     ".model dyn.2 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     ".subckt leaf d g s\n"
     "M1 d g s s dyn l=1u w=1u\n"
     ".ends leaf\n"
     ".subckt mid d g s\n"
     ".model dyn.1 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     "X1 d g s leaf\n"
     ".ends mid\n"
     "X1 d g 0 mid\n"
     "X2 d g 0 leaf\n"},
    {"bins_finfet",
     ".model f.1 nmos level=72 lmin=1e-8 lmax=1e-6 nfinmin=1 nfinmax=3\n"
     ".model f.2 nmos level=72 lmin=1e-8 lmax=1e-6 nfinmin=3 nfinmax=10\n"
     ".model s.1 nmos level=72 lmin=1e-8 lmax=1e-6 wsheetmin=1e-8 wsheetmax=1e-6\n"
     ".model k.1 nmos level=72 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6 nfinmin=1 nfinmax=9\n"
     "M1 d g 0 0 f l=0.1u nfin=2\n"
     "M2 d g 0 0 f l=0.1u nfin=5\n"
     "M3 d g 0 0 f l=0.1u\n"
     "M4 d g 0 0 f l=0.1u nfin=20\n"
     "M5 d g 0 0 s l=0.1u wsheet=0.5u\n"
     "M6 d g 0 0 s l=0.1u\n"
     "M7 d g 0 0 k l=0.1u w=5u nfin=2\n"},
    {"bins_missing_limits",
     ".model m.1 nmos level=54 lmin=0 lmax=1\n"
     ".model m.2 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     ".model q.1 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     "M1 d g 0 0 m l=1u w=1u\n"
     "M2 d g 0 0 q l=1u w=1u\n"},
    {"bins_limit_error",
     ".model e.1 nmos level=54 lmin=0 lmax='nosuch*2' wmin=0 wmax=1\n"
     ".model e.2 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     ".model g.1 nmos level=54 lmin=0 lmax=1e-7 wmin=0 wmax=1\n"
     ".model g.2 nmos level=54 lmin=1e-7 lmax='nosuch' wmin=0 wmax=1\n"
     "M1 d g 0 0 e l=1u w=1u\n"
     "M2 d g 0 0 g l=5e-8 w=1u\n"
     "M3 d g 0 0 g l=1u w=1u\n"},
    {"bins_edge",
     ".model t.1 nmos level=54 lmin=1e-8 lmax=3e-7 wmin=0 wmax=1\n"
     ".model t.2 nmos level=54 lmin=3e-7 lmax=1e-6 wmin=0 wmax=1\n"
     "M1 d g 0 0 t l='0.1u*3' w=1u\n"
     "M2 d g 0 0 t l=3e-7 w=1u\n"
     "M3 d g 0 0 t l=2.9999999e-7 w=1u\n"},
    {"bins_wl",
     ".option wl\n"
     ".model nch.1 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-8 wmax=1e-6\n"
     ".model nch.3 nmos level=54 lmin=1e-8 lmax=1e-6 wmin=1e-6 wmax=1e-3\n"
     "M1 d g 0 0 nch 5u 0.5u\n"},
    {"bins_exact_and_types",
     ".model nch nmos level=54\n"
     ".model nch.1 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     ".model pch.1 pmos level=54 lmin=0 lmax=1e-6 wmin=0 wmax=1\n"
     ".model pch.2 d\n"
     ".model dio.1 d\n"
     ".model n2 d\n"
     "M1 d g 0 0 nch l=1u w=1u\n"
     "M2 d g 0 0 pch l=0.5u w=1u\n"
     "M3 d g 0 0 pch l=5u w=1u\n"
     "M4 d g 0 0 dio l=1u w=1u\n"
     "M5 d g 0 0 nosuch l=1u w=1u\n"},
    {"bins_bad_size",
     ".model nch.1 nmos level=54 lmin=0 lmax=1 wmin=0 wmax=1\n"
     "M1 d g 0 0 nch l=0 w=1u\n"
     "M2 d g 0 0 nch l=1u w=-1u\n"
     "M3 d g 0 0 nch l=1u w=1u m=0\n"
     "M4 d g 0 0 nch l=1u w=1u nf=-1\n"
     "M5 d g 0 0 nch l='nosuch' w=1u\n"},
    {"bins_pdk_macro",
     ".param dvth_g=0.01\n"
     ".subckt nch_mac d g s b l=100n w=1u nf=1\n"
     ".param lx='l*1' wx='w/nf'\n"
     ".model nch.1 nmos level=54 lmin=20n lmax=200n wmin=0.1u wmax=5u vth0='0.35+dvth_g'\n"
     ".model nch.2 nmos level=54 lmin=200n lmax=2u wmin=0.1u wmax=5u vth0='0.4+dvth_g'\n"
     "M0 d g s b nch l=lx w=w nf=nf\n"
     ".ends nch_mac\n"
     ".subckt amp in out\n"
     "X1 out in 0 0 nch_mac l=60n w=2u nf=2\n"
     "X2 out in 0 0 nch_mac l=500n w=1u\n"
     "X3 out in 0 0 nch_mac l=5u w=1u\n"
     ".ends amp\n"
     "Xa in out amp\n"},
};

// A file that a deck above includes
struct Included {
    const char* deck;
    const char* file;
    const char* text;
};

const Included kIncluded[] = {
    {"option_wl_alter_include", "wl.sp", ".option wl\n"},
    {"option_wl_after_include", "wl.sp", ".option wl\n"},
    {"option_wl_before_include", "wl0.sp", ".option wl=0\n"},
    {"model_after_alter", "x.sp", ".model x nmos level=54\n"},
};

// What the selector chose for one MOSFET: its model, L and W, or the kind
// of its error
struct Row {
    string path; // in lower case, as the queries name it
    bool ok = false;
    string model; // in lower case
    double l = 0;
    double w = 0;
    string_view kind; // when not `ok` (see `kind_of`)
};

// A deck as both read it
struct Loaded {
    std::unique_ptr<spice::query::Session> session;
    const Database* db = nullptr; // of the session: `resolve_model` reads it
    std::vector<Row> rows;        // the MOSFETs, from the selector
};

string lower(string_view text) {
    string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// True when `a` and `b` agree to 12 digits
bool close(double a, double b) {
    return std::fabs(a - b) <= 1e-12 * std::max(std::fabs(a), std::fabs(b));
}

// The kind of an error of the selector, as `kind_of_reason` names it
string_view kind_of(const spice::SelectError& error) {
    switch (error.kind) {
    case spice::SelectError::Kind::NoModel: return "no model";
    case spice::SelectError::Kind::NoBin: return "no bin";
    case spice::SelectError::Kind::MissingLimits: return "missing limits";
    case spice::SelectError::Kind::Eval: return "no value";
    case spice::SelectError::Kind::BadSize: return "bad size";
    default: return "other";
    }
}

bool contains(string_view text, string_view part) { return text.find(part) != string_view::npos; }
bool starts_with(string_view text, string_view part) { return text.substr(0, part.size()) == part; }

// The kind of the reason `why` that `resolve_model` gives for no card
string_view kind_of_reason(string_view why) {
    if (starts_with(why, "no NMOS or PMOS card") || contains(why, "cannot name a bin")) {
        return "no model";
    }
    if (starts_with(why, "none of the")) return "no bin";
    if (contains(why, "must set LMIN, LMAX")) return "missing limits";
    if (contains(why, "HSPICE stops at this size")) return "bad size";
    if (contains(why, " of model `") || contains(why, ": ")) return "no value";
    return "other";
}

// The MOSFETs of the deck `path`, as the selector chose their models
std::vector<Row> selector_rows(const string& path) {
    const spice::Deck deck = spice::parse_deck({path});
    const spice::Netlist netlist = spice::build_netlist(deck);
    std::vector<Row> rows;
    const bool found = spice::for_each_mosfet_model(netlist, "", [&](const spice::MosfetRow& m) {
        // (an error that stands for no MOSFET is no row)
        if (!m.ok && !m.error.is_mosfet()) return;
        Row row;
        row.path = lower(m.path);
        row.ok = m.ok;
        if (m.ok) {
            row.model = lower(m.selection.model_name());
            row.l = m.selection.l;
            row.w = m.selection.w;
        } else {
            row.kind = kind_of(m.error);
        }
        rows.push_back(row);
    });
    EXPECT_TRUE(found);
    return rows;
}

// Writes `deck` and the files that it includes, and reads it with the
// query engine and with the selector
Loaded load_deck(const TestDeck& deck) {
    TempFolder folder;
    const string path =
        folder.write("main.sp", string("* t\n") + deck.text + "V1 d 0 1\n.end\n").string();
    for (const Included& file : kIncluded) {
        if (string_view(file.deck) == deck.name) folder.write(file.file, file.text);
    }
    Loaded loaded;
    spice::query::LoadOptions options;
    options.path = path;
    spice::query::LoadError error;
    loaded.session = spice::query::Session::load(options, error);
    EXPECT_NE(loaded.session, nullptr);
    loaded.db = loaded.session->old_database(error);
    EXPECT_NE(loaded.db, nullptr);
    loaded.rows = selector_rows(path);
    EXPECT_FALSE(loaded.rows.empty());
    return loaded;
}

// True when the parameter `name` of the element line has the value
// `expected`
bool has_value(const ElementParams& element, string_view name, double expected) {
    for (const Resolved& param : element.params) {
        if (lower(param.name) == name) return param.has_value && close(param.value, expected);
    }
    return false;
}

// True when `resolve_model` gives the outcome `row` of the selector for
// its MOSFET: the card and the size, or no card for a reason of that kind
bool same_card(const Database& db, const Row& row) {
    ModelParams answer;
    QueryError error;
    if (!resolve_model(db, row.path, {}, Page{}, answer, error) || !answer.has_selection) {
        return false;
    }
    if (!row.ok) return !answer.has_card && kind_of_reason(answer.unresolved) == row.kind;
    const BinChoice& choice = answer.selection;
    return answer.has_card && lower(answer.card.name) == row.model && choice.has_l &&
           close(choice.l, row.l) && choice.has_w && close(choice.w, row.w);
}

// Two overrides that read each other (`a='b*2' b='a*3'`): the value of
// the second one read depends on the order of the reads, which HSPICE does
// not show (not probed). The selector reads `l` first; an answer reads each
// value from its own start.
bool order_dependent(string_view deck) {
    return deck == "passed_cross" || deck == "passed_cross_swapped";
}

} // namespace

// The model, L and W of a MOSFET line are those of the selector.
TEST(QueryAndSelector, LineIsReadAsTheSelectorReadsIt) {
    for (const TestDeck& deck : kDecks) {
        SCOPED_TRACE(deck.name);
        if (order_dependent(deck.name)) continue;
        const Loaded loaded = load_deck(deck);
        for (const Row& row : loaded.rows) {
            SCOPED_TRACE(row.path);
            EXPECT_TRUE(row.ok);
            ElementInfo info;
            ElementParams element;
            QueryError error;
            EXPECT_TRUE(spice::query::element_info(*loaded.session, row.path, info, error));
            EXPECT_TRUE(spice::query::resolve_element(*loaded.session, row.path, element, error));
            EXPECT_EQ(lower(info.model), row.model);
            EXPECT_TRUE(has_value(element, "l", row.l));
            EXPECT_TRUE(has_value(element, "w", row.w));
        }
    }
}

TEST(QueryAndSelector, CardIsTheCardOfTheSelector) {
    std::size_t chosen = 0;
    std::size_t failed = 0;
    const auto check = [&](const TestDeck& deck) {
        SCOPED_TRACE(deck.name);
        const Loaded loaded = load_deck(deck);
        for (const Row& row : loaded.rows) {
            SCOPED_TRACE(row.path);
            EXPECT_TRUE(same_card(*loaded.db, row));
            ++(row.ok ? chosen : failed);
        }
    };
    for (const TestDeck& deck : kDecks) check(deck);
    for (const TestDeck& deck : kBinDecks) check(deck);
    // the decks reach both outcomes
    EXPECT_GT(chosen, 40u);
    EXPECT_GT(failed, 10u);
}
