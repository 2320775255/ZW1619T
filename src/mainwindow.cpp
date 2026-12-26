#include "mainwindow.h"

#include <QAbstractItemView>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSerialPortInfo>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QVBoxLayout>

#include "serialpoller.h"

namespace {
const char* kColorGreen = "#27ae60";
const char* kColorRed = "#c0392b";
const char* kColorBlue = "#2980b9";
const char* kColorGray = "#95a5a6";
}  // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), m_monitor(10.0, 9.0), m_poller(new SerialPoller(this)) {
    setWindowTitle(QStringLiteral("ZW1619 单相电流超限监测"));
    resize(1100, 680);

    buildUi();
    loadSettings();
    loadRecords();
    refreshPorts();

    connect(m_poller, &SerialPoller::currentReceived, this, &MainWindow::onCurrentReceived);
    connect(m_poller, &SerialPoller::commError, this, &MainWindow::onCommError);
    connect(m_poller, &SerialPoller::connectionLost, this, &MainWindow::onConnectionLost);
    connect(m_poller, &SerialPoller::ratioReceived, this, &MainWindow::onRatioReceived);
    connect(m_poller, &SerialPoller::ratioWriteSucceeded, this, &MainWindow::onRatioWritten);
    connect(m_poller, &SerialPoller::ratioError, this, &MainWindow::onRatioError);

    setStateLabel(QStringLiteral("未连接"), kColorGray);
}

MainWindow::~MainWindow() {
    // 析构前先断开轮询器信号，避免退出过程中触发界面更新或弹窗
    m_poller->disconnect(this);
    if (m_poller->isRunning())
        m_poller->stop();
}

// ============================ 界面构建 ============================

