#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"
#include "implot.h"

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <iomanip>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "cppjieba/Jieba.hpp"
#include "cppjieba/TextRankExtractor.hpp"

// ============================================================================
// 公共辅助函数与通知系统 (所有模块共享)
// ============================================================================

static std::mutex g_notifications_mutex;
struct Notification {
    std::string message;
    double startTime;
    double duration;
    float alpha;
};
static std::vector<Notification> g_notifications;

static double GetCurrentTime() {
    return glfwGetTime();
}

static void AddNotification(const std::string& msg, double duration = 3.0) {
    std::lock_guard<std::mutex> lock(g_notifications_mutex);
    Notification notif;
    notif.message = msg;
    notif.startTime = GetCurrentTime();
    notif.duration = duration;
    notif.alpha = 1.0f;
    g_notifications.push_back(notif);
}

static void UpdateNotifications() {
    std::lock_guard<std::mutex> lock(g_notifications_mutex);
    double now = GetCurrentTime();
    for (auto it = g_notifications.begin(); it != g_notifications.end();) {
        double elapsed = now - it->startTime;
        if (elapsed >= it->duration) {
            it = g_notifications.erase(it);
        } else {
            if (elapsed > it->duration - 0.5) {
                it->alpha = 1.0f - static_cast<float>((elapsed - (it->duration - 0.5)) / 0.5);
            } else {
                it->alpha = 1.0f;
            }
            ++it;
        }
    }
}

static void DrawNotifications() {
    std::lock_guard<std::mutex> lock(g_notifications_mutex);
    if (g_notifications.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    const float paddingX = 20.0f;
    const float paddingY = 12.0f;
    const float margin = 15.0f;
    const float maxWidth = 500.0f;
    const float wrapWidth = maxWidth - 2 * paddingX;

    float cumulativeHeight = 0.0f;
    for (auto it = g_notifications.rbegin(); it != g_notifications.rend(); ++it) {
        ImVec2 textSize = ImGui::CalcTextSize(it->message.c_str(), nullptr, false, wrapWidth);
        float windowWidth = maxWidth;
        float windowHeight = textSize.y + 2 * paddingY;
        ImVec2 windowPos = ImVec2(io.DisplaySize.x - windowWidth - margin,
                                  io.DisplaySize.y - margin - cumulativeHeight - windowHeight);
        ImGui::SetNextWindowPos(windowPos);
        ImGui::SetNextWindowSize(ImVec2(windowWidth, windowHeight));

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, it->alpha);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(1.0f, 0.97f, 0.85f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.3f, 0.3f, 1.0f));

        ImGui::Begin(("##notif_" + std::to_string(std::distance(g_notifications.rbegin(), it))).c_str(),
                     nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);

        ImGui::SetCursorPosX(paddingX);
        ImGui::SetCursorPosY(paddingY);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapWidth);
        ImGui::TextUnformatted(it->message.c_str());
        ImGui::PopTextWrapPos();

        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);

        cumulativeHeight += windowHeight + 10.0f;
    }
}

// 字符串去除首尾空白
static std::string Trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\n\r\f\v");
    return str.substr(first, last - first + 1);
}

// 移除所有不可见字符 (ASCII控制字符等)
static std::string RemoveAllInvisibleChars(const std::string& str) {
    std::string result;
    for (unsigned char c : str) {
        if (c >= 32 && c != 127) result.push_back(c);
    }
    return result;
}

// 检查字符串是否只包含不可见字符
static bool IsInvisibleOnly(const std::string& str) {
    for (unsigned char c : str) {
        if (c >= 32 && c != 127) return false;
    }
    return true;
}

// 统一界面风格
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

// 加载字体 (尝试中文字体)
static void LoadChineseFont(ImGuiIO& io, float fontSize) {
    if (!io.Fonts->AddFontFromFileTTF("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", fontSize, nullptr, io.Fonts->GetGlyphRangesChineseFull())) {
        io.Fonts->AddFontDefault();
    }
}

// ============================================================================
// 模块1: 文本分析 (基于 cppjieba)
// ============================================================================
namespace TextAnalysis {

    // 全局分词引擎
    static std::unique_ptr<cppjieba::Jieba> g_jieba;
    static std::unique_ptr<cppjieba::TextRankExtractor> g_textRankExtractor;

    // 词典配置
    static char dictPath[256] = "dict/jieba.dict.utf8";
    static char modelPath[256] = "dict/hmm_model.utf8";
    static char userDictPath[256] = "";
    static char idfPath[256] = "dict/idf.utf8";
    static char stopWordsPath[256] = "dict/stop_words.utf8";
    static std::unordered_set<std::string> stopwordsSet;

    // 文件内容
    static char filePath[256] = "";
    static std::string fileContent;
    static bool fileLoaded = false;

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

    // 存储各分词的完整结果 (完整版 + 预览截断版)
    static std::string resultCutHMM, resultCutNoHMM, resultCutAll, resultCutForSearch, resultCutHMMOnly, resultCutSmall;
    static std::vector<std::pair<std::string, std::string>> tagResultFull;
    static std::vector<std::pair<std::string, int>> wordFreqFull;
    static std::vector<cppjieba::KeywordExtractor::Word> keywordResult;
    static std::vector<cppjieba::TextRankExtractor::Word> textrankResult;
    static std::string fullCutHMM, fullCutNoHMM, fullCutAll, fullCutForSearch, fullCutHMMOnly, fullCutSmall;

    // 预览数据 (限制条目/长度)
    static std::vector<std::pair<std::string, std::string>> tagResultPreview;
    static std::vector<std::pair<std::string, int>> wordFreqPreview;
    static const size_t PREVIEW_MAX_ITEMS = 500;
    static const size_t PREVIEW_MAX_SEG_LEN = 6000;

    // 分页
    static int tagCurrentPage = 0;
    static int freqCurrentPage = 0;
    static const int ITEMS_PER_PAGE = 50;

    // 保存选项
    static bool saveToFile = false;
    static char saveDir[256] = "./output";
    static char savePrefix[256] = "analysis_result";

    // 异步分析标志
    static std::atomic<bool> isProcessing(false);
    static std::thread analysisThread;
    static std::mutex result_mutex;

    // 辅助函数
    static std::string Join(const std::vector<std::string>& container, const std::string& delim) {
        std::stringstream ss;
        for (size_t i = 0; i < container.size(); ++i) {
            if (i != 0) ss << delim;
            ss << container[i];
        }
        return ss.str();
    }

