local cclash_root = path.directory(os.scriptdir())

target("cclash_ui")
    set_group("libs")
    set_kind("static")
    set_languages("c++23")
    set_encodings("utf-8")
    set_policy("build.c++.modules", true)
    add_deps("cclash_core", "cclash_ui_common", "cgui_kit", {public = true})
    add_includedirs(path.join(cclash_root, "include"), {public = true})
    add_headerfiles(
        path.join(cclash_root, "include/cclash/ui/*.hpp"),
        path.join(cclash_root, "src/ui/*.hpp")
    )
    add_files(path.join(cclash_root, "src/ui/*.ixx"), {public = true})
    add_files(path.join(cclash_root, "src/ui/*.cpp"))
    remove_files(path.join(cclash_root, "src/ui/tray_host.cpp"))
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_syslinks("shell32", "user32", "gdi32", "advapi32", {public = true})
    end
