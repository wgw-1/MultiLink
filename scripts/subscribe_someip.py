#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
SOME/IP 订阅端演示脚本（配合 MultiLink 网关使用）
=================================================
用途：监听网关发布的 SOME/IP 事件（UDP 7777 端口），
      解析 8 字节消息头（ServiceID + EventID + Length，大端）并打印负载。

用法（另开一个终端）：
    python3 scripts/subscribe_someip.py [端口]     # 默认 7777
    Ctrl+C 退出
"""
import socket, sys, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 7777

def parse_header(data):
    """解析 SOME/IP 简化版消息头：ServiceID(2B)+EventID(2B)+Length(4B)，大端"""
    if len(data) < 8:
        return None
    service_id = (data[0] << 8) | data[1]
    event_id   = (data[2] << 8) | data[3]
    length     = int.from_bytes(data[4:8], 'big')   # 大端
    if 8 + length > len(data):
        return None
    payload = data[8:8 + length]
    return service_id, event_id, payload

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', PORT))
    print(f"[SOME/IP 订阅端] 监听 127.0.0.1:{PORT}，等待网关发布事件... Ctrl+C 退出\n")
    count = 0
    while True:
        try:
            data, _ = s.recvfrom(4096)
        except KeyboardInterrupt:
            print(f"\n共收到 {count} 个事件，退出。")
            return
        parsed = parse_header(data)
        if not parsed:
            print("! 非法消息（头不完整或长度不符）")
            continue
        service_id, event_id, payload = parsed
        count += 1
        try:
            text = payload.decode('utf-8')
        except UnicodeDecodeError:
            text = payload.hex()
        print(f"[事件#{count}] serviceId=0x{service_id:04X} eventId={event_id} "
              f"长度={len(payload)} 内容={text}")

if __name__ == '__main__':
    main()
