"""Offline Ridge Regression vs EWMA vs last-value on Member 2's H3 queue data.
Usage (from project root):  python scripts/ridge_train.py
Predicts normalized queue occupancy (queue_mean / capacity) one 0.1 s step ahead.
Prints MAE/RMSE and congestion-detection precision/recall, and the coefficient
string to paste into omnetpp.ini (*.controller.ridgeCoefficients)."""
import numpy as np, pandas as pd

CSV = "Experiment_Results/UDP_Burst/H3_labeled_data.csv"
CAPACITY, K, ALPHA, LAMBDA, THR = 1000.0, 5, 0.5, 1.0, 0.8

x = pd.read_csv(CSV)["queue_mean"].fillna(0).to_numpy() / CAPACITY
# supervised set: features = last K values (newest first), target = next value
X = np.array([x[t - K + 1:t + 1][::-1] for t in range(K - 1, len(x) - 1)])
y = x[K:]
split = int(40 / 0.1) - K                       # train: 0-40 s (burst 1), test: 40-100 s (burst 2)
Xtr, ytr, Xte, yte = X[:split], y[:split], X[split:], y[split:]

Xb = np.hstack([Xtr, np.ones((len(Xtr), 1))])  # bias column (not regularized)
R = LAMBDA * np.eye(K + 1); R[-1, -1] = 0
w = np.linalg.solve(Xb.T @ Xb + R, Xb.T @ ytr)

def ridge(F): return np.clip(F @ w[:K] + w[K], 0, 1)
def last(F):  return F[:, 0]
def ewma_trend(F, h=1):                         # same rule as the C++ controller
    out = []
    for row in F:
        s = row[::-1]; e = prev = s[0]
        for v in s[1:]:
            prev, e = e, ALPHA * v + (1 - ALPHA) * e
        out.append(np.clip(e + h * (e - prev), 0, 1))
    return np.array(out)

print(f"train={len(ytr)} test={len(yte)} (test contains {int((yte>=THR).sum())} congested steps)")
print(f"{'model':<14}{'MAE':>8}{'RMSE':>8}{'prec':>7}{'recall':>8}")
for name, p in [("last-value", last(Xte)), ("EWMA+trend", ewma_trend(Xte)), ("Ridge", ridge(Xte))]:
    mae = np.mean(abs(p - yte)); rmse = np.sqrt(np.mean((p - yte) ** 2))
    tp = ((p >= THR) & (yte >= THR)).sum(); fp = ((p >= THR) & (yte < THR)).sum(); fn = ((p < THR) & (yte >= THR)).sum()
    pr = tp / (tp + fp) if tp + fp else float("nan"); rc = tp / (tp + fn) if tp + fn else float("nan")
    print(f"{name:<14}{mae:8.4f}{rmse:8.4f}{pr:7.2f}{rc:8.2f}")
print("\nridgeCoefficients =", '"' + " ".join(f"{v:.6f}" for v in w) + '"  (lag0 newest ... lag%d, bias)' % (K - 1))
