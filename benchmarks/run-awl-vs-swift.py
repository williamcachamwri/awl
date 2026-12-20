#!/usr/bin/env python3
"""Head-to-head reproducible Awl vs Apple Swift 6.4 benchmark harness.

Compares ONLY equivalent implemented workloads on the same hardware, macOS,
SDK, architecture (arm64), and matching optimization settings.
"""

from __future__ import annotations

import json
import re
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent
AWLC = REPO / "build" / "release" / "compiler" / "driver" / "awlc"
OUT_JSON = ROOT / "results" / "awl-vs-swift-6.4.json"

WARMUPS = 2
SAMPLES = 5


def run_timed(cmd: list[str]) -> dict:
    t0 = time.perf_counter()
    p = subprocess.run(
        ["/usr/bin/time", "-l", *cmd],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=True,
    )
    wall_ms = (time.perf_counter() - t0) * 1000.0
    m = re.search(r"(\d+)\s+maximum resident set size", p.stderr)
    rss = int(m.group(1)) if m else 0
    return {"wall_ms": wall_ms, "rss_mb": rss / (1024 * 1024)}


def measure(cmd: list[str], cleanup_path: Path | None = None) -> dict:
    for _ in range(WARMUPS):
        if cleanup_path and cleanup_path.exists():
            cleanup_path.unlink()
        run_timed(cmd)
    ms = []
    rss = []
    for _ in range(SAMPLES):
        if cleanup_path and cleanup_path.exists():
            cleanup_path.unlink()
        r = run_timed(cmd)
        ms.append(r["wall_ms"])
        rss.append(r["rss_mb"])
    return {
        "median_ms": round(statistics.median(ms), 3),
        "stdev_ms": round(statistics.stdev(ms), 3) if len(ms) > 1 else 0.0,
        "peak_rss_mb": round(statistics.median(rss), 2),
        "samples_ms": [round(x, 3) for x in ms],
    }


def pct_delta(awl_v: float, swift_v: float) -> float:
    if swift_v == 0:
        return 0.0
    return round(((awl_v - swift_v) / swift_v) * 100.0, 1)


