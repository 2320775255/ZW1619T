#pragma once

// Modbus RTU 协议辅助函数（纯 C++，不依赖 Qt，便于单元测试）。
//
// 依据《单相盘装电流表－寄存器地址》（ZW1602/ZW1619/ZW1620A/ZW1652/ZW1659）：
//   - 读取单相电流：03H 功能码，起始寄存器 0x1002（十进制 4098），寄存器个数 2
//     （即 4 字节大端 IEEE-754 浮点）。
//   - 请求示例：01 03 10 02 00 02 61 0B
//   - 响应示例：01 03 04 [4 字节浮点，高字节在前] CRC-L CRC-H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace modbus {

// 单相电流寄存器地址（十进制 4098）
constexpr uint16_t kRegCurrent = 0x1002;
// 电流倍率寄存器地址（十进制 7938，浮点，可读写；由仪表自行换算电流）
constexpr uint16_t kRegCurrentRatio = 0x1F02;
// 浮点数据占 2 个 16 位寄存器
constexpr uint16_t kFloatRegCount = 2;

// CRC-16/MODBUS（多项式 0xA001 反向，初值 0xFFFF）
uint16_t crc16(const uint8_t* data, size_t len);

// 构建 03H 读寄存器请求帧（8 字节，CRC 低字节在前、高字节在后）
std::vector<uint8_t> buildReadRequest(uint8_t address, uint16_t regAddr, uint16_t regCount);

// 构建 10H(十进制 16) 写多个寄存器请求帧，写入一个浮点值（2 个寄存器）：
// 地址(1) 10H(1) 寄存器地址(2) 寄存器个数=2(2) 字节数=4(1) 浮点4字节(大端) CRC(2)，共 13 字节
std::vector<uint8_t> buildWriteFloatRequest(uint8_t address, uint16_t regAddr, float value);

// 根据已接收的字节数判断一帧响应是否完整：
// 返回 0  : 数据还不足，继续等待
// 返回 >0 : 完整一帧的字节长度
// 返回 -1 : 无法识别的数据（可丢弃缓冲）
int responseFrameLength(const uint8_t* buf, size_t avail);

// 校验一帧响应（长度、地址、CRC、功能码/异常码）。
// 校验通过返回 true；失败返回 false 并在 error 中给出中文原因。
bool checkFrame(const uint8_t* frame, size_t len, uint8_t expectAddress, std::string& error);

// 解析 03H 读浮点寄存器的响应帧，成功返回 true 并输出 value（单位 A）。
// 失败返回 false 并填写 error。
bool parseReadFloatResponse(const uint8_t* frame, size_t len, uint8_t expectAddress,
                            double& value, std::string& error);

// 解析 10H 写寄存器应答帧（地址 10H 寄存器地址(2) 寄存器个数(2) CRC(2)，共 8 字节），
// 校验地址、CRC 并核对回显的寄存器地址与个数。成功返回 true。
bool parseWriteFloatResponse(const uint8_t* frame, size_t len, uint8_t expectAddress,
                             uint16_t expectReg, std::string& error);

}  // namespace modbus
