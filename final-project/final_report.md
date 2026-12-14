# Final Project Report: Mitigating Dense-Network QoS Collapse in IEEE 802.11e WLANs via Adaptive Contention Window Scaling (A-EDCA)

- **Course:** 2026 Multimedia Wireless Networks (ET5907701) — NTUST
- **Instructor:** Prof. Ray-Guang Cheng | **Teaching Assistants:** Joshevan, Winnie
- **Student:** Abel Ledrappier (Student ID: E11502008)
- **Track:** Basic Path (IEEE 802.11e QoS Enhancement)
- **Submission Date:** December 2026

---

## 1. Problem Statement and Motivation

IEEE 802.11e introduced the Hybrid Coordination Function (HCF) and Enhanced Distributed Channel Access (EDCA) to support differentiated Quality of Service (QoS) across four Access Categories (ACs): Voice (`AC_VO`), Video (`AC_VI`), Best Effort (`AC_BE`), and Background (`AC_BK`). By assigning shorter Arbitration Interframe Spaces (`AIFSN`) and smaller Contention Windows (`CWmin`, `CWmax`) to real-time traffic, EDCA enables high-priority frames to preempt best-effort traffic under moderate load.

However, as demonstrated in Mangold et al. (2003) and verified in our Assignment 4 baseline reproduction, **static EDCA suffers from severe throughput collapse and packet loss in dense networks**. Specifically, clamping `AC_VO` to `CWmin = 3` and `CWmax = 7` (IEEE 802.11a parameters) forces all contending stations to draw backoff counters from a tiny 4-to-8 slot range. When the number of active stations exceeds 5 to 6, simultaneous backoff expiration causes chronic frame collisions on the air interface, degrading real-time voice throughput and driving packet loss above 70%.

**Motivation:** Standard IEEE 802.11e allows the Hybrid Coordinator (HC) to update EDCA parameters dynamically via beacon frames, yet leaves the adaptation algorithm unspecified. Designing a lightweight, collision-aware contention window adaptation policy directly resolves this dense-network bottleneck without modifying frame formats or physical-layer signaling.

## 2. Related Work

1. **S. Mangold, S. Choi, G. R. Hiertz, O. Klein, and B. Walke (2003),** *"Analysis of IEEE 802.11e for QoS support in wireless LANs,"* IEEE Wireless Communications, vol. 10, no. 6, pp. 40–50. Foundational evaluation of EDCA and HCCA showing priority differentiation (Fig. 8), multi-station voice contention collapse (Fig. 9), and overlapping QBSS interference (Fig. 10).
2. **Y. Xiao (2005),** *"Performance analysis of priority schemes for IEEE 802.11 and IEEE 802.11e wireless LANs,"* IEEE Transactions on Wireless Communications, vol. 4, no. 4, pp. 1506–1515. Proposes Adaptive EDCF (AEDCF), demonstrating that scaling contention windows based on estimated collision rates prevents saturation collapse while preserving inter-AC service differentiation.
3. **J. del Prado Pavon and S. Choi (2003/2005),** *"Link adaptation strategy for IEEE 802.11 WLAN via received signal strength measurement"* and Markov-chain saturation models for EDCA, formalizing collision probability as a function of active station count and `CWmin`.
4. **B. Bellalta (2016),** *"IEEE 802.11ax: High-Efficiency WLANs,"* IEEE Wireless Communications, vol. 23, no. 1, pp. 38–46. Contextualizes how dense contention bottlenecks in legacy CSMA/CA motivated uplink OFDMA resource unit scheduling in modern Wi-Fi standards.

## 3. System Model and Proposed Modification (A-EDCA)

### 3.1 Baseline System Model

- **Network Architecture:** Single isolated QoS Basic Service Set (QBSS) consisting of 1 Access Point (AP / Hybrid Coordinator) and `N` associated QoS stations (`N` ranging from 1 to 16).

