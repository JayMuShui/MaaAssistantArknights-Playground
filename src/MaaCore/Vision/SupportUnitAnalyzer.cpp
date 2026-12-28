#include "SupportUnitAnalyzer.h"

#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "MaaUtils/Encoding.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

namespace
{
enum class OperNameLocale
{
    Cn,
    En,
    Jp,
    Kr,
};

struct NameResolve
{
    std::string name;
    bool resolved = false;
    bool ambiguous = false;
};

bool is_kana(const wchar_t c)
{
    return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x31F0 && c <= 0x31FF) || (c >= 0xFF66 && c <= 0xFF9D);
}

bool is_hangul(const wchar_t c)
{
    return (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F);
}

bool is_latin(const wchar_t c)
{
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

bool is_han(const wchar_t c)
{
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF);
}

bool all_han(const std::wstring& text)
{
    if (text.empty()) {
        return false;
    }
    for (const wchar_t c : text) {
        if (!is_han(c)) {
            return false;
        }
    }
    return true;
}

OperNameLocale detect_oper_name_locale(const std::wstring& text)
{
    bool kana = false;
    bool hangul = false;
    bool latin = false;
    bool han = false;
    for (const wchar_t c : text) {
        kana = kana || is_kana(c);
        hangul = hangul || is_hangul(c);
        latin = latin || is_latin(c);
        han = han || is_han(c);
    }
    if (kana) {
        return OperNameLocale::Jp;
    }
    if (hangul) {
        return OperNameLocale::Kr;
    }
    if (latin && !han) {
        return OperNameLocale::En;
    }
    return OperNameLocale::Cn;
}

const std::string& locale_oper_name(const asst::battle::OperProps& props, const OperNameLocale locale)
{
    switch (locale) {
    case OperNameLocale::En:
        return props.name_en;
    case OperNameLocale::Jp:
        return props.name_jp;
    case OperNameLocale::Kr:
        return props.name_kr;
    case OperNameLocale::Cn:
    default:
        return props.name;
    }
}

int utf16_same_len_diff(const std::wstring& lhs, const std::wstring& rhs)
{
    if (lhs.size() != rhs.size()) {
        return -1;
    }
    int diff = 0;
    for (size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i] != rhs[i]) {
            ++diff;
        }
    }
    return diff;
}

// TODO: 助战干员名称 OCR 纠错。
// 目前采用本地化名称匹配及有限的单字纠错，并不算优雅。
// 如果你也在别的地方写了一套差不多的东西，
// 或者终于打算统一处理 OCR 模糊匹配了，记得来这里捞一下。
//
// 类似实现可参考黑流树海 RecognitionBridge。
// 关键词：干员名称、助战识别、OCR纠错、模糊匹配、编辑距离、字符等价类
//
// 假名/拉丁在等价类折叠后再做单字纠错容易跨干员误匹配（如 スーバンター→猎蜂），
// 仅对汉字标准名做同长度 1 字纠错；其它语言只接受精确（含等价类）命中。
NameResolve resolve_oper_name(const std::string& ocr_text)
{
    const auto& oper_names = asst::BattleData.get_all_oper_names();
    if (oper_names.contains(ocr_text)) {
        return { .name = ocr_text, .resolved = true };
    }

    auto& ocr_config = asst::OcrConfig::get_instance();
    const std::string equ_text = ocr_config.process_equivalence_class(ocr_text);
    if (equ_text != ocr_text && oper_names.contains(equ_text)) {
        LogDebug << "resolve_oper_name" << "mapped by equivalence" << ocr_text << equ_text;
        return { .name = equ_text, .resolved = true };
    }

    const std::wstring ocr_u16 = MAA_NS::to_u16(equ_text);
    if (ocr_u16.empty()) {
        return { .name = ocr_text };
    }

    const OperNameLocale locale = detect_oper_name_locale(ocr_u16);
    const bool allow_fuzzy = locale == OperNameLocale::Cn && ocr_u16.size() >= 3 && all_han(ocr_u16);

    const std::string* exact = nullptr;
    bool exact_ambiguous = false;
    const std::string* fuzzy = nullptr;
    bool fuzzy_ambiguous = false;

    for (const auto& [id, props] : asst::BattleData.get_all_chars()) {
        if (!props || props->role == asst::battle::Role::Drone || props->name.empty()) {
            continue;
        }
        const std::string& loc_name = locale_oper_name(*props, locale);
        if (loc_name.empty()) {
            continue;
        }
        const std::string equ_loc = ocr_config.process_equivalence_class(loc_name);
        if (equ_loc == equ_text) {
            if (exact && *exact != props->name) {
                LogDebug << "resolve_oper_name" << "ambiguous exact ocr" << ocr_text << *exact << props->name;
                exact_ambiguous = true;
            }
            exact = &props->name;
            continue;
        }
        if (!allow_fuzzy) {
            continue;
        }
        const std::wstring loc_u16 = MAA_NS::to_u16(equ_loc);
        if (!all_han(loc_u16) || utf16_same_len_diff(ocr_u16, loc_u16) != 1) {
            continue;
        }
        if (fuzzy && *fuzzy != props->name) {
            LogDebug << "resolve_oper_name" << "ambiguous fuzzy ocr" << ocr_text << *fuzzy << props->name;
            fuzzy_ambiguous = true;
        }
        fuzzy = &props->name;
    }

    if (exact) {
        if (exact_ambiguous) {
            return { .name = ocr_text, .resolved = false, .ambiguous = true };
        }
        if (*exact != ocr_text) {
            LogDebug << "resolve_oper_name" << "mapped locale name" << ocr_text << *exact;
        }
        return { .name = *exact, .resolved = true };
    }
    if (fuzzy) {
        if (fuzzy_ambiguous) {
            return { .name = ocr_text, .resolved = false, .ambiguous = true };
        }
        LogDebug << "resolve_oper_name" << "corrected" << ocr_text << *fuzzy;
        return { .name = *fuzzy, .resolved = true };
    }
    return { .name = ocr_text };
}
}

