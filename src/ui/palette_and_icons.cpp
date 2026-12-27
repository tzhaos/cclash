#include "cclash/ui/i18n.hpp"
#include "cclash/ui/workbench_vm.hpp"

#include <algorithm>
#include <string>
#include <string_view>

import cgui.kit;

#include "ui_internal.hpp"

namespace cclash::ui {

std::string_view cicon_svg(CIcon ic) noexcept {
    switch (ic) {
        case CIcon::SidebarToggle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="1.5" y="2.5" width="13" height="11" rx="2.5"/><path d="M5.5 3 V13"/></svg>)svg";
        case CIcon::Overview:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2" width="5.2" height="5.2" rx="1.4"/><rect x="8.8" y="2" width="5.2" height="5.2" rx="1.4"/><rect x="2" y="8.8" width="5.2" height="5.2" rx="1.4"/><rect x="8.8" y="8.8" width="5.2" height="5.2" rx="1.4"/></svg>)svg";
        case CIcon::Nodes:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M2.2 8 H13.8 M8 2.2 C6 4.5 6 11.5 8 13.8 M8 2.2 C10 4.5 10 11.5 8 13.8"/></svg>)svg";
        case CIcon::Profiles:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.5 L14 5.5 L8 8.5 L2 5.5 Z M2 8.8 L8 11.8 L14 8.8 M2 11.8 L8 14.5 L14 11.8"/></svg>)svg";
        case CIcon::Connections:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M3 5.5 H13 M10.2 2.8 L13 5.5 L10.2 8.2 M13 10.5 H3 M5.8 7.8 L3 10.5 L5.8 13.2"/></svg>)svg";
        case CIcon::Rules:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z"/></svg>)svg";
        case CIcon::Dns:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2.5" width="12" height="4.4" rx="1.4"/><rect x="2" y="9.1" width="12" height="4.4" rx="1.4"/><circle cx="4.6" cy="4.7" r="0.7" fill="#FFFFFF" stroke="none"/><circle cx="4.6" cy="11.3" r="0.7" fill="#FFFFFF" stroke="none"/><path d="M7.4 4.7 H11.6 M7.4 11.3 H11.6"/></svg>)svg";
        case CIcon::Logs:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2.5" width="12" height="11" rx="2"/><path d="M4.5 6 L6.8 8 L4.5 10 M8 10 H11.5"/></svg>)svg";
        case CIcon::Diagnostics:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M2 8.5 H4.8 L6.6 4 L9.4 12.2 L11.2 8.5 H14"/></svg>)svg";
        case CIcon::Sync:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M12.6 6.2 A4.8 4.8 0 0 0 4.2 4.6 M12.8 3.2 V6.2 H9.8"/><path d="M3.4 9.8 A4.8 4.8 0 0 0 11.8 11.4 M3.2 12.8 V9.8 H6.2"/></svg>)svg";
        case CIcon::Settings:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="5.5"/><circle cx="8" cy="8" r="2"/></svg>)svg";
        case CIcon::Sun:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="3"/><path d="M8 1.8 V3.2 M8 12.8 V14.2 M1.8 8 H3.2 M12.8 8 H14.2 M3.6 3.6 L4.6 4.6 M11.4 11.4 L12.4 12.4 M12.4 3.6 L11.4 4.6 M4.6 11.4 L3.6 12.4"/></svg>)svg";
        case CIcon::Moon:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z" fill="#FFFFFF" fill-opacity="0.14" stroke="none"/><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z"/></svg>)svg";
        case CIcon::Bolt:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z"/></svg>)svg";
        case CIcon::Refresh:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M12.8 8 A4.8 4.8 0 1 1 11.4 4.6 M11.6 2.5 V5.2 H8.9"/></svg>)svg";
        case CIcon::ChevronRight:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M6.2 4.5 L9.8 8 L6.2 11.5"/></svg>)svg";
        case CIcon::ChevronLeft:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M9.8 4.5 L6.2 8 L9.8 11.5"/></svg>)svg";
        case CIcon::ChevronDown:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 6.2 L8 9.8 L11.5 6.2"/></svg>)svg";
        case CIcon::ChevronUp:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 9.8 L8 6.2 L11.5 9.8"/></svg>)svg";
        case CIcon::NavBack:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M12.8 8 H3.4 M6.9 4.5 L3.4 8 L6.9 11.5"/></svg>)svg";
        case CIcon::NavForward:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3.2 8 H12.6 M9.1 4.5 L12.6 8 L9.1 11.5"/></svg>)svg";
        case CIcon::Search:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="6.6" cy="6.6" r="4.1"/><path d="M10 10 L13.4 13.4"/></svg>)svg";
        case CIcon::SortUp:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5 V3.5 M2.8 5.8 L5 3.5 L7.2 5.8 M9.5 5 H13.5 M9.5 8 H12.5 M9.5 11 H11.5"/></svg>)svg";
        case CIcon::EyeOff:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="5.5"/><path d="M4.2 11.8 L11.8 4.2"/></svg>)svg";
        case CIcon::Plus:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.55" stroke-linecap="round" stroke-linejoin="round"><path d="M8 3.2 V12.8 M3.2 8 H12.8"/></svg>)svg";
        case CIcon::MoreH:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><circle cx="4.2" cy="8" r="1.15"/><circle cx="8" cy="8" r="1.15"/><circle cx="11.8" cy="8" r="1.15"/></svg>)svg";
        case CIcon::Grip:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><circle cx="5.9" cy="4.4" r="1.0"/><circle cx="10.1" cy="4.4" r="1.0"/><circle cx="5.9" cy="8.0" r="1.0"/><circle cx="10.1" cy="8.0" r="1.0"/><circle cx="5.9" cy="11.6" r="1.0"/><circle cx="10.1" cy="11.6" r="1.0"/></svg>)svg";
        case CIcon::ListView:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3 4.5 H13 M3 8 H13 M3 11.5 H13"/></svg>)svg";
        case CIcon::GridView:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2.5" y="2.5" width="4.5" height="4.5" rx="1"/><rect x="9" y="2.5" width="4.5" height="4.5" rx="1"/><rect x="2.5" y="9" width="4.5" height="4.5" rx="1"/><rect x="9" y="9" width="4.5" height="4.5" rx="1"/></svg>)svg";
        case CIcon::Folder:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.4 L7.7 4.6 H12.4 C13.2 4.6 13.8 5.2 13.8 6 V11.8 C13.8 12.6 13.2 13.2 12.4 13.2 H3.6 C2.8 13.2 2.2 12.6 2.2 11.8 Z"/></svg>)svg";
        case CIcon::Close:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5"/></svg>)svg";
        case CIcon::Pause:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.65" stroke-linecap="round"><path d="M5.8 3.8 V12.2 M10.2 3.8 V12.2"/></svg>)svg";
        case CIcon::Play:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><path d="M5 3.5 L12.5 8 L5 12.5 Z"/></svg>)svg";
        case CIcon::CheckCircle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M5.2 8.2 L7.2 10.2 L10.8 6"/></svg>)svg";
        case CIcon::AlertCircle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M8 5 V8.6 M8 10.8 V11.2"/></svg>)svg";
        case CIcon::Copy:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><rect x="5.5" y="5.5" width="7.5" height="7.8" rx="1.5"/><path d="M5.5 10.2 H4 C3.2 10.2 2.5 9.5 2.5 8.7 V3.8 C2.5 3 3.2 2.3 4 2.3 H9 C9.8 2.3 10.5 3 10.5 3.8 V5.5"/></svg>)svg";
        case CIcon::ShieldBlock:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 L12.8 4.2 V7.8 C12.8 10.8 10.7 13 8 13.8 C5.3 13 3.2 10.8 3.2 7.8 V4.2 Z M6 6.2 L10 10.2 M10 6.2 L6 10.2"/></svg>)svg";
        case CIcon::ShieldCheck:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 L12.8 4.2 V7.8 C12.8 10.8 10.7 13 8 13.8 C5.3 13 3.2 10.8 3.2 7.8 V4.2 Z"/><path d="M5.7 8.1 L7.3 9.7 L10.5 6.4"/></svg>)svg";
        case CIcon::Globe:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="#FFFFFF" stroke-width="1.45" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><path d="M3.4 9 H20.6 M3.4 15 H20.6 M12 3 C9.2 5.6 8.6 8.8 8.6 12 C8.6 15.2 9.2 18.4 12 21 M12 3 C14.8 5.6 15.4 8.8 15.4 12 C15.4 15.2 14.8 18.4 12 21"/></svg>)svg";
        case CIcon::Direct:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3 8 H13 M9.5 4.5 L13 8 L9.5 11.5"/></svg>)svg";
        case CIcon::WinMin:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12" fill="none" stroke="#FFFFFF" stroke-width="1.15" stroke-linecap="round"><path d="M1 6 H11"/></svg>)svg";
        case CIcon::WinMax:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12" fill="none" stroke="#FFFFFF" stroke-width="1.15" stroke-linecap="round" stroke-linejoin="round"><rect x="1.5" y="1.5" width="9" height="9" rx="1.2"/></svg>)svg";
        case CIcon::WinClose:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12" fill="none" stroke="#FFFFFF" stroke-width="1.2" stroke-linecap="round"><path d="M1.8 1.8 L10.2 10.2 M10.2 1.8 L1.8 10.2"/></svg>)svg";
        case CIcon::ArrowRightLong:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 14" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M1 7 H30 M24 2.5 L30 7 L24 11.5"/></svg>)svg";
        case CIcon::ArrowRightSm:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><path d="M2 6 H9.5 M6.8 3.3 L9.5 6 L6.8 8.7"/></svg>)svg";
        case CIcon::Check:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M3.2 8.4 L6.5 11.6 L12.8 4.8"/></svg>)svg";
        case CIcon::EditPen:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M11.2 2.6 L13.4 4.8 L5.4 12.8 L2.5 13.5 L3.2 10.6 Z M9.8 4.0 L12.0 6.2"/></svg>)svg";
        case CIcon::ExportBox:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M13 9.2 V12.2 C13 12.9 12.4 13.5 11.7 13.5 H3.8 C3.1 13.5 2.5 12.9 2.5 12.2 V4.3 C2.5 3.6 3.1 3.0 3.8 3.0 H6.8 M9.5 2.5 H13.5 V6.5 M13.3 2.7 L7.5 8.5"/></svg>)svg";
        case CIcon::ImportFolder:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.2 L7.5 4.5 H12.4 C13.2 4.5 13.8 5.1 13.8 5.9 V11.9 C13.8 12.7 13.2 13.3 12.4 13.3 H3.6 C2.8 13.3 2.2 12.7 2.2 11.9 Z M8 10.8 V6.6 M6.2 8.3 L8 6.5 L9.8 8.3"/></svg>)svg";
        case CIcon::CloudPull:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M4.6 11.6 H3.9 C2.6 11.6 1.7 10.6 1.7 9.3 C1.7 8.1 2.5 7.2 3.7 7.1 C4.1 4.9 5.9 3.4 8.1 3.4 C10.5 3.4 12.3 5.1 12.5 7.4 C13.5 7.6 14.3 8.5 14.3 9.6 C14.3 10.7 13.4 11.6 12.2 11.6 H11.4 M8 7.5 V12.5 M6.1 10.7 L8 12.6 L9.9 10.7"/></svg>)svg";
        case CIcon::CloudPush:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M4.6 11.8 H3.9 C2.6 11.8 1.7 10.8 1.7 9.5 C1.7 8.3 2.5 7.4 3.7 7.3 C4.1 5.1 5.9 3.6 8.1 3.6 C10.5 3.6 12.3 5.3 12.5 7.6 C13.5 7.8 14.3 8.7 14.3 9.8 C14.3 10.9 13.4 11.8 12.2 11.8 H11.4 M8 12.4 V7.4 M6.1 9.2 L8 7.3 L9.9 9.2"/></svg>)svg";
        case CIcon::RestoreHistory:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M3.4 8 A4.6 4.6 0 1 0 4.8 4.7 L3.2 6.2 M3.2 3.5 V6.2 H5.9"/></svg>)svg";
    }
    return {};
}

