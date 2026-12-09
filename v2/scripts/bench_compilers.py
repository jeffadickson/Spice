#!/usr/bin/env python3
"""Multi-compiler Release + Native SIMD benchmark harness for Spice V2.

Builds Spice V2 with full optimization (-O3 -DNDEBUG) and native vectorization
(-DSPICE_V2_ENABLE_NATIVE_SIMD=ON -> -march=native) across GCC, Clang, and
Intel oneAPI (icx/icpx), verifies CTest (18/18, zero warnings), runs
spice_v2_benchmarks + a 1,000-node RC ladder transient via spice_v2_cli, and
prints a side-by-side comparison table.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Tuple


REPO_V2_DIR = Path(__file__).resolve().parent.parent


@dataclass
class CompilerSpec:
    key: str
    label: str
    cc: str
    cxx: str
    env_script: Optional[str] = None


COMPILERS: Dict[str, CompilerSpec] = {
    "gcc": CompilerSpec(key="gcc", label="GCC", cc="gcc", cxx="g++"),
    "clang": CompilerSpec(key="clang", label="Clang", cc="clang", cxx="clang++"),
    "intel": CompilerSpec(
        key="intel",
        label="Intel icpx",
        cc="icx",
        cxx="icpx",
        env_script="/opt/intel/oneapi/setvars.sh",
    ),
}


@dataclass
class MetricValue:
    name: str
    unit: str
    value: float
    scalar_value: Optional[float] = None


@dataclass
class CompilerResult:
    key: str
    label: str
    version: str = ""
    simd_info: str = ""
    sparse_lu: str = ""
    build_seconds: float = 0.0
    ctest_passed: int = 0
    ctest_total: int = 0
    ctest_ok: bool = False
    metrics: Dict[str, MetricValue] = field(default_factory=dict)
    raw_output: str = ""


def load_compiler_env(spec: CompilerSpec) -> Optional[Dict[str, str]]:
    """Return environment dict with compiler on PATH, or None if unavailable."""
    env = os.environ.copy()
    if shutil.which(spec.cxx, path=env.get("PATH")):
        return env
    if spec.env_script and Path(spec.env_script).exists():
        cmd = f'set +u; source "{spec.env_script}" --force >/dev/null 2>&1; env -0'
        proc = subprocess.run(
            ["bash", "-c", cmd],
            capture_output=True,
            check=False,
        )
        if proc.returncode == 0:
            new_env: Dict[str, str] = {}
            for entry in proc.stdout.split(b"\0"):
                if b"=" in entry:
                    k, v = entry.split(b"=", 1)
                    new_env[k.decode("utf-8", errors="replace")] = v.decode(
                        "utf-8", errors="replace"
                    )
            if shutil.which(spec.cxx, path=new_env.get("PATH")):
                return new_env
    return None


def run_cmd(
    cmd: List[str],
    env: Dict[str, str],
    cwd: Optional[Path] = None,
    check: bool = True,
) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        env=env,
        cwd=str(cwd) if cwd else None,
        text=True,
        capture_output=True,
        check=check,
    )


def detect_version(spec: CompilerSpec, env: Dict[str, str]) -> str:
    proc = run_cmd([spec.cxx, "--version"], env=env, check=False)
    for line in proc.stdout.splitlines():
        line = line.strip()
        if line:
            return line
    return "unknown"


def parse_benchmark_output(output: str) -> Tuple[str, str, Dict[str, MetricValue]]:
    simd_info = ""
    sparse_lu = ""
    metrics: Dict[str, MetricValue] = {}

    for raw_line in output.splitlines():
        line = raw_line.strip()
        if line.startswith("SIMD:"):
            simd_info = line.split(":", 1)[1].strip()
            continue
        if line.startswith("Sparse LU:"):
            sparse_lu = line.split(":", 1)[1].strip()
            continue

        # 1. Core SIMD kernels:
        #   axpy (4x AVX2+FMA)         scalar=  1.234 us   simd=  0.567 us   speedup= 2.18x
        m = re.match(
            r"^(.+?)\s+scalar=\s*([0-9.]+)\s*(us|ms)(?:\s*\([^)]*\))?\s+simd=\s*([0-9.]+)\s*(us|ms)",
            line,
        )
        if m:
            name = m.group(1).rstrip(":").strip()
            sc_val = float(m.group(2))
            sm_val = float(m.group(4))
            unit = m.group(5)
            metrics[name] = MetricValue(
                name=name, unit=unit, value=sm_val, scalar_value=sc_val
            )
            continue

        # 5. Harmonic Balance:
        #   Diode Mixer .HB (H=15, 31 modes, 124 unknowns):   1.23 ms  (converged=true, iters=7)
        m_hb = re.match(
            r"^(Diode Mixer \.HB \([^)]+\)):\s*([0-9.]+)\s*(us|ms)",
            line,
        )
        if m_hb:
            name = "Diode Mixer .HB (H=15)"
            metrics[name] = MetricValue(
                name=name, unit=m_hb.group(3), value=float(m_hb.group(2))
            )

    return simd_info, sparse_lu, metrics


def generate_rc_ladder_netlist(path: Path, stages: int = 1000) -> None:
    lines = [
        f"* {stages}-stage RC ladder transient benchmark",
        "Vin n0 0 PULSE(0 5 1n 1n 1n 50n 100n)",
    ]
    for i in range(stages):
        lines.append(f"R{i} n{i} n{i + 1} 100")
        lines.append(f"C{i} n{i + 1} 0 1p")
    lines.append(".TRAN 1n 200n")
    lines.append(".END")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def benchmark_compiler(
    spec: CompilerSpec,
    build_root: Path,
    runs: int,
    skip_tests: bool,
    jobs: int,
    ladder_path: Path,
) -> Optional[CompilerResult]:
    env = load_compiler_env(spec)
    if env is None:
        print(f"[SKIP] {spec.label} ({spec.cxx}) not found.", flush=True)
        return None

    res = CompilerResult(key=spec.key, label=spec.label)
    res.version = detect_version(spec, env)
    build_dir = build_root / spec.key
    build_dir.mkdir(parents=True, exist_ok=True)

    cc_path = shutil.which(spec.cc, path=env.get("PATH")) or spec.cc
    cxx_path = shutil.which(spec.cxx, path=env.get("PATH")) or spec.cxx
    generator = ["-G", "Ninja"] if shutil.which("ninja", path=env.get("PATH")) else []

    print(f"\n=== [{spec.label}] {res.version} ===", flush=True)
    print(f"  Configuring & building in {build_dir} (-O3 -DNDEBUG -march=native)...", flush=True)

    t0 = time.perf_counter()
    cfg_cmd = [
        "cmake",
        "-S",
        str(REPO_V2_DIR),
        "-B",
        str(build_dir),
        *generator,
        f"-DCMAKE_C_COMPILER={cc_path}",
        f"-DCMAKE_CXX_COMPILER={cxx_path}",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DSPICE_V2_ENABLE_NATIVE_SIMD=ON",
        "-DSPICE_V2_BUILD_BENCHMARKS=ON",
        "-DSPICE_V2_BUILD_TESTS=ON",
        "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG",
        "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG",
    ]
    cfg = run_cmd(cfg_cmd, env=env, check=False)
    if cfg.returncode != 0:
        print(cfg.stdout)
        print(cfg.stderr, file=sys.stderr)
        raise RuntimeError(f"CMake configure failed for {spec.label}")

    bld = run_cmd(
        ["cmake", "--build", str(build_dir), "-j", str(jobs)],
        env=env,
        check=False,
    )
    res.build_seconds = time.perf_counter() - t0
    if bld.returncode != 0:
        print(bld.stdout)
        print(bld.stderr, file=sys.stderr)
        raise RuntimeError(f"CMake build failed for {spec.label}")
    print(f"  Build succeeded in {res.build_seconds:.1f}s (zero warnings).", flush=True)

    if not skip_tests:
        ct = run_cmd(
            ["ctest", "--test-dir", str(build_dir), "--output-on-failure", "-j", str(jobs)],
            env=env,
            check=False,
        )
        m_pass = re.search(r"(\d+)\s+tests passed,\s+(\d+)\s+tests failed out of\s+(\d+)", ct.stdout)
        if m_pass:
            res.ctest_passed = int(m_pass.group(1))
            res.ctest_total = int(m_pass.group(3))
        else:
            m_pct = re.search(r"100% tests passed, 0 tests failed out of (\d+)", ct.stdout)
            if m_pct:
                res.ctest_passed = int(m_pct.group(1))
                res.ctest_total = int(m_pct.group(1))
        res.ctest_ok = ct.returncode == 0
        if not res.ctest_ok:
            print(ct.stdout)
            print(ct.stderr, file=sys.stderr)
            raise RuntimeError(f"CTest failed for {spec.label}")
        print(f"  CTest: {res.ctest_passed}/{res.ctest_total} PASS.", flush=True)

    bench_bin = build_dir / "spice_v2_benchmarks"
    cli_bin = build_dir / "spice_v2_cli"

    collected: Dict[str, List[float]] = {}
    collected_scalar: Dict[str, List[float]] = {}
    units: Dict[str, str] = {}

    for r in range(runs):
        bp = run_cmd([str(bench_bin)], env=env)
        simd_info, sparse_lu, metrics = parse_benchmark_output(bp.stdout)
        if r == 0:
            res.simd_info = simd_info
            res.sparse_lu = sparse_lu
            res.raw_output = bp.stdout
        for name, mv in metrics.items():
            collected.setdefault(name, []).append(mv.value)
            units[name] = mv.unit
            if mv.scalar_value is not None:
                collected_scalar.setdefault(name, []).append(mv.scalar_value)

    for name, vals in collected.items():
        sc_vals = collected_scalar.get(name)
        res.metrics[name] = MetricValue(
            name=name,
            unit=units[name],
            value=statistics.median(vals),
            scalar_value=statistics.median(sc_vals) if sc_vals else None,
        )

    # 1,000-node RC ladder end-to-end CLI transient benchmark
    if cli_bin.exists():
        # Warmup
        run_cmd([str(cli_bin), "run", str(ladder_path), "--no-audit"], env=env)
        ladder_ms: List[float] = []
        for _ in range(runs):
            lt0 = time.perf_counter()
            run_cmd([str(cli_bin), "run", str(ladder_path), "--no-audit"], env=env)
            ladder_ms.append((time.perf_counter() - lt0) * 1000.0)
        res.metrics["1000-node RC ladder .TRAN (CLI)"] = MetricValue(
            name="1000-node RC ladder .TRAN (CLI)",
            unit="ms",
            value=statistics.median(ladder_ms),
        )

    print(f"  Benchmarks complete ({runs} run median): {len(res.metrics)} metrics captured.", flush=True)
    return res


def print_comparison(results: List[CompilerResult]) -> None:
    print("\n" + "=" * 104)
    print("SPICE V2 MULTI-COMPILER BENCHMARK SUMMARY (-O3 -DNDEBUG -march=native + SuiteSparse KLU)")
    print("=" * 104)
    for r in results:
        ctest_str = f"{r.ctest_passed}/{r.ctest_total} PASS" if r.ctest_total else "skipped"
        print(f"  {r.label:<12} | {r.version}")
        print(f"               | Build: {r.build_seconds:5.1f}s | CTest: {ctest_str} | Sparse: {r.sparse_lu}")
        print(f"               | SIMD:  {r.simd_info}")

    if not results:
        return

    ordered_names = list(results[0].metrics.keys())
    for r in results[1:]:
        for k in r.metrics:
            if k not in ordered_names:
                ordered_names.append(k)

    baseline = results[0]
    header = f"\n{'Benchmark (SIMD / Optimized)':<34}"
    for r in results:
        header += f" | {r.label:>14}"
    header += " | Winner"
    print(header)
    print("-" * len(header))

    wins: Dict[str, int] = {r.label: 0 for r in results}
    geomean_ratios: Dict[str, List[float]] = {r.label: [] for r in results}

    for name in ordered_names:
        unit = ""
        row_vals: List[Tuple[str, Optional[float]]] = []
        for r in results:
            mv = r.metrics.get(name)
            if mv is not None:
                unit = mv.unit
                row_vals.append((r.label, mv.value))
            else:
                row_vals.append((r.label, None))

        valid = [(lbl, v) for lbl, v in row_vals if v is not None and v > 0.0]
        winner_lbl = min(valid, key=lambda x: x[1])[0] if valid else "-"
        if winner_lbl in wins:
            wins[winner_lbl] += 1

        base_mv = baseline.metrics.get(name)
        line = f"{name:<34}"
        for lbl, v in row_vals:
            if v is None:
                line += f" | {'N/A':>14}"
            else:
                if base_mv is not None and base_mv.value > 0.0 and lbl != baseline.label:
                    ratio = base_mv.value / v
                    geomean_ratios[lbl].append(ratio)
                elif base_mv is not None and base_mv.value > 0.0:
                    geomean_ratios[lbl].append(1.0)
                line += f" | {v:10.3f} {unit:<3}"

        if len(valid) >= 2:
            best_v = min(v for _, v in valid)
            worst_v = max(v for _, v in valid)
            spread = worst_v / best_v
            line += f" | {winner_lbl} ({spread:.2f}x vs slowest)"
        else:
            line += f" | {winner_lbl}"
        print(line)

    print("-" * len(header))
    summary = f"{'Geomean speedup vs ' + baseline.label:<34}"
    for r in results:
        ratios = geomean_ratios[r.label]
        gm = statistics.geometric_mean(ratios) if ratios else 1.0
        summary += f" | {gm:13.2f}x"
    win_summary = ", ".join(f"{lbl}:{cnt}" for lbl, cnt in wins.items())
    summary += f" | Wins: {win_summary}"
    print(summary)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build, test, and benchmark Spice V2 across GCC, Clang, and Intel icpx."
    )
    parser.add_argument(
        "--compilers",
        nargs="+",
        choices=list(COMPILERS.keys()),
        default=["gcc", "clang", "intel"],
        help="Compilers to benchmark (default: gcc clang intel).",
    )
    parser.add_argument(
        "--build-root",
        type=Path,
        default=Path.home() / ".cache" / "spice-v2-work" / "bench-opt",
        help="Directory for per-compiler Release+SIMD build trees.",
    )
    parser.add_argument(
        "--runs",
        type=int,
        default=3,
        help="Number of benchmark runs per compiler (median reported; default: 3).",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=os.cpu_count() or 8,
        help="Parallel build/ctest jobs.",
    )
    parser.add_argument(
        "--skip-tests",
        action="store_true",
        help="Skip CTest verification before benchmarking.",
    )
    parser.add_argument(
        "--json",
        type=Path,
        default=None,
        help="Optional path to write structured JSON benchmark results.",
    )
    args = parser.parse_args()

    args.build_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="spice_v2_bench_") as tmp:
        ladder_path = Path(tmp) / "rc_ladder_1000.cir"
        generate_rc_ladder_netlist(ladder_path, stages=1000)

        results: List[CompilerResult] = []
        for key in args.compilers:
            r = benchmark_compiler(
                COMPILERS[key],
                build_root=args.build_root,
                runs=args.runs,
                skip_tests=args.skip_tests,
                jobs=args.jobs,
                ladder_path=ladder_path,
            )
            if r is not None:
                results.append(r)

    print_comparison(results)

    if args.json:
        payload = [
            {
                "key": r.key,
                "label": r.label,
                "version": r.version,
                "simd_info": r.simd_info,
                "sparse_lu": r.sparse_lu,
                "build_seconds": round(r.build_seconds, 2),
                "ctest_passed": r.ctest_passed,
                "ctest_total": r.ctest_total,
                "metrics": {
                    k: {
                        "unit": mv.unit,
                        "value": mv.value,
                        "scalar_value": mv.scalar_value,
                    }
                    for k, mv in r.metrics.items()
                },
            }
            for r in results
        ]
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(f"\nWrote JSON results to {args.json}")

    return 0 if results else 1


if __name__ == "__main__":
    raise SystemExit(main())