void MainWindow::buildUi() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QHBoxLayout(central);
    rootLayout->setContentsMargins(12, 12, 12, 12);
    rootLayout->setSpacing(12);

    // ---------------- 左侧：设置 + 状态 ----------------
    auto* leftWidget = new QWidget(central);
    leftWidget->setFixedWidth(370);
    auto* leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(12);

    // ---- 串口设置 ----
    auto* serialGroup = new QGroupBox(QStringLiteral("串口设置"), leftWidget);
    auto* serialForm = new QFormLayout(serialGroup);
    serialForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_portCombo = new QComboBox(serialGroup);
    m_portCombo->setMinimumWidth(180);
    m_refreshButton = new QPushButton(QStringLiteral("刷新"), serialGroup);
    m_refreshButton->setFixedWidth(56);
    auto* portRow = new QHBoxLayout;
    portRow->setSpacing(6);
    portRow->addWidget(m_portCombo, 1);
    portRow->addWidget(m_refreshButton);
    serialForm->addRow(QStringLiteral("串口："), portRow);

    m_baudCombo = new QComboBox(serialGroup);
    for (int baud : {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200})
        m_baudCombo->addItem(QString::number(baud), baud);
    m_baudCombo->setCurrentIndex(m_baudCombo->findData(9600));
    serialForm->addRow(QStringLiteral("波特率："), m_baudCombo);

    m_parityCombo = new QComboBox(serialGroup);
    m_parityCombo->addItem(QStringLiteral("无校验"), static_cast<int>(QSerialPort::NoParity));
    m_parityCombo->addItem(QStringLiteral("偶校验"), static_cast<int>(QSerialPort::EvenParity));
    m_parityCombo->addItem(QStringLiteral("奇校验"), static_cast<int>(QSerialPort::OddParity));
    serialForm->addRow(QStringLiteral("校验位："), m_parityCombo);

    m_addressSpin = new QSpinBox(serialGroup);
    m_addressSpin->setRange(1, 247);
    m_addressSpin->setValue(1);
    serialForm->addRow(QStringLiteral("仪表地址："), m_addressSpin);

    m_intervalSpin = new QSpinBox(serialGroup);
    m_intervalSpin->setRange(100, 60000);
    m_intervalSpin->setSingleStep(100);
    m_intervalSpin->setValue(1000);
    m_intervalSpin->setSuffix(QStringLiteral(" ms"));
    serialForm->addRow(QStringLiteral("轮询间隔："), m_intervalSpin);

    m_portButton = new QPushButton(QStringLiteral("打开串口"), serialGroup);
    m_portButton->setMinimumHeight(34);
    serialForm->addRow(QString(), m_portButton);

    leftLayout->addWidget(serialGroup);

    // ---- 阈值设置 ----
    auto* limitGroup = new QGroupBox(QStringLiteral("超限判定阈值"), leftWidget);
    auto* limitForm = new QFormLayout(limitGroup);
    limitForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_upperSpin = new QDoubleSpinBox(limitGroup);
    m_upperSpin->setRange(0.001, 99999.0);
    m_upperSpin->setDecimals(3);
    m_upperSpin->setSingleStep(0.1);
    m_upperSpin->setSuffix(QStringLiteral(" A"));
    m_upperSpin->setValue(10.0);
    limitForm->addRow(QStringLiteral("超限上限："), m_upperSpin);

    m_lowerSpin = new QDoubleSpinBox(limitGroup);
    m_lowerSpin->setRange(0.0, 99999.0);
    m_lowerSpin->setDecimals(3);
    m_lowerSpin->setSingleStep(0.1);
    m_lowerSpin->setSuffix(QStringLiteral(" A"));
    m_lowerSpin->setValue(9.0);
    limitForm->addRow(QStringLiteral("回落下限："), m_lowerSpin);

    auto* hint = new QLabel(
        QStringLiteral("电流 > 上限：记录该时刻电流，超限计数 +1，进入超限状态\n"
                       "电流 ≤ 下限：记录回落时刻电流，回到正常状态，不计数"),
        limitGroup);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #7f8c8d; font-size: 12px;"));
    limitForm->addRow(hint);

    leftLayout->addWidget(limitGroup);

    // ---- 电流配置（仪表寄存器 0x1F02 电流倍率）----
    auto* ratioGroup = new QGroupBox(QStringLiteral("电流配置"), leftWidget);
    auto* ratioForm = new QFormLayout(ratioGroup);
    ratioForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_ratioSpin = new QDoubleSpinBox(ratioGroup);
    m_ratioSpin->setRange(0.0001, 99999.0);
    m_ratioSpin->setDecimals(4);
    m_ratioSpin->setSingleStep(0.1);
    m_ratioSpin->setValue(1.0);
    ratioForm->addRow(QStringLiteral("电流倍率："), m_ratioSpin);

    auto* ratioButtons = new QHBoxLayout;
    ratioButtons->setSpacing(6);
    m_ratioReadButton = new QPushButton(QStringLiteral("从仪表读回"), ratioGroup);
    m_ratioWriteButton = new QPushButton(QStringLiteral("写入仪表"), ratioGroup);
    m_ratioReadButton->setEnabled(false);
    m_ratioWriteButton->setEnabled(false);
    ratioButtons->addWidget(m_ratioReadButton);
    ratioButtons->addWidget(m_ratioWriteButton);
    ratioForm->addRow(QString(), ratioButtons);

    auto* ratioHint = new QLabel(
        QStringLiteral("写入仪表寄存器 0x1F02（电流倍率），由仪表自行换算电流，"
                       "本软件只负责写入与读回。"),
        ratioGroup);
    ratioHint->setWordWrap(true);
    ratioHint->setStyleSheet(QStringLiteral("color: #7f8c8d; font-size: 12px;"));
    ratioForm->addRow(ratioHint);

    leftLayout->addWidget(ratioGroup);

    // ---- 当前状态 ----
    auto* statusGroup = new QGroupBox(QStringLiteral("当前状态"), leftWidget);
    auto* statusForm = new QFormLayout(statusGroup);
    statusForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_currentLabel = new QLabel(QStringLiteral("---- A"), statusGroup);
    {
        QFont f = m_currentLabel->font();
        f.setPointSize(22);
        f.setBold(true);
        m_currentLabel->setFont(f);
        m_currentLabel->setStyleSheet(QStringLiteral("color: #2c3e50;"));
    }
    statusForm->addRow(QStringLiteral("当前电流："), m_currentLabel);

    m_stateLabel = new QLabel(QStringLiteral("未连接"), statusGroup);
    m_stateLabel->setAlignment(Qt::AlignCenter);
    m_stateLabel->setMinimumWidth(110);
    statusForm->addRow(QStringLiteral("运行状态："), m_stateLabel);

    m_counterLabel = new QLabel(QStringLiteral("0"), statusGroup);
    {
        QFont f = m_counterLabel->font();
        f.setPointSize(18);
        f.setBold(true);
        m_counterLabel->setFont(f);
        m_counterLabel->setStyleSheet(QStringLiteral("color: %1;").arg(kColorRed));
    }
    statusForm->addRow(QStringLiteral("超限次数："), m_counterLabel);

    m_updateTimeLabel = new QLabel(QStringLiteral("最后更新：--"), statusGroup);
    m_updateTimeLabel->setStyleSheet(QStringLiteral("color: #7f8c8d; font-size: 12px;"));
    statusForm->addRow(m_updateTimeLabel);

    leftLayout->addWidget(statusGroup);
    leftLayout->addStretch(1);
    rootLayout->addWidget(leftWidget);

    // ---------------- 右侧：事件记录 ----------------
    auto* rightWidget = new QWidget(central);
    auto* rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(8);

    auto* toolbar = new QHBoxLayout;
    auto* recTitle = new QLabel(QStringLiteral("事件记录"), rightWidget);
    {
        QFont f = recTitle->font();
        f.setPointSize(12);
        f.setBold(true);
        recTitle->setFont(f);
    }
    toolbar->addWidget(recTitle);
    toolbar->addStretch(1);
    m_exportButton = new QPushButton(QStringLiteral("导出 CSV"), rightWidget);
    m_clearButton = new QPushButton(QStringLiteral("清空记录"), rightWidget);
    toolbar->addWidget(m_exportButton);
    toolbar->addWidget(m_clearButton);
    rightLayout->addLayout(toolbar);

    m_table = new QTableWidget(0, 5, rightWidget);
    m_table->setHorizontalHeaderLabels({QStringLiteral("序号"), QStringLiteral("类型"),
                                        QStringLiteral("时间"), QStringLiteral("电流 (A)"),
                                        QStringLiteral("是否计数")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setAlternatingRowColors(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    rightLayout->addWidget(m_table, 1);

    rootLayout->addWidget(rightWidget, 1);
    setCentralWidget(central);
    statusBar()->showMessage(QStringLiteral("就绪"));

    // ---- 信号连接 ----
    connect(m_refreshButton, &QPushButton::clicked, this, &MainWindow::refreshPorts);
    connect(m_portButton, &QPushButton::clicked, this, &MainWindow::togglePort);
    connect(m_upperSpin, &QDoubleSpinBox::valueChanged, this, &MainWindow::onLimitsChanged);
    connect(m_lowerSpin, &QDoubleSpinBox::valueChanged, this, &MainWindow::onLimitsChanged);
    connect(m_exportButton, &QPushButton::clicked, this, &MainWindow::exportCsv);
    connect(m_clearButton, &QPushButton::clicked, this, &MainWindow::clearRecords);
    connect(m_ratioReadButton, &QPushButton::clicked, this, &MainWindow::onRatioRead);
    connect(m_ratioWriteButton, &QPushButton::clicked, this, &MainWindow::onRatioWrite);
}

// ============================ 串口控制 ============================

void MainWindow::refreshPorts() {
    const QString previous = m_portCombo->currentData().toString();
    m_portCombo->clear();

    const auto ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& info : ports) {
        QString text = info.portName();
        if (!info.description().isEmpty())
            text += QStringLiteral(" — %1").arg(info.description());
        m_portCombo->addItem(text, info.portName());
    }

    int idx = m_portCombo->findData(previous);
    if (idx < 0 && !previous.isEmpty()) {
        // 上次选择的串口当前不在线：仍保留在列表中并提示
        m_portCombo->addItem(QStringLiteral("%1（未检测到）").arg(previous), previous);
        idx = m_portCombo->count() - 1;
    }
    if (idx >= 0)
        m_portCombo->setCurrentIndex(idx);

    if (ports.isEmpty())
        statusBar()->showMessage(QStringLiteral("未检测到可用串口，请检查连接后点击“刷新”"), 3000);
}

void MainWindow::togglePort() {
    if (m_poller->isRunning()) {
        m_poller->stop();
        setPortUiEnabled(false);
        resetLiveDisplay();
        setStateLabel(QStringLiteral("未连接"), kColorGray);
        statusBar()->showMessage(QStringLiteral("串口已关闭"));
        return;
    }

    const QString portName = m_portCombo->currentData().toString();
    if (portName.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("未发现可用串口，请检查连接后点击“刷新”。"));
        return;
    }

    SerialPoller::Config cfg;
    cfg.portName = portName;
    cfg.baudRate = m_baudCombo->currentData().toInt();
    cfg.parity = static_cast<QSerialPort::Parity>(m_parityCombo->currentData().toInt());
    cfg.address = static_cast<uint8_t>(m_addressSpin->value());
    cfg.pollIntervalMs = m_intervalSpin->value();

    QString error;
    if (!m_poller->start(cfg, &error)) {
        QMessageBox::warning(this, QStringLiteral("打开串口失败"), error);
        return;
    }

    setPortUiEnabled(true);
    setStateLabel(QStringLiteral("等待数据"), kColorBlue);
    statusBar()->showMessage(QStringLiteral("已打开 %1，开始轮询").arg(portName));
    saveSettings();
}

