#include "EnergyHistory.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>

namespace PurePower
{
    namespace
    {
        constexpr Timestamp Minute = 60'000;
        constexpr Timestamp Hour = 60 * Minute;
        constexpr Timestamp Day = 24 * Hour;
        constexpr Timestamp MaxGap = 30'000;
        constexpr long long UnixEpochTicks = 116444736000000000LL;
        constexpr double WattMillisecondsPerKwh = 3'600'000'000.0;

        Timestamp FromFileTime(const FILETIME& fileTime)
        {
            ULARGE_INTEGER ticks{};
            ticks.LowPart = fileTime.dwLowDateTime;
            ticks.HighPart = fileTime.dwHighDateTime;
            return (static_cast<long long>(ticks.QuadPart) - UnixEpochTicks) / 10'000;
        }

        bool ToSystemTime(Timestamp timestamp, SYSTEMTIME& utc)
        {
            if (timestamp < -UnixEpochTicks / 10'000 || timestamp > 253402300799999LL)
                return false;
            ULARGE_INTEGER ticks{};
            ticks.QuadPart = timestamp * 10'000 + UnixEpochTicks;
            FILETIME fileTime{ ticks.LowPart, ticks.HighPart };
            return FileTimeToSystemTime(&fileTime, &utc) != FALSE;
        }

        bool FromSystemTime(const SYSTEMTIME& utc, Timestamp& timestamp)
        {
            FILETIME fileTime{};
            if (!SystemTimeToFileTime(&utc, &fileTime))
                return false;
            timestamp = FromFileTime(fileTime);
            return true;
        }

        void NextMonth(SYSTEMTIME& date)
        {
            if (++date.wMonth == 13)
            {
                date.wMonth = 1;
                ++date.wYear;
            }
        }

        void ClearTime(SYSTEMTIME& date)
        {
            date.wHour = date.wMinute = date.wSecond = date.wMilliseconds = 0;
        }

        Timestamp LocalDayStart(Timestamp date, Timestamp fallback)
        {
            SYSTEMTIME local{};
            Timestamp utc{};
            if (!ToSystemTime(date, local))
                return fallback;
            if (FromLocalTime(local, utc))
                return utc;

            // Some timezone transitions skip midnight. Find the first local time on or after that date.
            Timestamp low = date - 2 * Day;
            Timestamp high = date + 2 * Day;
            while (low < high)
            {
                const Timestamp middle = low + (high - low) / 2;
                Timestamp localClock{};
                if (!ToLocalTime(middle, local) || !FromSystemTime(local, localClock))
                    return fallback;
                if (localClock < date)
                    low = middle + 1;
                else
                    high = middle;
            }
            return low;
        }

        struct MonthFile
        {
            explicit MonthFile(Timestamp timestamp)
            {
                SYSTEMTIME date{};
                ToSystemTime(timestamp, date);
                date.wDay = 1;
                ClearTime(date);
                FromSystemTime(date, start);
                swprintf_s(name, L"PurePower-energy-v1-%04u-%02u.bin",
                    static_cast<unsigned int>(date.wYear), static_cast<unsigned int>(date.wMonth));
                NextMonth(date);
                FromSystemTime(date, end);
            }

            Timestamp start{};
            Timestamp end{};
            wchar_t name[40]{};
        };

        struct SensorMinute
        {
            float wattMilliseconds{};
            std::uint16_t first{};
            std::uint16_t last{};
            std::uint16_t covered{};
            std::uint16_t reserved{};
        };

        struct MinuteRecord
        {
            SensorMinute cpu;
            SensorMinute gpu;
            std::uint64_t checksum{};
        };

        static_assert(sizeof(MinuteRecord) == 32, "History record format changed");

        std::uint64_t Checksum(const MinuteRecord& record)
        {
            const auto* bytes = reinterpret_cast<const unsigned char*>(&record);
            std::uint64_t hash = 14695981039346656037ull;
            for (size_t i = 0; i < sizeof(SensorMinute) * 2; ++i)
                hash = (hash ^ bytes[i]) * 1099511628211ull;
            return hash;
        }

        bool SensorValid(const SensorMinute& sensor)
        {
            return std::isfinite(sensor.wattMilliseconds) && sensor.wattMilliseconds >= 0 &&
                sensor.first <= sensor.last && sensor.last <= Minute &&
                sensor.covered <= sensor.last - sensor.first && sensor.reserved == 0;
        }

        bool RecordValid(const MinuteRecord& record)
        {
            if (!record.checksum && !record.cpu.covered && !record.gpu.covered)
                return record.cpu.wattMilliseconds == 0 && record.cpu.last == 0 &&
                    record.gpu.wattMilliseconds == 0 && record.gpu.last == 0 &&
                    SensorValid(record.cpu) && SensorValid(record.gpu);
            return record.checksum == Checksum(record) && SensorValid(record.cpu) && SensorValid(record.gpu);
        }

        class HistoryLock
        {
        public:
            explicit HistoryLock(SRWLOCK& lock) : m_lock(lock) { AcquireSRWLockExclusive(&m_lock); }
            ~HistoryLock() { ReleaseSRWLockExclusive(&m_lock); }
        private:
            SRWLOCK& m_lock;
        };

        class HistoryFile
        {
        public:
            HistoryFile(const std::wstring& path, bool write)
                : handle(CreateFileW(path.c_str(), write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                    write ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                    write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
            {
            }

            ~HistoryFile()
            {
                if (handle != INVALID_HANDLE_VALUE)
                    CloseHandle(handle);
            }

            HANDLE handle;
        };

        class HistoryFiles
        {
        public:
            explicit HistoryFiles(const std::wstring& directory)
                : handle(FindFirstFileW((directory + L"PurePower-energy-v1-????-??.bin").c_str(), &entry))
            {
            }

            ~HistoryFiles()
            {
                if (handle != INVALID_HANDLE_VALUE)
                    FindClose(handle);
            }

            WIN32_FIND_DATAW entry{};
            HANDLE handle;
        };

        bool Seek(HANDLE file, Timestamp offset)
        {
            LARGE_INTEGER position{};
            position.QuadPart = offset;
            return SetFilePointerEx(file, position, nullptr, FILE_BEGIN) != FALSE;
        }

        bool WriteBytes(HANDLE file, const void* bytes, DWORD length)
        {
            DWORD written{};
            return WriteFile(file, bytes, length, &written, nullptr) && written == length;
        }

        bool WriteRecord(HANDLE file, Timestamp offset, const MinuteRecord& record)
        {
            LARGE_INTEGER length{};
            if (!GetFileSizeEx(file, &length))
                return false;
            if (length.QuadPart < offset)
            {
                if (!Seek(file, length.QuadPart))
                    return false;
                const MinuteRecord empty[128]{};
                while (length.QuadPart < offset)
                {
                    const auto bytes = static_cast<DWORD>((std::min)(offset - length.QuadPart,
                        static_cast<Timestamp>(sizeof(empty))));
                    if (!WriteBytes(file, empty, bytes))
                        return false;
                    length.QuadPart += bytes;
                }
            }
            return Seek(file, offset) && WriteBytes(file, &record, sizeof(record));
        }

        void AddReading(SensorMinute& sensor, int first, int last, double intervalFirstPower,
            double intervalLastPower, Timestamp intervalStart, Timestamp intervalLength, Timestamp minuteStart)
        {
            first = (std::max)(first, static_cast<int>(sensor.last));
            if (first >= last)
                return;

            const double midpoint = (first + last) / 2.0 + (minuteStart - intervalStart);
            const double average = intervalFirstPower +
                (intervalLastPower - intervalFirstPower) * midpoint / intervalLength;
            sensor.wattMilliseconds += static_cast<float>(average * (last - first));
            if (!sensor.covered)
                sensor.first = static_cast<std::uint16_t>(first);
            sensor.last = static_cast<std::uint16_t>(last);
            sensor.covered += static_cast<std::uint16_t>(last - first);
        }

        void AddTotal(const SensorMinute& sensor, Timestamp minute, TimeRange range,
            double& kwh, double& milliseconds)
        {
            if (!sensor.covered)
                return;
            const Timestamp overlap = (std::min)(range.end, minute + sensor.last) -
                (std::max)(range.start, minute + sensor.first);
            if (overlap > 0)
            {
                const double fraction = static_cast<double>(overlap) / (sensor.last - sensor.first);
                kwh += sensor.wattMilliseconds * fraction / WattMillisecondsPerKwh;
                milliseconds += sensor.covered * fraction;
            }
        }

        void ReadMonth(const HistoryFile& file, TimeRange range, const MonthFile& month,
            EnergyTotal& total, double& cpuMilliseconds, double& gpuMilliseconds)
        {
            const Timestamp start = (std::max)(range.start, month.start);
            Timestamp minute = start - start % Minute;
            if (!Seek(file.handle, (minute - month.start) / Minute * sizeof(MinuteRecord)))
            {
                total.storageError = true;
                return;
            }

            const Timestamp end = (std::min)(range.end, month.end);
            while (minute < end)
            {
                MinuteRecord records[128]{};
                const auto count = (std::min)((end - minute + Minute - 1) / Minute, 128LL);
                const auto bytes = static_cast<DWORD>(count * sizeof(MinuteRecord));
                DWORD read{};
                if (!ReadFile(file.handle, records, bytes, &read, nullptr))
                {
                    total.storageError = true;
                    return;
                }
                total.storageError |= read % sizeof(MinuteRecord) != 0;
                for (DWORD i = 0; i < read / sizeof(MinuteRecord); ++i, minute += Minute)
                {
                    const auto& record = records[i];
                    if (RecordValid(record))
                    {
                        AddTotal(record.cpu, minute, range, total.cpuKwh, cpuMilliseconds);
                        AddTotal(record.gpu, minute, range, total.gpuKwh, gpuMilliseconds);
                    }
                    else
                        total.storageError = true;
                }
                if (read < bytes)
                    return;
            }
        }
    }

    Timestamp CurrentTime()
    {
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        return FromFileTime(now);
    }

    bool ToLocalTime(Timestamp timestamp, SYSTEMTIME& local)
    {
        SYSTEMTIME utc{};
        return ToSystemTime(timestamp, utc) && SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local);
    }

    bool FromLocalTime(const SYSTEMTIME& local, Timestamp& timestamp)
    {
        SYSTEMTIME utc{};
        SYSTEMTIME roundTrip{};
        Timestamp localClock{}, roundTripClock{};
        return TzSpecificLocalTimeToSystemTimeEx(nullptr, &local, &utc) &&
            SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &roundTrip) &&
            FromSystemTime(local, localClock) && FromSystemTime(roundTrip, roundTripClock) &&
            localClock == roundTripClock && FromSystemTime(utc, timestamp);
    }

