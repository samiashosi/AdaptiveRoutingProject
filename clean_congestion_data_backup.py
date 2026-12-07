
import csv
import math

input_file = "Experiment_Results/UDP_Burst/H3_congestion_data.csv"
output_file = "Experiment_Results/UDP_Burst/H3_cleaned_data.csv"

interval = 0.1
total_time = 100.0

queue_data = []
delay_groups = {}
throughput_groups = {}

print("Reading original data...")

with open(input_file, "r") as file:
    reader = csv.DictReader(file)

    for row in reader:
        time = float(row["time_seconds"])

        if row["queue_length_packets"]:
            queue_data.append((
                time,
                float(row["queue_length_packets"])
            ))

        if row["queueing_delay_seconds"]:
            key = round(time / interval)
            delay_groups.setdefault(key, []).append(
                float(row["queueing_delay_seconds"])
            )

        if row["throughput_bps"]:
            key = round(time / interval)
            throughput_groups.setdefault(key, []).append(
                float(row["throughput_bps"])
            )

queue_data.sort()

print("Processing 100 ms intervals...")

with open(output_file, "w", newline="") as file:
    writer = csv.writer(file)

    writer.writerow([
        "time_seconds",
        "queue_mean",
        "queue_max",
        "delay_mean_seconds",
        "delay_max_seconds",
        "throughput_mean_bps"
    ])

    queue_index = 0
    current_queue = None

    for i in range(1001):
        start = round(i * interval, 1)
        end = min(start + interval, total_time)

        while (queue_index < len(queue_data)
               and queue_data[queue_index][0] <= start):
            current_queue = queue_data[queue_index][1]
            queue_index += 1

        queue_sum = 0.0
        queue_max = None
        covered_time = 0.0
        position = start
        index = queue_index

        value = current_queue

        while index < len(queue_data):
            event_time, event_value = queue_data[index]

            if event_time >= end:
                break

            if event_time > position and value is not None:
                duration = event_time - position
                queue_sum += value * duration
                covered_time += duration
                queue_max = value if queue_max is None else max(
                    queue_max, value
                )

            position = max(position, event_time)
            value = event_value
            index += 1

        if position < end and value is not None:
            duration = end - position
            queue_sum += value * duration
            covered_time += duration
            queue_max = value if queue_max is None else max(
                queue_max, value
            )

        queue_index = index
        current_queue = value

        queue_mean = (
            queue_sum / covered_time if covered_time > 0 else ""
        )

        if queue_max is None and current_queue is not None:
            queue_max = current_queue

        delay = delay_groups.get(i, [])
        throughput = throughput_groups.get(i, [])

        writer.writerow([
            start,
            queue_mean,
            queue_max if queue_max is not None else "",
            sum(delay) / len(delay) if delay else "",
            max(delay) if delay else "",
            sum(throughput) / len(throughput) if throughput else ""
        ])

print("\nCleaning completed!")
print("Intervals generated: 1001")
print("Output file:", output_file)
