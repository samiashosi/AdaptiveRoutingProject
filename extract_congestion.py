
import csv
import os

input_file = "Experiment_Results/UDP_Burst/UDPBurstTest-#0.vec"
output_file = "Experiment_Results/UDP_Burst/H3_congestion_data.csv"

wanted_vectors = {
    ("AdaptiveNetwork.H3.eth[0].queue", "queueLength:vector"): "queue_length",
    ("AdaptiveNetwork.H3.eth[0].queue", "queueingTime:vector"): "queueing_delay",
    ("AdaptiveNetwork.H3.eth[0].mac", "throughput:vector"): "throughput"
}

vector_ids = {}

data = {
    "queue_length": [],
    "queueing_delay": [],
    "throughput": []
}

if not os.path.exists(input_file):
    print("ERROR: Input file not found:", input_file)
    raise SystemExit

print("Reading simulation data...")

with open(input_file, "r") as file:

    for line in file:

        parts = line.split()

        # Vector declaration
        if len(parts) >= 4 and parts[0] == "vector":

            vector_id = parts[1]
            module = parts[2]
            name = parts[3]

            key = (module, name)

            if key in wanted_vectors:

                column = wanted_vectors[key]
                vector_ids[vector_id] = column

                print("Found:", column, "Vector ID:", vector_id)

        # Vector data: vector ID, event number, time, value
        elif len(parts) >= 4 and parts[0] in vector_ids:

            vector_id = parts[0]
            time = float(parts[2])
            value = float(parts[3])

            column = vector_ids[vector_id]

            data[column].append((time, value))

# Create a dictionary indexed by timestamps
queue_data = dict(data["queue_length"])
delay_data = dict(data["queueing_delay"])
throughput_data = dict(data["throughput"])

all_times = sorted(
    set(queue_data) | set(delay_data) | set(throughput_data)
)

# Write CSV
with open(output_file, "w", newline="") as file:

    writer = csv.writer(file)

    writer.writerow([
        "time_seconds",
        "queue_length_packets",
        "queueing_delay_seconds",
        "throughput_bps"
    ])

    for time in all_times:

        writer.writerow([
            time,
            queue_data.get(time, ""),
            delay_data.get(time, ""),
            throughput_data.get(time, "")
        ])

print("\nExtraction completed!")
print("----------------------------")
print("Vectors found:", len(vector_ids))
print("Queue length records:", len(data["queue_length"]))
print("Queueing delay records:", len(data["queueing_delay"]))
print("Throughput records:", len(data["throughput"]))
print("Total timestamps:", len(all_times))
print("Output file:", output_file)
print("----------------------------")
