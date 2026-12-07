
import csv

input_file = "Experiment_Results/UDP_Burst/H3_cleaned_data.csv"
output_file = "Experiment_Results/UDP_Burst/H3_labeled_data.csv"

threshold = 800

with open(input_file, "r") as infile:
    reader = csv.DictReader(infile)
    rows = list(reader)

with open(output_file, "w", newline="") as outfile:
    fieldnames = reader.fieldnames + ["congestion_label"]
    writer = csv.DictWriter(outfile, fieldnames=fieldnames)

    writer.writeheader()

    normal_count = 0
    congested_count = 0

    for row in rows:
        queue_value = row["queue_mean"]

        if queue_value == "":
            row["congestion_label"] = ""
        elif float(queue_value) >= threshold:
            row["congestion_label"] = 1
            congested_count += 1
        else:
            row["congestion_label"] = 0
            normal_count += 1

        writer.writerow(row)

print("Congestion labeling completed!")
print("Normal intervals:", normal_count)
print("Congested intervals:", congested_count)
print("Output file:", output_file)