def main() -> int:
    assert AWLC.exists(), f"missing release awlc at {AWLC}"
    sdk = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip()
    swift_ver = subprocess.check_output(["swiftc", "--version"], text=True).splitlines()[0]
    awl_ver = subprocess.check_output([str(AWLC), "--version"], text=True).strip()

    report: dict = {
        "environment": {
            "swiftc": swift_ver,
            "awlc": awl_ver,
            "sdk": sdk,
            "warmups": WARMUPS,
            "samples": SAMPLES,
        },
        "comparisons": {},
    }

    with tempfile.TemporaryDirectory(prefix="awl_vs_swift_") as td:
        tmp = Path(td)

        # 1. Empty typecheck startup
        empty_sw = tmp / "empty.swift"
        empty_awl = tmp / "empty.awl"
        empty_sw.write_text("", encoding="utf-8")
        empty_awl.write_text("", encoding="utf-8")
        sw_start = measure(["swiftc", "-typecheck", "-sdk", sdk, str(empty_sw)])
        awl_start = measure([str(AWLC), "--typecheck", str(empty_awl)])
        report["comparisons"]["empty_typecheck_startup"] = {
            "swift": sw_start,
            "awl": awl_start,
            "compile_time_delta_pct": pct_delta(awl_start["median_ms"], sw_start["median_ms"]),
            "rss_delta_pct": pct_delta(awl_start["peak_rss_mb"], sw_start["peak_rss_mb"]),
        }

        # 2. Equivalent compiled + executed workloads
        pairs = [
            ("01_minimal", "01_minimal.swift", "01_minimal.awl", ["-parse-as-library"], []),
            ("02_arith_loop", "02_arith_loop.swift", "02_arith_loop.awl", [], []),
            ("05_arc_objects", "05_arc_objects.swift", "05_arc_objects.awl", [], []),
            ("07_appkit_minimal", "07_appkit_minimal.swift", "07_appkit_minimal.awl", [], ["--objc", "-framework", "AppKit"]),
        ]
        for key, sw_name, awl_name, sw_extra, awl_extra in pairs:
            sw_src = ROOT / "swift-baseline" / sw_name
            awl_src = ROOT / "awl-equivalent" / awl_name
            for mode_label, sw_opt, awl_opt in [("debug", "-Onone", "-O0"), ("release", "-O", "-O2")]:
                sw_bin = tmp / f"{key}_sw_{mode_label}"
                awl_bin = tmp / f"{key}_awl_{mode_label}"
                sw_c = measure(["swiftc", sw_opt, "-sdk", sdk, *sw_extra, str(sw_src), "-o", str(sw_bin)], sw_bin)
                awl_c = measure([str(AWLC), awl_opt, "--sdk", sdk, *awl_extra, str(awl_src), "-o", str(awl_bin)], awl_bin)
                sw_r = measure([str(sw_bin)])
                awl_r = measure([str(awl_bin)])
                sw_sz = sw_bin.stat().st_size
                awl_sz = awl_bin.stat().st_size
                report["comparisons"][f"{key}_{mode_label}"] = {
                    "swift": {"compile": sw_c, "runtime": sw_r, "binary_size_bytes": sw_sz},
                    "awl": {"compile": awl_c, "runtime": awl_r, "binary_size_bytes": awl_sz},
                    "compile_time_delta_pct": pct_delta(awl_c["median_ms"], sw_c["median_ms"]),
                    "compile_rss_delta_pct": pct_delta(awl_c["peak_rss_mb"], sw_c["peak_rss_mb"]),
                    "runtime_delta_pct": pct_delta(awl_r["median_ms"], sw_r["median_ms"]),
                    "binary_size_delta_pct": pct_delta(awl_sz, sw_sz),
                }

        # 3. Typecheck expression chain N=16 (Swift overloaded + vs Awl local checked +)
        sw_chain = tmp / "chain16.swift"
        sw_chain.write_text(
            "struct Vec { var x: Double; var y: Double }\n"
            "func + (a: Vec, b: Vec) -> Vec { Vec(x: a.x + b.x, y: a.y + b.y) }\n"
            "func + (a: Vec, b: Double) -> Vec { Vec(x: a.x + b, y: a.y + b) }\n"
            "func + (a: Double, b: Vec) -> Vec { Vec(x: a + b.x, y: a + b.y) }\n"
            "func + (a: Vec, b: Int) -> Vec { Vec(x: a.x + Double(b), y: a.y + Double(b)) }\n"
            "func + (a: Int, b: Vec) -> Vec { Vec(x: Double(a) + b.x, y: Double(a) + b.y) }\n"
            "let v: Vec = Vec(x: 1, y: 2) + " + " + ".join("1" for _ in range(16)) + "\n",
            encoding="utf-8",
        )
        awl_chain = tmp / "chain16.awl"
        awl_chain.write_text(
            "func chain(x: Int) -> Int { return x + " + " + ".join("1" for _ in range(16)) + " }\n",
            encoding="utf-8",
        )
        sw_ch = measure(["swiftc", "-typecheck", "-sdk", sdk, str(sw_chain)])
        awl_ch = measure([str(AWLC), "--typecheck", str(awl_chain)])
        report["comparisons"]["typecheck_16term_chain_note_not_identical_overloads"] = {
            "note": "Swift workload exercises custom overloaded '+' disjunctions; Awl disallows ambiguous ad-hoc operator overloads by design",
            "swift": sw_ch,
            "awl": awl_ch,
            "compile_time_delta_pct": pct_delta(awl_ch["median_ms"], sw_ch["median_ms"]),
        }

    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    OUT_JSON.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_JSON}")
    for name, c in report["comparisons"].items():
        if "compile" in c.get("awl", {}):
            print(
                f"{name:28s} compile: Awl {c['awl']['compile']['median_ms']:6.1f}ms vs Swift {c['swift']['compile']['median_ms']:6.1f}ms ({c['compile_time_delta_pct']:+5.1f}%) | "
                f"RSS: {c['awl']['compile']['peak_rss_mb']:5.1f} vs {c['swift']['compile']['peak_rss_mb']:5.1f}MB ({c['compile_rss_delta_pct']:+5.1f}%) | "
                f"run: {c['awl']['runtime']['median_ms']:5.2f} vs {c['swift']['runtime']['median_ms']:5.2f}ms ({c['runtime_delta_pct']:+5.1f}%) | "
                f"size: {c['awl']['binary_size_bytes']} vs {c['swift']['binary_size_bytes']}B"
            )
        else:
            print(
                f"{name:28s} Awl {c['awl']['median_ms']:6.1f}ms ({c['awl']['peak_rss_mb']}MB) vs "
                f"Swift {c['swift']['median_ms']:6.1f}ms ({c['swift']['peak_rss_mb']}MB) ({c['compile_time_delta_pct']:+5.1f}%)"
            )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
