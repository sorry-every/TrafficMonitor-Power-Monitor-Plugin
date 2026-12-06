#include "../EnergyHistory.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace PurePower;

namespace
{
    constexpr Timestamp Second = 1000;
    constexpr Timestamp Hour = 3600 * Second;
    constexpr double JoulesPerKwh = 3'600'000.0;

    void Require(bool passed, const char* message)
    {
        if (!passed)
        {
            std::fprintf(stderr, "FAIL: %s\n", message);
            std::exit(1);
        }
    }

    Timestamp Local(int year, int month, int day, int hour = 0, int minute = 0)
    {
        const SYSTEMTIME date{ static_cast<WORD>(year), static_cast<WORD>(month), 0,
            static_cast<WORD>(day), static_cast<WORD>(hour), static_cast<WORD>(minute), 0, 0 };
        Timestamp result{};
        Require(FromLocalTime(date, result), "test date is valid");
        return result;
    }

    void CheckRange(EnergyPeriod period, Timestamp now, Timestamp start, Timestamp end)
    {
        const TimeRange range = GetEnergyRange(period, now);
        Require(range.start == start && range.end == end, "time range boundaries");
    }

    void CheckPresets()
    {
        const Timestamp sunday = Local(2026, 12, 6, 23, 59);
        CheckRange(EnergyPeriod::Last5Hours, sunday, sunday - 5 * Hour, sunday);
        CheckRange(EnergyPeriod::Last12Hours, sunday, sunday - 12 * Hour, sunday);
        CheckRange(EnergyPeriod::Last24Hours, sunday, sunday - 24 * Hour, sunday);
        CheckRange(EnergyPeriod::Today, sunday, Local(2026, 12, 6), sunday);
        CheckRange(EnergyPeriod::ThisWeek, sunday, Local(2026, 11, 30), sunday);
        CheckRange(EnergyPeriod::LastWeek, sunday, Local(2026, 11, 23), Local(2026, 11, 30));
        CheckRange(EnergyPeriod::ThisMonth, sunday, Local(2026, 12, 1), sunday);
        CheckRange(EnergyPeriod::LastMonth, sunday, Local(2026, 11, 1), Local(2026, 12, 1));

        const Timestamp monday = Local(2026, 12, 7);
        CheckRange(EnergyPeriod::ThisWeek, monday, monday, monday);
        CheckRange(EnergyPeriod::LastWeek, monday, Local(2026, 11, 30), monday);

        const Timestamp newYear = Local(2027, 1, 1, 1);
        CheckRange(EnergyPeriod::LastMonth, newYear, Local(2026, 12, 1), Local(2027, 1, 1));
        CheckRange(EnergyPeriod::ThisWeek, newYear, Local(2026, 12, 28), newYear);

        const Timestamp march = Local(2024, 3, 1, 12);
        CheckRange(EnergyPeriod::LastMonth, march, Local(2024, 2, 1), Local(2024, 3, 1));
        SYSTEMTIME timezone{};
        const Timestamp leapDay = Local(2024, 2, 29, 23, 59);
        Require(ToLocalTime(leapDay, timezone) && timezone.wDay == 29 && timezone.wMonth == 2 &&
            timezone.wHour == 23 && timezone.wMinute == 59, "local leap-day round trip");
    }

    void CheckTotal(EnergyHistory& history, TimeRange range, Timestamp cpuMs, Timestamp gpuMs,
        double cpuJoules, double gpuJoules, bool storageError = false)
    {
        const EnergyTotal total = history.Query(range);
        Require(total.storageError == storageError, "expected storage status");
        if (total.cpuMilliseconds != cpuMs || total.gpuMilliseconds != gpuMs ||
            std::abs(total.cpuKwh * JoulesPerKwh - cpuJoules) >= 0.001 ||
            std::abs(total.gpuKwh * JoulesPerKwh - gpuJoules) >= 0.001)
        {
            std::fprintf(stderr, "Range %lld to %lld: expected CPU %lld ms / %.3f J, GPU %lld ms / %.3f J. "
                "Got CPU %lld ms / %.3f J, GPU %lld ms / %.3f J.\n", range.start, range.end,
                cpuMs, cpuJoules, gpuMs, gpuJoules, total.cpuMilliseconds, total.cpuKwh * JoulesPerKwh,
                total.gpuMilliseconds, total.gpuKwh * JoulesPerKwh);
            Require(false, "integrated sensor energy and coverage");
        }
    }

