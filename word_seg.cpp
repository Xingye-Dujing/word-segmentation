#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdio.h>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <GLFW/glfw3.h>
#include "cppjieba/Jieba.hpp"
#include "cppjieba/TextRankExtractor.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"

/* 通知系统 */

struct Notification {
    std::string message;
    double startTime;
    double duration;
    float alpha;
};
static std::vector<Notification> notifications;
// 生产消息的线程：可能会调用 AddNotification 往里面添加新的通知
// 渲染线程：可能会调用 UpdateNotifications 来更新现有通知的状态（如 alpha）或剔除过期的通知
// 引入 std::mutex 锁来保证多线程环境下对共享资源 g_notifications 的访问安全
static std::mutex notifications_mutex;

const float paddingX = 20.0f, paddingY = 12.0f, margin = 15.0f;
const float windowWidth = 500.0f, wrapWidth = windowWidth - 2 * paddingX;
float cumulativeHeight, windowHeight;

static double GetCurrentTime() { return glfwGetTime(); }

static void AddNotification(const std::string& msg, double duration = 3.0) {
    std::lock_guard<std::mutex> lock(notifications_mutex);
    Notification notif;
    notif.message = msg;
    notif.startTime = GetCurrentTime();
    notif.duration = duration;
    notif.alpha = 1.0f;
    notifications.push_back(notif);
}

static void UpdateNotifications() {
    std::lock_guard<std::mutex> lock(notifications_mutex);
    for (auto it = notifications.begin(); it != notifications.end();) {
        double elapsed = GetCurrentTime() - it->startTime;
        if (elapsed >= it->duration) it = notifications.erase(it);
        else {
            if (elapsed > it->duration - 0.5) 
                it->alpha = 1.0f - static_cast<float>((elapsed - (it->duration - 0.5)) / 0.5);
            // else it->alpha = 1.0f;
            ++it;
        }
    }
}

static void DrawNotifications() {
    std::lock_guard<std::mutex> lock(notifications_mutex);
    if (notifications.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    float cumulativeHeight = 0.0f;
    for (auto it = notifications.rbegin(); it != notifications.rend(); ++it) {
        ImVec2 textSize = ImGui::CalcTextSize(it->message.c_str());
        float width = textSize.x + paddingX * 2;
        if (width > windowWidth) width = windowWidth;
        float height = textSize.y + paddingY * 2;

        ImVec2 windowPos = ImVec2(io.DisplaySize.x - width - margin,
                                  io.DisplaySize.y - margin - cumulativeHeight - height);
        ImVec2 windowSize = ImVec2(width, height);

        ImGui::SetNextWindowPos(windowPos);
        ImGui::SetNextWindowSize(windowSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, it->alpha);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(1.0f, 0.97f, 0.85f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.3f, 0.3f, 1.0f));

        ImGui::Begin(("##notif_" + std::to_string(std::distance(notifications.rbegin(), it))).c_str(),
                     nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);

        float textWidth = ImGui::CalcTextSize(it->message.c_str()).x;
        float textHeight = ImGui::CalcTextSize(it->message.c_str()).y;
        ImGui::SetCursorPosX((windowSize.x - textWidth) * 0.5f);
        ImGui::SetCursorPosY((windowSize.y - textHeight) * 0.5f);
        ImGui::Text("%s", it->message.c_str());

        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        cumulativeHeight += height + 10.0f;
    }
}

/* 全局状态与配置 */

// 分词引擎
static std::unique_ptr<cppjieba::Jieba> g_jieba;
static std::unique_ptr<cppjieba::TextRankExtractor> g_textRankExtractor;

// 词典配置
static char dictPath[256] = "dict/jieba.dict.utf8";
static char modelPath[256] = "dict/hmm_model.utf8";
static char userDictPath[256] = "";
static char idfPath[256] = "dict/idf.utf8";
static char stopWordsPath[256] = "dict/stop_words.utf8";

