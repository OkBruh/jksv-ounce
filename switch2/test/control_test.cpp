// Host-side test for the Switch 2 control data parsing paths.
//
// Runs the same switch2::nacp_language_block() / switch2::parse_control_buffer()
// the console build uses, against a real control NCA dump:
//
//   control_test <control.nacp> <icon_AmericanEnglish.dat>
//
// Covered:
//   - the plain (TitlesDataFormat 0) NACP language block
//   - the compressed (TitlesDataFormat 1, raw DEFLATE) block, built by
//     deflating the fixture's own block
//   - the 384x384 icon: size cap, JPEG completeness, SOF dimensions
//   - the NS buffer layout (NACP then icon) and the truncation guard
#include "control_blob.hpp"
#include "nacp_block.hpp"

#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void check(bool condition, const std::string &what)
    {
        if (condition)
        {
            std::printf("ok   %s\n", what.c_str());
            return;
        }

        std::printf("FAIL %s\n", what.c_str());
        g_failures++;
    }

    std::vector<uint8_t> read_file(const char *path)
    {
        std::ifstream file{path, std::ios::binary};
        if (!file) { return {}; }

        return std::vector<uint8_t>{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }

    std::string slot_name(const uint8_t *block, size_t slot)
    {
        const char *name = reinterpret_cast<const char *>(block + slot * switch2::NACP_LANG_ENTRY_SIZE);
        return std::string{name, ::strnlen(name, 0x200)};
    }

    std::string slot_author(const uint8_t *block, size_t slot)
    {
        const char *author = reinterpret_cast<const char *>(block + slot * switch2::NACP_LANG_ENTRY_SIZE + 0x200);
        return std::string{author, ::strnlen(author, 0x100)};
    }

    /// @brief Compresses a plain block the way a Switch 2 NACP stores it.
    std::vector<uint8_t> deflate_block(const uint8_t *block, size_t size)
    {
        std::vector<uint8_t> out(size);
        uLongf outSize = out.size();

        z_stream stream{};
        if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) { return {}; }

        stream.next_in   = const_cast<Bytef *>(block);
        stream.avail_in  = static_cast<uInt>(size);
        stream.next_out  = out.data();
        stream.avail_out = static_cast<uInt>(outSize);

        const int result = deflate(&stream, Z_FINISH);
        outSize          = stream.total_out;
        deflateEnd(&stream);

        if (result != Z_STREAM_END) { return {}; }
        out.resize(outSize);
        return out;
    }

    /// @brief Returns the width/height from a baseline JPEG's SOF0 marker.
    bool jpeg_dimensions(const std::vector<uint8_t> &jpeg, int &width, int &height)
    {
        size_t at = 2;
        while (at + 8 < jpeg.size())
        {
            if (jpeg[at] != 0xFF) { return false; }

            const uint8_t marker = jpeg[at + 1];
            if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01)
            {
                at += 2;
                continue;
            }

            const size_t length = (static_cast<size_t>(jpeg[at + 2]) << 8) | jpeg[at + 3];
            const bool isSof     = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
            if (isSof)
            {
                height = (static_cast<int>(jpeg[at + 5]) << 8) | jpeg[at + 6];
                width  = (static_cast<int>(jpeg[at + 7]) << 8) | jpeg[at + 8];
                return true;
            }

            at += 2 + length;
        }

        return false;
    }
} // namespace

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::printf("usage: %s <control.nacp> <icon_AmericanEnglish.dat>\n", argv[0]);
        return 2;
    }

    const std::vector<uint8_t> nacp = read_file(argv[1]);
    const std::vector<uint8_t> icon = read_file(argv[2]);

    if (nacp.empty() || icon.empty())
    {
        std::printf("FAIL could not read the fixture files\n");
        return 2;
    }

    std::printf("nacp: 0x%zX bytes\n", nacp.size());
    std::printf("icon: 0x%zX bytes\n", icon.size());

    // ---- sizes: the reason a libnx-sized NS call cannot hold this title ----
    check(nacp.size() == switch2::CONTROL_NACP_SIZE, "NACP is 0x4000 bytes");
    const size_t needed = switch2::CONTROL_NACP_SIZE + icon.size();
    // 0x24000 is sizeof(NsApplicationControlData): 0x4000 NACP + 0x20000 icon.
    std::printf("     NS would need 0x%zX bytes (libnx struct is 0x24000)\n", needed);
    check(icon.size() <= switch2::CONTROL_ICON_SIZE_MAX, "icon fits the 0x30000 Switch 2 cap");
    check(needed <= switch2::CONTROL_DATA_SIZE_MAX, "NACP + icon fit CONTROL_DATA_SIZE_MAX");
    check(needed > 0x24000, "NACP + icon does not fit libnx's NsApplicationControlData");

    // ---- plain language block ----
    check(nacp[switch2::NACP_TITLE_FORMAT_OFFSET] == 0, "fixture is TitlesDataFormat 0");

    uint8_t plain[switch2::NACP_LANG_BLOCK_SIZE]{};
    check(switch2::nacp_language_block(nacp.data(), nacp.size(), plain, sizeof(plain)), "plain block parses");
    check(slot_name(plain, 0) == "Donkey Kong Bananza", "slot 0 name is \"Donkey Kong Bananza\"");
    check(slot_author(plain, 0) == "Nintendo", "slot 0 publisher is \"Nintendo\"");

    size_t named = 0;
    for (size_t slot = 0; slot < switch2::NACP_LANG_SLOTS; slot++)
    {
        if (slot_name(plain, slot).empty()) { continue; }
        named++;
        std::printf("     slot %2zu: \"%s\" / \"%s\"\n", slot, slot_name(plain, slot).c_str(), slot_author(plain, slot).c_str());
    }
    check(named > 0, "plain block has at least one named slot");

    // ---- compressed language block (21.0.0+ layout) ----
    const std::vector<uint8_t> compressed = deflate_block(plain, sizeof(plain));
    check(!compressed.empty() && compressed.size() + 2 <= switch2::NACP_LANG_BLOCK_SIZE, "fixture block re-deflates into 0x3000 bytes");

    std::vector<uint8_t> deflatedNacp = nacp;
    std::memset(deflatedNacp.data(), 0x00, switch2::NACP_LANG_BLOCK_SIZE);
    deflatedNacp[0] = static_cast<uint8_t>(compressed.size() & 0xFF);
    deflatedNacp[1] = static_cast<uint8_t>((compressed.size() >> 8) & 0xFF);
    std::memcpy(deflatedNacp.data() + 2, compressed.data(), compressed.size());
    deflatedNacp[switch2::NACP_TITLE_FORMAT_OFFSET] = 1;

    uint8_t inflated[switch2::NACP_LANG_BLOCK_SIZE]{};
    check(switch2::nacp_language_block(deflatedNacp.data(), deflatedNacp.size(), inflated, sizeof(inflated)),
          "TitlesDataFormat 1 block inflates");
    check(std::memcmp(plain, inflated, sizeof(plain)) == 0, "inflated block matches the plain block byte for byte");
    check(slot_name(inflated, 0) == "Donkey Kong Bananza", "inflated slot 0 keeps the name");
    check(slot_author(inflated, 0) == "Nintendo", "inflated slot 0 keeps the publisher");

    // A NACP with no names must not be treated as control data.
    std::vector<uint8_t> emptyNacp(switch2::CONTROL_NACP_SIZE, 0x00);
    check(!switch2::nacp_has_name(emptyNacp.data(), emptyNacp.size()), "zeroed NACP reports no name");

    // Optional: a TitlesDataFormat 1 NACP produced by an external tool. It must
    // match the plain fixture exactly.
    if (argc >= 4)
    {
        const std::vector<uint8_t> external = read_file(argv[3]);
        check(external.size() == switch2::CONTROL_NACP_SIZE, "external format-1 NACP is 0x4000 bytes");
        check(!external.empty() && external[switch2::NACP_TITLE_FORMAT_OFFSET] == 1, "external NACP is TitlesDataFormat 1");

        uint8_t externalBlock[switch2::NACP_LANG_BLOCK_SIZE]{};
        if (!external.empty())
        {
            check(switch2::nacp_language_block(external.data(), external.size(), externalBlock, sizeof(externalBlock)),
                  "external format-1 block inflates");
            check(std::memcmp(plain, externalBlock, sizeof(plain)) == 0, "external format-1 block matches the plain block");
        }
    }

    // ---- icon ----
    size_t iconPayload = 0;
    check(switch2::jpeg_payload_size(icon.data(), icon.size(), iconPayload), "icon is a complete JPEG");
    check(iconPayload == icon.size(), "icon has no trailing padding");
    int width = 0;
    int height = 0;
    check(jpeg_dimensions(icon, width, height), "icon has a SOF0 header");
    std::printf("     icon is %ix%i\n", width, height);
    check(width == 384 && height == 384, "icon is 384x384");

    // ---- NS buffer layout: NACP first, icon at 0x4000 ----
    std::vector<uint8_t> nsBuffer(switch2::CONTROL_DATA_SIZE_MAX, 0x00);
    std::memcpy(nsBuffer.data(), nacp.data(), nacp.size());
    std::memcpy(nsBuffer.data() + switch2::CONTROL_NACP_SIZE, icon.data(), icon.size());

    switch2::ControlData parsed{};
    check(switch2::parse_control_buffer(nsBuffer.data(), needed, parsed), "NACP + 384x384 icon parses");
    check(parsed.icon.size() == icon.size(), "parsed icon keeps the full 384x384 size");
    check(std::memcmp(parsed.nacp.data(), nacp.data(), nacp.size()) == 0, "parsed NACP matches the fixture");

    // A libnx-sized reply truncates the icon; the NACP must survive and the
    // broken JPEG must be dropped rather than handed to SDL.
    switch2::ControlData truncated{};
    check(switch2::parse_control_buffer(nsBuffer.data(), 0x20000 + switch2::CONTROL_NACP_SIZE, truncated),
          "truncated reply still yields the NACP");
    check(truncated.icon.empty(), "truncated icon is dropped");
    check(std::memcmp(truncated.nacp.data(), nacp.data(), nacp.size()) == 0, "truncated reply keeps the NACP bytes");

    // NS may zero-pad the icon field. The padding must be trimmed, not treated
    // as part of the JPEG.
    std::vector<uint8_t> padded(switch2::CONTROL_DATA_SIZE_MAX, 0x00);
    std::memcpy(padded.data(), nacp.data(), nacp.size());
    std::memcpy(padded.data() + switch2::CONTROL_NACP_SIZE, icon.data(), icon.size());
    const size_t paddedSize = switch2::CONTROL_NACP_SIZE + icon.size() + 0x400;
    switch2::ControlData paddedParsed{};
    check(switch2::parse_control_buffer(padded.data(), paddedSize, paddedParsed), "zero-padded reply parses");
    check(paddedParsed.icon.size() == icon.size(), "zero padding is trimmed back to the JPEG");
    check(std::memcmp(paddedParsed.icon.data(), icon.data(), icon.size()) == 0, "trimmed icon matches the file");

    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "PASS" : "FAIL",
                g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
