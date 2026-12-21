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
inline constexpr char kVersion[] = "1.8.9";

/// The text for Windows in the given language (kuro_i18n::LANG_*). Lines end with "\n\n".
inline const char* windowsText(int language) {
    switch (language) {
        case kuro_i18n::LANG_EN:
            return "• Fixes and improvements are taken from the official KuroCat project (versions 1.8.2–1.9.2):\n"
                   "— the cat gets dizzy only from a real fast shake of the pointer; while it hunts the pointer or plays with the red dot it simply opens its eyes wide;\n"
                   "— changing the skin by shaking is more reliable;\n"
                   "— in the OBS “hide desktop” mode the cat follows the pointer and behaves as usual, on every monitor;\n"
                   "— a tablet pen no longer disturbs the cat;\n"
                   "— key sounds and key icons follow remapped keys, and a held key is recognised correctly;\n"
                   "— the cat's window is dragged more smoothly;\n"
                   "— the purr has no rattle or clicks on virtual audio cables;\n"
                   "— the keyboard glow has four patterns, chosen by the “Glow pattern” list on the Interaction tab. The default stays as before: “One wave”.\n"
                   "\n"
                   "• An update with a choice of source. When a new release appears on GitHub, the “Update available” window offers to download it from the cloud folder (cloud01.gov35.ru) or from GitHub. The cat downloads the file, checks it against the SHA-256 GitHub published for that version, installs it and restarts; a file that does not match is never installed. The “Proxy for updates” field on the System tab is needed where GitHub is reachable only through a proxy.\n";
        case kuro_i18n::LANG_RU:
            return "• Исправления и улучшения взяты из официального проекта KuroCat (версии 1.8.2–1.9.2):\n"
                   "— головокружение у кота вызывает только настоящая быстрая тряска курсора; во время ловли курсора и игры с красной точкой кот просто широко открывает глаза;\n"
                   "— смена скина при встряске стала надёжнее;\n"
                   "— в режиме OBS «скрыть рабочий стол» кот следит за курсором и ведёт себя как обычно, на всех мониторах;\n"
                   "— перо планшета больше не мешает коту;\n"
                   "— звук и значки клавиш следуют за переназначенными клавишами, удержание клавиши распознаётся верно;\n"
                   "— окно кота перетаскивается плавнее;\n"
                   "— звук мурчания без хрипа и щелчков при работе с виртуальными звуковыми кабелями;\n"
                   "— у подсветки клавиатуры четыре режима; их выбирает список «Режим подсветки» на вкладке «Взаимодействие». По умолчанию остаётся прежний режим — «Одна волна (слева направо)».\n"
                   "\n"
                   "• Обновление с выбором источника. Когда на GitHub появляется новый выпуск, окно «Доступно обновление» предлагает скачать его из облачной папки (cloud01.gov35.ru) или с GitHub. Кот скачивает файл, проверяет его по контрольной сумме SHA-256, которую GitHub опубликовал для этой версии, устанавливает и перезапускается; файл, не совпавший с суммой, не устанавливается. Поле «Прокси для обновлений» на вкладке «Система» нужно там, где GitHub доступен только через прокси.\n";
        default:
            return "• 修复和改进取自 KuroCat 官方项目（1.8.2–1.9.2 版）：\n"
                   "— 只有鼠标指针真正快速晃动时小猫才会头晕；扑鼠标指针和玩红点时只是睁大眼睛；\n"
                   "— 晃动换肤更可靠；\n"
                   "— 在 OBS“隐藏桌面”模式下，小猫照常看着指针、照常行动，多显示器也一样；\n"
                   "— 数位板的笔不再干扰小猫；\n"
                   "— 按键音效和按键图标跟随重新映射的按键，按住按键能正确识别；\n"
                   "— 拖动小猫窗口更平滑；\n"
                   "— 虚拟声卡上呼噜声不再嘶哑和咔哒作响；\n"
                   "— 键盘灯光有四种模式，由“交互”页的“灯光模式”列表选择。默认仍是原来的“单波浪”。\n"
                   "\n"
                   "• 可选择来源的更新：GitHub 上出现新版本时，“有可用更新”窗口提供从云文件夹（cloud01.gov35.ru）或 GitHub 下载。小猫下载文件，按 GitHub 为该版本公布的 SHA-256 校验，安装并重新启动；校验不符的文件不会被安装。只有在通过代理才能访问 GitHub 的网络里，才需要“系统”页的“更新代理”栏。\n";
    }
}

/// The text for Linux in the given language. Linux has no look for updates, so its list has
/// only the first item, with the changes Linux received.
inline const char* linuxText(int language) {
    switch (language) {
        case kuro_i18n::LANG_EN:
            return "• Fixes and improvements are taken from the official KuroCat project (versions 1.8.2–1.9.2):\n"
                   "— the cat gets dizzy only from a real fast shake of the pointer; while it hunts the pointer or plays with the red dot it simply opens its eyes wide;\n"
                   "— changing the skin by shaking is more reliable;\n"
                   "— in the OBS “hide desktop” mode the cat follows the pointer and behaves as usual, on every monitor;\n"
                   "— a tablet pen no longer disturbs the cat, and the pointer position is tracked reliably on Wayland;\n"
                   "— the keys you press in a password field are not shown;\n"
                   "— the purr has no rattle or clicks on virtual audio cables;\n"
                   "— the keyboard glow has four patterns, chosen in Settings. The default stays as before: “One wave”.\n";
        case kuro_i18n::LANG_RU:
            return "• Исправления и улучшения взяты из официального проекта KuroCat (версии 1.8.2–1.9.2):\n"
                   "— головокружение у кота вызывает только настоящая быстрая тряска курсора; во время ловли курсора и игры с красной точкой кот просто широко открывает глаза;\n"
                   "— смена скина при встряске стала надёжнее;\n"
                   "— в режиме OBS «скрыть рабочий стол» кот следит за курсором и ведёт себя как обычно, на всех мониторах;\n"
                   "— перо планшета больше не мешает коту, а положение курсора на Wayland отслеживается надёжнее;\n"
                   "— клавиши, которые вы нажимаете в поле пароля, не показываются;\n"
                   "— звук мурчания без хрипа и щелчков при работе с виртуальными звуковыми кабелями;\n"
                   "— у подсветки клавиатуры четыре режима; режим выбирается в настройках. По умолчанию остаётся прежний режим — «Одна волна (слева направо)».\n";
        default:
            return "• 修复和改进取自 KuroCat 官方项目（1.8.2–1.9.2 版）：\n"
                   "— 只有鼠标指针真正快速晃动时小猫才会头晕；扑鼠标指针和玩红点时只是睁大眼睛；\n"
                   "— 晃动换肤更可靠；\n"
                   "— 在 OBS“隐藏桌面”模式下，小猫照常看着指针、照常行动，多显示器也一样；\n"
                   "— 数位板的笔不再干扰小猫，Wayland 上指针位置跟踪更可靠；\n"
                   "— 在密码框里按下的按键不会显示；\n"
                   "— 虚拟声卡上呼噜声不再嘶哑和咔哒作响；\n"
                   "— 键盘灯光有四种模式，在设置中选择。默认仍是原来的“单波浪”。\n";
    }
}

} // namespace kuro_changelog