void MainWindow::setPortUiEnabled(bool running) {
    m_portButton->setText(running ? QStringLiteral("关闭串口") : QStringLiteral("打开串口"));
    m_portCombo->setEnabled(!running);
    m_refreshButton->setEnabled(!running);
    m_baudCombo->setEnabled(!running);
    m_parityCombo->setEnabled(!running);
    m_addressSpin->setEnabled(!running);
    m_intervalSpin->setEnabled(!running);
    m_ratioReadButton->setEnabled(running);
    m_ratioWriteButton->setEnabled(running);
}

void MainWindow::resetLiveDisplay() {
    m_currentLabel->setText(QStringLiteral("---- A"));
    m_updateTimeLabel->setText(QStringLiteral("最后更新：--"));
}

// ============================ 数据与事件 ============================

void MainWindow::onCurrentReceived(double amps) {
    m_currentLabel->setText(QStringLiteral("%1 A").arg(amps, 0, 'f', 3));
    const QDateTime now = QDateTime::currentDateTime();
    m_updateTimeLabel->setText(QStringLiteral("最后更新：%1").arg(now.toString("HH:mm:ss")));

    const std::string timeText = now.toString("yyyy-MM-dd HH:mm:ss.zzz").toStdString();
    const auto record = m_monitor.feed(amps, timeText);
    if (record) {
        appendRecordToTable(*record);
        updateCounterUi();
        saveRecords();
        if (record->type == AlarmRecord::Type::OverLimit)
            statusBar()->showMessage(QStringLiteral("超限告警：电流 %1 A，累计超限 %2 次")
                                         .arg(record->current, 0, 'f', 3)
                                         .arg(m_monitor.overCount()),
                                     5000);
        else
            statusBar()->showMessage(QStringLiteral("电流已回落至下限以下：%1 A")
                                         .arg(record->current, 0, 'f', 3),
                                     5000);
    }

    if (m_monitor.isOverLimit())
        setStateLabel(QStringLiteral("超限"), kColorRed);
    else
        setStateLabel(QStringLiteral("正常"), kColorGreen);
}

