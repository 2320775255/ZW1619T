#include "serialpoller.h"

#include "modbusrtu.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

// 监测期间阻止系统进入睡眠（但仍允许显示器息屏），避免 USB 转串口因系统睡眠
// 而断电/挂起导致 COM 口消失、通讯中断。仅 Windows 生效。
void setKeepAwake(bool on) {
#ifdef Q_OS_WIN
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
#else
    Q_UNUSED(on);
#endif
}

}  // namespace

SerialPoller::SerialPoller(QObject* parent) : QObject(parent) {
    m_pollTimer.setSingleShot(false);
    m_responseTimer.setSingleShot(true);

    connect(&m_pollTimer, &QTimer::timeout, this, &SerialPoller::onPollTimeout);
    connect(&m_responseTimer, &QTimer::timeout, this, &SerialPoller::onResponseTimeout);
    connect(&m_port, &QSerialPort::readyRead, this, &SerialPoller::onReadyRead);
    connect(&m_port, &QSerialPort::errorOccurred, this, &SerialPoller::onPortError);
}

bool SerialPoller::start(const Config& config, QString* errorOut) {
    stop();
    m_config = config;

    m_port.setPortName(config.portName);
    m_port.setBaudRate(config.baudRate);
    m_port.setDataBits(QSerialPort::Data8);
    m_port.setParity(config.parity);
    m_port.setStopBits(QSerialPort::OneStop);
    m_port.setFlowControl(QSerialPort::NoFlowControl);

    if (!m_port.open(QIODevice::ReadWrite)) {
        if (errorOut)
            *errorOut = QStringLiteral("无法打开串口 %1：%2")
                            .arg(config.portName, m_port.errorString());
        return false;
    }

    m_buffer.clear();
    m_tx = Tx::None;

    setKeepAwake(true);  // 打开串口即开始监测：阻止系统睡眠，允许息屏

    // 立即发起第一次轮询，随后按间隔周期轮询
    startTransaction(Tx::PollCurrent);
    m_pollTimer.start(qMax(50, config.pollIntervalMs));
    return true;
}

void SerialPoller::stop() {
    m_pollTimer.stop();
    m_responseTimer.stop();
    m_tx = Tx::None;
    m_buffer.clear();
    m_queue.clear();
    setKeepAwake(false);
    if (m_port.isOpen())
        m_port.close();
}

void SerialPoller::requestReadRatio() {
    if (!isRunning()) {
        emit ratioError(QStringLiteral("串口未打开，无法读取电流倍率"));
        return;
    }
    m_queue.enqueue(Op{Op::Kind::Read, 0.0});
    maybeStartQueued();
}

void SerialPoller::requestWriteRatio(double value) {
    if (!isRunning()) {
        emit ratioError(QStringLiteral("串口未打开，无法写入电流倍率"));
        return;
    }
    m_queue.enqueue(Op{Op::Kind::Write, value});
    maybeStartQueued();
}

void SerialPoller::onPollTimeout() {
    if (!m_port.isOpen() || m_tx != Tx::None)
        return;  // 上一次请求还没回完，跳过本次，避免请求堆积

    if (!m_queue.isEmpty()) {
        startQueuedOp();  // 有排队的倍率操作，优先处理
        return;
    }
    startTransaction(Tx::PollCurrent);
}

void SerialPoller::maybeStartQueued() {
    if (!m_port.isOpen() || m_tx != Tx::None || m_queue.isEmpty())
        return;
    startQueuedOp();
}

void SerialPoller::startQueuedOp() {
    const Op op = m_queue.dequeue();
    if (op.kind == Op::Kind::Read) {
        startTransaction(Tx::ReadRatio);
    } else {
        m_writeValue = op.value;
        startTransaction(Tx::WriteRatio);
    }
}

