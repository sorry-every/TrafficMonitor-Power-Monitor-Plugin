#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <string>

#include "include\PluginInterface.h"
#include "EnergyHistory.h"
#include "EnergyWindow.h"

#using <System.dll>

using namespace System;
using namespace System::Diagnostics;
using namespace System::IO;
using namespace System::Reflection;

namespace ManagedBridge
{
    public ref class Ring0Bridge abstract sealed
    {
    private:
        static MethodInfo^ s_readMsr;

        static bool Resolve()
        {
            if (s_readMsr != nullptr)
                return true;

            try
            {
                Assembly^ assembly = nullptr;
                for each (Assembly ^ candidate in AppDomain::CurrentDomain->GetAssemblies())
                {
                    if (String::Equals(candidate->GetName()->Name, "LibreHardwareMonitorLib",
                        StringComparison::OrdinalIgnoreCase))
                    {
                        assembly = candidate;
                        break;
                    }
                }

                if (assembly == nullptr)
                {
                    String^ executable = Process::GetCurrentProcess()->MainModule->FileName;
                    String^ path = Path::Combine(Path::GetDirectoryName(executable), "LibreHardwareMonitorLib.dll");
                    if (File::Exists(path))
                        assembly = Assembly::LoadFrom(path);
                }

                if (assembly == nullptr)
                    return false;

                Type^ ring0 = assembly->GetType("LibreHardwareMonitor.Hardware.Ring0", false);
                if (ring0 == nullptr)
                    return false;

                for each (MethodInfo ^ method in ring0->GetMethods(BindingFlags::Static |
                    BindingFlags::Public | BindingFlags::NonPublic))
                {
                    if (method->Name != "ReadMsr")
                        continue;
                    array<ParameterInfo^>^ parameters = method->GetParameters();
                    if (parameters->Length == 3 &&
                        parameters[0]->ParameterType == UInt32::typeid &&
                        parameters[1]->ParameterType == UInt32::typeid->MakeByRefType() &&
                        parameters[2]->ParameterType == UInt32::typeid->MakeByRefType())
                    {
                        s_readMsr = method;
                        return true;
                    }
                }
            }
            catch (Exception^)
            {
            }
            return false;
        }

    public:
        static bool ReadMsr(unsigned int index, unsigned int% eax, unsigned int% edx)
        {
            eax = 0;
            edx = 0;
            if (!Resolve())
                return false;

            try
            {
                array<Object^>^ arguments = gcnew array<Object^>(3);
                arguments[0] = index;
                arguments[1] = 0u;
                arguments[2] = 0u;
                Object^ result = s_readMsr->Invoke(nullptr, arguments);
                if (result == nullptr || !safe_cast<bool>(result))
                    return false;
                eax = safe_cast<UInt32>(arguments[1]);
                edx = safe_cast<UInt32>(arguments[2]);
                return true;
            }
            catch (Exception^)
            {
                return false;
            }
        }
    };

}

namespace PurePower
{
    struct StatusBlock
    {
        unsigned int magic;
        unsigned int version;
        volatile long sequence;
        unsigned int flags;
        double cpuWatts;
        double gpuWatts;
    };

    static void* __cdecl AdlAllocate(int size)
    {
        return std::malloc(static_cast<size_t>(size));
    }

    class AmdAdlReader
    {
    public:
        AmdAdlReader()
        {
            m_module = LoadLibraryExW(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!m_module)
                return;

            m_create = reinterpret_cast<CreateFn>(GetProcAddress(m_module, "ADL2_Main_Control_Create"));
            m_destroy = reinterpret_cast<DestroyFn>(GetProcAddress(m_module, "ADL2_Main_Control_Destroy"));
            m_count = reinterpret_cast<CountFn>(GetProcAddress(m_module, "ADL2_Adapter_NumberOfAdapters_Get"));
            m_power = reinterpret_cast<PowerFn>(GetProcAddress(m_module, "ADL2_Overdrive6_CurrentPower_Get"));
            m_pmLog = reinterpret_cast<PmLogFn>(GetProcAddress(m_module, "ADL2_New_QueryPMLogData_Get"));
            if (!m_create || !m_destroy || !m_count || (!m_power && !m_pmLog))
                return;

            if (m_create(&AdlAllocate, 1, &m_context) != 0 || !m_context)
                m_context = nullptr;
        }

        ~AmdAdlReader()
        {
            if (m_context && m_destroy)
                m_destroy(m_context);
            if (m_module)
                FreeLibrary(m_module);
        }