    TimeRange GetEnergyRange(EnergyPeriod period, Timestamp now)
    {
        switch (period)
        {
        case EnergyPeriod::Last5Hours: return { now - 5 * Hour, now };
        case EnergyPeriod::Last12Hours: return { now - 12 * Hour, now };
        case EnergyPeriod::Last24Hours: return { now - 24 * Hour, now };
        default: break;
        }

        SYSTEMTIME local{};
        if (!ToLocalTime(now, local))
            return { now, now };
        ClearTime(local);

        Timestamp date{};
        FromSystemTime(local, date);
        const Timestamp monday = date - (local.wDayOfWeek + 6) % 7 * Day;

        if (period == EnergyPeriod::Today)
            return { LocalDayStart(date, now), now };
        if (period == EnergyPeriod::ThisWeek)
            return { LocalDayStart(monday, now), now };
        if (period == EnergyPeriod::LastWeek)
            return { LocalDayStart(monday - 7 * Day, now), LocalDayStart(monday, now) };

        local.wDay = 1;
        Timestamp first{};
        FromSystemTime(local, first);
        const Timestamp thisMonth = LocalDayStart(first, now);
        if (period == EnergyPeriod::ThisMonth)
            return { thisMonth, now };

        ToSystemTime(first - Day, local);
        local.wDay = 1;
        FromSystemTime(local, first);
        return { LocalDayStart(first, now), thisMonth };
    }

