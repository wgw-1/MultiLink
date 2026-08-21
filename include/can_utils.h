#pragma once

#include <cstdint>

namespace CanUtils {

    // 【核心算法】从 8 字节 CAN 数据中按"起始位 + 长度 + 字节序"提取原始值
    // bigEndian = false 表示 Intel（小端），true 表示 Motorola（大端）
    // 注意：本文件只提供位提取算法，不定义 CanFrame 结构（项目一已有 CanFrame.h），
    //       避免与项目一的 CanFrame 重复定义。
    uint64_t extractRawValue(const uint8_t* data, int startBit, int length, bool bigEndian);

} // namespace CanUtils
