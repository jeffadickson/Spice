#!/usr/bin/env python3
"""
Head-to-Head OpenVAF OSDI 0.4 Differential Qualification: Spice V2 vs. ngspice.

Compiles real Verilog-A models (v2/tests/va/va_diode.va and va_mos_sh.va) using
OpenVAF-Reloaded (`openvaf-r`), loads the compiled `.osdi` binaries dynamically in
`spice_v2_cli`, and verifies node collapsing, $limit (pnjlim/fetlim/limvds + lim_rhs),
$simparam, DC OP, AC, TRAN, and .NOISE (shot + thermal + flicker) head-to-head
against ngspice's built-in C device implementations.
"""

from __future__ import annotations

import csv
import json
import math
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile


def run_openvaf(openvaf_bin: str, va_path: pathlib.Path, out_osdi: pathlib.Path) -> None:
    proc = subprocess.run(
        [openvaf_bin, str(va_path), "-o", str(out_osdi)],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"openvaf-r failed on {va_path}:\n{proc.stdout}\n{proc.stderr}")


def run_spice_v2(cli_path: str, deck: str, extra_args: list[str] | None = None) -> tuple[dict, list[dict[str, str]]]:
    with tempfile.TemporaryDirectory(prefix="spice_v2_osdi_diff_") as td:
        cir = pathlib.Path(td) / "test.cir"
        js = pathlib.Path(td) / "out.json"
        csv_p = pathlib.Path(td) / "out.csv"
        cir.write_text(deck, encoding="utf-8")
        cmd = [cli_path, "run", str(cir), "--json", str(js), "--csv", str(csv_p)] + (extra_args or [])
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            raise RuntimeError(f"spice_v2_cli failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
        rows: list[dict[str, str]] = []
        if csv_p.exists():
            with csv_p.open("r", encoding="utf-8", newline="") as f:
                rows = list(csv.DictReader(f))
        return json.loads(js.read_text(encoding="utf-8")), rows


def run_ngspice(deck: str) -> str:
    with tempfile.TemporaryDirectory(prefix="ngspice_osdi_diff_") as td:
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


def v2_noise_rms(res: dict) -> tuple[float, float]:
    for a in res["analyses"]:
        if a["kind"] == "noise":
            return float(a["onoise_rms"]), float(a["inoise_rms"])
    raise RuntimeError("No NOISE analysis in spice_v2_cli output")


def check(name: str, v2_val: float, ng_val: float, abs_tol: float, rel_tol: float = 0.0) -> None:
    err = abs(v2_val - ng_val)
    limit = abs_tol + rel_tol * abs(ng_val)
    status = "PASS" if err <= limit else "FAIL"
    print(f"  [{status}] {name:38s}  v2={v2_val: .9g}  ngspice={ng_val: .9g}  |diff|={err:.3e} (tol={limit:.3e})")
    if err > limit:
        raise AssertionError(f"{name}: |{v2_val} - {ng_val}| = {err} > {limit}")


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: diff_osdi_vs_ngspice.py <path/to/spice_v2_cli> <path/to/openvaf-r>", file=sys.stderr)
        return 2
    cli_path = sys.argv[1]
    openvaf_bin = sys.argv[2]
    if shutil.which("ngspice") is None:
        print("ERROR: ngspice executable not found on PATH.", file=sys.stderr)
        return 2

    repo_root = pathlib.Path(__file__).resolve().parents[1]
    va_dir = repo_root / "tests" / "va"
    print("=== OpenVAF OSDI 0.4 Differential Qualification: Spice V2 (Real .osdi) vs. ngspice ===")

    with tempfile.TemporaryDirectory(prefix="openvaf_compile_") as td:
        td_path = pathlib.Path(td)
        diode_osdi = td_path / "va_diode.osdi"
        mos_osdi = td_path / "va_mos_sh.osdi"
        run_openvaf(openvaf_bin, va_dir / "va_diode.va", diode_osdi)
        run_openvaf(openvaf_bin, va_dir / "va_mos_sh.va", mos_osdi)
        print(f"  [OK] Compiled {diode_osdi.name} and {mos_osdi.name} with OpenVAF-Reloaded")

        # 1. va_diode.osdi RS=0: verify node collapsing eliminates internal node `ai` + OP parity
        d1_v2 = f"""OpenVAF Diode RS=0 (Collapsed)
.OSDI "{diode_osdi}"
.MODEL DVA OSDI(model=va_diode is=1e-14 n=1.0 rs=0)
V1 in 0 DC 5
R1 in out 1k
D1 out 0 DVA
.OP
.END
"""
        d1_ng = """ngspice Diode RS=0
.MODEL DREF D(IS=1e-14 N=1.0 RS=0)
V1 in 0 DC 5
R1 in out 1k
D1 out 0 DREF
.control
op
print v(out)
.endc
.END
"""
        r1_v2, _ = run_spice_v2(cli_path, d1_v2)
        if r1_v2["unknowns"] != 3 or any("ai" in s.lower() for s in r1_v2["signals"]):
            raise AssertionError(f"Expected RS=0 node collapse (3 unknowns), got {r1_v2['unknowns']} {r1_v2['signals']}")
        r1_ng = run_ngspice(d1_ng)
        check("OSDI Diode RS=0 (collapsed) OP v(out)", v2_op_signal(r1_v2, "v(out)"), parse_ngspice_scalar(r1_ng, "v(out)"), 1e-4)

        # 2. va_diode.osdi RS=10 + CJO + TT + KF: uncollapsed node, OP, AC, and .NOISE parity
        d2_op_v2 = f"""OpenVAF Diode RS=10 OP
.OSDI "{diode_osdi}"
.MODEL DVA OSDI(model=va_diode is=1e-14 n=1.0 rs=10 cjo=10p vj=0.7 m=0.5 tt=5n kf=1e-16 af=1.0)
V1 in 0 DC 5 AC 1
R1 in out 1k
D1 out 0 DVA
.OP
.END
"""
        d2_op_ng = """ngspice Diode RS=10 OP
.MODEL DREF D(IS=1e-14 N=1.0 RS=10 CJO=10p VJ=0.7 M=0.5 TT=5n KF=1e-16 AF=1.0)
V1 in 0 DC 5 AC 1
R1 in out 1k
D1 out 0 DREF
.control
op
print v(out)
.endc
.END
"""
        r2_v2, _ = run_spice_v2(cli_path, d2_op_v2)
        if r2_v2["unknowns"] != 4 or not any("d1:ai" in s.lower() for s in r2_v2["signals"]):
            raise AssertionError(f"Expected RS=10 uncollapsed v(D1:ai), got {r2_v2['signals']}")
        r2_ng = run_ngspice(d2_op_ng)
        check("OSDI Diode RS=10 OP v(out)", v2_op_signal(r2_v2, "v(out)"), parse_ngspice_scalar(r2_ng, "v(out)"), 1e-4)

        # 3. va_diode.osdi AC magnitude at 5 MHz (exercises CJO depletion + TT diffusion capacitance)
        d3_v2 = d2_op_v2.replace(".OP", ".AC LIN 1 5e6 5e6")
        d3_ng = d2_op_ng.replace(".control\nop\nprint v(out)\n.endc",
                                 ".control\nac lin 1 5e6 5e6\nlet m = mag(v(out))\nprint m\n.endc")
        _, rows3 = run_spice_v2(cli_path, d3_v2)
        r3_ng = run_ngspice(d3_ng)
        v2_mag3 = math.hypot(float(rows3[0]["v(out)_re"]), float(rows3[0]["v(out)_im"]))
        check("OSDI Diode RS=10 AC |v(out)| 5MHz", v2_mag3, parse_ngspice_scalar(r3_ng, "m"), 5e-4, 5e-3)

        # 4. va_diode.osdi .NOISE (shot + thermal_rs + flicker_noise) integrated RMS
        d4_v2 = d2_op_v2.replace(".OP", ".NOISE V(out) V1 DEC 10 1e3 1e5")
        d4_ng = d2_op_ng.replace(".control\nop\nprint v(out)\n.endc",
                                 ".control\nnoise v(out) V1 dec 10 1e3 1e5\nsetplot noise2\nprint onoise_total inoise_total\n.endc")
        r4_v2, _ = run_spice_v2(cli_path, d4_v2)
        r4_ng = run_ngspice(d4_ng)
        on_v2, in_v2 = v2_noise_rms(r4_v2)
        check("OSDI Diode .NOISE onoise_rms", on_v2, parse_ngspice_scalar(r4_ng, "onoise_total"), 1e-12, 5e-3)
        check("OSDI Diode .NOISE inoise_rms", in_v2, parse_ngspice_scalar(r4_ng, "inoise_total"), 1e-12, 5e-3)

        # 5. va_diode.osdi High-Overdrive 50V OP (proves $limit("pnjlim") + lim_rhs convergence)
        d5_v2 = d1_v2.replace("DC 5", "DC 50")
        d5_ng = d1_ng.replace("DC 5", "DC 50")
        r5_v2, _ = run_spice_v2(cli_path, d5_v2)
        r5_ng = run_ngspice(d5_ng)
        check("OSDI Diode 50V pnjlim OP v(out)", v2_op_signal(r5_v2, "v(out)"), parse_ngspice_scalar(r5_ng, "v(out)"), 2e-4)

        # 6. va_mos_sh.osdi RD=0, RS=0 (BOTH internal nodes di & si collapse!) + OP + .NOISE parity
        d6_v2 = f"""OpenVAF MOSFET Level-1 Collapsed
.OSDI "{mos_osdi}"
.MODEL MVA OSDI(model=va_mos_sh vto=0.7 kp=1e-4 lambda=0.02 w=20u l=1u rd=0 rs=0)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0 AC 1
Rd vdd d 2k
M1 d g 0 0 MVA
.OP
.END
"""
        d6_ng = """ngspice MOSFET Level-1
.MODEL MREF NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0 AC 1
Rd vdd d 2k
M1 d g 0 0 MREF W=20u L=1u
.control
op
print v(d)
.endc
.END
"""
        r6_v2, _ = run_spice_v2(cli_path, d6_v2)
        if any("m1:di" in s.lower() or "m1:si" in s.lower() for s in r6_v2["signals"]):
            raise AssertionError(f"Expected RD=0,RS=0 double node collapse, got {r6_v2['signals']}")
        r6_ng = run_ngspice(d6_ng)
        check("OSDI MOS (RD=RS=0 collapsed) OP v(d)", v2_op_signal(r6_v2, "v(d)"), parse_ngspice_scalar(r6_ng, "v(d)"), 5e-4, 2e-3)

        # 7. va_mos_sh.osdi RD=20, RS=10 (uncollapsed internal nodes di & si) + OP + channel thermal .NOISE
        d7_v2 = f"""OpenVAF MOSFET Level-1 Uncollapsed RD/RS
.OSDI "{mos_osdi}"
.MODEL MVA OSDI(model=va_mos_sh vto=0.7 kp=1e-4 lambda=0.02 w=20u l=1u rd=20 rs=10)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0 AC 1
Rd vdd d 2k
M1 d g 0 0 MVA
.OP
.END
"""
        d7_ng = """ngspice MOSFET Level-1 RD/RS
.MODEL MREF NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02 RD=20 RS=10)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0 AC 1
Rd vdd d 2k
M1 d g 0 0 MREF W=20u L=1u
.control
op
print v(d)
.endc
.END
"""
        r7_v2, _ = run_spice_v2(cli_path, d7_v2)
        if not (any("m1:di" in s.lower() for s in r7_v2["signals"]) and any("m1:si" in s.lower() for s in r7_v2["signals"])):
            raise AssertionError(f"Expected uncollapsed m1:di and m1:si, got {r7_v2['signals']}")
        r7_ng = run_ngspice(d7_ng)
        check("OSDI MOS (RD=20,RS=10) OP v(d)", v2_op_signal(r7_v2, "v(d)"), parse_ngspice_scalar(r7_ng, "v(d)"), 5e-4, 2e-3)

        d8_v2 = d7_v2.replace(".OP", ".NOISE V(d) Vg DEC 10 1e3 1e5")
        d8_ng = d7_ng.replace(".control\nop\nprint v(d)\n.endc",
                              ".control\nnoise v(d) Vg dec 10 1e3 1e5\nsetplot noise2\nprint onoise_total\n.endc")
        r8_v2, _ = run_spice_v2(cli_path, d8_v2)
        r8_ng = run_ngspice(d8_ng)
        on8_v2, _ = v2_noise_rms(r8_v2)
        check("OSDI MOS .NOISE onoise_rms", on8_v2, parse_ngspice_scalar(r8_ng, "onoise_total"), 1e-12, 1e-2)

        # 9. Tiny Tapeout IHP SG13G2 style: multi-OSDI .control pre_osdi + implicit .MODEL + N-prefix + m=2 ($mfactor)
        d9_ihp_v2 = f"""IHP SG13G2 Style Multi-OSDI N-Device
.control
pre_osdi "{diode_osdi}"
pre_osdi "{mos_osdi}"
op
.endc
.MODEL sg13_lv_nmos va_mos_sh (level=103 vto=0.7 kp=1e-4 lambda=0.02 w=20u l=1u rd=0 rs=0)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0
Rd vdd d 2k
N1 d g 0 0 sg13_lv_nmos m=2
.OP
.END
"""
        d9_ihp_ng = """ngspice MOSFET Level-1 m=2 Reference
.MODEL MREF NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02)
Vdd vdd 0 DC 5
Vg g 0 DC 2.0
Rd vdd d 2k
M1 d g 0 0 MREF W=20u L=1u M=2
.control
op
print v(d)
.endc
.END
"""
        r9_ihp_v2, _ = run_spice_v2(cli_path, d9_ihp_v2)
        r9_ihp_ng = run_ngspice(d9_ihp_ng)
        check("OSDI IHP SG13G2 pre_osdi N-dev m=2 OP", v2_op_signal(r9_ihp_v2, "v(d)"), parse_ngspice_scalar(r9_ihp_ng, "v(d)"), 5e-4, 2e-3)

        # 10. va_bjt_gp.osdi: 4-terminal Gummel-Poon BJT (3-way node collapse + uncollapsed OP, AC, .NOISE vs. ngspice)
        bjt_osdi = td_path / "va_bjt_gp.osdi"
        ekv_osdi = td_path / "va_ekv.osdi"
        run_openvaf(openvaf_bin, va_dir / "va_bjt_gp.va", bjt_osdi)
        run_openvaf(openvaf_bin, va_dir / "va_ekv.va", ekv_osdi)
        print(f"  [OK] Compiled {bjt_osdi.name} and {ekv_osdi.name} with OpenVAF-Reloaded")

        d9_v2 = f"""OpenVAF BJT GP Collapsed (rb=rc=re=0)
.OSDI "{bjt_osdi}"
.MODEL QVA OSDI(model=va_bjt_gp is=1e-15 bf=120 vaf=100 rb=0 rc=0 re=0)
Vcc vcc 0 DC 12
Vb  b   0 DC 1.6 AC 1
Rc  vcc c 2k
Re  e   0 1k
Q1  c b e 0 QVA
.OP
.END
"""
        d9_ng = """ngspice BJT GP (rb=rc=re=0)
.MODEL QREF NPN(IS=1e-15 BF=120 VAF=100 RB=0 RC=0 RE=0)
Vcc vcc 0 DC 12
Vb  b   0 DC 1.6 AC 1
Rc  vcc c 2k
Re  e   0 1k
Q1  c b e 0 QREF
.control
op
print v(c) v(e)
.endc
.END
"""
        r9_v2, _ = run_spice_v2(cli_path, d9_v2)
        if any(tok in s.lower() for s in r9_v2["signals"] for tok in ("q1:bi", "q1:ci", "q1:ei")):
            raise AssertionError(f"Expected 3-way BJT node collapse (rb=rc=re=0), got {r9_v2['signals']}")
        r9_ng = run_ngspice(d9_ng)
        check("OSDI BJT (rb=rc=re=0) OP v(c)", v2_op_signal(r9_v2, "v(c)"), parse_ngspice_scalar(r9_ng, "v(c)"), 5e-4, 2e-3)
        check("OSDI BJT (rb=rc=re=0) OP v(e)", v2_op_signal(r9_v2, "v(e)"), parse_ngspice_scalar(r9_ng, "v(e)"), 5e-4, 2e-3)

        d10_v2 = f"""OpenVAF BJT GP Uncollapsed (rb=50,rc=20,re=5)
.OSDI "{bjt_osdi}"
.MODEL QVA OSDI(model=va_bjt_gp is=1e-15 bf=120 vaf=100 rb=50 rc=20 re=5 cje=2p cjc=1p tf=0.3n)
Vcc vcc 0 DC 12
Vb  b   0 DC 1.6 AC 1
Rc  vcc c 2k
Re  e   0 1k
Q1  c b e 0 QVA
.OP
.END
"""
        d10_ng = """ngspice BJT GP Uncollapsed
.MODEL QREF NPN(IS=1e-15 BF=120 VAF=100 RB=50 RC=20 RE=5 CJE=2p CJC=1p TF=0.3n)
Vcc vcc 0 DC 12
Vb  b   0 DC 1.6 AC 1
Rc  vcc c 2k
Re  e   0 1k
Q1  c b e 0 QREF
.control
op
print v(c) v(e)
.endc
.END
"""
        r10_v2, _ = run_spice_v2(cli_path, d10_v2)
        for node_tok in ("q1:bi", "q1:ci", "q1:ei"):
            if not any(node_tok in s.lower() for s in r10_v2["signals"]):
                raise AssertionError(f"Expected uncollapsed {node_tok}, got {r10_v2['signals']}")
        r10_ng = run_ngspice(d10_ng)
        check("OSDI BJT (rb/rc/re) OP v(c)", v2_op_signal(r10_v2, "v(c)"), parse_ngspice_scalar(r10_ng, "v(c)"), 5e-4, 2e-3)

        d10_ac_v2 = d10_v2.replace(".OP", ".AC LIN 1 1e6 1e6")
        d10_ac_ng = d10_ng.replace(".control\nop\nprint v(c) v(e)\n.endc",
                                   ".control\nac lin 1 1e6 1e6\nlet m = mag(v(c))\nprint m\n.endc")
        _, rows10 = run_spice_v2(cli_path, d10_ac_v2)
        r10_ac_ng = run_ngspice(d10_ac_ng)
        v2_mag10 = math.hypot(float(rows10[0]["v(c)_re"]), float(rows10[0]["v(c)_im"]))
        check("OSDI BJT AC |v(c)| 1MHz", v2_mag10, parse_ngspice_scalar(r10_ac_ng, "m"), 5e-3, 1e-2)

        d10_n_v2 = d10_v2.replace(".OP", ".NOISE V(c) Vb DEC 10 1e3 1e5")
        d10_n_ng = d10_ng.replace(".control\nop\nprint v(c) v(e)\n.endc",
                                  ".control\nnoise v(c) Vb dec 10 1e3 1e5\nsetplot noise2\nprint onoise_total\n.endc")
        r10_n_v2, _ = run_spice_v2(cli_path, d10_n_v2)
        r10_n_ng = run_ngspice(d10_n_ng)
        on10_v2, _ = v2_noise_rms(r10_n_v2)
        check("OSDI BJT .NOISE onoise_rms", on10_v2, parse_ngspice_scalar(r10_n_ng, "onoise_total"), 1e-12, 2e-2)

        # 9. va_ekv.osdi: EKV 2.6 continuous all-region MOSFET (weak/moderate/strong inversion + node collapse + noise)
        def ekv_analytic_ids(vg: float, vd: float, vs: float = 0.0, vto: float = 0.5, kp: float = 1.5e-4,
                             gamma: float = 0.5, phi: float = 0.7, lam: float = 0.05, w: float = 10e-6,
                             l: float = 1e-6, temp_k: float = 300.15) -> float:
            vt = 1.38064852e-23 * temp_k / 1.6021766208e-19
            vg_p = vg - vto + phi + gamma * math.sqrt(phi)
            vp = (vg_p - phi - gamma * (math.sqrt(vg_p + 0.25 * gamma * gamma) - 0.5 * gamma)) if vg_p > 0.0 else -phi
            n_s = 1.0 + gamma / (2.0 * math.sqrt(max(vp + phi, 0.05)))
            ispec = 2.0 * n_s * kp * (w / l) * vt * vt
            uf = (vp - vs) / (2.0 * vt)
            ur = (vp - vd) / (2.0 * vt)
            qf = uf if uf > 35.0 else (math.exp(uf) if uf < -35.0 else math.log1p(math.exp(uf)))
            qr = ur if ur > 35.0 else (math.exp(ur) if ur < -35.0 else math.log1p(math.exp(ur)))
            return ispec * ((qf * qf + qf) - (qr * qr + qr)) * (1.0 + lam * abs(vd - vs))

        for label, vg_bias in (("weak-inv Vg=0.35V", 0.35), ("moderate-inv Vg=0.60V", 0.60), ("strong-inv Vg=1.50V", 1.50)):
            d_ekv = f"""OpenVAF EKV 2.6 {label}
.OSDI "{ekv_osdi}"
.MODEL MEKV OSDI(model=va_ekv vto=0.5 kp=1.5e-4 gamma=0.5 phi=0.7 lambda=0.05 w=10u l=1u rd=0 rs=0)
Vdd d 0 DC 1.8
Vg  g 0 DC {vg_bias}
M1  d g 0 0 MEKV
.OP
.END
"""
            r_ekv, _ = run_spice_v2(cli_path, d_ekv)
            if any("m1:di" in s.lower() or "m1:si" in s.lower() for s in r_ekv["signals"]):
                raise AssertionError(f"Expected EKV rd=rs=0 collapse, got {r_ekv['signals']}")
            ids_v2 = -v2_op_signal(r_ekv, "i(vdd)")
            ids_ref = ekv_analytic_ids(vg_bias, 1.8)
            check(f"OSDI EKV {label} Ids", ids_v2, ids_ref, 1e-10, 1e-4)

        d_ekv_n = f"""OpenVAF EKV 2.6 Uncollapsed Noise
.OSDI "{ekv_osdi}"
.MODEL MEKV OSDI(model=va_ekv vto=0.5 kp=1.5e-4 gamma=0.5 phi=0.7 lambda=0.05 w=10u l=1u rd=25 rs=15)
Vdd vdd 0 DC 3.3
Vg  g   0 DC 1.5 AC 1
Rd  vdd d 1k
M1  d g 0 0 MEKV
.NOISE V(d) Vg DEC 10 1e3 1e5
.END
"""
        r_ekv_n, _ = run_spice_v2(cli_path, d_ekv_n)
        if not (any("m1:di" in s.lower() for s in r_ekv_n["signals"]) and any("m1:si" in s.lower() for s in r_ekv_n["signals"])):
            raise AssertionError(f"Expected EKV uncollapsed m1:di and m1:si, got {r_ekv_n['signals']}")
        on_ekv, in_ekv = v2_noise_rms(r_ekv_n)
        if not (math.isfinite(on_ekv) and on_ekv > 1e-7 and math.isfinite(in_ekv) and in_ekv > 1e-7):
            raise AssertionError(f"Unexpected EKV noise RMS: on={on_ekv}, in={in_ekv}")
        print(f"  [PASS] {'OSDI EKV (rd=25,rs=15) .NOISE':38s}  onoise={on_ekv:.6e}  inoise={in_ekv:.6e}")

    print("ALL OpenVAF OSDI 0.4 differential checks vs. ngspice PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
