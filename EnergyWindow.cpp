#include "EnergyWindow.h"
#include "EnergyHistory.h"

#include <commctrl.h>
#include <algorithm>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

namespace PurePower
{
    namespace
    {
        enum ControlId : WORD
        {
            FirstPreset = 100,
            StartDate = 110,
            StartTime,
            EndDate,
            EndTime,
            Apply,
            RangeText,
            CpuEnergy,
            GpuEnergy,
            TotalEnergy,
            CpuCoverage,
            GpuCoverage,
            ResultStatus,
            Label = 0xffff
        };

        struct Preset
        {
            const wchar_t* label;
            EnergyPeriod period;
        };

        constexpr Preset Presets[] = {
            {L"5小时", EnergyPeriod::Last5Hours},
            {L"12小时", EnergyPeriod::Last12Hours},
            {L"24小时", EnergyPeriod::Last24Hours},
            {L"今天", EnergyPeriod::Today},
            {L"本周", EnergyPeriod::ThisWeek},
            {L"上周", EnergyPeriod::LastWeek},
            {L"本月", EnergyPeriod::ThisMonth},
            {L"上月", EnergyPeriod::LastMonth}
        };

        struct Control
        {
            const wchar_t* type;
            const wchar_t* caption;
            DWORD style;
            WORD id;
            WORD x, y, width, height;
        };

        HWND energyWindow{};
        HHOOK dialogKeyboardHook{};

        // The host owns the message loop. Route keyboard messages for this modeless
        // dialog through IsDialogMessage so Tab, mnemonics and Escape work.
        LRESULT CALLBACK DialogKeyboard(int code, WPARAM removal, LPARAM parameter)
        {
            if (code >= 0 && removal == PM_REMOVE && energyWindow)
            {
                auto* message = reinterpret_cast<MSG*>(parameter);
                if (message->message >= WM_KEYFIRST && message->message <= WM_KEYLAST &&
                    (message->hwnd == energyWindow || IsChild(energyWindow, message->hwnd)) &&
                    IsDialogMessageW(energyWindow, message))
                {
                    message->hwnd = nullptr;
                    message->message = WM_NULL;
                    message->wParam = 0;
                    message->lParam = 0;
                }
            }
            return CallNextHookEx(nullptr, code, removal, parameter);
        }

        void AppendString(std::vector<WORD>& words, const wchar_t* value)
        {
            while (*value)
                words.push_back(static_cast<WORD>(*value++));
            words.push_back(0);
        }

        void AppendDword(std::vector<WORD>& words, DWORD value)
        {
            words.push_back(LOWORD(value));
            words.push_back(HIWORD(value));
        }

