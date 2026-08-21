#!/usr/bin/env bash
# ============================================================
# MultiLink 运行环境准备脚本（Linux）
#  1. 用 socat 创建 3 对虚拟串口（/tmp/ttyV0~V5）
#  2. 可选：创建 SocketCAN 虚拟接口 vcan0（需要 root）
# 用法：bash scripts/setup_env.sh
# ============================================================
set -u

# ---------- 1. 虚拟串口 ----------
echo "[1/2] 准备虚拟串口 /tmp/ttyV0 ~ /tmp/ttyV5 ..."

# 先清理可能残留的 socat 进程和旧链接
pkill -f "socat.*ttyV" 2>/dev/null
rm -f /tmp/ttyV0 /tmp/ttyV1 /tmp/ttyV2 /tmp/ttyV3 /tmp/ttyV4 /tmp/ttyV5

pairs=( "ttyV0:ttyV1" "ttyV2:ttyV3" "ttyV4:ttyV5" )
for pair in "${pairs[@]}"; do
    a="${pair%%:*}"
    b="${pair##*:}"
    setsid socat pty,raw,echo=0,link=/tmp/$a pty,raw,echo=0,link=/tmp/$b \
        </dev/null >/dev/null 2>&1 &
done

sleep 1
echo "已创建："
ls -l /tmp/ttyV0 /tmp/ttyV1 /tmp/ttyV2 /tmp/ttyV3 /tmp/ttyV4 /tmp/ttyV5 2>/dev/null

# ---------- 2. vcan0（可选，需要 root） ----------
echo "[2/2] 创建 SocketCAN 虚拟接口 vcan0 ..."
if ip link show vcan0 >/dev/null 2>&1; then
    echo "vcan0 已存在，跳过。"
else
    # 直接调用 sudo（会提示输入密码），成功后建接口
    sudo ip link add vcan0 type vcan && sudo ip link set vcan0 up && echo "vcan0 创建成功。"
    if ! ip link show vcan0 >/dev/null 2>&1; then
        echo "vcan0 创建失败（需要 root 权限）。"
        echo "      可手动执行：sudo ip link add vcan0 type vcan && sudo ip link set vcan0 up"
        echo "      没有 vcan0 不影响程序启动（CAN 初始化失败会被容忍）。"
    fi
fi

echo ""
echo "环境准备完成。运行程序："
echo "  ./build/multilink"
echo "停止环境："
echo "  bash scripts/stop_env.sh"
