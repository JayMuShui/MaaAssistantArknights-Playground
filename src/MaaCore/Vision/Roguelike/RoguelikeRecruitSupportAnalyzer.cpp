#include "RoguelikeRecruitSupportAnalyzer.h"

#include <boost/regex.hpp>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "MaaUtils/Encoding.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"
#include "Vision/Roguelike/RoguelikeRecruitImageAnalyzer.h"
#include "Vision/SupportUnitAnalyzer.h"

namespace asst
{
enum class OperNameLocale
{
    Cn,
    En,
    Jp,
    Kr,
    Tw,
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
    case OperNameLocale::Tw:
        return props.name_tw;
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
}

bool asst::RoguelikeRecruitSupportAnalyzer::analyze()
{
    LogTraceFunction;

    if (m_mode == battle::roguelike::SupportAnalyzeMode::ChooseSupportBtn) {
        if (!match_choose_support_btn(&m_choose_support_result)) {
            return false;
        }
        Log.info(__FUNCTION__, "| ChooseSupportBtn");
        return true;
    }
    else if (m_mode == battle::roguelike::SupportAnalyzeMode::AnalyzeChars) {
        const auto cards = SupportUnitAnalyzer::analyze_cards(m_image, SupportUnitAnalyzer::roguelike_tasks());
        const auto flag_task = Task.get<MatchTaskInfo>(SupportUnitAnalyzer::roguelike_tasks().flag);
        const std::string friend_flag = flag_task->templ_names.empty() ? std::string() : flag_task->templ_names.front();

        m_char_result.clear();
        for (const auto& card : cards) {
            if (card.level <= 0) {
                LogDebug << __FUNCTION__ << "skip unread level" << card.name << card.level;
                continue;
            }

            std::string name = card.name;
            if (const auto resolved = resolve_oper_name(card.name)) {
                name = *resolved;
            }
            if (!m_required.empty()) {
                const auto matched = match_required_name(name);
                if (!matched) {
                    continue;
                }
                name = *matched;
            }

            const bool is_friend = !friend_flag.empty() && card.flag_templ_name == friend_flag;
            battle::roguelike::RecruitSupportCharInfo char_info { { name, card.flag_rect, card.elite, card.level },
                                                                  is_friend,
                                                                  card.elite,
                                                                  card.level };

            // 助战招募最多精一
            const int rarity = BattleData.get_rarity(battle::Role::Unknown, name);
            if (rarity == 0) {
                // 非干员名，可能是屏幕边角，舍弃结果
                LogInfo << __FUNCTION__ << "can't get rarity of" << name;
                continue;
            }
            else if (rarity > 3 && card.elite == 2) {
                char_info.oper_info.elite = 1;
                char_info.oper_info.level = 60 + 10 * (rarity - 4);
            }

            LogDebug << __FUNCTION__ << "AnalyzeChars append" << char_info.oper_info.name << char_info.oper_info.rect
                     << "name_rect" << card.name_rect << char_info.oper_info.elite << char_info.oper_info.level
                     << is_friend << char_info.max_elite << char_info.max_level;
            m_char_result.push_back(char_info);
        }
        return !m_char_result.empty();
    }
    else if (m_mode == battle::roguelike::SupportAnalyzeMode::RefreshSupportBtn) {
        // 识别“更新助战列表”
        OCRer analyzer(m_image);

        // 未处在冷却时间
        analyzer.set_task_info("RoguelikeRefreshSupportBtnOcr");
        if (analyzer.analyze()) {
            Log.info(__FUNCTION__, "| RefreshSupportBtn no cooldown");
            m_refresh_result = { analyzer.get_result().front().rect, false, 0 };
            return true;
        }

        // 刷新冷却中
        analyzer.set_required({});
        analyzer.set_replace({ { "：", ":" } });
        if (!analyzer.analyze()) {
            Log.info(__FUNCTION__, "| RefreshSupportBtn analyze failed");
            return false;
        }
        const auto& results = analyzer.get_result();
        for (const auto& result : results) {
            Log.info(__FUNCTION__, "| RefreshSupportBtn parse `", result.text, "`", result.score);
            boost::smatch match_results;
            if (boost::regex_search(result.text, match_results, boost::regex("[0-9]{2}:[0-9]{2}:[0-9]{2}"))) {
                const auto& match_str = match_results[0].str();
                const auto& hour = std::atoi(match_str.substr(0, 2).c_str());
                const auto& min = std::atoi(match_str.substr(3, 2).c_str());
                const auto& sec = std::atoi(match_str.substr(6, 2).c_str());
                m_refresh_result = { result.rect, true, 3600 * hour + 60 * min + sec };
                return true;
            }
        }
        Log.info(__FUNCTION__, "| RefreshSupportBtn failed: no matched results");
        return false;
    }

    return false;
}

asst::battle::roguelike::SupportPageState asst::RoguelikeRecruitSupportAnalyzer::detect_page() const
{
    LogTraceFunction;

    if (match_choose_support_btn() || match_own_recruit_list()) {
        LogDebug << __FUNCTION__ << "OwnRecruit";
        return battle::roguelike::SupportPageState::OwnRecruit;
    }

    const bool has_flags =
        SupportUnitAnalyzer::match_flags(m_image, SupportUnitAnalyzer::roguelike_tasks()).has_value();
    const bool has_chrome = match_refresh_chrome();
    if (has_flags) {
        LogDebug << __FUNCTION__ << "SupportWithCards" << "chrome" << has_chrome;
        return battle::roguelike::SupportPageState::SupportWithCards;
    }
    if (has_chrome) {
        LogDebug << __FUNCTION__ << "SupportLoadedNoFlags";
        return battle::roguelike::SupportPageState::SupportLoadedNoFlags;
    }

    LogDebug << __FUNCTION__ << "Unknown";
    return battle::roguelike::SupportPageState::Unknown;
}

bool asst::RoguelikeRecruitSupportAnalyzer::match_choose_support_btn(Rect* out_rect) const
{
    OCRer analyzer(m_image);
    const auto& task = Task.get<OcrTaskInfo>("RoguelikeChooseSupportBtnOcr");
    analyzer.set_roi(task->roi);
    analyzer.set_required(task->text);
    if (!analyzer.analyze()) {
        return false;
    }
    if (out_rect) {
        *out_rect = analyzer.get_result().front().rect;
    }
    return true;
}

bool asst::RoguelikeRecruitSupportAnalyzer::match_refresh_chrome() const
{
    OCRer analyzer(m_image);
    analyzer.set_task_info("RoguelikeRefreshSupportBtnOcr");
    if (analyzer.analyze()) {
        return true;
    }

    analyzer.set_required({});
    analyzer.set_replace({ { "：", ":" } });
    if (!analyzer.analyze()) {
        return false;
    }
    for (const auto& result : analyzer.get_result()) {
        if (boost::regex_search(result.text, boost::regex("[0-9]{2}:[0-9]{2}:[0-9]{2}"))) {
            return true;
        }
    }
    return false;
}

bool asst::RoguelikeRecruitSupportAnalyzer::match_own_recruit_list() const
{
    RoguelikeRecruitImageAnalyzer recruit(m_image);
    return recruit.analyze();
}

std::optional<std::string> asst::RoguelikeRecruitSupportAnalyzer::resolve_oper_name(const std::string& ocr_text)
{
    if (BattleData.get_rarity(battle::Role::Unknown, ocr_text) != 0) {
        return ocr_text;
    }

    auto& ocr_config = OcrConfig::get_instance();
    const std::string equ_text = ocr_config.process_equivalence_class(ocr_text);
    const std::wstring ocr_u16 = MAA_NS::to_u16(equ_text);
    if (ocr_u16.empty()) {
        return std::nullopt;
    }

    const OperNameLocale locale = detect_oper_name_locale(ocr_u16);
    const std::string* exact = nullptr;
    const std::string* fuzzy = nullptr;

    for (const auto& [id, props] : BattleData.get_all_chars()) {
        if (!props || props->role == battle::Role::Drone || props->name.empty()) {
            continue;
        }
        const std::string& loc_name = locale_oper_name(*props, locale);
        if (loc_name.empty()) {
            continue;
        }
        const std::string equ_loc = ocr_config.process_equivalence_class(loc_name);
        if (equ_loc == equ_text) {
            if (exact && *exact != props->name) {
                LogDebug << __FUNCTION__ << "ambiguous exact ocr" << ocr_text << *exact << props->name;
                return std::nullopt;
            }
            exact = &props->name;
            continue;
        }
        // 假名/拉丁在等价类折叠后再做单字纠错容易跨干员误匹配（如 スーバンター→猎蜂），
        // 仅对汉字标准名做同长度 1 字纠错；其它语言只接受精确（含等价类）命中。
        if (locale != OperNameLocale::Cn || ocr_u16.size() < 3) {
            continue;
        }
        const std::wstring loc_u16 = MAA_NS::to_u16(equ_loc);
        if (utf16_same_len_diff(ocr_u16, loc_u16) != 1) {
            continue;
        }
        if (fuzzy && *fuzzy != props->name) {
            LogDebug << __FUNCTION__ << "ambiguous fuzzy ocr" << ocr_text << *fuzzy << props->name;
            fuzzy = nullptr;
            break;
        }
        fuzzy = &props->name;
    }

    if (exact) {
        if (*exact != ocr_text) {
            LogInfo << __FUNCTION__ << "mapped locale name" << ocr_text << *exact;
        }
        return *exact;
    }
    if (fuzzy) {
        LogInfo << __FUNCTION__ << "corrected" << ocr_text << *fuzzy;
        return *fuzzy;
    }
    return std::nullopt;
}

std::optional<std::string> asst::RoguelikeRecruitSupportAnalyzer::match_required_name(const std::string& ocr_text) const
{
    auto& ocr_config = OcrConfig::get_instance();
    const std::string equ_text = ocr_config.process_equivalence_class(ocr_text);
    const bool ocr_is_known_oper = BattleData.get_rarity(battle::Role::Unknown, ocr_text) != 0;

    const std::string* exact = nullptr;
    const std::string* best_sub = nullptr;
    size_t best_len = 0;
    for (const auto& required : m_required) {
        const std::string equ_required = ocr_config.process_equivalence_class(required);
        if (equ_text == equ_required) {
            exact = &required;
            break;
        }
        if (equ_text.find(equ_required) != std::string::npos && equ_required.size() > best_len) {
            best_sub = &required;
            best_len = equ_required.size();
        }
    }
    if (exact) {
        return *exact;
    }
    if (!best_sub) {
        return std::nullopt;
    }
    // 逐卡结果若本身已是另一干员名（如异格包含原名），不得按子串收成 required
    if (ocr_is_known_oper) {
        return std::nullopt;
    }
    return *best_sub;
}
