// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <string>
#include <vector>

namespace properprobe {

// BSDL files tell the pin numbers but no shape. Plcc is like Quad, but pin 1
// is in the middle of the upper side.
enum class PackageShape { Auto, Grid, Quad, Plcc, Dual };

// Seen from above, with pin 1 or A1 in the upper left corner.
struct PackagePlace {
    enum Side { Left, Bottom, Right, Top, Center, Ball, Nowhere } side = Nowhere;
    int at = 0;  // from the left or from the top; column of a ball
    int row = 0; // of a ball
};

struct PackageLayout {
    PackageShape shape = PackageShape::Auto; // never Auto if there are places
    int perSide = 0;                         // pins per side, or columns
    std::vector<std::string> rows;           // letters of the ball rows
    std::vector<PackagePlace> places;        // same order as the pins
};

// The name helps to guess the shape.
PackageLayout layoutPackage(const std::vector<std::string> &pins, const std::string &name,
                            PackageShape wanted = PackageShape::Auto);

} // namespace properprobe