    static std::string TruncateForPreview(const std::string& s, size_t maxLen = PREVIEW_MAX_SEG_LEN) {
        if (s.length() <= maxLen) return s;
        return s.substr(0, maxLen) + "\n... (内容过长，仅显示前" + std::to_string(maxLen) + "字符)";
    }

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

    static bool IsStopword(const std::string& word) {
        return enableStopwordFilter && (stopwordsSet.find(word) != stopwordsSet.end());
    }

    static void RebuildEngines() {
        try {
            g_jieba.reset(new cppjieba::Jieba(dictPath, modelPath, userDictPath, idfPath, stopWordsPath));
            g_textRankExtractor.reset(new cppjieba::TextRankExtractor(dictPath, modelPath, stopWordsPath, userDictPath));
            LoadStopwords();
            AddNotification("[分析] 引擎配置已更新，停用词表已加载", 2.5);
        } catch (const std::exception& e) {
            std::string err = std::string("[分析] 引擎创建失败: ") + e.what();
            AddNotification(err, 3.0);
            g_jieba.reset();
            g_textRankExtractor.reset();
        }
    }

    static void AnalysisTask(std::string text,
                             bool hmm, bool cutAll, bool cutForSearch, bool cutHMM, bool cutSmall, int smallLen,
                             bool stopwordFilter, int freqMethod,
                             cppjieba::Jieba* jieba,
                             cppjieba::TextRankExtractor* textRankExtractor,
                             const std::unordered_set<std::string>& stopwords) {
        // 临时存储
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

        // 生成预览 (限制条目)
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

        {
            std::lock_guard<std::mutex> lock(result_mutex);
            resultCutHMM      = TruncateForPreview(tmpCutHMM);
            resultCutNoHMM    = TruncateForPreview(tmpCutNoHMM);
            resultCutAll      = TruncateForPreview(tmpCutAll);
            resultCutForSearch= TruncateForPreview(tmpCutForSearch);
            resultCutHMMOnly  = TruncateForPreview(tmpCutHMMOnly);
            resultCutSmall    = TruncateForPreview(tmpCutSmall);
            tagResultPreview  = std::move(tagPreview);
            wordFreqPreview   = std::move(freqPreview);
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
        }

        std::string msg = std::string("[分析] 完成") + (stopwordFilter ? " (已过滤停用词)" : " (未过滤停用词)");
        AddNotification(msg, 2.5);
        isProcessing = false;
    }

    static void PerformAnalysis() {
        if (isProcessing) {
            AddNotification("[分析] 已有任务进行中，请稍后", 2.0);
            return;
        }
        if (!g_jieba || !g_textRankExtractor) {
            AddNotification("[分析] 引擎未初始化，请检查词典路径", 3.0);
            return;
        }
        if (fileContent.empty()) {
            AddNotification("[分析] 未加载文件或内容为空", 3.0);
            return;
        }

        std::string textCopy = fileContent;
        bool hmm = enableHMM;
        bool cutAll = enableCutAll;
        bool cutForSearch = enableCutForSearch;
        bool cutHMM = enableCutHMM;
        bool cutSmall = enableCutSmall;
        int smallLen = smallWordMaxLen;
        bool stopwordFilter = enableStopwordFilter;
        int freqMethod = freqSegMethod;
        auto* jieba = g_jieba.get();
        auto* textRank = g_textRankExtractor.get();
        auto stopwords = stopwordsSet;

        isProcessing = true;
        if (analysisThread.joinable()) analysisThread.join();
        analysisThread = std::thread([textCopy, hmm, cutAll, cutForSearch, cutHMM, cutSmall, smallLen,
                                      stopwordFilter, freqMethod, jieba, textRank, stopwords]() {
            AnalysisTask(textCopy, hmm, cutAll, cutForSearch, cutHMM, cutSmall, smallLen,
                         stopwordFilter, freqMethod, jieba, textRank, stopwords);
        });
        analysisThread.detach();
        AddNotification("[分析] 开始分析，请稍候...", 2.0);
    }

    static void SaveResultsToFiles() {
        if (isProcessing) {
            AddNotification("[分析] 分析进行中，请等待完成后再保存", 2.5);
            return;
        }
        std::lock_guard<std::mutex> lock(result_mutex);
        if (tagResultFull.empty() && wordFreqFull.empty()) {
            AddNotification("[分析] 没有可保存的结果，请先执行分析", 2.5);
            return;
        }

        std::error_code ec;
        if (!std::filesystem::create_directories(saveDir, ec)) {
            if (ec) {
                AddNotification("[分析] 无法创建目录: " + std::string(saveDir) + " 错误: " + ec.message(), 4.0);
                return;
            }
        }

        std::string basePath = std::string(saveDir) + "/" + std::string(savePrefix);
        // 1. 分词结果
        std::string segPath = basePath + "_segmentation.txt";
        std::ofstream segFile(segPath);
        if (!segFile.is_open()) {
            AddNotification("[分析] 无法创建分词结果文件: " + segPath, 3.0);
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

        // 2. 关键词
        std::string kwPath = basePath + "_keywords.txt";
        std::ofstream kwFile(kwPath);
        if (kwFile.is_open()) {
            kwFile << "========== 关键词提取结果 ==========\n\n";
            kwFile << "TF-IDF 关键词 (共 " << keywordResult.size() << " 个):\n";
            for (const auto& kw : keywordResult) kwFile << kw.word << "    " << kw.weight << "\n";
            kwFile << "\nTextRank 关键词 (共 " << textrankResult.size() << " 个):\n";
            for (const auto& kw : textrankResult) kwFile << kw.word << "    " << kw.weight << "\n";
            kwFile.close();
        }
        // 3. 词性 CSV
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
        // 4. 词频 CSV
        std::string freqCsv = basePath + "_freq.csv";
        std::ofstream csvFreq(freqCsv);
        if (csvFreq.is_open()) {
            csvFreq << "词语,频次\n";
            for (const auto& p : wordFreqFull) csvFreq << p.first << "," << p.second << "\n";
            csvFreq.close();
        }
        AddNotification("[分析] 结果已保存至: " + std::string(saveDir) + "/" + std::string(savePrefix) + "_*", 3.0);
    }

    static void ShowSegBlock(const std::string& title, const std::string& content, bool enabled) {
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
    }

    static void DrawUI() {
        // 左侧控制面板 (固定宽度)
        float leftWidth = 600.0f * ImGui::GetIO().FontGlobalScale;
        ImGui::BeginChild("TextAnalysisLeft", ImVec2(leftWidth, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));

        ImGui::Text("文件加载");
        ImGui::Separator();
        ImGui::InputText("路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg; cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseFileTA", "选择文本文件", ".txt,.cpp,.h,.hpp,.md,.csv", cfg);
        }
        ImGui::SameLine();
        if (ImGui::Button("加载")) {
            std::ifstream in(filePath);
            if (in) {
                std::stringstream ss; ss << in.rdbuf();
                fileContent = ss.str();
                fileContent = Trim(fileContent);
                fileLoaded = true;
                AddNotification("[分析] 文件加载成功，大小: " + std::to_string(fileContent.size()) + " 字节", 2.0);
            } else {
                fileContent.clear();
                fileLoaded = false;
                AddNotification("[分析] 无法打开文件: " + std::string(filePath), 2.5);
            }
        }
        if (fileLoaded) {
            std::string preview = fileContent.substr(0, 400);
            if (fileContent.size() > 400) preview += "...";
            ImGui::TextWrapped("预览: %s", preview.c_str());
        }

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
                    tagResultFull.clear(); wordFreqFull.clear();
                    tagResultPreview.clear(); wordFreqPreview.clear();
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
            ImGui::SetNextItemWidth(340 * ImGui::GetIO().FontGlobalScale);
            ImGui::SliderInt("最大词长", &smallWordMaxLen, 1, 8);
        }

