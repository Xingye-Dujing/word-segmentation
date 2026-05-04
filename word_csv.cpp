#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"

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

/* 通知系统 */
struct Notification {
    std::string message;
    double startTime;
    double duration;
    float alpha;
};
static std::vector<Notification> notifications;
static std::mutex notifications_mutex;

static double GetCurrentTime() {
    return glfwGetTime();
}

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
    double now = GetCurrentTime();
    for (auto it = notifications.begin(); it != notifications.end(); ) {
        double elapsed = now - it->startTime;
        if (elapsed >= it->duration) {
            it = notifications.erase(it);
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
    std::lock_guard<std::mutex> lock(notifications_mutex);
    if (notifications.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    float paddingX = 20.0f;
    float paddingY = 12.0f;
    float margin = 15.0f;
    float maxWidth = 500.0f;          // 固定窗口最大宽度
    float wrapWidth = maxWidth - 2 * paddingX;   // 文本换行宽度

    float cumulativeHeight = 0.0f;
    for (auto it = notifications.rbegin(); it != notifications.rend(); ++it) {
        // 计算在固定宽度下换行后的文本尺寸
        ImVec2 textSize = ImGui::CalcTextSize(it->message.c_str(), nullptr, false, wrapWidth);
        float windowWidth = maxWidth;
        float windowHeight = textSize.y + 2 * paddingY;

        // 定位窗口：从右下角向上叠加
        ImVec2 windowPos = ImVec2(io.DisplaySize.x - windowWidth - margin,
                                  io.DisplaySize.y - margin - cumulativeHeight - windowHeight);
        ImGui::SetNextWindowPos(windowPos);
        ImGui::SetNextWindowSize(ImVec2(windowWidth, windowHeight));

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, it->alpha);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(1.0f, 0.97f, 0.85f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.3f, 0.3f, 1.0f));

        // 创建窗口，不显示标题栏、不可调整大小等
        ImGui::Begin(("##notif_" + std::to_string(std::distance(notifications.rbegin(), it))).c_str(),
                     nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);

        // 内边距：手动设置光标位置留出 padding
        ImGui::SetCursorPosX(paddingX);
        ImGui::SetCursorPosY(paddingY);
        // 自动换行输出文本
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapWidth);
        ImGui::TextUnformatted(it->message.c_str());
        ImGui::PopTextWrapPos();

        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);

        cumulativeHeight += windowHeight + 10.0f;   // 10px为通知之间间距
    }
}

/* 词频数据结构 */
struct WordFreqRow {
    std::string word;
    int freq;
};

static std::vector<WordFreqRow> rows;               // 当前表格数据
static std::string currentFilePath;                 // 当前加载的文件路径
static int loadLimit = 1000;                        // 用户指定的读取行数
static const int MAX_LOAD_LIMIT = 5000;             // 硬性最大行数限制
static bool skipHeader = false;                     // 是否跳过第一行标题
static bool dataLoaded = false;                     // 是否已加载数据

// 排序状态
static int sortColumn = -1;
static bool sortAscending = true;

// 选中行索引（用于删除等操作）
static int selectedRow = -1;
static bool needUpdateSelection = false;            // 数据变化后清除选中状态

// 合并操作的两个词（使用字符串，通过下拉框选择，同时维护下拉索引以便同步GUI）
static std::string mergeTargetWord;
static std::string mergeSourceWord;
static int mergeTargetIdx = 0;   // 用于左侧 Combo 显示
static int mergeSourceIdx = 1;   // 用于左侧 Combo 显示

// 保存目录与文件名
static char saveFileName[256] = "merged_result.csv";
static char saveDir[256] = "./";

/* 辅助函数 */
static std::string Trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\n\r\f\v");
    return str.substr(first, last - first + 1);
}

// 移除所有控制字符、空白字符（包括空格、制表、换行等）
static std::string RemoveAllInvisibleChars(const std::string& str) {
    std::string result;
    for (unsigned char c : str) {
        // 保留可打印字符（ASCII 32-126）以及扩展 ASCII（>=128，如中文）
        if (c >= 32 && c != 127) {
            result.push_back(c);
        }
    }
    return result;
}

