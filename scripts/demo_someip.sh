#!/usr/bin/env bash
# ============================================================
# SOME/IP 发布/订阅闭环演示（MultiLink 网关 ↔ CANalyzer 订阅端）
# 使用流程：
#   1. 本脚本启动网关（发布端，后台运行）
#   2. CANalyzer 前台启动（订阅端）：
#        输入 subscribe   → 开始订阅 SOME/IP 事件
#        输入 list        → 查看收到的信号（Longitude/Latitude/AccelX）
#        输入 quit        → 退出，脚本自动清理网关
# ============================================================
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CANALYZER="$ROOT/../CANalyzer_Lite"

# 1. 准备环境（虚拟串口 + vcan0）
bash "$ROOT/scripts/setup_env.sh" >/dev/null 2>&1 || true

# 2. 发布端：网关（持续 SOME/IP 发布演示线程，每 500ms 一轮信号事件）
echo "=== 启动发布端：MultiLink 网关（后台，持续发布 SOME/IP 事件） ==="
export MULTILINK_SOMEIP_DEMO=1     # 开启持续发布，订阅端随时 subscribe 都能收到
# export SOMEIP_PORT=7777           # 如需换端口：这里改（订阅端也要对应改）
"$ROOT/build/multilink" > /tmp/ml_demo.log 2>&1 &
ML_PID=$!
sleep 2

# 3. 订阅端：CANalyzer（前台交互；不加 --sim，避免模拟信号和 SOME/IP 信号混淆）
echo ""
echo "=== 启动订阅端：CANalyzer ==="
echo "    输入 subscribe 开始订阅；list 查看信号；quit 退出"
echo ""
cd "$CANALYZER"
# 优先不加 --sim（信号表只显示 SOME/IP 订阅到的信号，干净）；
# 若 vcan0 没建成功，才兜底用 --sim（会和 SOME/IP 信号混在一起）
if ip link show vcan0 >/dev/null 2>&1; then
    ./build/canalyzer_lite
else
    ./build/canalyzer_lite --sim
fi
CAN_EXIT=$?

# 4. 清理
kill "$ML_PID" 2>/dev/null
wait "$ML_PID" 2>/dev/null
echo ""
echo "演示结束（网关日志: /tmp/ml_demo.log）"
exit $CAN_EXIT