        ImGui::Separator();
        ImGui::Text("词频统计基于");
        ImGui::Combo("##freqBase", &freqSegMethod, freqSegNames, 5);
        ImGui::Checkbox("停用词过滤 词频统计与词性标注", &enableStopwordFilter);

        ImGui::Spacing();
        if (isProcessing) {
            ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
        }
        if (ImGui::Button("开始完整分析", ImVec2(180, 0))) PerformAnalysis();
        ImGui::SameLine();
        if (ImGui::Button("保存结果 TXT + CSV", ImVec2(160, 0))) SaveResultsToFiles();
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

        // 右侧结果面板
        ImGui::SameLine();
        ImGui::BeginChild("TextAnalysisRight", ImVec2(0, 0), true);
        bool hasResult = false;
        {
            std::lock_guard<std::mutex> lock(result_mutex);
            hasResult = (!tagResultFull.empty() || !wordFreqFull.empty());
        }
        if (hasResult && g_jieba) {
            if (ImGui::BeginTabBar("ResultTabs")) {
                // 分词结果标签页
                if (ImGui::BeginTabItem("分词结果")) {
                    ImGui::BeginChild("SegResults", ImVec2(0, 0), false);
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 12));
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 8));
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
                    ImGui::Text("TF-IDF"); ImGui::Separator();
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
                    for (auto& kw : keywordResult) {
                        ImGui::PushID(&kw);
                        ImGui::Button(kw.word.c_str(), ImVec2(0, 0));
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("权重: %.4f", kw.weight);
                        ImGui::SameLine(); ImGui::TextDisabled("(%.4f)", kw.weight);
                        ImGui::PopID();
                    }
                    ImGui::PopStyleVar(); ImGui::EndChild();
                    ImGui::SameLine();
                    ImGui::BeginChild("TextrankCol", ImVec2(halfWidth, 0), true);
                    ImGui::Text("TextRank"); ImGui::Separator();
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
                    for (auto& kw : textrankResult) {
                        ImGui::PushID(&kw);
                        ImGui::Button(kw.word.c_str(), ImVec2(0, 0));
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("权重: %.4f", kw.weight);
                        ImGui::SameLine(); ImGui::TextDisabled("(%.4f)", kw.weight);
                        ImGui::PopID();
                    }
                    ImGui::PopStyleVar(); ImGui::EndChild();
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
                // 词性标注标签页
                if (ImGui::BeginTabItem("词性标注")) {
                    std::lock_guard<std::mutex> lock(result_mutex);
                    int total = (int)tagResultPreview.size();
                    if (total == 0 && !tagResultFull.empty()) {
                        ImGui::Text("注：因停用词过滤，当前预览条目为空，但完整结果已保存");
                    } else {
                        int pageCount = (total + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
                        if (pageCount == 0) pageCount = 1;
                        if (tagCurrentPage >= pageCount) tagCurrentPage = pageCount - 1;
                        if (tagCurrentPage < 0) tagCurrentPage = 0;
                        ImGui::Text("共 %d 条 (仅显示前 %zu 条)", total, PREVIEW_MAX_ITEMS);
                        ImGui::SameLine(250.0f * ImGui::GetIO().FontGlobalScale);
                        ImGui::Text("第 %d / %d 页", tagCurrentPage + 1, pageCount);
                        ImGui::SameLine();
                        if (ImGui::Button("上一页")) { if (tagCurrentPage > 0) tagCurrentPage--; }
                        ImGui::SameLine();
                        if (ImGui::Button("下一页")) { if (tagCurrentPage < pageCount - 1) tagCurrentPage++; }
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
                    if (total == 0 && !wordFreqFull.empty()) {
                        ImGui::Text("注：词频统计预览为空，但完整结果已保存");
                    } else {
                        int pageCount = (total + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
                        if (pageCount == 0) pageCount = 1;
                        if (freqCurrentPage >= pageCount) freqCurrentPage = pageCount - 1;
                        if (freqCurrentPage < 0) freqCurrentPage = 0;
                        ImGui::Text("共 %d 条 (仅显示前 %zu 条)", total, PREVIEW_MAX_ITEMS);
                        ImGui::SameLine(250.0f * ImGui::GetIO().FontGlobalScale);
                        ImGui::Text("第 %d / %d 页", freqCurrentPage + 1, pageCount);
                        ImGui::SameLine();
                        if (ImGui::Button("上页")) { if (freqCurrentPage > 0) freqCurrentPage--; }
                        ImGui::SameLine();
                        if (ImGui::Button("下页")) { if (freqCurrentPage < pageCount - 1) freqCurrentPage++; }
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
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "点击\"开始完整分析\"以查看结果 (预览限制前%zu条)", PREVIEW_MAX_ITEMS);
        } else if (!fileLoaded) {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "请先加载一个文本文件");
        }
        ImGui::EndChild();
    }
}

