module;

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

module cclash.ui.common;

import std;
import cgui;
import cgui.kit;

namespace cclash::ui {

UiIcon resolve_group_icon(std::string_view group_name, std::string_view group_type) noexcept {
    using domain::icontains;
    using domain::iequals;
    auto any = [&](std::initializer_list<std::string_view> keywords) {
        for (auto word : keywords) {
            if (icontains(group_name, word) || iequals(group_type, word)) return true;
        }
        return false;
    };
    // Short tags must not match inside names such as "Taiwan" and "Canada".
    auto tag = [&](std::string_view word) {
        if (iequals(group_type, word)) return true;
        auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
        for (std::size_t i = 0; i + word.size() <= group_name.size(); ++i) {
            const auto end = i + word.size();
            if ((!i || !letter(group_name[i - 1])) && (end == group_name.size() || !letter(group_name[end])) &&
                iequals(group_name.substr(i, word.size()), word)) return true;
        }
        return false;
    };
    if (any({"fallback", "故障转移", "容灾"})) return UiIcon::GroupFallback;
    if (any({"auto", "url-test", "urltest", "自动"})) return UiIcon::Bolt;
    if (any({"residential", "家宽", "住宅"})) return UiIcon::GroupResidential;
    if (any({"streaming", "流媒体", "国际媒体", "netflix", "youtube", "disney", "media"})) return UiIcon::GroupStreaming;
    if (any({"gaming", "游戏", "steam"})) return UiIcon::GroupGaming;
    if (tag("ai") || any({"openai", "claude", "gemini", "gpt", "大模型"})) return UiIcon::GroupAi;
    if (any({"social", "社交", "telegram", "电报", "twitter", "discord"})) return UiIcon::GroupSocial;
    if (any({"dev", "开发", "github"})) return UiIcon::GroupDev;
    if (any({"scholar", "学术"})) return UiIcon::GroupScholar;
    if (any({"iplc", "iepl", "专线", "bgp"})) return UiIcon::GroupIplc;
    if (any({"direct", "直连"})) return UiIcon::Direct;
    if (tag("ad") || any({"reject", "adblock", "ads", "广告", "拦截"})) return UiIcon::ShieldBlock;
    if (any({"microsoft", "微软"})) return UiIcon::GroupMicrosoft;
    if (any({"apple", "苹果"})) return UiIcon::GroupApple;
    if (any({"google", "谷歌"})) return UiIcon::GroupGoogle;
    if (any({"final", "兜底", "漏网之鱼", "others"})) return UiIcon::GroupFinal;
    return UiIcon::Nodes;
}

std::string_view icon_svg(UiIcon ic) noexcept {
    switch (ic) {
        case UiIcon::SidebarToggle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="1.5" y="2.5" width="13" height="11" rx="2.5"/><path d="M5.5 3 V13"/></svg>)svg";
        case UiIcon::Overview:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2" width="5.2" height="5.2" rx="1.4"/><rect x="8.8" y="2" width="5.2" height="5.2" rx="1.4"/><rect x="2" y="8.8" width="5.2" height="5.2" rx="1.4"/><rect x="8.8" y="8.8" width="5.2" height="5.2" rx="1.4"/></svg>)svg";
        case UiIcon::Nodes:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M2.2 8 H13.8 M8 2.2 C6 4.5 6 11.5 8 13.8 M8 2.2 C10 4.5 10 11.5 8 13.8"/></svg>)svg";
        case UiIcon::Profiles:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.5 L14 5.5 L8 8.5 L2 5.5 Z M2 8.8 L8 11.8 L14 8.8 M2 11.8 L8 14.5 L14 11.8"/></svg>)svg";
        case UiIcon::Connections:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M3 5.5 H13 M10.2 2.8 L13 5.5 L10.2 8.2 M13 10.5 H3 M5.8 7.8 L3 10.5 L5.8 13.2"/></svg>)svg";
        case UiIcon::Stats:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 13 H13.5"/><path d="M4.5 13 V8.5 M8 13 V4 M11.5 13 V6.5"/></svg>)svg";
        case UiIcon::Rules:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 3.5 H13.5 L9.5 8.2 V12.5 L6.5 13.8 V8.2 Z"/></svg>)svg";
        case UiIcon::Dns:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2.5" width="12" height="4.4" rx="1.4"/><rect x="2" y="9.1" width="12" height="4.4" rx="1.4"/><circle cx="4.6" cy="4.7" r="0.7" fill="#FFFFFF" stroke="none"/><circle cx="4.6" cy="11.3" r="0.7" fill="#FFFFFF" stroke="none"/><path d="M7.4 4.7 H11.6 M7.4 11.3 H11.6"/></svg>)svg";
        case UiIcon::Logs:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2.5" width="12" height="11" rx="2"/><path d="M4.5 6 L6.8 8 L4.5 10 M8 10 H11.5"/></svg>)svg";
        case UiIcon::Diagnostics:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M2 8.5 H4.8 L6.6 4 L9.4 12.2 L11.2 8.5 H14"/></svg>)svg";
        case UiIcon::Sync:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M12.6 6.2 A4.8 4.8 0 0 0 4.2 4.6 M12.8 3.2 V6.2 H9.8"/><path d="M3.4 9.8 A4.8 4.8 0 0 0 11.8 11.4 M3.2 12.8 V9.8 H6.2"/></svg>)svg";
        case UiIcon::Settings:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="5.5"/><circle cx="8" cy="8" r="2"/></svg>)svg";
        case UiIcon::Sun:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="3.4" fill="#FFFFFF" fill-opacity="0.14" stroke="none"/><circle cx="8" cy="8" r="3.4"/><path d="M8 1.55 V2.85 M8 13.15 V14.45 M1.55 8 H2.85 M13.15 8 H14.45 M3.44 3.44 L4.36 4.36 M11.64 11.64 L12.56 12.56 M12.56 3.44 L11.64 4.36 M4.36 11.64 L3.44 12.56"/></svg>)svg";
        case UiIcon::Moon:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z" fill="#FFFFFF" fill-opacity="0.14" stroke="none"/><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z"/></svg>)svg";
        case UiIcon::Bolt:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M9 2 L3.8 8.8 H8 L7 14 L12.2 7.2 H8 Z"/></svg>)svg";
        case UiIcon::Refresh:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M12.8 8 A4.8 4.8 0 1 1 11.4 4.6 M11.6 2.5 V5.2 H8.9"/></svg>)svg";
        case UiIcon::ChevronRight:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M6.2 4.5 L9.8 8 L6.2 11.5"/></svg>)svg";
        case UiIcon::ChevronLeft:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M9.8 4.5 L6.2 8 L9.8 11.5"/></svg>)svg";
        case UiIcon::ChevronDown:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 6.2 L8 9.8 L11.5 6.2"/></svg>)svg";
        case UiIcon::ChevronUp:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 9.8 L8 6.2 L11.5 9.8"/></svg>)svg";
        case UiIcon::NavBack:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M12.8 8 H3.4 M6.9 4.5 L3.4 8 L6.9 11.5"/></svg>)svg";
        case UiIcon::NavForward:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3.2 8 H12.6 M9.1 4.5 L12.6 8 L9.1 11.5"/></svg>)svg";
        case UiIcon::Search:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="6.6" cy="6.6" r="4.1"/><path d="M10 10 L13.4 13.4"/></svg>)svg";
        case UiIcon::SortUp:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5 V3.5 M2.8 5.8 L5 3.5 L7.2 5.8 M9.5 5 H13.5 M9.5 8 H12.5 M9.5 11 H11.5"/></svg>)svg";
        case UiIcon::EyeOff:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="5.5"/><path d="M4.2 11.8 L11.8 4.2"/></svg>)svg";
        case UiIcon::Plus:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.55" stroke-linecap="round" stroke-linejoin="round"><path d="M8 3.2 V12.8 M3.2 8 H12.8"/></svg>)svg";
        case UiIcon::MoreH:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><circle cx="4.2" cy="8" r="1.15"/><circle cx="8" cy="8" r="1.15"/><circle cx="11.8" cy="8" r="1.15"/></svg>)svg";
        case UiIcon::Grip:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><circle cx="5.9" cy="4.4" r="1.0"/><circle cx="10.1" cy="4.4" r="1.0"/><circle cx="5.9" cy="8.0" r="1.0"/><circle cx="10.1" cy="8.0" r="1.0"/><circle cx="5.9" cy="11.6" r="1.0"/><circle cx="10.1" cy="11.6" r="1.0"/></svg>)svg";
        case UiIcon::ListView:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3 4.5 H13 M3 8 H13 M3 11.5 H13"/></svg>)svg";
        case UiIcon::GridView:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><rect x="2.5" y="2.5" width="4.5" height="4.5" rx="1"/><rect x="9" y="2.5" width="4.5" height="4.5" rx="1"/><rect x="2.5" y="9" width="4.5" height="4.5" rx="1"/><rect x="9" y="9" width="4.5" height="4.5" rx="1"/></svg>)svg";
        case UiIcon::Folder:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.4 L7.7 4.6 H12.4 C13.2 4.6 13.8 5.2 13.8 6 V11.8 C13.8 12.6 13.2 13.2 12.4 13.2 H3.6 C2.8 13.2 2.2 12.6 2.2 11.8 Z"/></svg>)svg";
        case UiIcon::Close:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5"/></svg>)svg";
        case UiIcon::Pause:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.65" stroke-linecap="round"><path d="M5.8 3.8 V12.2 M10.2 3.8 V12.2"/></svg>)svg";
        case UiIcon::Play:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#FFFFFF"><path d="M5 3.5 L12.5 8 L5 12.5 Z"/></svg>)svg";
        case UiIcon::CheckCircle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M5.2 8.2 L7.2 10.2 L10.8 6"/></svg>)svg";
        case UiIcon::AlertCircle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M8 5 V8.6 M8 10.8 V11.2"/></svg>)svg";
        case UiIcon::Copy:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><rect x="5.5" y="5.5" width="7.5" height="7.8" rx="1.5"/><path d="M5.5 10.2 H4 C3.2 10.2 2.5 9.5 2.5 8.7 V3.8 C2.5 3 3.2 2.3 4 2.3 H9 C9.8 2.3 10.5 3 10.5 3.8 V5.5"/></svg>)svg";
        case UiIcon::ShieldBlock:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 L12.8 4.2 V7.8 C12.8 10.8 10.7 13 8 13.8 C5.3 13 3.2 10.8 3.2 7.8 V4.2 Z M6 6.2 L10 10.2 M10 6.2 L6 10.2"/></svg>)svg";
        case UiIcon::ShieldCheck:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 L12.8 4.2 V7.8 C12.8 10.8 10.7 13 8 13.8 C5.3 13 3.2 10.8 3.2 7.8 V4.2 Z"/><path d="M5.7 8.1 L7.3 9.7 L10.5 6.4"/></svg>)svg";
        case UiIcon::Globe:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="#FFFFFF" stroke-width="1.45" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><path d="M3.4 9 H20.6 M3.4 15 H20.6 M12 3 C9.2 5.6 8.6 8.8 8.6 12 C8.6 15.2 9.2 18.4 12 21 M12 3 C14.8 5.6 15.4 8.8 15.4 12 C15.4 15.2 14.8 18.4 12 21"/></svg>)svg";
        case UiIcon::Direct:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M3 8 H13 M9.5 4.5 L13 8 L9.5 11.5"/></svg>)svg";
        case UiIcon::WinMin:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round"><path d="M3 8 H13"/></svg>)svg";
        case UiIcon::WinMax:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="10" height="10" rx="1.6"/></svg>)svg";
        case UiIcon::WinClose:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round"><path d="M3.5 3.5 L12.5 12.5 M12.5 3.5 L3.5 12.5"/></svg>)svg";
        case UiIcon::ArrowRightLong:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 14" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M1 7 H30 M24 2.5 L30 7 L24 11.5"/></svg>)svg";
        case UiIcon::ArrowRightSm:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round"><path d="M2 6 H9.5 M6.8 3.3 L9.5 6 L6.8 8.7"/></svg>)svg";
        case UiIcon::Check:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M3.2 8.4 L6.5 11.6 L12.8 4.8"/></svg>)svg";
        case UiIcon::EditPen:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M11.2 2.6 L13.4 4.8 L5.4 12.8 L2.5 13.5 L3.2 10.6 Z M9.8 4.0 L12.0 6.2"/></svg>)svg";
        case UiIcon::ExportBox:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M13 9.2 V12.2 C13 12.9 12.4 13.5 11.7 13.5 H3.8 C3.1 13.5 2.5 12.9 2.5 12.2 V4.3 C2.5 3.6 3.1 3.0 3.8 3.0 H6.8 M9.5 2.5 H13.5 V6.5 M13.3 2.7 L7.5 8.5"/></svg>)svg";
        case UiIcon::ImportFolder:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M2.2 4.5 C2.2 3.7 2.8 3.1 3.6 3.1 H6.2 L7.5 4.5 H12.4 C13.2 4.5 13.8 5.1 13.8 5.9 V11.9 C13.8 12.7 13.2 13.3 12.4 13.3 H3.6 C2.8 13.3 2.2 12.7 2.2 11.9 Z M8 10.8 V6.6 M6.2 8.3 L8 6.5 L9.8 8.3"/></svg>)svg";
        case UiIcon::CloudPull:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M4.6 11.6 H3.9 C2.6 11.6 1.7 10.6 1.7 9.3 C1.7 8.1 2.5 7.2 3.7 7.1 C4.1 4.9 5.9 3.4 8.1 3.4 C10.5 3.4 12.3 5.1 12.5 7.4 C13.5 7.6 14.3 8.5 14.3 9.6 C14.3 10.7 13.4 11.6 12.2 11.6 H11.4 M8 7.5 V12.5 M6.1 10.7 L8 12.6 L9.9 10.7"/></svg>)svg";
        case UiIcon::CloudPush:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M4.6 11.8 H3.9 C2.6 11.8 1.7 10.8 1.7 9.5 C1.7 8.3 2.5 7.4 3.7 7.3 C4.1 5.1 5.9 3.6 8.1 3.6 C10.5 3.6 12.3 5.3 12.5 7.6 C13.5 7.8 14.3 8.7 14.3 9.8 C14.3 10.9 13.4 11.8 12.2 11.8 H11.4 M8 12.4 V7.4 M6.1 9.2 L8 7.3 L9.9 9.2"/></svg>)svg";
        case UiIcon::RestoreHistory:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M3.4 8 A4.6 4.6 0 1 0 4.8 4.7 L3.2 6.2 M3.2 3.5 V6.2 H5.9"/></svg>)svg";
        case UiIcon::UpdateArrow:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M8 10.8 V5.2 M5.7 7.5 L8 5.2 L10.3 7.5"/></svg>)svg";
        case UiIcon::Restart:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.45" stroke-linecap="round" stroke-linejoin="round"><path d="M12.8 8 A4.8 4.8 0 1 1 11.4 4.6 M12.0 2.5 V5.4 H9.1"/></svg>)svg";
        case UiIcon::ArrowRight:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.45" stroke-linecap="round" stroke-linejoin="round"><path d="M2.6 8 H13.4 M9.8 4.5 L13.4 8 L9.8 11.5"/></svg>)svg";
        case UiIcon::Power:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.55" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 V7.6 M4.5 4.4 A5.2 5.2 0 1 0 11.5 4.4"/></svg>)svg";
        case UiIcon::QrCode:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="2.2" y="2.2" width="4.4" height="4.4" rx="0.8"/><rect x="9.4" y="2.2" width="4.4" height="4.4" rx="0.8"/><rect x="2.2" y="9.4" width="4.4" height="4.4" rx="0.8"/><path d="M9.4 9.4 H11.2 V11.2 M13.8 9.4 V13.8 H9.4"/></svg>)svg";
        case UiIcon::Link:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M6.8 9.2 L9.2 6.8 M5.6 11.8 L4.4 10.6 C3.4 9.6 3.4 8.0 4.4 7.0 L6.0 5.4 C7.0 4.4 8.6 4.4 9.6 5.4 M10.4 4.2 L11.6 5.4 C12.6 6.4 12.6 8.0 11.6 9.0 L10.0 10.6 C9.0 11.6 7.4 11.6 6.4 10.6"/></svg>)svg";
        case UiIcon::Trash:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M2.8 4.4 H13.2 M6 2.5 H10 M4.2 4.4 L4.9 12.6 C5.0 13.2 5.5 13.7 6.1 13.7 H9.9 C10.5 13.7 11.0 13.2 11.1 12.6 L11.8 4.4"/></svg>)svg";
        case UiIcon::Apps:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="2.2" y="2.2" width="3.2" height="3.2" rx="0.7"/><rect x="6.4" y="2.2" width="3.2" height="3.2" rx="0.7"/><rect x="10.6" y="2.2" width="3.2" height="3.2" rx="0.7"/><rect x="2.2" y="6.4" width="3.2" height="3.2" rx="0.7"/><rect x="6.4" y="6.4" width="3.2" height="3.2" rx="0.7"/><rect x="10.6" y="6.4" width="3.2" height="3.2" rx="0.7"/><rect x="2.2" y="10.6" width="3.2" height="3.2" rx="0.7"/><rect x="6.4" y="10.6" width="3.2" height="3.2" rx="0.7"/><rect x="10.6" y="10.6" width="3.2" height="3.2" rx="0.7"/></svg>)svg";
        case UiIcon::Bell:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M4.2 10.6 V7.2 A3.8 3.8 0 0 1 11.8 7.2 V10.6 L13.2 12 H2.8 Z M6.6 13.4 A1.5 1.5 0 0 0 9.4 13.4"/></svg>)svg";
        case UiIcon::Tile:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="2.5" width="12" height="11" rx="2.4"/><path d="M2 7.5 H14 M8 7.5 V13.5"/></svg>)svg";
        case UiIcon::Battery:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><rect x="1.8" y="4.5" width="10.8" height="7" rx="1.6"/><path d="M14.2 6.6 V9.4 M5.5 6.8 V9.2 M8.2 6.8 V9.2"/></svg>)svg";
        case UiIcon::GroupFallback:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M10 1.8 L17 4.6 V9 Q17 15 10 18.3 Q3 15 3 9 V4.6 Z M6.7 7.6 H13.2 L11.5 5.9 M13.2 11.1 H6.7 L8.4 12.8"/></svg>)svg";
        case UiIcon::GroupResidential:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M2 9 L10 2 18 9 M4 7.6 V17 H8 V12 H12 V17 H16 V7.6"/></svg>)svg";
        case UiIcon::GroupIplc:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M2 6 H17 L13 2.5 M18 14 H3 L7 17.5"/></svg>)svg";
        case UiIcon::GroupStreaming:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M4 3 H16 Q18 3 18 5 V13 Q18 15 16 15 H4 Q2 15 2 13 V5 Q2 3 4 3 Z M8.4 6.3 L12.8 9 8.4 11.7 Z M7 18 H13"/></svg>)svg";
        case UiIcon::GroupGaming:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M6 5 H14 C17 5 18 10 18.4 14 Q18.5 18 15.5 15.8 L13 13 H7 L4.5 15.8 Q1.5 18 1.6 14 C2 10 3 5 6 5 Z M5 9 H8 M6.5 7.5 V10.5 M12 9.8 H12.2 M14.3 8.1 H14.5"/></svg>)svg";
        case UiIcon::GroupAi:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M10 1.8 Q11.2 8.8 18.2 10 Q11.2 11.2 10 18.2 Q8.8 11.2 1.8 10 Q8.8 8.8 10 1.8 Z"/></svg>)svg";
        case UiIcon::GroupSocial:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M6 3 H14 Q18 3 18 7 V11 Q18 15 14 15 H9 L4 18 V14.5 Q2 13.5 2 11 V7 Q2 3 6 3 Z M6 8 H14 M6 11 H11"/></svg>)svg";
        case UiIcon::GroupDev:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M5.5 5.8 L1.5 10 5.5 14.2 M14.5 5.8 L18.5 10 14.5 14.2 M12 3 L8 17"/></svg>)svg";
        case UiIcon::GroupScholar:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M10 5 Q6 2 2 3.5 V15 Q6 13.5 10 16.5 Q14 13.5 18 15 V3.5 Q14 2 10 5 V16.5"/></svg>)svg";
        case UiIcon::GroupMicrosoft:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 3 H8.5 V8.5 H3 Z M11.5 3 H17 V8.5 H11.5 Z M3 11.5 H8.5 V17 H3 Z M11.5 11.5 H17 V17 H11.5 Z"/></svg>)svg";
        case UiIcon::GroupApple:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M10 6.5 C3 2.7 1.5 10.5 5.8 16.5 Q7 18.4 10 17 Q13 18.4 14.5 16.4 L16.5 13 Q12 10.5 16 7 Q14 4.4 10 6.5 Z M10.5 4 Q11 1.8 13.5 1.8 Q13 4 10.5 4 Z"/></svg>)svg";
        case UiIcon::GroupGoogle:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M15.4 4.5 A7.7 7.7 0 1 0 17.55 9.2 H10 V12 H14.2 A4.7 4.7 0 1 1 13.3 6.6 Z"/></svg>)svg";
        case UiIcon::GroupFinal:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M18 10 A8 8 0 1 1 2 10 A8 8 0 1 1 18 10 Z M13.8 6.2 L11.5 11.5 6.2 13.8 8.5 8.5 Z"/></svg>)svg";
        case UiIcon::Lock:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M5 8 V6 A5 5 0 0 1 15 6 V8 M4 8 H16 Q18 8 18 10 V16 Q18 18 16 18 H4 Q2 18 2 16 V10 Q2 8 4 8 Z M10 12 V14"/></svg>)svg";
        case UiIcon::Command:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M7 7 H4.5 A2.5 2.5 0 1 1 7 4.5 V15.5 A2.5 2.5 0 1 1 4.5 13 H15.5 A2.5 2.5 0 1 1 13 15.5 V4.5 A2.5 2.5 0 1 1 15.5 7 Z"/></svg>)svg";
        case UiIcon::PhoneTransfer:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="#FFFFFF" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M12 5 V4 Q12 2 10 2 H4 Q2 2 2 4 V16 Q2 18 4 18 H10 Q12 18 12 16 V15 M6 15 H8 M8 10 H18 M15 7 L18 10 15 13"/></svg>)svg";
        case UiIcon::Palette:
            return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.2 A5.8 5.8 0 1 0 9.6 13.6 C10.4 13.4 10.6 12.6 10.2 11.9 C9.8 11.3 10.2 10.5 11.0 10.5 H12.2 A2.4 2.4 0 0 0 14.5 7.9 A5.8 5.8 0 0 0 8 2.2 Z"/><circle cx="5.4" cy="6.8" r="0.7" fill="#FFFFFF" stroke="none"/><circle cx="7.8" cy="5.0" r="0.7" fill="#FFFFFF" stroke="none"/><circle cx="10.4" cy="6.2" r="0.7" fill="#FFFFFF" stroke="none"/></svg>)svg";
    }
    return {};
}

