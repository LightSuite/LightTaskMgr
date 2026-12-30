#include "app.h"

#include "ui/main_window.h"

App::App() = default;
App::~App() = default;

bool App::init(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error)
{
    window_ = std::make_unique<MainWindow>();
    if (!window_->create(instance, start_minimized, start_silent, error)) {
        window_.reset();
        return false;
    }
    if (!pending_kind_.empty())
        window_->queue_shell_request(pending_kind_, pending_action_, pending_path_);
    return true;
}

void App::set_pending_request(const std::wstring& kind, const std::wstring& action, const std::wstring& path)
{
    pending_kind_ = kind;
    pending_action_ = action;
    pending_path_ = path;
}

void App::run()
{
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void App::shutdown()
{
    if (window_) {
        window_->destroy();
        window_.reset();
    }
}
