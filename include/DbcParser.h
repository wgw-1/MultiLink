#pragma once

#include "can_utils.h"
#include <string>
#include <vector>
#include <unordered_map>

// 描述 DBC 文件中一个信号的所有属性
struct CanSignal {
    std::string name;
    int startBit;
    int length;
    bool isBigEndian;   // false = Intel (小端), true = Motorola (大端)
    double factor;
    double offset;
    std::string unit;
    bool isSigned;      // true = 有符号数（负温度、负转速等）
};

// DBC 解析器核心类：用正则解析 .dbc 文件的 BO_ 和 SG_ 定义
class DbcParser {
public:
    // 加载 .dbc 文件，解析所有 BO_ 和 SG_
    bool load(const std::string& filename);

    // 根据 CAN ID 查询该报文下所有信号定义（返回指针，nullptr 表示不存在）
    const std::vector<CanSignal>* getSignals(uint32_t canId) const;

    // 核心解析函数：传入原始 CAN 数据(8字节)和 CAN ID，自动提取所有信号并打印物理值
    void parseAndPrint(const uint8_t* data, uint32_t canId) const;

private:
    // 存储映射关系：CAN_ID -> 该报文下的所有信号列表
    std::unordered_map<uint32_t, std::vector<CanSignal>> signalMap_;
};
