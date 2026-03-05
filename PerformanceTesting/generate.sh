sudo perf script -i  PerformanceTesting/output.perf  > PerformanceTesting/output.stacks
~/FlameGraph/stackcollapse-perf.pl PerformanceTesting/output.stacks > PerformanceTesting/output.folded
~/FlameGraph/flamegraph.pl PerformanceTesting/output.folded > PerformanceTesting/output.svg