    void EnergyHistory::SetDirectory(const wchar_t* path)
    {
        HistoryLock lock(m_lock);
        std::wstring directory = path ? path : L"";
        if (!directory.empty() && directory.back() != L'\\' && directory.back() != L'/')
            directory += L'\\';
        if (m_directory != directory)
        {
            m_directory = directory;
            m_lastTime = 0;
            m_writeError = false;
        }
    }

    void EnergyHistory::Record(Timestamp now, double cpu, double gpu, bool cpuValid, bool gpuValid)
    {
        HistoryLock lock(m_lock);
        const Timestamp last = m_lastTime;
        const double lastGpu = m_lastGpu;
        const bool hasCpu = cpuValid && std::isfinite(cpu) && cpu >= 0;
        const bool hasGpu = m_lastGpuValid && gpuValid && std::isfinite(gpu) && gpu >= 0;
        m_lastTime = now;
        m_lastGpu = gpu;
        m_lastGpuValid = gpuValid && std::isfinite(gpu) && gpu >= 0;

        if (m_directory.empty() || last <= 0 || now <= last || now - last > MaxGap || (!hasCpu && !hasGpu))
            return;

        for (Timestamp minute = last - last % Minute; minute < now; minute += Minute)
        {
            const MonthFile month(minute);
            const Timestamp offset = (minute - month.start) / Minute * sizeof(MinuteRecord);
            HistoryFile file(m_directory + month.name, true);
            MinuteRecord record{};
            DWORD read{};
            if (file.handle == INVALID_HANDLE_VALUE || !Seek(file.handle, offset) ||
                !ReadFile(file.handle, &record, sizeof(record), &read, nullptr))
            {
                m_writeError = true;
                continue;
            }
            if (read && (read != sizeof(record) || !RecordValid(record)))
            {
                m_writeError = true;
                record = {};
            }

            const int first = static_cast<int>((std::max)(last - minute, 0LL));
            const int end = static_cast<int>((std::min)(now - minute, Minute));
            if (hasCpu)
                AddReading(record.cpu, first, end, cpu, cpu, last, now - last, minute);
            if (hasGpu)
                AddReading(record.gpu, first, end, lastGpu, gpu, last, now - last, minute);
            record.checksum = Checksum(record);
            if (!WriteRecord(file.handle, offset, record))
                m_writeError = true;
        }
    }

