#!/usr/bin/env python3
"""
Head-to-head differential qualification harness: Spice V2 (`spice_v2_cli`) vs. real `ngspice`.
Runs canonical DC, nonlinear diode, AC (3 decades), BJT CE amp, MOSFET Level-1, and Transient
circuits through BOTH simulators and fails closed if any relative/absolute deviation exceeds tolerance.
"""

from __future__ import annotations

import json
import math
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time


import argparse
import csv


RESULTS: list[dict] = []


def check(
    name: str,
    v2_val: float,
    ng_val: float,
    abs_tol: float,
    rel_tol: float = 0.0,
    category: str = "core",
) -> None:
    err = abs(v2_val - ng_val)
    limit = abs_tol + rel_tol * abs(ng_val)
    passed = math.isfinite(v2_val) and math.isfinite(ng_val) and err <= limit
    status = "PASS" if passed else "FAIL"
    RESULTS.append(
        {
            "category": category,
            "name": name,
            "v2": v2_val,
            "ngspice": ng_val,
            "abs_err": err,
            "tol": limit,
            "passed": passed,
        }
    )
    print(f"  [{status}] [{category:11s}] {name:38s}  v2={v2_val: .9g}  ngspice={ng_val: .9g}  |diff|={err:.3e} (tol={limit:.3e})")
    if not passed:
        raise AssertionError(f"[{category}] {name}: |{v2_val} - {ng_val}| = {err} > {limit}")


def run_spice_v2(cli_path: str, deck: str, extra_args: list[str] | None = None) -> tuple[dict, list[dict[str, str]]]:
    with tempfile.TemporaryDirectory(prefix="spice_v2_diff_") as td:
        cir = pathlib.Path(td) / "test.cir"
        js = pathlib.Path(td) / "out.json"
        csv_p = pathlib.Path(td) / "out.csv"
        cir.write_text(deck, encoding="utf-8")
        cmd = [cli_path, "run", str(cir), "--json", str(js), "--csv", str(csv_p)] + (extra_args or [])
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            raise RuntimeError(f"spice_v2_cli failed ({proc.returncode}): {proc.stderr}")
        rows: list[dict[str, str]] = []
        if csv_p.exists():
            with csv_p.open("r", encoding="utf-8", newline="") as f:
                rows = list(csv.DictReader(f))
        return json.loads(js.read_text(encoding="utf-8")), rows