// ============================================================================
// 模块2: 词频可视化 (基于 ImPlot)
// ============================================================================
namespace WordChart {

    struct WordFreqRow {
        std::string word;
        int freq;
    };
    static std::vector<WordFreqRow> rows;          // 原始数据
    static std::vector<WordFreqRow> displayRows;   // 排序+TopK后的子集
    static std::string currentFilePath;
    static int loadLimit = 1000;
    static const int MAX_LOAD_LIMIT = 5000;
    static bool skipHeader = false;
    static bool dataLoaded = false;

    static int topK = 30;
    static const int MAX_TOP_K = 100;
    static int sortOrder = 0;   // 0:频数降序 1:升序 2:字母序
    static const char* sortNames[] = { "频数降序", "频数升序", "词字母顺序" };
    static int chartType = 0;   // 0:垂直 1:水平 2:饼图 3:折线
    static const char* chartNames[] = { "垂直柱状图", "水平柱状图", "饼图", "折线图" };
    static bool autoFit = true;

    static bool ParseCSVLine(const std::string& line, std::string& word, int& freq) {
        if (line.empty()) return false;
        std::vector<std::string> fields;
        std::stringstream ss(line);
        std::string field;
        bool inQuotes = false;
        for (char c : line) {
            if (c == '"') inQuotes = !inQuotes;
            else if (c == ',' && !inQuotes) {
                fields.push_back(Trim(field));
                field.clear();
            } else field.push_back(c);
        }
        fields.push_back(Trim(field));
        if (fields.size() != 2) return false;
        word = fields[0];
        if (word.empty()) return false;
        try { freq = std::stoi(fields[1]); } catch(...) { return false; }
        if (freq < 0) freq = 0;
        return true;
    }

    static bool LoadCSV(const std::string& path, int maxRows, bool headerSkip, std::vector<WordFreqRow>& outRows) {
        std::ifstream file(path);
        if (!file.is_open()) return false;
        outRows.clear();
        std::string line;
        if (headerSkip) std::getline(file, line);
        int loaded = 0;
        while (std::getline(file, line) && loaded < maxRows && loaded < MAX_LOAD_LIMIT) {
            if (line.empty()) continue;
            std::string word; int freq;
            if (ParseCSVLine(line, word, freq)) {
                outRows.push_back({word, freq});
                loaded++;
            }
        }
        file.close();
        AddNotification("[图表] 加载 " + std::to_string(loaded) + " 行数据", 2.0);
        return loaded > 0;
    }

    static void UpdateDisplayRows() {
        if (!dataLoaded || rows.empty()) { displayRows.clear(); return; }
        displayRows = rows;
        if (sortOrder == 0) {
            std::sort(displayRows.begin(), displayRows.end(),
                      [](const WordFreqRow& a, const WordFreqRow& b) { return a.freq > b.freq; });
        } else if (sortOrder == 1) {
            std::sort(displayRows.begin(), displayRows.end(),
                      [](const WordFreqRow& a, const WordFreqRow& b) { return a.freq < b.freq; });
        } else {
            std::sort(displayRows.begin(), displayRows.end(),
                      [](const WordFreqRow& a, const WordFreqRow& b) { return a.word < b.word; });
        }
        if ((int)displayRows.size() > topK) displayRows.resize(topK);
    }

    static void DrawVerticalBarChart() {
        if (displayRows.empty()) { ImGui::Text("没有数据"); return; }
        std::vector<double> xs(displayRows.size());
        std::vector<double> freqs;
        std::vector<std::string> labels;
        for (size_t i = 0; i < displayRows.size(); ++i) {
            xs[i] = (double)i;
            freqs.push_back((double)displayRows[i].freq);
            labels.push_back(displayRows[i].word);
        }
        if (ImPlot::BeginPlot("##BarChart", ImVec2(-1, -1), ImPlotFlags_CanvasOnly)) {
            ImPlot::SetupAxis(ImAxis_X1, "词语");
            ImPlot::SetupAxis(ImAxis_Y1, "频数");
            std::vector<const char*> charLabels;
            for (auto& l : labels) charLabels.push_back(l.c_str());
            ImPlot::SetupAxisTicks(ImAxis_X1, xs.data(), (int)xs.size(), charLabels.data());
            if (autoFit) {
                double maxFreq = *std::max_element(freqs.begin(), freqs.end());
                ImPlot::SetupAxisLimits(ImAxis_Y1, 0, maxFreq * 1.05, ImPlotCond_Always);
            }
            ImPlot::PlotBars("频数", xs.data(), freqs.data(), (int)freqs.size(), 0.8);
            ImPlot::EndPlot();
        }
    }

    static void DrawHorizontalBarChart() {
        if (displayRows.empty()) { ImGui::Text("没有数据"); return; }
        std::vector<double> ys(displayRows.size());
        std::vector<double> freqs;
        std::vector<std::string> labels;
        for (size_t i = 0; i < displayRows.size(); ++i) {
            ys[i] = (double)i;
            freqs.push_back((double)displayRows[i].freq);
            labels.push_back(displayRows[i].word);
        }
        if (ImPlot::BeginPlot("##HorizBarChart", ImVec2(-1, -1), ImPlotFlags_CanvasOnly)) {
            ImPlot::SetupAxis(ImAxis_X1, "频数");
            ImPlot::SetupAxis(ImAxis_Y1, "词语");
            std::vector<const char*> charLabels;
            for (auto& l : labels) charLabels.push_back(l.c_str());
            ImPlot::SetupAxisTicks(ImAxis_Y1, ys.data(), (int)ys.size(), charLabels.data());
            if (autoFit) {
                double maxFreq = *std::max_element(freqs.begin(), freqs.end());
                ImPlot::SetupAxisLimits(ImAxis_X1, 0, maxFreq * 1.05, ImPlotCond_Always);
            }
            // 关键修复: 使用 ImPlotSpec 传递水平标志
            ImPlot::PlotBars("频数", freqs.data(), ys.data(), (int)freqs.size(), 0.8,
                             {ImPlotProp_Flags, ImPlotBarsFlags_Horizontal});
            ImPlot::EndPlot();
        }
    }

