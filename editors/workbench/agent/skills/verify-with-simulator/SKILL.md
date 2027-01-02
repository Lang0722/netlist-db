---
name: verify-with-simulator
description: Finds out with a simulation what a circuit really does, before you explain it. Use it whenever the person asks what a block, a cell, a group of devices or the whole circuit does, how or why it works, what a device is there for, how fast, accurate or stable it is, whether it works, or what a change does to it, and when they want a testbench or a simulation. The netlist is the code, and HSPICE, FineSim or PrimeSim is its compiler and its test. Not for a question that the netlist answers itself, such as a size, a connection, what drives a signal, or where a name stands.
---

# The netlist is the code, the simulator is its compiler and its test

Code that was only read is not known to work. The same holds for a circuit: a gate that hangs open, a bias that never starts, or two inputs the wrong way round look right in a netlist. So what you conclude from reading is a claim. It becomes a fact when you have run a simulation that could have shown the opposite, and it did not.

Run the circuit before you explain it. Only what is clear without any doubt goes without a run: a single inverter, a mirror of two devices, a divider of two resistors. One block takes one testbench and a few runs. The whole circuit takes one run of the whole netlist, and claims about how its blocks work together. Test what was asked, not everything that could be tested.

## 1. Read, and make claims

Read the block with the circuit tools: its devices, its ports and what they are on, the checks, the operating point if there is one. In a large block, follow its signals with `circuit_trace` before you go into its cells: from an output back to what decides it, and from an enable or a clock forward. Then make the two to five claims that your explanation will stand on. Each one says something that a run can contradict: a level, a direction, a ratio, a time, a frequency. If the checks have found something, one claim is what that does to the circuit.

| It looks like | The claim | The run that can contradict it |
|---|---|---|
| a NAND | `y` is low only when `a` and `b` are high | all four inputs, `v(y)` for each |
| an error amplifier | `out` falls when `inn` rises, and the gain is above 40 dB | the loop closed through `inn`, then `.ac` |
| a regulator | `vout` is twice `vref`, because R1 = R2, also with a load | `vref` up by 10 %, a load step |
| a start-up device | without it the current stays at zero | the same run with and without it |

"It works" and "it has gain" are no claims. Take the numbers from the netlist: sizes, ratios, resistors, the number of stages.

## 2. Tell the person

Together with your next tool call, say in one or two sentences what it seems to be and what you check now. They wait for the simulation, and have to allow it: they should know what it is for.

## 3. Take the shortest way to a run

1. If there are results that are newer than the netlist, `circuit_overview` names them. Those of testbenches from earlier conversations are in `verify/`: look there, too. If they show whether the claim holds, read them with `list_traces`, `read_measures` and `extract`.
2. The netlist is a complete deck, with sources, models and an analysis, and does not run for long: run it as it is, from a small deck of yours that says what to save.
3. Otherwise simulate the block alone. `circuit_save_cell` writes the cell, with all that it uses, into a file of its own, and tells you its ports and what they are on in the circuit. Your testbench includes that file.

Do not write a deck from nothing. In the folder of this skill, `testbenches.md` names a complete one for each kind of block (`decks/regulator.sp`, `decks/whole.sp` …), and has the measurements and the traps: read it, read the deck that fits, and make yours from that. Read `simulators.md` before the first run: how to find the simulator, how to start it, what its errors mean.

Put your files into `verify/<cell>/` in the folder of the conversation. Never change the netlist of the person for a test: change the copy. The person is asked for each file and each command, so write one deck that measures all claims, and start it with one command. That you have to correct it and run it again is normal.

## 4. Run it, and read it as you read a compiler

First the errors, then the numbers. For an operating point, ask the circuit tools about your testbench: with `netlist` they take its file (`verify/ldo/tb_ldo.sp`), and show at each device what the listing beside it says; `circuit_devices` finds those that are not in saturation. Search the listing (`.lis`) for `error`, `failed` and `aborted`, and for `Warning:'`, below which HSPICE lists the nets that hang open; it can be very long, so do not read it from its beginning. An error is a mistake of your testbench until you have seen that it is not. If the netlist itself does not read, that is a finding: say it, with the line.

## 5. Ask whether the test is right

A test that cannot fail proves nothing. Before you believe a result, a good one or a bad one:

- Are the supplies, the bias and the enable inputs at the levels that they have in the circuit? Is the current about what the sizes say? A power-down input at the wrong level is the most frequent mistake.
- Do the outputs move? A flat line at a supply answers nothing.
- Can it be? If a net is outside its supplies, or a current goes where you know of no device that takes it, you have not understood the circuit yet. Add up the currents at that net, with those into the bulks (`i4(x1.m1)`): a junction that conducts holds a net at some 0.7 V.
- Make it fail on purpose, once: swap the two inputs, switch it off, or take out the device that the claim is about. If the measurement stays the same, it does not measure what you think. If the circuit fails already, do the opposite: change the copy so that it has to work.

## 6. Compare

If a claim does not hold, look for the mistake in the testbench first. If the test is right, the claim was wrong: change the explanation, never the test. Then find the reason, in a copy:

1. Correct all that the checks have found in the blocks that you test, at once, and run again. A mistake in one block can hold down the supply of all others, and one mistake can hide another.
2. If it still does not work, go from the output back to the input until you meet the first net that is not where it should be, look at what drives it, and correct that place.
3. From the copy that works, take back one correction at a time. What stops working then is what this mistake does; if nothing changes, it was not the reason. (One correction alone in the circuit that fails can change nothing, because another mistake still holds it down.)

If nothing tells what the designer meant at such a place, take what its neighbours have, and say that this is your guess.

If the circuit itself does not work, that is the most important thing that you can tell: what is wrong, at which device, and which run shows it. Say which change made the copy work, but do not make it in the netlist unless they ask. If you have not found the reason, say what does not fit, and what you have ruled out.

## 7. Answer

Explain the circuit as you always do, with the simulated numbers in it. If it does not work, say that in the first sentence, before you say how it is meant to work. The last lines, five at most, say what was checked:

**Checked** with HSPICE, models `tt`, 25 °C, `verify/ldo/tb_ldo.sp`
- `vout` follows `vref` with a slope of 2.01; R1 = R2 says 2
- 1 mA of load moves it by 0.9 mV
- not simulated: how stable the loop is

Write "simulated" only of what ran, and "read" or "calculated" of the rest. Never give a number as simulated that no file shows. A speed that was simulated without the parasitic elements of the layout is the best case: say so.

## When nothing can run

There is no simulator, no licence, the models are missing, or the person lets you only look. Do not go around that. Explain the circuit from reading, and say in the first lines that it is not verified, and why. Name the claims, and what a run would have to show for each. If you may write files, leave the testbench there with the command that starts it.

## Keep what you learnt

When you have found out how a simulation is started here (the command, the setup, the queue, the models and the corner), offer once to write it into `AGENTS.md`: then the next conversation begins with it.