asst::MultiMatcher::ResultsVecOpt asst::SupportUnitAnalyzer::match_flags(const cv::Mat& image)
{
    LogTraceFunction;

    const MatchTaskPtr flag_task = Task.get<MatchTaskInfo>("SupportListAnalyzer-Flag");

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

std::optional<std::string> asst::SupportUnitAnalyzer::recognize_name(const cv::Mat& image, const Rect& flag_rect)
{
    LogTraceFunction;

    const OcrTaskPtr name_task = Task.get<OcrTaskInfo>("SupportListAnalyzer-NameOcr");
    const Rect name_roi = flag_rect.move(name_task->rect_move);

    RegionOCRer analyzer(image);
    analyzer.set_task_info(name_task);
    analyzer.set_roi(name_roi);
    if (!analyzer.analyze()) {
        LogDebug << __FUNCTION__ << "name ocr failed" << name_roi;
        return std::nullopt;
    }
    LogDebug << __FUNCTION__ << "ocr" << analyzer.get_result().text << name_roi;
    return analyzer.get_result().text;
}

std::optional<int> asst::SupportUnitAnalyzer::recognize_elite(const cv::Mat& image, const Rect& flag_rect)
{
    LogTraceFunction;

    const MatchTaskPtr elite_task = Task.get<MatchTaskInfo>("SupportListAnalyzer-Elite");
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

std::optional<int> asst::SupportUnitAnalyzer::recognize_level(const cv::Mat& image, const Rect& flag_rect)
{
    LogTraceFunction;

    const OcrTaskPtr level_task = Task.get<OcrTaskInfo>("SupportListAnalyzer-LevelOcr");
    const Rect level_roi = flag_rect.move(level_task->rect_move);

    RegionOCRer analyzer(image);
    analyzer.set_task_info(level_task);
    analyzer.set_roi(level_roi);
    if (!analyzer.analyze()) {
        LogDebug << __FUNCTION__ << "level ocr failed" << level_roi;
        return std::nullopt;
    }

    int level = 0;
    if (!utils::chars_to_number(analyzer.get_result().text, level)) {
        LogDebug << __FUNCTION__ << "level parse failed" << analyzer.get_result().text;
        return std::nullopt;
    }
    return level;
}

std::vector<asst::SupportUnitAnalyzer::Card> asst::SupportUnitAnalyzer::analyze_cards(const cv::Mat& image)
{
    LogTraceFunction;

    std::vector<Card> cards;
    const auto flags_opt = match_flags(image);
    if (!flags_opt) {
        LogDebug << __FUNCTION__ << "no support unit flags";
        return cards;
    }

    const MatchTaskPtr flag_task = Task.get<MatchTaskInfo>("SupportListAnalyzer-Flag");
    const OcrTaskPtr name_task = Task.get<OcrTaskInfo>("SupportListAnalyzer-NameOcr");
    const std::string friend_flag = flag_task->templ_names.empty() ? std::string() : flag_task->templ_names.front();

    for (const auto& flag : *flags_opt) {
        // 当前仅返回基础信息识别成功的卡片。
        // 后续若需要部分识别结果，记得检查这里的过滤条件。
        const auto ocr_name = recognize_name(image, flag.rect);
        if (!ocr_name) {
            continue;
        }
        const auto elite = recognize_elite(image, flag.rect);
        if (!elite) {
            continue;
        }
        const auto level = recognize_level(image, flag.rect);
        if (!level) {
            continue;
        }

        const NameResolve resolved = resolve_oper_name(*ocr_name);
        Card card {
            .flag_rect = flag.rect,
            .flag_templ_name = flag.templ_name,
            .name = resolved.name,
            .name_rect = flag.rect.move(name_task->rect_move),
            .elite = *elite,
            .level = *level,
            .is_friend = !friend_flag.empty() && flag.templ_name == friend_flag,
            .name_ambiguous = resolved.ambiguous,
        };
        LogDebug << __FUNCTION__ << "card" << "ocr" << *ocr_name << "name" << card.name << "flag" << card.flag_rect
                 << "name_rect" << card.name_rect << "elite" << card.elite << "level" << card.level << "templ"
                 << card.flag_templ_name << "friend" << card.is_friend << "ambiguous" << card.name_ambiguous << "score"
                 << flag.score;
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
