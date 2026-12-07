"""Member 3 analysis: before/after table + adaptation time + plots.
Run from the project root after running M3Static / M3Reactive / M3Ewma / M3Ridge:
    python scripts/analyze_results.py
Needs numpy, pandas, matplotlib."""
import argparse, math, os, shlex
import numpy as np, pandas as pd
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt

def read_sca(path):
    out = {}
    with open(path, errors="ignore") as f:
        for line in f:
            if line.startswith("scalar "):
                p = shlex.split(line)
                try: out[(p[1], p[2])] = float(p[3])
                except (IndexError, ValueError): pass
    return out

def read_vec(path, wanted):
    """wanted: set of (module, vectorName). Returns {(module,name): DataFrame(t,v)}"""
    ids, cols, data = {}, {}, {}
    with open(path, errors="ignore") as f:
        for line in f:
            if line.startswith("vector "):
                p = shlex.split(line)
                if (p[2], p[3]) in wanted:
                    ids[p[1]] = (p[2], p[3]); cols[p[1]] = p[4] if len(p) > 4 else "TV"; data[p[1]] = []
            elif line[:1].isdigit():
                p = line.split()
                if p[0] in ids:
                    c = cols[p[0]]; d = p[1:]
                    t, v = (float(d[c.index("T")]), float(d[c.index("V")]))
                    data[p[0]].append((t, v))
    return {ids[i]: pd.DataFrame(rows, columns=["t", "v"]) for i, rows in data.items()}

def adaptation_time(delay, spike, burst_end, bin_s=0.25, hold_s=2.0):
    """Time from spike start until delay is back near its pre-spike level and stays there hold_s seconds."""
    pre = delay[(delay.t >= spike - 5) & (delay.t < spike)].v
    if pre.empty: return math.nan, "no pre-spike data"
    base = pre.mean(); thr = max(1.5 * base, base + 0.002)
    edges = np.arange(spike, delay.t.max() + bin_s, bin_s)
    means = delay.groupby(pd.cut(delay.t, edges, right=False), observed=False).v.mean().to_numpy()
    need = int(hold_s / bin_s)
    for i in range(len(means) - need):
        w = means[i:i + need]
        if np.all(~np.isnan(w)) and np.all(w <= thr):
            t_stable = edges[i]
            note = "stabilised during burst" if t_stable < burst_end else "recovered only after burst ended"
            return t_stable - spike, note
    return math.nan, "never stabilised"

def first_after(df, t0, pred=lambda v: True):
    s = df[(df.t >= t0) & df.v.map(pred)]
    return float(s.t.iloc[0]) if len(s) else math.nan

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--results", default="simulations/results")
    ap.add_argument("--configs", nargs="+", default=["M3Static", "M3Reactive", "M3Ewma", "M3Ridge"])
    ap.add_argument("--bursts", nargs="+", default=["20:30", "50:60"], help="start:end seconds")
    ap.add_argument("--traffic", default="2:95", help="foreground start:stop")
    ap.add_argument("--out", default="Experiment_Results/Member3")
    a = ap.parse_args(); os.makedirs(a.out, exist_ok=True)
    bursts = [tuple(map(float, b.split(":"))) for b in a.bursts]
    t0, t1 = map(float, a.traffic.split(":"))
    H1, H2, Q = "AdaptiveNetwork.H1.app[0]", "AdaptiveNetwork.H2.app[0]", "AdaptiveNetwork.R3.eth[1].queue"
    C = "AdaptiveNetwork.controller"
    rows, delays = [], {}
    for cfg in a.configs:
        base = os.path.join(a.results, f"{cfg}")
        if not (os.path.exists(base + ".sca") and os.path.exists(base + ".vec")):
            print("skip", cfg, "(no result files)"); continue
        sc = read_sca(base + ".sca")
        sent, rcvd = sc.get((H1, "packetSent:count"), math.nan), sc.get((H2, "packetReceived:count"), math.nan)
        vec = read_vec(base + ".vec", {(H2, "endToEndDelay:vector"), (C, "routeChange"), (C, "congestionOnset")})
        d = vec.get((H2, "endToEndDelay:vector"), pd.DataFrame(columns=["t", "v"])); delays[cfg] = d
        row = {"scheme": cfg, "sent": sent, "received": rcvd, "lost": sent - rcvd,
               "PDR_%": 100 * rcvd / sent, "avg_latency_ms": 1000 * d.v.mean(),
               "p95_latency_ms": 1000 * d.v.quantile(0.95), "throughput_Mbps": rcvd * 1000 * 8 / (t1 - t0) / 1e6,
               "R3->R5 queue max (pkts)": sc.get((Q, "queueLength:max"), math.nan),
               "R3->R5 queue time-avg (pkts)": sc.get((Q, "queueLength:timeavg"), math.nan),
               "route_changes": sc.get((C, "numRouteChanges"), 0)}
        rc = vec.get((C, "routeChange"), pd.DataFrame(columns=["t", "v"]))
        on = vec.get((C, "congestionOnset"), pd.DataFrame(columns=["t", "v"]))
        for i, (s, e) in enumerate(bursts, 1):
            onset = first_after(on, s - 0.5, lambda v: v == 1)
            switch = first_after(rc, s - 0.5)
            ad, note = adaptation_time(d, s, e) if len(d) else (math.nan, "no delay data")
            row[f"burst{i}_onset_s"] = onset; row[f"burst{i}_switch_s"] = switch
            row[f"burst{i}_detect_delay_s"] = onset - s
            row[f"burst{i}_reaction_s"] = switch - onset
            row[f"burst{i}_adaptation_s"] = ad; row[f"burst{i}_note"] = note
        rows.append(row)
    if not rows: print("No results found."); return
    df = pd.DataFrame(rows); df.to_csv(os.path.join(a.out, "member3_summary.csv"), index=False)
    pd.set_option("display.width", 250, "display.max_columns", 50)
    print(df.T.to_string())

    fig, ax = plt.subplots(figsize=(10, 4))
    for cfg, d in delays.items():
        if len(d): ax.plot(d.t, 1000 * d.v.rolling(200, min_periods=1).mean(), label=cfg, lw=1)
    for s, e in bursts: ax.axvspan(s, e, color="grey", alpha=0.15)
    ax.set(xlabel="time (s)", ylabel="end-to-end delay H1->H2 (ms, rolling mean)", title="Delay around traffic spikes (grey = burst)")
    ax.legend(); fig.tight_layout(); fig.savefig(os.path.join(a.out, "delay_vs_time.png"), dpi=150)
    fig, axs = plt.subplots(1, 3, figsize=(12, 3.5))
    for ax, col, ttl in zip(axs, ["avg_latency_ms", "PDR_%", "burst1_adaptation_s"],
                            ["Average latency (ms)", "Packet delivery ratio (%)", "Adaptation time, burst 1 (s)"]):
        ax.bar(df.scheme, df[col].fillna(0)); ax.set_title(ttl); ax.tick_params(axis="x", rotation=30)
    fig.tight_layout(); fig.savefig(os.path.join(a.out, "comparison_bars.png"), dpi=150)
    print("\nSaved CSV and plots to", a.out)

if __name__ == "__main__":
    main()