void MainWindow::onCommError(const QString& message) {
    statusBar()->showMessage(message, 3000);
}

void MainWindow::onConnectionLost(const QString& message) {
    setPortUiEnabled(false);
    resetLiveDisplay();
    setStateLabel(QStringLiteral("未连接"), kColorGray);
    QMessageBox::warning(this, QStringLiteral("串口连接中断"), message);
}

// ============================ 电流配置（仪表电流倍率） ============================

void MainWindow::onRatioRead() {
    statusBar()->showMessage(QStringLiteral("正在从仪表读回电流倍率…"));
    m_poller->requestReadRatio();
}

void MainWindow::onRatioWrite() {
    const double value = m_ratioSpin->value();
    statusBar()->showMessage(
        QStringLiteral("正在把电流倍率 %1 写入仪表…").arg(QString::number(value, 'f', 4)));
    m_poller->requestWriteRatio(value);
}

void MainWindow::onRatioReceived(double value) {
    m_ratioSpin->setValue(value);
    statusBar()->showMessage(
        QStringLiteral("已从仪表读回电流倍率：%1").arg(QString::number(value, 'f', 4)), 5000);
}

void MainWindow::onRatioWritten(double value) {
    statusBar()->showMessage(
        QStringLiteral("电流倍率已写入仪表：%1").arg(QString::number(value, 'f', 4)), 5000);
}

void MainWindow::onRatioError(const QString& message) {
    statusBar()->showMessage(QStringLiteral("电流倍率操作失败：%1").arg(message), 5000);
}

