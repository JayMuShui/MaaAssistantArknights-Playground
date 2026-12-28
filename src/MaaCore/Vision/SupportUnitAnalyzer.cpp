#include "SupportUnitAnalyzer.h"

#include "Common/AsstTypes.h"
#include "Config/TaskData.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

const asst::SupportUnitAnalyzer::Tasks& asst::SupportUnitAnalyzer::battle_tasks()
{
    static const Tasks k {};
    return k;
}

const asst::SupportUnitAnalyzer::Tasks& asst::SupportUnitAnalyzer::roguelike_tasks()
{
    static const Tasks k {
        .flag = "RoguelikeRecruitSupportAnalyzer-Flag",
        .name = "RoguelikeRecruitSupportAnalyzer-NameOcr",
        .elite = "RoguelikeRecruitSupportAnalyzer-Elite",
        .level = "RoguelikeRecruitSupportAnalyzer-LevelOcr",
    };
    return k;
}

asst::MultiMatcher::ResultsVecOpt asst::SupportUnitAnalyzer::match_flags(const cv::Mat& image, const Tasks& tasks)
{
    LogTraceFunction;

    const MatchTaskPtr flag_task = Task.get<MatchTaskInfo>(tasks.flag);

    MultiMatcher analyzer(image);
    analyzer.set_task_info(flag_task);

    Rect roi = flag_task->roi;
    roi.width = roi.width + (image.cols - WindowWidthDefault);
    analyzer.set_roi(roi);

    if (!analyzer.analyze()) {
        return std::nullopt;
    }

    MultiMatcher::ResultsVec result = analyzer.get_result();
    sort_by_vertical_(result);
    return result;
}

std::optional<std::string>
    asst::SupportUnitAnalyzer::recognize_name(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks)
{
    LogTraceFunction;

    const OcrTaskPtr name_task = Task.get<OcrTaskInfo>(tasks.name);
    const Rect name_roi = flag_rect.move(name_task->rect_move);

    RegionOCRer analyzer(image);
    analyzer.set_task_info(name_task);
    analyzer.set_roi(name_roi);
    if (!analyzer.analyze()) {
        LogError << __FUNCTION__ << "name ocr failed" << name_roi;
        return std::nullopt;
    }
    return analyzer.get_result().text;
}

std::optional<int>
    asst::SupportUnitAnalyzer::recognize_elite(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks)
{
    LogTraceFunction;

    const MatchTaskPtr elite_task = Task.get<MatchTaskInfo>(tasks.elite);
    const Rect elite_roi = flag_rect.move(elite_task->rect_move);

    Matcher analyzer(image);
    analyzer.set_task_info(elite_task);
    analyzer.set_roi(elite_roi);
    if (!analyzer.analyze()) {
        return 0;
    }

    std::optional<int> elite = get_suffix_num(analyzer.get_result().templ_name);
    if (!elite) {
        LogError << __FUNCTION__ << "elite suffix parse failed" << analyzer.get_result().templ_name;
        return std::nullopt;
    }
    return elite;
}

std::optional<int>
    asst::SupportUnitAnalyzer::recognize_level(const cv::Mat& image, const Rect& flag_rect, const Tasks& tasks)
{
    LogTraceFunction;

    const OcrTaskPtr level_task = Task.get<OcrTaskInfo>(tasks.level);
    const Rect level_roi = flag_rect.move(level_task->rect_move);

    RegionOCRer analyzer(image);
    analyzer.set_task_info(level_task);
    analyzer.set_roi(level_roi);
    if (!analyzer.analyze()) {
        LogError << __FUNCTION__ << "level ocr failed" << level_roi;
        return std::nullopt;
    }

    int level = 0;
    if (!utils::chars_to_number(analyzer.get_result().text, level)) {
        LogError << __FUNCTION__ << "level parse failed" << analyzer.get_result().text;
        return std::nullopt;
    }
    return level;
}

std::vector<asst::SupportUnitAnalyzer::Card>
    asst::SupportUnitAnalyzer::analyze_cards(const cv::Mat& image, const Tasks& tasks)
{
    LogTraceFunction;

    std::vector<Card> cards;
    const auto flags_opt = match_flags(image, tasks);
    if (!flags_opt) {
        LogDebug << __FUNCTION__ << "no support unit flags";
        return cards;
    }

    const OcrTaskPtr name_task = Task.get<OcrTaskInfo>(tasks.name);
    for (const auto& flag : *flags_opt) {
        const auto name = recognize_name(image, flag.rect, tasks);
        if (!name) {
            continue;
        }
        const auto elite = recognize_elite(image, flag.rect, tasks);
        if (!elite) {
            continue;
        }
        const auto level = recognize_level(image, flag.rect, tasks);
        if (!level) {
            continue;
        }

        Card card {
            .flag_rect = flag.rect,
            .flag_templ_name = flag.templ_name,
            .name = *name,
            .name_rect = flag.rect.move(name_task->rect_move),
            .elite = *elite,
            .level = *level,
        };
        LogDebug << __FUNCTION__ << "card" << card.name << "flag" << card.flag_rect << "name" << card.name_rect
                 << "elite" << card.elite << "level" << card.level << "templ" << card.flag_templ_name;
        cards.emplace_back(std::move(card));
    }
    return cards;
}

std::optional<int> asst::SupportUnitAnalyzer::get_suffix_num(const std::string& s, const char delimiter)
{
    const size_t pos = s.rfind(delimiter);
    if (pos == std::string::npos) {
        LogError << __FUNCTION__ << "unsupported string" << s;
        return std::nullopt;
    }

    std::string num_str = s.substr(pos + 1);
    if (num_str.ends_with(".png")) {
        num_str.erase(num_str.size() - 4);
    }

    int num = 0;
    if (!utils::chars_to_number(num_str, num)) {
        LogError << __FUNCTION__ << "failed to convert" << num_str;
        return std::nullopt;
    }
    return num;
}