// 检查字符串是否只包含不可见字符（用于判断空行）
static bool IsInvisibleOnly(const std::string& str) {
    for (unsigned char c : str) {
        if (c >= 32 && c != 127) return false;
    }
    return true;
}

// CSV 行解析：严格检查字段数必须为 2，且第二字段为有效整数
static bool ParseCSVLineStrict(const std::string& line, std::string& word, int& freq) {
    if (line.empty()) return false;
    
    std::vector<std::string> fields;
    std::stringstream ss(line);
    std::string field;
    bool inQuotes = false;
    for (char c : line) {
        if (c == '"') {
            inQuotes = !inQuotes;
        } else if (c == ',' && !inQuotes) {
            fields.push_back(Trim(field));
            field.clear();
        } else {
            field.push_back(c);
        }
    }
    fields.push_back(Trim(field));
    
    if (fields.size() != 2) return false;
    
    word = fields[0];
    if (word.empty()) return false;
    
    std::string freqStr = fields[1];
    if (freqStr.empty()) return false;
    
    try {
        freq = std::stoi(freqStr);
    } catch (...) {
        return false;
    }
    if (freq < 0) freq = 0;
    
    return true;
}

// 加载 CSV 文件
static bool LoadCSV(const std::string& path, int maxRows, bool headerSkip, std::vector<WordFreqRow>& outRows) {
    std::ifstream file(path);
    if (!file.is_open()) return false;

    outRows.clear();
    std::string line;
    int lineNum = 0;
    int loadedCount = 0;
    int skippedCount = 0;
    std::string firstSkippedLine;
    bool firstSkippedRecorded = false;

    if (headerSkip) {
        if (!std::getline(file, line)) {
            file.close();
            return false;
        }
        lineNum++;
    }

    while (std::getline(file, line) && loadedCount < maxRows && loadedCount < MAX_LOAD_LIMIT) {
        lineNum++;
        if (line.empty()) continue;
        
        std::string word;
        int freq = 0;
        if (ParseCSVLineStrict(line, word, freq)) {
            outRows.push_back({word, freq});
            loadedCount++;
        } else {
            skippedCount++;
            if (!firstSkippedRecorded) {
                firstSkippedLine = line.substr(0, 80) + (line.length() > 80 ? "..." : "");
                firstSkippedRecorded = true;
            }
        }
    }
    file.close();
    
    if (skippedCount > 0) {
        std::string msg = "加载完成：共加载 " + std::to_string(loadedCount) + " 行，跳过 " +
                          std::to_string(skippedCount) + " 行（格式错误或字段数不为2）";
        if (!firstSkippedLine.empty()) {
            msg += "，例如：" + firstSkippedLine;
        }
        AddNotification(msg, 4.0);
    } else {
        AddNotification("成功加载 " + std::to_string(loadedCount) + " 行", 2.5);
    }
    
    return loadedCount > 0;
}

// 保存 CSV 文件
static bool SaveCSV(const std::string& path, const std::vector<WordFreqRow>& data) {
    std::ofstream file(path);
    if (!file.is_open()) return false;
    for (const auto& row : data) {
        file << row.word << "," << row.freq << "\n";
    }
    file.close();
    return true;
}

// 删除完全由不可见字符组成的行
static void DeleteEmptyRowsExtended() {
    auto it = rows.begin();
    int removed = 0;
    while (it != rows.end()) {
        if (IsInvisibleOnly(it->word)) {
            it = rows.erase(it);
            removed++;
        } else {
            ++it;
        }
    }
    if (removed > 0) {
        AddNotification("已删除 " + std::to_string(removed) + " 个空行或全不可见字符行", 2.0);
        needUpdateSelection = true;
    } else {
        AddNotification("没有检测到空行或全不可见字符行", 1.5);
    }
}

// 深度清洗所有词中的不可见字符，清洗后如果词为空则删除该行
static void CleanAllInvisibleChars() {
    int removedCount = 0;
    int cleanedCount = 0;
    for (auto it = rows.begin(); it != rows.end(); ) {
        std::string cleaned = RemoveAllInvisibleChars(it->word);
        if (cleaned.empty()) {
            it = rows.erase(it);
            removedCount++;
        } else {
            if (cleaned != it->word) {
                it->word = cleaned;
                cleanedCount++;
            }
            ++it;
        }
    }
    
    if (removedCount > 0 || cleanedCount > 0) {
        std::string msg = "深度清洗完成：清理了 " + std::to_string(cleanedCount) + 
                          " 个词的不可见字符，删除了 " + std::to_string(removedCount) + " 个变为空的行。";
        AddNotification(msg, 3.0);
        needUpdateSelection = true;
    } else {
        AddNotification("没有发现需要清洗的不可见字符", 1.5);
    }
}

