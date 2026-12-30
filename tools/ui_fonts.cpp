// Build 8-bit alpha VLW subsets with FreeType. See docs/ui-rendering.md.
#include <ft2build.h>
#include FT_FREETYPE_H
#include <codecvt>
#include <fstream>
#include <iostream>
#include <locale>
#include <set>
#include <vector>

void word(std::ostream& out, uint32_t n) {
    for (int shift : {24, 16, 8, 0}) out.put(char(n >> shift));
}

int main(int argc, char** argv) {
    FT_Library library;
    FT_Face face;
    if (argc != 2 || FT_Init_FreeType(&library) || FT_New_Face(library, argv[1], 0, &face)) return 1;
    std::set<char32_t> chars;
    for (int c = 32; c < 127; ++c) chars.insert(c);
    for (auto path : {"src/lighting.cpp", "src/auto_control.cpp", "src/environment_control.cpp", "src/muse_dashboard.cpp", "src/habits_client.cpp"}) {
        std::ifstream input(path);
        if (!input) return 1;
        std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> utf8;
        std::string line;
        while (std::getline(input, line))
            for (auto c : utf8.from_bytes(line)) if (c > 127) chars.insert(c);
    }
    for (int size : {12, 16}) {
        if (FT_Set_Pixel_Sizes(face, 0, size)) return 1;
        std::ofstream file("assets/ui" + std::to_string(size) + ".vlw", std::ios::binary);
        std::vector<uint8_t> pixels;
        for (int v : {int(chars.size()), 11, size, 0, size-2, 2}) word(file, v);
        for (auto c : chars) {
            if (c > 65535 || !FT_Get_Char_Index(face, c) ||
                FT_Load_Char(face, c, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) {
                std::cerr << "Missing U+" << std::hex << unsigned(c) << "\n";
                return 1;
            }
            auto g = face->glyph;
            auto& b = g->bitmap;
            word(file, c);
            word(file, b.rows);
            word(file, b.width);
            word(file, g->advance.x >> 6);
            word(file, g->bitmap_top);
            word(file, g->bitmap_left);
            word(file, 0);
            for (unsigned y = 0; y < b.rows; ++y) {
                auto row = b.buffer + y * b.pitch;
                pixels.insert(pixels.end(), row, row + b.width);
            }
        }
        file.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
        file.close();
        if (!file) return 1;
    }
    FT_Done_Face(face);
    FT_Done_FreeType(library);
}
