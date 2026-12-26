// 集成自测（仅类 Unix 平台，Windows 下不参与构建）：
// 用伪终端(pty)模拟一台 ZW1619 仪表，端到端验证
//   SerialPoller 发帧 -> 仪表回帧 -> 帧解析 -> AlarmMonitor 事件/计数
// 以及电流倍率的读回/写入（03H/10H 操作 0x1F02），
// 还有一次“仪表不应答 -> 超时上报 -> 下一轮自动恢复”的容错路径。

#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#include "alarmmonitor.h"
#include "modbusrtu.h"
#include "serialpoller.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

static std::vector<uint8_t> withCrc(std::vector<uint8_t> body) {
    const uint16_t crc = modbus::crc16(body.data(), body.size());
    body.push_back(static_cast<uint8_t>(crc & 0xFF));
    body.push_back(static_cast<uint8_t>(crc >> 8));
    return body;
}

// 组 03H 读浮点应答帧：01 03 04 + 4 字节大端浮点 + CRC
static std::vector<uint8_t> floatReadResponse(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return withCrc({0x01, 0x03, 0x04, static_cast<uint8_t>(bits >> 24),
                    static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
                    static_cast<uint8_t>(bits)});
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    // ---------- 建立 pty 主从端 ----------
    const int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0) {
        std::perror("posix_openpt");
        return 2;
    }
    if (grantpt(master) != 0 || unlockpt(master) != 0) {
        std::perror("grantpt/unlockpt");
        return 2;
    }
    const char* slaveName = ptsname(master);
    if (!slaveName) {
        std::perror("ptsname");
        return 2;
    }

    // ---------- 模拟仪表 ----------
    // 电流轮询依次应答 5.0、12.5、9.5、8.0、11.0，之后一直应答 11.0；
    // 第 6 次电流轮询故意不应答，用于验证超时与自动恢复。
    // 同时支持：03H 读 0x1F02 返回 meterRatio；10H 写 0x1F02 更新 meterRatio。
    const std::vector<double> seq = {5.0, 12.5, 9.5, 8.0, 11.0};
    int curReqCount = 0;  // 电流轮询请求计数
    int badFrames = 0;    // 上位机发来的请求帧与预期不符
    double meterRatio = 1.0;
    QByteArray rx;

    QSocketNotifier notifier(master, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, [&]() {
        char buf[128];
        const ssize_t n = ::read(master, buf, sizeof(buf));
        if (n > 0)
            rx.append(buf, static_cast<int>(n));

        while (rx.size() >= 2) {
            const uint8_t func = static_cast<uint8_t>(rx.at(1));

            if (func == 0x03 && rx.size() >= 8) {
                const QByteArray frame = rx.left(8);
                rx.remove(0, 8);
                const auto* f = reinterpret_cast<const uint8_t*>(frame.constData());
                const uint16_t reg = static_cast<uint16_t>((f[2] << 8) | f[3]);
                const uint16_t crc = modbus::crc16(f, 6);
                if (crc != static_cast<uint16_t>(f[6] | (f[7] << 8)) || f[0] != 0x01 ||
                    f[4] != 0x00 || f[5] != 0x02)
                    ++badFrames;

                double value = 0.0;
                if (reg == modbus::kRegCurrent) {
                    const int idx = curReqCount++;
                    if (idx == 5)
                        continue;  // 第 6 次电流轮询不应答，触发上位机超时
                    value = seq[idx < static_cast<int>(seq.size())
                                    ? static_cast<size_t>(idx)
                                    : seq.size() - 1];
                } else if (reg == modbus::kRegCurrentRatio) {
                    value = meterRatio;
                } else {
                    ++badFrames;
                    continue;
                }
                const auto resp = floatReadResponse(static_cast<float>(value));
                (void)::write(master, resp.data(), resp.size());
            } else if (func == 0x10 && rx.size() >= 13) {
                const QByteArray frame = rx.left(13);
                rx.remove(0, 13);
                const auto* f = reinterpret_cast<const uint8_t*>(frame.constData());
                const uint16_t reg = static_cast<uint16_t>((f[2] << 8) | f[3]);
                const uint16_t crc = modbus::crc16(f, 11);
                if (crc != static_cast<uint16_t>(f[11] | (f[12] << 8)) || f[0] != 0x01 ||
                    reg != modbus::kRegCurrentRatio || f[4] != 0x00 || f[5] != 0x02 ||
                    f[6] != 0x04)
                    ++badFrames;
                const uint32_t bits = (static_cast<uint32_t>(f[7]) << 24) |
                                      (static_cast<uint32_t>(f[8]) << 16) |
                                      (static_cast<uint32_t>(f[9]) << 8) |
                                      static_cast<uint32_t>(f[10]);
                float fv = 0.0f;
                std::memcpy(&fv, &bits, sizeof(fv));
                meterRatio = fv;
                const auto resp = withCrc({0x01, 0x10, 0x1F, 0x02, 0x00, 0x02});
                (void)::write(master, resp.data(), resp.size());
            } else if (func != 0x03 && func != 0x10) {
                ++badFrames;
                rx.clear();
                break;
            } else {
                break;  // 帧未收全，等待后续字节
            }
        }
    });

    // ---------- 上位机侧 ----------
    SerialPoller poller;
    AlarmMonitor monitor(10.0, 9.0);

    int received = 0;
    int commErrors = 0;
    int ratioErrors = 0;
    std::vector<double> ratioReads;
    std::vector<double> ratioWrites;

    QObject::connect(&poller, &SerialPoller::currentReceived, [&](double amps) {
        ++received;
        monitor.feed(amps, "test");
    });
    QObject::connect(&poller, &SerialPoller::commError, [&](const QString& msg) {
        ++commErrors;
        std::printf("commError: %s\n", msg.toUtf8().constData());
    });
    QObject::connect(&poller, &SerialPoller::ratioReceived,
                     [&](double v) { ratioReads.push_back(v); });
    QObject::connect(&poller, &SerialPoller::ratioWriteSucceeded,
                     [&](double v) { ratioWrites.push_back(v); });
    QObject::connect(&poller, &SerialPoller::ratioError, [&](const QString& msg) {
        ++ratioErrors;
        std::printf("ratioError: %s\n", msg.toUtf8().constData());
    });

    SerialPoller::Config cfg;
    cfg.portName = QString::fromLocal8Bit(slaveName);
    cfg.baudRate = 9600;
    cfg.address = 1;
    cfg.pollIntervalMs = 100;
    cfg.responseTimeoutMs = 200;

    QString err;
    if (!poller.start(cfg, &err)) {
        std::printf("FAIL start: %s\n", err.toUtf8().constData());
        return 1;
    }

    // 倍率操作时间线：50ms 读回（应为 1.0）；150ms 写入 2.5；250ms 再读回（应为 2.5）
    QTimer::singleShot(50, &app, [&]() { poller.requestReadRatio(); });
    QTimer::singleShot(150, &app, [&]() { poller.requestWriteRatio(2.5); });
    QTimer::singleShot(250, &app, [&]() { poller.requestReadRatio(); });

    // 1100 ms 结束：电流 5 次采样（0~400ms）、第 6 次超时（~600ms 判定）、
    // 之后恢复应答并继续轮询。
    QTimer::singleShot(1100, &app, [&]() {
        poller.stop();

        CHECK(badFrames == 0);   // 上位机发出的所有请求帧都符合预期
        CHECK(received >= 6);    // 至少收到 5.0/12.5/9.5/8.0/11.0 及恢复后的应答
        CHECK(commErrors == 1);  // 恰好一次超时上报
        CHECK(monitor.overCount() == 2);
        CHECK(monitor.records().size() == 3);
        if (monitor.records().size() == 3) {
            const auto& r = monitor.records();
            CHECK(r[0].type == AlarmRecord::Type::OverLimit);  // 12.5 A 超过 10 A
            CHECK(r[0].counted);
            CHECK(r[1].type == AlarmRecord::Type::FallBack);   // 8.0 A <= 9 A
            CHECK(!r[1].counted);
            CHECK(r[2].type == AlarmRecord::Type::OverLimit);  // 11.0 A 再次超限
            CHECK(r[2].counted);
            CHECK(r[0].current == 12.5);
            CHECK(r[1].current == 8.0);
            CHECK(r[2].current == 11.0);
        }

        // 电流倍率读回/写入
        CHECK(ratioErrors == 0);
        CHECK(ratioWrites.size() == 1);
        if (!ratioWrites.empty())
            CHECK(ratioWrites[0] == 2.5);
        CHECK(std::fabs(meterRatio - 2.5) < 1e-4);  // 仪表内部已更新为主机写入值
        CHECK(ratioReads.size() == 2);
        if (ratioReads.size() == 2) {
            CHECK(std::fabs(ratioReads[0] - 1.0) < 1e-4);  // 写入前读回默认倍率
            CHECK(std::fabs(ratioReads[1] - 2.5) < 1e-4);  // 写入后读回新倍率
        }

        app.quit();
    });

    app.exec();
    ::close(master);

    std::printf("%d checks, %d failure(s), %d current requests\n", g_checks, g_failures,
                curReqCount);
    return g_failures == 0 ? 0 : 1;
}
