#include <stdio.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <iostream>
#include <memory>
#include <cctype>
#include <GLFW/glfw3.h>

#include "cppjieba/Jieba.hpp"
#include "cppjieba/TextRankExtractor.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"

// ======================= 全局状态与配置 =======================
static char filePath[256] = "";
static std::string fileContent;
static std::string statusMessage;
static bool fileLoaded = false;

// 分词引擎
static std::unique_ptr<cppjieba::Jieba> g_jieba;
static std::unique_ptr<cppjieba::TextRankExtractor> g_textRankExtractor;

// 词典配置
static char dictPath[256] = "dict/jieba.dict.utf8";
static char modelPath[256] = "dict/hmm_model.utf8";
static char userDictPath[256] = "";
static char idfPath[256] = "dict/idf.utf8";
static char stopWordsPath[256] = "dict/stop_words.utf8";

// 停用词集合
static std::unordered_set<std::string> stopwordsSet;
static void LoadStopwords() {
    stopwordsSet.clear();
    if (strlen(stopWordsPath) == 0) return;
    std::ifstream ifs(stopWordsPath);
    if (!ifs.is_open()) return;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) stopwordsSet.insert(line);
    }
}

// 分析选项
static bool enableHMM = true;
static bool enableCutAll = true;
static bool enableCutForSearch = true;
static bool enableCutHMM = false;
static bool enableCutSmall = false;
static int smallWordMaxLen = 3;
static bool enableStopwordFilter = false;
static int freqSegMethod = 0;
static const char* freqSegNames[] = { "混合 HMM 开启", "混合 HMM 关闭", "全模式", "搜索引擎模式", "HMM 单独" };

// 存储各分词结果
static std::string resultCutHMM, resultCutNoHMM, resultCutAll, resultCutForSearch, resultCutHMMOnly, resultCutSmall;
static std::vector<std::pair<std::string, std::string>> tagResult;
static std::vector<std::pair<std::string, int>> wordFreq;
static std::vector<cppjieba::KeywordExtractor::Word> keywordResult;
static std::vector<cppjieba::TextRankExtractor::Word> textrankResult;

// 分页
static int tagCurrentPage = 0, freqCurrentPage = 0;
static const int itemsPerPage = 20;
static bool hasResult = false;

// 保存选项
static bool saveToFile = false;
static char saveDir[256] = "./output";
static char savePrefix[256] = "analysis_result";

// 辅助函数
template<typename T>
static std::string Join(const T& container, const std::string& delim) {
    std::stringstream ss;
    for (auto it = container.begin(); it != container.end(); ++it) {
        if (it != container.begin()) ss << delim;
        ss << *it;
    }
    return ss.str();
}

// 重建引擎
static void RebuildEngines() {
    try {
        g_jieba.reset(new cppjieba::Jieba(dictPath, modelPath, userDictPath, idfPath, stopWordsPath));
        g_textRankExtractor.reset(new cppjieba::TextRankExtractor(dictPath, modelPath, stopWordsPath, userDictPath));
        LoadStopwords();
        statusMessage = "引擎配置已更新，停用词表已加载";
    } catch (const std::exception& e) {
        statusMessage = std::string("引擎创建失败: ") + e.what();
        g_jieba.reset();
        g_textRankExtractor.reset();
    }
}

static bool IsStopword(const std::string& word) {
    return enableStopwordFilter && (stopwordsSet.find(word) != stopwordsSet.end());
}