cgui::SvgDocumentElement cicon(CIcon ic, cgui::Hsla color, float size_px) {
    return cgui::svg_icon_doc(cicon_svg(ic))
        .w(cgui::px(size_px))
        .h(cgui::px(size_px))
        .text_color(color)
        .flex_shrink_0();
}

cgui::AnyElement brand_badge(cgui::Hsla accent_bg, cgui::Hsla on_accent, float size_px) {
    using namespace cgui;
    static constexpr std::string_view kCatBodySvg =
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><path d="M5.8 15.6 C5.9 11.6 6.6 6.8 7.6 3.4 C7.77 3.07 7.98 3.05 8.25 3.35 C8.72 3.95 9.10 4.65 9.4 5.45 C10.47 5.05 11.53 5.05 12.6 5.45 C12.90 4.65 13.28 3.95 13.75 3.35 C14.02 3.05 14.23 3.07 14.4 3.4 C15.4 6.8 16.1 11.6 16.2 15.6 C16.2 16.27 15.83 16.6 15.1 16.6 L6.9 16.6 C6.17 16.6 5.8 16.27 5.8 15.6 Z" fill="#FFFFFF"/><path d="M6.2 15.6 C3.4 15.6 2.6 13.5 3.4 11.9 C3.8 11.1 4.6 10.9 5.0 11.1" fill="none" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round"/></svg>)svg";
    static constexpr std::string_view kCatFaceSvg =
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><circle cx="8.6" cy="8.6" r="1.0" fill="#FFFFFF"/><circle cx="13.4" cy="8.6" r="1.0" fill="#FFFFFF"/><path d="M9.5 11.2 C9.95 12.05 10.6 12.0 11.0 10.95 C11.4 12.0 12.05 12.05 12.5 11.2" fill="none" stroke="#FFFFFF" stroke-width="0.85" stroke-linecap="round" stroke-linejoin="round"/></svg>)svg";
    const float radius = std::clamp(size_px * 0.27f, 5.5f, 14.0f);
    return into_any_element(
        div()
            .relative()
            .w(px(size_px))
            .h(px(size_px))
            .flex_shrink_0()
            .rounded(px(radius))
            .bg(accent_bg)
            .child(svg_icon_doc(kCatBodySvg)
                       .absolute()
                       .left_0()
                       .top_0()
                       .w(px(size_px))
                       .h(px(size_px))
                       .text_color(on_accent))
            .child(svg_icon_doc(kCatFaceSvg)
                       .absolute()
                       .left_0()
                       .top_0()
                       .w(px(size_px))
                       .h(px(size_px))
                       .text_color(accent_bg)));
}

