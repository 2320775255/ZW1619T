#pragma once

// 串口轮询器：通过 RS232 以 Modbus RTU 协议与 ZW1619 单相电流表通讯。
//
// 事务模型（同一时刻只允许一个在途请求，由 m_tx 表示）：
//   - PollCurrent : 周期轮询，03H 读 0x1002 起 2 个寄存器（单相电流）；
//   - ReadRatio   : 03H 读 0x1F02 起 2 个寄存器（电流倍率），由 requestReadRatio() 触发；
//   - WriteRatio  : 10H 写 0x1F02 电流倍率，由 requestWriteRatio() 触发；
// 倍率读写请求进入队列，按顺序在当前事务结束后立即执行；空闲时由定时器驱动轮询。
//
// 响应超时 / CRC 错误 / 仪表异常码通过信号上报（轮询错误 -> commError，
// 倍率操作错误 -> ratioError），不中断轮询；串口被拔出等致命错误通过
// connectionLost 上报。

#include <QByteArray>
#include <QObject>
#include <QQueue>
#include <QSerialPort>
#include <QString>
#include <QTimer>

class SerialPoller : public QObject {
    Q_OBJECT
public:
    struct Config {
        QString portName;                                  // 如 "COM3"
        qint32 baudRate = 9600;                            // 波特率
        QSerialPort::Parity parity = QSerialPort::NoParity; // 校验位（数据位 8、停止位 1 固定）
        uint8_t address = 1;                               // 仪表通讯地址
        int pollIntervalMs = 1000;                         // 轮询间隔（ms）
        int responseTimeoutMs = 300;                       // 单次响应超时（ms）
    };

    explicit SerialPoller(QObject* parent = nullptr);

    // 打开串口并开始轮询。失败返回 false，并通过 errorOut 给出原因。
    bool start(const Config& config, QString* errorOut = nullptr);
    void stop();
    bool isRunning() const { return m_port.isOpen(); }

    // 请求读回仪表中的电流倍率（需串口已打开）。完成后发 ratioReceived。
    void requestReadRatio();
    // 请求把电流倍率写入仪表（需串口已打开）。完成后发 ratioWriteSucceeded。
    void requestWriteRatio(double value);

signals:
    void currentReceived(double amps);            // 成功读到一次电流（A）
    void commError(const QString& message);       // 单次轮询通讯失败（超时/CRC/异常码）
    void connectionLost(const QString& message);  // 串口连接丢失（被拔出等）

    void ratioReceived(double value);             // 电流倍率读回成功
    void ratioWriteSucceeded(double value);       // 电流倍率写入成功
    void ratioError(const QString& message);      // 电流倍率读/写失败（含未打开串口）

private slots:
    void onPollTimeout();
    void onResponseTimeout();
    void onReadyRead();
    void onPortError(QSerialPort::SerialPortError error);

private:
    enum class Tx { None, PollCurrent, ReadRatio, WriteRatio };
    struct Op {
        enum class Kind { Read, Write };
        Kind kind = Kind::Read;
        double value = 0.0;  // Write 时的倍率值
    };

    void startTransaction(Tx tx);      // 发送当前事务的请求帧并启动响应超时定时器
    void maybeStartQueued();           // 空闲且有排队操作时立即启动下一个
    void startQueuedOp();
    void finishTransaction();          // 结束当前事务（清缓冲、停超时定时器）

    QSerialPort m_port;
    QTimer m_pollTimer;
    QTimer m_responseTimer;
    QByteArray m_buffer;
    Config m_config;
    Tx m_tx = Tx::None;
    double m_writeValue = 0.0;  // 当前 WriteRatio 事务要写入的值
    QQueue<Op> m_queue;         // 待执行的倍率读/写请求
};