std::string_view flag_svg(std::string_view code) noexcept {
    if (code == "EU") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 30 20"><rect width="30" height="20" fill="#003399"/>)svg"
                R"svg(<path fill="#FFCC00" d="M15.00 3.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M18.00 3.80l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M20.20 6.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M21.00 9.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M20.20 12.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M18.00 14.20l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M15.00 15.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M12.00 14.20l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M9.80 12.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M9.00 9.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M9.80 6.00l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                R"svg(<path fill="#FFCC00" d="M12.00 3.80l.25.66.7.03-.55.44.19.68-.59-.38-.59.38.19-.68-.55-.44.7-.03Z"/>)svg"
                "</svg>";
    }
    if (code == "PL") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 30 20"><rect width="30" height="20" fill="#FFFFFF"/><rect y="10" width="30" height="10" fill="#DC143C"/></svg>)svg";
    }
    if (code == "AE") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 30 20"><rect width="30" height="20" fill="#FFFFFF"/><rect width="30" height="6.667" fill="#009639"/><rect y="13.333" width="30" height="6.667" fill="#101010"/><rect width="7.5" height="20" fill="#EF3340"/></svg>)svg";
    }
    if (code == "HK") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#DE2910"/><circle cx="9" cy="4.0" r="1.5" fill="#FFFFFF"/><circle cx="11.4" cy="5.7" r="1.5" fill="#FFFFFF"/><circle cx="10.5" cy="8.5" r="1.5" fill="#FFFFFF"/><circle cx="7.5" cy="8.5" r="1.5" fill="#FFFFFF"/><circle cx="6.6" cy="5.7" r="1.5" fill="#FFFFFF"/><circle cx="9" cy="6.5" r="0.9" fill="#DE2910"/></svg>)svg";
    }
    if (code == "JP") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#FFFFFF"/><circle cx="9" cy="6.5" r="3.4" fill="#BC002D"/></svg>)svg";
    }
    if (code == "US") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#FFFFFF"/><rect y="0" width="18" height="1.86" fill="#B22234"/><rect y="3.71" width="18" height="1.86" fill="#B22234"/><rect y="7.43" width="18" height="1.86" fill="#B22234"/><rect y="11.14" width="18" height="1.86" fill="#B22234"/><rect width="8" height="7.43" fill="#3C3B6E"/><circle cx="2.0" cy="2.0" r="0.6" fill="#FFFFFF"/><circle cx="4.0" cy="2.0" r="0.6" fill="#FFFFFF"/><circle cx="6.0" cy="2.0" r="0.6" fill="#FFFFFF"/><circle cx="3.0" cy="3.7" r="0.6" fill="#FFFFFF"/><circle cx="5.0" cy="3.7" r="0.6" fill="#FFFFFF"/><circle cx="2.0" cy="5.4" r="0.6" fill="#FFFFFF"/><circle cx="4.0" cy="5.4" r="0.6" fill="#FFFFFF"/><circle cx="6.0" cy="5.4" r="0.6" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "SG") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="6.5" fill="#EF3340"/><rect y="6.5" width="18" height="6.5" fill="#FFFFFF"/><circle cx="4.5" cy="3.3" r="2.1" fill="#FFFFFF"/><circle cx="5.3" cy="3.3" r="1.75" fill="#EF3340"/><circle cx="6.5" cy="2.3" r="0.45" fill="#FFFFFF"/><circle cx="7.6" cy="3.1" r="0.45" fill="#FFFFFF"/><circle cx="7.1" cy="4.3" r="0.45" fill="#FFFFFF"/><circle cx="5.9" cy="4.3" r="0.45" fill="#FFFFFF"/><circle cx="5.5" cy="3.1" r="0.45" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "TW") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#FE0000"/><rect width="9" height="6.5" fill="#000095"/><circle cx="4.5" cy="3.25" r="2.0" fill="#FFFFFF"/><circle cx="4.5" cy="3.25" r="1.2" fill="#000095"/><circle cx="4.5" cy="3.25" r="0.9" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "DE") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="4.34" fill="#18181B"/><rect y="4.34" width="18" height="4.33" fill="#DD0000"/><rect y="8.67" width="18" height="4.33" fill="#FFCE00"/></svg>)svg";
    }
    if (code == "KR") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#FFFFFF"/><circle cx="9" cy="6.5" r="3.1" fill="#CD2E3A"/><path d="M5.9 6.5 A3.1 3.1 0 0 0 12.1 6.5 A1.55 1.55 0 0 1 9 6.5 A1.55 1.55 0 0 0 5.9 6.5 Z" fill="#0047A0"/><path d="M2.2 3.8 L4.4 2.0 M2.9 4.6 L5.1 2.8 M12.9 2.0 L15.1 3.8 M13.6 9.2 L15.8 11.0 M2.2 9.2 L4.4 11.0" stroke="#18181B" stroke-width="0.9" stroke-linecap="round"/></svg>)svg";
    }
    if (code == "GB" || code == "UK") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#012169"/><path d="M0 0 L18 13 M18 0 L0 13" stroke="#FFFFFF" stroke-width="2.4"/><path d="M0 0 L18 13 M18 0 L0 13" stroke="#C8102E" stroke-width="1.1"/><path d="M9 0 V13 M0 6.5 H18" stroke="#FFFFFF" stroke-width="3.6"/><path d="M9 0 V13 M0 6.5 H18" stroke="#C8102E" stroke-width="2.1"/></svg>)svg";
    }
    if (code == "FR") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="6" height="13" fill="#002395"/><rect x="6" width="6" height="13" fill="#FFFFFF"/><rect x="12" width="6" height="13" fill="#ED2939"/></svg>)svg";
    }
    if (code == "NL") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="4.34" fill="#AE1C28"/><rect y="4.34" width="18" height="4.33" fill="#FFFFFF"/><rect y="8.67" width="18" height="4.33" fill="#21468B"/></svg>)svg";
    }
    if (code == "CA") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="4.5" height="13" fill="#D80621"/><rect x="4.5" width="9" height="13" fill="#FFFFFF"/><rect x="13.5" width="4.5" height="13" fill="#D80621"/><path d="M9 2.6 L10.0 5.0 L12.0 4.6 L11.0 6.8 L12.2 7.5 L10.2 8.2 L9.5 9.2 V10.5 H8.5 V9.2 L7.8 8.2 L5.8 7.5 L7.0 6.8 L6.0 4.6 L8.0 5.0 Z" fill="#D80621"/></svg>)svg";
    }
    if (code == "AU") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#00008B"/><path d="M0 0 L9 6.5 M9 0 L0 6.5" stroke="#FFFFFF" stroke-width="1.3"/><path d="M4.5 0 V6.5 M0 3.25 H9" stroke="#FFFFFF" stroke-width="2.0"/><path d="M4.5 0 V6.5 M0 3.25 H9" stroke="#FF0000" stroke-width="1.1"/><circle cx="4.5" cy="9.8" r="1.2" fill="#FFFFFF"/><circle cx="13.5" cy="3.5" r="0.7" fill="#FFFFFF"/><circle cx="15.2" cy="5.8" r="0.65" fill="#FFFFFF"/><circle cx="12.2" cy="6.6" r="0.65" fill="#FFFFFF"/><circle cx="13.8" cy="9.8" r="0.8" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "IN") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="4.34" fill="#FF9933"/><rect y="4.34" width="18" height="4.33" fill="#FFFFFF"/><rect y="8.67" width="18" height="4.33" fill="#138808"/><circle cx="9" cy="6.5" r="1.5" fill="none" stroke="#000080" stroke-width="0.75"/></svg>)svg";
    }
    if (code == "RU") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="4.34" fill="#FFFFFF"/><rect y="4.34" width="18" height="4.33" fill="#0039A6"/><rect y="8.67" width="18" height="4.33" fill="#D52B1E"/></svg>)svg";
    }
    if (code == "TR") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#E30A17"/><circle cx="7.2" cy="6.5" r="2.9" fill="#FFFFFF"/><circle cx="8.1" cy="6.5" r="2.3" fill="#E30A17"/><circle cx="11.3" cy="6.5" r="1.0" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "CH") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#D52B1E"/><rect x="7.6" y="2.6" width="2.8" height="7.8" fill="#FFFFFF"/><rect x="5.1" y="5.1" width="7.8" height="2.8" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "SE") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#006AA7"/><rect x="5.2" width="2.6" height="13" fill="#FECC02"/><rect y="5.2" width="18" height="2.6" fill="#FECC02"/></svg>)svg";
    }
    if (code == "IT") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="6" height="13" fill="#009246"/><rect x="6" width="6" height="13" fill="#FFFFFF"/><rect x="12" width="6" height="13" fill="#CE2B37"/></svg>)svg";
    }
    if (code == "ES") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="3.25" fill="#AA151B"/><rect y="3.25" width="18" height="6.5" fill="#F1BF00"/><rect y="9.75" width="18" height="3.25" fill="#AA151B"/><rect x="4.0" y="4.8" width="2.4" height="3.4" rx="0.5" fill="#AA151B"/></svg>)svg";
    }
    if (code == "BR") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#009C3B"/><polygon points="9,1.5 16.2,6.5 9,11.5 1.8,6.5" fill="#FFDF00"/><circle cx="9" cy="6.5" r="2.6" fill="#002776"/><path d="M6.6 6.1 Q9 5.3 11.4 7.0" fill="none" stroke="#FFFFFF" stroke-width="0.7"/></svg>)svg";
    }
    if (code == "MY") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#FFFFFF"/><rect y="0" width="18" height="1.86" fill="#CC0001"/><rect y="3.71" width="18" height="1.86" fill="#CC0001"/><rect y="7.43" width="18" height="1.86" fill="#CC0001"/><rect y="11.14" width="18" height="1.86" fill="#CC0001"/><rect width="8.6" height="7.43" fill="#010066"/><circle cx="3.8" cy="3.7" r="2.0" fill="#FFCC00"/><circle cx="4.5" cy="3.7" r="1.65" fill="#010066"/><circle cx="6.2" cy="3.7" r="0.95" fill="#FFCC00"/></svg>)svg";
    }
    if (code == "TH") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="2.2" fill="#A51931"/><rect y="2.2" width="18" height="2.1" fill="#F4F5F8"/><rect y="4.3" width="18" height="4.4" fill="#2D2A4A"/><rect y="8.7" width="18" height="2.1" fill="#F4F5F8"/><rect y="10.8" width="18" height="2.2" fill="#A51931"/></svg>)svg";
    }
    if (code == "VN") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#DA251D"/><polygon points="9,2.8 9.9,5.5 12.7,5.5 10.4,7.2 11.3,9.9 9,8.2 6.7,9.9 7.6,7.2 5.3,5.5 8.1,5.5" fill="#FFFF00"/></svg>)svg";
    }
    if (code == "PH") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="6.5" fill="#0038A8"/><rect y="6.5" width="18" height="6.5" fill="#CE1126"/><polygon points="0,0 7.6,6.5 0,13" fill="#FFFFFF"/><circle cx="2.7" cy="6.5" r="1.4" fill="#FCD116"/></svg>)svg";
    }
    if (code == "ID") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="6.5" fill="#CE1126"/><rect y="6.5" width="18" height="6.5" fill="#FFFFFF"/></svg>)svg";
    }
    if (code == "AR") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="4.34" fill="#74ACDF"/><rect y="4.34" width="18" height="4.33" fill="#FFFFFF"/><rect y="8.67" width="18" height="4.33" fill="#74ACDF"/><circle cx="9" cy="6.5" r="1.45" fill="#F6B40E"/></svg>)svg";
    }
    if (code == "CN") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#DE2910"/><polygon points="3.8,2.1 4.4,3.8 6.1,3.8 4.7,4.8 5.2,6.5 3.8,5.5 2.4,6.5 2.9,4.8 1.5,3.8 3.2,3.8" fill="#FFDE00"/><circle cx="7.0" cy="2.0" r="0.55" fill="#FFDE00"/><circle cx="8.0" cy="3.2" r="0.55" fill="#FFDE00"/><circle cx="8.0" cy="4.9" r="0.55" fill="#FFDE00"/><circle cx="7.0" cy="6.1" r="0.55" fill="#FFDE00"/></svg>)svg";
    }
    if (code == "MO") {
        return R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 13"><rect width="18" height="13" fill="#00785E"/><circle cx="9" cy="7.2" r="2.2" fill="#FFFFFF"/><circle cx="9" cy="3.6" r="0.7" fill="#FFDE00"/><circle cx="6.8" cy="4.3" r="0.5" fill="#FFDE00"/><circle cx="11.2" cy="4.3" r="0.5" fill="#FFDE00"/><rect x="5.4" y="9.8" width="7.2" height="0.9" rx="0.45" fill="#FFFFFF"/></svg>)svg";
    }
    return {};
}

