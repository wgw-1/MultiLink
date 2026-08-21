#!/usr/bin/env bash
# ============================================================
# MultiLink 一键压力测试
#   1. 准备环境（虚拟串口 / vcan0）
#   2. 启动主程序 multilink（日志记录到 /tmp/ml_stress.log）
#   3. 运行三通道压测 stress_test（串口 + CAN + TCP 并发）
#   4. 解析主程序日志，统计端到端丢帧率，生成 stress_report.txt
# 用法: bash scripts/run_stress.sh [帧数] [速率帧/秒] [TCP并发连接数]
# 示例: bash scripts/run_stress.sh 30000 2000 50
# ============================================================
set -u
cd "$(dirname "$0")/.."          # 切到项目根目录

FRAMES="${1:-30000}"             # 默认 30000 帧
RATE="${2:-2000}"                # 默认 2000 帧/秒
TCP_CLIENTS="${3:-1}"            # 默认 1 个 TCP 连接
LOG_ML=/tmp/ml_stress.log
LOG_ST=/tmp/stress_out.log
REPORT=stress_report.txt

echo "=== [1/4] 准备环境 ==="
bash scripts/setup_env.sh >/dev/null 2>&1 || true

echo "=== [2/4] 启动主程序 multilink ==="
rm -f "$LOG_ML"
export MULTILINK_NO_SELFTEST=1    # 关闭主程序自测发送，保证丢帧率统计精确
export MULTILINK_QUIET=1          # 静默模式：关闭逐帧日志，消除 iostream 锁竞争
./build/multilink > "$LOG_ML" 2>&1 &
ML_PID=$!
sleep 2
if ! kill -0 "$ML_PID" 2>/dev/null; then
    echo "!! 主程序启动失败，日志见 $LOG_ML"
    exit 1
fi

echo "=== [3/4] 运行压力测试 (帧=$FRAMES 速率=$RATE/s TCP并发=$TCP_CLIENTS) ==="
./build/stress_test --frames "$FRAMES" --rate "$RATE" --tcp-clients "$TCP_CLIENTS" 2>&1 | tee "$LOG_ST"

echo "=== [4/4] 收集主程序统计 ==="
sleep 6    # 等主程序心跳线程输出最后一轮统计（心跳间隔 5 秒）
kill "$ML_PID" 2>/dev/null
wait "$ML_PID" 2>/dev/null

SENT=$(grep -oP '总发送:\s*\K[0-9]+' "$LOG_ST" | tail -1)
RECV=$(grep -oP '\[总计\] 总收帧=\K[0-9]+' "$LOG_ML" | tail -1)
SENT=${SENT:-0}; RECV=${RECV:-0}
LOSS=$((SENT - RECV))
if [ "$SENT" -gt 0 ]; then
    LOSS_PCT=$(awk "BEGIN{printf \"%.2f\", $LOSS*100/$SENT}")
else
    LOSS_PCT="n/a"
fi

echo ""
echo "========== 端到端丢帧率报告 =========="
echo "压测发送帧数  : $SENT"
echo "主程序接收帧数: $RECV   (串口设备1 + TCP设备2 + CAN)"
echo "丢帧数        : $LOSS"
echo "丢帧率        : $LOSS_PCT%"
echo "====================================="

{
    echo "MultiLink 压力测试报告"
    echo "时间: $(date '+%Y-%m-%d %H:%M:%S')"
    echo "配置: 帧数=$FRAMES 目标速率=$RATE帧/秒 TCP并发连接=$TCP_CLIENTS"
    echo "发送帧数: $SENT"
    echo "接收帧数: $RECV"
    echo "丢帧率: $LOSS_PCT%"
    grep -E "实测吞吐" "$LOG_ST" | tail -1
} > "$REPORT"
echo ""
echo "报告已保存: $REPORT"