    void CheckHistory(const std::wstring& directory)
    {
        constexpr Timestamp DecemberUtc = 1'764'547'200'000LL; // 2025-12-01 00:00 UTC

        EnergyHistory history;
        CheckTotal(history, { DecemberUtc, DecemberUtc + Hour }, 0, 0, 0, 0, true);
        history.SetDirectory(directory.c_str());
        CheckTotal(history, { DecemberUtc, DecemberUtc + Hour }, 0, 0, 0, 0);

        history.Record(DecemberUtc - 5 * Second, 0, 20, false, true);
        history.Record(DecemberUtc + 15 * Second, 100, 60, true, true);
        CheckTotal(history, { DecemberUtc - 5 * Second, DecemberUtc }, 5 * Second, 5 * Second, 500, 125);
        CheckTotal(history, { DecemberUtc, DecemberUtc + 15 * Second }, 15 * Second, 15 * Second, 1500, 675);
        CheckTotal(history, { DecemberUtc + 5 * Second, DecemberUtc + 10 * Second },
            5 * Second, 5 * Second, 500, 225);

        history.Record(DecemberUtc + 20 * Second, 110, 0, true, false);
        history.Record(DecemberUtc + 25 * Second, 120, 80, true, true);
        history.Record(DecemberUtc + 30 * Second, 0, 100, false, true);
        history.Record(DecemberUtc + 40 * Second, 150, 100, true, true);
        history.Record(DecemberUtc + 71 * Second, 150, 100, true, true);
        CheckTotal(history, { DecemberUtc + 71 * Second, DecemberUtc + 80 * Second }, 0, 0, 0, 0);
        history.Record(DecemberUtc + 80 * Second, 150, 100, true, true);
        CheckTotal(history, { DecemberUtc + 60 * Second, DecemberUtc + 80 * Second },
            9 * Second, 9 * Second, 1350, 900);

        EnergyHistory reopened;
        reopened.SetDirectory(directory.c_str());
        CheckTotal(reopened, { DecemberUtc - 5 * Second, DecemberUtc + 80 * Second },
            49 * Second, 44 * Second, 6000, 3150);

        const std::wstring november = directory + L"\\PurePower-energy-v1-2025-11.bin";
        HANDLE corrupt = CreateFileW(november.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(corrupt != INVALID_HANDLE_VALUE, "open November UTC history file");
        LARGE_INTEGER previousLength{};
        Require(GetFileSizeEx(corrupt, &previousLength) && previousLength.QuadPart > 1,
            "inspect November UTC history file");
        --previousLength.QuadPart;
        Require(SetFilePointerEx(corrupt, previousLength, nullptr, FILE_BEGIN) &&
            SetEndOfFile(corrupt), "simulate partial final record");
        CloseHandle(corrupt);
        CheckTotal(reopened, { DecemberUtc - 5 * Second, DecemberUtc + 60 * Second },
            35 * Second, 30 * Second, 4150, 2125, true);

        Require(DeleteFileW(november.c_str()), "delete November fixture");
        Require(DeleteFileW((directory + L"\\PurePower-energy-v1-2025-12.bin").c_str()),
            "delete December fixture");
    }
}

int wmain(int argc, wchar_t* argv[])
{
    Require(argc == 2, "supply an existing directory where the test can create temporary fixtures");
    CheckPresets();

    wchar_t directory[MAX_PATH]{};
    Require(GetTempFileNameW(argv[1], L"pwr", 0, directory) && DeleteFileW(directory) &&
        CreateDirectoryW(directory, nullptr), "create isolated history fixture directory");
    CheckHistory(directory);
    Require(RemoveDirectoryW(directory), "remove isolated history fixture directory");
    std::puts("Power history integration, persistence, coverage, and preset boundaries passed.");
}
