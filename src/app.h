#pragma once

#include <memory>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

class MainWindow;

class App {
public:
    App();
    ~App();
    bool init(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error);
    void run();
    void shutdown();
    MainWindow* window() const { return window_.get(); }
    // Optional shell/CLI request applied once the main window has been shown.
    void set_pending_request(const std::wstring& kind, const std::wstring& action, const std::wstring& path);

private:
    std::unique_ptr<MainWindow> window_;
    std::wstring pending_kind_;
    std::wstring pending_action_;
    std::wstring pending_path_;
};