// 文件内容
static char filePath[256] = "";
static std::string fileContent;
static bool fileLoaded = false;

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

// 存储完整结果
static std::vector<std::pair<std::string, std::string>> tagResultFull;
static std::vector<std::pair<std::string, int>> wordFreqFull;
static std::vector<cppjieba::KeywordExtractor::Word> keywordResult;
static std::vector<cppjieba::TextRankExtractor::Word> textrankResult;
static std::string fullCutHMM, fullCutNoHMM, fullCutAll, fullCutForSearch, fullCutHMMOnly, fullCutSmall;

// 存储用于预览的数据
static std::string resultCutHMM, resultCutNoHMM, resultCutAll, resultCutForSearch, resultCutHMMOnly, resultCutSmall;
static std::vector<std::pair<std::string, std::string>> tagResultPreview;
static std::vector<std::pair<std::string, int>> wordFreqPreview;
static const size_t PREVIEW_MAX_ITEMS = 500;
static const size_t PREVIEW_MAX_SEG_LEN = 6000;   // 分词结果预览最大字符数

// 异步任务标志
static std::atomic<bool> isProcessing(false);
static std::thread analysisThread;
// 互斥锁保护所有结果变量
static std::mutex result_mutex;

// 分页相关
static int tagCurrentPage = 0;
static int freqCurrentPage = 0;
static const int ITEMS_PER_PAGE = 50;

// 保存选项
static bool saveToFile = false;
static char saveDir[256] = "./output";
static char savePrefix[256] = "analysis_result";

/* 辅助函数 */

// 去除字符串的首尾空白
const char* whitespace = " \t\n\r\f\v";
static std::string Trim(const std::string& str) {
    size_t first = str.find_first_not_of(whitespace);
    // 额外手动检查开头是否有全角空格
    while (first != std::string::npos && str.substr(first, 3) == "\xE3\x80\x80") {
        first += 3;
        first = str.find_first_not_of(whitespace, first);
    }
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(whitespace);
    // 额外手动检查结尾是否有全角空格
    while (last != std::string::npos && last >= 2 && str.substr(last - 2, 3) == "\xE3\x80\x80") {
        last -= 3;
        last = str.find_last_not_of(whitespace, last);
    }
    return str.substr(first, last - first + 1);
}

template<typename T>
static std::string Join(const T& container, const std::string& delim) {
    std::stringstream ss;
    for (auto it = container.begin(); it != container.end(); ++it) {
        if (it != container.begin()) ss << delim;
        ss << *it;
    }
    return ss.str();
}

// 截断字符串用于预览
static std::string TruncateForPreview(const std::string& s, size_t maxLen = PREVIEW_MAX_SEG_LEN) {
    if (s.length() <= maxLen) return s;
    return s.substr(0, maxLen) + "\n... (内容过长，仅显示前" + std::to_string(maxLen) + "字符)";
}

static bool IsStopword(const std::string& word) {
    return enableStopwordFilter && (stopwordsSet.find(word) != stopwordsSet.end());
}

// 重建引擎（主线程调用）
static void RebuildEngines() {
    try {
        g_jieba.reset(new cppjieba::Jieba(dictPath, modelPath, userDictPath, idfPath, stopWordsPath));
        g_textRankExtractor.reset(new cppjieba::TextRankExtractor(dictPath, modelPath, stopWordsPath, userDictPath));
        LoadStopwords();
        AddNotification("引擎配置已更新，停用词表已加载", 2.5);
    } catch (const std::exception& e) {
        std::string err = std::string("引擎创建失败: ") + e.what();
        AddNotification(err, 3.0);
        g_jieba.reset();
        g_textRankExtractor.reset();
    }
}

