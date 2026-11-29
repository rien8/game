#pragma once

#include <array>
#include <string_view>

namespace core::detail {

inline constexpr std::array<std::string_view, 32> TRIBE_SURNAMES = {
	"有巢", "燧人", "伏羲", "神农", "轩辕", "烈山", "东山", "北冥",
	"青丘", "赤水", "苍梧", "昆仑", "涂山", "有虞", "空桑", "穷桑",
	"丹水", "黑水", "白鹿", "云梦", "大庭", "柏皇", "中央", "栗陆",
	"骊连", "赫胥", "尊卢", "混沌", "昊英", "朱襄", "葛天", "阴康",
};

inline constexpr std::array<std::string_view, 32> MALE_GIVEN_NAMES = {
	"石", "木", "山", "川", "虎", "猛", "羿", "夸",
	"炎", "岳", "风", "雷", "云", "泽", "苍", "玄",
	"砾", "岩", "松", "柏", "锋", "烈", "拓", "荒",
	"野", "猎", "弓", "盾", "炬", "垣", "鸿", "磐",
};

inline constexpr std::array<std::string_view, 32> FEMALE_GIVEN_NAMES = {
	"禾", "溪", "月", "灵", "瑶", "桑", "兰", "芷",
	"雪", "霞", "露", "萤", "竹", "薇", "荷", "柳",
	"羽", "音", "星", "岚", "湘", "沁", "苏", "葵",
	"苓", "菁", "萝", "蔓", "霓", "虹", "玉", "珠",
};

inline constexpr std::array<std::string_view, 24> YAO_PREFIXES = {
	"赤水", "黑山", "苍梧", "北冥", "幽谷", "血泽",
	"断崖", "寒渊", "焚林", "瘴海", "白骨", "雷泽",
	"狂风", "阴山", "大泽", "玄冥", "蚀月", "吞日",
	"裂地", "覆海", "枯木", "腐泉", "鬼哭", "荒冢",
};

inline constexpr std::array<std::string_view, 4> HERBIVORE_NAMES = {
	"鹿蜀", "羬羊", "麮", "狡",
};

inline constexpr std::array<std::string_view, 4> PREDATOR_NAMES = {
	"穷奇", "狰", "蛊雕", "饕餮",
};

inline constexpr std::array<std::string_view, 24> SOLAR_TERM_NAMES = {
	"立春", "雨水", "惊蛰", "春分", "清明", "谷雨",
	"立夏", "小满", "芒种", "夏至", "小暑", "大暑",
	"立秋", "处暑", "白露", "秋分", "寒露", "霜降",
	"立冬", "小雪", "大雪", "冬至", "小寒", "大寒",
};

} // namespace core::detail
