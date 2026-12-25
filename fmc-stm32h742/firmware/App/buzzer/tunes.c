/* tunes.c Note sequences for all available tunes */
#include "tunes.h"

static const BuzzerNote _imperial_march[] =
{
    /* bar 1 */
    {NOTE_A4,  500}, {NOTE_A4,  500}, {NOTE_A4,  500},
    {NOTE_F5,  350}, {NOTE_C5,  150},
    /* bar 2 */
    {NOTE_A4,  500}, {NOTE_F5,  350}, {NOTE_C5,  150}, {NOTE_A4, 1000},
    /* bar 3 */
    {NOTE_E4,  500}, {NOTE_E4,  500}, {NOTE_E4,  500},
    {NOTE_F5,  350}, {NOTE_C5,  150},
    /* bar 4 */
    {NOTE_A4,  500}, {NOTE_F5,  350}, {NOTE_C5,  150}, {NOTE_A4, 1000},
    /* bar 5 */
    {NOTE_A4,  500}, {NOTE_A4,  500}, {NOTE_A4,  500},
    {NOTE_AS4, 350}, {NOTE_G5,  150},
    /* bar 6 */
    {NOTE_F5,  300}, {NOTE_E4,  150}, {NOTE_D5,  150}, {NOTE_CS5, 650},
    {NOTE_A4,  100},
    /* bar 7 */
    {NOTE_GS4, 500}, {NOTE_D5,  350}, {NOTE_CS5, 150}, {NOTE_C5, 1000},
};

const BuzzerTune TUNE_ImperialMarch = {
    .notes  = _imperial_march,
    .length = sizeof(_imperial_march) / sizeof(_imperial_march[0]),
};

static const BuzzerNote _mario_theme[] =
{
    {NOTE_E5,  150}, {REST,      50}, {NOTE_E5,  150}, {REST,     100},
    {NOTE_E5,  150}, {REST,     100}, {NOTE_C5,  150}, {NOTE_E5,  300},
    {NOTE_G5,  300}, {REST,     300}, {NOTE_G4,  300}, {REST,     300},

    {NOTE_C5,  300}, {REST,     150}, {NOTE_G4,  300}, {REST,     150},
    {NOTE_E4,  300}, {REST,     150}, {NOTE_A4,  200}, {REST,     100},
    {NOTE_B4,  200}, {REST,     100}, {NOTE_AS4, 200}, {NOTE_A4,  200},

    {NOTE_G4,  200}, {NOTE_E5,  200}, {NOTE_G5,  200}, {NOTE_A5,  300},
    {NOTE_F5,  200}, {NOTE_G5,  200}, {REST,     100}, {NOTE_E5,  300},
    {NOTE_C5,  200}, {NOTE_D5,  200}, {NOTE_B4,  300}, {REST,     300},

    {NOTE_C5,  300}, {REST,     150}, {NOTE_G4,  300}, {REST,     150},
    {NOTE_E4,  300}, {REST,     150}, {NOTE_A4,  200}, {REST,     100},
    {NOTE_B4,  200}, {REST,     100}, {NOTE_AS4, 200}, {NOTE_A4,  200},

    {NOTE_G4,  200}, {NOTE_E5,  200}, {NOTE_G5,  200}, {NOTE_A5,  300},
    {NOTE_F5,  200}, {NOTE_G5,  200}, {REST,     100}, {NOTE_E5,  300},
    {NOTE_C5,  200}, {NOTE_D5,  200}, {NOTE_B4,  300}, {REST,     300},
};

const BuzzerTune TUNE_MarioTheme = {
    .notes  = _mario_theme,
    .length = sizeof(_mario_theme) / sizeof(_mario_theme[0]),
};

static const BuzzerNote _tetris[] =
{
    {NOTE_E5,  300}, {NOTE_B4,  150}, {NOTE_C5,  150}, {NOTE_D5,  300},
    {NOTE_C5,  150}, {NOTE_B4,  150}, {NOTE_A4,  300}, {NOTE_A4,  150},
    {NOTE_C5,  150}, {NOTE_E5,  300}, {NOTE_D5,  150}, {NOTE_C5,  150},
    {NOTE_B4,  450}, {NOTE_C5,  150}, {NOTE_D5,  300}, {NOTE_E5,  300},

    {NOTE_C5,  300}, {NOTE_A4,  300}, {NOTE_A4,  600}, {REST,     150},

    {NOTE_D5,  300}, {NOTE_F5,  150}, {NOTE_A5,  300}, {NOTE_G5,  150},
    {NOTE_F5,  150}, {NOTE_E5,  450}, {NOTE_C5,  150}, {NOTE_E5,  300},
    {NOTE_D5,  150}, {NOTE_C5,  150}, {NOTE_B4,  300}, {NOTE_B4,  150},
    {NOTE_C5,  150}, {NOTE_D5,  300}, {NOTE_E5,  300},

    {NOTE_C5,  300}, {NOTE_A4,  300}, {NOTE_A4,  300}, {REST,     300},
};

const BuzzerTune TUNE_Tetris = {
    .notes  = _tetris,
    .length = sizeof(_tetris) / sizeof(_tetris[0]),
};

static const BuzzerNote _happy_birthday[] =
{
    {NOTE_C4,  200}, {NOTE_C4,  100}, {NOTE_D4,  300}, {NOTE_C4,  300},
    {NOTE_F4,  300}, {NOTE_E4,  600},
    {NOTE_C4,  200}, {NOTE_C4,  100}, {NOTE_D4,  300}, {NOTE_C4,  300},
    {NOTE_G4,  300}, {NOTE_F4,  600},
    {NOTE_C4,  200}, {NOTE_C4,  100}, {NOTE_C5,  300}, {NOTE_A4,  300},
    {NOTE_F4,  300}, {NOTE_E4,  300}, {NOTE_D4,  600},
    {NOTE_AS4, 200}, {NOTE_AS4, 100}, {NOTE_A4,  300}, {NOTE_F4,  300},
    {NOTE_G4,  300}, {NOTE_F4,  700},
};

const BuzzerTune TUNE_HappyBirthday = {
    .notes  = _happy_birthday,
    .length = sizeof(_happy_birthday) / sizeof(_happy_birthday[0]),
};

