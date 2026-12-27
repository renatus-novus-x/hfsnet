// main.cpp - hfsnet ホスト GUI 版 (プロトタイプ)
// 使い方:
//   hfsnet-host [--lang ja|en] [--poll ms] [folder]   GUI
//   hfsnet-host --headless [--poll ms] <folder>       エンジンのみ (テスト・CI 用)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "engine.h"
#include "ui_strings.h"

namespace {

// ---- 設定 (言語とフォルダを小さな ini に残す) ----
std::string g_settings_path = "hfsnet-host.ini";
// ImGui のレイアウト保存先。空なら ImGui 既定 (カレントの imgui.ini)。
std::string g_imgui_ini_path;

// macOS の .app を Finder から起動するとカレントディレクトリが "/"
// になるため、設定は ~/Library/Application Support/hfsnet/ に置く。
// 他 OS (と GUI なしビルド) は従来どおりカレントディレクトリの ini。
void init_settings_paths()
{
#if defined(__APPLE__) && !defined(HFSNET_NO_GUI)
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return;
    std::filesystem::path dir = std::filesystem::path(home) /
                                "Library/Application Support/hfsnet";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
        return;
    g_settings_path = (dir / "hfsnet-host.ini").string();
    g_imgui_ini_path = (dir / "imgui.ini").string();
#endif
}

struct Settings {
    Lang lang = Lang::Ja;
    std::string folder;
    int poll_ms = 10;
    bool autostart = true;
};

Settings load_settings()
{
    Settings st;
    FILE *f = std::fopen(g_settings_path.c_str(), "r");
    if (!f && g_settings_path != "hfsnet-host.ini")
        // 旧版がカレントディレクトリに残した ini を一度だけ読み継ぐ
        // (保存は新しい置き場所へ行く)。
        f = std::fopen("hfsnet-host.ini", "r");
    if (!f)
        return st;
    char line[600];
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "lang=", 5) == 0)
            st.lang = std::strstr(line, "en") ? Lang::En : Lang::Ja;
        else if (std::strncmp(line, "poll_ms=", 8) == 0)
            st.poll_ms = std::atoi(line + 8);
        else if (std::strncmp(line, "autostart=", 10) == 0)
            st.autostart = std::atoi(line + 10) != 0;
        else if (std::strncmp(line, "folder=", 7) == 0) {
            st.folder = line + 7;
            while (!st.folder.empty() &&
                   (st.folder.back() == '\n' || st.folder.back() == '\r'))
                st.folder.pop_back();
        }
    }
    std::fclose(f);
    return st;
}

void save_settings(const Settings &st)
{
    FILE *f = std::fopen(g_settings_path.c_str(), "w");
    if (!f)
        return;
    std::fprintf(f, "lang=%s\nfolder=%s\npoll_ms=%d\nautostart=%d\n",
                 st.lang == Lang::En ? "en" : "ja", st.folder.c_str(),
                 st.poll_ms, st.autostart ? 1 : 0);
    std::fclose(f);
}

// ---- ログ受け口 ----
struct LogSink {
    std::mutex m;
    std::deque<std::string> lines;
    void add(const std::string &s)
    {
        std::lock_guard<std::mutex> lk(m);
        lines.push_back(s);
        while (lines.size() > 500)
            lines.pop_front();
    }
    void clear()
    {
        std::lock_guard<std::mutex> lk(m);
        lines.clear();
    }
};

int run_headless(const std::string &folder, int poll_ms)
{
    Engine engine;
    engine.set_log_callback([](const std::string &s) {
        std::printf("%s\n", s.c_str());
        std::fflush(stdout);
    });
    engine.set_poll_ms(poll_ms);
    engine.start(folder);
    engine.wait();
    return 0;
}

} // namespace

// ---- GUI ----
#ifndef HFSNET_NO_GUI
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "nfd.h"

#include "icon_rgba.h"

namespace {

const char *STATE_NAMES[] = {"CLOSED",   "LISTEN",      "SYN_SENT",
                             "SYN_RCVD", "ESTABLISHED", "CLOSE_WAIT"};
const char *KIND_NAMES[] = {"TCP", "UDP", "RAW"};

std::string ip_str(uint32_t ip, uint16_t port)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u",
                  (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255,
                  ip & 255, port);
    return buf;
}