    static void DrawPieChart() {
        if (displayRows.empty()) { ImGui::Text("没有数据"); return; }
        std::vector<const char*> labels;
        std::vector<double> values;
        double total = 0;
        for (auto& row : displayRows) {
            labels.push_back(row.word.c_str());
            values.push_back((double)row.freq);
            total += row.freq;
        }
        if (total <= 0) { ImGui::Text("频数总和为0"); return; }
        if (ImPlot::BeginPlot("##PieChart", ImVec2(-1, -1), ImPlotFlags_CanvasOnly)) {
            ImPlot::SetupAxis(ImAxis_X1, nullptr, ImPlotAxisFlags_NoDecorations);
            ImPlot::SetupAxis(ImAxis_Y1, nullptr, ImPlotAxisFlags_NoDecorations);
            ImPlot::SetupAxisLimits(ImAxis_X1, -1.2, 1.2, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, -1.2, 1.2, ImPlotCond_Always);
            ImPlot::PlotPieChart(labels.data(), values.data(), (int)values.size(), 0.0, 0.0, 0.9, "%.0f", 90.0);
            ImPlot::EndPlot();
        }
    }

    static void DrawLineChart() {
        if (displayRows.empty()) { ImGui::Text("没有数据"); return; }
        std::vector<double> xs(displayRows.size());
        std::vector<double> freqs;
        std::vector<std::string> labels;
        for (size_t i = 0; i < displayRows.size(); ++i) {
            xs[i] = (double)i;
            freqs.push_back((double)displayRows[i].freq);
            labels.push_back(displayRows[i].word);
        }
        if (ImPlot::BeginPlot("##LineChart", ImVec2(-1, -1), ImPlotFlags_CanvasOnly)) {
            ImPlot::SetupAxis(ImAxis_X1, "词语");
            ImPlot::SetupAxis(ImAxis_Y1, "频数");
            std::vector<const char*> charLabels;
            for (auto& l : labels) charLabels.push_back(l.c_str());
            ImPlot::SetupAxisTicks(ImAxis_X1, xs.data(), (int)xs.size(), charLabels.data());
            if (autoFit) {
                double maxFreq = *std::max_element(freqs.begin(), freqs.end());
                ImPlot::SetupAxisLimits(ImAxis_Y1, 0, maxFreq * 1.05, ImPlotCond_Always);
            }
            ImPlot::PlotLine("频数", xs.data(), freqs.data(), (int)freqs.size());
            // 散点图也使用 ImPlotSpec 设置标记
            ImPlotSpec scatterSpec;
            scatterSpec.Marker = ImPlotMarker_Circle;
            scatterSpec.MarkerSize = 4.0f;
            scatterSpec.LineWeight = 0.0f;
            ImPlot::PlotScatter("频数", xs.data(), freqs.data(), (int)freqs.size(), scatterSpec);
            ImPlot::EndPlot();
        }
    }

    static void DrawUI() {
        float leftWidth = 520.0f * ImGui::GetIO().FontGlobalScale;
        ImGui::BeginChild("WordChartLeft", ImVec2(leftWidth, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));

        static char filePath[256] = "";
        ImGui::Text("文件加载"); ImGui::Separator();
        ImGui::InputText("CSV 路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg; cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseCSVChart", "选择词频 CSV 文件", ".csv", cfg);
        }
        ImGui::SetNextItemWidth(180);
        ImGui::InputInt("读取前 N 行", &loadLimit, 100, 500);
        if (loadLimit < 1) loadLimit = 1;
        if (loadLimit > MAX_LOAD_LIMIT) loadLimit = MAX_LOAD_LIMIT;
        ImGui::SameLine(); ImGui::TextDisabled("(最大%d)", MAX_LOAD_LIMIT);
        ImGui::Checkbox("跳过首行标题", &skipHeader);
        ImGui::SameLine();
        if (ImGui::Button("加载文件")) {
            if (strlen(filePath) > 0) {
                if (LoadCSV(filePath, loadLimit, skipHeader, rows)) {
                    dataLoaded = true;
                    UpdateDisplayRows();
                } else {
                    AddNotification("[图表] 加载失败", 2.0);
                    dataLoaded = false;
                }
            } else AddNotification("[图表] 请先选择文件", 2.0);
        }
        if (dataLoaded) ImGui::TextColored(ImVec4(0.2f,0.6f,0.2f,1.0f), "已加载: %zu 行", rows.size());

        ImGui::Spacing();
        ImGui::Text("图表配置"); ImGui::Separator();
        ImGui::Combo("图表类型", &chartType, chartNames, IM_ARRAYSIZE(chartNames));
        ImGui::Combo("排序方式", &sortOrder, sortNames, IM_ARRAYSIZE(sortNames));
        ImGui::SliderInt("显示 TopK 词", &topK, 1, MAX_TOP_K);
        ImGui::Checkbox("自动调整坐标轴", &autoFit);
        if (ImGui::Button("应用并刷新图表", ImVec2(180,0))) {
            if (dataLoaded) UpdateDisplayRows();
            else AddNotification("[图表] 请先加载数据", 1.5);
        }

        ImGui::PopStyleVar();
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("WordChartRight", ImVec2(0,0), true);
        if (dataLoaded && !rows.empty()) {
            switch (chartType) {
                case 0: DrawVerticalBarChart(); break;
                case 1: DrawHorizontalBarChart(); break;
                case 2: DrawPieChart(); break;
                case 3: DrawLineChart(); break;
                default: DrawVerticalBarChart();
            }
        } else if (dataLoaded && rows.empty()) {
            ImGui::TextColored(ImVec4(0.8f,0.4f,0.2f,1.0f), "数据为空，请重新加载");
        } else {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "请加载词频 CSV 文件");
        }
        ImGui::EndChild();
    }
}

// ============================================================================
// 模块3: CSV 编辑器 (合并、清洗、编辑)
// ============================================================================
namespace CSVEditor {

    struct WordFreqRow {
        std::string word;
        int freq;
    };
    static std::vector<WordFreqRow> rows;
    static std::string currentFilePath;
    static int loadLimit = 1000;
    static const int MAX_LOAD_LIMIT = 5000;
    static bool skipHeader = false;
    static bool dataLoaded = false;

    static int sortColumn = -1;
    static bool sortAscending = true;
    static int selectedRow = -1;
    static bool needUpdateSelection = false;

