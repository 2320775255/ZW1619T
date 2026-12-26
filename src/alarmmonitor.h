#pragma once

// 超限 / 回落 事件判定与计数（纯 C++，不依赖 Qt，便于单元测试）。
//
// 规则：
//   - 正常状态：电流 > 超限上限 时，记录一条「超限」事件（时间 + 电流），
//     超限计数器 +1，进入超限状态；
//   - 超限状态：电流 <= 回落下限 时，记录一条「回落」事件（时间 + 电流），
//     计数器不变，回到正常状态；
//   - 处于超限状态期间，电流在上限附近波动不会重复计数；再次超过上限
//     必须先经历一次回落，才会产生下一条超限记录。

#include <optional>
#include <string>
#include <vector>

// 一条事件记录
struct AlarmRecord {
    enum class Type { OverLimit, FallBack };

    int index = 0;          // 序号（从 1 开始）
    Type type = Type::OverLimit;
    std::string timeText;   // 事件时间（由调用方格式化的本地时间文本）
    double current = 0.0;   // 事件发生时的电流（A）
    bool counted = false;   // 是否计入超限次数（超限 true / 回落 false）

    const char* typeText() const { return type == Type::OverLimit ? "超限" : "回落"; }
};

class AlarmMonitor {
public:
    AlarmMonitor(double upperLimit, double lowerLimit);

    void setLimits(double upperLimit, double lowerLimit);
    double upperLimit() const { return m_upper; }
    double lowerLimit() const { return m_lower; }

    // 输入一次电流采样（A）及其时间文本。
    // 若本次采样产生事件（超限或回落），返回该记录；否则返回空。
    std::optional<AlarmRecord> feed(double amps, const std::string& timeText);

    int overCount() const { return m_overCount; }       // 超限计数器
    bool isOverLimit() const { return m_state == State::OverLimit; }
    const std::vector<AlarmRecord>& records() const { return m_records; }

    // 从持久化数据恢复（程序启动时载入历史记录）
    void restore(int overCount, std::vector<AlarmRecord> records);

    // 清空全部记录与计数，状态回到正常
    void clear();

private:
    enum class State { Normal, OverLimit };

    State m_state = State::Normal;
    double m_upper;
    double m_lower;
    int m_overCount = 0;
    std::vector<AlarmRecord> m_records;
};
