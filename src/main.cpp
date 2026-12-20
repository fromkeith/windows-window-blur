#include <windows.h>

#include <string>

#include <winrt/base.h>

#include "app.h"
#include "common.h"

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
        // If the process was already initialized, continue with what we have.
    }

    sb::App app;
    std::wstring error;
    sb::InitResult result = sb::InitResult::Failed;
    try {
        result = app.Initialize(hInstance, error);
    } catch (const winrt::hresult_error& e) {
        error = sb::Format(L"Unexpected error while starting ScreenBlur: %ls (0x%08lX)", e.message().c_str(),
                           static_cast<unsigned long>(e.code()));
    } catch (...) {
        error = L"Unexpected error while starting ScreenBlur.";
    }

    if (result == sb::InitResult::AlreadyRunning) {
        return 0;
    }
    if (result == sb::InitResult::Failed) {
        if (error.empty()) {
            error = L"ScreenBlur could not start.";
        }
        MessageBoxW(nullptr, error.c_str(), sb::kAppName, MB_OK | MB_ICONERROR);
        return 1;
    }

    const int exitCode = app.Run();
    app.Shutdown();
    return exitCode;
}
