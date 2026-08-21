#ifndef SERIALPORT_H
#define SERIALPORT_H

#include <string>
#include <termios.h>
#include <cstdint>

class SerialPort{
public:
explicit SerialPort(const std::string& device);


~SerialPort();


bool open(int baudrate = 115200);

void close();

bool isOpen() const{return fd_ >0;}

ssize_t read(uint8_t* buffer,size_t len);

ssize_t write(const uint8_t* data,size_t len);

int getFd() const{return fd_;}

private:
bool configurate(int baudrate);

int baudrateToFlag(int baudrate);

std::string device_;
int fd_;
struct termios old_tio_;
};


#endif
