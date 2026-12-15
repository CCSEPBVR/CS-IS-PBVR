#ifndef GLYPH_REFRESH_WIRE_H
#define GLYPH_REFRESH_WIRE_H

#include <cstddef>
#include <string_view>

namespace Protocol::GlyphRefresh
{
// 応答ヘッダは識別子、版、UUID 文字列、ビッグエンディアンの本体長で構成する。
inline constexpr std::string_view Magic = "PBGF";
inline constexpr unsigned char Version = 1;
inline constexpr std::size_t RequestIdSize = 36;
inline constexpr std::size_t LengthSize = 8;
inline constexpr std::size_t RequestIdOffset = Magic.size() + 1;
inline constexpr std::size_t LengthOffset = RequestIdOffset + RequestIdSize;
inline constexpr std::size_t HeaderSize = LengthOffset + LengthSize;

// 要求 ID が小文字のハイフン付き UUID 形式であることを確認する。
inline bool isRequestId( std::string_view id )
{
    if( id.size() != RequestIdSize ) return false;
    for( std::size_t i = 0; i < id.size(); ++i )
    {
        const char ch = id[i];
        if( i == 8 || i == 13 || i == 18 || i == 23 )
        {
            if( ch != '-' ) return false;
        }
        else if( !( ( ch >= '0' && ch <= '9' ) || ( ch >= 'a' && ch <= 'f' ) ) )
        {
            return false;
        }
    }
    return true;
}
}

#endif
