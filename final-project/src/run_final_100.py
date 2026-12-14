import subprocess
import csv
import random
import numpy as np
import matplotlib.pyplot as plt
from concurrent.futures import ThreadPoolExecutor

NS3_BIN = "./ns3"
N_REPEATS = 100
MODES = ["static", "aedca"]
FIG9_STAS = [1, 2, 4, 6, 8, 10, 12, 14, 16]
FIG8_LOADS = [3.0, 6.0, 9.0, 15.0, 30.0]

# Génération de 100 seeds aléatoires reproductibles (journalisés dans le CSV)
rng = random.Random(20261215)
RANDOM_SEEDS = [rng.randint(1, 10**8) for _ in range(N_REPEATS)]

def run_sim(args):
    cmd = [NS3_BIN, "run", "--no-build", f"final-80211e-aedca {args}"]
    out = subprocess.check_output(cmd, text=True).strip().splitlines()[-1]
    parts = out.split(",")
    return parts[:3] + [int(parts[3]), int(parts[4])] + [float(v) for v in parts[5:]]

subprocess.check_call([NS3_BIN, "build", "final-80211e-aedca"])

tasks = []
for mode in MODES:
    for n in FIG9_STAS:
        for idx, s in enumerate(RANDOM_SEEDS, start=1):
            tasks.append(f"--scenario=fig9 --mode={mode} --nStas={n} --seed={s} --run={idx}")
    for load in FIG8_LOADS:
        for idx, s in enumerate(RANDOM_SEEDS, start=1):
            tasks.append(f"--scenario=fig8 --mode={mode} --offeredPerAcMbps={load} --seed={s} --run={idx}")

print(f"Running {len(tasks)} total simulations (100 random-seed repeats per configuration)...")

rows = []
with ThreadPoolExecutor(max_workers=6) as ex:
    for count, res in enumerate(ex.map(run_sim, tasks), start=1):
        rows.append(res)
        if count % 200 == 0 or count == len(tasks):
            print(f"Completed {count}/{len(tasks)} runs")

