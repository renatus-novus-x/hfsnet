# hfsnet ホスト GUI 版 (プロトタイプ)
# ビルド:
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
# 依存ライブラリは third_party/ に同梱する (imgui / glfw / glew /
# nativefiledialog-extended)。エンジンだけを試す場合は
#   -DHFSNET_BUILD_GUI=OFF で GUI なし (ヘッドレス専用) になる。
cmake_minimum_required(VERSION 3.20)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
  # Universal binary so one .app runs on Intel and Apple Silicon.
  # Must be set before project() to take effect; an explicit
  # -DCMAKE_OSX_ARCHITECTURES=... still wins.
  if(NOT DEFINED CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING
        "macOS architectures")
  endif()
  if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING
        "macOS deployment target")
  endif()
endif()
# Version is also shown in the macOS bundle (Info.plist).  Keep in
# step with HFSNET_VERSION in guest/hfsnet.c at release time.
project(hfsnet-host VERSION 0.7.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(HFSNET_BUILD_GUI "GUI をビルドする" ON)

# ---- mbedTLS (TLS ソケット用に同梱。プログラムとテストは作らない) ----
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
# mbedTLS 3.6.2 のコードは GCC 15 以降 / 新しい Clang の
# -Wunterminated-string-initialization に引っかかる (TLS 1.3 のラベル配列)。
# 上流は警告をエラー扱いするのが既定だが、同梱ソースには手を入れない方針
# なので、こちら側でエラー化だけを止める。
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/mbedtls)

# ---- エンジン (全プラットフォーム共通) ----
set(ENGINE_SOURCES
    src/engine.cpp
    src/tls_mbedtls.cpp
    src/ui_strings.cpp
)
if(WIN32)
    list(APPEND ENGINE_SOURCES src/platform_win.cpp)
elseif(APPLE)
    list(APPEND ENGINE_SOURCES src/platform_mac.cpp)
else()
    list(APPEND ENGINE_SOURCES src/platform_linux.cpp)
endif()

if(HFSNET_BUILD_GUI)
    # ---- Dear ImGui ----
    set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
    set(IMGUI_SOURCES
        ${IMGUI_DIR}/imgui.cpp
        ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_tables.cpp
        ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
        ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
    )

    # ---- GLFW ----
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/glfw)

    # ---- GLEW (リリース同梱の glew.c を静的ビルド) ----
    add_library(glew STATIC third_party/glew/src/glew.c)
    target_include_directories(glew PUBLIC third_party/glew/include)
    target_compile_definitions(glew PUBLIC GLEW_STATIC)
    find_package(OpenGL REQUIRED)
    if(WIN32)
        target_link_libraries(glew PUBLIC OpenGL::GL)
    elseif(APPLE)
        target_link_libraries(glew PUBLIC "-framework OpenGL")
    else()
        target_link_libraries(glew PUBLIC OpenGL::GL)
    endif()

    # ---- nativefiledialog-extended ----
    if(UNIX AND NOT APPLE)
        # Linux では GTK3 の代わりに xdg-desktop-portal 後端を使う
        # (GTK3 開発パッケージが無い環境でもビルドできるように)
        set(NFD_PORTAL ON CACHE BOOL "" FORCE)
    endif()
    add_subdirectory(third_party/nativefiledialog-extended)

    # WIN32: Windows では GUI サブシステムにし、起動時にコンソール
    # ウィンドウが開かないようにする (他 OS では無視される)
    add_executable(hfsnet-host WIN32 src/main.cpp ${ENGINE_SOURCES}
                               ${IMGUI_SOURCES})
    if(WIN32)
        # アプリケーションアイコンを exe のリソースに埋め込む
        target_sources(hfsnet-host PRIVATE hfsnet.rc)
    endif()
    if(APPLE)
        # .app bundle: double-click launch with icon.  The guest
        # files stay outside the bundle (users copy them to the
        # X68000 side), next to hfsnet-host.app in the ZIP.
        set(HFSNET_ICNS
            ${CMAKE_CURRENT_SOURCE_DIR}/../assets/icons/hfsnet.icns)
        set_source_files_properties(${HFSNET_ICNS} PROPERTIES
            MACOSX_PACKAGE_LOCATION Resources)
        target_sources(hfsnet-host PRIVATE ${HFSNET_ICNS})
        configure_file(macos/Info.plist.in
                       ${CMAKE_CURRENT_BINARY_DIR}/Info.plist @ONLY)
        set_target_properties(hfsnet-host PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_INFO_PLIST
                ${CMAKE_CURRENT_BINARY_DIR}/Info.plist)
        # Ad-hoc signature: no Developer ID (the project is not in
        # the Apple Developer Program), but arm64 requires a
        # signature to run at all and the bundle stays internally
        # consistent.  Gatekeeper still asks the user to allow the
        # app manually on first launch.
        add_custom_command(TARGET hfsnet-host POST_BUILD
            COMMAND codesign --force --sign -
                    $<TARGET_BUNDLE_DIR:hfsnet-host>
            COMMENT "Ad-hoc signing hfsnet-host.app")
    endif()
    target_include_directories(hfsnet-host PRIVATE
        src ${IMGUI_DIR} ${IMGUI_DIR}/backends)
    target_link_libraries(hfsnet-host PRIVATE glfw glew nfd)
else()
    add_executable(hfsnet-host src/main.cpp ${ENGINE_SOURCES})
    target_include_directories(hfsnet-host PRIVATE src)
    target_compile_definitions(hfsnet-host PRIVATE HFSNET_NO_GUI)
endif()

if(APPLE)
    # Security は TLS の CA ストア読み込み (信頼アンカー取得) 用
    target_link_libraries(hfsnet-host PRIVATE "-framework Security"
                          "-framework CoreFoundation")
endif()
if(WIN32)
    # crypt32 は TLS の CA ストア読み込み (証明書ストア列挙) 用
    target_link_libraries(hfsnet-host PRIVATE ws2_32 iphlpapi crypt32)
    if(MINGW)
        # GCC ランタイム DLL (libgcc_s_seh / libstdc++) を同梱せずに
        # 済むよう静的リンクする (配布先に MinGW 環境を要求しない)
        target_link_options(hfsnet-host PRIVATE
            -static-libgcc -static-libstdc++)
    endif()
    if(MSVC)
        if(HFSNET_BUILD_GUI)
            # GUI サブシステムでも通常の main() から入れるようにする
            target_link_options(hfsnet-host PRIVATE /ENTRY:mainCRTStartup)
        endif()
        # ソース内の日本語文字列・コメントを正しく読むため
        target_compile_options(hfsnet-host PRIVATE /utf-8)
        target_compile_definitions(hfsnet-host PRIVATE
            _CRT_SECURE_NO_WARNINGS)
    endif()
endif()

target_link_libraries(hfsnet-host PRIVATE mbedtls mbedx509 mbedcrypto)

find_package(Threads)
if(Threads_FOUND)
    target_link_libraries(hfsnet-host PRIVATE Threads::Threads)
endif()