void MainWindow::onLimitsChanged() {
    double upper = m_upperSpin->value();
    double lower = m_lowerSpin->value();
    if (upper <= lower) {
        // 保持 下限 < 上限：自动修正另一方
        if (sender() == m_upperSpin) {
            const QSignalBlocker blocker(m_lowerSpin);
            lower = qMax(0.0, upper - 0.001);
            m_lowerSpin->setValue(lower);
        } else {
            const QSignalBlocker blocker(m_upperSpin);
            upper = lower + 0.001;
            m_upperSpin->setValue(upper);
        }
    }
    m_monitor.setLimits(m_upperSpin->value(), m_lowerSpin->value());
    saveSettings();
}

void MainWindow::appendRecordToTable(const AlarmRecord& record) {
    const int row = m_table->rowCount();
    m_table->insertRow(row);

    const QString texts[5] = {
        QString::number(record.index),
        QString::fromUtf8(record.typeText()),
        QString::fromStdString(record.timeText),
        QString::number(record.current, 'f', 3),
        record.counted ? QStringLiteral("是") : QStringLiteral("否"),
    };
    for (int col = 0; col < 5; ++col) {
        auto* item = new QTableWidgetItem(texts[col]);
        item->setTextAlignment(Qt::AlignCenter);
        if (col == 1) {
            item->setForeground(record.type == AlarmRecord::Type::OverLimit
                                    ? QColor(kColorRed)
                                    : QColor(kColorGreen));
        }
        m_table->setItem(row, col, item);
    }
    m_table->scrollToBottom();
}

void MainWindow::updateCounterUi() {
    m_counterLabel->setText(QString::number(m_monitor.overCount()));
}

void MainWindow::setStateLabel(const QString& text, const QString& color) {
    m_stateLabel->setText(text);
    m_stateLabel->setStyleSheet(
        QStringLiteral("QLabel { background-color: %1; color: white; padding: 4px 10px; "
                       "border-radius: 4px; font-weight: bold; }")
            .arg(color));
}

// ============================ CSV 导出 / 清空 ============================

void MainWindow::exportCsv() {
    if (m_monitor.records().empty()) {
        QMessageBox::information(this, QStringLiteral("导出 CSV"),
                                 QStringLiteral("当前没有可导出的记录。"));
        return;
    }

    const QString defaultPath = QDir(QDir::homePath())
                                    .filePath(QStringLiteral("电流记录_%1.csv")
                                                  .arg(QDateTime::currentDateTime().toString(
                                                      "yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出 CSV"), defaultPath,
                                                QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(".csv", Qt::CaseInsensitive))
        path += ".csv";

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"),
                             QStringLiteral("无法写入文件：\n%1\n%2").arg(path, file.errorString()));
        return;
    }

    QByteArray out;
    out += "\xEF\xBB\xBF";  // UTF-8 BOM，保证 Excel 打开中文不乱码
    out += QStringLiteral("序号,类型,时间,电流(A),是否计数\r\n").toUtf8();
    for (const AlarmRecord& r : m_monitor.records()) {
        out += QStringLiteral("%1,%2,%3,%4,%5\r\n")
                   .arg(r.index)
                   .arg(QString::fromUtf8(r.typeText()))
                   .arg(QString::fromStdString(r.timeText))
                   .arg(QString::number(r.current, 'f', 3))
                   .arg(r.counted ? QStringLiteral("是") : QStringLiteral("否"))
                   .toUtf8();
    }
    file.write(out);
    file.close();

    statusBar()->showMessage(QStringLiteral("已导出 %1 条记录到 %2")
                                 .arg(m_monitor.records().size())
                                 .arg(path),
                             5000);
}

void MainWindow::clearRecords() {
    const auto answer = QMessageBox::question(
        this, QStringLiteral("清空记录"),
        QStringLiteral("确定清空全部事件记录，并把超限计数归零吗？\n（当前串口连接与阈值设置不受影响）"));
    if (answer != QMessageBox::Yes)
        return;

    m_monitor.clear();
    m_table->setRowCount(0);
    updateCounterUi();
    saveRecords();
    statusBar()->showMessage(QStringLiteral("记录已清空"), 3000);
}

// ============================ 配置持久化 ============================