cgui::SvgDocumentElement render_icon(UiIcon ic, cgui::Hsla color, float size_px) {
    return cgui::svg_icon_doc(icon_svg(ic))
        .w(cgui::px(size_px))
        .h(cgui::px(size_px))
        .text_color(color)
        .flex_shrink_0();
}

cgui::AnyElement brand_badge(cgui::Hsla accent_bg, cgui::Hsla on_accent, float size_px) {
    using namespace cgui;
    // Refined poised cat silhouette matching the launcher icon: ~15% optical breathing margin
    // on all sides, clean curled tail, expressive eyes, and no clumsy mouth squiggle.
    static constexpr std::string_view kCatBodySvg =
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><path d="M6.5 15.75 C6.6 11.75 7.3 6.95 8.3 3.55 C8.47 3.22 8.68 3.20 8.95 3.50 C9.42 4.10 9.80 4.80 10.1 5.60 C11.17 5.20 12.23 5.20 13.3 5.60 C13.60 4.80 13.98 4.10 14.45 3.50 C14.72 3.20 14.93 3.22 15.1 3.55 C16.1 6.95 16.8 11.75 16.9 15.75 C16.9 16.42 16.53 16.75 15.8 16.75 L7.6 16.75 C6.87 16.75 6.5 16.42 6.5 15.75 Z" fill="#FFFFFF"/><path d="M6.9 15.75 C4.1 15.75 3.3 13.65 4.1 12.05 C4.5 11.25 5.3 11.05 5.7 11.25" fill="none" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round"/></svg>)svg";
    static constexpr std::string_view kCatEyesSvg =
        R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><circle cx="9.3" cy="8.75" r="1.02" fill="#FFFFFF"/><circle cx="14.1" cy="8.75" r="1.02" fill="#FFFFFF"/></svg>)svg";
    const float radius = std::clamp(size_px * 0.28f, 6.0f, 14.0f);
    const float inner_px = std::max(12.0f, size_px - 2.0f);
    const Hsla top_col = accent_bg.lighten(0.055f);
    const Hsla bot_col = accent_bg.darken(0.065f);
    const Hsla rim_col = on_accent.with_alpha(0.22f);
    const Hsla eye_col = accent_bg.darken(0.05f);
    return into_any_element(
        div()
            .flex()
            .items_center()
            .justify_center()
            .w(px(size_px))
            .h(px(size_px))
            .flex_shrink_0()
            .rounded(px(radius))
            .bg_gradient(top_col, bot_col, cgui::kit::kVerticalGradientRadians)
            .border_1()
            .border_color(rim_col)
            .child(div()
                       .relative()
                       .w(px(inner_px))
                       .h(px(inner_px))
                       .flex_shrink_0()
                       .child(svg_icon_doc(kCatBodySvg)
                                  .absolute()
                                  .left_0()
                                  .top_0()
                                  .w(px(inner_px))
                                  .h(px(inner_px))
                                  .text_color(on_accent))
                       .child(svg_icon_doc(kCatEyesSvg)
                                  .absolute()
                                  .left_0()
                                  .top_0()
                                  .w(px(inner_px))
                                  .h(px(inner_px))
                                  .text_color(eye_col))));
}

