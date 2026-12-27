set_project("cclash")
set_version("0.1.1")
set_xmakever("2.9.8")

add_rules("mode.debug", "mode.release", "mode.releasedbg")
set_languages("c++23")
set_encodings("utf-8")
set_policy("build.c++.modules", true)
set_policy("build.c++.modules.std", true)

add_requires("yyjson", "unordered_dense", "cli11", "concurrentqueue")
add_requires("yaml-cpp", {configs = {shared = false}})

if is_plat("windows") then
    add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
end

includes("../cgui/xmake/cgui_target.lua")
includes("../cgui-kit/xmake/cgui_kit_target.lua")
includes("../caffe/xmake/caffe_target.lua")
includes("xmake/cclash_core_target.lua")
includes("xmake/cclash_ui_target.lua")

local function stage_core_assets(target)
    local src_dir = path.join(os.projectdir(), "assets", "core")
    local dst_dir = path.join(target:targetdir(), "resources", "core")
    os.mkdir(dst_dir)
    for _, fname in ipairs({"mihomo.exe", "geoip.metadb", "geosite.dat", "country.mmdb", "geoip.dat"}) do
        local src = path.join(src_dir, fname)
        if os.isfile(src) then
            os.cp(src, path.join(dst_dir, fname))
        end
    end
end

target("cclash")
    set_kind("binary")
    set_policy("build.c++.modules", true)
    set_policy("build.c++.modules.std", true)
    add_deps("cclash_core", "cclash_ui")
    add_packages("cli11")
    add_includedirs("include")
    add_files("apps/cclash/main.cpp", "src/app/*.cpp")
    if is_plat("windows") then
        add_files("assets/cclash.rc")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_ldflags("/SUBSYSTEM:WINDOWS", {tools = "link"})
        add_syslinks("shell32", "user32", "gdi32", "dwmapi", "advapi32", "ole32")
    end
    after_build(stage_core_assets)

target("cclash-cli")
    set_kind("binary")
    add_deps("cclash_core")
    add_packages("cli11")
    add_includedirs("include")
    add_files("apps/cclash-cli/main.cpp")
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
    end

target("cclash-setup")
    set_kind("binary")
    set_policy("build.c++.modules", true)
    set_policy("build.c++.modules.std", true)
    add_deps("cclash_core", "cclash_ui")
    add_packages("cli11")
    add_includedirs("include")
    add_files("apps/cclash-setup/main.cpp")
    if is_plat("windows") then
        add_files("assets/cclash.rc")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_ldflags("/SUBSYSTEM:WINDOWS", "/ENTRY:mainCRTStartup", {tools = "link", force = true})
        add_syslinks("shell32", "ole32", "advapi32", "user32", "gdi32", "dwmapi")
    end

target("cclash_tests")
    set_kind("binary")
    set_policy("build.c++.modules", true)
    set_policy("build.c++.modules.std", true)
    add_deps("cclash_core", "cclash_ui")
    add_includedirs("include")
    add_defines("CCLASH_UNIFIED_TESTS")
    add_files(
        "tests/cclash_tests.cpp",
        "tests/core_tests.cpp",
        "tests/ui_headless_tests.cpp"
    )
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
    end
    after_build(stage_core_assets)
