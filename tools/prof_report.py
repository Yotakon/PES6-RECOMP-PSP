#!/usr/bin/env python3
"""Traduce las lineas [prof] de pes6.log a funciones: prof_report.py pes6.log simbolos-libpes6_vk.txt.gz"""
import bisect, collections, gzip, re, sys

addr, name = [], []
for line in gzip.open(sys.argv[2], "rt"):
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW" and not p[2].startswith("$"):
        addr.append(int(p[0], 16)); name.append(p[2])

def sym(w):
    if not w.startswith("+"):
        return w
    i = bisect.bisect_right(addr, int(w[1:], 16)) - 1
    return name[i] if i >= 0 else w

threads, hits = {}, collections.defaultdict(collections.Counter)
for line in open(sys.argv[1], errors="replace"):
    m = re.match(r"\[prof\] hilo (\d+) (.*)", line)
    if m:
        threads[m[1]] = m[2].strip()
    m = re.match(r"\[prof\] m (\d+) (.*)", line)
    if m:
        for w, n in re.findall(r"(\S+)\*(\d+)", m[2]):
            pc, _, lr = w.partition("<")
            hits[m[1]][sym(pc) + (" <- " + sym(lr) if lr else "")] += int(n)
total = sum(sum(c.values()) for c in hits.values())
for tid, c in sorted(hits.items(), key=lambda x: -sum(x[1].values())):
    s = sum(c.values())
    if s < total * 0.02:
        continue
    print(f"\n== {threads.get(tid, tid)} ({tid}): {s} muestras, {100 * s / total:.0f}% del total")
    for f, n in c.most_common(35):
        print(f"{100 * n / s:5.1f}%  {f}")
