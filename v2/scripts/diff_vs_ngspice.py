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


import csv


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


def check(name: str, v2_val: float, ng_val: float, abs_tol: float, rel_tol: float = 0.0) -> None:
    err = abs(v2_val - ng_val)
    limit = abs_tol + rel_tol * abs(ng_val)
    status = "PASS" if err <= limit else "FAIL"
    print(f"  [{status}] {name:34s}  v2={v2_val: .9g}  ngspice={ng_val: .9g}  |diff|={err:.3e} (tol={limit:.3e})")
    if err > limit:
        raise AssertionError(f"{name}: |{v2_val} - {ng_val}| = {err} > {limit}")


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: diff_vs_ngspice.py <path/to/spice_v2_cli>", file=sys.stderr)
        return 2
    cli_path = sys.argv[1]
    if shutil.which("ngspice") is None:
        print("ERROR: ngspice executable not found on PATH.", file=sys.stderr)
        return 2

    print("=== Head-to-Head Differential Qualification: Spice V2 vs. ngspice ===")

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

    print("ALL differential checks vs. ngspice PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