cgui::AnyElement site_brand_badge(const UiWebsiteProbeCard& card, const UiPalette& p, float size_px) {
    using namespace cgui;
    const bool dk = p.is_dark;
    const float radius = (size_px >= 24.0f) ? 6.5f : 5.5f;

    // Priority 1: Real runtime-fetched & locally cached website favicon (straight 32bpp BGRA)
    if (card.favicon.valid()) {
        const float icon_sz = std::round(size_px * 0.76f);
        const bool light_plate_in_dark = dk && card.favicon.dark_glyph;
        const Hsla plate_bg = light_plate_in_dark ? hex(0xE8EDF5) : (dk ? hex(0x232834) : hex(0xF8FAFC));
        const bool show_border = !light_plate_in_dark;

        return into_any_element(
            div()
                .flex()
                .items_center()
                .justify_center()
                .w(px(size_px))
                .h(px(size_px))
                .flex_shrink_0()
                .rounded(px(radius))
                .bg(plate_bg)
                .when(show_border, [&](auto& d) { d.border_1().border_color(p.card_border); })
                .child(ImageElement{
                           AtlasKey{0xFA71C04ull, card.favicon.cache_hash},
                           Size<DevicePixels>{
                               DevicePixels{static_cast<std::int32_t>(card.favicon.width)},
                               DevicePixels{static_cast<std::int32_t>(card.favicon.height)}},
                           *card.favicon.bgra}
                           .w(px(icon_sz))
                           .h(px(icon_sz))
                           .rounded(px(3.5f))));
    }

    // Priority 2: Minimal lightweight category-tinted vector fallback (zero bundled brand SVGs)
    Hsla bg = p.subtle;
    Hsla fg = p.text_secondary;
    switch (card.category) {
        case domain::WebsiteCategory::Domestic:
            bg = dk ? hex(0x172554) : hex(0xEFF6FF);
            fg = dk ? hex(0x60A5FA) : hex(0x2563EB);
            break;
        case domain::WebsiteCategory::Ai:
            bg = dk ? hex(0x112D26) : hex(0xECFDF5);
            fg = dk ? hex(0x34D399) : hex(0x059669);
            break;
        case domain::WebsiteCategory::Dev:
            bg = dk ? hex(0x232938) : hex(0xF1F5F9);
            fg = dk ? hex(0xCBD5E1) : hex(0x475569);
            break;
        case domain::WebsiteCategory::Media:
            bg = dk ? hex(0x35171A) : hex(0xFEF2F2);
            fg = dk ? hex(0xF87171) : hex(0xDC2626);
            break;
        case domain::WebsiteCategory::Social:
            bg = dk ? hex(0x102A43) : hex(0xF0F9FF);
            fg = dk ? hex(0x38BDF8) : hex(0x0284C7);
            break;
        case domain::WebsiteCategory::Gaming:
            bg = dk ? hex(0x1D2245) : hex(0xEEF2FF);
            fg = dk ? hex(0x818CF8) : hex(0x4F46E5);
            break;
        case domain::WebsiteCategory::Academic:
            bg = dk ? hex(0x33230F) : hex(0xFFFBEB);
            fg = dk ? hex(0xFBBF24) : hex(0xD97706);
            break;
        case domain::WebsiteCategory::All:
            break;
    }

    const float fallback_sz = std::round(size_px * 0.58f);
    return into_any_element(
        div()
            .flex()
            .items_center()
            .justify_center()
            .w(px(size_px))
            .h(px(size_px))
            .flex_shrink_0()
            .rounded(px(radius))
            .bg(bg)
            .child(render_icon(UiIcon::Globe, fg, fallback_sz)));
}

