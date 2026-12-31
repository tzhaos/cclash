local cclash_root = path.directory(os.scriptdir())
local cstd_target = path.join(path.directory(cclash_root), "cstd", "xmake", "cstd_target.lua")

if not cstd_setup_cxx23_modules then
    includes(cstd_target)
end

target("cclash_app")
    set_group("libs")
    set_kind("static")
    cstd_setup_cxx23_modules()
    cstd_add_std_module_dep()
    add_deps("cclash_core", {public = true})
    add_includedirs(path.join(cclash_root, "include"), {public = true})
    add_headerfiles(
        path.join(cclash_root, "include/cclash/app/*.hpp"),
        path.join(cclash_root, "src/app/*.hpp")
    )
    add_files(path.join(cclash_root, "src/app/cclash_app.ixx"), {public = true})
    add_files(
        path.join(cclash_root, "src/app/session_*.cpp"),
        path.join(cclash_root, "src/app/node_latency.cpp"),
        path.join(cclash_root, "src/app/subscription_monitors.cpp"),
        path.join(cclash_root, "src/app/state_projector.cpp")
    )
    if is_plat("windows") then
        add_files(
            path.join(cclash_root, "src/app/win32_platform_host.cpp"),
            path.join(cclash_root, "src/ui/tray_host.cpp")
        )
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_syslinks("shell32", "user32", "gdi32", "advapi32", {public = true})
    elseif is_plat("android") then
        add_cxflags("-fPIC", "-Wall", "-Wextra", "-Wno-unused-parameter")
    end
