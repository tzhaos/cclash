local cclash_root = path.directory(os.scriptdir())
local cstd_target = path.join(path.directory(cclash_root), "cstd", "xmake", "cstd_target.lua")

if not cstd_setup_cxx23_modules then
    includes(cstd_target)
end

target("cclash_core")
    set_kind("static")
    cstd_setup_cxx23_modules()
    cstd_add_std_module_dep()
    add_deps("cbase", {public = true})
    add_includedirs(path.join(cclash_root, "include"), {public = true})
    add_packages("yyjson", "yaml-cpp", "unordered_dense", "concurrentqueue", {public = true})
    add_headerfiles(
        path.join(cclash_root, "include/cclash/domain/*.hpp"),
        path.join(cclash_root, "include/cclash/infra/*.hpp"),
        path.join(cclash_root, "include/cclash/engine/*.hpp")
    )
    add_files(path.join(cclash_root, "src/cclash_core.ixx"), {public = true})
    add_files(
        path.join(cclash_root, "src/domain/*.cpp"),
        path.join(cclash_root, "src/infra/json.cpp"),
        path.join(cclash_root, "src/infra/net.cpp"),
        path.join(cclash_root, "src/engine/yaml_engine.cpp"),
        path.join(cclash_root, "src/engine/kernel_engine.cpp"),
        path.join(cclash_root, "src/engine/runtime_config.cpp"),
        path.join(cclash_root, "src/engine/kernel_rpc_client.cpp"),
        path.join(cclash_root, "src/engine/quota_monitor.cpp"),
        path.join(cclash_root, "src/engine/profile_manager.cpp"),
        path.join(cclash_root, "src/engine/local_state.cpp"),
        path.join(cclash_root, "src/engine/sync_snapshots.cpp"),
        path.join(cclash_root, "src/engine/lan_qr_sync.cpp"),
        path.join(cclash_root, "src/engine/webdav_sync.cpp"),
        path.join(cclash_root, "src/engine/control_ops.cpp"),
        path.join(cclash_root, "src/engine/dns_prober.cpp"),
        path.join(cclash_root, "src/engine/diagnostics.cpp"),
        path.join(cclash_root, "src/engine/favicon_cache.cpp"),
        path.join(cclash_root, "src/engine/traffic_stats.cpp")
    )
    if is_plat("windows") then
        add_files(
            path.join(cclash_root, "src/infra/os_win32.cpp"),
            path.join(cclash_root, "src/engine/kernel_supervisor.cpp"),
            path.join(cclash_root, "src/engine/clash_importer.cpp")
        )
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_syslinks(
            "winhttp",
            "wininet",
            "ws2_32",
            "bcrypt",
            "iphlpapi",
            "advapi32",
            "shell32",
            "user32",
            "ole32",
            "crypt32",
            "windowscodecs",
            {public = true}
        )
    elseif is_plat("android") then
        add_files(
            path.join(cclash_root, "src/infra/os_android.cpp"),
            path.join(cclash_root, "src/engine/kernel_supervisor_android.cpp"),
            path.join(cclash_root, "src/engine/clash_importer_android.cpp")
        )
        add_cxxflags("-Wall", "-Wextra")
        add_syslinks("log", {public = true})
    end