def run_ngspice(deck: str) -> str:
    with tempfile.TemporaryDirectory(prefix="ngspice_diff_") as td:
        cir = pathlib.Path(td) / "test.cir"
        cir.write_text(deck, encoding="utf-8")
        proc = subprocess.run(["ngspice", "-b", str(cir)], capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            raise RuntimeError(f"ngspice failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
        return proc.stdout


def parse_ngspice_scalar(out: str, var_name: str) -> float:
    pat = re.compile(rf"^\s*{re.escape(var_name)}\s*=\s*([+-]?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)", re.M | re.I)
    m = pat.search(out)
    if not m:
        raise RuntimeError(f"Could not parse '{var_name}' from ngspice output:\n{out}")
    return float(m.group(1))


def v2_op_signal(res: dict, sig: str) -> float:
    sigs = [s.lower() for s in res["signals"]]
    idx = sigs.index(sig.lower())
    for a in res["analyses"]:
        if a["kind"] == "op":
            return float(a["values"][idx])
    raise RuntimeError("No OP analysis in spice_v2_cli output")


def run_op_case(cli_path: str, category: str, name: str, body: str, node: str, abs_tol: float, rel_tol: float = 1e-4) -> None:
    v2_deck = f"{name}\n{body.strip()}\n.OP\n.END\n"
    ng_deck = f"{name}\n{body.strip()}\n.control\nop\nprint v({node})\n.endc\n.END\n"
    r_v2, _ = run_spice_v2(cli_path, v2_deck)
    r_ng = run_ngspice(ng_deck)
    check(name, v2_op_signal(r_v2, f"v({node})"), parse_ngspice_scalar(r_ng, f"v({node})"), abs_tol, rel_tol, category=category)


def run_ac_case(cli_path: str, category: str, name: str, body: str, freq_hz: float, node: str, abs_tol: float, rel_tol: float = 1e-3) -> None:
    v2_deck = f"{name}\n{body.strip()}\n.AC LIN 1 {freq_hz} {freq_hz}\n.END\n"
    ng_deck = (
        f"{name}\n{body.strip()}\n.control\nac lin 1 {freq_hz} {freq_hz}\n"
        f"let m = mag(v({node}))\nprint m\n.endc\n.END\n"
    )
    _, rows = run_spice_v2(cli_path, v2_deck)
    r_ng = run_ngspice(ng_deck)
    key_re = f"v({node.lower()})_re"
    key_im = f"v({node.lower()})_im"
    v2_mag = math.hypot(float(rows[0][key_re]), float(rows[0][key_im]))
    check(name, v2_mag, parse_ngspice_scalar(r_ng, "m"), abs_tol, rel_tol, category=category)


def run_tran_case(
    cli_path: str,
    category: str,
    name: str,
    body: str,
    tstep: str,
    tstop: str,
    node: str,
    abs_tol: float,
    rel_tol: float = 1e-2,
    uic: bool = False,
) -> None:
    uic_s = " UIC" if uic else ""
    v2_deck = f"{name}\n{body.strip()}\n.TRAN {tstep} {tstop}{uic_s}\n.END\n"
    ng_deck = (
        f"{name}\n{body.strip()}\n.control\ntran {tstep} {tstop}{uic_s.lower()}\n"
        f"let vend = v({node})[length(v({node}))-1]\nprint vend\n.endc\n.END\n"
    )
    _, rows = run_spice_v2(cli_path, v2_deck, ["--method", "bdf2"])
    r_ng = run_ngspice(ng_deck)
    v2_end = float(rows[-1][f"v({node.lower()})"])
    check(name, v2_end, parse_ngspice_scalar(r_ng, "vend"), abs_tol, rel_tol, category=category)


def run_scaled_corpus(cli_path: str, category_filter: str | None) -> None:
    def want(cat: str) -> bool:
        return category_filter is None or category_filter.lower() == cat.lower()

    # ---- CATEGORY 1: LINEAR (12 additional circuits) ----
    if want("linear"):
        run_op_case(cli_path, "linear", "Wheatstone Bridge OP v(a)", """
V1 in 0 DC 12
R1 in a 1k
R2 a 0 2k
R3 in b 3k
R4 b 0 4k
Rbr a b 10k
""", "a", 1e-8)
        run_op_case(cli_path, "linear", "R-2R 4-Bit DAC Ladder OP v(out)", """
V3 b3 0 DC 5
V2 b2 0 DC 0
V1 b1 0 DC 5
V0 b0 0 DC 0
R0g n0 0 2k
R0b b0 n0 2k
Rs0 n0 n1 1k
R1b b1 n1 2k
Rs1 n1 n2 1k
R2b b2 n2 2k
Rs2 n2 out 1k
R3b b3 out 2k
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "VCCS (G) Transconductance OP", """
Vin in 0 DC 2.5
G1 0 out in 0 4m
Rload out 0 1k
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "CCCS (F) Current Amp OP", """
Vin in 0 DC 10
Rin in s 1k
Vsense s 0 DC 0
F1 0 out Vsense 5
Rload out 0 200
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "CCVS (H) Transresistance OP", """
Vin in 0 DC 6
Rin in s 2k
Vsense s 0 DC 0
H1 out 0 Vsense 500
Rload out 0 1k
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "Pi 6dB 50-Ohm Attenuator OP", """
V1 in 0 DC 10
Rs in a 50
Rp1 a 0 150.48
Rser a out 37.35
Rp2 out 0 150.48
Rload out 0 50
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "T 10dB 50-Ohm Attenuator OP", """
V1 in 0 DC 10
R1 in mid 25.97
R2 mid out 25.97
R3 mid 0 35.14
Rload out 0 50
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "Superposition Dual Source OP", """
V1 a 0 DC 15
V2 b 0 DC -5
I1 0 out DC 2m
R1 a out 1k
R2 b out 2k
R3 out 0 4k
""", "out", 1e-8)
        run_op_case(cli_path, "linear", "Norton Current Divider OP", """
I1 0 in DC 12m
R1 in 0 1k
R2 in out 500
R3 out 0 1.5k
""", "out", 1e-8)
        run_ac_case(cli_path, "linear", "RL Low-Pass AC 1kHz", """
V1 in 0 AC 1
L1 in out 15.9155m
R1 out 0 100
""", 1000.0, "out", 1e-5)
        run_ac_case(cli_path, "linear", "Series RLC Resonance AC", """
V1 in 0 AC 1
R1 in n1 10
L1 n1 n2 1m
C1 n2 out 1u
Rload out 0 100
""", 5032.92, "out", 1e-5)
        run_ac_case(cli_path, "linear", "Parallel RLC Tank Impedance AC", """
I1 0 out AC 1m
R1 out 0 1k
L1 out 0 100u
C1 out 0 100n
""", 50329.2, "out", 1e-4)

    # ---- CATEGORY 2: DIODE (10 additional circuits) ----
    if want("diode"):
        run_op_case(cli_path, "diode", "Schottky 1N5819 Forward OP", """
.MODEL D5819 D(IS=3.17e-5 N=1.08 RS=0.05)
V1 in 0 DC 3.3
R1 in out 100
D1 out 0 D5819
""", "out", 3e-3, 5e-3)
        run_op_case(cli_path, "diode", "Red LED High-N Forward OP", """
.MODEL DLED D(IS=1e-20 N=1.85 RS=4.0)
V1 in 0 DC 5.0
R1 in out 220
D1 out 0 DLED
""", "out", 5e-3, 5e-3)
        run_op_case(cli_path, "diode", "Two Series Silicon Diodes OP", """
.MODEL DS D(IS=1e-14 N=1.0 RS=1.0)
V1 in 0 DC 5.0
R1 in a 1k
D1 a b DS
D2 b 0 DS
""", "a", 3e-3, 5e-3)
        run_op_case(cli_path, "diode", "Zener 3.3V Shunt Reg OP", """
.MODEL DZ33 D(IS=1e-14 N=1 RS=8 BV=3.3 IBV=5m)
V1 in 0 DC 9.0
R1 in out 470
D1 0 out DZ33
Rload out 0 2k
""", "out", 1.5e-2, 5e-3)
        run_op_case(cli_path, "diode", "Zener 12V Shunt Reg OP", """
.MODEL DZ12 D(IS=1e-14 N=1 RS=6 BV=12.0 IBV=5m)
V1 in 0 DC 24.0
R1 in out 1k
D1 0 out DZ12
Rload out 0 4.7k
""", "out", 2e-2, 5e-3)
        run_op_case(cli_path, "diode", "Diode Positive Clipper OP", """
.MODEL DCLIP D(IS=1e-14 N=1 RS=0.5)
Vin in 0 DC 5.0
R1 in out 1k
Vref ref 0 DC 2.0
D1 out ref DCLIP
""", "out", 3e-3, 5e-3)
        run_op_case(cli_path, "diode", "Diode OR-Gate High Input OP", """
.MODEL DOR D(IS=1e-14 N=1.1 RS=1)
Va a 0 DC 5.0
Vb b 0 DC 1.0
D1 a out DOR
D2 b out DOR
Rpd out 0 10k
""", "out", 3e-3, 5e-3)
        run_op_case(cli_path, "diode", "Diode Temp -20C Forward OP", """
.TEMP -20
.MODEL DT D(IS=1e-14 N=1 RS=2 EG=1.11 XTI=3)
I1 0 out DC 1m
D1 out 0 DT
""", "out", 8e-3, 5e-3)
        run_op_case(cli_path, "diode", "Full-Wave Bridge DC Input OP", """
.MODEL DBR D(IS=1e-14 N=1.2 RS=0.5)
Vin a b DC 10
D1 a pos DBR
D2 b pos DBR
D3 neg a DBR
D4 neg b DBR
Rneg neg 0 1
Rload pos neg 1k
""", "pos", 8e-3, 5e-3)
        run_ac_case(cli_path, "diode", "Reverse-Biased Diode CJO AC", """
.MODEL DVAR D(IS=1e-14 N=1 CJO=50p VJ=0.7 M=0.5)
V1 in 0 DC -5 AC 1
R1 in out 1k
D1 out 0 DVAR
""", 5e6, "out", 5e-3, 1e-2)

    # ---- CATEGORY 3: BJT (10 additional circuits) ----
    if want("bjt"):
        run_op_case(cli_path, "bjt", "PNP Common-Emitter Bias OP", """
.MODEL QP PNP(IS=1e-15 BF=120 VAF=80)
Vee vee 0 DC 10
R1 vee b 10k
R2 b 0 47k
Re vee e 470
Rc c 0 2.2k
Q1 c b e QP
""", "c", 2e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Emitter Follower (CC) OP", """
.MODEL QN NPN(IS=1e-14 BF=150 VAF=100)
Vcc vcc 0 DC 12
R1 vcc b 22k
R2 b 0 22k
Re out 0 1k
Q1 vcc b out QN
""", "out", 1.5e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Common-Base (CB) Bias OP", """
.MODEL QN NPN(IS=1e-14 BF=120 VAF=100)
Vcc vcc 0 DC 12
Vb b 0 DC 2.0
Rc vcc out 2k
Re e 0 1k
Q1 out b e QN
""", "out", 1.5e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Simple Current Mirror OP", """
.MODEL QN NPN(IS=1e-15 BF=150 VAF=100)
Vcc vcc 0 DC 10
Rref vcc b 4.7k
Q1 b b 0 QN
Rc vcc out 2.2k
Q2 out b 0 QN
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Degenerated Mirror OP", """
.MODEL QN NPN(IS=1e-15 BF=120 VAF=80)
Vcc vcc 0 DC 10
Rref vcc b 4.7k
Q1 b b e1 QN
Re1 e1 0 220
Rc vcc out 2.2k
Q2 out b e2 QN
Re2 e2 0 220
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Darlington Pair OP", """
.MODEL QN NPN(IS=1e-15 BF=100 VAF=100)
Vcc vcc 0 DC 12
Vb b 0 DC 3.0
Re out 0 1k
Q1 vcc b mid QN
Q2 vcc mid out QN
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Balanced Diff Pair OP", """
.MODEL QN NPN(IS=1e-15 BF=150 VAF=100)
Vcc vcc 0 DC 12
Vin1 b1 0 DC 2.5
Vin2 b2 0 DC 2.5
Rc1 vcc c1 2.2k
Rc2 vcc c2 2.2k
Itail tail 0 DC 2m
Q1 c1 b1 tail QN
Q2 c2 b2 tail QN
""", "c1", 2e-2, 1e-2)
        run_op_case(cli_path, "bjt", "NPN Unbalanced Diff Pair OP", """
.MODEL QN NPN(IS=1e-15 BF=150 VAF=100)
Vcc vcc 0 DC 12
Vin1 b1 0 DC 2.52
Vin2 b2 0 DC 2.50
Rc1 vcc c1 2.2k
Rc2 vcc c2 2.2k
Itail tail 0 DC 2m
Q1 c1 b1 tail QN
Q2 c2 b2 tail QN
""", "c1", 3e-2, 1.5e-2)
        run_op_case(cli_path, "bjt", "NPN High-Early-Voltage VAF OP", """
.MODEL QVA NPN(IS=1e-15 BF=100 VAF=30)
Vcc vcc 0 DC 15
Ib 0 b DC 20u
Rc vcc out 2k
Q1 out b 0 QVA
""", "out", 2.5e-2, 1.5e-2)
        run_ac_case(cli_path, "bjt", "NPN CE Small-Signal AC Gain", """
.MODEL QN NPN(IS=1e-15 BF=150 VAF=100)
Vcc vcc 0 DC 12
R1 vcc b 47k
R2 b 0 10k
Rc vcc out 2.2k
Re e 0 470
Ce e 0 100u
Vin in 0 AC 1
Cin in b 10u
Q1 out b e QN
""", 10000.0, "out", 0.5, 2e-2)

    # ---- CATEGORY 4: MOSFET / BSIM (10 additional circuits) ----
    if want("mosfet"):
        run_op_case(cli_path, "mosfet", "PMOS Level-1 CS Amp OP", """
.MODEL MP1 PMOS(LEVEL=1 VTO=-0.7 KP=80u LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg g 0 DC 3.0
Rd out 0 2k
M1 out g vdd vdd MP1 W=30u L=1u
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "CMOS Level-1 Inverter Low Vin", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=120u LAMBDA=0.02)
.MODEL MP1 PMOS(LEVEL=1 VTO=-0.7 KP=60u LAMBDA=0.02)
Vdd vdd 0 DC 3.3
Vin in 0 DC 0.2
Mn out in 0 0 MN1 W=10u L=1u
Mp out in vdd vdd MP1 W=20u L=1u
""", "out", 1e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "CMOS Level-1 Inverter High Vin", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=120u LAMBDA=0.02)
.MODEL MP1 PMOS(LEVEL=1 VTO=-0.7 KP=60u LAMBDA=0.02)
Vdd vdd 0 DC 3.3
Vin in 0 DC 3.1
Mn out in 0 0 MN1 W=10u L=1u
Mp out in vdd vdd MP1 W=20u L=1u
""", "out", 1e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "NMOS Source Follower OP", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.8 KP=150u LAMBDA=0.01)
Vdd vdd 0 DC 5
Vg g 0 DC 3.5
Rs out 0 1k
M1 vdd g out 0 MN1 W=40u L=1u
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "NMOS Current Mirror OP", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=100u LAMBDA=0.02)
Vdd vdd 0 DC 5
Rref vdd g 2k
M1 g g 0 0 MN1 W=20u L=1u
Rd vdd out 1k
M2 out g 0 0 MN1 W=20u L=1u
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "NMOS Cascode Stage OP", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=120u LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg1 g1 0 DC 1.8
Vg2 g2 0 DC 3.2
Rd vdd out 1k
M2 out g2 mid 0 MN1 W=20u L=1u
M1 mid g1 0 0 MN1 W=20u L=1u
""", "out", 3e-2, 1.5e-2)
        run_op_case(cli_path, "mosfet", "NMOS Level-2 Grove-Frohman OP", """
.MODEL MN2 NMOS(LEVEL=2 VTO=0.75 KP=110u LAMBDA=0.015 TOX=25n)
Vdd vdd 0 DC 5
Vg g 0 DC 2.2
Rd vdd out 2k
M1 out g 0 0 MN2 W=20u L=2u
""", "out", 6e-2, 3e-2)
        run_op_case(cli_path, "mosfet", "NMOS Transmission Gate ON OP", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=200u)
Vin in 0 DC 1.5
Vg g 0 DC 5.0
M1 in g out 0 MN1 W=50u L=1u
Rload out 0 10k
""", "out", 1e-2, 1e-2)
        run_op_case(cli_path, "mosfet", "NMOS Linear Triode Switch OP", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=300u)