        std::vector<WORD> BuildDialogTemplate()
        {
            constexpr DWORD Button = WS_TABSTOP | BS_PUSHBUTTON;
            constexpr DWORD Date = WS_TABSTOP | DTS_SHORTDATEFORMAT;
            constexpr DWORD Time = WS_TABSTOP | DTS_TIMEFORMAT;
            constexpr DWORD Static = SS_LEFT | SS_NOPREFIX;

            const Control rangeGroup = {L"BUTTON", L"查询时段", BS_GROUPBOX, Label, 8, 6, 354, 76};
            const Control controls[] = {
                {L"STATIC", L"开始时间(&S)", SS_LEFT, Label, 16, 43, 47, 11},
                {DATETIMEPICK_CLASSW, L"", Date, StartDate, 65, 40, 77, 15},
                {DATETIMEPICK_CLASSW, L"", Time, StartTime, 146, 40, 55, 15},
                {L"STATIC", L"结束时间(&E)", SS_LEFT, Label, 16, 62, 47, 11},
                {DATETIMEPICK_CLASSW, L"", Date, EndDate, 65, 59, 77, 15},
                {DATETIMEPICK_CLASSW, L"", Time, EndTime, 146, 59, 55, 15},
                {L"BUTTON", L"应用时段(&A)", WS_TABSTOP | BS_DEFPUSHBUTTON, Apply, 214, 49, 58, 16},
                {L"BUTTON", L"统计结果", BS_GROUPBOX, Label, 8, 89, 354, 91},
                {L"STATIC", L"", Static, RangeText, 16, 102, 337, 12},
                {L"STATIC", L"项目", Static, Label, 16, 120, 60, 11},
                {L"STATIC", L"用电量", Static, Label, 90, 120, 91, 11},
                {L"STATIC", L"采样覆盖", Static, Label, 195, 120, 155, 11},
                {L"STATIC", L"CPU", Static, Label, 16, 135, 60, 11},
                {L"STATIC", L"", Static, CpuEnergy, 90, 135, 91, 11},
                {L"STATIC", L"", Static, CpuCoverage, 195, 135, 155, 11},
                {L"STATIC", L"GPU", Static, Label, 16, 149, 60, 11},
                {L"STATIC", L"", Static, GpuEnergy, 90, 149, 91, 11},
                {L"STATIC", L"", Static, GpuCoverage, 195, 149, 155, 11},
                {L"STATIC", L"合计", Static, Label, 16, 163, 60, 11},
                {L"STATIC", L"", Static, TotalEnergy, 90, 163, 91, 11},
                {L"STATIC", L"", Static, ResultStatus, 9, 188, 352, 24},
                {L"STATIC", L"仅统计已记录的 CPU 和 GPU 用电。", Static, Label, 9, 223, 274, 12},
                {L"BUTTON", L"关闭", Button, IDCANCEL, 306, 218, 56, 18}
            };

            std::vector<WORD> words;
            AppendDword(words, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | DS_SETFONT);
            AppendDword(words, WS_EX_APPWINDOW);
            words.insert(words.end(), {static_cast<WORD>(1 + std::size(Presets) + std::size(controls)),
                0, 0, 370, 245, 0, 0});
            AppendString(words, L"CPU / GPU 用电历史");
            words.push_back(9);
            AppendString(words, L"Microsoft YaHei UI");

            const auto addControl = [&words](const Control& control)
            {
                if (words.size() % 2 != 0)
                    words.push_back(0);
                AppendDword(words, WS_CHILD | WS_VISIBLE | control.style);
                AppendDword(words, 0);
                words.insert(words.end(), {control.x, control.y, control.width, control.height, control.id});
                AppendString(words, control.type);
                AppendString(words, control.caption);
                words.push_back(0);
            };

            addControl(rangeGroup);
            for (size_t i = 0; i < std::size(Presets); ++i)
            {
                addControl({L"BUTTON", Presets[i].label, Button, static_cast<WORD>(FirstPreset + i),
                    static_cast<WORD>(15 + 43 * i), 19, 40, 15});
            }
            for (const auto& control : controls)
                addControl(control);
            return words;
        }

        bool ReadLocalTime(HWND dialog, WORD dateId, WORD timeId, Timestamp& result)
        {
            SYSTEMTIME date{}, time{};
            if (SendDlgItemMessageW(dialog, dateId, DTM_GETSYSTEMTIME, 0,
                reinterpret_cast<LPARAM>(&date)) != GDT_VALID ||
                SendDlgItemMessageW(dialog, timeId, DTM_GETSYSTEMTIME, 0,
                reinterpret_cast<LPARAM>(&time)) != GDT_VALID)
            {
                return false;
            }
            date.wHour = time.wHour;
            date.wMinute = time.wMinute;
            date.wSecond = 0;
            date.wMilliseconds = 0;
            return FromLocalTime(date, result);
        }

        void SetLocalTime(HWND dialog, WORD dateId, WORD timeId, Timestamp value)
        {
            SYSTEMTIME local{};
            if (!ToLocalTime(value, local))
                return;
            for (const WORD id : {dateId, timeId})
                SendDlgItemMessageW(dialog, id, DTM_SETSYSTEMTIME, GDT_VALID,
                    reinterpret_cast<LPARAM>(&local));
        }

