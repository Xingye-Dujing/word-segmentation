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
    for (auto it = notifications.begin(); it != notifications.end();) {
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
    float maxWidth = 500.0f;
    float wrapWidth = maxWidth - 2 * paddingX;

    float cumulativeHeight = 0.0f;
    for (auto it = notifications.rbegin(); it != notifications.rend(); ++it) {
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

        ImGui::Begin(("##notif_" + std::to_string(std::distance(notifications.rbegin(), it))).c_str(),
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

/* 词频数据结构 */
struct WordFreqRow {
    std::string word;
    int freq;
};

static std::vector<WordFreqRow> rows;          // 原始数据（已加载）
static std::vector<WordFreqRow> displayRows;   // 经过排序和 TopK 筛选后用于绘图的子集
static std::string currentFilePath;
static int loadLimit = 1000;                   // 读取前N行
static const int MAX_LOAD_LIMIT = 5000;        // 最大读取行数
static bool skipHeader = false;
static bool dataLoaded = false;

// 图表控制
static int topK = 30;                          // 显示频数最高的前K个词
static const int MAX_TOP_K = 100;
static int sortOrder = 0;                      // 0: 按频数降序, 1: 按频数升序, 2: 按词字母顺序
static const char* sortNames[] = { "频数降序", "频数升序", "词字母顺序" };
static int chartType = 0;                      // 0: 垂直柱状图, 1: 水平柱状图, 2: 饼图, 3: 折线图
static const char* chartNames[] = { "垂直柱状图", "水平柱状图", "饼图", "折线图" };
static bool autoFit = true;                    // 自动调整轴范围

/* 辅助函数 */
static std::string Trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\n\r\f\v");
    return str.substr(first, last - first + 1);
}

// 简单 CSV 解析 (支持引号包裹字段)
static bool ParseCSVLine(const std::string& line, std::string& word, int& freq) {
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
        if (ParseCSVLine(line, word, freq)) {
            outRows.push_back({word, freq});
            loadedCount++;
        } else {
            skippedCount++;
        }
    }
    file.close();

    if (skippedCount > 0) {
        AddNotification("已加载 " + std::to_string(loadedCount) + " 行，跳过 " + std::to_string(skippedCount) + " 行（格式错误）", 3.0);
    } else {
        AddNotification("成功加载 " + std::to_string(loadedCount) + " 行", 2.0);
    }
    return loadedCount > 0;
}

// 根据排序方式和 TopK 更新用于绘图的displayRows
static void UpdateDisplayRows() {
    if (!dataLoaded || rows.empty()) {
        displayRows.clear();
        return;
    }

    // 复制原始数据
    displayRows = rows;

    // 排序
    if (sortOrder == 0) { // 频数降序
        std::sort(displayRows.begin(), displayRows.end(),
                  [](const WordFreqRow& a, const WordFreqRow& b) { return a.freq > b.freq; });
    } else if (sortOrder == 1) { // 频数升序
        std::sort(displayRows.begin(), displayRows.end(),
                  [](const WordFreqRow& a, const WordFreqRow& b) { return a.freq < b.freq; });
    } else if (sortOrder == 2) { // 词字母顺序
        std::sort(displayRows.begin(), displayRows.end(),
                  [](const WordFreqRow& a, const WordFreqRow& b) { return a.word < b.word; });
    }

    // 截取前 topK 个
    if ((int)displayRows.size() > topK) {
        displayRows.resize(topK);
    }

    // 如果饼图数据全部为 0，避免除以零
}

/* 绘图函数 (使用 ImPlot) */
static void DrawVerticalBarChart() {
    if (displayRows.empty()) {
        ImGui::Text("没有数据可显示，请先加载文件并确保 TopK > 0");
        return;
    }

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
        for (const auto& lab : labels) charLabels.push_back(lab.c_str());
        ImPlot::SetupAxisTicks(ImAxis_X1, xs.data(), (int)xs.size(), charLabels.data());

        if (autoFit) {
            double maxFreq = *std::max_element(freqs.begin(), freqs.end());
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0, maxFreq * 1.05, ImPlotCond_Always);
        }

        // 使用相同类型 double
        ImPlot::PlotBars("频数", xs.data(), freqs.data(), (int)freqs.size(), 0.8);
        ImPlot::EndPlot();
    }
}

