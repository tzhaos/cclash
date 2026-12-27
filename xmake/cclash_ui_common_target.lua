local cclash_root = path.directory(os.scriptdir())
local cstd_target = path.join(path.directory(cclash_root), "cstd", "xmake", "cstd_target.lua")

if not cstd_setup_cxx23_modules then
    includes(cstd_target)
end

target("cclash_ui_common")
    set_group("libs")
    set_kind("static")
    cstd_setup_cxx23_modules()
    cstd_add_std_module_dep()
    add_deps("cclash_core", "cgui_kit", {public = true})
    add_includedirs(path.join(cclash_root, "include"), {public = true})
    add_headerfiles(
        path.join(cclash_root, "include/cclash/ui/workbench_state.hpp")
    )
    add_files(path.join(cclash_root, "src/ui/common/cclash_ui_common.ixx"), {public = true})
    add_files(path.join(cclash_root, "src/ui/common/palette_and_icons.cpp"))
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
    elseif is_plat("android") then
        add_cxflags("-fPIC", "-Wall", "-Wextra", "-Wno-unused-parameter")
    end
