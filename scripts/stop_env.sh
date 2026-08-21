#!/usr/bin/env bash
# 停止 socat 虚拟串口，清理 /tmp/ttyV* 链接
pkill -f "socat.*ttyV" 2>/dev/null
rm -f /tmp/ttyV0 /tmp/ttyV1 /tmp/ttyV2 /tmp/ttyV3 /tmp/ttyV4 /tmp/ttyV5
echo "虚拟串口已停止并清理。"
# 如需删除 vcan0（root）：sudo ip link del vcan0
