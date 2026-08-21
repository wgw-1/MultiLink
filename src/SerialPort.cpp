#include "SerialPort.h"
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <iostream>

SerialPort::SerialPort(const std::string& device)
    : device_(device), fd_(-1) {
    memset(&old_tio_, 0, sizeof(old_tio_));
}

SerialPort::~SerialPort() {
    close();
}

bool SerialPort::open(int baudrate) {
    fd_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    
    if (fd_ < 0) {
        std::cerr << "Failed to open " << device_ << std::endl;
        return false;
    }
    
    if (!configurate(baudrate)) {
        ::close(fd_);
        fd_ = -1;
        return false;
    }
    
    return true;
}

void SerialPort::close() {
    if (fd_ > 0) {
        tcsetattr(fd_, TCSANOW, &old_tio_);
        ::close(fd_);
        fd_ = -1;
    }
}

ssize_t SerialPort::read(uint8_t* buffer, size_t len) {
    if (fd_ < 0) return -1;
    return ::read(fd_, buffer, len);
}

ssize_t SerialPort::write(const uint8_t* data, size_t len) {
    if (fd_ < 0) return -1;
    return ::write(fd_, data, len);
}

bool SerialPort::configurate(int baudrate) {
    struct termios tio;
    
    tcgetattr(fd_, &old_tio_);
    
    memset(&tio, 0, sizeof(tio));
    
    tio.c_cflag = CLOCAL | CREAD;
    tio.c_cflag |= baudrateToFlag(baudrate);
    tio.c_cflag |= CS8;
    tio.c_cflag &= ~PARENB;
    tio.c_cflag &= ~CSTOPB;
    
    tio.c_lflag = 0;
    tio.c_iflag = 0;
    tio.c_oflag = 0;
    
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    
    if (tcsetattr(fd_, TCSANOW, &tio) != 0) {
        std::cerr << "Failed to configurate " << device_ << std::endl;
        return false;
    }
    
    return true;
}

int SerialPort::baudrateToFlag(int baudrate) {
    switch (baudrate) {
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        default:     return B115200;
    }
}