header = [
    "scenario", "mode", "x", "seed", "run",
    "thr_VO", "thr_VI", "thr_BE", "thr_BK",
    "del_VO", "del_VI", "del_BE", "del_BK",
    "loss_VO", "loss_VI", "loss_BE", "loss_BK"
]
with open("results_final_100.csv", "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(header)
    w.writerows(rows)

def get_stats(scenario, mode, xs, col_offset):
    means = {k: [] for k in ["VO", "VI", "BE", "BK"]}
    ci95 = {k: [] for k in ["VO", "VI", "BE", "BK"]}
    for x in xs:
        sub = [r[col_offset:col_offset+4] for r in rows if r[0] == scenario and r[1] == mode and abs(float(r[2]) - x) < 1e-6]
        arr = np.array(sub)
        for i, k in enumerate(["VO", "VI", "BE", "BK"]):
            means[k].append(arr[:, i].mean())
            ci95[k].append(1.96 * arr[:, i].std(ddof=1) / np.sqrt(len(arr)))
    return means, ci95

# 1. Plot Fig 9 Throughput (Static vs A-EDCA, 100 runs)
m_st, ci_st = get_stats("fig9", "static", FIG9_STAS, 5)
m_ad, ci_ad = get_stats("fig9", "aedca", FIG9_STAS, 5)

plt.figure(figsize=(8.5, 5.5))
plt.errorbar(FIG9_STAS, m_st["VO"], yerr=ci_st["VO"], color="#d62728", linestyle="--", marker="x", capsize=3, linewidth=2, label="Static EDCA AC_VO (Baseline)")
plt.errorbar(FIG9_STAS, m_ad["VO"], yerr=ci_ad["VO"], color="#d62728", linestyle="-", marker="o", capsize=3, linewidth=2.5, label="Adaptive EDCA AC_VO (Proposed)")
plt.errorbar(FIG9_STAS, m_st["VI"], yerr=ci_st["VI"], color="#1f77b4", linestyle="--", marker="s", capsize=3, linewidth=1.8, label="Static EDCA AC_VI (Baseline)")
plt.errorbar(FIG9_STAS, m_ad["VI"], yerr=ci_ad["VI"], color="#1f77b4", linestyle="-", marker="^", capsize=3, linewidth=2.2, label="Adaptive EDCA AC_VI (Proposed)")
plt.xlabel("Number of Contending Stations (N)", fontsize=11)
plt.ylabel("Mean Throughput per AC (Mb/s)", fontsize=11)
plt.title("Dense Network Throughput: Static EDCA vs. Adaptive EDCA (100 Random Seeds, 95% CI)", fontsize=11.5, fontweight="bold")
plt.xlim(1, 16)
plt.grid(True, linestyle=":", alpha=0.6)
plt.legend(fontsize=9)
plt.tight_layout()
plt.savefig("final_fig9_throughput.png", dpi=220)
plt.close()

# 2. Plot Fig 9 End-to-End Delay (AC_VO & AC_VI)
d_st, dci_st = get_stats("fig9", "static", FIG9_STAS, 9)
d_ad, dci_ad = get_stats("fig9", "aedca", FIG9_STAS, 9)

plt.figure(figsize=(8.5, 5.5))
plt.errorbar(FIG9_STAS, d_st["VO"], yerr=dci_st["VO"], color="#d62728", linestyle="--", marker="x", capsize=3, linewidth=2, label="Static EDCA AC_VO Delay")
plt.errorbar(FIG9_STAS, d_ad["VO"], yerr=dci_ad["VO"], color="#d62728", linestyle="-", marker="o", capsize=3, linewidth=2.5, label="Adaptive EDCA AC_VO Delay")
plt.errorbar(FIG9_STAS, d_st["VI"], yerr=dci_st["VI"], color="#1f77b4", linestyle="--", marker="s", capsize=3, linewidth=1.8, label="Static EDCA AC_VI Delay")
plt.errorbar(FIG9_STAS, d_ad["VI"], yerr=dci_ad["VI"], color="#1f77b4", linestyle="-", marker="^", capsize=3, linewidth=2.2, label="Adaptive EDCA AC_VI Delay")
plt.xlabel("Number of Contending Stations (N)", fontsize=11)
plt.ylabel("Mean End-to-End Delay (ms)", fontsize=11)
plt.title("Dense Network Delay: Static EDCA vs. Adaptive EDCA (100 Random Seeds, 95% CI)", fontsize=11.5, fontweight="bold")
plt.xlim(1, 16)
plt.grid(True, linestyle=":", alpha=0.6)
plt.legend(fontsize=9)
plt.tight_layout()
plt.savefig("final_fig9_delay.png", dpi=220)
plt.close()

# 3. Plot Fig 9 Packet Loss Rate (AC_VO)
l_st, lci_st = get_stats("fig9", "static", FIG9_STAS, 13)
l_ad, lci_ad = get_stats("fig9", "aedca", FIG9_STAS, 13)

plt.figure(figsize=(8.5, 5.5))
plt.errorbar(FIG9_STAS, l_st["VO"], yerr=lci_st["VO"], color="#d62728", linestyle="--", marker="x", capsize=3, linewidth=2, label="Static EDCA AC_VO Loss (%)")
plt.errorbar(FIG9_STAS, l_ad["VO"], yerr=lci_ad["VO"], color="#2ca02c", linestyle="-", marker="o", capsize=3, linewidth=2.5, label="Adaptive EDCA AC_VO Loss (%)")
plt.xlabel("Number of Contending Stations (N)", fontsize=11)
plt.ylabel("Packet Loss Rate (%)", fontsize=11)
plt.title("Voice Packet Loss Rate: Static EDCA vs. Adaptive EDCA (100 Random Seeds, 95% CI)", fontsize=11.5, fontweight="bold")
plt.xlim(1, 16)
plt.grid(True, linestyle=":", alpha=0.6)
plt.legend(fontsize=9)
plt.tight_layout()
plt.savefig("final_fig9_loss.png", dpi=220)
plt.close()

print("\n=== SUMMARY TABLE (N = 1 to 16, 100 Random Seeds) ===")
for i, n in enumerate(FIG9_STAS):
    print(f"N={n:2d} | VO Thr: {m_st['VO'][i]:.3f} -> {m_ad['VO'][i]:.3f} Mb/s | "
          f"VO Delay: {d_st['VO'][i]:.2f} -> {d_ad['VO'][i]:.2f} ms | "
          f"VO Loss: {l_st['VO'][i]:.2f}% -> {l_ad['VO'][i]:.2f}%")
