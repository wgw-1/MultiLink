#include "can_utils.h"

namespace CanUtils {

    uint64_t extractRawValue(const uint8_t* data, int startBit, int length, bool bigEndian) {
        uint64_t raw = 0;
        if (!bigEndian) {
            // ===== Intel (小端) 模式 =====
            // 从 LSB 开始，逐位复制：bit 顺序就是 (startBit+i)
            for (int i = 0; i < length; i++) {
                int byteIndex = (startBit + i) / 8;
                int bitOffset = (startBit + i) % 8;
                uint8_t bit = (data[byteIndex] >> bitOffset) & 0x01;
                raw |= (uint64_t)bit << i;
            }
        } else {
            // ===== Motorola (大端) 模式 =====
            // 字节索引正常递增，但每个字节内部的位顺序是反的（MSB 在前）
            for (int i = 0; i < length; i++) {
                int bitPos = startBit + i;
                int byteIndex = bitPos / 8;
                int bitOffset = 7 - (bitPos % 8);
                uint8_t bit = (data[byteIndex] >> bitOffset) & 0x01;
                raw |= (uint64_t)bit << (length - i - 1);
            }
        }
        return raw;
    }

} // namespace CanUtils
