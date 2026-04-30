#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"
#include <GLFW/glfw3.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <iostream>
#include "cppjieba/Jieba.hpp"

// 全局变量：保存应用状态
static char inputText[65536] = "";   // 直接输入的文本
static char filePath[256] = "";      // 文件路径（可通过输入框或文件对话框设置）
static bool useFileInput = false;    // 是否使用文件输入
static bool showFileContent = false; // 是否显示加载的文件内容
static std::string fileContent;      // 文件内容字符串
static std::string statusMessage;    // 状态消息

// 分词结果存储
static std::string resultCutHMM;
static std::string resultCutNoHMM;
static std::string resultCutAll;
static std::string resultCutForSearch;
static std::string resultTagging;
static std::string resultKeyword;
static std::vector<std::pair<std::string, int>> wordFreq; // 词频统计
static int currentPage = 0;
static const int itemsPerPage = 15;
static bool hasResult = false;

// 保存选项
static bool saveToFile = false;
static char savePath[256] = "output.txt";

// 自定义风格：白色背景 + 青色点缀
static void SetupStyle()
{
    ImGui::StyleColorsLight();
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 6.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.ScrollbarRounding = 12.0f;
    style.FramePadding = ImVec2(8, 5);
    style.ItemSpacing = ImVec2(10, 8);
    style.IndentSpacing = 21.0f;
    style.ScrollbarSize = 15.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.TabBorderSize = 1.0f;

    ImVec4 *colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.98f, 0.98f, 0.98f, 1.00f);
    colors[ImGuiCol_ChildBg] = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
    colors[ImGuiCol_Text] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
    colors[ImGuiCol_Border] = ImVec4(0.70f, 0.85f, 0.85f, 0.50f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.96f, 0.98f, 0.98f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.90f, 0.95f, 0.95f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.85f, 0.92f, 0.92f, 1.00f);
    colors[ImGuiCol_Button] = ImVec4(0.20f, 0.65f, 0.65f, 0.60f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.70f, 0.70f, 0.80f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.75f, 0.75f, 1.00f);
    colors[ImGuiCol_Header] = ImVec4(0.22f, 0.68f, 0.68f, 0.45f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.72f, 0.72f, 0.60f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.22f, 0.75f, 0.75f, 0.80f);
    colors[ImGuiCol_Tab] = ImVec4(0.22f, 0.68f, 0.68f, 0.40f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.72f, 0.72f, 0.60f);
    colors[ImGuiCol_TabActive] = ImVec4(0.22f, 0.75f, 0.75f, 0.70f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.22f, 0.65f, 0.65f, 0.80f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.22f, 0.70f, 0.70f, 0.90f);
    colors[ImGuiCol_CheckMark] = ImVec4(0.20f, 0.70f, 0.70f, 1.00f);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.20f, 0.65f, 0.65f, 0.80f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.20f, 0.70f, 0.70f, 1.00f);
}

// 执行分词和分析
static void PerformAnalysis(cppjieba::Jieba &jieba)
{
    std::string text;
    if (useFileInput)
    {
        text = fileContent;
    }
    else
    {
        text = inputText;
    }

    if (text.empty())
    {
        statusMessage = "错误：输入文本为空！";
        return;
    }

    // 分词
    std::vector<std::string> words;
    jieba.Cut(text, words, true);
    resultCutHMM = limonp::Join(words.begin(), words.end(), " / ");

    words.clear();
    jieba.Cut(text, words, false);
    resultCutNoHMM = limonp::Join(words.begin(), words.end(), " / ");

    words.clear();
    jieba.CutAll(text, words);
    resultCutAll = limonp::Join(words.begin(), words.end(), " / ");

    words.clear();
    jieba.CutForSearch(text, words);
    resultCutForSearch = limonp::Join(words.begin(), words.end(), " / ");

    // 词性标注
    std::vector<std::pair<std::string, std::string>> tagres;
    jieba.Tag(text, tagres);
    {
        std::stringstream ss;
        for (auto &p : tagres)
            ss << p.first << "/" << p.second << "  ";
        resultTagging = ss.str();
    }

    // 关键词提取
    const size_t topk = 10;
    std::vector<cppjieba::KeywordExtractor::Word> keywordres;
    jieba.extractor.Extract(text, keywordres, topk);
    {
        std::stringstream ss;
        for (auto &w : keywordres)
            ss << w.word << "(" << w.weight << ")  ";
        resultKeyword = ss.str();
    }

    // 词频统计（基于带HMM的分词结果）
    words.clear();
    jieba.Cut(text, words, true);
    std::unordered_map<std::string, int> freq;
    for (auto &w : words)
        freq[w]++;
    wordFreq.assign(freq.begin(), freq.end());
    std::sort(wordFreq.begin(), wordFreq.end(),
              [](const std::pair<std::string, int> &a, const std::pair<std::string, int> &b)
              {
                  return a.second > b.second;
              });

    currentPage = 0;
    hasResult = true;
    statusMessage = "分析完成。";

    // 如果勾选了自动保存，则保存到文件
    if (saveToFile && savePath[0] != '\0')
    {
        std::ofstream out(savePath, std::ios::out | std::ios::trunc);
        if (out.is_open())
        {
            out << "=== 分词结果(HMM) ===\n"
                << resultCutHMM << "\n\n";
            out << "=== 分词结果(无HMM) ===\n"
                << resultCutNoHMM << "\n\n";
            out << "=== 全模式分词 ===\n"
                << resultCutAll << "\n\n";
            out << "=== 搜索引擎分词 ===\n"
                << resultCutForSearch << "\n\n";
            out << "=== 词性标注 ===\n"
                << resultTagging << "\n\n";
            out << "=== 关键词提取 ===\n"
                << resultKeyword << "\n\n";
            out << "=== 词频统计 ===\n";
            for (auto &p : wordFreq)
                out << p.first << "\t" << p.second << "\n";
            out.close();
            statusMessage += " 结果已保存至: " + std::string(savePath);
        }
        else
        {
            statusMessage += " 保存失败！无法写入文件。";
        }
    }
}

