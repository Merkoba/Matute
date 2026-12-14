// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/color_themes.h"

#include <algorithm>

namespace matute::config {

namespace {

using namespace Qt::StringLiterals;

// Every theme, grouped as the GUI's menu shows them. The published schemes
// (Soft Dark, Vivid Dark, Light, most of Retro) use each project's own
// terminal colors; their selections are a tint of the scheme's accent at 40%
// (30% on light backgrounds), since Matute draws the selection over the
// text. Colors and Pastel are Matute's own: one dark and one light scheme
// per hue, built in OKLCH so every hue has the same contrast, with the ANSI
// colors leaning slightly toward the theme's hue. The phosphor themes are
// one hue in several shades. Palettes: black, red, green, yellow, blue,
// magenta, cyan, white, then the bright versions.
constexpr std::array kThemes = {
    ColorTheme{
        .name = "matute"_L1,
        .title = "Matute"_L1,
        .group = ""_L1,
        .foreground = 0xFFD7DAE0,
        .background = 0xFF0E1014,
        .cursor = 0xFFC8CCFF,
        .selection = 0x668A93FF,
        .palette = {
            0xFF1C1F26, 0xFFE26D75, 0xFF7FC98F, 0xFFE0B866, 0xFF6F9BF0, 0xFFB98EF0, 0xFF5FC4C9, 0xFFC9CCD4,
            0xFF4A4F5C, 0xFFF2858C, 0xFF98DDA6, 0xFFF0CC80, 0xFF8DB2FA, 0xFFC9A3F5, 0xFF7DD6DA, 0xFFEEF0F4,
        },
    },
    ColorTheme{
        .name = "catppuccin-frappe"_L1,
        .title = "Catppuccin Frappe"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFC6D0F5,
        .background = 0xFF303446,
        .cursor = 0xFFF2D5CF,
        .selection = 0x668CAAEE,
        .palette = {
            0xFF51576D, 0xFFE78284, 0xFFA6D189, 0xFFE5C890, 0xFF8CAAEE, 0xFFF4B8E4, 0xFF81C8BE, 0xFFB5BFE2,
            0xFF626880, 0xFFE78284, 0xFFA6D189, 0xFFE5C890, 0xFF8CAAEE, 0xFFF4B8E4, 0xFF81C8BE, 0xFFA5ADCE,
        },
    },
    ColorTheme{
        .name = "catppuccin-macchiato"_L1,
        .title = "Catppuccin Macchiato"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFCAD3F5,
        .background = 0xFF24273A,
        .cursor = 0xFFF4DBD6,
        .selection = 0x668AADF4,
        .palette = {
            0xFF494D64, 0xFFED8796, 0xFFA6DA95, 0xFFEED49F, 0xFF8AADF4, 0xFFF5BDE6, 0xFF8BD5CA, 0xFFB8C0E0,
            0xFF5B6078, 0xFFED8796, 0xFFA6DA95, 0xFFEED49F, 0xFF8AADF4, 0xFFF5BDE6, 0xFF8BD5CA, 0xFFA5ADCB,
        },
    },
    ColorTheme{
        .name = "catppuccin-mocha"_L1,
        .title = "Catppuccin Mocha"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFCDD6F4,
        .background = 0xFF1E1E2E,
        .cursor = 0xFFF5E0DC,
        .selection = 0x6689B4FA,
        .palette = {
            0xFF45475A, 0xFFF38BA8, 0xFFA6E3A1, 0xFFF9E2AF, 0xFF89B4FA, 0xFFF5C2E7, 0xFF94E2D5, 0xFFBAC2DE,
            0xFF585B70, 0xFFF38BA8, 0xFFA6E3A1, 0xFFF9E2AF, 0xFF89B4FA, 0xFFF5C2E7, 0xFF94E2D5, 0xFFA6ADC8,
        },
    },
    ColorTheme{
        .name = "everforest-dark"_L1,
        .title = "Everforest Dark"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFD3C6AA,
        .background = 0xFF2D353B,
        .cursor = 0xFFD3C6AA,
        .selection = 0x66A7C080,
        .palette = {
            0xFF475258, 0xFFE67E80, 0xFFA7C080, 0xFFDBBC7F, 0xFF7FBBB3, 0xFFD699B6, 0xFF83C092, 0xFFD3C6AA,
            0xFF859289, 0xFFE67E80, 0xFFA7C080, 0xFFDBBC7F, 0xFF7FBBB3, 0xFFD699B6, 0xFF83C092, 0xFFE4DCC4,
        },
    },
    ColorTheme{
        .name = "gruvbox-dark"_L1,
        .title = "Gruvbox Dark"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFEBDBB2,
        .background = 0xFF282828,
        .cursor = 0xFFEBDBB2,
        .selection = 0x66928374,
        .palette = {
            0xFF282828, 0xFFCC241D, 0xFF98971A, 0xFFD79921, 0xFF458588, 0xFFB16286, 0xFF689D6A, 0xFFA89984,
            0xFF928374, 0xFFFB4934, 0xFFB8BB26, 0xFFFABD2F, 0xFF83A598, 0xFFD3869B, 0xFF8EC07C, 0xFFEBDBB2,
        },
    },
    ColorTheme{
        .name = "kanagawa"_L1,
        .title = "Kanagawa"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFDCD7BA,
        .background = 0xFF1F1F28,
        .cursor = 0xFFC8C093,
        .selection = 0x667E9CD8,
        .palette = {
            0xFF16161D, 0xFFC34043, 0xFF76946A, 0xFFC0A36E, 0xFF7E9CD8, 0xFF957FB8, 0xFF6A9589, 0xFFC8C093,
            0xFF727169, 0xFFE82424, 0xFF98BB6C, 0xFFE6C384, 0xFF7FB4CA, 0xFF938AA9, 0xFF7AA89F, 0xFFDCD7BA,
        },
    },
    ColorTheme{
        .name = "nord"_L1,
        .title = "Nord"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFD8DEE9,
        .background = 0xFF2E3440,
        .cursor = 0xFFD8DEE9,
        .selection = 0x6681A1C1,
        .palette = {
            0xFF3B4252, 0xFFBF616A, 0xFFA3BE8C, 0xFFEBCB8B, 0xFF81A1C1, 0xFFB48EAD, 0xFF88C0D0, 0xFFE5E9F0,
            0xFF4C566A, 0xFFBF616A, 0xFFA3BE8C, 0xFFEBCB8B, 0xFF81A1C1, 0xFFB48EAD, 0xFF8FBCBB, 0xFFECEFF4,
        },
    },
    ColorTheme{
        .name = "palenight"_L1,
        .title = "Palenight"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFA6ACCD,
        .background = 0xFF292D3E,
        .cursor = 0xFFFFCB6B,
        .selection = 0x6682AAFF,
        .palette = {
            0xFF3A3F58, 0xFFF07178, 0xFFC3E88D, 0xFFFFCB6B, 0xFF82AAFF, 0xFFC792EA, 0xFF89DDFF, 0xFFD0D0D0,
            0xFF676E95, 0xFFF07178, 0xFFC3E88D, 0xFFFFCB6B, 0xFF82AAFF, 0xFFC792EA, 0xFF89DDFF, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "rose-pine"_L1,
        .title = "Rose Pine"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFE0DEF4,
        .background = 0xFF191724,
        .cursor = 0xFFEBBCBA,
        .selection = 0x66C4A7E7,
        .palette = {
            0xFF26233A, 0xFFEB6F92, 0xFF31748F, 0xFFF6C177, 0xFF9CCFD8, 0xFFC4A7E7, 0xFFEBBCBA, 0xFFE0DEF4,
            0xFF6E6A86, 0xFFEB6F92, 0xFF31748F, 0xFFF6C177, 0xFF9CCFD8, 0xFFC4A7E7, 0xFFEBBCBA, 0xFFE0DEF4,
        },
    },
    ColorTheme{
        .name = "rose-pine-moon"_L1,
        .title = "Rose Pine Moon"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFE0DEF4,
        .background = 0xFF232136,
        .cursor = 0xFFEA9A97,
        .selection = 0x66C4A7E7,
        .palette = {
            0xFF393552, 0xFFEB6F92, 0xFF3E8FB0, 0xFFF6C177, 0xFF9CCFD8, 0xFFC4A7E7, 0xFFEA9A97, 0xFFE0DEF4,
            0xFF6E6A86, 0xFFEB6F92, 0xFF3E8FB0, 0xFFF6C177, 0xFF9CCFD8, 0xFFC4A7E7, 0xFFEA9A97, 0xFFE0DEF4,
        },
    },
    ColorTheme{
        .name = "tokyo-night-storm"_L1,
        .title = "Tokyo Night Storm"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFC0CAF5,
        .background = 0xFF24283B,
        .cursor = 0xFFC0CAF5,
        .selection = 0x667AA2F7,
        .palette = {
            0xFF1D202F, 0xFFF7768E, 0xFF9ECE6A, 0xFFE0AF68, 0xFF7AA2F7, 0xFFBB9AF7, 0xFF7DCFFF, 0xFFA9B1D6,
            0xFF414868, 0xFFF7768E, 0xFF9ECE6A, 0xFFE0AF68, 0xFF7AA2F7, 0xFFBB9AF7, 0xFF7DCFFF, 0xFFC0CAF5,
        },
    },
    ColorTheme{
        .name = "zenburn"_L1,
        .title = "Zenburn"_L1,
        .group = "Soft Dark"_L1,
        .foreground = 0xFFDCDCCC,
        .background = 0xFF3F3F3F,
        .cursor = 0xFFDCDCCC,
        .selection = 0x668CD0D3,
        .palette = {
            0xFF4D4D4D, 0xFF705050, 0xFF60B48A, 0xFFF0DFAF, 0xFF506070, 0xFFDC8CC3, 0xFF8CD0D3, 0xFFDCDCCC,
            0xFF709080, 0xFFDCA3A3, 0xFFC3BF9F, 0xFFE0CF9F, 0xFF94BFF3, 0xFFEC93D3, 0xFF93E0E3, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "ayu-dark"_L1,
        .title = "Ayu Dark"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFB3B1AD,
        .background = 0xFF0A0E14,
        .cursor = 0xFFE6B450,
        .selection = 0x6653BDFA,
        .palette = {
            0xFF01060E, 0xFFEA6C73, 0xFF91B362, 0xFFF9AF4F, 0xFF53BDFA, 0xFFFAE994, 0xFF90E1C6, 0xFFC7C7C7,
            0xFF686868, 0xFFF07178, 0xFFC2D94C, 0xFFFFB454, 0xFF59C2FF, 0xFFFFEE99, 0xFF95E6CB, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "ayu-mirage"_L1,
        .title = "Ayu Mirage"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFCBCCC6,
        .background = 0xFF1F2430,
        .cursor = 0xFFFFCC66,
        .selection = 0x666DCBFA,
        .palette = {
            0xFF191E2A, 0xFFED8274, 0xFFA6CC70, 0xFFFAD07B, 0xFF6DCBFA, 0xFFCFBAFA, 0xFF90E1C6, 0xFFC7C7C7,
            0xFF686868, 0xFFF28779, 0xFFBAE67E, 0xFFFFD580, 0xFF73D0FF, 0xFFD4BFFF, 0xFF95E6CB, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "dracula"_L1,
        .title = "Dracula"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFF8F8F2,
        .background = 0xFF282A36,
        .cursor = 0xFFF8F8F2,
        .selection = 0x666272A4,
        .palette = {
            0xFF21222C, 0xFFFF5555, 0xFF50FA7B, 0xFFF1FA8C, 0xFFBD93F9, 0xFFFF79C6, 0xFF8BE9FD, 0xFFF8F8F2,
            0xFF6272A4, 0xFFFF6E6E, 0xFF69FF94, 0xFFFFFFA5, 0xFFD6ACFF, 0xFFFF92DF, 0xFFA4FFFF, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "github-dark"_L1,
        .title = "GitHub Dark"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFC9D1D9,
        .background = 0xFF0D1117,
        .cursor = 0xFF58A6FF,
        .selection = 0x6658A6FF,
        .palette = {
            0xFF484F58, 0xFFFF7B72, 0xFF3FB950, 0xFFD29922, 0xFF58A6FF, 0xFFBC8CFF, 0xFF39C5CF, 0xFFB1BAC4,
            0xFF6E7681, 0xFFFFA198, 0xFF56D364, 0xFFE3B341, 0xFF79C0FF, 0xFFD2A8FF, 0xFF56D4DD, 0xFFF0F6FC,
        },
    },
    ColorTheme{
        .name = "monokai"_L1,
        .title = "Monokai"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFF8F8F2,
        .background = 0xFF272822,
        .cursor = 0xFFF8F8F0,
        .selection = 0x66AE81FF,
        .palette = {
            0xFF3E3D32, 0xFFF92672, 0xFFA6E22E, 0xFFE6DB74, 0xFF66D9EF, 0xFFAE81FF, 0xFFA1EFE4, 0xFFF8F8F2,
            0xFF75715E, 0xFFF92672, 0xFFA6E22E, 0xFFE6DB74, 0xFF66D9EF, 0xFFAE81FF, 0xFFA1EFE4, 0xFFF9F8F5,
        },
    },
    ColorTheme{
        .name = "night-owl"_L1,
        .title = "Night Owl"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFD6DEEB,
        .background = 0xFF011627,
        .cursor = 0xFF80A4C2,
        .selection = 0x6682AAFF,
        .palette = {
            0xFF1D3B53, 0xFFEF5350, 0xFF22DA6E, 0xFFADDB67, 0xFF82AAFF, 0xFFC792EA, 0xFF21C7A8, 0xFFD6DEEB,
            0xFF575656, 0xFFEF5350, 0xFF22DA6E, 0xFFFFEB95, 0xFF82AAFF, 0xFFC792EA, 0xFF7FDBCA, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "one-dark"_L1,
        .title = "One Dark"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFABB2BF,
        .background = 0xFF282C34,
        .cursor = 0xFF528BFF,
        .selection = 0x66528BFF,
        .palette = {
            0xFF3F4451, 0xFFE06C75, 0xFF98C379, 0xFFE5C07B, 0xFF61AFEF, 0xFFC678DD, 0xFF56B6C2, 0xFFABB2BF,
            0xFF5C6370, 0xFFE06C75, 0xFF98C379, 0xFFE5C07B, 0xFF61AFEF, 0xFFC678DD, 0xFF56B6C2, 0xFFD7DAE0,
        },
    },
    ColorTheme{
        .name = "solarized-dark"_L1,
        .title = "Solarized Dark"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFF839496,
        .background = 0xFF002B36,
        .cursor = 0xFF93A1A1,
        .selection = 0x66268BD2,
        .palette = {
            0xFF073642, 0xFFDC322F, 0xFF859900, 0xFFB58900, 0xFF268BD2, 0xFFD33682, 0xFF2AA198, 0xFFEEE8D5,
            0xFF002B36, 0xFFCB4B16, 0xFF586E75, 0xFF657B83, 0xFF839496, 0xFF6C71C4, 0xFF93A1A1, 0xFFFDF6E3,
        },
    },
    ColorTheme{
        .name = "tokyo-night"_L1,
        .title = "Tokyo Night"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFC0CAF5,
        .background = 0xFF1A1B26,
        .cursor = 0xFFC0CAF5,
        .selection = 0x667AA2F7,
        .palette = {
            0xFF15161E, 0xFFF7768E, 0xFF9ECE6A, 0xFFE0AF68, 0xFF7AA2F7, 0xFFBB9AF7, 0xFF7DCFFF, 0xFFA9B1D6,
            0xFF414868, 0xFFF7768E, 0xFF9ECE6A, 0xFFE0AF68, 0xFF7AA2F7, 0xFFBB9AF7, 0xFF7DCFFF, 0xFFC0CAF5,
        },
    },
    ColorTheme{
        .name = "tomorrow-night"_L1,
        .title = "Tomorrow Night"_L1,
        .group = "Vivid Dark"_L1,
        .foreground = 0xFFC5C8C6,
        .background = 0xFF1D1F21,
        .cursor = 0xFFC5C8C6,
        .selection = 0x6681A2BE,
        .palette = {
            0xFF282A2E, 0xFFCC6666, 0xFFB5BD68, 0xFFF0C674, 0xFF81A2BE, 0xFFB294BB, 0xFF8ABEB7, 0xFFC5C8C6,
            0xFF969896, 0xFFCC6666, 0xFFB5BD68, 0xFFF0C674, 0xFF81A2BE, 0xFFB294BB, 0xFF8ABEB7, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "ayu-light"_L1,
        .title = "Ayu Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF5C6773,
        .background = 0xFFFAFAFA,
        .cursor = 0xFFFF6A00,
        .selection = 0x4D41A6D9,
        .palette = {
            0xFF000000, 0xFFFF3333, 0xFF86B300, 0xFFF29718, 0xFF41A6D9, 0xFFF07178, 0xFF4DBF99, 0xFFFFFFFF,
            0xFF323232, 0xFFFF6565, 0xFFB8E532, 0xFFFFC94A, 0xFF73D8FF, 0xFFFFA3AA, 0xFF7FF1CB, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "catppuccin-latte"_L1,
        .title = "Catppuccin Latte"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF4C4F69,
        .background = 0xFFEFF1F5,
        .cursor = 0xFFDC8A78,
        .selection = 0x4D1E66F5,
        .palette = {
            0xFF5C5F77, 0xFFD20F39, 0xFF40A02B, 0xFFDF8E1D, 0xFF1E66F5, 0xFFEA76CB, 0xFF179299, 0xFFACB0BE,
            0xFF6C6F85, 0xFFD20F39, 0xFF40A02B, 0xFFDF8E1D, 0xFF1E66F5, 0xFFEA76CB, 0xFF179299, 0xFFBCC0CC,
        },
    },
    ColorTheme{
        .name = "everforest-light"_L1,
        .title = "Everforest Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF5C6A72,
        .background = 0xFFFDF6E3,
        .cursor = 0xFF5C6A72,
        .selection = 0x4D8DA101,
        .palette = {
            0xFF5C6A72, 0xFFF85552, 0xFF8DA101, 0xFFDFA000, 0xFF3A94C5, 0xFFDF69BA, 0xFF35A77C, 0xFFE0DCC7,
            0xFF829181, 0xFFF85552, 0xFF8DA101, 0xFFDFA000, 0xFF3A94C5, 0xFFDF69BA, 0xFF35A77C, 0xFFF4F0D9,
        },
    },
    ColorTheme{
        .name = "github-light"_L1,
        .title = "GitHub Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF24292F,
        .background = 0xFFFFFFFF,
        .cursor = 0xFF0969DA,
        .selection = 0x4D0969DA,
        .palette = {
            0xFF24292F, 0xFFCF222E, 0xFF116329, 0xFF4D2D00, 0xFF0969DA, 0xFF8250DF, 0xFF1B7C83, 0xFF6E7781,
            0xFF57606A, 0xFFA40E26, 0xFF1A7F37, 0xFF633C01, 0xFF218BFF, 0xFFA475F9, 0xFF3192AA, 0xFF8C959F,
        },
    },
    ColorTheme{
        .name = "gruvbox-light"_L1,
        .title = "Gruvbox Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF3C3836,
        .background = 0xFFFBF1C7,
        .cursor = 0xFF3C3836,
        .selection = 0x4D928374,
        .palette = {
            0xFFFBF1C7, 0xFFCC241D, 0xFF98971A, 0xFFD79921, 0xFF458588, 0xFFB16286, 0xFF689D6A, 0xFF7C6F64,
            0xFF928374, 0xFF9D0006, 0xFF79740E, 0xFFB57614, 0xFF076678, 0xFF8F3F71, 0xFF427B58, 0xFF3C3836,
        },
    },
    ColorTheme{
        .name = "one-light"_L1,
        .title = "One Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF383A42,
        .background = 0xFFFAFAFA,
        .cursor = 0xFF526FFF,
        .selection = 0x4D4078F2,
        .palette = {
            0xFF383A42, 0xFFE45649, 0xFF50A14F, 0xFFC18401, 0xFF4078F2, 0xFFA626A4, 0xFF0184BC, 0xFFA0A1A7,
            0xFF696C77, 0xFFE45649, 0xFF50A14F, 0xFFC18401, 0xFF4078F2, 0xFFA626A4, 0xFF0184BC, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "rose-pine-dawn"_L1,
        .title = "Rose Pine Dawn"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF575279,
        .background = 0xFFFAF4ED,
        .cursor = 0xFFD7827E,
        .selection = 0x4D907AA9,
        .palette = {
            0xFFF2E9E1, 0xFFB4637A, 0xFF286983, 0xFFEA9D34, 0xFF56949F, 0xFF907AA9, 0xFFD7827E, 0xFF575279,
            0xFF9893A5, 0xFFB4637A, 0xFF286983, 0xFFEA9D34, 0xFF56949F, 0xFF907AA9, 0xFFD7827E, 0xFF575279,
        },
    },
    ColorTheme{
        .name = "solarized-light"_L1,
        .title = "Solarized Light"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF657B83,
        .background = 0xFFFDF6E3,
        .cursor = 0xFF586E75,
        .selection = 0x4D268BD2,
        .palette = {
            0xFF073642, 0xFFDC322F, 0xFF859900, 0xFFB58900, 0xFF268BD2, 0xFFD33682, 0xFF2AA198, 0xFFEEE8D5,
            0xFF002B36, 0xFFCB4B16, 0xFF586E75, 0xFF657B83, 0xFF839496, 0xFF6C71C4, 0xFF93A1A1, 0xFFFDF6E3,
        },
    },
    ColorTheme{
        .name = "tokyo-night-day"_L1,
        .title = "Tokyo Night Day"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF3760BF,
        .background = 0xFFE1E2E7,
        .cursor = 0xFF3760BF,
        .selection = 0x4D2E7DE9,
        .palette = {
            0xFFB4B5B9, 0xFFF52A65, 0xFF587539, 0xFF8C6C3E, 0xFF2E7DE9, 0xFF9854F1, 0xFF007197, 0xFF6172B0,
            0xFFA1A6C5, 0xFFF52A65, 0xFF587539, 0xFF8C6C3E, 0xFF2E7DE9, 0xFF9854F1, 0xFF007197, 0xFF3760BF,
        },
    },
    ColorTheme{
        .name = "tomorrow"_L1,
        .title = "Tomorrow"_L1,
        .group = "Light"_L1,
        .foreground = 0xFF4D4D4C,
        .background = 0xFFFFFFFF,
        .cursor = 0xFF4D4D4C,
        .selection = 0x4D4271AE,
        .palette = {
            0xFF000000, 0xFFC82829, 0xFF718C00, 0xFFEAB700, 0xFF4271AE, 0xFF8959A8, 0xFF3E999F, 0xFFD6D6D6,
            0xFF8E908C, 0xFFC82829, 0xFF718C00, 0xFFEAB700, 0xFF4271AE, 0xFF8959A8, 0xFF3E999F, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "ruby"_L1,
        .title = "Ruby"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFEED8D9,
        .background = 0xFF1C0B0C,
        .cursor = 0xFFFE9FA6,
        .selection = 0x66EC7380,
        .palette = {
            0xFF311E1F, 0xFFEF8988, 0xFF8DBB66, 0xFFD5A143, 0xFF95A3F9, 0xFFD68DD2, 0xFF30BCE2, 0xFFD7C6C6,
            0xFF685153, 0xFFFDABA8, 0xFFA4D67B, 0xFFF1BA59, 0xFFB3C0FF, 0xFFF2A5EE, 0xFF51D6FD, 0xFFFAEFEF,
        },
    },
    ColorTheme{
        .name = "ember"_L1,
        .title = "Ember"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFEDDAD0,
        .background = 0xFF1B0C05,
        .cursor = 0xFFFEA577,
        .selection = 0x66E87E42,
        .palette = {
            0xFF302017, 0xFFEF8A82, 0xFF86BD6B, 0xFFD1A342, 0xFF9BA2F8, 0xFFD98CCD, 0xFF29C4B0, 0xFFD6C7C0,
            0xFF67534A, 0xFFFEABA4, 0xFF9DD781, 0xFFEDBC58, 0xFFB8BEFE, 0xFFF6A4E9, 0xFF46DFCA, 0xFFF9F0EB,
        },
    },
    ColorTheme{
        .name = "cocoa"_L1,
        .title = "Cocoa"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFE7DCD1,
        .background = 0xFF170E06,
        .cursor = 0xFFEAB179,
        .selection = 0x66CE8F4E,
        .palette = {
            0xFF2C2219, 0xFFEF8A7F, 0xFF82BD6E, 0xFFCFA441, 0xFF9EA1F8, 0xFFDB8CCB, 0xFF25C4B3, 0xFFD2C9C1,
            0xFF61564B, 0xFFFDACA2, 0xFF99D884, 0xFFEABD57, 0xFFBABEFE, 0xFFF8A3E6, 0xFF43DFCD, 0xFFF6F1EC,
        },
    },
    ColorTheme{
        .name = "honey"_L1,
        .title = "Honey"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFE4DECC,
        .background = 0xFF151002,
        .cursor = 0xFFDCBB50,
        .selection = 0x66BE9A07,
        .palette = {
            0xFF292413, 0xFFEF8B7B, 0xFF7DBE73, 0xFFCBA641, 0xFF5AB4F2, 0xFFDD8BC7, 0xFF1DC4B8, 0xFFCFCABC,
            0xFF5E5845, 0xFFFDAC9E, 0xFF93D989, 0xFFE7BF57, 0xFF89CCFE, 0xFFFAA3E2, 0xFF3EDFD2, 0xFFF5F2E9,
        },
    },
    ColorTheme{
        .name = "olive"_L1,
        .title = "Olive"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFDCE1CE,
        .background = 0xFF0F1204,
        .cursor = 0xFFB6C963,
        .selection = 0x6697AA27,
        .palette = {
            0xFF232615, 0xFFEF8C76, 0xFF77BF78, 0xFFC8A841, 0xFF60B2F4, 0xFFE08AC3, 0xFF16C3BC, 0xFFC9CDBE,
            0xFF565B48, 0xFFFFAC99, 0xFF8DDA8E, 0xFFE3C157, 0xFF8FCBFD, 0xFFFDA2DE, 0xFF3ADFD7, 0xFFF1F3EA,
        },
    },
    ColorTheme{
        .name = "forest"_L1,
        .title = "Forest"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFD3E3D5,
        .background = 0xFF061409,
        .cursor = 0xFF7CD591,
        .selection = 0x664CB86A,
        .palette = {
            0xFF19281C, 0xFFEE8D71, 0xFF70C07D, 0xFFC3AA42, 0xFF67B1F6, 0xFFB997ED, 0xFF0EC3C2, 0xFFC2CEC4,
            0xFF4C5D4F, 0xFFFEAD95, 0xFF86DB94, 0xFFDEC358, 0xFF94CAFF, 0xFFD0B4FE, 0xFF37DEDD, 0xFFECF4EE,
        },
    },
    ColorTheme{
        .name = "lagoon"_L1,
        .title = "Lagoon"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFCCE4E3,
        .background = 0xFF001415,
        .cursor = 0xFF2AD7D7,
        .selection = 0x660DB5B5,
        .palette = {
            0xFF112928, 0xFFEC8F69, 0xFF65C286, 0xFFBCAD44, 0xFF71AEF8, 0xFFBF95E9, 0xFF08C2C9, 0xFFBCCFCE,
            0xFF445E5D, 0xFFFFAD8D, 0xFF7BDD9D, 0xFFD7C65A, 0xFF9CC8FE, 0xFFD7B1FE, 0xFF34DDE4, 0xFFE9F4F4,
        },
    },
    ColorTheme{
        .name = "ocean"_L1,
        .title = "Ocean"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFD1E0EE,
        .background = 0xFF05121D,
        .cursor = 0xFF82C5FE,
        .selection = 0x663BA6F5,
        .palette = {
            0xFF172632, 0xFFEC889F, 0xFF59C38F, 0xFFB4B049, 0xFF7CABF9, 0xFFC693E3, 0xFF0EC1D1, 0xFFC0CCD7,
            0xFF4A5A68, 0xFFFDA8BA, 0xFF70DEA6, 0xFFCECA5E, 0xFFA2C5FF, 0xFFE0ACFF, 0xFF36DCEC, 0xFFEBF3FA,
        },
    },
    ColorTheme{
        .name = "indigo"_L1,
        .title = "Indigo"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFD9DDEF,
        .background = 0xFF0D0F1E,
        .cursor = 0xFFABB9FD,
        .selection = 0x668494FA,
        .palette = {
            0xFF202333, 0xFFED889A, 0xFF52C394, 0xFFDF9A4C, 0xFF82A9FA, 0xFFCA91E0, 0xFF15C0D5, 0xFFC6CAD8,
            0xFF535769, 0xFFFEA8B6, 0xFF68DEAC, 0xFFFCB361, 0xFFA7C4FD, 0xFFE5A9FD, 0xFF39DBF1, 0xFFEFF1FA,
        },
    },
    ColorTheme{
        .name = "amethyst"_L1,
        .title = "Amethyst"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFE2DAEC,
        .background = 0xFF140D1B,
        .cursor = 0xFFD1A9FF,
        .selection = 0x66B484E8,
        .palette = {
            0xFF272030, 0xFFEE8895, 0xFF4AC49A, 0xFFDC9C49, 0xFF88A8FA, 0xFFCE90DC, 0xFF1DBFD9, 0xFFCDC7D5,
            0xFF5C5466, 0xFFFFA9B2, 0xFF61DFB2, 0xFFF9B55E, 0xFFABC3FD, 0xFFE9A8F8, 0xFF3DDAF6, 0xFFF3F0F8,
        },
    },
    ColorTheme{
        .name = "orchid"_L1,
        .title = "Orchid"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFEBD8E2,
        .background = 0xFF1A0B13,
        .cursor = 0xFFF99BD1,
        .selection = 0x66DE75B4,
        .palette = {
            0xFF2F1E27, 0xFFEF898D, 0xFF93BA61, 0xFFD89F45, 0xFF8FA5FA, 0xFFD28FD6, 0xFF28BDDE, 0xFFD5C6CD,
            0xFF65525C, 0xFFFDAAAD, 0xFFABD476, 0xFFF5B85B, 0xFFB0C1FD, 0xFFEEA6F3, 0xFF44D8FB, 0xFFF8EFF4,
        },
    },
    ColorTheme{
        .name = "slate"_L1,
        .title = "Slate"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFD9DFE5,
        .background = 0xFF0C1116,
        .cursor = 0xFFA2C1E3,
        .selection = 0x667FA2C7,
        .palette = {
            0xFF1F252A, 0xFFED889E, 0xFF58C390, 0xFFB3B049, 0xFF7DABF9, 0xFFC793E3, 0xFF0FC1D1, 0xFFC6CBD0,
            0xFF53595F, 0xFFFDA8BA, 0xFF6EDEA7, 0xFFCDCA5F, 0xFFA3C5FF, 0xFFE1ABFE, 0xFF37DCED, 0xFFEFF2F5,
        },
    },
    ColorTheme{
        .name = "graphite"_L1,
        .title = "Graphite"_L1,
        .group = "Colors"_L1,
        .foreground = 0xFFDEDEDE,
        .background = 0xFF101010,
        .cursor = 0xFFBEBEBE,
        .selection = 0x669E9E9E,
        .palette = {
            0xFF242424, 0xFFD49999, 0xFF9CB486, 0xFFC4A679, 0xFF9CA8D8, 0xFFC39CC2, 0xFF77B6C9, 0xFFCACACA,
            0xFF585858, 0xFFF4B0AF, 0xFFB3CF98, 0xFFE1BE89, 0xFFB3C1F9, 0xFFE0B2E0, 0xFF87D1E8, 0xFFF2F2F2,
        },
    },
    ColorTheme{
        .name = "blush"_L1,
        .title = "Blush"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF482D31,
        .background = 0xFFFDF0F1,
        .cursor = 0xFFBB3F5C,
        .selection = 0x4DCF5971,
        .palette = {
            0xFF3B282A, 0xFFB9454A, 0xFF498313, 0xFF946900, 0xFF5667C8, 0xFF9D4D9F, 0xFF017F97, 0xFFB69DA0,
            0xFF796265, 0xFFA1182B, 0xFF366704, 0xFF735103, 0xFF3C49B5, 0xFF862988, 0xFF016376, 0xFFE4C9CC,
        },
    },
    ColorTheme{
        .name = "peach"_L1,
        .title = "Peach"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF463021,
        .background = 0xFFFEF1E8,
        .cursor = 0xFFAC5701,
        .selection = 0x4DC9690C,
        .palette = {
            0xFF3A2A1F, 0xFFB94642, 0xFF3D8523, 0xFF8F6B0A, 0xFF5E65C7, 0xFFA14B99, 0xFF0E8379, 0xFFB4A093,
            0xFF776559, 0xFFA21A20, 0xFF266904, 0xFF705301, 0xFF4546B4, 0xFF8A2682, 0xFF0B665E, 0xFFE1CCBF,
        },
    },
    ColorTheme{
        .name = "lemon"_L1,
        .title = "Lemon"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF3A361D,
        .background = 0xFFF7F4E4,
        .cursor = 0xFF817208,
        .selection = 0x4D98870C,
        .palette = {
            0xFF312E1D, 0xFFB94739, 0xFF2F872F, 0xFF8B6D08, 0xFF0977BC, 0xFFA54A93, 0xFF05837E, 0xFFA9A590,
            0xFF6D6A56, 0xFFA21C11, 0xFF066B0E, 0xFF6D5500, 0xFF005C95, 0xFF8D247B, 0xFF056662, 0xFFD5D2BC,
        },
    },
    ColorTheme{
        .name = "mint"_L1,
        .title = "Mint"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF223C2E,
        .background = 0xFFE8F8EE,
        .cursor = 0xFF028758,
        .selection = 0x4D0C9F69,
        .palette = {
            0xFF203329, 0xFFB8492C, 0xFF0E883C, 0xFF86700A, 0xFF1B73C5, 0xFF8756B6, 0xFF008283, 0xFF95AB9E,
            0xFF5A6F63, 0xFF9D2800, 0xFF076A2D, 0xFF685701, 0xFF05599F, 0xFF7034A1, 0xFF016566, 0xFFC1D7CA,
        },
    },
    ColorTheme{
        .name = "aqua"_L1,
        .title = "Aqua"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF193B3F,
        .background = 0xFFE3F8FA,
        .cursor = 0xFF0A818B,
        .selection = 0x4D0098A4,
        .palette = {
            0xFF1B3235, 0xFFB54467, 0xFF06884A, 0xFF827201, 0xFF2E71C7, 0xFF8D54B2, 0xFF128187, 0xFF90AAAD,
            0xFF556E71, 0xFF9E174C, 0xFF076A39, 0xFF655804, 0xFF0155AD, 0xFF75329D, 0xFF016569, 0xFFBBD7DA,
        },
    },
    ColorTheme{
        .name = "sky"_L1,
        .title = "Sky"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF233849,
        .background = 0xFFECF5FD,
        .cursor = 0xFF0877BB,
        .selection = 0x4D168DD9,
        .palette = {
            0xFF21303C, 0xFFB74460, 0xFF0D8754, 0xFF7D7407, 0xFF3A6EC8, 0xFF9152AD, 0xFF00818B, 0xFF96A7B7,
            0xFF5B6B79, 0xFF9F1745, 0xFF066940, 0xFF615A07, 0xFF1451B5, 0xFF793098, 0xFF02646C, 0xFFC1D4E4,
        },
    },
    ColorTheme{
        .name = "lavender"_L1,
        .title = "Lavender"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF373148,
        .background = 0xFFF4F1FF,
        .cursor = 0xFF7A59C3,
        .selection = 0x4D8E71D6,
        .palette = {
            0xFF2F2B3B, 0xFFB84458, 0xFF06865D, 0xFF99650B, 0xFF466CC8, 0xFF9650A8, 0xFF05808F, 0xFFA5A1B6,
            0xFF6A6679, 0xFFA0163B, 0xFF066948, 0xFF794E00, 0xFF294DB5, 0xFF7F2D92, 0xFF056470, 0xFFD2CEE3,
        },
    },
    ColorTheme{
        .name = "lilac"_L1,
        .title = "Lilac"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF422E3E,
        .background = 0xFFFEEEF9,
        .cursor = 0xFFA74696,
        .selection = 0x4DBB5FAA,
        .palette = {
            0xFF372834, 0xFFB84451, 0xFF528200, 0xFF976704, 0xFF4F69C8, 0xFF9A4EA3, 0xFF0D7F93, 0xFFB19EAC,
            0xFF746370, 0xFFA11733, 0xFF3E6500, 0xFF755006, 0xFF344BB5, 0xFF822B8D, 0xFF0A6372, 0xFFDECAD9,
        },
    },
    ColorTheme{
        .name = "paper"_L1,
        .title = "Paper"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF39352D,
        .background = 0xFFF6F3EE,
        .cursor = 0xFF836E4C,
        .selection = 0x4D978362,
        .palette = {
            0xFF312D28, 0xFFB9473D, 0xFF36862A, 0xFF8D6C09, 0xFF6263C6, 0xFFA34A95, 0xFF09837C, 0xFFA8A49D,
            0xFF6C6862, 0xFFA21B18, 0xFF156B03, 0xFF6E5400, 0xFF4A44B3, 0xFF8C257E, 0xFF086660, 0xFFD5D0C9,
        },
    },
    ColorTheme{
        .name = "chalk"_L1,
        .title = "Chalk"_L1,
        .group = "Pastel"_L1,
        .foreground = 0xFF353535,
        .background = 0xFFF3F3F3,
        .cursor = 0xFF717171,
        .selection = 0x4D868686,
        .palette = {
            0xFF2E2E2E, 0xFF9B5E5E, 0xFF5F7C4A, 0xFF8B6C38, 0xFF616FA1, 0xFF8A618B, 0xFF2F7D8F, 0xFFA4A4A4,
            0xFF696969, 0xFF834243, 0xFF43632B, 0xFF73510D, 0xFF46548A, 0xFF724573, 0xFF006375, 0xFFD1D1D1,
        },
    },
    ColorTheme{
        .name = "phosphor-amber"_L1,
        .title = "Phosphor Amber"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFFFFBD59,
        .background = 0xFF0E0600,
        .cursor = 0xFFFECF8D,
        .selection = 0x59FBAC12,
        .palette = {
            0xFF2D1B00, 0xFFA46E01, 0xFFDA950B, 0xFFFBAC12, 0xFFBB7E05, 0xFFCA8907, 0xFFEBA00E, 0xFFFEC675,
            0xFF6F4A06, 0xFFCA8907, 0xFFFFB334, 0xFFFED7A1, 0xFFE29A0C, 0xFFF3A610, 0xFFFEC675, 0xFFFFEBD2,
        },
    },
    ColorTheme{
        .name = "phosphor-green"_L1,
        .title = "Phosphor Green"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFF6FEA77,
        .background = 0xFF020A02,
        .cursor = 0xFF7CF784,
        .selection = 0x5961DC6B,
        .palette = {
            0xFF0E2510, 0xFF1D9330, 0xFF54BF5C, 0xFF6FDA75, 0xFF37A643, 0xFF46B250, 0xFF61CC69, 0xFF83EE88,
            0xFF2F5F32, 0xFF46B250, 0xFF75E07C, 0xFF90FB95, 0xFF5BC663, 0xFF68D36F, 0xFF83EE88, 0xFFCAFFCB,
        },
    },
    ColorTheme{
        .name = "linux-console"_L1,
        .title = "Linux Console"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFFAAAAAA,
        .background = 0xFF000000,
        .cursor = 0xFFAAAAAA,
        .selection = 0x66AAAAAA,
        .palette = {
            0xFF000000, 0xFFAA0000, 0xFF00AA00, 0xFFAA5500, 0xFF0000AA, 0xFFAA00AA, 0xFF00AAAA, 0xFFAAAAAA,
            0xFF555555, 0xFFFF5555, 0xFF55FF55, 0xFFFFFF55, 0xFF5555FF, 0xFFFF55FF, 0xFF55FFFF, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "tango"_L1,
        .title = "Tango"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFFD3D7CF,
        .background = 0xFF2E3436,
        .cursor = 0xFFD3D7CF,
        .selection = 0x66729FCF,
        .palette = {
            0xFF2E3436, 0xFFCC0000, 0xFF4E9A06, 0xFFC4A000, 0xFF3465A4, 0xFF75507B, 0xFF06989A, 0xFFD3D7CF,
            0xFF555753, 0xFFEF2929, 0xFF8AE234, 0xFFFCE94F, 0xFF729FCF, 0xFFAD7FA8, 0xFF34E2E2, 0xFFEEEEEC,
        },
    },
    ColorTheme{
        .name = "tango-light"_L1,
        .title = "Tango Light"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFF2E3436,
        .background = 0xFFEEEEEC,
        .cursor = 0xFF2E3436,
        .selection = 0x4D3465A4,
        .palette = {
            0xFF2E3436, 0xFFCC0000, 0xFF4E9A06, 0xFFC4A000, 0xFF3465A4, 0xFF75507B, 0xFF06989A, 0xFFD3D7CF,
            0xFF555753, 0xFFEF2929, 0xFF8AE234, 0xFFFCE94F, 0xFF729FCF, 0xFFAD7FA8, 0xFF34E2E2, 0xFFEEEEEC,
        },
    },
    ColorTheme{
        .name = "xterm"_L1,
        .title = "Xterm"_L1,
        .group = "Retro"_L1,
        .foreground = 0xFFE5E5E5,
        .background = 0xFF000000,
        .cursor = 0xFFE5E5E5,
        .selection = 0x665C5CFF,
        .palette = {
            0xFF000000, 0xFFCD0000, 0xFF00CD00, 0xFFCDCD00, 0xFF0000EE, 0xFFCD00CD, 0xFF00CDCD, 0xFFE5E5E5,
            0xFF7F7F7F, 0xFFFF0000, 0xFF00FF00, 0xFFFFFF00, 0xFF5C5CFF, 0xFFFF00FF, 0xFF00FFFF, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "high-contrast-dark"_L1,
        .title = "High Contrast Dark"_L1,
        .group = "High Contrast"_L1,
        .foreground = 0xFFFFFFFF,
        .background = 0xFF000000,
        .cursor = 0xFFFFFFFF,
        .selection = 0x66FFE600,
        .palette = {
            0xFF3A3A3A, 0xFFFF5F5F, 0xFF4DFF6A, 0xFFFFF14D, 0xFF6FA8FF, 0xFFFF7BFF, 0xFF4DF4FF, 0xFFFFFFFF,
            0xFF8C8C8C, 0xFFFF9A9A, 0xFF9DFFAD, 0xFFFFF79A, 0xFFA9CBFF, 0xFFFFB3FF, 0xFFA3F9FF, 0xFFFFFFFF,
        },
    },
    ColorTheme{
        .name = "high-contrast-light"_L1,
        .title = "High Contrast Light"_L1,
        .group = "High Contrast"_L1,
        .foreground = 0xFF000000,
        .background = 0xFFFFFFFF,
        .cursor = 0xFF000000,
        .selection = 0x4D0040DD,
        .palette = {
            0xFF000000, 0xFFB00000, 0xFF006400, 0xFF7A5C00, 0xFF0000C8, 0xFF8B008B, 0xFF006A6A, 0xFF6E6E6E,
            0xFF4D4D4D, 0xFFD00000, 0xFF008000, 0xFF946E00, 0xFF1A1AFF, 0xFFB000B0, 0xFF008585, 0xFF8A8A8A,
        },
    },
};

static_assert(kThemes.size() == kColorThemeCount, "kColorThemeCount (color_themes.h) must be the number of themes");

// The theme names, for the setting's choices.
constexpr std::array<QLatin1StringView, kColorThemeCount> themeNames()
{
    std::array<QLatin1StringView, kColorThemeCount> names;

    for (std::size_t i = 0; i < names.size(); ++i) {
        names.at(i) = kThemes.at(i).name;
    }

    return names;
}

} // namespace

constinit const std::array<QLatin1StringView, kColorThemeCount> kColorThemeNames = themeNames();

std::span<const ColorTheme> colorThemes()
{
    return kThemes;
}

const ColorTheme* findColorTheme(QStringView name)
{
    const auto* found = std::ranges::find_if(kThemes, [name](const ColorTheme& theme) {
        return name == theme.name;
    });

    return found != kThemes.end() ? found : nullptr;
}

void applyColorTheme(const ColorTheme& theme, Settings& settings, std::span<const QLatin1StringView> keep)
{
    const auto kept = [keep](QLatin1StringView key) {
        return std::ranges::find(keep, key) != keep.end();
    };

    if (!kept("foreground"_L1)) {
        settings.foreground = theme.foreground;
    }

    if (!kept("background"_L1)) {
        settings.background = theme.background;
    }

    if (!kept("cursor"_L1)) {
        settings.cursor = theme.cursor;
    }

    if (!kept("selection"_L1)) {
        settings.selection = theme.selection;
    }

    if (!kept("palette"_L1)) {
        settings.palette = theme.palette;
    }
}

} // namespace matute::config
