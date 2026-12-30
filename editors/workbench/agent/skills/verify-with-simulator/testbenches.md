# Testbenches

## Take the deck that fits

The folder `decks` beside this file has a complete, tested deck for each kind of block. Read the file of the one that fits, and change the names, the levels and the times: its first lines say what it claims, and why it is built so.

| The block | Deck | What it finds |
|---|---|---|
| gate, multiplexer, decoder | `decks/gate.sp` | a wrong function, a level that does not reach the supply, a current at rest |
| level shifter | `decks/levelshifter.sp` | a pair that the input cannot turn over, an output that is right only by its start |
| latch, flip-flop, divider, counter | `decks/flipflop.sp` | the wrong edge, a wrong ratio, a state that is never left |
| amplifier, buffer, integrator | `decks/amplifier.sp` | inputs the wrong way round, a device out of saturation, a loop that oscillates |
| regulator, bandgap, reference voltage | `decks/regulator.sp` | an output that does not follow its reference, a start that fails, a weak load response |
| bias generator, current mirror | `decks/bias.sp` | a second state without current, a wrong ratio |
| ring oscillator, VCO | `decks/oscillator.sp` | no start, no stop, a small swing |
| clocked comparator, sense amplifier | `decks/comparator.sp` | a decision that depends on the one before, a slow one, a bad reset |
| a netlist that is a complete deck | `decks/whole.sp` | how the blocks work together |

Blocks without a deck of their own, with what to run:

- **Switch, transmission gate**: put 1 mA through it and sweep the level from supply to supply (`.dc`): `par('(v(a)-v(b))/1m')` is its resistance, highest where both devices are weak. Then switch it off and look at the current that is left.
- **Schmitt trigger, power-on reset**: a slow ramp up and down in one `.tran`. The input at the rising and at the falling edge of the output are two different values; the difference is the hysteresis.
- **Charge pump, phase detector**: two clocks with a small shift, once in each direction. The charge into the output (`integ i(vout)`) changes its sign with the shift, and is zero without one.
- **DAC, ADC, SRAM cell**: code after code, or write and read both values. The output steps in one direction only; the cell keeps what was written.
- **A large block, such as a PLL**: do not simulate it as a whole first. Make a claim for each of its parts, test the ones that your explanation needs, and use `whole.sp` for the way they work together if the netlist has its own testbench.

## What goes on each port

`circuit_save_cell` tells the ports of the cell and what they are on in the circuit. Name an instance (`xtop.xota`), not only the cell: then the line for the testbench has the parameters that this one has in the circuit. Cells that go into one testbench go into one file, with one call: two such files would both have the models. What the answer calls missing, the simulator has to find: ask the person where it is.

- **Supply**: the voltage of the circuit. If the netlist has no source for it, a parameter (`vio=1.8`), the name of the net or the kind of the devices (`nch_18`) tells it: say then where you took it from. A global supply such as `vdd!` needs a source, too: `vvdd vdd! 0 0.9`. `0`, `gnd` and `gnd!` are the ground already.
- **Bias voltage**: its value at the operating point of the circuit. If nobody knows it, take the cell that makes it into the testbench, too. A guess moves every current of the block.
- **Bias current**: a current source runs from its first net through itself to its second one. `ib vdd nb 10u` pushes 10 uA into `nb`, for a diode of NMOS; `ib pb 0 10u` pulls 10 uA out of `pb`, for a diode of PMOS.
- **Enable, power-down, trim, select**: the level that switches the block on, as it is in the circuit. The name does not say it: `pd` is on at 0, `pdb` at the supply, and a wrong one gives a dead block.
- **Input**: the level and the swing of the circuit, and edges as fast as there. A differential input gets a common mode at which its pair works.
- **Output**: the load of the circuit, or a capacitor as large as the next gates.

## Measurements

These forms work in HSPICE. Take the numbers from `.measure`: they are in a small file (`.mt0`, `.ms0`, `.ma0`) whatever format the waves have.

