local cclash_root = path.directory(os.scriptdir())

if is_plat("android") then
    includes(path.join(path.directory(cclash_root), "cgui", "xmake", "cgui_target.lua"))
    includes(path.join(path.directory(cclash_root), "cgui_kit", "xmake", "cgui_kit_target.lua"))
    includes(path.join(cclash_root, "xmake", "cclash_app_target.lua"))
    includes(path.join(cclash_root, "xmake", "cclash_ui_common_target.lua"))

    target("cclash_android")
        set_kind("shared")
        cstd_setup_cxx23_modules()
        cstd_add_std_module_dep()
        add_deps("cclash_core", "cclash_app", "cclash_ui_common", "cgui", "cgui_kit")
        add_includedirs(path.join(cclash_root, "include"), {public = true})
        add_includedirs(path.join(cclash_root, "src/android"))
        add_headerfiles(
            path.join(cclash_root, "src/android/host/*.hpp"),
            path.join(cclash_root, "src/android/shell/*.hpp"),
            path.join(cclash_root, "src/android/views/*.hpp")
        )
        add_files(path.join(cclash_root, "src/android/shell/cclash_android.ixx"), {public = true})
        add_files(path.join(cclash_root, "src/android/shell/*.cpp"))
        add_files(path.join(cclash_root, "src/android/host/*.cpp"))
        add_files(path.join(cclash_root, "src/android/views/*.cpp"))
        add_cxflags("-Wall", "-Wextra", "-Wno-unused-parameter")
        if is_mode("release") then
            add_shflags(
                "-Wl,--gc-sections",
                "-Wl,--icf=safe",
                "-Wl,--pack-dyn-relocs=android+relr",
                "-Wl,--exclude-libs,ALL",
                "-Wl,-z,max-page-size=16384",
                "-Wl,-z,common-page-size=16384",
                "-Wl,--build-id=sha1",
                {force = true}
            )
        else
            add_shflags(
                "-Wl,-z,max-page-size=16384",
                "-Wl,-z,common-page-size=16384",
                "-Wl,--build-id=sha1",
                {force = true}
            )
        end
        add_syslinks("android", "log")

    if is_mode("release") then
        for _, dep_name in ipairs({
            "cstd_android",
            "cbase",
            "cclash_core",
            "cclash_app",
            "cclash_ui_common",
            "cgui",
            "cgui_kit",
            "cclash_android",
        }) do
            target(dep_name)
                add_cxflags(
                    "-Oz",
                    "-ffunction-sections",
                    "-fdata-sections",
                    "-fvisibility=hidden",
                    "-fvisibility-inlines-hidden",
                    {force = true}
                )
        end
    end
end