UiPalette make_palette_for_mode(bool is_dark, std::uint32_t accent_hex) noexcept {
    using namespace cgui;
    UiPalette p;
    p.is_dark = is_dark;
    if (!is_dark) {
        p.sidebar     = hex(0xF5F6F8);
        p.titlebar    = hex(0xF5F6F8);
        p.canvas      = hex(0xFAFBFD);
        p.card        = hex(0xFFFFFF);
        p.card_border      = hex(0xE4E7EC);
        p.bezel       = hex(0xCBD5E1);
        p.divider         = hex(0xECEEF2);
        p.subtle      = hex(0xEEF0F4);
        p.nav_active  = hex(0xE6E9EF);
        p.text        = hex(0x181A1F);
        p.text_secondary         = hex(0x5A606D);
        p.muted       = hex(0x8C93A0);
        p.accent      = accent_hex ? hex(accent_hex) : hex(0x2563EB);
        p.accent_soft = accent_hex ? p.accent.with_alpha(0.10f) : hex(0xEFF5FF);
        p.accent_border    = accent_hex ? p.accent.with_alpha(0.32f) : hex(0xBFDBFE);
        p.on_accent   = hex(0xFFFFFF);
        p.success          = hex(0x16A34A);
        p.success_bg       = hex(0xECFDF3);
        p.success_border        = hex(0xBBF7D0);
        p.warn        = hex(0xD97706);
        p.warn_bg     = hex(0xFFFBEB);
        p.warning_border      = hex(0xFDE68A);
        p.danger      = hex(0xDC2626);
        p.danger_bg   = hex(0xFEF2F2);
        p.danger_border    = hex(0xFECACA);
        p.upload      = hex(0x64748B);
        p.switch_off  = hex(0xCBD5E1);
        p.knob        = hex(0xFFFFFF);
        p.backdrop    = hex(0x0F172A).with_alpha(0.28f);
    } else {
        p.sidebar     = hex(0x111318);
        p.titlebar    = hex(0x111318);
        p.canvas      = hex(0x14171E);
        p.card        = hex(0x1A1E27);
        p.card_border      = hex(0x282E3B);
        p.bezel       = hex(0x2D3545);
        p.divider         = hex(0x222733);
        p.subtle      = hex(0x232834);
        p.nav_active  = hex(0x252B38);
        p.text        = hex(0xF1F3F7);
        p.text_secondary         = hex(0x9AA1B0);
        p.muted       = hex(0x697080);
        p.accent      = accent_hex ? hex(accent_hex) : hex(0x3B82F6);
        p.accent_soft = accent_hex ? p.accent.with_alpha(0.18f) : hex(0x192742);
        p.accent_border    = accent_hex ? p.accent.with_alpha(0.42f) : hex(0x28457A);
        p.on_accent   = hex(0xFFFFFF);
        p.success          = hex(0x4ADE80);
        p.success_bg       = hex(0x132A1E);
        p.success_border        = hex(0x1F4F35);
        p.warn        = hex(0xFBBF24);
        p.warn_bg     = hex(0x2C2312);
        p.warning_border      = hex(0x5C451A);
        p.danger      = hex(0xF87171);
        p.danger_bg   = hex(0x2E171A);
        p.danger_border    = hex(0x5E282E);
        p.upload      = hex(0x818CF8);
        p.switch_off  = hex(0x3A4252);
        p.knob        = hex(0xF8FAFC);
        p.backdrop    = black().with_alpha(0.52f);
    }
    if (accent_hex == 0x06B6D4 || accent_hex == 0x10B981 || accent_hex == 0xF59E0B) {
        p.on_accent = hex(0x111318);
    }
    return p;
}