void SerialPoller::startTransaction(Tx tx) {
    m_buffer.clear();

    std::vector<uint8_t> req;
    switch (tx) {
    case Tx::PollCurrent:
        req = modbus::buildReadRequest(m_config.address, modbus::kRegCurrent,
                                       modbus::kFloatRegCount);
        break;
    case Tx::ReadRatio:
        req = modbus::buildReadRequest(m_config.address, modbus::kRegCurrentRatio,
                                       modbus::kFloatRegCount);
        break;
    case Tx::WriteRatio:
        req = modbus::buildWriteFloatRequest(m_config.address, modbus::kRegCurrentRatio,
                                             static_cast<float>(m_writeValue));
        break;
    case Tx::None:
        return;
    }

    const qint64 written = m_port.write(reinterpret_cast<const char*>(req.data()),
                                        static_cast<qint64>(req.size()));
    if (written != static_cast<qint64>(req.size())) {
        const QString msg = QStringLiteral("串口写入失败：%1").arg(m_port.errorString());
        if (tx == Tx::PollCurrent)
            emit commError(msg);
        else
            emit ratioError(msg);
        m_tx = Tx::None;
        maybeStartQueued();
        return;
    }

    m_tx = tx;
    m_responseTimer.start(qMax(50, m_config.responseTimeoutMs));
}

void SerialPoller::onResponseTimeout() {
    if (m_tx == Tx::None)
        return;
    const QString timeoutMsg =
        QStringLiteral("仪表响应超时（%1 ms 内未收到完整响应）").arg(m_config.responseTimeoutMs);
    if (m_tx == Tx::PollCurrent)
        emit commError(timeoutMsg);
    else
        emit ratioError(timeoutMsg + ((m_tx == Tx::ReadRatio) ? QStringLiteral("（读电流倍率）")
                                                              : QStringLiteral("（写电流倍率）")));
    finishTransaction();
    maybeStartQueued();
}

void SerialPoller::onReadyRead() {
    m_buffer.append(m_port.readAll());

    while (m_buffer.size() > 0) {
        const auto* data = reinterpret_cast<const uint8_t*>(m_buffer.constData());
        const int frameLen = modbus::responseFrameLength(data, static_cast<size_t>(m_buffer.size()));
        if (frameLen == 0)
            break;  // 数据还不完整，继续等待
        if (frameLen < 0) {
            if (m_tx == Tx::PollCurrent)
                emit commError(QStringLiteral("收到无法识别的数据帧，已丢弃缓冲区"));
            else
                emit ratioError(QStringLiteral("收到无法识别的数据帧"));
            finishTransaction();
            maybeStartQueued();
            break;
        }
        if (m_buffer.size() < frameLen)
            break;  // 尚未收全整帧

        double amps = 0.0;
        std::string error;
        switch (m_tx) {
        case Tx::PollCurrent: {
            const bool ok = modbus::parseReadFloatResponse(data, static_cast<size_t>(frameLen),
                                                           m_config.address, amps, error);
            if (ok)
                emit currentReceived(amps);
            else
                emit commError(QString::fromStdString(error));
            break;
        }
        case Tx::ReadRatio: {
            const bool ok = modbus::parseReadFloatResponse(data, static_cast<size_t>(frameLen),
                                                           m_config.address, amps, error);
            if (ok)
                emit ratioReceived(amps);
            else
                emit ratioError(QString::fromStdString(error));
            break;
        }
        case Tx::WriteRatio: {
            const bool ok = modbus::parseWriteFloatResponse(data, static_cast<size_t>(frameLen),
                                                            m_config.address,
                                                            modbus::kRegCurrentRatio, error);
            if (ok)
                emit ratioWriteSucceeded(m_writeValue);
            else
                emit ratioError(QString::fromStdString(error));
            break;
        }
        case Tx::None:
            break;
        }

        finishTransaction();  // 每次事务只处理一帧响应
        maybeStartQueued();
        break;
    }
}

void SerialPoller::onPortError(QSerialPort::SerialPortError error) {
    if (error == QSerialPort::NoError || error == QSerialPort::TimeoutError)
        return;

    // 读写过程中串口消失（例如 USB 转串口线被拔出）
    if (error == QSerialPort::ResourceError || error == QSerialPort::DeviceNotFoundError ||
        error == QSerialPort::PermissionError) {
        const QString msg = m_port.errorString();
        const bool wasOpen = m_port.isOpen();
        stop();
        if (wasOpen)
            emit connectionLost(QStringLiteral("串口连接中断：%1").arg(msg));
    }
}

void SerialPoller::finishTransaction() {
    m_responseTimer.stop();
    m_tx = Tx::None;
    m_buffer.clear();
}
