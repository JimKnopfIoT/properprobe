// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "husky.h"
#include "tap.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>

using namespace properprobe;
namespace fs = std::filesystem;

namespace {

std::string bitFile(const std::string &date = "2026/09/25", const std::string &design = "cwhusky_top;Version=2022.1",
                    const std::string &part = "7a35tftg256")
{
    std::string s{"\x00\x09\x0f\xf0\x0f\xf0\x0f\xf0\x0f\xf0\x00\x00\x01", 13};
    const auto field = [&](char key, const std::string &v) {
        s += key;
        s += char(0);
        s += char(v.size() + 1);
        s += v + '\0';
    };
    field('a', design);
    field('b', part);
    field('c', date);
    field('d', "15:01:01");
    s += std::string("e\x00\x00\x00\x04", 5) + "\xaa\x99\x55\x66";
    return s;
}

struct Folder {
    Folder() : path(fs::temp_directory_path() / ("properprobe-husky-" + std::to_string(getpid()))) { fs::create_directories(path / "sub"); }
    ~Folder() { fs::remove_all(path); }
    std::string write(const std::string &name, const std::string &content) const
    {
        std::ofstream(path / name, std::ios::binary) << content;
        return (path / name).string();
    }
    fs::path path;
};

} // namespace

TEST(Husky, ReadsTheConfiguration)
{
    const Folder f;
    EXPECT_EQ(huskyBitstream(f.write("a.bit", bitFile())), "\xaa\x99\x55\x66");
}

TEST(Husky, RefusesOtherFiles)
{
    const Folder f;
    EXPECT_THROW(huskyBitstream(f.write("a.bit", bitFile("2024/01/01"))), TransportError); // other registers
    EXPECT_THROW(huskyBitstream(f.write("a.bit", bitFile("2026/09/25", "cwlite_interface"))), TransportError);
    EXPECT_THROW(huskyBitstream(f.write("a.bit", bitFile("2026/09/25", "cwhusky_top", "7a100tftg256"))), TransportError);
    EXPECT_THROW(huskyBitstream(f.write("a.bit", "")), TransportError);
    const std::string whole = bitFile();
    for (size_t n = 0; n < whole.size(); ++n)
        EXPECT_THROW(huskyBitstream(f.write("a.bit", whole.substr(0, n))), TransportError) << n;
}

TEST(Husky, FindsTheNewestFile)
{
    const Folder f;
    EXPECT_EQ(findHuskyBitstream({f.path.string(), "/does/not/exist"}), "");
    f.write("old.bit", bitFile("2024/01/01"));
    f.write("notes.txt", bitFile());
    f.write("first.bit", bitFile("2026/09/25"));
    const std::string newest = f.write("sub/second.bit", bitFile("2026/11/02"));
    EXPECT_EQ(findHuskyBitstream({"/does/not/exist", f.path.string()}), newest);
}
