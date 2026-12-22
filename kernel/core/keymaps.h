/* Keyboard layouts indexed by [layout][plain, shift, altgr][keycode]. */
#pragma once
#define DEAD 0x10000

#define COMMON \
    [KEY_ESC] = 27, [KEY_BACKSPACE] = '\b', [KEY_TAB] = '\t', [KEY_ENTER] = '\n', [KEY_SPACE] = ' ', \
    [KEY_KPMUL] = '*', [KEY_KPMINUS] = '-', [KEY_KPPLUS] = '+', \
    [KEY_KP0] = '0', [KEY_KP1] = '1', [KEY_KP2] = '2', [KEY_KP3] = '3', [KEY_KP4] = '4', [KEY_KP5] = '5', \
    [KEY_KP6] = '6', [KEY_KP7] = '7', [KEY_KP8] = '8', [KEY_KP9] = '9'
#define LETTERS(a) \
    [KEY_A] = a+0, [KEY_B] = a+1, [KEY_C] = a+2, [KEY_D] = a+3, [KEY_E] = a+4, [KEY_F] = a+5, [KEY_G] = a+6, \
    [KEY_H] = a+7, [KEY_I] = a+8, [KEY_J] = a+9, [KEY_K] = a+10, [KEY_L] = a+11, [KEY_M] = a+12, [KEY_N] = a+13, \
    [KEY_O] = a+14, [KEY_P] = a+15, [KEY_Q] = a+16, [KEY_R] = a+17, [KEY_S] = a+18, [KEY_T] = a+19, [KEY_U] = a+20, \
    [KEY_V] = a+21, [KEY_W] = a+22, [KEY_X] = a+23
#define DIGITS \
    [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5', [KEY_6] = '6', [KEY_7] = '7', \
    [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0'

static const int keymaps[KEYMAP_COUNT][3][0x60] = {
    [KEYMAP_US] = {
        { COMMON, LETTERS('a'), DIGITS, [KEY_Y] = 'y', [KEY_Z] = 'z', [KEY_MINUS] = '-', [KEY_EQUAL] = '=', [KEY_LBRACKET] = '[', [KEY_RBRACKET] = ']',
          [KEY_SEMICOLON] = ';', [KEY_QUOTE] = '\'', [KEY_GRAVE] = '`', [KEY_BACKSLASH] = '\\', [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_SLASH] = '/',
          [KEY_KPDOT] = '.', [KEY_102ND] = '\\' },
        { COMMON, LETTERS('A'), [KEY_Y] = 'Y', [KEY_Z] = 'Z', [KEY_1] = '!', [KEY_2] = '@', [KEY_3] = '#', [KEY_4] = '$', [KEY_5] = '%', [KEY_6] = '^', [KEY_7] = '&',
          [KEY_8] = '*', [KEY_9] = '(', [KEY_0] = ')', [KEY_MINUS] = '_', [KEY_EQUAL] = '+', [KEY_LBRACKET] = '{', [KEY_RBRACKET] = '}',
          [KEY_SEMICOLON] = ':', [KEY_QUOTE] = '"', [KEY_GRAVE] = '~', [KEY_BACKSLASH] = '|', [KEY_COMMA] = '<', [KEY_DOT] = '>', [KEY_SLASH] = '?',
          [KEY_KPDOT] = '.', [KEY_102ND] = '|' },
        { COMMON },
    },
    [KEYMAP_DE] = {
        { COMMON, LETTERS('a'), DIGITS, [KEY_Y] = 'z', [KEY_Z] = 'y', [KEY_MINUS] = 0xDF, [KEY_EQUAL] = 0xB4 | DEAD, [KEY_LBRACKET] = 0xFC, [KEY_RBRACKET] = '+',
          [KEY_SEMICOLON] = 0xF6, [KEY_QUOTE] = 0xE4, [KEY_GRAVE] = '^' | DEAD, [KEY_BACKSLASH] = '#', [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_SLASH] = '-',
          [KEY_KPDOT] = ',', [KEY_102ND] = '<' },
        { COMMON, LETTERS('A'), [KEY_Y] = 'Z', [KEY_Z] = 'Y', [KEY_1] = '!', [KEY_2] = '"', [KEY_3] = 0xA7, [KEY_4] = '$', [KEY_5] = '%', [KEY_6] = '&', [KEY_7] = '/',
          [KEY_8] = '(', [KEY_9] = ')', [KEY_0] = '=', [KEY_MINUS] = '?', [KEY_EQUAL] = '`' | DEAD, [KEY_LBRACKET] = 0xDC, [KEY_RBRACKET] = '*',
          [KEY_SEMICOLON] = 0xD6, [KEY_QUOTE] = 0xC4, [KEY_GRAVE] = 0xB0, [KEY_BACKSLASH] = '\'', [KEY_COMMA] = ';', [KEY_DOT] = ':', [KEY_SLASH] = '_',
          [KEY_KPDOT] = ',', [KEY_102ND] = '>' },
        { [KEY_Q] = '@', [KEY_2] = 0xB2, [KEY_3] = 0xB3, [KEY_7] = '{', [KEY_8] = '[', [KEY_9] = ']', [KEY_0] = '}', [KEY_MINUS] = '\\',
          [KEY_RBRACKET] = '~', [KEY_102ND] = '|', [KEY_M] = 0xB5, [KEY_E] = 0x20AC },
    },
};
