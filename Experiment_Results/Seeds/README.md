# Five-seed experiment evidence

This directory contains the committed results for five independent runs of each routing mode:

- `per_run.csv`: per-run metrics (20 rows: 5 seeds × 4 modes)
- `summary_mean_std.csv`: mean and sample standard deviation across the five runs
- `comparison_mean_std.png`: generated comparison plot

The analysis script is `scripts/analyze_seeds.py`. Run it from the repository root after the corresponding OMNeT++ result files are available:

```bash
python scripts/analyze_seeds.py
```

## Results (mean ± sample standard deviation)

| Metric | Static | Reactive | EWMA | Ridge |
|---|---:|---:|---:|---:|
| Packet delivery ratio (%) | 81.512 ± 0.032 | 100.000 ± 0.000 | 100.000 ± 0.000 | 100.000 ± 0.000 |
| Average end-to-end latency (ms) | 22.856 ± 0.003 | 21.181 ± 0.001 | 21.181 ± 0.001 | 21.183 ± 0.001 |
| 95th-percentile delay (ms) | 21.020 ± 0.000 | 21.698 ± 0.000 | 21.698 ± 0.000 | 21.698 ± 0.000 |
| Jitter (ms) | 0.014 ± 0.000 | 0.012 ± 0.000 | 0.012 ± 0.000 | 0.012 ± 0.000 |
| Throughput (Mbps) | 4.346 ± 0.001 | 5.331 ± 0.002 | 5.331 ± 0.002 | 5.331 ± 0.002 |
| R3→R5 maximum queue (packets) | 1000.0 ± 0.0 | 203.6 ± 0.894 | 203.6 ± 0.894 | 203.6 ± 0.894 |
| Route changes | 0.0 ± 0.0 | 4.0 ± 0.0 | 4.0 ± 0.0 | 4.0 ± 0.0 |

Each mode has five runs. Adaptive routing achieved 100% packet delivery in these runs, compared with approximately 81.5% for static routing. The three adaptive modes produced effectively the same results; these experiments do not demonstrate that EWMA or Ridge is superior to reactive routing. Ridge should be described as an experimental prediction mode, not as a proven improvement.

## Ridge feature-window correction

The Ridge training script forms each feature row as the five previous observations in newest-first order, `[q(t-1), q(t-2), ..., q(t-5)]`, to predict `q(t)`. The runtime controller was updated so it now builds the Ridge prediction from the five stored previous observations before inserting the current queue sample. During the initial warm-up period, before five prior observations exist, it uses the current measured occupancy as a fallback.

This aligns the runtime feature-window timing and ordering with the training script. The existing five-seed CSVs and plot were generated before this source correction; they have not been regenerated after the correction. Therefore, do not present these existing Ridge metrics as validation of the corrected Ridge implementation.

## Evidence and reproducibility notes

- The raw `.sca` and `.vec` simulation outputs are excluded by repository `.gitignore` rules. Their absence from the repository does not establish that runs were not performed.
- A route-installation runtime log was not found among the files available for this repository update. Do not claim that such a log is committed unless it is separately recovered and added.
- The five-seed summary describes the committed recorded experiment data. It is not a claim that the corrected Ridge source was rerun.