// 执行完整分析
static void PerformAnalysis() {
    if (!g_jieba || !g_textRankExtractor) {
        statusMessage = "错误: 分词引擎未初始化，请检查词典路径";
        return;
    }
    if (fileContent.empty()) {
        statusMessage = "错误: 未加载文件或文件内容为空，请先加载一个文本文件";
        return;
    }

    std::vector<std::string> words;
    if (enableHMM) {
        words.clear(); g_jieba->Cut(fileContent, words, true);
        resultCutHMM = Join(words, " / ");
    } else resultCutHMM.clear();

    if (enableCutAll) {
        words.clear(); g_jieba->CutAll(fileContent, words);
        resultCutAll = Join(words, " / ");
    } else resultCutAll.clear();

    if (enableCutForSearch) {
        words.clear(); g_jieba->CutForSearch(fileContent, words, true);
        resultCutForSearch = Join(words, " / ");
    } else resultCutForSearch.clear();

    if (enableCutHMM) {
        words.clear(); g_jieba->CutHMM(fileContent, words);
        resultCutHMMOnly = Join(words, " / ");
    } else resultCutHMMOnly.clear();

    if (enableCutSmall) {
        words.clear(); g_jieba->CutSmall(fileContent, words, smallWordMaxLen);
        resultCutSmall = Join(words, " / ");
    } else resultCutSmall.clear();

    words.clear(); g_jieba->Cut(fileContent, words, false);
    resultCutNoHMM = Join(words, " / ");

    tagResult.clear();
    g_jieba->Tag(fileContent, tagResult);
    tagCurrentPage = 0;

    std::vector<std::string> freqWords;
    switch (freqSegMethod) {
        case 0: g_jieba->Cut(fileContent, freqWords, true); break;
        case 1: g_jieba->Cut(fileContent, freqWords, false); break;
        case 2: g_jieba->CutAll(fileContent, freqWords); break;
        case 3: g_jieba->CutForSearch(fileContent, freqWords, true); break;
        case 4: g_jieba->CutHMM(fileContent, freqWords); break;
        default: g_jieba->Cut(fileContent, freqWords, true);
    }
    std::unordered_map<std::string, int> freqMap;
    for (auto& w : freqWords) {
        if (IsStopword(w)) continue;
        freqMap[w]++;
    }
    wordFreq.assign(freqMap.begin(), freqMap.end());
    std::sort(wordFreq.begin(), wordFreq.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    freqCurrentPage = 0;

    const size_t topK = 15;
    keywordResult.clear();
    g_jieba->extractor.Extract(fileContent, keywordResult, topK);
    textrankResult.clear();
    g_textRankExtractor->Extract(fileContent, textrankResult, topK);

    hasResult = true;
    statusMessage = std::string("分析完成") + (enableStopwordFilter ? " (已过滤停用词)" : " (未过滤停用词)");
}

// 保存结果
static void SaveResultsToFiles() {
    if (!hasResult) {
        statusMessage = "没有可保存的结果，请先执行分析";
        return;
    }
    std::string basePath = std::string(saveDir) + "/" + std::string(savePrefix);
    std::string reportPath = basePath + "_report.txt";
    std::ofstream report(reportPath);
    if (!report.is_open()) {
        statusMessage = "无法创建报告文件: " + reportPath;
        return;
    }
    report << "========== 文本分析报告 ==========\n\n";
    report << "文件内容预览\n" << (fileContent.size() > 500 ? fileContent.substr(0,500)+"..." : fileContent) << "\n\n";

    auto writeSeg = [&](const std::string& title, const std::string& content) {
        if (!content.empty()) report << title << "\n" << content << "\n\n";
    };
    writeSeg("分词结果 混合 HMM", resultCutHMM);
    writeSeg("分词结果 混合 无 HMM", resultCutNoHMM);
    writeSeg("全模式分词", resultCutAll);
    writeSeg("搜索引擎模式分词", resultCutForSearch);
    writeSeg("HMM单独分词", resultCutHMMOnly);
    writeSeg("小粒度分词", resultCutSmall);

    report << "词性标注 停用词过滤" << (enableStopwordFilter ? "已开启" : "未开启") << "\n";
    int shown = 0;
    for (auto& p : tagResult) {
        if (enableStopwordFilter && IsStopword(p.first)) continue;
        report << p.first << "/" << p.second << "  ";
        if (++shown >= 500) { report << "\n... 仅显示前500条"; break; }
    }
    report << "\n\n关键词 TF-IDF\n";
    for (auto& kw : keywordResult) report << kw.word << " (" << kw.weight << ")  ";
    report << "\n\n关键词 TextRank\n";
    for (auto& kw : textrankResult) report << kw.word << " (" << kw.weight << ")  ";
    report << "\n\n词频统计 TOP50\n";
    for (size_t i = 0; i < std::min((size_t)50, wordFreq.size()); ++i)
        report << wordFreq[i].first << "\t" << wordFreq[i].second << "\n";
    report.close();

    std::string posCsv = basePath + "_pos.csv";
    std::ofstream csvPos(posCsv);
    if (csvPos.is_open()) {
        csvPos << "词语,词性\n";
        for (auto& p : tagResult) {
            if (enableStopwordFilter && IsStopword(p.first)) continue;
            csvPos << p.first << "," << p.second << "\n";
        }
        csvPos.close();
    }
    std::string freqCsv = basePath + "_freq.csv";
    std::ofstream csvFreq(freqCsv);
    if (csvFreq.is_open()) {
        csvFreq << "词语,频次\n";
        for (auto& p : wordFreq) csvFreq << p.first << "," << p.second << "\n";
        csvFreq.close();
    }
    statusMessage = "结果已保存至: " + reportPath + " 及配套CSV文件";
}

static std::string Truncate(const std::string& s, size_t maxLen = 300) {
    if (s.length() <= maxLen) return s;
    return s.substr(0, maxLen) + " ... 截断";
}

static void SetupStyle() {
    ImGui::StyleColorsLight();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 12.0f;
    style.FrameRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.ScrollbarRounding = 12.0f;
    style.WindowPadding = ImVec2(18, 18);
    style.FramePadding = ImVec2(10, 8);
    style.ItemSpacing = ImVec2(12, 10);
    style.IndentSpacing = 25.0f;
    style.ScrollbarSize = 16.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.TabBorderSize = 1.0f;
    
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Button] = ImVec4(0.20f, 0.65f, 0.65f, 0.70f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.70f, 0.70f, 0.85f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.18f, 0.62f, 0.62f, 1.00f);
    colors[ImGuiCol_Header] = ImVec4(0.22f, 0.68f, 0.68f, 0.50f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.72f, 0.72f, 0.65f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.22f, 0.75f, 0.75f, 0.80f);
    colors[ImGuiCol_Tab] = ImVec4(0.22f, 0.68f, 0.68f, 0.45f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.72f, 0.72f, 0.60f);
    colors[ImGuiCol_TabActive] = ImVec4(0.22f, 0.75f, 0.75f, 0.75f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.22f, 0.65f, 0.65f, 0.75f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.22f, 0.70f, 0.70f, 0.85f);
    colors[ImGuiCol_CheckMark] = ImVec4(0.20f, 0.70f, 0.70f, 1.00f);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.20f, 0.65f, 0.65f, 0.80f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.20f, 0.70f, 0.70f, 1.00f);
}