        bool Read(double& watts)
        {
            if (!m_context || !m_count || !m_power)
                return false;

            int adapters = 0;
            if (m_count(m_context, &adapters) != 0 || adapters <= 0)
                return false;
            if (adapters > 64)
                adapters = 64;

            for (int adapter = 0; adapter < adapters; ++adapter)
            {
                if (m_pmLog)
                {
                    AdlPmLogData data{};
                    if (m_pmLog(m_context, adapter, &data) == 0)
                    {
                        // Navi 1/2 exposes ASIC power; some drivers expose board power instead.
                        const int sensorIds[] = { 23, 73 };
                        for (int sensorId : sensorIds)
                        {
                            const AdlSensor& sensor = data.sensors[sensorId];
                            if (sensor.supported && sensor.value > 0 && sensor.value < 1000)
                            {
                                watts = static_cast<double>(sensor.value);
                                return true;
                            }
                        }
                    }
                }

                // Total board power is preferred; PPT is a useful fallback.
                for (int powerType = 0; m_power && powerType <= 1; ++powerType)
                {
                    int raw = 0;
                    if (m_power(m_context, adapter, powerType, &raw) == 0)
                    {
                        const double value = static_cast<double>(raw) / 256.0;
                        if (std::isfinite(value) && value > 0.0 && value < 1000.0)
                        {
                            watts = value;
                            return true;
                        }
                    }
                }
            }
            return false;
        }

    private:
        using AllocFn = void* (__cdecl*)(int);
        using CreateFn = int (__cdecl*)(AllocFn, int, void**);
        using DestroyFn = int (__cdecl*)(void*);
        using CountFn = int (__cdecl*)(void*, int*);
        using PowerFn = int (__cdecl*)(void*, int, int, int*);
        struct AdlSensor
        {
            int supported;
            int value;
        };
        struct AdlPmLogData
        {
            int size;
            AdlSensor sensors[256];
        };
        using PmLogFn = int (__cdecl*)(void*, int, AdlPmLogData*);

        HMODULE m_module{};
        void* m_context{};
        CreateFn m_create{};
        DestroyFn m_destroy{};
        CountFn m_count{};
        PowerFn m_power{};
        PmLogFn m_pmLog{};
    };

    class IntelRaplReader
    {
    public:
        bool Read(double& watts, bool& coversPreviousTick)
        {
            const bool previousTickRead = m_previousTickRead;
            m_previousTickRead = false;
            coversPreviousTick = false;
            unsigned int eax = 0;
            unsigned int edx = 0;
            if (!m_unitReady)
            {
                if (!ManagedBridge::Ring0Bridge::ReadMsr(0x606, eax, edx))
                    return false;
                const unsigned int exponent = (eax >> 8) & 0x1F;
                m_energyUnit = std::ldexp(1.0, -static_cast<int>(exponent));
                m_unitReady = std::isfinite(m_energyUnit) && m_energyUnit > 0.0;
                if (!m_unitReady)
                    return false;
            }

            if (!ManagedBridge::Ring0Bridge::ReadMsr(0x611, eax, edx))
                return false;
            m_previousTickRead = true;

            LARGE_INTEGER now{};
            LARGE_INTEGER frequency{};
            QueryPerformanceCounter(&now);
            QueryPerformanceFrequency(&frequency);

            if (!m_hasSample)
            {
                m_lastEnergy = eax;
                m_lastCounter = now.QuadPart;
                m_hasSample = true;
                return false;
            }

            const double elapsed = static_cast<double>(now.QuadPart - m_lastCounter) /
                static_cast<double>(frequency.QuadPart);
            const unsigned int delta = eax - m_lastEnergy;
            m_lastEnergy = eax;
            m_lastCounter = now.QuadPart;

            if (elapsed <= 0.05 || elapsed > 30.0)
                return false;

            const double value = static_cast<double>(delta) * m_energyUnit / elapsed;
            if (!std::isfinite(value) || value <= 0.0 || value >= 1000.0)
                return false;
            watts = value;
            // A successful read can span a missed poll. Keep displaying its average,
            // but only use it for history if it describes the last poll interval.
            coversPreviousTick = previousTickRead;
            return true;
        }

    private:
        bool m_unitReady{};
        bool m_hasSample{};
        bool m_previousTickRead{};
        double m_energyUnit{};
        unsigned int m_lastEnergy{};
        long long m_lastCounter{};
    };

    class ReadingItem : public IPluginItem
    {
    public:
        ReadingItem(const wchar_t* id, const wchar_t* name, const wchar_t* label,
            EnergyHistory& history, bool isEnergy = false)
            : m_id(id), m_name(name), m_label(label), m_history(history), m_isEnergy(isEnergy)
        {
        }

        const wchar_t* GetItemName() const override { return m_name; }
        const wchar_t* GetItemId() const override { return m_id; }
        const wchar_t* GetItemLableText() const override { return m_label; }
        const wchar_t* GetItemValueSampleText() const override
        {
            return m_isEnergy ? L"00.0000 kWh" : L"000.0 W";
        }

        const wchar_t* GetItemValueText() const override
        {
            const double value = m_value.load(std::memory_order_relaxed);
            if (value < 0)
                return m_isEnergy ? L"—" : L"N/A";
            swprintf_s(m_text, m_isEnergy ? L"%.4f kWh" : L"%.1f W", value);
            return m_text;
        }

        int OnMouseEvent(MouseEventType type, int, int, void* hWnd, int) override
        {
            if (type != MT_RCLICKED && !(m_isEnergy && type == MT_LCLICKED))
                return 0;
            ShowEnergyWindow(static_cast<HWND>(hWnd), m_history);
            return 1;
        }

