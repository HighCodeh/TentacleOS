// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "esp_crc.h"

static constexpr std::array<uint8_t, 9> CHECK_TEXT = {
    '1', '2', '3', '4', '5', '6', '7', '8', '9'
};
static constexpr uint32_t CRC32_CHECK = 0xCBF43926u;

TEST(EspCrc, Crc32LeMatchesTheStandardCheckValue) {
    EXPECT_EQ(esp_crc32_le(0, CHECK_TEXT.data(), CHECK_TEXT.size()), CRC32_CHECK);
    EXPECT_EQ(esp_crc32_le(0, nullptr, 0), 0u);
}

TEST(EspCrc, Crc32LeChainsAcrossChunks) {
    for (size_t split = 0; split <= CHECK_TEXT.size(); ++split) {
        const uint32_t prefix = esp_crc32_le(0, CHECK_TEXT.data(), static_cast<uint32_t>(split));
        EXPECT_EQ(esp_crc32_le(prefix, CHECK_TEXT.data() + split,
                               static_cast<uint32_t>(CHECK_TEXT.size() - split)),
                  CRC32_CHECK);
    }
}
