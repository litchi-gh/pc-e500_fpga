#pragma once
#include <string>
#include <unordered_map>

// Independent software layout/font used for checking the RTL's output pixels.
inline bool indicatorPixel(unsigned symbols, int x, int y) {
    unsigned a = symbols & 255, b = (symbols >> 8) & 255, c = (symbols >> 16) & 255;
    if (x < 0 || x >= 15 || y < 0 || y >= 64) return false;
    if (y >= 60) {
        int col = -1; const char *g = "000000000000";
        if (x < 4) { col = x; if (c & 1) g = "110101110100"; }
        else if (x >= 5 && x < 9) { col = x - 5; if (c & 2) g = "111100110111"; }
        else if (x >= 10 && x < 14) { col = x - 10; if (c & 128) g = "110111101110"; }
        return col >= 0 && col < 3 && g[(y - 60) * 3 + col] == '1';
    }
    int slot = y / 6, row = y % 6;
    if (row == 5 || x % 4 == 3) return false;
    std::string text = "    "; bool active = false;
    switch (slot) {
        case 0: text = "BUSY"; active = a & 1; break;
        case 1: text = "DBL "; active = a & 8; break;
        case 2: text = "RUN "; active = a & 2; break;
        case 3: text = "PRO "; active = a & 4; break;
        case 4: {
            unsigned angle = (c >> 2) & 7;
            active = angle != 0;
            if (angle == 4 || angle == 6) text = "DEG ";
            else if (angle == 1) text = "RAD ";
            else if (angle == 2) text = "G   ";
            else if (angle == 3) text = "GRAD";
            else { text[0] = c & 16 ? 'D' : ' '; text[1] = c & 8 ? 'G' : ' '; text[2] = c & 4 ? 'R' : ' '; }
            break;
        }
        case 5: text = "HYP "; active = b & 4; break;
        case 6: text = "2ndF"; active = b & 16; break;
        case 7: text = "CAPS"; active = b & 8; break;
        case 8: text = "KANA"; active = b & 2; break;
        case 9: text = "SML "; active = b & 1; break;
    }
    static const std::unordered_map<char, std::string> font = {
        {'A',"010101111101101"}, {'B',"110101110101110"}, {'C',"011100100100011"},
        {'D',"110101101101110"}, {'E',"111100110100111"}, {'F',"111100110100100"},
        {'G',"011100101101011"}, {'H',"101101111101101"}, {'K',"101101110101101"},
        {'L',"100100100100111"}, {'M',"101111111101101"}, {'N',"101111111111101"},
        {'O',"010101101101010"}, {'P',"110101110100100"}, {'R',"110101110101101"},
        {'S',"011100010001110"}, {'U',"101101101101111"}, {'Y',"101101010010010"},
        {'2',"110001010100111"}, {'n',"000000110101101"}, {'d',"001001011101011"}
    };
    auto it = font.find(text[x / 4]);
    return active && it != font.end() && it->second[row * 3 + x % 4] == '1';
}