```spice
.meas tran v1 find v(out) at=9n
.meas tran t_rise trig v(in) val='tb_vdd/2' rise=1 targ v(out) val='tb_vdd/2' rise=1
.meas tran ten_periods trig v(clk) val='tb_vdd/2' rise=10 targ v(clk) val='tb_vdd/2' rise=20
.meas tran t_low when v(out)=0.1 cross=last
.meas tran t_equal when v(outp)='v(outn)+0.1' rise=1
.meas tran top max v(out) from=10n to=20n
.meas tran i_mean avg i(vvdd) from=10n to=20n
.meas tran both param='top+v1'
.meas ac gain_db find vdb(out) at=10
.meas ac f_unity when vdb(out)=0 fall=1
.meas dc slope deriv v(out) at=0.6
```

One `.measure` that HSPICE cannot read stops the whole job. It cannot read: a name that begins with a digit, `find` after `when`, `max -v(a)`, `avg(v(a))` with parentheses, `when v(a)` without a value, `targ` without `trig`, an unknown key. A measurement whose event never comes does not stop it: it is `failed`, and that is an answer, too.

A picture has the names of your nets: call them so that the person can read it (`out_loaded`, not `out2`).

What can be saved and measured:

| Output | Meaning |
|---|---|
| `v(out)`, `v(xdut.x1.net)`, `v(xdut.*)` | the voltage of a net, of a net inside, of all nets of an instance |
| `v(a,b)`, `par('v(a)-v(b)')` | a difference; an expression is always `par('…')` |
| `i(vvdd)` | the current of a source: negative when it delivers |
| `i1(xdut.m1)` | the drain current of a MOSFET (`i2` gate, `i3` source, `i4` bulk) |
| `isub(xdut.out)` | the current into a port of a cell. For a device that the PDK wraps into a cell: `isub(xdut.xm1.d)` |
| `vdb(out)`, `vp(out)`, `vm(out)` | dB, phase and magnitude, only in `.ac` |

An output with a wrong name is left out with a warning, and nothing stops: `i(x1)`, `x1:net` and `x1/net` are such names.

## Traps

- **Parameters** of a testbench get names of their own, such as `tb_vdd`. A `.param` at the top also changes every parameter with the same name inside the cells.
- **Never include the netlist and a saved cell of it together**: a cell that is there twice stops the job. The same holds for two saved cells that share a cell; save the cell above both.
- **The temperature** is 25 °C unless `.temp` says something else. Take that of the circuit, and the same library section (corner).
- **`.option scale`** of the saved cell counts for the devices in your testbench as well.
- **`.option post=1 probe`** writes only what `.probe` names. Without `probe` a large circuit writes gigabytes.
- **Netlists from ADE** have `artist=2 psf=2`: then the waves go into files that only Virtuoso reads. If you run such a netlist as it is, write `.option artist=0 psf=0` after it. `circuit_save_cell` leaves these options out.
- **A current at rest** is the mean of a stretch (`avg i(vvdd) from=7n to=9n`), not the value of one moment: after an edge the simulator can let it ring around zero.
- **Loops**: an amplifier alone in open loop stands at a supply. Close its loop for DC, as `amplifier.sp` does.
- **A source inside a loop** changes what you want to measure. To test a bias generator, load it, and do not force its nets.
- **Two states**: bias generators, bandgaps, latches, level shifters and oscillators have more than one operating point, and the simulator shows one of them. Start from the other one as well, with `.ic` on the nets that hold the state; at time 0 they have to be there. With `uic` at the end of `.tran` nothing else is calculated before the start: right for a supply that comes up, wrong for a circuit that is on.

## What is this device there for?

Take it out and look at what changes. Copy the file of the cell, put `*` before the line of the device and before the `+` lines that belong to it, include the copy, and run the same deck again. `m=0` does not do it: HSPICE does not accept that. Compare the same measurements side by side. For a device that is only needed at one moment (start-up, reset, power-down), the run has to pass through that moment.

If nothing changes, say so: it is not needed for what you measured. A dummy, a decoupling device or a protection is that way.

## Several devices of a larger schematic

The person selected them, and wants to know what this part does. Save the whole cell that they are in, and probe the nets between them and the nets that lead out: the part works only with what is around it. The claim is about these nets. To show what the part is for, take it out as above.

## A circuit that runs for long

Look at the size (`circuit_overview`) before you run a whole netlist. If it has many thousands of devices, or parasitic elements, ask the person before you start it, or simulate the block alone. Shorten `.tran` to the time that the claim needs.
