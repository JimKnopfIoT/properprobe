// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "package.h"

#include <gtest/gtest.h>

using namespace properprobe;
using P = PackagePlace;

static std::vector<std::string> numbers(int n, const std::string &prefix = {})
{
    std::vector<std::string> v;
    for (int i = 1; i <= n; ++i)
        v.push_back(prefix + std::to_string(i));
    return v;
}

static void expectPlace(const PackageLayout &l, int pin, P::Side side, int at)
{
    const P &p = l.places.at(size_t(pin) - 1);
    EXPECT_EQ(p.side, side) << pin;
    EXPECT_EQ(p.at, at) << pin;
}

TEST(Package, Quad)
{
    for (const auto &pins : {numbers(100), numbers(100, "P")}) {
        const auto l = layoutPackage(pins, "TQ100");
        EXPECT_EQ(l.shape, PackageShape::Quad);
        EXPECT_EQ(l.perSide, 25);
        expectPlace(l, 1, P::Left, 0);
        expectPlace(l, 25, P::Left, 24);
        expectPlace(l, 26, P::Bottom, 0);
        expectPlace(l, 51, P::Right, 24);
        expectPlace(l, 75, P::Right, 0);
        expectPlace(l, 76, P::Top, 24);
        expectPlace(l, 100, P::Top, 0);
    }
    const auto l = layoutPackage(numbers(145), "EQFP144"); // pad below the chip
    EXPECT_EQ(l.perSide, 36);
    expectPlace(l, 145, P::Center, 0);
}

TEST(Package, Plcc)
{
    const auto l = layoutPackage(numbers(44), "PLCC44");
    EXPECT_EQ(l.shape, PackageShape::Plcc);
    expectPlace(l, 1, P::Top, 5);
    expectPlace(l, 6, P::Top, 0);
    expectPlace(l, 7, P::Left, 0);
    expectPlace(l, 17, P::Left, 10);
    expectPlace(l, 18, P::Bottom, 0);
    expectPlace(l, 29, P::Right, 10);
    expectPlace(l, 40, P::Top, 10);
    expectPlace(l, 44, P::Top, 6);
    expectPlace(layoutPackage(numbers(84), "PLCC84"), 12, P::Left, 0);
}

TEST(Package, Dual)
{
    const auto l = layoutPackage(numbers(8), "");
    EXPECT_EQ(l.shape, PackageShape::Dual);
    expectPlace(l, 1, P::Left, 0);
    expectPlace(l, 4, P::Left, 3);
    expectPlace(l, 5, P::Right, 3);
    expectPlace(l, 8, P::Right, 0);
    EXPECT_EQ(layoutPackage(numbers(48), "TSOP48").shape, PackageShape::Dual);
    EXPECT_EQ(layoutPackage(numbers(8), "", PackageShape::Quad).shape, PackageShape::Quad);
}

TEST(Package, Grid)
{
    const auto l = layoutPackage({"A1", "B12", "AA3", "Y2", "P1", "NC"}, "FG484");
    EXPECT_EQ(l.shape, PackageShape::Grid);
    EXPECT_EQ(l.perSide, 12);
    EXPECT_EQ(l.rows, (std::vector<std::string>{"A", "B", "P", "Y", "AA"}));
    EXPECT_EQ(l.places[1].row, 1);
    EXPECT_EQ(l.places[1].at, 11);
    EXPECT_EQ(l.places[2].row, 4);
    EXPECT_EQ(l.places[5].side, P::Nowhere);
}

TEST(Package, StrangePins)
{
    EXPECT_EQ(layoutPackage({}, "").perSide, 0);
    EXPECT_EQ(layoutPackage({"NC", "", "-"}, "").perSide, 0);
    for (int s = 0; s <= int(PackageShape::Dual); ++s)
        for (const std::vector<std::string> &pins :
             {std::vector<std::string>{"1"}, {"1", "A1"}, {"0", "2"}, {"123456789012", "3"}, {"A0", "ABC1"}, {"9999"}, {"P1", "P2"}}) {
            const auto l = layoutPackage(pins, "X", PackageShape(s));
            ASSERT_EQ(l.places.size(), pins.size());
            for (const P &p : l.places) {
                EXPECT_GE(p.at, 0);
                EXPECT_LT(p.at, std::max(1, l.perSide));
            }
        }
}
