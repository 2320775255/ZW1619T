// 纯 C++ 逻辑自测（不依赖 Qt）：可直接用 g++ 编译运行，也挂在 CTest 下。
//   g++ -std=c++17 -I src tests/logic_test.cpp src/modbusrtu.cpp src/alarmmonitor.cpp -o logic_test

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alarmmonitor.h"
#include "modbusrtu.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++g_checks;                                                                   \
        if (!(cond)) {                                                                \
            ++g_failures;                                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                             \
    } while (0)

static std::vector<uint8_t> withCrc(std::vector<uint8_t> body) {
    const uint16_t crc = modbus::crc16(body.data(), body.size());
    body.push_back(static_cast<uint8_t>(crc & 0xFF));
    body.push_back(static_cast<uint8_t>(crc >> 8));
    return body;
}

static bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

// ---------------- Modbus 协议 ----------------

static void testCrcAndRequestFrame() {
    // 文档样例：读取电流请求 01 03 10 02 00 02 61 0B
    const uint8_t body[] = {0x01, 0x03, 0x10, 0x02, 0x00, 0x02};
    CHECK(modbus::crc16(body, sizeof(body)) == 0x0B61);

    const auto req = modbus::buildReadRequest(1, modbus::kRegCurrent, modbus::kFloatRegCount);
    const std::vector<uint8_t> expected = {0x01, 0x03, 0x10, 0x02, 0x00, 0x02, 0x61, 0x0B};
    CHECK(req == expected);
}

static bool parseOk(const std::vector<uint8_t>& frame, uint8_t addr, double expectValue) {
    double value = 0.0;
    std::string error;
    const bool ok = modbus::parseReadFloatResponse(frame.data(), frame.size(), addr, value,
                                                   error);
    if (!ok)
        std::printf("  parse error: %s\n", error.c_str());
    return ok && std::fabs(value - expectValue) < 1e-4;
}

static void testFloatResponse() {
    // 12.5 A -> 大端浮点 41 48 00 00；响应帧 01 03 04 41 48 00 00 6E 19
    const std::vector<uint8_t> frame = withCrc({0x01, 0x03, 0x04, 0x41, 0x48, 0x00, 0x00});
    const std::vector<uint8_t> expected = {0x01, 0x03, 0x04, 0x41, 0x48, 0x00, 0x00,
                                           0x6E, 0x19};
    CHECK(frame == expected);
    CHECK(parseOk(frame, 1, 12.5));

    // 逐字节到达：收到帧头（≥3 字节）前返回 0（等待更多数据），
    // 之后返回完整帧长 9，由调用方与已收字节数比较决定是否收全
    for (size_t navail = 0; navail < 3; ++navail)
        CHECK(modbus::responseFrameLength(frame.data(), navail) == 0);
    for (size_t navail = 3; navail < frame.size(); ++navail)
        CHECK(modbus::responseFrameLength(frame.data(), navail) == 9);
    CHECK(modbus::responseFrameLength(frame.data(), frame.size()) == 9);

    // 0.0 A
    CHECK(parseOk(withCrc({0x01, 0x03, 0x04, 0x00, 0x00, 0x00, 0x00}), 1, 0.0));

    // 220.55 A（负电流也应能解析：符号位）
    CHECK(parseOk(withCrc({0x01, 0x03, 0x04, 0x43, 0x5C, 0x8C, 0xCD}), 1, 220.55));
    const float neg = -3.5f;
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(neg), "float 应为 4 字节");
    std::memcpy(&bits, &neg, sizeof(bits));
    CHECK(parseOk(withCrc({0x01, 0x03, 0x04, static_cast<uint8_t>(bits >> 24),
                           static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
                           static_cast<uint8_t>(bits)}),
                  1, -3.5));
}

