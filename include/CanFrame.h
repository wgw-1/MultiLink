#ifndef CANFRAME_H
#define CANFRAME_H

#include <cstdint>

// ==================== CAN 帧结构 ====================
// 模拟标准 CAN 2.0A 帧格式
// can_id: 11位标准帧ID（0x000~0x7FF）
// dlc:    数据长度（0~8字节）
// data:   数据域

struct CanFrame {
    uint32_t can_id;    // CAN 帧 ID（如 0x101 表示GPS节点）
    uint8_t  dlc;       // Data Length Code，数据字节数（0~8）
    uint8_t  data[8];   // 数据域，最多8字节
};

// ==================== 常用 CAN ID 定义 ====================
// 模拟车载传感器节点 ID，方便演示
static const uint32_t CAN_ID_GPS    = 0x101;  // GPS 节点
static const uint32_t CAN_ID_IMU    = 0x102;  // IMU 节点
static const uint32_t CAN_ID_SENSOR = 0x103;  // 通用传感器节点

#endif // CANFRAME_H