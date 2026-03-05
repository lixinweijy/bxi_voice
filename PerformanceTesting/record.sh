#!/bin/bash
if [ -z "$1" ]; then
    echo "用法: $0 <进程名>"
    exit 1
fi
PROCESS_NAME="$1"
sudo perf record  -g  -F  99 -p $(pidof "$PROCESS_NAME") -o PerformanceTesting/output.perf