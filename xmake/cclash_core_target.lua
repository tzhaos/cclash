local cclash_root = path.directory(os.scriptdir())

target("cclash_core")
    set_kind("static")
    set_languages("c++23")
    set_encodings("utf-8")
    add_deps("caffe", {public = true})
    add_includedirs(path.join(cclash_root, "include"), {public = true})
    add_packages("yyjson", "yaml-cpp", "unordered_dense", "concurrentqueue", {public = true})
    add_headerfiles(
        path.join(cclash_root, "include/cclash/domain/*.hpp"),
        path.join(cclash_root, "include/cclash/infra/*.hpp"),
        path.join(cclash_root, "include/cclash/engine/*.hpp")
    )
    add_files(
        path.join(cclash_root, "src/domain/*.cpp"),
        path.join(cclash_root, "src/infra/*.cpp"),
        path.join(cclash_root, "src/engine/*.cpp")
    )
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
        add_syslinks(
            "winhttp",
            "wininet",
            "ws2_32",
            "bcrypt",
            "advapi32",
            "shell32",
            "user32",
            "ole32",
            "crypt32",
            {public = true}
        )
    end
