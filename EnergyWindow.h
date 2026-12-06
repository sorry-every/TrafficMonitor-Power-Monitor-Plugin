#pragma once

#include <windows.h>

namespace PurePower
{
    class EnergyHistory;
    void ShowEnergyWindow(HWND invokingWindow, EnergyHistory& history);
}
