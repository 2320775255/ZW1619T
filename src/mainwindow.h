#pragma once

#include <QMainWindow>

#include "alarmmonitor.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
class SerialPoller;

// 主窗口：串口参数、阈值设置、实时电流显示、超限计数与事件记录。
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void refreshPorts();
    void togglePort();
    void onCurrentReceived(double amps);
    void onCommError(const QString& message);
    void onConnectionLost(const QString& message);
    void onLimitsChanged();
    void exportCsv();
    void clearRecords();

    void onRatioRead();                    // 从仪表读回电流倍率
    void onRatioWrite();                   // 把电流倍率写入仪表
    void onRatioReceived(double value);
    void onRatioWritten(double value);
    void onRatioError(const QString& message);

private:
    void buildUi();
    void loadSettings();
    void saveSettings();
    void loadRecords();
    void saveRecords();

    void appendRecordToTable(const AlarmRecord& record);
    void updateCounterUi();
    void setStateLabel(const QString& text, const QString& color);
    void setPortUiEnabled(bool running);
    void resetLiveDisplay();

    // ---- 控件 ----
    QComboBox* m_portCombo = nullptr;
    QPushButton* m_refreshButton = nullptr;
    QComboBox* m_baudCombo = nullptr;
    QComboBox* m_parityCombo = nullptr;
    QSpinBox* m_addressSpin = nullptr;
    QSpinBox* m_intervalSpin = nullptr;
    QPushButton* m_portButton = nullptr;

    QDoubleSpinBox* m_upperSpin = nullptr;
    QDoubleSpinBox* m_lowerSpin = nullptr;

    QDoubleSpinBox* m_ratioSpin = nullptr;
    QPushButton* m_ratioReadButton = nullptr;
    QPushButton* m_ratioWriteButton = nullptr;

    QLabel* m_currentLabel = nullptr;
    QLabel* m_stateLabel = nullptr;
    QLabel* m_counterLabel = nullptr;
    QLabel* m_updateTimeLabel = nullptr;

    QTableWidget* m_table = nullptr;
    QPushButton* m_exportButton = nullptr;
    QPushButton* m_clearButton = nullptr;

    // ---- 逻辑 ----
    SerialPoller* m_poller = nullptr;
    AlarmMonitor m_monitor;
    bool m_gotFirstSample = false;
};