        std::wstring FormatTimestamp(Timestamp value)
        {
            SYSTEMTIME local{};
            if (!ToLocalTime(value, local))
                return L"—";
            wchar_t text[40]{};
            swprintf_s(text, L"%04u-%02u-%02u %02u:%02u:%02u",
                static_cast<unsigned>(local.wYear), static_cast<unsigned>(local.wMonth),
                static_cast<unsigned>(local.wDay), static_cast<unsigned>(local.wHour),
                static_cast<unsigned>(local.wMinute), static_cast<unsigned>(local.wSecond));
            return text;
        }

        void SetEnergyText(HWND dialog, WORD id, double kwh, bool available)
        {
            if (!available)
            {
                SetDlgItemTextW(dialog, id, L"—");
                return;
            }
            wchar_t text[40]{};
            swprintf_s(text, L"%.6f kWh", kwh);
            SetDlgItemTextW(dialog, id, text);
        }

        void SetCoverageText(HWND dialog, WORD id, Timestamp covered, Timestamp duration)
        {
            if (covered <= 0 || duration <= 0)
            {
                SetDlgItemTextW(dialog, id, L"无记录");
                return;
            }
            wchar_t text[80]{};
            const auto seconds = covered / 1000;
            const double percent = 100.0 * static_cast<double>(covered) / static_cast<double>(duration);
            if (seconds == 0)
                swprintf_s(text, L"不到 1 秒（%.1f%%）", percent);
            else if (seconds < 60)
                swprintf_s(text, L"%lld 秒（%.1f%%）", seconds, percent);
            else if (seconds < 3600)
                swprintf_s(text, L"%lld 分 %lld 秒（%.1f%%）", seconds / 60, seconds % 60, percent);
            else
                swprintf_s(text, L"%lld 小时 %lld 分（%.1f%%）", seconds / 3600, seconds / 60 % 60, percent);
            SetDlgItemTextW(dialog, id, text);
        }

        void ResetResults(HWND dialog)
        {
            for (const WORD id : {RangeText, CpuEnergy, GpuEnergy, TotalEnergy, CpuCoverage, GpuCoverage})
                SetDlgItemTextW(dialog, id, L"");
        }

        void ShowResults(HWND dialog, EnergyHistory& history, TimeRange range, const wchar_t* label)
        {
            const std::wstring heading = std::wstring(label) + L"   " + FormatTimestamp(range.start) +
                L"  至  " + FormatTimestamp(range.end);
            SetDlgItemTextW(dialog, RangeText, heading.c_str());

            const EnergyTotal total = history.Query(range);
            const bool cpuAvailable = total.cpuMilliseconds > 0;
            const bool gpuAvailable = total.gpuMilliseconds > 0;
            SetEnergyText(dialog, CpuEnergy, total.cpuKwh, cpuAvailable);
            SetEnergyText(dialog, GpuEnergy, total.gpuKwh, gpuAvailable);
            SetEnergyText(dialog, TotalEnergy, total.cpuKwh + total.gpuKwh, cpuAvailable || gpuAvailable);
            SetCoverageText(dialog, CpuCoverage, total.cpuMilliseconds, range.end - range.start);
            SetCoverageText(dialog, GpuCoverage, total.gpuMilliseconds, range.end - range.start);

            const wchar_t* status = L"";
            if (total.storageError)
                status = L"读取或保存用电记录失败。当前结果可能不完整。";
            else if (!cpuAvailable && !gpuAvailable)
                status = L"这个时段还没有可用的功耗记录。";
            SetDlgItemTextW(dialog, ResultStatus, status);
        }

        void SelectPreset(HWND dialog, EnergyHistory& history, const Preset& preset)
        {
            const TimeRange range = GetEnergyRange(preset.period, CurrentTime());
            SetLocalTime(dialog, StartDate, StartTime, range.start);
            SetLocalTime(dialog, EndDate, EndTime, range.end);
            ShowResults(dialog, history, range, preset.label);
        }

        INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM parameter, LPARAM data)
        {
            switch (message)
            {
            case WM_INITDIALOG:
            {
                SetWindowLongPtrW(dialog, DWLP_USER, data);
                for (const WORD id : {StartDate, EndDate})
                    SendDlgItemMessageW(dialog, id, DTM_SETFORMATW, 0,
                        reinterpret_cast<LPARAM>(L"yyyy'-'MM'-'dd"));
                for (const WORD id : {StartTime, EndTime})
                    SendDlgItemMessageW(dialog, id, DTM_SETFORMATW, 0, reinterpret_cast<LPARAM>(L"HH':'mm"));
                SelectPreset(dialog, *reinterpret_cast<EnergyHistory*>(data), Presets[2]);
                return TRUE;
            }
            case WM_COMMAND:
            {
                if (HIWORD(parameter) != BN_CLICKED)
                    break;
                const WORD command = LOWORD(parameter);
                if (command == IDCANCEL)
                {
                    DestroyWindow(dialog);
                    return TRUE;
                }
                auto* history = reinterpret_cast<EnergyHistory*>(GetWindowLongPtrW(dialog, DWLP_USER));
                if (!history)
                    break;
                if (command >= FirstPreset && command < FirstPreset + std::size(Presets))
                {
                    SelectPreset(dialog, *history, Presets[command - FirstPreset]);
                    return TRUE;
                }
                if (command == Apply)
                {
                    TimeRange range{};
                    if (ReadLocalTime(dialog, StartDate, StartTime, range.start) &&
                        ReadLocalTime(dialog, EndDate, EndTime, range.end) && range.start < range.end)
                    {
                        ShowResults(dialog, *history, range, L"自定义");
                    }
                    else
                    {
                        ResetResults(dialog);
                        SetDlgItemTextW(dialog, ResultStatus, L"请输入有效的日期时间，结束时间须晚于开始时间。");
                    }
                    return TRUE;
                }
                break;
            }
            case WM_CLOSE:
                DestroyWindow(dialog);
                return TRUE;
            case WM_NCDESTROY:
                if (energyWindow == dialog)
                {
                    if (dialogKeyboardHook)
                        UnhookWindowsHookEx(dialogKeyboardHook);
                    dialogKeyboardHook = nullptr;
                    energyWindow = nullptr;
                }
                break;
            }
            return FALSE;
        }
    }

    void ShowEnergyWindow(HWND invokingWindow, EnergyHistory& history)
    {
        if (energyWindow)
        {
            if (IsIconic(energyWindow))
                ShowWindow(energyWindow, SW_RESTORE);
            SetForegroundWindow(energyWindow);
            return;
        }

        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_DATE_CLASSES};
        InitCommonControlsEx(&controls);
        HMODULE instance{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&DialogProc), &instance);
        const auto words = BuildDialogTemplate();
        energyWindow = CreateDialogIndirectParamW(instance, reinterpret_cast<const DLGTEMPLATE*>(words.data()),
            nullptr, DialogProc, reinterpret_cast<LPARAM>(&history));
        if (!energyWindow)
        {
            MessageBoxW(invokingWindow, L"无法打开用电历史窗口。", L"CPU / GPU 用电历史", MB_OK | MB_ICONERROR);
            return;
        }

        MONITORINFO monitor{sizeof(monitor)};
        RECT bounds{};
        if (GetMonitorInfoW(MonitorFromWindow(invokingWindow, MONITOR_DEFAULTTONEAREST), &monitor) &&
            GetWindowRect(energyWindow, &bounds))
        {
            const int x = monitor.rcWork.left + (std::max)(0L, (monitor.rcWork.right - monitor.rcWork.left -
                (bounds.right - bounds.left)) / 2);
            const int y = monitor.rcWork.top + (std::max)(0L, (monitor.rcWork.bottom - monitor.rcWork.top -
                (bounds.bottom - bounds.top)) / 2);
            SetWindowPos(energyWindow, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        dialogKeyboardHook = SetWindowsHookExW(WH_GETMESSAGE, DialogKeyboard, nullptr, GetCurrentThreadId());
        ShowWindow(energyWindow, SW_SHOW);
        SetForegroundWindow(energyWindow);
    }
}