int main(int, char**) {
    glfwSetErrorCallback([](int error, const char* desc) { fprintf(stderr, "GLFW Error %d: %s\n", error, desc); });
    if (!glfwInit()) return 1;
    
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    float xscale, yscale;
    glfwGetMonitorContentScale(monitor, &xscale, &yscale);
    float scale = xscale;
    int windowW = (int)(1400 * scale), windowH = (int)(900 * scale);
    
    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(windowW, windowH, "文本分析工具", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    SetupStyle();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);
    
    float fontSize = 22.0f * scale;
    io.Fonts->AddFontFromFileTTF("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", fontSize, nullptr, io.Fonts->GetGlyphRangesChineseFull());
    
    RebuildEngines();
    
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        
        // 主窗口占满整个视口
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::Begin("MainWindow", nullptr, 
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | 
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar(2);
        
        // 左右分栏布局
        float leftWidth = 600.0f * scale;
        ImGui::Columns(2, "MainSplit", false);
        ImGui::SetColumnWidth(0, leftWidth);
        
        // ========== 左侧配置面板 ==========
        ImGui::BeginChild("LeftPanel", ImVec2(0, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));
        
        // 文件加载区域
        ImGui::Text("文件加载");
        ImGui::Separator();
        ImGui::InputText("路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg; cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseFile", "选择文本文件", ".txt,.cpp,.h,.hpp,.md,.csv", cfg);
        }
        ImGui::SameLine();
        if (ImGui::Button("加载")) {
            std::ifstream in(filePath);
            if (in) {
                std::stringstream ss; ss << in.rdbuf();
                fileContent = ss.str();
                fileLoaded = true;
                statusMessage = "文件加载成功，大小: " + std::to_string(fileContent.size()) + " 字节";
            } else {
                fileContent.clear();
                fileLoaded = false;
                statusMessage = "无法打开文件: " + std::string(filePath);
            }
        }
        if (fileLoaded) {
            ImGui::TextWrapped("预览: %s", Truncate(fileContent, 400).c_str());
        }
        
        // 词典配置折叠区域
        if (ImGui::CollapsingHeader("词典与引擎配置", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::InputText("主词典", dictPath, sizeof(dictPath));
            ImGui::InputText("HMM 模型", modelPath, sizeof(modelPath));
            ImGui::InputText("用户词典", userDictPath, sizeof(userDictPath));
            ImGui::InputText("IDF 文件", idfPath, sizeof(idfPath));
            ImGui::InputText("停用词文件", stopWordsPath, sizeof(stopWordsPath));
            if (ImGui::Button("应用配置并重建引擎")) {
                RebuildEngines();
                hasResult = false;
            }
        }
        
        // 分词选项
        ImGui::Text("分词类型选择 可多选");
        ImGui::Separator();
        ImGui::Checkbox("混合 开启 HMM", &enableHMM);
        ImGui::SameLine(); ImGui::Checkbox("全模式", &enableCutAll);
        ImGui::Checkbox("搜索引擎模式", &enableCutForSearch);
        ImGui::SameLine(); ImGui::Checkbox("HMM单独模式", &enableCutHMM);
        ImGui::Checkbox("小粒度分词", &enableCutSmall);
        if (enableCutSmall) {
            ImGui::SameLine(); ImGui::SliderInt("最大词长", &smallWordMaxLen, 2, 8);
        }
        
        ImGui::Separator();
        ImGui::Text("词频统计基于");
        ImGui::Combo("##freqBase", &freqSegMethod, freqSegNames, 5);
        ImGui::Checkbox("停用词过滤 词频统计与词性标注", &enableStopwordFilter);
        
        ImGui::Spacing();
        if (ImGui::Button("开始完整分析", ImVec2(180*scale, 0))) {
            PerformAnalysis();
        }
        ImGui::SameLine();
        if (ImGui::Button("保存结果 TXT+CSV", ImVec2(160*scale, 0))) {
            SaveResultsToFiles();
        }
        ImGui::Checkbox("自动保存到预设路径", &saveToFile);
        if (saveToFile) {
            ImGui::InputText("目录", saveDir, sizeof(saveDir));
            ImGui::InputText("前缀", savePrefix, sizeof(savePrefix));
        }
        
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.3f,0.6f,0.3f,1.0f), "%s", statusMessage.c_str());
        
        ImGui::PopStyleVar();
        ImGui::EndChild();
        
        ImGui::NextColumn();
        
        // ========== 右侧结果面板 ==========
        ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
        if (hasResult && g_jieba) {
            if (ImGui::BeginTabBar("ResultTabs", ImGuiTabBarFlags_None)) {
                // 分词结果标签页
                if (ImGui::BeginTabItem("分词结果")) {
                    ImGui::BeginChild("SegResults", ImVec2(0, 0), false);
                    if (enableHMM && !resultCutHMM.empty())
                        ImGui::TextWrapped("混合 HMM\n%s", Truncate(resultCutHMM, 800).c_str());
                    if (!resultCutNoHMM.empty())
                        ImGui::TextWrapped("混合 无 HMM\n%s", Truncate(resultCutNoHMM, 800).c_str());
                    if (enableCutAll && !resultCutAll.empty())
                        ImGui::TextWrapped("全模式\n%s", Truncate(resultCutAll, 800).c_str());
                    if (enableCutForSearch && !resultCutForSearch.empty())
                        ImGui::TextWrapped("搜索引擎\n%s", Truncate(resultCutForSearch, 800).c_str());
                    if (enableCutHMM && !resultCutHMMOnly.empty())
                        ImGui::TextWrapped("HMM单独\n%s", Truncate(resultCutHMMOnly, 800).c_str());
                    if (enableCutSmall && !resultCutSmall.empty())
                        ImGui::TextWrapped("小粒度 最大词长 %d\n%s", smallWordMaxLen, Truncate(resultCutSmall, 800).c_str());
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
                
                // 关键词标签页
                if (ImGui::BeginTabItem("关键词")) {
                    ImGui::BeginChild("Keywords", ImVec2(0, 0), false);
                    ImGui::Text("TF-IDF");
                    ImGui::Separator();
                    for (auto& kw : keywordResult)
                        ImGui::Text("%s  %.4f", kw.word.c_str(), kw.weight);
                    ImGui::Spacing();
                    ImGui::Text("TextRank");
                    ImGui::Separator();
                    for (auto& kw : textrankResult)
                        ImGui::Text("%s  %.4f", kw.word.c_str(), kw.weight);
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
                
                // 词性标注标签页
                if (ImGui::BeginTabItem("词性标注")) {
                    std::vector<std::pair<std::string, std::string>> filtered;
                    for (auto& p : tagResult) if (!IsStopword(p.first)) filtered.push_back(p);
                    int total = (int)filtered.size();
                    int pages = (total + itemsPerPage - 1) / itemsPerPage;
                    if (pages == 0) pages = 1;
                    ImGui::Text("共 %d 条目 (停用词过滤%s)   第 %d / %d 页",
                               total, enableStopwordFilter ? "已开启" : "未开启", tagCurrentPage+1, pages);
                    ImGui::SameLine();
                    if (ImGui::Button("上一页") && tagCurrentPage > 0) tagCurrentPage--;
                    ImGui::SameLine();
                    if (ImGui::Button("下一页") && tagCurrentPage < pages-1) tagCurrentPage++;
                    if (ImGui::BeginTable("PosTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                        ImGui::TableSetupColumn("词语"); ImGui::TableSetupColumn("词性"); ImGui::TableHeadersRow();
                        int start = tagCurrentPage * itemsPerPage;
                        int end = std::min(start + itemsPerPage, total);
                        for (int i = start; i < end; ++i) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0); ImGui::Text("%s", filtered[i].first.c_str());
                            ImGui::TableSetColumnIndex(1); ImGui::Text("%s", filtered[i].second.c_str());
                        }
                        ImGui::EndTable();
                    }
                    ImGui::EndTabItem();
                }
                
                // 词频统计标签页
                if (ImGui::BeginTabItem("词频统计")) {
                    int total = (int)wordFreq.size();
                    int pages = (total + itemsPerPage - 1) / itemsPerPage;
                    if (pages == 0) pages = 1;
                    ImGui::Text("基于 %s , 共 %d 条 (已过滤停用词)   第 %d / %d 页",
                               freqSegNames[freqSegMethod], total, freqCurrentPage+1, pages);
                    ImGui::SameLine();
                    if (ImGui::Button("上页") && freqCurrentPage > 0) freqCurrentPage--;
                    ImGui::SameLine();
                    if (ImGui::Button("下页") && freqCurrentPage < pages-1) freqCurrentPage++;
                    if (ImGui::BeginTable("FreqTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                        ImGui::TableSetupColumn("词语"); ImGui::TableSetupColumn("频次"); ImGui::TableHeadersRow();
                        int start = freqCurrentPage * itemsPerPage;
                        int end = std::min(start + itemsPerPage, total);
                        for (int i = start; i < end; ++i) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0); ImGui::Text("%s", wordFreq[i].first.c_str());
                            ImGui::TableSetColumnIndex(1); ImGui::Text("%d", wordFreq[i].second);
                        }
                        ImGui::EndTable();
                    }
                    ImGui::EndTabItem();
                }
                
                ImGui::EndTabBar();
            }
        } else if (!hasResult && fileLoaded) {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "点击「开始完整分析」以查看结果");
        } else if (!fileLoaded) {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "请先加载一个文本文件");
        }
        ImGui::EndChild();
        
        ImGui::Columns(1);
        ImGui::End();
        
        // 文件对话框
        if (ImGuiFileDialog::Instance()->Display("ChooseFile")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                strncpy(filePath, sel.c_str(), sizeof(filePath)-1);
                std::ifstream in(filePath);
                if (in) {
                    std::stringstream ss; ss << in.rdbuf();
                    fileContent = ss.str();
                    fileLoaded = true;
                    statusMessage = "文件加载成功";
                } else {
                    fileContent.clear();
                    fileLoaded = false;
                    statusMessage = "加载失败";
                }
            }
            ImGuiFileDialog::Instance()->Close();
        }
        
        ImGui::Render();
        int fbW, fbH; glfwGetFramebufferSize(window, &fbW, &fbH);
        glViewport(0, 0, fbW, fbH);
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