// 合并相同词的行（合并频数）
static void MergeDuplicateWords() {
    std::unordered_map<std::string, int> freqMap;
    for (const auto& row : rows) {
        freqMap[row.word] += row.freq;
    }
    size_t oldSize = rows.size();
    rows.clear();
    for (const auto& pair : freqMap) {
        rows.push_back({pair.first, pair.second});
    }
    // 按频数降序，频数相同时按词字母序
    std::sort(rows.begin(), rows.end(), [](const WordFreqRow& a, const WordFreqRow& b) {
        if (a.freq != b.freq) return a.freq > b.freq;
        return a.word < b.word;
    });
    size_t mergedCount = oldSize - rows.size();
    AddNotification("合并重复词完成，合并 " + std::to_string(mergedCount) + " 行，当前共 " + std::to_string(rows.size()) + " 行", 2.5);
    needUpdateSelection = true;
}

// 合并两个词：将源词的频数加到目标词，然后删除源词
static void MergeWordToAnother(const std::string& targetWord, const std::string& sourceWord) {
    if (targetWord.empty() || sourceWord.empty()) {
        AddNotification("请选择有效的目标词和源词", 2.0);
        return;
    }
    if (targetWord == sourceWord) {
        AddNotification("不能将词合并到自身", 2.0);
        return;
    }

    int targetIdx = -1, sourceIdx = -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].word == targetWord) targetIdx = static_cast<int>(i);
        if (rows[i].word == sourceWord) sourceIdx = static_cast<int>(i);
    }
    if (targetIdx == -1) {
        AddNotification("目标词 '" + targetWord + "' 不存在", 2.0);
        return;
    }
    if (sourceIdx == -1) {
        AddNotification("源词 '" + sourceWord + "' 不存在", 2.0);
        return;
    }

    int addedFreq = rows[sourceIdx].freq;
    rows[targetIdx].freq += rows[sourceIdx].freq;
    rows.erase(rows.begin() + sourceIdx);
    AddNotification("已将 '" + sourceWord + "' (" + std::to_string(addedFreq) +
                    ") 合并到 '" + targetWord + "'，并删除源词", 2.5);
    needUpdateSelection = true;
}

// 删除选中行
static void DeleteSelectedRow() {
    if (selectedRow >= 0 && selectedRow < static_cast<int>(rows.size())) {
        rows.erase(rows.begin() + selectedRow);
        AddNotification("已删除选中的行", 2.0);
        selectedRow = -1;
        needUpdateSelection = true;
    } else {
        AddNotification("没有选中任何行或选中无效", 1.5);
    }
}

// 添加新行
static void AddNewRow() {
    rows.push_back({"新词", 0});
    AddNotification("已添加新行，请编辑词和频数", 2.0);
    needUpdateSelection = true;
}

// 排序比较函数（频数相同时按词排序）
static bool CompareRows(const WordFreqRow& a, const WordFreqRow& b) {
    if (sortColumn == 0) { // 词列
        if (sortAscending) return a.word < b.word;
        else return a.word > b.word;
    } else if (sortColumn == 1) { // 频数列
        if (a.freq != b.freq) {
            if (sortAscending) return a.freq < b.freq;
            else return a.freq > b.freq;
        } else {
            // 频数相同时按词排序，保证稳定且确定
            return a.word < b.word;
        }
    }
    return false;
}

// 对当前数据进行排序
static void SortRows() {
    if (sortColumn >= 0 && !rows.empty()) {
        std::sort(rows.begin(), rows.end(), CompareRows);
    }
}