std::string byte_str(uint64_t n)
{
    char buf[64];
    if (n >= 1024 * 1024)
        std::snprintf(buf, sizeof(buf), "%llu (%.1f MiB)",
                      (unsigned long long)n, n / 1048576.0);
    else if (n >= 1024)
        std::snprintf(buf, sizeof(buf), "%llu (%.1f KiB)",
                      (unsigned long long)n, n / 1024.0);
    else
        std::snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)n);
    return buf;
}

bool load_japanese_font()
{
    const char *candidates[] = {
#if defined(_WIN32)
        "C:\\Windows\\Fonts\\YuGothM.ttc",
        "C:\\Windows\\Fonts\\msgothic.ttc",
        "C:\\Windows\\Fonts\\meiryo.ttc",
#elif defined(__APPLE__)
        "/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/PingFang.ttc",
#else
        "fonts/ipaexg.ttf",
        "ipaexg.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/opentype/ipaexfont-gothic/ipaexg.ttf",
#endif
    };
    ImGuiIO &io = ImGui::GetIO();
    for (const char *path : candidates) {
        // 存在しないファイルで AddFontFromFileTTF を呼ぶと ImGui が
        // エラーを記録する (デバッグビルドではその経路で落ちる) ので、
        // 先に存在を確認する
        FILE *fp = std::fopen(path, "rb");
        if (!fp)
            continue;
        std::fclose(fp);
        if (io.Fonts->AddFontFromFileTTF(
                path, 16.0f, nullptr, io.Fonts->GetGlyphRangesJapanese()))
            return true;
    }
    io.Fonts->AddFontDefault();
    return false;
}

void draw_graph(const Snapshot &sn)
{
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float h = 80.0f;
    ImGui::Dummy(ImVec2(w, h));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h),
                ImGui::GetColorU32(ImGuiCol_Border));
    if (sn.history.empty())
        return;
    uint64_t mx = 1;
    for (auto &p : sn.history)
        mx = std::max(mx, std::max(p.first, p.second));
    auto plot = [&](bool tx, ImU32 color) {
        size_t n = sn.history.size();
        for (size_t i = 1; i < n; i++) {
            float x0 = pos.x + w * (i - 1) / 59.0f;
            float x1 = pos.x + w * i / 59.0f;
            float v0 = (float)(tx ? sn.history[i - 1].first
                                  : sn.history[i - 1].second);
            float v1 = (float)(tx ? sn.history[i].first
                                  : sn.history[i].second);
            float y0 = pos.y + h - 4 - (h - 8) * v0 / (float)mx;
            float y1 = pos.y + h - 4 - (h - 8) * v1 / (float)mx;
            dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), color, 1.5f);
        }
    };
    plot(true, IM_COL32(80, 160, 255, 255));
    plot(false, IM_COL32(90, 220, 130, 255));
}

// ---- フォルダ欄へのドラッグ&ドロップ ----
// ドロップ位置がフォルダ入力欄の矩形の中だったときだけ、そのパスを
// 共有フォルダとして受け付ける。ファイルが落とされた場合は親フォルダを
// 使う。実際の設定はメインループ側で g_drop_pending を見て反映する。
std::string g_drop_pending;
ImVec2 g_folder_rect_min(0, 0), g_folder_rect_max(0, 0);

void drop_callback(GLFWwindow *window, int count, const char **paths)
{
    if (count <= 0 || !paths || !paths[0])
        return;
    double cx = 0, cy = 0;
    glfwGetCursorPos(window, &cx, &cy);
    if (cx < g_folder_rect_min.x || cx > g_folder_rect_max.x ||
        cy < g_folder_rect_min.y || cy > g_folder_rect_max.y)
        return;
    std::error_code ec;
    std::filesystem::path p = std::filesystem::u8path(paths[0]);
    if (std::filesystem::is_directory(p, ec)) {
        g_drop_pending = p.u8string();
    } else {
        std::filesystem::path parent = p.parent_path();
        if (!parent.empty())
            g_drop_pending = parent.u8string();
    }
}