Vdd vdd 0 DC 5
Vg g 0 DC 5.0
Rd vdd out 1k
M1 out g 0 0 MN1 W=100u L=1u
""", "out", 1e-2, 1e-2)
        run_ac_case(cli_path, "mosfet", "NMOS Level-1 CS Small-Signal AC", """
.MODEL MN1 NMOS(LEVEL=1 VTO=0.7 KP=150u LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg g 0 DC 1.8 AC 1
Rd vdd out 1k
M1 out g 0 0 MN1 W=20u L=1u
""", 1000.0, "out", 0.15, 2e-2)

    # ---- CATEGORY 5: JFET & MESFET (6 additional circuits) ----
    if want("jfet"):
        run_op_case(cli_path, "jfet", "NJF Self-Bias CS Amp OP", """
.MODEL J1N NJF(VTO=-2.0 BETA=1.2m LAMBDA=0.01)
Vdd vdd 0 DC 15
Rd vdd out 2.2k
Rs s 0 470
Rg g 0 1Meg
J1 out g s J1N
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "jfet", "PJF Self-Bias CS Amp OP", """
.MODEL J1P PJF(VTO=-2.0 BETA=1.0m LAMBDA=0.01)
Vdd vdd 0 DC 15
Rs vdd s 470
Rd out 0 2.2k
Rg g vdd 1Meg
J1 out g s J1P
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "jfet", "NJF Source Follower OP", """
.MODEL J1N NJF(VTO=-2.5 BETA=1.5m LAMBDA=0.01)
Vdd vdd 0 DC 12
Vg g 0 DC 0
Rs out 0 1k
J1 vdd g out J1N
""", "out", 2e-2, 1e-2)
        run_op_case(cli_path, "jfet", "NJF Constant-Current Diode OP", """
.MODEL JCC NJF(VTO=-1.8 BETA=1.0m LAMBDA=0.005)
Vdd vdd 0 DC 10
J1 vdd out out JCC
Rload out 0 1k
""", "out", 2e-2, 1e-2)
        run_ac_case(cli_path, "jfet", "NJF CS Small-Signal AC Gain", """
.MODEL J1N NJF(VTO=-2.0 BETA=1.2m LAMBDA=0.01)
Vdd vdd 0 DC 15
Rd vdd out 2.2k
Rs s 0 470
Cs s 0 100u
Rg g 0 1Meg
Vin in 0 AC 1
Cin in g 10u
J1 out g s J1N
""", 5000.0, "out", 0.15, 2e-2)
        run_op_case(cli_path, "jfet", "NJF Pinch-Off Cut-Off OP", """
.MODEL J1N NJF(VTO=-2.0 BETA=1.2m LAMBDA=0.01)
Vdd vdd 0 DC 12
Rd vdd out 1k
Vg g 0 DC -3.0
J1 out g 0 J1N
""", "out", 1e-3, 1e-3)

    # ---- CATEGORY 6: OP-AMP (8 additional circuits) ----
    if want("opamp"):
        run_op_case(cli_path, "opamp", "Op-Amp Inverting -2x OP", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
Vin in 0 DC 2.0
R1 in inv 10k
Rf inv out 20k
X1 0 inv out OPAMP
Rload out 0 10k
""", "out", 1e-4)
        run_op_case(cli_path, "opamp", "Op-Amp Non-Inverting +3x OP", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
Vin in 0 DC 1.5
Rg inv 0 10k
Rf inv out 20k
X1 in inv out OPAMP
Rload out 0 10k
""", "out", 1e-4)
        run_op_case(cli_path, "opamp", "Op-Amp Unity Buffer OP", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
Vin in 0 DC 3.75
X1 in out out OPAMP
Rload out 0 1k
""", "out", 1e-4)
        run_op_case(cli_path, "opamp", "Op-Amp Weighted Summer OP", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
V1 a 0 DC 1.0
V2 b 0 DC 2.0
Ra a inv 10k
Rb b inv 20k
Rf inv out 20k
X1 0 inv out OPAMP
Rload out 0 10k
""", "out", 1e-4)
        run_op_case(cli_path, "opamp", "Op-Amp Difference Amplifier OP", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
V1 v1 0 DC 2.0
V2 v2 0 DC 5.0
R1 v1 inv 10k
R2 inv out 20k
R3 v2 non 10k
R4 non 0 20k
X1 non inv out OPAMP
Rload out 0 10k
""", "out", 1e-4)
        run_op_case(cli_path, "opamp", "Op-Amp Inverting -10x w/ Rout", """
.SUBCKT OPAMP inp inn out
Rin inp inn 1Meg
E1 oi 0 inp inn 1e5
Rout oi out 50
.ENDS
Vin in 0 DC 0.5
R1 in inv 1k
Rf inv out 10k
X1 0 inv out OPAMP
Rload out 0 2k
""", "out", 5e-4)
        run_ac_case(cli_path, "opamp", "Op-Amp Active Integrator AC", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e5
.ENDS
Vin in 0 AC 1
R1 in inv 10k
C1 inv out 15.9155n
Rdc inv out 10Meg
X1 0 inv out OPAMP
""", 1000.0, "out", 1e-3, 5e-3)
        run_ac_case(cli_path, "opamp", "Op-Amp Sallen-Key 2nd LP AC", """
.SUBCKT OPAMP inp inn out
Rin inp inn 10Meg
E1 out 0 inp inn 1e6
.ENDS
Vin in 0 AC 1
R1 in n1 10k
R2 n1 n2 10k
C1 n1 out 22.508n
C2 n2 0 11.254n
X1 n2 out out OPAMP
""", 1000.0, "out", 2e-3, 5e-3)

    # ---- CATEGORY 7: POWER & SWITCHING (8 additional circuits) ----
    if want("power"):
        run_op_case(cli_path, "power", "Voltage Switch SW ON OP", """
.MODEL SW1 SW(VT=2.5 VH=0.2 RON=1 ROFF=1Meg)
Vctl ctl 0 DC 5.0
Vbus bus 0 DC 12.0
Rload bus out 100
S1 out 0 ctl 0 SW1
""", "out", 5e-3, 1e-2)
        run_op_case(cli_path, "power", "Voltage Switch SW OFF OP", """
.MODEL SW1 SW(VT=2.5 VH=0.2 RON=1 ROFF=1Meg)
Vctl ctl 0 DC 0.0
Vbus bus 0 DC 12.0
Rload bus out 100
S1 out 0 ctl 0 SW1
""", "out", 5e-3, 1e-2)
        run_op_case(cli_path, "power", "Current Switch CSW OFF OP", """
.MODEL WOFF CSW(IT=5m IH=1m RON=10 ROFF=1Meg)
Vdrv in 0 DC 1.0
Rctl in s 1k
Vsense s 0 DC 0
Vbus bus 0 DC 10
Rload bus out 1k
W1 out 0 Vsense WOFF
""", "out", 5e-3, 1e-2)
        run_op_case(cli_path, "power", "Averaged Buck Converter DC OP", """
* Ideal D=0.4 Buck averaged model with ESR
Vin in 0 DC 12.0
Ebuck sw 0 in 0 0.4
Rind sw out 0.2
Rload out 0 4.8
""", "out", 1e-6)
        run_op_case(cli_path, "power", "Averaged Boost Converter DC OP", """
* Ideal D=0.5 Boost (gain = 1/(1-D) = 2) with loss R
Vin in 0 DC 5.0
Eboost bo 0 in 0 2.0
Rloss bo out 0.5
Rload out 0 9.5
""", "out", 1e-6)
        run_tran_case(cli_path, "power", "Precharged Cap RC Discharge TRAN", """
C1 out 0 1u IC=10
R1 out 0 1k
""", "10u", "1m", "out", 1e-2, 1e-2, uic=True)
        run_tran_case(cli_path, "power", "Buck LC Filter Step TRAN", """
Vsw sw 0 PULSE(0 12 0 1u 1u 40u 100u)
L1 sw n1 1m
Rser n1 out 0.5
C1 out 0 47u IC=0
Rload out 0 10
""", "2u", "200u", "out", 2e-2, 2e-2, uic=True)
        run_tran_case(cli_path, "power", "RC Snubber Over-Damped Step TRAN", """
V1 in 0 PULSE(0 24 0 1u 1u 1m 2m)
L1 in sw 100u
Rsnub sw sn 47
Csnub sn 0 100n
Rload sw 0 100
""", "1u", "80u", "sw", 3e-2, 2e-2)

    # ---- CATEGORY 8: FILTERS (8 additional circuits) ----
    if want("filters"):
        run_ac_case(cli_path, "filters", "1st-Order RC High-Pass AC fc", """
V1 in 0 AC 1
C1 in out 1u
R1 out 0 1k
""", 159.154943, "out", 1e-5)
        run_ac_case(cli_path, "filters", "2nd-Order Passive RLC LP AC", """
V1 in 0 AC 1
R1 in n1 100
L1 n1 out 15.9155m
C1 out 0 1.59155u
Rload out 0 100
""", 1000.0, "out", 1e-4)
        run_ac_case(cli_path, "filters", "2nd-Order RLC Band-Pass AC f0", """
V1 in 0 AC 1
L1 in n1 15.9155m
C1 n1 out 1.59155u
Rload out 0 100
""", 1000.0, "out", 1e-4)
        run_ac_case(cli_path, "filters", "2nd-Order RLC Notch AC f0", """
V1 in 0 AC 1
Rsrc in out 100
L1 out n1 15.9155m
C1 n1 0 1.59155u
Rser n1 0 10Meg
""", 1000.0, "out", 1e-3)
        run_ac_case(cli_path, "filters", "3rd-Order Butterworth LC LP AC", """
V1 in 0 AC 1
Rs in n1 50
L1 n1 n2 7.9577m
C2 n2 0 6.3662u
L3 n2 out 7.9577m
Rload out 0 50
""", 1000.0, "out", 1e-4)
        run_ac_case(cli_path, "filters", "3rd-Order Chebyshev LC LP AC", """
V1 in 0 AC 1
Rs in n1 50
L1 n1 n2 12.69m
C2 n2 0 3.64u
L3 n2 out 12.69m
Rload out 0 50
""", 1000.0, "out", 1e-4)
        run_ac_case(cli_path, "filters", "Twin-T 1kHz Notch Filter AC", """
V1 in 0 AC 1
R1 in a 10k
R2 a out 10k
C3 a 0 31.831n
C1 in b 15.9155n
C2 b out 15.9155n
R3 b 0 5k
Rload out 0 10Meg
""", 1000.0, "out", 2e-3)
        run_ac_case(cli_path, "filters", "1st-Order All-Pass Phase Shift AC", """
V1 in 0 AC 1
R1 in out 1k
C1 in b 159.155n
R2 b 0 1k
E1 out 0 b 0 1
""", 1000.0, "out", 1e-4)

    # ---- CATEGORY 9: OSCILLATORS & NONLINEAR TRANSIENT (8 additional circuits) ----
    if want("oscillators"):
        run_ac_case(cli_path, "oscillators", "Wien Bridge Network AC at f0", """
V1 in 0 AC 1
R1 in n1 10k
C1 n1 out 15.9155n
R2 out 0 10k
C2 out 0 15.9155n
""", 1000.0, "out", 1e-4)
        run_ac_case(cli_path, "oscillators", "3-Stage RC Phase-Shift AC f0", """
V1 in 0 AC 1
C1 in n1 10n
R1 n1 0 10k
C2 n1 n2 10n
R2 n2 0 10k
C3 n2 out 10n
R3 out 0 10k
""", 649.75, "out", 2e-4)
        run_ac_case(cli_path, "oscillators", "Colpitts Capacitive Tank AC", """
I1 0 a AC 1m
Rloss a 0 5k
L1 a b 10u
C1 a 0 100p
C2 b 0 100p
R2 b 0 5k
""", 7.1176e6, "b", 1e-2, 2e-2)
        run_tran_case(cli_path, "oscillators", "Underdamped RLC Ringing TRAN", """
V1 in 0 DC 5
R1 in n1 10
L1 n1 out 1m IC=0
C1 out 0 1u IC=0
""", "2u", "200u", "out", 3e-2, 2e-2, uic=True)
        run_tran_case(cli_path, "oscillators", "LC Tank IC=1A Oscillation TRAN", """
L1 out 0 1m IC=1
C1 out 0 1u IC=0
Rloss out 0 100
""", "2u", "150u", "out", 5e-2, 2e-2, uic=True)
        run_tran_case(cli_path, "oscillators", "PULSE Square-Wave RC Filter TRAN", """
V1 in 0 PULSE(0 5 0 1u 1u 50u 100u)
R1 in out 1k
C1 out 0 47n IC=0
""", "2u", "200u", "out", 2e-2, 2e-2, uic=True)
        run_tran_case(cli_path, "oscillators", "SIN Driven RC Steady-State TRAN", """
V1 in 0 SIN(0 5 1k)
R1 in out 1k
C1 out 0 159.155n
""", "10u", "1m", "out", 3e-2, 2e-2)
        run_tran_case(cli_path, "oscillators", "Diode Half-Wave Rectifier TRAN", """
.MODEL DREC D(IS=1e-14 N=1 RS=1)
V1 in 0 SIN(0 10 1k)
D1 in out DREC
Rload out 0 1k
Cfilt out 0 10u IC=0
""", "10u", "500u", "out", 6e-2, 2e-2, uic=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Spice V2 vs. ngspice differential qualification suite (100+ checks)")
    parser.add_argument("cli_path", help="Path to spice_v2_cli binary")
    parser.add_argument("--category", default=None, help="Optional category filter (core, linear, diode, bjt, mosfet, jfet, opamp, power, filters, oscillators)")
    parser.add_argument("--json", dest="json_out", default=None, help="Optional output JSON report path")
    args = parser.parse_args()
    cli_path = args.cli_path
    if shutil.which("ngspice") is None:
        print("ERROR: ngspice executable not found on PATH.", file=sys.stderr)
        return 2

    print("=== Head-to-Head Differential Qualification: Spice V2 vs. ngspice ===")
    run_core = args.category is None or args.category.lower() == "core"
    if not run_core:
        run_scaled_corpus(cli_path, args.category)
        print_summary_and_write_json(args.json_out)
        return 0

    # 1. Linear Divider + VCVS (E) DC Operating Point
    d1_v2 = """Linear VCVS Divider
V1 in 0 DC 10
R1 in mid 2k
R2 mid 0 3k
E1 out 0 mid 0 1.5
Rload out 0 1k
.OP
.END
"""
    d1_ng = d1_v2.replace(".OP", ".control\nop\nprint v(mid) v(out)\n.endc")
    r1_v2, _ = run_spice_v2(cli_path, d1_v2)
    r1_ng = run_ngspice(d1_ng)
    check("Linear+VCVS OP v(mid)", v2_op_signal(r1_v2, "v(mid)"), parse_ngspice_scalar(r1_ng, "v(mid)"), 1e-9)
    check("Linear+VCVS OP v(out)", v2_op_signal(r1_v2, "v(out)"), parse_ngspice_scalar(r1_ng, "v(out)"), 1e-9)

    # 2. Nonlinear Shockley Diode DC Operating Point
    d2_v2 = """Nonlinear Diode OP
.MODEL D1 D(IS=1e-14 N=1)
V1 in 0 DC 5
R1 in out 1k
D1 out 0 D1
.OP
.END
"""
    d2_ng = d2_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r2_v2, _ = run_spice_v2(cli_path, d2_v2)
    r2_ng = run_ngspice(d2_ng)
    check("Nonlinear Diode OP v(out)", v2_op_signal(r2_v2, "v(out)"), parse_ngspice_scalar(r2_ng, "v(out)"), 1e-3)

    # 3. RC Low-Pass AC Magnitude at corner frequency (f = 159.154943 Hz -> |H| = 1/sqrt(2))
    d3_v2 = """RC Lowpass AC
V1 in 0 DC 0 AC 1
R1 in out 1k
C1 out 0 1u
.AC LIN 1 159.154943 159.154943
.END
"""
    d3_ng = d3_v2.replace(".AC LIN 1 159.154943 159.154943",
                          ".control\nac lin 1 159.154943 159.154943\nlet m = mag(v(out))\nprint m\n.endc")
    _, rows3 = run_spice_v2(cli_path, d3_v2)
    r3_ng = run_ngspice(d3_ng)
    v2_mag3 = math.hypot(float(rows3[0]["v(out)_re"]), float(rows3[0]["v(out)_im"]))
    check("RC AC |v(out)| at f_c", v2_mag3, parse_ngspice_scalar(r3_ng, "m"), 1e-6)

    # 4. Gummel-Poon NPN BJT Common-Emitter DC Operating Point
    d4_v2 = """BJT Common Emitter OP
.MODEL QN NPN(IS=1e-15 BF=100 VAF=100)
Vcc vcc 0 DC 10
Rb vcc b 470k
Rc vcc c 2.2k
Re e 0 470
Q1 c b e QN
.OP
.END
"""
    d4_ng = d4_v2.replace(".OP", ".control\nop\nprint v(c) v(b) v(e)\n.endc")
    r4_v2, _ = run_spice_v2(cli_path, d4_v2)
    r4_ng = run_ngspice(d4_ng)
    check("Gummel-Poon BJT OP v(c)", v2_op_signal(r4_v2, "v(c)"), parse_ngspice_scalar(r4_ng, "v(c)"), 1.5e-2, 5e-3)
    check("Gummel-Poon BJT OP v(e)", v2_op_signal(r4_v2, "v(e)"), parse_ngspice_scalar(r4_ng, "v(e)"), 1.5e-2, 5e-3)

    # 5. MOSFET Level-1 Shichman-Hodges Common-Source DC Operating Point
    d5_v2 = """MOSFET Level-1 CS Amp
.MODEL M1 NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0
Rd vdd d 2k
M1 d g 0 0 M1 W=20u L=1u
.OP
.END
"""
    d5_ng = d5_v2.replace(".OP", ".control\nop\nprint v(d)\n.endc")
    r5_v2, _ = run_spice_v2(cli_path, d5_v2)
    r5_ng = run_ngspice(d5_ng)
    check("MOSFET Level-1 OP v(d)", v2_op_signal(r5_v2, "v(d)"), parse_ngspice_scalar(r5_ng, "v(d)"), 2e-2, 5e-3)

    # 6. RC Step Transient (t = 1 ms = 1 tau -> 5 * (1 - e^-1) ~= 3.160603 V)
    d6_v2 = """RC Step Transient
V1 in 0 DC 5
R1 in out 1k
C1 out 0 1u IC=0
.TRAN 10u 1m UIC
.END
"""
    d6_ng = d6_v2.replace(".TRAN 10u 1m UIC", ".control\ntran 10u 1m uic\nlet vend = v(out)[length(v(out))-1]\nprint vend\n.endc")
    _, rows6 = run_spice_v2(cli_path, d6_v2, ["--method", "bdf2"])
    r6_ng = run_ngspice(d6_ng)
    v2_vend = float(rows6[-1]["v(out)"])
    check("RC Step TRAN v(out, 1ms)", v2_vend, parse_ngspice_scalar(r6_ng, "vend"), 5e-3)

    # 7. 1,000-node RC Ladder timing benchmark (Spice V2 + KLU vs. ngspice)
    lines = ["1000-Node RC Ladder", "V1 n0 0 DC 10"]
    for i in range(1000):
        lines.append(f"R{i} n{i} n{i+1} 10")
        lines.append(f"C{i} n{i+1} 0 1p")
    lines.append("Rload n1000 0 1000")
    ladder_v2 = "\n".join(lines + [".OP", ".END", ""])
    ladder_ng = "\n".join(lines + [".control", "op", "print v(n1000)", ".endc", ".END", ""])

    t0 = time.perf_counter()
    rl_v2, _ = run_spice_v2(cli_path, ladder_v2)
    dt_v2 = (time.perf_counter() - t0) * 1000.0
    t0 = time.perf_counter()
    rl_ng = run_ngspice(ladder_ng)
    dt_ng = (time.perf_counter() - t0) * 1000.0
    check("1000-Node Ladder OP v(n1000)", v2_op_signal(rl_v2, "v(n1000)"), parse_ngspice_scalar(rl_ng, "v(n1000)"), 1e-8)
    print(f"  [BENCH] 1000-node ladder CLI wall time: spice_v2_cli={dt_v2:.1f} ms vs ngspice={dt_ng:.1f} ms")

    # 8. Slice A: Zener 5.1V Diode Regulator (RS, BV, IBV)
    d8_v2 = """Zener 5.1V Regulator
.MODEL DZ D(IS=1e-14 N=1 RS=4 BV=5.1 IBV=5m)
Vin in 0 DC 12
Rser in out 470
Dz 0 out DZ
.OP
.END
"""
    d8_ng = d8_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r8_v2, _ = run_spice_v2(cli_path, d8_v2)
    r8_ng = run_ngspice(d8_ng)
    check("Zener 5.1V (RS/BV) OP v(out)", v2_op_signal(r8_v2, "v(out)"), parse_ngspice_scalar(r8_ng, "v(out)"), 1.5e-2, 5e-3)

    # 9. Slice A: Diode SPICE3f5 Temperature Scaling (.TEMP 85, EG=1.11, XTI=3)
    d9_v2 = """Diode Temp 85C
.TEMP 85
.MODEL D1 D(IS=1e-14 N=1 RS=2 EG=1.11 XTI=3)
I1 0 out DC 1m
D1 out 0 D1
.OP
.END
"""
    d9_ng = d9_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r9_v2, _ = run_spice_v2(cli_path, d9_v2)
    r9_ng = run_ngspice(d9_ng)
    check("Diode .TEMP 85C OP v(out)", v2_op_signal(r9_v2, "v(out)"), parse_ngspice_scalar(r9_ng, "v(out)"), 5e-3, 5e-3)

    # 10. Slice A: Full Discrete BJT with RB/RC/RE + .TEMP 85 (XTB=1.5)
    d10_v2 = """BJT Parasitics + Temp 85C
.TEMP 85
.MODEL QFULL NPN(IS=1e-14 BF=150 VAF=80 RB=50 RC=5 RE=2 EG=1.11 XTI=3 XTB=1.5)
Vcc vcc 0 DC 12
R1 vcc b 47k
R2 b 0 10k
Rc vcc c 2.2k
Re e 0 470
Q1 c b e QFULL
.OP
.END
"""
    d10_ng = d10_v2.replace(".OP", ".control\nop\nprint v(c) v(e)\n.endc")
    r10_v2, _ = run_spice_v2(cli_path, d10_v2)
    r10_ng = run_ngspice(d10_ng)
    check("BJT RB/RC/RE 85C OP v(c)", v2_op_signal(r10_v2, "v(c)"), parse_ngspice_scalar(r10_ng, "v(c)"), 5e-2, 1e-2)
    check("BJT RB/RC/RE 85C OP v(e)", v2_op_signal(r10_v2, "v(e)"), parse_ngspice_scalar(r10_ng, "v(e)"), 2e-2, 1e-2)

    # 11. Slice A: Current-Controlled Switch (W / CSW)
    d11_v2 = """Current-Controlled Switch W
.MODEL WMOD CSW(IT=5m IH=1m RON=10 ROFF=1MEG)
Vdrv in 0 DC 10
Rctl in s_node 1k
Vsense s_node 0 DC 0
Vbus bus 0 DC 10
Rload bus out 1k
W1 out 0 Vsense WMOD
.OP
.END
"""
    d11_ng = d11_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r11_v2, _ = run_spice_v2(cli_path, d11_v2)
    r11_ng = run_ngspice(d11_ng)
    check("CSW/W Switch ON OP v(out)", v2_op_signal(r11_v2, "v(out)"), parse_ngspice_scalar(r11_ng, "v(out)"), 5e-3, 1e-2)

    # 12. Slice A: Statz GaAs MESFET (Z / NMF LEVEL=1)
    d12_v2 = """Statz MESFET Amp OP
.MODEL ZN NMF(LEVEL=1 VTO=-1.2 BETA=0.05 ALPHA=2.0 LAMBDA=0.03 B=0.25 RD=3 RS=2)
Vdd vdd 0 DC 5
Rd vdd d 100
Vgs g 0 DC -0.4
Z1 d g 0 ZN
.OP
.END
"""
    d12_ng = d12_v2.replace(".OP", ".control\nop\nprint v(d)\n.endc")
    r12_v2, _ = run_spice_v2(cli_path, d12_v2)
    r12_ng = run_ngspice(d12_ng)
    check("Statz MESFET (Z) OP v(d)", v2_op_signal(r12_v2, "v(d)"), parse_ngspice_scalar(r12_ng, "v(d)"), 5e-2, 2e-2)

    # 13. RSpice Compat: Resistor TC1/TC2 + .TEMP 127 (placed after elements)
    d13_v2 = """Resistor TC1/TC2 Temp 127C
V1 in 0 DC 10
R1 in out 1k TC1=0.004 TC2=1e-5
R2 out 0 1.5k
.TEMP 127
.OP
.END
"""
    d13_ng = d13_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r13_v2, _ = run_spice_v2(cli_path, d13_v2)
    r13_ng = run_ngspice(d13_ng)
    check("Resistor TC1/TC2 .TEMP 127C OP v(out)", v2_op_signal(r13_v2, "v(out)"), parse_ngspice_scalar(r13_ng, "v(out)"), 1e-6)

    # 14. RSpice Compat: E POLY(2) bilinear multiplier + B-source IF/LIMIT
    d14_v2 = """E POLY(2) and Behavioral Clamp
Va a 0 DC 2.0
Vb b 0 DC 3.0
Epoly p2 0 POLY(2) a 0 b 0 0.5 2.0 3.0 0.0 4.0
Rload p2 0 1k
.OP
.END
"""
    d14_ng = d14_v2.replace(".OP", ".control\nop\nprint v(p2)\n.endc")
    r14_v2, _ = run_spice_v2(cli_path, d14_v2)
    r14_ng = run_ngspice(d14_ng)
    check("E POLY(2) Bilinear OP v(p2)", v2_op_signal(r14_v2, "v(p2)"), parse_ngspice_scalar(r14_ng, "v(p2)"), 1e-6)

    # 15. RSpice Compat: Periodic PWL R=0 transient waveform (version-stable across ngspice-42..45+)
    d15_v2 = """Periodic PWL Repeat Transient
Vpwl out 0 PWL(0 0 10u 4 20u 0) R=0
Rload out 0 1k
.TRAN 1u 30u
.END
"""
    d15_ng = d15_v2.replace(".TRAN 1u 30u", ".control\ntran 1u 30u\nlet vend = v(out)[length(v(out))-1]\nprint vend\n.endc")
    _, rows15 = run_spice_v2(cli_path, d15_v2)
    r15_ng = run_ngspice(d15_ng)
    v2_pwl_end = float(rows15[-1]["v(out)"])
    check("Periodic PWL R=0 TRAN v(out, 30us)", v2_pwl_end, parse_ngspice_scalar(r15_ng, "vend"), 1e-3)

    # 16. RSpice Compat: E VALUE={** + sinh} and B-source ternary ?: OP
    d16_v2 = """Behavioral E VALUE and B Ternary
Vin in 0 DC 1.25
E1 out1 0 VALUE = { v(in)**3 + 2.5*sinh(v(in)) }
R1 out1 0 1k
B2 out2 0 V = (v(in) > 0.5) ? (2*v(in) + 1) : -1
R2 out2 0 1k
.OP
.END
"""
    d16_ng = d16_v2.replace(".OP", ".control\nop\nprint v(out1) v(out2)\n.endc")
    r16_v2, _ = run_spice_v2(cli_path, d16_v2)
    r16_ng = run_ngspice(d16_ng)
    check("E VALUE={**+sinh} OP v(out1)", v2_op_signal(r16_v2, "v(out1)"), parse_ngspice_scalar(r16_ng, "v(out1)"), 1e-5)
    check("B Ternary (?:) OP v(out2)", v2_op_signal(r16_v2, "v(out2)"), parse_ngspice_scalar(r16_ng, "v(out2)"), 1e-6)

    # 17. Tiny Tapeout PDK: Behavioral capacitor C='1n*(1+0.5*v(out))' AC response at 31.62278 kHz
    d17_v2 = """Behavioral C AC Test
Vin in 0 AC 1 DC 2.0
R1 in out 1k
C1 out 0 C='1n * (1 + 0.5 * v(out))'
.AC LIN 1 31622.7766 31622.7766
.END
"""
    d17_ng = d17_v2.replace(
        ".AC LIN 1 31622.7766 31622.7766",
        ".control\nac lin 1 31622.7766 31622.7766\nlet m = mag(v(out))\nprint m\n.endc",
    )
    _, rows17 = run_spice_v2(cli_path, d17_v2)
    r17_ng = run_ngspice(d17_ng)
    v2_c_mag = math.hypot(float(rows17[0]["v(out)_re"]), float(rows17[0]["v(out)_im"]))
    check("Behavioral C='expr' AC |v(out)|", v2_c_mag, parse_ngspice_scalar(r17_ng, "m"), 1e-6)

    # 18. Tiny Tapeout SKY130 PDK: .OPTION SCALE=1e-6, agauss(), dependent .SUBCKT defaults & .MODEL R(rsh)
    d18_v2 = """SKY130 Scale and Poly Subckt OP
.OPTION SCALE=1e-6 TNOM=27
.PARAM r_shift='agauss(0, 1.0, 3)'
.MODEL rpoly R(RSH=100 TC1=0.002 TNOM=27)
.SUBCKT sky_res a b w=1 l=1 r_tot='100 * l / w + r_shift'
Rbody a b rpoly l='l' w='w'
.ENDS
V1 in 0 DC 10.0
X1 in out sky_res w=2 l=10
Rload out 0 500
.OP
.END
"""
    d18_ng = d18_v2.replace(".OP", ".control\nop\nprint v(out)\n.endc")
    r18_v2, _ = run_spice_v2(cli_path, d18_v2)
    r18_ng = run_ngspice(d18_ng)
    check("SKY130 SCALE+agauss+R(RSH) OP v(out)", v2_op_signal(r18_v2, "v(out)"), parse_ngspice_scalar(r18_ng, "v(out)"), 1e-6)

    # 19. Wave M2f: MOSFET LEVEL=3 (Empirical Short-Channel with THETA/LD/RD/RS)
    d19_v2 = """MOSFET Level 3 OP
.MODEL M3 NMOS(LEVEL=3 VTO=0.8 KP=200u TOX=20n THETA=0.08 LD=0.1u RD=10 RS=5)
VDD vdd 0 DC 5
VG g 0 DC 2.5
Rload vdd d 1k
M1 d g 0 0 M3 W=20u L=2u
.OP
.END
"""
    d19_ng = d19_v2.replace(".OP", ".control\nop\nprint v(d)\n.endc")
    r19_v2, _ = run_spice_v2(cli_path, d19_v2)
    r19_ng = run_ngspice(d19_ng)
    check("MOSFET LEVEL=3 OP v(d)", v2_op_signal(r19_v2, "v(d)"), parse_ngspice_scalar(r19_ng, "v(d)"), 5e-2, 5e-2)

    # 20. Wave M2f: Uniform Distributed RC Line (U element + .MODEL URC) AC transfer
    d20_v2 = """URC Distributed RC Line AC
.MODEL URCMOD URC(RPERL=10k CPERL=1u)
V1 in 0 AC 1
U1 in out 0 URCMOD L=1m N=24
Rload out 0 100Meg
.AC LIN 1 10Meg 10Meg
.END
"""
    d20_ng = d20_v2.replace(
        ".AC LIN 1 10Meg 10Meg",
        ".control\nac lin 1 10Meg 10Meg\nlet m = mag(v(out))\nprint m\n.endc",
    )
    _, rows20 = run_spice_v2(cli_path, d20_v2)
    r20_ng = run_ngspice(d20_ng)
    v2_urc_mag = math.hypot(float(rows20[0]["v(out)_re"]), float(rows20[0]["v(out)_im"]))
    check("URC Line (U) AC 10MHz |v(out)|", v2_urc_mag, parse_ngspice_scalar(r20_ng, "m"), 2e-2, 1e-2)

    # 21. Wave M2f: 3-Winding Coupled Transformer (K1 L1 L2 L3 0.99 vs ngspice pairwise K cards)
    d21_v2 = """3-Winding Coupled Transformer AC
V1 p 0 AC 1
Rp p p1 1
L1 p1 0 1m
L2 s1 0 4m
L3 s2 0 9m
R1 s1 0 1k
R2 s2 0 1k
K1 L1 L2 L3 0.99
.AC LIN 1 10k 10k
.END
"""
    d21_ng = d21_v2.replace(
        "K1 L1 L2 L3 0.99",
        "K12 L1 L2 0.99\nK13 L1 L3 0.99\nK23 L2 L3 0.99",
    ).replace(
        ".AC LIN 1 10k 10k",
        ".control\nac lin 1 10k 10k\nlet m1 = mag(v(s1))\nlet m2 = mag(v(s2))\nprint m1 m2\n.endc",
    )
    _, rows21 = run_spice_v2(cli_path, d21_v2)
    r21_ng = run_ngspice(d21_ng)
    v2_s1 = math.hypot(float(rows21[0]["v(s1)_re"]), float(rows21[0]["v(s1)_im"]))
    v2_s2 = math.hypot(float(rows21[0]["v(s2)_re"]), float(rows21[0]["v(s2)_im"]))
    check("3-Winding K1 L1 L2 L3 AC |v(s1)|", v2_s1, parse_ngspice_scalar(r21_ng, "m1"), 1e-5)
    check("3-Winding K1 L1 L2 L3 AC |v(s2)|", v2_s2, parse_ngspice_scalar(r21_ng, "m2"), 1e-5)

    # 22. Wave M2f: Enhanced JFET (RD/RS + VTOTC/BETATCE at .TEMP 75)
    d22_v2 = """JFET RD/RS Temp 75C OP
.MODEL J2N5457 NJF(VTO=-1.8 BETA=1.125m LAMBDA=2.3m RD=40 RS=30 VTOTC=-2.5m BETATCE=-0.5 TNOM=27)
VDD vdd 0 DC 12
RD vdd d 1k
RS s 0 200
RG g 0 1Meg
J1 d g s J2N5457
.TEMP 75
.OP
.END
"""
    d22_ng = d22_v2.replace(".OP", ".control\nop\nprint v(d) v(s)\n.endc")
    r22_v2, _ = run_spice_v2(cli_path, d22_v2)
    r22_ng = run_ngspice(d22_ng)
    check("JFET RD/RS .TEMP 75C OP v(d)", v2_op_signal(r22_v2, "v(d)"), parse_ngspice_scalar(r22_ng, "v(d)"), 2e-2, 2e-2)
    check("JFET RD/RS .TEMP 75C OP v(s)", v2_op_signal(r22_v2, "v(s)"), parse_ngspice_scalar(r22_ng, "v(s)"), 2e-2, 2e-2)

    # 23. Wave M2g: NOISELESS / noisy=0 resistor in .NOISE
    d23_v2 = """Noiseless Resistor Noise
V1 in 0 AC 1
R1 in out 1k NOISELESS
R2 out 0 1k
.NOISE V(out) V1 DEC 10 1k 10k
.END
"""
    d23_ng = """Noiseless Resistor Noise
V1 in 0 AC 1
R1 in out 1k noisy=0
R2 out 0 1k
.control
noise v(out) V1 dec 10 1k 10k
setplot noise2
print onoise_total
.endc
.END
"""
    r23_v2, _ = run_spice_v2(cli_path, d23_v2)
    r23_ng = run_ngspice(d23_ng)
    v2_onoise23 = float([a for a in r23_v2["analyses"] if a["kind"] == "noise"][0]["onoise_rms"])
    check("NOISELESS R .NOISE onoise_rms", v2_onoise23, parse_ngspice_scalar(r23_ng, "onoise_total"), 1e-12, 1e-3)

    # 24. Wave M2g: Parasitic Inductor L1 (Rser/Rpar/Cpar) AC vs explicit RLC in ngspice
    d24_v2 = """Parasitic Inductor AC
I1 0 nL AC 1
L1 nL 0 100u Rser=10 Rpar=10k Cpar=100p
.AC LIN 1 100k 100k
.END
"""
    d24_ng = """Parasitic Inductor AC
I1 0 nL AC 1
Rser nL nint 10
L1 nint 0 100u
Rpar nL 0 10k
Cpar nL 0 100p
.control
ac lin 1 100k 100k
let m = mag(v(nL))
print m
.endc
.END
"""
    _, rows24 = run_spice_v2(cli_path, d24_v2)
    r24_ng = run_ngspice(d24_ng)
    v2_nl_mag = math.hypot(float(rows24[0]["v(nl)_re"]), float(rows24[0]["v(nl)_im"]))
    check("Parasitic L (Rser/Rpar/Cpar) AC |Z|", v2_nl_mag, parse_ngspice_scalar(r24_ng, "m"), 1e-5)

    # 25. Wave M2g: .OPTIONS DEFW/DEFL MOSFET default geometry parity
    d25_v2 = """Options DEFW DEFL MOSFET
.OPTIONS DEFW=50u DEFL=2u
.MODEL M1 NMOS(LEVEL=1 VTO=1 KP=100u LAMBDA=0.01)
VDD vdd 0 DC 5
VG g 0 DC 2.5
RD vdd d 1k
M1 d g 0 0 M1
.OP
.END
"""
    d25_ng = d25_v2.replace("M1 d g 0 0 M1", "M1 d g 0 0 M1 W=50u L=2u").replace(
        ".OP", ".control\nop\nprint v(d)\n.endc"
    )
    r25_v2, _ = run_spice_v2(cli_path, d25_v2)
    r25_ng = run_ngspice(d25_ng)
    check(".OPTIONS DEFW/DEFL MOS OP v(d)", v2_op_signal(r25_v2, "v(d)"), parse_ngspice_scalar(r25_ng, "v(d)"), 1e-4)

    # 26. Wave M2g: .IC I(L1)=2.0 + .TRAN ... UIC RL decay parity
    d26_v2 = """IC Inductor Current UIC Transient
L1 nl 0 1m
RL nl 0 10
.IC I(L1)=2.0
.TRAN 2u 100u UIC
.END
"""
    d26_ng = """IC Inductor Current UIC Transient
L1 nl 0 1m IC=2.0
RL nl 0 10
.control
tran 2u 100u uic
let vend = v(nl)[length(v(nl))-1]
print vend
.endc
.END
"""
    _, rows26 = run_spice_v2(cli_path, d26_v2)
    r26_ng = run_ngspice(d26_ng)
    check(".IC I(L1)=2.0 UIC TRAN v(nl,100u)", float(rows26[-1]["v(nl)"]), parse_ngspice_scalar(r26_ng, "vend"), 1e-2, 1e-2)

    # Case 27: .MODEL AKO: chained inheritance vs ngspice equivalent explicit model
    d27_v2 = """AKO Inheritance OP
.MODEL Q_BASE NPN(IS=1e-14 BF=100 VAF=100)
.MODEL Q_FAST AKO:Q_BASE NPN(BF=250)
VCC vcc 0 DC 10
IB 0 b DC 10u
RC vcc c 1k
Q1 c b 0 Q_FAST
.OP
.END
"""
    d27_ng = """AKO Inheritance OP
.MODEL Q_FAST NPN(IS=1e-14 BF=250 VAF=100)
VCC vcc 0 DC 10
IB 0 b DC 10u
RC vcc c 1k
Q1 c b 0 Q_FAST
.control
op
print v(c)
.endc
.END
"""
    r27_v2, _ = run_spice_v2(cli_path, d27_v2)
    r27_ng = run_ngspice(d27_ng)
    check(".MODEL AKO: BJT OP v(c)", v2_op_signal(r27_v2, "v(c)"), parse_ngspice_scalar(r27_ng, "v(c)"), 1e-4, 1e-4)

    # Case 28: R=val + TC1 + DTEMP + .CONNECT OP vs ngspice
    d28_v2 = """R Keyword DTEMP and Connect OP
V1 in 0 DC 10
.CONNECT in mid
R1 mid out R=1k TC1=2e-3 DTEMP=50
R2 out 0 1k
.OP
.END
"""
    d28_ng = """R Keyword DTEMP and Connect OP
V1 in 0 DC 10
Vtie in mid DC 0
R1 mid out 1k TC1=2e-3 DTEMP=50
R2 out 0 1k
.control
op
print v(out)
.endc
.END
"""
    r28_v2, _ = run_spice_v2(cli_path, d28_v2)
    r28_ng = run_ngspice(d28_ng)
    check("R=val+DTEMP+.CONNECT OP v(out)", v2_op_signal(r28_v2, "v(out)"), parse_ngspice_scalar(r28_ng, "v(out)"), 1e-6, 1e-6)

    # Case 29: .AC LIST RC lowpass complex AC phasor vs ngspice
    d29_v2 = """AC LIST RC Filter
V1 in 0 AC 1
R1 in out 1k
C1 out 0 159.154943n
.AC LIST 100 1k 10k
.END
"""
    d29_ng = """AC LIST RC Filter
V1 in 0 AC 1
R1 in out 1k
C1 out 0 159.154943n
.control
ac dec 1 100 10k
let m1k = mag(v(out))[1]
print m1k
.endc
.END
"""
    _, rows29 = run_spice_v2(cli_path, d29_v2)
    r29_ng = run_ngspice(d29_ng)
    v2_m1k = math.hypot(float(rows29[1]["v(out)_re"]), float(rows29[1]["v(out)_im"]))
    check(".AC LIST 1kHz |v(out)|", v2_m1k, parse_ngspice_scalar(r29_ng, "m1k"), 1e-4, 1e-4)

    # Case 30: LTspice V/I source Rser/Rpar/Cpar parasitics AC vs ngspice explicit RLC network
    d30_v2 = """Source Parasitics AC
V1 n1 0 DC 10 AC 1 Rser=50 Cpar=1n
Rload n1 0 50
I1 0 n2 DC 10m AC 1m Rpar=1k Cpar=159.154943p
.AC LIST 1Meg
.END
"""
    d30_ng = """Source Parasitics AC
V1 n1i 0 DC 10 AC 1
Rser n1 n1i 50
Cpar1 n1 0 1n
Rload n1 0 50
I1 0 n2 DC 10m AC 1m
Rpar2 n2 0 1k
Cpar2 n2 0 159.154943p
.control
ac dec 1 1Meg 10Meg
let mn1 = mag(v(n1))[0]
let mn2 = mag(v(n2))[0]
print mn1
print mn2
.endc
.END
"""
    _, rows30 = run_spice_v2(cli_path, d30_v2)
    r30_ng = run_ngspice(d30_ng)
    v2_mn1 = math.hypot(float(rows30[0]["v(n1)_re"]), float(rows30[0]["v(n1)_im"]))
    v2_mn2 = math.hypot(float(rows30[0]["v(n2)_re"]), float(rows30[0]["v(n2)_im"]))
    check("Source V Rser/Cpar AC |v(n1)|", v2_mn1, parse_ngspice_scalar(r30_ng, "mn1"), 1e-4, 1e-4)
    check("Source I Rpar/Cpar AC |v(n2)|", v2_mn2, parse_ngspice_scalar(r30_ng, "mn2"), 1e-4, 1e-4)

    # Case 31: Dual DC/AC resistor (ac=15k) + bare physical unit suffixes (compat/ngspice/res_partition.cir)
    d31_op_v2 = """Res Partition Dual DC/AC (OP)
vin 1 0 dc 1V ac 1V
r1 1 2 5K
r2 2 0 5K ac=15k
.op
.end
"""
    d31_ac_v2 = """Res Partition Dual DC/AC (AC)
vin 1 0 dc 1V ac 1V
r1 1 2 5K
r2 2 0 5K ac=15k
.ac list 1kHz
.end
"""
    d31_ng = """Res Partition Dual DC/AC
vin 1 0 dc 1V ac 1V
r1 1 2 5K
r2 2 0 5K ac=15k
.control
op
let v2dc = v(2)
print v2dc
ac dec 1 1k 10k
let v2ac = mag(v(2))[0]
print v2ac
.endc
.end
"""
    r31_v2, _ = run_spice_v2(cli_path, d31_op_v2)
    _, rows31 = run_spice_v2(cli_path, d31_ac_v2)
    r31_ng = run_ngspice(d31_ng)
    op31 = [a for a in r31_v2["analyses"] if a["kind"] == "op"][0]
    v2_dc31 = op31["values"][r31_v2["signals"].index("v(2)")]
    v2_ac31 = math.hypot(float(rows31[0]["v(2)_re"]), float(rows31[0]["v(2)_im"]))
    check("R ac=15k OP v(2) [res_partition]", v2_dc31, parse_ngspice_scalar(r31_ng, "v2dc"), 1e-9, 1e-9)
    check("R ac=15k AC |v(2)| [res_partition]", v2_ac31, parse_ngspice_scalar(r31_ng, "v2ac"), 1e-6, 1e-6)

    run_scaled_corpus(cli_path, args.category)
    print_summary_and_write_json(args.json_out)
    return 0


def print_summary_and_write_json(json_out: str | None) -> None:
    by_cat: dict[str, list[dict]] = {}
    for r in RESULTS:
        by_cat.setdefault(r["category"], []).append(r)
    print("\n=== Differential Verification Category Summary ===")
    total = len(RESULTS)
    passed = sum(1 for r in RESULTS if r["passed"])
    for cat in sorted(by_cat.keys()):
        rows = by_cat[cat]
        p = sum(1 for r in rows if r["passed"])
        worst = max((r["abs_err"] for r in rows), default=0.0)
        print(f"  {cat:12s}: {p:3d}/{len(rows):3d} PASS  (max |diff| = {worst:.3e})")
    print(f"  {'TOTAL':12s}: {passed:3d}/{total:3d} PASS")
    if json_out:
        pathlib.Path(json_out).write_text(
            json.dumps({"total": total, "passed": passed, "checks": RESULTS}, indent=2),
            encoding="utf-8",
        )
    print(f"ALL {passed}/{total} differential checks vs. ngspice PASSED!")


if __name__ == "__main__":
    raise SystemExit(main())
