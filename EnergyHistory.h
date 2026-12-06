#pragma once

#include <windows.h>
#include <string>

namespace PurePower
{
    using Timestamp = long long; // Unix milliseconds

    struct TimeRange
    {
        Timestamp start;
        Timestamp end;
    };

    enum class EnergyPeriod
    {
        Last5Hours, Last12Hours, Last24Hours, Today,
        ThisWeek, LastWeek, ThisMonth, LastMonth
    };

    Timestamp CurrentTime();
    bool ToLocalTime(Timestamp timestamp, SYSTEMTIME& local);
    bool FromLocalTime(const SYSTEMTIME& local, Timestamp& timestamp);
    TimeRange GetEnergyRange(EnergyPeriod period, Timestamp now);

    struct EnergyTotal
    {
        double cpuKwh{};
        double gpuKwh{};
        long long cpuMilliseconds{};
        long long gpuMilliseconds{};
        bool storageError{};
    };

    class EnergyHistory
    {
    public:
        EnergyHistory() = default;
        EnergyHistory(const EnergyHistory&) = delete;
        EnergyHistory& operator=(const EnergyHistory&) = delete;

        void SetDirectory(const wchar_t* path);
        void Record(Timestamp now, double cpu, double gpu, bool cpuValid, bool gpuValid);
        EnergyTotal Query(TimeRange range);

    private:
        SRWLOCK m_lock = SRWLOCK_INIT;
        std::wstring m_directory;
        Timestamp m_lastTime{};
        double m_lastGpu{};
        bool m_lastGpuValid{};
        bool m_writeError{};
    };
}