int run_gui(Settings settings)
{
    if (!glfwInit())
        return 1;
#if defined(__APPLE__)
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    const char *glsl = "#version 150";
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    const char *glsl = "#version 130";
#endif
    GLFWwindow *window = glfwCreateWindow(760, 640, "hfsnet Host",
                                          nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    {
        // ウィンドウアイコン (タスクバー/タイトルバー用)。
        // Windows では exe リソースのアイコンが優先されるが、
        // 他 OS と実行時表示の統一のためこちらでも設定する
        GLFWimage icons[3];
        icons[0].width = 32;
        icons[0].height = 32;
        icons[0].pixels = const_cast<unsigned char *>(icon_rgba_32);
        icons[1].width = 48;
        icons[1].height = 48;
        icons[1].pixels = const_cast<unsigned char *>(icon_rgba_48);
        icons[2].width = 64;
        icons[2].height = 64;
        icons[2].pixels = const_cast<unsigned char *>(icon_rgba_64);
        glfwSetWindowIcon(window, 3, icons);
    }
    glfwSetDropCallback(window, drop_callback);
    glfwSwapInterval(1);
    glewInit();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    if (!g_imgui_ini_path.empty())
        ImGui::GetIO().IniFilename = g_imgui_ini_path.c_str();
    ImGui::StyleColorsDark();
    bool jp_font_ok = load_japanese_font();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl);
    NFD_Init();

    Engine engine;
    LogSink sink;
    engine.set_log_callback([&sink](const std::string &s) { sink.add(s); });
    if (!jp_font_ok) {
        // 日本語フォントが無いと日本語表示は読めないので、このセッション
        // の表示だけ English に倒し、理由をログに残す (設定は変えない)
        if (i18n::lang() == Lang::Ja)
            i18n::set_lang(Lang::En);
        sink.add(i18n::s(Str::FontMissing));
    }

    char folder_buf[512];
    std::snprintf(folder_buf, sizeof(folder_buf), "%s",
                  settings.folder.c_str());
    bool show_about = false;

    // ---- 起動時の動作 ----
    // フォルダがあり、自動開始が有効なら、そのまま開始する。
    // フォルダが消えている場合は開始せず、理由をログに残す。
    // フォルダが未指定なら、理由を説明するウェルカム画面を出す
    // (ループ内でポップアップとして表示する)。
    auto try_autostart = [&]() {
        if (settings.folder.empty())
            return;
        if (!std::filesystem::is_directory(settings.folder)) {
            sink.add(std::string(i18n::s(Str::FolderMissing)) +
                     settings.folder);
        } else if (settings.autostart) {
            engine.set_poll_ms(settings.poll_ms);
            engine.start(settings.folder);
            sink.add(std::string(i18n::s(Str::AutoStarted)) +
                     settings.folder);
        }
    };
    bool welcome_pending = settings.folder.empty();
    try_autostart();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        Snapshot sn = engine.snapshot();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        int wpx, hpx;
        glfwGetWindowSize(window, &wpx, &hpx);
        ImGui::SetNextWindowSize(ImVec2((float)wpx, (float)hpx));
        ImGui::Begin("main", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_MenuBar);

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu(i18n::s(Str::MenuFile))) {
                if (ImGui::MenuItem(i18n::s(Str::MenuQuit)))
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(i18n::s(Str::MenuLanguage))) {
                if (ImGui::MenuItem("日本語", nullptr,
                                    i18n::lang() == Lang::Ja)) {
                    i18n::set_lang(Lang::Ja);
                    settings.lang = Lang::Ja;
                    save_settings(settings);
                }
                if (ImGui::MenuItem("English", nullptr,
                                    i18n::lang() == Lang::En)) {
                    i18n::set_lang(Lang::En);
                    settings.lang = Lang::En;
                    save_settings(settings);
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(i18n::s(Str::MenuHelp))) {
                if (ImGui::MenuItem(i18n::s(Str::MenuAbout)))
                    show_about = true;
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }
        if (welcome_pending) {
            ImGui::OpenPopup("welcome");
            welcome_pending = false;
        }
        ImGui::SetNextWindowPos(ImVec2(wpx * 0.5f, hpx * 0.5f),
                                ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("welcome", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoTitleBar)) {
            ImGui::SetWindowFontScale(1.35f);
            ImGui::TextUnformatted(i18n::s(Str::WelcomeTitle));
            ImGui::SetWindowFontScale(1.0f);
            ImGui::Dummy(ImVec2(0, 6));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 500);
            ImGui::TextUnformatted(i18n::s(Str::WelcomeBody));
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0, 4));
            ImGui::TextDisabled("%s", i18n::s(Str::WelcomeNote));
            ImGui::Dummy(ImVec2(0, 10));
            if (ImGui::Button(i18n::s(Str::WelcomeChoose), ImVec2(210, 0))) {
                nfdchar_t *out = nullptr;
                nfdresult_t res = NFD_PickFolder(&out, nullptr);
                if (res == NFD_OKAY && out) {
                    std::snprintf(folder_buf, sizeof(folder_buf), "%s", out);
                    settings.folder = folder_buf;
                    save_settings(settings);
                    NFD_FreePath(out);
                    ImGui::CloseCurrentPopup();
                    try_autostart();
                } else if (res == NFD_ERROR) {
                    // ダイアログ基盤が無い環境では、理由をログに残して
                    // メイン画面へ戻る (参照ボタンで再試行できる)
                    sink.add(i18n::s(Str::DialogFailed));
                    ImGui::CloseCurrentPopup();
                }
                // キャンセル時はウェルカム画面に戻る (何もしない)
            }
            ImGui::SameLine();
            if (ImGui::Button(i18n::s(Str::WelcomeLater), ImVec2(150, 0)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (show_about) {
            ImGui::OpenPopup("about");
            show_about = false;
        }
        if (ImGui::BeginPopupModal("about", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(i18n::s(Str::AboutText));
            if (ImGui::Button("OK", ImVec2(120, 0)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        if (!g_drop_pending.empty()) {
            std::snprintf(folder_buf, sizeof(folder_buf), "%s",
                          g_drop_pending.c_str());
            g_drop_pending.clear();
        }
        ImGui::TextUnformatted(i18n::s(Str::Folder));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 190);
        ImGui::InputText("##folder", folder_buf, sizeof(folder_buf));
        g_folder_rect_min = ImGui::GetItemRectMin();
        g_folder_rect_max = ImGui::GetItemRectMax();
        ImGui::SameLine();
        if (ImGui::Button(i18n::s(Str::Browse), ImVec2(80, 0))) {
            nfdchar_t *out = nullptr;
            nfdresult_t res = NFD_PickFolder(&out, nullptr);
            if (res == NFD_OKAY && out) {
                std::snprintf(folder_buf, sizeof(folder_buf), "%s", out);
                NFD_FreePath(out);
            } else if (res == NFD_ERROR) {
                // ダイアログ基盤が無い環境 (WSL 等) では無反応に見える
                // ため、失敗したことをログで知らせる (キャンセルは無言)
                sink.add(i18n::s(Str::DialogFailed));
            }
        }
        ImGui::SameLine();
        if (!sn.running) {
            if (ImGui::Button(i18n::s(Str::Start), ImVec2(90, 0))) {
                if (folder_buf[0] == '\0') {
                    // フォルダ未指定で開始はできないので、案内を出し直す
                    welcome_pending = true;
                } else {
                    engine.set_poll_ms(settings.poll_ms);
                    engine.start(folder_buf);
                    settings.folder = folder_buf;
                    save_settings(settings);
                }
            }
        } else {
            if (ImGui::Button(i18n::s(Str::Stop), ImVec2(90, 0)))
                engine.stop();
        }
        if (ImGui::Checkbox(i18n::s(Str::AutoStart), &settings.autostart))
            save_settings(settings);
        ImGui::BeginDisabled(sn.running);
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputInt(i18n::s(Str::PollInterval), &settings.poll_ms)) {
            if (settings.poll_ms < 0)
                settings.poll_ms = 0;
            if (settings.poll_ms > 1000)
                settings.poll_ms = 1000;
            save_settings(settings);
        }
        ImGui::EndDisabled();

        ImGui::Separator();
        ImGui::Text("%s: %s", i18n::s(Str::Title),
                    sn.running ? i18n::s(Str::StatusRunning)
                               : i18n::s(Str::StatusStopped));
        ImGui::SameLine();
        ImGui::Text("  %s: %llu", i18n::s(Str::StatePolls),
                    (unsigned long long)sn.state_polls);
        if (!sn.running && folder_buf[0] == '\0')
            ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.15f, 1.0f), "%s",
                               i18n::s(Str::FolderUnset));
        ImGui::Text("%s: %s    %s: %s", i18n::s(Str::TxTotal),
                    byte_str(sn.tx_total).c_str(), i18n::s(Str::RxTotal),
                    byte_str(sn.rx_total).c_str());
        ImGui::Text("%s: TX %llu %s / RX %llu %s", i18n::s(Str::Rate),
                    (unsigned long long)sn.tx_rate, i18n::s(Str::PerSec),
                    (unsigned long long)sn.rx_rate, i18n::s(Str::PerSec));

        ImGui::Separator();
        ImGui::TextUnformatted(i18n::s(Str::HistoryTitle));
        draw_graph(sn);

        ImGui::Separator();
        ImGui::TextUnformatted(i18n::s(Str::SlotsTitle));
        if (ImGui::BeginTable("slots", 6,
                              ImGuiTableFlags_Borders |
                                  ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn(i18n::s(Str::ColSlot));
            ImGui::TableSetupColumn(i18n::s(Str::ColKind));
            ImGui::TableSetupColumn(i18n::s(Str::ColState));
            ImGui::TableSetupColumn(i18n::s(Str::ColPeer));
            ImGui::TableSetupColumn(i18n::s(Str::ColTx));
            ImGui::TableSetupColumn(i18n::s(Str::ColRx));
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < sn.slots.size(); i++) {
                const SlotInfo &in = sn.slots[i];
                if (!in.used)
                    continue;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text("%zu", i);
                ImGui::TableSetColumnIndex(1);
                if (in.tls)
                    ImGui::TextUnformatted("TCP+TLS");
                else
                    ImGui::TextUnformatted(KIND_NAMES[in.kind]);
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(
                    (in.state >= 0 && in.state <= 5) ? STATE_NAMES[in.state]
                                                     : "?");
                ImGui::TableSetColumnIndex(3);
                if (in.tls && !in.tls_name.empty())
                    ImGui::Text("%s (%s)", in.tls_name.c_str(),
                                ip_str(in.peer_ip, in.peer_port).c_str());
                else
                    ImGui::TextUnformatted(
                        ip_str(in.peer_ip, in.peer_port).c_str());
                if (in.tls && ImGui::IsItemHovered() &&
                    !in.tls_version.empty()) {
                    ImGui::BeginTooltip();
                    ImGui::Text("%s  %s", in.tls_version.c_str(),
                                in.tls_cipher.c_str());
                    if (!in.tls_subject.empty())
                        ImGui::Text("Cert: %s", in.tls_subject.c_str());
                    if (!in.tls_issuer.empty())
                        ImGui::Text("Issuer: %s", in.tls_issuer.c_str());
                    if (!in.tls_expires.empty())
                        ImGui::Text("Expires: %s", in.tls_expires.c_str());
                    ImGui::EndTooltip();
                }
                ImGui::TableSetColumnIndex(4);
                ImGui::Text("%llu", (unsigned long long)in.tx);
                ImGui::TableSetColumnIndex(5);
                ImGui::Text("%llu", (unsigned long long)in.rx);
            }
            ImGui::EndTable();
        }

        ImGui::Separator();
        ImGui::TextUnformatted(i18n::s(Str::LogTitle));
        ImGui::SameLine();
        if (ImGui::SmallButton(i18n::s(Str::ClearLog)))
            sink.clear();
        ImGui::BeginChild("logpane", ImVec2(0, 0), true);
        {
            std::lock_guard<std::mutex> lk(sink.m);
            for (auto &line : sink.lines)
                ImGui::TextUnformatted(line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8)
            ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();

        ImGui::End();
        ImGui::Render();
        int dw, dh;
        glfwGetFramebufferSize(window, &dw, &dh);
        glViewport(0, 0, dw, dh);
        glClearColor(0.10f, 0.10f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    engine.stop();
    settings.folder = folder_buf;
    save_settings(settings);
    NFD_Quit();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

} // namespace
#endif // HFSNET_NO_GUI

int main(int argc, char **argv)
{
    init_settings_paths();
    Settings settings = load_settings();
    bool headless = false;
    std::string folder;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--headless")
            headless = true;
        else if (a == "--lang" && i + 1 < argc)
            settings.lang = std::string(argv[++i]) == "en" ? Lang::En
                                                           : Lang::Ja;
        else if (a == "--poll" && i + 1 < argc)
            settings.poll_ms = std::atoi(argv[++i]);
        else
            folder = a;
    }
    i18n::set_lang(settings.lang);
    if (headless) {
        if (folder.empty() && !settings.folder.empty())
            folder = settings.folder;
        if (folder.empty()) {
            std::fprintf(stderr,
                         "usage: hfsnet-host --headless [--poll ms] <folder>\n");
            return 1;
        }
        return run_headless(folder, settings.poll_ms);
    }
    if (!folder.empty())
        settings.folder = folder;
#ifdef HFSNET_NO_GUI
    std::fprintf(stderr, "this build has no GUI; use --headless\n");
    return 1;
#else
    return run_gui(settings);
#endif
}
