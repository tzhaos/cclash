module;

#include "cclash/ui/i18n.hpp"
#include "cclash/ui/workbench_vm.hpp"

#include <functional>
#include <memory>
#include <utility>

export module cclash.ui;

import cgui.kit;

export namespace cclash::ui {

extern "C++" {

namespace detail {
struct HandlesState;
}

class WorkbenchUiHandles {
public:
    WorkbenchUiHandles() = default;
    std::shared_ptr<detail::HandlesState> state;
};

[[nodiscard]] cgui::AnyElement render_workbench(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    WorkbenchUiHandles& handles,
    cgui::Window& window,
    cgui::App& app);

void configure_window_chrome(
    cgui::Window& window,
    std::function<void()> on_cycle_sidebar,
    std::function<bool()> on_should_close = {},
    std::function<void()> on_nav_back = {},
    std::function<void()> on_nav_forward = {});

} // extern "C++"

class WorkbenchView {
public:
    WorkbenchView(WorkbenchVm vm, WorkbenchCallbacks callbacks)
        : vm_(std::move(vm)), callbacks_(std::move(callbacks)) {}

    WorkbenchVm& vm() noexcept { return vm_; }
    const WorkbenchVm& vm() const noexcept { return vm_; }
    WorkbenchCallbacks& callbacks() noexcept { return callbacks_; }

    void set_vm(WorkbenchVm next) { vm_ = std::move(next); }

    cgui::AnyElement render(cgui::Window& window, cgui::Context<WorkbenchView>& cx) {
        return render_workbench(vm_, callbacks_, handles_, window, cx.app());
    }

private:
    WorkbenchVm vm_;
    WorkbenchCallbacks callbacks_;
    WorkbenchUiHandles handles_;
};

} // namespace cclash::ui