    static std::string mergeTargetWord;
    static std::string mergeSourceWord;
    static int mergeTargetIdx = 0;
    static int mergeSourceIdx = 1;

    static char saveFileName[256] = "merged_result.csv";
    static char saveDir[256] = "./";

    static bool ParseCSVLineStrict(const std::string& line, std::string& word, int& freq) {
        if (line.empty()) return false;
        std::vector<std::string> fields;
        std::stringstream ss(line);
        std::string field;
        bool inQuotes = false;
        for (char c : line) {
            if (c == '"') inQuotes = !inQuotes;
            else if (c == ',' && !inQuotes) {
                fields.push_back(Trim(field));
                field.clear();
            } else field.push_back(c);
        }
        fields.push_back(Trim(field));
        if (fields.size() != 2) return false;
        word = fields[0];
        if (word.empty()) return false;
        try { freq = std::stoi(fields[1]); } catch(...) { return false; }
        if (freq < 0) freq = 0;
        return true;
    }

    static bool LoadCSV(const std::string& path, int maxRows, bool headerSkip, std::vector<WordFreqRow>& outRows) {
        std::ifstream file(path);
        if (!file.is_open()) return false;
        outRows.clear();
        std::string line;
        if (headerSkip) std::getline(file, line);
        int loaded = 0, skipped = 0;
        while (std::getline(file, line) && loaded < maxRows && loaded < MAX_LOAD_LIMIT) {
            if (line.empty()) continue;
            std::string word; int freq;
            if (ParseCSVLineStrict(line, word, freq)) {
                outRows.push_back({word, freq});
                loaded++;
            } else skipped++;
        }
        file.close();
        AddNotification("[编辑] 加载 " + std::to_string(loaded) + " 行，跳过 " + std::to_string(skipped) + " 行", 2.5);
        return loaded > 0;
    }

    static bool SaveCSV(const std::string& path, const std::vector<WordFreqRow>& data) {
        std::ofstream file(path);
        if (!file.is_open()) return false;
        for (auto& row : data) file << row.word << "," << row.freq << "\n";
        return true;
    }

    static void DeleteEmptyRowsExtended() {
        auto it = rows.begin();
        int removed = 0;
        while (it != rows.end()) {
            if (IsInvisibleOnly(it->word)) {
                it = rows.erase(it);
                removed++;
            } else ++it;
        }
        AddNotification("[编辑] 删除 " + std::to_string(removed) + " 个空行", 2.0);
        needUpdateSelection = true;
    }

    static void CleanAllInvisibleChars() {
        int cleaned = 0, removed = 0;
        for (auto it = rows.begin(); it != rows.end(); ) {
            std::string cleanedWord = RemoveAllInvisibleChars(it->word);
            if (cleanedWord.empty()) {
                it = rows.erase(it);
                removed++;
            } else {
                if (cleanedWord != it->word) cleaned++;
                it->word = cleanedWord;
                ++it;
            }
        }
        AddNotification("[编辑] 清理 " + std::to_string(cleaned) + " 个词，删除 " + std::to_string(removed) + " 行", 2.5);
        needUpdateSelection = true;
    }

    static void MergeDuplicateWords() {
        std::unordered_map<std::string, int> freqMap;
        for (auto& row : rows) freqMap[row.word] += row.freq;
        rows.clear();
        for (auto& p : freqMap) rows.push_back({p.first, p.second});
        std::sort(rows.begin(), rows.end(), [](const WordFreqRow& a, const WordFreqRow& b) {
            if (a.freq != b.freq) return a.freq > b.freq;
            return a.word < b.word;
        });
        AddNotification("[编辑] 合并重复词完成，当前共 " + std::to_string(rows.size()) + " 行", 2.5);
        needUpdateSelection = true;
    }

