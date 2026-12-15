"""Round 8: combined time per round, round-7 binary vs the round-8 binary, same overlay setting (pil5), interleaved.
  combined.py <traj> <out> <games> <old binary> <new binary>"""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'combined'))
import bench
from sim import CONFIGS
CONFIGS['pil5old'] = CONFIGS['pil5']
traj, out, games, old, new = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5]
bench.runmany(['pil5old', 'pil5'], traj, out, binaries={'pil5old': old, 'pil5': new}, games=games)
