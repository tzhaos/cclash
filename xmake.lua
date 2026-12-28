set_project("cclash")
set_version("0.2.2")
set_xmakever("3.0.0")

add_rules("mode.debug", "mode.release", "mode.releasedbg")

includes("../cstd/xmake/cstd_target.lua")
cstd_setup_cxx23_modules()

add_requires("yyjson", "unordered_dense", "concurrentqueue")
add_requires("yaml-cpp", {configs = {shared = false}})

if is_plat("windows") then
    add_requires("cli11")
    add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
end

includes("../cbase/xmake/cbase_target.lua")
includes("../cproxy/xmake/cproxy_target.lua")
includes("xmake/cclash_core_target.lua")

if is_plat("windows") then
    includes("../cgui/xmake/cgui_target.lua")
    includes("../cgui_kit/xmake/cgui_kit_target.lua")
    includes("xmake/cclash_app_target.lua")
    includes("xmake/cclash_ui_common_target.lua")
    includes("xmake/cclash_ui_target.lua")

    local function stage_core_assets(target)
        local src_dir = path.join(os.projectdir(), "assets", "core")
        local dst_dir = path.join(target:targetdir(), "resources", "core")
        os.mkdir(dst_dir)
        for _, fname in ipairs({"geoip.metadb", "geosite.dat", "country.mmdb", "geoip.dat"}) do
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
        add_deps("cclash_core", "cclash_app", "cclash_ui")
        add_packages("cli11")
        add_includedirs("include")
        add_files("apps/cclash/main.cpp")
        add_files("assets/cclash.rc")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_ldflags("/SUBSYSTEM:WINDOWS", {tools = "link"})
        add_syslinks("shell32", "user32", "gdi32", "dwmapi", "advapi32", "ole32")
        after_build(stage_core_assets)

    target("cclash-cli")
        set_kind("binary")
        add_deps("cclash_core")
        add_packages("cli11")
        add_includedirs("include")
        add_files("apps/cclash-cli/main.cpp")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})

    target("cclash-setup")
        set_kind("binary")
        set_policy("build.c++.modules", true)
        set_policy("build.c++.modules.std", true)
        add_deps("cclash_core", "cclash_ui")
        add_packages("cli11")
        add_includedirs("include")
        add_files("apps/cclash-setup/main.cpp")
        add_files("assets/cclash.rc")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_ldflags("/SUBSYSTEM:WINDOWS", "/ENTRY:mainCRTStartup", {tools = "link", force = true})
        add_syslinks("shell32", "ole32", "advapi32", "user32", "gdi32", "dwmapi")

    target("cclash_tests")
        set_kind("binary")
        set_policy("build.c++.modules", true)
        set_policy("build.c++.modules.std", true)
        add_deps("cclash_core", "cclash_app", "cclash_ui")
        add_includedirs("include")
        add_defines("CCLASH_UNIFIED_TESTS")
        add_files(
            "tests/cclash_tests.cpp",
            "tests/core_tests.cpp",
            "tests/ui_headless_tests.cpp"
        )
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        after_build(stage_core_assets)

    target("kernel_regression_tests")
        set_kind("binary")
        cstd_setup_cxx23_modules()
        add_deps("cclash_core")
        add_includedirs("include")
        add_files(
            "tests/kernel_regression_main.cpp",
            "tests/kernel_regression_rules.cpp",
            "tests/kernel_regression_yamls.cpp",
            "tests/kernel_regression_soak.cpp",
            "tests/kernel_regression_bench.cpp"
        )
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_syslinks("psapi", "ws2_32")
        after_build(stage_core_assets)
end

target("cclash_core_portable_tests")
    set_kind("binary")
    cstd_setup_cxx23_modules()
    add_deps("cclash_core")
    add_includedirs("src/app")
    add_files("tests/core_portable_tests.cpp", "src/app/state_projector.cpp")
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
    else
        add_cxxflags("-Wall", "-Wextra")
    end

if is_plat("android") then
    includes("xmake/cclash_android_target.lua")
end