UiPalette make_palette(const cgui::kit::Theme& t) noexcept {
    using namespace cgui;
    if (t.name == "Fluent Light") {
        UiPalette p = make_palette_for_mode(false, 0);
        p.font_ui = t.font_family.empty() ? std::string{"Segoe UI Variable Text"} : t.font_family;
        p.font_mono = t.mono_font_family.empty() ? std::string{"Consolas"} : t.mono_font_family;
        return p;
    }
    if (t.name == "Fluent Dark") {
        UiPalette p = make_palette_for_mode(true, 0);
        p.font_ui = t.font_family.empty() ? std::string{"Segoe UI Variable Text"} : t.font_family;
        p.font_mono = t.mono_font_family.empty() ? std::string{"Consolas"} : t.mono_font_family;
        return p;
    }

    UiPalette p;
    p.is_dark = t.is_dark;
    p.font_ui = t.font_family.empty() ? std::string{"Segoe UI Variable Text"} : t.font_family;
    p.font_mono = t.mono_font_family.empty() ? std::string{"Consolas"} : t.mono_font_family;
    const auto& c = t.colors;
    const bool dk = t.is_dark;
    p.sidebar     = c.surface_sidebar;
    p.titlebar    = c.surface_toolbar;
    p.canvas      = dk ? c.surface_viewport.mix(c.surface_canvas, 0.35f) : c.surface_viewport.lighten(0.02f);
    p.card        = c.surface_canvas;
    p.card_border      = c.separator;
    p.bezel       = dk ? hex(0x2D3545) : hex(0xCBD5E1);
    p.divider         = c.separator.with_alpha(dk ? 0.85f : 0.72f);
    p.subtle      = c.fill_subtle;
    p.nav_active  = dk ? c.fill_hover : c.fill_subtle.darken(0.03f);
    p.text        = c.text_primary;
    p.text_secondary         = c.text_secondary;
    p.muted       = c.text_tertiary;
    p.accent      = c.accent;
    p.accent_soft = c.accent.with_alpha(dk ? 0.16f : 0.10f);
    p.accent_border    = c.accent.with_alpha(dk ? 0.40f : 0.30f);
    p.on_accent   = c.text_on_accent;
    p.success          = c.status_ok;
    p.success_bg       = c.status_ok.with_alpha(dk ? 0.14f : 0.10f);
    p.success_border        = c.status_ok.with_alpha(dk ? 0.36f : 0.28f);
    p.warn        = c.status_warn;
    p.warn_bg     = c.status_warn.with_alpha(dk ? 0.16f : 0.12f);
    p.warning_border      = c.status_warn.with_alpha(dk ? 0.38f : 0.30f);
    p.danger      = c.status_danger;
    p.danger_bg   = c.status_danger.with_alpha(dk ? 0.16f : 0.10f);
    p.danger_border    = c.status_danger.with_alpha(dk ? 0.38f : 0.30f);
    p.upload      = dk ? t.chart.indigo : c.text_secondary;
    p.switch_off  = dk ? c.fill_active : c.control_rim;
    p.knob        = white();
    p.backdrop    = c.overlay_backdrop;
    return p;
}

} // namespace cclash::ui
