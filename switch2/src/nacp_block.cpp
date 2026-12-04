#include "nacp_block.hpp"

#include <zlib.h>

#include <cstring>

bool switch2::nacp_language_block(const uint8_t *nacp, size_t nacpSize, uint8_t *out, size_t outSize) noexcept
{
    if (nacp == nullptr || out == nullptr || outSize < NACP_LANG_BLOCK_SIZE ||
        nacpSize < NACP_TITLE_FORMAT_OFFSET + 1)
    {
        return false;
    }

    std::memset(out, 0x00, NACP_LANG_BLOCK_SIZE);

    const uint8_t format = nacp[NACP_TITLE_FORMAT_OFFSET];
    if (format == 0)
    {
        std::memcpy(out, nacp, NACP_LANG_BLOCK_SIZE);
        return true;
    }

    // Anything other than 0 or 1 is a layout this build does not know.
    if (format != 1) { return false; }

    // Format 1: u16 little-endian compressed size, then raw DEFLATE (wbits -15).
    const size_t compressedSize = static_cast<size_t>(nacp[0]) | (static_cast<size_t>(nacp[1]) << 8);
    if (compressedSize < 2 || compressedSize + 2 > NACP_LANG_BLOCK_SIZE) { return false; }

    z_stream stream{};
    stream.next_in   = const_cast<Bytef *>(nacp + 2);
    stream.avail_in  = static_cast<uInt>(compressedSize);
    stream.next_out  = out;
    stream.avail_out = static_cast<uInt>(NACP_LANG_BLOCK_SIZE);

    if (inflateInit2(&stream, -15) != Z_OK) { return false; }

    // Z_FINISH reports Z_BUF_ERROR if the output does not fit, so a complete
    // stream here also proves the inflated block is at most 0x3000 bytes.
    const int result = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);

    return result == Z_STREAM_END;
}
