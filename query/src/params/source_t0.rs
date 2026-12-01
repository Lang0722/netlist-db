//! The value at t=0 of the function of a V or I source with no DC value
//! (golden `src_fn_nodc`, `src_sin_t0`, `pwl_*`).

use super::{fmt::param_text, resolver::Resolver};
use crate::{
    lower::{arg_words, pwl_values},
    model::ParamDef,
};

/// The value at t=0 of the function `f` of a source at level `k`; `td` is
/// a `TD=` parameter of the line. The nodes and caveats of its words go to
/// the frame in progress.
pub(super) fn source_t0(
    r: &mut Resolver<'_>,
    f: &ParamDef,
    td: Option<&ParamDef>,
    k: usize,
) -> Result<f64, String> {
    let net = r.net();
    let fname = net.syms.name(f.name);
    let args = net.param_text(f).unwrap_or_default();
    let words = arg_words(&args);
    match fname.to_ascii_lowercase().as_str() {
        // the first argument: the value before the waveform starts
        "pulse" | "exp" | "sffm" => word(r, words.first(), k),
        "sin" => {
            // vo + va*sin(phase): the SIN formula at t=0, also before
            // the delay (golden `src_sin_t0`)
            let vo = word(r, words.first(), k)?;
            if words.get(5).is_none() {
                return Ok(vo);
            }
            let phase = word(r, words.get(5), k)?;
            if phase == 0.0 {
                return Ok(vo);
            }
            let va = word(r, words.get(1), k)?;
            Ok(vo + va * phase.to_radians().sin())
        }
        "pwl" => {
            let values = pwl_values(&args);
            // `TD=` inside the parentheses or on the line
            let td_word = words
                .iter()
                .find_map(|w| {
                    w.split_once('=')
                        .filter(|(key, _)| key.trim().eq_ignore_ascii_case("td"))
                })
                .map(|(_, v)| v);
            let delay = match (td_word, td) {
                (Some(w), _) => word(r, Some(&w), k)?,
                (None, Some(p)) => {
                    let text = param_text(net, p);
                    word(r, Some(&text.as_str()), k)?
                }
                (None, None) => 0.0,
            };
            pwl_at(r, &values, -delay, k)
        }
        // sa*(oc + sin(2*pi*fm*(t-td)))*sin(2*pi*fc*(t-td)): 0 at t=0
        // with no delay (golden `src_fn_nodc`), and 0 before a delay
        // (golden `src_delay_scale`)
        "am" => Ok(0.0),
        _ => Err(format!(
            "the value of a {fname} source at t=0 is not resolved"
        )),
    }
}

/// The value of the word `w` of a source function at level `k`.
fn word(r: &mut Resolver<'_>, w: Option<&&str>, k: usize) -> Result<f64, String> {
    let Some(w) = w else {
        return Err("the function has too few arguments".to_owned());
    };
    r.eval_word(w, k)
}

/// The value of the PWL `values` (time, value, …) at time `t`: the first
/// value before the first time point, the last after the last, linear in
/// between.
fn pwl_at(r: &mut Resolver<'_>, values: &[&str], t: f64, k: usize) -> Result<f64, String> {
    let pairs = values.len() / 2;
    if pairs == 0 {
        return Err("the PWL has no point".to_owned());
    }
    let mut t0 = word(r, values.first(), k)?;
    let mut v0 = word(r, values.get(1), k)?;
    if t <= t0 {
        return Ok(v0);
    }
    for i in 1..pairs {
        let t1 = word(r, values.get(2 * i), k)?;
        let v1 = word(r, values.get(2 * i + 1), k)?;
        if t <= t1 {
            return Ok(if t1 == t0 {
                v1
            } else {
                v0 + (v1 - v0) * (t - t0) / (t1 - t0)
            });
        }
        (t0, v0) = (t1, v1);
    }
    Ok(v0)
}
