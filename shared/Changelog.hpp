// Changelog.hpp — the text of the window «Что нового» (What's New) of the current version.
//
// The window tells what changed in ONE version, the one named by kVersion, and nothing about the
// earlier ones: their lists are on the page of the releases. Until 1.8.9 the window showed one and
// the same list of everything that had changed since 1.8.0, whatever version it named.
//
// Windows and Linux have a list each, because one version changes different things on them; the
// macOS window keeps its own text in Sources/AppDelegate.swift, which cannot include this file.
// The three texts of a list are kept alike by tests/changelog.
//
// At a new version: change kVersion here together with the version of the platforms and write
// the new lists.
#pragma once

#include "UiLanguage.hpp"

namespace kuro_changelog {

/// The version these texts are for, written as the platforms write it (APP_VERSION).
inline constexpr char kVersion[] = "1.8.10";

/// The text for Windows in the given language (kuro_i18n::LANG_*). Lines end with "\n\n".
inline const char* windowsText(int language) {
    switch (language) {
        case kuro_i18n::LANG_EN:
            return "• Purring is off by default in new installations, as in the official KuroCat project. A copy installed earlier remembers its choice and purrs as before. To turn purring on, use the “Cat Purring” list on the Interaction tab.\n"
                   "\n"
                   "• The What's New window tells only about the changes of its own version. A long text can be scrolled with the mouse wheel, the scroll bar or the arrow keys.\n";
        case kuro_i18n::LANG_RU:
            return "• Мурчание для новых установок по умолчанию выключено — как в официальном проекте KuroCat. Ранее установленная копия помнит свой выбор и мурчит как прежде. Включить мурчание можно списком «Мурлыканье» на вкладке «Взаимодействие».\n"
                   "\n"
                   "• Окно «Что нового» рассказывает только об изменениях своей версии. Длинный текст можно прокрутить колесом мыши, полосой прокрутки или стрелками.\n";
        default:
            return "• 新安装的副本默认不发出呼噜声，与 KuroCat 官方项目一致。先前安装的副本会记住自己的选择，呼噜声和以前一样。要打开呼噜声，请在“互动”页的“呼噜声”列表中选择。\n"
                   "\n"
                   "• “更新日志”窗口只讲述本版本的变化。较长的文字可以用鼠标滚轮、滚动条或方向键滚动。\n";
    }
}

/// The text for Linux in the given language. Linux has no look for updates. Its packages of
/// 1.8.9 were never built, so the first paragraph of 1.8.10 repeats the changes Linux received
/// with the port from the official project.
inline const char* linuxText(int language) {
    switch (language) {
        case kuro_i18n::LANG_EN:
            return "• Fixes and improvements are taken from the official KuroCat project (versions 1.8.2–1.9.2); this is the first Linux package with them:\n"
                   "— the cat gets dizzy only from a real fast shake of the pointer; while it hunts the pointer or plays with the red dot it simply opens its eyes wide;\n"
                   "— changing the skin by shaking is more reliable;\n"
                   "— in the OBS “hide desktop” mode the cat follows the pointer and behaves as usual, on every monitor;\n"
                   "— a tablet pen no longer disturbs the cat, and the pointer position is tracked reliably on Wayland;\n"
                   "— the keys you press in a password field are not shown;\n"
                   "— the purr has no rattle or clicks on virtual audio cables;\n"
                   "— the keyboard glow has four patterns, chosen in Settings. The default stays as before: “One wave”.\n"
                   "\n"
                   "• Purring is off by default in new installations, as in the official KuroCat project. A copy installed earlier remembers its choice and purrs as before. To turn purring on, use the “Cat Purring” list in Settings.\n"
                   "\n"
                   "• The What's New window tells only about the changes of its own version; its size follows the text.\n";
        case kuro_i18n::LANG_RU:
            return "• Исправления и улучшения взяты из официального проекта KuroCat (версии 1.8.2–1.9.2); в пакетах Linux они появляются впервые:\n"
                   "— головокружение у кота вызывает только настоящая быстрая тряска курсора; во время ловли курсора и игры с красной точкой кот просто широко открывает глаза;\n"
                   "— смена скина при встряске стала надёжнее;\n"
                   "— в режиме OBS «скрыть рабочий стол» кот следит за курсором и ведёт себя как обычно, на всех мониторах;\n"
                   "— перо планшета больше не мешает коту, а положение курсора на Wayland отслеживается надёжнее;\n"
                   "— клавиши, которые вы нажимаете в поле пароля, не показываются;\n"
                   "— звук мурчания без хрипа и щелчков при работе с виртуальными звуковыми кабелями;\n"
                   "— у подсветки клавиатуры четыре режима; режим выбирается в настройках. По умолчанию остаётся прежний режим — «Одна волна (слева направо)».\n"
                   "\n"
                   "• Мурчание для новых установок по умолчанию выключено — как в официальном проекте KuroCat. Ранее установленная копия помнит свой выбор и мурчит как прежде. Включить мурчание можно списком «Мурлыканье» в настройках.\n"
                   "\n"
                   "• Окно «Что нового» рассказывает только об изменениях своей версии; его размер подстраивается под текст.\n";
        default:
            return "• 修复和改进取自 KuroCat 官方项目（1.8.2–1.9.2 版）；Linux 安装包首次包含这些变化：\n"
                   "— 只有鼠标指针真正快速晃动时小猫才会头晕；扑鼠标指针和玩红点时只是睁大眼睛；\n"
                   "— 晃动换肤更可靠；\n"
                   "— 在 OBS“隐藏桌面”模式下，小猫照常看着指针、照常行动，多显示器也一样；\n"
                   "— 数位板的笔不再干扰小猫，Wayland 上指针位置跟踪更可靠；\n"
                   "— 在密码框里按下的按键不会显示；\n"
                   "— 虚拟声卡上呼噜声不再嘶哑和咔哒作响；\n"
                   "— 键盘灯光有四种模式，在设置中选择。默认仍是原来的“单波浪”。\n"
                   "\n"
                   "• 新安装的副本默认不发出呼噜声，与 KuroCat 官方项目一致。先前安装的副本会记住自己的选择，呼噜声和以前一样。要打开呼噜声，请在设置的“呼噜声”列表中选择。\n"
                   "\n"
                   "• “更新日志”窗口只讲述本版本的变化，窗口大小随文字调整。\n";
    }
}

} // namespace kuro_changelog
