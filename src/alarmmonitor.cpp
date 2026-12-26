#include "alarmmonitor.h"

#include <cmath>
#include <utility>

AlarmMonitor::AlarmMonitor(double upperLimit, double lowerLimit)
    : m_upper(upperLimit), m_lower(lowerLimit) {}

void AlarmMonitor::setLimits(double upperLimit, double lowerLimit) {
    m_upper = upperLimit;
    m_lower = lowerLimit;
}

std::optional<AlarmRecord> AlarmMonitor::feed(double amps, const std::string& timeText) {
    if (!std::isfinite(amps))
        return std::nullopt;

    // 正常 -> 超限：电流超过上限，记录并计数 +1
    if (m_state == State::Normal && amps > m_upper) {
        AlarmRecord rec;
        rec.index = static_cast<int>(m_records.size()) + 1;
        rec.type = AlarmRecord::Type::OverLimit;
        rec.timeText = timeText;
        rec.current = amps;
        rec.counted = true;
        ++m_overCount;
        m_state = State::OverLimit;
        m_records.push_back(rec);
        return rec;
    }

    // 超限 -> 正常：电流回落至下限（含）以下，记录，不计数
    if (m_state == State::OverLimit && amps <= m_lower) {
        AlarmRecord rec;
        rec.index = static_cast<int>(m_records.size()) + 1;
        rec.type = AlarmRecord::Type::FallBack;
        rec.timeText = timeText;
        rec.current = amps;
        rec.counted = false;
        m_state = State::Normal;
        m_records.push_back(rec);
        return rec;
    }

    return std::nullopt;
}

void AlarmMonitor::restore(int overCount, std::vector<AlarmRecord> records) {
    m_overCount = overCount;
    m_records = std::move(records);
    // 依据最后一条记录恢复状态，避免程序重启后丢失“仍在超限中”的判定
    m_state = (!m_records.empty() && m_records.back().type == AlarmRecord::Type::OverLimit)
                  ? State::OverLimit
                  : State::Normal;
}

void AlarmMonitor::clear() {
    m_overCount = 0;
    m_records.clear();
    m_state = State::Normal;
}