// 工具函数：截断显示长文本（保留前 maxLen 字符，后面用省略号）
static std::string Truncate(const std::string &s, size_t maxLen = 200)
{
    if (s.length() <= maxLen)
        return s;
    return s.substr(0, maxLen) + " ...";
}

// 主函数
int main(int, char **)
{
    // 初始化 GLFW
    glfwSetErrorCallback([](int error, const char *description)
                         { fprintf(stderr, "GLFW Error %d: %s\n", error, description); });
    if (!glfwInit())
        return 1;

    // 根据平台决定 GLSL 版本
#if defined(IMGUI_IMPL_OPENGL_ES2)
    const char *glsl_version = "#version 100";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
#elif defined(IMGUI_IMPL_OPENGL_ES3)
    const char *glsl_version = "#version 300 es";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
#elif defined(__APPLE__)
    const char *glsl_version = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char *glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

    GLFWwindow *window = glfwCreateWindow(1100, 750, "文本分析工具", nullptr, nullptr);
    if (window == nullptr)
        return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    // 初始化 Dear ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    SetupStyle();

    // 初始化后端
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // 加载中文字体以确保中文显示正常
    io.Fonts->AddFontFromFileTTF("/home/l/fonts/serif.ttf", 16.0f, nullptr,
                                 io.Fonts->GetGlyphRangesChineseFull());

    // 初始化 CppJieba（默认在当前目录下寻找 dict/）
    cppjieba::Jieba jieba;

    // 主循环
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // 主窗口
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("MainWindow", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        ImGui::Separator();

        // ---------- 输入区域 ----------
        if (ImGui::BeginChild("InputArea", ImVec2(0, 300), true))
        {
            ImGui::Text("输入文本");
            ImGui::SameLine();
            if (ImGui::RadioButton("直接输入", !useFileInput))
            {
                useFileInput = false;
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("从文件读取", useFileInput))
            {
                useFileInput = true;
            }
            ImGui::Spacing();

            if (!useFileInput)
            {
                ImGui::InputTextMultiline("##InputText", inputText, IM_ARRAYSIZE(inputText),
                                          ImVec2(-1, 180));
            }
            else
            {
                ImGui::InputText("文件路径", filePath, IM_ARRAYSIZE(filePath));
                ImGui::SameLine();
                // 【文件选择按钮】打开文件对话框
                if (ImGui::Button("浏览"))
                {
                    IGFD::FileDialogConfig config;
                    config.path = ".";
                    ImGuiFileDialog::Instance()->OpenDialog("ChooseFileDlgKey", "选择文本文件", ".txt,.cpp,.h,.hpp,.*", config);
                }
                ImGui::SameLine();
                if (ImGui::Button("加载文件"))
                {
                    std::ifstream in(filePath);
                    if (in)
                    {
                        std::stringstream buffer;
                        buffer << in.rdbuf();
                        fileContent = buffer.str();
                        showFileContent = true;
                        statusMessage = "文件加载成功。";
                    }
                    else
                    {
                        statusMessage = "无法打开文件: " + std::string(filePath);
                    }
                }
                if (showFileContent)
                {
                    ImGui::TextWrapped("预览: %s", Truncate(fileContent, 300).c_str());
                }
            }

            ImGui::Spacing();
            if (ImGui::Button("开始分析", ImVec2(120, 0)))
            {
                PerformAnalysis(jieba);
            }
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", statusMessage.c_str());
        }
        ImGui::EndChild();

        // 处理文件对话框（必须在同一帧内调用 Display）
        if (ImGuiFileDialog::Instance()->Display("ChooseFileDlgKey"))
        {
            if (ImGuiFileDialog::Instance()->IsOk())
            {
                std::string selected = ImGuiFileDialog::Instance()->GetFilePathName();
                // 将选中的路径回填到输入框，并自动加载文件
                strncpy(filePath, selected.c_str(), sizeof(filePath) - 1);
                filePath[sizeof(filePath) - 1] = '\0';
                useFileInput = true;
                // 自动加载文件内容
                std::ifstream in(filePath);
                if (in)
                {
                    std::stringstream buffer;
                    buffer << in.rdbuf();
                    fileContent = buffer.str();
                    showFileContent = true;
                    statusMessage = "文件加载成功。";
                }
                else
                {
                    statusMessage = "无法打开文件: " + std::string(filePath);
                }
            }
            ImGuiFileDialog::Instance()->Close();
        }

        ImGui::Spacing();

        // ---------- 结果展示 ----------
        if (hasResult)
        {
            ImGui::TextColored(ImVec4(0.20f, 0.65f, 0.65f, 1.0f), "分析结果");
            ImGui::Separator();
            ImGui::BeginChild("ResultArea", ImVec2(0, 0), true);

            if (ImGui::CollapsingHeader("分词结果 (带HMM)", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", Truncate(resultCutHMM, 500).c_str());
                if (resultCutHMM.length() > 500)
                    ImGui::TextDisabled("... (显示前500字符)");
                ImGui::Unindent();
            }
            if (ImGui::CollapsingHeader("分词结果 (无HMM)"))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", Truncate(resultCutNoHMM, 500).c_str());
                if (resultCutNoHMM.length() > 500)
                    ImGui::TextDisabled("... (显示前500字符)");
                ImGui::Unindent();
            }
            if (ImGui::CollapsingHeader("全模式分词"))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", Truncate(resultCutAll, 500).c_str());
                if (resultCutAll.length() > 500)
                    ImGui::TextDisabled("... (显示前500字符)");
                ImGui::Unindent();
            }
            if (ImGui::CollapsingHeader("搜索引擎分词"))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", Truncate(resultCutForSearch, 500).c_str());
                if (resultCutForSearch.length() > 500)
                    ImGui::TextDisabled("... (显示前500字符)");
                ImGui::Unindent();
            }
            if (ImGui::CollapsingHeader("词性标注"))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", Truncate(resultTagging, 500).c_str());
                if (resultTagging.length() > 500)
                    ImGui::TextDisabled("... (显示前500字符)");
                ImGui::Unindent();
            }
            if (ImGui::CollapsingHeader("关键词提取"))
            {
                ImGui::Indent();
                ImGui::TextWrapped("%s", resultKeyword.c_str());
                ImGui::Unindent();
            }

            // 词频表格（分页）
            if (ImGui::CollapsingHeader("词频统计", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Indent();
                int totalPages = ((int)wordFreq.size() + itemsPerPage - 1) / itemsPerPage;
                if (totalPages == 0)
                    totalPages = 1;
                ImGui::Text("第 %d / %d 页", currentPage + 1, totalPages);
                ImGui::SameLine();
                if (ImGui::Button("上一页") && currentPage > 0)
                    currentPage--;
                ImGui::SameLine();
                if (ImGui::Button("下一页") && currentPage < totalPages - 1)
                    currentPage++;
                ImGui::Spacing();

                if (ImGui::BeginTable("FreqTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
                {
                    ImGui::TableSetupColumn("词语");
                    ImGui::TableSetupColumn("频次");
                    ImGui::TableHeadersRow();

                    int start = currentPage * itemsPerPage;
                    int end = std::min(start + itemsPerPage, (int)wordFreq.size());
                    for (int i = start; i < end; i++)
                    {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::Text("%s", wordFreq[i].first.c_str());
                        ImGui::TableSetColumnIndex(1);
                        ImGui::Text("%d", wordFreq[i].second);
                    }
                    ImGui::EndTable();
                }
                ImGui::Unindent();
            }

            ImGui::EndChild();
        }

        // ---------- 保存选项 ----------
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Checkbox("保存结果到文件", &saveToFile);
        ImGui::SameLine();
        ImGui::InputText("保存路径", savePath, IM_ARRAYSIZE(savePath));
        ImGui::SameLine();
        if (ImGui::Button("立即保存"))
        {
            if (hasResult && savePath[0] != '\0')
            {
                std::ofstream out(savePath, std::ios::out | std::ios::trunc);
                if (out.is_open())
                {
                    out << "=== 分词结果(HMM) ===\n"
                        << resultCutHMM << "\n\n";
                    out << "=== 分词结果(无HMM) ===\n"
                        << resultCutNoHMM << "\n\n";
                    out << "=== 全模式分词 ===\n"
                        << resultCutAll << "\n\n";
                    out << "=== 搜索引擎分词 ===\n"
                        << resultCutForSearch << "\n\n";
                    out << "=== 词性标注 ===\n"
                        << resultTagging << "\n\n";
                    out << "=== 关键词提取 ===\n"
                        << resultKeyword << "\n\n";
                    out << "=== 词频统计 ===\n";
                    for (auto &p : wordFreq)
                        out << p.first << "\t" << p.second << "\n";
                    out.close();
                    statusMessage = "结果已保存至 " + std::string(savePath);
                }
                else
                {
                    statusMessage = "保存失败！无法写入文件。";
                }
            }
            else
            {
                statusMessage = "没有可保存的结果。";
            }
        }

        ImGui::End();

        // 渲染
        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    // 清理
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