    static void MergeWordToAnother(const std::string& targetWord, const std::string& sourceWord) {
        if (targetWord.empty() || sourceWord.empty() || targetWord == sourceWord) {
            AddNotification("[编辑] 无效的合并词", 2.0); return;
        }
        int targetIdx = -1, sourceIdx = -1;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].word == targetWord) targetIdx = (int)i;
            if (rows[i].word == sourceWord) sourceIdx = (int)i;
        }
        if (targetIdx == -1 || sourceIdx == -1) {
            AddNotification("[编辑] 未找到目标词或源词", 2.0); return;
        }
        rows[targetIdx].freq += rows[sourceIdx].freq;
        rows.erase(rows.begin() + sourceIdx);
        AddNotification("[编辑] 已将 '" + sourceWord + "' 合并到 '" + targetWord + "'", 2.5);
        needUpdateSelection = true;
    }

    static void DeleteSelectedRow() {
        if (selectedRow >= 0 && selectedRow < (int)rows.size()) {
            rows.erase(rows.begin() + selectedRow);
            selectedRow = -1;
            needUpdateSelection = true;
            AddNotification("[编辑] 已删除选中行", 2.0);
        }
    }

    static void AddNewRow() {
        rows.push_back({"新词", 0});
        needUpdateSelection = true;
        AddNotification("[编辑] 已添加新行", 2.0);
    }

    static void SortRows() {
        if (sortColumn >= 0 && !rows.empty()) {
            std::sort(rows.begin(), rows.end(), [&](const WordFreqRow& a, const WordFreqRow& b) {
                if (sortColumn == 0) {
                    return sortAscending ? a.word < b.word : a.word > b.word;
                } else {
                    if (a.freq != b.freq) return sortAscending ? a.freq < b.freq : a.freq > b.freq;
                    return a.word < b.word;
                }
            });
        }
    }

    static void SyncMergeDropdownIndices() {
        if (rows.empty()) return;
        bool foundTarget = false, foundSource = false;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].word == mergeTargetWord) { mergeTargetIdx = (int)i; foundTarget = true; }
            if (rows[i].word == mergeSourceWord) { mergeSourceIdx = (int)i; foundSource = true; }
        }
        if (!foundTarget) { mergeTargetIdx = 0; mergeTargetWord = rows[0].word; }
        if (!foundSource) { mergeSourceIdx = std::min(1, (int)rows.size()-1); mergeSourceWord = rows[mergeSourceIdx].word; }
    }

    static void DrawUI() {
        float leftWidth = 520.0f * ImGui::GetIO().FontGlobalScale;
        ImGui::BeginChild("CSVEditorLeft", ImVec2(leftWidth, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10,12));

        static char filePath[256] = "";
        ImGui::Text("文件加载与截取"); ImGui::Separator();
        ImGui::InputText("CSV 路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg; cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseCSVEdit", "选择词频 CSV 文件", ".csv", cfg);
        }
        ImGui::SetNextItemWidth(180);
        ImGui::InputInt("读取前 N 行##limit", &loadLimit, 100, 500);
        if (loadLimit < 1) loadLimit = 1;
        if (loadLimit > MAX_LOAD_LIMIT) loadLimit = MAX_LOAD_LIMIT;
        ImGui::SameLine(); ImGui::TextDisabled("(最大 %d)", MAX_LOAD_LIMIT);
        ImGui::Checkbox("跳过首行标题", &skipHeader);
        ImGui::SameLine();
        if (ImGui::Button("加载文件")) {
            if (strlen(filePath) > 0) {
                if (LoadCSV(filePath, loadLimit, skipHeader, rows)) {
                    dataLoaded = true;
                    selectedRow = -1;
                    needUpdateSelection = false;
                    if (!rows.empty()) {
                        mergeTargetIdx = 0;
                        mergeSourceIdx = (int)rows.size() > 1 ? 1 : 0;
                        mergeTargetWord = rows[mergeTargetIdx].word;
                        mergeSourceWord = rows[mergeSourceIdx].word;
                    }
                    SortRows();
                } else { AddNotification("[编辑] 加载失败", 3.0); dataLoaded = false; rows.clear(); }
            } else AddNotification("[编辑] 请先选择文件", 2.0);
        }
        if (dataLoaded) ImGui::TextColored(ImVec4(0.2f,0.6f,0.2f,1.0f), "已加载: %zu 行", rows.size());

        ImGui::Spacing();
        ImGui::Text("数据清洗与合并"); ImGui::Separator();
        if (ImGui::Button("删除空行/全不可见字符行", ImVec2(220,0))) { if (dataLoaded) DeleteEmptyRowsExtended(); else AddNotification("[编辑] 请先加载数据",1.5); }
        if (ImGui::Button("深度清除词中不可见字符", ImVec2(220,0))) { if (dataLoaded) CleanAllInvisibleChars(); else AddNotification("[编辑] 请先加载数据",1.5); }
        if (ImGui::Button("合并完全相同的词", ImVec2(220,0))) { if (dataLoaded) MergeDuplicateWords(); else AddNotification("[编辑] 请先加载数据",1.5); }

        ImGui::Spacing();
        ImGui::Text("手动合并两个不同的词"); ImGui::Separator();
        if (dataLoaded && !rows.empty()) {
            std::vector<const char*> wordItems;
            std::vector<std::string> wordStrings;
            for (auto& row : rows) wordStrings.push_back(row.word + " (" + std::to_string(row.freq) + ")");
            for (auto& s : wordStrings) wordItems.push_back(s.c_str());
            SyncMergeDropdownIndices();
            ImGui::SetNextItemWidth(260);
            if (ImGui::Combo("目标词", &mergeTargetIdx, wordItems.data(), (int)wordItems.size())) {
                if (mergeTargetIdx >= 0 && mergeTargetIdx < (int)rows.size()) mergeTargetWord = rows[mergeTargetIdx].word;
            }
            ImGui::SetNextItemWidth(260);
            if (ImGui::Combo("源词", &mergeSourceIdx, wordItems.data(), (int)wordItems.size())) {
                if (mergeSourceIdx >= 0 && mergeSourceIdx < (int)rows.size()) mergeSourceWord = rows[mergeSourceIdx].word;
            }
            if (ImGui::Button("执行合并 (源词到目标词)", ImVec2(260,0))) {
                MergeWordToAnother(mergeTargetWord, mergeSourceWord);
                SyncMergeDropdownIndices();
            }
        } else ImGui::TextDisabled("无数据，请先加载文件");

        ImGui::Spacing();
        ImGui::Text("行操作与保存"); ImGui::Separator();
        if (ImGui::Button("删除选中的行", ImVec2(180,0))) { if (dataLoaded) DeleteSelectedRow(); else AddNotification("[编辑] 请先加载数据",1.5); }
        ImGui::SameLine();
        if (ImGui::Button("添加新行", ImVec2(120,0))) { if (dataLoaded) AddNewRow(); else AddNotification("[编辑] 请先加载数据",1.5); }
        ImGui::Spacing();
        ImGui::InputText("保存文件名", saveFileName, sizeof(saveFileName));
        ImGui::InputText("保存目录", saveDir, sizeof(saveDir));
        if (ImGui::Button("保存到CSV文件", ImVec2(180,0))) {
            if (dataLoaded && !rows.empty()) {
                std::string fullPath = std::string(saveDir) + "/" + std::string(saveFileName);
                if (SaveCSV(fullPath, rows)) AddNotification("[编辑] 保存成功: " + fullPath, 2.5);
                else AddNotification("[编辑] 保存失败", 3.0);
            } else AddNotification("[编辑] 没有数据可保存", 2.0);
        }

        ImGui::PopStyleVar();
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("CSVEditorRight", ImVec2(0,0), true);
        if (dataLoaded && !rows.empty()) {
            SortRows();
            if (needUpdateSelection) {
                if (selectedRow >= (int)rows.size()) selectedRow = -1;
                needUpdateSelection = false;
                SyncMergeDropdownIndices();
            }
            if (ImGui::BeginTable("WordFreqTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                   ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
                                   ImGuiTableFlags_Hideable | ImGuiTableFlags_Sortable)) {
                ImGui::TableSetupColumn("词", ImGuiTableColumnFlags_WidthStretch, 0.35f);
                ImGui::TableSetupColumn("频数", ImGuiTableColumnFlags_WidthFixed, 0.2f);
                ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, 0.2f);
                ImGui::TableHeadersRow();
                if (ImGuiTableSortSpecs* sorts = ImGui::TableGetSortSpecs()) {
                    if (sorts->SpecsDirty && sorts->SpecsCount > 0) {
                        sortColumn = sorts->Specs[0].ColumnIndex;
                        if (sortColumn == 2) sortColumn = -1;
                        else sortAscending = sorts->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
                        sorts->SpecsDirty = false;
                    }
                }
                for (int idx = 0; idx < (int)rows.size(); ++idx) {
                    ImGui::TableNextRow();
                    if (idx == selectedRow) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(200,230,255,200));
                    ImGui::TableSetColumnIndex(0);
                    char wordBuf[256]; strncpy(wordBuf, rows[idx].word.c_str(), sizeof(wordBuf)-1);
                    wordBuf[sizeof(wordBuf)-1] = 0;
                    ImGui::PushID(idx);
                    if (ImGui::InputText("##word", wordBuf, sizeof(wordBuf))) rows[idx].word = wordBuf;
                    ImGui::PopID();
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushID(idx+10000);
                    int freqVal = rows[idx].freq;
                    if (ImGui::InputInt("##freq", &freqVal, 1, 10)) { if (freqVal < 0) freqVal = 0; rows[idx].freq = freqVal; }
                    ImGui::PopID();
                    ImGui::TableSetColumnIndex(2);
                    ImGui::PushID(idx+20000);
                    if (ImGui::Button("选中", ImVec2(50,0))) selectedRow = idx;
                    ImGui::SameLine();
                    if (ImGui::Button("目标", ImVec2(50,0))) { mergeTargetWord = rows[idx].word; SyncMergeDropdownIndices(); AddNotification("[编辑] 目标词已设",1.5); }
                    ImGui::SameLine();
                    if (ImGui::Button("源", ImVec2(50,0))) { mergeSourceWord = rows[idx].word; SyncMergeDropdownIndices(); AddNotification("[编辑] 源词已设",1.5); }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::TextColored(ImVec4(0.4f,0.4f,0.4f,1.0f), "提示：点击「选中」确定删除对象；点击「目标」/「源」快速指定合并词。");
        } else if (dataLoaded && rows.empty()) {
            ImGui::TextColored(ImVec4(0.8f,0.4f,0.2f,1.0f), "数据为空，请重新加载或添加新行");
        } else {
            ImGui::TextColored(ImVec4(0.5f,0.5f,0.5f,1.0f), "请加载 CSV 文件");
        }
        ImGui::EndChild();
    }
}