static void DrawHorizontalBarChart() {
    if (displayRows.empty()) {
        ImGui::Text("没有数据可显示，请先加载文件并确保 TopK > 0");
        return;
    }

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
        for (const auto& lab : labels) charLabels.push_back(lab.c_str());
        ImPlot::SetupAxisTicks(ImAxis_Y1, ys.data(), (int)ys.size(), charLabels.data());

        if (autoFit) {
            double maxFreq = *std::max_element(freqs.begin(), freqs.end());
            ImPlot::SetupAxisLimits(ImAxis_X1, 0, maxFreq * 1.05, ImPlotCond_Always);
        }

        // 水平柱状图：通过 ImPlotSpec 传递标志
        ImPlotSpec spec;
        spec.Flags = ImPlotBarsFlags_Horizontal;
        ImPlot::PlotBars("频数", freqs.data(), ys.data(), (int)freqs.size(), 0.8, spec);
        ImPlot::EndPlot();
    }
}

static void DrawPieChart() {
    if (displayRows.empty()) {
        ImGui::Text("没有数据可显示，请先加载文件并确保 TopK > 0");
        return;
    }

    // 准备饼图数据: 标签和数值
    std::vector<const char*> labels;
    std::vector<double> values;
    double total = 0.0;
    for (const auto& row : displayRows) {
        labels.push_back(row.word.c_str());
        values.push_back((double)row.freq);
        total += row.freq;
    }
    if (total <= 0.0) {
        ImGui::Text("频数总和为 0，无法绘制饼图");
        return;
    }

    // 设置饼图的绘图区域: 使用正方形区域，让饼图显示为正圆
    // 先锁定轴比例，然后手动设置范围
    if (ImPlot::BeginPlot("##PieChart", ImVec2(-1, -1), ImPlotFlags_CanvasOnly)) {
        // 强制 x 和 y 轴等比例且范围对称，确保饼图为正圆
        ImPlot::SetupAxis(ImAxis_X1, nullptr, ImPlotAxisFlags_NoDecorations);
        ImPlot::SetupAxis(ImAxis_Y1, nullptr, ImPlotAxisFlags_NoDecorations);
        ImPlot::SetupAxisLimits(ImAxis_X1, -1.2, 1.2, ImPlotCond_Always);
        ImPlot::SetupAxisLimits(ImAxis_Y1, -1.2, 1.2, ImPlotCond_Always);
        ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoDecorations);

        // 圆心 (0,0)，半径0.9
        ImPlot::PlotPieChart(labels.data(), values.data(), (int)values.size(), 0.0, 0.0, 0.9, "%.0f", 90.0);
        ImPlot::EndPlot();
    }
}

