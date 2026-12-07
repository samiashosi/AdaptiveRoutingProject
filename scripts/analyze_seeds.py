"""Multi-seed analysis: mean +/- std over repeated runs, with jitter.

Put this file in the project's scripts/ folder (next to analyze_results.py) and run from the
project root after running SeedStatic / SeedReactive / SeedEwma / SeedRidge with -r 0..4:

    python scripts/analyze_seeds.py

Needs numpy, pandas, matplotlib. Reuses read_sca / read_vec / first_after from analyze_results.py.
"""
import argparse, math, os
import numpy as np, pandas as pd
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt

from analyze_results import read_sca, read_vec, first_after

H1, H2 = "AdaptiveNetwork.H1.app[0]", "AdaptiveNetwork.H2.app[0]"
Q = "AdaptiveNetwork.R3.eth[1].queue"
C = "AdaptiveNetwork.controller"


def one_run(base, bursts, t0, t1):
    sc = read_sca(base + ".sca")
    sent = sc.get((H1, "packetSent:count"), math.nan)
    rcvd = sc.get((H2, "packetReceived:count"), math.nan)
    vec = read_vec(base + ".vec", {(H2, "endToEndDelay:vector"), (C, "routeChange")})
    d = vec.get((H2, "endToEndDelay:vector"), pd.DataFrame(columns=["t", "v"]))
    rc = vec.get((C, "routeChange"), pd.DataFrame(columns=["t", "v"]))
    row = {
        "sent": sent, "received": rcvd, "lost": sent - rcvd,
        "PDR_%": 100 * rcvd / sent,
        "avg_latency_ms": 1000 * d.v.mean(),
        "p95_latency_ms": 1000 * d.v.quantile(0.95),
        # jitter = mean absolute difference between consecutive packet delays
        "jitter_ms": 1000 * d.v.diff().abs().mean(),
        "throughput_Mbps": rcvd * 1000 * 8 / (t1 - t0) / 1e6,
        "R3->R5 queue max (pkts)": sc.get((Q, "queueLength:max"), math.nan),
        "route_changes": sc.get((C, "numRouteChanges"), 0),
    }
    for i, (s, e) in enumerate(bursts, 1):
        row[f"burst{i}_switch_after_start_s"] = first_after(rc, s - 0.5) - s
    return row


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--results", default="simulations/results")
    ap.add_argument("--configs", nargs="+", default=["SeedStatic", "SeedReactive", "SeedEwma", "SeedRidge"])
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--bursts", nargs="+", default=["20:30", "50:60"])
    ap.add_argument("--traffic", default="2:95")
    ap.add_argument("--out", default="Experiment_Results/Seeds")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    bursts = [tuple(map(float, b.split(":"))) for b in a.bursts]
    t0, t1 = map(float, a.traffic.split(":"))

    per_run = []
    for cfg in a.configs:
        for r in range(a.runs):
            base = os.path.join(a.results, f"{cfg}-{r}")
            if not (os.path.exists(base + ".sca") and os.path.exists(base + ".vec")):
                print("skip", cfg, "run", r, "(no result files)")
                continue
            row = one_run(base, bursts, t0, t1)
            row.update(scheme=cfg, run=r)
            per_run.append(row)
    if not per_run:
        print("No results found. Check --results and the file names (e.g. SeedStatic-0.sca).")
        return

    df = pd.DataFrame(per_run)
    df.to_csv(os.path.join(a.out, "per_run.csv"), index=False)

    metrics = [c for c in df.columns if c not in ("scheme", "run")]
    order = [c for c in a.configs if c in set(df.scheme)]
    g = df.groupby("scheme")[metrics]
    mean, std = g.mean().loc[order], g.std(ddof=1).loc[order]
    n = df.groupby("scheme").size().loc[order]

    summary = pd.DataFrame(index=order)
    summary["runs"] = n
    for m in metrics:
        summary[m] = [f"{mean.loc[s, m]:.3f} +/- {0 if np.isnan(std.loc[s, m]) else std.loc[s, m]:.3f}" for s in order]
    summary.to_csv(os.path.join(a.out, "summary_mean_std.csv"))
    pd.set_option("display.width", 250, "display.max_columns", 50)
    print(summary.T.to_string())

    fig, axs = plt.subplots(1, 4, figsize=(15, 3.6))
    for ax, col, ttl in zip(axs, ["avg_latency_ms", "PDR_%", "jitter_ms", "route_changes"],
                            ["Average latency (ms)", "Packet delivery ratio (%)", "Jitter (ms)", "Route changes"]):
        ax.bar(order, mean.loc[order, col], yerr=std.loc[order, col].fillna(0), capsize=4)
        ax.set_title(ttl); ax.tick_params(axis="x", rotation=30)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "comparison_mean_std.png"), dpi=150)
    print("\nSaved per_run.csv, summary_mean_std.csv and comparison_mean_std.png to", a.out)


if __name__ == "__main__":
    main()