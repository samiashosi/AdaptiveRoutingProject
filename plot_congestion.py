
import csv
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

input_file = "Experiment_Results/UDP_Burst/H3_labeled_data.csv"
output_folder = "Experiment_Results/UDP_Burst/"

time = []
queue = []
delay = []
throughput = []
labels = []

with open(input_file, "r") as file:
    reader = csv.DictReader(file)

    for row in reader:
        time.append(float(row["time_seconds"]))

        queue.append(
            float(row["queue_mean"]) if row["queue_mean"] else None
        )

        delay.append(
            float(row["delay_mean_seconds"]) * 1000
            if row["delay_mean_seconds"] else None
        )

        throughput.append(
            float(row["throughput_mean_bps"]) / 1000000
            if row["throughput_mean_bps"] else None
        )

        labels.append(
            int(row["congestion_label"])
            if row["congestion_label"] else None
        )


def plot_metric(values, title, ylabel, filename):
    plt.figure(figsize=(12, 5))

    plt.plot(time, values, label=ylabel, linewidth=1.2)

    plt.axvspan(20, 30, alpha=0.15, color="red",
                label="First UDP burst")

    plt.axvspan(50, 60, alpha=0.15, color="orange",
                label="Second UDP burst")

    plt.xlabel("Simulation Time (seconds)")
    plt.ylabel(ylabel)
    plt.title(title)
    plt.grid(True)
    plt.legend()
    plt.tight_layout()

    plt.savefig(output_folder + filename, dpi=300)
    


plot_metric(
    queue,
    "Queue Length vs Simulation Time",
    "Average Queue Length (packets)",
    "queue_length.png"
)

plot_metric(
    delay,
    "Queueing Delay vs Simulation Time",
    "Average Queueing Delay (ms)",
    "queueing_delay.png"
)

plot_metric(
    throughput,
    "Throughput vs Simulation Time",
    "Throughput (Mbps)",
    "throughput.png"
)


# Congestion label graph

plt.figure(figsize=(12, 4))

plt.step(time, labels, where="post", linewidth=1.2)

plt.axvspan(20, 30, alpha=0.15, color="red")
plt.axvspan(50, 60, alpha=0.15, color="orange")

plt.xlabel("Simulation Time (seconds)")
plt.ylabel("Congestion Label")
plt.title("Congestion Classification vs Simulation Time")
plt.yticks([0, 1], ["Normal", "Congested"])
plt.grid(True)
plt.tight_layout()

plt.savefig(output_folder + "congestion_labels.png", dpi=300)


print("All graphs generated successfully!")
print("Saved in:", output_folder)