void MainWindow::loadSettings() {
    QSettings s;

    const QString port = s.value(QStringLiteral("serial/port")).toString();
    if (!port.isEmpty())
        m_portCombo->addItem(port, port);  // 占位，refreshPorts() 会重建列表

    const int baudIdx = m_baudCombo->findData(s.value(QStringLiteral("serial/baud"), 9600).toInt());
    if (baudIdx >= 0)
        m_baudCombo->setCurrentIndex(baudIdx);

    const int parityIdx = m_parityCombo->findData(
        s.value(QStringLiteral("serial/parity"), static_cast<int>(QSerialPort::NoParity)).toInt());
    if (parityIdx >= 0)
        m_parityCombo->setCurrentIndex(parityIdx);

    m_addressSpin->setValue(s.value(QStringLiteral("serial/address"), 1).toInt());
    m_intervalSpin->setValue(s.value(QStringLiteral("serial/interval"), 1000).toInt());

    const double upper = s.value(QStringLiteral("limits/upper"), 10.0).toDouble();
    const double lower = s.value(QStringLiteral("limits/lower"), 9.0).toDouble();
    {
        const QSignalBlocker b1(m_upperSpin);
        const QSignalBlocker b2(m_lowerSpin);
        m_upperSpin->setValue(qBound(0.001, upper, 99999.0));
        m_lowerSpin->setValue(qBound(0.0, lower, 99999.0));
    }
    if (m_upperSpin->value() <= m_lowerSpin->value()) {
        const QSignalBlocker b(m_lowerSpin);
        m_lowerSpin->setValue(qMax(0.0, m_upperSpin->value() - 0.001));
    }
    m_monitor.setLimits(m_upperSpin->value(), m_lowerSpin->value());
}

void MainWindow::saveSettings() {
    QSettings s;
    s.setValue(QStringLiteral("serial/port"), m_portCombo->currentData().toString());
    s.setValue(QStringLiteral("serial/baud"), m_baudCombo->currentData().toInt());
    s.setValue(QStringLiteral("serial/parity"), m_parityCombo->currentData().toInt());
    s.setValue(QStringLiteral("serial/address"), m_addressSpin->value());
    s.setValue(QStringLiteral("serial/interval"), m_intervalSpin->value());
    s.setValue(QStringLiteral("limits/upper"), m_upperSpin->value());
    s.setValue(QStringLiteral("limits/lower"), m_lowerSpin->value());
}

void MainWindow::saveRecords() {
    QSettings s;
    QStringList lines;
    lines.reserve(static_cast<int>(m_monitor.records().size()));
    for (const AlarmRecord& r : m_monitor.records()) {
        lines << QStringLiteral("%1|%2|%3|%4|%5")
                     .arg(r.index)
                     .arg(r.type == AlarmRecord::Type::OverLimit ? 1 : 0)
                     .arg(QString::fromStdString(r.timeText))
                     .arg(QString::number(r.current, 'f', 4))
                     .arg(r.counted ? 1 : 0);
    }
    s.setValue(QStringLiteral("records/list"), lines);
    s.setValue(QStringLiteral("records/overCount"), m_monitor.overCount());
}

void MainWindow::loadRecords() {
    QSettings s;
    const int count = s.value(QStringLiteral("records/overCount"), 0).toInt();
    const QStringList lines = s.value(QStringLiteral("records/list")).toStringList();

    std::vector<AlarmRecord> records;
    records.reserve(static_cast<size_t>(lines.size()));
    for (const QString& line : lines) {
        const QStringList parts = line.split('|');
        if (parts.size() != 5)
            continue;
        AlarmRecord r;
        r.index = parts[0].toInt();
        r.type = parts[1].toInt() == 1 ? AlarmRecord::Type::OverLimit
                                       : AlarmRecord::Type::FallBack;
        r.timeText = parts[2].toStdString();
        r.current = parts[3].toDouble();
        r.counted = parts[4].toInt() != 0;
        records.push_back(r);
    }

    if (!records.empty() || count > 0) {
        m_monitor.restore(count, records);
        for (const AlarmRecord& r : m_monitor.records())
            appendRecordToTable(r);
        updateCounterUi();
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // 关闭期间先断开轮询器信号：退出过程中不再弹窗（如“串口连接中断”）或刷新界面
    m_poller->disconnect(this);
    if (m_poller->isRunning())
        m_poller->stop();
    saveSettings();
    event->accept();
}
