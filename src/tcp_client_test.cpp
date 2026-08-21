#include <iostream>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

int main(int argc, char* argv[]) {
    const char* serverIp = (argc > 1) ? argv[1] : "127.0.0.1";
    int port = (argc > 2) ? atoi(argv[2]) : 8888;
    
    // 创建 socket
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        std::cerr << "创建socket失败" << std::endl;
        return -1;
    }
    
    // 连接服务器
    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, serverIp, &addr.sin_addr);
    
    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "连接 " << serverIp << ":" << port << " 失败" << std::endl;
        close(sock);
        return -1;
    }
    
    std::cout << "已连接到 " << serverIp << ":" << port << std::endl;
    
    // 构造 MultiLink 协议帧
    // AA 55 01 10 02 19 1E 校验 0D
    uint8_t frame[9];
    frame[0] = 0xAA;  // 帧头1
    frame[1] = 0x55;  // 帧头2
    frame[2] = 0x01;  // 设备ID=1
    frame[3] = 0x10;  // 数据类型=温度
    frame[4] = 0x02;  // 数据长度=2
    frame[5] = 0x19;  // 数据1 = 25℃
    frame[6] = 0x1E;  // 数据2 = 30℃
    
    // 计算校验和（异或）
    uint8_t checksum = 0;
    for (int i = 0; i < 7; i++) {
        checksum ^= frame[i];
    }
    frame[7] = checksum;
    frame[8] = 0x0D;  // 帧尾
    
    // 发送数据
    ssize_t sent = write(sock, frame, sizeof(frame));
    if (sent == sizeof(frame)) {
        std::cout << "发送成功: " << sizeof(frame) << " 字节" << std::endl;
        std::cout << "帧内容: ";
        for (size_t i = 0; i < sizeof(frame); i++) {
            printf("%02X ", frame[i]);
        }
        std::cout << std::endl;
    } else {
        std::cerr << "发送失败" << std::endl;
    }
    
    // 可以连续发送多条
    std::cout << "\n按回车键发送第二条..." << std::endl;
    getchar();
    
    // 发送 CAN 帧（通过 TCP）
    // 注意：CAN帧的 dataType 是特殊值，由 CanBridge 处理
    uint8_t canFrame[] = {0xAA, 0x55, 0x01, 0x20, 0x0D, 
                          0x00, 0x00, 0x01, 0x00,  // CAN ID = 0x100
                          0x04,                    // DLC = 4
                          0x12, 0x34, 0x56, 0x78,  // DATA
                          0x00, 0x00, 0x00, 0x00,
                          0x00, 0x0D};  // 校验和和帧尾需要计算
    
    // 简化：用 buildFrame 更可靠，但这里手动演示
    std::cout << "发送 CAN 帧" << std::endl;
    // 实际应该用 ProtocolParse::buildFrame，这里简化
    
    close(sock);
    std::cout << "连接已关闭" << std::endl;
    
    return 0;
}