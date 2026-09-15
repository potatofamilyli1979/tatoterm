# cmake/WindowsImportLib.cmake
#
# 从 MinGW 构建的 DLL 现场生成 MSVC 能用的导入库(.lib)。
#
# 为什么需要这个：Windows 上 spice-client-glib 这条链是从 MSYS2 的 ucrt64
# 环境取预编译包的(理由见 docs/PORTING_WINDOWS.md)，MSYS2 只提供 GNU ar
# 格式的 libxxx.dll.a，MSVC 的 link.exe 不认。标准做法是 gendef 把 DLL 的
# 导出表导成 .def，再交给 lib.exe /def: 生成 .lib。
#
# 为什么在配置期生成、而不是把 .lib 提交进版本库：.lib 是构建产物，且跟
# 具体那份 DLL 一一对应——MSYS2 那边 pacman 升级过 spice-gtk 之后，提交
# 进来的旧 .lib 会和新 DLL 对不上，症状是链接期一切正常、运行时找不到符号。
# 现场生成保证两者永远同源。
#
# 前提：ucrt64 的 gendef.exe(mingw-w64-ucrt-x86_64-tools-git 包)，以及
# MSVC 环境里的 lib.exe。两者缺一都会在配置期直接报错，不会拖到链接期。

# tatoterm_make_import_lib(<dll 绝对路径> <输出变量名>)
#
# 在 ${CMAKE_BINARY_DIR}/implib/ 下生成 <基名>.lib，把路径写进 <输出变量名>。
# 同一个 DLL 重复调用只做一次(.lib 比 DLL 新就跳过)。
function(tatoterm_make_import_lib dll_path out_var)
    if(NOT EXISTS "${dll_path}")
        message(FATAL_ERROR "生成导入库失败：找不到 DLL ${dll_path}")
    endif()

    # NAME_WLE 而不是 NAME_WE：NAME_WE 从**第一个**点截断，libspice-client-glib-2.0-8.dll
    # 会变成 libspice-client-glib-2，找不到 gendef 实际写出的 .def 而误报失败；
    # libglib-2.0-0 和 libgobject-2.0-0 也会各自塌成 "-2" 结尾的名字。
    get_filename_component(_base "${dll_path}" NAME_WLE)
    set(_dir "${CMAKE_BINARY_DIR}/implib")
    set(_def "${_dir}/${_base}.def")
    set(_lib "${_dir}/${_base}.lib")
    file(MAKE_DIRECTORY "${_dir}")

    # .lib 已经比 DLL 新就不重做——配置期每次都跑 gendef 太慢(glib 那个
    # DLL 有近 2000 个导出)。
    if(EXISTS "${_lib}" AND "${_lib}" IS_NEWER_THAN "${dll_path}")
        set(${out_var} "${_lib}" PARENT_SCOPE)
        return()
    endif()

    if(NOT TATOTERM_GENDEF)
        message(FATAL_ERROR
            "找不到 gendef.exe。它来自 MSYS2 的 mingw-w64-ucrt-x86_64-tools-git 包：\n"
            "  <msys2>/usr/bin/bash -lc 'pacman -S --needed mingw-w64-ucrt-x86_64-tools-git'\n"
            "或用 -DTATOTERM_MSYS2_UCRT64=<路径> 指向正确的 ucrt64 目录。")
    endif()

    execute_process(
        COMMAND "${TATOTERM_GENDEF}" "${dll_path}"
        WORKING_DIRECTORY "${_dir}"
        RESULT_VARIABLE _rc
        OUTPUT_QUIET
        ERROR_VARIABLE _err)
    if(NOT _rc EQUAL 0 OR NOT EXISTS "${_def}")
        message(FATAL_ERROR "gendef 处理 ${dll_path} 失败：${_err}")
    endif()

    # lib.exe 随 MSVC 环境走(CMAKE_AR 在 MSVC 下就是 lib.exe)。用 CMAKE_AR
    # 而不是写死 "lib"，这样从 Qt Creator / VS 的任意环境里配置都能找到。
    execute_process(
        COMMAND "${CMAKE_AR}" /nologo "/def:${_def}" /machine:x64 "/out:${_lib}"
        WORKING_DIRECTORY "${_dir}"
        RESULT_VARIABLE _rc
        OUTPUT_QUIET
        ERROR_VARIABLE _err)
    if(NOT _rc EQUAL 0 OR NOT EXISTS "${_lib}")
        message(FATAL_ERROR "lib.exe 生成 ${_base}.lib 失败：${_err}")
    endif()

    set(${out_var} "${_lib}" PARENT_SCOPE)
endfunction()