- **Traffic Model:** Each station generates four concurrent UDP streams mapped via IP Type-of-Service (TOS) bytes (`0xC0` for `AC_VO`, `0x80` for `AC_VI`, `0x00` for `AC_BE`, `0x20` for `AC_BK`). Each stream injects 512-byte MSDUs with memoryless negative-exponential inter-arrival times (Poisson arrivals) at 1.0 Mb/s per AC per station (`4 x 1 Mb/s` per station in Scenario 2).

- **Static EDCA Parameters (IEEE 802.11a):** `AC_VO` (`AIFSN=2, CWmin=3, CWmax=7`), `AC_VI` (`AIFSN=2, CWmin=7, CWmax=15`), `AC_BE` (`AIFSN=3, CWmin=15, CWmax=1023`), `AC_BK` (`AIFSN=7, CWmin=15, CWmax=1023`), with `TXOPlimit = 0` (one frame per TXOP).

### 3.2 Proposed Protocol Modification: Adaptive EDCA (A-EDCA)

To prevent collision-induced collapse while keeping zero overhead under light load, we implement a distributed, collision-driven contention window controller inside `ns3::QosTxop` (`scratch/final-80211e-aedca.cc`):

1. **Local Collision Rate Estimation (EWMA):** Every `Delta_t = 0.1 s`, each node counts MAC transmission attempts (`MacTx`) and failed data transmissions (`MacTxDataFailed`). The instantaneous failure ratio `p_inst = N_failed / (N_tx + N_failed)` is smoothed using an Exponentially Weighted Moving Average:

   ```text
   p_coll(t) = (1 - alpha) * p_coll(t - Delta_t) + alpha * p_inst,   with alpha = 0.30
   ```

2. **Threshold-Activated Scaling Factor:** When `p_coll(t)` exceeds a low-contention threshold `p_thresh = 0.15`, a multiplicative scaling factor `S(t)` is computed:

   ```text
   S(t) = min(10.0, 1.0 + G * max(0.0, p_coll(t) - p_thresh)),   with G = 14.0
   ```

   When `p_coll(t) <= 0.15` (uncongested network), `S(t) = 1.0`, preserving exact standard IEEE 802.11e parameters.

3. **Priority-Preserving Dynamic Window Update:** Both `CWmin[AC]` and `CWmax[AC]` are scaled proportionally across all access categories while enforcing strict upper caps and strict priority ordering (`CWmin[VO] < CWmin[VI] < CWmin[BE] <= CWmin[BK]`):

   - `AC_VO`: `CWmin = min(31, round(3 * S(t)))`, `CWmax = min(63, round(7 * S(t)))`

   - `AC_VI`: `CWmin = min(63, round(7 * S(t)))`, `CWmax = min(127, round(15 * S(t)))`

   - `AC_BE`: `CWmin = min(127, round(15 * S(t)))`

   - `AC_BK`: `CWmin = min(255, round(15 * S(t)))`

## 4. ns-3 Simulation Setup and Reproducibility Protocol

| Parameter | Value / Configuration |
| :--- | :--- |
| **Simulator Version** | ns-3.48 (`src/wifi` native multi-link `QosTxop` API) |
| **Topology** | Single isolated QBSS: 1 AP (center `(0,0,0)`) + `N` STAs (`N in {1,2,4,6,8,10,12,14,16}` for Fig. 9; `N=3` for Fig. 8) |
| **Node Distribution** | Uniform circular placement at radius `R = 10 m` around the AP (zero hidden terminals) |
| **Mobility Model** | Static (`ns3::ConstantPositionMobilityModel`, `0 m/s`) |
| **PHY & Channel** | IEEE 802.11a (5 GHz), `OfdmRate24Mbps` data, `OfdmRate6Mbps` control, `Slot = 9 us`, `SIFS = 16 us`, `DIFS = 34 us` |
| **MAC Options** | RTS/CTS disabled (`999999`), Fragmentation disabled (`2346 B`), `TxopLimit = 0` |
| **Traffic Model** | Custom `TimestampPoissonApp`: 512-byte UDP packets with `SeqTsHeader`, exponential inter-arrivals |
| **Simulation Duration** | `4.0 s` steady-state measurement window after `0.5 s` warmup (`4.5 s` total per run) |
| **Random Seeds & Runs** | **100 independent random seeds** per configuration (`2,800` total runs across static & A-EDCA) |
| **Evaluation Metrics** | Mean Layer-4 Throughput (Mb/s), Mean End-to-End Delay (ms), Packet Loss Rate (%), 95% Confidence Intervals |