UiPalette make_palette(const cgui::kit::Theme& t) noexcept {
    using namespace cgui;
    UiPalette p;
    p.is_dark = t.is_dark;
    p.font_ui = t.font_family.empty() ? std::string{"Segoe UI Variable Text"} : t.font_family;
    p.font_mono = t.mono_font_family.empty() ? std::string{"Consolas"} : t.mono_font_family;

    if (t.name == "Fluent Light") {
        p.sidebar     = hex(0xF5F6F8);
        p.titlebar    = hex(0xF5F6F8);
        p.canvas      = hex(0xFAFBFD);
        p.card        = hex(0xFFFFFF);
        p.card_b      = hex(0xE4E7EC);
        p.div         = hex(0xECEEF2);
        p.subtle      = hex(0xEEF0F4);
        p.nav_active  = hex(0xE6E9EF);
        p.text        = hex(0x181A1F);
        p.sec         = hex(0x5A606D);
        p.muted       = hex(0x8C93A0);
        p.accent      = hex(0x2563EB);
        p.accent_soft = hex(0xEFF5FF);
        p.accent_b    = hex(0xBFDBFE);
        p.on_accent   = hex(0xFFFFFF);
        p.ok          = hex(0x16A34A);
        p.ok_bg       = hex(0xECFDF3);
        p.ok_b        = hex(0xBBF7D0);
        p.warn        = hex(0xD97706);
        p.warn_bg     = hex(0xFFFBEB);
        p.warn_b      = hex(0xFDE68A);
        p.danger      = hex(0xDC2626);
        p.danger_bg   = hex(0xFEF2F2);
        p.danger_b    = hex(0xFECACA);
        p.upload      = hex(0x64748B);
        p.switch_off  = hex(0xCBD5E1);
        p.knob        = hex(0xFFFFFF);
        p.backdrop    = hex(0x0F172A).with_alpha(0.28f);
        return p;
    }

    if (t.name == "Fluent Dark") {
        p.sidebar     = hex(0x111318);
        p.titlebar    = hex(0x111318);
        p.canvas      = hex(0x14171E);
        p.card        = hex(0x1A1E27);
        p.card_b      = hex(0x282E3B);
        p.div         = hex(0x222733);
        p.subtle      = hex(0x232834);
        p.nav_active  = hex(0x252B38);
        p.text        = hex(0xF1F3F7);
        p.sec         = hex(0x9AA1B0);
        p.muted       = hex(0x697080);
        p.accent      = hex(0x3B82F6);
        p.accent_soft = hex(0x192742);
        p.accent_b    = hex(0x28457A);
        p.on_accent   = hex(0xFFFFFF);
        p.ok          = hex(0x4ADE80);
        p.ok_bg       = hex(0x132A1E);
        p.ok_b        = hex(0x1F4F35);
        p.warn        = hex(0xFBBF24);
        p.warn_bg     = hex(0x2C2312);
        p.warn_b      = hex(0x5C451A);
        p.danger      = hex(0xF87171);
        p.danger_bg   = hex(0x2E171A);
        p.danger_b    = hex(0x5E282E);
        p.upload      = hex(0x818CF8);
        p.switch_off  = hex(0x3A4252);
        p.knob        = hex(0xF8FAFC);
        p.backdrop    = black().with_alpha(0.52f);
        return p;
    }

    const auto& c = t.colors;
    const bool dk = t.is_dark;
    p.sidebar     = c.surface_sidebar;
    p.titlebar    = c.surface_toolbar;
    p.canvas      = dk ? c.surface_viewport.mix(c.surface_canvas, 0.35f) : c.surface_viewport.lighten(0.02f);
    p.card        = c.surface_canvas;
    p.card_b      = c.separator;
    p.div         = c.separator.with_alpha(dk ? 0.85f : 0.72f);
    p.subtle      = c.fill_subtle;
    p.nav_active  = dk ? c.fill_hover : c.fill_subtle.darken(0.03f);
    p.text        = c.text_primary;
    p.sec         = c.text_secondary;
    p.muted       = c.text_tertiary;
    p.accent      = c.accent;
    p.accent_soft = c.accent.with_alpha(dk ? 0.16f : 0.10f);
    p.accent_b    = c.accent.with_alpha(dk ? 0.40f : 0.30f);
    p.on_accent   = c.text_on_accent;
    p.ok          = c.status_ok;
    p.ok_bg       = c.status_ok.with_alpha(dk ? 0.14f : 0.10f);
    p.ok_b        = c.status_ok.with_alpha(dk ? 0.36f : 0.28f);
    p.warn        = c.status_warn;
    p.warn_bg     = c.status_warn.with_alpha(dk ? 0.16f : 0.12f);
    p.warn_b      = c.status_warn.with_alpha(dk ? 0.38f : 0.30f);
    p.danger      = c.status_danger;
    p.danger_bg   = c.status_danger.with_alpha(dk ? 0.16f : 0.10f);
    p.danger_b    = c.status_danger.with_alpha(dk ? 0.38f : 0.30f);
    p.upload      = dk ? t.chart.indigo : c.text_secondary;
    p.switch_off  = dk ? c.fill_active : c.control_rim;
    p.knob        = white();
    p.backdrop    = c.overlay_backdrop;
    return p;
}

} // namespace cclash::ui