// 实际执行分析的工作函数（在后台线程运行）
static void AnalysisTask(std::string text,
                         bool hmm, bool cutAll, bool cutForSearch, bool cutHMM, bool cutSmall, int smallLen,
                         bool stopwordFilter, int freqMethod,
                         cppjieba::Jieba* jieba,
                         cppjieba::TextRankExtractor* textRankExtractor,
                         const std::unordered_set<std::string>& stopwords) {
    // 临时存储完整结果
    std::string tmpCutHMM, tmpCutNoHMM, tmpCutAll, tmpCutForSearch, tmpCutHMMOnly, tmpCutSmall;
    std::vector<std::pair<std::string, std::string>> tmpTagResult;
    std::vector<std::pair<std::string, int>> tmpWordFreq;
    std::vector<cppjieba::KeywordExtractor::Word> tmpKeyword;
    std::vector<cppjieba::TextRankExtractor::Word> tmpTextRank;

    std::vector<std::string> words;

    // 分词
    if (hmm) {
        words.clear(); jieba->Cut(text, words, true);
        tmpCutHMM = Join(words, " / ");
    }
    if (cutAll) {
        words.clear(); jieba->CutAll(text, words);
        tmpCutAll = Join(words, " / ");
    }
    if (cutForSearch) {
        words.clear(); jieba->CutForSearch(text, words, true);
        tmpCutForSearch = Join(words, " / ");
    }
    if (cutHMM) {
        words.clear(); jieba->CutHMM(text, words);
        tmpCutHMMOnly = Join(words, " / ");
    }
    if (cutSmall) {
        words.clear(); jieba->CutSmall(text, words, smallLen);
        tmpCutSmall = Join(words, " / ");
    }
    words.clear(); jieba->Cut(text, words, false);
    tmpCutNoHMM = Join(words, " / ");

    // 词性标注
    jieba->Tag(text, tmpTagResult);

    // 词频统计
    std::vector<std::string> freqWords;
    switch (freqMethod) {
        case 0: jieba->Cut(text, freqWords, true); break;
        case 1: jieba->Cut(text, freqWords, false); break;
        case 2: jieba->CutAll(text, freqWords); break;
        case 3: jieba->CutForSearch(text, freqWords, true); break;
        case 4: jieba->CutHMM(text, freqWords); break;
        default: jieba->Cut(text, freqWords, true);
    }
    std::unordered_map<std::string, int> freqMap;
    for (auto& w : freqWords) {
        if (stopwordFilter && stopwords.find(w) != stopwords.end()) continue;
        freqMap[w]++;
    }
    tmpWordFreq.assign(freqMap.begin(), freqMap.end());
    std::sort(tmpWordFreq.begin(), tmpWordFreq.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    // 关键词提取
    const size_t topK = 15;
    jieba->extractor.Extract(text, tmpKeyword, topK);
    textRankExtractor->Extract(text, tmpTextRank, topK);

    // 生成预览数据（限制条目/长度）
    std::vector<std::pair<std::string, std::string>> tagPreview;
    std::vector<std::pair<std::string, int>> freqPreview;
    size_t count = 0;
    for (auto& p : tmpTagResult) {
        if (stopwordFilter && stopwords.find(p.first) != stopwords.end()) continue;
        if (count >= PREVIEW_MAX_ITEMS) break;
        tagPreview.push_back(p);
        ++count;
    }
    count = 0;
    for (auto& p : tmpWordFreq) {
        if (count >= PREVIEW_MAX_ITEMS) break;
        freqPreview.push_back(p);
        ++count;
    }

    // 加锁更新全局结果
    std::lock_guard<std::mutex> lock(result_mutex);
    // 预览截断结果
    resultCutHMM      = TruncateForPreview(tmpCutHMM);
    resultCutNoHMM    = TruncateForPreview(tmpCutNoHMM);
    resultCutAll      = TruncateForPreview(tmpCutAll);
    resultCutForSearch= TruncateForPreview(tmpCutForSearch);
    resultCutHMMOnly  = TruncateForPreview(tmpCutHMMOnly);
    resultCutSmall    = TruncateForPreview(tmpCutSmall);
    tagResultPreview  = std::move(tagPreview);
    wordFreqPreview   = std::move(freqPreview);
    // 完整结果
    fullCutHMM        = tmpCutHMM;
    fullCutNoHMM      = tmpCutNoHMM;
    fullCutAll        = tmpCutAll;
    fullCutForSearch  = tmpCutForSearch;
    fullCutHMMOnly    = tmpCutHMMOnly;
    fullCutSmall      = tmpCutSmall;
    tagResultFull     = std::move(tmpTagResult);
    wordFreqFull      = std::move(tmpWordFreq);
    keywordResult     = std::move(tmpKeyword);
    textrankResult    = std::move(tmpTextRank);

    // 通知完成
    std::string msg = std::string("分析完成") + (stopwordFilter ? " (已过滤停用词)" : " (未过滤停用词)");
    AddNotification(msg, 2.5);
    isProcessing = false;
}

// 启动异步分析
static void PerformAnalysis() {
    if (isProcessing) {
        AddNotification("已有分析任务进行中，请稍后", 2.0);
        return;
    }
    if (!g_jieba || !g_textRankExtractor) {
        AddNotification("错误: 分词引擎未初始化，请检查词典路径", 3.0);
        return;
    }
    if (fileContent.empty()) {
        AddNotification("错误: 未加载文件或文件内容为空，请先加载一个文本文件", 3.0);
        return;
    }
    
    auto* jieba = g_jieba.get();
    auto* textRank = g_textRankExtractor.get();
    auto stopwords = stopwordsSet;   // 复制停用词表

    isProcessing = true;
    // 分离线程
    if (analysisThread.joinable()) analysisThread.join();
    // 捕获配置快照：hmm = ..., ...
    analysisThread = std::thread([textCopy = fileContent, 
                          hmm = enableHMM,
                          cutAll = enableCutAll, 
                          cutForSearch = enableCutForSearch,
                          cutHMM = enableCutHMM,
                          cutSmall = enableCutSmall,
                          smallLen = smallWordMaxLen,
                          stopwordFilter = enableStopwordFilter,
                          freqMethod = freqSegMethod,
                          jieba = g_jieba.get(),
                          textRank = g_textRankExtractor.get(),
                          stopwords = stopwordsSet]() {
            AnalysisTask(textCopy, hmm, cutAll, cutForSearch, cutHMM, cutSmall, smallLen,
                         stopwordFilter, freqMethod, jieba, textRank, stopwords);
        });
    AddNotification("开始分析，请稍候...", 2.0);
}

// 保存完整结果
static void SaveResultsToFiles() {
    if (isProcessing) {
        AddNotification("分析进行中，请等待完成后再保存", 2.5);
        return;
    }
    std::lock_guard<std::mutex> lock(result_mutex);
    if (tagResultFull.empty() && wordFreqFull.empty()) {
        AddNotification("没有可保存的结果，请先执行分析", 2.5);
        return;
    }

    // 创建目录
    std::error_code ec;
    if (!std::filesystem::create_directories(saveDir, ec)) {
        if (ec) {
            AddNotification("无法创建目录: " + std::string(saveDir) + " 错误: " + ec.message(), 4.0);
            return;
        }
    }

    std::string basePath = std::string(saveDir) + "/" + std::string(savePrefix);

    // 1. 保存完整分词结果
    std::string segPath = basePath + "_segmentation.txt";
    std::ofstream segFile(segPath);
    if (!segFile.is_open()) {
        AddNotification("无法创建分词结果文件: " + segPath, 3.0);
        return;
    }
    segFile << "========== 完整分词结果 ==========\n\n";

    auto writeSeg = [&](const std::string& title, const std::string& content, bool enabled) {
        if (!enabled || content.empty()) return;
        segFile << title << "\n" << content << "\n\n";
    };

    writeSeg("混合模式 (启用 HMM)", fullCutHMM, enableHMM);
    writeSeg("混合模式 (禁用 HMM)", fullCutNoHMM, true);
    writeSeg("全模式", fullCutAll, enableCutAll);
    writeSeg("搜索引擎模式", fullCutForSearch, enableCutForSearch);
    writeSeg("HMM 单独模式", fullCutHMMOnly, enableCutHMM);
    if (enableCutSmall && !fullCutSmall.empty()) {
        segFile << "小粒度分词 (最大词长 " << smallWordMaxLen << ")\n" << fullCutSmall << "\n\n";
    }
    segFile.close();

    // 2. 保存完整关键词结果
    std::string kwPath = basePath + "_keywords.txt";
    std::ofstream kwFile(kwPath);
    if (!kwFile.is_open()) {
        AddNotification("无法创建关键词文件: " + kwPath, 3.0);
        return;
    }
    kwFile << "========== 关键词提取结果 ==========\n\n";
    kwFile << "TF-IDF 关键词 (共 " << keywordResult.size() << " 个):\n";
    for (const auto& kw : keywordResult) kwFile << kw.word << "    " << kw.weight << "\n";
    kwFile << "\nTextRank 关键词 (共 " << textrankResult.size() << " 个):\n";
    for (const auto& kw : textrankResult) kwFile << kw.word << "    " << kw.weight << "\n";
    kwFile.close();

    // 3. 词性标注 CSV
    std::string posCsv = basePath + "_pos.csv";
    std::ofstream csvPos(posCsv);
    if (csvPos.is_open()) {
        csvPos << "词语,词性\n";
        for (const auto& p : tagResultFull) {
            if (enableStopwordFilter && stopwordsSet.find(p.first) != stopwordsSet.end()) continue;
            csvPos << p.first << "," << p.second << "\n";
        }
        csvPos.close();
    }

    // 4. 词频统计 CSV
    std::string freqCsv = basePath + "_freq.csv";
    std::ofstream csvFreq(freqCsv);
    if (csvFreq.is_open()) {
        csvFreq << "词语,频次\n";
        for (const auto& p : wordFreqFull) csvFreq << p.first << "," << p.second << "\n";
        csvFreq.close();
    }

    AddNotification("结果已保存至: " + std::string(saveDir) + "/" + std::string(savePrefix) + "_segmentation.txt 及配套文件", 3.0);
}

static std::string Truncate(const std::string& s, size_t maxLen = 300) {
    if (s.length() <= maxLen) return s;
    return s.substr(0, maxLen) + " ... (截断)";
}

/* 界面样式 */

static void SetupStyle() {
    ImGui::StyleColorsLight();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 12.0f;
    style.FrameRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.WindowPadding = ImVec2(18, 18);
    style.FramePadding = ImVec2(10, 8);
    style.ItemSpacing = ImVec2(12, 10);
    style.IndentSpacing = 25.0f;
    style.ScrollbarSize = 6.0f;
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

    bool lastHasResult = false;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        UpdateNotifications();
        DrawNotifications();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::Begin("MainWindow", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar(2);

        float leftWidth = 600.0f * scale;
        ImGui::Columns(2, "MainSplit", false);
        ImGui::SetColumnWidth(0, leftWidth);

        // 左侧配置面板
        ImGui::BeginChild("LeftPanel", ImVec2(0, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));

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
                fileContent = Trim(fileContent);
                fileLoaded = true;
                AddNotification("文件加载成功，大小: " + std::to_string(fileContent.size()) + " 字节", 2.0);
            } else {
                fileContent.clear();
                fileLoaded = false;
                AddNotification("无法打开文件: " + std::string(filePath), 2.5);
            }
        }
        if (fileLoaded) ImGui::TextWrapped("预览: %s", Truncate(fileContent, 400).c_str());

        if (ImGui::CollapsingHeader("词典与引擎配置", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::InputText("主词典", dictPath, sizeof(dictPath));
            ImGui::InputText("HMM 模型", modelPath, sizeof(modelPath));
            ImGui::InputText("用户词典", userDictPath, sizeof(userDictPath));
            ImGui::InputText("IDF 文件", idfPath, sizeof(idfPath));
            ImGui::InputText("停用词文件", stopWordsPath, sizeof(stopWordsPath));
            if (ImGui::Button("应用配置并重建引擎")) {
                RebuildEngines();
                {
                    std::lock_guard<std::mutex> lock(result_mutex);
                    tagResultFull.clear();
                    wordFreqFull.clear();
                    tagResultPreview.clear();
                    wordFreqPreview.clear();
                }
            }
        }

        ImGui::Text("分词类型选择 - 可多选");
        ImGui::Separator();
        ImGui::Checkbox("混合 开启 HMM", &enableHMM);
        ImGui::SameLine(); ImGui::Checkbox("全模式", &enableCutAll);
        ImGui::Checkbox("搜索引擎模式", &enableCutForSearch);
        ImGui::SameLine(); ImGui::Checkbox("HMM 单独模式", &enableCutHMM);
        ImGui::Checkbox("小粒度分词", &enableCutSmall);
        if (enableCutSmall) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(340*scale);
            ImGui::SliderInt("最大词长", &smallWordMaxLen, 1, 8);
        }

        ImGui::Separator();
        ImGui::Text("词频统计基于");
        ImGui::Combo("##freqBase", &freqSegMethod, freqSegNames, 5);
        ImGui::Checkbox("停用词过滤 词频统计与词性标注", &enableStopwordFilter);

        ImGui::Spacing();
        // 禁用分析按钮如果正在处理
        if (isProcessing) {
            ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
        }
        if (ImGui::Button("开始完整分析", ImVec2(180*scale, 0))) PerformAnalysis();
        ImGui::SameLine();
        if (ImGui::Button("保存结果 TXT + CSV", ImVec2(160*scale, 0))) SaveResultsToFiles();
        if (isProcessing) {
            ImGui::PopItemFlag();
            ImGui::PopStyleVar();
            ImGui::SameLine(); ImGui::TextColored(ImVec4(0.8f,0.5f,0.2f,1.0f), "分析中...");
        }
        ImGui::Checkbox("设置路径", &saveToFile);
        if (saveToFile) {
            ImGui::InputText("目录", saveDir, sizeof(saveDir));
            ImGui::InputText("前缀", savePrefix, sizeof(savePrefix));
        }

        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::NextColumn();

        // 右侧结果面板
        ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
        bool hasResult = false;
        {
            std::lock_guard<std::mutex> lock(result_mutex);
            hasResult = (!tagResultFull.empty() || !wordFreqFull.empty());
        }
        // 当新结果加载时重置分页页码
        if (hasResult && !lastHasResult) {
            tagCurrentPage = 0;
            freqCurrentPage = 0;
        }
        lastHasResult = hasResult;

        if (hasResult && g_jieba) {
            if (ImGui::BeginTabBar("ResultTabs", ImGuiTabBarFlags_None)) {
                // 分词结果标签页
                if (ImGui::BeginTabItem("分词结果")) {
                    ImGui::BeginChild("SegResults", ImVec2(0, 0), false);
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 12));
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 8));

                    auto ShowSegBlock = [&](const std::string& title, const std::string& content, bool enabled) {
                        if (!enabled || content.empty()) return;
                        ImGui::PushID(title.c_str());
                        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
                        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
                        ImGui::BeginChild(("child_" + title).c_str(), ImVec2(0, ImGui::GetWindowHeight() / 4.0f), true, ImGuiWindowFlags_None);
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.6f, 0.6f, 1.0f));
                        ImGui::Text("%s", title.c_str());
                        ImGui::PopStyleColor();
                        ImGui::Separator();
                        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
                        ImGui::TextWrapped("%s", content.c_str());
                        ImGui::PopTextWrapPos();
                        ImGui::Spacing(); ImGui::Spacing();
                        ImGui::EndChild();
                        ImGui::PopStyleVar(2);
                        ImGui::PopStyleColor();
                        ImGui::PopID();
                        ImGui::Spacing();
                    };

                    std::lock_guard<std::mutex> lock(result_mutex);
                    ShowSegBlock("混合模式 (启用 HMM)", resultCutHMM, enableHMM);
                    ShowSegBlock("混合模式 (禁用 HMM)", resultCutNoHMM, true);
                    ShowSegBlock("全模式", resultCutAll, enableCutAll);
                    ShowSegBlock("搜索引擎模式", resultCutForSearch, enableCutForSearch);
                    ShowSegBlock("HMM 单独模式", resultCutHMMOnly, enableCutHMM);
                    if (enableCutSmall && !resultCutSmall.empty()) {
                        std::string smallTitle = "小粒度分词 (最大词长 " + std::to_string(smallWordMaxLen) + ")";
                        ShowSegBlock(smallTitle, resultCutSmall, true);
                    }

                    ImGui::PopStyleVar(2);
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }

                // 关键词标签页
                if (ImGui::BeginTabItem("关键词")) {
                    ImGui::BeginChild("Keywords", ImVec2(0, 0), false);
                    float halfWidth = (ImGui::GetContentRegionAvail().x - 20.0f) / 2.0f;

                    std::lock_guard<std::mutex> lock(result_mutex);
                    ImGui::BeginChild("TfidfCol", ImVec2(halfWidth, 0), true);
                    ImGui::Text("TF-IDF");
                    ImGui::Separator();
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
                    for (auto& kw : keywordResult) {
                        ImGui::PushID(&kw);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.7f, 0.9f, 0.9f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
                        ImGui::Button(kw.word.c_str(), ImVec2(0, 0));
                        ImGui::PopStyleColor(3);
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("权重: %.4f", kw.weight);
                        }
                        ImGui::SameLine();
                        ImGui::TextDisabled("(%.4f)", kw.weight);
                        ImGui::PopID();
                    }
                    ImGui::PopStyleVar();
                    ImGui::EndChild();
                    ImGui::SameLine();
                    ImGui::BeginChild("TextrankCol", ImVec2(halfWidth, 0), true);
                    ImGui::Text("TextRank");
                    ImGui::Separator();
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
                    for (auto& kw : textrankResult) {
                        ImGui::PushID(&kw);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.7f, 0.9f, 0.9f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
                        ImGui::Button(kw.word.c_str(), ImVec2(0, 0));
                        ImGui::PopStyleColor(3);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("权重: %.4f", kw.weight);
                        ImGui::SameLine();
                        ImGui::TextDisabled("(%.4f)", kw.weight);
                        ImGui::PopID();
                    }
                    ImGui::PopStyleVar();
                    ImGui::EndChild();
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }

                // 词性标注标签页
                if (ImGui::BeginTabItem("词性标注")) {
                    std::lock_guard<std::mutex> lock(result_mutex);
                    int total = (int)tagResultPreview.size();
                    if (total == 0 && !tagResultFull.empty()) ImGui::Text("注：因停用词过滤，当前预览条目为空，但完整结果已保存");
                    else {
                        int pageCount = (total + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
                        if (pageCount == 0) pageCount = 1;
                        // 调整当前页不越界
                        if (tagCurrentPage >= pageCount) tagCurrentPage = pageCount - 1;
                        if (tagCurrentPage < 0) tagCurrentPage = 0;

                        ImGui::Text("共 %d 条 (仅显示前 %zu 条)", total, PREVIEW_MAX_ITEMS);
                        ImGui::SameLine(250.0f * scale);
                        ImGui::Text("第 %d / %d 页", tagCurrentPage + 1, pageCount);
                        ImGui::SameLine();
                        if (ImGui::Button("上一页", ImVec2(80, 0))) {
                            if (tagCurrentPage > 0) tagCurrentPage--;
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("下一页", ImVec2(80, 0))) {
                            if (tagCurrentPage < pageCount - 1) tagCurrentPage++;
                        }

                        int start = tagCurrentPage * ITEMS_PER_PAGE;
                        int end = std::min(start + ITEMS_PER_PAGE, total);
                        if (ImGui::BeginTable("PosTablePreview", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                            ImGui::TableSetupColumn("词语"); ImGui::TableSetupColumn("词性"); ImGui::TableHeadersRow();
                            for (int i = start; i < end; ++i) {
                                ImGui::TableNextRow();
                                ImGui::TableSetColumnIndex(0); ImGui::Text("%s", tagResultPreview[i].first.c_str());
                                ImGui::TableSetColumnIndex(1); ImGui::Text("%s", tagResultPreview[i].second.c_str());
                            }
                            ImGui::EndTable();
                        }
                    }
                    ImGui::EndTabItem();
                }

                // 词频统计标签页
                if (ImGui::BeginTabItem("词频统计")) {
                    std::lock_guard<std::mutex> lock(result_mutex);
                    int total = (int)wordFreqPreview.size();
                    if (total == 0 && !wordFreqFull.empty()) ImGui::Text("注：词频统计预览为空，但完整结果已保存");
                    else {
                        int pageCount = (total + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
                        if (pageCount == 0) pageCount = 1;
                        if (freqCurrentPage >= pageCount) freqCurrentPage = pageCount - 1;
                        if (freqCurrentPage < 0) freqCurrentPage = 0;

                        ImGui::Text("共 %d 条 (仅显示前 %zu 条)", total, PREVIEW_MAX_ITEMS);
                        ImGui::SameLine(250.0f * scale);
                        ImGui::Text("第 %d / %d 页", freqCurrentPage + 1, pageCount);
                        ImGui::SameLine();
                        if (ImGui::Button("上页", ImVec2(80, 0)) && freqCurrentPage > 0 ) freqCurrentPage--;
                        ImGui::SameLine();
                        if (ImGui::Button("下页", ImVec2(80, 0)) && freqCurrentPage < pageCount - 1) freqCurrentPage++;

                        int start = freqCurrentPage * ITEMS_PER_PAGE;
                        int end = std::min(start + ITEMS_PER_PAGE, total);
                        if (ImGui::BeginTable("FreqTablePreview", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                            ImGui::TableSetupColumn("词语"); ImGui::TableSetupColumn("频次"); ImGui::TableHeadersRow();
                            for (int i = start; i < end; ++i) {
                                ImGui::TableNextRow();
                                ImGui::TableSetColumnIndex(0); ImGui::Text("%s", wordFreqPreview[i].first.c_str());
                                ImGui::TableSetColumnIndex(1); ImGui::Text("%d", wordFreqPreview[i].second);
                            }
                            ImGui::EndTable();
                        }
                    }
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }
        } else if (!hasResult && fileLoaded) {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "点击\"开始完整分析\"以查看结果 (预览限制前%zu条/词性/词频)", PREVIEW_MAX_ITEMS);
        } else if (!fileLoaded) ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "请先加载一个文本文件");
        ImGui::EndChild();

        ImGui::Columns(1);
        ImGui::End();

        if (ImGuiFileDialog::Instance()->Display("ChooseFile")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                strncpy(filePath, sel.c_str(), sizeof(filePath)-1);
                std::ifstream in(filePath);
                if (in) {
                    std::stringstream ss; ss << in.rdbuf();
                    fileContent = ss.str();
                    fileContent = Trim(fileContent);
                    fileLoaded = true;
                    AddNotification("文件加载成功", 1.5);
                } else {
                    fileContent.clear();
                    fileLoaded = false;
                    AddNotification("加载失败", 1.5);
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

    // 等待后台线程结束
    if (analysisThread.joinable()) analysisThread.join();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
