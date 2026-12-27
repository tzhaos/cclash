module;

#include "cclash/app/platform_host.hpp"
#include "cclash/app/session_controller.hpp"

export module cclash.app;

export import cclash.core;

export namespace cclash::app {

using ::cclash::app::HostTrayQuickNode;
using ::cclash::app::HostTrayTelemetry;
using ::cclash::app::HostTrayCallbacks;
using ::cclash::app::HostElevationOutcome;
using ::cclash::app::PlatformHost;
#ifdef _WIN32
using ::cclash::app::make_win32_platform_host;
#endif

using ::cclash::app::LaunchOptions;
using ::cclash::app::UiBridge;
using ::cclash::app::SessionController;

} // namespace cclash::app