// ============================================================================
// 主程序入口
// ============================================================================
int main(int, char**) {
    glfwSetErrorCallback([](int error, const char* desc) { fprintf(stderr, "GLFW Error %d: %s\n", error, desc); });
    if (!glfwInit()) return 1;

    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    float xscale, yscale;
    glfwGetMonitorContentScale(monitor, &xscale, &yscale);
    float scale = xscale;
    int windowW = static_cast<int>(1400 * scale);
    int windowH = static_cast<int>(900 * scale);

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(windowW, windowH, "中文文本分析工具箱", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    SetupStyle();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    float fontSize = 22.0f * scale;
    LoadChineseFont(io, fontSize);

    // 初始化文本分析引擎
    TextAnalysis::RebuildEngines();

    static int currentTab = 0;  // 0:文本分析 1:词频图表 2:CSV编辑器
    const char* tabNames[] = { "文本分析", "词频可视化", "CSV编辑器" };

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        UpdateNotifications();
        DrawNotifications();

        // 主窗口全屏
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::Begin("MainWindow", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar(2);

        // 顶部 Tab 栏
        if (ImGui::BeginTabBar("MainTabBar", ImGuiTabBarFlags_None)) {
            for (int i = 0; i < 3; ++i) {
                if (ImGui::BeginTabItem(tabNames[i])) {
                    currentTab = i;
                    ImGui::EndTabItem();
                }
            }
            ImGui::EndTabBar();
        }

        // 根据选中的 Tab 绘制对应模块的 UI
        if (currentTab == 0) TextAnalysis::DrawUI();
        else if (currentTab == 1) WordChart::DrawUI();
        else if (currentTab == 2) CSVEditor::DrawUI();

        ImGui::End();

        // 处理各个模块的文件对话框 (避免重复处理)
        if (ImGuiFileDialog::Instance()->Display("ChooseFileTA")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                strncpy(TextAnalysis::filePath, sel.c_str(), sizeof(TextAnalysis::filePath)-1);
                std::ifstream in(TextAnalysis::filePath);
                if (in) {
                    std::stringstream ss; ss << in.rdbuf();
                    TextAnalysis::fileContent = ss.str();
                    TextAnalysis::fileContent = Trim(TextAnalysis::fileContent);
                    TextAnalysis::fileLoaded = true;
                    AddNotification("[分析] 文件加载成功", 1.5);
                } else {
                    TextAnalysis::fileContent.clear();
                    TextAnalysis::fileLoaded = false;
                    AddNotification("[分析] 加载失败", 1.5);
                }
            }
            ImGuiFileDialog::Instance()->Close();
        }
        if (ImGuiFileDialog::Instance()->Display("ChooseCSVChart")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                if (WordChart::LoadCSV(sel, WordChart::loadLimit, WordChart::skipHeader, WordChart::rows)) {
                    WordChart::dataLoaded = true;
                    WordChart::UpdateDisplayRows();
                    AddNotification("[图表] 文件加载成功", 1.5);
                } else { AddNotification("[图表] 加载失败", 1.5); WordChart::dataLoaded = false; WordChart::rows.clear(); }
            }
            ImGuiFileDialog::Instance()->Close();
        }
        if (ImGuiFileDialog::Instance()->Display("ChooseCSVEdit")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                if (CSVEditor::LoadCSV(sel, CSVEditor::loadLimit, CSVEditor::skipHeader, CSVEditor::rows)) {
                    CSVEditor::dataLoaded = true;
                    CSVEditor::selectedRow = -1;
                    CSVEditor::needUpdateSelection = false;
                    if (!CSVEditor::rows.empty()) {
                        CSVEditor::mergeTargetIdx = 0;
                        CSVEditor::mergeSourceIdx = (int)CSVEditor::rows.size() > 1 ? 1 : 0;
                        CSVEditor::mergeTargetWord = CSVEditor::rows[CSVEditor::mergeTargetIdx].word;
                        CSVEditor::mergeSourceWord = CSVEditor::rows[CSVEditor::mergeSourceIdx].word;
                    }
                    CSVEditor::SortRows();
                    AddNotification("[编辑] 文件加载成功", 1.5);
                } else {
                    AddNotification("[编辑] 加载失败", 1.5);
                    CSVEditor::dataLoaded = false;
                    CSVEditor::rows.clear();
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

    // 等待文本分析线程结束
    if (TextAnalysis::analysisThread.joinable()) TextAnalysis::analysisThread.join();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
