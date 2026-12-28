#pragma once

#include "Vision/MultiMatcher.h"
#include "Vision/VisionHelper.h"

namespace asst
{
/// 按底栏 Flag 定位助战卡片，并识别名称、精英化与等级。
/// 默认任务名为 SupportListAnalyzer-*；肉鸽使用 RoguelikeRecruitSupportAnalyzer-* 覆盖 ROI / 偏移。
class SupportUnitAnalyzer
{
public:
    struct Card
    {
        Rect flag_rect;
        std::string flag_templ_name;
        std::string name;
        Rect name_rect;
        int elite = 0;
        int level = 0;
    };

    struct Tasks
    {
        std::string flag { "SupportListAnalyzer-Flag" };
        std::string name { "SupportListAnalyzer-NameOcr" };
        std::string elite { "SupportListAnalyzer-Elite" };
        std::string level { "SupportListAnalyzer-LevelOcr" };
    };

    [[nodiscard]] static const Tasks& battle_tasks();
    [[nodiscard]] static const Tasks& roguelike_tasks();

    [[nodiscard]] static MultiMatcher::ResultsVecOpt
        match_flags(const cv::Mat& image, const Tasks& tasks = battle_tasks());

    [[nodiscard]] static std::optional<std::string>
        recognize_name(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks = battle_tasks());
    [[nodiscard]] static std::optional<int>
        recognize_elite(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks = battle_tasks());
    [[nodiscard]] static std::optional<int>
        recognize_level(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks = battle_tasks());

    [[nodiscard]] static std::vector<Card> analyze_cards(const cv::Mat& image, const Tasks& tasks = battle_tasks());

    [[nodiscard]] static std::optional<int> get_suffix_num(const std::string& s, char delimiter = '-');
};
}
