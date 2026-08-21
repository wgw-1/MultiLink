#include "DbcParser.h"
#include <fstream>
#include <sstream>
#include <regex>
#include <iostream>

bool DbcParser::load(const std::string& filename) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "[DbcParser] 无法打开文件: " << filename << std::endl;
        return false;
    }

    signalMap_.clear();
    std::string line;
    uint32_t currentCanId = 0;
    bool inMessage = false;

    while (std::getline(file, line)) {
        // 去掉行首空格
        line.erase(0, line.find_first_not_of(" \t"));
        if (line.empty()) continue;

        // 1. 解析 BO_ 行 (例如: BO_ 1234 VehicleSpeed: 8 Vector__XXX)
        if (line.rfind("BO_", 0) == 0) {
            std::istringstream iss(line);
            std::string token;
            iss >> token; // "BO_"
            uint32_t id;
            iss >> std::hex >> id;   // 读取十六进制 CAN ID
            currentCanId = id;
            inMessage = true;
            signalMap_[currentCanId] = {}; // 初始化空列表
            continue;
        }

        // 2. 解析 SG_ 行 (信号定义)
        if (inMessage && line.rfind("SG_", 0) == 0) {
            std::regex sg_regex(
                R"(SG_\s+(\w+)\s*:\s*(\d+)\|(\d+)@([01])([+-])\s+\(([^)]+)\)\s+\[[^\]]*\]\s*\"([^\"]*)\")"
            );
            std::smatch match;
            if (std::regex_search(line, match, sg_regex)) {
                CanSignal sig;
                sig.name        = match[1];
                sig.startBit    = std::stoi(match[2]);
                sig.length      = std::stoi(match[3]);
                sig.isBigEndian = (match[4] == "1");  // 1=Motorola大端, 0=Intel小端
                sig.isSigned    = (match[5] == "-");  // 有符号数

                // 解析 Factor 和 Offset (格式: "0.1,0")
                std::string factorOffset = match[6];
                size_t comma = factorOffset.find(',');
                if (comma != std::string::npos) {
                    sig.factor = std::stod(factorOffset.substr(0, comma));
                    sig.offset = std::stod(factorOffset.substr(comma + 1));
                } else {
                    sig.factor = std::stod(factorOffset);
                    sig.offset = 0.0;
                }
                sig.unit = match[7];

                signalMap_[currentCanId].push_back(sig);
            }
        }
    }

    std::cout << "[DbcParser] 加载成功，共 " << signalMap_.size() << " 个报文" << std::endl;
    return true;
}

const std::vector<CanSignal>* DbcParser::getSignals(uint32_t canId) const {
    auto it = signalMap_.find(canId);
    if (it != signalMap_.end()) {
        return &(it->second);
    }
    return nullptr;
}

void DbcParser::parseAndPrint(const uint8_t* data, uint32_t canId) const {
    const std::vector<CanSignal>* sigs = getSignals(canId);
    if (!sigs) return;

    for (const auto& sig : *sigs) {
        uint64_t raw = CanUtils::extractRawValue(data, sig.startBit, sig.length, sig.isBigEndian);

        // 符号扩展（有符号数）
        if (sig.isSigned) {
            uint64_t signMask = 1ULL << (sig.length - 1);
            if (raw & signMask) {
                raw |= (~0ULL << sig.length);
            }
        }

        double phys;
        if (sig.isSigned) {
            int64_t signedVal = static_cast<int64_t>(raw);
            phys = static_cast<double>(signedVal) * sig.factor + sig.offset;
        } else {
            phys = static_cast<double>(raw) * sig.factor + sig.offset;
        }

        std::cout << "[DBC] ID=0x" << std::hex << canId << std::dec
                  << " | " << sig.name << " = " << phys << " " << sig.unit << std::endl;
    }
}