static void DrawLineChart() {
    if (displayRows.empty()) {
        ImGui::Text("没有数据可显示，请先加载文件并确保 TopK > 0");
        return;
    }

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
        for (const auto& lab : labels) charLabels.push_back(lab.c_str());
        ImPlot::SetupAxisTicks(ImAxis_X1, xs.data(), (int)xs.size(), charLabels.data());

        if (autoFit) {
            double maxFreq = *std::max_element(freqs.begin(), freqs.end());
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0, maxFreq * 1.05, ImPlotCond_Always);
        }

        // 折线
        ImPlot::PlotLine("频数", xs.data(), freqs.data(), (int)freqs.size());
        // 散点（带圆形标记）：使用 ImPlotSpec 指定标记样式
        ImPlotSpec scatterSpec;
        scatterSpec.Marker = ImPlotMarker_Circle;
        scatterSpec.MarkerSize = 4.0f;
        scatterSpec.LineWeight = 0.0f; // 不画线，只画点
        ImPlot::PlotScatter("频数", xs.data(), freqs.data(), (int)freqs.size(), scatterSpec);
        ImPlot::EndPlot();
    }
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
    GLFWwindow* window = glfwCreateWindow(windowW, windowH, "词频可视化工具 - ImPlot图表", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();   // 创建 ImPlot 上下文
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

    // 文件路径缓存
    static char filePath[256] = "";

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        UpdateNotifications();
        DrawNotifications();

        // 全屏主窗口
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

        ImGui::Text("文件加载");
        ImGui::Separator();
        ImGui::InputText("CSV 路径", filePath, sizeof(filePath));
        ImGui::SameLine();
        if (ImGui::Button("浏览")) {
            IGFD::FileDialogConfig cfg;
            cfg.path = ".";
            ImGuiFileDialog::Instance()->OpenDialog("ChooseCSV", "选择词频 CSV 文件", ".csv", cfg);
        }

        ImGui::SetNextItemWidth(180 * scale);
        ImGui::InputInt("读取前 N 行", &loadLimit, 100, 500);
        if (loadLimit < 1) loadLimit = 1;
        if (loadLimit > MAX_LOAD_LIMIT) loadLimit = MAX_LOAD_LIMIT;
        ImGui::SameLine();
        ImGui::TextDisabled("(最大%d)", MAX_LOAD_LIMIT);
        ImGui::Checkbox("跳过首行标题", &skipHeader);
        ImGui::SameLine();
        if (ImGui::Button("加载文件")) {
            if (strlen(filePath) > 0) {
                if (LoadCSV(filePath, loadLimit, skipHeader, rows)) {
                    currentFilePath = filePath;
                    dataLoaded = true;
                    UpdateDisplayRows();      // 初始排序和 TopK
                    AddNotification("文件加载成功，共 " + std::to_string(rows.size()) + " 行数据", 2.0);
                } else {
                    AddNotification("加载失败：文件无有效数据行", 3.0);
                    dataLoaded = false;
                    rows.clear();
                    displayRows.clear();
                }
            } else {
                AddNotification("请先选择文件", 2.0);
            }
        }

        if (dataLoaded) {
            ImGui::TextColored(ImVec4(0.2f, 0.6f, 0.2f, 1.0f), "已加载: %zu 行", rows.size());
            ImGui::Text("当前显示: %zu 个词 (TopK=%d)", displayRows.size(), topK);
        }

        ImGui::Spacing();
        ImGui::Text("图表配置");
        ImGui::Separator();

        ImGui::SetNextItemWidth(200);
        ImGui::Combo("图表类型", &chartType, chartNames, IM_ARRAYSIZE(chartNames));
        ImGui::SetNextItemWidth(200);
        ImGui::Combo("排序方式", &sortOrder, sortNames, IM_ARRAYSIZE(sortNames));
        ImGui::SetNextItemWidth(200);
        ImGui::SliderInt("显示 TopK 词", &topK, 1, MAX_TOP_K);
        if (topK > MAX_TOP_K) topK = MAX_TOP_K;
        ImGui::Checkbox("自动调整坐标轴", &autoFit);

        if (ImGui::Button("应用并刷新图表", ImVec2(180, 0))) {
            if (dataLoaded && !rows.empty()) {
                UpdateDisplayRows();
                AddNotification("图表已刷新", 1.2);
            } else {
                AddNotification("请先加载数据", 1.5);
            }
        }

        // 简要说明
        ImGui::Spacing();
        ImGui::TextDisabled("说明: 支持垂直/水平柱状图、饼图、折线图。");
        ImGui::TextDisabled("数据按排序方式处理后取前 TopK 个词绘制。");

        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::NextColumn();

        /* 右侧图表区域 */
        ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
        if (dataLoaded && !rows.empty()) {
            // 根据选择的图表类型绘制
            switch (chartType) {
                case 0: DrawVerticalBarChart(); break;
                case 1: DrawHorizontalBarChart(); break;
                case 2: DrawPieChart(); break;
                case 3: DrawLineChart(); break;
                default: DrawVerticalBarChart(); break;
            }
        } else if (dataLoaded && rows.empty()) {
            ImGui::TextColored(ImVec4(0.8f, 0.4f, 0.2f, 1.0f), "当前数据为空，请重新加载文件");
        } else {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "请通过左侧面板加载词频 CSV 文件");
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
                    UpdateDisplayRows();
                    AddNotification("文件加载成功，共 " + std::to_string(rows.size()) + " 行数据", 2.0);
                } else {
                    AddNotification("加载失败：无有效数据行", 3.0);
                    dataLoaded = false;
                    rows.clear();
                    displayRows.clear();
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

    // 清理
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
