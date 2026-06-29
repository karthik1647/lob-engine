#!/usr/bin/env python3
"""
generate_ticks.py
─────────────────
Generates synthetic high-frequency tick data for backtesting.
Output: data/ticks.csv

Columns: timestamp,bid_price,bid_qty,ask_price,ask_qty,last_price
"""

import csv
import random
import math
import os

random.seed(42)

def generate_ticks(n: int = 2000, mid_start: float = 100.0) -> list[dict]:
    ticks = []
    mid = mid_start
    spread_half = 0.05
    ts = 1_700_000_000_000_000_000  # nanoseconds (arbitrary epoch start)

    for i in range(n):
        # Geometric Brownian Motion step.
        drift     = 0.0001
        vol       = 0.002
        mid      *= math.exp(drift + vol * random.gauss(0, 1))

        bid = round(mid - spread_half, 2)
        ask = round(mid + spread_half, 2)
        last = round(random.choice([bid, ask]), 2)

        bid_qty = random.choice([10, 20, 50, 100])
        ask_qty = random.choice([10, 20, 50, 100])

        ticks.append({
            "timestamp": ts + i * 1_000_000,   # 1 ms apart
            "bid_price": bid,
            "bid_qty":   bid_qty,
            "ask_price": ask,
            "ask_qty":   ask_qty,
            "last_price": last,
        })

    return ticks


if __name__ == "__main__":
    os.makedirs("data", exist_ok=True)
    ticks = generate_ticks(2000)
    with open("data/ticks.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=ticks[0].keys())
        writer.writeheader()
        writer.writerows(ticks)
    print(f"Generated {len(ticks)} ticks → data/ticks.csv")