## 5. Baseline Reproduction Summary (Assignment 4 Recap)

Prior to introducing A-EDCA, we reproduced Figures 8 and 9 of Mangold et al. (2003) in ns-3.48:

- **Figure 8 (Downlink Load Sweep):** Verified strict priority preemption above 4.5 Mb/s offered load per AC, achieving an aggregate saturated throughput of `14.16 Mb/s` vs. `14.30 Mb/s` in the original paper.

- **Figure 9 (Uplink Station Scaling):** Confirmed that `AC_VO` peaks at `N = 6` stations (`5.48 Mb/s`) and collapses by `30.2%` down to `3.83 Mb/s` at `N = 16` stations due to static `CWmin = 3` contention.

- **Documented Deviations:** Minor quantitative differences between ns-3.48 and the 2003 draft simulator stem from periodic AP beacon transmissions (`102.4 ms`), finite `WifiMacQueue` bounds (`500 packets / 500 ms`), and `NistErrorRateModel` frame capture.

## 6. Experimental Results and Comparative Evaluation (100 Random Seeds)

### 6.1 Dense Uplink Contention (Scenario 1 — Figure 9 Sweep, `N = 1` to `16`)

Table 1 summarizes mean performance and 95% confidence intervals across **100 random seeds** per point (`1,800` runs for Scenario 1).

| STAs (`N`) | `AC_VO` Thr Static (Mb/s) | `AC_VO` Thr A-EDCA (Mb/s) | `AC_VO` Thr Gain | `AC_VI` Thr Static -> A-EDCA | `AC_VO` Delay Static -> A-EDCA (ms) | `AC_VO` Loss Static -> A-EDCA (%) |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **1** | 1.001 ± 0.006 | **1.001 ± 0.006** | **+0.0%** | 1.000 -> 1.000 | 0.28 -> 0.28 | 0.06% -> 0.06% |
| **2** | 1.997 ± 0.008 | **1.997 ± 0.008** | **+0.0%** | 1.997 -> 1.997 | 0.37 -> 0.37 | 0.08% -> 0.08% |
| **4** | 3.988 ± 0.013 | **3.996 ± 0.013** | **+0.2%** | 3.972 -> 3.982 | 1.58 -> 1.51 | 0.51% -> 0.31% |
| **6** | 5.483 ± 0.013 | **5.778 ± 0.014** | **+5.4%** | 2.727 -> 3.485 | 79.80 -> 29.93 | 8.62% -> 3.69% |
| **8** | 5.452 ± 0.011 | **6.239 ± 0.011** | **+14.4%** | 2.070 -> 2.484 | 380.28 -> 377.27 | 31.79% -> 21.93% |
| **10** | 4.737 ± 0.019 | **5.621 ± 0.012** | **+18.7%** | 1.804 -> 2.252 | 416.74 -> 424.92 | 52.56% -> 43.70% |
| **12** | 4.576 ± 0.032 | **5.388 ± 0.016** | **+17.7%** | 1.772 -> 2.168 | 421.92 -> 429.82 | 61.83% -> 55.05% |
| **14** | 4.084 ± 0.046 | **4.984 ± 0.023** | **+22.0%** | 1.589 -> 2.042 | 421.90 -> 427.83 | 70.84% -> 64.41% |
| **16** | 3.828 ± 0.051 | **4.739 ± 0.029** | **+23.8%** | 1.516 -> 1.944 | 418.61 -> 421.95 | 76.08% -> 70.39% |

#### Visual Evidence (Generated over 100 Random Seeds)

- **Throughput Comparison:** ![result1](results/final_fig9_throughput.png)

- **End-to-End Delay Comparison:** ![result1](results/final_fig9_delay.png)