static void testWriteRatioRegister() {
    // 写电流倍率 2.5 到 0x1F02（10H 写 2 个寄存器 = 4 字节浮点）：2.5f = 40 20 00 00
    const auto req = modbus::buildWriteFloatRequest(1, modbus::kRegCurrentRatio, 2.5f);
    const std::vector<uint8_t> head = {0x01, 0x10, 0x1F, 0x02, 0x00, 0x02,
                                       0x04, 0x40, 0x20, 0x00, 0x00};
    CHECK(req.size() == 13);
    CHECK(std::equal(head.begin(), head.end(), req.begin()));
    const uint16_t crc = modbus::crc16(req.data(), 11);
    CHECK(req[11] == (crc & 0xFF) && req[12] == (crc >> 8));

    // 写应答：01 10 1F 02 00 02 + CRC，共 8 字节
    const auto resp = withCrc({0x01, 0x10, 0x1F, 0x02, 0x00, 0x02});
    CHECK(resp.size() == 8);
    CHECK(modbus::responseFrameLength(resp.data(), 2) == 8);
    std::string err;
    CHECK(modbus::parseWriteFloatResponse(resp.data(), resp.size(), 1,
                                          modbus::kRegCurrentRatio, err));

    // 回显寄存器不符 / 地址不符 / CRC 破坏 都应失败
    err.clear();
    CHECK(!modbus::parseWriteFloatResponse(resp.data(), resp.size(), 1, modbus::kRegCurrent,
                                           err));
    err.clear();
    CHECK(!modbus::parseWriteFloatResponse(resp.data(), resp.size(), 2,
                                           modbus::kRegCurrentRatio, err));
    auto bad = resp;
    bad[7] ^= 0xFF;
    err.clear();
    CHECK(!modbus::parseWriteFloatResponse(bad.data(), bad.size(), 1,
                                           modbus::kRegCurrentRatio, err));
    CHECK(contains(err, "CRC"));

    // 03H 读应答与 10H 写应答不能互相误解析
    double v = 0.0;
    err.clear();
    CHECK(!modbus::parseReadFloatResponse(resp.data(), resp.size(), 1, v, err));
    const auto readFrame = withCrc({0x01, 0x03, 0x04, 0x40, 0x20, 0x00, 0x00});
    err.clear();
    CHECK(!modbus::parseWriteFloatResponse(readFrame.data(), readFrame.size(), 1,
                                           modbus::kRegCurrentRatio, err));
}

static void testErrorCases() {
    double value = 0.0;
    std::string error;

    // 异常响应：01 83 02 + CRC -> 5 字节，报告“非法数据地址”
    const auto exc = withCrc({0x01, 0x83, 0x02});
    CHECK(exc.size() == 5);
    CHECK(modbus::responseFrameLength(exc.data(), 3) == 0);
    CHECK(modbus::responseFrameLength(exc.data(), exc.size()) == 5);
    CHECK(!modbus::parseReadFloatResponse(exc.data(), exc.size(), 1, value, error));
    CHECK(contains(error, "非法数据地址"));

    // CRC 被破坏
    auto bad = withCrc({0x01, 0x03, 0x04, 0x41, 0x48, 0x00, 0x00});
    bad[8] ^= 0xFF;
    error.clear();
    CHECK(!modbus::parseReadFloatResponse(bad.data(), bad.size(), 1, value, error));
    CHECK(contains(error, "CRC"));

    // 地址不匹配
    error.clear();
    const auto good = withCrc({0x01, 0x03, 0x04, 0x41, 0x48, 0x00, 0x00});
    CHECK(!modbus::parseReadFloatResponse(good.data(), good.size(), 2, value, error));
    CHECK(contains(error, "地址"));

    // 非有效浮点（NaN：7F C0 00 00）
    error.clear();
    const auto nanFrame = withCrc({0x01, 0x03, 0x04, 0x7F, 0xC0, 0x00, 0x00});
    CHECK(!modbus::parseReadFloatResponse(nanFrame.data(), nanFrame.size(), 1, value, error));
    CHECK(contains(error, "浮点"));

    // 无法识别的数据：功能码 0x04 / 字节数 0
    const uint8_t garbage1[] = {0x01, 0x04, 0x00};
    CHECK(modbus::responseFrameLength(garbage1, 3) == -1);
    const uint8_t garbage2[] = {0x01, 0x03, 0x00};
    CHECK(modbus::responseFrameLength(garbage2, 3) == -1);
}

