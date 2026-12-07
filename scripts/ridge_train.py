"""Temporal evaluation: last-value vs EWMA+trend vs Ridge."""
import numpy as np
import pandas as pd

CSV = "Experiment_Results/UDP_Burst/H3_labeled_data.csv"

CAPACITY = 1000.0
K = 5
ALPHA = 0.5
LAMBDA = 1.0
THR = 0.8
TRAIN_END = 40.0

df = pd.read_csv(CSV)

required = ["time_seconds", "queue_mean"]
if not all(c in df.columns for c in required):
    raise ValueError("Required columns are missing.")

if df[required].isna().any().any():
    raise ValueError("Missing timestamp or queue values. Fix data before training.")

times = df["time_seconds"].to_numpy()
queue = df["queue_mean"].to_numpy() / CAPACITY

if not np.all(np.diff(times) > 0):
    raise ValueError("Timestamps must be strictly increasing.")

steps = np.diff(times)
if not np.allclose(steps, 0.1, atol=1e-8):
    raise ValueError("Expected a regular 0.1-second time interval.")

# Each sample uses the previous K observations to predict the next one.
X = np.array([
    queue[t-K:t][::-1]
    for t in range(K, len(queue))
])
y = queue[K:]
target_times = times[K:]

train_mask = target_times < TRAIN_END
test_mask = target_times >= TRAIN_END

Xtr, ytr = X[train_mask], y[train_mask]
Xte, yte = X[test_mask], y[test_mask]

if len(Xtr) == 0 or len(Xte) == 0:
    raise ValueError("Training or testing set is empty.")

# Ridge regression; bias term is not regularized.
Xb = np.hstack([Xtr, np.ones((len(Xtr), 1))])
R = LAMBDA * np.eye(K + 1)
R[-1, -1] = 0
w = np.linalg.solve(Xb.T @ Xb + R, Xb.T @ ytr)

def ridge(F):
    return np.clip(F @ w[:K] + w[K], 0, 1)

def last(F):
    return F[:, 0]

def ewma_trend(F, h=1):
    predictions = []
    for row in F:
        values = row[::-1]
        estimate = previous = values[0]
        for value in values[1:]:
            previous, estimate = estimate, (
                ALPHA * value + (1 - ALPHA) * estimate
            )
        predictions.append(np.clip(
            estimate + h * (estimate - previous), 0, 1
        ))
    return np.array(predictions)

print(f"Training target times: {target_times[train_mask][0]:.1f}s to "
      f"{target_times[train_mask][-1]:.1f}s")
print(f"Testing target times:  {target_times[test_mask][0]:.1f}s to "
      f"{target_times[test_mask][-1]:.1f}s")
print(f"Train samples: {len(ytr)}")
print(f"Test samples: {len(yte)}")
print(f"Congested test steps: {int((yte >= THR).sum())}")

print(f"\n{'Model':<14}{'MAE':>9}{'RMSE':>9}{'Precision':>12}{'Recall':>9}")

for name, prediction in [
    ("Last-value", last(Xte)),
    ("EWMA+trend", ewma_trend(Xte)),
    ("Ridge", ridge(Xte))
]:
    mae = np.mean(np.abs(prediction - yte))
    rmse = np.sqrt(np.mean((prediction - yte) ** 2))

    actual = yte >= THR
    predicted = prediction >= THR

    tp = np.sum(predicted & actual)
    fp = np.sum(predicted & ~actual)
    fn = np.sum(~predicted & actual)

    precision = tp / (tp + fp) if tp + fp else float("nan")
    recall = tp / (tp + fn) if tp + fn else float("nan")

    print(f"{name:<14}{mae:9.4f}{rmse:9.4f}"
          f"{precision:12.2f}{recall:9.2f}")

print("\nRidge coefficients:")
print("ridgeCoefficients =",
      '"' + " ".join(f"{v:.6f}" for v in w) + '"')