    EnergyTotal EnergyHistory::Query(TimeRange range)
    {
        HistoryLock lock(m_lock);
        EnergyTotal total{};
        total.storageError = m_writeError || m_directory.empty();
        range.start = (std::max)(range.start, 0LL);
        range.end = (std::min)(range.end, CurrentTime());
        if (m_directory.empty() || range.start >= range.end)
            return total;

        HistoryFiles files(m_directory);
        if (files.handle == INVALID_HANDLE_VALUE)
        {
            total.storageError |= GetLastError() != ERROR_FILE_NOT_FOUND;
            return total;
        }

        double cpuMilliseconds = 0;
        double gpuMilliseconds = 0;
        do
        {
            if (files.entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            SYSTEMTIME date{};
            date.wDay = 1;
            Timestamp timestamp{};
            if (swscanf_s(files.entry.cFileName, L"PurePower-energy-v1-%hu-%hu.bin",
                    &date.wYear, &date.wMonth) != 2 ||
                !FromSystemTime(date, timestamp) || timestamp < 0 || timestamp >= range.end)
                continue;
            const MonthFile month(timestamp);
            if (month.end <= range.start || _wcsicmp(month.name, files.entry.cFileName) != 0)
                continue;

            HistoryFile file(m_directory + month.name, false);
            if (file.handle == INVALID_HANDLE_VALUE)
                total.storageError = true;
            else
                ReadMonth(file, range, month, total, cpuMilliseconds, gpuMilliseconds);
        } while (FindNextFileW(files.handle, &files.entry));
        total.storageError |= GetLastError() != ERROR_NO_MORE_FILES;
        total.cpuMilliseconds = std::llround(cpuMilliseconds);
        total.gpuMilliseconds = std::llround(gpuMilliseconds);
        return total;
    }
}