// ---------------- 超限/回落状态机 ----------------

static void testAlarmMonitor() {
    const std::string t1 = "2026-12-23 10:00:00.000";
    AlarmMonitor mon(10.0, 9.0);

    // 正常范围内的采样不产生事件
    CHECK(!mon.feed(5.0, t1).has_value());
    CHECK(!mon.feed(10.0, t1).has_value());  // 等于上限不算超限（必须“超过”）
    CHECK(mon.overCount() == 0);
    CHECK(!mon.isOverLimit());

    // 超过上限：记录 时间+电流，计数器 +1
    auto r = mon.feed(10.001, t1);
    CHECK(r.has_value());
    CHECK(r->type == AlarmRecord::Type::OverLimit);
    CHECK(r->counted);
    CHECK(mon.overCount() == 1);
    CHECK(mon.isOverLimit());
    CHECK(r->index == 1);

    // 仍在超限状态：继续高于上限或处于上下限之间都不产生新事件
    CHECK(!mon.feed(11.0, t1).has_value());
    CHECK(!mon.feed(9.5, t1).has_value());
    CHECK(mon.overCount() == 1);
    CHECK(mon.isOverLimit());

    // 回落至下限（含）：记录，不计数
    r = mon.feed(9.0, t1);
    CHECK(r.has_value());
    CHECK(r->type == AlarmRecord::Type::FallBack);
    CHECK(!r->counted);
    CHECK(mon.overCount() == 1);
    CHECK(!mon.isOverLimit());
    CHECK(r->index == 2);

    // 回落状态下的普通采样不产生事件；再次超限 -> 计数 +1
    CHECK(!mon.feed(8.0, t1).has_value());
    r = mon.feed(25.5, t1);
    CHECK(r.has_value());
    CHECK(r->type == AlarmRecord::Type::OverLimit);
    CHECK(mon.overCount() == 2);
    CHECK(r->index == 3);
    CHECK(std::fabs(r->current - 25.5) < 1e-9);
    CHECK(r->timeText == t1);

    CHECK(mon.records().size() == 3);

    // 清空
    mon.clear();
    CHECK(mon.overCount() == 0);
    CHECK(mon.records().empty());
    CHECK(!mon.isOverLimit());

    // 非有限值被忽略
    CHECK(!mon.feed(std::nan(""), t1).has_value());
    CHECK(!mon.feed(INFINITY, t1).has_value());  // 忽略后仍为正常状态: 但 INFINITY 是有限? 不是; 应被忽略
    CHECK(mon.overCount() == 0);
}

static void testAlarmMonitorRestore() {
    AlarmMonitor mon(10.0, 9.0);
    const std::string t1 = "2026-12-23 10:00:00.000";

    // 恢复一份以“超限”结尾的记录：应回到超限状态，随后回落才产生事件
    AlarmRecord a;
    a.index = 1;
    a.type = AlarmRecord::Type::OverLimit;
    a.timeText = t1;
    a.current = 12.0;
    a.counted = true;
    std::vector<AlarmRecord> recs = {a};

    mon.restore(1, recs);
    CHECK(mon.overCount() == 1);
    CHECK(mon.isOverLimit());
    CHECK(!mon.feed(10.5, t1).has_value());  // 仍处于超限中，不重复计数
    auto r = mon.feed(8.5, t1);
    CHECK(r.has_value());
    CHECK(r->type == AlarmRecord::Type::FallBack);
    CHECK(r->index == 2);
    CHECK(mon.overCount() == 1);

    // 恢复一份以“回落”结尾的记录：应为正常状态
    AlarmRecord b = a;
    b.index = 2;
    b.type = AlarmRecord::Type::FallBack;
    b.counted = false;
    mon.restore(1, {a, b});
    CHECK(!mon.isOverLimit());
    CHECK(mon.records().size() == 2);
}

int main() {
    testCrcAndRequestFrame();
    testFloatResponse();
    testWriteRatioRegister();
    testErrorCases();
    testAlarmMonitor();
    testAlarmMonitorRestore();

    std::printf("%d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
