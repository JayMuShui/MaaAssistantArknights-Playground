#include "RoguelikeRecruitSupportAnalyzer.h"

#include <boost/regex.hpp>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "MaaUtils/Encoding.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"
#include "Vision/SupportUnitAnalyzer.h"

bool asst::RoguelikeRecruitSupportAnalyzer::analyze()
{
    LogTraceFunction;

    if (m_mode == battle::roguelike::SupportAnalyzeMode::ChooseSupportBtn) {
        // 识别“选择助战”
        OCRer analyzer(m_image);
        const auto& task = Task.get<OcrTaskInfo>("RoguelikeChooseSupportBtnOcr");
        analyzer.set_roi(task->roi);
        analyzer.set_required(task->text);
        if (!analyzer.analyze()) {
            return false;
        }
        m_choose_support_result = analyzer.get_result().front().rect;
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

std::optional<std::string> asst::RoguelikeRecruitSupportAnalyzer::resolve_oper_name(const std::string& ocr_text) const
{
    if (BattleData.get_rarity(battle::Role::Unknown, ocr_text) != 0) {
        return ocr_text;
    }

    auto& ocr_config = OcrConfig::get_instance();
    const std::wstring ocr_u16 = MAA_NS::to_u16(ocr_config.process_equivalence_class(ocr_text));
    if (ocr_u16.size() < 2) {
        return std::nullopt;
    }

    const std::string* unique = nullptr;
    for (const auto& name : BattleData.get_all_oper_names()) {
        const std::wstring name_u16 = MAA_NS::to_u16(ocr_config.process_equivalence_class(name));
        if (name_u16.size() != ocr_u16.size()) {
            continue;
        }
        int diff = 0;
        for (size_t i = 0; i < ocr_u16.size(); ++i) {
            if (ocr_u16[i] != name_u16[i]) {
                ++diff;
                if (diff > 1) {
                    break;
                }
            }
        }
        if (diff != 1) {
            continue;
        }
        if (unique) {
            LogDebug << __FUNCTION__ << "ambiguous ocr" << ocr_text << *unique << name;
            return std::nullopt;
        }
        unique = &name;
    }
    if (!unique) {
        return std::nullopt;
    }
    LogInfo << __FUNCTION__ << "corrected" << ocr_text << *unique;
    return *unique;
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
