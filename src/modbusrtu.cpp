#include "modbusrtu.h"

#include <cmath>
#include <cstring>

namespace modbus {

uint16_t crc16(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 1)
                crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001);
            else
                crc = static_cast<uint16_t>(crc >> 1);
        }
    }
    return crc;
}

std::vector<uint8_t> buildReadRequest(uint8_t address, uint16_t regAddr, uint16_t regCount) {
    std::vector<uint8_t> frame = {
        address,
        0x03,
        static_cast<uint8_t>(regAddr >> 8),
        static_cast<uint8_t>(regAddr & 0xFF),
        static_cast<uint8_t>(regCount >> 8),
        static_cast<uint8_t>(regCount & 0xFF),
    };
    const uint16_t crc = crc16(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>(crc & 0xFF));  // CRC 低字节在前
    frame.push_back(static_cast<uint8_t>(crc >> 8));
    return frame;
}

std::vector<uint8_t> buildWriteFloatRequest(uint8_t address, uint16_t regAddr, float value) {
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "float 应为 4 字节");
    std::memcpy(&bits, &value, sizeof(bits));

    std::vector<uint8_t> frame = {
        address,
        0x10,  // 10H(十进制 16)：写多个寄存器
        static_cast<uint8_t>(regAddr >> 8),
        static_cast<uint8_t>(regAddr & 0xFF),
        0x00,
        static_cast<uint8_t>(kFloatRegCount),
        0x04,  // 字节数
        static_cast<uint8_t>(bits >> 24),  // 浮点高字节在前（大端）
        static_cast<uint8_t>(bits >> 16),
        static_cast<uint8_t>(bits >> 8),
        static_cast<uint8_t>(bits),
    };
    const uint16_t crc = crc16(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>(crc & 0xFF));
    frame.push_back(static_cast<uint8_t>(crc >> 8));
    return frame;
}

int responseFrameLength(const uint8_t* buf, size_t avail) {
    if (avail < 2)
        return 0;
    const uint8_t func = buf[1];
    if (func == 0x03) {
        // 正常响应: 地址(1) + 功能码(1) + 字节数(1) + 数据(N) + CRC(2)
        if (avail < 3)
            return 0;
        const uint8_t count = buf[2];
        if (count == 0 || count > 250)
            return -1;  // 明显异常的数据
        return 3 + count + 2;
    }
    if (func == 0x10) {
        // 写多个寄存器应答: 地址(1) + 10H(1) + 寄存器地址(2) + 寄存器个数(2) + CRC(2)
        return 8;
    }
    if (func & 0x80) {
        // 异常响应: 地址(1) + 功能码|0x80(1) + 异常码(1) + CRC(2)
        return avail < 5 ? 0 : 5;
    }
    return -1;
}

namespace {

std::string exceptionText(uint8_t code) {
    switch (code) {
    case 0x01: return "仪表返回异常：非法功能码";
    case 0x02: return "仪表返回异常：非法数据地址";
    case 0x03: return "仪表返回异常：非法数据值";
    case 0x04: return "仪表返回异常：从站设备故障";
    default:
        return "仪表返回未知异常码 " + std::to_string(static_cast<int>(code));
    }
}

}  // namespace

namespace {

// 通用校验：帧长度下限、地址、CRC、异常码（0x80 位）
bool checkCommon(const uint8_t* frame, size_t len, uint8_t expectAddress, std::string& error) {
    if (len < 5) {
        error = "响应帧长度不足";
        return false;
    }
    if (frame[0] != expectAddress) {
        error = "响应地址不匹配（期望 " + std::to_string(expectAddress) + "，收到 " +
                std::to_string(frame[0]) + "）";
        return false;
    }
    const uint16_t calc = crc16(frame, len - 2);
    const uint16_t recv = static_cast<uint16_t>(frame[len - 2] | (frame[len - 1] << 8));
    if (calc != recv) {
        error = "CRC 校验错误";
        return false;
    }
    if (frame[1] & 0x80) {
        error = exceptionText(frame[2]);
        return false;
    }
    return true;
}

}  // namespace

bool checkFrame(const uint8_t* frame, size_t len, uint8_t expectAddress, std::string& error) {
    if (!checkCommon(frame, len, expectAddress, error))
        return false;
    if (frame[1] != 0x03) {
        error = "响应功能码异常（" + std::to_string(frame[1]) + "）";
        return false;
    }
    return true;
}

bool parseReadFloatResponse(const uint8_t* frame, size_t len, uint8_t expectAddress,
                            double& value, std::string& error) {
    if (!checkFrame(frame, len, expectAddress, error))
        return false;
    if (len != 9 || frame[2] != 4) {
        error = "响应数据长度异常（期望 4 字节浮点）";
        return false;
    }
    // 4 字节浮点，高字节在前（大端）
    const uint32_t bits = (static_cast<uint32_t>(frame[3]) << 24) |
                          (static_cast<uint32_t>(frame[4]) << 16) |
                          (static_cast<uint32_t>(frame[5]) << 8) |
                          static_cast<uint32_t>(frame[6]);
    float f = 0.0f;
    static_assert(sizeof(f) == sizeof(bits), "float 应为 4 字节");
    std::memcpy(&f, &bits, sizeof(f));
    if (!std::isfinite(f)) {
        error = "仪表返回了非有效的浮点数";
        return false;
    }
    value = static_cast<double>(f);
    return true;
}

bool parseWriteFloatResponse(const uint8_t* frame, size_t len, uint8_t expectAddress,
                             uint16_t expectReg, std::string& error) {
    if (!checkCommon(frame, len, expectAddress, error))
        return false;
    if (frame[1] != 0x10) {
        error = "写应答功能码异常（" + std::to_string(frame[1]) + "）";
        return false;
    }
    if (len != 8) {
        error = "写应答长度异常";
        return false;
    }
    const uint16_t reg = static_cast<uint16_t>((frame[2] << 8) | frame[3]);
    const uint16_t count = static_cast<uint16_t>((frame[4] << 8) | frame[5]);
    if (reg != expectReg || count != kFloatRegCount) {
        error = "写应答回显的寄存器地址/个数不匹配";
        return false;
    }
    return true;
}

}  // namespace modbus