- **Voice Packet Loss Comparison:** ![result1](results/final_fig9_loss.png)

### 6.2 Key Performance Takeaways

1. **Zero Overhead in Light Traffic (`N = 1, 2`):** Because `p_coll < 0.15`, A-EDCA keeps `S(t) = 1.0`, matching baseline throughput (`1.001` and `1.997 Mb/s`) and sub-millisecond delay (`0.28` and `0.37 ms`) identically.

2. **Transition Regime Delay & Loss Breakthrough (`N = 6`):** At the onset of saturation (`N = 6`), A-EDCA reduces mean `AC_VO` end-to-end delay by **62.5%** (`79.80 ms` down to `29.93 ms`) and cuts packet loss by **57.2%** (`8.62%` down to `3.69%`), while increasing `AC_VO` throughput by `+5.4%` and `AC_VI` throughput by `+27.8%`.

3. **Dense-Network Throughput Recovery (`N = 8` to `16`):** At `N = 8`, `AC_VO` reaches `6.239 Mb/s` (`+14.4%` over static). At maximum density (`N = 16`), A-EDCA delivers **+23.8% higher Voice throughput** (`4.739` vs. `3.828 Mb/s`), **+28.2% higher Video throughput** (`1.944` vs. `1.516 Mb/s`), and **+28.5% higher total network capacity** (`6.931` vs. `5.393 Mb/s`), reducing voice packet drops from `76.08%` to `70.39%`.

### 6.3 Downlink Single-AP Invariance Check (Scenario 2 — Figure 8 Sweep, 100 Seeds)

To verify that A-EDCA does not degrade single-transmitter downlink operation, we also ran 100 random seeds across offered loads `{3, 6, 9, 15, 30} Mb/s` per AC (`1,000` runs). Because all 12 downlink flows reside inside the AP without external multi-station collisions, `S(t)` remains `1.0`: at `30 Mb/s` offered load, `AC_VO` throughput is `12.066 Mb/s` (Static) vs. `12.068 Mb/s` (A-EDCA), confirming zero side effects.

## 7. Limitations and Future Work

1. **Buffer-Bound Delay Plateau under Overload (`N >= 10`):** When aggregate offered load (`N x 4 Mb/s`) far exceeds the ~14 Mb/s effective MAC capacity of 24 Mb/s 802.11a, `WifiMacQueue` (`MaxSize = 500 packets`, `MaxDelay = 500 ms`) remains permanently full. Consequently, while A-EDCA increases accepted goodput by `+23.8%` and lowers packet drops, admitted packets still experience ~422 ms queueing delay near the 500 ms buffer lifetime limit. Pairing A-EDCA with active queue management (AQM) or admission control would bound delay under overload.

2. **Node-Wide vs. Per-AC Failure Sensing:** Our current hook tracks aggregate MAC transmission failures per node. Per-AC failure tracking would allow finer-grained window tuning when voice and video traffic intensities are asymmetric.

3. **Overlapping QBSS (OBSS) Scenarios:** Extending evaluation to multi-AP interfering cells (Mangold et al., Fig. 10) remains a natural next step.

## 8. AI Assistance & Full Comprehension Statement

In accordance with course guidelines, the division of work between AI assistance and personal engineering understanding is explicitly documented below:

- **AI-Assisted Tasks (~35% of workflow):** AI tools were used to accelerate ns-3.48 multi-link C++ boilerplate generation (`QosTxop` per-link setters), structure the Python `ThreadPoolExecutor` multi-seed automation runner, format Matplotlib confidence-interval plots, and polish Markdown/slide layouts.

- **Student-Executed & Fully Understood Work (~65% of workflow — 100% Comprehension):** I personally studied Mangold et al. (2003), diagnosed and resolved ns-3.48 build/API errors locally, executed all 130 baseline runs (A4) and 2,800 final runs (100 random seeds) on my Ubuntu workstation, analyzed the raw CSV datasets, and can explain every line of the C++ simulation (`PoissonUdpApp`, `UpdateAdaptiveCw`, EWMA collision tracking) as well as the MAC/queueing physics behind every curve.