// 更新左侧合并下拉框的索引，使 mergeTargetWord 和 mergeSourceWord 与当前列表同步
static void SyncMergeDropdownIndices() {
    if (rows.empty()) return;
    // 同步目标词索引
    bool foundTarget = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].word == mergeTargetWord) {
            mergeTargetIdx = static_cast<int>(i);
            foundTarget = true;
            break;
        }
    }
    if (!foundTarget) {
        mergeTargetIdx = 0;
        mergeTargetWord = rows[0].word;
    }
    // 同步源词索引
    bool foundSource = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].word == mergeSourceWord) {
            mergeSourceIdx = static_cast<int>(i);
            foundSource = true;
            break;
        }
    }
    if (!foundSource) {
        mergeSourceIdx = (rows.size() > 1) ? 1 : 0;
        mergeSourceWord = rows[mergeSourceIdx].word;
    }
    // 防止索引越界
    if (mergeTargetIdx >= (int)rows.size()) mergeTargetIdx = 0;
    if (mergeSourceIdx >= (int)rows.size()) mergeSourceIdx = (rows.size() > 1) ? 1 : 0;
}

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
    int windowW = static_cast<int>(1400 * scale);
    int windowH = static_cast<int>(900 * scale);

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(windowW, windowH, "词频CSV编辑器 - 智能合并与清洗", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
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
    if (!io.Fonts->AddFontFromFileTTF("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", fontSize, nullptr, io.Fonts->GetGlyphRangesChineseFull())) {
        io.Fonts->AddFontDefault();
    }

    // 初始化下拉选择默认值
    mergeTargetWord.clear();
    mergeSourceWord.clear();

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

        float leftWidth = 520.0f * scale;
        ImGui::Columns(2, "MainSplit", false);
        ImGui::SetColumnWidth(0, leftWidth);

        /* 左侧控制面板 */
        ImGui::BeginChild("LeftPanel", ImVec2(0, 0), true);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));

        ImGui::Text("文件加载与截取");
        ImGui::Separator();

        static char filePath[256] = "";
        ImGui::InputText("CSV 路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg;
            cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseCSV", "选择词频 CSV 文件", ".csv", cfg);
        }

        ImGui::SetNextItemWidth(180 * scale);
        ImGui::InputInt("读取前 N 行##limit", &loadLimit, 100, 500);
        if (loadLimit < 1) loadLimit = 1;
        if (loadLimit > MAX_LOAD_LIMIT) loadLimit = MAX_LOAD_LIMIT;
        ImGui::SameLine();
        ImGui::TextDisabled("(最大 %d)", MAX_LOAD_LIMIT);

        ImGui::Checkbox("跳过首行标题", &skipHeader);
        ImGui::SameLine();
        if (ImGui::Button("加载文件")) {
            if (strlen(filePath) > 0) {
                if (LoadCSV(filePath, loadLimit, skipHeader, rows)) {
                    currentFilePath = filePath;
                    dataLoaded = true;
                    selectedRow = -1;
                    needUpdateSelection = false;
                    if (!rows.empty()) {
                        mergeTargetIdx = 0;
                        mergeSourceIdx = (rows.size() > 1) ? 1 : 0;
                        mergeTargetWord = rows[mergeTargetIdx].word;
                        mergeSourceWord = rows[mergeSourceIdx].word;
                    }
                    SortRows();  // 默认按频数降序
                } else {
                    AddNotification("加载失败：无有效数据行或文件无法读取", 3.0);
                    dataLoaded = false;
                    rows.clear();
                }
            } else {
                AddNotification("请先选择文件", 2.0);
            }
        }

        if (dataLoaded) {
            ImGui::TextColored(ImVec4(0.2f, 0.6f, 0.2f, 1.0f), "已加载: %zu 行", rows.size());
        }

        ImGui::Spacing();
        ImGui::Text("数据清洗与合并");
        ImGui::Separator();

        if (ImGui::Button("删除空行/全不可见字符行", ImVec2(220, 0))) {
            if (dataLoaded) DeleteEmptyRowsExtended();
            else AddNotification("请先加载数据", 1.5);
        }
        if (ImGui::Button("深度清除词中不可见字符", ImVec2(220, 0))) {
            if (dataLoaded) CleanAllInvisibleChars();
            else AddNotification("请先加载数据", 1.5);
        }
        if (ImGui::Button("合并完全相同的词", ImVec2(220, 0))) {
            if (dataLoaded) MergeDuplicateWords();
            else AddNotification("请先加载数据", 1.5);
        }

        ImGui::Spacing();
        ImGui::Text("手动合并两个不同的词");
        ImGui::Separator();

        // 动态构建下拉列表（基于当前数据）
        if (dataLoaded && !rows.empty()) {
            // 准备下拉框内容
            std::vector<const char*> wordItems;
            std::vector<std::string> wordStrings;
            for (const auto& row : rows) {
                wordStrings.push_back(row.word + " (" + std::to_string(row.freq) + ")");
            }
            for (auto& s : wordStrings) wordItems.push_back(s.c_str());

            // 同步下拉索引与实际的词字符串
            SyncMergeDropdownIndices();

            // 目标词下拉选择
            ImGui::SetNextItemWidth(260 * scale);
            if (ImGui::Combo("目标词", &mergeTargetIdx, wordItems.data(), (int)wordItems.size())) {
                if (!rows.empty() && mergeTargetIdx >= 0 && mergeTargetIdx < (int)rows.size()) {
                    mergeTargetWord = rows[mergeTargetIdx].word;
                }
            }

            // 源词下拉选择
            ImGui::SetNextItemWidth(260 * scale);
            if (ImGui::Combo("源词", &mergeSourceIdx, wordItems.data(), (int)wordItems.size())) {
                if (!rows.empty() && mergeSourceIdx >= 0 && mergeSourceIdx < (int)rows.size()) {
                    mergeSourceWord = rows[mergeSourceIdx].word;
                }
            }

            if (ImGui::Button("执行合并 (源词到目标词)", ImVec2(260, 0))) {
                if (!mergeTargetWord.empty() && !mergeSourceWord.empty()) {
                    MergeWordToAnother(mergeTargetWord, mergeSourceWord);
                    SyncMergeDropdownIndices(); // 合并后重新同步索引
                } else {
                    AddNotification("请确保目标词和源词都已选择", 2.0);
                }
            }
        } else {
            ImGui::TextDisabled("无数据，请先加载文件");
        }

        ImGui::Spacing();
        ImGui::Text("行操作与保存");
        ImGui::Separator();

        if (ImGui::Button("删除选中的行", ImVec2(180, 0))) {
            if (dataLoaded) DeleteSelectedRow();
            else AddNotification("请先加载数据", 1.5);
        }
        ImGui::SameLine();
        if (ImGui::Button("添加新行", ImVec2(120, 0))) {
            if (dataLoaded) AddNewRow();
            else AddNotification("请先加载数据", 1.5);
        }

        ImGui::Spacing();
        ImGui::InputText("保存文件名", saveFileName, sizeof(saveFileName));
        ImGui::InputText("保存目录", saveDir, sizeof(saveDir));
        if (ImGui::Button("保存到CSV文件", ImVec2(180, 0))) {
            if (dataLoaded && !rows.empty()) {
                std::string fullPath = std::string(saveDir) + "/" + std::string(saveFileName);
                if (SaveCSV(fullPath, rows)) {
                    AddNotification("成功保存至: " + fullPath, 2.5);
                } else {
                    AddNotification("保存失败，请检查目录权限", 3.0);
                }
            } else {
                AddNotification("没有数据可保存", 2.0);
            }
        }

        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::NextColumn();

        /* 右侧表格区域 */
        ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
        if (dataLoaded && !rows.empty()) {
            // 应用排序状态
            SortRows();

            // 处理选中状态刷新
            if (needUpdateSelection) {
                if (selectedRow >= (int)rows.size()) selectedRow = -1;
                needUpdateSelection = false;
                SyncMergeDropdownIndices(); // 数据变更后同步下拉框
            }

            // 绘制可编辑表格
            if (ImGui::BeginTable("WordFreqTable", 3,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
                                  ImGuiTableFlags_Hideable | ImGuiTableFlags_Sortable)) {
                // 设置列：词列、频数列、操作列（不可排序）
                ImGui::TableSetupColumn("词", ImGuiTableColumnFlags_WidthStretch, 0.35f);
                ImGui::TableSetupColumn("频数", ImGuiTableColumnFlags_WidthFixed, 0.2f);
                ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, 0.2f);
                ImGui::TableHeadersRow();

                // 处理排序请求
                if (ImGuiTableSortSpecs* sorts = ImGui::TableGetSortSpecs()) {
                    if (sorts->SpecsDirty && sorts->SpecsCount > 0) {
                        sortColumn = sorts->Specs[0].ColumnIndex;
                        // 防止对操作列排序
                        if (sortColumn == 2) {
                            sortColumn = -1; // 忽略操作列排序
                        } else {
                            sortAscending = sorts->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
                        }
                        sorts->SpecsDirty = false;
                    }
                }

                for (int idx = 0; idx < (int)rows.size(); ++idx) {
                    ImGui::TableNextRow();
                    // 高亮选中的行
                    if (idx == selectedRow) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(200, 230, 255, 200));
                    }
                    ImGui::TableSetColumnIndex(0);
    
                    // 词列可编辑
                    char wordBuf[256];
                    strncpy(wordBuf, rows[idx].word.c_str(), sizeof(wordBuf) - 1);
                    wordBuf[sizeof(wordBuf) - 1] = '\0';
                    ImGui::PushID(idx);
                    if (ImGui::InputText("##word", wordBuf, sizeof(wordBuf))) {
                        rows[idx].word = wordBuf;
                        needUpdateSelection = true;
                    }
                    ImGui::PopID();

                    ImGui::TableSetColumnIndex(1);
                    // 频数列可编辑
                    ImGui::PushID(idx + 10000);
                    int freqVal = rows[idx].freq;
                    if (ImGui::InputInt("##freq", &freqVal, 1, 10)) {
                        if (freqVal < 0) freqVal = 0;
                        rows[idx].freq = freqVal;
                    }
                    ImGui::PopID();

                    ImGui::TableSetColumnIndex(2);
                    // 操作列：选中、设为目标、设为源
                    ImGui::PushID(idx + 20000);
                    // 选中行按钮
                    if (ImGui::Button("选中", ImVec2(50, 0))) {
                        selectedRow = idx;
                    }
                    ImGui::SameLine();
                    // 设为目标按钮
                    if (ImGui::Button("目标", ImVec2(50, 0))) {
                        mergeTargetWord = rows[idx].word;
                        SyncMergeDropdownIndices();  // 立即同步下拉框
                        AddNotification("已将 '" + mergeTargetWord + "' 设为目标词", 1.5);
                    }
                    ImGui::SameLine();
                    // 设为源按钮
                    if (ImGui::Button("源", ImVec2(50, 0))) {
                        mergeSourceWord = rows[idx].word;
                        SyncMergeDropdownIndices();  // 立即同步下拉框
                        AddNotification("已将 '" + mergeSourceWord + "' 设为源词", 1.5);
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::TextColored(ImVec4(0.4f, 0.4f, 0.4f, 1.0f),
                               "提示：点击「选中」确定删除对象；点击「目标」/「源」快速指定合并词。");
        } else if (dataLoaded && rows.empty()) {
            ImGui::TextColored(ImVec4(0.8f, 0.4f, 0.2f, 1.0f), "当前数据为空，请重新加载或添加新行");
        } else {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "请先通过左侧面板加载CSV文件");
        }
        ImGui::EndChild();

        ImGui::Columns(1);
        ImGui::End();

        // 处理文件对话框
        if (ImGuiFileDialog::Instance()->Display("ChooseCSV")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string sel = ImGuiFileDialog::Instance()->GetFilePathName();
                strncpy(filePath, sel.c_str(), sizeof(filePath) - 1);
                if (LoadCSV(filePath, loadLimit, skipHeader, rows)) {
                    currentFilePath = filePath;
                    dataLoaded = true;
                    selectedRow = -1;
                    needUpdateSelection = false;
                    if (!rows.empty()) {
                        mergeTargetIdx = 0;
                        mergeSourceIdx = (rows.size() > 1) ? 1 : 0;
                        mergeTargetWord = rows[mergeTargetIdx].word;
                        mergeSourceWord = rows[mergeSourceIdx].word;
                    }
                    SortRows();
                } else {
                    AddNotification("加载失败：无有效数据行或文件无法读取", 3.0);
                    dataLoaded = false;
                    rows.clear();
                }
            }
            ImGuiFileDialog::Instance()->Close();
        }

        ImGui::Render();
        int fbW, fbH;
        glfwGetFramebufferSize(window, &fbW, &fbH);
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