        void Set(double value, bool valid)
        {
            m_value.store(valid ? value : -1.0, std::memory_order_relaxed);
        }

    private:
        const wchar_t* m_id;
        const wchar_t* m_name;
        const wchar_t* m_label;
        EnergyHistory& m_history;
        bool m_isEnergy;
        std::atomic<double> m_value{-1.0};
        mutable wchar_t m_text[32]{};
    };

    class PowerPlugin : public ITMPlugin
    {
    public:
        ~PowerPlugin()
        {
            if (m_status)
                UnmapViewOfFile(m_status);
            if (m_mapping)
                CloseHandle(m_mapping);
        }

        IPluginItem* GetItem(int index) override
        {
            if (index == 0) return &m_cpuItem;
            if (index == 1) return &m_gpuItem;
            if (index == 2) return &m_todayItem;
            return nullptr;
        }

        void DataRequired() override
        {
            double cpu = 0.0;
            double gpu = 0.0;
            bool cpuCoversPreviousTick = false;
            const bool cpuOk = m_cpu.Read(cpu, cpuCoversPreviousTick);
            const bool gpuOk = m_gpu.Read(gpu);
            m_cpuItem.Set(cpu, cpuOk);
            m_gpuItem.Set(gpu, gpuOk);
            Publish(cpu, gpu, cpuOk, gpuOk);
            const auto now = CurrentTime();
            m_history.Record(now, cpu, gpu, cpuCoversPreviousTick, gpuOk);
            const auto tick = GetTickCount64();
            if (!m_nextTodayRefresh || tick >= m_nextTodayRefresh)
            {
                const auto today = m_history.Query(GetEnergyRange(EnergyPeriod::Today, now));
                m_todayItem.Set(today.cpuKwh + today.gpuKwh,
                    today.cpuMilliseconds > 0 || today.gpuMilliseconds > 0);
                m_nextTodayRefresh = tick + 10'000;
            }
        }

        const wchar_t* GetInfo(PluginInfoIndex index) override
        {
            switch (index)
            {
            case TMI_NAME: return L"Pure CPU/GPU Power";
            case TMI_DESCRIPTION: return L"CPU/GPU 功耗和用电量。任务栏显示设置可勾选「今日用电」。";
            case TMI_AUTHOR: return L"Codex";
            case TMI_COPYRIGHT: return L"Copyright (C) 2026";
            case TMI_VERSION: return L"2.0.1";
            case TMI_URL: return L"https://github.com/sorry-every/TrafficMonitor-Power-Monitor-Plugin";
            default: return L"";
            }
        }

        const wchar_t* GetTooltipInfo() override
        {
            m_tooltip = L"CPU (Intel RAPL): ";
            m_tooltip += m_cpuItem.GetItemValueText();
            m_tooltip += L"\r\nGPU (AMD ADL): ";
            m_tooltip += m_gpuItem.GetItemValueText();
            m_tooltip += L"\r\n今日用电: ";
            m_tooltip += m_todayItem.GetItemValueText();
            m_tooltip += L"\r\n点击「今日用电」打开历史统计";
            return m_tooltip.c_str();
        }

        void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override
        {
            if (index == EI_CONFIG_DIR)
                m_history.SetDirectory(data);
        }

    private:
        void Publish(double cpu, double gpu, bool cpuOk, bool gpuOk)
        {
            if (!m_mapping)
            {
                m_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                    sizeof(StatusBlock), L"Local\\TrafficMonitorPurePowerStatus_v1");
                if (m_mapping)
                    m_status = static_cast<StatusBlock*>(MapViewOfFile(m_mapping, FILE_MAP_ALL_ACCESS, 0, 0,
                        sizeof(StatusBlock)));
                if (m_status)
                {
                    ZeroMemory(m_status, sizeof(StatusBlock));
                    m_status->magic = 0x50575054; // TPWP
                    m_status->version = 1;
                }
            }

            if (!m_status)
                return;
            m_status->cpuWatts = cpu;
            m_status->gpuWatts = gpu;
            m_status->flags = (cpuOk ? 1u : 0u) | (gpuOk ? 2u : 0u);
            InterlockedIncrement(&m_status->sequence);
        }

        IntelRaplReader m_cpu;
        AmdAdlReader m_gpu;
        EnergyHistory m_history;
        ReadingItem m_cpuItem{ L"PurePowerPlugin.CpuPower", L"CPU Power", L"CPU: ", m_history };
        ReadingItem m_gpuItem{ L"PurePowerPlugin.GpuPower", L"GPU Power", L"GPU: ", m_history };
        ReadingItem m_todayItem{ L"PurePowerPlugin.TodayEnergy", L"今日用电", L"今日用电: ", m_history, true };
        std::wstring m_tooltip;
        HANDLE m_mapping{};
        StatusBlock* m_status{};
        ULONGLONG m_nextTodayRefresh{};
    };

    PowerPlugin g_plugin;
}

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    return &PurePower::g_plugin;
}
